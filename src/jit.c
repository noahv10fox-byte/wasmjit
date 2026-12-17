#define _GNU_SOURCE
/* x86-64 baseline JIT for the supported WebAssembly subset.
 *
 * Calling protocol for compiled functions:
 *   void fn(wasm_vm_t *vm)   (vm passed in rdi)
 * Registers inside compiled code:
 *   rbx = vm pointer (preserved)
 *   r12 = value stack top index (slots above frame base, includes locals)
 *   r13 = frame base index (local 0 slot)
 * Value stack: vm->stack[r12++] = slot. Arguments are pushed by the caller;
 * the callee uses the first nparams slots as its parameters.
 * Both r12 and r13 are callee-saved by the SysV ABI, so C helpers and wasm
 * calls preserve them; callers reload r12 from vm->sp after a call. */
#include "wasm_internal.h"
#include "x86.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdio.h>

#define OFF_SP ((int32_t)offsetof(wasm_vm_t, sp))
#define OFF_MEM ((int32_t)offsetof(wasm_vm_t, mem))
#define OFF_MEM_SIZE ((int32_t)offsetof(wasm_vm_t, mem_size))
#define OFF_MEM_PAGES ((int32_t)offsetof(wasm_vm_t, mem_pages))
#define OFF_TRAP ((int32_t)offsetof(wasm_vm_t, trap))
#define OFF_CALL_DEPTH ((int32_t)offsetof(wasm_vm_t, call_depth))
#define OFF_GLOBALS ((int32_t)offsetof(wasm_vm_t, globals))
#define OFF_FUNCS ((int32_t)offsetof(wasm_vm_t, funcs))
#define STACK_OFF ((int32_t)offsetof(wasm_vm_t, stack))

#define MAX_FRAMES 128
#define MAX_OPERAND_DEPTH 2048

typedef struct {
    uint8_t kind; /* 0 block, 1 loop, 2 if, 3 function */
    int arity;
    int h_entry;
    size_t loop_start;
    size_t *patches;
    int np, capp;
    size_t if_jz;
    int has_else;
    int entry_dead;
} cframe_t;

typedef struct {
    xbuf_t x;
    const wasm_ctx_t *ctx;
    const uint8_t *code;
    size_t len, ip;
    int nparams, nresults, total_locals;
    int h;
    int dead;
    int failed;
    char err[160];
} jit_t;

static void jfail(jit_t *j, const char *msg) {
    if (!j->failed) {
        j->failed = 1;
        snprintf(j->err, sizeof(j->err), "%s", msg);
    }
}

static int patch_add(cframe_t *f, size_t pos) {
    if (f->np == f->capp) {
        int cap = f->capp ? f->capp * 2 : 8;
        size_t *np = realloc(f->patches, (size_t)cap * sizeof(*np));
        if (!np) return -1;
        f->patches = np;
        f->capp = cap;
    }
    f->patches[f->np++] = pos;
    return 0;
}

static void e_push(jit_t *j, int reg) {
    x_mov_mem_idx(&j->x, 1, RBX, R12, 3, STACK_OFF, reg);
    x_inc_r(&j->x, R12);
}

static void e_pop(jit_t *j, int reg) {
    x_dec_r(&j->x, R12);
    x_mov_from_mem_idx(&j->x, 1, reg, RBX, R12, 3, STACK_OFF);
}

static void e_trap(jit_t *j, int code) {
    xbuf_t *b = &j->x;
    x_mov_mem_imm32(b, RBX, OFF_TRAP, code);
    x_dec_mem32(b, RBX, OFF_CALL_DEPTH);
    x_mov_rr(b, 1, R12, R13);
    x_mov_mem(b, 1, RBX, OFF_SP, R12);
    x_pop(b, R13);
    x_pop(b, R12);
    x_pop(b, RBX);
    x_ret(b);
}

static void e_propagate_trap(jit_t *j) {
    xbuf_t *b = &j->x;
    x_cmp_mem32_imm8(b, RBX, OFF_TRAP, 0);
    size_t ok = x_jcc32(b, CC_E);
    x_dec_mem32(b, RBX, OFF_CALL_DEPTH);
    x_mov_rr(b, 1, R12, R13);
    x_mov_mem(b, 1, RBX, OFF_SP, R12);
    x_pop(b, R13);
    x_pop(b, R12);
    x_pop(b, RBX);
    x_ret(b);
    x_patch_rel32(b, ok, b->len);
}

static void e_branch_to(jit_t *j, cframe_t *cf) {
    xbuf_t *b = &j->x;
    int k = j->total_locals + cf->h_entry;
    if (cf->kind == 1) {
        x_lea(b, R12, R13, k);
        size_t rel = x_jmp32(b);
        x_patch_rel32(b, rel, cf->loop_start);
        return;
    }
    if (cf->arity == 1) {
        e_pop(j, RAX);
        x_lea(b, R12, R13, k);
        x_mov_mem_idx(b, 1, RBX, R12, 3, STACK_OFF, RAX);
        x_inc_r(b, R12);
    } else {
        x_lea(b, R12, R13, k);
    }
    size_t rel = x_jmp32(b);
    if (patch_add(cf, rel) != 0) jfail(j, "out of memory");
}

static int need(jit_t *j, int pop, int push) {
    if (j->h < pop) {
        jfail(j, "operand stack underflow");
        return -1;
    }
    j->h += push - pop;
    if (j->h > MAX_OPERAND_DEPTH) {
        jfail(j, "operand stack too deep");
        return -1;
    }
    return 0;
}

static void e_bin(jit_t *j, int is64, int alu_op) {
    e_pop(j, RCX);
    e_pop(j, RAX);
    x_alu_rr(&j->x, is64, RAX, RCX, alu_op);
    e_push(j, RAX);
}

static void e_cmp(jit_t *j, int is64, int cc) {
    e_pop(j, RCX);
    e_pop(j, RAX);
    x_cmp_rr(&j->x, is64, RAX, RCX);
    x_setcc_al(&j->x, cc);
    x_movzx_eax_al(&j->x);
    e_push(j, RAX);
}

static void e_eqz(jit_t *j, int is64) {
    e_pop(j, RAX);
    x_test_rr(&j->x, is64, RAX, RAX);
    x_setcc_al(&j->x, CC_E);
    x_movzx_eax_al(&j->x);
    e_push(j, RAX);
}

static void e_shift(jit_t *j, int is64, int ext) {
    e_pop(j, RCX);
    e_pop(j, RAX);
    x_alu_ri32(&j->x, 0, 4, RCX, is64 ? 63 : 31);
    x_shift_cl(&j->x, is64, ext, RAX);
    e_push(j, RAX);
}

static void e_mul(jit_t *j, int is64) {
    e_pop(j, RCX);
    e_pop(j, RAX);
    x_imul_rr(&j->x, is64, RAX, RCX);
    e_push(j, RAX);
}

static void e_div(jit_t *j, int is64, int is_signed, int is_rem) {
    xbuf_t *b = &j->x;
    e_pop(j, RCX);
    e_pop(j, RAX);
    if (is_signed) {
        x_test_rr(b, is64, RCX, RCX);
        size_t ok1 = x_jcc32(b, CC_NE);
        e_trap(j, WASM_TRAP_DIV_ZERO);
        x_patch_rel32(b, ok1, b->len);
        if (is64) {
            x_mov_ri64(b, RDX, 0x8000000000000000ull);
            x_cmp_rr(b, 1, RAX, RDX);
        } else {
            x_alu_ri32(b, 0, 7, RAX, (int32_t)0x80000000u);
        }
        size_t ok2 = x_jcc32(b, CC_NE);
        x_alu_ri32(b, 0, 7, RCX, -1);
        size_t ok3 = x_jcc32(b, CC_NE);
        e_trap(j, WASM_TRAP_INT_OVERFLOW);
        x_patch_rel32(b, ok2, b->len);
        x_patch_rel32(b, ok3, b->len);
        if (is64) {
            x_cqo(b);
            x_div_reg(b, 1, 1, RCX);
        } else {
            x_cdq(b);
            x_div_reg(b, 0, 1, RCX);
        }
    } else {
        x_test_rr(b, is64, RCX, RCX);
        size_t ok = x_jcc32(b, CC_NE);
        e_trap(j, WASM_TRAP_DIV_ZERO);
        x_patch_rel32(b, ok, b->len);
        x_xor_edx_edx(b);
        x_div_reg(b, is64, 0, RCX);
    }
    if (is_rem) x_mov_rr(b, is64, RAX, RDX);
    e_push(j, RAX);
}

static int e_call(jit_t *j, uint32_t idx) {
    const wasm_ctx_t *ctx = j->ctx;
    size_t total = ctx->nimports + ctx->nfuncs;
    if (idx >= total) return -1;
    int np = 0, nr = 0;
    if (idx < ctx->nimports) {
        const wasm_functype_t *ft = &ctx->types[ctx->imports[idx].typeidx];
        np = ft->nparams;
        nr = ft->nresults;
    } else {
        const wasm_func_t *f = &ctx->funcs[idx - ctx->nimports];
        np = f->nparams;
        nr = f->nresults;
    }
    if (need(j, np, nr)) return -1;
    xbuf_t *b = &j->x;
    x_mov_mem(b, 1, RBX, OFF_SP, R12);
    x_mov_from_mem(b, 1, RAX, RBX, OFF_FUNCS);
    x_mov_from_mem(b, 1, RAX, RAX, (int32_t)(idx * 8));
    x_call_reg(b, RAX);
    /* Move the callee's result down to the caller's operand stack top.
     * R12 is callee-saved, so it still holds the caller's top before the call. */
    if (nr == 1) {
        x_mov_from_mem(b, 1, RCX, RBX, OFF_SP);
        x_mov_from_mem_idx(b, 1, RAX, RBX, RCX, 3, STACK_OFF - 8);
        if (np > 0) x_alu_ri32(b, 1, 5, R12, np);
        x_mov_mem_idx(b, 1, RBX, R12, 3, STACK_OFF, RAX);
        x_inc_r(b, R12);
    } else if (np > 0) {
        x_alu_ri32(b, 1, 5, R12, np);
    }
    e_propagate_trap(j);
    return 0;
}

static void e_mem_addr(jit_t *j, uint32_t offset, int size) {
    xbuf_t *b = &j->x;
    e_pop(j, RAX);
    x_mov_ri32(b, RCX, offset);
    x_alu_rr(b, 1, RAX, RCX, 0x01);
    x_lea(b, RDX, RAX, size);
    x_mov_from_mem(b, 1, RSI, RBX, OFF_MEM_SIZE);
    x_cmp_rr(b, 1, RDX, RSI);
    size_t ok = x_jcc32(b, CC_BE);
    e_trap(j, WASM_TRAP_OOB);
    x_patch_rel32(b, ok, b->len);
    x_mov_from_mem(b, 1, RDX, RBX, OFF_MEM);
    x_alu_rr(b, 1, RDX, RAX, 0x01);
}

static int skip_immediates(jit_t *j, uint8_t op) {
    size_t *ip = &j->ip;
    const uint8_t *c = j->code;
    size_t len = j->len;
    uint32_t u;
    int32_t s32;
    int64_t s64;
    switch (op) {
    case 0x02: case 0x03: case 0x04:
        if (*ip >= len) return -1;
        (*ip)++;
        return 0;
    case 0x0c: case 0x0d: case 0x10:
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24:
    case 0x3f: case 0x40:
        return wasm_read_u32(c, len, ip, &u);
    case 0x0e: {
        uint32_t n;
        if (wasm_read_u32(c, len, ip, &n) != 0 || n > 4096) return -1;
        for (uint32_t i = 0; i <= n; i++)
            if (wasm_read_u32(c, len, ip, &u) != 0) return -1;
        return 0;
    }
    case 0x28: case 0x29: case 0x2c: case 0x2d: case 0x2e: case 0x2f:
    case 0x36: case 0x37: case 0x3a: case 0x3b:
        if (wasm_read_u32(c, len, ip, &u) != 0) return -1;
        return wasm_read_u32(c, len, ip, &u);
    case 0x41:
        return wasm_read_i32(c, len, ip, &s32);
    case 0x42:
        return wasm_read_i64(c, len, ip, &s64);
    default:
        return 0;
    }
}

static int read_block_arity(jit_t *j, int *arity) {
    if (j->ip >= j->len) return -1;
    uint8_t bt = j->code[j->ip++];
    if (bt == 0x40) *arity = 0;
    else if (bt == 0x7F || bt == 0x7E) *arity = 1;
    else return -1;
    return 0;
}

static void emit_epilogue(jit_t *j) {
    xbuf_t *b = &j->x;
    if (j->nresults == 1) {
        e_pop(j, RAX);
        x_lea(b, R12, R13, j->total_locals);
        x_mov_mem_idx(b, 1, RBX, R12, 3, STACK_OFF, RAX);
        x_inc_r(b, R12);
    } else {
        x_lea(b, R12, R13, j->total_locals);
    }
    x_dec_mem32(b, RBX, OFF_CALL_DEPTH);
    x_mov_mem(b, 1, RBX, OFF_SP, R12);
    x_pop(b, R13);
    x_pop(b, R12);
    x_pop(b, RBX);
    x_ret(b);
}

static int compile_body(jit_t *j) {
    xbuf_t *b = &j->x;
    cframe_t frames[MAX_FRAMES];
    int nframes = 0;
    memset(frames, 0, sizeof(frames));

    /* Prologue: save registers, set up frame, check call depth, zero locals. */
    x_push(b, RBX);
    x_push(b, R12);
    x_push(b, R13);
    x_mov_rr(b, 1, RBX, RDI);
    x_inc_mem32(b, RBX, OFF_CALL_DEPTH);
    x_cmp_mem32_imm8(b, RBX, OFF_CALL_DEPTH, WASM_MAX_CALL_DEPTH);
    size_t depth_ok = x_jcc32(b, CC_BE);
    x_mov_mem_imm32(b, RBX, OFF_TRAP, WASM_TRAP_CALL_DEPTH);
    x_pop(b, R13);
    x_pop(b, R12);
    x_pop(b, RBX);
    x_ret(b);
    x_patch_rel32(b, depth_ok, b->len);
    x_mov_from_mem(b, 1, R12, RBX, OFF_SP);
    x_mov_rr(b, 1, R13, R12);
    if (j->nparams) x_alu_ri32(b, 1, 5, R13, j->nparams);
    x_lea(b, R12, R13, j->total_locals);
    for (int i = j->nparams; i < j->total_locals; i++) {
        x_alu_rr(b, 0, RAX, RAX, 0x31);
        x_mov_rr(b, 1, RCX, R13);
        x_alu_ri32(b, 1, 0, RCX, i);
        x_mov_mem_idx(b, 1, RBX, RCX, 3, STACK_OFF, RAX);
    }

    frames[0].kind = 3;
    frames[0].arity = j->nresults;
    frames[0].h_entry = 0;
    nframes = 1;
    j->h = 0;
    j->dead = 0;
    int closed = 0;

    while (j->ip < j->len && !j->failed && !closed) {
        uint8_t op = j->code[j->ip++];
        uint32_t idx = 0;
        int32_t imm32 = 0;
        int64_t imm64 = 0;

        /* ---- control instructions ---- */
        if (op == 0x02 || op == 0x03 || op == 0x04) {
            int arity = 0;
            if (read_block_arity(j, &arity) != 0 || nframes >= MAX_FRAMES) {
                jfail(j, "bad block type or nesting too deep");
                break;
            }
            if (j->dead) {
                cframe_t *f = &frames[nframes++];
                memset(f, 0, sizeof(*f));
                f->kind = op == 0x02 ? 0 : op == 0x03 ? 1 : 2;
                f->arity = arity;
                f->entry_dead = 1;
                f->loop_start = b->len;
                continue;
            }
            if (op == 0x04) {
                if (j->h < 1) {
                    jfail(j, "stack underflow at if");
                    break;
                }
                e_pop(j, RCX);
                x_test_rr(b, 0, RCX, RCX);
                j->h--;
                size_t jz = x_jcc32(b, CC_E);
                cframe_t *f = &frames[nframes++];
                memset(f, 0, sizeof(*f));
                f->kind = 2;
                f->arity = arity;
                f->h_entry = j->h;
                f->if_jz = jz;
            } else {
                cframe_t *f = &frames[nframes++];
                memset(f, 0, sizeof(*f));
                f->kind = op == 0x02 ? 0 : 1;
                f->arity = arity;
                f->h_entry = j->h;
                if (op == 0x03) f->loop_start = b->len;
            }
            continue;
        }
        if (op == 0x05) { /* else */
            if (nframes < 2 || frames[nframes - 1].kind != 2) {
                jfail(j, "else without matching if");
                break;
            }
            cframe_t *f = &frames[nframes - 1];
            if (f->has_else) {
                jfail(j, "duplicate else");
                break;
            }
            f->has_else = 1;
            if (f->entry_dead) continue;
            if (!j->dead) {
                size_t jp = x_jmp32(b);
                if (patch_add(f, jp) != 0) {
                    jfail(j, "out of memory");
                    break;
                }
            }
            x_patch_rel32(b, f->if_jz, b->len);
            j->dead = 0;
            j->h = f->h_entry;
            continue;
        }
        if (op == 0x0b) { /* end */
            if (nframes == 1) {
                if (j->ip != j->len) {
                    jfail(j, "trailing bytes after function end");
                    break;
                }
                closed = 1;
                break;
            }
            cframe_t *f = &frames[--nframes];
            if (f->kind == 2 && f->arity == 1 && !f->has_else && !f->entry_dead) {
                jfail(j, "if with a result requires else");
                break;
            }
            for (int k = 0; k < f->np; k++) x_patch_rel32(b, f->patches[k], b->len);
            if (f->kind == 2 && !f->has_else) x_patch_rel32(b, f->if_jz, b->len);
            free(f->patches);
            f->patches = NULL;
            if (f->entry_dead) {
                j->dead = 1;
            } else {
                j->dead = 0;
                j->h = f->h_entry + f->arity;
                if (j->h > MAX_OPERAND_DEPTH) {
                    jfail(j, "operand stack too deep");
                    break;
                }
            }
            continue;
        }
        if (op == 0x0c) { /* br */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 || idx >= (uint32_t)nframes) {
                jfail(j, "br target out of range");
                break;
            }
            if (j->dead) continue;
            e_branch_to(j, &frames[nframes - 1 - idx]);
            j->dead = 1;
            continue;
        }
        if (op == 0x0d) { /* br_if */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 || idx >= (uint32_t)nframes) {
                jfail(j, "br_if target out of range");
                break;
            }
            if (j->dead) continue;
            if (j->h < 1) {
                jfail(j, "stack underflow at br_if");
                break;
            }
            e_pop(j, RCX);
            x_test_rr(b, 0, RCX, RCX);
            j->h--;
            size_t skip = x_jcc32(b, CC_E);
            e_branch_to(j, &frames[nframes - 1 - idx]);
            x_patch_rel32(b, skip, b->len);
            continue;
        }
        if (op == 0x0e) { /* br_table */
            uint32_t n = 0;
            if (wasm_read_u32(j->code, j->len, &j->ip, &n) != 0 || n > 1024) {
                jfail(j, "bad br_table");
                break;
            }
            uint32_t *targets = malloc(((size_t)n + 1) * sizeof(uint32_t));
            if (!targets) {
                jfail(j, "out of memory");
                break;
            }
            int bad = 0;
            for (uint32_t i = 0; i <= n; i++) {
                if (wasm_read_u32(j->code, j->len, &j->ip, &targets[i]) != 0 ||
                    targets[i] >= (uint32_t)nframes)
                    bad = 1;
            }
            if (bad) {
                free(targets);
                jfail(j, "br_table target out of range");
                break;
            }
            if (j->dead) {
                free(targets);
                continue;
            }
            if (j->h < 1) {
                free(targets);
                jfail(j, "stack underflow at br_table");
                break;
            }
            e_pop(j, RAX);
            j->h--;
            size_t *je = malloc(((size_t)n ? (size_t)n : 1) * sizeof(size_t));
            if (!je) {
                free(targets);
                jfail(j, "out of memory");
                break;
            }
            for (uint32_t i = 0; i < n; i++) {
                x_alu_ri32(b, 0, 7, RAX, (int32_t)i);
                je[i] = x_jcc32(b, CC_E);
            }
            e_branch_to(j, &frames[nframes - 1 - targets[n]]);
            for (uint32_t i = 0; i < n; i++) {
                size_t stub = b->len;
                x_patch_rel32(b, je[i], stub);
                e_branch_to(j, &frames[nframes - 1 - targets[i]]);
            }
            free(je);
            free(targets);
            j->dead = 1;
            continue;
        }
        if (op == 0x0f) { /* return */
            if (j->dead) continue;
            e_branch_to(j, &frames[0]);
            j->dead = 1;
            continue;
        }
        if (op == 0x00) { /* unreachable */
            if (j->dead) continue;
            e_trap(j, WASM_TRAP_UNREACHABLE);
            j->dead = 1;
            continue;
        }
        if (op == 0x01) continue; /* nop */

        if (j->dead) {
            if (skip_immediates(j, op) != 0) {
                jfail(j, "bad immediate in unreachable code");
                break;
            }
            continue;
        }

        /* ---- plain instructions ---- */
        switch (op) {
        case 0x10: /* call */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 || e_call(j, idx) != 0) {
                jfail(j, "bad call target or stack underflow");
            }
            break;
        case 0x1a: /* drop */
            if (j->h < 1) {
                jfail(j, "stack underflow at drop");
                break;
            }
            j->h--;
            x_dec_r(b, R12);
            break;
        case 0x1b: /* select */
            if (j->h < 3) {
                jfail(j, "stack underflow at select");
                break;
            }
            e_pop(j, RCX);
            e_pop(j, RAX);
            e_pop(j, RDX);
            x_test_rr(b, 0, RCX, RCX);
            x_cmovcc_rr(b, 1, CC_NE, RAX, RDX);
            e_push(j, RAX);
            j->h -= 2;
            break;
        case 0x20: /* local.get */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 ||
                idx >= (uint32_t)j->total_locals) {
                jfail(j, "local index out of range");
                break;
            }
            x_mov_from_mem_idx(b, 1, RAX, RBX, R13, 3, STACK_OFF + (int32_t)idx * 8);
            e_push(j, RAX);
            j->h++;
            break;
        case 0x21: /* local.set */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 ||
                idx >= (uint32_t)j->total_locals || j->h < 1) {
                jfail(j, "bad local.set");
                break;
            }
            e_pop(j, RAX);
            x_mov_mem_idx(b, 1, RBX, R13, 3, STACK_OFF + (int32_t)idx * 8, RAX);
            j->h--;
            break;
        case 0x22: /* local.tee */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 ||
                idx >= (uint32_t)j->total_locals || j->h < 1) {
                jfail(j, "bad local.tee");
                break;
            }
            x_mov_from_mem_idx(b, 1, RAX, RBX, R12, 3, STACK_OFF - 8);
            x_mov_mem_idx(b, 1, RBX, R13, 3, STACK_OFF + (int32_t)idx * 8, RAX);
            break;
        case 0x23: /* global.get */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 ||
                idx >= j->ctx->nglobals) {
                jfail(j, "global index out of range");
                break;
            }
            x_mov_from_mem(b, 1, RAX, RBX, OFF_GLOBALS);
            x_mov_from_mem(b, 1, RAX, RAX, (int32_t)idx * 8);
            e_push(j, RAX);
            j->h++;
            break;
        case 0x24: /* global.set */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 ||
                idx >= j->ctx->nglobals || j->h < 1) {
                jfail(j, "bad global.set");
                break;
            }
            if (!j->ctx->globals[idx].mut) {
                jfail(j, "write to immutable global");
                break;
            }
            e_pop(j, RAX);
            x_mov_from_mem(b, 1, RCX, RBX, OFF_GLOBALS);
            x_mov_mem(b, 1, RCX, (int32_t)idx * 8, RAX);
            j->h--;
            break;
        case 0x3f: /* memory.size */
        case 0x40: { /* memory.grow */
            if (wasm_read_u32(j->code, j->len, &j->ip, &idx) != 0 || idx != 0 ||
                !j->ctx->has_memory) {
                jfail(j, "bad memory instruction");
                break;
            }
            if (op == 0x3f) {
                x_mov_from_mem(b, 1, RAX, RBX, OFF_MEM_PAGES);
                x_mov_ri32(b, RCX, 16);
                x_shift_cl(b, 1, 4, RAX);
                e_push(j, RAX);
                j->h++;
            } else {
                if (j->h < 1) {
                    jfail(j, "stack underflow at memory.grow");
                    break;
                }
                e_pop(j, RAX);
                x_mov_rr(b, 0, RSI, RAX);
                x_mov_rr(b, 1, RDI, RBX);
                x_call_addr(b, (uint64_t)(uintptr_t)wasm_mem_grow);
                x_mov_eax_eax(b);
                e_push(j, RAX);
            }
            break;
        }
        case 0x41: /* i32.const */
            if (wasm_read_i32(j->code, j->len, &j->ip, &imm32) != 0) {
                jfail(j, "bad i32.const");
                break;
            }
            x_mov_ri32(b, RAX, (uint32_t)imm32);
            e_push(j, RAX);
            j->h++;
            break;
        case 0x42: /* i64.const */
            if (wasm_read_i64(j->code, j->len, &j->ip, &imm64) != 0) {
                jfail(j, "bad i64.const");
                break;
            }
            x_mov_ri64(b, RAX, (uint64_t)imm64);
            e_push(j, RAX);
            j->h++;
            break;

        /* loads */
        case 0x28: case 0x29: case 0x2c: case 0x2d: case 0x2e: case 0x2f: {
            uint32_t align, off;
            if (wasm_read_u32(j->code, j->len, &j->ip, &align) != 0 ||
                wasm_read_u32(j->code, j->len, &j->ip, &off) != 0 || !j->ctx->has_memory ||
                j->h < 1) {
                jfail(j, "bad load instruction");
                break;
            }
            int sz = 4;
            if (op == 0x29) sz = 8;
            else if (op == 0x2c || op == 0x2d) sz = 1;
            else if (op == 0x2e || op == 0x2f) sz = 2;
            e_mem_addr(j, off, sz);
            switch (op) {
            case 0x28: x_load32(b, RDX, RAX); break;
            case 0x29: x_load64(b, RDX, RAX); break;
            case 0x2c: x_load8s(b, RDX, RAX); break;
            case 0x2d: x_load8u(b, RDX, RAX); break;
            case 0x2e: x_load16s(b, RDX, RAX); break;
            default: x_load16u(b, RDX, RAX); break;
            }
            e_push(j, RAX);
            break;
        }
        /* stores */
        case 0x36: case 0x37: case 0x3a: case 0x3b: {
            uint32_t align, off;
            if (wasm_read_u32(j->code, j->len, &j->ip, &align) != 0 ||
                wasm_read_u32(j->code, j->len, &j->ip, &off) != 0 || !j->ctx->has_memory ||
                j->h < 2) {
                jfail(j, "bad store instruction");
                break;
            }
            int sz = op == 0x37 ? 8 : op == 0x3a ? 1 : op == 0x3b ? 2 : 4;
            e_pop(j, R8);
            e_mem_addr(j, off, sz);
            if (op == 0x36) x_store32(b, RDX, R8);
            else if (op == 0x37) x_store64(b, RDX, R8);
            else if (op == 0x3a) x_store8(b, RDX, R8);
            else x_store16(b, RDX, R8);
            j->h -= 2;
            break;
        }

        /* i32 comparisons */
        case 0x45: if (need(j, 1, 1)) break; e_eqz(j, 0); break;
        case 0x46: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_E); break;
        case 0x47: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_NE); break;
        case 0x48: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_L); break;
        case 0x49: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_B); break;
        case 0x4a: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_G); break;
        case 0x4b: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_A); break;
        case 0x4c: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_LE); break;
        case 0x4d: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_BE); break;
        case 0x4e: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_GE); break;
        case 0x4f: if (need(j, 2, 1)) break; e_cmp(j, 0, CC_AE); break;
        /* i64 comparisons */
        case 0x50: if (need(j, 1, 1)) break; e_eqz(j, 1); break;
        case 0x51: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_E); break;
        case 0x52: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_NE); break;
        case 0x53: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_L); break;
        case 0x54: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_B); break;
        case 0x55: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_G); break;
        case 0x56: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_A); break;
        case 0x57: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_LE); break;
        case 0x58: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_BE); break;
        case 0x59: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_GE); break;
        case 0x5a: if (need(j, 2, 1)) break; e_cmp(j, 1, CC_AE); break;

        /* i32 arithmetic */
        case 0x6a: if (need(j, 2, 1)) break; e_bin(j, 0, 0x01); break; /* add */
        case 0x6b: if (need(j, 2, 1)) break; e_bin(j, 0, 0x29); break; /* sub */
        case 0x6c: if (need(j, 2, 1)) break; e_mul(j, 0); break;
        case 0x6d: if (need(j, 2, 1)) break; e_div(j, 0, 1, 0); break;
        case 0x6e: if (need(j, 2, 1)) break; e_div(j, 0, 0, 0); break;
        case 0x6f: if (need(j, 2, 1)) break; e_div(j, 0, 1, 1); break;
        case 0x70: if (need(j, 2, 1)) break; e_div(j, 0, 0, 1); break;
        case 0x71: if (need(j, 2, 1)) break; e_bin(j, 0, 0x21); break; /* and */
        case 0x72: if (need(j, 2, 1)) break; e_bin(j, 0, 0x09); break; /* or */
        case 0x73: if (need(j, 2, 1)) break; e_bin(j, 0, 0x31); break; /* xor */
        case 0x74: if (need(j, 2, 1)) break; e_shift(j, 0, 4); break;  /* shl */
        case 0x75: if (need(j, 2, 1)) break; e_shift(j, 0, 7); break;  /* shr_s */
        case 0x76: if (need(j, 2, 1)) break; e_shift(j, 0, 5); break;  /* shr_u */
        case 0x77: if (need(j, 2, 1)) break; e_shift(j, 0, 0); break;  /* rotl */
        case 0x78: if (need(j, 2, 1)) break; e_shift(j, 0, 1); break;  /* rotr */

        /* i64 arithmetic */
        case 0x7c: if (need(j, 2, 1)) break; e_bin(j, 1, 0x01); break;
        case 0x7d: if (need(j, 2, 1)) break; e_bin(j, 1, 0x29); break;
        case 0x7e: if (need(j, 2, 1)) break; e_mul(j, 1); break;
        case 0x7f: if (need(j, 2, 1)) break; e_div(j, 1, 1, 0); break;
        case 0x80: if (need(j, 2, 1)) break; e_div(j, 1, 0, 0); break;
        case 0x81: if (need(j, 2, 1)) break; e_div(j, 1, 1, 1); break;
        case 0x82: if (need(j, 2, 1)) break; e_div(j, 1, 0, 1); break;
        case 0x83: if (need(j, 2, 1)) break; e_bin(j, 1, 0x21); break;
        case 0x84: if (need(j, 2, 1)) break; e_bin(j, 1, 0x09); break;
        case 0x85: if (need(j, 2, 1)) break; e_bin(j, 1, 0x31); break;
        case 0x86: if (need(j, 2, 1)) break; e_shift(j, 1, 4); break;
        case 0x87: if (need(j, 2, 1)) break; e_shift(j, 1, 7); break;
        case 0x88: if (need(j, 2, 1)) break; e_shift(j, 1, 5); break;
        case 0x89: if (need(j, 2, 1)) break; e_shift(j, 1, 0); break;
        case 0x8a: if (need(j, 2, 1)) break; e_shift(j, 1, 1); break;

        /* conversions */
        case 0xa7: /* i32.wrap_i64 */
            if (j->h < 1) {
                jfail(j, "stack underflow");
                break;
            }
            e_pop(j, RAX);
            x_mov_eax_eax(b);
            e_push(j, RAX);
            break;
        case 0xac: /* i64.extend_i32_s */
            if (j->h < 1) {
                jfail(j, "stack underflow");
                break;
            }
            e_pop(j, RAX);
            x_movsxd_rax_eax(b);
            e_push(j, RAX);
            break;
        case 0xad: /* i64.extend_i32_u */
            if (j->h < 1) {
                jfail(j, "stack underflow");
                break;
            }
            e_pop(j, RAX);
            x_mov_eax_eax(b);
            e_push(j, RAX);
            break;
        default:
            snprintf(j->err, sizeof(j->err), "unsupported opcode 0x%02x", op);
            j->failed = 1;
            break;
        }
        /* Every stack-changing case above adjusts j->h. */
        if (!j->failed && j->h < 0) {
            jfail(j, "operand stack underflow");
        } else if (!j->failed && j->h > MAX_OPERAND_DEPTH) {
            jfail(j, "operand stack too deep");
        }
    }

    for (int i = 0; i < nframes; i++) free(frames[i].patches);
    if (j->failed) return -1;
    if (!closed) {
        jfail(j, "function body is missing its final end");
        return -1;
    }
    if (j->x.err) {
        jfail(j, "out of memory in code buffer");
        return -1;
    }
    /* Patch all returns and branches to the function end, then emit the epilogue. */
    for (int k = 0; k < frames[0].np; k++) {
        x_patch_rel32(b, frames[0].patches[k], b->len);
    }
    free(frames[0].patches);
    frames[0].patches = NULL;
    emit_epilogue(j);
    /* If the compiler hit a failure while emitting, drop the code. */
    if (j->x.err) {
        jfail(j, "out of memory in code buffer");
        return -1;
    }
    return 0;
}

int wasm_compile_function(wasm_ctx_t *ctx, size_t func_idx, void **out_code, size_t *out_size) {
    *out_code = NULL;
    *out_size = 0;
    if (!ctx || func_idx >= ctx->nfuncs) return -1;
    const wasm_func_t *f = &ctx->funcs[func_idx];
    jit_t j;
    memset(&j, 0, sizeof(j));
    xb_init(&j.x);
    j.ctx = ctx;
    j.code = f->code;
    j.len = f->code_len;
    j.nparams = f->nparams;
    j.nresults = f->nresults;
    j.total_locals = f->total_locals;
    if (compile_body(&j) != 0) {
        wasm_set_error(ctx, "function %zu: %s", func_idx, j.err[0] ? j.err : "compile failed");
        xb_free(&j.x);
        return -1;
    }
    if (j.x.len == 0 || j.x.len > (16u << 20)) {
        wasm_set_error(ctx, "function %zu: invalid generated code size", func_idx);
        xb_free(&j.x);
        return -1;
    }
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) page = 4096;
    size_t map_size = (j.x.len + (size_t)page - 1) & ~((size_t)page - 1);
    void *mem = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) {
        wasm_set_error(ctx, "function %zu: mmap failed", func_idx);
        xb_free(&j.x);
        return -1;
    }
    memcpy(mem, j.x.code, j.x.len);
    if (mprotect(mem, map_size, PROT_READ | PROT_EXEC) != 0) {
        wasm_set_error(ctx, "function %zu: mprotect failed", func_idx);
        munmap(mem, map_size);
        xb_free(&j.x);
        return -1;
    }
    xb_free(&j.x);
    *out_code = mem;
    *out_size = map_size;
    return 0;
}
