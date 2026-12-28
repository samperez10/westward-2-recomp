#!/usr/bin/env python3
"""Validate a Westward II retail install against the build this port targets.

Fails closed. A different release has different code addresses, so a lift from
the wrong binary produces plausible-looking C that is actually broken.

Usage:
    python3 tools/verify_assets.py --dir "/path/to/Westward II - Heroes of the Frontier"
    python3 tools/verify_assets.py --dir ... --json manifest.json
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

REQUIRED = {
    "Westward_II.exe": (5_029_888,
        "b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16"),
    "assets.ww2": (35_789_524,
        "3cd3af130f114e0e69c642f7c0688bc738efdc048dff8054fe2bb79b9335038e"),
    "common.ww2": (532_847,
        "da8cfbe7c47c32539fc1cff5317f286e528620cec3eb35d755e5eb8647cc5000"),
    "Westward2_00.data": (365_964,
        "82b57d3cc7f98545f261a26dc84090a1e657e1af048442d8defc47babda09a4d"),
    "main.cs": (9_212,
        "64d19c7ae6bb064921edc06a49f415ca7dfcb3ddb853e033ec594b796297a28a"),
}

OPTIONAL = {
    "GDF.dll": 441_584,
    "opengl2d3d.dll": 274_432,
    "glu2d3d.dll": 90_112,
    "OpenAL32.dll": 86_016,
    "unicows.dll": 258_352,
}


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", required=True, type=Path, help="retail install directory")
    ap.add_argument("--json", type=Path, help="write a manifest here")
    args = ap.parse_args()

    if not args.dir.is_dir():
        print(f"not a directory: {args.dir}", file=sys.stderr)
        return 1

    manifest: dict = {"dir": str(args.dir.resolve()), "files": {}, "ok": True}
    print(f"{'file':22s} {'size':>11s}  status")
    print("-" * 52)

    for name, (size, digest) in REQUIRED.items():
        path = args.dir / name
        entry = {"expected_size": size, "expected_sha256": digest}
        if not path.is_file():
            print(f"{name:22s} {'-':>11s}  MISSING")
            entry["status"] = "missing"
            manifest["ok"] = False
        else:
            got_size = path.stat().st_size
            got_hash = sha256(path)
            entry.update(actual_size=got_size, actual_sha256=got_hash)
            if got_size != size or got_hash != digest:
                print(f"{name:22s} {got_size:>11,}  MISMATCH (not the supported build)")
                entry["status"] = "mismatch"
                manifest["ok"] = False
            else:
                print(f"{name:22s} {got_size:>11,}  ok")
                entry["status"] = "ok"
        manifest["files"][name] = entry

    for name, size in OPTIONAL.items():
        path = args.dir / name
        if path.is_file():
            got = path.stat().st_size
            print(f"{name:22s} {got:>11,}  {'ok' if got == size else 'size differs'}")
            manifest["files"][name] = {"actual_size": got, "expected_size": size,
                                       "status": "ok" if got == size else "size_differs"}
        else:
            print(f"{name:22s} {'-':>11s}  missing (optional)")

    print("-" * 52)
    print("SUPPORTED BUILD" if manifest["ok"] else "NOT THE SUPPORTED BUILD")
    if args.json:
        args.json.write_text(json.dumps(manifest, indent=2) + "\n")
        print(f"manifest written to {args.json}")
    return 0 if manifest["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
