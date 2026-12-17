    }
    /* memory section */
    size_t ms,me;
    if(find_section(w,5,&ms,&me)){
        size_t i=ms;
        uint32_t n=read_leb(w->file,&i,me);
        if(n>0){
            unsigned char flags=w->file[i++];
            w->mem_pages=read_leb(w->file,&i,me);
            (void)flags;
        }
    }
    if(w->mem_pages==0) w->mem_pages=1;
    /* export section */
    size_t es,ee;
    if(find_section(w,7,&es,&ee)){
        size_t i=es;
        uint32_t n=read_leb(w->file,&i,ee);
        w->nexports=n;
        w->export_names=calloc(n,sizeof(char*));
        w->export_func=calloc(n,sizeof(uint32_t));
        for(size_t e=0;e<n;e++){
            uint32_t nlen=read_leb(w->file,&i,ee);
            w->export_names[e]=malloc(nlen+1);
            memcpy(w->export_names[e],w->file+i,nlen); w->export_names[e][nlen]=0; i+=nlen;
            unsigned char kind=w->file[i++];
            uint32_t idx=read_leb(w->file,&i,ee);
        }
    }
    /* code section */
    size_t cs,ce;
    if(find_section(w,10,&cs,&ce)){
        size_t i=cs;
        uint32_t n=read_leb(w->file,&i,ce);
        if(w->nfuncs==0) w->nfuncs=n;
        w->func_code=calloc(n,sizeof(unsigned char*));
        w->func_code_size=calloc(n,sizeof(size_t));
        w->func_locals=calloc(n,sizeof(size_t));
        w->func_params=calloc(n,sizeof(size_t));
        w->func_results=calloc(n,sizeof(size_t));
        for(size_t f=0;f<n;f++){
            uint32_t sz=read_leb(w->file,&i,ce);
            size_t start=i;
            size_t end=i+sz;
            /* locals */
            uint32_t nlocalgroups=read_leb(w->file,&i,end);
            size_t total_locals=0;
            for(uint32_t g=0;g<nlocalgroups;g++){
                uint32_t cnt=read_leb(w->file,&i,end);
                unsigned char vt=w->file[i++];
                if(vt==0x7F) total_locals+=cnt; else { /* skip */ }
            }
            size_t typeidx = w->func_type? w->func_type[f] : 0;
            size_t pc = (typeidx < w->ntypes)? w->type_params[typeidx] : 0;
            size_t rc = (typeidx < w->ntypes)? w->type_results[typeidx] : 0;
            w->func_params[f]=pc;
            w->func_results[f]=rc;
            w->func_locals[f]=pc+total_locals;
            w->func_code_size[f]=end-i;
            w->func_code[f]=malloc(end-i);
            memcpy(w->func_code[f],w->file+i,end-i);
        }
    }
    w->compiled=calloc(w->nfuncs?w->nfuncs:1,sizeof(void*));
    return w;
}

int wasm_jit(wasm_ctx_t *w){
    if(!w) return -1;
    GCTX=NULL;
    GNFUNCS=w->nfuncs;
    GCOMPILED=w->compiled;
    for(size_t f=0;f<w->nfuncs;f++){
        cb_t cb; compile_func(w,f,&cb);
        cb.d[cb.len]=0xC3;
        w->compiled[f]=cb.d;
        {FILE *df=fopen("/tmp/jitcode.bin","wb"); fwrite(cb.d,1,cb.len+1,df); fclose(df);}
    }
    return 0;
}

void wasm_free(wasm_ctx_t *w){
    if(!w) return;
    if(w->file && w->file!=MAP_FAILED) munmap(w->file,w->file_size);
    for(size_t f=0;f<w->nfuncs;f++){
        if(w->func_code[f]) free(w->func_code[f]);
