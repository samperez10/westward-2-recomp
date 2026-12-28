/* OpenAL bridge. Stage 1: fail-closed, see ww2_gl.c for the staging rationale. */
#include "ww2_host.h"

bool ww2_al_dynamic_call(WWProcess* p, const char* dll, const char* sym) {
    (void)p;
    fprintf(stderr, "[AL] unresolved dynamic import %s!%s\n", dll ? dll : "?", sym ? sym : "?");
    return false;
}

void ww2_al_init(WWProcess* p) { (void)p; }
void ww2_al_shutdown(WWProcess* p) { (void)p; }
void ww2_al_set_paused(WWProcess* p, bool paused) { (void)p; (void)paused; }
