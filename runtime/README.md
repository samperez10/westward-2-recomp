# runtime/

Empty on purpose. This is the hand-written half of the port: everything the
lifted code expects the outside world to provide.

Implement, roughly in this order:

| File | Responsibility |
|---|---|
| `ww2_vfs.c` | zip-backed `assets.ww2` / `common.ww2`, case-insensitive, plus `ac dc` container |
| `ww2_win32.c` | KERNEL32 (100), USER32 (36), GDI32 (11), WINMM (8), IMM32 (3) |
| `ww2_gl.c` | GL 1.x entry points the binary calls (or a gl4es bridge) |
| `ww2_al.c` | `al*` subset over `third_party/miniaudio.h` |
| `ww2_net.c` | `WSOCK32` (23) - always "no link", never block |
| `ww2_dispatch.c` | indirect-call resolution inside the lifted image |

Pattern source: `reference/ww1/runtime/`. It is Westward 1 specific (GapiDraw,
BASS, SecuROM idioms) but the Win32 core, VFS design and crash handler are
directly reusable.

Rules that keep this auditable:

- Any import you fake must be listed with its real semantics and its known
  deviations. Never silently return 0.
- Unimplemented import or unresolved indirect call = abort with the VA, the
  symbol, and register state.
- No wall-clock reads in headless mode, ever.
