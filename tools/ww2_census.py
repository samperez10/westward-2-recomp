#!/usr/bin/env python3
"""Binary census for Westward II: static imports, dynamic GL/AL imports, DSO header.

Writes work/static_imports.json, work/dynamic_imports.json, work/torque_dso_info.txt.
Gate 2 item 3: know the exact GL/OpenAL surface before writing a single shim.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
import zipfile
from pathlib import Path

import pefile

EXPECTED_SHA256 = "b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16"
SHIPPED_DLLS = ("opengl2d3d.dll", "glu2d3d.dll", "OpenAL32.dll")
API_RE = re.compile(rb"^(?:gl|wgl|glu|al|alc|alut)[A-Z][A-Za-z0-9_]{2,}$")


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def dll_exports(path: Path) -> set[str]:
    pe = pefile.PE(str(path))
    return {e.name.decode("latin1", "replace") for e in pe.DIRECTORY_ENTRY_EXPORT.symbols if e.name}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--retail-dir", type=Path, help="install dir, for container/DSO inspection")
    ap.add_argument("--out", type=Path, default=Path("work"))
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    got = sha256_file(args.exe)
    if got != EXPECTED_SHA256:
        print(f"sha256 mismatch: {got}", file=sys.stderr)
        return 2

    pe = pefile.PE(str(args.exe))
    static = {}
    for entry in pe.DIRECTORY_ENTRY_IMPORT:
        static[entry.dll.decode()] = sorted(
            (i.name.decode() if i.name else f"ord{i.ordinal}") for i in entry.imports)
    (args.out / "static_imports.json").write_text(json.dumps(
        {"dlls": static, "total": sum(len(v) for v in static.values())}, indent=2) + "\n")
    print(f"static imports: {sum(len(v) for v in static.values())} across {len(static)} DLLs")

    strings = {m.group(0).decode("latin1") for m in re.finditer(rb"[\x20-\x7e]{3,64}", pe.__data__)
               if API_RE.match(m.group(0))}
    gl = sorted(s for s in strings if s.startswith(("gl_", "wgl", "glu")) or s.startswith("gl"))
    al = sorted(s for s in strings if s.startswith(("al", "alc")) and not s.startswith("gl"))

    exports = {}
    if args.retail_dir:
        for dll in SHIPPED_DLLS:
            p = args.retail_dir / dll
            if p.is_file():
                exports[dll] = dll_exports(p)

    shipped = {n for names in exports.values() for n in names}
    missing = sorted(s for s in (gl + al) if s not in shipped and f"_{s}@" not in "".join(shipped))

    dyn = {"gl": gl, "al": al, "counts": {"gl": len(gl), "al": len(al)},
           "dll_exports": {k: len(v) for k, v in exports.items()},
           "not_in_shipped_dlls": missing}
    (args.out / "dynamic_imports.json").write_text(json.dumps(dyn, indent=2) + "\n")
    print(f"dynamic: {len(gl)} GL, {len(al)} OpenAL names; "
          f"{len(missing)} not found in shipped DLL exports")

    info = ["Westward II container / DSO probe", ""]
    if args.retail_dir:
        for name in ("assets.ww2", "common.ww2"):
            p = args.retail_dir / name
            if p.is_file():
                with zipfile.ZipFile(p) as z:
                    info.append(f"{name}: ZIP, {len(z.infolist())} entries")
                    for n in z.namelist():
                        if n.endswith(".dso"):
                            head = z.read(n)[:16]
                            info.append(f"  first dso: {n}")
                            info.append(f"  header bytes: {head.hex()}")
                            info.append(f"  version field: {int.from_bytes(head[:4], 'little')}")
                            break
        data = args.retail_dir / "Westward2_00.data"
        if data.is_file():
            head = data.read_bytes()[:8]
            info.append(f"Westward2_00.data magic={head[:4].hex()} classes={int.from_bytes(head[4:8], 'little')}")
    (args.out / "torque_dso_info.txt").write_text("\n".join(info) + "\n")
    print("\n".join(info[1:]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
