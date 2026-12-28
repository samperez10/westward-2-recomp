/* Compatibility shims for symbols the ported Westward 1 core still references. */
#include "ww2_host.h"

/* Westward 1 had SecuROM idiom-F dispatch. Westward II has no SecuROM. */
bool ww_securom_f_dispatch(WWProcess* p, uint32_t va) {
    (void)p; (void)va;
    return false;
}

/* GapiDraw is absent from Westward II; its call paths are inert. */
bool ww_gapidraw_call(WWProcess* p, const char* dll, const char* sym) {
    return ww2_gl_dynamic_call(p, dll, sym);
}

bool ww_bass_call(WWProcess* p, const char* dll, const char* sym) {
    return ww2_al_dynamic_call(p, dll, sym);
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
