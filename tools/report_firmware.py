#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Report linked memory use and compiler-reported stack frames."""

import argparse
from pathlib import Path
import subprocess


def command(*args):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE, text=True).stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--elf", required=True, type=Path)
    parser.add_argument("--size", required=True)
    parser.add_argument("--nm", required=True)
    parser.add_argument("--stack-dir", required=True, type=Path)
    parser.add_argument("--lto", action="store_true")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--target", default="STM32F072xB / Cortex-M0 / integer-only RC core")
    args = parser.parse_args()

    sizes = command(args.size, "--format=berkeley", args.elf).splitlines()[1].split()
    text, data, bss = map(int, sizes[:3])
    symbols = {}
    symbol_output = command(
        args.nm, "--defined-only", "--extern-only", "--format=posix", args.elf
    )
    for line in symbol_output.splitlines():
        name, _, value, *_ = line.split()
        symbols[name] = int(value, 16)
    flash = text + data
    ccm = symbols.get("__ccm_bss_end", 0) - symbols.get("__ccm_bss_start", 0)
    ccm_limit = symbols.get("__ccm_size", 0)
    ram = data + bss - ccm
    stack = symbols["__stack_size"]
    flash_limit = symbols["__flash_size"]
    ram_limit = symbols["__ram_size"]
    if flash > flash_limit or ram + stack > ram_limit or ccm > ccm_limit:
        raise ValueError("Firmware exceeds the flash/RAM budget")

    frames = []
    stack_files = args.stack_dir.rglob("*.ltrans*.su" if args.lto else "*.su")
    for path in sorted(stack_files):
        if not args.lto and ".ltrans" in path.name:
            continue
        for line in path.read_text().splitlines():
            name, size, kind = line.rsplit("\t", 2)
            frames.append((int(size), kind, name))
    if not frames:
        raise ValueError("No compiler stack-usage records found")

    lines = [
        args.target,
        f"Flash (.text + .data): {flash} / {flash_limit} bytes",
        f"Static RAM (.data + .bss): {ram} / {ram_limit} bytes",
        f"Reserved stack: {stack} bytes",
        f"RAM remaining after static data and stack: {ram_limit - ram - stack} bytes",
    ]
    if ccm_limit:
        lines.append(f"CCM RAM (.ccm_bss): {ccm} / {ccm_limit} bytes (CPU only)")
    lines += [
        "",
        "Largest compiler-reported stack frames:",
    ]
    for size, kind, name in sorted(frames, reverse=True)[:8]:
        lines.append(f"  {size} bytes ({kind}): {name}")
    lines += [
        "",
        "Stack frames are not a worst-case call-chain bound.",
        "Library frames, exception entry and hardware measurements are not included.",
    ]
    report = "\n".join(lines) + "\n"
    args.output.write_text(report)
    print(report, end="")


if __name__ == "__main__":
    main()
