// SPDX-License-Identifier: GPL-2.0-only
// Read-only, deliberately narrow FileCore lookup for the 128 MiB discs
// made by adfs.py. A used disc may have shared fragments and an older
// backup map. Never search for strings in unallocated space or user files.
#ifndef RPC_VGA_DISC_H
#define RPC_VGA_DISC_H
struct vga_fix {
    uint32_t sector;
    uint8_t before[512], after[512];
};

enum { VGA_ZONES = 65, VGA_BITS = 4064, VGA_MAP = 32*VGA_BITS - 480,
       VGA_ROOT = 0x283, VGA_SECTORS = 262144 };

static uint32_t vga_le32(const uint8_t *p)
{
    return p[0] | p[1]<<8 | p[2]<<16 | (uint32_t)p[3]<<24;
}

static uint8_t vga_fold(uint32_t v)
{
    return v ^ (v>>8) ^ (v>>16) ^ (v>>24);
}

static int vga_map_read(int fd, uint8_t map[][512])
{
    uint8_t cross = 0;
    for (unsigned zone = 0; zone < VGA_ZONES; ++zone) {
        uint8_t *b = map[zone];
        if (ide_block_io(fd,b,VGA_MAP+zone,0)) return -1;
        uint64_t sum = 0;
        for (int i = 508; i >= 0; i -= 4) {
            uint32_t word = vga_le32(b+i);
            if (!i) word &= ~255u;
            sum = (uint32_t)sum + (sum>>32) + word;
        }
        if (vga_fold((uint32_t)sum) != b[0]) return -1;
        cross ^= b[3];
    }
    const uint8_t *r = map[0] + 4;
    if (cross != 255 || r[0] != 9 || r[4] != 15 || r[5] != 9 ||
        r[9] != VGA_ZONES || r[10] != 32 || r[11] != 0 ||
        vga_le32(r+12) != VGA_ROOT || vga_le32(r+16) != VGA_SECTORS*512 ||
        vga_le32(r+36) || r[40] || r[41] || r[42] || vga_le32(r+44))
        return -1;
    return 0;
}

// Each fragment begins with a 15-bit ID and ends with a set bit. At
// freelink positions the ID is instead a relative link to the next hole.
static int vga_sector(const uint8_t map[][512], unsigned ref, unsigned offset)
{
    unsigned id = ref >> 8, zone = id == 2 ? 32 : id / (VGA_BITS/16);
    if (id < 2 || zone >= VGA_ZONES) return -1;
    if (ref & 255) offset += (ref & 255) - 1;
    for (unsigned n = 0; n < VGA_ZONES; ++n, zone = (zone+1)%VGA_ZONES) {
        const uint8_t *b = map[zone];
        unsigned pos = zone ? 32 : 512;
        unsigned limit = zone == VGA_ZONES-1 ? 512+VGA_SECTORS-zone*VGA_BITS : 4096;
        unsigned freepos = 8 + ((b[1] | b[2]<<8) & 0x7fff);
        while (pos < limit) {
            if (limit-pos < 16 || (freepos != 8 && freepos < pos)) return -1;
            const uint8_t *p = b + pos/8;
            unsigned bits = p[0] | p[1]<<8;
            if (pos%8 > 1) bits |= p[2]<<16;
            unsigned frag = (bits >> (pos%8)) & 0x7fff;
            unsigned end = pos+15;
            while (end < limit && !(b[end/8] & (1u << (end%8)))) ++end;
            if (end == limit) return -1;
            ++end;
            if (pos == freepos) {
                freepos = frag ? pos+frag : 8;
            } else if (frag == id) {
                if (offset < end-pos) {
                    unsigned sector = zone*VGA_BITS + pos-512 + offset;
                    if (sector < 16 || sector >= VGA_SECTORS ||
                        (sector >= VGA_MAP && sector < VGA_MAP+2*VGA_ZONES)) return -1;
                    return (int)sector;
                }
                offset -= end-pos;
            }
            pos = end;
        }
    }
    return -1;
}

static int vga_directory(int fd, const uint8_t map[][512], unsigned ref,
                         unsigned parent, const char *name, uint8_t entry[26])
{
    uint8_t dir[2048];
    for (unsigned i = 0; i < 4; ++i) {
        int s = vga_sector(map,ref,i);
        if (s < 0 || ide_block_io(fd,dir+512*i,s,0)) return -1;
    }
    if (memcmp(dir+1,"Nick",4) || memcmp(dir,dir+2042,5) ||
        (vga_le32(dir+2010) & 0xffffff) != parent || dir[2007] || dir[2008] || dir[2009])
        return -1;
    unsigned end = 5, found = 0, len = strlen(name);
    while (end < 2007 && dir[end]) {
        if ((len == 10 || dir[end+len] <= 32) &&
            !strncasecmp((const char *)dir+end,name,len)) {
            if (found) return -1;
            memcpy(entry,dir+end,26);
            found = 1;
        }
        end += 26;
    }
    // Nick checksum covers whole words, remaining single bytes, then
    // nine tail words starting one byte after the last-entry marker.
    uint32_t check = 0;
    unsigned i = 0;
    for (; i+4 <= end; i += 4)
        check = (check>>13 | check<<19) ^ vga_le32(dir+i);
    for (; i < end; ++i)
        check = (check>>13 | check<<19) ^ dir[i];
    for (i = 2008; i < 2044; i += 4)
        check = (check>>13 | check<<19) ^ vga_le32(dir+i);
    if (vga_fold(check) != dir[2047]) return -1;
    return found;
}

static int rpc_vga_plan(int fd, struct vga_fix fixes[4])
{
    static const char monitor[] = "oadModeFile BootResources:Configure.Monitors.Acorn.AKF60\n";
    static const char *const modes[] = {"WimpMode X800 Y600 C256\n", "WimpMode X1024 Y768 C256\n"};
    static const char command[] = "WimpMode 28";
    uint8_t map[VGA_ZONES][512];
    if (vga_map_read(fd,map)) return -1;
    int count = 0;
    for (int index = 0; index < 4; ++index) {
        const char *path[] = {"!Boot", index < 2 ? "RO370Hook" : "Choices",
                              "Boot", "PreDesk", "Configure", index%2 ? "NoVRAM" : "VRAM"};
        unsigned ref = VGA_ROOT, parent = ref;
        uint8_t e[26] = {0};
        unsigned depth;
        for (depth = 0; depth < 6; ++depth) {
            int found = vga_directory(fd,map,ref,parent,path[depth],e);
            if (found < 0) return -1;
            if (!found || ((e[25]&8) != 0) != (depth < 5)) break;
            if (depth < 5 && vga_le32(e+18) != 2048) return -1;
            parent = ref;
            ref = vga_le32(e+22) & 0xffffff;
        }
        const char *mode = modes[index%2];
        unsigned size = sizeof monitor + strlen(mode);
        if (depth != 6 || (vga_le32(e+10)>>8) != 0xffffeb ||
            vga_le32(e+18) != size) continue;
        int sector = vga_sector(map,ref,0);
        if (sector < 0) return -1;
        struct vga_fix *f = &fixes[count];
        if (ide_block_io(fd,f->before,sector,0)) return -1;
        if ((f->before[0] != 'L' && f->before[0] != '|') ||
            memcmp(f->before+1,monitor,sizeof monitor-1) ||
            memcmp(f->before+sizeof monitor,mode,strlen(mode))) continue;
        for (int j = 0; j < count; ++j)
            if (fixes[j].sector == (uint32_t)sector) return -1;
        f->sector = sector;
        memcpy(f->after,f->before,512);
        f->after[0] = '|';
        memset(f->after+sizeof monitor,' ',strlen(mode)-1);
        memcpy(f->after+sizeof monitor,command,sizeof command-1);
        ++count;
    }
    return count;
}
#endif
