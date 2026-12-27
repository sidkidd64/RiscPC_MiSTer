// SPDX-License-Identifier: GPL-2.0-only
// MiSTer Scripts launcher. No changes to MiSTer, init or bootcore.
// A private FIFO and advisory lock reach only this supervisor.
// The HPS still checks /tmp/CORENAME, the DDR range and the FPGA heartbeat.
#include <errno.h>
#include <stdlib.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define RPC_MENU_DIR "/media/fat/games/RiscPC/"
#define RPC_MENU_RBF "/media/fat/_Computer/RiscPC.rbf"
#define RPC_MENU_TEST81 RPC_MENU_DIR "Compare81/RiscPC.rbf"
#define RPC_MENU_TEST80 RPC_MENU_DIR "Compare80/RiscPC.rbf"
#define RPC_MENU_TEST79 RPC_MENU_DIR "Compare79/RiscPC.rbf"
#define RPC_MENU_TEST78 RPC_MENU_DIR "Compare78/RiscPC.rbf"
#define RPC_MENU_TEST77 RPC_MENU_DIR "Compare77/RiscPC.rbf"
#define RPC_MENU_TEST76 RPC_MENU_DIR "Compare76/RiscPC.rbf"
#define RPC_MENU_TEST75 RPC_MENU_DIR "Compare75/RiscPC.rbf"
#define RPC_MENU_TEST74 RPC_MENU_DIR "Compare74/RiscPC.rbf"
#define RPC_MENU_TEST73 RPC_MENU_DIR "Compare73/RiscPC.rbf"

static int rpc_test_core81(void)
{
    const char *opt=getenv("RISCPC_TEST81");
    return opt && !strcmp(opt,"1");
}

static int rpc_test_core80(void)
{
    const char *opt=getenv("RISCPC_TEST80");
    return opt && !strcmp(opt,"1");
}

static int rpc_test_core79(void)
{
    const char *opt=getenv("RISCPC_TEST79");
    return opt && !strcmp(opt,"1");
}

static int rpc_test_core78(void)
{
    const char *opt=getenv("RISCPC_TEST78");
    return opt && !strcmp(opt,"1");
}

static int rpc_test_core77(void)
{
    const char *opt=getenv("RISCPC_TEST77");
    return opt && !strcmp(opt,"1");
}

static int rpc_test_core76(void)
{
    const char *opt=getenv("RISCPC_TEST76");
    return opt && !strcmp(opt,"1");
}

static int rpc_test_core75(void)
{
    const char *opt=getenv("RISCPC_TEST75");
    return opt && !strcmp(opt,"1");
}

static int rpc_test_core74(void)
{
    const char *opt=getenv("RISCPC_TEST74");
    return opt && !strcmp(opt,"1");
}

static int rpc_test_core73(void)
{
    const char *opt=getenv("RISCPC_SVGA73");
    return opt && !strcmp(opt,"1");
}

#define RPC_MENU_LOG RPC_MENU_DIR "RiscPC.log"
#define RPC_MENU_PREV RPC_MENU_DIR "RiscPC.prev.log"
#define RPC_MENU_BENCH RPC_MENU_DIR "Benchmark.log"

#define RPC_MENU_CTL "/tmp/riscpc48-menu.fifo"

// Local to the attach process. The guest receives only the resulting profile.
static int rpc_session82;

static unsigned rpc_log_kib(void)
{
    return (rpc_session82 || rpc_test_core81() || rpc_test_core80() || rpc_test_core79() || rpc_test_core78() || rpc_test_core77() ||
            rpc_test_core76() || rpc_test_core75() || rpc_test_core74()) ? 960u : 512u;
}

static int rpc_open_log(const char *path, int rotate)
{
    struct stat st;
    if (!lstat(path,&st) && (!S_ISREG(st.st_mode) || st.st_nlink != 1)) return -1;
    if (rotate && rename(path, RPC_MENU_PREV) && errno != ENOENT) return -1;
    int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_CREAT | O_NOFOLLOW, 0600);
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        ftruncate(fd, 0)) {
        if (fd >= 0) close(fd);
        return -1;
    }
    return fd;
}

static int rpc_menu_log(int bench)
{
    return rpc_open_log(bench ? RPC_MENU_BENCH : RPC_MENU_LOG, !bench);
}

// Retain the final log segment of each demo profile even after rebooting
// into the normal desktop. Publish only after a full copy was flushed.
static int rpc_session_copy(int logfd, const char *path)
{
    char name[] = RPC_MENU_DIR ".rpc-XXXXXX";
    struct stat st;
    if (!lstat(path,&st) && (!S_ISREG(st.st_mode) || st.st_nlink!=1)) return -1;
    int fd = mkstemp(name);
    if (fd < 0) return -1;
    char data[4096];
    off_t pos = 0;
    int ok = 0;
    while (pos < (rpc_log_kib()+1)*1024) {
        ssize_t got = pread(logfd,data,sizeof data,pos);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) break;
        if (!got) { ok=1; break; }
        for (ssize_t off=0; off<got;) {
            ssize_t n=write(fd,data+off,got-off);
            if (n<0 && errno==EINTR) continue;
            if (n<=0) goto finish;
            off+=n;
        }
        pos+=got;
    }
finish:
    if (fsync(fd)) ok=0;
    if (close(fd)) ok=0;
    if (ok && !rename(name,path)) return 0;
    unlink(name);
    return -1;
}

#if defined(__arm__) && defined(SYS_sched_setaffinity)
// Only the freshly forked emulator changes its own mask. Main's scripts
// can inherit CPU1 alone. Pin77 tests CPU0, leaving CPU1 available to
// Main, while the other launches retain the two-core scheduling policy.
static unsigned rpc_read_mask77(void)
{
#ifdef SYS_sched_getaffinity
    // The syscall requires a buffer large enough for the kernel's CPU
    // configuration, even if only two cores are physically present.
    unsigned long actual[32]={0};
    if (syscall(SYS_sched_getaffinity,0,sizeof actual,actual)<=0) return 0;
    for (unsigned i=1;i<32;++i) if (actual[i]) return 0;
    if (actual[0]<=3) return (unsigned)actual[0];
#endif
    return 0;
}

static void rpc_guest_affinity77(int bench)
{
    int unpinned=!bench && (rpc_session82 || rpc_test_core81() || rpc_test_core80() || rpc_test_core79() || rpc_test_core78());
    int test=unpinned || (!bench && rpc_test_core77());
    const char *trace=test ? getenv("RISCPC_TRACE_NAME") : NULL;
    // Keep all comparisons since v78 on the same scheduling policy.
    const char *pin=test && !unpinned ? getenv("RISCPC_PIN77") : NULL;
    const char *profile=!trace ? "unknown" :
                        !strcmp(trace,"RMA86") ? "RMA86" :
                        !strcmp(trace,"Profile86") ? "Profile86" :
                        !strcmp(trace,"Games86") ? "Games86" :
                        !strcmp(trace,"Arcade86") ? "Arcade86" :
                        !strcmp(trace,"ArcadeP86") ? "ArcadeP86" :
                        !strcmp(trace,"JasDoom86") ? "JasDoom86" :
                        !strcmp(trace,"JasDoomP86") ? "JasDoomP86" :
                        !strcmp(trace,"SD86") ? "SD86" :
                        !strcmp(trace,"SDP86") ? "SDP86" :
                        !strcmp(trace,"OSD86") ? "OSD86" :
                        !strcmp(trace,"NoWatch86") ? "NoWatch86" :
                        !strcmp(trace,"NoWatchP86") ? "NoWatchP86" :
                        !strcmp(trace,"Control86") ? "Control86" :
                        !strcmp(trace,"ControlP86") ? "ControlP86" :
                        !strcmp(trace,"Alt86") ? "Alt86" :
                        !strcmp(trace,"AltP86") ? "AltP86" :
                        !strcmp(trace,"RMA85") ? "RMA85" :
                        !strcmp(trace,"Profile85") ? "Profile85" :
                        !strcmp(trace,"Games85") ? "Games85" :
                        !strcmp(trace,"Arcade85") ? "Arcade85" :
                        !strcmp(trace,"ArcadeP85") ? "ArcadeP85" :
                        !strcmp(trace,"OSD85") ? "OSD85" :
                        !strcmp(trace,"NoWatch85") ? "NoWatch85" :
                        !strcmp(trace,"NoWatchP85") ? "NoWatchP85" :
                        !strcmp(trace,"Control85") ? "Control85" :
                        !strcmp(trace,"ControlP85") ? "ControlP85" :
                        !strcmp(trace,"RMA84") ? "RMA84" :
                        !strcmp(trace,"Profile84") ? "Profile84" :
                        !strcmp(trace,"Games84") ? "Games84" :
                        !strcmp(trace,"OSD84") ? "OSD84" :
                        !strcmp(trace,"NoWatch84") ? "NoWatch84" :
                        !strcmp(trace,"NoWatchP84") ? "NoWatchP84" :
                        !strcmp(trace,"Control84") ? "Control84" :
                        !strcmp(trace,"ControlP84") ? "ControlP84" :
                        !strcmp(trace,"RMA83") ? "RMA83" :
                        !strcmp(trace,"NoWatch83") ? "NoWatch83" :
                        !strcmp(trace,"NoWatchP83") ? "NoWatchP83" :
                        !strcmp(trace,"Profile83") ? "Profile83" :
                        !strcmp(trace,"Games83") ? "Games83" :
                        !strcmp(trace,"OSD83") ? "OSD83" :
                        !strcmp(trace,"IceBench81") ? "IceBench81" :
                        !strcmp(trace,"IceControl80") ? "IceControl80" :
                        !strcmp(trace,"Profile81") ? "Profile81" :
                        !strcmp(trace,"Profile80") ? "Profile80" :
                        !strcmp(trace,"Control81") ? "Control81" :
                        !strcmp(trace,"Control80") ? "Control80" :
                        !strcmp(trace,"VGA81") ? "VGA81" :
                        !strcmp(trace,"VGA80") ? "VGA80" :
                        !strcmp(trace,"RMA81") ? "RMA81" :
                        !strcmp(trace,"RMA80") ? "RMA80" :
                        !strcmp(trace,"Profile79") ? "Profile79" :
                        !strcmp(trace,"Control79") ? "Control79" :
                        !strcmp(trace,"VGA79") ? "VGA79" :
                        !strcmp(trace,"RMA79") ? "RMA79" :
                        !strcmp(trace,"Profile78") ? "Profile78" :
                        !strcmp(trace,"Control78") ? "Control78" :
                        !strcmp(trace,"VGA78") ? "VGA78" :
                        !strcmp(trace,"RMA78") ? "RMA78" :
                        !strcmp(trace,"Pin77") ? "Pin77" :
                        !strcmp(trace,"Control77") ? "Control77" :
                        !strcmp(trace,"VGA77") ? "VGA77" :
                        !strcmp(trace,"RMA77") ? "RMA77" : "unknown";
    unsigned long mask=pin && !strcmp(pin,"1") && !strcmp(profile,"Pin77") ? 1 : 3;
    const unsigned requested=mask;
    int failed=syscall(SYS_sched_setaffinity,0,sizeof mask,&mask)!=0;
    if (!test) return;
    unsigned actual=rpc_read_mask77();
    int fallback=failed || actual!=requested;
    if (fallback && requested==1) {
        mask=3;
        (void)syscall(SYS_sched_setaffinity,0,sizeof mask,&mask);
        actual=rpc_read_mask77();
    }
    static const char *const names[]={"unknown","0","1","0,1"};
    dprintf(STDOUT_FILENO,"Affinity77 requested=%s effective=%s fallback=%d profile=%s\n",
            names[requested],names[actual],fallback,profile);
}
#endif

// One child at a time. Re-exec the running image, even if RiscPC.sh has
// already cleaned up the temporary binary. Keep draining on a full card.
static int rpc_menu_child(int ctl, int *logfd, char **args, int bench)
{
    int out[2];
    if (pipe(out)) return 1;
    pid_t pid = fork();
    if (pid == 0) {
        close(out[0]);
        if (dup2(out[1], STDOUT_FILENO) < 0 || dup2(out[1], STDERR_FILENO) < 0)
            _exit(126);
        close(out[1]);
#if defined(__arm__) && defined(SYS_sched_setaffinity)
        rpc_guest_affinity77(bench);
#endif
        execv("/proc/self/exe", args);
        perror("HPS launch");
        _exit(127);
    }
    close(out[1]);
    if (pid < 0) { close(out[0]); return 1; }
    struct pollfd fds[2] = {{ctl,POLLIN,0}, {out[0],POLLIN,0}};
    size_t written = 0;
    for (;;) {
        int n = poll(fds, 2, -1);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || fds[0].revents) {
            // pid is our own unreaped child. Let its SIGTERM handler mute
            // sound and flush the disk. Never kill by name or escalate.
            kill(pid, SIGTERM);
            fds[0].fd = -1;
            if (n < 0) break;
        }
        if (!fds[1].revents) continue;
        char buf[4096];
        ssize_t got = read(out[0], buf, sizeof buf);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        if (*logfd < 0) continue;
        if (!bench && written + (size_t)got > rpc_log_kib()*1024) {
            close(*logfd);
            *logfd = rpc_menu_log(0);
            written = 0;
        }
        for (ssize_t off = 0; *logfd >= 0 && off < got;) {
            ssize_t len = write(*logfd,buf+off,got-off);
            if (len < 0 && errno == EINTR) continue;
            if (len <= 0) { close(*logfd); *logfd = -1; break; }
            off += len;
            written += len;
        }
    }
    close(out[0]);
    int status;
    while (waitpid(pid,&status,0) < 0) if (errno != EINTR) return 1;
    if (*logfd >= 0) fsync(*logfd);
    return *logfd < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0;
}

// Main_MiSTer input.cpp consumes a single newline-terminated FIFO command.
// Never allow a missing or unserviced FIFO to block the Scripts menu.
static int rpc_menu_load(void)
{
    char name[64] = {0};
    FILE *f = fopen("/tmp/CORENAME","r");
    if (!f) return -1;
    if (fgets(name,sizeof name,f)) name[strcspn(name,"\r\n")] = 0;
    fclose(f);
    if (strcasecmp(name,"MENU")) return -1;
    int fd = open("/dev/MiSTer_cmd",O_WRONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    const char *cmd=rpc_test_core81() ? "load_core " RPC_MENU_TEST81 "\n" :
                    rpc_test_core80() ? "load_core " RPC_MENU_TEST80 "\n" :
                    rpc_test_core79() ? "load_core " RPC_MENU_TEST79 "\n" :
                    rpc_test_core78() ? "load_core " RPC_MENU_TEST78 "\n" :
                    rpc_test_core77() ? "load_core " RPC_MENU_TEST77 "\n" :
                    rpc_test_core76() ? "load_core " RPC_MENU_TEST76 "\n" :
                    rpc_test_core75() ? "load_core " RPC_MENU_TEST75 "\n" :
                    rpc_test_core74() ? "load_core " RPC_MENU_TEST74 "\n" :
                    rpc_test_core73() ? "load_core " RPC_MENU_TEST73 "\n" :
                                       "load_core " RPC_MENU_RBF "\n";
    int ok = !fstat(fd,&st) && S_ISFIFO(st.st_mode) &&
             write(fd,cmd,strlen(cmd)) == (ssize_t)strlen(cmd);
    close(fd);
    return ok ? 0 : -1;
}

static void rpc_menu_snapshot(int logfd, const char *data)
{
    const char *monitor=getenv("RISCPC_MONITOR");
    const char *cpu=getenv("RISCPC_CPU"), *ram=getenv("RISCPC_RAM_MB");
    // Per-session diagnostics never take over the regular :5 demo log.
    // Use fixed leaf names only. These are final segments, like OSD profiles.
    const char *test=getenv("RISCPC_TRACE_NAME");
    if (test) {
        const char *path=
            !strcmp(test,"RMA86") ? RPC_MENU_DIR "Icebird/RMA86.log" :
            !strcmp(test,"Profile86") ? RPC_MENU_DIR "Icebird/Profile86.log" :
            !strcmp(test,"Games86") ? RPC_MENU_DIR "Icebird/Games86.log" :
            !strcmp(test,"Arcade86") ? RPC_MENU_DIR "Icebird/Arcade86.log" :
            !strcmp(test,"ArcadeP86") ? RPC_MENU_DIR "Icebird/ArcadeP86.log" :
            !strcmp(test,"JasDoom86") ? RPC_MENU_DIR "Icebird/JasDoom86.log" :
            !strcmp(test,"JasDoomP86") ? RPC_MENU_DIR "Icebird/JasDoomP86.log" :
            !strcmp(test,"SD86") ? RPC_MENU_DIR "Icebird/SD86.log" :
            !strcmp(test,"SDP86") ? RPC_MENU_DIR "Icebird/SDP86.log" :
            !strcmp(test,"OSD86") ? RPC_MENU_DIR "Icebird/OSD86.log" :
            !strcmp(test,"NoWatch86") ? RPC_MENU_DIR "Icebird/NoWatch86.log" :
            !strcmp(test,"NoWatchP86") ? RPC_MENU_DIR "Icebird/NoWatchP86.log" :
            !strcmp(test,"Control86") ? RPC_MENU_DIR "Icebird/Control86.log" :
            !strcmp(test,"ControlP86") ? RPC_MENU_DIR "Icebird/ControlP86.log" :
            !strcmp(test,"Alt86") ? RPC_MENU_DIR "Icebird/Alt86.log" :
            !strcmp(test,"AltP86") ? RPC_MENU_DIR "Icebird/AltP86.log" :
            !strcmp(test,"RMA85") ? RPC_MENU_DIR "Icebird/RMA85.log" :
            !strcmp(test,"Profile85") ? RPC_MENU_DIR "Icebird/Profile85.log" :
            !strcmp(test,"Games85") ? RPC_MENU_DIR "Icebird/Games85.log" :
            !strcmp(test,"Arcade85") ? RPC_MENU_DIR "Icebird/Arcade85.log" :
            !strcmp(test,"ArcadeP85") ? RPC_MENU_DIR "Icebird/ArcadeP85.log" :
            !strcmp(test,"OSD85") ? RPC_MENU_DIR "Icebird/OSD85.log" :
            !strcmp(test,"NoWatch85") ? RPC_MENU_DIR "Icebird/NoWatch85.log" :
            !strcmp(test,"NoWatchP85") ? RPC_MENU_DIR "Icebird/NoWatchP85.log" :
            !strcmp(test,"Control85") ? RPC_MENU_DIR "Icebird/Control85.log" :
            !strcmp(test,"ControlP85") ? RPC_MENU_DIR "Icebird/ControlP85.log" :
            !strcmp(test,"RMA84") ? RPC_MENU_DIR "Icebird/RMA84.log" :
            !strcmp(test,"Profile84") ? RPC_MENU_DIR "Icebird/Profile84.log" :
            !strcmp(test,"Games84") ? RPC_MENU_DIR "Icebird/Games84.log" :
            !strcmp(test,"OSD84") ? RPC_MENU_DIR "Icebird/OSD84.log" :
            !strcmp(test,"NoWatch84") ? RPC_MENU_DIR "Icebird/NoWatch84.log" :
            !strcmp(test,"NoWatchP84") ? RPC_MENU_DIR "Icebird/NoWatchP84.log" :
            !strcmp(test,"Control84") ? RPC_MENU_DIR "Icebird/Control84.log" :
            !strcmp(test,"ControlP84") ? RPC_MENU_DIR "Icebird/ControlP84.log" :
            !strcmp(test,"RMA83")       ? RPC_MENU_DIR "Icebird/RMA83.log" :
            !strcmp(test,"NoWatch83")       ? RPC_MENU_DIR "Icebird/NoWatch83.log" :
            !strcmp(test,"NoWatchP83")       ? RPC_MENU_DIR "Icebird/NoWatchP83.log" :
            !strcmp(test,"Profile83")   ? RPC_MENU_DIR "Icebird/Profile83.log" :
            !strcmp(test,"Games83")     ? RPC_MENU_DIR "Icebird/Games83.log" :
            !strcmp(test,"OSD83")       ? RPC_MENU_DIR "Icebird/OSD83.log" :
            !strcmp(test,"RMA81")       ? RPC_MENU_DIR "Compare81/RMA81.log" :
            !strcmp(test,"RMA80")       ? RPC_MENU_DIR "Compare80/RMA80.log" :
            !strcmp(test,"VGA81")       ? RPC_MENU_DIR "Compare81/VGA81.log" :
            !strcmp(test,"VGA80")       ? RPC_MENU_DIR "Compare80/VGA80.log" :
            !strcmp(test,"Profile81")   ? RPC_MENU_DIR "Compare81/Profile81.log" :
            !strcmp(test,"Profile80")   ? RPC_MENU_DIR "Compare80/Profile80.log" :
            !strcmp(test,"Control81")   ? RPC_MENU_DIR "Compare81/Control81.log" :
            !strcmp(test,"Control80")   ? RPC_MENU_DIR "Compare80/Control80.log" :
            !strcmp(test,"RMA79")       ? RPC_MENU_DIR "Compare79/RMA79.log" :
            !strcmp(test,"VGA79")       ? RPC_MENU_DIR "Compare79/VGA79.log" :
            !strcmp(test,"Profile79")   ? RPC_MENU_DIR "Compare79/Profile79.log" :
            !strcmp(test,"Control79")   ? RPC_MENU_DIR "Compare79/Control79.log" :
            !strcmp(test,"RMA78")       ? RPC_MENU_DIR "Compare78/RMA78.log" :
            !strcmp(test,"VGA78")       ? RPC_MENU_DIR "Compare78/VGA78.log" :
            !strcmp(test,"Profile78")   ? RPC_MENU_DIR "Compare78/Profile78.log" :
            !strcmp(test,"Control78")   ? RPC_MENU_DIR "Compare78/Control78.log" :
            !strcmp(test,"RMA77")       ? RPC_MENU_DIR "Compare77/RMA77.log" :
            !strcmp(test,"VGA77")       ? RPC_MENU_DIR "Compare77/VGA77.log" :
            !strcmp(test,"Pin77")       ? RPC_MENU_DIR "Compare77/Pin77.log" :
            !strcmp(test,"Control77")   ? RPC_MENU_DIR "Compare77/Control77.log" :
            !strcmp(test,"RMA76")       ? RPC_MENU_DIR "Compare76/RMA76.log" :
            !strcmp(test,"RMA75")       ? RPC_MENU_DIR "Compare75/RMA75.log" :
            !strcmp(test,"VGA76")       ? RPC_MENU_DIR "Compare76/VGA76.log" :
            !strcmp(test,"VGA75")       ? RPC_MENU_DIR "Compare75/VGA75.log" :
            !strcmp(test,"Palette76")     ? RPC_MENU_DIR "Compare76/Palette76.log" :
            !strcmp(test,"Clock75")     ? RPC_MENU_DIR "Compare75/Clock75.log" :
            !strcmp(test,"RMA74")       ? RPC_MENU_DIR "Compare74/RMA74.log" :
            !strcmp(test,"VGA74")       ? RPC_MENU_DIR "Compare74/VGA74.log" :
            !strcmp(test,"Clock74")     ? RPC_MENU_DIR "Compare74/Clock74.log" :
            !strcmp(test,"RMA73")       ? RPC_MENU_DIR "Compare73/RMA73.log" :
            !strcmp(test,"VGA73")       ? RPC_MENU_DIR "Compare73/VGA73.log" :
            !strcmp(test,"RMA72")       ? RPC_MENU_DIR "Compare72/RMA72.log" :
            !strcmp(test,"Control72")   ? RPC_MENU_DIR "Compare72/Control72.log" :
            !strcmp(test,"Clock72")     ? RPC_MENU_DIR "Compare72/Clock72.log" :
            !strcmp(test,"RMA71")      ? RPC_MENU_DIR "Compare71/RMA71.log" :
            !strcmp(test,"Manual71")   ? RPC_MENU_DIR "Compare71/Manual71.log" :
            !strcmp(test,"Control71")  ? RPC_MENU_DIR "Compare71/Control71.log" :
            !strcmp(test,"Compare71")  ? RPC_MENU_DIR "Compare71/Compare71.log" :
            !strcmp(test,"Compare70")  ? RPC_MENU_DIR "Compare70/Compare70.log" :
            !strcmp(test,"Classic70")  ? RPC_MENU_DIR "Compare70/Classic70.log" :
            !strcmp(test,"Baseline70") ? RPC_MENU_DIR "Compare70/Baseline70.log" :
            !strcmp(test,"RMA70")      ? RPC_MENU_DIR "Compare70/RMA70.log" : NULL;
        if (path) {
            struct stat st;
            const char *dir=strstr(path,"/Icebird/") ? RPC_MENU_DIR "Icebird" :
                            strstr(path,"/Compare81/") ? RPC_MENU_DIR "Compare81" :
                            strstr(path,"/Compare80/") ? RPC_MENU_DIR "Compare80" :
                            strstr(path,"/Compare79/") ? RPC_MENU_DIR "Compare79" :
                            strstr(path,"/Compare78/") ? RPC_MENU_DIR "Compare78" :
                            strstr(path,"/Compare77/") ? RPC_MENU_DIR "Compare77" :
                            strstr(path,"/Compare76/") ? RPC_MENU_DIR "Compare76" :
                            strstr(path,"/Compare75/") ? RPC_MENU_DIR "Compare75" :
                            strstr(path,"/Compare74/") ? RPC_MENU_DIR "Compare74" :
                            strstr(path,"/Compare73/") ? RPC_MENU_DIR "Compare73" :
                strstr(path,"/Compare72/") ? RPC_MENU_DIR "Compare72" :
                strstr(path,"/Compare71/") ?
                RPC_MENU_DIR "Compare71" : RPC_MENU_DIR "Compare70";
            if (lstat(dir,&st) || !S_ISDIR(st.st_mode) ||
                rpc_session_copy(logfd,path))
                dprintf(logfd,"Test log copy failed. Keep RiscPC.log.\n");
            fsync(logfd);
            return;
        }
    }
    const char *snapshot =
        cpu && !strcmp(cpu,"ARM610") ? RPC_MENU_DIR "RiscPC-600.log" :
        cpu && !strcmp(cpu,"ARM710") ? RPC_MENU_DIR "RiscPC-700.log" :
        ram && !strcmp(ram,"256") ? RPC_MENU_DIR "RiscPC-256.log" :
        monitor && !strcmp(monitor,"1") ?
        RPC_MENU_DIR "RiscPC-Overscan.log" :
        data && !strcmp(data,RPC_MENU_DIR "Pouet.hdf") ? RPC_MENU_DIR "RiscPC-Pouet.log" :
        data ? RPC_MENU_DIR "RiscPC-Demos.log" : NULL;
    if (snapshot && rpc_session_copy(logfd,snapshot))
        dprintf(logfd,"Profile log copy failed. Keep RiscPC.log.\n");
    fsync(logfd);
}

#include "rpc_osd.h"

// The watcher only observes Main. It does not own the active guest's FIFO,
// the HPS lock or the DDR window. Each rising edge gets ONE attach attempt.
// Losing the race to an older script, a stale bitstream, or a stop request
// cannot reload the core. Entering a different core rearms the watcher.
#define RPC_WATCH_FIFO82 "/tmp/riscpc82-watch.fifo"
static int rpc_menu(int argc, char **argv);
static int rpc_watch82(int stop)
{
    if (mkfifo(RPC_WATCH_FIFO82,0600) && errno!=EEXIST) return 1;
    int ctl=open(RPC_WATCH_FIFO82,(stop?O_WRONLY:O_RDWR)|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if (ctl<0 && stop && errno==ENXIO) return 0;
    struct stat st;
    if (ctl<0 || fstat(ctl,&st) || !S_ISFIFO(st.st_mode) || st.st_uid!=geteuid() ||
        st.st_nlink!=1 || (st.st_mode&0077)) return 1;
    if (stop) {
        signal(SIGPIPE,SIG_IGN);
        if (write(ctl,"Q",1)!=1) return 1;
        struct pollfd end={ctl,0,0};
        return !(poll(&end,1,3000)>0 && (end.revents&POLLERR));
    }
    if (flock(ctl,LOCK_EX|LOCK_NB)) {
        if (errno!=EWOULDBLOCK) return 1;
        puts("RiscPC-Helfer bereits bereit.");
        return 0;
    }
    // Before closing the terminal ensure the watch file isn't 0, 1 or 2.
    if (ctl<3) {
        int fd=fcntl(ctl,F_DUPFD_CLOEXEC,3);
        if (fd<0) return 1;
        close(ctl);
        ctl=fd;
    }
    int nullfd=open("/dev/null",O_RDWR);
    if (nullfd<0 || chdir("/")) return 1;
    fflush(NULL);
    pid_t daemon=fork();
    if (daemon<0) return 1;
    if (daemon) return 0;
    if (setsid()<0) _exit(1);
    signal(SIGHUP,SIG_IGN);
    signal(SIGCHLD,SIG_DFL);
    for (int i=0;i<3;i++) if (dup2(nullfd,i)<0) _exit(1);
    if (nullfd>2) close(nullfd);
    struct pollfd wake={ctl,POLLIN,0};
    int armed=1;
    pid_t supervisor=0;
    for (;;) {
        int n=poll(&wake,1,200);
        if (n<0 && errno==EINTR) continue;
        if (n) _exit(n<0);
        if (supervisor) {
            pid_t done=waitpid(supervisor,NULL,WNOHANG);
            if (done==supervisor || (done<0 && errno==ECHILD)) supervisor=0;
        }
        if (!hdmi_core()) { armed=1; continue; }
        if (!armed || supervisor) continue;
        armed=0;
        pid_t child=fork();
        if (!child) {
            close(ctl);
            char *args[]={"riscpc","--menu-attach82",NULL};
            _exit(rpc_menu(2,args));
        }
        if (child>0) supervisor=child;
    }
}

static int rpc_menu(int argc, char **argv)
{
    int bench = !strcmp(argv[1],"--menu-benchmark");
    int stop = !strcmp(argv[1],"--menu-stop");
    if (argc==2 && !strcmp(argv[1],"--menu-watch82")) return rpc_watch82(0);
    if (argc==2 && !strcmp(argv[1],"--menu-unwatch82")) return rpc_watch82(1);
    rpc_session82 = !strcmp(argv[1],"--menu-attach82");
    if (rpc_session82 && !hdmi_core()) return 1;
    int osd = rpc_session82 || !strcmp(argv[1],"--menu-osd");
    int burst_cpu = !strcmp(argv[1],"--menu-burst");
    int manual = !strcmp(argv[1],"--menu-wait");
    if ((bench || stop || osd) ? argc != 2 :
        ((!manual && !burst_cpu && strcmp(argv[1],"--menu-start")) || (argc != 5 && argc != 7) ||
        strcmp(argv[2],"--hd4") || (argc == 7 && strcmp(argv[4],"--hd5")) ||
        (strcmp(argv[argc-1],RPC_MENU_DIR "RISCOS.ROM") &&
         strcmp(argv[argc-1],RPC_MENU_DIR "RISCOS600.ROM") &&
         strcmp(argv[argc-1],RPC_MENU_DIR "RISCOS700.ROM") &&
         strcmp(argv[argc-1],RPC_MENU_DIR "RISCOS256.ROM")))) return 1;
    // A caller can start with stdin closed. Keep control, lock and log
    // descriptors outside 0..2 when detaching from the terminal.
    for (int i=0; i<3; ++i)
        if (fcntl(i,F_GETFD) < 0 && open("/dev/null",O_RDWR) != i) return 1;
    if (mkfifo(RPC_MENU_CTL,0600) && errno != EEXIST) { perror("Menu FIFO"); return 1; }
    struct stat st;
    int ctl = open(RPC_MENU_CTL,(stop ? O_WRONLY : O_RDWR)|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if (stop && ctl < 0 && errno == ENXIO) { puts("Kein aktiver Menue-Start."); return 0; }
    if (ctl < 0 || fstat(ctl,&st) || !S_ISFIFO(st.st_mode) || st.st_uid != geteuid() ||
        st.st_nlink != 1 || (st.st_mode & 0077)) {
        puts("Menue-FIFO ungueltig.");
        return 1;
    }
    if (stop) {
        signal(SIGPIPE,SIG_IGN);
        if (write(ctl,"Q",1) != 1) return 1;
        struct pollfd done = {ctl,0,0};
        if (poll(&done,1,8000) > 0 && (done.revents & POLLERR)) {
            puts("RiscPC beendet.");
            return 0;
        }
        puts("Beenden laeuft. Bitte warten.");
        return 1;
    }
    if (flock(ctl,LOCK_EX|LOCK_NB)) { puts("RiscPC ist schon aktiv."); return 1; }
    int lock = open("/tmp/icebird-live.lock", O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (lock < 0 || flock(lock,LOCK_EX|LOCK_NB)) {
        puts("HPS schon aktiv. Erst stoppen.");
        return 1;
    }
    if (rpc_session82) {
        // Foreground, strictly attach-only. There is deliberately no command
        // FIFO, RBF lookup, delayed start or retry on this path.
        if (!hdmi_core()) return 1;
        signal(SIGCHLD,SIG_DFL);
        int fd=rpc_open_log(RPC_MENU_DIR "Icebird/Menu.log",0);
        if (fd<0) return 1;
        return rpc_osd_loop(ctl,lock,fd);
    }
    // Keep the last desktop log until a valid new start request arrives.
    int logfd = osd ? rpc_open_log(RPC_MENU_DIR "OSD.log",0) : rpc_menu_log(bench);
    if (logfd < 0) { puts("Log nicht schreibbar."); return 1; }
    signal(SIGCHLD,SIG_DFL);
    if (bench) {
        char *fast[] = {"riscpc","--benchmark",NULL};
        char *burst[] = {"riscpc","--burst","--benchmark",NULL};
        puts("Benchmark 1/2: Standard");
        fflush(stdout);
        if (rpc_menu_child(ctl,&logfd,fast,1)) return 1;
        puts("Benchmark 2/2: Burst");
        fflush(stdout);
        return rpc_menu_child(ctl,&logfd,burst,1);
    }
    const char *rbf=rpc_test_core81() ? RPC_MENU_TEST81 :
                    rpc_test_core80() ? RPC_MENU_TEST80 :
                    rpc_test_core79() ? RPC_MENU_TEST79 :
                    rpc_test_core78() ? RPC_MENU_TEST78 :
                    rpc_test_core77() ? RPC_MENU_TEST77 :
                    rpc_test_core76() ? RPC_MENU_TEST76 :
                    rpc_test_core75() ? RPC_MENU_TEST75 :
                    rpc_test_core74() ? RPC_MENU_TEST74 :
                    rpc_test_core73() ? RPC_MENU_TEST73 : RPC_MENU_RBF;
    if (access(rbf,R_OK)) { puts("RiscPC.rbf fehlt."); return 1; }

    puts(manual ? "Jetzt RiscPC manuell laden." : "Lade RiscPC ...");
    fflush(NULL);
    pid_t session = fork();
    if (session < 0) { perror("fork"); return 1; }
    if (session) return 0;
    // Main can use either a popen pipe or an agetty framebuffer terminal.
    // Detach before asking it to reload the FPGA and restart itself.
    if (setsid() < 0) _exit(1);
    signal(SIGHUP,SIG_IGN);
    int nullfd = open("/dev/null",O_RDWR);
    if (nullfd < 0) _exit(1);
    for (int i=0; i<3; i++) if (dup2(nullfd,i) < 0) _exit(1);
    close(nullfd);
    struct pollfd control = {ctl,POLLIN,0};
    if (!manual && !hdmi_core()) {
        signal(SIGPIPE,SIG_IGN);
        if (rpc_menu_load()) dprintf(logfd,"Load RiscPC manually within 120s.\n");
        signal(SIGPIPE,SIG_DFL);
    }
    for (unsigned i=0; i<1200; i++) {
        if (poll(&control,1,100) != 0) { dprintf(logfd,"Launch cancelled.\n"); _exit(0); }
        if (hdmi_core()) {
            if (osd) _exit(rpc_osd_loop(ctl,lock,logfd));
            close(lock); // hdmi_open takes the normal hardware lock
            argv[1] = burst_cpu ? "--burst" : argv[0];
            int rc = rpc_menu_child(ctl,&logfd,burst_cpu ? argv : argv+1,0);
            if (logfd >= 0) {
                dprintf(logfd,"HPS exit=%d\n",rc);
                rpc_menu_snapshot(logfd,argc==7 ? argv[5] : NULL);
            }
            _exit(rc);
        }
    }
    dprintf(logfd,"Timeout waiting for /tmp/CORENAME RiscPC.\n");
    _exit(1);
}
