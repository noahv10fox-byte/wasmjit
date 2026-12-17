#ifndef WASMJIT_X86_H
#define WASMJIT_X86_H

#include <stddef.h>
#include <stdint.h>

/* Register numbers (x86-64 encoding order). */
enum {
    RAX = 0, RCX = 1, RDX = 2, RBX = 3,
    RSP = 4, RBP = 5, RSI = 6, RDI = 7,
    R8 = 8, R9 = 9, R10 = 10, R11 = 11,
    R12 = 12, R13 = 13, R14 = 14, R15 = 15
};

/* Condition codes for jcc / setcc / cmov. */
enum {
    CC_E = 0x4, CC_NE = 0x5, CC_B = 0x2, CC_AE = 0x3,
    CC_BE = 0x6, CC_A = 0x7, CC_L = 0xc, CC_GE = 0xd,
    CC_LE = 0xe, CC_G = 0xf
};

typedef struct {
    unsigned char *code;
    size_t len, cap;
    int err;
} xbuf_t;

void xb_init(xbuf_t *b);
void xb_free(xbuf_t *b);
void xb_append(xbuf_t *b, const void *data, size_t n);

void x_push(xbuf_t *b, int reg);
void x_pop(xbuf_t *b, int reg);
void x_ret(xbuf_t *b);
void x_nop(xbuf_t *b);
void x_call_reg(xbuf_t *b, int reg);
void x_call_addr(xbuf_t *b, uint64_t addr);

void x_mov_rr(xbuf_t *b, int is64, int dst, int src);
void x_mov_ri64(xbuf_t *b, int dst, uint64_t imm);
void x_mov_ri32(xbuf_t *b, int dst, uint32_t imm);
void x_mov_mem(xbuf_t *b, int is64, int base, int32_t disp, int src);
void x_mov_from_mem(xbuf_t *b, int is64, int dst, int base, int32_t disp);
void x_mov_mem_idx(xbuf_t *b, int is64, int base, int index, int scale, int32_t disp, int src);
void x_mov_from_mem_idx(xbuf_t *b, int is64, int dst, int base, int index, int scale,
                        int32_t disp);
void x_mov_mem_imm32(xbuf_t *b, int base, int32_t disp, int32_t imm);

void x_alu_rr(xbuf_t *b, int is64, int dst, int src, int op);
void x_alu_ri32(xbuf_t *b, int is64, int ext, int dst, int32_t imm);
void x_imul_rr(xbuf_t *b, int is64, int dst, int src);
void x_shift_cl(xbuf_t *b, int is64, int ext, int dst);
void x_inc_r(xbuf_t *b, int reg);
void x_dec_r(xbuf_t *b, int reg);
void x_inc_mem32(xbuf_t *b, int base, int32_t disp);
void x_dec_mem32(xbuf_t *b, int base, int32_t disp);
void x_cmp_mem32_imm8(xbuf_t *b, int base, int32_t disp, int8_t imm);
void x_test_rr(xbuf_t *b, int is64, int x, int y);
void x_cmp_rr(xbuf_t *b, int is64, int x, int y);
void x_lea(xbuf_t *b, int dst, int base, int32_t disp);
void x_cdq(xbuf_t *b);
void x_cqo(xbuf_t *b);
void x_movsxd_rax_eax(xbuf_t *b);
void x_mov_eax_eax(xbuf_t *b);
void x_xor_edx_edx(xbuf_t *b);
void x_setcc_al(xbuf_t *b, int cc);
void x_movzx_eax_al(xbuf_t *b);
void x_cmovcc_rr(xbuf_t *b, int is64, int cc, int dst, int src);
void x_div_reg(xbuf_t *b, int is64, int is_signed, int divisor);

/* Memory access relative to the pointer in `base`. */
void x_load32(xbuf_t *b, int base, int dst);
void x_load64(xbuf_t *b, int base, int dst);
void x_load8s(xbuf_t *b, int base, int dst);
void x_load8u(xbuf_t *b, int base, int dst);
void x_load16s(xbuf_t *b, int base, int dst);
void x_load16u(xbuf_t *b, int base, int dst);
void x_store32(xbuf_t *b, int base, int src);
void x_store64(xbuf_t *b, int base, int src);
void x_store8(xbuf_t *b, int base, int src);
void x_store16(xbuf_t *b, int base, int src);

/* Jumps return the offset of the rel32 field to patch later. */
size_t x_jmp32(xbuf_t *b);
size_t x_jcc32(xbuf_t *b, int cc);
void x_patch_rel32(xbuf_t *b, size_t patch_pos, size_t target);

#endif
