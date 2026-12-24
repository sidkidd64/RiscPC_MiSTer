// SPDX-License-Identifier: GPL-2.0-only
// Check the volatile seed and the PCF8583 bytes seen by a guest.
#define main firmware_main
#include "icebird.c"
#undef main
#define CHECK(v) do { if (!(v)) fatal("Reserve check failed at %d: %s\n",__LINE__,#v); } while (0)

static void reset_bus(void)
{
    memset(&bus,0,sizeof bus);
    bus.ctrl=0x13;
}

static void send_byte(unsigned value)
{
    for (unsigned bit=128;bit;bit>>=1) {
        unsigned b=!!(value&bit);
        write_iocr(b); write_iocr(b|2); write_iocr(b);
    }
    write_iocr(1); write_iocr(3);
    CHECK(!(read_iocr()&1));
    write_iocr(1);
}

static unsigned read_cmos(unsigned logical)
{
    // Two address ranges, logical 0..191 and 192..238.
    unsigned index=logical<192 ? 0x40+logical : 0x10+(logical-192);
    write_iocr(3); write_iocr(2); write_iocr(0);
    send_byte(0xa0); send_byte(index);
    write_iocr(3); write_iocr(2); write_iocr(0);
    send_byte(0xa1);
    unsigned result=0;
    for (unsigned i=0;i<8;i++) {
        write_iocr(3);
        result=(result<<1)|(read_iocr()&1);
        write_iocr(1);
    }
    write_iocr(3); write_iocr(1); // nack
    write_iocr(0); write_iocr(2); write_iocr(3); // stop
    CHECK(bus.phase==IDLE);
    return result;
}

static void boot_pair(void)
{
    image=calloc(1,ROM_WINDOW);
    CHECK(image);
    image[(0x0faf2c+16)/4]=image[(0x10e63c+16)/4]=64;
    memcpy((uint8_t *)image+0x0faf2c+64,"WindowManager",14);
    memcpy((uint8_t *)image+0x10e63c+64,"Desktop",8);
    uint8_t expected[256];
    reset_bus();
    CHECK(!setenv("RISCPC_RESERVE","0",1));
    configure_machine(0,1,0);
    CHECK(!rpc_reserve_seeded && bus.ram[0x3f]==0x85);
    memcpy(expected,bus.ram,sizeof expected);
    CHECK(!unsetenv("RISCPC_RESERVE"));
    reset_bus();
    configure_machine(0,1,0);
    CHECK(rpc_reserve_seeded);
    expected[0xc6]=8; expected[0xd2]=32; expected[0x18]=64;
    expected[0x3f]=0xed;
    CHECK(!memcmp(expected,bus.ram,sizeof expected));
    CHECK(read_cmos(134)==8 && read_cmos(146)==32 && read_cmos(200)==64);
    CHECK(read_cmos(239)==0xed);
    // Simulate an in-session change. Reporting must be read only.
    bus.ram[0x18]=expected[0x18]=16;
    rpc_reserve_report("error");
    CHECK(!memcmp(expected,bus.ram,sizeof expected));
    reset_bus();
    image[(0x10e63c+16)/4]=0;
    configure_machine(0,1,0);
    CHECK(!rpc_reserve_seeded && !rpc_reserve_profile && !bus.ram[0x18] &&
          !bus.ram[0xc6] && !bus.ram[0xd2]);
    free(image); image=NULL;
}

int main(void)
{
    boot_pair();
    const unsigned indices[]={0,0x18,0xc6,0xd2};
    const char *modes[]={"0","1","invalid"};
    unsigned count=0;
    for (unsigned mode=0;mode<3;mode++) {
        CHECK(!setenv("RISCPC_RESERVE",modes[mode],1));
        for (unsigned cpu=0;cpu<3;cpu++)
        for (unsigned direct=0;direct<2;direct++)
        for (unsigned drives=0;drives<3;drives++)
        for (unsigned noboot=0;noboot<2;noboot++)
        for (unsigned ram=0;ram<2;ram++)
        for (unsigned preset=0;preset<4;preset++) {
            rpc_profile=rpc_profiles+cpu;
            rpc_ram_bytes=(128u<<ram)*MIB;
            reset_bus();
            if (preset) bus.ram[indices[preset]]=12;
            uint8_t expected[256];
            memcpy(expected,bus.ram,sizeof expected);
            unsigned active=mode==1 && !cpu && direct && drives &&
                            !noboot && !ram && !preset;
            if (active) {
                expected[0x18]=64; expected[0xc6]=8; expected[0xd2]=32;
            }
            rpc_reserve_setup(direct,drives,noboot);
            CHECK(rpc_reserve_seeded==active && !memcmp(expected,bus.ram,sizeof expected));
            ++count;
        }
    }
    CHECK(count==864);
    puts("PASS: cold CMOS opt-out, font and RMA reserve, checksum, I2C readback and 864 profile combinations");
    return 0;
}
