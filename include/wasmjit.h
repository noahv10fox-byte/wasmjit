#ifndef WASMJIT_H
#define WASMJIT_H

#include <stddef.h>
#include <stdint.h>

#define WASM_MAX_ARGS 8
#define WASM_TRAP_NONE 0
#define WASM_TRAP_UNREACHABLE 1
#define WASM_TRAP_DIV_ZERO 2
#define WASM_TRAP_OOB 3
#define WASM_TRAP_STACK 4
#define WASM_TRAP_CALL_DEPTH 5
#define WASM_TRAP_INT_OVERFLOW 6
#define WASM_TRAP_INVALID 7

typedef struct wasm_ctx wasm_ctx_t;
typedef struct wasm_instance wasm_instance_t;

/* Load and validate a module from a file or a memory buffer. */
wasm_ctx_t *wasm_load(const char *path);
wasm_ctx_t *wasm_load_memory(const void *data, size_t len);
void wasm_free(wasm_ctx_t *ctx);

/* Compile all defined functions to native x86-64 code. */
int wasm_jit(wasm_ctx_t *ctx);

/* Create an isolated instance: linear memory, globals and value stack. */
wasm_instance_t *wasm_instantiate(wasm_ctx_t *ctx);
void wasm_instance_free(wasm_instance_t *inst);

/* Call an exported function (or function index when name is numeric).
 * Returns 0 on success, -1 on lookup/argument error, -trap on a wasm trap. */
int wasm_call(wasm_instance_t *inst, const char *name, const uint64_t *args, size_t nargs,
              uint64_t *results, size_t nresults);
int wasm_call_index(wasm_instance_t *inst, uint32_t func_index, const uint64_t *args,
                    size_t nargs, uint64_t *results, size_t nresults);

const char *wasm_last_error(const wasm_ctx_t *ctx);
const char *wasm_trap_name(int trap);
int32_t wasm_export_index(const wasm_ctx_t *ctx, const char *name);

/* Legacy helpers. */
int wasm_run(wasm_ctx_t *ctx, const char *func, int32_t *result);
void *wasm_memory(wasm_instance_t *inst, size_t *size);

/* Introspection for tools, tests and the CLI. */
size_t wasm_num_functions(const wasm_ctx_t *ctx);
size_t wasm_num_imports(const wasm_ctx_t *ctx);
size_t wasm_num_exports(const wasm_ctx_t *ctx);
size_t wasm_num_globals(const wasm_ctx_t *ctx);
const char *wasm_export_name(const wasm_ctx_t *ctx, size_t i);
uint32_t wasm_export_func(const wasm_ctx_t *ctx, size_t i);
int wasm_func_signature(const wasm_ctx_t *ctx, uint32_t func_index, int *nparams, int *nresults);
size_t wasm_code_size(const wasm_ctx_t *ctx);

#endif
