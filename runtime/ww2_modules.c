/* Synthetic PE32 module images.
 *
 * Torque does not only call GetProcAddress. It treats the handle returned by
 * LoadLibraryA / GetModuleHandleA as a mapped image: it reads e_lfanew at
 * [handle+0x3C], walks to the optional header, follows DataDirectory[0] to the
 * export directory and then resolves by name itself. A bare integer handle
 * (what the Westward 1 runtime returned) faults the moment it is touched.
 *
 * So each loaded module gets a real, page-aligned PE32 image at a fixed guest
 * base, with a real export directory. Every exported name maps through an
 * import thunk, so both resolution paths — the engine's own walk and our
 * GetProcAddress — end at the same dispatch.
 *
 * Stored function addresses are RVAs: (thunk_va - base), because the engine
 * adds the image base back before calling. The wrap-around is intentional.
 */
#include "ww2_host.h"
#include "ww2_export_names.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#define WW2_MOD_BASE0    0x70000000u
#define WW2_MOD_STRIDE   0x01000000u
#define WW2_MOD_CODE_RVA 0x1000u
#define WW2_MOD_SEC_OFF  0x138u   /* 0x58 optional header + 0xE0 */

static void put16(uint8_t* b, uint32_t o, uint16_t v) {
    b[o] = (uint8_t)v;
    b[o + 1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t* b, uint32_t o, uint32_t v) {
    b[o] = (uint8_t)v;
    b[o + 1] = (uint8_t)(v >> 8);
    b[o + 2] = (uint8_t)(v >> 16);
    b[o + 3] = (uint8_t)(v >> 24);
}

static bool is_gl_dll(const char* d) {
    return !strcasecmp(d, "opengl32") || !strcasecmp(d, "opengl32.dll") ||
           !strcasecmp(d, "glu32") || !strcasecmp(d, "glu32.dll") ||
           !strcasecmp(d, "opengl2d3d") || !strcasecmp(d, "opengl2d3d.dll") ||
           !strcasecmp(d, "glu2d3d") || !strcasecmp(d, "glu2d3d.dll");
}

/* Which layer should receive a call to this name. Keeps a GL name looked up
 * through the kernel32 image from being dispatched as a kernel32 function. */
static const char* implementing_dll(const char* module, const char* name) {
    /* StdCall decorations (_glAccum@8) must still route to the GL layer,
     * otherwise every decorated alias becomes a thunk of its own. */
    const char* n = (name[0] == '_') ? name + 1 : name;
    if (!strncmp(n, "gl", 2) || !strncmp(n, "wgl", 3))
        return is_gl_dll(module) ? module : "opengl32.dll";
    if (!strncmp(n, "al", 2) || !strncmp(n, "alc", 3))
        return "OpenAL32.dll";
    return module;
}

static bool build_image(WWProcess* p, uint32_t base, const char* dll) {
    const unsigned n = k_ww2_export_name_count;
    const uint32_t dir_rva = WW2_MOD_CODE_RVA;
    const uint32_t funcs_rva = dir_rva + 40u;
    const uint32_t names_rva = funcs_rva + 4u * n;
    const uint32_t ords_rva = names_rva + 4u * n;
    const uint32_t strs_rva = ords_rva + 2u * n;

    size_t strs_len = 0;
    for (unsigned i = 0; i < n; i++) strs_len += strlen(k_ww2_export_names[i]) + 1;
    const size_t dll_len = strlen(dll) + 1;
    const uint32_t dll_rva = strs_rva + (uint32_t)strs_len;
    const uint32_t total = dll_rva + (uint32_t)dll_len;
    const uint32_t span = (total + 0xFFFu) & ~0xFFFu;

    if (!ww_guest_protect_rw(p, base, span)) return false;
    uint8_t* img = p->cpu.mem + base;
    memset(img, 0, span);

    /* DOS header */
    img[0] = 'M';
    img[1] = 'Z';
    put32(img, 0x3C, 0x40u); /* e_lfanew */

    /* PE signature + file header */
    img[0x40] = 'P';
    img[0x41] = 'E';
    put16(img, 0x44, 0x014Cu);  /* Machine: i386 */
    put16(img, 0x46, 1u);       /* NumberOfSections */
    put16(img, 0x54, 0x00E0u);  /* SizeOfOptionalHeader */
    put16(img, 0x56, 0x2102u);  /* EXECUTABLE_IMAGE | 32BIT_MACHINE | DLL */

    /* Optional header at 0x58 */
    put16(img, 0x58, 0x010Bu);  /* Magic: PE32 */
    put32(img, 0x5C, span);     /* SizeOfCode */
    put32(img, 0x6C, dir_rva);  /* BaseOfCode */
    put32(img, 0x74, base);     /* ImageBase */
    put32(img, 0x78, 0x1000u);  /* SectionAlignment */
    put32(img, 0x7C, 0x1000u);  /* FileAlignment */
    put16(img, 0x80, 4u);       /* MajorOperatingSystemVersion */
    put16(img, 0x88, 4u);       /* MajorSubsystemVersion */
    put32(img, 0x90, span);     /* SizeOfImage */
    put32(img, 0x94, WW2_MOD_CODE_RVA); /* SizeOfHeaders */
    put16(img, 0x9C, 2u);       /* Subsystem: GUI */
    put32(img, 0xB4, 16u);      /* NumberOfRvaAndSizes */
    put32(img, 0xB8, dir_rva);  /* DataDirectory[0].VirtualAddress */
    put32(img, 0xBC, 40u);      /* DataDirectory[0].Size */

    /* One section covering everything after the headers */
    memcpy(img + WW2_MOD_SEC_OFF, ".rdata", 6);
    put32(img, WW2_MOD_SEC_OFF + 0x08, total - dir_rva); /* VirtualSize */
    put32(img, WW2_MOD_SEC_OFF + 0x0C, dir_rva);         /* VirtualAddress */
    put32(img, WW2_MOD_SEC_OFF + 0x10, total - dir_rva); /* SizeOfRawData */
    put32(img, WW2_MOD_SEC_OFF + 0x14, dir_rva);         /* PointerToRawData */
    put32(img, WW2_MOD_SEC_OFF + 0x24, 0x40000040u);     /* INITIALIZED_DATA|READ */

    /* Export directory */
    put32(img, dir_rva + 0x0C, dll_rva);  /* Name */
    put32(img, dir_rva + 0x10, 1u);       /* OrdinalBase */
    put32(img, dir_rva + 0x14, n);        /* NumberOfFunctions */
    put32(img, dir_rva + 0x18, n);        /* NumberOfNames */
    put32(img, dir_rva + 0x1C, funcs_rva);/* AddressOfFunctions */
    put32(img, dir_rva + 0x20, names_rva);/* AddressOfNames */
    put32(img, dir_rva + 0x24, ords_rva); /* AddressOfNameOrdinals */

    uint32_t off = strs_rva;
    for (unsigned i = 0; i < n; i++) {
        const char* nm = k_ww2_export_names[i];
        const size_t len = strlen(nm) + 1;
        const uint32_t thunk = ww_register_thunk(p, implementing_dll(dll, nm), nm);
        put32(img, funcs_rva + 4u * i, thunk - base);
        put32(img, names_rva + 4u * i, off);
        memcpy(img + off, nm, len);
        off += (uint32_t)len;
        put16(img, ords_rva + 2u * i, (uint16_t)i);
    }
    memcpy(img + dll_rva, dll, dll_len);
    return true;
}

uint32_t ww_module_load(WWProcess* p, const char* dll) {
    char name[64];
    snprintf(name, sizeof(name), "%s", (dll && dll[0]) ? dll : "KERNEL32.DLL");
    for (uint32_t i = 0; i < p->module_count; i++)
        if (!strcasecmp(p->modules[i].name, name)) return p->modules[i].base;
    if (p->module_count >= WW2_MOD_MAX) {
        fprintf(stderr, "[WW2] module table full, cannot load %s\n", name);
        return 0;
    }
    const uint32_t idx = p->module_count;
    const uint32_t base = WW2_MOD_BASE0 + idx * WW2_MOD_STRIDE;
    snprintf(p->modules[idx].name, sizeof(p->modules[idx].name), "%s", name);
    p->modules[idx].base = base;
    if (!build_image(p, base, p->modules[idx].name)) return 0;
    p->module_count++;
    return base;
}

const char* ww_module_name(WWProcess* p, uint32_t base) {
    for (uint32_t i = 0; i < p->module_count; i++)
        if (p->modules[i].base == base) return p->modules[i].name;
    return "KERNEL32.DLL";
}
