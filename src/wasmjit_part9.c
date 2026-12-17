        if(w->compiled[f]) munmap(w->compiled[f],1);
    }
    for(size_t e=0;e<w->nexports;e++) free(w->export_names[e]);
    free(w->export_names); free(w->export_func);
    free(w->func_type); free(w->type_params); free(w->type_results);
    free(w->func_code); free(w->func_code_size); free(w->func_locals); free(w->func_params); free(w->func_results); free(w->compiled);
}

int wasm_run(wasm_ctx_t *w, const char *func, int32_t *result){
    if(!w) return -1;
    size_t idx=0;
    int found=0;
    if(func){
        for(size_t e=0;e<w->nexports;e++){
            if(strcmp(w->export_names[e],func)==0){ idx=w->export_func[e]; found=1; break; }
        }
        if(!found){
            /* maybe numeric */
            idx=atoi(func);
        }
    if(idx >= w->nfuncs) return -1;
    ctx_t c; memset(&c,0,sizeof(c));
    c.mem_size=w->mem_pages*65536;
    c.memory=calloc(c.mem_size,1);
    c.stack=malloc(1024*sizeof(int32_t)); c.cap=1024; c.sp=0;
    h_call(&c, (int32_t)idx);
    int32_t r=0;
    if(c.sp>0) r=c.stack[--c.sp];
    if(result) *result=r;
    free(c.stack); free(c.memory);
    free(c.saved_locals); free(c.saved_counts);
    /* free locals allocated in h_call already freed? h_call frees locals after function; yes */
    return 0;
}

void *wasm_memory(wasm_ctx_t *w, size_t *size){
    /* not exposed per instance; return NULL */
    if(size) *size=0;
    return NULL;
}
}
