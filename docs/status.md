# Status — lift milestone reached

## Gate 0/1: input and census

Input: `Westward_II.exe`, SHA-256 `b83f8714…3f16`, verified by
`tools/verify_assets.py` (5/5 required files, 5/5 support DLLs).

`tools/ww2_census.py` produced `work/`:

| Item | Result |
|---|---|
| Static imports | 183 symbols / 8 DLLs |
| Dynamic GL names | 385 |
| Dynamic OpenAL names | 63 |
| Names not exported by the shipped DLLs | 18 — all optional extensions (ARB compressed textures, NV vertex-array-range, 3DFX gamma, swap-interval, EXT blend) |
| `.dso` version | 36 in both `assets.ww2` and `common.ww2` |
| `Westward2_00.data` | `ac dc` container, 44 classes |

The 18 unresolved names matter: they are probes, not requirements. A shim that
returns NULL for them is behaving correctly.

## Gate 2: lift

`tools/ww2_lift.py` (16 TUs, SecuROM peepholes disabled):

```
oep=0x006f54e6  required=5129 (rtti=5128, tls=0)  optional=24302
LIFT OK  funcs=40819  insns=1251608  simd=2282  unhandled=0  image_bin=5,025,104 B
```

Generated: 109 MB of C11 across 16 TUs, median function 12 statements,
18.7% at ≤3 statements.

**The 40k function count is real, not double-decoded.** Lifting with every
heuristic seed disabled still yields 40,259 functions / 1,247,259 instructions,
and 1.25M instructions × ~3 bytes ≈ 3.7 MB, which is the size of `.text`. The
optional seeds add only 560 functions. Torque is simply template-heavy.

## Bugs found and fixed in the shared lifter

These were latent in `westward-recomp` and only surfaced on this binary:

1. `lift_module()` never forwarded `securom_peepholes`, so the SecuROM
   heuristics were always on. Now a parameter, disabled here.
2. Discovery aborted the whole lift when any seed was not an instruction
   boundary. `allow_missing_seeds` now drops and counts them
   (`seeds_dropped` in the manifest).
3. `simd.emit()` threw `IndexError` on any zero-operand instruction routed to
   it (`emms`, fences).
4. SIMD coverage assumed a narrow SSE2 subset. Added MMX, packed-single and
   3DNow (`runtime/ww2_simd.c`, 245 lines, plus `simd.py` dispatch): 35 opcodes.

## Not done yet

- **Nothing has been compiled or run.** The generated C needs the runtime:
  `CpuContext` (x86 GPRs, `xmm[8]`, `mm[8]`, `mxcsr`, flags), then Win32 core,
  VFS, GL and OpenAL.
- `tools/audit_lift.py` (Gate 2 items 2/4/5/6) is not written: import coverage,
  jump-table bounds, `.text` byte coverage, unlifted prologues.
- Compile time on device is unknown; 109 MB at `-O2` will be the next real
  measurement.

## Next

1. `runtime/ww2_runtime.h` — `CpuContext` and memory helpers, derived from
   `reference/ww1/runtime/recomp_runtime.h`.
2. Compile all 16 TUs. Expect emit bugs; fix them against the compiler, not by
   inspection.
3. VFS (zip) + Win32 core, then host boot to first frame.
