# Status

## Where the port stands

The binary boots from the OEP and reaches Torque's platform init, including a
live OpenGL context and one round of GL device queries. It does not yet reach
the first frame.

```
[GL] 4.6 (Compatibility Profile) Mesa 26.3.3 | llvmpipe | FBO 800x600
OEP 0x006f54e6 → CRT init → GL device probe (GetDC/GetDeviceCaps/ReleaseDC)
   → Torque Redbook CD-audio init → fault
```

## Verified

| Item | Result |
|---|---|
| Input pinning | `tools/verify_assets.py`, 5/5 files + 5/5 DLLs, SHA-256 exact |
| Census | 183 static imports, 385 GL / 63 OpenAL names, 18 optional-only, DSO v36 |
| Lift | 40,819 functions, 1,251,608 instructions, 380 SIMD ops, 0 unhandled |
| Lift determinism | unchanged output keeps its mtime, so a re-lift does not rebuild |
| Host link | 18 lifted TUs + 11 runtime files |
| GL on host | surfaceless EGL, mesa compatibility profile, offscreen FBO, readback |
| CI | `host-lift` green in 4m05s: release download → hash check → lift → build |

## Fixed in this pass

1. **Module handles must be real PE images.** Torque does not stop at
   `GetProcAddress`: it reads `[handle+0x3C]` (`e_lfanew`), walks to the optional
   header, follows `DataDirectory[0]` and resolves exports by name itself. A bare
   integer handle faults on the first touch. `runtime/ww2_modules.c` now maps a
   synthetic PE32 image with a real export directory at each `LoadLibraryA` /
   `GetModuleHandleA` base.
2. **Dispatch claimed every DLL.** The Westward 1 GapiDraw/BASS shims were
   reached first and swallowed `KERNEL32` imports. Both now match only the
   modules they own.
3. **Module handles all collapsed to KERNEL32**, so `GetProcAddress` reported the
   wrong owning DLL. A module table replaced the hardcoded handle test.
4. **SIMD emitter crashed on zero-operand instructions** and had no MMX, packed
   single or 3DNow support; Torque uses all three.
5. **Discovery aborted on any seed that was not an instruction boundary.**
   Heuristic seeds are now rejected individually and counted in the manifest.
6. **`securom_peepholes` was never forwarded** from the driver, so Westward 1's
   SecuROM heuristics ran on a binary that has none.
7. **81 unimplemented imports** were filled in from the static import set:
   paths/drives/locale, file times, window plumbing, clipboard, IME hooks,
   console, winmm, and offline Winsock stubs.
8. **`GetLogicalDriveStringsA` honours the two-call contract** and writes a
   double-null-terminated list; a size query returns the required length.

## Open bug — the next thing to fix

Torque's Redbook CD-audio init dereferences NULL:

```
GetLogicalDriveStringsA(0, NULL) → 4
cmp byte [ebp], 0                → fault, ebp = 0
```

`ebp` is the device name, and it is NULL because Torque installed its own
`ERROR_CALL_NOT_IMPLEMENTED` stub (`push 0x78; call SetLastError; xor eax,eax`)
for an API it failed to resolve. Our `GetProcAddress` is never called on this
path — the engine walks our synthetic export tables directly.

So the synthetic image is *reachable* (no fault at `e_lfanew` any more) but its
export directory apparently does not satisfy Torque's walker. The next step is
to validate `runtime/ww2_modules.c` output against that walker: dump one module
image to a file during a run and check it with `pefile`, then compare the
directory fields the guest actually reads (NumberOfNames, AddressOfNames,
AddressOfNameOrdinals, AddressOfFunctions).

## Not started

- Audio (`ww2_al.c` is fail-closed)
- Determinism audit and CTest gates (the ported `host.c` still has Westward 1's
  frame counts and click flags, so no ctest is registered)
- Android layer: EGL surface, RTS touch, IME, quick menu
- APK workflow
