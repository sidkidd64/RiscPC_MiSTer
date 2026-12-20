// SPDX-License-Identifier: GPL-3.0-or-later
// Icebird v0.0.42. For the standard MiSTer DE10-Nano memory layout only.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "live_scene.h"

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Icebird requires little-endian RGB565
#endif
enum {
    BASE = 0x34000000, SLOT0 = 0x34040000, SLOT1 = 0x34080000,
    MAGIC = 0x49423432, PUBLISH = 0x41000000, MASK = 0xffffff,
    HEADER = 0x40 / 4, PIXELS = 320*240
};
static uint16_t image[PIXELS];
static volatile sig_atomic_t stopping;
static void stop(int sig) { (void)sig; stopping = 1; }

static void sync_ddr(void)
{
#ifdef __arm__
    __asm__ volatile ("dsb sy" ::: "memory");
#else
    __sync_synchronize();
#endif
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) { perror("clock_gettime"); exit(1); }
    return (uint64_t)ts.tv_sec*1000 + ts.tv_nsec/1000000;
}

static bool icebird_loaded(void)
{
    char name[64] = {0};
    FILE *f = fopen("/tmp/CORENAME","r");
    if (!f) return false;
    bool ok = fgets(name,sizeof name,f) != NULL;
    fclose(f);
    name[strcspn(name,"\r\n")] = 0;
    return ok && !strcasecmp(name,"Icebird");
}

static bool reserved_window(FILE *map)
{
    char line[256];
    bool visible = false;
    while (fgets(line,sizeof line,map)) {
        unsigned long long first,last;
        if (!strstr(line,"System RAM")) continue;
        if (sscanf(line," %llx-%llx",&first,&last) != 2 || last <= first)
            return false;
        if (first < SLOT1 + sizeof image && last >= BASE) return false;
        if (last < BASE) visible = true;
    }
    return visible && !ferror(map);
}

// Use aligned 32-bit device accesses only. No libc/vector writes to /dev/mem.
static void publish(volatile uint32_t *ctrl, volatile uint32_t *slot, uint32_t seq)
{
    for (unsigned i=0; i<PIXELS; i+=2)
        slot[i/2] = image[i] | ((uint32_t)image[i+1] << 16);
    sync_ddr();
    ctrl[HEADER] = PUBLISH | seq;
    sync_ddr();
}

static uint32_t next_seq(uint32_t n) { return n == MASK ? 1 : n+1; }

static int selftest(void)
{
    static uint32_t ctrl[HEADER+1], slot[PIXELS/2], first[PIXELS/2];
    char good[] = "00000000-1fefffff : System RAM\n";
    char bad[]  = "00000000-1fefffff : System RAM\n34000000-37ffffff : System RAM\n";
    char hidden[] = "00000000-00000000 : System RAM\n";
    char *samples[] = { good, bad, hidden };
    for (unsigned i=0; i<3; ++i) {
        FILE *map = fmemopen(samples[i], strlen(samples[i]), "r");
        if (!map || reserved_window(map) != (i == 0)) return 1;
        fclose(map);
    }
    if (next_seq(MASK) != 1) return 1;
    for (uint32_t seq=1; seq<=2; ++seq) {
        render_frame(image,seq*67);
        publish(ctrl,slot,seq);
        if (ctrl[HEADER] != (PUBLISH|seq) || memcmp(image,slot,sizeof image)) return 1;
        if (seq == 1) memcpy(first,slot,sizeof slot);
    }
    if (!memcmp(first,slot,sizeof slot)) return 1;
    puts("PASS: HPS RGB565 animation, packing, ticket and memory map guards");
    return 0;
}

static volatile uint32_t *map_region(int fd, off_t address, size_t bytes)
{
    void *p = mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,address);
    if (p == MAP_FAILED) { perror("mmap"); exit(1); }
    return p;
}

static int stream(volatile uint32_t *ctrl, volatile uint32_t *slots[2])
{
    // Require two fresh vertical ticks as well as a matching signature.
    // Wait with no writes, even if stale status was left by an earlier core.
    uint64_t deadline = now_ms()+2000;
    unsigned changes = 0, tick = ctrl[0] >> 24;
    while (!stopping && changes < 2) {
        usleep(1000);
        unsigned current = ctrl[0] >> 24;
        if (ctrl[1] == MAGIC && current != tick) ++changes;
        tick = current;
        if (now_ms() >= deadline) {
            fprintf(stderr,"No IB42 heartbeat. Load Icebird.rbf v0.0.42 first.\n");
            return 1;
        }
    }
    if (stopping) return 0;
    uint32_t seq = next_seq(ctrl[HEADER] & MASK);
    if (seq == (ctrl[0]&MASK)) seq = next_seq(seq);
    printf("IB42 heartbeat OK. Select Source -> Auto in the OSD. Ctrl+C stops.\n");
    uint64_t start = now_ms();
    for (uint32_t frame=1; !stopping; ++frame) {
        render_frame(image,frame);
        if (stopping) break;
        if (!icebird_loaded() || ctrl[1] != MAGIC) {
            fprintf(stderr,"Icebird core changed. Stopping.\n");
            return 1;
        }
        publish(ctrl,slots[seq&1],seq);
        deadline = now_ms()+1000;
        while (!stopping && (ctrl[0]&MASK) != seq) {
            if (now_ms() >= deadline) {
                fprintf(stderr,"Frame %u timeout, expected %06x got %08x\n",frame,seq,ctrl[0]);
                return 1;
            }
            usleep(500);
        }
        if (stopping) break;
        if (frame == 1 || frame%120 == 0) {
            uint64_t elapsed = now_ms()-start;
            printf("FPGA ACK=%06x frames=%u",seq,frame);
            if (frame > 1 && elapsed) printf(" average=%.2f fps",frame*1000.0/elapsed);
            putchar('\n');
        }
        seq = next_seq(seq);
    }
    puts("Sender stopped. Test pattern resumes automatically.");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1],"--selftest")) return selftest();
    if (argc == 2 && !strcmp(argv[1],"--preview") && !isatty(STDOUT_FILENO)) {
        render_frame(image,134);
        return fwrite(image,sizeof image,1,stdout) != 1;
    }
    if (argc != 1) {
        fprintf(stderr,"Usage: icebird-live [--selftest | --preview > frame.rgb565]\n");
        return 2;
    }
    setvbuf(stdout,NULL,_IOLBF,0);
    puts("Icebird HPS live v0.0.42 / 320x240 RGB565 / DE10-Nano");
    if (!icebird_loaded()) {
        fprintf(stderr,"Load Icebird first. Expected Icebird in /tmp/CORENAME.\n");
        return 1;
    }
    FILE *map = fopen("/proc/iomem","r");
    if (!map || !reserved_window(map)) {
        fprintf(stderr,"Cannot confirm core DDR window outside System RAM. No writes.\n");
        return 1;
    }
    fclose(map);
    int lock = open("/tmp/icebird-live.lock",O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (lock < 0 || flock(lock,LOCK_EX|LOCK_NB)) { perror("icebird-live lock"); return 1; }
    int fd = open("/dev/mem",O_RDWR|O_SYNC|O_CLOEXEC);
    if (fd < 0) { perror("/dev/mem"); return 1; }
    volatile uint32_t *ctrl = map_region(fd,BASE,4096);
    volatile uint32_t *slots[] = { map_region(fd,SLOT0,sizeof image),
                                   map_region(fd,SLOT1,sizeof image) };
    close(fd);
    signal(SIGINT,stop);
    signal(SIGTERM,stop);
    int rc = stream(ctrl,slots);
    munmap((void *)ctrl,4096);
    for (int i=0;i<2;++i) munmap((void *)slots[i],sizeof image);
    close(lock);
    return rc;
}
