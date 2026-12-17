#define _GNU_SOURCE
#include "wasm_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static char g_last_error[256] = "";

void wasm_free(wasm_ctx_t *ctx) {
    if (!ctx) return;
    for (size_t i = 0; i < ctx->ntypes; i++) {
        /* types are plain structs */
    }
    free(ctx->types);
    for (size_t i = 0; i < ctx->nimports; i++) {
        free(ctx->imports[i].module);
        free(ctx->imports[i].name);
    }
    free(ctx->imports);
    for (size_t i = 0; i < ctx->nfuncs; i++) {
        if (ctx->funcs[i].compiled) {
            size_t sz = ctx->funcs[i].compiled_size;
            if (sz) munmap(ctx->funcs[i].compiled, sz);
        }
    }
    free(ctx->funcs);
    free(ctx->globals);
    for (size_t i = 0; i < ctx->nexports; i++) free(ctx->exports[i].name);
    free(ctx->exports);
    free(ctx->datas);
    if (ctx->owns_file) free(ctx->file);
    free(ctx);
}

const char *wasm_last_error(const wasm_ctx_t *ctx) {
    if (!ctx) return g_last_error[0] ? g_last_error : "no context";
    return ctx->error[0] ? ctx->error : "no error";
}

wasm_ctx_t *wasm_load_memory(const void *data, size_t len) {
    if (!data || len < 8) return NULL;
    wasm_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    ctx->file = malloc(len);
    if (!ctx->file) {
        free(ctx);
        return NULL;
    }
    memcpy(ctx->file, data, len);
    ctx->file_size = len;
    ctx->owns_file = 1;
    if (wasm_parse_module(ctx) != 0) {
        snprintf(g_last_error, sizeof(g_last_error), "%s", wasm_last_error(ctx));
        wasm_free(ctx);
        return NULL;
    }
    return ctx;
}

wasm_ctx_t *wasm_load(const char *path) {
    if (!path) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0 || sz > (64 << 20)) {
        fclose(f);
        return NULL;
    }
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)sz ? (size_t)sz : 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (n != (size_t)sz) {
        free(buf);
        return NULL;
    }
    wasm_ctx_t *ctx = wasm_load_memory(buf, n);
    free(buf);
    return ctx;
}

int wasm_jit(wasm_ctx_t *ctx) {
    if (!ctx) return -1;
    if (ctx->jit_done) return 0;
    for (size_t i = 0; i < ctx->nfuncs; i++) {
        void *code = NULL;
        size_t size = 0;
        if (wasm_compile_function(ctx, i, &code, &size) != 0) {
            if (ctx->error[0] == 0) wasm_set_error(ctx, "function %zu: compile failed", i);
            return -1;
        }
        ctx->funcs[i].compiled = code;
        ctx->funcs[i].compiled_size = size;
        memcpy(&ctx->funcs[i].compiled_fn, &code, sizeof code);
    }
    ctx->jit_done = 1;
    return 0;
}

wasm_instance_t *wasm_instantiate(wasm_ctx_t *ctx) {
    if (!ctx) return NULL;
    if (!ctx->jit_done && wasm_jit(ctx) != 0) return NULL;
    wasm_instance_t *inst = calloc(1, sizeof(*inst));
    if (!inst) return NULL;
    inst->mod = ctx;
    wasm_vm_t *vm = &inst->vm;
    vm->out = stdout;
    if (ctx->has_memory) {
        vm->mem_pages = ctx->mem_min_pages;
        vm->mem_size = ctx->mem_min_pages * 65536ull;
        vm->mem_max_pages = ctx->mem_max_pages;
        vm->mem = calloc(vm->mem_size ? (size_t)vm->mem_size : 1, 1);
        if (!vm->mem) {
            free(inst);
            return NULL;
        }
    }
    if (ctx->nglobals > 0) {
        inst->globals_mem = calloc(ctx->nglobals, sizeof(uint64_t));
        if (!inst->globals_mem) {
            free(vm->mem);
            free(inst);
            return NULL;
        }
        vm->globals = (int64_t *)inst->globals_mem;
        for (size_t i = 0; i < ctx->nglobals; i++) vm->globals[i] = ctx->globals[i].init;
    } else {
        vm->globals = &inst->dummy_global;
    }
    size_t total = ctx->nimports + ctx->nfuncs;
    inst->funcs = calloc(total ? total : 1, sizeof(*inst->funcs));
    if (!inst->funcs) {
        free(inst->globals_mem);
        free(vm->mem);
        free(inst);
        return NULL;
    }
    for (size_t i = 0; i < ctx->nimports; i++) inst->funcs[i] = ctx->imports[i].host;
    for (size_t i = 0; i < ctx->nfuncs; i++)
        inst->funcs[ctx->nimports + i] = ctx->funcs[i].compiled_fn;
    vm->funcs = inst->funcs;
    for (size_t i = 0; i < ctx->ndatas; i++) {
        memcpy(vm->mem + ctx->datas[i].offset, ctx->datas[i].data, ctx->datas[i].len);
    }
    return inst;
}

void wasm_instance_free(wasm_instance_t *inst) {
    if (!inst) return;
    free(inst->vm.mem);
    free(inst->globals_mem);
    free(inst->funcs);
    free(inst);
}

static const wasm_functype_t *func_type(const wasm_ctx_t *ctx, uint32_t idx, int *valid) {
    *valid = 0;
    if (idx < ctx->nimports) {
        uint32_t ti = ctx->imports[idx].typeidx;
        if (ti < ctx->ntypes) {
            *valid = 1;
            return &ctx->types[ti];
        }
        return NULL;
    }
    size_t fi = (size_t)(idx - ctx->nimports);
    if (fi < ctx->nfuncs) {
        uint32_t ti = ctx->funcs[fi].typeidx;
        if (ti < ctx->ntypes) {
            *valid = 1;
            return &ctx->types[ti];
        }
    }
    return NULL;
}

int wasm_call_index(wasm_instance_t *inst, uint32_t func_index, const uint64_t *args,
                    size_t nargs, uint64_t *results, size_t nresults) {
    if (!inst) return -1;
    const wasm_ctx_t *ctx = inst->mod;
    int valid = 0;
    const wasm_functype_t *ft = func_type(ctx, func_index, &valid);
    if (!valid) return -1;
    if (nargs != ft->nparams || nresults != ft->nresults) return -1;
    if (nargs > WASM_MAX_ARGS || nresults > 1) return -1;
    wasm_vm_t *vm = &inst->vm;
    for (size_t i = 0; i < nargs; i++) {
        uint64_t a = args ? args[i] : 0;
        if (ft->params[i] == WT_I32) a = (uint32_t)a;
        vm->stack[i] = a;
    }
    vm->sp = nargs;
    vm->fp = 0;
    vm->trap = 0;
    vm->call_depth = 0;
    if (func_index >= ctx->nimports + ctx->nfuncs) return -1;
    wasm_host_fn fn = inst->funcs[func_index];
    if (!fn) return -1;
    fn(vm);
    if (vm->trap != 0) {
        vm->sp = 0;
        return -vm->trap;
    }
    if (nresults > 0 && results) {
        uint64_t r = vm->sp > 0 ? vm->stack[vm->sp - 1] : 0;
        if (ft->results[0] == WT_I32) r = (uint32_t)r;
        results[0] = r;
    }
    vm->sp = 0;
    return 0;
}

int32_t wasm_export_index(const wasm_ctx_t *ctx, const char *name) {
    if (!ctx || !name) return -1;
    for (size_t i = 0; i < ctx->nexports; i++) {
        if (ctx->exports[i].kind == 0 && strcmp(ctx->exports[i].name, name) == 0)
            return (int32_t)ctx->exports[i].index;
    }
    /* Numeric function index fallback. */
    char *end = NULL;
    long v = strtol(name, &end, 10);
    if (end && *end == 0 && v >= 0 && (size_t)v < ctx->nimports + ctx->nfuncs) return (int32_t)v;
    return -1;
}

int wasm_call(wasm_instance_t *inst, const char *name, const uint64_t *args, size_t nargs,
              uint64_t *results, size_t nresults) {
    if (!inst || !name) return -1;
    int32_t idx = wasm_export_index(inst->mod, name);
    if (idx < 0) return -1;
    return wasm_call_index(inst, (uint32_t)idx, args, nargs, results, nresults);
}

int wasm_run(wasm_ctx_t *ctx, const char *func, int32_t *result) {
    if (!ctx) return -1;
    if (!ctx->jit_done && wasm_jit(ctx) != 0) return -1;
    wasm_instance_t *inst = wasm_instantiate(ctx);
    if (!inst) return -1;
    uint64_t res = 0;
    int r = wasm_call(inst, func, NULL, 0, &res, 1);
    if (r == 0 && result) *result = (int32_t)(uint32_t)res;
    wasm_instance_free(inst);
    return r == 0 ? 0 : -1;
}

void *wasm_memory(wasm_instance_t *inst, size_t *size) {
    if (!inst) {
        if (size) *size = 0;
        return NULL;
    }
    if (size) *size = (size_t)inst->vm.mem_size;
    return inst->vm.mem;
}

/* ---------- host imports ---------- */
void wasm_host_print(wasm_vm_t *vm) {
    uint64_t sp = vm->sp;
    if (sp < 1) {
        vm->trap = WASM_TRAP_INVALID;
        return;
    }
    int32_t v = (int32_t)(uint32_t)vm->stack[sp - 1];
    FILE *out = vm->out ? vm->out : stdout;
    fprintf(out, "%d\n", v);
    vm->stack[sp - 1] = (uint64_t)(int64_t)v;
    vm->sp = sp;
}

void wasm_host_mem_size(wasm_vm_t *vm) {
    uint64_t sp = vm->sp;
    if (sp >= WASM_STACK_CAP) {
        vm->trap = WASM_TRAP_STACK;
        return;
    }
    vm->stack[sp] = (uint32_t)(vm->mem_pages * 65536ull);
    vm->sp = sp + 1;
}

int wasm_mem_grow(wasm_vm_t *vm, uint32_t delta_pages) {
    uint64_t old = vm->mem_pages;
    uint64_t next = old + delta_pages;
    if (next > vm->mem_max_pages || next > WASM_MAX_PAGES) return -1;
    if (delta_pages == 0) return (int32_t)old;
    size_t new_size = (size_t)next * 65536u;
    uint8_t *nm = realloc(vm->mem, new_size);
    if (!nm) return -1;
    memset(nm + vm->mem_size, 0, new_size - (size_t)vm->mem_size);
    vm->mem = nm;
    vm->mem_size = new_size;
    vm->mem_pages = next;
    return (int32_t)old;
}

/* ---------- introspection ---------- */
size_t wasm_num_functions(const wasm_ctx_t *ctx) {
    return ctx ? ctx->nfuncs : 0;
}
size_t wasm_num_imports(const wasm_ctx_t *ctx) {
    return ctx ? ctx->nimports : 0;
}
size_t wasm_num_exports(const wasm_ctx_t *ctx) {
    return ctx ? ctx->nexports : 0;
}
size_t wasm_num_globals(const wasm_ctx_t *ctx) {
    return ctx ? ctx->nglobals : 0;
}
const char *wasm_export_name(const wasm_ctx_t *ctx, size_t i) {
    if (!ctx || i >= ctx->nexports) return NULL;
    return ctx->exports[i].name;
}
uint32_t wasm_export_func(const wasm_ctx_t *ctx, size_t i) {
    if (!ctx || i >= ctx->nexports) return 0;
    return ctx->exports[i].index;
}
int wasm_func_signature(const wasm_ctx_t *ctx, uint32_t func_index, int *nparams, int *nresults) {
    if (!ctx) return -1;
    int valid = 0;
    const wasm_functype_t *ft = func_type(ctx, func_index, &valid);
    if (!valid) return -1;
    if (nparams) *nparams = ft->nparams;
    if (nresults) *nresults = ft->nresults;
    return 0;
}
size_t wasm_code_size(const wasm_ctx_t *ctx) {
    if (!ctx) return 0;
    size_t total = 0;
    for (size_t i = 0; i < ctx->nfuncs; i++) total += ctx->funcs[i].compiled_size;
    return total;
}

const char *wasm_trap_name(int trap) {
    switch (trap) {
    case WASM_TRAP_NONE: return "none";
    case WASM_TRAP_UNREACHABLE: return "unreachable";
    case WASM_TRAP_DIV_ZERO: return "integer divide by zero";
    case WASM_TRAP_OOB: return "out of bounds memory access";
    case WASM_TRAP_STACK: return "value stack exhausted";
    case WASM_TRAP_CALL_DEPTH: return "call stack exhausted";
    case WASM_TRAP_INT_OVERFLOW: return "integer overflow";
    case WASM_TRAP_INVALID: return "invalid operation";
    default: return "unknown trap";
    }
}
