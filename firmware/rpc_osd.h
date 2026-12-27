// SPDX-License-Identifier: GPL-2.0-only
// One supervisor per loaded core. Only the guest owns the IDE files and
// audio channel while it runs. The FPGA snapshots the selection on Start.
#include <stdint.h>
#include <sys/mman.h>

enum { RPC_OSD_ID = 0x52504350, RPC_OSD_R = 0x52504352, RPC_OSD_H = 0x52504348, RPC_OSD_IDLE = 0x5c000000 };
enum { RPC_OSD_W = 0x52504357, RPC_OSD_D = 0x52504344, RPC_OSD_M = 0x5250434d };
enum { OSD_OK, OSD_ROM, OSD_BOOT, OSD_DATA, OSD_FAILURE, OSD_FLOPPY };

struct rpc_osd_profile {
    char *cpu, *ram, *rom, *boot, *data;
};

static int rpc_osd_file(const char *path, int rom)
{
    struct stat st;
    return !lstat(path,&st) && S_ISREG(st.st_mode) && (!rom || st.st_size>0)
           && access(path,R_OK)==0;
}

// MiSTer Main stores each SC selection as a 1024-byte selPath including
// the first NUL. The tail may still contain bytes of an older selection.
// The single-threaded supervisor resolves all choices once at Start.
// Only the child opens the selected HDFs for IDE access. :5 stays read-only.
#define RPC_SD_ROOT "/media/fat/"
static char *rpc_osd_slot86(unsigned slot, int logfd)
{
    static char chosen[3][sizeof RPC_SD_ROOT + 1024];
    char raw[1024];
    const char *config=slot==2 ? RPC_SD_ROOT "config/RiscPC.s2" :
                       slot ? RPC_SD_ROOT "config/RiscPC.s1" : RPC_SD_ROOT "config/RiscPC.s0";
    struct stat st;
    int fd=open(config,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) goto invalid;
    int ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size==sizeof raw &&
           pread(fd,raw,sizeof raw,0)==sizeof raw;
    close(fd);
    if (!ok || !memchr(raw,0,sizeof raw)) goto invalid;
    const char *rel=raw;
    if (!strncmp(rel,RPC_SD_ROOT,sizeof RPC_SD_ROOT-1)) rel+=sizeof RPC_SD_ROOT-1;
    size_t len=strlen(rel);
    if (len<=4) goto invalid;
    const char *ext=rel+len-4;
    if (slot==2) {
        if (strcasecmp(ext,".adf") && strcasecmp(ext,".adl") && strcasecmp(ext,".img") &&
            strcasecmp(ext,".ima") && strcasecmp(ext,".dsk")) goto invalid;
    } else if (strcasecmp(ext,".hdf")) goto invalid;
    for (size_t i=0;i<len;i++)
        if ((unsigned char)rel[i]<32 || rel[i]=='\\' || rel[i]==127) goto invalid;
    char *full=chosen[slot];
    memcpy(full,RPC_SD_ROOT,sizeof RPC_SD_ROOT-1);
    char *component=full+sizeof RPC_SD_ROOT-1;
    memcpy(component,rel,len+1);
    // Refuse absolute paths outside the SD root, empty elements, traversal,
    // symbolic links and paths inside archives. Never invoke a shell.
    for (;;) {
        char *slash=strchr(component,'/');
        if (slash) *slash=0;
        if (!*component || !strcmp(component,".") || !strcmp(component,"..") ||
            lstat(full,&st)) goto invalid;
        if (!slash) {
            if (!S_ISREG(st.st_mode)) goto invalid;
            return full;
        }
        if (!S_ISDIR(st.st_mode)) goto invalid;
        *slash='/';
        component=slash+1;
    }
invalid:
    if (slot==2) dprintf(logfd,"OSD :0 requires a selected floppy on SD (%s)\n",config);
    else dprintf(logfd,"OSD :%u requires a selected HDF on SD (%s)\n",4+slot,config);
    return NULL;
}
#undef RPC_SD_ROOT

// Explicit disc choices must never fall back to a
// different, writable volume. The guest still validates ROM and geometry.
static int rpc_osd_resolve(unsigned choice, struct rpc_osd_profile *p, int logfd, char *boot, char *extra)
{
    static char *const cpus[] = {"SA110","ARM610","ARM710","SA110"};
    static char *const roms[] = {
        RPC_MENU_DIR "RISCOS.ROM", RPC_MENU_DIR "RISCOS600.ROM",
        RPC_MENU_DIR "RISCOS700.ROM", RPC_MENU_DIR "RISCOS256.ROM"
    };
    static char *const boots[] = {
        NULL, RPC_MENU_DIR "HD4.hdf", RPC_MENU_DIR "HD4-46.hdf", RPC_MENU_DIR "Editors.hdf"
    };
    static char *const data[] = {
        NULL, RPC_MENU_DIR "Demos.hdf", RPC_MENU_DIR "Pouet.hdf", RPC_MENU_DIR "HD5.hdf"
    };
    if (choice >= 64) return OSD_FAILURE;
    unsigned model=choice&3, drive=(choice>>2)&3;
    struct stat st;
    *p=(struct rpc_osd_profile){cpus[model], model==3 ? "256" : "128",
                               roms[model],boots[drive],extra ? extra : data[choice>>4]};
    if ((model==1 || model==2) && lstat(p->rom,&st) && errno==ENOENT) p->rom=roms[0];
    if (boot) p->boot=boot;
    else if (!drive) p->boot=(lstat(boots[2],&st) && errno==ENOENT) ? boots[1] : boots[2];
    dprintf(logfd,"Start %s/%s ROM=%s :4=%s :5=%s\n",p->cpu,p->ram,p->rom,p->boot,
            p->data ? p->data : "off");
    if (!rpc_osd_file(p->rom,1)) return OSD_ROM;
    if (!rpc_osd_file(p->boot,0)) return OSD_BOOT;
    if (drive==3) {
        char label[10];
        int fd=open(p->boot,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if (fd<0) return OSD_BOOT;
        ssize_t got=pread(fd,label,sizeof label,3542);
        close(fd);
        if (got!=sizeof label || memcmp(label,"Editors   ",sizeof label)) return OSD_BOOT;
    }
    if (p->data) {
        struct stat a,b;
        if (!rpc_osd_file(p->data,0) || lstat(p->boot,&a) || lstat(p->data,&b))
            return OSD_DATA;
        if (a.st_dev==b.st_dev && a.st_ino==b.st_ino) {
            dprintf(logfd,"OSD :4 and :5 cannot use the same image.\n");
            return OSD_DATA;
        }
    }
    return OSD_OK;
}

static int rpc_osd_select(unsigned choice, struct rpc_osd_profile *p, int logfd)
{
    return rpc_osd_resolve(choice,p,logfd,NULL,NULL);
}

// RPCH extends the seven RPCR bits without reusing live menu bits. RPCP assignments
// remain unchanged in rpc_osd_select for pre-v82 callers.
static int rpc_osd_select82(unsigned choice, struct rpc_osd_profile *p, int logfd)
{
    static char *const boot82[] = {
        RPC_MENU_DIR "HD4-46.hdf", RPC_MENU_DIR "Bench81/HD4-Plus.hdf",
        RPC_MENU_DIR "HD4.hdf", RPC_MENU_DIR "Editors.hdf"
    };
    static const unsigned previous[] = {2,2,1,3,1};
    unsigned drive=((choice>>2)&3)|((choice>>5)&4), model=choice&3;
    unsigned data=((choice>>4)&3)|((choice>>6)&4);
    unsigned floppy=(choice>>9)&3, load=(choice>>11)&1;
    unsigned direct=(choice>>12)&1;
    unsigned midi=(choice>>13)&1;
    if (choice>>14) return OSD_FAILURE;
    if (drive>4) return OSD_BOOT;
    if (data>5) return OSD_DATA;
    char *boot=drive==4 ? rpc_osd_slot86(0,logfd) : boot82[drive];
    if (!boot) return OSD_BOOT;
    char *extra=data==4 ? RPC_MENU_DIR "RPC-JASDOOM.HDF" :
                data==5 ? rpc_osd_slot86(1,logfd) : NULL;
    if (data>=4 && !extra) return OSD_DATA;
    int profile=(choice&64)!=0;
    int main=model==0 && drive<2;
    if (floppy==3 || (load && (floppy!=1 || !main || direct))) return OSD_FLOPPY;
    char *disc=floppy==1 ? RPC_MENU_DIR "IceModes.adf" :
               floppy==2 ? rpc_osd_slot86(2,logfd) : NULL;
    if (floppy) {
        struct stat st;
        if (!disc || !rpc_osd_file(disc,1) || lstat(disc,&st)) return OSD_FLOPPY;
        if (floppy==1 && st.st_size!=819200) return OSD_FLOPPY;
        switch (st.st_size) {
            case 368640: case 655360: case 737280: case 819200:
            case 1474560: case 1638400: break;
            default: return OSD_FLOPPY;
        }
    }
    // Do not probe a different boot disc even temporarily in the Plus case.
    int rc=rpc_osd_resolve((choice&0x33)|(previous[drive]<<2),p,logfd,boot,extra);
    if (rc) return rc;
    if (direct) {
        struct stat target,other;
        if (access(p->boot,W_OK) || lstat(p->boot,&target) ||
            lstat(p->rom,&other) || (target.st_dev==other.st_dev && target.st_ino==other.st_ino) ||
            (disc && (lstat(disc,&other) ||
                      (target.st_dev==other.st_dev && target.st_ino==other.st_ino)))) {
            dprintf(logfd,"Write4: :4 not writable or same file as ROM/floppy. No fallback.\n");
            return OSD_BOOT;
        }
    }
    // Keep the 82 mailbox and loader ABI. Distinct filenames prevent a
    // control or a diagnostic run from overwriting the regular sample.
#ifdef RPC_BASE85
    const char *name=profile ? "ControlP87" :
                     !main ? "OSD87" : drive==1 ? "Games87" : "Control87";
#elif defined(RPC_ALT86)
    const char *name=profile ? "AltP87" :
                     !main ? "OSD87" : drive==1 ? "Games87" : "Alt87";
#elif defined(RPC_NO_WATCH83)
    const char *name=profile ? "NoWatchP87" :
                     !main ? "OSD87" : drive==1 ? "Games87" : "NoWatch87";
#else
    const char *name=profile ? "Profile87" :
                     !main ? "OSD87" : drive==1 ? "Games87" : "RMA87";
#endif
    // HD5 is the optional arcade disc. A game after the desktop
    // benchmark must not replace the only copy of RMA or Profile.
    if (data==4) name=profile ? "JasDoomP87" : "JasDoom87";
    else if (drive==4 || data==5) name=profile ? "SDP87" : "SD87";
    else if (data==3) name=profile ? "ArcadeP87" : "Arcade87";
    static const char *const switches[]={
        "RISCPC_SVGA73","RISCPC_STREAM_LOAD","RISCPC_STREAM_STM",
        "RISCPC_RESERVE","RISCPC_REWATCH","RISCPC_RMA_TRACE","RISCPC_TEST82",NULL
    };
    static const char *const meters[]={
        "RISCPC_PROFILE78","RISCPC_PROFILE79","RISCPC_PROFILE80",NULL
    };
    static const char *const cleanup[]={
        "RISCPC_LEGACY_FLYBACK","RISCPC_STRIDE","RISCPC_RGB332",
        "RISCPC_JIT77","RISCPC_BASE77","RISCPC_AUDIO_GAIN","RISCPC_CADENCE",
        "RISCPC_STREAM","RISCPC_CLOCK","RISCPC_BOOT_POLL","RISCPC_PROFILE",NULL
    };
    for (unsigned i=0;cleanup[i];i++) if (unsetenv(cleanup[i])) return OSD_FAILURE;
    for (unsigned i=0;switches[i];i++) if (setenv(switches[i],"1",1)) return OSD_FAILURE;
    for (unsigned i=0;meters[i];i++)
        if (profile ? setenv(meters[i],"1",1) : unsetenv(meters[i])) return OSD_FAILURE;
    if ((disc ? setenv("RISCPC_FLOPPY87",disc,1) : unsetenv("RISCPC_FLOPPY87")) ||
        (load ? setenv("RISCPC_MDF87","1",1) : unsetenv("RISCPC_MDF87")) ||
        (midi ? setenv("RISCPC_MIDI88","1",1) : unsetenv("RISCPC_MIDI88")) ||
        setenv("RISCPC_OVERLAY82",direct?"write4":main?"rma":"1",1) ||
        setenv("RISCPC_TRACE_NAME",name,1) ||
        (main ? setenv("RISCPC_MONITOR","1",1) : unsetenv("RISCPC_MONITOR")))
        return OSD_FAILURE;
    dprintf(logfd,"Icebird 88 profile=%s :4 %s, :5 read-only, :0=%s MDF=%u MIDI=%s\n",
            name,direct ? "persistent HDF" : "temporary RAM",disc ? disc : "empty",load,midi ? "FluidSynth":"Off");
    return OSD_OK;
}

static int rpc_osd_launch(int ctl, int lock, int logfd, unsigned choice)
{
    struct rpc_osd_profile p;
    int error=rpc_session82 ? rpc_osd_select82(choice,&p,logfd) : rpc_osd_select(choice,&p,logfd);
    if (error) return error;
    if (setenv("RISCPC_CPU",p.cpu,1) || setenv("RISCPC_RAM_MB",p.ram,1)) return OSD_FAILURE;
    char *args[7]={"riscpc","--hd4",p.boot,NULL,NULL,NULL,NULL};
    int n=3;
    if (p.data) { args[n++]="--hd5"; args[n++]=p.data; }
    args[n]=p.rom;
    if (rpc_session82 && !hdmi_core()) return -1;
    int guest=rpc_menu_log(0);
    if (guest<0) return OSD_FAILURE;
    // hdmi_open in the exec'd child takes the same lock. No writes by
    // this process until the child has flushed, closed and exited.
    if (flock(lock,LOCK_UN)) { close(guest); return OSD_FAILURE; }
    int rc=rpc_menu_child(ctl,&guest,args,0);
    if (guest>=0) {
        dprintf(guest,"HPS exit=%d\n",rc);
        rpc_menu_snapshot(guest,p.data);
        close(guest);
    }
    if (flock(lock,LOCK_EX|LOCK_NB)) return -1;
    return rc ? OSD_FAILURE : OSD_OK;
}

// FPGA word 2: heartbeat, request counter, menu selection, Start snapshot.
// The single 32-bit snapshot is independent of the keyboard event FIFO.
// Require a fresh, advancing profile beacon on every attach. A previous
// session's retained DDR and old RBFs must never trigger a launch.
static int rpc_osd_loop(int ctl, int lock, int logfd)
{
    FILE *f=fopen("/proc/iomem","r");
    if (!f || !hdmi_check_ram(f)) {
        if (f) fclose(f);
        dprintf(logfd,"Cannot verify DDR window. No writes.\n");
        return 1;
    }
    fclose(f);
    int fd=open("/dev/mem",O_RDWR|O_CLOEXEC|O_SYNC);
    if (fd<0) { dprintf(logfd,"Cannot open DDR.\n"); return 1; }
    volatile uint32_t *s=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,IB_BASE);
    close(fd);
    if (s==MAP_FAILED) { dprintf(logfd,"Cannot map DDR.\n"); return 1; }
    struct pollfd control={ctl,POLLIN,0};
    unsigned char tick=0, seq=0;
    int valid=0, feedback=OSD_OK, rc=0;
    uint32_t attached=0;
    unsigned long long deadline=hdmi_ms()+2500;
    for (;;) {
        int event=poll(&control,1,25);
        if (event<0 && errno==EINTR) continue;
        if (!hdmi_core()) break;
        unsigned long long now=hdmi_ms();
        if (now>=deadline) {
            dprintf(logfd,"No fresh OSD heartbeat. Check RiscPC.rbf and starter versions.\n");
            rc=1;
            break;
        }
        uint32_t word=s[2];
        unsigned char beat=word>>24, request=word>>16;
        // The two adjacent beacons are separate writes. A new frame may
        // intervene between these reads. Retry instead of using a torn pair.
        uint32_t id=s[3];
        unsigned required=id==RPC_OSD_M ? 0xc000u : 0xc080u;
        int supported=rpc_session82 ? (id==RPC_OSD_R || id==RPC_OSD_H || id==RPC_OSD_W || id==RPC_OSD_D || id==RPC_OSD_M) : id==RPC_OSD_ID;
        if (s[1]!=IB_ID || !supported || (rpc_session82 && (word&required)!=required) ||
            (s[0]>>24)!=beat || s[2]!=word || s[3]!=id) {
            if (event) break;
            continue;
        }
        if (event) {
            if (valid>=3) { s[IB_HEADER+1]=0; hdmi_fence(); }
            break;
        }
        if (attached!=id) {
            attached=id;
            valid=0;
            feedback=OSD_OK;
        }
        if (valid && tick==beat) continue;
        tick=beat;
        if (valid<3) {
            seq=request;
            if (++valid<3) continue;
            dprintf(logfd,"Ready. Win+F12 -> Start desktop. F12 -> RISC OS.\n");
        }
        deadline=now+750;
        if (request!=seq) {
            s[IB_HEADER+1]=0;
            hdmi_fence();
            if ((unsigned char)(request-seq)!=1) {
                dprintf(logfd,"Lost OSD sequence. Ignoring request.\n");
                valid=0;
                continue;
            }
            // RPCW adds the floppy and mode selections in 11:9.
            unsigned choice=word&0x7f;
            if (id==RPC_OSD_H || id==RPC_OSD_W || id==RPC_OSD_D || id==RPC_OSD_M) choice|=(word>>5)&0x180;
            if (id==RPC_OSD_W || id==RPC_OSD_D || id==RPC_OSD_M) choice|=word&0xe00;
            // Earlier protocols put a LIVE CPU selection in bit 8.
            if (id==RPC_OSD_D || id==RPC_OSD_M) choice|=(word&0x100u)<<4;
            // Only RPCM makes bit 7 a music choice. It implied VIDC16 before.
            if (id==RPC_OSD_M) choice|=(word&0x80u)<<6;
            feedback=rpc_osd_launch(ctl,lock,logfd,choice);
            if (feedback<0) { rc=1; break; }
            dprintf(logfd,"OSD result=%d\n",feedback);
            valid=0;
            deadline=hdmi_ms()+2500;
            continue;
        }
        // While idle the audio control word belongs to the launcher.
        // Echo the heartbeat to disarm Start if this process goes away.
        s[IB_HEADER+1]=RPC_OSD_IDLE | ((uint32_t)tick<<16) | ((uint32_t)seq<<8) | feedback;
        hdmi_fence();
    }
    munmap((void *)s,4096);
    return rc;
}
