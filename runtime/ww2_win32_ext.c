/* Win32 and Winsock entry points Westward II imports that the ported Westward 1
 * core never needed.
 *
 * Grouped by what the game uses them for:
 *   - filesystem/time: paths and timestamps for savegame and log handling
 *   - window/system:   the window plumbing Torque's platform layer calls
 *   - clipboard/IME:   text input; the IME stubs are the Android hook points
 *   - audio mixing:    winmm mixer, unused because playback is OpenAL
 *   - Winsock:         multiplayer and server browser; offline stubs so the
 *                      single-player path fails cleanly instead of trapping
 *
 * Anything that cannot be honoured returns the documented "unavailable" value
 * rather than a success the game would misread.
 */
#define _GNU_SOURCE
#include "ww2_host.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* Copy a path into the guest, honouring the Windows contract that an
 * undersized buffer still receives the required length. */
static uint32_t copy_path(CpuContext* c, uint32_t va, uint32_t cap, const char* s) {
    const size_t len = strlen(s) + 1;
    if (!va || cap < len) return (uint32_t)len;
    memcpy(c->mem + va, s, len);
    return (uint32_t)(len - 1);
}

/* UTF-16LE guest string -> ASCII. Torque probes the filesystem with the W
 * variants; the VFS is ASCII, so narrow on the way in. */
static void read_wstr(CpuContext* c, uint32_t va, char* out, size_t cap) {
    size_t i = 0;
    if (!va) { out[0] = 0; return; }
    while (i + 1 < cap) {
        const uint16_t ch = mem_rd16(c->mem, va + (uint32_t)i * 2u);
        if (!ch) break;
        out[i++] = (ch < 0x80) ? (char)ch : '?';
    }
    out[i] = 0;
}

static uint32_t bswap32(uint32_t v) {
    return (v >> 24) | ((v >> 8) & 0x0000FF00u) | ((v << 8) & 0x00FF0000u) | (v << 24);
}

/* SYSTEMTIME -> FILETIME (100 ns units since 1601-01-01). */
static uint64_t sys_time_to_ft(CpuContext* c, uint32_t va) {
    uint16_t y = mem_rd16(c->mem, va + 0);
    uint16_t mo = mem_rd16(c->mem, va + 2);
    uint16_t d = mem_rd16(c->mem, va + 6);
    uint16_t h = mem_rd16(c->mem, va + 8);
    uint16_t mi = mem_rd16(c->mem, va + 10);
    uint16_t s = mem_rd16(c->mem, va + 12);
    uint16_t ms = mem_rd16(c->mem, va + 14);
    struct tm tmv;
    memset(&tmv, 0, sizeof(tmv));
    tmv.tm_year = (int)y - 1900;
    tmv.tm_mon = (int)mo - 1;
    tmv.tm_mday = (int)d;
    tmv.tm_hour = (int)h;
    tmv.tm_min = (int)mi;
    tmv.tm_sec = (int)s;
    time_t t = timegm(&tmv);
    uint64_t secs = (uint64_t)(t + 11644473600LL);
    return secs * 10000000ull + (uint64_t)ms * 10000ull;
}

bool ww2_win32_ext_call(WWProcess* p, const char* sym) {
    CpuContext* c = &p->cpu;

    /* ---- paths, drives, locale ------------------------------------- */
    if (!strcmp(sym, "GetSystemDirectoryA")) {
        ret_stdcall(c, 2, copy_path(c, arg_u32(c, 0), arg_u32(c, 1), "C:\\WINDOWS\\SYSTEM32"));
        return true;
    }
    if (!strcmp(sym, "GetWindowsDirectoryA")) {
        ret_stdcall(c, 2, copy_path(c, arg_u32(c, 0), arg_u32(c, 1), "C:\\WINDOWS"));
        return true;
    }
    if (!strcmp(sym, "GetDriveTypeA")) { ret_stdcall(c, 1, 3u); return true; } /* DRIVE_FIXED */
    if (!strcmp(sym, "GetLogicalDriveStringsA")) {
        /* Windows allows a size query with a null buffer, then a second call.
         * The buffer is a double-null-terminated list, not a single string:
         * the engine walks it with strlen-and-step, so the second NUL matters. */
        const char k_drive[] = "C:\\";
        const uint32_t need = (uint32_t)sizeof(k_drive); /* "C:\" + NUL */
        const uint32_t cap = arg_u32(c, 0), buf = arg_u32(c, 1);
        if (!buf || cap < need) { ret_stdcall(c, 2, need); return true; }
        const uint32_t n = write_cstr(c, buf, cap, k_drive);
        if (n && buf + n < 0x04000000u) mem_wr8(c->mem, buf + n, 0);
        ret_stdcall(c, 2, need);
        return true;
    }
    if (!strcmp(sym, "PathIsDirectoryW")) { ret_stdcall(c, 1, 0u); return true; }
    if (!strcmp(sym, "EnumSystemLocalesA")) { ret_stdcall(c, 2, 1u); return true; }
    if (!strcmp(sym, "IsValidLocale")) { ret_stdcall(c, 2, 1u); return true; }
    if (!strcmp(sym, "GetUserDefaultLCID")) { ret_stdcall(c, 0, 0x0409u); return true; }
    if (!strcmp(sym, "ToAscii")) {
        mem_wr16(c->mem, arg_u32(c, 3), 0);
        ret_stdcall(c, 5, 0u);
        return true;
    }
    if (!strcmp(sym, "ToUnicode")) { ret_stdcall(c, 6, 0u); return true; }

    /* ---- files and timestamps -------------------------------------- */
    if (!strcmp(sym, "GetFileSize")) {
        uint32_t h = arg_u32(c, 0), high_va = arg_u32(c, 1);
        WWFileHandle* fh = get_file(p, h);
        uint32_t size = 0xFFFFFFFFu, high = 0;
        if (fh && fh->fp) {
            long cur = ftell(fh->fp);
            if (fseek(fh->fp, 0, SEEK_END) == 0) {
                long end = ftell(fh->fp);
                if (end >= 0) {
                    size = (uint32_t)end;
                    high = (uint32_t)((uint64_t)end >> 32);
                }
            }
            fseek(fh->fp, cur, SEEK_SET);
        }
        if (high_va) mem_wr32(c->mem, high_va, high);
        ret_stdcall(c, 2, size);
        return true;
    }
    if (!strcmp(sym, "SetFileTime")) { ret_stdcall(c, 4, 1u); return true; }
    if (!strcmp(sym, "SystemTimeToFileTime")) {
        uint64_t ft = sys_time_to_ft(c, arg_u32(c, 0));
        mem_wr64(c->mem, arg_u32(c, 1), ft);
        ret_stdcall(c, 2, 1u);
        return true;
    }
    if (!strcmp(sym, "LocalFileTimeToFileTime")) {
        /* The port runs on UTC-equivalent time, so local == file time. */
        mem_wr64(c->mem, arg_u32(c, 1), mem_rd64(c->mem, arg_u32(c, 0)));
        ret_stdcall(c, 2, 1u);
        return true;
    }

    /* ---- wide-character filesystem probes --------------------------- */
    if (!strcmp(sym, "GetFileAttributesW")) {
        char path[512];
        read_wstr(c, arg_u32(c, 0), path, sizeof(path));
        bool is_dir = false;
        const bool exists = path[0] && ww_vfs_exists(p, path, &is_dir);
        ret_stdcall(c, 1, exists ? (is_dir ? 0x10u : 0x80u) : 0xFFFFFFFFu);
        return true;
    }
    if (!strcmp(sym, "GetFileAttributesExW")) {
        char path[512];
        read_wstr(c, arg_u32(c, 0), path, sizeof(path));
        bool is_dir = false;
        const bool exists = path[0] && ww_vfs_exists(p, path, &is_dir);
        const uint32_t info = arg_u32(c, 2);
        if (exists && info) {
            mem_wr32(c->mem, info + 0x00, is_dir ? 0x10u : 0x80u);
            mem_wr64(c->mem, info + 0x04, 0);
            mem_wr64(c->mem, info + 0x0C, 0);
            mem_wr64(c->mem, info + 0x14, 0);
            mem_wr32(c->mem, info + 0x1C, 0);
        }
        ret_stdcall(c, 3, exists ? 1u : 0u);
        return true;
    }

    /* ---- window plumbing ------------------------------------------- */
    if (!strcmp(sym, "AdjustWindowRect")) { ret_stdcall(c, 3, 1u); return true; }
    if (!strcmp(sym, "ClientToScreen")) { ret_stdcall(c, 2, 1u); return true; }
    if (!strcmp(sym, "MapWindowPoints")) { ret_stdcall(c, 4, 1u); return true; }
    if (!strcmp(sym, "ClipCursor")) { ret_stdcall(c, 1, 1u); return true; }
    if (!strcmp(sym, "SetCursorPos")) { ret_stdcall(c, 2, 1u); return true; }
    if (!strcmp(sym, "GetCapture")) { ret_stdcall(c, 0, 0u); return true; }
    if (!strcmp(sym, "GetDesktopWindow")) { ret_stdcall(c, 0, 0x00010001u); return true; }
    if (!strcmp(sym, "GetForegroundWindow")) { ret_stdcall(c, 0, p->main_hwnd); return true; }
    if (!strcmp(sym, "GetKeyState")) { ret_stdcall(c, 1, 0u); return true; }
    if (!strcmp(sym, "GetWindowThreadProcessId")) {
        uint32_t out = arg_u32(c, 1);
        if (out) mem_wr32(c->mem, out, 1u);
        ret_stdcall(c, 2, 1u);
        return true;
    }
    if (!strcmp(sym, "SetTimer")) {
        uint32_t id = arg_u32(c, 1);
        ret_stdcall(c, 4, id ? id : 0x1001u);
        return true;
    }
    if (!strcmp(sym, "KillTimer")) { ret_stdcall(c, 2, 1u); return true; }

    /* ---- GDI objects the GL device asks for ------------------------ */
    if (!strcmp(sym, "CreateCompatibleDC")) { ret_stdcall(c, 1, 0x00020001u); return true; }
    if (!strcmp(sym, "CreateCompatibleBitmap")) { ret_stdcall(c, 3, 0x00020002u); return true; }
    if (!strcmp(sym, "GetStockObject")) { ret_stdcall(c, 1, 0x00020010u + arg_u32(c, 0)); return true; }
    if (!strcmp(sym, "SetPixelFormat")) { ret_stdcall(c, 3, 1u); return true; }
    if (!strcmp(sym, "GetDeviceGammaRamp")) { ret_stdcall(c, 2, 0u); return true; }
    if (!strcmp(sym, "SetDeviceGammaRamp")) { ret_stdcall(c, 2, 1u); return true; }

    /* ---- clipboard -------------------------------------------------- */
    if (!strcmp(sym, "OpenClipboard")) { ret_stdcall(c, 1, 1u); return true; }
    if (!strcmp(sym, "CloseClipboard")) { ret_stdcall(c, 0, 1u); return true; }
    if (!strcmp(sym, "EmptyClipboard")) { ret_stdcall(c, 0, 1u); return true; }
    if (!strcmp(sym, "SetClipboardData")) { ret_stdcall(c, 2, arg_u32(c, 1)); return true; }
    if (!strcmp(sym, "GlobalAlloc")) { ret_stdcall(c, 2, ww_heap_alloc(p, arg_u32(c, 1), true)); return true; }
    if (!strcmp(sym, "GlobalLock")) { ret_stdcall(c, 1, arg_u32(c, 0)); return true; }
    if (!strcmp(sym, "GlobalUnlock")) { ret_stdcall(c, 1, 0u); return true; }

    /* ---- input method; Android hooks these later -------------------- */
    if (!strcmp(sym, "ImmGetContext")) { ret_stdcall(c, 1, 0u); return true; }
    if (!strcmp(sym, "ImmReleaseContext")) { ret_stdcall(c, 2, 1u); return true; }
    if (!strcmp(sym, "ImmAssociateContext")) { ret_stdcall(c, 2, 0u); return true; }

    /* ---- console, debug, kernel misc -------------------------------- */
    if (!strcmp(sym, "AllocConsole")) { ret_stdcall(c, 0, 1u); return true; }
    if (!strcmp(sym, "DebugBreak")) { ret_stdcall(c, 0, 0u); return true; }
    if (!strcmp(sym, "GetNumberOfConsoleInputEvents")) {
        uint32_t out = arg_u32(c, 1);
        if (out) mem_wr32(c->mem, out, 0u);
        ret_stdcall(c, 2, 1u);
        return true;
    }
    if (!strcmp(sym, "FreeLibrary")) { ret_stdcall(c, 1, 1u); return true; }
    if (!strcmp(sym, "ReleaseSemaphore")) {
        uint32_t out = arg_u32(c, 2);
        if (out) mem_wr32(c->mem, out, arg_u32(c, 1));
        ret_stdcall(c, 3, 1u);
        return true;
    }
    if (!strcmp(sym, "TryEnterCriticalSection")) { ret_stdcall(c, 1, 1u); return true; }
    if (!strcmp(sym, "SetProcessAffinityMask")) { ret_stdcall(c, 2, 1u); return true; }
    if (!strcmp(sym, "RegCloseKey")) { ret_stdcall(c, 1, 0u); return true; }

    /* ---- winmm mixing; playback is OpenAL, so report no driver ------ */
    if (!strcmp(sym, "auxGetNumDevs")) { ret_stdcall(c, 0, 0u); return true; }
    if (!strcmp(sym, "auxGetVolume")) {
        uint32_t out = arg_u32(c, 1);
        if (out) mem_wr32(c->mem, out, 0u);
        ret_stdcall(c, 2, 0u);
        return true;
    }
    if (!strcmp(sym, "auxSetVolume")) { ret_stdcall(c, 2, 0u); return true; }
    if (!strcmp(sym, "mixerGetNumDevs")) { ret_stdcall(c, 0, 0u); return true; }
    if (!strcmp(sym, "mixerOpen")) {
        uint32_t out = arg_u32(c, 0);
        if (out) mem_wr32(c->mem, out, 0u);
        ret_stdcall(c, 5, 2u); /* MMSYSERR_NODRIVER */
        return true;
    }
    if (!strcmp(sym, "mixerClose")) { ret_stdcall(c, 1, 0u); return true; }
    if (!strcmp(sym, "mixerSetControlDetails")) { ret_stdcall(c, 3, 2u); return true; }
    if (!strcmp(sym, "mciGetErrorStringA")) {
        write_cstr(c, arg_u32(c, 1), arg_u32(c, 2), "unsupported");
        ret_stdcall(c, 3, 1u);
        return true;
    }

    /* ---- Redbook CD audio and other runtime-probed APIs --------------
     * Torque installs its own ERROR_CALL_NOT_IMPLEMENTED stub for names it
     * cannot resolve, and that stub returns 0, which the caller reads as
     * success. MCI must report a real error so CD audio is disabled instead
     * of being treated as an opened device with a null name. */
    if (!strcmp(sym, "mciSendStringA")) {
        const uint32_t ret_va = arg_u32(c, 1), cap = arg_u32(c, 2);
        if (ret_va && cap) write_cstr(c, ret_va, cap, "");
        ret_stdcall(c, 4, 288u); /* MCIERR_DEVICE_NOT_INSTALLED */
        return true;
    }
    if (!strcmp(sym, "mciSendCommandA")) { ret_stdcall(c, 4, 288u); return true; }
    if (!strcmp(sym, "GetVolumeInformationA")) { ret_stdcall(c, 8, 0u); return true; }
    if (!strcmp(sym, "SetVolumeLabelA")) { ret_stdcall(c, 2, 0u); return true; }
    if (!strcmp(sym, "GetLogicalDrives")) { ret_stdcall(c, 0, 0x4u); return true; } /* C: */
    if (!strcmp(sym, "GetVersion")) { ret_stdcall(c, 0, 0x0A280105u); return true; }
    if (!strcmp(sym, "GlobalMemoryStatus")) {
        uint32_t st = arg_u32(c, 0);
        if (st) {
            mem_wr32(c->mem, st + 0x00, 32u);           /* dwLength */
            mem_wr32(c->mem, st + 0x04, 30u);           /* dwMemoryLoad % */
            mem_wr32(c->mem, st + 0x08, 512u << 20);    /* dwTotalPhys */
            mem_wr32(c->mem, st + 0x0C, 256u << 20);    /* dwAvailPhys */
            mem_wr32(c->mem, st + 0x10, 1024u << 20);   /* dwTotalPageFile */
            mem_wr32(c->mem, st + 0x14, 512u << 20);
            mem_wr32(c->mem, st + 0x18, 0x7FFFFFFFu);   /* dwTotalVirtual */
            mem_wr32(c->mem, st + 0x1C, 0x7FFFFFFFu);
        }
        ret_stdcall(c, 1, 0u);
        return true;
    }
    if (!strcmp(sym, "GetDiskFreeSpaceA")) {
        const uint32_t spc = arg_u32(c, 1), bps = arg_u32(c, 2);
        const uint32_t freec = arg_u32(c, 3), totalc = arg_u32(c, 4);
        if (spc) mem_wr32(c->mem, spc, 64u);
        if (bps) mem_wr32(c->mem, bps, 512u);
        if (freec) mem_wr32(c->mem, freec, 2000000u);
        if (totalc) mem_wr32(c->mem, totalc, 4000000u);
        ret_stdcall(c, 5, 1u);
        return true;
    }
    if (!strcmp(sym, "timeSetEvent")) { ret_stdcall(c, 5, 0u); return true; }
    if (!strcmp(sym, "timeKillEvent")) { ret_stdcall(c, 1, 0u); return true; }
    if (!strcmp(sym, "waveOutOpen")) { ret_stdcall(c, 6, 6u); return true; } /* MMSYSERR_NODRIVER */
    if (!strcmp(sym, "waveOutClose")) { ret_stdcall(c, 1, 0u); return true; }
    if (!strcmp(sym, "CoCreateInstance")) { ret_stdcall(c, 5, 0x80040154u); return true; } /* CLASSNOTREG */
    if (!strcmp(sym, "DirectInput8Create")) { ret_stdcall(c, 5, 0x80040154u); return true; }

    /* ---- Winsock: single-player, so advertise no network ------------ */
    if (!strcmp(sym, "WSAStartup")) {
        uint32_t data = arg_u32(c, 1);
        if (data) mem_wr16(c->mem, data + 0, 0x0202u); /* wVersion */
        ret_stdcall(c, 2, 0u);
        return true;
    }
    if (!strcmp(sym, "WSACleanup")) { ret_stdcall(c, 0, 0u); return true; }
    if (!strcmp(sym, "WSAGetLastError")) { ret_stdcall(c, 0, 10093u); return true; } /* WSANOTINITIALISED */
    if (!strcmp(sym, "socket")) { ret_stdcall(c, 3, 0xFFFFFFFFu); return true; }     /* INVALID_SOCKET */
    if (!strcmp(sym, "bind") || !strcmp(sym, "connect") || !strcmp(sym, "listen") ||
        !strcmp(sym, "setsockopt") || !strcmp(sym, "ioctlsocket") ||
        !strcmp(sym, "WSAAsyncSelect") || !strcmp(sym, "send") || !strcmp(sym, "recv") ||
        !strcmp(sym, "sendto") || !strcmp(sym, "recvfrom")) {
        static const struct { const char* n; uint32_t a; } k[] = {
            { "bind", 3 }, { "connect", 3 }, { "listen", 2 }, { "setsockopt", 5 },
            { "ioctlsocket", 3 }, { "WSAAsyncSelect", 4 }, { "send", 4 }, { "recv", 4 },
            { "sendto", 6 }, { "recvfrom", 6 },
        };
        for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
            if (!strcmp(sym, k[i].n)) {
                ret_stdcall(c, k[i].a, 0xFFFFFFFFu); /* SOCKET_ERROR */
                return true;
            }
        }
        return false;
    }
    if (!strcmp(sym, "accept")) { ret_stdcall(c, 3, 0xFFFFFFFFu); return true; }
    if (!strcmp(sym, "closesocket")) { ret_stdcall(c, 1, 0u); return true; }
    if (!strcmp(sym, "htonl")) { ret_stdcall(c, 1, bswap32(arg_u32(c, 0))); return true; }
    if (!strcmp(sym, "ntohl")) { ret_stdcall(c, 1, bswap32(arg_u32(c, 0))); return true; }
    if (!strcmp(sym, "htons")) { ret_stdcall(c, 1, (uint32_t)(((arg_u32(c, 0) & 0xFFu) << 8) | ((arg_u32(c, 0) >> 8) & 0xFFu))); return true; }
    if (!strcmp(sym, "ntohs")) { ret_stdcall(c, 1, (uint32_t)(((arg_u32(c, 0) & 0xFFu) << 8) | ((arg_u32(c, 0) >> 8) & 0xFFu))); return true; }
    if (!strcmp(sym, "inet_addr")) { ret_stdcall(c, 1, 0xFFFFFFFFu); return true; } /* INADDR_NONE */
    if (!strcmp(sym, "gethostbyname")) { ret_stdcall(c, 1, 0u); return true; }
    if (!strcmp(sym, "WSAAsyncGetHostByName")) { ret_stdcall(c, 5, 0u); return true; }
    if (!strcmp(sym, "WSACancelAsyncRequest")) { ret_stdcall(c, 1, 0u); return true; }

    return false;
}
