#include "wasm_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void wasm_set_error(wasm_ctx_t *ctx, const char *fmt, ...) {
    if (!ctx) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ctx->error, sizeof(ctx->error), fmt, ap);
    va_end(ap);
}

typedef struct {
    const uint8_t *p;
    size_t len;
    size_t pos;
} rdr_t;

static int rd_u8(rdr_t *r, uint8_t *out) {
    if (r->pos >= r->len) return -1;
    *out = r->p[r->pos++];
    return 0;
}

static int rd_u32(rdr_t *r, uint32_t *out) {
    return wasm_read_u32(r->p, r->len, &r->pos, out);
}

static int rd_i32(rdr_t *r, int32_t *out) {
    return wasm_read_i32(r->p, r->len, &r->pos, out);
}

static int rd_i64(rdr_t *r, int64_t *out) {
    return wasm_read_i64(r->p, r->len, &r->pos, out);
}

static char *rd_name(rdr_t *r) {
    uint32_t n = 0;
    if (rd_u32(r, &n) != 0 || n > 4096 || n > r->len - r->pos) return NULL;
    char *s = malloc(n + 1);
    if (!s) return NULL;
    memcpy(s, r->p + r->pos, n);
    s[n] = 0;
    r->pos += n;
    return s;
}

static int valid_valtype(uint8_t t) {
    return t == WT_I32 || t == WT_I64;
}

static int parse_type_section(wasm_ctx_t *ctx, rdr_t *r) {
    uint32_t count;
    if (rd_u32(r, &count) != 0 || count > 1024) return -1;
    ctx->types = calloc(count ? count : 1, sizeof(*ctx->types));
    if (!ctx->types) return -1;
    ctx->ntypes = count;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t form;
        if (rd_u8(r, &form) != 0 || form != 0x60) {
            wasm_set_error(ctx, "type %u: bad function form", i);
            return -1;
        }
        uint32_t np = 0, nr = 0;
        if (rd_u32(r, &np) != 0 || np > WASM_MAX_ARGS) {
            wasm_set_error(ctx, "type %u: unsupported signature arity", i);
            return -1;
        }
        ctx->types[i].nparams = (uint8_t)np;
        for (uint32_t k = 0; k < np; k++) {
            uint8_t t;
            if (rd_u8(r, &t) != 0 || !valid_valtype(t)) {
                wasm_set_error(ctx, "type %u: bad parameter type", i);
                return -1;
            }
            ctx->types[i].params[k] = t;
        }
        if (rd_u32(r, &nr) != 0 || nr > 1) {
            wasm_set_error(ctx, "type %u: unsupported result arity", i);
            return -1;
        }
        ctx->types[i].nresults = (uint8_t)nr;
        for (uint32_t k = 0; k < nr; k++) {
            uint8_t t;
            if (rd_u8(r, &t) != 0 || !valid_valtype(t)) {
                wasm_set_error(ctx, "type %u: bad result type", i);
                return -1;
            }
            ctx->types[i].results[k] = t;
        }
    }
    return 0;
}

static int parse_import_section(wasm_ctx_t *ctx, rdr_t *r) {
    uint32_t count;
    if (rd_u32(r, &count) != 0 || count > 64) return -1;
    ctx->imports = calloc(count ? count : 1, sizeof(*ctx->imports));
    if (!ctx->imports) return -1;
    ctx->nimports = count;
    for (uint32_t i = 0; i < count; i++) {
        char *mod = rd_name(r);
        char *name = rd_name(r);
        if (!mod || !name) {
            free(mod);
            free(name);
            wasm_set_error(ctx, "import %u: bad or oversized name", i);
            return -1;
        }
        ctx->imports[i].module = mod;
        ctx->imports[i].name = name;
        uint8_t kind;
        uint32_t typeidx;
        if (rd_u8(r, &kind) != 0 || kind != 0 || rd_u32(r, &typeidx) != 0 ||
            typeidx >= ctx->ntypes) {
            wasm_set_error(ctx, "import %u: only function imports with a valid type are supported",
                           i);
            return -1;
        }
        ctx->imports[i].typeidx = (uint8_t)typeidx;
        const wasm_functype_t *ft = &ctx->types[typeidx];
        wasm_host_fn host = NULL;
        if (strcmp(mod, "env") == 0 && strcmp(name, "print") == 0) {
            if (ft->nparams == 1 && ft->nresults == 1 && ft->params[0] == WT_I32 &&
                ft->results[0] == WT_I32)
                host = wasm_host_print;
            else {
                wasm_set_error(ctx, "import %u: env.print must be (i32)->i32", i);
                return -1;
            }
        } else if (strcmp(mod, "env") == 0 && strcmp(name, "mem_size") == 0) {
            if (ft->nparams == 0 && ft->nresults == 1 && ft->results[0] == WT_I32)
                host = wasm_host_mem_size;
            else {
                wasm_set_error(ctx, "import %u: env.mem_size must be ()->i32", i);
                return -1;
            }
        } else {
            wasm_set_error(ctx, "import %u: unsupported host import %s.%s", i, mod, name);
            return -1;
        }
        ctx->imports[i].host = host;
    }
    return 0;
}

static int parse_function_section(wasm_ctx_t *ctx, rdr_t *r) {
    uint32_t count;
    if (rd_u32(r, &count) != 0 || count > 100000) return -1;
    ctx->funcs = calloc(count ? count : 1, sizeof(*ctx->funcs));
    if (!ctx->funcs) return -1;
    ctx->nfuncs = count;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t tidx;
        if (rd_u32(r, &tidx) != 0 || tidx >= ctx->ntypes) {
            wasm_set_error(ctx, "function %u: bad type index", i);
            return -1;
        }
        ctx->funcs[i].typeidx = tidx;
    }
    return 0;
}

static int parse_memory_section(wasm_ctx_t *ctx, rdr_t *r) {
    uint32_t count;
    if (rd_u32(r, &count) != 0 || count > 1) {
        wasm_set_error(ctx, "at most one linear memory is supported");
        return -1;
    }
    if (count == 0) return 0;
    uint8_t flags;
    uint32_t min = 0, max = 0;
    if (rd_u8(r, &flags) != 0 || (flags != 0 && flags != 1) || rd_u32(r, &min) != 0) {
        wasm_set_error(ctx, "memory: bad limits");
        return -1;
    }
    uint64_t max_pages = WASM_MAX_PAGES;
    if (flags == 1) {
        if (rd_u32(r, &max) != 0 || max < min) {
            wasm_set_error(ctx, "memory: bad max limit");
            return -1;
        }
        max_pages = max;
    }
    if (min > WASM_MAX_PAGES) {
        wasm_set_error(ctx, "memory: initial size above the %u page limit", WASM_MAX_PAGES);
        return -1;
    }
    ctx->has_memory = 1;
    ctx->mem_min_pages = min;
    ctx->mem_max_pages = max_pages > WASM_MAX_PAGES ? WASM_MAX_PAGES : max_pages;
    return 0;
}

static int parse_global_section(wasm_ctx_t *ctx, rdr_t *r) {
    uint32_t count;
    if (rd_u32(r, &count) != 0 || count > WASM_MAX_GLOBALS) return -1;
    ctx->globals = calloc(count ? count : 1, sizeof(*ctx->globals));
    if (!ctx->globals) return -1;
    ctx->nglobals = count;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t vt, mut, op;
        if (rd_u8(r, &vt) != 0 || !valid_valtype(vt) || rd_u8(r, &mut) != 0 || mut > 1 ||
            rd_u8(r, &op) != 0 || (op != 0x41 && op != 0x42)) {
            wasm_set_error(ctx, "global %u: bad type, mutability or init expression", i);
            return -1;
        }
        int64_t init = 0;
        if (op == 0x41) {
            int32_t v;
            if (rd_i32(r, &v) != 0) {
                wasm_set_error(ctx, "global %u: bad i32 init", i);
                return -1;
            }
            init = (uint32_t)v;
        } else {
            if (rd_i64(r, &init) != 0) {
                wasm_set_error(ctx, "global %u: bad i64 init", i);
                return -1;
            }
        }
        uint8_t end;
        if (rd_u8(r, &end) != 0 || end != 0x0b) {
            wasm_set_error(ctx, "global %u: init expression must end with end", i);
            return -1;
        }
        ctx->globals[i].type = vt;
        ctx->globals[i].mut = mut;
        ctx->globals[i].init = init;
    }
    return 0;
}

static int parse_export_section(wasm_ctx_t *ctx, rdr_t *r) {
    uint32_t count;
    if (rd_u32(r, &count) != 0 || count > 4096) return -1;
    ctx->exports = calloc(count ? count : 1, sizeof(*ctx->exports));
    if (!ctx->exports) return -1;
    ctx->nexports = count;
    for (uint32_t i = 0; i < count; i++) {
        char *name = rd_name(r);
        if (!name) {
            wasm_set_error(ctx, "export %u: bad name", i);
            return -1;
        }
        ctx->exports[i].name = name;
        uint8_t kind;
        uint32_t idx;
        if (rd_u8(r, &kind) != 0 || rd_u32(r, &idx) != 0 || kind > 3) {
            wasm_set_error(ctx, "export %u: bad descriptor", i);
            return -1;
        }
        ctx->exports[i].kind = kind;
        ctx->exports[i].index = idx;
        if (kind == 0 && idx >= ctx->nimports + ctx->nfuncs) {
            wasm_set_error(ctx, "export %u: function index out of range", i);
            return -1;
        }
    }
    return 0;
}

static int parse_code_section(wasm_ctx_t *ctx, rdr_t *r) {
    uint32_t count;
    if (rd_u32(r, &count) != 0 || count != ctx->nfuncs) {
        wasm_set_error(ctx, "code section count does not match function section");
        return -1;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t body_size;
        if (rd_u32(r, &body_size) != 0 || body_size > r->len - r->pos) {
            wasm_set_error(ctx, "function %u: bad body size", i);
            return -1;
        }
        size_t body_start = r->pos;
        size_t body_end = body_start + body_size;
        rdr_t br = {r->p, body_end, body_start};
        uint32_t ngroups;
        if (rd_u32(&br, &ngroups) != 0 || ngroups > WASM_MAX_LOCALS) {
            wasm_set_error(ctx, "function %u: bad local declaration count", i);
            return -1;
        }
        wasm_func_t *f = &ctx->funcs[i];
        const wasm_functype_t *ft = &ctx->types[f->typeidx];
        uint32_t total = ft->nparams;
        f->nparams = ft->nparams;
        f->nresults = ft->nresults;
        for (uint8_t k = 0; k < ft->nparams; k++) f->local_types[k] = ft->params[k];
        for (uint32_t g = 0; g < ngroups; g++) {
            uint32_t n;
            uint8_t vt;
            if (rd_u32(&br, &n) != 0 || rd_u8(&br, &vt) != 0 || !valid_valtype(vt)) {
                wasm_set_error(ctx, "function %u: bad local group", i);
                return -1;
            }
            if (n > WASM_MAX_LOCALS - total) {
                wasm_set_error(ctx, "function %u: too many locals", i);
                return -1;
            }
            for (uint32_t k = 0; k < n; k++) f->local_types[total + k] = vt;
            total += n;
        }
        f->total_locals = (uint8_t)total;
        f->code = r->p + br.pos;
        f->code_len = (uint32_t)(body_end - br.pos);
        if (f->code_len == 0 || f->code[f->code_len - 1] != 0x0b) {
            wasm_set_error(ctx, "function %u: body does not end with end opcode", i);
            return -1;
        }
        r->pos = body_end;
    }
    return 0;
}

static int parse_data_section(wasm_ctx_t *ctx, rdr_t *r) {
    uint32_t count;
    if (rd_u32(r, &count) != 0 || count > 4096) return -1;
    ctx->datas = calloc(count ? count : 1, sizeof(*ctx->datas));
    if (!ctx->datas) return -1;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t flags;
        if (rd_u32(r, &flags) != 0 || flags > 2) {
            wasm_set_error(ctx, "data segment %u: bad flags", i);
            return -1;
        }
        uint32_t offset = 0;
        if (flags == 1) {
            /* Passive segment: parsed and ignored for now. */
            uint32_t n;
            if (rd_u32(r, &n) != 0 || n > r->len - r->pos) {
                wasm_set_error(ctx, "data segment %u: bad length", i);
                return -1;
            }
            r->pos += n;
            continue;
        }
        if (flags == 2) {
            uint32_t memidx;
            if (rd_u32(r, &memidx) != 0 || memidx != 0) {
                wasm_set_error(ctx, "data segment %u: bad memory index", i);
                return -1;
            }
        }
        uint8_t op;
        int32_t off;
        uint8_t end;
        if (rd_u8(r, &op) != 0 || op != 0x41 || rd_i32(r, &off) != 0 || rd_u8(r, &end) != 0 ||
            end != 0x0b) {
            wasm_set_error(ctx, "data segment %u: offset must be i32.const ... end", i);
            return -1;
        }
        uint32_t n;
        if (rd_u32(r, &n) != 0 || n > r->len - r->pos) {
            wasm_set_error(ctx, "data segment %u: bad length", i);
            return -1;
        }
        if (!ctx->has_memory) {
            wasm_set_error(ctx, "data segment without a linear memory");
            return -1;
        }
        offset = (uint32_t)off;
        if ((uint64_t)offset + n > ctx->mem_min_pages * 65536ull) {
            wasm_set_error(ctx, "data segment %u exceeds initial memory", i);
            return -1;
        }
        ctx->datas[ctx->ndatas].offset = offset;
        ctx->datas[ctx->ndatas].len = n;
        ctx->datas[ctx->ndatas].data = r->p + r->pos;
        ctx->ndatas++;
        r->pos += n;
    }
    return 0;
}

int wasm_parse_module(wasm_ctx_t *ctx) {
    if (ctx->file_size < 8 || memcmp(ctx->file, "\0asm", 4) != 0) {
        wasm_set_error(ctx, "not a WebAssembly module (bad magic)");
        return -1;
    }
    uint32_t version = (uint32_t)ctx->file[4] | ((uint32_t)ctx->file[5] << 8) |
                       ((uint32_t)ctx->file[6] << 16) | ((uint32_t)ctx->file[7] << 24);
    if (version != 1) {
        wasm_set_error(ctx, "unsupported wasm version %u", version);
        return -1;
    }
    rdr_t r = {ctx->file, ctx->file_size, 8};
    int seen[12];
    memset(seen, 0, sizeof(seen));
    while (r.pos < r.len) {
        uint8_t sid;
        uint32_t size;
        if (rd_u8(&r, &sid) != 0 || rd_u32(&r, &size) != 0 || size > r.len - r.pos) {
            wasm_set_error(ctx, "truncated section header or payload");
            return -1;
        }
        size_t start = r.pos;
        size_t end = start + size;
        rdr_t sr = {r.p, end, start};
        int rc = 0;
        if (sid > 0 && sid < 12) {
            if (seen[sid]) {
                wasm_set_error(ctx, "duplicate section %u", sid);
                return -1;
            }
            seen[sid] = 1;
        }
        switch (sid) {
        case 0: rc = 0; break; /* custom section */
        case 1: rc = parse_type_section(ctx, &sr); break;
        case 2: rc = parse_import_section(ctx, &sr); break;
        case 3: rc = parse_function_section(ctx, &sr); break;
        case 5: rc = parse_memory_section(ctx, &sr); break;
        case 6: rc = parse_global_section(ctx, &sr); break;
        case 7: rc = parse_export_section(ctx, &sr); break;
        case 10: rc = parse_code_section(ctx, &sr); break;
        case 11: rc = parse_data_section(ctx, &sr); break;
        default:
            /* Tables, elements, start and unknown sections are skipped. */
            rc = 0;
            break;
        }
        if (rc != 0) {
            if (ctx->error[0] == 0) wasm_set_error(ctx, "malformed section %u", sid);
            return -1;
        }
        r.pos = end;
    }
    /* Fill in signatures for defined functions. */
    for (size_t i = 0; i < ctx->nfuncs; i++) {
        const wasm_functype_t *ft = &ctx->types[ctx->funcs[i].typeidx];
        if (ctx->funcs[i].nparams != ft->nparams || ctx->funcs[i].nresults != ft->nresults) {
            /* Code section may be absent only when there are no functions. */
            wasm_set_error(ctx, "function %zu is missing a code body", i);
            return -1;
        }
    }
    if (ctx->nfuncs > 0 && !seen[10]) {
        wasm_set_error(ctx, "function section without a code section");
        return -1;
    }
    return 0;
}
