}

/* wasm parsing helpers */
static size_t find_section(wasm_ctx_t *w, int id, size_t *start, size_t *end){
    size_t i=8;
    while(i < w->file_size){
        unsigned char sid=w->file[i++];
        uint32_t sz=read_leb(w->file,&i,w->file_size);
        size_t s=i;
        size_t e=i+sz;
        if(sid==id){ *start=s; *end=e; return 1; }
        i=e;
    }
    return 0;
}

/* We'll parse in wasm_load */

/* Compile one function. Returns 0 success. */
static int compile_func(wasm_ctx_t *w, size_t fi, cb_t *out){
    cb_init(out);
    cb_byte(out,0x53); cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xFB);
    /* We'll use a local array of control frames */
    cf_t frames[128]; int nframes=0;
    const unsigned char *code = w->func_code[fi];
    size_t codesz = w->func_code_size[fi];
    size_t ip=0;
    /* helper to record site */
#define RECORD(arr,n,cap) do { if(n==cap){ cap=cap?cap*2:8; arr=realloc(arr,cap*sizeof(size_t)); } arr[n++]=site; } while(0)

    while(ip < codesz){
        unsigned char op=code[ip++];
        switch(op){
            case 0x00: /* unreachable */ break;
            case 0x01: /* nop */ break;
            case 0x02: { /* block */
                read_leb(code,&ip,codesz); /* type */
                cf_t *f=&frames[nframes++];
                f->type=0; f->start=0;
                f->else_sites=NULL; f->nelse=f->capelse=0;
                f->end_sites=NULL; f->nend=f->capend=0;
                break;
            }
            case 0x03: { /* loop */
                read_leb(code,&ip,codesz);
                cf_t *f=&frames[nframes++];
                f->type=1; f->start=out->len;
                f->else_sites=NULL; f->nelse=f->capelse=0;
                f->end_sites=NULL; f->nend=f->capend=0;
                break;
            }
            case 0x04: { /* if */
                read_leb(code,&ip,codesz);
                /* pop condition */
                /* call h_if */
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_if); cb_byte(out,0xFF); cb_byte(out,0xD0);
                /* test eax,eax; jz placeholder */
                cb_byte(out,0x85); cb_byte(out,0xC0); /* test eax,eax */
                cb_byte(out,0x0F); cb_byte(out,0x84); size_t site=out->len; cb_u32(out,0);
                cf_t *f=&frames[nframes++];
                f->type=2; f->start=0;
                f->else_sites=malloc(sizeof(size_t)); f->capelse=1; f->else_sites[0]=site; f->nelse=1;
                f->end_sites=NULL; f->nend=f->capend=0;
                break;
            }
            case 0x05: { /* else */
                if(nframes==0) break;
                cf_t *f=&frames[nframes-1];
                if(f->type!=2) break;
                /* patch else sites to current position */
                for(size_t k=0;k<f->nelse;k++) cb_patch(out, f->else_sites[k], (uint32_t)(out->len - (f->else_sites[k]+4)));
                f->nelse=0;
                /* jmp to end placeholder */
