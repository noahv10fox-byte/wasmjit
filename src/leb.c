#include "wasm_internal.h"

int wasm_read_u32(const uint8_t *p, size_t len, size_t *pos, uint32_t *out) {
    uint32_t result = 0;
    int shift = 0;
    for (int i = 0; i < 5; i++) {
        if (*pos >= len) return -1;
        uint8_t b = p[(*pos)++];
        if (i == 4 && (b & 0xf0u) != 0) return -1;
        result |= (uint32_t)(b & 0x7fu) << shift;
        if (!(b & 0x80u)) {
            *out = result;
            return 0;
        }
        shift += 7;
    }
    return -1;
}

int wasm_read_i32(const uint8_t *p, size_t len, size_t *pos, int32_t *out) {
    uint32_t result = 0;
    int shift = 0;
    for (int i = 0; i < 5; i++) {
        if (*pos >= len) return -1;
        uint8_t b = p[(*pos)++];
        if (i == 4) {
            uint8_t high = b & 0x78u;
            if (b & 0x80u) return -1;
            if (high != 0 && high != 0x78u) return -1;
        }
        result |= (uint32_t)(b & 0x7fu) << shift;
        shift += 7;
        if (!(b & 0x80u)) {
            if (shift < 32 && (b & 0x40u)) result |= ~(uint32_t)0u << shift;
            *out = (int32_t)result;
            return 0;
        }
    }
    return -1;
}

int wasm_read_i64(const uint8_t *p, size_t len, size_t *pos, int64_t *out) {
    uint64_t result = 0;
    int shift = 0;
    for (int i = 0; i < 10; i++) {
        if (*pos >= len) return -1;
        uint8_t b = p[(*pos)++];
        if (i == 9) {
            uint8_t high = b & 0x7eu;
            if (b & 0x80u) return -1;
            if (high != 0 && high != 0x7eu) return -1;
        }
        result |= (uint64_t)(b & 0x7fu) << shift;
        shift += 7;
        if (!(b & 0x80u)) {
            if (shift < 64 && (b & 0x40u)) result |= ~(uint64_t)0u << shift;
            *out = (int64_t)result;
            return 0;
        }
    }
    return -1;
}
