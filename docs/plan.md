# Plan

## Phase 0 - pin the target (half a day)

1. Write `tools/ww2_lift.py`: a driver for `tools/lift.py` that understands a
   plain 4-section PE32. The Westward 1 driver (`ww_lift.py`) hardcodes
   `.text/.text2/.text3` and a SecuROM seed table, so it is a template, not a
   dependency. Drop the SecuROM paths entirely.
2. `--expect-sha256` gate on the input exe, and record `input_sha256` +
   tool version in `generated/exe/recomp_manifest.json`. Westward 1 shipped
   without this and a wrong input still produced a plausible-looking lift.
3. Read the DSO version byte (`0x24` = 36) against Torque's
   `TORQUE_DSO_VERSION` and write down which engine generation matches.

## Phase 1 - decide the architecture (the only real fork)

**A. Lift the exe, like Westward 1.** 5 MB of C++ Torque: vtables, RTTI,
SEH, threads, a scripting VM. The pipeline is proven but the volume is ~2.5x
Westward 1 and correctness is harder to reason about.

**B. Build Torque from public source and feed it the retail data.** Attractive
because the engine is open, but the `.dso` bytecode is tied to Sandlot's
modified compiler and VM. If the DSO version does not match an available
engine, the scripts will not load, and there is no `.cs` source to rebuild.

**C. Hybrid.** Lift the exe for engine fidelity, but source the graphics layer
externally instead of writing a GL shim by hand: gl4es (GL 1.x → GLES 2)
already exists and is used by many ARM ports.

Recommendation: **C**. Lift for parity, and spend the saved effort on
`OpenAL → miniaudio` and the VFS rather than on GL.

Decision experiment for B, worth two hours before committing: take a `.dso`
and try to load it with a stock Torque 1.5.x build. If it parses, B becomes a
serious shortcut. If it rejects the version, close that door permanently.

## Phase 2 - runtime surface

Order by risk, not by convenience:

1. **VFS** - zip-backed `assets.ww2`/`common.ww2` with case-insensitive lookup,
   plus `ac dc` container reader. Westward 1's `runtime/ww_vfs.c` is the model.
2. **Win32 core** - files, threads, timing, message pump. Reuse
   `reference/ww1/runtime/win32_core.c` almost wholesale.
3. **Graphics** - gl4es or equivalent; verify the exact GL 1.1/ARB call set the
   binary uses before choosing.
4. **Audio** - OpenAL subset over miniaudio; stub 3D positioning first.
5. **Networking** - `WSOCK32` stub returning "no link", never blocking.

## Phase 3 - host bring-up

- `tests/host.c` from Westward 1, adapted: boot from OEP, run N frames, dump
  PNGs, verify non-black output.
- **Virtual clock from frame 0.** Westward 1 leaked real time until the first
  present, which made every run differ in one menu text line and made exact
  golden tests impossible. Do it right the first time.
- Assertions that can fail: frame hashes, save round-trip, and a hard fail if
  an unimplemented import or an unresolved indirect call is reached.

## Phase 4 - Android

Copy `reference/ww1/android` structure: `GameSurfaceView`, touch overlays,
quick menu. Torque is mouse+keyboard driven, so the touch mapping is a real
design task, not a port: Westward 2 is an RTS with drag-select, right-click
orders and edge scrolling.

## Non-goals for now

- Multiplayer.
- The level editor (`_mods` equivalent not confirmed present in WW2).
- Save compatibility with Windows saves.
