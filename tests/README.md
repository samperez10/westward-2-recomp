# tests/

Planned harness (not written yet). `reference/ww1/host.c` is the starting point:
it boots an image from the OEP, runs a fixed number of frames, dumps PNGs at
chosen indices, and exits non-zero on failure.

Requirements for this project's version:

1. Virtual clock from frame 0, plus a fixed RNG seed - so runs are bit-exact.
2. Assertions: frame hashes at 3-4 fixed indices against committed goldens with
   a small tolerance, exit code, and no `unimplemented` hit.
3. A save round-trip: write, reload, compare.
4. `--frames` counts stay stable because game time is frame-driven, never
   wall-clock driven.
