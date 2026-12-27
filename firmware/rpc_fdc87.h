// SPDX-License-Identifier: GPL-2.0-only
// One 3.5" drive on the Risc PC SuperIO. See the pinned RPCEmu mem.c and
// fdc.c for the DMA aliases, interrupt lines and terminal-count convention.
// Raw sectors only. No host file handle or host writes during emulation.

enum { FDC_DMA87 = 0x03012000u, FDC_TC87 = 0x0302a000u };
struct fdc_geometry87 {
    unsigned tracks, sectors, first, n, hd;
};
static struct {
    uint8_t dor, msr, rate, cmd, arg[8], left, result[10], pos, count;
    uint8_t track, st0, polling, changed, specify[2], config, locked;
    unsigned installed, ticks, index_ticks, logs, commands, errors;
    unsigned reading, ready, cylinder, head, sector, n, id, offset, remain;
    unsigned long long bytes, fiqs;
    const struct fdc_geometry87 *geometry;
    uint8_t *media;
} fdc = { .msr = 0x80 };

static void fdc_irq(int asserted)
{
    if (asserted) bank_b.status |= IOMD_IRQB_FLOPPY;
    else bank_b.status &= ~IOMD_IRQB_FLOPPY;
    sync_lines();
}

static void fdc_drq87(int asserted)
{
    if (asserted) bank_f.status |= IOMD_FIQ_FLOPPY_DMA_REQUEST;
    else bank_f.status &= ~IOMD_FIQ_FLOPPY_DMA_REQUEST;
    sync_lines();
}

#ifdef ICEBIRD_HDMI
static int fdc_mount87(const char *path)
{
    // Geometry by exact raw size, with cylinder/head/sector ordering.
    static const struct fdc_geometry87 formats[] = {
        {80,5,0,3,0}, {80,10,0,3,1}, {80,16,0,1,0},  // ADFS D/E, F, L
        {40,9,1,2,0}, {80,9,1,2,0}, {80,18,1,2,1}    // PC 360/720/1440
    };
    static const char *const extensions[]={".adf",".adfs",".adl",".img",".ima",".dsk"};
    const struct fdc_geometry87 *g=NULL;
    const char *ext=path ? strrchr(path,'.') : NULL;
    int fd=-1, valid=0;
    uint8_t *media=NULL;
    struct stat st;
    if (path && *path) {
        for (unsigned i=0;ext && i<sizeof extensions/sizeof *extensions;i++)
            if (!strcasecmp(ext,extensions[i])) valid=1;
        if (!valid || path[0]!='/') goto bad;
        fd=open(path,O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
        if (fd<0 || fstat(fd,&st) || !S_ISREG(st.st_mode)) goto bad;
        for (unsigned i=0;i<sizeof formats/sizeof *formats;i++) {
            const struct fdc_geometry87 *candidate=&formats[i];
            if (st.st_size==((2*candidate->tracks*candidate->sectors)<<(7+candidate->n))) {
                g=candidate;
                break;
            }
        }
        if (!g || !(media=malloc((size_t)st.st_size))) goto bad;
        for (size_t pos=0;pos<(size_t)st.st_size;) {
            ssize_t n=pread(fd,media,(size_t)st.st_size-pos,(off_t)pos);
            if (n<0 && errno==EINTR) continue;
            if (n<=0) goto bad;
            pos+=(size_t)n;
        }
        close(fd);
        printf("FDC87 :0 read-only %u KiB %ux2x%ux%u %s\n",
               (unsigned)st.st_size/1024,g->tracks,g->sectors,128u<<g->n,path);
    } else puts("FDC87 :0 empty");
    free(fdc.media);
    memset(&fdc,0,sizeof fdc);
    fdc.installed=fdc.changed=1;
    fdc.msr=0x80;
    fdc.geometry=g;
    fdc.media=media;
    fdc_drq87(0);
    fdc_irq(0);
    return 0;
bad:
    if (fd>=0) close(fd);
    free(media);
    fprintf(stderr,"FDC87 :0 cannot read raw floppy image or unsupported geometry: %s\n",path);
    return 1;
}

static void fdc_close87(void)
{
    printf("FDC87 :0 commands=%u bytes=%llu FIQ=%llu errors=%u\n",
           fdc.commands,fdc.bytes,fdc.fiqs,fdc.errors);
    free(fdc.media);
    fdc.media=NULL;
    fdc.geometry=NULL;
    fdc.index_ticks=0;
}
#endif

static void fdc_reset87(int release)
{
    fdc_drq87(0);
    fdc_irq(0);
    fdc.left=fdc.count=fdc.pos=fdc.cmd=fdc.polling=0;
    fdc.ready=fdc.reading=fdc.specify[0]=fdc.specify[1]=0;
    if (!fdc.locked) fdc.config=0;
    fdc.ticks=release ? 10 : 0;
    fdc.msr=release ? 0x10 : 0x80;
}

static void fdc_result87(unsigned length, int irq)
{
    fdc.pos=0;
    fdc.count=length;
    fdc.msr=length ? 0xd0 : 0x80;
    fdc.ticks=0;
    fdc_irq(irq);
}

static void fdc_end87(unsigned st0, unsigned st1, unsigned st2)
{
    fdc.ready=fdc.reading=0;
    fdc_drq87(0);
    fdc.result[0]=st0;
    fdc.result[1]=st1;
    fdc.result[2]=st2;
    fdc.result[3]=fdc.cylinder;
    fdc.result[4]=fdc.head;
    fdc.result[5]=fdc.sector;
    fdc.result[6]=fdc.n;
    if ((st0&0xc0) && ++fdc.errors<=12)
        printf("FDC87 cmd=%02x ST=%02x/%02x/%02x CHRN=%u/%u/%u/%u rate=%u\n",
               fdc.cmd,st0,st1,st2,fdc.cylinder,fdc.head,fdc.sector,fdc.n,fdc.rate);
    fdc_result87(7,1);
}

// Only validated CHRN values reach the buffer. A 40-track PC disc uses
// double stepping in an 80-track drive.
static unsigned fdc_cylinder87(void)
{
    return fdc.geometry && fdc.geometry->tracks==40 ? fdc.track/2 : fdc.track;
}

static int fdc_sector87(void)
{
    const struct fdc_geometry87 *g=fdc.geometry;
    if (!g || fdc.cylinder>=g->tracks || fdc.head>=2 || fdc.n!=g->n ||
        fdc.sector-g->first>=g->sectors) return 0;
    fdc.remain=128u<<g->n;
    fdc.offset=((fdc.cylinder*2+fdc.head)*g->sectors+fdc.sector-g->first)*fdc.remain;
    return 1;
}

static uint8_t fdc_dma_read87(uint32_t address)
{
    if (!fdc.reading || !fdc.ready) return 0xff;
    uint8_t data=fdc.media[fdc.offset++];
    int terminal=address==FDC_TC87;
    ++fdc.bytes;
    fdc.ready=0;
    fdc_drq87(0);
    fdc_irq(0);
    fdc.msr=0x10;
    if (!--fdc.remain || terminal) {
        ++fdc.sector;
        if (!terminal && fdc.sector>fdc.arg[5] && (fdc.cmd&0x80) && !fdc.head) {
            fdc.head=1;
            fdc.sector=fdc.geometry->first;
        } else if (terminal || fdc.sector>fdc.arg[5]) {
            fdc_end87(terminal ? 0 : fdc.head<<2,0,0);
            return data;
        }
        if (!fdc_sector87()) {
            fdc_end87(0x40|(fdc.head<<2),4,0);
            return data;
        }
    }
    // The following byte may raise a fresh FIQ after the handler returns.
    fdc.ticks=1;
    return data;
}

static void fdc_transfer87(void)
{
    const struct fdc_geometry87 *g=fdc.geometry;
    unsigned op=fdc.cmd&31, unit=fdc.arg[0]&7;
    int id=op==10, format=op==13;
    fdc.head=unit>>2;
    fdc.cylinder=id || format ? fdc_cylinder87() : fdc.arg[1];
    fdc.sector=id || format ? 0 : fdc.arg[3];
    fdc.n=id || format ? 0 : fdc.arg[4];
    if (!g || (unit&3)) {
        fdc_end87(0x48|unit,5,0);
    } else if (op==5 || op==9 || format) {
        fdc_end87(0x40|unit,2,0); // ST1 NW, never request write data
    } else if (!(fdc.cmd&0x40) || (g->hd ? fdc.rate!=0 : (fdc.rate!=1 && fdc.rate!=2))) {
        fdc_end87(0x40|unit,1,0);
    } else if (id) {
        if (fdc.cylinder>=g->tracks) { fdc_end87(0x40|unit,4,0); return; }
        fdc.sector=g->first+fdc.id++%g->sectors;
        fdc.n=g->n;
        fdc_end87(unit,0,0);
    } else {
        if ((fdc.config&0x40) && fdc.cylinder<g->tracks)
            fdc.track=fdc.cylinder*(g->tracks==40 ? 2 : 1);
        if (fdc.cylinder!=fdc_cylinder87()) fdc_end87(0x40|unit,4,0x10);
        else if (fdc.arg[2]!=fdc.head || !fdc_sector87()) fdc_end87(0x40|unit,4,0);
        else if (op==0x16) fdc_end87(unit,0,0); // VERIFY, no data phase
        else if (op==12) fdc_end87(0x40|unit,0,0x40); // no deleted marks in raw images
        else {
            fdc.reading=1;
            fdc.ticks=1;
        }
    }
}

// 300 rpm = one index every 200 ms, measured in 500 ns IOMD ticks.
// Missed revolutions share one latched IRQ. Preserve fractional rotation.
enum { FDC_REV87 = 400000 };
static inline void fdc_index87(uint64_t ticks)
{
    if (ticks<fdc.index_ticks) {
        fdc.index_ticks-=(unsigned)ticks;
        return;
    }
    fdc.index_ticks=FDC_REV87-(unsigned)((ticks-fdc.index_ticks)%FDC_REV87);
    bank_a.status |= IOMD_IRQA_FLOPPY_INDEX;
    sync_lines();
}

static void fdc_tick(void)
{
    // During bootstrap each diagnostic tick also advances IOMD by one.
    // The live clock advances rotation independently of the CPU and DMA.
#ifdef ICEBIRD_HDMI
    if (!rpc_realtime && fdc.index_ticks) fdc_index87(1);
#else
    if (fdc.index_ticks) fdc_index87(1);
#endif
    if (!fdc.ticks || --fdc.ticks) return;
    if (fdc.reading) {
        fdc.ready=1;
        if (fdc.specify[1]&1) { fdc.msr=0xf0; fdc_irq(1); }
        else fdc_drq87(1);
        return;
    }
    unsigned unit=fdc.arg[0]&7;
    switch (fdc.cmd&31) {
    case 0: // Controller reset
        fdc.polling=4;
        fdc.st0=0x80;
        fdc_result87(0,1);
        break;
    case 3: // Specify
        memcpy(fdc.specify,fdc.arg,2);
        fdc_result87(0,0);
        break;
    case 4: // Sense drive status. Drive 0 exists even with the tray empty.
        fdc.result[0]=unit;
        if (!(unit&3))
            fdc.result[0]|=0x28|(!fdc.track ? 0x10 : 0)|(fdc.media ? 0x40 : 0);
        fdc_result87(1,1);
        break;
    case 7: case 15: // Recalibrate or seek
        fdc.polling=0;
        fdc.st0=unit|((unit&3) ? 0x68 : 0x20);
        if (!(unit&3)) {
            fdc.track=(fdc.cmd&31)==7 ? 0 : fdc.arg[1];
            fdc.id=0;
            if (fdc.media) fdc.changed=0;
        }
        fdc_result87(0,1);
        break;
    case 8: // Sense interrupt status
        fdc.result[0]=fdc.polling ? 0xc0+(4-fdc.polling--) : fdc.st0;
        fdc.result[1]=(fdc.result[0]&3) ? 0 : fdc.track;
        fdc.st0=0x80;
        fdc_result87(fdc.result[0]==0x80 ? 1 : 2,1);
        break;
    case 0x10: // Version
        fdc.result[0]=0x90;
        fdc_result87(1,0);
        break;
    case 0x12: fdc_result87(0,0); break; // Perpendicular mode
    case 0x13: fdc.config=fdc.arg[1]; fdc_result87(0,0); break;
    case 0x14:
        fdc.locked=fdc.cmd>>7;
        fdc.result[0]=fdc.locked<<4;
        fdc_result87(1,0);
        break;
    default: fdc_transfer87(); break;
    }
}

static void fdc_fifo_write87(uint8_t v)
{
    if (!(fdc.dor&4) || fdc.ticks || fdc.count || fdc.reading) return;
    if (fdc.left) {
        fdc.arg[fdc.pos++]=v;
        --fdc.left;
    } else {
        fdc_irq(0);
        fdc.cmd=v;
        fdc.pos=0;
        ++fdc.commands;
        switch (v&31) {
        case 8: case 0x10: case 0x14: break;
        case 4: case 7: case 10: case 0x12: fdc.left=1; break;
        case 3: case 15: fdc.left=2; break;
        case 0x13: fdc.left=3; break;
        case 13: fdc.left=5; break;
        case 5: case 6: case 9: case 12: case 0x16: fdc.left=8; break;
        default: // Unsupported commands, including DUMPREG as on RPCEmu.
            fdc.result[0]=0x80;
            fdc_result87(1,0);
            return;
        }
    }
    fdc.msr=fdc.left ? 0x90 : 0x10;
    if (!fdc.left) fdc.ticks=(fdc.cmd==7 || fdc.cmd==15) ? 10 : 2;
}

static uint8_t floppy_io(unsigned port, int write, uint8_t v)
{
    switch (port) {
    case 0x3f2: // DOR
        if (!write) { v=fdc.dor; break; }
        if (!(v&4) || !(fdc.dor&4)) fdc_reset87(v&4);
        fdc.dor=v;
        if (!(v&0x10) || !fdc.media) fdc.index_ticks=0;
        else if (!fdc.index_ticks) fdc.index_ticks=FDC_REV87;
        break;
    case 0x3f3: if (!write) v=0; break; // Tape drive register
    case 0x3f4: // DSR / MSR
        if (!write) { v=fdc.msr; fdc_irq(0); }
        else {
            fdc.rate=v&3;
            if (v&0x80) fdc_reset87(fdc.dor&4);
        }
        break;
    case 0x3f5: // Command / data / result FIFO
        if (write) fdc_fifo_write87(v);
        else if (fdc.count) {
            fdc_irq(0);
            v=fdc.result[fdc.pos++];
            if (!--fdc.count) fdc.msr=0x80;
        } else if (fdc.specify[1]&1) v=fdc_dma_read87(FDC_DMA87);
        else v=0xff;
        break;
    case 0x3f7: // CCR / DIR
        if (write) fdc.rate=v&3;
        else v=(!fdc.media || fdc.changed || (fdc.dor&3)) ? 0x80 : 0;
        break;
    }
    if (fdc.logs++ < 40)
        printf("FDC %c port=%03x value=%02x pc=%08x msr=%02x IRQB=%02x\n",
               write ? 'W' : 'R',port,(unsigned)v,current,(unsigned)fdc.msr,(unsigned)bank_b.status);
    return v;
}
