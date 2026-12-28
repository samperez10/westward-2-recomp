#pragma once
/* Packed integer / single-precision helpers used by lifted Westward II code.
 *
 * Width `w` is the register width in bytes: 8 for MMX (mm0-7), 16 for XMM.
 * Memory destinations use the operand size of the instruction.
 *
 * Semantics follow Intel SDM for the listed opcodes. Where a helper cannot be
 * exact (see simd_movss), the deviation is stated at the definition.
 */
#include <stdint.h>

void simd_pand(void* d, const void* s, int w);
void simd_pandn(void* d, const void* s, int w);
void simd_por(void* d, const void* s, int w);
void simd_pxor(void* d, const void* s, int w);

void simd_paddb(void* d, const void* s, int w);
void simd_paddw(void* d, const void* s, int w);
void simd_paddd(void* d, const void* s, int w);
void simd_paddq(void* d, const void* s, int w);
void simd_psubb(void* d, const void* s, int w);
void simd_psubw(void* d, const void* s, int w);
void simd_psubd(void* d, const void* s, int w);
void simd_psubq(void* d, const void* s, int w);

void simd_pmullw(void* d, const void* s, int w);
void simd_pmulhw(void* d, const void* s, int w);
void simd_pmaddwd(void* d, const void* s, int w);

void simd_pcmpeqb(void* d, const void* s, int w);
void simd_pcmpgtw(void* d, const void* s, int w);

void simd_packssdw(void* d, const void* s, int w);
void simd_packuswb(void* d, const void* s, int w);

void simd_unpack(void* d, const void* s, int w, int lane, int high);

void simd_psllw(void* d, int imm, int w);
void simd_pslld(void* d, int imm, int w);
void simd_psllq(void* d, int imm, int w);
void simd_psrlw(void* d, int imm, int w);
void simd_psrld(void* d, int imm, int w);
void simd_psrlq(void* d, int imm, int w);
void simd_psraw(void* d, int imm, int w);
void simd_psrad(void* d, int imm, int w);

void simd_addps(void* d, const void* s, int w);
void simd_mulps(void* d, const void* s, int w);
void simd_shufps(void* d, const void* s, int imm);

void simd_pfadd(void* d, const void* s, int w);
void simd_pfmul(void* d, const void* s, int w);

/* Moves. `dw` is the destination width in bytes so upper lanes can be cleared
 * exactly as the register form requires. */
void simd_movd(void* d, const void* s, int dw);
void simd_movq(void* d, const void* s, int dw);
void simd_movss(void* d, const void* s, int dw);
void simd_movups(void* d, const void* s, int dw);
void simd_movlps(void* d, const void* s, int dw);
void simd_movhps(void* d, const void* s, int dw);
