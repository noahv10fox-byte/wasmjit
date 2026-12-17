                cb_byte(out,0xE9); size_t site=out->len; cb_u32(out,0);
                if(f->capend==0){ f->capend=8; f->end_sites=malloc(f->capend*sizeof(size_t)); }
                f->end_sites[f->nend++]=site;
                break;
            }
            case 0x0B: { /* end */
                if(nframes==0){
                    /* function end: ret */
                    cb_byte(out,0x5B); cb_byte(out,0xC3);
                    break;
                }
                cf_t *f=&frames[--nframes];
                /* patch end sites */
                for(size_t k=0;k<f->nend;k++) cb_patch(out, f->end_sites[k], (uint32_t)(out->len - (f->end_sites[k]+4)));
                free(f->else_sites); free(f->end_sites);
                break;
            }
            case 0x0C: { /* br */
                uint32_t depth=read_leb(code,&ip,codesz);
                if(depth >= (uint32_t)nframes) break;
                cf_t *f=&frames[nframes-1-depth];
                if(f->type==1){
                    /* loop: jump back to start */
                    cb_byte(out,0xE9); size_t site=out->len; cb_u32(out,0);
                    cb_patch(out,site, (uint32_t)(f->start - (site+4)));
                } else {
                    /* block/if: jump to end */
                    cb_byte(out,0xE9); size_t site=out->len; cb_u32(out,0);
                    if(f->capend==0){ f->capend=8; f->end_sites=malloc(f->capend*sizeof(size_t)); }
                    f->end_sites[f->nend++]=site;
                }
                break;
            }
            case 0x0D: { /* br_if */
                uint32_t depth=read_leb(code,&ip,codesz);
                /* pop condition */
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_br_if); cb_byte(out,0xFF); cb_byte(out,0xD0);
                /* test eax,eax */
                cb_byte(out,0x85); cb_byte(out,0xC0);
                if(depth >= (uint32_t)nframes) break;
                cf_t *f=&frames[nframes-1-depth];
                if(f->type==1){
                    /* jnz to loop start */
                    cb_byte(out,0x0F); cb_byte(out,0x85); size_t site=out->len; cb_u32(out,0);
                    cb_patch(out,site, (uint32_t)(f->start - (site+4)));
                } else {
                    cb_byte(out,0x0F); cb_byte(out,0x85); size_t site=out->len; cb_u32(out,0);
                    if(f->capend==0){ f->capend=8; f->end_sites=malloc(f->capend*sizeof(size_t)); }
                    f->end_sites[f->nend++]=site;
                }
                break;
            }
            case 0x0F: /* return */
                cb_byte(out,0x5B); cb_byte(out,0xC3);
                break;
            case 0x10: { /* call */
                uint32_t idx=read_leb(code,&ip,codesz);
                /* mov esi, idx */
                cb_byte(out,0xBE); cb_u32(out,idx);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_call); cb_byte(out,0xFF); cb_byte(out,0xD0);
