#ifndef WASM_INTERNAL_H
#define WASM_INTERNAL_H

#include "wasmjit.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define WASM_STACK_CAP 65536u
#define WASM_MAX_LOCALS 512u
#define WASM_MAX_GLOBALS 256u
#define WASM_MAX_CALL_DEPTH 100
#define WASM_MAX_PAGES 256u

#define WT_I32 0x7Fu
#define WT_I64 0x7Eu

typedef struct wasm_functype {
    uint8_t nparams;
    uint8_t nresults;
    uint8_t params[WASM_MAX_ARGS];
    uint8_t results[2];
} wasm_functype_t;

typedef struct wasm_vm wasm_vm_t;
typedef void (*wasm_host_fn)(wasm_vm_t *vm);

typedef struct wasm_import {
    char *module;
    char *name;
    uint8_t typeidx;
    wasm_host_fn host;
} wasm_import_t;

typedef struct wasm_func {
    uint32_t typeidx;
    uint8_t nparams;
    uint8_t nresults;
    uint8_t total_locals;
    uint8_t local_types[WASM_MAX_LOCALS];
    const uint8_t *code;
    uint32_t code_len;
    void *compiled;
    size_t compiled_size;
    wasm_host_fn compiled_fn;
} wasm_func_t;

typedef struct wasm_global {
    uint8_t type;
    uint8_t mut;
    int64_t init;
} wasm_global_t;

typedef struct wasm_export {
    char *name;
    uint8_t kind;
    uint32_t index;
} wasm_export_t;

typedef struct wasm_data {
    uint32_t offset;
    uint32_t len;
    const uint8_t *data;
} wasm_data_t;

struct wasm_vm {
    uint64_t stack[WASM_STACK_CAP]; /* offset 0 */
    uint64_t sp;
    uint64_t fp;
    uint8_t *mem;
    uint64_t mem_size;
    uint64_t mem_pages;
    uint64_t mem_max_pages;
    int32_t trap;
    int32_t call_depth;
    int64_t *globals;
    wasm_host_fn *funcs;
    FILE *out;
};

struct wasm_ctx {
    uint8_t *file;
    size_t file_size;
    int owns_file;
    wasm_functype_t *types;
    size_t ntypes;
    wasm_import_t *imports;
    size_t nimports;
    wasm_func_t *funcs;
    size_t nfuncs;
    wasm_global_t *globals;
    size_t nglobals;
    wasm_export_t *exports;
    size_t nexports;
    wasm_data_t *datas;
    size_t ndatas;
    int has_memory;
    uint64_t mem_min_pages;
    uint64_t mem_max_pages;
    char error[256];
    int jit_done;
};

struct wasm_instance {
    wasm_ctx_t *mod;
    wasm_vm_t vm;
    uint64_t *globals_mem;
    int64_t dummy_global;
    wasm_host_fn *funcs;
};

/* module.c */
int wasm_parse_module(wasm_ctx_t *ctx);
void wasm_set_error(wasm_ctx_t *ctx, const char *fmt, ...);

/* leb.c */
int wasm_read_u32(const uint8_t *p, size_t len, size_t *pos, uint32_t *out);
int wasm_read_i32(const uint8_t *p, size_t len, size_t *pos, int32_t *out);
int wasm_read_i64(const uint8_t *p, size_t len, size_t *pos, int64_t *out);

/* jit.c */
int wasm_compile_function(wasm_ctx_t *ctx, size_t func_idx, void **out_code, size_t *out_size);

/* vm.c */
void wasm_host_print(wasm_vm_t *vm);
void wasm_host_mem_size(wasm_vm_t *vm);
int wasm_mem_grow(wasm_vm_t *vm, uint32_t delta_pages);

#endif
