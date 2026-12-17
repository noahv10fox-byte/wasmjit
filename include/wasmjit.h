#ifndef WASMJIT_H
#define WASMJIT_H
#include <stddef.h>
#include <stdint.h>

typedef struct wasm_ctx wasm_ctx_t;

wasm_ctx_t *wasm_load(const char *path);
void wasm_free(wasm_ctx_t *ctx);
int wasm_jit(wasm_ctx_t *ctx);
int wasm_run(wasm_ctx_t *ctx, const char *func, int32_t *result);
void *wasm_memory(wasm_ctx_t *ctx, size_t *size);

#endif
