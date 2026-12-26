// SPDX-License-Identifier: GPL-2.0-only
// Build one disposable HD4-46 test image from a locked, read-only stdin.
// Keep the FileCore namespace, allocation maps and lengths byte-identical.
// UniBoot already uses AddToRMA in BootRun. Ask the same guest utility for
// 33 more pages once at Desktop completion, after the early boot requests.
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static int ide_block_io(int fd, uint8_t *block, uint32_t sector, int writing)
{
    return writing || pread(fd,block,512,(off_t)sector*512)!=512;
}
#include "rpc_overlay82.h"

static int copy_image(int dst, const struct vga_fix *fixes, unsigned count)
{
    enum { CHUNK=128*1024 };
    static uint8_t block[CHUNK], actual[CHUNK];
    for (unsigned offset=0; offset<VGA_SECTORS*512; offset+=CHUNK) {
        if (pread(0,block,CHUNK,offset)!=CHUNK) return -1;
        for (unsigned i=0;i<count;++i) {
            unsigned p=fixes[i].sector*512-offset;
            if (p<CHUNK) {
                if (memcmp(block+p,fixes[i].before,512)) return -1;
                memcpy(block+p,fixes[i].after,512);
            }
        }
        if (pwrite(dst,block,CHUNK,offset)!=CHUNK ||
            pread(dst,actual,CHUNK,offset)!=CHUNK || memcmp(block,actual,CHUNK)) return -1;
    }
    return fsync(dst);
}

int main(int argc, char **argv)
{
    (void)rpc_vga_plan; // share the read-only directory parser
    struct stat st;
    struct vga_fix fixes[2];
    int svga=argc==3 && !strcmp(argv[2],"--svga");
    if ((argc!=2 && !svga) || fstat(0,&st) || !S_ISREG(st.st_mode) ||
        st.st_size!=VGA_SECTORS*512 || (fcntl(0,F_GETFL)&O_ACCMODE)!=O_RDONLY ||
        flock(0,LOCK_EX|LOCK_NB) || rpc_overlay_rma82(0,&fixes[0])) {
        fputs("Auto-RMA: Need an idle HD4-46 image with the original UniBoot 0.26 Desktop and AddToRMA.\n",stderr);
        return 1;
    }
    if (svga && (rpc_overlay_svga82(0,&fixes[1]) || fixes[0].sector==fixes[1].sector)) {
        fputs("SVGA: Unknown VRAM profile. Try RiscPC_VGA73 instead.\n",stderr);
        return 1;
    }
    int out=open(argv[1],O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if (out<0) { perror(argv[1]); return 1; }
    int bad=copy_image(out,fixes,svga ? 2 : 1);
    if (close(out) || bad) {
        fputs("Auto-RMA: Copy or readback failed. Check free space.\n",stderr);
        unlink(argv[1]);
        return 1;
    }
    puts("Auto-RMA: verified temporary copy. Check RMA resize_request in the guest log.");
    return 0;
}
