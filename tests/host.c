#define _GNU_SOURCE
#include "ww2_host.h"
#include <execinfo.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <zlib.h>

static WWProcess* g_crash_proc = NULL;

static void on_crash_sig(int sig, siginfo_t* si, void* uctx) {
    uintptr_t addr = (uintptr_t)si->si_addr;
    uintptr_t base = g_crash_proc ? (uintptr_t)g_crash_proc->cpu.mem : 0;
    int64_t gva = (int64_t)(addr - base);
    fprintf(stderr, "\n[CRASH] sig=%d last_fn=0x%08x last_import=%s!%s\n",
            sig, g_ww2_last_va,
            g_ww2_last_dll ? g_ww2_last_dll : "?",
            g_ww2_last_sym ? g_ww2_last_sym : "?");
    ww2_dump_import_ring(stderr);
    fprintf(stderr, "  si_addr=%p arena=%p guest_va=0x%llx\n",
            si->si_addr, (void*)base, (unsigned long long)gva);
    if (g_crash_proc) {
        CpuContext* c = &g_crash_proc->cpu;
        fprintf(stderr, "  eax=0x%08x ebx=0x%08x ecx=0x%08x edx=0x%08x\n", c->eax, c->ebx, c->ecx, c->edx);
        fprintf(stderr, "  esi=0x%08x edi=0x%08x ebp=0x%08x esp=0x%08x\n", c->esi, c->edi, c->ebp, c->esp);
        fprintf(stderr, "  frames=%llu heap_next=0x%08x esp_now=0x%08x esp_high=0x%08x imports=%u\n",
                (unsigned long long)g_crash_proc->frame_count, g_crash_proc->heap_next,
                g_ww2_esp_now, g_ww2_esp_high, g_ww2_import_count);
    }
    ucontext_t* uc = (ucontext_t*)uctx;
    uintptr_t pc = 0;
#if defined(__aarch64__)
    pc = (uintptr_t)uc->uc_mcontext.pc;
#elif defined(__x86_64__)
    pc = (uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
#endif
    fprintf(stderr, "  fault_pc=0x%lx\n", (unsigned long)pc);
    void* frames[32];
    int nframes = backtrace(frames, 32);
    backtrace_symbols_fd(frames, nframes, 2);
    fflush(stderr);
    _exit(128 + sig);
}

static uint32_t crc32_chunk(const char type[4], const uint8_t* data, size_t len) {
    uint32_t c = (uint32_t)crc32(0L, Z_NULL, 0);
    c = (uint32_t)crc32(c, (const Bytef*)type, 4);
    if (len) c = (uint32_t)crc32(c, (const Bytef*)data, (uInt)len);
    return c;
}

static void write_be32(FILE* f, uint32_t v) {
    uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    fwrite(b, 1, 4, f);
}

static void write_png_chunk(FILE* f, const char type[4], const uint8_t* data, size_t len) {
    write_be32(f, (uint32_t)len);
    fwrite(type, 1, 4, f);
    if (len) fwrite(data, 1, len, f);
    write_be32(f, crc32_chunk(type, data, len));
}

static bool save_rgba_png(const char* path, const uint32_t* rgba, int w, int h) {
    size_t raw_sz = (size_t)h * (1u + (size_t)w * 4u);
    uint8_t* raw = (uint8_t*)malloc(raw_sz);
    if (!raw) return false;
    for (int y = 0; y < h; y++) {
        uint8_t* row = raw + (size_t)y * (1u + (size_t)w * 4u);
        row[0] = 0;
        memcpy(row + 1, rgba + (size_t)y * (size_t)w, (size_t)w * 4u);
    }
    uLongf zsz = compressBound((uLong)raw_sz);
    uint8_t* zbuf = (uint8_t*)malloc(zsz);
    if (!zbuf || compress2(zbuf, &zsz, raw, (uLong)raw_sz, 3) != Z_OK) {
        free(raw); free(zbuf); return false;
    }
    free(raw);
    FILE* f = fopen(path, "wb");
    if (!f) { free(zbuf); return false; }
    static const uint8_t sig[8] = {137,80,78,71,13,10,26,10};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13] = {
        (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
        (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
        8, 6, 0, 0, 0
    };
    write_png_chunk(f, "IHDR", ihdr, 13);
    write_png_chunk(f, "IDAT", zbuf, zsz);
    write_png_chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(zbuf);
    return true;
}

typedef struct {
    WWProcess* proc;
    const char* dump_dir;
    uint32_t dump_every;
    uint64_t t_first_frame_us;
    uint64_t t_last_frame_us;
    uint64_t nonblack_frames;
    uint32_t last_crc;
    bool click_new_game;
    bool touch_tap_mode;
    bool clean_exit_mode;
    bool check_sandbox_mode;
    bool wide_dialog_mode;
    int  wide_width;

    // Automated scenario state machine
    int stage;
    uint64_t stage_frame;
    bool saw_main_menu;
    bool saw_ime_visible;
    bool saw_in_game;
    bool saw_sandbox_gui;
    bool saw_cursor_hidden;
    bool saw_analog_pan;
    bool saw_exit_dialog;
    bool saw_wide_game_menu;
    bool saw_wide_save_dialog;
    bool want_snapshot_now;
    char snapshot_tag[64];
} HostCtx;

static uint64_t host_mono_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)(ts.tv_nsec / 1000);
}

static void inject_click(WWProcess* p, int32_t x, int32_t y, bool touch_instant) {
    // Always position cursor at (x, y) before LMB down (zero prior hover frames in touch mode!)
    ww_inject_mouse_move(p, x, y, touch_instant);
    ww_inject_mouse_button(p, 1, true, x, y, false);
    ww_inject_mouse_button(p, 1, false, x, y, false);
}

static bool host_want_frame_readback(void* user, uint64_t f) {
    HostCtx* hc = (HostCtx*)user;
    if (hc->want_snapshot_now) return true;
    if (f == 1 || f == 60 || f == hc->proc->max_frames) return true;
    if (hc->dump_every > 0 && (f % hc->dump_every) == 0) return true;
    return false;
}

static void step_automation(HostCtx* hc, uint64_t f) {
    WWProcess* p = hc->proc;
    const char* root = p->root_gui_name;
    const char* top  = p->top_gui_name;
    int layers       = p->canvas_layers;
    uint32_t ui      = ww_get_ui_state(p);

    if (strcmp(root, "MainMenuGui") == 0 && layers == 1) {
        hc->saw_main_menu = true;
        // Never allow touch controls on MainMenuGui!
        if ((ui & WW_STATE_IN_GAME) != 0) {
            snprintf(p->last_error, sizeof(p->last_error), "IN_GAME flag set on MainMenuGui!");
            ww2_exit_unwind(p, 1);
        }
    }
    if ((ui & WW_STATE_IME_VISIBLE) != 0) hc->saw_ime_visible = true;
    if ((ui & WW_STATE_IN_GAME) != 0) hc->saw_in_game = true;
    if (strcmp(top, "SandboxMapGui") == 0) hc->saw_sandbox_gui = true;

    // 1. Clean Exit CTest: MainMenuGui -> click EXIT -> ExitGameGui -> click YES -> clean rc=0
    if (hc->clean_exit_mode) {
        if (strcmp(top, "NotificationGui") == 0) {
            // Reset timer while one-time auto-settings benchmark dialog is open
            hc->stage = 0;
            hc->stage_frame = f;
            return;
        }
        if (hc->stage == 0 && strcmp(root, "MainMenuGui") == 0 && layers == 1) {
            hc->stage = 1;
            hc->stage_frame = f;
        } else if (hc->stage == 1 && strcmp(root, "MainMenuGui") == 0 && layers == 1 && f >= hc->stage_frame + 45) {
            // MainMenuGui EXIT sign: pos=(705, 681) extent=(174, 60) -> center (792, 711)
            fprintf(stderr, "[host] CleanExit: clicking MainMenu EXIT (792, 711) at frame %llu\n", (unsigned long long)f);
            inject_click(p, 792, 711, false);
            hc->stage = 2;
            hc->stage_frame = f;
        } else if (hc->stage == 2 && strcmp(top, "ExitGameGui") == 0) {
            hc->saw_exit_dialog = true;
            hc->stage = 3;
            hc->stage_frame = f;
            hc->want_snapshot_now = true;
            snprintf(hc->snapshot_tag, sizeof(hc->snapshot_tag), "exit_dialog");
        } else if (hc->stage == 2 && strcmp(root, "MainMenuGui") == 0 && layers == 1 && f >= hc->stage_frame + 60) {
            // Retry click if MainMenuGui was still animating in
            hc->stage = 1;
            hc->stage_frame = f;
        } else if (hc->stage == 3 && strcmp(top, "ExitGameGui") == 0 && f >= hc->stage_frame + 20) {
            // ExitGameGui YES button: pos=(590, 450) extent=(138, 46) -> center (659, 473)
            fprintf(stderr, "[host] CleanExit: clicking ExitGameGui YES (659, 473) at frame %llu\n", (unsigned long long)f);
            inject_click(p, 659, 473, false);
            hc->stage = 4;
            hc->stage_frame = f;
        } else if (hc->stage == 4 && strcmp(top, "ExitGameGui") == 0 && f >= hc->stage_frame + 45) {
            // Retry YES click if ExitGameGui fade-in was still locking input
            hc->stage = 3;
            hc->stage_frame = f;
        }
        return;
    }

    // 2. Gameplay Click / Touch Tap / Sandbox CTests
    if (hc->click_new_game || hc->touch_tap_mode || hc->check_sandbox_mode) {
        bool touch = hc->touch_tap_mode;
        // Initial auto-settings NotificationGui (before stage 2) auto-dismisses; later ones have Okay at (512, 457)
        if (strcmp(top, "NotificationGui") == 0) {
            if (hc->stage < 2) {
                hc->stage = 0;
                hc->stage_frame = f;
            } else if (f >= hc->stage_frame + 25) {
                fprintf(stderr, "[host] Auto: dismissing NotificationGui Okay (512, 457) at frame %llu\n", (unsigned long long)f);
                inject_click(p, 512, 457, touch);
                hc->stage_frame = f;
            }
            return;
        }
        if (hc->stage == 0 && strcmp(root, "MainMenuGui") == 0 && layers == 1) {
            hc->stage = 1;
            hc->stage_frame = f;
        } else if (hc->stage == 1 && strcmp(root, "MainMenuGui") == 0 && layers == 1 && f >= hc->stage_frame + 45) {
            // Click PROFILE (808,372, 201x54 -> 908, 399) first to create a clean profile
            fprintf(stderr, "[host] Auto: clicking PROFILE (908, 399) touch=%d at frame %llu\n",
                    (int)touch, (unsigned long long)f);
            inject_click(p, 908, 399, touch);
            hc->stage = 2;
            hc->stage_frame = f;
        } else if (hc->stage == 2 && strcmp(root, "MainMenuGui") == 0 && layers == 1 && f >= hc->stage_frame + 60) {
            hc->stage = 1;
            hc->stage_frame = f;
        } else if (hc->stage == 2 && strcmp(top, "profileStart") == 0 && f >= hc->stage_frame + 20) {
            // Click Create Profile: panel(151,100) + btn(105,455, 138x46) -> (325, 578)
            fprintf(stderr, "[host] Auto: clicking profileStart Create Profile (325, 578) at frame %llu\n", (unsigned long long)f);
            inject_click(p, 325, 578, touch);
            hc->stage = 3;
            hc->stage_frame = f;
        } else if ((hc->stage == 2 || hc->stage == 3) && strcmp(top, "createProfile") == 0 && f >= hc->stage_frame + 20) {
            // Click createProfileTextField: panel(151,100) + field(210,265, 296x30) -> (480, 380)
            fprintf(stderr, "[host] Auto: focusing createProfileTextField & typing 'Hero' (ime=%d) at frame %llu\n",
                    (int)p->ime_visible, (unsigned long long)f);
            inject_click(p, 480, 380, touch);
            const char* name = "Hero";
            for (const char* s = name; *s; s++) ww_inject_char(p, (uint16_t)*s);
            hc->stage = 4;
            hc->stage_frame = f;
        } else if (hc->stage == 4 && strcmp(top, "createProfile") == 0 && f >= hc->stage_frame + 25) {
            // Click Okaybtn: panel(151,100) + btn(433,335, 138x46) -> (653, 458)
            fprintf(stderr, "[host] Auto: clicking createProfile Okay (653, 458) ime_seen=%d at frame %llu\n",
                    (int)hc->saw_ime_visible, (unsigned long long)f);
            inject_click(p, 653, 458, touch);
            hc->stage = 5;
            hc->stage_frame = f;
        } else if (hc->stage == 5 && strcmp(top, "profileStart") == 0 && f >= hc->stage_frame + 20) {
            // Close profileStart back to MainMenuGui: quitnosavebtn(151+482+69, 100+455+23) -> (702, 578)
            fprintf(stderr, "[host] Auto: closing profileStart (702, 578) at frame %llu\n", (unsigned long long)f);
            inject_click(p, 702, 578, touch);
            hc->stage = 6;
            hc->stage_frame = f;
        } else if ((hc->stage == 5 || hc->stage == 6) && strcmp(root, "MainMenuGui") == 0 && layers == 1 && f >= hc->stage_frame + 25) {
            if (hc->check_sandbox_mode) {
                // Click SANDBOX (808,204, 201x52 -> 908, 230)
                fprintf(stderr, "[host] Auto: clicking SANDBOX (908, 230) at frame %llu\n", (unsigned long long)f);
                inject_click(p, 908, 230, touch);
                hc->stage = 11;
                hc->stage_frame = f;
            } else {
                // Click NEW GAME (812,150, 201x52 -> 912, 176)
                fprintf(stderr, "[host] Auto: clicking NEW GAME (912, 176) touch=%d at frame %llu\n",
                        (int)touch, (unsigned long long)f);
                inject_click(p, 912, 176, touch);
                hc->stage = 7;
                hc->stage_frame = f;
            }
        } else if (hc->stage == 11 && strcmp(top, "SandboxMapGui") == 0 && f >= hc->stage_frame + 20) {
            hc->want_snapshot_now = true;
            snprintf(hc->snapshot_tag, sizeof(hc->snapshot_tag), "sandbox_maps");
            // Click SandboxMapPlay: hud(151,580) + btn(536,7,138x46) -> (756, 610)
            fprintf(stderr, "[host] Auto: SandboxMapGui open! Clicking Play (756, 610) at frame %llu\n", (unsigned long long)f);
            inject_click(p, 756, 610, touch);
            hc->stage = 12;
            hc->stage_frame = f;
        } else if ((hc->stage == 7 || hc->stage == 12) && strcmp(top, "selectCharacterGui") == 0 && f >= hc->stage_frame + 20) {
            // Select HeroButton0 first: HeroHud(128,96) + HeroButton0(52,95, 204x280) -> (282, 331)
            fprintf(stderr, "[host] Auto: selecting HeroButton0 (282, 331) at frame %llu\n", (unsigned long long)f);
            inject_click(p, 282, 331, touch);
            hc->stage = 13;
            hc->stage_frame = f;
        } else if (hc->stage == 13 && strcmp(top, "selectCharacterGui") == 0 && f >= hc->stage_frame + 20) {
            // Click HeroPlay: HeroHud(128,96) + HeroPlay(558,489,138x46) -> (755, 608)
            fprintf(stderr, "[host] Auto: clicking selectCharacterGui Play (755, 608) at frame %llu\n", (unsigned long long)f);
            inject_click(p, 755, 608, touch);
            hc->stage = 8;
            hc->stage_frame = f;
        } else if (hc->stage == 8 && strcmp(top, "TutorialSelectGui") == 0 && f >= hc->stage_frame + 20) {
            // Click No (play tutorial town directly into live 3D PlayGui!): panel(151,100) + No(160,334, 138x46) -> (380, 457)
            fprintf(stderr, "[host] Auto: clicking TutorialSelectGui No (380, 457) at frame %llu\n", (unsigned long long)f);
            inject_click(p, 380, 457, touch);
            hc->stage = 9;
            hc->stage_frame = f;
        } else if (hc->stage >= 7 && strcmp(root, "PlayGui") == 0 && (ui & WW_STATE_IN_GAME) != 0) {
            if (hc->stage < 20) {
                fprintf(stderr, "[host] Auto: ENTERED LIVE 3D GAMEPLAY (PlayGui) at frame %llu!\n", (unsigned long long)f);
                hc->stage = 20;
                hc->stage_frame = f;
                hc->want_snapshot_now = true;
                snprintf(hc->snapshot_tag, sizeof(hc->snapshot_tag), touch ? "touch_play" : "click_play");
            } else if (hc->stage == 20 && f >= hc->stage_frame + 5) {
                // Click/tap on 3D playfield center
                inject_click(p, 512, 384, touch);
                if (touch) {
                    uint32_t canvas_va = mem_rd32(p->cpu.mem, 0x008f3a08u);
                    if (canvas_va && mem_rd8(p->cpu.mem, canvas_va + 0xfdu) == 0u) {
                        hc->saw_cursor_hidden = true;
                    }
                    ww_set_camera_pad_vec(p, 750, -800);
                }
                hc->stage = 21;
                hc->stage_frame = f;
            } else if (hc->stage == 21 && f >= hc->stage_frame + 8) {
                if (touch) {
                    float fwd = mem_rd_f32(p->cpu.mem, 0x008ec3d8u);
                    float rgt = mem_rd_f32(p->cpu.mem, 0x008ec3ecu);
                    // Default smooth damped camera speed (0.45x): after 8 frames ramps cleanly > 0.15f
                    if (fwd > 0.15f && fwd <= 0.46f && rgt > 0.15f && rgt <= 0.46f) {
                        hc->saw_analog_pan = true;
                    }
                    ww_set_camera_pad_vec(p, 0, 0);
                }
                hc->want_snapshot_now = true;
                snprintf(hc->snapshot_tag, sizeof(hc->snapshot_tag), touch ? "touch_after" : "click_after");
                hc->stage = 22;
                hc->stage_frame = f;
                } else if (hc->stage == 22 && f >= hc->stage_frame + 2) {
                if (hc->wide_dialog_mode) {
                    // Press ESC in Wide 16:9 to open GameMenuGui and verify 1-tap SaveButton responsiveness
                    fprintf(stderr, "[host] WideDialog: pressing ESC in %dx%d at frame %llu\n",
                            p->screen_w, p->screen_h, (unsigned long long)f);
                    ww_inject_key(p, 0x1Bu, true);
                    ww_inject_key(p, 0x1Bu, false);
                    hc->stage = 30;
                    hc->stage_frame = f;
                } else {
                    ww2_exit_unwind(p, 0);
                }
            }
        }
    }

    // 3. Wide 16:9 / Full Wide in-game modal dialog 1-tap verification (GameMenuGui -> SaveGameGui)
    if (hc->wide_dialog_mode && hc->stage >= 30) {
        if (hc->stage == 30 && strcmp(top, "GameMenuGui") == 0) {
            hc->saw_wide_game_menu = true;
            hc->stage = 31;
            hc->stage_frame = f;
            hc->want_snapshot_now = true;
            snprintf(hc->snapshot_tag, sizeof(hc->snapshot_tag), "wide_game_menu");
        } else if (hc->stage == 31 && strcmp(top, "GameMenuGui") == 0 && f >= hc->stage_frame + 18) {
            // SaveButton in 1024x768 is pos=(420,250) ext=(198,55) -> center (519, 277) scaled to screen_w
            int32_t sx = (519 * p->screen_w) / 1024;
            int32_t sy = 277;
            fprintf(stderr, "[host] WideDialog: single tap SaveButton (%d, %d) in %dx%d at frame %llu\n",
                    sx, sy, p->screen_w, p->screen_h, (unsigned long long)f);
            inject_click(p, sx, sy, true);
            hc->stage = 32;
            hc->stage_frame = f;
        } else if (hc->stage == 32 && (strcmp(top, "saveGameGui") == 0 || strcmp(top, "SaveGameGui") == 0)) {
            hc->saw_wide_save_dialog = true;
            hc->stage = 33;
            hc->stage_frame = f;
            hc->want_snapshot_now = true;
            snprintf(hc->snapshot_tag, sizeof(hc->snapshot_tag), "wide_save_dialog");
        } else if (hc->stage == 33 && f >= hc->stage_frame + 2) {
            ww2_exit_unwind(p, 0);
        } else if (hc->stage == 32 && f >= hc->stage_frame + 60) {
            snprintf(p->last_error, sizeof(p->last_error),
                     "WideDialog: 1-tap SaveButton did not open SaveGameGui (top=%s)", top);
            ww2_exit_unwind(p, 1);
        }
    }
}

static void on_host_present(void* user, const uint32_t* rgba, int w, int h) {
    HostCtx* hc = (HostCtx*)user;
    uint64_t f = hc->proc->frame_count;
    uint64_t now = host_mono_us();
    if (f == 1) hc->t_first_frame_us = now;
    hc->t_last_frame_us = now;

    uint64_t sum = 0;
    if (rgba) {
        for (int i = 0; i < w * h; i += 37) sum += (rgba[i] & 0x00FFFFFFu);
        if (sum > 0) hc->nonblack_frames++;
        hc->last_crc = (uint32_t)crc32(0L, (const Bytef*)rgba, (uInt)(w * h * 4));
    }

    bool should_dump = hc->dump_dir && rgba &&
        (hc->want_snapshot_now || f == 1 || f == 60 ||
         f == hc->proc->max_frames || (hc->dump_every > 0 && (f % hc->dump_every) == 0));
    if (should_dump) {
        char path[512];
        if (hc->want_snapshot_now && hc->snapshot_tag[0]) {
            snprintf(path, sizeof(path), "%s/frame_%04llu_%s.png", hc->dump_dir,
                     (unsigned long long)f, hc->snapshot_tag);
        } else {
            snprintf(path, sizeof(path), "%s/frame_%04llu.png", hc->dump_dir, (unsigned long long)f);
        }
        save_rgba_png(path, rgba, w, h);
        fprintf(stderr, "[host] Saved %s (nonblack_sum=%llu crc=0x%08x)\n",
                path, (unsigned long long)sum, hc->last_crc);
    }
    hc->want_snapshot_now = false;
    hc->snapshot_tag[0] = '\0';

    step_automation(hc, f);
}

int main(int argc, char** argv) {
    const char* assets_dir = ".";
    const char* freelevels_dir = NULL;
    const char* image_path = "generated/exe/image.bin";
    const char* save_dir   = "./ww2_saves";
    const char* dump_dir   = NULL;
    uint32_t max_frames = 90;
    uint32_t dump_every = 0;
    bool click_new = false;
    bool touch_tap = false;
    bool clean_exit = false;
    bool check_sandbox = false;
    bool wide_dialog = false;
    int  wide_width = getenv("WW2_WIDE_WIDTH") ? atoi(getenv("WW2_WIDE_WIDTH")) : 0;
    bool no_readback = false;
    bool trace_imports = false, trace_gl = false, trace_al = false, trace_vfs = false;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--assets") && i + 1 < argc) assets_dir = argv[++i];
        else if (!strcmp(argv[i], "--freelevels") && i + 1 < argc) freelevels_dir = argv[++i];
        else if (!strcmp(argv[i], "--image") && i + 1 < argc) image_path = argv[++i];
        else if (!strcmp(argv[i], "--save") && i + 1 < argc) save_dir = argv[++i];
        else if (!strcmp(argv[i], "--dump-png") && i + 1 < argc) dump_dir = argv[++i];
        else if (!strcmp(argv[i], "--dump-every") && i + 1 < argc) dump_every = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) max_frames = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--click-new")) click_new = true;
        else if (!strcmp(argv[i], "--touch-tap")) touch_tap = true;
        else if (!strcmp(argv[i], "--clean-exit")) clean_exit = true;
        else if (!strcmp(argv[i], "--sandbox")) check_sandbox = true;
        else if (!strcmp(argv[i], "--wide-dialog")) { wide_dialog = true; touch_tap = true; if (wide_width < 1280) wide_width = 1366; }
        else if (!strcmp(argv[i], "--wide-width") && i + 1 < argc) wide_width = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-readback")) no_readback = true;
        else if (!strcmp(argv[i], "--trace-imports")) trace_imports = true;
        else if (!strcmp(argv[i], "--trace-gl")) trace_gl = true;
        else if (!strcmp(argv[i], "--trace-al")) trace_al = true;
        else if (!strcmp(argv[i], "--trace-vfs")) trace_vfs = true;
    }

    if (dump_dir) mkdir(dump_dir, 0755);

    FILE* f = fopen(image_path, "rb");
    if (!f) { fprintf(stderr, "Cannot open %s\n", image_path); return 1; }
    fseek(f, 0, SEEK_END);
    size_t img_sz = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* img_buf = (uint8_t*)malloc(img_sz);
    if (!img_buf || fread(img_buf, 1, img_sz, f) != img_sz) { fprintf(stderr, "Read error\n"); return 1; }
    fclose(f);

    uint8_t* arena = (uint8_t*)mmap(NULL, 1ull << 32, PROT_NONE,
                                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (arena == MAP_FAILED) { perror("mmap 4GB arena"); return 1; }

    WWProcess* proc = (WWProcess*)calloc(1, sizeof(WWProcess));
    g_crash_proc = proc;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_crash_sig;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGALRM, &sa, NULL);
    if (getenv("WW_ALARM_SEC")) alarm((unsigned)atoi(getenv("WW_ALARM_SEC")));

    if (!ww_process_init(proc, arena, assets_dir, save_dir, NULL)) {
        fprintf(stderr, "ww_process_init failed\n");
        return 1;
    }
    proc->headless_fast = true;
    proc->headless_no_readback = no_readback;
    proc->max_frames = max_frames;
    if (trace_imports) proc->trace_imports = true;
    if (trace_gl) proc->trace_gl = true;
    if (trace_al) proc->trace_al = true;
    if (trace_vfs) proc->trace_vfs = true;
    if (freelevels_dir) ww_vfs_mount_freelevels(proc, freelevels_dir);

    if (!ww_process_load_image(proc, img_buf, img_sz)) {
        fprintf(stderr, "ww_process_load_image failed\n");
        return 1;
    }
    free(img_buf);

    HostCtx hc;
    memset(&hc, 0, sizeof(hc));
    hc.proc = proc;
    hc.dump_dir = dump_dir;
    hc.dump_every = dump_every;
    hc.click_new_game = click_new;
    hc.touch_tap_mode = touch_tap;
    hc.clean_exit_mode = clean_exit;
    hc.check_sandbox_mode = check_sandbox;
    hc.wide_dialog_mode = wide_dialog;
    hc.wide_width = wide_width;

    proc->touch_mode = touch_tap;
    if (wide_width > 1024) atomic_store(&proc->wide_game_w, wide_width);
    proc->on_present = on_host_present;
    proc->want_readback = host_want_frame_readback;
    proc->cb_user = &hc;

    fprintf(stderr, "[host] Booting Westward II from OEP (max_frames=%u mode=%s wide_w=%d)...\n",
            max_frames,
            clean_exit ? "clean_exit" :
            check_sandbox ? "sandbox" :
            wide_dialog ? "wide_dialog" :
            touch_tap ? "touch_tap" :
            click_new ? "gameplay_click" : "boot_and_render",
            wide_width);
    uint64_t t0 = host_mono_us();
    int rc = ww_process_run(proc);
    uint64_t t1 = host_mono_us();

    double total_ms = (double)(t1 - t0) / 1000.0;
    double render_ms = (hc.t_last_frame_us > hc.t_first_frame_us && proc->frame_count > 1)
        ? ((double)(hc.t_last_frame_us - hc.t_first_frame_us) / 1000.0) / (double)(proc->frame_count - 1)
        : 0.0;
    fprintf(stderr, "[host] Exit rc=%d exited=%d frames=%llu nonblack=%llu crc=0x%08x total=%.1fms avg_frame=%.2fms (%.1f FPS) "
                    "menu=%d ime=%d in_game=%d sandbox=%d exit_dlg=%d cur_hid=%d analog=%d wide_menu=%d wide_save=%d err='%s'\n",
            rc, (int)proc->exited, (unsigned long long)proc->frame_count, (unsigned long long)hc.nonblack_frames,
            hc.last_crc, total_ms, render_ms, render_ms > 0.01 ? (1000.0 / render_ms) : 0.0,
            (int)hc.saw_main_menu, (int)hc.saw_ime_visible, (int)hc.saw_in_game,
            (int)hc.saw_sandbox_gui, (int)hc.saw_exit_dialog, (int)hc.saw_cursor_hidden,
            (int)hc.saw_analog_pan, (int)hc.saw_wide_game_menu, (int)hc.saw_wide_save_dialog, proc->last_error);

    bool pass = (rc == 0 && proc->last_error[0] == '\0');
    if (clean_exit) {
        pass = pass && proc->exited && hc.saw_main_menu && hc.saw_exit_dialog && proc->frame_count < max_frames;
    } else if (wide_dialog) {
        pass = pass && hc.saw_main_menu && hc.saw_in_game && hc.saw_cursor_hidden && hc.saw_analog_pan &&
               hc.saw_wide_game_menu && hc.saw_wide_save_dialog;
    } else if (touch_tap) {
        pass = pass && hc.saw_main_menu && hc.saw_in_game && hc.saw_cursor_hidden && hc.saw_analog_pan;
    } else if (check_sandbox) {
        pass = pass && hc.saw_main_menu && hc.saw_sandbox_gui && hc.saw_in_game;
    } else if (click_new) {
        pass = pass && hc.saw_main_menu && hc.saw_in_game;
    } else {
        pass = pass && proc->frame_count >= max_frames && (no_readback || hc.nonblack_frames > 0);
    }

    ww_process_shutdown(proc);
    free(proc);
    munmap(arena, 1ull << 32);
    return pass ? 0 : 1;
}
