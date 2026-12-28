/* OpenGL 1.x bridge.
 *
 * Westward II resolves GL entry points by name from opengl32/glu32 or the
 * shipped opengl2d3d.dll/glu2d3d.dll pair. The guest calls them through
 * runtime-allocated thunks, so this layer only has to answer by name.
 *
 * Stage 1 (this file): fail-closed. Every GL request is refused, which makes
 * the first missing function explicit instead of silently rendering nothing.
 * Stage 2 replaces `ww2_gl_resolve` with the gl4es-backed table.
 */
#include "ww2_host.h"

bool ww2_gl_dynamic_call(WWProcess* p, const char* dll, const char* sym) {
    (void)p;
    fprintf(stderr, "[GL] unresolved dynamic import %s!%s\n", dll ? dll : "?", sym ? sym : "?");
    return false;
}

void ww2_gl_init(WWProcess* p) { (void)p; }
void ww2_gl_shutdown(WWProcess* p) { (void)p; }
