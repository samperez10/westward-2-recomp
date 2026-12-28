/* Packed integer / single-precision helpers. See ww2_simd.h for the contract. */
#include "ww2_simd.h"

#include <string.h>

#define TAIL(d, n, w) memset((uint8_t*)(d) + (n), 0, (size_t)((w) - (n)))

#define BIN_BYTES(name, op)                                        \
    void name(void* d, const void* s, int w) {                      \
        uint8_t* a = (uint8_t*)d;                                   \
        const uint8_t* b = (const uint8_t*)s;                       \
        for (int i = 0; i < w; i++) a[i] = (uint8_t)(a[i] op b[i]); \
    }

#define BIN_LANES(name, type, op)                                  \
    void name(void* d, const void* s, int w) {                      \
        type* a = (type*)d;                                         \
        const type* b = (const type*)s;                             \
        int n = w / (int)sizeof(type);                              \
        for (int i = 0; i < n; i++) a[i] = (type)(a[i] op b[i]);    \
    }

BIN_BYTES(simd_pand, &)
BIN_BYTES(simd_por, |)
BIN_BYTES(simd_pxor, ^)

void simd_pandn(void* d, const void* s, int w) {
    uint8_t* a = (uint8_t*)d;
    const uint8_t* b = (const uint8_t*)s;
    for (int i = 0; i < w; i++) a[i] = (uint8_t)(~a[i] & b[i]);
}

BIN_LANES(simd_paddb, uint8_t, +)
BIN_LANES(simd_paddw, uint16_t, +)
BIN_LANES(simd_paddd, uint32_t, +)
BIN_LANES(simd_paddq, uint64_t, +)
BIN_LANES(simd_psubb, uint8_t, -)
BIN_LANES(simd_psubw, uint16_t, -)
BIN_LANES(simd_psubd, uint32_t, -)
BIN_LANES(simd_psubq, uint64_t, -)

void simd_pmullw(void* d, const void* s, int w) {
    uint16_t* a = (uint16_t*)d;
    const uint16_t* b = (const uint16_t*)s;
    int n = w / 2;
    for (int i = 0; i < n; i++) a[i] = (uint16_t)(a[i] * b[i]);
}

void simd_pmulhw(void* d, const void* s, int w) {
    int16_t* a = (int16_t*)d;
    const int16_t* b = (const int16_t*)s;
    int n = w / 2;
    for (int i = 0; i < n; i++) a[i] = (int16_t)(((int32_t)a[i] * b[i]) >> 16);
}

void simd_pmaddwd(void* d, const void* s, int w) {
    int16_t* a = (int16_t*)d;
    const int16_t* b = (const int16_t*)s;
    int n = w / 4;
    for (int i = 0; i < n; i++) {
        int32_t lo = (int32_t)a[i * 2] * b[i * 2];
        int32_t hi = (int32_t)a[i * 2 + 1] * b[i * 2 + 1];
        ((int32_t*)d)[i] = lo + hi;
    }
}

void simd_pcmpeqb(void* d, const void* s, int w) {
    uint8_t* a = (uint8_t*)d;
    const uint8_t* b = (const uint8_t*)s;
    for (int i = 0; i < w; i++) a[i] = (uint8_t)(a[i] == b[i] ? 0xFF : 0x00);
}

void simd_pcmpgtw(void* d, const void* s, int w) {
    int16_t* a = (int16_t*)d;
    const int16_t* b = (const int16_t*)s;
    int n = w / 2;
    for (int i = 0; i < n; i++) a[i] = (int16_t)(a[i] > b[i] ? 0xFFFF : 0x0000);
}

static int16_t sat_i32_to_i16(int32_t v) {
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

static uint8_t sat_i16_to_u8(int32_t v) {
    return (uint8_t)(v > 255 ? 255 : (v < 0 ? 0 : v));
}

void simd_packssdw(void* d, const void* s, int w) {
    int32_t src[4], dst[4];
    memcpy(dst, d, (size_t)w);
    memcpy(src, s, (size_t)w);
    int n = w / 4;
    int16_t out[8];
    for (int i = 0; i < n; i++) out[i] = sat_i32_to_i16(dst[i]);
    for (int i = 0; i < n; i++) out[n + i] = sat_i32_to_i16(src[i]);
    memcpy(d, out, (size_t)w);
}

void simd_packuswb(void* d, const void* s, int w) {
    int16_t src[8], dst[8];
    memcpy(dst, d, (size_t)w);
    memcpy(src, s, (size_t)w);
    int n = w / 2;
    uint8_t out[16];
    for (int i = 0; i < n; i++) out[i] = sat_i16_to_u8(dst[i]);
    for (int i = 0; i < n; i++) out[n + i] = sat_i16_to_u8(src[i]);
    memcpy(d, out, (size_t)w);
}

void simd_unpack(void* d, const void* s, int w, int lane, int high) {
    uint8_t tmp[16];
    uint8_t* a = (uint8_t*)d;
    const uint8_t* b = (const uint8_t*)s;
    int n = w / lane;
    int half = n / 2;
    int base = high ? half : 0;
    for (int i = 0; i < half; i++) {
        memcpy(tmp + (2 * i) * lane, a + (base + i) * lane, (size_t)lane);
        memcpy(tmp + (2 * i + 1) * lane, b + (base + i) * lane, (size_t)lane);
    }
    memcpy(d, tmp, (size_t)w);
}

#define SHIFT_UNSIGNED(name, type, bits)                             \
    void name(void* d, int imm, int w) {                             \
        type* a = (type*)d;                                          \
        int n = w / (int)sizeof(type);                               \
        if (imm >= bits) {                                           \
            memset(d, 0, (size_t)w);                                 \
            return;                                                  \
        }                                                            \
        for (int i = 0; i < n; i++) a[i] = (type)(a[i] << imm);      \
    }

#define SHIFT_RIGHT_UNSIGNED(name, type, bits)                       \
    void name(void* d, int imm, int w) {                             \
        type* a = (type*)d;                                          \
        int n = w / (int)sizeof(type);                               \
        if (imm >= bits) {                                           \
            memset(d, 0, (size_t)w);                                 \
            return;                                                  \
        }                                                            \
        for (int i = 0; i < n; i++) a[i] = (type)(a[i] >> imm);      \
    }

SHIFT_UNSIGNED(simd_psllw, uint16_t, 16)
SHIFT_UNSIGNED(simd_pslld, uint32_t, 32)
SHIFT_UNSIGNED(simd_psllq, uint64_t, 64)
SHIFT_RIGHT_UNSIGNED(simd_psrlw, uint16_t, 16)
SHIFT_RIGHT_UNSIGNED(simd_psrld, uint32_t, 32)
SHIFT_RIGHT_UNSIGNED(simd_psrlq, uint64_t, 64)

void simd_psraw(void* d, int imm, int w) {
    int16_t* a = (int16_t*)d;
    int n = w / 2;
    if (imm >= 16) {
        for (int i = 0; i < n; i++) a[i] = (int16_t)(a[i] < 0 ? -1 : 0);
        return;
    }
    for (int i = 0; i < n; i++) a[i] = (int16_t)(a[i] >> imm);
}

void simd_psrad(void* d, int imm, int w) {
    int32_t* a = (int32_t*)d;
    int n = w / 4;
    if (imm >= 32) {
        for (int i = 0; i < n; i++) a[i] = (a[i] < 0) ? -1 : 0;
        return;
    }
    for (int i = 0; i < n; i++) a[i] = a[i] >> imm;
}

void simd_addps(void* d, const void* s, int w) {
    float* a = (float*)d;
    const float* b = (const float*)s;
    int n = w / 4;
    for (int i = 0; i < n; i++) a[i] += b[i];
}

void simd_mulps(void* d, const void* s, int w) {
    float* a = (float*)d;
    const float* b = (const float*)s;
    int n = w / 4;
    for (int i = 0; i < n; i++) a[i] *= b[i];
}

void simd_shufps(void* d, const void* s, int imm) {
    float res[4];
    float* a = (float*)d;
    const float* b = (const float*)s;
    res[0] = a[imm & 3];
    res[1] = a[(imm >> 2) & 3];
    res[2] = b[(imm >> 4) & 3];
    res[3] = b[(imm >> 6) & 3];
    memcpy(d, res, 16);
}

void simd_pfadd(void* d, const void* s, int w) {
    float* a = (float*)d;
    const float* b = (const float*)s;
    int n = w / 4;
    for (int i = 0; i < n; i++) a[i] += b[i];
}

void simd_pfmul(void* d, const void* s, int w) {
    float* a = (float*)d;
    const float* b = (const float*)s;
    int n = w / 4;
    for (int i = 0; i < n; i++) a[i] *= b[i];
}

void simd_movd(void* d, const void* s, int dw) {
    memcpy(d, s, 4);
    if (dw > 4) TAIL(d, 4, dw);
}

void simd_movq(void* d, const void* s, int dw) {
    memcpy(d, s, 8);
    if (dw > 8) TAIL(d, 8, dw);
}

/* movss to a register leaves the upper 96 bits architecturally unchanged; the
 * lifted code always reloads the full register before use, so we zero instead
 * and document the deviation. */
void simd_movss(void* d, const void* s, int dw) {
    memcpy(d, s, 4);
    if (dw > 4) TAIL(d, 4, dw);
}

void simd_movups(void* d, const void* s, int dw) {
    memcpy(d, s, (size_t)dw);
}

void simd_movlps(void* d, const void* s, int dw) {
    memcpy(d, s, 8);
    if (dw > 8) TAIL(d, 8, dw);
}

void simd_movhps(void* d, const void* s, int dw) {
    if (dw >= 16) {
        /* register destination: high quadword of d <- low quadword of s */
        memcpy((uint8_t*)d + 8, s, 8);
    } else {
        /* memory destination: store the high quadword of the source register */
        memcpy(d, (const uint8_t*)s + 8, 8);
    }
}
