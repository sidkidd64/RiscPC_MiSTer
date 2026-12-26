// SPDX-License-Identifier: GPL-2.0-only
// Build independently of the JIT. Only IRQ delivery is stubbed.
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
static struct { unsigned status; } bank_b;
enum { IOMD_IRQB_IDE=2 };
static void sync_lines(void) {}
#include "rpc_ide.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"Overlay82 line %d: %s\n",__LINE__,#x); exit(2); } } while (0)
static void address(unsigned drive, uint32_t lba, int cmd)
{
    CHECK(rpc_ide_port(0x1f0));
    rpc_ide_io(0x1f6,1,0xe0 | drive<<4 | (lba>>24));
    rpc_ide_io(0x1f2,1,1);
    rpc_ide_io(0x1f3,1,lba);
    rpc_ide_io(0x1f4,1,lba>>8);
    rpc_ide_io(0x1f5,1,lba>>16);
    rpc_ide_io(0x1f7,1,cmd);
    rpc_ide_tick();
}

int main(int argc, char **argv)
{
    if (argc!=4) return 2;
    (void)rpc_vga_plan;
    const char *opt=getenv("RISCPC_OVERLAY82");
    int bad=rpc_ide_open(argv[1],strcmp(argv[2],"-") ? argv[2] : NULL);
    if (!strcmp(argv[3],"-")) {
        CHECK(bad && !rpc_ide_count() && !ide_shadow && !ide_dirty);
        return 0;
    }
    CHECK(!bad && ide_shadow && opt && rpc_ide_count()==1u+!!strcmp(argv[2],"-"));
    unsigned patches=!strcmp(opt,"rma") ? 2 : !strcmp(opt,"vga");
    CHECK(ide_dirty==patches && !rpc_ide.writes && !rpc_ide.reads);
    for (unsigned i=0;i<rpc_ide_count();i++) {
        int flags=fcntl(rpc_ide.dev[i].fd,F_GETFL);
        CHECK(flags>=0 && (flags&O_ACCMODE)==O_RDONLY);
    }
    int fd=open(argv[3],O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    struct stat s;
    CHECK(fd>=0 && !fstat(fd,&s) && s.st_size==VGA_SECTORS*512);
    const uint8_t *expected=mmap(NULL,s.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    CHECK(expected!=MAP_FAILED);
    // Compare every sector the guest can see to the independently copied image.
    uint32_t target=6;
    for (unsigned lba=0;lba<VGA_SECTORS;++lba) {
        rpc_ide.lba=lba;
        CHECK(!ide_sector(&rpc_ide.dev[0],0));
        CHECK(!memcmp(rpc_ide.block,expected+512*lba,512));
        if (ide_shadow_slot(lba)->data) target=lba;
    }
    if (rpc_ide_count()==2) {
        address(1,6,IDE_READ);
        CHECK(rpc_ide_io(0x1f7,0,0)==(IDE_RDY|IDE_DRQ));
        uint8_t sec[512];
        CHECK(!ide_block_io(rpc_ide.dev[1].fd,sec,6,0));
        for (unsigned i=0;i<256;i++)
            CHECK(rpc_ide_data(0,0)==(sec[2*i]|sec[2*i+1]<<8));
        address(1,6,IDE_WRITE);
        CHECK(rpc_ide_io(0x1f7,0,0)==(IDE_RDY|IDE_ERR));
        CHECK(ide_dirty==patches);
    }
    // A guest may overwrite a seeded sector. Reset must retain the change.
    address(0,target,IDE_WRITE);
    CHECK(rpc_ide_io(0x1f7,0,0)==(IDE_RDY|IDE_DRQ));
    for (unsigned i=0;i<256;i++) rpc_ide_data(1,0xa500+i);
    CHECK(rpc_ide.writes==1 && ide_dirty==(patches ? patches : 1));
    ide_reset();
    address(0,target,IDE_READ);
    for (unsigned i=0;i<256;i++) CHECK(rpc_ide_data(0,0)==0xa500+i);

    // Hash collisions must not drop seeded sectors or permit spill to disk.
    for (unsigned lba=0;ide_dirty<IDE_TEMP_MAX;lba++) {
        CHECK(lba<rpc_ide.dev[0].sectors);
        rpc_ide.lba=lba;
        if (!ide_shadow_slot(lba)->data) CHECK(!ide_sector(&rpc_ide.dev[0],1));
    }
    rpc_ide.lba=VGA_SECTORS-1;
    CHECK(!ide_shadow_slot(rpc_ide.lba)->data && ide_sector(&rpc_ide.dev[0],1));
    CHECK(!rpc_ide_close() && !ide_dirty && !ide_shadow);
    CHECK(!rpc_ide_open(argv[1],NULL) && ide_dirty==patches);
    rpc_ide.lba=target;
    CHECK(!ide_sector(&rpc_ide.dev[0],0));
    CHECK(!memcmp(rpc_ide.block,expected+512*target,512));
    CHECK(!rpc_ide_close() && !munmap((void *)expected,s.st_size) && !close(fd));
    printf("PASS: overlay82=%s 262144 sectors, PIO, limits and reopen\n",opt);
    return 0;
}
