static void h_ge(ctx_t*c){ int32_t b=pop(c),a=pop(c); push(c,a>=b); }
static void h_load(ctx_t*c, int32_t off){
    int32_t addr=pop(c)+off;
    int32_t v=0;
    if(addr>=0 && (size_t)(addr+4)<=c->mem_size) memcpy(&v,c->memory+addr,4);
    push(c,v);
}
static void h_store(ctx_t*c, int32_t off){
    int32_t val=pop(c);
    int32_t addr=pop(c)+off;
    if(addr>=0 && (size_t)(addr+4)<=c->mem_size) memcpy(c->memory+addr,&val,4);
}

static wasm_ctx_t *GCTX;
static wasm_ctx_t *GMOD;
static void **GCOMPILED;
static size_t GNFUNCS;

static void h_call(ctx_t *c, int32_t idx){
    wasm_ctx_t *m=GMOD;
    if(!m || (size_t)idx >= m->nfuncs) return;
    size_t pc=m->func_params[idx];
    size_t lc=m->func_locals[idx];
    int32_t *locals=calloc(lc?lc:1,sizeof(int32_t));
    for(size_t i=pc;i>0;i--) locals[i-1]=pop(c);
    if(c->call_depth==c->call_cap){
        c->call_cap = c->call_cap? c->call_cap*2 : 8;
        c->saved_locals=realloc(c->saved_locals,c->call_cap*sizeof(int32_t*));
        c->saved_counts=realloc(c->saved_counts,c->call_cap*sizeof(size_t));
    }
    c->saved_locals[c->call_depth]=c->locals;
    c->saved_counts[c->call_depth]=c->local_count;
    c->call_depth++;
    c->locals=locals;
    c->local_count=lc;
    void (*fn)(ctx_t*) = (void(*)(ctx_t*))m->compiled[idx];
    if(fn) fn(c);
    c->call_depth--;
    c->locals=c->saved_locals[c->call_depth];
    c->local_count=c->saved_counts[c->call_depth];
    free(locals);
}

static int32_t h_if(ctx_t*c){ return pop(c); }
static int32_t h_br_if(ctx_t*c){ return pop(c); }

/* code buffer */
typedef struct { unsigned char *d; size_t len,cap; } cb_t;
static void cb_init(cb_t*b){ b->cap=1<<20; b->d=mmap(NULL,b->cap,PROT_READ|PROT_WRITE|PROT_EXEC,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); b->len=0; }
static void cb_emit(cb_t*b,const void*p,size_t n){
    if(b->len+n>b->cap){ exit(1); }
    memcpy(b->d+b->len,p,n); b->len+=n;
}
static void cb_byte(cb_t*b,unsigned char x){ cb_emit(b,&x,1); }
static void cb_u32(cb_t*b,uint32_t x){ cb_emit(b,&x,4); }
static void cb_u64(cb_t*b,uint64_t x){ cb_emit(b,&x,8); }
static void cb_patch(cb_t*b,size_t off,uint32_t val){ memcpy(b->d+off,&val,4); }

/* control frames */
typedef struct {
    int type; /* 0 block 1 loop 2 if */
    size_t start;
    size_t *else_sites; size_t nelse, capelse;
    size_t *end_sites; size_t nend, capend;
} cf_t;

/* leb128 */
static uint32_t read_leb(const unsigned char *p, size_t *i, size_t max){
    uint32_t result=0; int shift=0; unsigned char b;
    do {
        if(*i>=max) return 0;
        b=p[(*i)++];
        result |= (b & 0x7f) << shift;
        shift += 7;
    } while(b & 0x80);
    return result;
}
static int32_t read_sleb(const unsigned char *p, size_t *i, size_t max){
    int32_t result=0; int shift=0; unsigned char b;
    do {
        if(*i>=max) return 0;
        b=p[(*i)++];
        result |= (b & 0x7f) << shift;
        shift += 7;
        if(!(b&0x80)){ if((b&0x40) && shift<32) result |= -(1<<shift); }
    } while(b & 0x80);
    return result;
}
