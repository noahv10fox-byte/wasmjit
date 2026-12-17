#include "x86.h"

#include <stdlib.h>
#include <string.h>

void xb_init(xbuf_t *b) {
    memset(b, 0, sizeof(*b));
}

void xb_free(xbuf_t *b) {
    free(b->code);
    memset(b, 0, sizeof(*b));
}

void xb_append(xbuf_t *b, const void *data, size_t n) {
    if (b->err) return;
    if (b->len + n > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n) cap *= 2;
        unsigned char *nc = realloc(b->code, cap);
        if (!nc) {
            b->err = 1;
            return;
        }
        b->code = nc;
        b->cap = cap;
    }
    if (n) memcpy(b->code + b->len, data, n);
    b->len += n;
}

static void u8(xbuf_t *b, uint8_t v) {
    xb_append(b, &v, 1);
}

static void u32(xbuf_t *b, uint32_t v) {
    unsigned char t[4];
    t[0] = (unsigned char)v;
    t[1] = (unsigned char)(v >> 8);
    t[2] = (unsigned char)(v >> 16);
    t[3] = (unsigned char)(v >> 24);
    xb_append(b, t, 4);
}

static void rex(xbuf_t *b, int w, int r, int x, int bb) {
    uint8_t v = 0x40;
    if (w) v |= 0x08;
    if (r & 8) v |= 0x04;
    if (x & 8) v |= 0x02;
    if (bb & 8) v |= 0x01;
    if (v != 0x40) u8(b, v);
}

static void modrm(xbuf_t *b, int mod, int reg, int rm) {
    u8(b, (uint8_t)(((mod & 3) << 6) | ((reg & 7) << 3) | (rm & 7)));
}

static void sib(xbuf_t *b, int scale, int index, int base) {
    u8(b, (uint8_t)(((scale & 3) << 6) | ((index & 7) << 3) | (base & 7)));
}

void x_push(xbuf_t *b, int reg) {
    rex(b, 0, 0, 0, reg);
    u8(b, (uint8_t)(0x50 + (reg & 7)));
}

void x_pop(xbuf_t *b, int reg) {
    rex(b, 0, 0, 0, reg);
    u8(b, (uint8_t)(0x58 + (reg & 7)));
}

void x_ret(xbuf_t *b) {
    u8(b, 0xC3);
}

void x_nop(xbuf_t *b) {
    u8(b, 0x90);
}

void x_call_reg(xbuf_t *b, int reg) {
    rex(b, 0, 0, 0, reg);
    u8(b, 0xFF);
    modrm(b, 3, 2, reg);
}

void x_call_addr(xbuf_t *b, uint64_t addr) {
    x_mov_ri64(b, RAX, addr);
    x_call_reg(b, RAX);
}

void x_mov_rr(xbuf_t *b, int is64, int dst, int src) {
    rex(b, is64, src, 0, dst);
    u8(b, 0x89);
    modrm(b, 3, src, dst);
}

void x_mov_ri32(xbuf_t *b, int dst, uint32_t imm) {
    rex(b, 0, 0, 0, dst);
    u8(b, (uint8_t)(0xB8 + (dst & 7)));
    u32(b, imm);
}

void x_mov_ri64(xbuf_t *b, int dst, uint64_t imm) {
    rex(b, 1, 0, 0, dst);
    u8(b, (uint8_t)(0xB8 + (dst & 7)));
    u32(b, (uint32_t)imm);
    u32(b, (uint32_t)(imm >> 32));
}

void x_mov_mem(xbuf_t *b, int is64, int base, int32_t disp, int src) {
    rex(b, is64, src, 0, base);
    u8(b, 0x89);
    if ((base & 7) == 4) {
        modrm(b, 2, src, 4);
        sib(b, 0, 4, base);
    } else {
        modrm(b, 2, src, base);
    }
    u32(b, (uint32_t)disp);
}

void x_mov_from_mem(xbuf_t *b, int is64, int dst, int base, int32_t disp) {
    rex(b, is64, dst, 0, base);
    u8(b, 0x8B);
    if ((base & 7) == 4) {
        modrm(b, 2, dst, 4);
        sib(b, 0, 4, base);
    } else {
        modrm(b, 2, dst, base);
    }
    u32(b, (uint32_t)disp);
}

void x_mov_mem_idx(xbuf_t *b, int is64, int base, int index, int scale, int32_t disp,
                   int src) {
    rex(b, is64, src, index, base);
    u8(b, 0x89);
    modrm(b, 2, src, 4);
    sib(b, scale, index, base);
    u32(b, (uint32_t)disp);
}

void x_mov_from_mem_idx(xbuf_t *b, int is64, int dst, int base, int index, int scale,
                        int32_t disp) {
    rex(b, is64, dst, index, base);
    u8(b, 0x8B);
    modrm(b, 2, dst, 4);
    sib(b, scale, index, base);
    u32(b, (uint32_t)disp);
}

void x_mov_mem_imm32(xbuf_t *b, int base, int32_t disp, int32_t imm) {
    rex(b, 0, 0, 0, base);
    u8(b, 0xC7);
    if ((base & 7) == 4) {
        modrm(b, 2, 0, 4);
        sib(b, 0, 4, base);
    } else {
        modrm(b, 2, 0, base);
    }
    u32(b, (uint32_t)disp);
    u32(b, (uint32_t)imm);
}

void x_alu_rr(xbuf_t *b, int is64, int dst, int src, int op) {
    rex(b, is64, src, 0, dst);
    u8(b, (uint8_t)op);
    modrm(b, 3, src, dst);
}

void x_alu_ri32(xbuf_t *b, int is64, int ext, int dst, int32_t imm) {
    rex(b, is64, 0, 0, dst);
    u8(b, 0x81);
    modrm(b, 3, ext, dst);
    u32(b, (uint32_t)imm);
}

void x_imul_rr(xbuf_t *b, int is64, int dst, int src) {
    rex(b, is64, dst, 0, src);
    u8(b, 0x0F);
    u8(b, 0xAF);
    modrm(b, 3, dst, src);
}

void x_shift_cl(xbuf_t *b, int is64, int ext, int dst) {
    rex(b, is64, 0, 0, dst);
    u8(b, 0xD3);
    modrm(b, 3, ext, dst);
}

void x_inc_r(xbuf_t *b, int reg) {
    rex(b, 1, 0, 0, reg);
    u8(b, 0xFF);
    modrm(b, 3, 0, reg);
}

void x_dec_r(xbuf_t *b, int reg) {
    rex(b, 1, 0, 0, reg);
    u8(b, 0xFF);
    modrm(b, 3, 1, reg);
}

void x_inc_mem32(xbuf_t *b, int base, int32_t disp) {
    rex(b, 0, 0, 0, base);
    u8(b, 0xFF);
    if ((base & 7) == 4) {
        modrm(b, 2, 0, 4);
        sib(b, 0, 4, base);
    } else {
        modrm(b, 2, 0, base);
    }
    u32(b, (uint32_t)disp);
}

void x_dec_mem32(xbuf_t *b, int base, int32_t disp) {
    rex(b, 0, 0, 0, base);
    u8(b, 0xFF);
    if ((base & 7) == 4) {
        modrm(b, 2, 1, 4);
        sib(b, 0, 4, base);
    } else {
        modrm(b, 2, 1, base);
    }
    u32(b, (uint32_t)disp);
}

void x_cmp_mem32_imm8(xbuf_t *b, int base, int32_t disp, int8_t imm) {
    rex(b, 0, 0, 0, base);
    u8(b, 0x83);
    if ((base & 7) == 4) {
        modrm(b, 2, 7, 4);
        sib(b, 0, 4, base);
    } else {
        modrm(b, 2, 7, base);
    }
    u32(b, (uint32_t)disp);
    u8(b, (uint8_t)imm);
}

void x_test_rr(xbuf_t *b, int is64, int a, int bb) {
    rex(b, is64, bb, 0, a);
    u8(b, 0x85);
    modrm(b, 3, bb, a);
}

void x_cmp_rr(xbuf_t *b, int is64, int a, int bb) {
    x_alu_rr(b, is64, a, bb, 0x39); /* cmp a, b */
}

void x_lea(xbuf_t *b, int dst, int base, int32_t disp) {
    rex(b, 1, dst, 0, base);
    u8(b, 0x8D);
    if ((base & 7) == 4) {
        modrm(b, 2, dst, 4);
        sib(b, 0, 4, base);
    } else {
        modrm(b, 2, dst, base);
    }
    u32(b, (uint32_t)disp);
}

void x_cdq(xbuf_t *b) {
    u8(b, 0x99);
}

void x_cqo(xbuf_t *b) {
    u8(b, 0x48);
    u8(b, 0x99);
}

void x_movsxd_rax_eax(xbuf_t *b) {
    u8(b, 0x48);
    u8(b, 0x63);
    u8(b, 0xC0);
}

void x_mov_eax_eax(xbuf_t *b) {
    x_mov_rr(b, 0, RAX, RAX);
}

void x_xor_edx_edx(xbuf_t *b) {
    x_alu_rr(b, 0, RDX, RDX, 0x31);
}

void x_setcc_al(xbuf_t *b, int cc) {
    u8(b, 0x0F);
    u8(b, (uint8_t)(0x90 + (cc & 0xf)));
    u8(b, 0xC0);
}

void x_movzx_eax_al(xbuf_t *b) {
    u8(b, 0x0F);
    u8(b, 0xB6);
    u8(b, 0xC0);
}

void x_cmovcc_rr(xbuf_t *b, int is64, int cc, int dst, int src) {
    rex(b, is64, dst, 0, src);
    u8(b, 0x0F);
    u8(b, (uint8_t)(0x40 + (cc & 0xf)));
    modrm(b, 3, dst, src);
}

void x_div_reg(xbuf_t *b, int is64, int is_signed, int divisor) {
    rex(b, is64, 0, 0, divisor);
    u8(b, 0xF7);
    modrm(b, 3, is_signed ? 7 : 6, divisor);
}

static void mem_simple(xbuf_t *b, int prefix66, int w, int reg, int base, int opcode2,
                       int opcode) {
    if (prefix66) u8(b, 0x66);
    rex(b, w, reg, 0, base);
    if (opcode2 >= 0) u8(b, (uint8_t)opcode2);
    u8(b, (uint8_t)opcode);
    modrm(b, 0, reg, base);
}

void x_load32(xbuf_t *b, int base, int dst) {
    mem_simple(b, 0, 0, dst, base, -1, 0x8B);
}
void x_load64(xbuf_t *b, int base, int dst) {
    mem_simple(b, 0, 1, dst, base, -1, 0x8B);
}
void x_load8s(xbuf_t *b, int base, int dst) {
    mem_simple(b, 0, 0, dst, base, 0x0F, 0xBE);
}
void x_load8u(xbuf_t *b, int base, int dst) {
    mem_simple(b, 0, 0, dst, base, 0x0F, 0xB6);
}
void x_load16s(xbuf_t *b, int base, int dst) {
    mem_simple(b, 0, 0, dst, base, 0x0F, 0xBF);
}
void x_load16u(xbuf_t *b, int base, int dst) {
    mem_simple(b, 0, 0, dst, base, 0x0F, 0xB7);
}
void x_store32(xbuf_t *b, int base, int src) {
    mem_simple(b, 0, 0, src, base, -1, 0x89);
}
void x_store64(xbuf_t *b, int base, int src) {
    mem_simple(b, 0, 1, src, base, -1, 0x89);
}
void x_store8(xbuf_t *b, int base, int src) {
    mem_simple(b, 0, 0, src, base, -1, 0x88);
}
void x_store16(xbuf_t *b, int base, int src) {
    mem_simple(b, 1, 0, src, base, -1, 0x89);
}

size_t x_jmp32(xbuf_t *b) {
    u8(b, 0xE9);
    size_t pos = b->len;
    u32(b, 0);
    return pos;
}

size_t x_jcc32(xbuf_t *b, int cc) {
    u8(b, 0x0F);
    u8(b, (uint8_t)(0x80 + (cc & 0xf)));
    size_t pos = b->len;
    u32(b, 0);
    return pos;
}

void x_patch_rel32(xbuf_t *b, size_t patch_pos, size_t target) {
    if (b->err || patch_pos + 4 > b->len) return;
    int32_t rel = (int32_t)((int64_t)target - (int64_t)(patch_pos + 4));
    uint32_t v = (uint32_t)rel;
    b->code[patch_pos] = (unsigned char)v;
    b->code[patch_pos + 1] = (unsigned char)(v >> 8);
    b->code[patch_pos + 2] = (unsigned char)(v >> 16);
    b->code[patch_pos + 3] = (unsigned char)(v >> 24);
}
