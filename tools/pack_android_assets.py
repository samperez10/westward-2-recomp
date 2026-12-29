#!/usr/bin/env python3
"""Pack Westward II retail data files, optional 6 free Sandbox levels, and lifted image.bin into Android APK assets."""
from __future__ import annotations

import argparse
import io
import shutil
import zipfile
from pathlib import Path

SKIP_EXTS = {".exe", ".dll", ".pdb", ".log", ".bak", ".dmp", ".lnk", ".ico", ".url"}
SKIP_NAMES = {"unins000.dat", "unins000.exe", "thumbs.db", "desktop.ini", "prefs.cs", "console.log"}

# Authentic Westward II hand-painted HUD textures extracted from retail assets.ww2 &
# common.ww2 at APK build time so Android touch controls, Quick Menu, and Floating IME
# bar use 100% genuine Sandlot Games artwork (zero retail files committed to git).
ASSETS_SKIN_ENTRIES = {
    "client/ui/hud/buildingbutton.png": "buildingbutton.png",
    "client/ui/hud/buildingbtndown.png": "buildingbtndown.png",
    "client/ui/hud/buildbtnfocus.png": "buildbtnfocus.png",
    "client/ui/hud/buildpanel.jpg": "buildpanel.jpg",
    "client/ui/hud/menubtn.png": "menubtn.png",
    "client/ui/hud/menubtndown.png": "menubtndown.png",
    "client/ui/hud/menubtnfocus.png": "menubtnfocus.png",
    "client/ui/hud/menupanel.png": "menupanel.png",
    "client/ui/hud/mainmenubutton.png": "mainmenubutton.png",
    "client/ui/hud/mainmenufocus.png": "mainmenufocus.png",
    "client/ui/hud/leatherbackground.jpg": "leatherbackground.jpg",
    "client/ui/icons/sheriffsoffice.png": "icon_hero.png",
    "client/ui/buildingarrowup.png": "icon_rot_up.png",
    "client/ui/buildingarrowfocus.png": "icon_rot_focus.png",
    "client/ui/buildingarrowpressed.png": "icon_rot_down.png",
    "client/ui/hud/nextunit.png": "icon_shift.png",
}

COMMON_SKIN_ENTRIES = {
    "ui/cursor.png": "icon_order.png",
}


def _extract_cropped_hud_art(assets_zf: zipfile.ZipFile, by_lower: dict[str, str], skin_out: Path) -> int:
    """Crop circular minimap_ring.png and hand-drawn Place/Cancel icons using Pillow."""
    try:
        from PIL import Image
    except ImportError:
        return 0

    created = 0

    # 1. Crop circular barrel-wood & steel-studded ring from client/ui/hud/minimapframe.png
    mm_key = by_lower.get("client/ui/hud/minimapframe.png")
    if mm_key:
        mm = Image.open(io.BytesIO(assets_zf.read(mm_key))).convert("RGBA")
        w, h = mm.size
        px = mm.load()
        ys = [y for y in range(25, h - 15) if px[115, y][3] < 20]
        xs = [x for x in range(15, min(235, w)) if px[x, 120][3] < 20]
        if ys and xs:
            cy = (min(ys) + max(ys)) / 2.0
            cx = (min(xs) + max(xs)) / 2.0
            top_y = min(y for y in range(0, int(cy)) if px[int(cx), y][3] > 20)
            outer_r = cy - top_y
            r_crop = int(outer_r + 2)
            sz = r_crop * 2
            ring = Image.new("RGBA", (sz, sz), (0, 0, 0, 0))
            for dy in range(sz):
                sy = int(round(cy - r_crop + dy))
                if sy < 0 or sy >= h:
                    continue
                for dx in range(sz):
                    sx = int(round(cx - r_crop + dx))
                    if sx < 0 or sx >= w:
                        continue
                    dist = ((dx - r_crop) ** 2 + (dy - r_crop) ** 2) ** 0.5
                    if dist <= outer_r + 0.5:
                        r, g, b, a = px[sx, sy]
                        if dist > outer_r - 1.0:
                            fade = max(0.0, min(1.0, (outer_r + 0.5 - dist) / 1.5))
                            a = int(a * fade)
                        ring.putpixel((dx, dy), (r, g, b, a))
            ring.save(skin_out / "minimap_ring.png")
            created += 1

    # 2. Crop right hand-drawn checkmark / X icon boxes from xpcheck.png & xpx.png
    for src_lower, dst_name in (
        ("client/ui/hud/xpcheck.png", "icon_place.png"),
        ("client/ui/hud/xpx.png", "icon_cancel.png"),
    ):
        key = by_lower.get(src_lower)
        if not key:
            continue
        im = Image.open(io.BytesIO(assets_zf.read(key))).convert("RGBA")
        iw, ih = im.size
        ipx = im.load()
        gaps = [x for x in range(iw // 2, iw - 10) if all(ipx[x, y][3] < 20 for y in range(ih))]
        if gaps:
            sub = im.crop((max(gaps) + 1, 0, iw, ih))
            bbox = sub.getbbox()
            if bbox:
                sub = sub.crop(bbox)
            sub.save(skin_out / dst_name)
            created += 1

    return created


def _record_dirs(dirs_seen: set[str], rel_dir: Path, index_lines: list[str]) -> None:
    parts = rel_dir.parts
    for i in range(1, len(parts) + 1):
        p = "/".join(parts[:i])
        if p and p not in dirs_seen:
            dirs_seen.add(p)
            index_lines.append(f"D\t{p}")


def pack_assets(game_dir: Path, gen_dir: Path, out_dir: Path, freelevels_dir: Path | None = None) -> None:
    if not game_dir.is_dir():
        raise SystemExit(f"Game directory not found: {game_dir}")
    img_src = gen_dir / "exe" / "image.bin"
    if not img_src.is_file():
        raise SystemExit(f"Lifted image.bin not found: {img_src}")

    if out_dir.exists():
        shutil.rmtree(out_dir)
    assets_out = out_dir / "assets"
    exe_out = out_dir / "exe"
    assets_out.mkdir(parents=True, exist_ok=True)
    exe_out.mkdir(parents=True, exist_ok=True)

    shutil.copy2(img_src, exe_out / "image.bin")

    index_lines: list[str] = []
    dirs_seen: set[str] = set()
    files_seen: set[str] = set()
    copied_files = 0
    copied_bytes = 0

    def add_file(src: Path, rel_dst: Path) -> None:
        nonlocal copied_files, copied_bytes
        rel_key = rel_dst.as_posix().lower()
        if rel_key in files_seen:
            return
        files_seen.add(rel_key)
        if rel_dst.parent != Path("."):
            _record_dirs(dirs_seen, rel_dst.parent, index_lines)
        dst = assets_out / rel_dst
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)
        sz = dst.stat().st_size
        parent_posix = "" if rel_dst.parent == Path(".") else rel_dst.parent.as_posix()
        index_lines.append(f"F\t{parent_posix}\t{rel_dst.name}\t{sz}")
        copied_files += 1
        copied_bytes += sz

    for root in sorted(game_dir.rglob("*")):
        rel = root.relative_to(game_dir)
        name_low = root.name.lower()
        if root.is_dir():
            _record_dirs(dirs_seen, rel, index_lines)
            (assets_out / rel).mkdir(parents=True, exist_ok=True)
            continue
        if name_low in SKIP_NAMES or root.suffix.lower() in SKIP_EXTS:
            continue
        add_file(root, rel)

    # Optionally bundle the 6 official free Sandbox DLC levels ($0 -> missions/sandlot/sandbox, $1 -> client/ui/sandbox)
    free_count = 0
    if freelevels_dir and freelevels_dir.is_dir():
        for level_dir in sorted(freelevels_dir.iterdir()):
            if not level_dir.is_dir():
                continue
            d0 = level_dir / "$0"
            if d0.is_dir():
                for f in sorted(d0.iterdir()):
                    if f.is_file():
                        add_file(f, Path("assets/data/missions/sandlot/sandbox") / f.name)
                        free_count += 1
            d1 = level_dir / "$1"
            if d1.is_dir():
                for f in sorted(d1.iterdir()):
                    if f.is_file():
                        add_file(f, Path("assets/client/ui/sandbox") / f.name)
                        free_count += 1

    # Sanity-check mandatory Westward II archives
    for req in ("assets.ww2", "common.ww2", "westward2_00.data", "main.cs"):
        if not any(p.name.lower() == req for p in assets_out.iterdir()):
            raise SystemExit(f"Missing required retail file in {game_dir}: {req}")

    # Extract authentic Sandlot Games HUD textures into ui_skin/ for fast Android Canvas loading
    skin_out = out_dir / "ui_skin"
    skin_out.mkdir(parents=True, exist_ok=True)
    skin_count = 0
    assets_zip_path = next((p for p in assets_out.iterdir() if p.name.lower() == "assets.ww2"), None)
    if assets_zip_path is not None:
        with zipfile.ZipFile(assets_zip_path, "r") as zf:
            by_lower = {name.lower(): name for name in zf.namelist()}
            for wanted_lower, dst_name in ASSETS_SKIN_ENTRIES.items():
                actual = by_lower.get(wanted_lower)
                if actual:
                    (skin_out / dst_name).write_bytes(zf.read(actual))
                    skin_count += 1
            skin_count += _extract_cropped_hud_art(zf, by_lower, skin_out)

    common_zip_path = next((p for p in assets_out.iterdir() if p.name.lower() == "common.ww2"), None)
    if common_zip_path is not None:
        with zipfile.ZipFile(common_zip_path, "r") as zf:
            by_lower = {name.lower(): name for name in zf.namelist()}
            for wanted_lower, dst_name in COMMON_SKIN_ENTRIES.items():
                actual = by_lower.get(wanted_lower)
                if actual:
                    (skin_out / dst_name).write_bytes(zf.read(actual))
                    skin_count += 1

    (out_dir / "dir_index.txt").write_text("\n".join(index_lines) + "\n", encoding="utf-8")
    print(
        f"[pack_android_assets] Packed {copied_files} files ({copied_bytes:,}B, incl. {free_count} freelevel files, "
        f"{skin_count} ui_skin textures) + image.bin ({img_src.stat().st_size:,}B) + "
        f"dir_index.txt ({len(index_lines)} entries) -> {out_dir}"
    )


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("game_dir", type=Path, help="Retail Westward II Windows directory")
    ap.add_argument("gen_dir", type=Path, help="Generated lifted C directory (containing exe/image.bin)")
    ap.add_argument("out_dir", type=Path, help="Output Android asset directory (e.g. inputs/assets/ww2)")
    ap.add_argument("--freelevels", type=Path, default=None, help="Optional official 6 free Sandbox levels directory")
    args = ap.parse_args()
    pack_assets(args.game_dir, args.gen_dir, args.out_dir, args.freelevels)


if __name__ == "__main__":
    main()
