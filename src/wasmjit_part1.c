#define _GNU_SOURCE
#include "wasmjit.h"

#include <elf.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---------- context ---------- */
typedef struct {
    int32_t *stack;
    size_t sp, cap;
    int32_t *locals;
    size_t local_count;
    unsigned char *memory;
    size_t mem_size;
    int32_t **saved_locals;
    size_t *saved_counts;
    size_t call_depth, call_cap;
} ctx_t;

struct wasm_ctx {
    unsigned char *file;
    size_t file_size;
    /* types */
    size_t ntypes;
    uint32_t *type_params;
    uint32_t *type_results;
    /* functions */
    size_t nfuncs;
    uint32_t *func_type;
    /* code */
    unsigned char **func_code;
    size_t *func_code_size;
    size_t *func_locals; /* total locals */
    size_t *func_params;
    size_t *func_results;
    /* compiled */
    void **compiled;
    /* memory */
    size_t mem_pages;
    /* exports */
    size_t nexports;
    char **export_names;
    uint32_t *export_func;
};

static void ctx_ensure_stack(ctx_t *c){
    if(c->sp < c->cap) return;
    c->cap = c->cap? c->cap*2 : 1024;
    c->stack = realloc(c->stack, c->cap*sizeof(int32_t));
}
static void push(ctx_t *c, int32_t v){ ctx_ensure_stack(c); c->stack[c->sp++]=v; }
static int32_t pop(ctx_t *c){ if(c->sp==0) return 0; return c->stack[--c->sp]; }

/* helpers */
static void h_push_const(ctx_t *c, int32_t v){ push(c,v); }
static void h_local_get(ctx_t *c, int32_t idx){ int32_t v=0; if((size_t)idx < c->local_count) v=c->locals[idx]; push(c,v); }
static void h_local_set(ctx_t *c, int32_t idx){ int32_t v=pop(c); if((size_t)idx < c->local_count) c->locals[idx]=v; }
static void h_local_tee(ctx_t *c, int32_t idx){ if(c->sp>0){ int32_t v=c->stack[c->sp-1]; if((size_t)idx < c->local_count) c->locals[idx]=v; } }
static void h_add(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a+b); }
static void h_sub(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a-b); }
static void h_mul(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a*b); }
static void h_divs(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c, b? a/b : 0); }
static void h_rems(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c, b? a%b : 0); }
static void h_and(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a&b); }
static void h_or(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a|b); }
static void h_xor(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a^b); }
static void h_shl(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a<< (b&31)); }
static void h_shr(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a>> (b&31)); }
static void h_eqz(ctx_t*c){ int32_t a=pop(c); push(c,a==0); }
static void h_eq(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a==b); }
static void h_ne(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a!=b); }
static void h_lt(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a<b); }
static void h_gt(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a>b); }
static void h_le(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a<=b); }
