#ifndef WASM_BUILDER_H
#define WASM_BUILDER_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t *p;
    size_t len, cap;
} wbuf_t;

static void wb_init(wbuf_t *b) {
    memset(b, 0, sizeof(*b));
}

static void wb_free(wbuf_t *b) {
    free(b->p);
    memset(b, 0, sizeof(*b));
}

static void wb_need(wbuf_t *b, size_t extra) {
    if (b->len + extra <= b->cap) return;
    size_t cap = b->cap ? b->cap : 128;
    while (cap < b->len + extra) cap *= 2;
    uint8_t *np = realloc(b->p, cap);
    if (!np) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    b->p = np;
    b->cap = cap;
}

static void wb_u8(wbuf_t *b, uint8_t v) {
    wb_need(b, 1);
    b->p[b->len++] = v;
}

static void wb_bytes(wbuf_t *b, const void *d, size_t n) {
    wb_need(b, n);
    if (n) memcpy(b->p + b->len, d, n);
    b->len += n;
}

static void wb_u32(wbuf_t *b, uint32_t v) {
    do {
        uint8_t byte = (uint8_t)(v & 0x7fu);
        v >>= 7;
        if (v) byte |= 0x80u;
        wb_u8(b, byte);
    } while (v);
}

static void wb_i64(wbuf_t *b, int64_t v) {
    for (;;) {
        uint8_t byte = (uint8_t)(v & 0x7f);
        int sign = byte & 0x40;
        v >>= 7;
        if ((v == 0 && !sign) || (v == -1 && sign)) {
            wb_u8(b, byte);
            return;
        }
        wb_u8(b, (uint8_t)(byte | 0x80u));
    }
}

static void wb_i32(wbuf_t *b, int32_t v) {
    wb_i64(b, v);
}

static void wb_name(wbuf_t *b, const char *s) {
    size_t n = strlen(s);
    wb_u32(b, (uint32_t)n);
    wb_bytes(b, s, n);
}

static void wb_header(wbuf_t *m) {
    static const uint8_t hdr[8] = {0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00};
    wb_bytes(m, hdr, sizeof(hdr));
}

static void wb_section(wbuf_t *m, uint8_t id, const wbuf_t *content) {
    wb_u8(m, id);
    wb_u32(m, (uint32_t)content->len);
    wb_bytes(m, content->p, content->len);
}

static inline int wb_write_file(const wbuf_t *m, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int ok = m->len && fwrite(m->p, 1, m->len, f) == m->len;
    fclose(f);
    return ok ? 0 : -1;
}

/* Common section emitters. */
typedef struct {
    uint8_t nparams;
    uint8_t nresults;
    uint8_t params[8];
    uint8_t results[2];
} wtype_t;

static void wb_type_section(wbuf_t *m, const wtype_t *types, size_t n) {
    wbuf_t s;
    wb_init(&s);
    wb_u32(&s, (uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        wb_u8(&s, 0x60);
        wb_u32(&s, types[i].nparams);
        for (uint8_t k = 0; k < types[i].nparams; k++) wb_u8(&s, types[i].params[k]);
        wb_u32(&s, types[i].nresults);
        for (uint8_t k = 0; k < types[i].nresults; k++) wb_u8(&s, types[i].results[k]);
    }
    wb_section(m, 1, &s);
    wb_free(&s);
}

static void wb_func_section(wbuf_t *m, const uint32_t *typeidx, size_t n) {
    wbuf_t s;
    wb_init(&s);
    wb_u32(&s, (uint32_t)n);
    for (size_t i = 0; i < n; i++) wb_u32(&s, typeidx[i]);
    wb_section(m, 3, &s);
    wb_free(&s);
}

static void wb_export_section(wbuf_t *m, const char *const *names, const uint32_t *idx,
                              size_t n) {
    wbuf_t s;
    wb_init(&s);
    wb_u32(&s, (uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        wb_name(&s, names[i]);
        wb_u8(&s, 0);
        wb_u32(&s, idx[i]);
    }
    wb_section(m, 7, &s);
    wb_free(&s);
}

static void wb_memory_section(wbuf_t *m, uint32_t min, uint32_t max, int has_max) {
    wbuf_t s;
    wb_init(&s);
    wb_u32(&s, 1);
    wb_u8(&s, has_max ? 1 : 0);
    wb_u32(&s, min);
    if (has_max) wb_u32(&s, max);
    wb_section(m, 5, &s);
    wb_free(&s);
}

typedef struct {
    const uint8_t *locals; /* encoded local groups (without the group count) */
    size_t locals_len;
    uint32_t nlocal_groups;
    const uint8_t *code;
    size_t code_len;
} wbody_t;

static void wb_code_section(wbuf_t *m, const wbody_t *bodies, size_t n) {
    wbuf_t s;
    wb_init(&s);
    wb_u32(&s, (uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        wbuf_t body;
        wb_init(&body);
        wb_u32(&body, bodies[i].nlocal_groups);
        wb_bytes(&body, bodies[i].locals, bodies[i].locals_len);
        wb_bytes(&body, bodies[i].code, bodies[i].code_len);
        wb_u32(&s, (uint32_t)body.len);
        wb_bytes(&s, body.p, body.len);
        wb_free(&body);
    }
    wb_section(m, 10, &s);
    wb_free(&s);
}

#endif
