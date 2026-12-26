#!/usr/bin/env python3
# Copyright (c) 2026 S32 AoIP port contributors
"""Prepare and check the S32 Phase 1 top-level simulation."""
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'third_party/atsb-aoip/sim'))
from frames import play, udp  # noqa: E402


def prepare(d):
    d = Path(d)
    d.mkdir(parents=True, exist_ok=True)
    # UDP frame at 10 ms (1,000,000 cycles of 10 ns), 60 bytes + 4 FCS = 64.
    frame = udp(4440, bytes(range(60 - 42)))  # 8-byte UDP header + 18-byte payload = 60 bytes
    assert len(frame) == 60
    play(str(d / 'frames.hex'), [(1_000_000, frame, 0)])
    # eth_rxq stores frame bytes without the FCS, in little-endian words.
    words = []
    for i in range(0, len(frame), 4):
        w = frame[i] | frame[i + 1] << 8 | frame[i + 2] << 16 | frame[i + 3] << 24
        words.append(f'{(w & 0xffffffff):08x}')
    (d / 'frame_words.hex').write_text('\n'.join(words) + '\n')
    (d / 'sent.txt').unlink(missing_ok=True)


def run(d):
    log = Path(d) / 'vvp.log'
    p = subprocess.run(['vvp', '-n', 'tb.vvp'], cwd=d, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True)
    log.write_text(p.stdout)
    print(p.stdout, end='')
    if p.returncode != 0:
        raise SystemExit(p.returncode)
    for line in p.stdout.splitlines():
        if line.startswith('FAIL'):
            raise SystemExit('top-level simulation reported a failure')
    if 'PASS: S32 top safe/reset/SPI/clock/RX/TX/abort checks' not in p.stdout:
        raise SystemExit('top-level simulation did not print PASS')

    def expected(words, length):
        raw = b''.join(w.to_bytes(4, 'little') for w in words)[:length]
        raw += b'\0' * max(0, 60 - len(raw))
        crc = zlib.crc32(raw) & 0xffffffff
        return raw + crc.to_bytes(4, 'little')

    lines = [x for x in (Path(d) / 'sent.txt').read_text().splitlines() if x.strip()]
    if len(lines) != 4:
        raise SystemExit(f'TX capture: expected 4 frames, got {len(lines)}')
    frames = []
    for line in lines:
        parts = line.split()
        if len(parts) != 3:
            raise SystemExit(f'TX capture: bad line {line!r}')
        frames.append(bytes.fromhex(parts[2]))
    want = [
        expected([(0x55aa55aa ^ i) & 0xffffffff for i in range(16)], 60),
        expected([(0x11223344 ^ i) & 0xffffffff for i in range(10)], 37),
        expected([(0x13579bdf ^ i) & 0xffffffff for i in range(32)], 128),
        expected([0xdeadbeef], 4),
    ]
    for n, (got, exp) in enumerate(zip(frames, want), 1):
        if got != exp:
            raise SystemExit(f'TX capture frame {n}: got {got.hex()} want {exp.hex()}')
    print('OK S32 top-level safe state, registers, clocks, RX, TX frames/FCS, SPI aborts')


if __name__ == '__main__':
    what, folder = sys.argv[1:3]
    {'prepare': prepare, 'run': run}[what](folder)
