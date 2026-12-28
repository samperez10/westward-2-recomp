/* Compatibility shims for symbols the ported Westward 1 core still references. */
#include "ww2_host.h"

#include <strings.h>

/* Westward 1 had SecuROM idiom-F dispatch. Westward II has no SecuROM. */
bool ww_securom_f_dispatch(WWProcess* p, uint32_t va) {
    (void)p; (void)va;
    return false;
}

/* Westward 1 routed these two names to GapiDraw and BASS. Westward II uses
 * OpenGL and OpenAL instead, so they forward there - but only for the modules
 * that layer actually owns. Claiming everything is what sent KERNEL32 imports
 * into the GL handler. */
static bool is_gl_module(const char* dll) {
    return !strcasecmp(dll, "opengl32") || !strcasecmp(dll, "opengl32.dll") ||
           !strcasecmp(dll, "glu32") || !strcasecmp(dll, "glu32.dll") ||
           !strcasecmp(dll, "opengl2d3d") || !strcasecmp(dll, "opengl2d3d.dll") ||
           !strcasecmp(dll, "glu2d3d") || !strcasecmp(dll, "glu2d3d.dll");
}

static bool is_al_module(const char* dll) {
    return !strcasecmp(dll, "openal32") || !strcasecmp(dll, "openal32.dll") ||
           !strcasecmp(dll, "wrap_oal") || !strcasecmp(dll, "wrap_oal.dll");
}

bool ww_gapidraw_call(WWProcess* p, const char* dll, const char* sym) {
    if (!dll || !sym) return false;
    if (is_gl_module(dll) || is_al_module(dll)) return false;
    if (!strncmp(sym, "gl", 2) || !strncmp(sym, "wgl", 3))
        return ww2_gl_dynamic_call(p, dll, sym);
    return false;
}

bool ww_bass_call(WWProcess* p, const char* dll, const char* sym) {
    if (!dll || !sym) return false;
    if (is_al_module(dll)) return ww2_al_dynamic_call(p, dll, sym);
    return false;
}

uint32_t ww_gapidraw_acquire_surface_dc(WWProcess* p, uint32_t surf_va) {
    (void)p; (void)surf_va;
    return 0;
}

void ww_gapidraw_release_surface_dc(WWProcess* p, uint32_t surf_va, uint32_t hdc) {
    (void)p; (void)surf_va; (void)hdc;
}

bool ww_gapidraw_get_dc_pixels(WWProcess* p, uint32_t hdc, uint32_t** out_rgba,
                               int* out_w, int* out_h) {
    (void)p; (void)hdc; (void)out_rgba; (void)out_w; (void)out_h;
    return false;
}

/* RDTSC is used by Torque for timing only. Keep it monotonic and, in headless
 * mode, deterministic: a fixed increment per call means identical runs stay
 * identical, which matters more than wall-clock accuracy here. */
void recomp_rdtsc(CpuContext* ctx) {
    static uint64_t ticks;
    ticks += 1000ull;
    ctx->eax = (uint32_t)ticks;
    ctx->edx = (uint32_t)(ticks >> 32);
}
