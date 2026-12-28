# DeepSeek Handoff Instructions — `westward-2-recomp` (Westward II: Heroes of the Frontier)

Copy everything below into DeepSeek (or point it to this file).

---

## Role Split & Workflow
- **Your job (DeepSeek):** Do the full binary census, build the clean lifter driver (`tools/ww2_lift.py`), run all **Pre-Lift Completeness Gates** BEFORE building, scaffold the runtime shims (`VFS`, `Win32`, `OpenGL 1.x -> gl4es`, `OpenAL -> miniaudio`, `WSOCK32` offline stubs, `IMM32`/`WINMM`), and bring up the headless Linux host build (`westward2_host`) to first rendered frames + unit tests.
- **Handoff to Antigravity (next phase):** Refactoring, ARM64/NEON & GLES2 performance optimization, hunting subtle unhandled edge cases, Android touch UX alignment, and signed CI APK release.
- **Work directory:** `/data/data/com.termux/files/home/projects/westward-2-recomp/`
- **Retail files (READ-ONLY, NEVER commit):** `/data/data/com.termux/files/home/projects/westward-2/Westward II - Heroes of the Frontier/`
- **Proven WW1 reference scaffold (already copied into repo):** `reference/ww1/`, `tools/lift.py`, `third_party/{miniaudio.h,stb_image.h,stb_vorbis.c}`

---

## Verified Target Summary (`docs/target.md`)

| Property | Verified Value |
|---|---|
| Executable | `Westward_II.exe` (`5,029,888` B, SHA-256 `b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16`) |
| Packing / DRM | **NONE** — plain 4-section MSVC PE32 (`.text`, `.rdata`, `.data`, `.rsrc`). **Drop all SecuROM code** (`securom_peepholes=False`). |
| ImageBase / OEP / Size | `0x00400000` / RVA `0x002F54E6` (VA `0x006F54E6`) / `SizeOfImage = 0x00612000` (`.text` VSz `0x38B792`) |
| Static Imports | **183 symbols / 8 DLLs**: `KERNEL32` (100), `USER32` (36), `WSOCK32` (23), `GDI32` (11), `WINMM` (8), `IMM32` (3), `ADVAPI32` (1), `SHLWAPI` (1) |
| Dynamic Imports | **GL:** 385 names, resolved by name from `opengl32`/`glu32` or `opengl2d3d.dll`/`glu2d3d.dll` (no `wglGetProcAddress` string). **OpenAL:** 63 names, resolved by name; no `OpenAL32.dll` literal exists. See the export-naming note below. |
| Engine & Scripts | Sandlot-modified **Torque Game Engine** (`DSO v36` bytecode: `368` `.cs.dso` in `assets.ww2`, `198` in `common.ww2`, zero `.cs` source) |
| Containers | `assets.ww2` (plain ZIP, 2,524 files), `common.ww2` (plain ZIP, 198 files), `Westward2_00.data` (`ac dc 00 00` + u32 count + `path\0` + u32 off + u32 sz) |

### Architecture Decision (Locked — Do NOT Waste Time Rebuilding Stock Torque)
Use **Hybrid Static Recompilation (Plan Option C)**:
1. **Static-lift `Westward_II.exe` -> C11** using `tools/lift.py` (`securom_peepholes=False`, `16`–`24` parallel TUs so Clang compiles fast and scales cleanly). This guarantees 100% fidelity with Sandlot's modified Torque VM and `DSO v36` scripts.
2. **Graphics:** Route dynamic GL thunks to **gl4es** (GL 1.x fixed-function -> OpenGL ES 2.0). Never hand-write a GL 1.x software rasterizer.
   - **DLL names (measured):** the exe contains `opengl32`, `glu32`, `opengl2d3d.dll` and `glu2d3d.dll`. Export under all four; the shipped install resolves the `*2d3d` pair.
   - **Export naming (measured):** `opengl2d3d.dll` exports 761 names — **379 undecorated and 380 decorated** (`glAccum` *and* `_glAccum@8`). `GetProcAddress` is exact, so a shim exporting only one form fails at startup. `OpenAL32.dll` is 93 exports, all undecorated (cdecl).
   - **Host GL:** there is no desktop GL on Android/Termux. The host path must be EGL surfaceless + GLES2, same as Android.
3. **Audio:** Route dynamic `OpenAL32.dll` (`al*`/`alc*`) thunks to `third_party/miniaudio.h` + `stb_vorbis.c` (modeling `reference/ww1/runtime/ww_bass.c`).
4. **Networking (`WSOCK32`):** Clean non-blocking offline stubs returning `SOCKET_ERROR` / `WSAEHOSTUNREACH` / `WSAENETDOWN` (never block or hang).

---

## MANDATORY: How to Guarantee Completeness BEFORE Lifting & Playing (The 5 Pre-Lift Gates)

> **CRITICAL LESSON FROM WESTWARD 1:** Do **NOT** wait until manual gameplay to discover unlifted callbacks, missing dynamic imports, exhausted runtime pools, or silent freezes. Every gate below MUST pass automatically **before** building the first host test or APK.

### Gate 1 — Exhaustive Function-Seed Discovery (`tools/ww2_lift.py`)
In Torque C++ binaries, hundreds of functions are NEVER called directly — they are registered via **Torque `ConsoleConstructor` / `ConsoleFunction` / `ConsoleMethod` static init tables**, MSVC RTTI vtables, and CRT `_initterm` arrays. Before calling `lift_module()`:
1. **SHA-256 Pinning:** Enforce `--expect-sha256 b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16` and write `input_sha256` into `generated/exe/recomp_manifest.json`.
2. **Required Seeds (`seeds`):**
   - `OEP` (`0x006F54E6`)
   - All MSVC **RTTI vtables** in `.rdata` (via `TypeDescriptor` -> `CompleteObjectLocator` -> vtable entries)
   - All **CRT static initializer tables** (`_initterm` function pointer arrays in `.rdata`/`.data` — this triggers Torque's `ConsoleConstructor` registration!)
   - All **non-RTTI function pointer tables / clusters** in `.rdata` and `.data` (any 4-byte aligned value inside `.text` pointing to a valid function entry)
3. **Exhaustive Optional Sweep (`optional_seeds` via `lift.py`'s Phase 2 `is_clean_speculative`):**
   **Measured caveat:** here the heuristic seeds add only 560 functions on top of required seeds (40,819 vs 40,259), so they are not the coverage driver. Keep them out of `required`: discovery aborts when a required seed is not an instruction boundary.
   - Sweep **every 16-byte `0xCC`-padded** (and `0x90`/`0xC3`-preceded) function entry across `.text` (`0x00401000..0x0078C792`), rejecting inline jump-table pointers and invalid/privileged opcodes.
   - Pass them as `optional_seeds` to `lift_module(..., optional_seeds=cc_targets)` (already supported in `tools/lift.py`) so mid-instruction `0xCC` bytes are safely skipped while **100% of hidden callbacks, Torque script bindings, and vtable overrides are lifted on Day 1**.

### Gate 2 — Automated Static Completeness Audit (`tools/audit_lift.py`, CI-Enforced)
Write `tools/audit_lift.py` and run it **immediately after `ww2_lift.py`** (must exit non-zero on failure):
1. **0 unhandled mnemonics** (`sum(unhandled_mnemonics.values()) == 0`).
2. **100% static import coverage (`183/183`):** Parse `generated/exe/recomp_imports.c` and cross-check every single `DLL!Symbol` against `runtime/*.c`. Fail if even 1 import is unimplemented.
   **Sequencing:** this cannot pass right after the lift — the runtime does not exist yet. Report it in Gate 2, assert it in Step 4.
3. **100% dynamic import census BEFORE first boot:** Scan `Westward_II.exe` `.rdata` & lifted C for every string literal passed to `GetProcAddress` / `wglGetProcAddress` (`gl*`, `wgl*`, `glu*`, `al*`, `alc*`, `kernel32`/`user32` optional procs). Dump the complete inventory to `work/dynamic_imports.json` and cross-check against your runtime thunk table so you know the exact GL 1.x + OpenAL call set up front.
4. **0 short/truncated switch jump tables:** Check every `switch (` in `generated/exe/recomp_*.c` against its preceding `cmp` bound (accounting for 2-level byte-indexed tables).
5. **High `.text` byte coverage + 0 unlifted real prologues:** Compute `% of non-padding bytes in .text covered by lifted instructions` (target `>= 93%`), verify `0` unlifted `.rdata`/`.data` function-pointer clusters, and verify `0` unlifted clean function prologues (`55 8b ec`, `6a ff 68`, `83 ec`, `81 ec`, `56 8b`, `53 8b`).
6. **0 suspicious `xchg [esp]` / unmapped literal VA references** across all generated TUs.

### Gate 3 — Deterministic Host Harness with Strict Fail-Fast (`tests/host.c`)
Adapt `reference/ww1/host.c` with two improvements learned from WW1:
- **Virtual clock from frame 0** (`ww2_now_us` / `GetTickCount` / `timeGetTime` / `QueryPerformanceCounter` deterministic in headless mode from the very first instruction, not only after first present).
- **Strict fail-fast:** Any `recomp_unimplemented()`, missing `GetProcAddress` thunk, or `RaiseException` immediately prints `va`, caller `ret`, registers, and top 16 stack words, then exits non-zero (never silently hangs).
- Support `--frames N`, `--dump-png DIR`, `--trace-imports`, `--trace-gl`, `--trace-al`, `--trace-vfs`.

### Gate 4 — Runtime Shim Boundary Stress Tests (`tests/shim_tests.c`)
Before booting the full game, add a fast 1-second C unit test verifying every bounded runtime subsystem so nothing breaks mid-playthrough:
- **VFS:** Case-insensitive reads from `assets.ww2` (ZIP), `common.ww2` (ZIP), `Westward2_00.data` (`ac dc`), and writable `save_dir` override; wildcard `FindFirstFileA`/`FindNextFileA` across ZIP virtual directories.
- **OpenAL -> miniaudio:** Allocate/play `>128` SFX sources + streaming music buffers (`>=512` buffers, `>=128` sources), verify finished non-looping sources are reclaimed automatically and never starve music streams, verify clean `pause`/`resume` device teardown & reopen.
- **Win32 Heap & Threads:** `HeapAlloc`/`HeapReAlloc(IN_PLACE_ONLY)`/`VirtualAlloc` 64 KB alignment, `TLS`, `WSOCK32` offline error codes, `IMM32` stubs.
- **Rendering safety:** Verify clipped bounds and non-crashing handling of null/zero/extreme parameters.

### Gate 5 — Day-1 Visible Trap & Stall Diagnostics on Android
When porting `reference/ww1/android/` later:
- Wire `p->on_error` -> Android `AlertDialog` (**Copy Info** / **Exit**) from build #1 so NO runtime trap can ever look like a silent freeze.
- Keep the 8-second frame-stall watchdog (`nativeGetFrameCount` / `nativeGetStallInfo`) active in-game.
- Keep `paths-ignore` (`README.md`, `docs/**`, `**/*.md`) in all GitHub Actions workflows from Day 1.

---

## Concrete Step-by-Step Execution Order for DeepSeek

1. **Step 1 — Binary & Dynamic-API Census (`tools/ww2_census.py`):**
   - Verify `Westward_II.exe` SHA-256.
   - Extract and save `work/static_imports.json` (all 183 imports), `work/dynamic_imports.json` (all `gl*`/`wgl*`/`glu*`/`al*`/`alc*` string refs in `.rdata` + `opengl2d3d.dll`/`OpenAL32.dll` export cross-check), and `work/torque_dso_info.txt` (confirm DSO v36 header layout & console registration patterns).
2. **Step 2 — Lifter Driver + Completeness Audit (`tools/ww2_lift.py`, `tools/audit_lift.py`):**
   - Build `tools/ww2_lift.py` (clean 4-section PE32, `securom_peepholes=False`, `--tus 20`, Gate 1 exhaustive seeding).
   - Run `ww2_lift.py` + `audit_lift.py`. Do **NOT** proceed to Step 3 until Gate 2 reports `0` unhandled mnemonics and `0` unlifted prologues/vtables.
3. **Step 3 — Runtime Shims (`runtime/`):**
   - Port `win32_core.c` (cleanly separated from WW1 hooks; add `WINMM`, `ADVAPI32`, `IMM32`, `WSOCK32` offline stubs, `PathIsDirectoryW` wide-char helper, and `GetProcAddress` dynamic thunk table for `opengl32.dll`/`OpenAL32.dll`/`glu32.dll`).
   - Implement `ww2_vfs.c` (in-memory ZIP index for `assets.ww2` & `common.ww2` via `zlib`/`miniz`, `ac dc` reader for `Westward2_00.data`, writable `save_dir` overlay, case-insensitive lookup & `FindFirstFileA` directory enumeration).
   - Implement `ww2_openal.c` (exact `OpenAL32.dll` subset from `work/dynamic_imports.json` backed by `miniaudio.h` + `stb_vorbis.c`, 128 sources / 512 buffers, auto-reclaiming finished voices).
   - Implement `ww2_gl.c` (dynamic thunk bridge forwarding the exact `gl*`/`wgl*`/`glu*` call set from `work/dynamic_imports.json` to native desktop GL/EGL on host and `gl4es` on Android).
4. **Step 4 — Shim Unit Tests + Host Bring-Up (`tests/shim_tests.c`, `tests/host.c`, `CMakeLists.txt`):**
   - Pass Gate 4 (`shim_tests`) first.
   - Compile `westward2_host` with Clang + Ninja (`-O2`/`-O3`) and trace boot from OEP through Torque `main.cs.dso` initialization -> OpenGL context creation -> first rendered menu frame (dump `frame_menu.png`).
   - Stop at a clean, compiling, green-CTest checkpoint and write `docs/HANDOFF_TO_REVIEW.md` listing:
     - Exact census stats (lifted functions, `.text` % coverage, static/dynamic import counts)
     - Any stubbed/simplified GL, OpenAL, or Win32 functions (`TODO(review)`)
     - Host boot results, FPS, and any Torque/rendering quirks observed.

## Strict Rules (Do NOT Violate)
- **NEVER** commit copyrighted game files (`*.exe`, `*.dll`, `*.ww2`, `*.data`, `*.dso`, `*.zip`) — keep them gitignored.
- **NEVER** silently swallow an unknown import or unresolved indirect call — always fail loudly with VA + stack trace.
- **NEVER** guess struct offsets or function VAs — verify directly from disassembled `.text`/`.rdata` of `Westward_II.exe`.
- Keep all generated C in gitignored `generated/` and census artifacts in `work/`.
