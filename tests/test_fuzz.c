#define _GNU_SOURCE
/* Mutation fuzzer for the module parser, JIT compiler and runtime.
 * Seeds are valid modules; every iteration mutates bytes and runs the result.
 * Run under ASan/UBSan: make ASAN=1 fuzz */
#include "test_modules.h"
#include "wasmjit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng_state = 0x13198a2e03707344ull;
static uint64_t rnd(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static void mutate(uint8_t *buf, size_t len) {
    int rounds = 1 + (int)(rnd() % 5);
    for (int r = 0; r < rounds; r++) {
        switch (rnd() % 5) {
        case 0:
            if (len) buf[rnd() % len] ^= (uint8_t)(1u << (rnd() % 8));
            break;
        case 1:
            if (len) buf[rnd() % len] = (uint8_t)rnd();
            break;
        case 2:
            if (len >= 2) {
                size_t p = rnd() % (len - 1);
                buf[p] = (uint8_t)rnd();
                buf[p + 1] = (uint8_t)rnd();
            }
            break;
        case 3:
            if (len) buf[len - 1 - (rnd() % len)] = 0x0B;
            break;
        default:
            if (len) buf[rnd() % len] = 0x7F;
            break;
        }
    }
}

int main(void) {
    const char *env = getenv("FUZZ_ITERS");
    int iters = env ? atoi(env) : 400;
    if (iters < 1) iters = 1;

    void (*builders[])(wbuf_t *) = {mb_add,   mb_fib,     mb_fact, mb_mem,     mb_import,
                                    mb_i64,   mb_globals, mb_traps, mb_control, mb_calls};
    const size_t nb = sizeof(builders) / sizeof(builders[0]);
    int loaded = 0, jitted = 0, ran = 0;

    for (int it = 0; it < iters; it++) {
        wbuf_t seed;
        builders[(size_t)(rnd() % nb)](&seed);
        uint8_t *buf = malloc(seed.len);
        if (!buf) return 1;
        memcpy(buf, seed.p, seed.len);
        size_t len = seed.len;
        if (rnd() % 5 == 0) {
            len = rnd() % (seed.len + 1);
        } else {
            mutate(buf, len);
        }
        wasm_ctx_t *ctx = wasm_load_memory(buf, len);
        if (ctx) {
            loaded++;
            if (wasm_jit(ctx) == 0) {
                jitted++;
                wasm_instance_t *inst = wasm_instantiate(ctx);
                if (inst) {
                    for (size_t e = 0; e < wasm_num_exports(ctx) && e < 4; e++) {
                        if (wasm_export_name(ctx, e) == NULL) continue;
                        uint64_t args[2] = {(uint64_t)rnd(), (uint64_t)rnd()};
                        uint64_t res = 0;
                        if (wasm_call(inst, wasm_export_name(ctx, e), args, 2, &res, 1) == 0)
                            ran++;
                    }
                    wasm_instance_free(inst);
                }
            }
            wasm_free(ctx);
        }
        free(buf);
        wb_free(&seed);
    }
    printf("wasmjit fuzz passed: %d iterations, %d loaded, %d jitted, %d calls\n", iters, loaded,
           jitted, ran);
    return 0;
}
