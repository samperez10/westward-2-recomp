/* Westward II Torque Game Engine runtime hooks & introspection.
 *
 * All guest VAs and struct offsets below were verified directly against
 * Westward_II.exe (SHA-256 b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16):
 *   - 0x008f3a08 : GuiCanvas* Canvas (sub_584130)
 *   - Canvas+0x38: int32_t mObjectList.size() (sub_5837f0)
 *   - Canvas+0x40: SimObject** mObjectList.address() (sub_5837f0)
 *   - Canvas+0xfd: uint8_t mShowCursor (sub_582660 / sub_582670)
 *   - Obj+0x08   : const char* SimObject::mObjectName (sub_4e1bf0)
 *   - Ctrl+0xa8  : GuiControl* mFirstResponder (sub_585d00)
 *   - 0x007ca0c4 : GuiTextEditCtrl vtable (getClassRep -> 0x005a2fa0)
 *   - 0x0088b841 : uint8_t SLControl::Shift (sub_4a8e50)
 *   - 0x008ec3d8 : float MoveManager::mForwardAction ($mvForwardAction)
 *   - 0x008ec3dc : float MoveManager::mBackwardAction ($mvBackwardAction)
 *   - 0x008ec3e8 : float MoveManager::mLeftAction ($mvLeftAction)
 *   - 0x008ec3ec : float MoveManager::mRightAction ($mvRightAction)
 */
#include "ww2_host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WW2_VA_CANVAS_PTR         0x008f3a08u
#define WW2_VA_GUITEXTEDIT_VTABLE 0x007ca0c4u
#define WW2_VA_SLTEXTEDIT_VTABLE  0x007a6154u
#define WW2_VA_SLCONTROL_SHIFT    0x0088b841u
#define WW2_VA_MV_FORWARD         0x008ec3d8u
#define WW2_VA_MV_BACKWARD        0x008ec3dcu
#define WW2_VA_MV_LEFT            0x008ec3e8u
#define WW2_VA_MV_RIGHT           0x008ec3ecu

static inline bool va_readable(uint32_t va, uint32_t sz) {
    if (va == 0u || va + sz < va) return false;
    if (va >= 0x00400000u && va + sz <= 0x00A12000u) return true;
    if (va >= WW_HEAP_START && va + sz <= WW_HEAP_LIMIT) return true;
    if (va >= WW_STACK_BASE && va + sz <= WW_STACK_TOP) return true;
    return false;
}

static bool read_sim_name(WWProcess* p, uint32_t obj_va, char* out, size_t cap) {
    out[0] = '\0';
    if (!va_readable(obj_va, 0x24u)) return false;
    uint32_t name_va = mem_rd32(p->cpu.mem, obj_va + 0x08u);
    if (!va_readable(name_va, 1u)) return false;
    size_t i = 0;
    while (i + 1 < cap && va_readable(name_va + (uint32_t)i, 1u)) {
        uint8_t c = mem_rd8(p->cpu.mem, name_va + (uint32_t)i);
        if (!c) break;
        if (c < 0x20u || c >= 0x7Fu) { out[0] = '\0'; return false; }
        out[i++] = (char)c;
    }
    out[i] = '\0';
    return i > 0;
}

static bool is_text_edit_ctrl(WWProcess* p, uint32_t ctrl_va) {
    if (!va_readable(ctrl_va, 0x88u)) return false;
    uint32_t vt = mem_rd32(p->cpu.mem, ctrl_va);
    return vt == WW2_VA_GUITEXTEDIT_VTABLE || vt == WW2_VA_SLTEXTEDIT_VTABLE;
}

static bool is_nonmodal_hud_overlay(const char* name) {
    if (!name || !name[0]) return false;
    // Non-blocking in-game HUD overlays that may be pushed while playing
    return strcmp(name, "PlayHUD") == 0 ||
           strcmp(name, "PopUpHud") == 0 ||
           strcmp(name, "ToolTipGui") == 0 ||
           strcmp(name, "SLToolTipGui") == 0 ||
           strcmp(name, "ChatHud") == 0;
}

static bool g_pad_was_active = false;
static float g_cam_cur_x = 0.0f;
static float g_cam_cur_y = 0.0f;
static uint64_t g_cam_step_frame = (uint64_t)-1;
static char g_last_canvas_summary[256] = "";
static bool g_trace_gui_checked = false;
static bool g_trace_gui = false;

void ww2_hooks_reset(void) {
    g_pad_was_active = false;
    g_cam_cur_x = 0.0f;
    g_cam_cur_y = 0.0f;
    g_cam_step_frame = (uint64_t)-1;
    g_last_canvas_summary[0] = '\0';
}

/* Smoothly apply the 360-degree analog camera pad directly to Torque's MoveManager
 * globals (0x008ec3d8/dc/e8/ec). Called both at frame end AND right as PeekMessage
 * finishes draining WM_MOUSEMOVE so PlayGui::onMouseMove -> handleCameraMove() can
 * never wipe out camera panning while the player is dragging a settler's dotted line! */
void ww2_hooks_apply_camera_pad(WWProcess* p) {
    if (!p || !p->cpu.mem) return;
    uint8_t* mem = p->cpu.mem;

    int dx = atomic_load(&p->cam_pad_dx);
    int dy = atomic_load(&p->cam_pad_dy);
    if (!p->in_gameplay_gui) {
        dx = 0;
        dy = 0;
    }
    if (dx < -1000) dx = -1000;
    if (dx > 1000)  dx = 1000;
    if (dy < -1000) dy = -1000;
    if (dy > 1000)  dy = 1000;

    int pct = atomic_load(&p->cam_speed_pct);
    if (pct <= 0) pct = 45; // Comfortable default 0.45x speed (Slow 28 / Normal 45 / Fast 70)
    float scale = (float)pct / 100.0f;
    float target_x = ((float)dx / 1000.0f) * scale;
    float target_y = ((float)dy / 1000.0f) * scale;

    // Step smooth exponential low-pass damping once per rendered frame
    if (p->frame_count != g_cam_step_frame) {
        g_cam_step_frame = p->frame_count;
        const float alpha = (dx != 0 || dy != 0) ? 0.28f : 0.38f;
        g_cam_cur_x += (target_x - g_cam_cur_x) * alpha;
        g_cam_cur_y += (target_y - g_cam_cur_y) * alpha;
        if (g_cam_cur_x > -0.004f && g_cam_cur_x < 0.004f) g_cam_cur_x = 0.0f;
        if (g_cam_cur_y > -0.004f && g_cam_cur_y < 0.004f) g_cam_cur_y = 0.0f;
    }

    // Preserve hardware WASD / Arrow keyboard panning if a physical keyboard is being used
    bool kb_cam_active = ((p->key_state['W'] | p->key_state['S'] |
                           p->key_state['A'] | p->key_state['D'] |
                           p->key_state[0x25] | p->key_state[0x26] |
                           p->key_state[0x27] | p->key_state[0x28]) & 0x80u) != 0u;

    if (p->in_gameplay_gui && (g_cam_cur_x != 0.0f || g_cam_cur_y != 0.0f)) {
        float fwd  = (g_cam_cur_y < 0.0f) ? -g_cam_cur_y : 0.0f;
        float back = (g_cam_cur_y > 0.0f) ?  g_cam_cur_y : 0.0f;
        float left = (g_cam_cur_x < 0.0f) ? -g_cam_cur_x : 0.0f;
        float rgt  = (g_cam_cur_x > 0.0f) ?  g_cam_cur_x : 0.0f;
        mem_wr_f32(mem, WW2_VA_MV_FORWARD,  fwd);
        mem_wr_f32(mem, WW2_VA_MV_BACKWARD, back);
        mem_wr_f32(mem, WW2_VA_MV_LEFT,     left);
        mem_wr_f32(mem, WW2_VA_MV_RIGHT,    rgt);
        g_pad_was_active = true;
    } else if (g_pad_was_active || (p->in_gameplay_gui && p->touch_mode && !p->hw_mouse_active && !kb_cam_active)) {
        // In pure touch mode, suppress runaway PC mouse edge-scrolling when the pad is centered
        mem_wr_f32(mem, WW2_VA_MV_FORWARD,  0.0f);
        mem_wr_f32(mem, WW2_VA_MV_BACKWARD, 0.0f);
        mem_wr_f32(mem, WW2_VA_MV_LEFT,     0.0f);
        mem_wr_f32(mem, WW2_VA_MV_RIGHT,    0.0f);
        g_pad_was_active = false;
    }
}

/* Called right before GuiCanvas::renderFrame (0x00581d70) so Torque never draws
 * a stray software arrow/glove cursor on Frame 1 or after script showCursor(true)
 * calls when running in pure touch mode. */
void ww2_hooks_pre_render(WWProcess* p) {
    if (!p || !p->cpu.mem) return;
    uint8_t* mem = p->cpu.mem;
    uint32_t canvas_va = mem_rd32(mem, WW2_VA_CANVAS_PTR);
    if (!va_readable(canvas_va, 0x104u)) return;
    if (p->touch_mode && !p->hw_mouse_active) {
        mem_wr8(mem, canvas_va + 0xfdu, 0u);
    } else if (p->hw_mouse_active) {
        mem_wr8(mem, canvas_va + 0xfdu, 1u);
    }
}

void ww2_hooks_tick(WWProcess* p) {
    if (!p || !p->cpu.mem) return;
    if (!g_trace_gui_checked) {
        g_trace_gui = (getenv("WW2_TRACE_GUI") != NULL);
        g_trace_gui_checked = true;
    }

    uint8_t* mem = p->cpu.mem;
    uint32_t canvas_va = mem_rd32(mem, WW2_VA_CANVAS_PTR);
    if (!va_readable(canvas_va, 0x104u)) {
        p->in_gameplay_gui = false;
        p->ime_visible = false;
        return;
    }

    // 1. Inspect Canvas child stack: element 0 = root content control, [1..n-1] = dialogs
    int32_t count = (int32_t)mem_rd32(mem, canvas_va + 0x38u);
    uint32_t list_va = mem_rd32(mem, canvas_va + 0x40u);
    if (count <= 0 || count > 32 || !va_readable(list_va, (uint32_t)count * 4u)) {
        p->in_gameplay_gui = false;
        p->ime_visible = false;
        return;
    }

    char root_name[64] = "";
    char top_name[64] = "";
    uint32_t root_va = mem_rd32(mem, list_va);
    read_sim_name(p, root_va, root_name, sizeof(root_name));
    snprintf(top_name, sizeof(top_name), "%s", root_name);

    bool has_modal = false;
    char summary[256];
    int slen = snprintf(summary, sizeof(summary), "n=%d [%s", count, root_name[0] ? root_name : "?");

    for (int32_t i = 1; i < count; i++) {
        char dname[64] = "";
        uint32_t dva = mem_rd32(mem, list_va + (uint32_t)i * 4u);
        read_sim_name(p, dva, dname, sizeof(dname));
        if (dname[0]) snprintf(top_name, sizeof(top_name), "%s", dname);
        if (slen < (int)sizeof(summary) - 8) {
            slen += snprintf(summary + slen, sizeof(summary) - (size_t)slen, ", %s",
                             dname[0] ? dname : "?");
        }
        if (!is_nonmodal_hud_overlay(dname)) {
            has_modal = true;
        }
    }
    snprintf(p->root_gui_name, sizeof(p->root_gui_name), "%s", root_name);
    snprintf(p->top_gui_name, sizeof(p->top_gui_name), "%s", top_name);
    p->canvas_layers = count;
    if (slen < (int)sizeof(summary) - 2) {
        summary[slen++] = ']';
        summary[slen] = '\0';
    }

    // 2. Detect focused GuiTextEditCtrl for automatic Android IME
    uint32_t top_va = mem_rd32(mem, list_va + (uint32_t)(count - 1) * 4u);
    uint32_t resp = 0;
    if (va_readable(top_va, 0xacu)) resp = mem_rd32(mem, top_va + 0xa8u);
    if (!is_text_edit_ctrl(p, resp) && va_readable(canvas_va, 0xacu)) {
        uint32_t cresp = mem_rd32(mem, canvas_va + 0xa8u);
        if (is_text_edit_ctrl(p, cresp)) resp = cresp;
    }
    if (is_text_edit_ctrl(p, resp)) {
        p->ime_visible = true;
        p->ime_box_va = resp;
        p->ime_x = (int32_t)mem_rd32(mem, resp + 0x78u);
        p->ime_y = (int32_t)mem_rd32(mem, resp + 0x7cu);
        p->ime_w = (int32_t)mem_rd32(mem, resp + 0x80u);
        p->ime_h = (int32_t)mem_rd32(mem, resp + 0x84u);
    } else {
        p->ime_visible = false;
        p->ime_box_va = 0;
    }

    // 3. Strict Gameplay-Only Touch Gate:
    //    PlayGui MUST be the active root content control AND no modal dialog/pause
    //    menu may be open AND no text box may be focused.
    bool in_play = (strcmp(root_name, "PlayGui") == 0) && !has_modal && !p->ime_visible;
    p->in_gameplay_gui = in_play;
    if (in_play) {
        p->last_gameplay_frame = p->frame_count;
    } else {
        p->last_menu_frame = p->frame_count;
    }

    if (g_trace_gui && strcmp(summary, g_last_canvas_summary) != 0) {
        snprintf(g_last_canvas_summary, sizeof(g_last_canvas_summary), "%s", summary);
        fprintf(stderr, "[GUI] frame=%llu %s in_play=%d ime=%d\n",
                (unsigned long long)p->frame_count, summary, (int)in_play, (int)p->ime_visible);
    }

    // 4. Clean Mobile Cursor Hiding:
    //    Hide only the idle software arrow cursor in pure touch mode; keep it visible
    //    on desktop host and whenever a USB/Bluetooth mouse is active.
    if (p->touch_mode && !p->hw_mouse_active) {
        mem_wr8(mem, canvas_va + 0xfdu, 0u);
    } else if (p->hw_mouse_active) {
        mem_wr8(mem, canvas_va + 0xfdu, 1u);
    }

    // 5. Smooth 360-degree Analog Camera Panning via Torque MoveManager globals
    ww2_hooks_apply_camera_pad(p);
}

uint32_t ww_get_ui_state(WWProcess* p) {
    if (!p) return 0u;
    uint32_t st = 0u;
    if (p->ime_visible) st |= WW_STATE_IME_VISIBLE;
    if (p->ime_numeric) st |= WW_STATE_IME_NUMERIC;
    if (p->exited || atomic_load(&p->quit_requested)) st |= WW_STATE_QUIT;
    if (p->in_gameplay_gui) st |= WW_STATE_IN_GAME;
    if (p->first_nonblack_presented) st |= WW_STATE_FIRST_FRAME;
    if (p->placing_building) st |= WW_STATE_PLACING_BLDG;
    return st;
}
