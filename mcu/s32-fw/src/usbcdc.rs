// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
//! USB CDC-ACM diagnostic console (`stm32-usbd` + `usbd-serial`).
//!
//! Hardware facts for GD32F303 / STM32F103 on Behringer S32:
//! - USB full-speed device registers at `0x4000_5C00`, 512 B PMA at `0x4000_6000` (1x16-bit per word)
//! - 48 MHz USB clock = 72 MHz PLL / 1.5 (configured in `board::init`)
//! - External D+ pull-up controlled by `PA10` (active high)
//! - Low-priority USB interrupt on IRQ 20

use crate::regs::{self, GPIOA, NVIC_ICPR0, NVIC_IPR_BASE, NVIC_ISER0, RCC_APB1ENR};
use core::cell::RefCell;
use core::ptr::addr_of_mut;
use cortex_m::interrupt::{self, Mutex};
use stm32_usbd::{MemoryAccess, UsbBus, UsbPeripheral};
use usb_device::bus::UsbBusAllocator;
use usb_device::descriptor::lang_id::LangID;
use usb_device::device::{StringDescriptors, UsbDevice, UsbDeviceBuilder, UsbVidPid};
use usbd_serial::{SerialPort, USB_CLASS_CDC};

const USB_IRQ: u32 = 20;
const PA10_DP_PULLUP: u32 = 1 << 10;
const RCC_APB1_USBEN: u32 = 1 << 23;

/// Minimal `UsbPeripheral` descriptor for the S32 GD32F303 USBFS controller.
pub struct S32Usb;

// SAFETY: `S32Usb` is a zero-sized marker referring to the fixed on-chip USBFS block.
unsafe impl Sync for S32Usb {}

// SAFETY: Addresses, PMA size, and 1x16 access layout match the GD32F303 / STM32F103 manual.
unsafe impl UsbPeripheral for S32Usb {
    const REGISTERS: *const () = 0x4000_5C00 as *const ();
    const DP_PULL_UP_FEATURE: bool = false;
    const EP_MEMORY: *const () = 0x4000_6000 as *const ();
    const EP_MEMORY_SIZE: usize = 512;
    const EP_MEMORY_ACCESS: MemoryAccess = MemoryAccess::Word16x1;

    fn enable() {
        interrupt::free(|_| {
            regs::modify32(RCC_APB1ENR, 0, RCC_APB1_USBEN);
        });
    }

    fn startup_delay() {
        // t_STARTUP <= 1 us per STM32F103 / GD32F303 datasheet; wait ~2 us at 72 MHz.
        cortex_m::asm::delay(144);
    }
}

struct UsbConsole {
    dev: UsbDevice<'static, UsbBus<S32Usb>>,
    serial: SerialPort<'static, UsbBus<S32Usb>>,
    rx_ring: [u8; 64],
    rx_head: u8,
    rx_tail: u8,
}

impl UsbConsole {
    fn push_rx(&mut self, b: u8) {
        let next = self.rx_head.wrapping_add(1) & 63;
        if next != self.rx_tail {
            self.rx_ring[usize::from(self.rx_head)] = b;
            self.rx_head = next;
        }
    }

    fn pop_rx(&mut self) -> Option<u8> {
        if self.rx_head == self.rx_tail {
            return None;
        }
        let b = self.rx_ring[usize::from(self.rx_tail)];
        self.rx_tail = self.rx_tail.wrapping_add(1) & 63;
        Some(b)
    }
}

static mut USB_BUS: Option<UsbBusAllocator<UsbBus<S32Usb>>> = None;
static USB_CONSOLE: Mutex<RefCell<Option<UsbConsole>>> = Mutex::new(RefCell::new(None));

/// Initialize USB CDC-ACM, enable IRQ 20, and assert `PA10` to attach to the host.
pub fn init() {
    // Drop D+ pull-up briefly so hosts re-enumerate cleanly after bootloader handoff.
    regs::clr(GPIOA, PA10_DP_PULLUP);
    crate::board::delay_ms(10);

    // SAFETY: `init()` runs once from `s32_main` before USB IRQ 20 is enabled.
    let bus_slot = unsafe { &mut *addr_of_mut!(USB_BUS) };
    let bus = bus_slot.insert(UsbBus::new(S32Usb));
    let serial = SerialPort::new(bus);

    let strings = [StringDescriptors::new(LangID::EN_US)
        .manufacturer("SoundFlex")
        .product("S32 SoundGrid")];

    let Ok(builder) = UsbDeviceBuilder::new(bus, UsbVidPid(0x1209, 0x0001))
        .strings(&strings)
    else {
        return;
    };
    let Ok(builder) = builder.max_packet_size_0(64) else {
        return;
    };
    let Ok(builder) = builder.max_power(0) else {
        return;
    };
    let dev = builder
        .device_class(USB_CLASS_CDC)
        .self_powered(true)
        .build();

    interrupt::free(|cs| {
        *USB_CONSOLE.borrow(cs).borrow_mut() = Some(UsbConsole {
            dev,
            serial,
            rx_ring: [0; 64],
            rx_head: 0,
            rx_tail: 0,
        });
    });

    // SAFETY: single-byte NVIC IPR write to IRQ 20 before enabling the line.
    unsafe { core::ptr::write_volatile((NVIC_IPR_BASE + USB_IRQ) as *mut u8, 0x80) };
    regs::w32(NVIC_ICPR0, 1 << USB_IRQ);
    regs::w32(NVIC_ISER0, 1 << USB_IRQ);

    regs::set(GPIOA, PA10_DP_PULLUP);
}

/// Low-priority USB interrupt handler (`USB_LP_CAN1_RX0`, IRQ 20).
pub fn isr() {
    interrupt::free(|cs| {
        let mut guard = USB_CONSOLE.borrow(cs).borrow_mut();
        let Some(c) = guard.as_mut() else { return };
        if !c.dev.poll(&mut [&mut c.serial]) {
            return;
        }
        let mut chunk = [0u8; 32];
        while let Ok(n) = c.serial.read(&mut chunk) {
            if n == 0 {
                break;
            }
            for &b in &chunk[..n] {
                c.push_rx(b);
            }
        }
    });
}

/// Queue one diagnostic byte if a host terminal holds DTR (never blocks the main loop).
pub fn putc(ch: u8) {
    interrupt::free(|cs| {
        let mut guard = USB_CONSOLE.borrow(cs).borrow_mut();
        let Some(c) = guard.as_mut() else { return };
        if c.serial.dtr() {
            let _ = c.serial.write(core::slice::from_ref(&ch));
        }
    });
}

/// Non-blocking read of one byte from the USB CDC console.
pub fn getc() -> Option<u8> {
    interrupt::free(|cs| {
        let mut guard = USB_CONSOLE.borrow(cs).borrow_mut();
        guard.as_mut().and_then(UsbConsole::pop_rx)
    })
}
