#include "wasmjit.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc,char **argv){
    if(argc<2){ fprintf(stderr,"usage: wasmjit <module.wasm> [func]\n"); return 2; }
    wasm_ctx_t *w=wasm_load(argv[1]);
    if(!w){ fprintf(stderr,"load failed\n"); return 1; }
    if(wasm_jit(w)!=0){ fprintf(stderr,"jit failed\n"); wasm_free(w); return 1; }
    int32_t r=0;
    const char *fn = argc>2? argv[2] : NULL;
    if(wasm_run(w,fn,&r)!=0){ fprintf(stderr,"run failed\n"); wasm_free(w); return 1; }
    printf("%d\n", r);
    wasm_free(w);
    return 0;
}
