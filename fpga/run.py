# Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
import hashlib
import json
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent
BUILD = ROOT / "build"
BUILD.mkdir(exist_ok=True)


def run(cmd, log_path=None):
    print("+", " ".join(cmd), flush=True)
    p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    out = (p.stdout or "") + (p.stderr or "")
    if log_path is not None:
        log_path.write_text(out, encoding="utf-8")
    if p.returncode != 0:
        print(out)
        raise SystemExit(p.returncode)
    return out


def sim():
    vvp_out = BUILD / "tb_integrated.vvp"
    run(
        [
            "iverilog",
            "-g2012",
            "-Irtl",
            "-o",
            str(vvp_out),
            "rtl/pll.v",
            "rtl/clock.sv",
            "rtl/audio.sv",
            "rtl/digital.sv",
            "rtl/tx.sv",
            "rtl/rx.sv",
            "rtl/top.sv",
            "tb/tb_integrated.sv",
        ],
        BUILD / "sim_compile.log",
    )
    out = run(["vvp", str(vvp_out)], BUILD / "simulation.log")
    print(out)
    assert "ALL 10 INTEGRATED FPGA TESTS PASSED" in out, "Simulation did not pass"


def synth():
    run(["yosys", "-s", "synth.txt"], BUILD / "yosys.log")
    # Resolve CLKNET alias in LPF (matching nextpnr net name for clk_50MHz)
    top_json = json.loads((BUILD / "top.json").read_text(encoding="utf-8"))
    lpf_raw = (ROOT / "board.txt").read_text(encoding="utf-8")
    # Locate the net connected to clocks.CLKOS (50 MHz)
    clk50_net = "clocks.clkout1"
    resolved = re.sub(r'CLKNET\s+"[^"]+"', f'CLKNET "{clk50_net}"', lpf_raw)
    resolved += f'\nFREQUENCY NET "{clk50_net}" 50.000000 MHz ;\n'
    (BUILD / "resolved.lpf").write_text(resolved, encoding="utf-8")

    # Run nextpnr-ecp5 with router2 (proven clean on LFE5U-25F)
    run(
        [
            "nextpnr-ecp5",
            "--25k",
            "--package",
            "CABGA381",
            "--speed",
            "8",
            "--freq",
            "50",
            "--seed",
            "1",
            "--router",
            "router2",
            "--json",
            "build/top.json",
            "--lpf",
            "build/resolved.lpf",
            "--textcfg",
            "build/top.config",
            "--report",
            "build/timing.json",
        ],
        BUILD / "route.log",
    )

    run(["ecppack", "--compress", "build/top.config", "build/top.bit"], BUILD / "pack.log")

    # Parse summary
    route_log = (BUILD / "route.log").read_text(encoding="utf-8")
    timing = json.loads((BUILD / "timing.json").read_text(encoding="utf-8"))
    bit_bytes = (BUILD / "top.bit").read_bytes()
    bit_sha = hashlib.sha256(bit_bytes).hexdigest()

    lines = []
    for key in [
        "TRELLIS_COMB",
        "TRELLIS_FF",
        "DP16KD",
        "MULT18X18D",
        "TRELLIS_IO",
        "SIOLOGIC",
        "EHXPLLL",
        "DCCA",
    ]:
        m = re.search(rf"Info:\s+{key}:\s+(\d+)/\s*(\d+)\s+(\d+)%", route_log)
        if m:
            lines.append(f"{key}: {m.group(1)}/{m.group(2)} ({m.group(3)}%)")
    for clk_name, info in timing.get("fmax", {}).items():
        tgt = info["constraint"]
        ach = info["achieved"]
        slack = (1000.0 / tgt) - (1000.0 / ach) if tgt > 0 and ach > 0 else 0.0
        lines.append(f"CLK {clk_name}: target={tgt:.3f} MHz achieved={ach:.3f} MHz slack={slack:+.3f} ns")
    lines.append(f"compressed_bitstream={len(bit_bytes)} bytes (limit 582000 B, remaining={582000 - len(bit_bytes)} B)")
    lines.append(f"top.bit sha256={bit_sha}")
    summary = "\n".join(lines) + "\n"
    (BUILD / "summary.txt").write_text(summary, encoding="utf-8")
    print("\n=== FPGA INTEGRATED SUMMARY ===")
    print(summary)


if __name__ == "__main__":
    mode = sys.argv[1] if len(sys.argv) > 1 else "all"
    if mode in ("all", "sim"):
        sim()
    if mode in ("all", "synth"):
        synth()
