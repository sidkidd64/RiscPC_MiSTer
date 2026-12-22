// SPDX-License-Identifier: GPL-2.0-only
// Memory headroom is a preflight estimate, not a reservation by Linux.
static int rpc_room_for_256(void)
{
    FILE *f=fopen("/proc/meminfo","r");
    unsigned kb=0;
    if (f) {
        char line[160];
        while (fgets(line,sizeof line,f))
            if (sscanf(line,"MemAvailable: %u",&kb)==1) break;
        fclose(f);
    }
    printf("HPS MemAvailable=%u KiB before 256 MiB allocation\n",kb);
    if (kb<320u*1024) {
        fputs("Need 320 MiB available for this test. Stop the desktop first.\n",stderr);
        return 0;
    }
    return 1;
}

// Check known incompatible ROM before handing off to MiSTer. Unknown ROMs
// remain experiments. This tests the directory headers, not a version string.
static int rpc_check_rom(void)
{
    if (rpc_ram_bytes==RPC_RAM_MAX && module_title(0x0faf2c,"WindowManager") &&
        module_title(0x10e63c,"Desktop")) {
        fputs("Recognised RISC OS 3.70. Use 128 MiB or RiscPC_RAMtest.\n",stderr);
        return 1;
    }
    return 0;
}

static int rpc_profile_check(const char *rom)
{
    if (!rpc_select_ram(getenv("RISCPC_RAM_MB")) ||
        (rpc_ram_bytes==RPC_RAM_MAX && !rpc_room_for_256())) return 1;
    image=calloc(1,ROM_WINDOW);
    if (!image) return 1;
    load_rom(rom);
    int rc=rpc_check_rom();
    free(image);
    image=NULL;
    if (!rc) printf("Profile %s, %u MiB RAM, 2 MiB VRAM, ROM %s\n",
                    rpc_profile->label,rpc_ram_bytes/MIB,rom);
    return rc;
}

// Touch every word of both SIMMs and VRAM via the guest physical map.
// Complete each pass before reading back, so aliased banks cannot pass.
static int rpc_ram_test(void)
{
    int lock=open("/tmp/icebird-live.lock",O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (lock<0 || flock(lock,LOCK_EX|LOCK_NB)) {
        fputs("Cannot lock RAM test. Stop RiscPC first.\n",stderr);
        if (lock>=0) close(lock);
        return 1;
    }
    int rc=1;
    if (!rpc_select_ram("256") || !rpc_room_for_256()) goto done;
    main_ram=calloc(1,rpc_ram_bytes);
    video=calloc(1,2*MIB);
    if (!main_ram || !video) { perror("RAM test allocation"); goto done; }
    for (unsigned pass=0;pass<2;pass++) {
        uint32_t mask=pass ? 0x5a5a5a5au : 0xa5a5a5a5u;
        for (unsigned rd=0;rd<2;rd++) {
            for (unsigned bank=0;bank<3;bank++) {
                uint32_t start=bank<2 ? RAM+bank*128*MIB : VRAM;
                uint32_t end=start+(bank<2 ? 128u : 2u)*MIB;
                for (uint32_t a=start;a<end;a+=4) {
                    volatile uint32_t *p=word(a,!rd);
                    uint32_t want=(a*2654435761u)^mask;
                    if (!rd) *p=want;
                    else if (*p!=want) {
                        fprintf(stderr,"FAIL: pa=%08x expected=%08x got=%08x\n",a,want,*p);
                        goto done;
                    }
                }
            }
        }
        printf("RAM pass %u/2 verified 67633152 words\n",pass+1);
        fflush(stdout);
    }
    if (word(VRAM+2*MIB,0)!=video || word(VRAM+16*MIB-4,0)!=video+2*MIB/4-1) {
        fputs("FAIL: VRAM alias\n",stderr);
        goto done;
    }
    puts("PASS: 256 MiB RAM (2 x 128) + 2 MiB VRAM, physical map, no ROM or HDD");
    rc=0;
done:
    free(main_ram); main_ram=NULL;
    free(video); video=NULL;
    close(lock);
    return rc;
}
