// SPDX-License-Identifier: GPL-2.0-only
// One supervisor per loaded core. Only the guest owns the IDE files and
// audio channel while it runs. The FPGA snapshots the selection on Start.
#include <stdint.h>
#include <sys/mman.h>

enum { RPC_OSD_ID = 0x52504350, RPC_OSD_IDLE = 0x5c000000 };
enum { OSD_OK, OSD_ROM, OSD_BOOT, OSD_DATA, OSD_FAILURE };

struct rpc_osd_profile {
    char *cpu, *ram, *rom, *boot, *data;
};

static int rpc_osd_file(const char *path, int rom)
{
    struct stat st;
    return !lstat(path,&st) && S_ISREG(st.st_mode) && (!rom || st.st_size>0)
           && access(path,R_OK)==0;
}

// Fixed names only. Explicit disc choices must never fall back to a
// different, writable volume. The guest still validates ROM and geometry.
static int rpc_osd_resolve(unsigned choice, struct rpc_osd_profile *p, int logfd, char *boot)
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
                               roms[model],boots[drive],data[choice>>4]};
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
    if (p->data && !rpc_osd_file(p->data,0)) return OSD_DATA;
    return OSD_OK;
}

static int rpc_osd_select(unsigned choice, struct rpc_osd_profile *p, int logfd)
{
    return rpc_osd_resolve(choice,p,logfd,NULL);
}

// RPCR captures all seven bits together. The original RPCP assignments
// remain unchanged in rpc_osd_select for pre-v82 callers.
static int rpc_osd_select82(unsigned choice, struct rpc_osd_profile *p, int logfd)
{
    static char *const boot82[] = {
        RPC_MENU_DIR "HD4-46.hdf", RPC_MENU_DIR "Bench81/HD4-Plus.hdf",
        RPC_MENU_DIR "HD4.hdf", RPC_MENU_DIR "Editors.hdf"
    };
    static const unsigned previous[] = {2,2,1,3};
    unsigned drive=(choice>>2)&3, model=choice&3;
    int profile=(choice&64)!=0;
    int main=model==0 && drive<2;
    // Do not probe a different boot disc even temporarily in the Plus case.
    int rc=rpc_osd_resolve((choice&0x33)|(previous[drive]<<2),p,logfd,boot82[drive]);
    if (rc) return rc;
    // Keep the 82 mailbox and loader ABI. Distinct filenames prevent a
    // control or a diagnostic run from overwriting the regular sample.
#ifdef RPC_BASE85
    const char *name=profile ? "ControlP86" :
                     !main ? "OSD86" : drive==1 ? "Games86" : "Control86";
#elif defined(RPC_ALT86)
    const char *name=profile ? "AltP86" :
                     !main ? "OSD86" : drive==1 ? "Games86" : "Alt86";
#elif defined(RPC_NO_WATCH83)
    const char *name=profile ? "NoWatchP86" :
                     !main ? "OSD86" : drive==1 ? "Games86" : "NoWatch86";
#else
    const char *name=profile ? "Profile86" :
                     !main ? "OSD86" : drive==1 ? "Games86" : "RMA86";
#endif
    // HD5 is the optional arcade disc. A game after the desktop
    // benchmark must not replace the only copy of RMA or Profile.
    if (((choice>>4)&3)==3) name=profile ? "ArcadeP86" : "Arcade86";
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
    if (setenv("RISCPC_OVERLAY82",main?"rma":"1",1) ||
        setenv("RISCPC_TRACE_NAME",name,1) ||
        (main ? setenv("RISCPC_MONITOR","1",1) : unsetenv("RISCPC_MONITOR")))
        return OSD_FAILURE;
    dprintf(logfd,"Icebird 86 profile=%s :4 temporary RAM, :5 read-only\n",name);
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
        if (s[1]!=IB_ID || s[3]!=(rpc_session82 ? 0x52504352u : RPC_OSD_ID) ||
            (rpc_session82 && (word&0xc080u)!=0xc080u) || (s[0]>>24)!=beat) {
            if (event) break;
            continue;
        }
        if (event) {
            if (valid>=3) { s[IB_HEADER+1]=0; hdmi_fence(); }
            break;
        }
        if (valid && tick==beat) continue;
        tick=beat;
        if (valid<3) {
            seq=request;
            if (++valid<3) continue;
            dprintf(logfd,"Ready. F12 -> Start desktop.\n");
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
            // RPCR uses bit 6 for diagnostics. RPCP continues to reject it.
            feedback=rpc_osd_launch(ctl,lock,logfd,word&0x7f);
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
