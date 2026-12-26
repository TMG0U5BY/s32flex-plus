#!/bin/bash
# Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
# Flash the prebuilt S32flex firmware into a Behringer S32 over its stock
# USB-HID bootloader. The bootloader cannot be overwritten.
#
# Put the box in bootloader mode first: plug in USB, THEN apply power.
# Usage: ./flash.sh [list|install|fpga|mcu|start]
#   list     show the bootloader device (USB 1397:00f7)
#   install  write the FPGA bitstream and the MCU image, then start the box
#   fpga     write only the FPGA bitstream
#   mcu      write only the MCU image
#   start    leave the bootloader and start the box
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
PY="${PYTHON:-python3}"
FLASH="$ROOT/tools/s32flash.py"
FPGA="$ROOT/prebuilt/s32flex_fpga.bit"
MCU="$ROOT/prebuilt/s32flex_mcubin.bin"

need_hid() {
  # Linux uses hidraw and needs no Python package.
  case "$(uname -s)" in Linux) return ;; esac
  "$PY" -c 'import hid' 2>/dev/null || {
    echo "Python module 'hid' is missing. Run: $PY -m pip install hidapi" >&2
    exit 1
  }
}

verify() {
  "$PY" - "$ROOT/prebuilt" <<'EOF'
import hashlib, pathlib, sys
d = pathlib.Path(sys.argv[1])
ok = True
for line in (d / "SHA256SUMS").read_text().splitlines():
    if not line.strip():
        continue
    want, name = line.split()
    got = hashlib.sha256((d / name).read_bytes()).hexdigest()
    if got != want:
        print(f"BAD  {name}: {got} != {want}")
        ok = False
print("image checksums OK" if ok else "image checksum mismatch - do not flash")
sys.exit(0 if ok else 1)
EOF
}

case "${1:-}" in
  list)    need_hid; "$PY" "$FLASH" list ;;
  install) need_hid; verify ; \
           "$PY" "$FLASH" fpga "$FPGA" --no-go ; \
           "$PY" "$FLASH" flash "$MCU" ;;
  fpga)    need_hid; verify ; "$PY" "$FLASH" fpga "$FPGA" --no-go ;;
  mcu)     need_hid; verify ; "$PY" "$FLASH" flash "$MCU" ;;
  start)   need_hid; "$PY" "$FLASH" start ;;
  *) echo "usage: $0 [list|install|fpga|mcu|start]"; exit 1 ;;
esac
