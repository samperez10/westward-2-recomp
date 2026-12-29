/* Westward II Torque Game Engine runtime hooks & introspection.
 *
 * All guest VAs and struct offsets below were verified directly against
 * Westward_II.exe (SHA-256 b83f8714ececa4113f6ab34ebeb75b898924b9aa15b5022ff0df3fd65a203f16):
 *   - 0x008f3a08 : GuiCanvas* Canvas (sub_584130)
 *   - Canvas+0x38: int32_t mObjectList.size() (sub_5837f0)
 *   - Canvas+0x40: SimObject** mObjectList.address() (sub_5837f0)
 *   - Canvas+0xfd: uint8_t mShowCursor (sub_582660 / sub_582670)
 *   - Obj+0x04   : SimGroup* mGroup / parent control (sub_584690 / sub_584700)
 *   - Obj+0x08   : const char* SimObject::mObjectName (sub_4e1bf0)
 *   - Ctrl+0xa8  : GuiControl* mFirstResponder (sub_585d00)
 *   - 0x007ca0c4 : GuiTextEditCtrl vtable (getClassRep -> 0x005a2fa0)
 *   - Edit+0x4e8 : StringBuffer mTextBuffer.mElementCount (incl. NUL) (sub_5a4120)
 *   - Edit+0x4f0 : UTF16* StringBuffer::mBuffer.mArray (sub_4f0a70 / sub_4f0a90)
 *   - 0x0088ba38 : SimObjectPtr<SceneObject> PlayGui attached building ghost (sub_4a8d60)
 *   - 0x0088b841 : uint8_t SLControl::Shift (sub_4a8e50)
 *   - 0x008ec3d8 : float MoveManager::mForwardAction ($mvForwardAction)
 *   - 0x008ec3dc : float MoveManager::mBackwardAction ($mvBackwardAction)
 *   - 0x008ec3e8 : float MoveManager::mLeftAction ($mvLeftAction)
 *   - 0x008ec3ec : float MoveManager::mRightAction ($mvRightAction)
 *   - 0x008694c8 : float gTextScaleX/Y (sub_601540)
 *   - 0x008694d0 : float gIconScaleX/Y (sub_601540)
 *   - 0x008694d8 : float gTextBaseW/H, 0x008694e0 : float gIconBaseW/H (sub_602220/250)
 *   - 0x00991834 : Point2I Platform::windowSize (w, h) (sub_601530 / sub_601540)
 *   - SLImage+0x6c: uint8_t mVisible, +0x124: uint8_t mDisabled, +0x125: uint8_t mLocked (sub_4b1ef0)
 *   - Play+0x1dc : float PlayGui::mForceFOV in degrees (sub_4a6b00 @ 0x4a70c5)
 *   - Play+0x1f0 : float PlayGui::mLastCameraQuery.fov in radians (sub_4a6b00 @ 0x4a70bb)
 */
#include "ww2_host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WW2_VA_CANVAS_PTR         0x008f3a08u
#define WW2_VA_GSELECTION_MAP     0x0088bf40u
#define WW2_VA_GUITEXTEDIT_VTABLE 0x007ca0c4u
#define WW2_VA_SLTEXTEDIT_VTABLE  0x007a6154u
#define WW2_VA_ATTACHED_OBJ       0x0088ba38u
#define WW2_VA_SLCONTROL_SHIFT    0x0088b841u
#define WW2_VA_MV_FORWARD         0x008ec3d8u
#define WW2_VA_MV_BACKWARD        0x008ec3dcu
#define WW2_VA_MV_LEFT            0x008ec3e8u
#define WW2_VA_MV_RIGHT           0x008ec3ecu
#define WW2_VA_TEXT_SCALE_X       0x008694c8u
#define WW2_VA_TEXT_SCALE_Y       0x008694ccu
#define WW2_VA_ICON_SCALE_X       0x008694d0u
#define WW2_VA_ICON_SCALE_Y       0x008694d4u
#define WW2_VA_TEXT_BASE_W        0x008694d8u
#define WW2_VA_TEXT_BASE_H        0x008694dcu
#define WW2_VA_ICON_BASE_W        0x008694e0u
#define WW2_VA_ICON_BASE_H        0x008694e4u
#define WW2_VA_WINDOW_W           0x00991834u
#define WW2_VA_WINDOW_H           0x00991838u

bool ww2_hooks_va_readable(const WWProcess* p, uint32_t va, uint32_t sz) {
    if (!p || !p->cpu.mem || va == 0u || va + sz < va) return false;
    // Exact mapped PE section ranges of Westward_II.exe (sec[0] PE header + .text/.rdata/.data + .rsrc)
    if (va >= 0x00400000u && va + sz <= 0x009C7458u) return true;
    if (va >= 0x009C8000u && va + sz <= 0x00A12000u) return true;
    if (va >= WW_TEB_VA && va + sz <= WW_TEB_VA + 0x10000u) return true;
    uint32_t heap_hi = (p->heap_next > WW_HEAP_START && p->heap_next <= WW_HEAP_LIMIT)
        ? p->heap_next : WW_HEAP_START;
    if (va >= WW_HEAP_START && va + sz <= heap_hi) return true;
    if (va >= WW_STACK_BASE && va + sz <= WW_STACK_TOP) return true;
    return false;
}

bool ww2_guest_va_readable_ctx(const CpuContext* ctx, uint32_t va, uint32_t sz) {
    return ww2_hooks_va_readable((const WWProcess*)ctx, va, sz);
}

static unsigned g_rtti_bad_inptr_logs = 0;

/* Exact static RTTI bounds verified across all 1,315 classes in Westward_II.exe:
 *   vtables : .rdata 0x0078FD30..0x007F1E20 (1,315/1,315)
 *   COLs    : .rdata 0x007FA424..0x00814518 (1,315/1,315, signature == 0)
 *   CHDs    : .rdata 0x007FA438..0x0081452C (1,315/1,315)
 *   TDs     : .data  0x0085B004..0x00880264 (1,293/1,293) */
bool ww2_rtti_inptr_valid(CpuContext* ctx, uint32_t inptr) {
    const WWProcess* p = (const WWProcess*)ctx;
    if (!p || !ctx->mem || !inptr) return false;
    if (!ww2_hooks_va_readable(p, inptr, 4u)) goto bad_ptr;
    uint32_t vtable = mem_rd32(ctx->mem, inptr);
    if ((vtable & 3u) != 0u || vtable < 0x0078D004u || vtable > 0x0085ACC0u) goto bad_vt;
    uint32_t col = mem_rd32(ctx->mem, vtable - 4u);
    if ((col & 3u) != 0u || col < 0x0078D000u || col > 0x0085ACB0u) goto bad_vt;
    if (mem_rd32(ctx->mem, col + 0u) != 0u) goto bad_vt; // signature must be 0
    uint32_t offset = mem_rd32(ctx->mem, col + 4u);
    uint32_t cd_off = mem_rd32(ctx->mem, col + 8u);
    uint32_t td     = mem_rd32(ctx->mem, col + 12u);
    uint32_t chd    = mem_rd32(ctx->mem, col + 16u);
    if (offset >= 0x10000u || cd_off >= 0x10000u) goto bad_vt;
    if (td < 0x0085B000u || td > 0x00881000u) goto bad_vt;
    if ((chd & 3u) != 0u || chd < 0x0078D000u || chd > 0x0085ACB8u) goto bad_vt;
    if (cd_off != 0u && (inptr < cd_off || !ww2_hooks_va_readable(p, inptr - cd_off, 4u))) goto bad_vt;
    return true;
bad_vt:
    if (g_rtti_bad_inptr_logs < 8u) {
        g_rtti_bad_inptr_logs++;
        uint32_t ret_va = ww2_hooks_va_readable(p, ctx->esp, 4u) ? mem_rd32(ctx->mem, ctx->esp) : 0u;
        fprintf(stderr, "[WW2 RTTI] Guarded bad dynamic_cast inptr=0x%08x *inptr=0x%08x caller=0x%08x\n",
                inptr, vtable, ret_va);
    }
    return false;
bad_ptr:
    if (g_rtti_bad_inptr_logs < 8u) {
        g_rtti_bad_inptr_logs++;
        uint32_t ret_va = ww2_hooks_va_readable(p, ctx->esp, 4u) ? mem_rd32(ctx->mem, ctx->esp) : 0u;
        fprintf(stderr, "[WW2 RTTI] Guarded unreadable dynamic_cast inptr=0x%08x caller=0x%08x\n",
                inptr, ret_va);
    }
    return false;
}

void ww2_rtti_bad_cast(CpuContext* ctx) {
    recomp_unimplemented(ctx, 0x006f1256u, "Guest dynamic_cast<T&> failed (std::bad_cast)");
}

uint32_t ww2_seh_probe_read32(CpuContext* ctx, uint32_t va) {
    return ww2_hooks_va_readable((const WWProcess*)ctx, va, 4u) ? 1u : 0u;
}

/* ---- SEH-safe SimObject notification & DataBlock teardown helpers ----
 * Sandlot wrapped SimObject::processDeleteNotifies (0x004e08e0) in MSVC /EHa
 * try { ... } catch (...) {} (FuncInfo=0x00833640, handler=0x004e095b -> L_4e0961)
 * because freed mission objects left dangling in datablock mNotifyList fault on
 * ExitGameGui -> deleteDataBlocks(). These helpers preserve exact Torque semantics
 * without relying on Win32 async SEH. */
#define WW2_VA_NOTIFY_FREELIST  0x0089ddf8u
#define WW2_VA_DATABLOCK_GROUP  0x0089e710u
#define WW2_VA_DATABLOCK_NEXTID 0x0089ddfcu
#define WW2_VA_DATABLOCK_STATE  0x00861998u

void ww2_sim_free_notify(CpuContext* ctx, uint32_t node_va) {
    if (!ctx || !ctx->mem || !node_va) return;
    if (!ww2_guest_va_readable_ctx(ctx, node_va, 12u)) return;
    if (!ww2_guest_va_readable_ctx(ctx, WW2_VA_NOTIFY_FREELIST, 4u)) return;
    mem_wr32(ctx->mem, node_va + 0u, 3u); // Notify::Invalid
    uint32_t head = mem_rd32(ctx->mem, WW2_VA_NOTIFY_FREELIST);
    mem_wr32(ctx->mem, node_va + 8u, head);
    mem_wr32(ctx->mem, WW2_VA_NOTIFY_FREELIST, node_va);
}

static uint32_t sim_unlink_notify_safe(CpuContext* ctx, uint32_t obj_va,
                                       uint32_t match_ptr, uint32_t match_type) {
    if (!ctx || !ctx->mem || !ww2_guest_va_readable_ctx(ctx, obj_va, 0x20u)) return 0u;
    uint32_t link_va = obj_va + 0x1cu;
    for (uint32_t step = 0u; step < 65536u; step++) {
        uint32_t node = mem_rd32(ctx->mem, link_va);
        if (!node || !ww2_guest_va_readable_ctx(ctx, node, 12u)) return 0u;
        uint32_t next = mem_rd32(ctx->mem, node + 8u);
        if (mem_rd32(ctx->mem, node + 4u) == match_ptr &&
            mem_rd32(ctx->mem, node + 0u) == match_type) {
            mem_wr32(ctx->mem, link_va, next);
            return node;
        }
        link_va = node + 8u;
    }
    return 0u;
}

void ww2_sim_process_delete_notifies(CpuContext* ctx, void (*dispatch_fn)(CpuContext*, uint32_t)) {
    if (!ctx || !ctx->mem) return;
    uint32_t saved_ebx = ctx->ebx, saved_ebp = ctx->ebp, saved_esi = ctx->esi, saved_edi = ctx->edi;
    uint32_t self = ctx->ecx;
    if (self && ww2_guest_va_readable_ctx(ctx, self, 0x20u)) {
        for (uint32_t step = 0u; step < 65536u; step++) {
            uint32_t n = mem_rd32(ctx->mem, self + 0x1cu);
            if (!n) break;
            if (!ww2_guest_va_readable_ctx(ctx, n, 12u)) {
                mem_wr32(ctx->mem, self + 0x1cu, 0u);
                break;
            }
            uint32_t next   = mem_rd32(ctx->mem, n + 8u);
            uint32_t ntype  = mem_rd32(ctx->mem, n + 0u);
            uint32_t target = mem_rd32(ctx->mem, n + 4u);
            mem_wr32(ctx->mem, self + 0x1cu, next);
            if (ntype == 1u) {
                if (target && ww2_rtti_inptr_valid(ctx, target) &&
                    ww2_guest_va_readable_ctx(ctx, target, 0x20u)) {
                    uint32_t back = sim_unlink_notify_safe(ctx, target, self, 0u);
                    if (ww2_rtti_inptr_valid(ctx, target)) {
                        uint32_t vt = mem_rd32(ctx->mem, target);
                        uint32_t fn = ww2_guest_va_readable_ctx(ctx, vt + 0x34u, 4u)
                            ? mem_rd32(ctx->mem, vt + 0x34u) : 0u;
                        if (fn >= 0x00401000u && fn < 0x0078d000u && dispatch_fn) {
                            push32(ctx, self);
                            ctx->ecx = target;
                            push32(ctx, 0x004e0946u);
                            dispatch_fn(ctx, fn);
                        }
                    }
                    if (back) ww2_sim_free_notify(ctx, back);
                }
            } else {
                if (target && ww2_guest_va_readable_ctx(ctx, target, 4u)) {
                    mem_wr32(ctx->mem, target, 0u);
                }
            }
            ww2_sim_free_notify(ctx, n);
        }
    }
    ctx->ebx = saved_ebx; ctx->ebp = saved_ebp; ctx->esi = saved_esi; ctx->edi = saved_edi;
}

void ww2_sim_clear_all_notifications(CpuContext* ctx) {
    if (!ctx || !ctx->mem) return;
    uint32_t saved_ebx = ctx->ebx, saved_esi = ctx->esi, saved_edi = ctx->edi, saved_ecx = ctx->ecx;
    uint32_t self = ctx->ecx;
    if (self && ww2_guest_va_readable_ctx(ctx, self, 0x20u)) {
        uint32_t link_va = self + 0x1cu;
        for (uint32_t step = 0u; step < 65536u; step++) {
            uint32_t n = mem_rd32(ctx->mem, link_va);
            if (!n) break;
            if (!ww2_guest_va_readable_ctx(ctx, n, 12u)) {
                mem_wr32(ctx->mem, link_va, 0u);
                break;
            }
            if (mem_rd32(ctx->mem, n + 0u) == 0u) {
                uint32_t next   = mem_rd32(ctx->mem, n + 8u);
                uint32_t target = mem_rd32(ctx->mem, n + 4u);
                mem_wr32(ctx->mem, link_va, next);
                uint32_t back = 0u;
                if (target && ww2_rtti_inptr_valid(ctx, target) &&
                    ww2_guest_va_readable_ctx(ctx, target, 0x20u)) {
                    back = sim_unlink_notify_safe(ctx, target, self, 1u);
                }
                ww2_sim_free_notify(ctx, n);
                if (back) ww2_sim_free_notify(ctx, back);
            } else {
                link_va = n + 8u;
            }
        }
    }
    ctx->ebx = saved_ebx; ctx->esi = saved_esi; ctx->edi = saved_edi; ctx->ecx = saved_ecx;
}

void ww2_sim_delete_datablocks(CpuContext* ctx, void (*delete_obj_fn)(CpuContext*)) {
    if (!ctx || !ctx->mem) return;
    uint32_t saved_ebx = ctx->ebx, saved_ebp = ctx->ebp, saved_esi = ctx->esi, saved_edi = ctx->edi;
    uint32_t grp = ww2_guest_va_readable_ctx(ctx, WW2_VA_DATABLOCK_GROUP, 4u)
        ? mem_rd32(ctx->mem, WW2_VA_DATABLOCK_GROUP) : 0u;
    if (grp && ww2_guest_va_readable_ctx(ctx, grp, 0x44u)) {
        for (uint32_t step = 0u; step < 65536u; step++) {
            uint32_t cnt = mem_rd32(ctx->mem, grp + 0x38u);
            uint32_t arr = mem_rd32(ctx->mem, grp + 0x40u);
            if (cnt == 0u || cnt > 65536u || !arr ||
                !ww2_guest_va_readable_ctx(ctx, arr + (cnt - 1u) * 4u, 4u)) {
                break;
            }
            uint32_t obj = mem_rd32(ctx->mem, arr + (cnt - 1u) * 4u);
            if (obj && ww2_rtti_inptr_valid(ctx, obj) && delete_obj_fn) {
                ctx->ecx = obj;
                push32(ctx, 0x004e269cu);
                delete_obj_fn(ctx);
            }
            if (mem_rd32(ctx->mem, grp + 0x38u) >= cnt) {
                mem_wr32(ctx->mem, grp + 0x38u, cnt - 1u);
            }
        }
    }
    if (ww2_guest_va_readable_ctx(ctx, WW2_VA_DATABLOCK_NEXTID, 4u)) {
        mem_wr32(ctx->mem, WW2_VA_DATABLOCK_NEXTID, 0u);
    }
    if (ww2_guest_va_readable_ctx(ctx, WW2_VA_DATABLOCK_STATE, 4u)) {
        mem_wr32(ctx->mem, WW2_VA_DATABLOCK_STATE, 3u);
    }
    ctx->ebx = saved_ebx; ctx->ebp = saved_ebp; ctx->esi = saved_esi; ctx->edi = saved_edi;
}

static inline bool va_readable(const WWProcess* p, uint32_t va, uint32_t sz) {
    return ww2_hooks_va_readable(p, va, sz);
}

static bool read_sim_name(WWProcess* p, uint32_t obj_va, char* out, size_t cap) {
    out[0] = '\0';
    if (!va_readable(p, obj_va, 0x24u)) return false;
    uint32_t name_va = mem_rd32(p->cpu.mem, obj_va + 0x08u);
    if (!va_readable(p, name_va, 1u)) return false;
    size_t i = 0;
    while (i + 1 < cap && va_readable(p, name_va + (uint32_t)i, 1u)) {
        uint8_t c = mem_rd8(p->cpu.mem, name_va + (uint32_t)i);
        if (!c) break;
        if (c < 0x20u || c >= 0x7Fu) { out[0] = '\0'; return false; }
        out[i++] = (char)c;
    }
    out[i] = '\0';
    return i > 0;
}

static bool is_text_edit_ctrl(WWProcess* p, uint32_t ctrl_va) {
    if (!va_readable(p, ctrl_va, 0x88u)) return false;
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
static float g_base_play_fov_rad = 0.0f;
static uint32_t g_wide_play_va = 0u;
static int32_t g_wide_applied_w = 0;
static uint32_t g_rot_play_va = 0u;
static uint32_t g_rot_btn_va[3] = { 0u, 0u, 0u };

void ww2_hooks_reset(void) {
    g_rtti_bad_inptr_logs = 0;
    g_pad_was_active = false;
    g_cam_cur_x = 0.0f;
    g_cam_cur_y = 0.0f;
    g_cam_step_frame = (uint64_t)-1;
    g_last_canvas_summary[0] = '\0';
    g_base_play_fov_rad = 0.0f;
    g_wide_play_va = 0u;
    g_wide_applied_w = 0;
    g_rot_play_va = 0u;
    g_rot_btn_va[0] = g_rot_btn_va[1] = g_rot_btn_va[2] = 0u;
}

/* Locate Westward II's native BuildingRotate1/2/3 SLImage controls inside PlayGui
 * (verified in client/ui/playGui.gui.dso & client/scripts/client_building.cs.dso).
 * Cached once per PlayGui instance so per-frame checking is O(1). */
static void scan_rotate_buttons_recursive(WWProcess* p, uint32_t node_va, int depth) {
    if (depth > 4 || !va_readable(p, node_va, 0x44u)) return;
    if (g_rot_btn_va[0] && g_rot_btn_va[1] && g_rot_btn_va[2]) return;
    uint8_t* mem = p->cpu.mem;
    int32_t count = (int32_t)mem_rd32(mem, node_va + 0x38u);
    uint32_t list_va = mem_rd32(mem, node_va + 0x40u);
    if (count <= 0 || count > 256 || !va_readable(p, list_va, (uint32_t)count * 4u)) return;
    for (int32_t i = 0; i < count; i++) {
        uint32_t cva = mem_rd32(mem, list_va + (uint32_t)i * 4u);
        if (!va_readable(p, cva, 0x44u)) continue;
        char cname[64];
        if (read_sim_name(p, cva, cname, sizeof(cname))) {
            if (strcmp(cname, "BuildingRotate1") == 0)      g_rot_btn_va[0] = cva;
            else if (strcmp(cname, "BuildingRotate2") == 0) g_rot_btn_va[1] = cva;
            else if (strcmp(cname, "BuildingRotate3") == 0) g_rot_btn_va[2] = cva;
        }
        scan_rotate_buttons_recursive(p, cva, depth + 1);
        if (g_rot_btn_va[0] && g_rot_btn_va[1] && g_rot_btn_va[2]) return;
    }
}

static bool query_can_rotate_building(WWProcess* p, uint32_t play_va) {
    if (!p || !play_va) return false;
    if (g_rot_play_va != play_va || (!g_rot_btn_va[0] && !g_rot_btn_va[1] && !g_rot_btn_va[2])) {
        g_rot_play_va = play_va;
        g_rot_btn_va[0] = g_rot_btn_va[1] = g_rot_btn_va[2] = 0u;
        scan_rotate_buttons_recursive(p, play_va, 0);
    }
    uint8_t* mem = p->cpu.mem;
    for (int i = 0; i < 3; i++) {
        uint32_t bva = g_rot_btn_va[i];
        if (va_readable(p, bva, 0x128u)) {
            uint8_t vis  = mem_rd8(mem, bva + 0x6cu);
            uint8_t dis  = mem_rd8(mem, bva + 0x124u);
            uint8_t lock = mem_rd8(mem, bva + 0x125u);
            if (vis != 0u && dis == 0u && lock == 0u) {
                return true;
            }
        }
    }
    return false;
}

/* Query Westward II's live gSelection global RB-tree at 0x0088bf40 (verified in
 * sub_4a93b0 SLSelection::getSelectedGroup, sub_4aa840 addGroup, sub_47a3b0 getSize):
 *   map = [0x0088bf40] -> head = [map+0x04] -> root = [head+0x04]
 *   node: +0x00 left, +0x08 right, +0x0c key (0 = $SELECT_ID), +0x10 SLSelectionList*, +0x1d _Isnil
 *   list+0x38 -> vector header (+0x04 begin, +0x08 end); selected count = (end - begin) >> 2. */
static bool query_has_selection(WWProcess* p) {
    if (!p || !p->cpu.mem) return false;
    uint8_t* mem = p->cpu.mem;
    if (!va_readable(p, WW2_VA_GSELECTION_MAP, 4u)) return false;
    uint32_t map_va = mem_rd32(mem, WW2_VA_GSELECTION_MAP);
    if (!va_readable(p, map_va, 0x0cu)) return false;
    uint32_t head = mem_rd32(mem, map_va + 0x04u);
    if (!va_readable(p, head, 0x20u)) return false;
    uint32_t node = mem_rd32(mem, head + 0x04u);
    uint32_t group_va = 0u;
    const uint32_t target_key = 0u; // $SELECT_ID
    for (int step = 0; step < 32 && va_readable(p, node, 0x20u); step++) {
        if (mem_rd8(mem, node + 0x1du) != 0u) break; // _Isnil sentinel
        uint32_t key = mem_rd32(mem, node + 0x0cu);
        if (key == target_key) {
            group_va = mem_rd32(mem, node + 0x10u);
            break;
        }
        node = mem_rd32(mem, node + (key < target_key ? 8u : 0u));
    }
    if (!va_readable(p, group_va, 0x3cu)) return false;
    uint32_t vec = mem_rd32(mem, group_va + 0x38u);
    if (!va_readable(p, vec, 0x0cu)) return false;
    uint32_t beg = mem_rd32(mem, vec + 0x04u);
    uint32_t end = mem_rd32(mem, vec + 0x08u);
    return (beg != 0u && end > beg);
}

/* Mirror Torque's Platform::setWindowSize (sub_601540) verbatim so SLImage / SLTextImage
 * sprite draw dimensions (gIconScaleX/Y) stay 1:1 synchronized with resized mBounds hitboxes! */
static void ww2_set_window_size_and_scales(WWProcess* p, uint8_t* mem, int32_t w, int32_t h) {
    mem_wr32(mem, WW2_VA_WINDOW_W, (uint32_t)w);
    mem_wr32(mem, WW2_VA_WINDOW_H, (uint32_t)h);
    if (va_readable(p, WW2_VA_TEXT_SCALE_X, 0x20u)) {
        float base_tw = mem_rd_f32(mem, WW2_VA_TEXT_BASE_W);
        float base_th = mem_rd_f32(mem, WW2_VA_TEXT_BASE_H);
        float base_iw = mem_rd_f32(mem, WW2_VA_ICON_BASE_W);
        float base_ih = mem_rd_f32(mem, WW2_VA_ICON_BASE_H);
        if (base_tw > 1.0f) mem_wr_f32(mem, WW2_VA_TEXT_SCALE_X, (float)w / base_tw);
        if (base_th > 1.0f) mem_wr_f32(mem, WW2_VA_TEXT_SCALE_Y, (float)h / base_th);
        if (base_iw > 1.0f) mem_wr_f32(mem, WW2_VA_ICON_SCALE_X, (float)w / base_iw);
        if (base_ih > 1.0f) mem_wr_f32(mem, WW2_VA_ICON_SCALE_Y, (float)h / base_ih);
    }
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

/* Compute true global 1024x768 (or wide) screen-space coordinates of a GuiControl
 * by walking its SimObject::mGroup (+0x04) parent chain up to Canvas. */
static void compute_ctrl_global_rect(WWProcess* p, uint32_t ctrl_va, uint32_t canvas_va,
                                     int32_t* ox, int32_t* oy, int32_t* ow, int32_t* oh) {
    uint8_t* mem = p->cpu.mem;
    int32_t gx = (int32_t)mem_rd32(mem, ctrl_va + 0x78u);
    int32_t gy = (int32_t)mem_rd32(mem, ctrl_va + 0x7cu);
    int32_t gw = (int32_t)mem_rd32(mem, ctrl_va + 0x80u);
    int32_t gh = (int32_t)mem_rd32(mem, ctrl_va + 0x84u);
    uint32_t cur = mem_rd32(mem, ctrl_va + 0x04u);
    for (int depth = 0; depth < 16 && cur != 0u && cur != canvas_va; depth++) {
        if (!va_readable(p, cur, 0x88u)) break;
        gx += (int32_t)mem_rd32(mem, cur + 0x78u);
        gy += (int32_t)mem_rd32(mem, cur + 0x7cu);
        cur = mem_rd32(mem, cur + 0x04u);
    }
    *ox = gx; *oy = gy; *ow = gw; *oh = gh;
}

/* Extract live ASCII/UTF-8 text from Torque's GuiTextEditCtrl StringBuffer (+0x4e8/+0x4f0). */
static void read_text_edit_buffer(WWProcess* p, uint32_t ctrl_va, char* out, size_t cap) {
    out[0] = '\0';
    if (!va_readable(p, ctrl_va, 0x4f4u)) return;
    uint8_t* mem = p->cpu.mem;
    int32_t count = (int32_t)mem_rd32(mem, ctrl_va + 0x4e8u);
    uint32_t buf_va = mem_rd32(mem, ctrl_va + 0x4f0u);
    if (count <= 1 || count > 1024 || !va_readable(p, buf_va, (uint32_t)count * 2u)) return;
    size_t pos = 0;
    for (int32_t i = 0; i < count - 1 && pos + 1 < cap; i++) {
        uint16_t ch = mem_rd16(mem, buf_va + (uint32_t)i * 2u);
        if (ch == 0u) break;
        if (ch >= 0x20u && ch < 0x7Fu) {
            out[pos++] = (char)ch;
        }
    }
    out[pos] = '\0';
}

/* Dynamically switch between crisp 4:3 (1024x768) in all menus and true Hor+ widescreen
 * (e.g. 1366x768) while PlayGui is the active root screen, with zero stretching and zero
 * texture reloads. Runs right before GuiCanvas::renderFrame (0x00581d70) so Canvas::checkBounds
 * (sub_583a10) resizes PlayGui + PlayHUD on the very same frame! */
static void ww2_hooks_sync_widescreen(WWProcess* p, uint32_t canvas_va) {
    uint8_t* mem = p->cpu.mem;
    int target_w = atomic_load(&p->wide_game_w);
    if (target_w < 1024) target_w = 1024;
    if (target_w > 1600) target_w = 1600;
    target_w &= ~1; // keep even pixel width

    bool on_play_root = false;
    uint32_t root_va = 0u;
    int32_t count = (int32_t)mem_rd32(mem, canvas_va + 0x38u);
    uint32_t list_va = mem_rd32(mem, canvas_va + 0x40u);
    if (count > 0 && count <= 32 && va_readable(p, list_va, 4u)) {
        root_va = mem_rd32(mem, list_va);
        char rname[64] = "";
        if (read_sim_name(p, root_va, rname, sizeof(rname)) && strcmp(rname, "PlayGui") == 0) {
            on_play_root = true;
        }
    }

    int desired_w = (on_play_root && target_w > 1024) ? target_w : 1024;
    int32_t cur_win_w = (int32_t)mem_rd32(mem, WW2_VA_WINDOW_W);
    int32_t cur_win_h = (int32_t)mem_rd32(mem, WW2_VA_WINDOW_H);

    // Only activate once Torque has initialized its normal 1024x768 window
    if (cur_win_h < 480) return;

    if (on_play_root && desired_w > 1024 && va_readable(p, root_va, 0x1f8u)) {
        if (g_wide_play_va != root_va) {
            g_wide_play_va = root_va;
            g_base_play_fov_rad = 0.0f;
        }
        float cur_force_fov = mem_rd_f32(mem, root_va + 0x1dcu);
        float last_fov_rad  = mem_rd_f32(mem, root_va + 0x1f0u);
        // Capture base 4:3 FOV on first PlayGui frame before we write mForceFOV
        if (g_base_play_fov_rad <= 0.05f && cur_force_fov == 0.0f &&
            last_fov_rad > 0.1f && last_fov_rad < 2.8f) {
            g_base_play_fov_rad = last_fov_rad;
        }
        // Only widen once base FOV is captured
        float base_rad = g_base_play_fov_rad;
        if (base_rad > 0.1f) {
            if (cur_win_w != desired_w || g_wide_applied_w != desired_w) {
                ww2_set_window_size_and_scales(p, mem, desired_w, cur_win_h);
                g_wide_applied_w = desired_w;
            }
            p->screen_w = desired_w;
            p->screen_h = cur_win_h;
            double ratio = ((double)desired_w / (double)cur_win_h) / (4.0 / 3.0);
            double wide_rad = 2.0 * atan(tan((double)base_rad * 0.5) * ratio);
            float wide_deg = (float)(wide_rad * (180.0 / 3.14159265358979323846));
            if (wide_deg > 10.0f && wide_deg < 135.0f) {
                mem_wr_f32(mem, root_va + 0x1dcu, wide_deg);
            }
        }
    } else {
        // Non-PlayGui screen (or Classic 4:3 selected): keep crisp unstretched 1024x768
        if (on_play_root && va_readable(p, root_va, 0x1e0u) && g_wide_applied_w > 1024) {
            mem_wr_f32(mem, root_va + 0x1dcu, 0.0f);
        }
        if (g_wide_applied_w > 1024 || cur_win_w != 1024) {
            if (cur_win_w > 1024 && desired_w == 1024) {
                ww2_set_window_size_and_scales(p, mem, 1024, 768);
                p->screen_w = 1024;
                p->screen_h = 768;
            }
            g_wide_applied_w = 1024;
        }
    }
}

/* Called right before GuiCanvas::renderFrame (0x00581d70) so Torque never draws
 * a stray software arrow/glove cursor on Frame 1 or after script showCursor(true)
 * calls when running in pure touch mode, AND dynamically switches 4:3 <-> Hor+ 16:9. */
void ww2_hooks_pre_render(WWProcess* p) {
    if (!p || !p->cpu.mem) return;
    uint8_t* mem = p->cpu.mem;
    uint32_t canvas_va = mem_rd32(mem, WW2_VA_CANVAS_PTR);
    if (!va_readable(p, canvas_va, 0x104u)) return;
    ww2_hooks_sync_widescreen(p, canvas_va);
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
    if (!va_readable(p, canvas_va, 0x104u)) {
        p->in_gameplay_gui = false;
        p->ime_visible = false;
        return;
    }

    // 1. Inspect Canvas child stack: element 0 = root content control, [1..n-1] = dialogs
    int32_t count = (int32_t)mem_rd32(mem, canvas_va + 0x38u);
    uint32_t list_va = mem_rd32(mem, canvas_va + 0x40u);
    if (count <= 0 || count > 32 || !va_readable(p, list_va, (uint32_t)count * 4u)) {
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
    if (va_readable(p, top_va, 0xacu)) resp = mem_rd32(mem, top_va + 0xa8u);
    if (!is_text_edit_ctrl(p, resp) && va_readable(p, canvas_va, 0xacu)) {
        uint32_t cresp = mem_rd32(mem, canvas_va + 0xa8u);
        if (is_text_edit_ctrl(p, cresp)) resp = cresp;
    }
    if (is_text_edit_ctrl(p, resp)) {
        p->ime_visible = true;
        p->ime_box_va = resp;
        compute_ctrl_global_rect(p, resp, canvas_va, &p->ime_x, &p->ime_y, &p->ime_w, &p->ime_h);
        read_text_edit_buffer(p, resp, p->ime_text, sizeof(p->ime_text));
    } else {
        p->ime_visible = false;
        p->ime_box_va = 0;
        p->ime_text[0] = '\0';
    }

    // 3. Strict Gameplay-Only Touch Gate:
    //    PlayGui MUST be the active root content control AND no modal dialog/pause
    //    menu may be open AND no text box may be focused.
    bool on_play = (strcmp(root_name, "PlayGui") == 0);
    if (!on_play) {
        g_rot_play_va = 0u;
        g_rot_btn_va[0] = g_rot_btn_va[1] = g_rot_btn_va[2] = 0u;
    }
    bool in_play = on_play && !has_modal && !p->ime_visible;
    p->in_gameplay_gui = in_play;
    // Detect active 3D building/tool blueprint attached to cursor (PlayGui::attachObject -> 0x0088ba38)
    uint32_t attached_va = va_readable(p, WW2_VA_ATTACHED_OBJ, 4u)
        ? mem_rd32(mem, WW2_VA_ATTACHED_OBJ) : 0u;
    p->placing_building = in_play && (attached_va != 0u);
    p->can_rotate_building = p->placing_building && query_can_rotate_building(p, root_va);
    p->has_selection = in_play && query_has_selection(p);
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
    if (p->can_rotate_building) st |= WW_STATE_CAN_ROTATE_BLDG;
    if (p->has_selection) st |= WW_STATE_HAS_SELECTION;
    return st;
}
