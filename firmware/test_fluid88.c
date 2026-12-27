// SPDX-License-Identifier: GPL-2.0-only
// Transport test without a synth, ROM, audio device, or sound bank.
// Re-exec as an isolated stdin reader with the real FluidSynth arguments.
#include "rpc_fluid88.h"
#include <assert.h>

static void send88(uint32_t command)
{
    uint32_t r[17]={command,0};
    r[16]=0xf0000010;
    assert(rpc_midi_swi88(&midi_g,0xef0604ca,r,16,rpc_midi_send88,NULL));
    assert(r[0]==command && !r[1] && r[16]==0xe0000010);
}

int main(int argc,char **argv)
{
    if (argc>1) {
        char line[64];
        const char *commands[]={"reset\n","prog 0 42\n","cc 2 7 110\n",
                                "pitch_bend 3 8192\n","noteon 4 60 80\n",
                                "noteoff 4 60\n","reset\n","quit\n",NULL};
        assert(!strcmp(argv[1],"-n") && !strcmp(argv[2],"-a") && !strcmp(argv[3],"alsa"));
        for (int i=0;commands[i];i++)
            assert(fgets(line,sizeof line,stdin) && !strcmp(line,commands[i]));
        // Acknowledge only after the complete shutdown sequence.
        return 0;
    }
    unsetenv("RISCPC_MIDI88");
    rpc_fluid_start88();
    assert(!midi_g.enabled);
    char file[]="test-fluid88-XXXXXX";
    int fd=mkstemp(file);
    assert(fd>=0 && write(fd,"RIFF1234sfbkX",13)==13);
    close(fd);
    assert(!rpc_fluid_launch88("/proc/self/exe","/dev/null"));
    assert(rpc_fluid_launch88("/proc/self/exe",file));
    assert(!rpc_fluid_launch88("/proc/self/exe",file));
    send88(0xff); send88(0x2ac0); send88(0x6e07b2); send88(0x4000e3);
    send88(0x503c94); send88(0x003c94);
    rpc_fluid_report88();
    assert(midi_g.calls==6 && midi_g.sent==6 && !midi_g.dropped && midi_g.notes==1);
    assert(rpc_midi_line88("reset\nquit\n",11));
    close(midi_fd88);
    midi_fd88=-1;
    int status;
    assert(waitpid(midi_pid88,&status,0)==midi_pid88 && WIFEXITED(status) && !WEXITSTATUS(status));
    rpc_fluid_poll88();
    assert(!midi_g.enabled && midi_pid88==-1);
    assert(rpc_fluid_launch88("/bin/false",file));
    for (int i=0;i<100 && midi_pid88>0;i++) { usleep(10000); rpc_fluid_poll88(); }
    assert(!midi_g.enabled && midi_pid88==-1);
    unlink(file);
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    midi_g.enabled=1;
    midi_fd88=pair[0];
    for (unsigned i=0;i<80000 && !midi_panic88;++i) send88(0x6007b0);
    assert(midi_panic88 && midi_overrun88 && midi_g.dropped);
    close(pair[1]);
    rpc_fluid_end88();
    assert(midi_fd88<0 && !midi_g.enabled);
    puts("PASS: Fluid88 command transport, invalid bank, failure, backpressure and closed socket");
    return 0;
}
