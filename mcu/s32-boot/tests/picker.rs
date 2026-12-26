// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
use s32_boot::archive::Mode3;
use s32_boot::picker::{Pick, Picker, PICK_STOCK_HOLD_MS, PICK_WAIT_MS};

fn run<F: Fn(u32) -> bool>(down: F, max_ms: u32) -> (Option<Mode3>, u32, Option<Mode3>) {
    let mut p = Picker::new(0);
    for t in 0..=max_ms {
        let led_before = p.led();
        match p.poll(t, down(t)) {
            Pick::Continue => {}
            Pick::Chosen(m) => return (Some(m), t, p.led()),
        }
        if t == max_ms {
            return (None, t, led_before);
        }
    }
    unreachable!()
}

#[test]
fn no_press_picks_soundgrid_after_wait() {
    let (mode, t, led) = run(|_| false, 1500);
    assert_eq!(mode, Some(Mode3::SoundGrid));
    assert_eq!(t, PICK_WAIT_MS);
    assert_eq!(led, Some(Mode3::SoundGrid));
}

#[test]
fn short_press_picks_aoip_and_led_shows_it() {
    // Press at 500 ms, release at 700 ms.
    let (mode, t, led) = run(|t| (500..700).contains(&t), 2000);
    assert_eq!(mode, Some(Mode3::Aoip));
    assert_eq!(t, 700);
    assert_eq!(led, Some(Mode3::Aoip));

    // LED must show AoIP after the 50 ms debounce and never Stock.
    let mut p = Picker::new(0);
    for t in 0..=700u32 {
        p.poll(t, (500..700).contains(&t));
        if t < 550 {
            assert_eq!(p.led(), None, "t={t}");
        } else {
            assert_eq!(p.led(), Some(Mode3::Aoip), "t={t}");
        }
    }
}

#[test]
fn hold_from_power_on_picks_stock() {
    let (mode, t, led) = run(|t| t < 1500, 2500);
    assert_eq!(mode, Some(Mode3::Stock));
    assert_eq!(t, 1500);
    assert_eq!(led, Some(Mode3::Stock));

    let mut p = Picker::new(0);
    for t in 0..=1500u32 {
        p.poll(t, t < 1500);
        // Press accepted at 50 ms; Stock shown at 50 + 1000 ms.
        if t < 50 {
            assert_eq!(p.led(), None, "t={t}");
        } else if t < 1050 {
            assert_eq!(p.led(), Some(Mode3::Aoip), "t={t}");
        } else {
            assert_eq!(p.led(), Some(Mode3::Stock), "t={t}");
        }
    }
    assert_eq!(1050, 50 + PICK_STOCK_HOLD_MS);
}

#[test]
fn short_glitch_is_ignored() {
    // 20 ms press at 400 ms (below the 50 ms debounce).
    let (mode, t, _) = run(|t| (400..420).contains(&t), 1500);
    assert_eq!(mode, Some(Mode3::SoundGrid));
    assert_eq!(t, PICK_WAIT_MS);
}

#[test]
fn press_near_deadline_still_selects_aoip() {
    // Down at 990 ms, released at 1190 ms.
    let (mode, t, _) = run(|t| (990..1190).contains(&t), 2000);
    assert_eq!(mode, Some(Mode3::Aoip));
    assert_eq!(t, 1190);
}

#[test]
fn long_hold_and_release_picks_stock() {
    let (mode, t, _) = run(|t| (300..2500).contains(&t), 3000);
    assert_eq!(mode, Some(Mode3::Stock));
    assert_eq!(t, 2500);
}
