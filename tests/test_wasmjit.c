#define _GNU_SOURCE
#include "test_modules.h"
#include "wasmjit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0, checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        checks++;                                                                \
        if (!(cond)) {                                                           \
            failures++;                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        long long _a = (long long)(a), _b = (long long)(b);                      \
        checks++;                                                                \
        if (_a != _b) {                                                          \
            failures++;                                                          \
            fprintf(stderr, "FAIL %s:%d: %s=%lld expected %lld\n", __FILE__,     \
                    __LINE__, #a, _a, _b);                                       \
        }                                                                        \
    } while (0)

static wasm_instance_t *load_inst(wbuf_t *m, wasm_ctx_t **out_ctx) {
    *out_ctx = wasm_load_memory(m->p, m->len);
    if (!*out_ctx) return NULL;
    if (wasm_jit(*out_ctx) != 0) {
        fprintf(stderr, "jit failed: %s\n", wasm_last_error(*out_ctx));
        wasm_free(*out_ctx);
        *out_ctx = NULL;
        return NULL;
    }
    wasm_instance_t *inst = wasm_instantiate(*out_ctx);
    if (!inst) {
        wasm_free(*out_ctx);
        *out_ctx = NULL;
    }
    return inst;
}

static int64_t call_i32(wasm_instance_t *inst, const char *name, int nargs, long long a,
                        long long b) {
    uint64_t args[2] = {(uint64_t)a, (uint64_t)b};
    uint64_t res = 0;
    int r = wasm_call(inst, name, args, (size_t)nargs, &res, 1);
    if (r != 0) return -1000 + r;
    return (int32_t)(uint32_t)res;
}

static int64_t call_i64(wasm_instance_t *inst, const char *name, long long a, long long b) {
    uint64_t args[2] = {(uint64_t)a, (uint64_t)b};
    uint64_t res = 0;
    int r = wasm_call(inst, name, args, 2, &res, 1);
    if (r != 0) return -1000 + r;
    return (int64_t)res;
}

static void test_corrupt_modules(void) {
    CHECK(wasm_load(NULL) == NULL);
    CHECK(wasm_load_memory(NULL, 0) == NULL);
    const uint8_t empty[] = {0};
    CHECK(wasm_load_memory(empty, 0) == NULL);
    CHECK(wasm_load_memory(empty, 1) == NULL);
    const uint8_t badmagic[] = {1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(wasm_load_memory(badmagic, sizeof badmagic) == NULL);
    const uint8_t badver[] = {0, 'a', 's', 'm', 2, 0, 0, 0};
    CHECK(wasm_load_memory(badver, sizeof badver) == NULL);

    /* Truncated section length. */
    wbuf_t m;
    mb_add(&m);
    CHECK(wasm_load_memory(m.p, m.len - 3) == NULL);
    wb_free(&m);

    /* Bad section size (larger than the file). */
    {
        const uint8_t b[] = {0, 'a', 's', 'm', 1, 0, 0, 0, 1, 0x7f, 0x01};
        CHECK(wasm_load_memory(b, sizeof b) == NULL);
    }
    /* Unknown/malformed type form. */
    {
        const uint8_t b[] = {0, 'a', 's', 'm', 1, 0, 0, 0, 1, 3, 1, 0x61, 0, 0};
        CHECK(wasm_load_memory(b, sizeof b) == NULL);
    }
    /* Too many parameters in a type. */
    {
        const uint8_t b[] = {0, 'a', 's', 'm', 1, 0, 0, 0, 1, 11, 1, 0x60, 9,
                             0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0};
        CHECK(wasm_load_memory(b, sizeof b) == NULL);
    }
    /* Unsupported import name. */
    {
        wbuf_t x;
        wb_init(&x);
        wb_header(&x);
        wtype_t t = {1, 1, {0x7F}, {0x7F}};
        wb_type_section(&x, &t, 1);
        wbuf_t s;
        wb_init(&s);
        wb_u32(&s, 1);
        wb_name(&s, "env");
        wb_name(&s, "system");
        wb_u8(&s, 0);
        wb_u32(&s, 0);
        wb_section(&x, 2, &s);
        wb_free(&s);
        CHECK(wasm_load_memory(x.p, x.len) == NULL);
        wb_free(&x);
    }
    /* Function section without a code section. */
    {
        wbuf_t x;
        wb_init(&x);
        wb_header(&x);
        wtype_t t = {1, 1, {0x7F}, {0x7F}};
        wb_type_section(&x, &t, 1);
        uint32_t ft = 0;
        wb_func_section(&x, &ft, 1);
        CHECK(wasm_load_memory(x.p, x.len) == NULL);
        wb_free(&x);
    }
    /* Function type index out of range. */
    {
        wbuf_t x;
        wb_init(&x);
        wb_header(&x);
        wtype_t t = {1, 1, {0x7F}, {0x7F}};
        wb_type_section(&x, &t, 1);
        uint32_t ft = 5;
        wb_func_section(&x, &ft, 1);
        CHECK(wasm_load_memory(x.p, x.len) == NULL);
        wb_free(&x);
    }

    /* Compile errors: bad opcode, out-of-range local, type-less stack, bad depth. */
    {
        static const uint8_t c_badop[] = {0x06, 0x0B};
        const char *names[] = {"f"};
        uint32_t idx[] = {0};
        struct {
            const uint8_t *code;
            size_t len;
        } cases[] = {
            {c_badop, sizeof c_badop},
            {(const uint8_t[]){0x20, 0x05, 0x0B}, 3}, /* local.get 5 */
            {(const uint8_t[]){0x6A, 0x0B}, 2},       /* i32.add on empty stack */
            {(const uint8_t[]){0x0C, 0x09, 0x0B}, 3}, /* br 9 */
            {(const uint8_t[]){0x20, 0x00, 0x0B, 0x0B}, 4}, /* trailing end after function end */
            {(const uint8_t[]){0x45, 0x0B}, 2},       /* i32.eqz on empty stack */
            {(const uint8_t[]){0x41, 0x80, 0x80, 0x80, 0x80, 0x70, 0x0B}, 7}, /* invalid 5th LEB byte */
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            wbuf_t x;
            wb_init(&x);
            wb_header(&x);
            wtype_t t = {1, 1, {0x7F}, {0x7F}};
            wb_type_section(&x, &t, 1);
            uint32_t ft = 0;
            wb_func_section(&x, &ft, 1);
            wb_export_section(&x, names, idx, 1);
            wbody_t b = {NULL, 0, 0, cases[i].code, cases[i].len};
            wb_code_section(&x, &b, 1);
            wasm_ctx_t *c = wasm_load_memory(x.p, x.len);
            CHECK(c != NULL);
            if (c) {
                CHECK(wasm_jit(c) != 0);
                wasm_free(c);
            }
            wb_free(&x);
        }
    }
    /* A body without a final end is rejected by the loader. */
    {
        wbuf_t x;
        wb_init(&x);
        wb_header(&x);
        wtype_t t = {1, 1, {0x7F}, {0x7F}};
        wb_type_section(&x, &t, 1);
        uint32_t ft = 0;
        wb_func_section(&x, &ft, 1);
        static const uint8_t noend[] = {0x20, 0x00};
        wbody_t b = {NULL, 0, 0, noend, sizeof noend};
        wb_code_section(&x, &b, 1);
        CHECK(wasm_load_memory(x.p, x.len) == NULL);
        wb_free(&x);
    }
    /* Module-level errors must not leak or crash when loading garbage. */
    for (int i = 0; i < 200; i++) {
        uint8_t junk[64];
        uint64_t s = 0x9e3779b97f4a7c15ull * (uint64_t)(i + 1);
        for (size_t k = 0; k < sizeof junk; k++) {
            s ^= s << 13;
            s ^= s >> 7;
            s ^= s << 17;
            junk[k] = (uint8_t)s;
        }
        memcpy(junk, "\0asm\x01\0\0\0", 8);
        wasm_ctx_t *c = wasm_load_memory(junk, 8 + (size_t)(i % 56));
        if (c) {
            if (wasm_jit(c) == 0) {
                wasm_instance_t *in = wasm_instantiate(c);
                if (in) wasm_instance_free(in);
            }
            wasm_free(c);
        }
    }
}

static void test_basic_math(void) {
    wbuf_t m;
    wasm_ctx_t *ctx = NULL;
    mb_add(&m);
    wasm_instance_t *inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        CHECK_EQ(call_i32(inst, "add", 2, 20, 22), 42);
        CHECK_EQ(call_i32(inst, "add", 2, -5, 3), -2);
        CHECK_EQ(call_i32(inst, "add", 2, 2147483647, 1), -2147483648);
        CHECK_EQ(wasm_export_index(ctx, "add"), 0);
        CHECK_EQ(wasm_export_index(ctx, "nope"), -1);
        uint64_t args[1] = {1};
        uint64_t res = 0;
        CHECK(wasm_call(inst, "add", args, 1, &res, 1) == -1); /* wrong arity */
        CHECK(wasm_call(inst, "missing", args, 2, &res, 1) == -1);
        int32_t legacy = 0;
        CHECK(wasm_run(ctx, "add", &legacy) != 0); /* legacy passes 0 args */
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);

    mb_fib(&m);
    inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        CHECK_EQ(call_i32(inst, "fib", 1, 0, 0), 0);
        CHECK_EQ(call_i32(inst, "fib", 1, 1, 0), 1);
        CHECK_EQ(call_i32(inst, "fib", 1, 10, 0), 55);
        CHECK_EQ(call_i32(inst, "fib", 1, 20, 0), 6765);
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);

    mb_fact(&m);
    inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        CHECK_EQ(call_i32(inst, "fact", 1, 0, 0), 1);
        CHECK_EQ(call_i32(inst, "fact", 1, 1, 0), 1);
        CHECK_EQ(call_i32(inst, "fact", 1, 5, 0), 120);
        CHECK_EQ(call_i32(inst, "fact", 1, 10, 0), 3628800);
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);
}

static void test_control(void) {
    wbuf_t m;
    wasm_ctx_t *ctx = NULL;
    mb_control(&m);
    wasm_instance_t *inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        CHECK_EQ(call_i32(inst, "sign", 1, -5, 0), -1);
        CHECK_EQ(call_i32(inst, "sign", 1, 0, 0), 0);
        CHECK_EQ(call_i32(inst, "sign", 1, 7, 0), 1);
        CHECK_EQ(call_i32(inst, "sw", 1, 0, 0), 10);
        CHECK_EQ(call_i32(inst, "sw", 1, 1, 0), 20);
        CHECK_EQ(call_i32(inst, "sw", 1, 2, 0), 0);
        CHECK_EQ(call_i32(inst, "sw", 1, 99, 0), 0);
        CHECK_EQ(call_i32(inst, "wrap5", 1, 10, 0), 15);
        CHECK_EQ(call_i32(inst, "wrap5", 1, -2, 0), 3);
        CHECK_EQ(call_i32(inst, "max", 2, 3, 9), 9);
        CHECK_EQ(call_i32(inst, "max", 2, 9, 3), 9);
        CHECK_EQ(call_i32(inst, "max", 2, 4, 4), 4);
        CHECK_EQ(call_i32(inst, "is_even", 1, 8, 0), 1);
        CHECK_EQ(call_i32(inst, "is_even", 1, 7, 0), 0);
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);
}

static void test_calls_globals_imports(void) {
    wbuf_t m;
    wasm_ctx_t *ctx = NULL;
    mb_calls(&m);
    wasm_instance_t *inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        CHECK_EQ(call_i32(inst, "f1", 1, 41, 0), 42);
        CHECK_EQ(call_i32(inst, "f2", 1, 41, 0), 86);
        CHECK_EQ(call_i32(inst, "f2", 1, -1, 0), 2);
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);

    mb_globals(&m);
    inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        CHECK_EQ(call_i32(inst, "get", 0, 0, 0), 5);
        CHECK_EQ(call_i32(inst, "inc", 0, 0, 0), 6);
        CHECK_EQ(call_i32(inst, "inc", 0, 0, 0), 7);
        /* A second instance has its own globals. */
        wasm_instance_t *inst2 = wasm_instantiate(ctx);
        CHECK(inst2 != NULL);
        if (inst2) {
            CHECK_EQ(call_i32(inst2, "get", 0, 0, 0), 5);
            wasm_instance_free(inst2);
        }
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);

    mb_import(&m);
    inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        CHECK_EQ(wasm_num_imports(ctx), 1);
        CHECK_EQ(call_i32(inst, "twice", 1, 41, 0), 42);
        CHECK_EQ(call_i32(inst, "twice", 1, -3, 0), -2);
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);
}

static void test_i64(void) {
    wbuf_t m;
    wasm_ctx_t *ctx = NULL;
    mb_i64(&m);
    wasm_instance_t *inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        CHECK_EQ(call_i64(inst, "mul", 100000, 100000), (long long)10000000000LL);
        CHECK_EQ(call_i64(inst, "divs", -100, 7), -14);
        CHECK_EQ(call_i64(inst, "divs", 100, -7), -14);
        CHECK_EQ(call_i64(inst, "rems", -100, 7), -2);
        CHECK_EQ(call_i64(inst, "divu", 100, 7), 14);
        CHECK_EQ(call_i64(inst, "divu", -1, 2), (long long)0x7fffffffffffffffLL);
        CHECK_EQ(call_i64(inst, "remu", 100, 7), 2);
        CHECK_EQ(call_i64(inst, "shl", 1, 40), (long long)(1LL << 40));
        CHECK_EQ(call_i64(inst, "shrs", -16, 2), -4);
        CHECK_EQ(call_i64(inst, "shru", -16, 60), 15);
        CHECK_EQ(call_i64(inst, "lt", -5, 3), 1);
        CHECK_EQ(call_i64(inst, "lt", 5, 3), 0);
        uint64_t one[1];
        uint64_t res = 0;
        one[0] = 0;
        CHECK_EQ(wasm_call(inst, "eqz", one, 1, &res, 1), 0);
        CHECK_EQ((int32_t)(uint32_t)res, 1);
        one[0] = 5;
        CHECK_EQ(wasm_call(inst, "eqz", one, 1, &res, 1), 0);
        CHECK_EQ((int32_t)(uint32_t)res, 0);
        one[0] = 0x123456789abcdefLL;
        CHECK_EQ(wasm_call(inst, "wrap", one, 1, &res, 1), 0);
        CHECK_EQ((int32_t)(uint32_t)res, (int32_t)(uint32_t)0x89abcdef);
        one[0] = (uint64_t)(int64_t)-5;
        CHECK_EQ(wasm_call(inst, "ext", one, 1, &res, 1), 0);
        CHECK_EQ((int64_t)res, -5);
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    uint64_t args[2] = {1, 0};
    (void)args;
    wb_free(&m);
}

static void test_memory(void) {
    wbuf_t m;
    wasm_ctx_t *ctx = NULL;
    mb_mem(&m);
    wasm_instance_t *inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        uint64_t a, b;
        uint64_t res = 0;
        a = 100;
        b = 0x12345678;
        uint64_t args[2] = {a, b};
        CHECK_EQ(wasm_call(inst, "store", args, 2, &res, 0), 0);
        a = 100;
        CHECK_EQ(wasm_call(inst, "load", &a, 1, &res, 1), 0);
        CHECK_EQ((uint32_t)res, 0x12345678u);
        a = 100;
        CHECK_EQ(wasm_call(inst, "load8u", &a, 1, &res, 1), 0);
        CHECK_EQ((uint32_t)res, 0x78u);
        /* Data segment was copied into memory at offset 16. */
        uint64_t sum_args[2] = {16, 5};
        CHECK_EQ(wasm_call(inst, "sum", sum_args, 2, &res, 1), 0);
        CHECK_EQ(res, 532); /* h+e+l+l+o */
        uint64_t zero_args[2] = {16, 0};
        CHECK_EQ(wasm_call(inst, "sum", zero_args, 2, &res, 1), 0);
        CHECK_EQ(res, 0);
        CHECK_EQ(wasm_call(inst, "mem_size", NULL, 0, &res, 1), 0);
        CHECK_EQ(res, 65536);
        uint64_t grow1[1] = {1};
        CHECK_EQ(wasm_call(inst, "grow", grow1, 1, &res, 1), 0);
        CHECK_EQ((int32_t)(uint32_t)res, 1);
        CHECK_EQ(wasm_call(inst, "mem_size", NULL, 0, &res, 1), 0);
        CHECK_EQ(res, 131072);
        uint64_t grow_big[1] = {100};
        CHECK_EQ(wasm_call(inst, "grow", grow_big, 1, &res, 1), 0);
        CHECK_EQ((int32_t)(uint32_t)res, -1);
        /* An i32 store ending exactly at the memory end is legal; crossing it traps. */
        uint64_t edge_args[2] = {131068, 0x11223344};
        CHECK_EQ(wasm_call(inst, "store", edge_args, 2, &res, 0), 0);
        uint64_t oob_word = 131069;
        CHECK_EQ(wasm_call(inst, "load", &oob_word, 1, &res, 1), -WASM_TRAP_OOB);
        uint64_t last_byte = 131071;
        CHECK_EQ(wasm_call(inst, "load8u", &last_byte, 1, &res, 1), 0);
        CHECK_EQ((uint32_t)res, 0x11u);
        uint64_t oob_store[2] = {131069, 0xAB};
        CHECK_EQ(wasm_call(inst, "store", oob_store, 2, &res, 0), -WASM_TRAP_OOB);
        size_t msize = 0;
        void *mem = wasm_memory(inst, &msize);
        CHECK(mem != NULL && msize == 131072);
        CHECK(((uint8_t *)mem)[16] == 'h');
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);
}

static void test_traps(void) {
    wbuf_t m;
    wasm_ctx_t *ctx = NULL;
    mb_traps(&m);
    wasm_instance_t *inst = load_inst(&m, &ctx);
    CHECK(inst != NULL);
    if (inst) {
        uint64_t res = 0;
        uint64_t args[2] = {10, 0};
        CHECK_EQ(wasm_call(inst, "div", args, 2, &res, 1), -WASM_TRAP_DIV_ZERO);
        uint64_t ovf[2] = {(uint64_t)(uint32_t)(int32_t)(-2147483647 - 1), (uint64_t)(int64_t)-1};
        CHECK_EQ(wasm_call(inst, "div", ovf, 2, &res, 1), -WASM_TRAP_INT_OVERFLOW);
        CHECK_EQ(wasm_call(inst, "oob", NULL, 0, &res, 1), -WASM_TRAP_OOB);
        CHECK_EQ(wasm_call(inst, "unreach", NULL, 0, &res, 1), -WASM_TRAP_UNREACHABLE);
        CHECK_EQ(wasm_call(inst, "overflow", NULL, 0, &res, 1), -WASM_TRAP_INT_OVERFLOW);
        /* A trapped call must not poison later calls. */
        uint64_t ok[2] = {100, 7};
        CHECK_EQ(wasm_call(inst, "div", ok, 2, &res, 1), 0);
        CHECK_EQ((int32_t)(uint32_t)res, 14);
        CHECK(strcmp(wasm_trap_name(WASM_TRAP_DIV_ZERO), "integer divide by zero") == 0);
        wasm_instance_free(inst);
        wasm_free(ctx);
    }
    wb_free(&m);
}

static void test_codegen_stats(void) {
    wbuf_t m;
    wasm_ctx_t *ctx = NULL;
    mb_fib(&m);
    wasm_ctx_t *loaded = wasm_load_memory(m.p, m.len);
    CHECK(loaded != NULL);
    if (loaded) {
        CHECK_EQ(wasm_num_functions(loaded), 1);
        CHECK_EQ(wasm_num_exports(loaded), 1);
        CHECK(strcmp(wasm_export_name(loaded, 0), "fib") == 0);
        CHECK(strcmp(wasm_last_error(loaded), "no error") == 0);
        CHECK(wasm_jit(loaded) == 0);
        CHECK(wasm_code_size(loaded) > 32);
        wasm_instance_t *inst = wasm_instantiate(loaded);
        CHECK(inst != NULL);
        if (inst) {
            int32_t r = 0;
            CHECK(wasm_run(loaded, "fib", &r) != 0); /* fib needs an argument */
            wasm_instance_free(inst);
        }
        wasm_free(loaded);
    }
    (void)ctx;
    wb_free(&m);
}

int main(void) {
    test_corrupt_modules();
    test_basic_math();
    test_control();
    test_calls_globals_imports();
    test_i64();
    test_memory();
    test_traps();
    test_codegen_stats();
    if (failures) {
        fprintf(stderr, "%d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("wasmjit unit tests passed (%d checks)\n", checks);
    return 0;
}
