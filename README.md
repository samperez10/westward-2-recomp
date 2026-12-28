# westward-2-recomp

Static recompilation of **Westward II: Heroes of the Frontier** (Sandlot Games,
2008) to a native ARM64 Android port.

Status: **scaffolding only.** Nothing has been lifted yet. The retail data and
the lifted C are deliberately absent from git.

## What this is not

This is not a copy of `westward-recomp` (Westward 1). The two games share a
publisher and nothing else:

| | Westward 1 | Westward 2 |
|---|---|---|
| Engine | in-house C++ | **Torque Game Engine** |
| Renderer | GapiDraw 2.04 (`gd204.dll`) | **OpenGL 1.x**, via `opengl2d3d.dll` |
| Audio | BASS | **OpenAL32** |
| Logic | compiled into the exe | TorqueScript, compiled to `.dso` |
| Packing | SecuROM 7 PA + LZMA repack | **none — plain PE32** |
| exe | 5,596,160 bytes, packed | 5,029,888 bytes, ready to lift |

So the Westward 1 pipeline does not carry over. There is no de-SecuROM step,
and the renderer shim is a completely different job.

## Layout

```
docs/target.md      measured facts about the retail build (hashes, sizes, imports)
docs/plan.md        phases, and the one architectural fork to decide first
docs/lessons-from-westward-1.md   what to build in from day one
tools/              lift driver + helpers copied from Westward 1 (partly reusable)
runtime/            the Win32/GL/AL shim - empty, see runtime/README.md
reference/ww1/      Westward 1's runtime, host harness, Android app and CI,
                    kept read-only as a pattern library. Not built.
```

## Quick start

```bash
# 1. validate your own retail copy and print its manifest
python3 tools/verify_assets.py --dir "/path/to/Westward II - Heroes of the Frontier"

# 2. lift (not written yet - see docs/plan.md phase 1)
python3 tools/ww2_lift.py Westward_II.exe -o generated

# 3. build
cmake -B build -DWW_ASSETS="/path/to/Westward II - Heroes of the Frontier"
cmake --build build -j
```

## Legal

No retail file is tracked here: no `*.exe`, `*.dll`, `*.ww2`, `*.data`, no
lifted C, no generated image. Building requires your own copy of the game.
Do not publish a release containing retail assets.
