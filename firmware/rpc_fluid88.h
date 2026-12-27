// SPDX-License-Identifier: GPL-2.0-only
// One private FluidSynth instance for the lifetime of a live desktop.
// Only decimal MIDI fields enter its local command stream. No shell, server,
// device selection supplied by the guest, or MIDI file playback.
#ifndef RPC_FLUID88_H
#define RPC_FLUID88_H
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include "rpc_midiguest88.h"
static rpc_midi_guest88 midi_g;
static int midi_fd88=-1;
static pid_t midi_pid88=-1;
static unsigned midi_panic88,midi_overrun88;

static int rpc_midi_line88(const char *line,size_t n)
{
    if (midi_fd88<0) return 0;
    ssize_t r=send(midi_fd88,line,n,MSG_NOSIGNAL|MSG_DONTWAIT);
    if (r==(ssize_t)n) return 1;
    // Do not block the IOMD thread on the synth. A short write could leave
    // an incomplete command, so retire the connection instead of appending.
    if (r<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) {
        if (!midi_panic88) ++midi_overrun88;
        midi_panic88=1;
    } else {
        close(midi_fd88);
        midi_fd88=-1;
        midi_panic88=0;
    }
    return 0;
}

static int rpc_midi_send88(void *opaque,const uint8_t *b,unsigned n)
{
    (void)opaque;
    if (!n || midi_panic88 || midi_fd88<0) return 0;
    unsigned ch=b[0]&15, key=n>1 ? b[1] : 0, val=n>2 ? b[2] : 0;
    char s[48];
    int len;
    switch (b[0]>>4) {
    case 9:
        if (val) { len=snprintf(s,sizeof s,"noteon %u %u %u\n",ch,key,val); break; }
        /* fall through */
    case 8: len=snprintf(s,sizeof s,"noteoff %u %u\n",ch,key); break;
    case 11: len=snprintf(s,sizeof s,"cc %u %u %u\n",ch,key,val); break;
    case 12: len=snprintf(s,sizeof s,"prog %u %u\n",ch,key); break;
    case 14: len=snprintf(s,sizeof s,"pitch_bend %u %u\n",ch,key|(val<<7)); break;
    case 15: return b[0]==255 && rpc_midi_line88("reset\n",6);
    default: return 0;
    }
    return len>0 && len<(int)sizeof s && rpc_midi_line88(s,(size_t)len);
}

static int rpc_fluid_font88(const char *path)
{
    unsigned char hdr[12];
    int fd=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) return 0;
    struct stat st;
    int ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>12 &&
        read(fd,hdr,12)==12 && !memcmp(hdr,"RIFF",4) && !memcmp(hdr+8,"sfbk",4);
    close(fd);
    return ok;
}

static void rpc_fluid_poll88(void)
{
    if (midi_pid88<=0) return;
    if (midi_panic88 && rpc_midi_line88("reset\n",6)) midi_panic88=0;
    int status=0;
    pid_t p=waitpid(midi_pid88,&status,WNOHANG);
    if (p==midi_pid88 || (p<0 && errno==ECHILD)) {
        if (midi_fd88>=0) close(midi_fd88);
        midi_fd88=-1;
        midi_pid88=-1;
        midi_g.enabled=0;
        printf("Fluid88 stopped status=%d. Check ALSA, executable and SF2. PCM unchanged.\n",status);
    }
}

static void rpc_fluid_end88(void)
{
    if (midi_fd88>=0) {
        rpc_midi_line88("reset\nquit\n",11);
        if (midi_fd88>=0) close(midi_fd88);
        midi_fd88=-1;
    }
    midi_g.enabled=0;
    if (midi_pid88<=0) return;
    // Only signal our unreaped child. Never touch another core's synth.
    for (unsigned i=0;i<60;i++) {
        pid_t p=waitpid(midi_pid88,NULL,WNOHANG);
        if (p==midi_pid88 || (p<0 && errno==ECHILD)) break;
        if (i==25) kill(midi_pid88,SIGTERM);
        usleep(10000);
    }
    if (waitpid(midi_pid88,NULL,WNOHANG)==0) {
        kill(midi_pid88,SIGKILL);
        while (waitpid(midi_pid88,NULL,0)<0 && errno==EINTR) {}
    }
    midi_pid88=-1;
}

static int rpc_fluid_launch88(const char *exe,const char *font)
{
    if (midi_pid88>0 || !rpc_fluid_font88(font) || access(exe,X_OK)) return 0;
    int pair[2];
    if (socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)) return 0;
    pid_t parent=getpid(),pid=fork();
    if (!pid) {
        signal(SIGINT,SIG_DFL);
        signal(SIGTERM,SIG_DFL);
        if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=parent) _exit(125);
        int nullfd=open("/dev/null",O_WRONLY);
        if (nullfd<0 || dup2(pair[1],0)<0 || dup2(nullfd,1)<0) _exit(126);
        // No HDF/ROM, supervisor locks or /dev/mem descriptor in FluidSynth.
#ifdef SYS_close_range
        if (syscall(SYS_close_range,3u,~0u,0u)<0)
#endif
        {
            long end=sysconf(_SC_OPEN_MAX);
            if (end<0) _exit(126);
            for (long f=3;f<end;f++) close((int)f);
        }
        // -n disables external MIDI inputs. Keep stdin active for local
        // commands, with a known empty config and no network listener.
        execl(exe,"fluidsynth","-n","-a","alsa","-r","48000","-z","256","-c","4",
              "-o","synth.polyphony=32","-R","0","-C","0","-g","0.25",
              "-f","/dev/null",font,(char *)NULL);
        _exit(127);
    }
    close(pair[1]);
    if (pid<0) { close(pair[0]); return 0; }
    midi_fd88=pair[0];
    midi_pid88=pid;
    midi_panic88=midi_overrun88=0;
    midi_g=(rpc_midi_guest88){.enabled=1};
    printf("Fluid88 launched pid=%ld ALSA 48000 Hz polyphony=32 SF2=%s\n",(long)pid,font);
    return 1;
}

static void rpc_fluid_start88(void)
{
    const char *enabled=getenv("RISCPC_MIDI88");
    if (!enabled || strcmp(enabled,"1")) { puts("Fluid88 OSD off"); return; }
    const char *const paths[]={"/usr/sbin/fluidsynth","/usr/bin/fluidsynth","/bin/fluidsynth",NULL};
    const char *const fonts[]={"/media/fat/games/RiscPC/GeneralMidi.sf2",
                               "/media/fat/linux/soundfonts/SC-55.sf2",
                               "/media/fat/linux/soundfonts/GeneralUser.sf2",NULL};
    unsigned i=0,j=0;
    while (paths[i] && access(paths[i],X_OK)) ++i;
    while (fonts[j] && !rpc_fluid_font88(fonts[j])) ++j;
    if (!paths[i]) puts("Fluid88 no fluidsynth executable on HPS. MIDI inactive.");
    else if (!fonts[j]) puts("Fluid88 missing or invalid games/RiscPC/GeneralMidi.sf2. MIDI inactive.");
    else if (!rpc_fluid_launch88(paths[i],fonts[j])) perror("Fluid88 launch failed");
    else if (atexit(rpc_fluid_end88)) rpc_fluid_end88();
}
static void rpc_fluid_report88(void)
{
    printf("Fluid88 active=%u calls=%u sent=%u notes=%u ignored=%u dropped=%u overruns=%u\n",
           midi_g.enabled,midi_g.calls,midi_g.sent,midi_g.notes,midi_g.ignored,
           midi_g.dropped,midi_overrun88);
}
#endif
