# Westward II: Heroes of the Frontier for Android

Native **Android ARM64** port of **Westward II: Heroes of the Frontier** (2008, Sandlot Games), built for smooth touch play with full 3D visuals, original soundtrack and 3D OpenAL audio, all **6 official free Sandbox maps**, authentic Sandlot HUD touch controls, floating soft keyboard support, and a right-edge Quick Menu.

> **[Download Latest Android APK (`arm64-v8a`)](https://github.com/samperez10/westward-2-recomp/releases/tag/latest-apk)**

---

## Preview

| 3D Main Menu | Town Gameplay |
| :---: | :---: |
| <img src="docs/screenshots/main_menu.jpg" alt="Westward II Android 3D Main Menu" height="220" /> | <img src="docs/screenshots/town_gameplay.jpg" alt="Westward II Android 3D Town Gameplay" height="220" /> |

---

## Features

- **Full Retail Content + 6 Free Sandbox Levels:** Complete frontier campaign across all heroes, towns, quests, and buildings, plus all 6 official bonus Sandbox maps (*Lone Star Loop*, *Ponderosa Prairie*, *Rattle Ridge*, *Snake River*, *Split Springs*, *Talon Rapids*).
- **Hardware 3D Graphics & Original Audio:** Crisp hardware GLES2 rendering with **Classic 4:3** (`1024×768`, default), **Wide 16:9** (`1366×768` Hor+ in-game), and **Full Wide** (up to `1600×768` Hor+ in-game) display modes, optional **Performance Mode (75% render scale)**, full OGG/WAV music and 3D positional audio, and seamless minimize/resume recovery.
- **Authentic Sandlot HUD Touch Controls:** Hand-painted Westward II wooden plaques and barrel-wood **360° Compass Camera Pad** shown strictly during active town gameplay—automatically adapting across Classic, Wide 16:9, and Full Wide with zero map overlap.
- **2-Step Touch Building Placement & Smart `ROT`:** Drag to preview building footprints without accidental placement, tap **`PLACE`** or **`CANCEL`**, and see **`ROT`** automatically highlight in gold for rotatable buildings or dim for fixed-angle structures.
- **Floating Soft Keyboard & Native Dialogs:** Android soft keyboard opens with a floating input bar right above the keyboard on editable fields (such as Create Profile and Save Game), and alerts bridge cleanly to native Android dialogs.
- **Right-Edge Quick Menu (`‹`) & Back Tab (`↩`):** Quick-access edge tabs for `View Mode`, `Performance Mode`, `Touch Pad`, `2-Finger Mode (Pan / Orbit)`, `Cam Speed (Slow / Normal / Fast)`, `FPS Counter`, `Controls & Help`, and instant `ESC` / Back navigation on gesture-bar devices.
- **USB / Bluetooth Mouse & Keyboard Support:** Full 1:1 pointer hover, left/right click, scroll-wheel zoom, and PC hotkeys (`WASD`/Arrows, `Space`+Drag rotate, `R` rotate building, `B` build menu, `F1`–`F6`).

---

## Controls

### Menus & Dialogs
- **Tap** buttons, hero cards, and dialog prompts directly (1:1 aligned across Classic, Wide 16:9, and Full Wide).
- **Editable Fields:** Soft keyboard and floating input bar open automatically; tapping the field again reopens the keyboard if dismissed.
- **Back (`↩` Tab or System Back):** Dismisses keyboard/drawer, opens/closes the in-game menu (`ESC`), or confirms exit on the Main Menu.

### Town Gameplay
- **1-Finger Tap / Drag:** Select heroes, settlers, buildings, or HUD buttons; drag to lasso-select groups, or preview building placement.
- **Left-Thumb 360° Compass Pad:** Smooth analog camera panning independent of unit commands and lasso selection.
- **2-Finger Pinch:** Zoom 3D camera in and out.
- **2-Finger Drag:** Direct Map Pan (default) or Free 3D Camera Orbit (toggleable in Quick Menu).
- **2-Finger Quick Tap:** Right-Click (cancel placement / secondary command).
- **Right Action Plaques:** **`HERO`** (`F1`), **`ROT`** (`R` — glows gold for rotatable buildings, dims for fixed structures), **`SHIFT`** / **`CANCEL`**, and **`ORDER`** / **`PLACE`**.

---

## Download & Install

1. Download **`westward2-arm64.apk`** from the [latest release](https://github.com/samperez10/westward-2-recomp/releases/tag/latest-apk).
2. Install on any **Android ARM64 (`arm64-v8a`)** device (Android 8.0+).
3. Launch and play—no extra files or emulators required.

---

## Legal / Assets Notice

This repository contains **zero** copyrighted retail game files (`*.exe`, `*.dll`, `*.ww2`, `*.data`, `*.dso`). Building from source requires your own legally owned Windows copy of *Westward II: Heroes of the Frontier*.
