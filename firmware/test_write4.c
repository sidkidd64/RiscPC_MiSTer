// SPDX-License-Identifier: GPL-2.0-only
// Build independently of the JIT. Only IRQ delivery is stubbed.
// No user image arguments. All files are generated in a unique directory.
// A synthetic boot sector permits geometry detection. This is a block
// transport test, not a filesystem installer or a test of the RISC OS ROM.
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static struct { unsigned status; } bank_b;
enum { IOMD_IRQB_IDE=2 };
static void sync_lines(void) {}
static unsigned sync_calls;
static int sync_fault;
static int checked_sync(int fd)
{
    ++sync_calls;
    if (sync_fault) {
        errno=sync_fault;
        sync_fault=0;
        return -1;
    }
    return fdatasync(fd);
}
#define fdatasync checked_sync
#include "rpc_ide.h"
#undef fdatasync

#define REQUIRE(expr) do { if (!(expr)) { \
    fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expr); exit(1); } } while (0)
enum {
    BYTES = 512, WORDS = BYTES/2, MIB = 1024*1024 / BYTES,
    SIZE = 128*MIB, PAYLOAD = 68*MIB, BATCH = 256,
    SRC = 1024, DST = 2048, TMP = 8*MIB
};
static const char boot[]="Generated4.hdf", source[]="Generated5.hdf";
static char dir[]="write-test-XXXXXX";
static int original = -1;
static uint16_t batch[BATCH][WORDS];
static uint8_t expected[2][BYTES];

static void cleanup(void)
{
    if (original < 0) return;
    unlink("Soft.hdf"); unlink("Hard.hdf");
    unlink(boot); unlink(source);
    if (!fchdir(original)) rmdir(dir);
    close(original);
}

static uint16_t value(unsigned index, unsigned word)
{
    // Adjacent sectors, words and batches have different signatures.
    uint32_t v = index*2654435761u + word*0x7f4a7c15u;
    return (uint16_t)(v ^ (v>>16));
}

static void generate(unsigned disk, unsigned pad)
{
    int fd=open(disk?source:boot,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    REQUIRE(fd>=0);
    REQUIRE(!ftruncate(fd, (off_t)(SIZE+pad)*BYTES));
    if (pad) {
        uint8_t guard[BYTES];
        memset(guard,0x71+disk,sizeof guard);
        REQUIRE(pwrite(fd,guard,sizeof guard,0)==sizeof guard);
    }
    uint8_t *b=expected[disk];
    memset(b,0,BYTES);
    b[3]=0x20;
    b[448]=9; b[449]=32; b[450]=16;
    b[455]=disk ? 0 : 2;
    b[467]=8;   // DiscSize = 0x08000000
    unsigned sum=0;
    for (int i=510;i>=0;--i) sum=(sum&255)+(sum>>8)+b[i];
    b[511]=(uint8_t)sum;
    REQUIRE(pwrite(fd,b,BYTES,(off_t)(6+pad)*BYTES)==BYTES);
    if (disk) {
        static uint8_t bytes[BATCH][BYTES];
        for (unsigned first=0;first<PAYLOAD;first+=BATCH) {
            for (unsigned i=0;i<BATCH;++i) for (unsigned j=0;j<WORDS;++j) {
                unsigned v=value(first+i,j);
                bytes[i][j*2]=(uint8_t)v;
                bytes[i][j*2+1]=(uint8_t)(v>>8);
            }
            REQUIRE(pwrite(fd,bytes,sizeof bytes,(off_t)(first+SRC+pad)*BYTES)==sizeof bytes);
        }
    }
    REQUIRE(!close(fd));
}

// Independent whole-file check, including the prefix, both sides of the
// transfer, payload, boot sector and every sector not addressed by the test.
static void inspect(unsigned disk,unsigned pad)
{
    int fd=open(disk?source:boot,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    struct stat s;
    REQUIRE(fd>=0 && !fstat(fd,&s) && s.st_size==(off_t)(SIZE+pad)*BYTES);
    uint8_t *raw=mmap(NULL,s.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    REQUIRE(raw!=MAP_FAILED);
    if (pad) for (unsigned i=0;i<BYTES;++i) REQUIRE(raw[i]==0x71+disk);
    unsigned start=disk?SRC:DST;
    static const uint8_t zero[BYTES]={0};
    for (unsigned lba=0;lba<SIZE;++lba) {
        const uint8_t *p=raw+(lba+pad)*BYTES;
        if (lba>=start && lba<start+PAYLOAD) {
            for (unsigned j=0;j<WORDS;++j)
                REQUIRE((p[j*2]|(p[j*2+1]<<8))==value(lba-start,j));
        } else REQUIRE(!memcmp(p,lba==6?expected[disk]:zero,BYTES));
    }
    REQUIRE(!munmap(raw,s.st_size));
    REQUIRE(!close(fd));
}

static unsigned model;
static void mode(int persist)
{
    static const char *cpu[]={"SA110","ARM610","ARM710","SA110"};
    REQUIRE(model < 4);
    REQUIRE(!setenv("RISCPC_CPU",cpu[model],1));
    REQUIRE(!setenv("RISCPC_RAM_MB",model==3 ? "256" : "128",1));
    REQUIRE(!unsetenv("RISCPC_MDF87"));
    REQUIRE(!setenv("RISCPC_TEST82","1",1));
    REQUIRE(!setenv("RISCPC_OVERLAY82",persist?"write4":"1",1));
}

static void begin(unsigned disk,unsigned lba,unsigned count,unsigned cmd)
{
    REQUIRE(count>=1 && count<=256 && rpc_ide_port(0x1f0));
    rpc_ide_io(0x1f6,1,0xe0|(disk<<4)|(lba>>24));
    rpc_ide_io(0x1f2,1,count); // ATA count 0 requests all 256 sectors
    rpc_ide_io(0x1f3,1,lba);
    rpc_ide_io(0x1f4,1,lba>>8);
    rpc_ide_io(0x1f5,1,lba>>16);
    rpc_ide_io(0x1f7,1,cmd);
}

static void read_batch(unsigned disk,unsigned lba,unsigned count,unsigned index)
{
    begin(disk,lba,count,IDE_READ);
    for (unsigned i=0;i<count;++i) {
        REQUIRE(rpc_ide_io(0x3f6,0,0)==IDE_BSY);
        rpc_ide_tick();
        REQUIRE((bank_b.status&IOMD_IRQB_IDE) && rpc_ide_io(0x1f7,0,0)==(IDE_RDY|IDE_DRQ));
        for (unsigned j=0;j<WORDS;++j) {
            uint16_t data=rpc_ide_data(0,0);
            REQUIRE(data==value(index+i,j));
            batch[i][j]=data;
        }
    }
    REQUIRE(rpc_ide_io(0x1f7,0,0)==IDE_RDY && !rpc_ide_io(0x1f2,0,0));
}

static void write_batch(unsigned lba,unsigned count,unsigned error)
{
    begin(0,lba,count,IDE_WRITE);
    for (unsigned i=0;i<count;++i) {
        REQUIRE(rpc_ide_io(0x1f7,0,0)==(IDE_RDY|IDE_DRQ));
        for (unsigned j=0;j<WORDS;++j) rpc_ide_data(1,batch[i][j]);
        REQUIRE(bank_b.status&IOMD_IRQB_IDE);
    }
    REQUIRE(rpc_ide_io(0x1f7,0,0)==(IDE_RDY|(error ? IDE_ERR : 0)));
    REQUIRE(rpc_ide_io(0x1f1,0,0)==error);
}

static void reject(unsigned disk,unsigned lba,unsigned n,unsigned err)
{
    unsigned long long before=rpc_ide.writes;
    begin(disk,lba,n,IDE_WRITE);
    rpc_ide_tick();
    REQUIRE(rpc_ide_io(0x1f7,0,0)==(IDE_RDY|IDE_ERR));
    REQUIRE(rpc_ide_io(0x1f1,0,0)==err);
    for (unsigned j=0;j<WORDS;++j) rpc_ide_data(1,0xfee1);
    REQUIRE(rpc_ide.writes==before);
}

static void closed(void)
{
    REQUIRE(!rpc_ide_count() && !ide_shadow && !ide_dirty);
}

static void open_pair(unsigned pad,int persist)
{
    mode(persist);
    REQUIRE(!rpc_ide_open(boot,source));
    REQUIRE(rpc_ide_count()==2 && !ide_dirty && !!ide_shadow==!persist);
    for (unsigned i=0;i<2;++i) {
        int f=fcntl(rpc_ide.dev[i].fd,F_GETFL);
        REQUIRE(f>=0 && (f&O_ACCMODE)==(!i&&persist?O_RDWR:O_RDONLY));
        REQUIRE(rpc_ide.dev[i].sectors==SIZE && rpc_ide.dev[i].skip==(pad^i));
    }
    reject(1,SRC,1,IDE_ABORT);
    reject(0,SIZE-1,2,IDE_NO_SECTOR);
}

static void collisions(int persist)
{
    mode(persist);
    REQUIRE(!link(boot,"Hard.hdf") && !symlink(boot,"Soft.hdf"));
    REQUIRE(rpc_ide_open(boot,boot)); closed();
    REQUIRE(rpc_ide_open(boot,"Hard.hdf")); closed();
    REQUIRE(rpc_ide_open("Soft.hdf",source)); closed();
    REQUIRE(!unlink("Hard.hdf") && !unlink("Soft.hdf"));
    REQUIRE(!symlink(source,"Soft.hdf"));
    REQUIRE(rpc_ide_open(boot,"Soft.hdf")); closed();
    REQUIRE(!unlink("Soft.hdf"));
    REQUIRE(rpc_ide_open(boot,"Missing.hdf")); closed();
    for (unsigned i=0;i<2;++i) {
        int fd=open(i?source:boot,O_RDONLY|O_CLOEXEC);
        REQUIRE(fd>=0 && !flock(fd,LOCK_EX|LOCK_NB));
        REQUIRE(rpc_ide_open(boot,source)); closed();
        REQUIRE(!close(fd));
    }
}

static void fail_closed(void)
{
    mode(1);
    REQUIRE(!unsetenv("RISCPC_OVERLAY82"));
    REQUIRE(rpc_ide_open(boot,source)); closed();
    mode(1);
    ide_trial_test=1;
    REQUIRE(rpc_ide_open(boot,source)); closed();
    ide_trial_test=0;
    REQUIRE(rpc_ide_open(NULL,NULL)); closed();
    REQUIRE(rpc_ide_open(NULL,source)); closed();
    REQUIRE(!unsetenv("RISCPC_TEST82"));
    REQUIRE(rpc_ide_open(boot,source)); closed();
    const char *invalid[]={"","0","2","01","1extra","true"," 1",NULL};
    for (unsigned i=0; invalid[i]; ++i) {
        REQUIRE(!setenv("RISCPC_TEST82",invalid[i],1));
        REQUIRE(rpc_ide_open(boot,source)); closed();
    }
    mode(1);
    const char *mdf[]={"","0","1",NULL};
    for (unsigned i=0;mdf[i];++i) {
        REQUIRE(!setenv("RISCPC_MDF87",mdf[i],1));
        REQUIRE(rpc_ide_open(boot,source)); closed();
    }
    mode(1);
    const char *bad[]={"","0","write","write4 ","WRITE4","write44","read/write",NULL};
    for (unsigned i=0;bad[i];++i) {
        REQUIRE(!setenv("RISCPC_OVERLAY82",bad[i],1));
        REQUIRE(rpc_ide_open(boot,source)); closed();
    }
    puts("PASS missing/invalid mode, forced trial, missing :4, absent/invalid TEST82 and any MDF rejected");
    REQUIRE(!chmod(boot,0400));
    if (access(boot,W_OK)) {
        mode(1);
        REQUIRE(rpc_ide_open(boot,source)); closed();
        mode(0);
        REQUIRE(!rpc_ide_open(boot,source) && ide_shadow);
        REQUIRE(!rpc_ide_close()); closed();
        puts("PASS read-only :4 rejected for persistent mode, accepted for temporary mode");
    } else puts("SKIP read-only :4 check, process can write to mode 0400");
    REQUIRE(!chmod(boot,0600));
}

static void profiles(unsigned pad)
{
    // Use one sector per model. The guest process exits without the
    // normal shutdown handler, so each completed command must stand alone.
    for (model=0;model<4;++model) {
        fflush(NULL);
        pid_t child=fork();
        REQUIRE(child>=0);
        if (!child) {
            open_pair(pad,1);
            read_batch(1,SRC+512+model,1,512+model);
            write_batch(DST+model,1,0);
            _exit(0);
        }
        int status=0;
        REQUIRE(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
        open_pair(pad,0);
        read_batch(0,DST+model,1,512+model);
        read_batch(1,SRC+1024+model,1,1024+model);
        write_batch(DST+model,1,0);
        read_batch(0,DST+model,1,1024+model);
        REQUIRE(!rpc_ide_close()); closed();
        open_pair(pad,1);
        read_batch(0,DST+model,1,512+model);
        read_batch(1,SRC+model,1,model);
        write_batch(DST+model,1,0);
        REQUIRE(!rpc_ide_close()); closed();
    }
    model=0;
    puts("PASS :4 write4 -> process exit -> temporary -> write4, SA110/128, ARM610/128, ARM710/128, SA110/256");
}

static void exercise(unsigned pad)
{
    generate(0,pad); generate(1,pad^1);
    if (!pad) fail_closed();
    collisions(0); collisions(1);
    open_pair(pad,1);
    unsigned initial_syncs=sync_calls;
    sync_fault=EINTR;
    for (unsigned first=0;first<PAYLOAD;first+=BATCH) {
        read_batch(1,SRC+first,BATCH,first);
        write_batch(DST+first,BATCH,0);
    }
    REQUIRE(sync_calls>=initial_syncs+PAYLOAD/BATCH+1 && !sync_fault);
    REQUIRE(rpc_ide.writes==PAYLOAD && rpc_ide.reads==PAYLOAD && !ide_dirty);
    begin(0,0,1,0xe7); rpc_ide_tick();
    REQUIRE(rpc_ide_io(0x1f7,0,0)==IDE_RDY);
    // A partial sector must not be committed on controller reset.
    begin(0,DST,1,IDE_WRITE);
    for (unsigned j=0;j<WORDS-1;++j) rpc_ide_data(1,0x4444);
    rpc_ide_io(0x3f6,1,4); rpc_ide_io(0x3f6,1,0);
    read_batch(0,DST,1,0);
    REQUIRE(!rpc_ide_close()); closed();
    inspect(0,pad); inspect(1,pad^1);
    open_pair(pad,1);
    for (unsigned first=0;first<PAYLOAD;first+=BATCH)
        read_batch(0,DST+first,BATCH,first);
    REQUIRE(rpc_ide.reads==PAYLOAD && !rpc_ide.writes);
    REQUIRE(!rpc_ide_close()); closed();
    open_pair(pad,0);
    unsigned keep_syncs=sync_calls;
    for (unsigned first=0;first<TMP;first+=BATCH) {
        read_batch(1,SRC+first+1,BATCH,first+1);
        write_batch(DST+first,BATCH,0);
    }
    REQUIRE(ide_dirty==TMP && rpc_ide.writes==TMP);
    write_batch(DST+TMP,1,IDE_ABORT);
    REQUIRE(ide_dirty==TMP && rpc_ide.writes==TMP);
    read_batch(0,DST+TMP,1,TMP);
    // Replacing an already dirty sector is possible at capacity.
    read_batch(1,SRC+1,1,1);
    write_batch(DST,1,0);
    REQUIRE(ide_dirty==TMP && rpc_ide.writes==TMP+1);
    ide_reset();
    for (unsigned first=0;first<TMP;first+=BATCH)
        read_batch(0,DST+first,BATCH,first+1);
    REQUIRE(!rpc_ide_close()); closed();
    REQUIRE(sync_calls==keep_syncs);
    open_pair(pad,1);
    for (unsigned first=0;first<TMP;first+=BATCH)
        read_batch(0,DST+first,BATCH,first);
    // A host sync failure must be signalled by the command. Repeat the
    // existing sector value because a failed sync is not an undo operation.
    read_batch(1,SRC,1,0);
    sync_fault=EIO;
    write_batch(DST,1,IDE_UNC);
    REQUIRE(!sync_fault);
    sync_fault=EIO;
    REQUIRE(rpc_ide_close()!=0 && !sync_fault); closed();
    profiles(pad);
    inspect(0,pad); inspect(1,pad^1);
    REQUIRE(!unlink(boot) && !unlink(source));
    printf("PASS :4 offset=%u, :5 offset=%u, 68 MiB copied and re-read after reopen, "
           "8 MiB overlay discarded, 16385th sector rejected, :5 unchanged\n",pad,pad^1);
}

int main(int argc,char **argv)
{
    (void)argv; (void)rpc_vga_plan;
    REQUIRE(argc==1);
    int prior=open(".",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    REQUIRE(prior>=0 && mkdtemp(dir) && !chdir(dir));
    original=prior;
    REQUIRE(!atexit(cleanup));
    setvbuf(stdout,NULL,_IOLBF,0);
    puts("The following negative tests intentionally report protected writes, lock collisions, overlay capacity and sync errors.");
    exercise(0); exercise(1);
    puts("PASS raw host verification, every sector on both images, lock collisions, controller reset, fdatasync EINTR/EIO");
    return 0;
}
