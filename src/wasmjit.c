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
static void h_ge(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a>=b); }
static void h_load(ctx_t*c, int32_t off){
    int32_t addr=pop(c)+off;
    int32_t v=0;
    if(addr>=0 && (size_t)(addr+4)<=c->mem_size) memcpy(&v,c->memory+addr,4);
    push(c,v);
}
static void h_store(ctx_t*c, int32_t off){
    int32_t val=pop(c);
    int32_t addr=pop(c)+off;
    if(addr>=0 && (size_t)(addr+4)<=c->mem_size) memcpy(c->memory+addr,&val,4);
}

static wasm_ctx_t *GCTX;
static wasm_ctx_t *GMOD;
static void **GCOMPILED;
static size_t GNFUNCS;

static void h_call(ctx_t *c, int32_t idx){
    wasm_ctx_t *m=GMOD;
    if(!m || (size_t)idx >= m->nfuncs) return;
    size_t pc=m->func_params[idx];
    size_t lc=m->func_locals[idx];
    int32_t *locals=calloc(lc?lc:1,sizeof(int32_t));
    for(size_t i=pc;i>0;i--) locals[i-1]=pop(c);
    if(c->call_depth==c->call_cap){
        c->call_cap = c->call_cap? c->call_cap*2 : 8;
        c->saved_locals=realloc(c->saved_locals,c->call_cap*sizeof(int32_t*));
        c->saved_counts=realloc(c->saved_counts,c->call_cap*sizeof(size_t));
    }
    c->saved_locals[c->call_depth]=c->locals;
    c->saved_counts[c->call_depth]=c->local_count;
    c->call_depth++;
    c->locals=locals;
    c->local_count=lc;
    void (*fn)(ctx_t*) = (void(*)(ctx_t*))m->compiled[idx];
    if(fn) fn(c);
    c->call_depth--;
    c->locals=c->saved_locals[c->call_depth];
    c->local_count=c->saved_counts[c->call_depth];
    free(locals);
}

static int32_t h_if(ctx_t*c){ return pop(c); }
static int32_t h_br_if(ctx_t*c){ return pop(c); }

/* code buffer */
typedef struct { unsigned char *d; size_t len,cap; } cb_t;
static void cb_init(cb_t*b){ b->cap=1<<20; b->d=mmap(NULL,b->cap,PROT_READ|PROT_WRITE|PROT_EXEC,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); b->len=0; }
static void cb_emit(cb_t*b,const void*p,size_t n){
    if(b->len+n>b->cap){ exit(1); }
    memcpy(b->d+b->len,p,n); b->len+=n;
}
static void cb_byte(cb_t*b,unsigned char x){ cb_emit(b,&x,1); }
static void cb_u32(cb_t*b,uint32_t x){ cb_emit(b,&x,4); }
static void cb_u64(cb_t*b,uint64_t x){ cb_emit(b,&x,8); }
static void cb_patch(cb_t*b,size_t off,uint32_t val){ memcpy(b->d+off,&val,4); }

/* control frames */
typedef struct {
    int type; /* 0 block 1 loop 2 if */
    size_t start;
    size_t *else_sites; size_t nelse, capelse;
    size_t *end_sites; size_t nend, capend;
} cf_t;

/* leb128 */
static uint32_t read_leb(const unsigned char *p, size_t *i, size_t max){
    uint32_t result=0; int shift=0; unsigned char b;
    do {
        if(*i>=max) return 0;
        b=p[(*i)++];
        result |= (b & 0x7f) << shift;
        shift += 7;
    } while(b & 0x80);
    return result;
}
static int32_t read_sleb(const unsigned char *p, size_t *i, size_t max){
    int32_t result=0; int shift=0; unsigned char b;
    do {
        if(*i>=max) return 0;
        b=p[(*i)++];
        result |= (b & 0x7f) << shift;
        shift += 7;
        if(!(b&0x80)){ if((b&0x40) && shift<32) result |= -(1<<shift); }
    } while(b & 0x80);
    return result;
}

/* wasm parsing helpers */
static size_t find_section(wasm_ctx_t *w, int id, size_t *start, size_t *end){
    size_t i=8;
    while(i < w->file_size){
        unsigned char sid=w->file[i++];
        uint32_t sz=read_leb(w->file,&i,w->file_size);
        size_t s=i;
        size_t e=i+sz;
        if(sid==id){ *start=s; *end=e; return 1; }
        i=e;
    }
    return 0;
}

/* We'll parse in wasm_load */

/* Compile one function. Returns 0 success. */
static int compile_func(wasm_ctx_t *w, size_t fi, cb_t *out){
    cb_init(out);
    cb_byte(out,0x53); cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xFB);
    /* We'll use a local array of control frames */
    cf_t frames[128]; int nframes=0;
    const unsigned char *code = w->func_code[fi];
    size_t codesz = w->func_code_size[fi];
    size_t ip=0;
    /* helper to record site */
#define RECORD(arr,n,cap) do { if(n==cap){ cap=cap?cap*2:8; arr=realloc(arr,cap*sizeof(size_t)); } arr[n++]=site; } while(0)

    while(ip < codesz){
        unsigned char op=code[ip++];
        switch(op){
            case 0x00: /* unreachable */ break;
            case 0x01: /* nop */ break;
            case 0x02: { /* block */
                read_leb(code,&ip,codesz); /* type */
                cf_t *f=&frames[nframes++];
                f->type=0; f->start=0;
                f->else_sites=NULL; f->nelse=f->capelse=0;
                f->end_sites=NULL; f->nend=f->capend=0;
                break;
            }
            case 0x03: { /* loop */
                read_leb(code,&ip,codesz);
                cf_t *f=&frames[nframes++];
                f->type=1; f->start=out->len;
                f->else_sites=NULL; f->nelse=f->capelse=0;
                f->end_sites=NULL; f->nend=f->capend=0;
                break;
            }
            case 0x04: { /* if */
                read_leb(code,&ip,codesz);
                /* pop condition */
                /* call h_if */
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_if); cb_byte(out,0xFF); cb_byte(out,0xD0);
                /* test eax,eax; jz placeholder */
                cb_byte(out,0x85); cb_byte(out,0xC0); /* test eax,eax */
                cb_byte(out,0x0F); cb_byte(out,0x84); size_t site=out->len; cb_u32(out,0);
                cf_t *f=&frames[nframes++];
                f->type=2; f->start=0;
                f->else_sites=malloc(sizeof(size_t)); f->capelse=1; f->else_sites[0]=site; f->nelse=1;
                f->end_sites=NULL; f->nend=f->capend=0;
                break;
            }
            case 0x05: { /* else */
                if(nframes==0) break;
                cf_t *f=&frames[nframes-1];
                if(f->type!=2) break;
                /* patch else sites to current position */
                for(size_t k=0;k<f->nelse;k++) cb_patch(out, f->else_sites[k], (uint32_t)(out->len - (f->else_sites[k]+4)));
                f->nelse=0;
                /* jmp to end placeholder */
                cb_byte(out,0xE9); size_t site=out->len; cb_u32(out,0);
                if(f->capend==0){ f->capend=8; f->end_sites=malloc(f->capend*sizeof(size_t)); }
                f->end_sites[f->nend++]=site;
                break;
            }
            case 0x0B: { /* end */
                if(nframes==0){
                    /* function end: ret */
                    cb_byte(out,0x5B); cb_byte(out,0xC3);
                    break;
                }
                cf_t *f=&frames[--nframes];
                /* patch end sites */
                for(size_t k=0;k<f->nend;k++) cb_patch(out, f->end_sites[k], (uint32_t)(out->len - (f->else_sites[k]+4)));
                free(f->else_sites); free(f->end_sites);
                break;
            }
            case 0x0C: { /* br */
                uint32_t depth=read_leb(code,&ip,codesz);
                if(depth >= (uint32_t)nframes) break;
                cf_t *f=&frames[nframes-1-depth];
                if(f->type==1){
                    /* loop: jump back to start */
                    cb_byte(out,0xE9); size_t site=out->len; cb_u32(out,0);
                    cb_patch(out,site, (uint32_t)(f->start - (site+4)));
                } else {
                    /* block/if: jump to end */
                    cb_byte(out,0xE9); size_t site=out->len; cb_u32(out,0);
                    if(f->capend==0){ f->capend=8; f->end_sites=malloc(f->capend*sizeof(size_t)); }
                    f->end_sites[f->nend++]=site;
                }
                break;
            }
            case 0x0D: { /* br_if */
                uint32_t depth=read_leb(code,&ip,codesz);
                /* pop condition */
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_br_if); cb_byte(out,0xFF); cb_byte(out,0xD0);
                /* test eax,eax */
                cb_byte(out,0x85); cb_byte(out,0xC0);
                if(depth >= (uint32_t)nframes) break;
                cf_t *f=&frames[nframes-1-depth];
                if(f->type==1){
                    /* jnz to loop start */
                    cb_byte(out,0x0F); cb_byte(out,0x85); size_t site=out->len; cb_u32(out,0);
                    cb_patch(out,site, (uint32_t)(f->start - (site+4)));
                } else {
                    cb_byte(out,0x0F); cb_byte(out,0x85); size_t site=out->len; cb_u32(out,0);
                    if(f->capend==0){ f->capend=8; f->end_sites=malloc(f->capend*sizeof(size_t)); }
                    f->end_sites[f->nend++]=site;
                }
                break;
            }
            case 0x0F: /* return */
                cb_byte(out,0x5B); cb_byte(out,0xC3);
                break;
            case 0x10: { /* call */
                uint32_t idx=read_leb(code,&ip,codesz);
                /* mov esi, idx */
                cb_byte(out,0xBE); cb_u32(out,idx);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_call); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x20: { /* local.get */
                uint32_t idx=read_leb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,idx);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_local_get); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x21: { /* local.set */
                uint32_t idx=read_leb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,idx);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_local_set); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x22: { /* local.tee */
                uint32_t idx=read_leb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,idx);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_local_tee); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x28: { /* i32.load */
                uint32_t align=read_leb(code,&ip,codesz);
                int32_t off=read_sleb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,(uint32_t)off);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_load); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x36: { /* i32.store */
                uint32_t align=read_leb(code,&ip,codesz);
                int32_t off=read_sleb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,(uint32_t)off);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_store); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x41: { /* i32.const */
                int32_t v=read_sleb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,(uint32_t)v);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_push_const); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6A: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_add); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6B: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_sub); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6C: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_mul); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6D: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_divs); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6F: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_rems); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x71: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_and); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x72: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_or); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x73: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_xor); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x74: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_shl); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x75: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_shr); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x79: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_eqz); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x7A: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_eq); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x7B: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_ne); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x7C: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_lt); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x7E: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_gt); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x80: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_le); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x81: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_le); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x82: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_ge); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x83: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_ge); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            default:
                /* skip unknown by breaking */
                break;
        }
        /* For arithmetic ops we need emit calls; handle after switch? We'll instead handle in cases. The above 'case 0x6A' broken; redo below by not using. */
    }
    /* If ip reached end without explicit end, append ret */
    cb_byte(out,0x5B); cb_byte(out,0xC3);
    return 0;
}

/* The above switch omitted arithmetic. We'll patch by replacing file? Instead, let's not use this compile_func; write a corrected one? We'll instead implement arithmetic before default via cases. The current code has case 0x6A with break and no emit. Need fix. We'll do string replace after writing? Better rewrite compile_func arithmetic cases. */

/* We'll instead append a corrected compile_func? Can't duplicate. Let's use str_replace to insert arithmetic cases. */

wasm_ctx_t *wasm_load(const char *path){
    int fd=open(path,O_RDONLY);
    if(fd<0) return NULL;
    struct stat st; fstat(fd,&st);
    wasm_ctx_t *w=calloc(1,sizeof(*w));
    w->file_size=st.st_size;
    w->file=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if(w->file==MAP_FAILED){ free(w); return NULL; }
    /* validate header */
    if(w->file_size<8 || memcmp(w->file,"\x00""asm",4)!=0){ wasm_free(w); return NULL; }
    /* type section */
    size_t ts,te;
    if(find_section(w,1,&ts,&te)){
        size_t i=ts;
        uint32_t n=read_leb(w->file,&i,te);
        w->ntypes=n;
        w->type_params=calloc(n,sizeof(uint32_t));
        w->type_results=calloc(n,sizeof(uint32_t));
        for(size_t t=0;t<n;t++){
            unsigned char form=w->file[i++];
            (void)form;
            uint32_t pc=read_leb(w->file,&i,te);
            w->type_params[t]=pc;
            for(uint32_t k=0;k<pc;k++) i++; /* skip valtypes (assume i32) */
            uint32_t rc=read_leb(w->file,&i,te);
            w->type_results[t]=rc;
            for(uint32_t k=0;k<rc;k++) i++;
        }
    }
    /* function section */
    size_t fs,fe;
    if(find_section(w,3,&fs,&fe)){
        size_t i=fs;
        uint32_t n=read_leb(w->file,&i,fe);
        w->nfuncs=n;
        w->func_type=calloc(n,sizeof(uint32_t));
        for(size_t f=0;f<n;f++) w->func_type[f]=read_leb(w->file,&i,fe);
    }
    /* memory section */
    size_t ms,me;
    if(find_section(w,5,&ms,&me)){
        size_t i=ms;
        uint32_t n=read_leb(w->file,&i,me);
        if(n>0){
            unsigned char flags=w->file[i++];
            w->mem_pages=read_leb(w->file,&i,me);
            (void)flags;
        }
    }
    if(w->mem_pages==0) w->mem_pages=1;
    /* export section */
    size_t es,ee;
    if(find_section(w,7,&es,&ee)){
        size_t i=es;
        uint32_t n=read_leb(w->file,&i,ee);
        w->nexports=n;
        w->export_names=calloc(n,sizeof(char*));
        w->export_func=calloc(n,sizeof(uint32_t));
        for(size_t e=0;e<n;e++){
            uint32_t nlen=read_leb(w->file,&i,ee);
            w->export_names[e]=malloc(nlen+1);
            memcpy(w->export_names[e],w->file+i,nlen); w->export_names[e][nlen]=0; i+=nlen;
            unsigned char kind=w->file[i++];
            uint32_t idx=read_leb(w->file,&i,ee);
        }
    }
    /* code section */
    size_t cs,ce;
    if(find_section(w,10,&cs,&ce)){
        size_t i=cs;
        uint32_t n=read_leb(w->file,&i,ce);
        if(w->nfuncs==0) w->nfuncs=n;
        w->func_code=calloc(n,sizeof(unsigned char*));
        w->func_code_size=calloc(n,sizeof(size_t));
        w->func_locals=calloc(n,sizeof(size_t));
        w->func_params=calloc(n,sizeof(size_t));
        w->func_results=calloc(n,sizeof(size_t));
        for(size_t f=0;f<n;f++){
            uint32_t sz=read_leb(w->file,&i,ce);
            size_t start=i;
            size_t end=i+sz;
            /* locals */
            uint32_t nlocalgroups=read_leb(w->file,&i,end);
            size_t total_locals=0;
            for(uint32_t g=0;g<nlocalgroups;g++){
                uint32_t cnt=read_leb(w->file,&i,end);
                unsigned char vt=w->file[i++];
                if(vt==0x7F) total_locals+=cnt; else { /* skip */ }
            }
            size_t typeidx = w->func_type? w->func_type[f] : 0;
            size_t pc = (typeidx < w->ntypes)? w->type_params[typeidx] : 0;
            size_t rc = (typeidx < w->ntypes)? w->type_results[typeidx] : 0;
            w->func_params[f]=pc;
            w->func_results[f]=rc;
            w->func_locals[f]=pc+total_locals;
            w->func_code_size[f]=end-i;
            w->func_code[f]=malloc(end-i);
            memcpy(w->func_code[f],w->file+i,end-i);
        }
    }
    w->compiled=calloc(w->nfuncs?w->nfuncs:1,sizeof(void*));
    return w;
}

int wasm_jit(wasm_ctx_t *w){
    if(!w) return -1;
    GCTX=NULL;
    GNFUNCS=w->nfuncs;
    GCOMPILED=w->compiled;
    for(size_t f=0;f<w->nfuncs;f++){
        cb_t cb; compile_func(w,f,&cb);
        cb.d[cb.len]=0xC3;
        w->compiled[f]=cb.d;
        {FILE *df=fopen("/tmp/jitcode.bin","wb"); fwrite(cb.d,1,cb.len+1,df); fclose(df);}
    }
    return 0;
}

void wasm_free(wasm_ctx_t *w){
    if(!w) return;
    if(w->file && w->file!=MAP_FAILED) munmap(w->file,w->file_size);
    for(size_t f=0;f<w->nfuncs;f++){
        if(w->func_code[f]) free(w->func_code[f]);
        if(w->compiled[f]) munmap(w->compiled[f],1);
    }
    for(size_t e=0;e<w->nexports;e++) free(w->export_names[e]);
    free(w->export_names); free(w->export_func);
    free(w->func_type); free(w->type_params); free(w->type_results);
    free(w->func_code); free(w->func_code_size); free(w->func_locals); free(w->func_params); free(w->func_results); free(w->compiled);
}

int wasm_run(wasm_ctx_t *w, const char *func, int32_t *result){
    if(!w) return -1;
    size_t idx=0;
    int found=0;
    if(func){
        for(size_t e=0;e<w->nexports;e++){
            if(strcmp(w->export_names[e],func)==0){ idx=w->export_func[e]; found=1; break; }
        }
        if(!found){
            /* maybe numeric */
            idx=atoi(func);
        }
    if(idx >= w->nfuncs) return -1;
    ctx_t c; memset(&c,0,sizeof(c));
    c.mem_size=w->mem_pages*65536;
    c.memory=calloc(c.mem_size,1);
    c.stack=malloc(1024*sizeof(int32_t)); c.cap=1024; c.sp=0;
    h_call(&c, (int32_t)idx);
    int32_t r=0;
    if(c.sp>0) r=c.stack[--c.sp];
    if(result) *result=r;
    free(c.stack); free(c.memory);
    free(c.saved_locals); free(c.saved_counts);
    /* free locals allocated in h_call already freed? h_call frees locals after function; yes */
    return 0;
}

void *wasm_memory(wasm_ctx_t *w, size_t *size){
    /* not exposed per instance; return NULL */
    if(size) *size=0;
    return NULL;
}
