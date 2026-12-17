#define _GNU_SOURCE
#include "wasmjit.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void usage(void) {
    fprintf(stderr,
            "usage: wasmjit run <module.wasm> [func] [args...]\n"
            "       wasmjit info <module.wasm>\n"
            "       wasmjit bench <module.wasm> <func> <iterations> [args...]\n");
}

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int parse_args(int argc, char **argv, uint64_t *args, size_t max, size_t *n) {
    *n = 0;
    for (int i = 0; i < argc; i++) {
        if (*n >= max) return -1;
        char *end = NULL;
        errno = 0;
        long long v = strtoll(argv[i], &end, 0);
        if (errno != 0 || !end || *end != 0) return -1;
        args[(*n)++] = (uint64_t)v;
    }
    return 0;
}

static int cmd_run(int argc, char **argv) {
    if (argc < 3) {
        usage();
        return 2;
    }
    wasm_ctx_t *ctx = wasm_load(argv[2]);
    if (!ctx) {
        fprintf(stderr, "load failed: cannot read or validate %s\n", argv[2]);
        return 1;
    }
    if (wasm_jit(ctx) != 0) {
        fprintf(stderr, "jit failed: %s\n", wasm_last_error(ctx));
        wasm_free(ctx);
        return 1;
    }
    wasm_instance_t *inst = wasm_instantiate(ctx);
    if (!inst) {
        fprintf(stderr, "instantiate failed\n");
        wasm_free(ctx);
        return 1;
    }
    const char *func = argc >= 4 ? argv[3] : NULL;
    int first_export = -1;
    if (!func) {
        for (size_t i = 0; i < wasm_num_exports(ctx); i++) {
            int np = 0, nr = 0;
            if (wasm_func_signature(ctx, wasm_export_func(ctx, i), &np, &nr) == 0 && np == 0) {
                first_export = (int)i;
                break;
            }
        }
        if (first_export < 0) {
            fprintf(stderr, "no function name given and no zero-argument export found\n");
            wasm_instance_free(inst);
            wasm_free(ctx);
            return 2;
        }
        func = wasm_export_name(ctx, (size_t)first_export);
    }
    int32_t fidx = wasm_export_index(ctx, func);
    if (fidx < 0) {
        fprintf(stderr, "function '%s' not found\n", func);
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 1;
    }
    int np = 0, nr = 0;
    if (wasm_func_signature(ctx, (uint32_t)fidx, &np, &nr) != 0) {
        fprintf(stderr, "function '%s' has no signature\n", func);
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 1;
    }
    uint64_t args[WASM_MAX_ARGS] = {0};
    size_t nargs = 0;
    if (parse_args(argc - 4, argv + 4, args, WASM_MAX_ARGS, &nargs) != 0) {
        fprintf(stderr, "invalid numeric argument\n");
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 2;
    }
    if ((int)nargs != np) {
        fprintf(stderr, "function '%s' expects %d argument(s), got %zu\n", func, np, nargs);
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 2;
    }
    uint64_t result = 0;
    int r = wasm_call(inst, func, args, nargs, &result, (size_t)nr);
    if (r <= -2) {
        fprintf(stderr, "trap: %s\n", wasm_trap_name(-r));
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 1;
    }
    if (r < 0) {
        fprintf(stderr, "call failed: %s\n", func);
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 1;
    }
    if (nr == 1) printf("%d\n", (int32_t)(uint32_t)result);
    wasm_instance_free(inst);
    wasm_free(ctx);
    return 0;
}

static int cmd_info(int argc, char **argv) {
    if (argc != 3) {
        usage();
        return 2;
    }
    wasm_ctx_t *ctx = wasm_load(argv[2]);
    if (!ctx) {
        fprintf(stderr, "load failed: cannot read or validate %s\n", argv[2]);
        return 1;
    }
    if (wasm_jit(ctx) != 0) {
        fprintf(stderr, "jit failed: %s\n", wasm_last_error(ctx));
        wasm_free(ctx);
        return 1;
    }
    printf("functions=%zu imports=%zu globals=%zu exports=%zu code_bytes=%zu\n",
           wasm_num_functions(ctx), wasm_num_imports(ctx), wasm_num_globals(ctx),
           wasm_num_exports(ctx), wasm_code_size(ctx));
    for (size_t i = 0; i < wasm_num_exports(ctx); i++) {
        uint32_t fidx = wasm_export_func(ctx, i);
        int np = 0, nr = 0;
        wasm_func_signature(ctx, fidx, &np, &nr);
        printf("export %s -> func[%u] params=%d results=%d\n", wasm_export_name(ctx, i), fidx,
               np, nr);
    }
    wasm_free(ctx);
    return 0;
}

static int cmd_bench(int argc, char **argv) {
    if (argc < 5) {
        usage();
        return 2;
    }
    wasm_ctx_t *ctx = wasm_load(argv[2]);
    if (!ctx) {
        fprintf(stderr, "load failed: cannot read or validate %s\n", argv[2]);
        return 1;
    }
    double t0 = now_sec();
    if (wasm_jit(ctx) != 0) {
        fprintf(stderr, "jit failed: %s\n", wasm_last_error(ctx));
        wasm_free(ctx);
        return 1;
    }
    double jit_time = now_sec() - t0;
    wasm_instance_t *inst = wasm_instantiate(ctx);
    if (!inst) {
        fprintf(stderr, "instantiate failed\n");
        wasm_free(ctx);
        return 1;
    }
    int32_t fidx = wasm_export_index(ctx, argv[3]);
    if (fidx < 0) {
        fprintf(stderr, "function '%s' not found\n", argv[3]);
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 1;
    }
    int np = 0, nr = 0;
    wasm_func_signature(ctx, (uint32_t)fidx, &np, &nr);
    uint64_t args[WASM_MAX_ARGS] = {0};
    size_t nargs = 0;
    if (parse_args(argc - 5, argv + 5, args, WASM_MAX_ARGS, &nargs) != 0 || (int)nargs != np) {
        fprintf(stderr, "invalid arguments for '%s'\n", argv[3]);
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 2;
    }
    char *end = NULL;
    unsigned long long iters = strtoull(argv[4], &end, 10);
    if (!end || *end != 0 || iters == 0) {
        fprintf(stderr, "invalid iteration count\n");
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 2;
    }
    uint64_t result = 0;
    double t1 = now_sec();
    int r = 0;
    for (unsigned long long i = 0; i < iters; i++) {
        r = wasm_call(inst, argv[3], args, nargs, &result, (size_t)nr);
        if (r != 0) break;
    }
    double exec_time = now_sec() - t1;
    if (r != 0) {
        fprintf(stderr, "call failed or trapped: %s\n", r <= -2 ? wasm_trap_name(-r) : "error");
        wasm_instance_free(inst);
        wasm_free(ctx);
        return 1;
    }
    printf("jit_ms=%.3f functions=%zu code_bytes=%zu calls=%llu ns_per_call=%.1f result=%d\n",
           jit_time * 1000.0, wasm_num_functions(ctx), wasm_code_size(ctx), iters,
           exec_time * 1e9 / (double)iters, (int32_t)(uint32_t)result);
    wasm_instance_free(inst);
    wasm_free(ctx);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        usage();
        return 2;
    }
    if (strcmp(argv[1], "run") == 0) return cmd_run(argc, argv);
    if (strcmp(argv[1], "info") == 0) return cmd_info(argc, argv);
    if (strcmp(argv[1], "bench") == 0) return cmd_bench(argc, argv);
    usage();
    return 2;
}
