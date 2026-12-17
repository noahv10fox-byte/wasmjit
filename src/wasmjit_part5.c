                break;
            }
            case 0x20: { /* local.get */
                uint32_t idx=read_leb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,idx);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_local_get); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x21: { /* local.set */
                uint32_t idx=read_leb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,idx);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_local_set); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x22: { /* local.tee */
                uint32_t idx=read_leb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,idx);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_local_tee); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x28: { /* i32.load */
                uint32_t align=read_leb(code,&ip,codesz);
                int32_t off=read_sleb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,(uint32_t)off);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_load); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x36: { /* i32.store */
                uint32_t align=read_leb(code,&ip,codesz);
                int32_t off=read_sleb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,(uint32_t)off);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_store); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x41: { /* i32.const */
                int32_t v=read_sleb(code,&ip,codesz);
                cb_byte(out,0xBE); cb_u32(out,(uint32_t)v);
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_push_const); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6A: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_add); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6B: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_sub); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6C: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_mul); cb_byte(out,0xFF); cb_byte(out,0xD0);
