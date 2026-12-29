#!/usr/bin/env python3
"""Pre-Flight Static Completeness Audit (Gates 1-5) for westward-2-recomp."""
from __future__ import annotations

import json
import re
import struct
import sys
from pathlib import Path

EXPECTED_SHA256 = "b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16"
NORETURN_APIS = ("ExitProcess", "TerminateProcess", "ExitThread", "FatalExit", "CorExitProcess")
REQUIRED_DYNAMIC_PROBES = (
    "CorExitProcess",
    "GetActiveWindow",
    "GetLastActivePopup",
    "GetProcessWindowStation",
    "GetUserObjectInformationA",
    "MessageBoxW",
    "EncodePointer",
    "DecodePointer",
    "FlsAlloc",
    "FlsGetValue",
    "FlsSetValue",
    "FlsFree",
)


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: audit_lift.py <generated/exe/recomp_manifest.json> <runtime_dir>", file=sys.stderr)
        return 2

    manifest_path = Path(sys.argv[1])
    runtime_dir = Path(sys.argv[2])
    gen_exe = manifest_path.parent
    errors: list[str] = []

    manifest = json.loads(manifest_path.read_text())

    # Gate 5: Input SHA-256 & image.bin integrity
    sha = manifest.get("input_sha256", "")
    if sha != EXPECTED_SHA256:
        errors.append(f"Gate 5: input_sha256 mismatch: {sha} != {EXPECTED_SHA256}")
    img_path = gen_exe / "image.bin"
    if not img_path.is_file():
        errors.append(f"Gate 5: missing {img_path}")
    else:
        raw = img_path.read_bytes()
        magic, base, sz_img, nsec = struct.unpack_from("<4sIII", raw, 0)
        if magic != b"WWIM" or base != 0x400000 or nsec < 5:
            errors.append(f"Gate 5: malformed image.bin magic={magic!r} base={base:#x} nsec={nsec}")
        else:
            rva0 = struct.unpack_from("<I", raw, 16)[0]
            if rva0 != 0:
                errors.append(f"Gate 5: PE header section missing (sec[0].rva={rva0:#x})")

    # Gate 3: 0 unhandled mnemonics & 0 non-int3 recomp_unimplemented
    unhandled = sum(manifest.get("unhandled_mnemonics", {}).values())
    if unhandled != 0:
        errors.append(f"Gate 3: {unhandled} unhandled mnemonics")
    bad_unimpl = 0
    for cfile in sorted(gen_exe.glob("recomp_*.c")):
        txt = cfile.read_text(errors="ignore")
        for m in re.finditer(r'recomp_unimplemented\([^;]+;', txt):
            if '"int3"' not in m.group(0):
                bad_unimpl += 1
    if bad_unimpl != 0:
        errors.append(f"Gate 3: {bad_unimpl} non-int3 recomp_unimplemented() sites in lifted C")

    # Gather all runtime C sources
    rt_text = "\n".join(p.read_text(errors="ignore") for p in sorted(runtime_dir.glob("*.c")))

    # Gate 1: 100% static import coverage + noreturn unwind audit
    imports_c = (gen_exe / "recomp_imports.c").read_text()
    static_syms = sorted(set(re.findall(r'recomp_import_call\([^,]+,\s*[^,]+,\s*"([^"]+)",\s*"([^"]+)"\)', imports_c)))
    missing_static = [f"{dll}!{sym}" for dll, sym in static_syms if f'"{sym}"' not in rt_text]
    if missing_static:
        errors.append(f"Gate 1: {len(missing_static)} unimplemented static imports: {missing_static[:10]}")

    for api in NORETURN_APIS:
        if f'"{api}"' not in rt_text:
            errors.append(f"Gate 1: missing noreturn API handler '{api}'")
    if "ww2_exit_unwind(" not in rt_text or "longjmp(p->exit_jb, 1)" not in rt_text:
        errors.append("Gate 1: noreturn APIs must unwind via ww2_exit_unwind / longjmp(p->exit_jb, 1)")

    # Gate 2: Dynamic CRT/Win32 probes audit
    missing_dyn = [sym for sym in REQUIRED_DYNAMIC_PROBES if f'"{sym}"' not in rt_text]
    if missing_dyn:
        errors.append(f"Gate 2: missing dynamic CRT/Win32 probes: {missing_dyn}")

    # Gate 4: Seed counts sanity
    funcs = manifest.get("functions", 0)
    insns = manifest.get("emitted_instructions", 0)
    if funcs < 40000 or insns < 1200000:
        errors.append(f"Gate 4: unexpectedly low lift coverage (funcs={funcs}, insns={insns})")

    if errors:
        for e in errors:
            print(f"[AUDIT FAIL] {e}", file=sys.stderr)
        return 1

    print(
        f"[AUDIT PASS] funcs={funcs} insns={insns} static_imports={len(static_syms)}/{len(static_syms)} "
        f"unhandled=0 non_int3_traps=0 dynamic_probes={len(REQUIRED_DYNAMIC_PROBES)}/{len(REQUIRED_DYNAMIC_PROBES)} "
        f"sha256={sha[:16]}..."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
