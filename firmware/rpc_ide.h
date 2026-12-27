// SPDX-License-Identifier: GPL-2.0-only
// Primary Risc PC IDE channel. SuperIO ports, data bus width and IRQ as
// in the pinned RPCEmu mem.c, superio.c and ide.c. One PIO sector per DRQ.
// ADFS sees no host filesystem, only two already formatted image files.
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

_Static_assert(sizeof(off_t) >= 8, "Compile with _FILE_OFFSET_BITS=64");

enum {
    IDE_ERR = 1, IDE_DRQ = 8, IDE_RDY = 0x40, IDE_BSY = 0x80,
    IDE_ABORT = 4, IDE_NO_SECTOR = 0x10, IDE_UNC = 0x40,
    IDE_READ = 0x20, IDE_WRITE = 0x30, IDE_VERIFY = 0x40, IDE_ID = 0xec
};

struct ide_device {
    int fd;
    uint32_t sectors;
    unsigned skip, heads, spt;
    uint8_t status, error, feature, count, sector, lo, hi, select;
};

static struct {
    struct ide_device dev[2];
    unsigned drives, unit, ctrl, irq, busy, cmd, pos, logs;
    uint32_t lba;
    uint8_t block[512];
    unsigned long long reads, writes, errors;
} rpc_ide;

static unsigned rpc_ide_count(void) { return rpc_ide.drives; }

static void ide_interrupt(int level)
{
    rpc_ide.irq = level;
    if (level && !(rpc_ide.ctrl & 2)) bank_b.status |= IOMD_IRQB_IDE;
    else bank_b.status &= ~IOMD_IRQB_IDE;
    sync_lines();
}

static void ide_reset(void)
{
    rpc_ide.unit = rpc_ide.pos = rpc_ide.busy = rpc_ide.cmd = 0;
    for (unsigned i = 0; i < 2; ++i) {
        struct ide_device *d = rpc_ide.dev+i;
        d->feature = d->lo = d->hi = 0;
        d->count = d->sector = d->error = i < rpc_ide.drives;
        d->status = i < rpc_ide.drives ? IDE_RDY : 0;
        d->select = 0xa0 | (i << 4);
    }
    ide_interrupt(0);
}

// Experimental CPU and memory profiles share the user's discs. Keep
// up to 8 MiB of changed :4 sectors in memory. An open-addressed index
// bounds this cost independently of the size of the image.
#define IDE_TEMP_MAX 16384u
struct ide_shadow { uint32_t lba; uint8_t *data; };
static struct ide_shadow *ide_shadow;
static unsigned ide_dirty;
static int ide_trial_test;
static int ide_trial_mode(void)
{
    const char *cpu=getenv("RISCPC_CPU"), *ram=getenv("RISCPC_RAM_MB");
    return ide_trial_test || (cpu && strcmp(cpu,"SA110")) ||
                             (ram && strcmp(ram,"128"));
}

static int ide_flush(void)
{
    if (ide_shadow || !rpc_ide.drives || !rpc_ide.writes) return 0;
    int rc;
    do rc = fdatasync(rpc_ide.dev[0].fd); while (rc && errno == EINTR);
    if (rc) perror("IDE :4 flush");
    return rc;
}

static int rpc_ide_close(void)
{
    int rc = ide_flush();
    if (ide_shadow) {
        printf("Trial disc discarded %u temporary sectors\n",ide_dirty);
        for (unsigned i=0;i<2*IDE_TEMP_MAX;i++) free(ide_shadow[i].data);
        free(ide_shadow);
        ide_shadow=NULL;
        ide_dirty=0;
    }
    while (rpc_ide.drives) {
        if (close(rpc_ide.dev[--rpc_ide.drives].fd)) {
            perror("IDE close");
            rc = -1;
        }
    }
    ide_reset();
    return rc;
}

static void ide_exit(void)
{
    if (rpc_ide.drives) (void)rpc_ide_close();
}

static int ide_block_io(int fd, uint8_t *block, uint32_t index, int writing)
{
    off_t base = (off_t)index * 512;
    for (unsigned pos = 0; pos < 512;) {
        ssize_t n = writing ? pwrite(fd, block+pos, 512-pos, base+pos)
                            : pread(fd, block+pos, 512-pos, base+pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            if (!n) errno = EIO;
            return -1;
        }
        pos += (unsigned)n;
    }
    return 0;
}

#include "rpc_overlay82.h"

// Keep the initial UniBoot fixups and all subsequent IDE writes in the
// same bounded map. Seeding it does not count as guest disk activity.
static struct ide_shadow *ide_shadow_slot(uint32_t lba)
{
    unsigned mask=2*IDE_TEMP_MAX-1, i=(lba*2654435761u)&mask;
    while (ide_shadow[i].data && ide_shadow[i].lba != lba)
        i=(i+1)&mask;
    return &ide_shadow[i];
}

static int ide_shadow_put(struct ide_shadow *slot, uint32_t lba, const uint8_t *data)
{
    if (!slot->data) {
        if (ide_dirty >= IDE_TEMP_MAX || !(slot->data=malloc(512))) return -1;
        slot->lba=lba;
        ++ide_dirty;
    }
    memcpy(slot->data,data,512);
    return 0;
}

static int ide_seed82(const struct ide_device *d, int svga)
{
    struct vga_fix fixes[2];
    if (!ide_shadow || d->skip || d->sectors!=VGA_SECTORS ||
        (fcntl(d->fd,F_GETFL)&O_ACCMODE)!=O_RDONLY ||
        rpc_overlay_rma82(d->fd,&fixes[0])) return -1;
    if (svga && (rpc_overlay_svga82(d->fd,&fixes[1]) ||
                 fixes[0].sector==fixes[1].sector)) return -1;
    // The launcher only selects this with the bundled floppy. Replace
    // the first line of the verified guest copy. Keep the existing LF,
    // WimpMode, file length, metadata and source image intact.
    const char *mdf=getenv("RISCPC_MDF87");
    if (svga && mdf && !strcmp(mdf,"1")) {
        static const char old[]="LoadModeFile BootResources:Configure.Monitors.Acorn.AKF60";
        static const char load[]="LoadModeFile ADFS::0.$.IceModes\n|";
        _Static_assert(sizeof load<sizeof old,"mode command");
        if (memcmp(fixes[1].after,old,sizeof old-1)) return -1;
        memset(fixes[1].after,' ',sizeof old-1);
        memcpy(fixes[1].after,load,sizeof load-1);
        puts("IceModes: guest PreDesk loads ADFS::0.$.IceModes instead of AKF60");
    }
    for (int i=0;i<=svga;i++) {
        uint32_t lba=fixes[i].sector;
        uint8_t actual[512];
        if (lba>=d->sectors || ide_block_io(d->fd,actual,lba,0) ||
            memcmp(actual,fixes[i].before,512) ||
            ide_shadow_put(ide_shadow_slot(lba),lba,fixes[i].after)) return -1;
    }
    return 0;
}

// FileCore PRM, Boot blocks. Try the normal record at 0xdc0 and the
// historical RPCEmu variant with an extra 512 bytes before sector zero.
static int ide_geometry(struct ide_device *d, uint64_t bytes)
{
    unsigned matches = 0;
    for (unsigned pad = 0; pad <= 1; ++pad) {
        uint8_t buf[512];
        if (ide_block_io(d->fd, buf, 6+pad, 0)) return -1;
        unsigned sum = 0;
        for (int i = 510; i >= 0; --i) sum = (sum & 255) + (sum >> 8) + buf[i];
        const uint8_t *r = buf + 0x1c0;
        if ((uint8_t)sum != buf[511] || r[0] != 9 || !r[1] || !r[2] ||
            r[2] > 16 || r[3]) continue;
        uint64_t sectors = bytes/512 - pad;
        uint64_t size = 0;
        for (unsigned i = 0; i < 4; ++i) {
            size |= (uint64_t)r[16+i] << (8*i);
            size |= (uint64_t)r[36+i] << (32+8*i);
        }
        if (size < 4096 || size > sectors*512 || sectors > 0x0fffffffu) continue;
        ++matches;
        d->spt = r[1];
        d->heads = r[2];
        d->skip = pad;
        d->sectors = (uint32_t)sectors;
    }
    if (matches == 1) return 0;
    errno = EINVAL;
    return -1;
}

static int rpc_ide_open(const char *boot, const char *demos)
{
    static int registered;
    const char *overlay=getenv("RISCPC_OVERLAY82");
    // Only the explicit Start snapshot requests write-through. Use a new
    // value, not just an absent overlay: older IDE code rejects this token.
    // The automatic boot patches are exclusively for RAM-backed sessions.
    const char *test=getenv("RISCPC_TEST82");
    if (test && !strcmp(test,"1") && !overlay) {
        fputs("IDE: OSD session missing :4 write policy\n",stderr);
        return -1;
    }
    int direct=overlay && !strcmp(overlay,"write4");
    if (direct) {
        if (!boot || !test || strcmp(test,"1") || getenv("RISCPC_MDF87") || ide_trial_test) {
            fputs("IDE: invalid persistent :4 session\n",stderr);
            return -1;
        }
        overlay=NULL;
    }
    // An explicit overlay request must never degrade to a writable disk.
    if (overlay && (!boot || (strcmp(overlay,"1") && strcmp(overlay,"vga") &&
                              strcmp(overlay,"rma")))) {
        fputs("IDE: invalid RISCPC_OVERLAY82 or missing :4\n",stderr);
        return -1;
    }
    if (rpc_ide.drives || (!boot && demos)) {
        fprintf(stderr, "IDE: use one writable :4 and optionally a read-only :5\n");
        return -1;
    }
    if (!registered) {
        if (atexit(ide_exit)) return -1;
        registered = 1;
    }
    memset(&rpc_ide, 0, sizeof rpc_ide);
    const char *paths[2] = {boot,demos};
    if (boot && !direct && (overlay || ide_trial_mode())) {
        ide_shadow=calloc(2*IDE_TEMP_MAX,sizeof *ide_shadow);
        if (!ide_shadow) { perror("Temporary disc"); return -1; }
    }
    for (unsigned i = 0; i < 2 && paths[i]; ++i) {
        struct ide_device *d = rpc_ide.dev+i;
        struct stat st;
        int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | ((i || ide_shadow) ? O_RDONLY : O_RDWR);
        d->fd = open(paths[i], flags);
        if (d->fd == -1) goto failed;
        ++rpc_ide.drives;
        if (fstat(d->fd, &st) || flock(d->fd, LOCK_NB | (i ? LOCK_SH : LOCK_EX)))
            goto failed;
        if (!S_ISREG(st.st_mode) || st.st_size < 4096 || st.st_size % 512 ||
            ide_geometry(d, st.st_size)) {
            fprintf(stderr, "IDE :%u %s: expected a regular raw ADFS image with "
                    "512-byte sectors, 1..16 heads, matching size and a valid "
                    "FileCore boot block\n", i+4, paths[i]);
            goto cleanup;
        }
        printf("IDE :%u %s sectors=%u SPT=%u heads=%u offset=%u %s\n",
               i+4, i ? "read-only" : (ide_shadow ? "temporary writes only" : "read/write"), d->sectors, d->spt, d->heads,
               d->skip*512, paths[i]);
        continue;
failed:
        fprintf(stderr, "IDE :%u %s: %s\n", i+4, paths[i], strerror(errno));
        goto cleanup;
    }
    if (direct) puts("Write4 persistent :4 direct, sync on IDE command and close, no boot patches");
    if (overlay && strcmp(overlay,"1") &&
        ide_seed82(&rpc_ide.dev[0],!strcmp(overlay,"rma"))) {
        fputs("IDE: cannot prepare temporary UniBoot 0.26 RMA/display sectors\n",stderr);
        goto cleanup;
    }
    if (overlay) printf("IDE :4 overlay82=%s seeded=%u limit=%u sectors\n",
                        overlay,ide_dirty,IDE_TEMP_MAX);
    ide_reset();
    return 0;
cleanup:
    rpc_ide_close();
    return -1;
}

static uint32_t ide_address(const struct ide_device *d)
{
    uint32_t cyl = d->lo | (d->hi << 8), head = d->select & 15;
    if (d->select & 0x40) return (head << 24) | (cyl << 8) | d->sector;
    if (head >= d->heads || !d->sector || d->sector > d->spt) return UINT32_MAX;
    return (cyl*d->heads + head)*d->spt + d->sector - 1;
}

static void ide_address_regs(struct ide_device *d, uint32_t lba)
{
    if (d->select & 0x40) {
        d->sector = lba;
        lba >>= 8;
        d->select = (d->select & 0xf0) | (lba >> 16);
    } else {
        d->sector = lba % d->spt + 1;
        lba /= d->spt;
        d->select = (d->select & 0xf0) | (lba % d->heads);
        lba /= d->heads;
    }
    d->lo = lba;
    d->hi = lba >> 8;
}

static void ide_id_word(unsigned index, unsigned data)
{
    rpc_ide.block[index*2] = (uint8_t)data;
    rpc_ide.block[index*2+1] = (uint8_t)(data >> 8);
}

static void ide_id_string(unsigned index, unsigned length, const char *s)
{
    for (unsigned i = 0; i < length; ++i)
        rpc_ide.block[index*2 + (i^1)] = *s ? *s++ : ' ';
}

static void ide_identify(const struct ide_device *d)
{
    unsigned track = d->heads * d->spt;
    unsigned cylinders = d->sectors / track;
    if (cylinders > 65535) cylinders = 65535;
    unsigned chs = cylinders * track;
    memset(rpc_ide.block, 0, sizeof rpc_ide.block);
    ide_id_word(0, 0x0040);    // Fixed ATA device
    ide_id_word(1, cylinders);
    ide_id_word(3, d->heads);
    ide_id_word(6, d->spt);
    ide_id_string(10, 20, rpc_ide.unit ? "RISCPCHD5" : "RISCPCHD4");
    ide_id_string(23, 8, "1.0");
    ide_id_string(27, 40, rpc_ide.unit ? "RiscPC IDE 5 RO" : "RiscPC IDE 4");
    ide_id_word(49, 0x0200);   // LBA28, PIO only
    ide_id_word(53, 1);         // current CHS valid
    ide_id_word(54, cylinders);
    ide_id_word(55, d->heads);
    ide_id_word(56, d->spt);
    ide_id_word(57, chs);
    ide_id_word(58, chs >> 16);
    ide_id_word(60, d->sectors);
    ide_id_word(61, d->sectors >> 16);
}

static void ide_error(struct ide_device *d, unsigned err)
{
    d->status = IDE_RDY | IDE_ERR;
    d->error = err;
    // IDENTIFY PACKET DEVICE is an expected probe for ATAPI, not a media fault.
    if (rpc_ide.cmd != 0xa1 && ++rpc_ide.errors <= 8)
        fprintf(stderr, "IDE :%u cmd=%02x ATA error register=%02x (%s) sector=%u count=%u\n",
                rpc_ide.unit+4, rpc_ide.cmd, err,
                err == IDE_NO_SECTOR ? "out of range" :
                rpc_ide.unit && rpc_ide.cmd == IDE_WRITE ? "write protected" :
                err == IDE_UNC ? "I/O failure" : "aborted",
                ide_address(d), (unsigned)d->count);
    ide_interrupt(1);
}

static int ide_sector(struct ide_device *d, int writing)
{
    if (rpc_ide.lba >= d->sectors || (writing && rpc_ide.unit)) {
        ide_error(d, IDE_ABORT);
        return -1;
    }
    struct ide_shadow *slot=NULL;
    if (ide_shadow && !rpc_ide.unit) slot=ide_shadow_slot(rpc_ide.lba);
    if (slot && writing) {
        if (ide_shadow_put(slot,rpc_ide.lba,rpc_ide.block)) {
            fprintf(stderr,"Trial disc overlay full. Restart the trial.\n");
            ide_error(d, IDE_ABORT);
            return -1;
        }
    } else if (slot && slot->data) {
        memcpy(rpc_ide.block,slot->data,512);
    } else if (ide_block_io(d->fd, rpc_ide.block, d->skip+rpc_ide.lba, writing)) {
        perror(writing ? "IDE write" : "IDE read");
        ide_error(d, IDE_UNC);
        return -1;
    }
    if (writing) ++rpc_ide.writes;
    else ++rpc_ide.reads;
    return 0;
}

static void ide_next(struct ide_device *d)
{
    if (--d->count) ide_address_regs(d, ++rpc_ide.lba);
}

// One diagnostic tick to BSY release. Neither the host clock nor the
// transfer wall time determines IRQ ordering relative to guest instructions.
static void rpc_ide_tick(void)
{
    if (!rpc_ide.busy) return;
    rpc_ide.busy = 0;
    struct ide_device *d = &rpc_ide.dev[rpc_ide.unit];
    unsigned cmd = rpc_ide.cmd;
    d->status = IDE_RDY;
    rpc_ide.pos = 0;
    switch (cmd) {
    case IDE_READ:
        if (ide_sector(d, 0)) return;
        d->status |= IDE_DRQ;
        break;
    case IDE_VERIFY:
        do {
            if (ide_sector(d, 0)) return;
            ide_next(d);
        } while (d->count);
        break;
    case IDE_ID:
        ide_identify(d);
        d->status |= IDE_DRQ;
        break;
    case 0x08: case 0x90: // Reset device, diagnostics
        ide_reset();
        break;
    case 0x10: case 0x70: case 0xe0: case 0xe1: case 0xe2: case 0xe3:
        break; // Recalibrate, seek, standby, idle
    case 0x91:
        if (!d->count) { ide_error(d, IDE_ABORT); return; }
        d->spt = d->count;
        d->heads = (d->select & 15) + 1;
        break;
    case 0xe5:
        d->count = 0xff; // active
        break;
    case 0xe7:
        if (!rpc_ide.unit && ide_flush()) { ide_error(d, IDE_UNC); return; }
        break;
    case 0xef:
        if ((d->feature == 3 && d->count < 0x10) || d->feature == 0x82) break;
        ide_error(d, IDE_ABORT);
        return;
    case 0xf8:
        d->select |= 0x40;
        ide_address_regs(d, d->sectors-1);
        break;
    default: // Includes ATAPI probes, format, DMA and unsupported operations.
        ide_error(d, IDE_ABORT);
        return;
    }
    ide_interrupt(1);
}

static void ide_command(struct ide_device *d, uint8_t cmd)
{
    ide_interrupt(0);
    d->error = 0;
    rpc_ide.pos = 0;
    if (cmd == 0x21 || cmd == 0x31 || cmd == 0x41) --cmd; // without retry
    rpc_ide.cmd = cmd;
    if (rpc_ide.logs++ < 16)
        printf("IDE :%u cmd=%02x select=%02x count=%u address=%02x%02x%02x\n",
               rpc_ide.unit+4, (unsigned)cmd, (unsigned)d->select, (unsigned)d->count,
               (unsigned)d->hi, (unsigned)d->lo, (unsigned)d->sector);
    if (cmd == IDE_READ || cmd == IDE_WRITE || cmd == IDE_VERIFY) {
        rpc_ide.lba = ide_address(d);
        unsigned length = d->count ? d->count : 256;
        if (rpc_ide.lba >= d->sectors || length > d->sectors - rpc_ide.lba) {
            ide_error(d, IDE_NO_SECTOR);
            return;
        }
        if (cmd == IDE_WRITE) {
            if (rpc_ide.unit) { ide_error(d, IDE_ABORT); return; }
            d->status = IDE_RDY | IDE_DRQ; // first write DRQ is polled
            return;
        }
    }
    rpc_ide.busy = 1;
    d->status = IDE_BSY;
}

static uint16_t ide_transfer(int writing, uint16_t data, unsigned width)
{
    struct ide_device *d = &rpc_ide.dev[rpc_ide.unit];
    if (!(d->status & IDE_DRQ) || writing != (rpc_ide.cmd == IDE_WRITE))
        return 0;
    if (rpc_ide.pos > 512-width) {
        ide_error(d, IDE_ABORT);
        return 0;
    }
    uint8_t *p = rpc_ide.block + rpc_ide.pos;
    if (writing) {
        p[0] = data;
        if (width == 2) p[1] = data >> 8;
    } else data = p[0] | (width == 2 ? p[1] << 8 : 0);
    rpc_ide.pos += width;
    if (rpc_ide.pos == 512) {
        rpc_ide.pos = 0;
        d->status = IDE_RDY;
        if (writing) {
            if (ide_sector(d, 1)) return 0;
            ide_next(d);
            if (d->count) d->status |= IDE_DRQ;
            else if (ide_flush()) { ide_error(d, IDE_UNC); return 0; }
            ide_interrupt(1);
        } else if (rpc_ide.cmd == IDE_READ) {
            ide_next(d);
            if (d->count) {
                d->status = IDE_BSY;
                rpc_ide.busy = 1;
            }
        }
    }
    return data;
}

static uint16_t rpc_ide_data(int writing, uint16_t data)
{
    return ide_transfer(writing, data, 2);
}

static int rpc_ide_port(unsigned port)
{
    return (port & 0x3f8) == 0x1f0 || (port & 0x3ff) == 0x3f6;
}

static uint8_t rpc_ide_io(unsigned port, int writing, uint8_t data)
{
    port &= 0x3ff;
    struct ide_device *d = &rpc_ide.dev[rpc_ide.unit];
    if (!writing) {
        switch (port) {
        case 0x1f0: return ide_transfer(0, 0, 1);
        case 0x1f1: return d->error;
        case 0x1f2: return d->count;
        case 0x1f3: return d->sector;
        case 0x1f4: return d->lo;
        case 0x1f5: return d->hi;
        case 0x1f6: return d->select;
        case 0x1f7: ide_interrupt(0); return d->status;
        default: return d->status; // alternate status leaves the IRQ pending
        }
    }
    if (port == 0x3f6) {
        unsigned old = rpc_ide.ctrl;
        rpc_ide.ctrl = data;
        if (data & 4) {
            ide_reset();
            if (rpc_ide.drives) rpc_ide.dev[0].status = IDE_BSY;
        } else if (old & 4) ide_reset();
        else ide_interrupt(rpc_ide.irq);
    } else if (!(rpc_ide.ctrl & 4) && !rpc_ide.busy) {
        if (port == 0x1f0) return ide_transfer(1, data, 1);
        if (d->status & IDE_DRQ) return 0; // register file locked during PIO
        if (port == 0x1f6) {
            unsigned next = (data >> 4) & 1;
            if (next != rpc_ide.unit) ide_interrupt(0);
            rpc_ide.unit = next;
            rpc_ide.dev[next].select = data | 0xa0;
        } else if (rpc_ide.unit < rpc_ide.drives) {
            switch (port) {
            case 0x1f1: d->feature = data; break;
            case 0x1f2: d->count = data; break;
            case 0x1f3: d->sector = data; break;
            case 0x1f4: d->lo = data; break;
            case 0x1f5: d->hi = data; break;
            case 0x1f7: ide_command(d, data); break;
            }
        }
    }
    return 0;
}
