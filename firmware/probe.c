#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/utsname.h>
#include <time.h>

int main(void) {
    struct utsname u;
    if (uname(&u) == 0) printf("Icebird HPS probe: %s %s\n", u.machine, u.release);
    FILE *f = fopen("/proc/meminfo", "r");
    if (f) { char line[256]; for (int i=0;i<3 && fgets(line,sizeof line,f);i++) fputs(line,stdout); fclose(f); }
    const size_t n = 130u * 1024u * 1024u;
    volatile uint32_t *p = malloc(n);
    if (!p) { perror("malloc"); return 1; }
    struct timespec a,b;
    if (clock_gettime(CLOCK_MONOTONIC,&a)) { free((void*)p); return 1; }
    for (size_t i=0;i<n/4;i++) p[i]=(uint32_t)i ^ 0x1ceb1dU;
    for (size_t i=0;i<n/4;i++) if (p[i]!=((uint32_t)i ^ 0x1ceb1dU)) { fprintf(stderr,"Mismatch at %zu\n",i); free((void*)p); return 2; }
    if (clock_gettime(CLOCK_MONOTONIC,&b)) { free((void*)p); return 1; }
    printf("130 MiB write/read verified in %.3f s\n", (b.tv_sec-a.tv_sec)+(b.tv_nsec-a.tv_nsec)/1e9);
    free((void*)p); return 0;
}
