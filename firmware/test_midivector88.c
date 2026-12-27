// SPDX-License-Identifier: GPL-2.0-only
// Exercise the real Icebird SWI gates without a synth or guest ROM.
#define main firmware_main
#include "icebird.c"
#undef main
#include <sys/socket.h>

#define REQUIRE88(x) do { if (!(x)) fatal("MIDI88 integration line %d: %s\n", __LINE__, #x); } while (0)

static void trial88(unsigned mode, unsigned path, int reader)
{
    static const char message[] = "cc 2 7 110\n";
    enum { rounds = 11, loops = 200, messages = 2 * loops };
    char response[messages * (sizeof message - 1) + 1];
    unsigned used = 0;
    rpc_batch.reference = path == 0;
    rpc_batch.no_native = path == 1;
    arm_reset(CPUModel_SA110);
    updatemode(mode);
    arm.reg[15] = 0x408 | (mode & 16 ? 0 : (0x0c000000 | mode));
    arm.reg[16] = 0xc0 | mode;
    arm.reg[0] = 0x006e07b2;
    arm.reg[1] = 0;
    arm.reg[3] = arm.reg[4] = arm.reg[6] = 0;
    arm.reg[7] = 0x7fffffffu;
    arm.reg[8] = arm.reg[9] = 0;
    arm.reg[13] = 0x0210ab00;
    arm.reg[14] = 0x01ff1000;
    arm.spsr[SUPERVISOR] = 0x55aa55aa;
    swi_entries = 32;
    swi_pending = watch_first_swi = rpc_batch.trace = 0;
    midi_g = (rpc_midi_guest88){.enabled = 1};
    unsigned accelerated = rpc_batch.accelerated;
    unsigned translated = rpc_batch.translated;
    unsigned calls = rpc_batch.direct_calls;
    for (unsigned j = 0; j < rounds; ++j) {
        REQUIRE88(arm_exec() == 200 && !arm.event);
        for (;;) {
            ssize_t n = recv(reader, response + used, sizeof response - used, MSG_DONTWAIT);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            REQUIRE88(n > 0);
            used += (unsigned)n;
            REQUIRE88(used < sizeof response);
        }
    }
    REQUIRE88(PC == 0x400 && arm.mode == mode && cpsr == (mode & 16 ? 16 : 15));
    REQUIRE88((arm.reg[cpsr] & 0xf0000000) == 0x80000000);
    REQUIRE88(arm.reg[0] == 0x006e07b2 && !arm.reg[1]);
    REQUIRE88(arm.reg[3] == loops && arm.reg[4] == loops && arm.reg[6] == loops);
    REQUIRE88(arm.reg[8] == loops && arm.reg[9] == loops);
    REQUIRE88(arm.reg[13] == 0x0210ab00 && arm.reg[14] == 0x01ff1000);
    REQUIRE88(arm.spsr[SUPERVISOR] == 0x55aa55aa);
    REQUIRE88(swi_entries == 32 && !swi_pending);
    REQUIRE88(midi_g.calls == messages && midi_g.sent == messages);
    REQUIRE88(!midi_g.dropped && !midi_g.ignored && !midi_g.notes);
    REQUIRE88(used == sizeof response - 1);
    for (unsigned i = 0; i < used; i += sizeof message - 1)
        REQUIRE88(!memcmp(response + i, message, sizeof message - 1));
    accelerated = rpc_batch.accelerated - accelerated;
    translated = rpc_batch.translated - translated;
    calls = rpc_batch.direct_calls - calls;
    if (path == 1) REQUIRE88(accelerated && !translated);
#if defined(RPC_REQUIRE_NATIVE) && defined(RPC_V83) && !defined(RPC_NO_VECTOR83)
    if (path == 2) REQUIRE88(translated && calls);
#endif
    printf("MIDI88 mode=%u path=%u sent=%u accelerated=%u native=%u direct=%u\n",
           mode, path, midi_g.sent, accelerated, translated, calls);
}

int main(void)
{
    int pair[2];
    REQUIRE88(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    midi_fd88 = pair[0];
    image = calloc(1, ROM_WINDOW);
    main_ram = calloc(1, 128 * MIB);
    REQUIRE88(image && main_ram);
    memset(slow, 0xff, sizeof slow);
    arm_init();
    prog32 = debugger_hook_active = 1;
    rpc_input_reset();
    rpc_realtime = rpc_pcm_live = 1;
    // Both ADDS produce NV, with carry clear. Only the CC and AL SWIs
    // execute. Both must clear V while preserving N, C and caller banks.
    // An 11-word loop rotates through every 200-instruction slice boundary.
    const uint32_t program[] = {
        0xe2866001, 0xe2975001, 0x3f0604ca, 0x72833001,
        0x42844001, 0x2f0604ca, 0xe2975001, 0xef0404ca,
        0x72888001, 0x42899001, 0xeafffff4
    };
    memcpy(image + 256, program, sizeof program);
    image[2] = 0xe1b0f00e; // MOVS pc,lr if the bridge is disabled.
    rpc_rom_base = image;
    rpc_rom_bytes = ROM_WINDOW;
    const unsigned modes[] = {0, 3, 16, 19};
    for (unsigned m = 0; m < 4; ++m)
        for (unsigned path = 0; path < 3; ++path)
            trial88(modes[m], path, pair[1]);
    midi_g.enabled = 0;
    unsigned old = swi_entries;
    REQUIRE88(arm_exec() == 200 && swi_entries > old && midi_g.calls == 400);
    close(pair[0]);
    close(pair[1]);
    midi_fd88 = -1;
    free(image);
    free(main_ram);
    puts("PASS: MIDI88 4800 messages, predicates, USR/SVC 26/32, live socket, disabled guest vector");
    return 0;
}
