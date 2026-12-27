// SPDX-License-Identifier: GPL-2.0-only
// Exercise the guest-visible 37C665 register and DMA paths without a ROM.
#define main firmware_main
#include "icebird.c"
#undef main
#undef NDEBUG
#include <assert.h>

#define PORT87(p) (SIO_BASE+4u*(p))
#define OUT87(p,v) writememfb(PORT87(p),(v))
#define IN87(p) readmemfb(PORT87(p))
#define CMD87(...) do { \
    const uint8_t bytes[]={__VA_ARGS__}; \
    for (unsigned k=0;k<sizeof bytes;k++) { \
        assert(IN87(0x3f4)==(k ? 0x90 : 0x80)); \
        OUT87(0x3f5,bytes[k]); \
    } \
    settle87(); \
} while(0)

static void settle87(void)
{
    for (unsigned i=0;i<32 && fdc.ticks;i++) fdc_tick();
    assert(!fdc.ticks);
}

static unsigned result87(void)
{
    assert(IN87(0x3f4)==0xd0);
    return IN87(0x3f5);
}

static void status87(unsigned st0, unsigned st1, unsigned st2,
                     unsigned c, unsigned h, unsigned r, unsigned n)
{
    const unsigned expect[]={st0,st1,st2,c,h,r,n};
    assert(arm.event==1);
    for (unsigned i=0;i<7;i++) assert(result87()==expect[i]);
    assert(IN87(0x3f4)==0x80);
    assert(!arm.event);
}

static void reset87(void)
{
    fdc.logs=40;
    OUT87(0x3f2,0);
    OUT87(0x3f7,0);
    OUT87(0x3f2,0x0c);
    assert(!rpc_devices_idle());
    settle87();
    assert(arm.event==1);
    for (unsigned i=0;i<4;i++) {
        CMD87(8);
        assert(result87()==0xc0+i);
        assert(result87()==0);
    }
    CMD87(0x13,0,0x10,0);
    CMD87(3,0xdf,2);
    CMD87(4,0);
    assert(result87()==(fdc.media ? 0x78 : 0x38));
    CMD87(4,1);
    assert(result87()==1);
    CMD87(7,0);
    assert(arm.event==1);
    CMD87(8);
    assert(result87()==0x20 && result87()==0);
    assert(IN87(0x3f7)==(fdc.media ? 0 : 0x80));
    assert(rpc_devices_idle());
}

static void no_media87(void)
{
    assert(!fdc_mount87(NULL));
    configure_machine(0,2,0);
    assert(bus.ram[0xc7]==0x81 && (bus.ram[0x4b]&7)==4);
    unsigned sum=1;
    for (unsigned i=16;i<256;i++) if (i!=0x3f) sum+=bus.ram[i];
    assert((uint8_t)sum==bus.ram[0x3f]);
    reset87();
    CMD87(0x4a,0);
    status87(0x48,5,0,0,0,0,0);
    CMD87(0x46,0,0,0,0,3,4,0x2a,0xff);
    status87(0x48,5,0,0,0,0,3);
    CMD87(0x1f);
    assert(result87()==0x80);
    assert(IN87(0x3f5)==0xff);
    assert(readmemfb(FDC_DMA87)==0xff);
    fdc_close87();
}

// Execute a guest FIQ handler at 0x1c. Each request copies one byte to
// guest RAM. The last read uses the terminal-count alias. Run both the
// reference and live dispatcher, including 26-bit and 32-bit callers.
static void guest87(unsigned length, unsigned wide)
{
    updatemode(wide ? 0x13 : 3);
    arm.reg[15]=0x408 | (wide ? 0 : 0x08000003);
    arm.reg[16]=wide ? 0x93 : 3;
    arm.reg[1]=0x03012000;
    arm.reg[2]=RAM;
    arm.reg[3]=length-1;
    arm.reg[4]=0x0302a000;
    image[256]=0xeafffffe; // B .
    image[7]=0xe5d10000;   // LDRB r0,[r1]
    image[8]=0xe4c20001;   // STRB r0,[r2],#1
    image[9]=0xe2533001;   // SUBS r3,r3,#1
    image[10]=0x01a01004;  // MOVEQ r1,r4
    image[11]=0xe25ef004;  // SUBS pc,lr,#4
    memset(main_ram,0,length);
    unsigned long long before=fdc.fiqs;
    CMD87(0x46,0,0,0,0,3,4,0x2a,0xff);
    assert(arm.event==2);
    rpc_batch.reference=!wide;
    for (unsigned i=0;i<length*2 && fdc.reading;i++) arm_exec();
    rpc_batch.reference=0;
    assert(!fdc.reading && fdc.fiqs-before==length && arm.reg[2]==RAM+length);
    assert(!memcmp(main_ram,fdc.media,length));
    status87(0,0,0,0,0,length/1024,3);
}

static void checks87(void)
{
    OUT87(0x3f2,0x1c);
    assert(rpc_devices_idle());
    writememfl(0x03200018,IOMD_IRQA_FLOPPY_INDEX);
    for (unsigned i=0;i<400000;i++) fdc_tick();
    assert(!arm.event);
    rpc_advance(399999);
    assert(!arm.event);
    rpc_advance(1);
    assert(arm.event==1 && readmemfl(0x03200014)==IOMD_IRQA_FLOPPY_INDEX);
    writememfl(0x03200014,IOMD_IRQA_FLOPPY_INDEX);
    rpc_advance(800103);
    assert(arm.event==1);
    writememfl(0x03200014,IOMD_IRQA_FLOPPY_INDEX);
    rpc_advance(399896);
    assert(!arm.event);
    rpc_advance(1);
    assert(arm.event==1);
    writememfl(0x03200014,IOMD_IRQA_FLOPPY_INDEX);
    OUT87(0x3f2,0x0c);
    rpc_advance(400000);
    assert(!arm.event);
    OUT87(0x3f2,0x1c);
    rpc_realtime=0;
    for (unsigned i=0;i<399999;i++) fdc_tick();
    assert(!arm.event);
    fdc_tick();
    assert(arm.event==1);
    rpc_realtime=1;
    writememfl(0x03200014,IOMD_IRQA_FLOPPY_INDEX);
    writememfl(0x03200018,0);
    assert(!arm.event);
    guest87(2048,0);
    guest87(1024,1);
    CMD87(0x45,0,0,0,0,3,4,0x2a,0xff);
    status87(0x40,2,0,0,0,0,3);
    CMD87(0x4d,0,3,5,0x2a,0xe5);
    status87(0x40,2,0,0,0,0,0);
    CMD87(0x46,0,0,0,5,3,5,0x2a,0xff);
    status87(0x40,4,0,0,0,5,3);
    CMD87(0x46,0,0,0,0,0xff,4,0x2a,0xff);
    status87(0x40,4,0,0,0,0,0xff);
    CMD87(0x46,0,1,0,0,3,4,0x2a,0xff);
    status87(0x40,4,0x10,1,0,0,3);
    CMD87(0x46,0,0,0,1,3,4,0x2a,0xff);
    assert(readmemfb(FDC_TC87)==fdc.media[1024]);
    status87(0,0,0,0,0,2,3);
    CMD87(3,0xdf,3); // non-DMA PIO
    CMD87(0x46,0,0,0,0,3,0,0x2a,0xff);
    for (unsigned j=0;j<1024;j++) {
        assert(arm.event==1 && IN87(0x3f4)==0xf0);
        assert(IN87(0x3f5)==fdc.media[j]);
        settle87();
    }
    status87(0,0,0,0,0,1,3);
    CMD87(3,0xdf,2);
    CMD87(0x46,0,0,0,0,3,4,0x2a,0xff);
    assert(arm.event==2);
    OUT87(0x3f2,0);
    assert(!arm.event && !fdc.reading && rpc_devices_idle());
    reset87();
    OUT87(0x3f7,2);
}

static uint8_t pattern87(unsigned pos)
{
    return (uint8_t)(17u*pos+pos/251+53);
}

static void media87(const char *dir, const char *suffix, unsigned kib,
                    unsigned first, unsigned n, unsigned count, unsigned hd)
{
    unsigned bytes=kib*1024, size=128u<<n, track=bytes/(2*size*count)-1;
    char path[4096];
    int written=snprintf(path,sizeof path,"%s/image.%s",dir,suffix);
    assert(written>0 && (size_t)written<sizeof path);
    FILE *f=fopen(path,"wb");
    assert(f);
    for (unsigned i=0;i<bytes;i++) assert(fputc(pattern87(i),f)!=EOF);
    assert(!fclose(f));
    assert(!fdc_mount87(path));
    reset87();
    OUT87(0x3f7,hd ? 2 : 0);
    CMD87(0x4a,0);
    status87(0x40,1,0,0,0,0,0);
    OUT87(0x3f7,hd ? 0 : 2);
    CMD87(0x4a,0);
    status87(0,0,0,0,0,first,n);
    if (kib==800) checks87();
    unsigned seek=kib==360 ? track*2 : track;
    CMD87(0x0f,0,seek);
    CMD87(8);
    assert(result87()==0x20 && result87()==seek);
    CMD87(0x4a,4);
    status87(4,0,0,track,1,first,n);
    CMD87(0x46,4,track,1,first+count-1,n,first+count-1,0x2a,0xff);
    for (unsigned i=0;i<size;i++) {
        assert(arm.event==2);
        unsigned addr=i==size-1 ? FDC_TC87 : FDC_DMA87;
        assert(readmemfb(addr)==pattern87(bytes-size+i));
        assert(!(arm.event&2));
        settle87();
    }
    status87(0,0,0,track,1,first+count,n);
    fdc_close87();
    f=fopen(path,"rb");
    assert(f);
    for (unsigned i=0;i<bytes;i++) assert(fgetc(f)==pattern87(i));
    assert(fgetc(f)==EOF && !fclose(f));
    assert(!unlink(path));
    assert(!symlink("/dev/null",path));
    assert(fdc_mount87(path));
    assert(!unlink(path));
    f=fopen(path,"wb");
    assert(f && !fclose(f));
    assert(fdc_mount87(path));
    assert(!unlink(path));
}

// Read each cylinder in a single multi-track command. Compare against
// the original raw image, independently of the controller's sector offsets.
static void disc87(const char *arg)
{
    char *path=realpath(arg,NULL);
    assert(path && !fdc_mount87(path));
    FILE *source=fopen(path,"rb");
    assert(source);
    free(path);
    const struct fdc_geometry87 *g=fdc.geometry;
    const unsigned length=2*g->sectors*(128u<<g->n);
    const unsigned last=g->first+g->sectors-1;
    reset87();
    OUT87(0x3f7,g->hd ? 0 : 2);
    OUT87(0x3f2,0x1c);
    for (unsigned c=0;c<g->tracks;c++) {
        unsigned seek=g->tracks==40 ? c*2 : c;
        CMD87(0x0f,0,seek);
        CMD87(8);
        assert(result87()==0x20 && result87()==seek);
        CMD87(0xc6,0,c,0,g->first,g->n,last,0x2a,0xff);
        for (unsigned i=0;i<length;i++) {
            assert(arm.event==2);
            unsigned addr=i+1==length ? FDC_TC87 : FDC_DMA87;
            assert(readmemfb(addr)==fgetc(source));
            assert(!(arm.event&2));
            settle87();
        }
        status87(0,0,0,c,1,last+1,g->n);
    }
    assert(fgetc(source)==EOF && !ferror(source) && !fclose(source));
    assert(!fdc.errors && fdc.bytes==length*g->tracks);
    printf("PASS: FDC87 multi-track DMA matched %llu bytes across %u cylinders\n",
           fdc.bytes,g->tracks);
    fdc_close87();
}

int main(int argc, char **argv)
{
    assert(argc==1 || argc==2);
    image=calloc(1,ROM_WINDOW); main_ram=calloc(1,128*MIB); video=calloc(1,2*MIB);
    assert(image && main_ram && video);
    memset(slow,0xff,sizeof slow);
    arm_init(); arm_reset(CPUModel_SA110); prog32=debugger_hook_active=1;
    rpc_input_reset();
    rpc_realtime=rpc_pcm_live=1;
    rpc_batch.trace=0;
    writememfl(0x03200028,IOMD_IRQB_FLOPPY);
    writememfl(0x03200038,IOMD_FIQ_FLOPPY_DMA_REQUEST);
    no_media87();
    char tmp[]="./icebird-fdc87-XXXXXX";
    assert(mkdtemp(tmp));
    char *dir=realpath(tmp,NULL);
    assert(dir);
    media87(dir,"adf",800,0,3,5,0);
    media87(dir,"ADFS",1600,0,3,10,1);
    media87(dir,"adl",640,0,1,16,0);
    media87(dir,"img",360,1,2,9,0);
    media87(dir,"IMA",720,1,2,9,0);
    media87(dir,"dsk",1440,1,2,18,1);
    assert(!rmdir(dir));
    free(dir);
    if (argc==2) disc87(argv[1]);
    free(video); free(main_ram); free(image);
    puts("PASS: FDC87 CMOS :0, empty, index, 6 geometries, FIQ/DMA, PIO, TC and write protection");
    return 0;
}
