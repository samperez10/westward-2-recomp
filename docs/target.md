# Target: the retail build

Everything below was measured on a real install, not quoted from a wiki.

## Files and hashes

| File | Bytes | SHA-256 |
|---|---|---|
| `Westward_II.exe` | 5,029,888 | `b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16` |
| `assets.ww2` | 35,789,524 | `3cd3af130f114e0e69c642f7c0688bc738efdc048dff8054fe2bb79b9335038e` |
| `common.ww2` | 532,847 | `da8cfbe7c47c32539fc1cff5317f286e528620cec3eb35d755e5eb8647cc5000` |
| `Westward2_00.data` | 365,964 | `82b57d3cc7f98545f261a26dc84090a1e657e1af048442d8defc47babda09a4d` |
| `main.cs` | 9,212 | `64d19c7ae6bb064921edc06a49f415ca7dfcb3ddb853e033ec594b796297a28a` |

Support DLLs: `GDF.dll` 441,584 (no exports), `opengl2d3d.dll` 274,432,
`glu2d3d.dll` 90,112, `OpenAL32.dll` 86,016, `unicows.dll` 258,352.

Full install: 44,272,656 bytes / 193 files. Both `.ww2` expanded: 62,740,936
bytes / 2,722 files.

## Executable

| Property | Value |
|---|---|
| Format | PE32, `i386`, GUI subsystem |
| ImageBase | `0x00400000` |
| Entry point | `0x002F54E6` |
| Sections | `.text` (VSz `0x38B792`), `.rdata`, `.data`, `.rsrc` |
| Overlay | none |
| Packing | **none** (no SecuROM, no LZMA layer) |
| Imports | 183 symbols / 8 DLLs |
| Build stamp | 2008-05-02 |

Imports: KERNEL32 100, USER32 36, WSOCK32 23, GDI32 11, WINMM 8, IMM32 3,
ADVAPI32 1, SHLWAPI 1. No GL, D3D, or OpenAL imports — all loaded at runtime.

`WSOCK32` is the only unexpected surface; 23 symbols implies real networking
code that must at least fail gracefully.

## Engine: Torque

`main.cs` carries the GarageGames header and TorqueScript syntax
(`$pref::`, `switch$`, `-mod`, `-jSave`, telnet remote console). Sandlot
modified it — the exe embeds a debug path
`...\source\torque\engine\terrain\ww2terrc`.

`main.cs` also sets `$VersionNumber = "WildTangent 1.003"`.

### Scripts

368 `.cs.dso` in `assets.ww2`, 198 in `common.ww2`, and **zero `.cs` source**.

Every `.dso` starts with `24 00 00 00` — a 4-byte **DSO version 36**, then a
global count. Matching that constant against Torque's `TORQUE_DSO_VERSION`
identifies the exact engine generation; that is task 0 in the plan.

Sizes: 368 files, min 103 B, median 2,905 B, max 956,634 B.

## Containers

| File | Format |
|---|---|
| `assets.ww2` | plain ZIP, 2,524 files |
| `common.ww2` | plain ZIP, 198 files |
| `Westward2_00.data` | `ac dc 00 00` + u32 count (44) + `path\0` + u32 offset + u32 size |

`assets.ww2`: 744 OGG (17.3 MiB), 557 JPG, 390 PNG, 368 DSO, 269 DTS shapes,
124 DSQ, 36 ML, 30 TER, 51 terrains. `data/` 1,778 files, `client/` 589,
`server/` 225.

## Graphics

OpenGL 1.x, fixed function. `opengl2d3d.dll` exports the GL entry points
(`_glAccum@8`, `_glActiveTextureARB@4`, `glSelectTextureSGIS`, `_dxLostSurface`)
— it is a GL→Direct3D translator shipped because 2008 machines lacked GL
drivers. The game therefore never calls D3D directly, and a port only has to
satisfy the GL 1.x surface it uses.

## Audio

`OpenAL32.dll` exports `al*`. Count and exact subset unknown until runtime
logging — Torque's OpenAL driver uses a small, well-known set.
`third_party/miniaudio.h` is already vendored as a backend.

## Free levels

Six official levels ship as NSIS installers: Lone Star Loop, Ponderosa Prairie,
Rattle Ridge, Snake River, Split Springs, Talon Rapids. Payload per level is
`.mis.dso`, `.ter`, `.ml`, `.jpg` (`$0/`) and a `.png` thumbnail (`$1/`).
