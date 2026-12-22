// SPDX-License-Identifier: GPL-2.0-only
// CPU choice is fixed for the lifetime of a guest. Reset IDs and control
// bits follow the pinned RPCEmu cp15.c. The board and clocks stay unchanged.
struct rpc_cpu_profile {
    const char *name, *label;
    CPUModel cpu;
    uint32_t id, control;
};
static const struct rpc_cpu_profile rpc_profiles[] = {
    {"SA110",  "SA-110",                    CPUModel_SA110,  0x4401a102, 0x70},
    {"ARM610", "ARM610 (600, experimental)", CPUModel_ARM610, 0x41560610, 0x00},
    {"ARM710", "ARM710 (700, experimental)", CPUModel_ARM710, 0x41007100, 0x40},
};
static const struct rpc_cpu_profile *rpc_profile = &rpc_profiles[0];

static int rpc_select_cpu(const char *name)
{
    if (!name) name = "SA110";
    for (unsigned i=0; i<sizeof rpc_profiles/sizeof rpc_profiles[0]; i++) {
        if (strcmp(name,rpc_profiles[i].name)) continue;
        if (rpc_profiles[i].cpu != CPUModel_SA110) {
            // The A32 translator, both burst decoders, register bank and
            // multiple-transfer fast paths are specialised for SA-110.
            if (rpc_batch.old_burst || rpc_batch.no_native) {
                fputs("ARM610 and ARM710 require the reference decoder\n", stderr);
                return 1;
            }
            rpc_batch.reference = 1;
        }
        rpc_profile = &rpc_profiles[i];
        return 0;
    }
    fputs("RISCPC_CPU must be SA110, ARM610 or ARM710\n", stderr);
    return 1;
}

static void rpc_reset_cpu(void)
{
    sysreg[0] = rpc_profile->id;
    sysreg[1] = rpc_profile->control;
    prog32 = !!(sysreg[1] & 0x10);
    arm_reset(rpc_profile->cpu);
}
