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
#include "rpc_vga_disc.h"

typedef uint8_t disc_map[VGA_ZONES][512];

// A missing component permits fallback through Choices$Path. Reject a
// corrupt or different overriding file instead of patching an unused copy.
static int lookup(const disc_map map, const char *const *path, uint32_t type,
                  uint32_t length, uint32_t *ref)
{
    unsigned here=VGA_ROOT, parent=here;
    uint8_t e[26];
    for (; *path; ++path) {
        int found=vga_directory(0,map,here,parent,*path,e);
        if (found<=0) return found;
        int dir=path[1]!=NULL;
        if (!!(e[25]&8)!=dir || vga_le32(e+18)!=(dir ? 2048u:length)) return -1;
        if (!dir && (vga_le32(e+10)>>8)!=type) return -1;
        parent=here;
        here=vga_le32(e+22)&0xffffff;
    }
    *ref=here;
    return 1;
}

static int plan_copy(struct vga_fix *fix)
{
    static const char *const utility[]={"!Boot","Utils","AddToRMA",NULL};
    static const char *const paths[]={"Choices","SiteHook","RO370Hook",NULL};
    // Match the exact comment and following command in UniBoot 0.26.
    // The line following our argument remains a comment. No argument padding.
    static const char marker[]="| This line turns the hourglass off at the end of the boot sequence:\n";
    static const char next[]="/Boot:Library.HOff\n";
    static const char request[]="/Boot:Utils.AddToRMA 132\n|";
    enum { OFFSET=1191, LENGTH=1713, LOCAL=OFFSET%512 };
    _Static_assert(sizeof request<sizeof marker && LOCAL+sizeof marker+sizeof next<=512,
                   "single-sector replacement");
    disc_map map;
    uint8_t b[512];
    uint32_t ref;
    if (vga_map_read(0,map) || map[0][4+7]!=2 || ide_block_io(0,b,6,0)) return -1;
    unsigned sum=0;
    for (int i=510;i>=0;--i) sum=(sum&255)+(sum>>8)+b[i];
    if ((uint8_t)sum!=b[511] || memcmp(b+0x1c0,map[0]+4,20)) return -1;

    // Check the command ABI in the stock 148-byte Utility. Check for
    // XOS_ReadUnsigned, area 1, the KiB shift and XOS_ChangeDynamicArea.
    if (lookup(map,utility,0xfffffc,148,&ref)!=1) return -1;
    int sector=vga_sector(map,ref,0);
    if (sector<0 || ide_block_io(0,b,sector,0) ||
        vga_le32(b+8)!=0xef020021 || vga_le32(b+20)!=0xe3a00001 ||
        vga_le32(b+24)!=0xe1a01502 || vga_le32(b+28)!=0xef02002a) return -1;

    for (unsigned i=0;paths[i];++i) {
        const char *path[]={"!Boot",paths[i],"Boot","Desktop",NULL};
        int found=lookup(map,path,0xffffea,LENGTH,&ref);
        if (found<0) return -1;
        if (!found) continue;
        char data[2048];
        int sectors[4];
        for (int j=0;j<4;++j) {
            int s=vga_sector(map,ref,j);
            if (s<0 || s==sector || ide_block_io(0,(uint8_t *)data+j*512,s,0)) return -1;
            for (int k=0;k<j;++k) if (s==sectors[k]) return -1;
            sectors[j]=s;
        }
        data[LENGTH]=0;
        if (memchr(data,0,LENGTH) || strcasestr(data,"AddToRMA") ||
            data[OFFSET-1]!='\n' || memcmp(data+OFFSET,marker,sizeof marker-1) ||
            memcmp(data+OFFSET+sizeof marker-1,next,sizeof next-1)) return -1;
        fix->sector=sectors[OFFSET/512];
        memcpy(fix->before,data+OFFSET-LOCAL,512);
        memcpy(fix->after,fix->before,512);
        memset(fix->after+LOCAL,' ',sizeof marker-2);
        memcpy(fix->after+LOCAL,request,sizeof request-1);
        printf("Auto-RMA: !Boot.%s.Boot.Desktop +132 KiB via guest AddToRMA\n",paths[i]);
        return 0;
    }
    return -1;
}

// Restore only the known 3.70 VRAM profile in the disposable copy.
// Choices and SiteHook override RO370Hook. Never sidestep a custom file.
static int plan_svga(struct vga_fix *fix)
{
    static const char *const paths[]={"Choices","SiteHook","RO370Hook",NULL};
    static const char target[]=
        "LoadModeFile BootResources:Configure.Monitors.Acorn.AKF60\n"
        "WimpMode X800 Y600 C256\n";
    static const char migrated[]=
        "|oadModeFile BootResources:Configure.Monitors.Acorn.AKF60\n"
        "WimpMode 28            \n";
    _Static_assert(sizeof target==sizeof migrated && sizeof target<512,"fixed profile size");
    disc_map map;
    if (vga_map_read(0,map)) return -1;
    for (unsigned i=0;paths[i];++i) {
        const char *path[]={"!Boot",paths[i],"Boot","PreDesk","Configure","VRAM",NULL};
        uint32_t ref;
        int found=lookup(map,path,0xffffeb,sizeof target-1,&ref);
        if (found<0) return -1;
        if (!found) continue;
        int sector=vga_sector(map,ref,0);
        if (sector<0 || ide_block_io(0,fix->before,sector,0)) return -1;
        if (memcmp(fix->before,migrated,sizeof migrated-1) &&
            memcmp(fix->before,target,sizeof target-1)) return -1;
        fix->sector=sector;
        memcpy(fix->after,fix->before,512);
        memcpy(fix->after,target,sizeof target-1);
        printf("SVGA: !Boot.%s.Boot.PreDesk.Configure.VRAM AKF60 800x600/8\n",paths[i]);
        return 0;
    }
    return -1;
}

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
        flock(0,LOCK_EX|LOCK_NB) || plan_copy(&fixes[0])) {
        fputs("Auto-RMA: Need an idle HD4-46 image with the original UniBoot 0.26 Desktop and AddToRMA.\n",stderr);
        return 1;
    }
    if (svga && (plan_svga(&fixes[1]) || fixes[0].sector==fixes[1].sector)) {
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
