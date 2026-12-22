// SPDX-License-Identifier: GPL-2.0-only
// --selftest only. Exercise the same physical bus used by the ARM guest.
// Temporary images have synthetic FileCore boot records, no OS files.
static int ide_test_image(char *name, unsigned pad)
{
    int fd = mkstemp(name);
    if (fd < 0) return -1;
    uint8_t boot[512] = {
        [3] = 0x20,                     // empty defect list terminator
        [0x1c0] = 9, 8, 2,              // 512 B, 8 sectors, two heads
        [0x1d2] = 2,                    // 128 KiB
        [511] = 53
    };
    int rc = ftruncate(fd, (256 + pad)*512) || ide_block_io(fd, boot, 6+pad, 1);
    if (close(fd) || rc) { unlink(name); return -1; }
    return 0;
}

static int rpc_ide_test(void)
{
    char boot[1024], demos[1024];
    const char *dir = getenv("TMPDIR");
    if (!dir || !*dir || access(dir, F_OK)) dir = access("/tmp", F_OK) ? "." : "/tmp";
    if (rpc_ide_count() || mmu || strlen(dir) > sizeof boot - 20) return -1;
    snprintf(boot, sizeof boot, "%s/riscpc4-XXXXXX", dir);
    snprintf(demos, sizeof demos, "%s/riscpc5-XXXXXX", dir);
    if (ide_test_image(boot, 0)) { perror("IDE test :4"); return -1; }
    if (ide_test_image(demos, 1)) { perror("IDE test :5"); unlink(boot); return -1; }
    const uint32_t base = 0x030107c0, alt = 0x03010fd8;
    unsigned line = 0;
    uint8_t mask = bank_b.mask;
#define IDE_CHECK(c) do { if (!(c)) { line = __LINE__; goto cleanup; } } while (0)
#define IDE_PUT(r,v) mem_write8(base + 4*(r), (v))
#define IDE_GET(r) mem_read8(base + 4*(r))
    bank_b.mask |= IOMD_IRQB_IDE;
    IDE_CHECK(!rpc_ide_open(boot, demos) && rpc_ide_count() == 2);
    int trial=ide_trial_mode();
    IDE_CHECK(!!ide_shadow==trial);
    IDE_CHECK((fcntl(rpc_ide.dev[0].fd,F_GETFL)&O_ACCMODE)==(trial ? O_RDONLY : O_RDWR));
    IDE_CHECK(rpc_ide.dev[1].skip == 1);
    mem_write8(alt, 4);
    IDE_CHECK(IDE_GET(7) == 0x80);
    mem_write8(alt, 0);
    IDE_CHECK(IDE_GET(7) == 0x40 && IDE_GET(1) == 1);
    IDE_PUT(6,0xb0);
    IDE_CHECK(IDE_GET(2) == 1 && IDE_GET(3) == 1 && !IDE_GET(4) && !IDE_GET(5));
    IDE_PUT(7,0xa1); // Probe ATAPI, expect ATA abort.
    rpc_ide_tick();
    IDE_CHECK(IDE_GET(7) == 0x41 && IDE_GET(1) == 4 && !rpc_ide.errors);
    mem_write8(alt, 2);
    IDE_PUT(7,0xec);
    IDE_CHECK(mem_read8(alt) == 0x80);
    rpc_ide_tick();
    IDE_CHECK(mem_read8(alt) == 0x48 && !(bank_b.status & 2));
    mem_write8(alt, 0);
    IDE_CHECK((bank_b.status & 2) && (arm.event & 1));
    IDE_CHECK(mem_read32(base+28) == 0x48484848 && !(bank_b.status & 2));
    uint32_t id[256];
    for (unsigned i = 0; i < 256; ++i) id[i] = mem_read32(base);
    IDE_CHECK(id[1] == 16 && id[3] == 2 && id[6] == 8 && id[60] == 256);
    IDE_CHECK(id[49] == 0x200 && !id[61] && IDE_GET(7) == 0x40);
    IDE_PUT(3,7);
    IDE_PUT(7,0x20);
    rpc_ide_tick();
    IDE_CHECK(IDE_GET(7) == 0x48);
    for (unsigned i = 0; i < 512; ++i) {
        uint8_t b = mem_read8(base+(i&1)); // byte lanes alias data port
        if (i == 0x1c0) IDE_CHECK(b == 9);
        if (i == 511) IDE_CHECK(b == 53);
    }
    puts("IDE self-test expects write-protected and out-of-range errors");
    IDE_PUT(2,1);
    IDE_PUT(7,0x30);
    IDE_CHECK(IDE_GET(7) == 0x41 && IDE_GET(1) == 4);
    mem_write32(base, 0xaaaaaaaa);
    IDE_CHECK(!rpc_ide.writes);
    IDE_PUT(6,0xe0);
    IDE_PUT(2,2);
    IDE_PUT(3,255);
    IDE_PUT(7,0x30);
    IDE_CHECK(IDE_GET(7) == 0x41 && IDE_GET(1) == 0x10 && rpc_ide.errors == 2);
    IDE_PUT(6,0xa1);
    IDE_PUT(3,8);
    IDE_PUT(7,0x30); // two sectors crossing CHS cylinder boundary
    IDE_CHECK(mem_read8(alt) == 0x48 && !(bank_b.status & 2));
    for (unsigned i = 0; i < 256; ++i) mem_write32(base, 0xfeed5000+i);
    IDE_CHECK(bank_b.status & 2);
    IDE_CHECK(IDE_GET(7) == 0x48 && IDE_GET(2) == 1 && IDE_GET(3) == 1);
    IDE_CHECK(IDE_GET(4) == 1 && IDE_GET(6) == 0xa0);
    for (unsigned i = 0; i < 512; ++i) mem_write8(base+(i&1),i);
    IDE_CHECK((bank_b.status & 2) && IDE_GET(7) == 0x40 && !IDE_GET(2));
    IDE_CHECK(rpc_ide.writes == 2);
    IDE_PUT(2,1);
    IDE_PUT(7,0x30);
    mem_write32(base,0x4567); // reset during an incomplete write
    mem_write8(alt,4);
    mem_write8(alt,0);
    if (trial) {
        // Read after controller reset, then verify discarding on close.
        IDE_CHECK(ide_dirty==2);
        IDE_PUT(6,0xe0);
        IDE_PUT(2,1);
        IDE_PUT(3,15);
        IDE_PUT(7,0x20);
        rpc_ide_tick();
        IDE_CHECK(IDE_GET(7)==0x48);
        for (unsigned i=0;i<256;++i) IDE_CHECK(mem_read32(base+0x1000)==0x5000+i);
    }
    IDE_CHECK(!rpc_ide_close() && !ide_shadow && !ide_dirty);
    IDE_CHECK(!rpc_ide_open(boot, NULL) && rpc_ide_count() == 1);
    IDE_PUT(6,0xb0);
    IDE_CHECK(!IDE_GET(7) && !IDE_GET(2) && !IDE_GET(3));
    IDE_PUT(6,0xe0);
    IDE_PUT(2,2);
    IDE_PUT(3,15);
    IDE_PUT(7,0x20);
    for (unsigned sec = 0; sec < 2; ++sec) {
        rpc_ide_tick();
        IDE_CHECK((bank_b.status & 2) && IDE_GET(7) == 0x48);
        for (unsigned i = 0; i < 256; ++i) {
            unsigned want = sec ? 0x100 + (i & 127)*0x202 : 0x5000+i;
            IDE_CHECK(mem_read32(base+0x1000) == (trial ? 0 : want));
        }
    }
    IDE_CHECK(rpc_ide.reads == 2 && IDE_GET(7) == 0x40 && !IDE_GET(2));
    IDE_PUT(3,0);
    IDE_PUT(7,0x40); // zero count means 256 sectors
    rpc_ide_tick();
    IDE_CHECK(rpc_ide.reads == 258 && !rpc_ide.errors && IDE_GET(7) == 0x40);
cleanup:
    bank_b.mask = mask;
    if (rpc_ide_close() && !line) line = __LINE__;
    if (unlink(boot) && !line) line = __LINE__;
    if (unlink(demos) && !line) line = __LINE__;
    if (line) fprintf(stderr, "IDE self-test failed at %u\n", line);
    else if (ide_trial_mode()) puts("PASS: temporary :4 readback, reset, discard and read-only files");
    else puts("PASS: IDE :4/:5, 16-bit PIO, CHS/LBA, IRQ, persistence, offset and read-only");
    return line ? -1 : 0;
#undef IDE_CHECK
#undef IDE_PUT
#undef IDE_GET
}

// Read-only preflight of the selected existing files. Exercise the real bus
// decoder and DRQ handoff, but never issue a write-sector command.
static int rpc_check_ide(const char *boot, const char *demos)
{
    if (rpc_ide_open(boot,demos)) return 1;
    const unsigned base = 0x030107c0;
    memset(slow,0xff,sizeof slow);
    int fail = 0;
    for (unsigned i = 0; i < rpc_ide_count(); ++i) {
        uint8_t sector[512];
        mem_write8(base+24,0xa0 | (i<<4));
        mem_write8(base+8,1);
        mem_write8(base+12,7); // CHS 0,0,7 is the FileCore boot block
        mem_write8(base+16,0);
        mem_write8(base+20,0);
        mem_write8(base+28,IDE_READ);
        rpc_ide_tick();
        if (mem_read8(base+28) != (IDE_RDY|IDE_DRQ)) { fail = 1; break; }
        for (unsigned word = 0; word < 256; ++word) {
            uint32_t v = mem_read32(base);
            sector[2*word] = v;
            sector[2*word+1] = v >> 8;
        }
        unsigned sum = 0;
        for (int j=510; j>=0; --j) sum = (sum & 255) + (sum >> 8) + sector[j];
        if ((uint8_t)sum != sector[511] || sector[0x1c0] != 9 ||
            mem_read8(base+28) != IDE_RDY) { fail = 1; break; }
        printf("PASS: IDE :%u PIO FileCore boot block, option %u\n",i+4,sector[0x1c7]);
    }
    if (rpc_ide_close()) fail = 1;
    if (fail) fprintf(stderr,"IDE preflight failed. Check image format.\n");
    return fail;
}
