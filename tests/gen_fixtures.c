/* Writes the wasm fixtures used by the CLI integration tests. */
#include "test_modules.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "tests/fixtures";
    struct {
        const char *name;
        void (*build)(wbuf_t *);
    } mods[] = {
        {"add.wasm", mb_add},       {"fib.wasm", mb_fib},       {"fact.wasm", mb_fact},
        {"mem.wasm", mb_mem},       {"import.wasm", mb_import}, {"i64.wasm", mb_i64},
        {"globals.wasm", mb_globals}, {"traps.wasm", mb_traps}, {"control.wasm", mb_control},
        {"calls.wasm", mb_calls},
    };
    for (size_t i = 0; i < sizeof(mods) / sizeof(mods[0]); i++) {
        wbuf_t m;
        mods[i].build(&m);
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, mods[i].name);
        if (wb_write_file(&m, path) != 0) {
            fprintf(stderr, "cannot write %s\n", path);
            wb_free(&m);
            return 1;
        }
        wb_free(&m);
    }
    /* A deliberately corrupt module for the CLI error path. */
    const uint8_t junk[] = {0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00, 0x01, 0x7f, 0xff};
    char path[1024];
    snprintf(path, sizeof path, "%s/corrupt.wasm", dir);
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    fwrite(junk, 1, sizeof junk, f);
    fclose(f);
    printf("wrote %zu fixtures to %s\n", sizeof(mods) / sizeof(mods[0]), dir);
    return 0;
}
