# Westward II: Heroes of the Frontier for Android

Native **Android ARM64** port of **Westward II: Heroes of the Frontier** (2008, Sandlot Games), built for smooth touch play with full 3D visuals, original soundtrack and 3D OpenAL audio, all **6 official free Sandbox maps**, simultaneous 3D RTS touch controls, automatic soft keyboard support, and a right-edge Quick Menu.

> **[Download Latest Android APK (`arm64-v8a`)](https://github.com/samperez10/westward-2-recomp/releases/tag/latest-apk)**

---

## Preview

| 3D Main Menu | Town Gameplay |
| :---: | :---: |
| <img src="docs/screenshots/main_menu.jpg" alt="Westward II Android 3D Main Menu" height="220" /> | <img src="docs/screenshots/town_gameplay.jpg" alt="Westward II Android 3D Town Gameplay" height="220" /> |

---

## Features

- **Full Retail Content + 6 Free Sandbox Levels:** Complete frontier campaign across all heroes, towns, quests, and buildings, plus all 6 official bonus Sandbox maps (*Lone Star Loop*, *Ponderosa Prairie*, *Rattle Ridge*, *Snake River*, *Split Springs*, *Talon Rapids*).
- **Hardware 3D Graphics & Original Audio:** Crisp `1024×768` 3D rendering via hardware GLES2 with `FIT 4:3` (default, non-stretched) or `FILL` display modes, full OGG/WAV music and 3D positional audio, and seamless background/resume recovery.
- **Simultaneous 3D RTS Touch Controls:** Pan smoothly with the left-thumb **360° Compass Camera Pad** while tapping or lasso-selecting units at the same time—shown strictly during active town gameplay (never on intro logos, Main Menu, or modal dialogs).
- **Smart Keyboard & Native Dialogs:** Android soft keyboard opens automatically on editable text fields (panning the screen so input stays visible), and alerts bridge to native Android dialogs.
- **Minimal Right-Edge Quick Menu (`‹`):** Auto-hiding drawer for `Display: FIT 4:3 / FILL`, `Touch Pad: ON / OFF`, `Audio: ON / MUTED`, `FPS Counter`, `Controls & Help`, `Menu / Back (ESC)`, and `Exit Game`.
- **USB / Bluetooth Mouse & Keyboard Support:** Full 1:1 pointer hover, left/right click, scroll-wheel zoom, and PC hotkeys (`WASD`/Arrows, `Space`+Drag rotate, `R` rotate building, `B` build menu, `F1`–`F6`).

---

## Controls

### Menus & Dialogs
- **Tap** buttons, hero cards, and dialog prompts directly.
- **Editable Fields:** Soft keyboard opens and closes automatically.
- **Android Back:** Dismisses keyboard/drawer, sends `ESC` in-game, or confirms exit on the Main Menu.

### Town Gameplay
- **1-Finger Tap / Drag:** Select heroes, settlers, buildings, or HUD buttons; drag to lasso-select groups.
- **Left-Thumb 360° Compass Pad:** Smooth analog camera panning completely independent of the touch pointer.
- **2-Finger Pinch:** Zoom 3D camera in and out.
- **2-Finger Drag:** Free 3D camera orbit / rotation.
- **2-Finger Quick Tap:** Right-Click (cancel placement / secondary command).
- **Right Action Buttons:** **`HERO`** (`F1`), **`ROT`** (`R` to rotate 3D buildings), **`SHIFT`** (multi-select / queue commands), and **`R-CLK`** (Right-Click / cancel).

---

## Download & Install

1. Download **`westward2-arm64.apk`** from the [latest release](https://github.com/samperez10/westward-2-recomp/releases/tag/latest-apk).
2. Install on any **Android ARM64 (`arm64-v8a`)** device (Android 8.0+).
3. Launch and play—no extra files or emulators required.

---

## Legal / Assets Notice

This repository contains **zero** copyrighted retail game files (`*.exe`, `*.dll`, `*.ww2`, `*.data`, `*.dso`). Building from source requires your own legally owned Windows copy of *Westward II: Heroes of the Frontier*.
