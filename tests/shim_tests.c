/* Unit tests for Westward II runtime shims (VFS, heap, Win32/unicows ABI,
 * SIMD shifts, OpenGL double marshalling, OpenAL cdecl queues, noreturn unwind).
 */
#define _GNU_SOURCE
#include "ww2_host.h"
#include "ww2_simd.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>

static int g_pass = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "[SHIM FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
        exit(1); \
    } \
    g_pass++; \
} while (0)

// Provide stubs for lifted table/entry when linking standalone shim_tests
void ww2_exe_dispatch(CpuContext* ctx, uint32_t va) {
    (void)ctx; (void)va;
}
void (*ww2_exe_resolve(uint32_t va))(CpuContext*) {
    (void)va; return NULL;
}
void recomp_run_entry(CpuContext* ctx) {
    (void)ctx;
}

static uint32_t push_u32(WWProcess* p, uint32_t v) {
    p->cpu.esp -= 4u;
    mem_wr32(p->cpu.mem, p->cpu.esp, v);
    return p->cpu.esp;
}

static uint32_t call_stdcall_thunk(WWProcess* p, const char* dll, const char* sym,
                                   const uint32_t* args, uint32_t nargs, uint32_t* out_esp_delta) {
    uint32_t va = ww_register_thunk(p, dll, sym);
    CHECK(va >= WW_THUNK_BASE, "thunk registration failed");
    uint32_t esp_before = p->cpu.esp;
    for (int i = (int)nargs - 1; i >= 0; i--) {
        push_u32(p, args[i]);
    }
    push_u32(p, 0x00401234u); // synthetic return address
    recomp_import_call(&p->cpu, va, dll, sym);
    *out_esp_delta = p->cpu.esp - esp_before;
    return p->cpu.eax;
}

static void test_simd_shifts(void) {
    // Regression test for libpng MMX psrlq/psllq with qword memory count and Torque psraw mm, mm
    uint64_t val = 0x0123456789ABCDEFULL;
    uint64_t cnt = 24ULL;
    simd_psrlq(&val, simd_shift_count(&cnt), 8);
    CHECK(val == 0x0000000123456789ULL, "simd_psrlq mem count 24");

    simd_psllq(&val, simd_shift_count(&cnt), 8);
    CHECK(val == 0x0123456789000000ULL, "simd_psllq mem count 24");

    uint64_t big_cnt = 99ULL;
    simd_psrlq(&val, simd_shift_count(&big_cnt), 8);
    CHECK(val == 0ULL, "simd_psrlq clamp >=64");

    int16_t words[4] = { -16, 32, -100, 1024 };
    uint64_t sc = 2ULL;
    simd_psraw(words, simd_shift_count(&sc), 8);
    CHECK(words[0] == -4 && words[1] == 8 && words[2] == -25 && words[3] == 256,
          "simd_psraw reg count 2");
}

static void test_heap(WWProcess* p) {
    uint32_t a = ww_heap_alloc(p, 128, true);
    CHECK(a >= WW_HEAP_START && a < WW_HEAP_LIMIT, "heap alloc 128");
    CHECK(ww_heap_size(p, a) >= 128, "heap size >= 128");
    memset(p->cpu.mem + a, 0x5A, 128);

    uint32_t b = ww_heap_realloc(p, a, 512, true);
    CHECK(b >= WW_HEAP_START, "heap realloc 512");
    CHECK(p->cpu.mem[b] == 0x5A && p->cpu.mem[b + 127] == 0x5A, "heap realloc preserved bytes");
    CHECK(p->cpu.mem[b + 128] == 0x00 && p->cpu.mem[b + 511] == 0x00, "heap realloc zeroed tail");
    CHECK(ww_heap_free(p, b), "heap free");
}

static void test_win32_and_unicows_abi(WWProcess* p) {
    uint32_t delta = 999;

    // 1. unicows!GetStringTypeW MUST pop 4 args (16 bytes) -- regression test for WW2 boot crash
    uint32_t src_va = ww_heap_alloc(p, 32, true);
    uint32_t dst_va = ww_heap_alloc(p, 32, true);
    mem_wr16(p->cpu.mem, src_va + 0, 'A');
    mem_wr16(p->cpu.mem, src_va + 2, '9');
    mem_wr16(p->cpu.mem, src_va + 4, ' ');
    uint32_t gst_args[4] = { 1u /* CT_CTYPE1 */, src_va, 3u, dst_va };
    uint32_t ok = call_stdcall_thunk(p, "unicows.dll", "GetStringTypeW", gst_args, 4, &delta);
    CHECK(ok == 1u && delta == 0u, "unicows!GetStringTypeW 4-arg stdcall stack balance");
    CHECK((mem_rd16(p->cpu.mem, dst_va + 0) & 0x0001u) != 0, "GetStringTypeW 'A' is C1_UPPER");
    CHECK((mem_rd16(p->cpu.mem, dst_va + 2) & 0x0004u) != 0, "GetStringTypeW '9' is C1_DIGIT");
    CHECK((mem_rd16(p->cpu.mem, dst_va + 4) & 0x0008u) != 0, "GetStringTypeW ' ' is C1_SPACE");

    // 2. FlsAlloc / FlsSetValue / FlsGetValue / FlsFree real slot persistence
    uint32_t fls_alloc_arg[1] = { 0u };
    uint32_t slot = call_stdcall_thunk(p, "KERNEL32.DLL", "FlsAlloc", fls_alloc_arg, 1, &delta);
    CHECK(slot != 0xFFFFFFFFu && delta == 0u, "FlsAlloc valid slot");
    uint32_t fls_set_args[2] = { slot, 0xCAFEBABEu };
    ok = call_stdcall_thunk(p, "KERNEL32.DLL", "FlsSetValue", fls_set_args, 2, &delta);
    CHECK(ok == 1u && delta == 0u, "FlsSetValue");
    uint32_t fls_get_args[1] = { slot };
    uint32_t got = call_stdcall_thunk(p, "KERNEL32.DLL", "FlsGetValue", fls_get_args, 1, &delta);
    CHECK(got == 0xCAFEBABEu && delta == 0u, "FlsGetValue roundtrip");
    ok = call_stdcall_thunk(p, "KERNEL32.DLL", "FlsFree", fls_get_args, 1, &delta);
    CHECK(ok == 1u && delta == 0u, "FlsFree");

    // 3. Real semaphore counting (CreateSemaphoreW / ReleaseSemaphore / WaitForSingleObject)
    uint32_t sem_args[4] = { 0u, 0u, 4u, 0u };
    uint32_t hsem = call_stdcall_thunk(p, "unicows.dll", "CreateSemaphoreW", sem_args, 4, &delta);
    CHECK(hsem != 0u && delta == 0u, "CreateSemaphoreW");
    uint32_t prev_va = ww_heap_alloc(p, 8, true);
    uint32_t rel_args[3] = { hsem, 2u, prev_va };
    ok = call_stdcall_thunk(p, "KERNEL32.DLL", "ReleaseSemaphore", rel_args, 3, &delta);
    CHECK(ok == 1u && mem_rd32(p->cpu.mem, prev_va) == 0u && delta == 0u, "ReleaseSemaphore");
    uint32_t wait_args[2] = { hsem, 0u };
    uint32_t w1 = call_stdcall_thunk(p, "KERNEL32.DLL", "WaitForSingleObject", wait_args, 2, &delta);
    uint32_t w2 = call_stdcall_thunk(p, "KERNEL32.DLL", "WaitForSingleObject", wait_args, 2, &delta);
    uint32_t w3 = call_stdcall_thunk(p, "KERNEL32.DLL", "WaitForSingleObject", wait_args, 2, &delta);
    CHECK(w1 == 0u && w2 == 0u && w3 == 0x00000102u /* WAIT_TIMEOUT */, "Semaphore count 2->1->0->TIMEOUT");

    // 4. Noreturn API unwind via ExitProcess(0) -> clean longjmp (no error callback)
    p->exit_jb_valid = true;
    p->exited = false;
    p->exit_code = -1;
    p->last_error[0] = '\0';
    if (setjmp(p->exit_jb) == 0) {
        uint32_t ep_args[1] = { 0u };
        call_stdcall_thunk(p, "KERNEL32.DLL", "ExitProcess", ep_args, 1, &delta);
        CHECK(false, "ExitProcess must never return");
    }
    p->exit_jb_valid = false;
    CHECK(p->exited && p->exit_code == 0 && p->last_error[0] == '\0', "ExitProcess(0) clean silent exit");
    p->exited = false;

    // 5. Abnormal non-zero ExitProcess / TerminateProcess MUST populate last_error (never silent!)
    p->exit_jb_valid = true;
    p->exited = false;
    p->last_error[0] = '\0';
    if (setjmp(p->exit_jb) == 0) {
        uint32_t tp_args[2] = { 0xFFFFFFFFu, 0xC0000409u };
        call_stdcall_thunk(p, "KERNEL32.DLL", "TerminateProcess", tp_args, 2, &delta);
        CHECK(false, "TerminateProcess must never return");
    }
    p->exit_jb_valid = false;
    CHECK(p->exited && p->last_error[0] != '\0', "TerminateProcess populates last_error for copyable crash dialog");
    p->exited = false;
    p->last_error[0] = '\0';

    // 6. Worker ExitThread unwinds worker_jb ONLY, never exiting main game
    p->worker_jb_valid = true;
    p->exited = false;
    bool worker_returned = false;
    if (setjmp(p->worker_jb) == 0) {
        uint32_t et_args[1] = { 0u };
        call_stdcall_thunk(p, "KERNEL32.DLL", "ExitThread", et_args, 1, &delta);
        CHECK(false, "ExitThread must unwind worker_jb");
    } else {
        worker_returned = true;
    }
    p->worker_jb_valid = false;
    CHECK(worker_returned && !p->exited, "ExitThread inside worker unwinds worker only (main game stays alive)");
}

static void test_runtime_crash_guards(WWProcess* p) {
    // 1. Bounded op_repne_scasb with ecx = 0xFFFFFFFF (strlen idiom)
    uint32_t str_va = ww_heap_alloc(p, 32, true);
    memcpy(p->cpu.mem + str_va, "Westward2", 10);
    p->cpu.eax = 0u;
    p->cpu.edi = str_va;
    p->cpu.ecx = 0xFFFFFFFFu;
    p->cpu.eflags = 0u;
    op_repne_scasb(&p->cpu);
    CHECK(p->cpu.edi == str_va + 10u && p->cpu.ecx == 0xFFFFFFFFu - 10u && cc_zf(&p->cpu),
          "Bounded op_repne_scasb finds NUL with ecx=0xFFFFFFFF");

    // 2. alu_div32(0) triggers clean recomp_unimplemented trap instead of SIGFPE/UB
    p->exit_jb_valid = true;
    p->exited = false;
    p->last_error[0] = '\0';
    p->cpu.eax = 100u;
    p->cpu.edx = 0u;
    if (setjmp(p->exit_jb) == 0) {
        alu_div32(&p->cpu, 0u);
        CHECK(false, "alu_div32(0) must trap cleanly");
    }
    p->exit_jb_valid = false;
    CHECK(p->exited && strstr(p->last_error, "divide by zero") != NULL,
          "alu_div32(0) traps cleanly with copyable error");
    p->exited = false;
    p->last_error[0] = '\0';

    // 3. Exact PE section, TEB, & heap_next bounds in ww2_hooks_va_readable()
    CHECK(!ww2_hooks_va_readable(p, 0x003FFFFCu, 4u), "Unmapped VA below image base rejected");
    CHECK(ww2_hooks_va_readable(p, 0x00400000u, 4u),  "Mapped PE header sec[0] 0x400000 accepted");
    CHECK(ww2_hooks_va_readable(p, 0x00401000u, 4u),  ".text start 0x401000 accepted");
    CHECK(!ww2_hooks_va_readable(p, 0x009C7800u, 4u), "Unmapped PE gap 0x9C7800 rejected");
    CHECK(ww2_hooks_va_readable(p, 0x009C8000u, 4u),  ".rsrc start 0x9C8000 accepted");
    CHECK(ww2_hooks_va_readable(p, str_va, 16u),      "Allocated heap ptr accepted");
    CHECK(!ww2_hooks_va_readable(p, p->heap_next + 0x1000u, 4u), "Unallocated VA above heap_next rejected");

    // 4. Universal __RTDynamicCast validator (ww2_rtti_inptr_valid) + bandit-kill repro (*inptr == 1)
    uint32_t obj_va = ww_heap_alloc(p, 64, true);
    mem_wr32(p->cpu.mem, obj_va, 0x00000001u); // exact bandit-kill trace: *0x093d90a0 == 0x00000001 -> guest_va=0xfffffffd
    CHECK(!ww2_rtti_inptr_valid(&p->cpu, 0u), "RTTI rejects NULL inptr");
    CHECK(!ww2_rtti_inptr_valid(&p->cpu, obj_va), "RTTI rejects *inptr==1 (bandit-kill SIGSEGV repro)");
    CHECK(!ww2_rtti_inptr_valid(&p->cpu, 0xDEADBEEFu), "RTTI rejects unmapped inptr");
    CHECK(!ww2_rtti_inptr_valid(&p->cpu, p->heap_next + 0x2000u), "RTTI rejects OOB heap inptr");
    mem_wr32(p->cpu.mem, obj_va, str_va); // fake vtable in heap (outside .rdata)
    CHECK(!ww2_rtti_inptr_valid(&p->cpu, obj_va), "RTTI rejects non-.rdata vtable");

    // Synthetic valid .rdata vtable + COL + CHD + .data TD passes validation
    ww_guest_protect_rw(p, 0x007a9000u, 0x1000u);
    ww_guest_protect_rw(p, 0x00803000u, 0x1000u);
    uint32_t fake_vt  = 0x007a975cu; // SLSelectIcon vtable VA
    uint32_t fake_col = 0x00803504u;
    uint32_t fake_chd = 0x00803518u;
    uint32_t fake_td  = 0x00860a3cu;
    mem_wr32(p->cpu.mem, fake_vt - 4u, fake_col);
    mem_wr32(p->cpu.mem, fake_col + 0u, 0u);        // signature == 0
    mem_wr32(p->cpu.mem, fake_col + 4u, 0u);        // offset == 0
    mem_wr32(p->cpu.mem, fake_col + 8u, 0u);        // cdOffset == 0
    mem_wr32(p->cpu.mem, fake_col + 12u, fake_td);  // pTypeDescriptor in .data
    mem_wr32(p->cpu.mem, fake_col + 16u, fake_chd); // pClassDescriptor in .rdata
    mem_wr32(p->cpu.mem, obj_va, fake_vt);
    CHECK(ww2_rtti_inptr_valid(&p->cpu, obj_va), "RTTI accepts valid .rdata vtable + COL + CHD + .data TD");

    // 5. CRT SEH read-probe (sub_707ae5 -> ww2_seh_probe_read32)
    CHECK(ww2_seh_probe_read32(&p->cpu, obj_va) == 1u, "SEH read-probe returns 1 for readable heap ptr");
    CHECK(ww2_seh_probe_read32(&p->cpu, 0u) == 0u,     "SEH read-probe returns 0 for NULL");
    CHECK(ww2_seh_probe_read32(&p->cpu, 0xDEADBEEFu) == 0u, "SEH read-probe returns 0 for unmapped ptr");

    // 6. Guarded Interlocked* Win32 shims with NULL pointer (no SIGSEGV)
    uint32_t delta = 999;
    uint32_t null_args[2] = { 0u, 42u };
    CHECK(call_stdcall_thunk(p, "KERNEL32.dll", "InterlockedIncrement", null_args, 1, &delta) == 0u && delta == 0u,
          "InterlockedIncrement(NULL) safely returns 0");
    CHECK(call_stdcall_thunk(p, "KERNEL32.dll", "InterlockedDecrement", null_args, 1, &delta) == 0u && delta == 0u,
          "InterlockedDecrement(NULL) safely returns 0");
    CHECK(call_stdcall_thunk(p, "KERNEL32.dll", "InterlockedExchange", null_args, 2, &delta) == 0u && delta == 0u,
          "InterlockedExchange(NULL, 42) safely returns 0");

    // 7. RaiseException decodes MSVC C++ ThrowInfo class name cleanly
    uint32_t exc_args = ww_heap_alloc(p, 16, true);
    uint32_t ti_va    = ww_heap_alloc(p, 16, true);
    uint32_t cta_va   = ww_heap_alloc(p, 16, true);
    uint32_t ct_va    = ww_heap_alloc(p, 16, true);
    uint32_t td_va    = ww_heap_alloc(p, 64, true);
    memcpy(p->cpu.mem + td_va + 8u, ".?AVout_of_range@std@@", 23);
    mem_wr32(p->cpu.mem, ct_va + 4u, td_va);
    mem_wr32(p->cpu.mem, cta_va + 4u, ct_va);
    mem_wr32(p->cpu.mem, ti_va + 12u, cta_va);
    mem_wr32(p->cpu.mem, exc_args + 8u, ti_va);
    p->exit_jb_valid = true;
    p->exited = false;
    p->last_error[0] = '\0';
    if (setjmp(p->exit_jb) == 0) {
        uint32_t r_args[4] = { 0xE06D7363u, 1u, 3u, exc_args };
        call_stdcall_thunk(p, "KERNEL32.dll", "RaiseException", r_args, 4, &delta);
        CHECK(false, "RaiseException must trap cleanly");
    }
    p->exit_jb_valid = false;
    CHECK(p->exited && strstr(p->last_error, ".?AVout_of_range@std@@") != NULL,
          "RaiseException(0xE06D7363) decodes MSVC C++ exception class name");
    p->exited = false;
    p->last_error[0] = '\0';

    // 8. Unsigned Vector/SimSet loop-latch safety under mid-iteration last-element deletion & reallocation
    {
        uint32_t base = 0x06001000u, cnt = 3u;
        uint32_t iter = base + 2u * 4u; // pointing at last element index 2
        cnt = 2u;                       // last element deleted itself during iteration
        iter += 4u;                     // iterator steps to &arr[3] while end is &arr[2]
        uint32_t end = base + cnt * 4u;
        (void)alu_sub32(&p->cpu, iter, end);
        CHECK(!(iter >= base && cc_b(&p->cpu)), "Hardened forward Vector latch exits when last element deletes itself");
        uint32_t new_base = 0x06009000u; // vector reallocated to higher address
        uint32_t new_end  = new_base + 4u * 4u;
        (void)alu_sub32(&p->cpu, iter, new_end);
        CHECK(!(iter >= new_base && cc_b(&p->cpu)), "Hardened forward Vector latch exits when buffer reallocates");
        uint32_t b_iter = base - 4u;    // backward loop underflow below base
        (void)alu_sub32(&p->cpu, b_iter, base);
        CHECK(!cc_a(&p->cpu), "Hardened backward Vector latch exits on underflow below base");
    }
}

static void test_gl_and_al_abi(WWProcess* p) {
    uint32_t delta = 999;

    // 1. OpenGL _glOrtho@48 (decorated stdcall name + 6x 64-bit GLdouble = 12 stack slots)
    double vals[6] = { 0.0, 1024.0, 768.0, 0.0, -1.0, 1.0 };
    uint32_t args[12];
    memcpy(args, vals, sizeof(vals));
    call_stdcall_thunk(p, "opengl2d3d.dll", "_glOrtho@48", args, 12, &delta);
    CHECK(delta == 0u, "opengl2d3d!_glOrtho@48 popped exactly 48 bytes");

    // 2. OpenAL __cdecl (caller cleans stack: delta must be -8 for 2 args!)
    uint32_t buf_va = ww_heap_alloc(p, 16, true);
    uint32_t al_va = ww_register_thunk(p, "OpenAL32.dll", "alGenBuffers");
    uint32_t esp0 = p->cpu.esp;
    push_u32(p, buf_va);
    push_u32(p, 2u);
    push_u32(p, 0x00401234u);
    recomp_import_call(&p->cpu, al_va, "OpenAL32.dll", "alGenBuffers");
    CHECK(p->cpu.esp == esp0 - 8u, "OpenAL32!alGenBuffers is __cdecl (ret leaves args on stack)");
    p->cpu.esp = esp0;
    uint32_t b0 = mem_rd32(p->cpu.mem, buf_va);
    uint32_t b1 = mem_rd32(p->cpu.mem, buf_va + 4);
    CHECK(b0 > 0 && b1 > 0 && b0 != b1, "alGenBuffers allocated 2 distinct buffer IDs");
}

static void test_hooks_gate(WWProcess* p) {
    // Synthesize minimal Torque GuiCanvas at 0x008f3a08 to verify strict PlayGui gating
    uint32_t canvas_va = ww_heap_alloc(p, 0x190, true);
    uint32_t list_va   = ww_heap_alloc(p, 32, true);
    uint32_t root_va   = ww_heap_alloc(p, 0xC0, true);
    uint32_t modal_va  = ww_heap_alloc(p, 0xC0, true);
    uint32_t name_menu = ww_heap_alloc(p, 32, true);
    uint32_t name_play = ww_heap_alloc(p, 32, true);
    uint32_t name_dlg  = ww_heap_alloc(p, 32, true);
    memcpy(p->cpu.mem + name_menu, "MainMenuGui", 12);
    memcpy(p->cpu.mem + name_play, "PlayGui", 8);
    memcpy(p->cpu.mem + name_dlg,  "GameMenuGui", 12);

    // Protect 0x008f3000, 0x008ec000, 0x0088b000, 0x00869000, 0x0089e000, and 0x00991000 for test globals
    ww_guest_protect_rw(p, 0x008f3000u, 0x1000u);
    ww_guest_protect_rw(p, 0x008ec000u, 0x1000u);
    ww_guest_protect_rw(p, 0x0088b000u, 0x1000u);
    ww_guest_protect_rw(p, 0x00869000u, 0x1000u);
    ww_guest_protect_rw(p, 0x0089e000u, 0x1000u);
    ww_guest_protect_rw(p, 0x00991000u, 0x1000u);
    mem_wr_f32(p->cpu.mem, 0x008694d8u, 800.0f);
    mem_wr_f32(p->cpu.mem, 0x008694dcu, 600.0f);
    mem_wr_f32(p->cpu.mem, 0x008694e0u, 1024.0f);
    mem_wr_f32(p->cpu.mem, 0x008694e4u, 768.0f);
    mem_wr_f32(p->cpu.mem, 0x008694d0u, 1.0f);
    mem_wr_f32(p->cpu.mem, 0x008694d4u, 1.0f);
    mem_wr32(p->cpu.mem, 0x008f3a08u, canvas_va);
    mem_wr32(p->cpu.mem, canvas_va + 0x40u, list_va);
    mem_wr32(p->cpu.mem, list_va + 0u, root_va);
    mem_wr32(p->cpu.mem, list_va + 4u, modal_va);

    // Case 1: MainMenuGui -> IN_GAME must be FALSE
    mem_wr32(p->cpu.mem, canvas_va + 0x38u, 1u);
    mem_wr32(p->cpu.mem, root_va + 0x08u, name_menu);
    ww2_hooks_tick(p);
    CHECK((ww_get_ui_state(p) & WW_STATE_IN_GAME) == 0u, "MainMenuGui must NOT enable touch controls");

    // Case 2: PlayGui alone -> IN_GAME must be TRUE
    mem_wr32(p->cpu.mem, root_va + 0x08u, name_play);
    ww2_hooks_tick(p);
    CHECK((ww_get_ui_state(p) & WW_STATE_IN_GAME) != 0u, "PlayGui alone must enable touch controls");

    // Case 3: PlayGui + GameMenuGui modal -> IN_GAME must be FALSE
    mem_wr32(p->cpu.mem, canvas_va + 0x38u, 2u);
    mem_wr32(p->cpu.mem, modal_va + 0x08u, name_dlg);
    ww2_hooks_tick(p);
    CHECK((ww_get_ui_state(p) & WW_STATE_IN_GAME) == 0u, "Pause menu modal must hide touch controls");

    // Case 4: PlayGui + damped analog compass pad -> smoothly ramps to 0.45x default speed
    mem_wr32(p->cpu.mem, canvas_va + 0x38u, 1u);
    ww_set_camera_pad_vec(p, 500, -1000);
    for (int f = 1; f <= 30; f++) {
        p->frame_count = (uint64_t)f;
        ww2_hooks_tick(p);
    }
    CHECK(fabsf(mem_rd_f32(p->cpu.mem, 0x008ec3d8u) - 0.45f) < 0.01f, "Analog pad Y=-1000 -> mvForwardAction=0.45");
    CHECK(fabsf(mem_rd_f32(p->cpu.mem, 0x008ec3ecu) - 0.225f) < 0.01f, "Analog pad X=+500 -> mvRightAction=0.225");

    // Simulate Torque handleCameraMove() zeroing MoveManager on WM_MOUSEMOVE -> apply_camera_pad restores it!
    mem_wr_f32(p->cpu.mem, 0x008ec3d8u, 0.0f);
    ww2_hooks_apply_camera_pad(p);
    CHECK(fabsf(mem_rd_f32(p->cpu.mem, 0x008ec3d8u) - 0.45f) < 0.01f, "apply_camera_pad restores mvForwardAction after WM_MOUSEMOVE");

    // Release pad -> smoothly damps back to zero
    ww_set_camera_pad_vec(p, 0, 0);
    for (int f = 31; f <= 60; f++) {
        p->frame_count = (uint64_t)f;
        ww2_hooks_tick(p);
    }
    CHECK(mem_rd_f32(p->cpu.mem, 0x008ec3d8u) == 0.0f && mem_rd_f32(p->cpu.mem, 0x008ec3ecu) == 0.0f,
          "Releasing analog pad damps MoveManager floats to zero");

    // Case 5: Building placement detection (0x0088ba38), native BuildingRotate1..3 eligibility,
    // and finger-lift center-park guard (gameplay vs placement vs modal dialogs)
    uint32_t hud_va      = ww_heap_alloc(p, 0x140, true);
    uint32_t rot_va      = ww_heap_alloc(p, 0x140, true);
    uint32_t play_kids   = ww_heap_alloc(p, 16, true);
    uint32_t hud_kids    = ww_heap_alloc(p, 16, true);
    uint32_t name_rot1   = ww_heap_alloc(p, 32, true);
    memcpy(p->cpu.mem + name_rot1, "BuildingRotate1", 16);
    mem_wr32(p->cpu.mem, play_kids, hud_va);
    mem_wr32(p->cpu.mem, root_va + 0x38u, 1u);
    mem_wr32(p->cpu.mem, root_va + 0x40u, play_kids);
    mem_wr32(p->cpu.mem, hud_kids, rot_va);
    mem_wr32(p->cpu.mem, hud_va + 0x38u, 1u);
    mem_wr32(p->cpu.mem, hud_va + 0x40u, hud_kids);
    mem_wr32(p->cpu.mem, rot_va + 0x08u, name_rot1);
    mem_wr8(p->cpu.mem, rot_va + 0x6cu, 1u);  // Visible = true
    mem_wr8(p->cpu.mem, rot_va + 0x124u, 0u); // disabled = false (rotatable!)
    mem_wr8(p->cpu.mem, rot_va + 0x125u, 0u); // locked = false

    p->touch_mode = true;
    p->hw_mouse_active = false;
    mem_wr32(p->cpu.mem, 0x0088ba38u, 0x12345678u);
    ww2_hooks_tick(p);
    CHECK((ww_get_ui_state(p) & WW_STATE_PLACING_BLDG) != 0u, "Attached building sets WW_STATE_PLACING_BLDG");
    CHECK((ww_get_ui_state(p) & WW_STATE_CAN_ROTATE_BLDG) != 0u,
          "Rotatable building (BuildingRotate1 enabled) sets WW_STATE_CAN_ROTATE_BLDG");
    ww_inject_mouse_move(p, 200, 300, false);
    CHECK(p->mouse_x == 200 && p->mouse_y == 300, "Finger lift preserves ghost coords during placement");

    // Fixed-angle building: game script sets BuildingRotate1.disabled = 1 -> CAN_ROTATE_BLDG must clear!
    mem_wr8(p->cpu.mem, rot_va + 0x124u, 1u);
    ww2_hooks_tick(p);
    CHECK((ww_get_ui_state(p) & WW_STATE_PLACING_BLDG) != 0u &&
          (ww_get_ui_state(p) & WW_STATE_CAN_ROTATE_BLDG) == 0u,
          "Fixed-angle building (BuildingRotate1 disabled) clears WW_STATE_CAN_ROTATE_BLDG");

    mem_wr32(p->cpu.mem, 0x0088ba38u, 0u);
    ww2_hooks_tick(p);
    CHECK((ww_get_ui_state(p) & WW_STATE_PLACING_BLDG) == 0u, "Cleared building clears WW_STATE_PLACING_BLDG");
    CHECK((ww_get_ui_state(p) & WW_STATE_CAN_ROTATE_BLDG) == 0u, "Cleared building clears WW_STATE_CAN_ROTATE_BLDG");
    ww_inject_mouse_move(p, 0, 300, false);
    CHECK(p->mouse_x == p->screen_w / 2 && p->mouse_y == p->screen_h / 2,
          "Finger lift parks idle touch cursor at center during active gameplay");

    // Modal dialog open (!in_gameplay_gui): finger lift must preserve dialog button hover/focus!
    mem_wr32(p->cpu.mem, canvas_va + 0x38u, 2u);
    mem_wr32(p->cpu.mem, modal_va + 0x08u, name_dlg);
    ww2_hooks_tick(p);
    ww_inject_mouse_move(p, 640, 290, false);
    CHECK(p->mouse_x == 640 && p->mouse_y == 290,
          "Finger lift in modal dialog preserves button coordinates (no center-park yank)");
    mem_wr32(p->cpu.mem, canvas_va + 0x38u, 1u);
    ww2_hooks_tick(p);

    // Case 6: GuiTextEditCtrl global rect parent-walk (+0x04) & UTF-16 StringBuffer (+0x4e8/+0x4f0)
    uint32_t panel_va = ww_heap_alloc(p, 0x100, true);
    uint32_t edit_va  = ww_heap_alloc(p, 0x580, true);
    uint32_t u16_va   = ww_heap_alloc(p, 32, true);
    mem_wr32(p->cpu.mem, panel_va + 0x04u, canvas_va);
    mem_wr32(p->cpu.mem, panel_va + 0x78u, 150u);
    mem_wr32(p->cpu.mem, panel_va + 0x7cu, 100u);
    mem_wr32(p->cpu.mem, edit_va + 0x00u, 0x007ca0c4u); // GuiTextEditCtrl vtable
    mem_wr32(p->cpu.mem, edit_va + 0x04u, panel_va);
    mem_wr32(p->cpu.mem, edit_va + 0x78u, 210u);
    mem_wr32(p->cpu.mem, edit_va + 0x7cu, 265u);
    mem_wr32(p->cpu.mem, edit_va + 0x80u, 296u);
    mem_wr32(p->cpu.mem, edit_va + 0x84u, 30u);
    mem_wr16(p->cpu.mem, u16_va + 0u, 'H');
    mem_wr16(p->cpu.mem, u16_va + 2u, 'e');
    mem_wr16(p->cpu.mem, u16_va + 4u, 'r');
    mem_wr16(p->cpu.mem, u16_va + 6u, 'o');
    mem_wr16(p->cpu.mem, u16_va + 8u, 0u);
    mem_wr32(p->cpu.mem, edit_va + 0x4e8u, 5u);
    mem_wr32(p->cpu.mem, edit_va + 0x4f0u, u16_va);
    mem_wr32(p->cpu.mem, canvas_va + 0xa8u, edit_va);
    ww2_hooks_tick(p);
    CHECK(p->ime_visible && p->ime_x == 360 && p->ime_y == 365 && p->ime_w == 296 && p->ime_h == 30,
          "GuiTextEditCtrl parent-chain global screen rect");
    CHECK(strcmp(p->ime_text, "Hero") == 0, "GuiTextEditCtrl UTF-16 StringBuffer extraction");
    mem_wr32(p->cpu.mem, canvas_va + 0xa8u, 0u);

    // Case 7: In-game-only Hor+ widescreen switch (PlayGui -> 1366x768, MainMenuGui -> 1024x768)
    uint32_t wide_play = ww_heap_alloc(p, 0x220, true);
    mem_wr32(p->cpu.mem, wide_play + 0x08u, name_play);
    mem_wr_f32(p->cpu.mem, wide_play + 0x1dcu, 0.0f);
    mem_wr_f32(p->cpu.mem, wide_play + 0x1f0u, 0.78539816f); // 45 deg base horizontal FOV
    mem_wr32(p->cpu.mem, list_va + 0u, wide_play);
    mem_wr32(p->cpu.mem, 0x00991834u, 1024u);
    mem_wr32(p->cpu.mem, 0x00991838u, 768u);
    atomic_store(&p->wide_game_w, 1366);
    ww2_hooks_pre_render(p);
    CHECK(mem_rd32(p->cpu.mem, 0x00991834u) == 1366u && p->screen_w == 1366,
          "PlayGui widens windowSize.x to 1366 in-game");
    CHECK(fabsf(mem_rd_f32(p->cpu.mem, 0x008694d0u) - (1366.0f / 1024.0f)) < 0.002f,
          "PlayGui Wide 16:9 syncs gIconScaleX (0x008694d0) 1:1 with window width");
    float wide_fov = mem_rd_f32(p->cpu.mem, wide_play + 0x1dcu);
    CHECK(wide_fov > 57.0f && wide_fov < 59.0f, "PlayGui Hor+ mForceFOV widens 45 deg -> ~57.8 deg");

    // Switch back to MainMenuGui -> must snap cleanly back to 1024x768 & gIconScaleX=1.0!
    mem_wr32(p->cpu.mem, list_va + 0u, root_va);
    mem_wr32(p->cpu.mem, root_va + 0x08u, name_menu);
    ww2_hooks_pre_render(p);
    CHECK(mem_rd32(p->cpu.mem, 0x00991834u) == 1024u && p->screen_w == 1024,
          "MainMenuGui snaps windowSize.x cleanly back to 1024");
    CHECK(fabsf(mem_rd_f32(p->cpu.mem, 0x008694d0u) - 1.0f) < 0.002f,
          "MainMenuGui restores gIconScaleX back to 1.0");

    // Case 8: Live gSelection global RB-tree tracking at 0x0088bf40 (key 0 = $SELECT_ID)
    // Back in PlayGui: synthesize MSVC8 std::map with head sentinel, root(key=1), left(key=0) -> SLSelectionList
    mem_wr32(p->cpu.mem, root_va + 0x08u, name_play);
    uint32_t gsel_map   = ww_heap_alloc(p, 0x10, true);
    uint32_t rb_head    = ww_heap_alloc(p, 0x20, true);
    uint32_t rb_root    = ww_heap_alloc(p, 0x20, true);
    uint32_t rb_key0    = ww_heap_alloc(p, 0x20, true);
    uint32_t sel_list   = ww_heap_alloc(p, 0x40, true);
    uint32_t sel_vec    = ww_heap_alloc(p, 0x10, true);
    // Sentinel _Myhead: _Isnil = 1, _Parent (+4) = rb_root
    mem_wr8(p->cpu.mem,  rb_head + 0x1du, 1u);
    mem_wr32(p->cpu.mem, rb_head + 0x04u, rb_root);
    // Root node: key=1, left=rb_key0, right=rb_head, _Isnil=0
    mem_wr32(p->cpu.mem, rb_root + 0x00u, rb_key0);
    mem_wr32(p->cpu.mem, rb_root + 0x08u, rb_head);
    mem_wr32(p->cpu.mem, rb_root + 0x0cu, 1u);
    mem_wr8(p->cpu.mem,  rb_root + 0x1du, 0u);
    // Left child node: key=0 ($SELECT_ID), value (+0x10) = sel_list, left/right = rb_head, _Isnil=0
    mem_wr32(p->cpu.mem, rb_key0 + 0x00u, rb_head);
    mem_wr32(p->cpu.mem, rb_key0 + 0x08u, rb_head);
    mem_wr32(p->cpu.mem, rb_key0 + 0x0cu, 0u);
    mem_wr32(p->cpu.mem, rb_key0 + 0x10u, sel_list);
    mem_wr8(p->cpu.mem,  rb_key0 + 0x1du, 0u);
    mem_wr32(p->cpu.mem, gsel_map + 0x04u, rb_head);
    mem_wr32(p->cpu.mem, sel_list + 0x38u, sel_vec);
    mem_wr32(p->cpu.mem, sel_vec + 0x04u, 0x06100000u); // begin
    mem_wr32(p->cpu.mem, sel_vec + 0x08u, 0x06100004u); // end (1 selected settler)
    mem_wr32(p->cpu.mem, 0x0088bf40u, gsel_map);
    ww2_hooks_tick(p);
    CHECK((ww_get_ui_state(p) & WW_STATE_HAS_SELECTION) != 0u,
          "Selected settler in gSelection[0] sets WW_STATE_HAS_SELECTION");

    // Deselect settler (end == begin) -> WW_STATE_HAS_SELECTION must clear!
    mem_wr32(p->cpu.mem, sel_vec + 0x08u, 0x06100000u);
    ww2_hooks_tick(p);
    CHECK((ww_get_ui_state(p) & WW_STATE_HAS_SELECTION) == 0u,
          "Cleared gSelection[0] selection clears WW_STATE_HAS_SELECTION");
    mem_wr32(p->cpu.mem, 0x0088bf40u, 0u);
}

static void test_keyboard_mapping(WWProcess* p) {
    uint32_t d = 0;
    // MAPVK_VSC_TO_VK (type=1): critical for Torque WinInput::buildCharMap (sub_5f8fd0)
    {
        uint32_t a[2] = { 0x13u, 1u }; // scancode 0x13 -> VK_R ('R')
        CHECK(call_stdcall_thunk(p, "USER32.dll", "MapVirtualKeyW", a, 2, &d) == (uint32_t)'R' && d == 0,
              "MapVirtualKeyW(0x13, VSC_TO_VK) == 'R'");
    }
    {
        uint32_t a[2] = { 0x30u, 1u }; // scancode 0x30 -> VK_B ('B')
        CHECK(call_stdcall_thunk(p, "USER32.dll", "MapVirtualKeyW", a, 2, &d) == (uint32_t)'B' && d == 0,
              "MapVirtualKeyW(0x30, VSC_TO_VK) == 'B'");
    }
    {
        uint32_t a[2] = { 0x11u, 1u }; // scancode 0x11 -> VK_W ('W')
        CHECK(call_stdcall_thunk(p, "USER32.dll", "MapVirtualKeyW", a, 2, &d) == (uint32_t)'W' && d == 0,
              "MapVirtualKeyW(0x11, VSC_TO_VK) == 'W'");
    }
    {
        uint32_t a[2] = { (uint32_t)'R', 0u }; // MAPVK_VK_TO_VSC
        CHECK(call_stdcall_thunk(p, "USER32.dll", "MapVirtualKeyA", a, 2, &d) == 0x13u && d == 0,
              "MapVirtualKeyA('R', VK_TO_VSC) == 0x13");
    }
    {
        uint32_t a[2] = { 0xBDu, 2u }; // MAPVK_VK_TO_CHAR
        CHECK(call_stdcall_thunk(p, "USER32.dll", "MapVirtualKeyA", a, 2, &d) == (uint32_t)'-' && d == 0,
              "MapVirtualKeyA(VK_OEM_MINUS, VK_TO_CHAR) == '-'");
    }

    // ToAscii / ToUnicode: unshifted, shifted, and Ctrl+Alt (buildCharMap AltGr probe)
    uint32_t ks_va  = ww_heap_alloc(p, 256, true);
    uint32_t out_va = ww_heap_alloc(p, 16, true);
    {
        uint32_t a[5] = { (uint32_t)'R', 0x13u, ks_va, out_va, 0u };
        uint32_t n = call_stdcall_thunk(p, "USER32.dll", "ToAscii", a, 5, &d);
        CHECK(n == 1u && mem_rd16(p->cpu.mem, out_va) == (uint16_t)'r' && d == 0,
              "ToAscii('R', unshifted) -> 'r'");
    }
    mem_wr8(p->cpu.mem, ks_va + 0x10u, 0x80u); // VK_SHIFT down
    {
        uint32_t a[5] = { (uint32_t)'R', 0x13u, ks_va, out_va, 0u };
        uint32_t n = call_stdcall_thunk(p, "USER32.dll", "ToAscii", a, 5, &d);
        CHECK(n == 1u && mem_rd16(p->cpu.mem, out_va) == (uint16_t)'R' && d == 0,
              "ToAscii('R', shifted) -> 'R'");
    }
    {
        uint32_t a[6] = { (uint32_t)'1', 0x02u, ks_va, out_va, 3u, 0u };
        uint32_t n = call_stdcall_thunk(p, "USER32.dll", "ToUnicode", a, 6, &d);
        CHECK(n == 1u && mem_rd16(p->cpu.mem, out_va) == (uint16_t)'!' && d == 0,
              "ToUnicode('1', shifted) -> '!'");
    }
    mem_wr8(p->cpu.mem, ks_va + 0x10u, 0x00u);
    mem_wr8(p->cpu.mem, ks_va + 0x11u, 0x80u); // VK_CONTROL
    mem_wr8(p->cpu.mem, ks_va + 0x12u, 0x80u); // VK_MENU (AltGr)
    {
        uint32_t a[5] = { (uint32_t)'R', 0x13u, ks_va, out_va, 0u };
        uint32_t n = call_stdcall_thunk(p, "USER32.dll", "ToAscii", a, 5, &d);
        CHECK(n == 0u && mem_rd16(p->cpu.mem, out_va) == 0u && d == 0,
              "ToAscii('R', Ctrl+Alt) returns 0 for US-QWERTY");
    }

    // Verify PS/2 scancode encoding in ww_inject_key for F2 (Hero), PageUp/Down, -/=, F12
    {
        const struct { uint32_t vk; uint32_t sc; bool ext; } cases[] = {
            { 0x71u, 0x3Cu, false }, // VK_F2 (Hero)
            { 0x21u, 0x49u, true  }, // VK_PRIOR (PageUp)
            { 0x22u, 0x51u, true  }, // VK_NEXT (PageDown)
            { 0xBDu, 0x0Cu, false }, // VK_OEM_MINUS
            { 0xBBu, 0x0Du, false }, // VK_OEM_PLUS
            { 0x7Bu, 0x58u, false }, // VK_F12
        };
        WWWinMsg m;
        while (ww_peek_msg(p, &m, true)) {}
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            ww_inject_key(p, cases[i].vk, true);
            CHECK(ww_peek_msg(p, &m, true) && m.msg == 0x0100u && m.wparam == cases[i].vk,
                  "ww_inject_key posts WM_KEYDOWN");
            uint32_t got_sc = (m.lparam >> 16) & 0xFFu;
            bool got_ext = ((m.lparam >> 24) & 1u) != 0u;
            CHECK(got_sc == cases[i].sc && got_ext == cases[i].ext,
                  "ww_inject_key encodes exact PS/2 scancode & extended bit");
        }
    }
}

static uint32_t g_mock_delete_notify_calls = 0;
static uint32_t g_mock_delete_notify_fn = 0;
static uint32_t g_mock_delete_notify_self = 0;
static void mock_on_delete_notify(CpuContext* ctx, uint32_t fn) {
    g_mock_delete_notify_calls++;
    g_mock_delete_notify_fn = fn;
    g_mock_delete_notify_self = mem_rd32(ctx->mem, ctx->esp + 4u);
    (void)pop32(ctx); // return address
    ctx->esp += 4u;   // __thiscall ret 4
}

static uint32_t g_mock_db_grp_va = 0;
static uint32_t g_mock_db_deleted = 0;
static void mock_delete_datablock(CpuContext* ctx) {
    g_mock_db_deleted++;
    // Simulate cascading deletion removing 2 items at once when count >= 2
    uint32_t cnt = mem_rd32(ctx->mem, g_mock_db_grp_va + 0x38u);
    mem_wr32(ctx->mem, g_mock_db_grp_va + 0x38u, cnt >= 2u ? cnt - 2u : 0u);
    (void)pop32(ctx);
}

static void test_sim_shutdown_guards(WWProcess* p) {
    ww_guest_protect_rw(p, 0x0089d000u, 0x2000u);
    ww_guest_protect_rw(p, 0x00861000u, 0x1000u);
    ww_guest_protect_rw(p, 0x007a9000u, 0x1000u);
    ww_guest_protect_rw(p, 0x00803000u, 0x1000u);
    mem_wr32(p->cpu.mem, 0x0089ddf8u, 0u); // clear gNotifyFreeList

    // Synthetic valid RTTI vtable (0x007a975c) with onDeleteNotify (+0x34) = 0x004e0123
    uint32_t fake_vt  = 0x007a975cu;
    uint32_t fake_col = 0x00803504u;
    uint32_t fake_chd = 0x00803518u;
    uint32_t fake_td  = 0x00860a3cu;
    mem_wr32(p->cpu.mem, fake_vt - 4u, fake_col);
    mem_wr32(p->cpu.mem, fake_vt + 0x34u, 0x004e0123u);
    mem_wr32(p->cpu.mem, fake_col + 0u, 0u);
    mem_wr32(p->cpu.mem, fake_col + 4u, 0u);
    mem_wr32(p->cpu.mem, fake_col + 8u, 0u);
    mem_wr32(p->cpu.mem, fake_col + 12u, fake_td);
    mem_wr32(p->cpu.mem, fake_col + 16u, fake_chd);

    // 1. Exact reproduction of v1.1.0 ExitGameGui crash: freed subscriber (*obj == 0xFFFFFFFF)
    //    followed by a valid subscriber AND a SimObjectPtr clear node!
    uint32_t self_obj  = ww_heap_alloc(p, 0x40, true);
    uint32_t dead_sub  = ww_heap_alloc(p, 0x40, true);
    uint32_t live_sub  = ww_heap_alloc(p, 0x40, true);
    uint32_t ptr_slot  = ww_heap_alloc(p, 0x10, true);
    uint32_t n_dead    = ww_heap_alloc(p, 0x10, true);
    uint32_t n_live    = ww_heap_alloc(p, 0x10, true);
    uint32_t n_ptr     = ww_heap_alloc(p, 0x10, true);
    uint32_t n_back    = ww_heap_alloc(p, 0x10, true);

    mem_wr32(p->cpu.mem, dead_sub, 0xFFFFFFFFu); // exact freed vtable from crash report!
    mem_wr32(p->cpu.mem, live_sub, fake_vt);
    mem_wr32(p->cpu.mem, ptr_slot, self_obj);

    // live_sub's ClearNotify back-link pointing to self_obj
    mem_wr32(p->cpu.mem, n_back + 0u, 0u); // ClearNotify
    mem_wr32(p->cpu.mem, n_back + 4u, self_obj);
    mem_wr32(p->cpu.mem, n_back + 8u, 0u);
    mem_wr32(p->cpu.mem, live_sub + 0x1cu, n_back);

    // self_obj->mNotifyList: n_dead -> n_live -> n_ptr
    mem_wr32(p->cpu.mem, n_dead + 0u, 1u); // DeleteNotify -> dead_sub
    mem_wr32(p->cpu.mem, n_dead + 4u, dead_sub);
    mem_wr32(p->cpu.mem, n_dead + 8u, n_live);
    mem_wr32(p->cpu.mem, n_live + 0u, 1u); // DeleteNotify -> live_sub
    mem_wr32(p->cpu.mem, n_live + 4u, live_sub);
    mem_wr32(p->cpu.mem, n_live + 8u, n_ptr);
    mem_wr32(p->cpu.mem, n_ptr  + 0u, 2u); // SimObjectPtr clear
    mem_wr32(p->cpu.mem, n_ptr  + 4u, ptr_slot);
    mem_wr32(p->cpu.mem, n_ptr  + 8u, 0u);
    mem_wr32(p->cpu.mem, self_obj + 0x1cu, n_dead);

    g_mock_delete_notify_calls = 0;
    g_mock_delete_notify_fn = 0;
    g_mock_delete_notify_self = 0;
    p->cpu.ecx = self_obj;
    ww2_sim_process_delete_notifies(&p->cpu, mock_on_delete_notify);
    CHECK(mem_rd32(p->cpu.mem, self_obj + 0x1cu) == 0u, "processDeleteNotifies drains mNotifyList");
    CHECK(g_mock_delete_notify_calls == 1u && g_mock_delete_notify_fn == 0x004e0123u &&
          g_mock_delete_notify_self == self_obj,
          "processDeleteNotifies skips 0xFFFFFFFF freed subscriber and dispatches valid subscriber");
    CHECK(mem_rd32(p->cpu.mem, ptr_slot) == 0u, "processDeleteNotifies clears SimObjectPtr slot");
    CHECK(mem_rd32(p->cpu.mem, live_sub + 0x1cu) == 0u, "processDeleteNotifies unlinks back-link");
    CHECK(mem_rd32(p->cpu.mem, n_dead) == 3u && mem_rd32(p->cpu.mem, n_back) == 3u,
          "processDeleteNotifies recycles dead and back-link notify nodes");

    // 2. freeNotify(NULL) is a safe no-op
    uint32_t fl_before = mem_rd32(p->cpu.mem, 0x0089ddf8u);
    ww2_sim_free_notify(&p->cpu, 0u);
    CHECK(mem_rd32(p->cpu.mem, 0x0089ddf8u) == fl_before, "freeNotify(NULL) is a safe no-op");

    // 3. clearAllNotifications handles freed target (*target == 0xFFFFFFFF) & missing back-link (no NULL deref!)
    uint32_t clr_obj = ww_heap_alloc(p, 0x40, true);
    uint32_t n_c1    = ww_heap_alloc(p, 0x10, true);
    uint32_t n_c2    = ww_heap_alloc(p, 0x10, true);
    mem_wr32(p->cpu.mem, n_c1 + 0u, 0u); // ClearNotify -> dead_sub
    mem_wr32(p->cpu.mem, n_c1 + 4u, dead_sub);
    mem_wr32(p->cpu.mem, n_c1 + 8u, n_c2);
    mem_wr32(p->cpu.mem, n_c2 + 0u, 0u); // ClearNotify -> live_sub (empty list -> missing back-link!)
    mem_wr32(p->cpu.mem, n_c2 + 4u, live_sub);
    mem_wr32(p->cpu.mem, n_c2 + 8u, 0u);
    mem_wr32(p->cpu.mem, clr_obj + 0x1cu, n_c1);
    p->cpu.ecx = clr_obj;
    ww2_sim_clear_all_notifications(&p->cpu);
    CHECK(mem_rd32(p->cpu.mem, clr_obj + 0x1cu) == 0u &&
          mem_rd32(p->cpu.mem, n_c1) == 3u && mem_rd32(p->cpu.mem, n_c2) == 3u,
          "clearAllNotifications survives freed target and missing back-link without NULL deref");

    // 4. deleteDataBlocks tail-pop loop handles cascading deletes and stale tail pointers cleanly
    uint32_t grp = ww_heap_alloc(p, 0x50, true);
    uint32_t arr = ww_heap_alloc(p, 0x20, true);
    mem_wr32(p->cpu.mem, arr + 0u, live_sub);
    mem_wr32(p->cpu.mem, arr + 4u, live_sub);
    mem_wr32(p->cpu.mem, arr + 8u, dead_sub); // stale tail object (*dead_sub == 0xFFFFFFFF)
    mem_wr32(p->cpu.mem, grp + 0x38u, 3u);
    mem_wr32(p->cpu.mem, grp + 0x40u, arr);
    mem_wr32(p->cpu.mem, 0x0089e710u, grp);
    mem_wr32(p->cpu.mem, 0x0089ddfcu, 99u);
    mem_wr32(p->cpu.mem, 0x00861998u, 1u);
    g_mock_db_grp_va = grp;
    g_mock_db_deleted = 0;
    ww2_sim_delete_datablocks(&p->cpu, mock_delete_datablock);
    CHECK(mem_rd32(p->cpu.mem, grp + 0x38u) == 0u && g_mock_db_deleted == 1u,
          "deleteDataBlocks skips stale tail entry and handles cascading 2-for-1 deletion safely");
    CHECK(mem_rd32(p->cpu.mem, 0x0089ddfcu) == 0u && mem_rd32(p->cpu.mem, 0x00861998u) == 3u,
          "deleteDataBlocks sets exact epilogue globals (0x89ddfc=0, 0x861998=3)");
    mem_wr32(p->cpu.mem, 0x0089e710u, 0u);
}

int main(void) {
    test_simd_shifts();

    uint8_t* arena = (uint8_t*)mmap(NULL, 0x100000000ULL, PROT_NONE,
                                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    CHECK(arena != MAP_FAILED, "mmap 4GB arena");

    WWProcess* p = (WWProcess*)calloc(1, sizeof(WWProcess));
    CHECK(p != NULL, "alloc WWProcess");
    const char* tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0]) tmp = "/tmp";
    char save_dir[256];
    snprintf(save_dir, sizeof(save_dir), "%s/ww2_shim_saves", tmp);
    mkdir(save_dir, 0755);
    CHECK(ww_process_init(p, arena, tmp, save_dir, NULL), "ww_process_init");
    p->headless_fast = true;

    test_heap(p);
    test_win32_and_unicows_abi(p);
    test_runtime_crash_guards(p);
    test_gl_and_al_abi(p);
    test_hooks_gate(p);
    test_keyboard_mapping(p);
    test_sim_shutdown_guards(p);

    ww_process_shutdown(p);
    free(p);
    munmap(arena, 0x100000000ULL);
    printf("[SHIM PASS] All %d assertions passed!\n", g_pass);
    return 0;
}
