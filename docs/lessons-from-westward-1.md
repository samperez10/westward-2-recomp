# Lessons from Westward 1

Condensed from an independent review of `westward-recomp` (see
`westward-1/REVIEW-westward-1-recomp.md`). These are cheap to build in now and
expensive to retrofit.

1. **Determinism from frame 0.** Westward 1 virtualized its clock only after the
   first presented frame, so boot-time `GetTickCount()` seeded the RNG with wall
   time. Three otherwise-identical runs differed in exactly one 602x17 px text
   line, and no pixel-exact regression test was possible. Make the clock virtual
   unconditionally in headless mode, and add a fixed seed knob.
2. **Tests must be able to fail.** Westward 1's whole oracle was
   `exit==0 && frames>=N && any non-black pixel`. A build that renders one good
   frame and 1,949 black ones passes. Hash specific frames and compare against
   goldens with a tolerance.
3. **Fail closed on the input binary.** No hash check meant a wrong retail build
   produced a different image (9,781 vs 13,312 functions) with no error. Pin the
   SHA-256.
4. **Error paths should exit, not continue.** A non-writable save directory in
   Westward 1 led to a message box, then a SIGSEGV at guest address 0, because
   the fatal path returned into code holding a null pointer.
5. **Write the architecture note before the port gets big.** Memory map,
   dispatch scheme, ABI assumptions, why `-fno-strict-aliasing`, and what each
   hand-written shim is allowed to simplify. Nobody can audit 13k functions
   without it.
6. **Keep provenance.** Record input hash and tool version in the lift manifest;
   the Westward 1 tools defaulted to an absolute path on the author's phone.
7. **Legal hygiene.** Do not put the retail archive in a release of the same
   repository your CI downloads from, and do not claim "zero copyrighted files"
   while doing it. Keep retail data out of git, out of releases, and out of
   screenshots where avoidable.
