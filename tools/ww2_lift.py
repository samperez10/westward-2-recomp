#!/usr/bin/env python3
"""Westward II: Heroes of the Frontier (2008, Sandlot, Torque) static lifter driver.

Plain 4-section MSVC PE32, no packer, no SecuROM. Drives tools/lift.py.

Seeding policy (see docs/plan.md):
  required  - OEP, TLS callbacks, MSVC RTTI vtables, _initterm / function-pointer
              tables in .rdata and .data
  optional  - 16-byte 0xCC-padded candidate entries in .text
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS_DIR))

import pefile
from capstone import CS_ARCH_X86, CS_MODE_32, Cs
from lift import lift_module

EXPECTED_SHA256 = "b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16"
DEFAULT_TUS = 16

_GOOD_START_MNEMS = {
    "push", "mov", "sub", "lea", "xor", "cmp", "test", "fld", "movzx", "movsx",
    "jmp", "call", "ret", "retn", "and", "or", "inc", "dec", "add", "fldz",
    "fld1", "fild", "nop",
}
_BAD_BODY_MNEMS = {
    "int3", "hlt", "in", "out", "insb", "outsb", "iret", "iretd", "cli", "sti",
    "arpl", "bound", "aam", "aad", "daa", "das", "aaa", "aas", "into", "les",
    "lds", "salc", "icebp", "ud2",
}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _exec_ranges(pe: pefile.PE) -> list[tuple[int, int]]:
    base = pe.OPTIONAL_HEADER.ImageBase
    out = []
    for s in pe.sections:
        name = s.Name.rstrip(b"\x00")
        if (s.Characteristics & 0x20000020) or name.startswith(b".text"):
            out.append((base + s.VirtualAddress, base + s.VirtualAddress + s.Misc_VirtualSize))
    return out


def collect_rtti_vtable_targets(pe: pefile.PE) -> set[int]:
    """Function pointers inside MSVC RTTI vtables (TypeDescriptor -> COL -> entries)."""
    base = pe.OPTIONAL_HEADER.ImageBase
    exec_ranges = _exec_ranges(pe)

    def is_exec(va: int) -> bool:
        return any(lo <= va < hi for lo, hi in exec_ranges)

    rdata = next((s for s in pe.sections if s.Name.rstrip(b"\x00") == b".rdata"), None)
    data = next((s for s in pe.sections if s.Name.rstrip(b"\x00") == b".data"), None)
    if not rdata or not data:
        return set()

    r_va = base + rdata.VirtualAddress
    r_buf = rdata.get_data()[: rdata.Misc_VirtualSize]
    d_va = base + data.VirtualAddress
    d_buf = data.get_data()[: data.Misc_VirtualSize]

    td_vas = {d_va + off - 8 for off in range(0, max(0, len(d_buf) - 8))
              if d_buf[off:off + 4] in (b".?AV", b".?AU")}

    col_vas: set[int] = set()
    for off in range(0, max(0, len(r_buf) - 20), 4):
        try:
            sig, offset, _cd, p_td, _p_cd = struct.unpack_from("<IIIII", r_buf, off)
        except struct.error:
            break
        if sig == 0 and offset < 0x1000 and p_td in td_vas:
            col_vas.add(r_va + off)

    targets: set[int] = set()
    for off in range(0, max(0, len(r_buf) - 8), 4):
        if struct.unpack_from("<I", r_buf, off)[0] in col_vas:
            p = off + 4
            while p <= len(r_buf) - 4:
                fn = struct.unpack_from("<I", r_buf, p)[0]
                if not is_exec(fn):
                    break
                targets.add(fn)
                p += 4
    return targets


def collect_pointer_tables(pe: pefile.PE, min_run: int = 3, max_entries: int = 20000) -> set[int]:
    """Runs of absolute code pointers in .rdata/.data: _initterm arrays, vtables, dispatch tables."""
    base = pe.OPTIONAL_HEADER.ImageBase
    exec_ranges = _exec_ranges(pe)

    def is_exec(va: int) -> bool:
        return any(lo <= va < hi for lo, hi in exec_ranges)

    found: set[int] = set()
    for s in pe.sections:
        name = s.Name.rstrip(b"\x00")
        if name not in (b".rdata", b".data"):
            continue
        buf = s.get_data()[: s.Misc_VirtualSize]
        run: list[int] = []
        for off in range(0, max(0, len(buf) - 4), 4):
            val = struct.unpack_from("<I", buf, off)[0]
            if is_exec(val):
                run.append(val)
                continue
            if len(run) >= min_run:
                found.update(run)
                if len(found) > max_entries:
                    return found
            run = []
        if len(run) >= min_run:
            found.update(run)
    return found


def collect_tls_callbacks(pe: pefile.PE) -> set[int]:
    out: set[int] = set()
    try:
        tls = pe.DIRECTORY_ENTRY_TLS.struct
    except Exception:
        return out
    va = tls.AddressOfCallBacks - pe.OPTIONAL_HEADER.ImageBase
    try:
        off = pe.get_offset_from_rva(va)
    except Exception:
        return out
    data = pe.__data__
    for i in range(0, 64 * 4, 4):
        p = off + i
        if p + 4 > len(data):
            break
        cb = struct.unpack_from("<I", data, p)[0]
        if cb == 0:
            break
        out.add(cb)
    return out


def collect_cc_aligned(pe: pefile.PE) -> set[int]:
    """16-byte 0xCC-padded candidate entries in .text. Optional seeds, never required."""
    base = pe.OPTIONAL_HEADER.ImageBase
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    text = next((s for s in pe.sections if s.Name.rstrip(b"\x00") == b".text"), None)
    if not text:
        return set()
    text_lo = base + text.VirtualAddress
    text_hi = text_lo + text.Misc_VirtualSize
    data = text.get_data()[: text.Misc_VirtualSize]
    out: set[int] = set()
    for off in range(16, max(0, len(data) - 16), 16):
        if data[off - 1] != 0xCC:
            continue
        if data[off] in (0xCC, 0x00, 0x90):
            continue
        va = text_lo + off
        insns = list(md.disasm(data[off: off + 64], va))
        if not insns or insns[0].mnemonic not in _GOOD_START_MNEMS:
            continue
        ok = True
        for ins in insns[:12]:
            if ins.mnemonic in _BAD_BODY_MNEMS:
                ok = False
                break
            if ins.mnemonic in ("ret", "retn", "jmp"):
                break
        if ok:
            out.add(va)
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("exe", type=Path)
    ap.add_argument("-o", "--out", type=Path, required=True)
    ap.add_argument("--tus", type=int, default=DEFAULT_TUS)
    ap.add_argument("--expect-sha256", default=EXPECTED_SHA256)
    ap.add_argument("--allow-other-input", action="store_true",
                    help="lift anyway when the hash differs (produces untrustworthy output)")
    ap.add_argument("--skip-cc-sweep", action="store_true")
    ap.add_argument("--no-pointer-tables", action="store_true")
    args = ap.parse_args()

    got = sha256_file(args.exe)
    if got != args.expect_sha256:
        print(f"[ww2_lift] input sha256 {got}", file=sys.stderr)
        print(f"[ww2_lift] expected     {args.expect_sha256}", file=sys.stderr)
        if not args.allow_other_input:
            print("[ww2_lift] refusing to lift a different build "
                  "(pass --allow-other-input to override)", file=sys.stderr)
            return 2

    pe = pefile.PE(str(args.exe))
    base = pe.OPTIONAL_HEADER.ImageBase
    oep = base + pe.OPTIONAL_HEADER.AddressOfEntryPoint
    exec_ranges = _exec_ranges(pe)

    def in_code(va: int) -> bool:
        return any(lo <= va < hi for lo, hi in exec_ranges)

    rtti = collect_rtti_vtable_targets(pe)
    ptr_tables = collect_pointer_tables(pe)
    tls = collect_tls_callbacks(pe)
    # Required seeds must be provably code. Pointer-table hits are a heuristic and
    # go into optional_seeds, where discovery may reject them without failing.
    required = {v for v in ({oep} | rtti | tls) if in_code(v)}
    optional = set() if args.no_pointer_tables else {v for v in ptr_tables if in_code(v)}
    cc = set() if args.skip_cc_sweep else collect_cc_aligned(pe)
    optional |= cc

    print(f"[ww2_lift] oep={oep:#010x} required={len(required)} "
          f"(rtti={len(rtti)} tls={len(tls)}) optional={len(optional)} "
          f"(ptr_tables={len(ptr_tables)} cc={len(cc)})", flush=True)

    try:
        result = lift_module(
            pe, "exe", args.out / "exe", required, {}, args.tus,
            prefix="ww2",
            static_setjmp_va=0,
            static_longjmp_va=0,
            hook_vas=None,
            fn_prefix="",
            optional_seeds=optional,
            securom_peepholes=False,
            allow_missing_seeds=True,
        )
    except RuntimeError as e:
        print(f"[ww2_lift] FAILED: {e}", file=sys.stderr)
        return 1

    header = [
        "#pragma once",
        f"#define WW2_EXE_IMAGE_BASE 0x{result['image_base']:08x}u",
        f"#define WW2_EXE_IMAGE_SIZE 0x{result['image_size']:08x}u",
        f"#define WW2_EXE_ENTRY {result['oep']}u",
    ]
    (args.out / "ww2_images.h").write_text("\n".join(header) + "\n")

    manifest_path = args.out / "exe" / "recomp_manifest.json"
    manifest = json.loads(manifest_path.read_text())
    manifest.update({
        "input_file": args.exe.name,
        "input_size": args.exe.stat().st_size,
        "input_sha256": got,
        "tool": "tools/ww2_lift.py",
        "tool_sha256": sha256_file(Path(__file__)),
        "lifter_sha256": sha256_file(TOOLS_DIR / "lift.py"),
        "securom_peepholes": False,
        "seeds": {"required": len(required), "rtti": len(rtti), "tls": len(tls),
                  "optional": len(optional), "pointer_tables": len(ptr_tables),
                  "cc": len(cc)},
    })
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")

    print(f"[ww2_lift] LIFT OK funcs={result['functions']} insns={result['emitted_instructions']} "
          f"tus={result['tus']} simd={sum(result['simd_emitted'].values())} "
          f"unhandled={sum(result['unhandled_mnemonics'].values())} "
          f"image_bin={result['image_bin_bytes']:,}B", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
