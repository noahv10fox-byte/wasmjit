                break;
            }
            case 0x6D: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_divs); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x6F: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_rems); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x71: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_and); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x72: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_or); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x73: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_xor); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x74: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_shl); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x75: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_shr); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x79: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_eqz); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x7A: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_eq); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x7B: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_ne); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x7C: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_lt); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x7E: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_gt); cb_byte(out,0xFF); cb_byte(out,0xD0);
                break;
            }
            case 0x80: {
                cb_byte(out,0x48); cb_byte(out,0x89); cb_byte(out,0xDF); cb_byte(out,0x48); cb_byte(out,0xB8); cb_u64(out,(uint64_t)h_le); cb_byte(out,0xFF); cb_byte(out,0xD0);
