/* OpenGL 1.x bridge for the host build.
 *
 * Westward II is an OpenGL 1.x game: it resolves entry points by name from
 * opengl32/glu32, or from the shipped opengl2d3d.dll pair, and draws with the
 * fixed-function pipeline. On this device mesa provides a full compatibility
 * profile, so the host does not need gl4es: we create a surfaceless EGL
 * context with an offscreen framebuffer and call libGL directly.
 *
 * Argument marshalling is the delicate part. The guest is x86 stdcall; the
 * host is AAPCS64, where integer and float arguments travel in different
 * register banks. So each entry point gets an explicit wrapper with real
 * parameter types instead of a generic variadic call.
 *
 * Guest pointers are translated with guest_ptr(): the arena is host-addressable,
 * so a guest VA maps to (mem + va) directly.
 *
 * Names with no wrapper are logged once and their arguments are popped using
 * the arity table generated from the shipped DLL's stdcall decorations. That
 * keeps the stack correct so the run continues and reports the next gap.
 */
#define _GNU_SOURCE
/* mesa declares the EXT entry points only with this set */
#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES 1
#endif
#include "ww2_host.h"
#include "ww2_gl_arity.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#ifndef WW_ANDROID_APP

#include <dlfcn.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>

#ifndef GL_DEPTH_STENCIL_ATTACHMENT_EXT
#define GL_DEPTH_STENCIL_ATTACHMENT_EXT 0x821A
#endif

#define WW2_GL_W 800
#define WW2_GL_H 600

static EGLDisplay g_dpy = EGL_NO_DISPLAY;
static EGLContext g_ctx = EGL_NO_CONTEXT;
static GLuint g_fbo, g_color, g_depth;
static bool g_ready;
static uint32_t g_frame[WW2_GL_W * WW2_GL_H];
static uint32_t g_swap_chain; /* headless: one buffer is enough */
static bool g_logged_once_missing;

static void* guest_ptr(CpuContext* c, uint32_t va) {
    return va ? (void*)(c->mem + va) : NULL;
}

static unsigned gl_arity(const char* name) {
    const unsigned n = sizeof(k_ww2_gl_arity) / sizeof(k_ww2_gl_arity[0]);
    unsigned lo = 0, hi = n;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        int cmp = strcmp(name, k_ww2_gl_arity[mid].name);
        if (cmp == 0) return k_ww2_gl_arity[mid].nargs;
        if (cmp < 0) hi = mid;
        else lo = mid + 1;
    }
    return 0xFFFFu;
}

static uint64_t call_int(void* fn, const uint32_t* a, unsigned n) {
    switch (n) {
        case 0: return ((uint64_t (*)(void))fn)();
        case 1: return ((uint64_t (*)(uint64_t))fn)(a[0]);
        case 2: return ((uint64_t (*)(uint64_t, uint64_t))fn)(a[0], a[1]);
        case 3: return ((uint64_t (*)(uint64_t, uint64_t, uint64_t))fn)(a[0], a[1], a[2]);
        case 4: return ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t))fn)(a[0], a[1], a[2], a[3]);
        case 5: return ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))fn)(
                    a[0], a[1], a[2], a[3], a[4]);
        case 6: return ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))fn)(
                    a[0], a[1], a[2], a[3], a[4], a[5]);
        case 7: return ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                      uint64_t))fn)(a[0], a[1], a[2], a[3], a[4], a[5], a[6]);
        case 8: return ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                      uint64_t, uint64_t))fn)(a[0], a[1], a[2], a[3], a[4], a[5],
                                                              a[6], a[7]);
        default: return 0;
    }
}

static float f32(const CpuContext* c, unsigned idx) {
    uint32_t bits = mem_rd32(c->mem, c->esp + 4u + idx * 4u);
    float v;
    memcpy(&v, &bits, 4);
    return v;
}

/* ---- lifecycle ---------------------------------------------------- */

static bool gl_context_up(void) {
    if (g_ready) return true;
    PFNEGLGETPLATFORMDISPLAYEXTPROC getp =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    g_dpy = getp ? getp(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL)
                 : eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g_dpy == EGL_NO_DISPLAY) return false;
    EGLint maj, min;
    if (!eglInitialize(g_dpy, &maj, &min)) return false;
    EGLint cfg_attrs[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                           EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                           EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
                           EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8,
                           EGL_NONE };
    EGLConfig cfg;
    EGLint n = 0;
    if (!eglChooseConfig(g_dpy, cfg_attrs, &cfg, 1, &n) || n < 1) return false;
    if (!eglBindAPI(EGL_OPENGL_API)) return false;
    EGLint ctx_attrs[] = { EGL_CONTEXT_MAJOR_VERSION, 2, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE };
    g_ctx = eglCreateContext(g_dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    if (g_ctx == EGL_NO_CONTEXT) return false;
    if (!eglMakeCurrent(g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, g_ctx)) return false;

    glGenTextures(1, &g_color);
    glBindTexture(GL_TEXTURE_2D, g_color);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, WW2_GL_W, WW2_GL_H, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenRenderbuffersEXT(1, &g_depth);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, g_depth);
    glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_DEPTH24_STENCIL8_EXT, WW2_GL_W, WW2_GL_H);
    glGenFramebuffersEXT(1, &g_fbo);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, g_fbo);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, g_color, 0);
    glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_DEPTH_STENCIL_ATTACHMENT_EXT,
                                 GL_RENDERBUFFER_EXT, g_depth);
    if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT) return false;
    glViewport(0, 0, WW2_GL_W, WW2_GL_H);
    g_ready = true;
    fprintf(stderr, "[GL] %s | %s | FBO %dx%d\n",
            (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER),
            WW2_GL_W, WW2_GL_H);
    return true;
}

void ww2_gl_init(WWProcess* p) {
    (void)p;
    gl_context_up();
}

void ww2_gl_shutdown(WWProcess* p) {
    (void)p;
}

/* Read the framebuffer back and hand it to the host as top-down RGBA. */
static void present(WWProcess* p) {
    if (!g_ready) return;
    glFinish();
    static uint8_t raw[WW2_GL_W * WW2_GL_H * 4];
    glReadPixels(0, 0, WW2_GL_W, WW2_GL_H, GL_RGBA, GL_UNSIGNED_BYTE, raw);
    for (int y = 0; y < WW2_GL_H; y++) {
        const uint8_t* src = raw + (size_t)(WW2_GL_H - 1 - y) * WW2_GL_W * 4;
        uint8_t* dst = (uint8_t*)(g_frame + (size_t)y * WW2_GL_W);
        for (int x = 0; x < WW2_GL_W; x++) {
            dst[x * 4 + 0] = src[x * 4 + 0];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 2];
            dst[x * 4 + 3] = 0xFF;
        }
    }
    if (p->on_present) p->on_present(p->cb_user, g_frame, WW2_GL_W, WW2_GL_H);
    g_swap_chain++;
}

/* ---- entry points with float or pointer arguments ------------------ */

#define STD(name, n) static void name(CpuContext* c, WWProcess* p)
#define RET(n) ret_stdcall(c, n, 0)

STD(gl_vertex2f, 2) { glVertex2f(f32(c, 0), f32(c, 1)); RET(2); }
STD(gl_vertex3f, 3) { glVertex3f(f32(c, 0), f32(c, 1), f32(c, 2)); RET(3); }
STD(gl_vertex3fv, 1) { glVertex3fv((const GLfloat*)guest_ptr(c, arg_u32(c, 0))); RET(1); }
STD(gl_color3f, 3) { glColor3f(f32(c, 0), f32(c, 1), f32(c, 2)); RET(3); }
STD(gl_color4f, 4) { glColor4f(f32(c, 0), f32(c, 1), f32(c, 2), f32(c, 3)); RET(4); }
STD(gl_color3fv, 1) { glColor3fv((const GLfloat*)guest_ptr(c, arg_u32(c, 0))); RET(1); }
STD(gl_color4fv, 1) { glColor4fv((const GLfloat*)guest_ptr(c, arg_u32(c, 0))); RET(1); }
STD(gl_color4ub, 4) {
    glColor4ub((GLubyte)arg_u32(c, 0), (GLubyte)arg_u32(c, 1),
               (GLubyte)arg_u32(c, 2), (GLubyte)arg_u32(c, 3));
    RET(4);
}
STD(gl_normal3f, 3) { glNormal3f(f32(c, 0), f32(c, 1), f32(c, 2)); RET(3); }
STD(gl_texcoord2f, 2) { glTexCoord2f(f32(c, 0), f32(c, 1)); RET(2); }
STD(gl_translatef, 3) { glTranslatef(f32(c, 0), f32(c, 1), f32(c, 2)); RET(3); }
STD(gl_rotatef, 4) { glRotatef(f32(c, 0), f32(c, 1), f32(c, 2), f32(c, 3)); RET(4); }
STD(gl_scalef, 3) { glScalef(f32(c, 0), f32(c, 1), f32(c, 2)); RET(3); }
STD(gl_ortho, 6) {
    glOrtho(f32(c, 0), f32(c, 1), f32(c, 2), f32(c, 3), f32(c, 4), f32(c, 5));
    RET(6);
}
STD(gl_frustum, 6) {
    glFrustum(f32(c, 0), f32(c, 1), f32(c, 2), f32(c, 3), f32(c, 4), f32(c, 5));
    RET(6);
}
STD(gl_clearcolor, 4) {
    glClearColor(f32(c, 0), f32(c, 1), f32(c, 2), f32(c, 3));
    RET(4);
}
STD(gl_cleardepth, 1) { glClearDepth((GLclampd)f32(c, 0)); RET(1); }
STD(gl_alphafunc, 2) { glAlphaFunc((GLenum)arg_u32(c, 0), f32(c, 1)); RET(2); }
STD(gl_linewidth, 1) { glLineWidth(f32(c, 0)); RET(1); }
STD(gl_pointsize, 1) { glPointSize(f32(c, 0)); RET(1); }
STD(gl_polygonoffset, 2) { glPolygonOffset(f32(c, 0), f32(c, 1)); RET(2); }
STD(gl_texenvf, 3) { glTexEnvf((GLenum)arg_u32(c, 0), (GLenum)arg_u32(c, 1), f32(c, 2)); RET(3); }
STD(gl_texparameterf, 3) { glTexParameterf((GLenum)arg_u32(c, 0), (GLenum)arg_u32(c, 1), f32(c, 2)); RET(3); }
STD(gl_fogf, 2) { glFogf((GLenum)arg_u32(c, 0), f32(c, 1)); RET(2); }
STD(gl_fogfv, 2) { glFogfv((GLenum)arg_u32(c, 0), (const GLfloat*)guest_ptr(c, arg_u32(c, 1))); RET(2); }
STD(gl_lightf, 3) {
    glLightf((GLenum)arg_u32(c, 0), (GLenum)arg_u32(c, 1), f32(c, 2));
    RET(3);
}
STD(gl_lightfv, 3) {
    glLightfv((GLenum)arg_u32(c, 0), (GLenum)arg_u32(c, 1),
              (const GLfloat*)guest_ptr(c, arg_u32(c, 2)));
    RET(3);
}
STD(gl_lightmodelfv, 2) {
    glLightModelfv((GLenum)arg_u32(c, 0), (const GLfloat*)guest_ptr(c, arg_u32(c, 1)));
    RET(2);
}
STD(gl_materialf, 3) {
    glMaterialf((GLenum)arg_u32(c, 0), (GLenum)arg_u32(c, 1), f32(c, 2));
    RET(3);
}
STD(gl_materialfv, 3) {
    glMaterialfv((GLenum)arg_u32(c, 0), (GLenum)arg_u32(c, 1),
                 (const GLfloat*)guest_ptr(c, arg_u32(c, 2)));
    RET(3);
}

STD(gl_loadmatrixf, 1) { glLoadMatrixf((const GLfloat*)guest_ptr(c, arg_u32(c, 0))); RET(1); }
STD(gl_multmatrixf, 1) { glMultMatrixf((const GLfloat*)guest_ptr(c, arg_u32(c, 0))); RET(1); }

STD(gl_teximage2d, 9) {
    glTexImage2D((GLenum)arg_u32(c, 0), (GLint)arg_u32(c, 1), (GLint)arg_u32(c, 2),
                 (GLsizei)arg_u32(c, 3), (GLsizei)arg_u32(c, 4), (GLint)arg_u32(c, 5),
                 (GLenum)arg_u32(c, 6), (GLenum)arg_u32(c, 7),
                 guest_ptr(c, arg_u32(c, 8)));
    RET(9);
}
STD(gl_texsubimage2d, 9) {
    glTexSubImage2D((GLenum)arg_u32(c, 0), (GLint)arg_u32(c, 1), (GLint)arg_u32(c, 2),
                    (GLsizei)arg_u32(c, 3), (GLsizei)arg_u32(c, 4), (GLenum)arg_u32(c, 5),
                    (GLenum)arg_u32(c, 6), (GLenum)arg_u32(c, 7),
                    guest_ptr(c, arg_u32(c, 8)));
    RET(9);
}
STD(gl_gentextures, 2) { glGenTextures((GLsizei)arg_u32(c, 0), (GLuint*)guest_ptr(c, arg_u32(c, 1))); RET(2); }
STD(gl_deletetextures, 2) { glDeleteTextures((GLsizei)arg_u32(c, 0), (const GLuint*)guest_ptr(c, arg_u32(c, 1))); RET(2); }
STD(gl_getintegerv, 2) { glGetIntegerv((GLenum)arg_u32(c, 0), (GLint*)guest_ptr(c, arg_u32(c, 1))); RET(2); }
STD(gl_getfloatv, 2) { glGetFloatv((GLenum)arg_u32(c, 0), (GLfloat*)guest_ptr(c, arg_u32(c, 1))); RET(2); }
STD(gl_getbooleanv, 2) { glGetBooleanv((GLenum)arg_u32(c, 0), (GLboolean*)guest_ptr(c, arg_u32(c, 1))); RET(2); }
STD(gl_readpixels, 7) {
    glReadPixels((GLint)arg_u32(c, 0), (GLint)arg_u32(c, 1), (GLsizei)arg_u32(c, 2),
                 (GLsizei)arg_u32(c, 3), (GLenum)arg_u32(c, 4), (GLenum)arg_u32(c, 5),
                 guest_ptr(c, arg_u32(c, 6)));
    RET(7);
}
STD(gl_vertexpointer, 4) {
    glVertexPointer((GLint)arg_u32(c, 0), (GLenum)arg_u32(c, 1), (GLsizei)arg_u32(c, 2),
                    guest_ptr(c, arg_u32(c, 3)));
    RET(4);
}
STD(gl_colorpointer, 4) {
    glColorPointer((GLint)arg_u32(c, 0), (GLenum)arg_u32(c, 1), (GLsizei)arg_u32(c, 2),
                   guest_ptr(c, arg_u32(c, 3)));
    RET(4);
}
STD(gl_texcoordpointer, 4) {
    glTexCoordPointer((GLint)arg_u32(c, 0), (GLenum)arg_u32(c, 1), (GLsizei)arg_u32(c, 2),
                      guest_ptr(c, arg_u32(c, 3)));
    RET(4);
}
STD(gl_normalpointer, 3) {
    glNormalPointer((GLenum)arg_u32(c, 0), (GLsizei)arg_u32(c, 1),
                    guest_ptr(c, arg_u32(c, 2)));
    RET(3);
}
STD(gl_drawarrays, 3) {
    glDrawArrays((GLenum)arg_u32(c, 0), (GLint)arg_u32(c, 1), (GLsizei)arg_u32(c, 2));
    RET(3);
}
STD(gl_drawelements, 4) {
    glDrawElements((GLenum)arg_u32(c, 0), (GLsizei)arg_u32(c, 1), (GLenum)arg_u32(c, 2),
                   guest_ptr(c, arg_u32(c, 3)));
    RET(4);
}
STD(gl_interleavedarrays, 3) {
    glInterleavedArrays((GLenum)arg_u32(c, 0), (GLsizei)arg_u32(c, 1),
                        guest_ptr(c, arg_u32(c, 2)));
    RET(3);
}
STD(gl_calllists, 3) {
    glCallLists((GLsizei)arg_u32(c, 0), (GLenum)arg_u32(c, 1), guest_ptr(c, arg_u32(c, 2)));
    RET(3);
}
STD(gl_selectbuffer, 2) {
    glSelectBuffer((GLsizei)arg_u32(c, 0), (GLuint*)guest_ptr(c, arg_u32(c, 1)));
    RET(2);
}
STD(gl_feedbackbuffer, 3) {
    glFeedbackBuffer((GLsizei)arg_u32(c, 0), (GLenum)arg_u32(c, 1),
                     (GLfloat*)guest_ptr(c, arg_u32(c, 2)));
    RET(3);
}
STD(gl_getteximage, 5) {
    glGetTexImage((GLenum)arg_u32(c, 0), (GLint)arg_u32(c, 1), (GLenum)arg_u32(c, 2),
                  (GLenum)arg_u32(c, 3), guest_ptr(c, arg_u32(c, 4)));
    RET(5);
}
STD(gl_gettexlevelparameteriv, 4) {
    glGetTexLevelParameteriv((GLenum)arg_u32(c, 0), (GLint)arg_u32(c, 1),
                             (GLenum)arg_u32(c, 2), (GLint*)guest_ptr(c, arg_u32(c, 3)));
    RET(4);
}
STD(gl_bitmap, 7) {
    glBitmap((GLsizei)arg_u32(c, 0), (GLsizei)arg_u32(c, 1), f32(c, 2), f32(c, 3),
             f32(c, 4), f32(c, 5), (const GLubyte*)guest_ptr(c, arg_u32(c, 6)));
    RET(7);
}

/* glGetString returns a host pointer; the guest needs a guest address, so the
 * string is copied into the guest heap once per enum and cached. */
static uint32_t g_string_cache[16];
static GLenum g_string_enum[16];
static unsigned g_string_count;

STD(gl_getstring, 1) {
    GLenum e = (GLenum)arg_u32(c, 0);
    const char* s = (const char*)glGetString(e);
    if (!s) { RET(1); return; }
    for (unsigned i = 0; i < g_string_count; i++) {
        if (g_string_enum[i] == e) { ret_stdcall(c, 1, g_string_cache[i]); return; }
    }
    size_t len = strlen(s) + 1;
    uint32_t va = ww_heap_alloc(p, (uint32_t)len, true);
    if (!va) { RET(1); return; }
    memcpy(c->mem + va, s, len);
    if (g_string_count < 16) {
        g_string_enum[g_string_count] = e;
        g_string_cache[g_string_count] = va;
        g_string_count++;
    }
    ret_stdcall(c, 1, va);
}


/* ---- all-integer calls: state, pipeline and lists ------------------ */

#define INT0(nm, call) STD(nm, 0) { call; RET(0); }
#define INT1(nm, call) STD(nm, 1) { call; RET(1); }
#define INT2(nm, call) STD(nm, 2) { call; RET(2); }
#define INT3(nm, call) STD(nm, 3) { call; RET(3); }
#define INT4(nm, call) STD(nm, 4) { call; RET(4); }
#define A(i) ((GLenum)arg_u32(c, i))
#define I(i) ((GLint)arg_u32(c, i))
#define Z(i) ((GLsizei)arg_u32(c, i))

INT0(gl_loadidentity, glLoadIdentity())
INT0(gl_pushmatrix, glPushMatrix())
INT0(gl_popmatrix, glPopMatrix())
INT0(gl_end, glEnd())
INT0(gl_endlist, glEndList())
INT0(gl_flush, glFlush())
INT0(gl_finish, glFinish())
INT0(gl_popattrib, glPopAttrib())
INT0(gl_popclientattrib, glPopClientAttrib())
INT0(gl_rendermode_none, (void)0)
INT1(gl_begin, glBegin(A(0)))
INT1(gl_enable, glEnable(A(0)))
INT1(gl_disable, glDisable(A(0)))
INT1(gl_clear, glClear((GLbitfield)arg_u32(c, 0)))
INT1(gl_matrixmode, glMatrixMode(A(0)))
INT1(gl_shademodel, glShadeModel(A(0)))
INT1(gl_depthfunc, glDepthFunc(A(0)))
INT1(gl_depthmask, glDepthMask((GLboolean)arg_u32(c, 0)))
INT1(gl_cullface, glCullFace(A(0)))
INT1(gl_frontface, glFrontFace(A(0)))
INT1(gl_clearscc, glClearStencil(I(0)))
INT1(gl_stencilmask, glStencilMask((GLuint)arg_u32(c, 0)))
INT1(gl_pushattrib, glPushAttrib((GLbitfield)arg_u32(c, 0)))
INT1(gl_pushclientattrib, glPushClientAttrib((GLbitfield)arg_u32(c, 0)))
INT1(gl_genlists, glGenLists(I(0)))
INT1(gl_calllist, glCallList((GLuint)arg_u32(c, 0)))
INT2(gl_blendfunc, glBlendFunc(A(0), A(1)))
INT2(gl_hint, glHint(A(0), A(1)))
INT2(gl_pixelstorei, glPixelStorei(A(0), I(1)))
INT2(gl_polygonmode, glPolygonMode(A(0), A(1)))
INT2(gl_bindtexture, glBindTexture(A(0), (GLuint)arg_u32(c, 1)))
INT2(gl_newlist, glNewList((GLuint)arg_u32(c, 0), A(1)))
INT2(gl_deletelists, glDeleteLists((GLuint)arg_u32(c, 0), Z(1)))
INT2(gl_rasterpos2i, glRasterPos2i(I(0), I(1)))
INT2(gl_stencilfunc, glStencilFunc(A(0), I(1), (GLuint)arg_u32(c, 2)))
INT2(gl_stencilop, glStencilOp(A(0), A(1), A(2)))
INT3(gl_texparameteri, glTexParameteri(A(0), A(1), I(2)))
INT3(gl_texenvi, glTexEnvi(A(0), A(1), I(2)))
INT3(gl_stencilmask3, (void)0)
INT4(gl_viewport, glViewport(I(0), I(1), Z(2), Z(3)))
INT4(gl_scissor, glScissor(I(0), I(1), Z(2), Z(3)))
INT4(gl_colormask, glColorMask((GLboolean)arg_u32(c, 0), (GLboolean)arg_u32(c, 1),
                              (GLboolean)arg_u32(c, 2), (GLboolean)arg_u32(c, 3)))
INT4(gl_recti, glRecti(I(0), I(1), I(2), I(3)))
INT0(gl_enableclientstate_0, (void)0)
INT1(gl_enableclientstate, glEnableClientState(A(0)))
INT1(gl_disableclientstate, glDisableClientState(A(0)))
INT1(gl_arrayelement, glArrayElement(I(0)))
INT1(gl_activeTextureARB, glActiveTextureARB(A(0)))
INT1(gl_clientActiveTextureARB, glClientActiveTextureARB(A(0)))
INT1(gl_blendEquationEXT, glBlendEquationEXT(A(0)))

STD(gl_blendcolorEXT, 4) {
    glBlendColorEXT(f32(c, 0), f32(c, 1), f32(c, 2), f32(c, 3));
    RET(4);
}
STD(gl_multitexcoord2fARB, 3) {
    glMultiTexCoord2fARB(A(0), f32(c, 1), f32(c, 2));
    RET(3);
}
STD(gl_depthrange, 2) { glDepthRange((GLclampd)f32(c, 0), (GLclampd)f32(c, 1)); RET(2); }
STD(gl_rectf, 4) { glRectf(f32(c, 0), f32(c, 1), f32(c, 2), f32(c, 3)); RET(4); }
STD(gl_polygonstipple, 1) {
    glPolygonStipple((const GLubyte*)guest_ptr(c, arg_u32(c, 0)));
    RET(1);
}
STD(gl_copytteximage2d, 8) {
    glCopyTexImage2D(A(0), I(1), A(2), I(3), I(4), Z(5), Z(6), I(7));
    RET(8);
}
STD(gl_copytexsubimage2d, 8) {
    glCopyTexSubImage2D(A(0), I(1), I(2), I(3), I(4), I(5), Z(6), Z(7));
    RET(8);
}

/* ---- wgl* and presentation ---------------------------------------- */

STD(wgl_createcontext, 1) { (void)gl_context_up(); ret_stdcall(c, 1, 0x00030001u); }
STD(wgl_makecurrent, 2) { (void)gl_context_up(); ret_stdcall(c, 2, 1u); }
STD(wgl_deletecontext, 1) { ret_stdcall(c, 1, 1u); }
STD(wgl_getprocaddress, 1) {
    char nm[128];
    read_cstr(c, arg_u32(c, 0), nm, sizeof(nm));
    ret_stdcall(c, 1, ww_register_thunk(p, "opengl32.dll", nm));
}
STD(wgl_swapbuffers, 1) { present(p); ret_stdcall(c, 1, 1u); }
STD(swapbuffers, 1) { present(p); ret_stdcall(c, 1, 1u); }
STD(wgl_setpixelformat, 3) { ret_stdcall(c, 3, 1u); }
STD(wgl_describepixelformat, 3) { ret_stdcall(c, 3, 1u); }
STD(wgl_choosepixelformat, 2) { ret_stdcall(c, 2, 1u); }
STD(wgl_sharelists, 2) { ret_stdcall(c, 2, 1u); }
STD(wgl_usefontbitmaps, 4) { ret_stdcall(c, 4, 1u); }
STD(wgl_usefontoutlines, 6) { ret_stdcall(c, 6, 1u); }
STD(wgl_getcurrentdc, 0) { ret_stdcall(c, 0, 0x00020001u); }
STD(wgl_getcurrentcontext, 0) { ret_stdcall(c, 0, g_ctx != EGL_NO_CONTEXT ? 0x00030001u : 0u); }

/* ---- resolution ---------------------------------------------------- */

typedef void (*GlWrap)(CpuContext*, WWProcess*);

static const struct { const char* name; GlWrap fn; } k_gl_wraps[] = {
    { "glLoadIdentity", gl_loadidentity }, { "glPushMatrix", gl_pushmatrix },
    { "glPopMatrix", gl_popmatrix }, { "glBegin", gl_begin }, { "glEnd", gl_end },
    { "glEnable", gl_enable }, { "glDisable", gl_disable }, { "glClear", gl_clear },
    { "glMatrixMode", gl_matrixmode }, { "glShadeModel", gl_shademodel },
    { "glDepthFunc", gl_depthfunc }, { "glDepthMask", gl_depthmask },
    { "glCullFace", gl_cullface }, { "glFrontFace", gl_frontface },
    { "glClearStencil", gl_clearscc }, { "glStencilMask", gl_stencilmask },
    { "glStencilFunc", gl_stencilfunc }, { "glStencilOp", gl_stencilop },
    { "glPushAttrib", gl_pushattrib }, { "glPopAttrib", gl_popattrib },
    { "glPushClientAttrib", gl_pushclientattrib }, { "glPopClientAttrib", gl_popclientattrib },
    { "glBlendFunc", gl_blendfunc }, { "glHint", gl_hint },
    { "glPixelStorei", gl_pixelstorei }, { "glPolygonMode", gl_polygonmode },
    { "glBindTexture", gl_bindtexture }, { "glGenLists", gl_genlists },
    { "glNewList", gl_newlist }, { "glEndList", gl_endlist },
    { "glCallList", gl_calllist }, { "glDeleteLists", gl_deletelists },
    { "glRasterPos2i", gl_rasterpos2i }, { "glRecti", gl_recti }, { "glRectf", gl_rectf },
    { "glTexParameteri", gl_texparameteri }, { "glTexEnvi", gl_texenvi },
    { "glViewport", gl_viewport }, { "glScissor", gl_scissor },
    { "glColorMask", gl_colormask }, { "glDepthRange", gl_depthrange },
    { "glEnableClientState", gl_enableclientstate },
    { "glDisableClientState", gl_disableclientstate },
    { "glArrayElement", gl_arrayelement }, { "glFlush", gl_flush },
    { "glFinish", gl_finish }, { "glActiveTextureARB", gl_activeTextureARB },
    { "glClientActiveTextureARB", gl_clientActiveTextureARB },
    { "glBlendEquationEXT", gl_blendEquationEXT }, { "glBlendColorEXT", gl_blendcolorEXT },
    { "glMultiTexCoord2fARB", gl_multitexcoord2fARB },
    { "glPolygonStipple", gl_polygonstipple }, { "glCopyTexImage2D", gl_copytteximage2d },
    { "glCopyTexSubImage2D", gl_copytexsubimage2d },
    { "glVertex2f", gl_vertex2f }, { "glVertex3f", gl_vertex3f },
    { "glVertex3fv", gl_vertex3fv }, { "glColor3f", gl_color3f },
    { "glColor4f", gl_color4f }, { "glColor3fv", gl_color3fv },
    { "glColor4fv", gl_color4fv }, { "glColor4ub", gl_color4ub },
    { "glNormal3f", gl_normal3f }, { "glTexCoord2f", gl_texcoord2f },
    { "glTranslatef", gl_translatef }, { "glRotatef", gl_rotatef },
    { "glScalef", gl_scalef }, { "glOrtho", gl_ortho }, { "glFrustum", gl_frustum },
    { "glClearColor", gl_clearcolor }, { "glClearDepth", gl_cleardepth },
    { "glAlphaFunc", gl_alphafunc }, { "glLineWidth", gl_linewidth },
    { "glPointSize", gl_pointsize }, { "glPolygonOffset", gl_polygonoffset },
    { "glTexEnvf", gl_texenvf }, { "glTexParameterf", gl_texparameterf },
    { "glFogf", gl_fogf }, { "glFogfv", gl_fogfv }, { "glLightf", gl_lightf },
    { "glLightfv", gl_lightfv }, { "glLightModelfv", gl_lightmodelfv },
    { "glMaterialf", gl_materialf }, { "glMaterialfv", gl_materialfv },
    { "glLoadMatrixf", gl_loadmatrixf }, { "glMultMatrixf", gl_multmatrixf },
    { "glTexImage2D", gl_teximage2d }, { "glTexSubImage2D", gl_texsubimage2d },
    { "glGenTextures", gl_gentextures }, { "glDeleteTextures", gl_deletetextures },
    { "glGetIntegerv", gl_getintegerv }, { "glGetFloatv", gl_getfloatv },
    { "glGetBooleanv", gl_getbooleanv }, { "glGetString", gl_getstring },
    { "glReadPixels", gl_readpixels }, { "glVertexPointer", gl_vertexpointer },
    { "glColorPointer", gl_colorpointer }, { "glTexCoordPointer", gl_texcoordpointer },
    { "glNormalPointer", gl_normalpointer }, { "glDrawArrays", gl_drawarrays },
    { "glDrawElements", gl_drawelements }, { "glInterleavedArrays", gl_interleavedarrays },
    { "glCallLists", gl_calllists }, { "glSelectBuffer", gl_selectbuffer },
    { "glFeedbackBuffer", gl_feedbackbuffer }, { "glGetTexImage", gl_getteximage },
    { "glGetTexLevelParameteriv", gl_gettexlevelparameteriv }, { "glBitmap", gl_bitmap },
    { "wglCreateContext", wgl_createcontext }, { "wglMakeCurrent", wgl_makecurrent },
    { "wglDeleteContext", wgl_deletecontext }, { "wglGetProcAddress", wgl_getprocaddress },
    { "wglSwapBuffers", wgl_swapbuffers }, { "SwapBuffers", swapbuffers },
    { "wglSetPixelFormat", wgl_setpixelformat },
    { "wglDescribePixelFormat", wgl_describepixelformat },
    { "wglChoosePixelFormat", wgl_choosepixelformat },
    { "wglShareLists", wgl_sharelists }, { "wglUseFontBitmapsA", wgl_usefontbitmaps },
    { "wglUseFontOutlinesA", wgl_usefontoutlines },
    { "wglGetCurrentDC", wgl_getcurrentdc }, { "wglGetCurrentContext", wgl_getcurrentcontext },
};

static void log_missing_gl(const char* sym, unsigned arity) {
    if (!g_logged_once_missing) {
        fprintf(stderr, "[GL] first unresolved entry point: %s (args=%u)\n", sym, arity);
        g_logged_once_missing = true;
    } else {
        fprintf(stderr, "[GL] unresolved entry point: %s (args=%u)\n", sym, arity);
    }
}

bool ww2_gl_dynamic_call(WWProcess* p, const char* dll, const char* sym) {
    (void)dll;
    CpuContext* c = &p->cpu;
    for (unsigned i = 0; i < sizeof(k_gl_wraps) / sizeof(k_gl_wraps[0]); i++) {
        if (!strcmp(sym, k_gl_wraps[i].name)) {
            k_gl_wraps[i].fn(c, p);
            return true;
        }
    }

    /* No wrapper: pop the documented argument count and continue, so the run
     * reports the whole gap instead of stopping at the first call. */
    unsigned arity = gl_arity(sym);
    if (arity == 0xFFFFu) return false;
    log_missing_gl(sym, arity);
    ret_stdcall(c, arity, 0u);
    return true;
}

#endif /* !WW_ANDROID_APP */
