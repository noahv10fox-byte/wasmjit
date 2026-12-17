                break;
            }
            case 0x81: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_le); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x82: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_ge); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x83: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_ge); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            default:
                /* skip unknown by breaking */
                break;
        }
        /* For arithmetic ops we need emit calls; handle after switch? We'll instead handle in cases. The above 'case 0x6A' broken; redo below by not using. */
    }
    /* If ip reached end without explicit end, append ret */
    cb_byte(out,0x5B); cb_byte(out,0xC3);
    return 0;
}

/* The above switch omitted arithmetic. We'll patch by replacing file? Instead, let's not use this compile_func; write a corrected one? We'll instead implement arithmetic before default via cases. The current code has case 0x6A with break and no emit. Need fix. We'll do string replace after writing? Better rewrite compile_func arithmetic cases. */

/* We'll instead append a corrected compile_func? Can't duplicate. Let's use str_replace to insert arithmetic cases. */

wasm_ctx_t *wasm_load(const char *path){
    int fd=open(path,O_RDONLY);
    if(fd<0) return NULL;
    struct stat st; fstat(fd,&st);
    wasm_ctx_t *w=calloc(1,sizeof(*w));
    w->file_size=st.st_size;
    w->file=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if(w->file==MAP_FAILED){ free(w); return NULL; }
    /* validate header */
    if(w->file_size<8 || memcmp(w->file,"\x00""asm",4)!=0){ wasm_free(w); return NULL; }
    /* type section */
    size_t ts,te;
    if(find_section(w,1,&ts,&te)){
        size_t i=ts;
        uint32_t n=read_leb(w->file,&i,te);
        w->ntypes=n;
        w->type_params=calloc(n,sizeof(uint32_t));
        w->type_results=calloc(n,sizeof(uint32_t));
        for(size_t t=0;t<n;t++){
            unsigned char form=w->file[i++];
            (void)form;
            uint32_t pc=read_leb(w->file,&i,te);
            w->type_params[t]=pc;
            for(uint32_t k=0;k<pc;k++) i++; /* skip valtypes (assume i32) */
            uint32_t rc=read_leb(w->file,&i,te);
            w->type_results[t]=rc;
            for(uint32_t k=0;k<rc;k++) i++;
        }
    }
    /* function section */
    size_t fs,fe;
    if(find_section(w,3,&fs,&fe)){
        size_t i=fs;
        uint32_t n=read_leb(w->file,&i,fe);
        w->nfuncs=n;
        w->func_type=calloc(n,sizeof(uint32_t));
        for(size_t f=0;f<n;f++) w->func_type[f]=read_leb(w->file,&i,fe);
