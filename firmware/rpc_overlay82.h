// SPDX-License-Identifier: GPL-2.0-only
// Read-only sector plans shared by the standalone auto71 copier and IDE :4.
// Callers supply a locked O_RDONLY descriptor, never a path or a guest LBA.
#ifndef RPC_OVERLAY82_H
#define RPC_OVERLAY82_H
#include <strings.h>
#include "rpc_vga_disc.h"

typedef uint8_t rpc_overlay_map82[VGA_ZONES][512];

// A missing component permits fallback through Choices$Path. Reject a
// corrupt or different overriding file instead of patching an unused copy.
static int rpc_overlay_lookup82(int fd, const rpc_overlay_map82 map, const char *const *path, uint32_t type,
                  uint32_t length, uint32_t *ref)
{
    unsigned here=VGA_ROOT, parent=here;
    uint8_t e[26];
    for (; *path; ++path) {
        int found=vga_directory(fd,map,here,parent,*path,e);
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

static int rpc_overlay_rma82(int fd, struct vga_fix *fix)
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
    rpc_overlay_map82 map;
    uint8_t b[512];
    uint32_t ref;
    if (vga_map_read(fd,map) || map[0][4+7]!=2 || ide_block_io(fd,b,6,0)) return -1;
    unsigned sum=0;
    for (int i=510;i>=0;--i) sum=(sum&255)+(sum>>8)+b[i];
    if ((uint8_t)sum!=b[511] || memcmp(b+0x1c0,map[0]+4,20)) return -1;

    // Check the command ABI in the stock 148-byte Utility. Check for
    // XOS_ReadUnsigned, area 1, the KiB shift and XOS_ChangeDynamicArea.
    if (rpc_overlay_lookup82(fd,map,utility,0xfffffc,148,&ref)!=1) return -1;
    int sector=vga_sector(map,ref,0);
    if (sector<0 || ide_block_io(fd,b,sector,0) ||
        vga_le32(b+8)!=0xef020021 || vga_le32(b+20)!=0xe3a00001 ||
        vga_le32(b+24)!=0xe1a01502 || vga_le32(b+28)!=0xef02002a) return -1;

    for (unsigned i=0;paths[i];++i) {
        const char *path[]={"!Boot",paths[i],"Boot","Desktop",NULL};
        int found=rpc_overlay_lookup82(fd,map,path,0xffffea,LENGTH,&ref);
        if (found<0) return -1;
        if (!found) continue;
        char data[2048];
        int sectors[4];
        for (int j=0;j<4;++j) {
            int s=vga_sector(map,ref,j);
            if (s<0 || s==sector || ide_block_io(fd,(uint8_t *)data+j*512,s,0)) return -1;
            for (int k=0;k<j;++k) if (s==sectors[k]) return -1;
            sectors[j]=s;
        }
        data[LENGTH]=0;
        // The firmware and the standalone copier use the same test. Avoid
        // making the firmware depend on the GNU-only strcasestr prototype.
        for (unsigned j=0;j+8<=LENGTH;++j)
            if (!strncasecmp(data+j,"AddToRMA",8)) return -1;
        if (memchr(data,0,LENGTH) ||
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

// Restore only the known 3.70 VRAM profile in the disposable guest view.
// Choices and SiteHook override RO370Hook. Never sidestep a custom file.
static int rpc_overlay_svga82(int fd, struct vga_fix *fix)
{
    static const char *const paths[]={"Choices","SiteHook","RO370Hook",NULL};
    static const char target[]=
        "LoadModeFile BootResources:Configure.Monitors.Acorn.AKF60\n"
        "WimpMode X800 Y600 C256\n";
    static const char migrated[]=
        "|oadModeFile BootResources:Configure.Monitors.Acorn.AKF60\n"
        "WimpMode 28            \n";
    _Static_assert(sizeof target==sizeof migrated && sizeof target<512,"fixed profile size");
    rpc_overlay_map82 map;
    if (vga_map_read(fd,map)) return -1;
    for (unsigned i=0;paths[i];++i) {
        const char *path[]={"!Boot",paths[i],"Boot","PreDesk","Configure","VRAM",NULL};
        uint32_t ref;
        int found=rpc_overlay_lookup82(fd,map,path,0xffffeb,sizeof target-1,&ref);
        if (found<0) return -1;
        if (!found) continue;
        int sector=vga_sector(map,ref,0);
        if (sector<0 || ide_block_io(fd,fix->before,sector,0)) return -1;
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

#endif
