#!/usr/bin/env python3
"""Convert an XO-safe cave binary + ELF into a C header and verify 0 (%rip) reads and 0 relocs."""

import argparse
import os
import struct
import subprocess
import sys


def find_symbol(nm_bin: str, elf_path: str, symbol: str) -> int:
    out = subprocess.check_output([nm_bin, "--defined-only", elf_path], text=True)
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[2] == symbol:
            return int(parts[0], 16)
    raise RuntimeError(f"Symbol '{symbol}' not found in {elf_path}")


def verify_no_rip_reads(elf_path: str) -> None:
    dis = subprocess.check_output(["llvm-objdump", "-d", "-j", ".cave", elf_path], text=True)
    bad = [line.strip() for line in dis.splitlines() if "(%rip)" in line]
    if bad:
        raise RuntimeError(
            "XO_VIOLATION risk! Found RIP-relative data access in .cave:\n" + "\n".join(bad)
        )


def verify_no_relocations(elf_path: str) -> None:
    out = subprocess.check_output(["readelf", "-rW", elf_path], text=True, env={**os.environ, "LC_ALL": "C"})
    if "no relocations" not in out.lower():
        raise RuntimeError(f"Found unexpected relocations in {elf_path}:\n{out}")


def find_unique_u64(data: bytes, value: int, label: str, start: int = 0) -> int:
    needle = struct.pack("<Q", value)
    off = data.find(needle, start)
    if off < 0:
        raise RuntimeError(f"{label} (0x{value:016x}) not found in cave binary")
    if data.find(needle, off + 1) >= 0:
        raise RuntimeError(f"Duplicate {label} (0x{value:016x}) found in cave binary")
    return off


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--nm", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--prefix", required=True)
    ap.add_argument("--array", required=True)
    ap.add_argument("--entry", required=True)
    ap.add_argument("--ui-entry", default="")
    ap.add_argument("--script-entry", default="")
    ap.add_argument("--sentinel", required=True)
    ap.add_argument("--hdr-sentinel", default="")
    args = ap.parse_args()

    verify_no_rip_reads(args.elf)
    verify_no_relocations(args.elf)

    with open(args.bin, "rb") as f:
        data = f.read()

    hook_off = find_symbol(args.nm, args.elf, args.entry)
    ui_hook_off = find_symbol(args.nm, args.elf, args.ui_entry) if args.ui_entry else None
    script_hook_off = find_symbol(args.nm, args.elf, args.script_entry) if args.script_entry else None
    sentinel_val = int(args.sentinel, 0)
    imm_off = find_unique_u64(data, sentinel_val, "sentinel", start=hook_off)

    hdr_imm_off = None
    if args.hdr_sentinel:
        hdr_val = int(args.hdr_sentinel, 0)
        hdr_imm_off = find_unique_u64(data, hdr_val, "hdr_sentinel", start=0)
        if hdr_imm_off != 8:
            raise RuntimeError(f"Expected hdr shared_addr at +0x08, got +0x{hdr_imm_off:x}")

    guard = f"{args.prefix}_BLOB_H"
    lines = [
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        f"#define {args.prefix}_BLOB_SIZE {len(data)}u",
        f"#define {args.prefix}_PAD_HOOK_OFF UINT64_C(0x{hook_off:x})",
    ]
    if ui_hook_off is not None:
        lines.append(f"#define {args.prefix}_UI_HOOK_OFF UINT64_C(0x{ui_hook_off:x})")
    if script_hook_off is not None:
        lines.append(f"#define {args.prefix}_SCRIPT_HOOK_OFF UINT64_C(0x{script_hook_off:x})")
    lines.append(f"#define {args.prefix}_SHARED_IMM_OFF {imm_off}u")
    if hdr_imm_off is not None:
        lines.append(f"#define {args.prefix}_HDR_SHARED_OFF {hdr_imm_off}u")
    lines.extend(["", f"static const uint8_t {args.array}[{len(data)}] = {{"])
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in data[i : i + 16])
        lines.append(f"    {chunk},")
    lines.extend(["};", "", "#endif", ""])

    with open(args.out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print(
        f"Generated XO-safe {args.out}: {len(data)} bytes, "
        f"{args.entry} @ +0x{hook_off:x}, shared_imm @ +0x{imm_off:x}, 0 RIP reads, 0 relocs"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
