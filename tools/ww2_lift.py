#!/usr/bin/env python3
"""Westward II: Heroes of the Frontier (2008, Sandlot, Torque) static lifter driver.

Plain 4-section MSVC PE32, no packer, no SecuROM. Drives tools/lift.py.

Seeding policy (see docs/plan.md):
  required  - OEP, TLS callbacks, MSVC RTTI vtables, _initterm / function-pointer
              tables in .rdata and .data
  optional  - 16-byte 0xCC-padded candidate entries in .text
"""
from __future__ import annotations

import argparse
import hashlib
import re
import json
import struct
import sys
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS_DIR))

import pefile
from capstone import CS_ARCH_X86, CS_MODE_32, Cs
from lift import lift_module

EXPECTED_SHA256 = "b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16"
DEFAULT_TUS = 16

# Entry points the engine resolves by name at runtime. Matches the census.
API_NAME_RE = re.compile(r"^(?:gl|wgl|glu|al|alc|alut)[A-Z][A-Za-z0-9_]{2,}$")

# Runtime-resolved Win32 names the engine probes. Redbook CD audio, winmm
# mixing and drive/volume queries are the ones that bite first.
DYNAMIC_PROBES = {
    "mciSendStringA", "mciSendCommandA", "mciGetErrorStringA", "mciGetDeviceID",
    "auxGetDevs", "auxGetNumDevs", "auxGetVolume", "auxSetVolume",
    "mixerOpen", "mixerClose", "mixerGetNumDevs", "mixerSetControlDetails",
    "waveOutOpen", "waveOutClose", "waveOutWrite", "waveOutReset",
    "timeSetEvent", "timeKillEvent", "timeGetDevCaps",
    "GetVolumeInformationA", "GetFileAttributesA", "GetFileAttributesW",
    "GetDriveTypeA", "GetLogicalDrives", "SetVolumeLabelA",
    "ShellExecuteA", "ShellExecuteW", "SHGetFolderPathA",
    "CoCreateInstance", "CoInitialize", "CoUninitialize", "OleInitialize",
    "DirectInput8Create", "DirectDrawCreate", "DirectSoundCreate",
    "GetSystemMetrics", "GetVersion", "GetVersionExA", "GlobalMemoryStatus",
    "GetDiskFreeSpaceA", "CreateFontA", "CreateFontIndirectA",
    "wglCreateContext", "wglMakeCurrent", "wglSwapBuffers", "wglGetProcAddress",
    "wglDeleteContext", "SwapBuffers", "mciGetErrorStringW",
}

_GOOD_START_MNEMS = {
    "push", "mov", "sub", "lea", "xor", "cmp", "test", "fld", "movzx", "movsx",
    "jmp", "call", "ret", "retn", "and", "or", "inc", "dec", "add", "fldz",
    "fld1", "fild", "nop",
}
_BAD_BODY_MNEMS = {
    "int3", "hlt", "in", "out", "insb", "outsb", "iret", "iretd", "cli", "sti",
    "arpl", "bound", "aam", "aad", "daa", "das", "aaa", "aas", "into", "les",
    "lds", "salc", "icebp", "ud2",
}


def snapshot(out_dir: Path) -> dict[Path, tuple[int, int, str]]:
    """Record mtime and content hash of existing output.

    The lift is deterministic, but rewriting 100 MB of C bumps every mtime and
    makes ninja recompile all translation units. Restoring the old timestamp
    for byte-identical files turns a re-lift into a no-op for the compiler.
    """
    seen: dict[Path, tuple[int, int, str]] = {}
    if out_dir.is_dir():
        for f in out_dir.rglob("*"):
            if f.is_file():
                st = f.stat()
                seen[f] = (st.st_mtime_ns, st.st_size, sha256_file(f))
    return seen


def restore_unchanged(before: dict[Path, tuple[int, int, str]]) -> int:
    import os
    kept = 0
    for path, (mtime_ns, size, digest) in before.items():
        if not path.is_file():
            continue
        if path.stat().st_size != size or sha256_file(path) != digest:
            continue
        os.utime(path, ns=(mtime_ns, mtime_ns))
        kept += 1
    return kept


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _exec_ranges(pe: pefile.PE) -> list[tuple[int, int]]:
    base = pe.OPTIONAL_HEADER.ImageBase
    out = []
    for s in pe.sections:
        name = s.Name.rstrip(b"\x00")
        if (s.Characteristics & 0x20000020) or name.startswith(b".text"):
            out.append((base + s.VirtualAddress, base + s.VirtualAddress + s.Misc_VirtualSize))
    return out


def collect_rtti_vtable_targets(pe: pefile.PE) -> set[int]:
    """Function pointers inside MSVC RTTI vtables (TypeDescriptor -> COL -> entries)."""
    base = pe.OPTIONAL_HEADER.ImageBase
    exec_ranges = _exec_ranges(pe)

    def is_exec(va: int) -> bool:
        return any(lo <= va < hi for lo, hi in exec_ranges)

    rdata = next((s for s in pe.sections if s.Name.rstrip(b"\x00") == b".rdata"), None)
    data = next((s for s in pe.sections if s.Name.rstrip(b"\x00") == b".data"), None)
    if not rdata or not data:
        return set()

    r_va = base + rdata.VirtualAddress
    r_buf = rdata.get_data()[: rdata.Misc_VirtualSize]
    d_va = base + data.VirtualAddress
    d_buf = data.get_data()[: data.Misc_VirtualSize]

    td_vas = {d_va + off - 8 for off in range(0, max(0, len(d_buf) - 8))
              if d_buf[off:off + 4] in (b".?AV", b".?AU")}

    col_vas: set[int] = set()
    for off in range(0, max(0, len(r_buf) - 20), 4):
        try:
            sig, offset, _cd, p_td, _p_cd = struct.unpack_from("<IIIII", r_buf, off)
        except struct.error:
            break
        if sig == 0 and offset < 0x1000 and p_td in td_vas:
            col_vas.add(r_va + off)

    targets: set[int] = set()
    for off in range(0, max(0, len(r_buf) - 8), 4):
        if struct.unpack_from("<I", r_buf, off)[0] in col_vas:
            p = off + 4
            while p <= len(r_buf) - 4:
                fn = struct.unpack_from("<I", r_buf, p)[0]
                if not is_exec(fn):
                    break
                targets.add(fn)
                p += 4
    return targets


def collect_pointer_tables(pe: pefile.PE, min_run: int = 3, max_entries: int = 20000) -> set[int]:
    """Runs of absolute code pointers in .rdata/.data: _initterm arrays, vtables, dispatch tables."""
    base = pe.OPTIONAL_HEADER.ImageBase
    exec_ranges = _exec_ranges(pe)

    def is_exec(va: int) -> bool:
        return any(lo <= va < hi for lo, hi in exec_ranges)

    found: set[int] = set()
    for s in pe.sections:
        name = s.Name.rstrip(b"\x00")
        if name not in (b".rdata", b".data"):
            continue
        buf = s.get_data()[: s.Misc_VirtualSize]
        run: list[int] = []
        for off in range(0, max(0, len(buf) - 4), 4):
            val = struct.unpack_from("<I", buf, off)[0]
            if is_exec(val):
                run.append(val)
                continue
            if len(run) >= min_run:
                found.update(run)
                if len(found) > max_entries:
                    return found
            run = []
        if len(run) >= min_run:
            found.update(run)
    return found


def collect_tls_callbacks(pe: pefile.PE) -> set[int]:
    out: set[int] = set()
    try:
        tls = pe.DIRECTORY_ENTRY_TLS.struct
    except Exception:
        return out
    va = tls.AddressOfCallBacks - pe.OPTIONAL_HEADER.ImageBase
    try:
        off = pe.get_offset_from_rva(va)
    except Exception:
        return out
    data = pe.__data__
    for i in range(0, 64 * 4, 4):
        p = off + i
        if p + 4 > len(data):
            break
        cb = struct.unpack_from("<I", data, p)[0]
        if cb == 0:
            break
        out.add(cb)
    return out


def collect_cc_aligned(pe: pefile.PE) -> set[int]:
    """16-byte 0xCC-padded candidate entries in .text. Optional seeds, never required."""
    base = pe.OPTIONAL_HEADER.ImageBase
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    text = next((s for s in pe.sections if s.Name.rstrip(b"\x00") == b".text"), None)
    if not text:
        return set()
    text_lo = base + text.VirtualAddress
    text_hi = text_lo + text.Misc_VirtualSize
    data = text.get_data()[: text.Misc_VirtualSize]
    out: set[int] = set()
    for off in range(16, max(0, len(data) - 16), 16):
        if data[off - 1] != 0xCC:
            continue
        if data[off] in (0xCC, 0x00, 0x90):
            continue
        va = text_lo + off
        insns = list(md.disasm(data[off: off + 64], va))
        if not insns or insns[0].mnemonic not in _GOOD_START_MNEMS:
            continue
        ok = True
        for ins in insns[:12]:
            if ins.mnemonic in _BAD_BODY_MNEMS:
                ok = False
                break
            if ins.mnemonic in ("ret", "retn", "jmp"):
                break
        if ok:
            out.add(va)
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("exe", type=Path)
    ap.add_argument("-o", "--out", type=Path, required=True)
    ap.add_argument("--tus", type=int, default=DEFAULT_TUS)
    ap.add_argument("--expect-sha256", default=EXPECTED_SHA256)
    ap.add_argument("--allow-other-input", action="store_true",
                    help="lift anyway when the hash differs (produces untrustworthy output)")
    ap.add_argument("--skip-cc-sweep", action="store_true")
    ap.add_argument("--no-pointer-tables", action="store_true")
    args = ap.parse_args()

    got = sha256_file(args.exe)
    if got != args.expect_sha256:
        print(f"[ww2_lift] input sha256 {got}", file=sys.stderr)
        print(f"[ww2_lift] expected     {args.expect_sha256}", file=sys.stderr)
        if not args.allow_other_input:
            print("[ww2_lift] refusing to lift a different build "
                  "(pass --allow-other-input to override)", file=sys.stderr)
            return 2

    pe = pefile.PE(str(args.exe))
    base = pe.OPTIONAL_HEADER.ImageBase
    oep = base + pe.OPTIONAL_HEADER.AddressOfEntryPoint
    exec_ranges = _exec_ranges(pe)

    def in_code(va: int) -> bool:
        return any(lo <= va < hi for lo, hi in exec_ranges)

    rtti = collect_rtti_vtable_targets(pe)
    ptr_tables = collect_pointer_tables(pe)
    tls = collect_tls_callbacks(pe)
    # Required seeds must be provably code. Pointer-table hits are a heuristic and
    # go into optional_seeds, where discovery may reject them without failing.
    required = {v for v in ({oep} | rtti | tls) if in_code(v)}
    optional = set() if args.no_pointer_tables else {v for v in ptr_tables if in_code(v)}
    cc = set() if args.skip_cc_sweep else collect_cc_aligned(pe)
    optional |= cc

    print(f"[ww2_lift] oep={oep:#010x} required={len(required)} "
          f"(rtti={len(rtti)} tls={len(tls)}) optional={len(optional)} "
          f"(ptr_tables={len(ptr_tables)} cc={len(cc)})", flush=True)

    # Verified native HLE wrappers for Westward II's hottest cdecl Torque string helpers
    # (100% ABI-exact, verified directly against Westward_II.exe disassembly;
    #  memmove in dStrcpy preserves x86 forward byte-copy overlap safety under Bionic FORTIFY!)
    ww2_hle_bodies = {
        0x005FEF70: (  # dStrlen(const char* s)
            "    uint32_t s = mem_rd32(ctx->mem, ctx->esp + 4u);\n"
            "    ctx->eax = s ? (uint32_t)strlen((const char*)(ctx->mem + s)) : 0u;\n"
            "    (void)pop32(ctx); return;"
        ),
        0x005FEEE0: (  # dStrcmp(const char* a, const char* b) -> -1 / 0 / +1
            "    uint32_t a = mem_rd32(ctx->mem, ctx->esp + 4u);\n"
            "    uint32_t b = mem_rd32(ctx->mem, ctx->esp + 8u);\n"
            "    if (!a || !b) { ctx->eax = (a == b) ? 0u : (a ? 1u : 0xFFFFFFFFu); (void)pop32(ctx); return; }\n"
            "    int r = strcmp((const char*)(ctx->mem + a), (const char*)(ctx->mem + b));\n"
            "    ctx->eax = (r < 0) ? 0xFFFFFFFFu : ((r > 0) ? 1u : 0u);\n"
            "    (void)pop32(ctx); return;"
        ),
        0x005FEF40: (  # dStrcpy(char* dst, const char* src) -> dst (overlap-safe!)
            "    uint32_t d = mem_rd32(ctx->mem, ctx->esp + 4u);\n"
            "    uint32_t s = mem_rd32(ctx->mem, ctx->esp + 8u);\n"
            "    if (d && s && d != s) {\n"
            "        size_t n = strlen((const char*)(ctx->mem + s)) + 1u;\n"
            "        memmove(ctx->mem + d, ctx->mem + s, n);\n"
            "    }\n"
            "    ctx->eax = d;\n"
            "    (void)pop32(ctx); return;"
        ),
        0x006F11B5: (  # __RTDynamicCast: SEH-safe universal RTTI cast (1,567 call sites)
            "    uint32_t inptr = mem_rd32(ctx->mem, ctx->esp + 4u);\n"
            "    if (!inptr || !ww2_rtti_inptr_valid(ctx, inptr)) {\n"
            "        ctx->eax = 0u;\n"
            "        (void)pop32(ctx); return;\n"
            "    }\n"
            "    uint32_t vf_delta = mem_rd32(ctx->mem, ctx->esp + 8u);\n"
            "    uint32_t src_type = mem_rd32(ctx->mem, ctx->esp + 12u);\n"
            "    uint32_t dst_type = mem_rd32(ctx->mem, ctx->esp + 16u);\n"
            "    uint32_t is_ref   = mem_rd32(ctx->mem, ctx->esp + 20u);\n"
            "    uint32_t saved_esi = ctx->esi, saved_edi = ctx->edi, saved_ebx = ctx->ebx;\n"
            "    ctx->esi = inptr;\n"
            "    ctx->ecx = inptr;\n"
            "    push32(ctx, 0x006f11dbu); sub_6f0eb5(ctx);\n"
            "    ctx->edi = ctx->eax;\n"
            "    ctx->eax = mem_rd32(ctx->mem, ctx->esi);\n"
            "    ctx->eax = mem_rd32(ctx->mem, ctx->eax - 4u);\n"
            "    ctx->esi = ctx->esi - vf_delta - ctx->edi;\n"
            "    ctx->ecx = mem_rd32(ctx->mem, ctx->eax + 0x10u);\n"
            "    ctx->ecx = mem_rd32(ctx->mem, ctx->ecx + 4u);\n"
            "    push32(ctx, dst_type);\n"
            "    if ((ctx->ecx & 1u) == 0u) {\n"
            "        push32(ctx, src_type);\n"
            "        push32(ctx, 0x006f11fdu); sub_6f0ecb(ctx);\n"
            "        ctx->esp += 8u;\n"
            "    } else {\n"
            "        push32(ctx, ctx->esi);\n"
            "        push32(ctx, src_type);\n"
            "        push32(ctx, ctx->edi);\n"
            "        if ((ctx->ecx & 2u) == 0u) {\n"
            "            push32(ctx, 0x006f1210u); sub_6f0f5f(ctx);\n"
            "        } else {\n"
            "            push32(ctx, 0x006f1217u); sub_6f1061(ctx);\n"
            "        }\n"
            "        ctx->esp += 16u;\n"
            "    }\n"
            "    if (ctx->eax != 0u) {\n"
            "        ctx->eax += 8u;\n"
            "        push32(ctx, ctx->edi);\n"
            "        push32(ctx, 0x006f1227u); sub_6f0f40(ctx);\n"
            "        ctx->esp += 4u;\n"
            "        ctx->eax += ctx->edi;\n"
            "    } else if (is_ref != 0u) {\n"
            "        ww2_rtti_bad_cast(ctx);\n"
            "    }\n"
            "    ctx->esi = saved_esi; ctx->edi = saved_edi; ctx->ebx = saved_ebx;\n"
            "    (void)pop32(ctx); return;"
        ),
        0x00707AE5: (  # CRT SEH pointer-readability probe (__stdcall 1 arg, ret 4)
            "    uint32_t ptr = mem_rd32(ctx->mem, ctx->esp + 4u);\n"
            "    ctx->eax = ww2_seh_probe_read32(ctx, ptr);\n"
            "    (void)pop32(ctx); ctx->esp += 4u; return;"
        ),
        0x004E07A0: (  # SimObject::freeNotify (NULL-safe cdecl notify recycler)
            "    ww2_sim_free_notify(ctx, mem_rd32(ctx->mem, ctx->esp + 4u));\n"
            "    (void)pop32(ctx); return;"
        ),
        0x004E08E0: (  # SimObject::processDeleteNotifies (SEH-safe mirror of MSVC /EHa try/catch)
            "    ww2_sim_process_delete_notifies(ctx, recomp_dispatch);\n"
            "    (void)pop32(ctx); return;"
        ),
        0x004E09A0: (  # SimObject::clearAllNotifications (guards dangling targets & NULL back-links)
            "    ww2_sim_clear_all_notifications(ctx);\n"
            "    (void)pop32(ctx); return;"
        ),
        0x004E2680: (  # deleteDataBlocks (tail-pop loop immune to cascading deletions)
            "    ww2_sim_delete_datablocks(ctx, sub_4e4b20);\n"
            "    (void)pop32(ctx); return;"
        ),
        0x005866D0: (  # GuiControl::renderChildControls (safe against child self-deletion in onRender)
            "    uint32_t self = ctx->ecx;\n"
            "    uint32_t off_x = mem_rd32(ctx->mem, ctx->esp + 4u);\n"
            "    uint32_t off_y = mem_rd32(ctx->mem, ctx->esp + 8u);\n"
            "    uint32_t upd_rect = mem_rd32(ctx->mem, ctx->esp + 12u);\n"
            "    uint32_t saved_ebx = ctx->ebx, saved_ebp = ctx->ebp, saved_esi = ctx->esi, saved_edi = ctx->edi;\n"
            "    if (ww2_guest_va_readable_ctx(ctx, self, 0x44u)) {\n"
            "        uint32_t init_cnt = mem_rd32(ctx->mem, self + 0x38u);\n"
            "        uint32_t max_steps = (init_cnt < 4096u ? init_cnt : 4096u) + 256u;\n"
            "        uint32_t idx = 0u;\n"
            "        for (uint32_t step = 0u; step < max_steps; step++) {\n"
            "            uint32_t cnt = mem_rd32(ctx->mem, self + 0x38u);\n"
            "            uint32_t arr = mem_rd32(ctx->mem, self + 0x40u);\n"
            "            if (idx >= cnt || cnt > 65536u || !ww2_guest_va_readable_ctx(ctx, arr + idx * 4u, 4u)) break;\n"
            "            uint32_t ctrl = mem_rd32(ctx->mem, arr + idx * 4u);\n"
            "            if (ctrl && ww2_guest_va_readable_ctx(ctx, ctrl, 0x88u) && mem_rd8(ctx->mem, ctrl + 0x6cu) != 0u) {\n"
            "                uint32_t cx = off_x + mem_rd32(ctx->mem, ctrl + 0x78u);\n"
            "                uint32_t cy = off_y + mem_rd32(ctx->mem, ctrl + 0x7cu);\n"
            "                uint32_t cw = mem_rd32(ctx->mem, ctrl + 0x80u);\n"
            "                uint32_t ch = mem_rd32(ctx->mem, ctrl + 0x84u);\n"
            "                ctx->esp -= 16u;\n"
            "                uint32_t clip_va = ctx->esp;\n"
            "                mem_wr32(ctx->mem, clip_va + 0u, cx);\n"
            "                mem_wr32(ctx->mem, clip_va + 4u, cy);\n"
            "                mem_wr32(ctx->mem, clip_va + 8u, cw);\n"
            "                mem_wr32(ctx->mem, clip_va + 12u, ch);\n"
            "                ctx->ecx = clip_va;\n"
            "                push32(ctx, upd_rect);\n"
            "                push32(ctx, 0x00586731u); sub_580a30(ctx);\n"
            "                if ((ctx->eax & 0xFFu) != 0u && ww2_rtti_inptr_valid(ctx, ctrl)) {\n"
            "                    push32(ctx, clip_va);\n"
            "                    push32(ctx, 0x0058673fu); sub_4f77d0(ctx);\n"
            "                    ctx->esp += 4u;\n"
            "                    push32(ctx, 0x00000b44u);\n"
            "                    { uint32_t _t = mem_rd32(ctx->mem, 0x00868524u); push32(ctx, 0x0058674du); recomp_dispatch(ctx, _t); }\n"
            "                    uint32_t vt = mem_rd32(ctx->mem, ctrl);\n"
            "                    uint32_t fn = mem_rd32(ctx->mem, vt + 0x000000a0u);\n"
            "                    push32(ctx, clip_va);\n"
            "                    push32(ctx, cy);\n"
            "                    push32(ctx, cx);\n"
            "                    ctx->ecx = ctrl;\n"
            "                    push32(ctx, 0x00586768u); recomp_dispatch(ctx, fn);\n"
            "                }\n"
            "                ctx->esp += 16u;\n"
            "            }\n"
            "            uint32_t new_cnt = mem_rd32(ctx->mem, self + 0x38u);\n"
            "            uint32_t new_arr = mem_rd32(ctx->mem, self + 0x40u);\n"
            "            if (idx < new_cnt && new_arr && ww2_guest_va_readable_ctx(ctx, new_arr + idx * 4u, 4u) &&\n"
            "                mem_rd32(ctx->mem, new_arr + idx * 4u) == ctrl) {\n"
            "                idx++;\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "    ctx->ebx = saved_ebx; ctx->ebp = saved_ebp; ctx->esi = saved_esi; ctx->edi = saved_edi;\n"
            "    (void)pop32(ctx); ctx->esp += 12u; return;"
        ),
        0x004AE870: (  # SLGuiControl::renderChildControls (safe index-based iteration for SLSelectIcon self-deletion)
            "    uint32_t self = ctx->ecx;\n"
            "    uint32_t arg0 = mem_rd32(ctx->mem, ctx->esp + 4u);\n"
            "    uint32_t arg1 = mem_rd32(ctx->mem, ctx->esp + 8u);\n"
            "    uint32_t arg2 = mem_rd32(ctx->mem, ctx->esp + 12u);\n"
            "    uint32_t saved_ebx = ctx->ebx, saved_ebp = ctx->ebp, saved_esi = ctx->esi, saved_edi = ctx->edi;\n"
            "    if (ww2_guest_va_readable_ctx(ctx, self, 0x110u)) {\n"
            "        uint32_t mtx = mem_rd32(ctx->mem, self + 0x44u);\n"
            "        push32(ctx, 1u); push32(ctx, mtx);\n"
            "        push32(ctx, 0x004ae884u); sub_5f9c00(ctx);\n"
            "        ctx->esp += 8u;\n"
            "        uint32_t init_cnt = mem_rd32(ctx->mem, self + 0x38u);\n"
            "        uint32_t max_steps = (init_cnt < 4096u ? init_cnt : 4096u) + 256u;\n"
            "        uint32_t idx = 0u;\n"
            "        for (uint32_t step = 0u; step < max_steps; step++) {\n"
            "            uint32_t cnt = mem_rd32(ctx->mem, self + 0x38u);\n"
            "            uint32_t arr = mem_rd32(ctx->mem, self + 0x40u);\n"
            "            if (cnt == 0u || idx >= cnt || cnt > 65536u || !ww2_guest_va_readable_ctx(ctx, arr + idx * 4u, 4u)) break;\n"
            "            uint32_t child = mem_rd32(ctx->mem, arr + idx * 4u);\n"
            "            if (child && ww2_rtti_inptr_valid(ctx, child)) {\n"
            "                push32(ctx, 0u); push32(ctx, 0x0085fcdcu); push32(ctx, 0x0085b230u); push32(ctx, 0u); push32(ctx, child);\n"
            "                push32(ctx, 0x004ae8c1u); sub_6f11b5(ctx);\n"
            "                uint32_t sl_ctrl = ctx->eax;\n"
            "                ctx->esp += 20u;\n"
            "                if (sl_ctrl) {\n"
            "                    if (ww2_guest_va_readable_ctx(ctx, sl_ctrl, 0xeeu) && mem_rd8(ctx->mem, sl_ctrl + 0xedu) != 0u) {\n"
            "                        ctx->esp -= 16u;\n"
            "                        uint32_t col_va = ctx->esp;\n"
            "                        mem_wr_f32(ctx->mem, col_va + 0u, 1.0f);\n"
            "                        mem_wr_f32(ctx->mem, col_va + 4u, 1.0f);\n"
            "                        mem_wr_f32(ctx->mem, col_va + 8u, 1.0f);\n"
            "                        mem_wr_f32(ctx->mem, col_va + 12u, mem_rd_f32(ctx->mem, self + 0x10cu));\n"
            "                        push32(ctx, col_va); push32(ctx, 0x004ae8f9u); sub_4f62c0(ctx); ctx->esp += 4u;\n"
            "                        uint32_t vt = mem_rd32(ctx->mem, sl_ctrl);\n"
            "                        uint32_t fn = mem_rd32(ctx->mem, vt + 0x190u);\n"
            "                        push32(ctx, arg2); push32(ctx, arg1); push32(ctx, arg0);\n"
            "                        ctx->ecx = sl_ctrl;\n"
            "                        push32(ctx, 0x004ae913u); recomp_dispatch(ctx, fn);\n"
            "                        ctx->esp += 16u;\n"
            "                    }\n"
            "                } else {\n"
            "                    push32(ctx, 0u); push32(ctx, 0x0085b7e0u); push32(ctx, 0x0085b230u); push32(ctx, 0u); push32(ctx, child);\n"
            "                    push32(ctx, 0x004ae92cu); sub_6f11b5(ctx);\n"
            "                    uint32_t gui_ctrl = ctx->eax;\n"
            "                    ctx->esp += 20u;\n"
            "                    if (gui_ctrl && ww2_guest_va_readable_ctx(ctx, gui_ctrl, 0x88u) && ww2_guest_va_readable_ctx(ctx, arg1, 8u)) {\n"
            "                        ctx->esp -= 16u;\n"
            "                        uint32_t col_va = ctx->esp;\n"
            "                        mem_wr_f32(ctx->mem, col_va + 0u, 1.0f);\n"
            "                        mem_wr_f32(ctx->mem, col_va + 4u, 1.0f);\n"
            "                        mem_wr_f32(ctx->mem, col_va + 8u, 1.0f);\n"
            "                        mem_wr_f32(ctx->mem, col_va + 12u, mem_rd_f32(ctx->mem, self + 0x10cu));\n"
            "                        push32(ctx, col_va); push32(ctx, 0x004ae957u); sub_4f62c0(ctx); ctx->esp += 4u;\n"
            "                        uint32_t cx = mem_rd32(ctx->mem, gui_ctrl + 0x78u) + mem_rd32(ctx->mem, arg1 + 0u);\n"
            "                        uint32_t cy = mem_rd32(ctx->mem, gui_ctrl + 0x7cu) + mem_rd32(ctx->mem, arg1 + 4u);\n"
            "                        uint32_t vt = mem_rd32(ctx->mem, gui_ctrl);\n"
            "                        uint32_t fn = mem_rd32(ctx->mem, vt + 0xa0u);\n"
            "                        push32(ctx, arg1); push32(ctx, cy); push32(ctx, cx);\n"
            "                        ctx->ecx = gui_ctrl;\n"
            "                        push32(ctx, 0x004ae97cu); recomp_dispatch(ctx, fn);\n"
            "                        ctx->esp += 16u;\n"
            "                    }\n"
            "                }\n"
            "            }\n"
            "            uint32_t new_cnt = mem_rd32(ctx->mem, self + 0x38u);\n"
            "            uint32_t new_arr = mem_rd32(ctx->mem, self + 0x40u);\n"
            "            if (idx < new_cnt && new_arr && ww2_guest_va_readable_ctx(ctx, new_arr + idx * 4u, 4u) &&\n"
            "                mem_rd32(ctx->mem, new_arr + idx * 4u) == child) {\n"
            "                idx++;\n"
            "            }\n"
            "        }\n"
            "        mtx = mem_rd32(ctx->mem, self + 0x44u);\n"
            "        push32(ctx, mtx); push32(ctx, 0x004ae999u); sub_5f9c30(ctx); ctx->esp += 4u;\n"
            "        uint32_t init_ov = mem_rd32(ctx->mem, self + 0xe8u);\n"
            "        uint32_t max_ov = (init_ov < 4096u ? init_ov : 4096u) + 256u;\n"
            "        idx = 0u;\n"
            "        for (uint32_t step = 0u; step < max_ov; step++) {\n"
            "            uint32_t cnt = mem_rd32(ctx->mem, self + 0xe8u);\n"
            "            uint32_t arr = mem_rd32(ctx->mem, self + 0xf0u);\n"
            "            if (idx >= cnt || cnt > 65536u || !ww2_guest_va_readable_ctx(ctx, arr + idx * 4u, 4u)) break;\n"
            "            uint32_t child = mem_rd32(ctx->mem, arr + idx * 4u);\n"
            "            if (child && ww2_rtti_inptr_valid(ctx, child)) {\n"
            "                ctx->esp -= 16u;\n"
            "                uint32_t col_va = ctx->esp;\n"
            "                mem_wr_f32(ctx->mem, col_va + 0u, 1.0f);\n"
            "                mem_wr_f32(ctx->mem, col_va + 4u, 1.0f);\n"
            "                mem_wr_f32(ctx->mem, col_va + 8u, 1.0f);\n"
            "                mem_wr_f32(ctx->mem, col_va + 12u, mem_rd_f32(ctx->mem, self + 0x10cu));\n"
            "                push32(ctx, col_va); push32(ctx, 0x004ae9d3u); sub_4f62c0(ctx); ctx->esp += 4u;\n"
            "                uint32_t vt = mem_rd32(ctx->mem, child);\n"
            "                uint32_t fn = mem_rd32(ctx->mem, vt + 0x190u);\n"
            "                push32(ctx, arg2); push32(ctx, arg1); push32(ctx, arg0);\n"
            "                ctx->ecx = child;\n"
            "                push32(ctx, 0x004ae9edu); recomp_dispatch(ctx, fn);\n"
            "                ctx->esp += 16u;\n"
            "            }\n"
            "            uint32_t new_cnt = mem_rd32(ctx->mem, self + 0xe8u);\n"
            "            uint32_t new_arr = mem_rd32(ctx->mem, self + 0xf0u);\n"
            "            if (idx < new_cnt && new_arr && ww2_guest_va_readable_ctx(ctx, new_arr + idx * 4u, 4u) &&\n"
            "                mem_rd32(ctx->mem, new_arr + idx * 4u) == child) {\n"
            "                idx++;\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "    ctx->ebx = saved_ebx; ctx->ebp = saved_ebp; ctx->esi = saved_esi; ctx->edi = saved_edi;\n"
            "    (void)pop32(ctx); ctx->esp += 12u; return;"
        ),
    }

    before = snapshot(args.out / "exe")
    try:
        result = lift_module(
            pe, "exe", args.out / "exe", required, {}, args.tus,
            prefix="ww2",
            static_setjmp_va=0,
            static_longjmp_va=0,
            hook_vas=None,
            fn_prefix="",
            optional_seeds=optional,
            securom_peepholes=False,
            allow_missing_seeds=True,
            hle_bodies=ww2_hle_bodies,
            inline_cookie_va=0x006EF98F,
            cookie_global_va=0x0087FC80,
            safe_vector_iter=True,
        )
    except RuntimeError as e:
        print(f"[ww2_lift] FAILED: {e}", file=sys.stderr)
        return 1

    kept = restore_unchanged(before)
    if kept:
        print(f"[ww2_lift] {kept} output file(s) unchanged, timestamps preserved", flush=True)

    header = [
        "#pragma once",
        f"#define WW2_EXE_IMAGE_BASE 0x{result['image_base']:08x}u",
        f"#define WW2_EXE_IMAGE_SIZE 0x{result['image_size']:08x}u",
        f"#define WW2_EXE_ENTRY {result['oep']}u",
    ]
    (args.out / "ww2_images.h").write_text("\n".join(header) + "\n")

    manifest_path = args.out / "exe" / "recomp_manifest.json"
    manifest = json.loads(manifest_path.read_text())
    manifest.update({
        "input_file": args.exe.name,
        "input_size": args.exe.stat().st_size,
        "input_sha256": got,
        "tool": "tools/ww2_lift.py",
        "tool_sha256": sha256_file(Path(__file__)),
        "lifter_sha256": sha256_file(TOOLS_DIR / "lift.py"),
        "securom_peepholes": False,
        "seeds": {"required": len(required), "rtti": len(rtti), "tls": len(tls),
                  "optional": len(optional), "pointer_tables": len(ptr_tables),
                  "cc": len(cc)},
    })
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")

    # Torque walks LoadLibrary/GetModuleHandle handles as mapped PE images and
    # reads their export directories, so the runtime needs a real export table
    # per fake module. This is the name set those tables are built from.
    names: set[str] = set()
    for entry in pe.DIRECTORY_ENTRY_IMPORT:
        for imp in entry.imports:
            if imp.name:
                names.add(imp.name.decode("latin1"))
    for m in re.finditer(rb"[\x20-\x7e]{4,}", args.exe.read_bytes()):
        text = m.group(0).decode("latin1")
        if API_NAME_RE.match(text):
            names.add(text)
    # Torque resolves more than GL and OpenAL at runtime and walks these images
    # itself; anything missing falls back to its own ERROR_CALL_NOT_IMPLEMENTED
    # stub, which returns 0 and looks like a success. Include the wrapper DLL's
    # full export set plus the multimedia/shell names the engine probes.
    gl_wrapper = args.exe.parent / "opengl2d3d.dll"
    if gl_wrapper.is_file():
        try:
            for e in pefile.PE(str(gl_wrapper)).DIRECTORY_ENTRY_EXPORT.symbols:
                if e.name:
                    names.add(e.name.decode("latin1"))
        except Exception as exc:
            print(f"[ww2_lift] wrapper exports unavailable: {exc}", file=sys.stderr)
    names.update(DYNAMIC_PROBES)
    # Torque keeps its runtime-resolution table as (".dll", "Api") string pairs,
    # so the names it will ask for sit next to the .dll literals. Harvesting that
    # neighbourhood beats guessing prefixes: MessageBoxW lives there, and a miss
    # there becomes the engine's own ERROR_CALL_NOT_IMPLEMENTED stub.
    raw_exe = args.exe.read_bytes()
    ident_re = re.compile(rb"[A-Za-z_][A-Za-z0-9_]{2,63}")
    for hit in re.finditer(rb"\.dll", raw_exe, re.I):
        lo = max(0, hit.start() - 1024)
        for m in ident_re.finditer(raw_exe[lo:hit.start() + 1024]):
            text = m.group(0).decode("latin1")
            if 3 <= len(text) <= 48 and not text.lower().endswith("dll"):
                names.add(text)
    ordered = sorted(names)
    lines = ["#pragma once",
             "/* Generated by tools/ww2_lift.py. Names exported by the runtime",
             " * module images; see runtime/ww2_modules.c. */",
             f"static const unsigned k_ww2_export_name_count = {len(ordered)};",
             "static const char* const k_ww2_export_names[] = {"]
    for n in ordered:
        lines.append(f'    "{n}",')
    lines.append("};")
    (args.out / "exe" / "ww2_export_names.h").write_text("\n".join(lines) + "\n")
    print(f"[ww2_lift] export names: {len(ordered)}", flush=True)

    # GL arity table from the shipped wrapper's stdcall decorations. Correct
    # argument counts keep the guest stack balanced for entry points the
    # runtime has no explicit wrapper for.
    gl_dll = args.exe.parent / "opengl2d3d.dll"
    arity: dict[str, int] = {}
    if gl_dll.is_file():
        try:
            gpe = pefile.PE(str(gl_dll))
            for e in gpe.DIRECTORY_ENTRY_EXPORT.symbols:
                if not e.name:
                    continue
                m = re.fullmatch(r"_([A-Za-z0-9_]+)@(\d+)", e.name.decode("latin1"))
                if m:
                    arity[m.group(1)] = int(m.group(2)) // 4
        except Exception as exc:  # malformed or absent wrapper must not fail the lift
            print(f"[ww2_lift] gl arity unavailable: {exc}", file=sys.stderr)
    alines = ["#pragma once",
              "/* Generated by tools/ww2_lift.py from the shipped opengl2d3d.dll",
              " * stdcall decorations. Sorted by name; bsearch in ww2_gl.c. */",
              "typedef struct { const char* name; unsigned char nargs; } WW2GlArity;",
              "static const WW2GlArity k_ww2_gl_arity[] = {"]
    if arity:
        for nm in sorted(arity):
            alines.append(f'    {{ "{nm}", {arity[nm]} }},')
    else:
        alines.append('    { "", 0 }, /* placeholder: no opengl2d3d.dll found */')
    alines.append("};")
    (args.out / "exe" / "ww2_gl_arity.h").write_text("\n".join(alines) + "\n")
    print(f"[ww2_lift] gl arity entries: {len(arity)}", flush=True)

    print(f"[ww2_lift] LIFT OK funcs={result['functions']} insns={result['emitted_instructions']} "
          f"tus={result['tus']} simd={sum(result['simd_emitted'].values())} "
          f"unhandled={sum(result['unhandled_mnemonics'].values())} "
          f"image_bin={result['image_bin_bytes']:,}B", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
