#ifndef TEST_MODULES_H
#define TEST_MODULES_H

#include "wasm_builder.h"

#define OP(x) ((uint8_t)(x))

static void mb_add(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t t = {2, 1, {0x7F, 0x7F}, {0x7F}};
    wb_type_section(m, &t, 1);
    uint32_t ft = 0;
    wb_func_section(m, &ft, 1);
    const char *names[] = {"add"};
    uint32_t idx[] = {0};
    wb_export_section(m, names, idx, 1);
    static const uint8_t code[] = {
        0x20, 0x00, 0x20, 0x01, 0x6A, 0x0B,
    };
    wbody_t b = {NULL, 0, 0, code, sizeof(code)};
    wb_code_section(m, &b, 1);
}

static void mb_fib(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t t = {1, 1, {0x7F}, {0x7F}};
    wb_type_section(m, &t, 1);
    uint32_t ft = 0;
    wb_func_section(m, &ft, 1);
    const char *names[] = {"fib"};
    uint32_t idx[] = {0};
    wb_export_section(m, names, idx, 1);
    static const uint8_t locals[] = {0x01, 0x7F}; /* one i32 local */
    static const uint8_t code[] = {
        0x20, 0x00, 0x41, 0x02, 0x48, /* local.get 0; i32.const 2; i32.lt_s */
        0x04, 0x7F,                   /* if (result i32) */
        0x20, 0x00,                   /* local.get 0 */
        0x05,                         /* else */
        0x20, 0x00, 0x41, 0x01, 0x6B, 0x10, 0x00, /* fib(n-1) */
        0x20, 0x00, 0x41, 0x02, 0x6B, 0x10, 0x00, /* fib(n-2) */
        0x6A,                         /* i32.add */
        0x0B, 0x0B,
    };
    wbody_t b = {locals, sizeof(locals), 1, code, sizeof(code)};
    wb_code_section(m, &b, 1);
}

static void mb_fact(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t t = {1, 1, {0x7F}, {0x7F}};
    wb_type_section(m, &t, 1);
    uint32_t ft = 0;
    wb_func_section(m, &ft, 1);
    const char *names[] = {"fact"};
    uint32_t idx[] = {0};
    wb_export_section(m, names, idx, 1);
    static const uint8_t locals[] = {0x02, 0x7F}; /* two i32 locals */
    static const uint8_t code[] = {
        0x41, 0x01, 0x21, 0x01, /* acc = 1 */
        0x41, 0x02, 0x21, 0x02, /* i = 2 */
        0x02, 0x40,             /* block */
        0x03, 0x40,             /* loop */
        0x20, 0x02, 0x20, 0x00, 0x4A, 0x0D, 0x01, /* if i > n break (br_if 1) */
        0x20, 0x01, 0x20, 0x02, 0x6C, 0x21, 0x01, /* acc *= i */
        0x20, 0x02, 0x41, 0x01, 0x6A, 0x21, 0x02, /* i++ */
        0x0C, 0x00,             /* br 0 */
        0x0B, 0x0B,             /* end loop; end block */
        0x20, 0x01,             /* acc */
        0x0B,
    };
    wbody_t b = {locals, sizeof(locals), 1, code, sizeof(code)};
    wb_code_section(m, &b, 1);
}

static void mb_mem(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t types[] = {
        {2, 0, {0x7F, 0x7F}, {0}},       /* 0: store(i32,i32) */
        {1, 1, {0x7F}, {0x7F}},          /* 1: (i32)->i32 */
        {0, 1, {0}, {0x7F}},             /* 2: ()->i32 */
        {2, 1, {0x7F, 0x7F}, {0x7F}},    /* 3: (i32,i32)->i32 */
    };
    wb_type_section(m, types, 4);
    uint32_t ft[] = {0, 1, 1, 3, 2, 1};
    wb_func_section(m, ft, 6);
    const char *names[] = {"store", "load", "load8u", "sum", "mem_size", "grow"};
    uint32_t idx[] = {0, 1, 2, 3, 4, 5};
    wb_export_section(m, names, idx, 6);
    wb_memory_section(m, 1, 4, 1);
    /* Data segment 0: "hello" at offset 16. */
    {
        wbuf_t s;
        wb_init(&s);
        wb_u32(&s, 1);
        wb_u32(&s, 0);      /* active, memory 0 */
        wb_u8(&s, 0x41);
        wb_i32(&s, 16);
        wb_u8(&s, 0x0B);
        wb_u32(&s, 5);
        wb_bytes(&s, "hello", 5);
        wb_section(m, 11, &s);
        wb_free(&s);
    }
    static const uint8_t c_store[] = {0x20, 0x00, 0x20, 0x01, 0x36, 0x02, 0x00, 0x0B};
    static const uint8_t c_load[] = {0x20, 0x00, 0x28, 0x02, 0x00, 0x0B};
    static const uint8_t c_load8u[] = {0x20, 0x00, 0x2D, 0x00, 0x00, 0x0B};
    static const uint8_t locals_sum[] = {0x02, 0x7F}; /* i=2, acc=3 */
    static const uint8_t c_sum[] = {
        0x41, 0x00, 0x21, 0x03,                         /* acc (local 3) = 0 */
        0x41, 0x00, 0x21, 0x02,                         /* i (local 2) = 0 */
        0x02, 0x40, 0x03, 0x40,                         /* block { loop { */
        0x20, 0x02, 0x20, 0x01, 0x4E, 0x0D, 0x01,       /* if i >= len br_if 1 */
        0x20, 0x03,                                     /* acc */
        0x20, 0x00, 0x20, 0x02, 0x6A, 0x2D, 0x00, 0x00, /* load8u(addr+i) */
        0x6A, 0x21, 0x03,                               /* acc += byte */
        0x20, 0x02, 0x41, 0x01, 0x6A, 0x21, 0x02,       /* i++ */
        0x0C, 0x00,                                     /* br 0 */
        0x0B, 0x0B,                                     /* } } */
        0x20, 0x03, 0x0B,                               /* return acc */
    };
    static const uint8_t c_memsize[] = {0x3F, 0x00, 0x0B};
    static const uint8_t c_grow[] = {0x20, 0x00, 0x40, 0x00, 0x0B};
    wbody_t bodies[] = {
        {NULL, 0, 0, c_store, sizeof(c_store)},
        {NULL, 0, 0, c_load, sizeof(c_load)},
        {NULL, 0, 0, c_load8u, sizeof(c_load8u)},
        {locals_sum, sizeof(locals_sum), 1, c_sum, sizeof(c_sum)},
        {NULL, 0, 0, c_memsize, sizeof(c_memsize)},
        {NULL, 0, 0, c_grow, sizeof(c_grow)},
    };
    wb_code_section(m, bodies, 6);
}

static void mb_import(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t t = {1, 1, {0x7F}, {0x7F}};
    wb_type_section(m, &t, 1);
    {
        wbuf_t s;
        wb_init(&s);
        wb_u32(&s, 1);
        wb_name(&s, "env");
        wb_name(&s, "print");
        wb_u8(&s, 0x00);
        wb_u32(&s, 0);
        wb_section(m, 2, &s);
        wb_free(&s);
    }
    uint32_t ft = 0;
    wb_func_section(m, &ft, 1);
    const char *names[] = {"twice"};
    uint32_t idx[] = {1};
    wb_export_section(m, names, idx, 1);
    static const uint8_t code[] = {
        0x20, 0x00, 0x41, 0x01, 0x6A, 0x10, 0x00, 0x0B,
    };
    wbody_t b = {NULL, 0, 0, code, sizeof(code)};
    wb_code_section(m, &b, 1);
}

static void mb_i64(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t types[] = {
        {2, 1, {0x7E, 0x7E}, {0x7E}}, /* 0: (i64,i64)->i64 */
        {1, 1, {0x7E}, {0x7F}},       /* 1: (i64)->i32 */
        {1, 1, {0x7F}, {0x7E}},       /* 2: (i32)->i64 */
    };
    wb_type_section(m, types, 3);
    uint32_t ft[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2};
    wb_func_section(m, ft, 12);
    const char *names[] = {"mul", "divs", "divu", "rems", "remu", "shl", "shru", "shrs",
                           "lt", "eqz", "wrap", "ext"};
    uint32_t idx[12];
    for (int i = 0; i < 12; i++) idx[i] = (uint32_t)i;
    wb_export_section(m, names, idx, 12);
    static const uint8_t c_mul[] = {0x20, 0x00, 0x20, 0x01, 0x7E, 0x0B};
    static const uint8_t c_divs[] = {0x20, 0x00, 0x20, 0x01, 0x7F, 0x0B};
    static const uint8_t c_divu[] = {0x20, 0x00, 0x20, 0x01, 0x80, 0x0B};
    static const uint8_t c_rems[] = {0x20, 0x00, 0x20, 0x01, 0x81, 0x0B};
    static const uint8_t c_remu[] = {0x20, 0x00, 0x20, 0x01, 0x82, 0x0B};
    static const uint8_t c_shl[] = {0x20, 0x00, 0x20, 0x01, 0x86, 0x0B};
    static const uint8_t c_shru[] = {0x20, 0x00, 0x20, 0x01, 0x88, 0x0B};
    static const uint8_t c_shrs[] = {0x20, 0x00, 0x20, 0x01, 0x87, 0x0B};
    static const uint8_t c_lt[] = {0x20, 0x00, 0x20, 0x01, 0x53, 0x0B};
    static const uint8_t c_eqz[] = {0x20, 0x00, 0x50, 0x0B};
    static const uint8_t c_wrap[] = {0x20, 0x00, 0xA7, 0x0B};
    static const uint8_t c_ext[] = {0x20, 0x00, 0xAC, 0x0B};
    wbody_t bodies[] = {
        {NULL, 0, 0, c_mul, sizeof(c_mul)},   {NULL, 0, 0, c_divs, sizeof(c_divs)},
        {NULL, 0, 0, c_divu, sizeof(c_divu)}, {NULL, 0, 0, c_rems, sizeof(c_rems)},
        {NULL, 0, 0, c_remu, sizeof(c_remu)}, {NULL, 0, 0, c_shl, sizeof(c_shl)},
        {NULL, 0, 0, c_shru, sizeof(c_shru)}, {NULL, 0, 0, c_shrs, sizeof(c_shrs)},
        {NULL, 0, 0, c_lt, sizeof(c_lt)},     {NULL, 0, 0, c_eqz, sizeof(c_eqz)},
        {NULL, 0, 0, c_wrap, sizeof(c_wrap)}, {NULL, 0, 0, c_ext, sizeof(c_ext)},
    };
    wb_code_section(m, bodies, 12);
}

static void mb_globals(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t t = {0, 1, {0}, {0x7F}};
    wb_type_section(m, &t, 1);
    uint32_t ft[] = {0, 0};
    wb_func_section(m, ft, 2);
    {
        wbuf_t s;
        wb_init(&s);
        wb_u32(&s, 1);
        wb_u8(&s, 0x7F);
        wb_u8(&s, 0x01);
        wb_u8(&s, 0x41);
        wb_i32(&s, 5);
        wb_u8(&s, 0x0B);
        wb_section(m, 6, &s);
        wb_free(&s);
    }
    const char *names[] = {"inc", "get"};
    uint32_t idx[] = {0, 1};
    wb_export_section(m, names, idx, 2);
    static const uint8_t c_inc[] = {0x23, 0x00, 0x41, 0x01, 0x6A, 0x24, 0x00, 0x23, 0x00, 0x0B};
    static const uint8_t c_get[] = {0x23, 0x00, 0x0B};
    wbody_t bodies[] = {
        {NULL, 0, 0, c_inc, sizeof(c_inc)},
        {NULL, 0, 0, c_get, sizeof(c_get)},
    };
    wb_code_section(m, bodies, 2);
}

static void mb_traps(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t types[] = {{2, 1, {0x7F, 0x7F}, {0x7F}}, {0, 1, {0}, {0x7F}}};
    wb_type_section(m, types, 2);
    uint32_t ft[] = {0, 1, 1, 1};
    wb_func_section(m, ft, 4);
    const char *names[] = {"div", "oob", "unreach", "overflow"};
    uint32_t idx[] = {0, 1, 2, 3};
    wb_export_section(m, names, idx, 4);
    wb_memory_section(m, 1, 0, 0);
    static const uint8_t c_div[] = {0x20, 0x00, 0x20, 0x01, 0x6D, 0x0B};
    static const uint8_t c_unreach[] = {0x00, 0x0B};
    wbuf_t c_oob, c_ovf;
    wb_init(&c_oob);
    wb_init(&c_ovf);
    wb_u8(&c_oob, 0x41);
    wb_i32(&c_oob, 65535);
    wb_u8(&c_oob, 0x28);
    wb_u32(&c_oob, 2);
    wb_u32(&c_oob, 0);
    wb_u8(&c_oob, 0x0B);
    wb_u8(&c_ovf, 0x41);
    wb_i32(&c_ovf, -2147483647 - 1);
    wb_u8(&c_ovf, 0x41);
    wb_i32(&c_ovf, -1);
    wb_u8(&c_ovf, 0x6D);
    wb_u8(&c_ovf, 0x0B);
    wbody_t bodies[] = {
        {NULL, 0, 0, c_div, sizeof(c_div)},
        {NULL, 0, 0, c_oob.p, c_oob.len},
        {NULL, 0, 0, c_unreach, sizeof(c_unreach)},
        {NULL, 0, 0, c_ovf.p, c_ovf.len},
    };
    wb_code_section(m, bodies, 4);
    wb_free(&c_oob);
    wb_free(&c_ovf);
}

static void mb_control(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t types[] = {{1, 1, {0x7F}, {0x7F}}, {2, 1, {0x7F, 0x7F}, {0x7F}}};
    wb_type_section(m, types, 2);
    uint32_t ft[] = {0, 0, 0, 1, 0};
    wb_func_section(m, ft, 5);
    const char *names[] = {"sign", "sw", "wrap5", "max", "is_even"};
    uint32_t idx[] = {0, 1, 2, 3, 4};
    wb_export_section(m, names, idx, 5);
    static const uint8_t c_sign[] = {
        0x20, 0x00, 0x41, 0x00, 0x48, 0x04, 0x7F,
        0x41, 0x7F,
        0x05,
        0x20, 0x00, 0x41, 0x00, 0x4A, 0x04, 0x7F,
        0x41, 0x01,
        0x05,
        0x41, 0x00,
        0x0B, 0x0B, 0x0B,
    };
    static const uint8_t locals_sw[] = {0x01, 0x7F};
    static const uint8_t c_sw[] = {
        0x02, 0x40, 0x02, 0x40, 0x02, 0x40,
        0x20, 0x00, 0x0E, 0x02, 0x00, 0x01, 0x02,
        0x0B, 0x41, 0x0A, 0x21, 0x01, 0x0C, 0x01,
        0x0B, 0x41, 0x14, 0x21, 0x01, 0x0C, 0x00,
        0x0B, 0x20, 0x01, 0x0B,
    };
    static const uint8_t c_wrap5[] = {
        0x02, 0x7F, 0x20, 0x00, 0x41, 0x05, 0x6A, 0x0C, 0x00,
        0x41, 0x99, 0x07, 0x6A,
        0x0B, 0x0B,
    };
    static const uint8_t c_max[] = {
        0x20, 0x00, 0x20, 0x01, 0x20, 0x00, 0x20, 0x01, 0x4A, 0x1B, 0x0B,
    };
    static const uint8_t c_even[] = {
        0x20, 0x00, 0x41, 0x01, 0x71, 0x45, 0x0B,
    };
    wbody_t bodies[] = {
        {NULL, 0, 0, c_sign, sizeof(c_sign)},
        {locals_sw, sizeof(locals_sw), 1, c_sw, sizeof(c_sw)},
        {NULL, 0, 0, c_wrap5, sizeof(c_wrap5)},
        {NULL, 0, 0, c_max, sizeof(c_max)},
        {NULL, 0, 0, c_even, sizeof(c_even)},
    };
    wb_code_section(m, bodies, 5);
}

static void mb_calls(wbuf_t *m) {
    wb_init(m);
    wb_header(m);
    wtype_t t = {1, 1, {0x7F}, {0x7F}};
    wb_type_section(m, &t, 1);
    uint32_t ft[] = {0, 0};
    wb_func_section(m, ft, 2);
    const char *names[] = {"f1", "f2"};
    uint32_t idx[] = {0, 1};
    wb_export_section(m, names, idx, 2);
    static const uint8_t c_f1[] = {0x20, 0x00, 0x41, 0x01, 0x6A, 0x0B};
    static const uint8_t c_f2[] = {0x20, 0x00, 0x10, 0x00, 0x10, 0x00, 0x41, 0x02, 0x6C, 0x0B};
    wbody_t bodies[] = {
        {NULL, 0, 0, c_f1, sizeof(c_f1)},
        {NULL, 0, 0, c_f2, sizeof(c_f2)},
    };
    wb_code_section(m, bodies, 2);
}

#endif
