#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static double now(void) { struct timespec t; if(clock_gettime(CLOCK_MONOTONIC,&t)) exit(2); return t.tv_sec+t.tv_nsec*1e-9; }
static volatile uint32_t sink;
int main(void) {
 printf("Icebird HPS benchmark v0.0.2\nOnline CPUs: %ld\n",sysconf(_SC_NPROCESSORS_ONLN));
 struct timespec res; if(!clock_getres(CLOCK_MONOTONIC,&res)) printf("Timer resolution: %ld ns\n",res.tv_nsec);
 uint32_t x=1; double t=now();
 for(uint32_t i=0;i<20000000u;i++) x=x*1664525u+1013904223u;
 sink=x; printf("Dependent multiply/add: %.2f M iterations/s (checksum %08x)\n",20/(now()-t),x);
 const size_t n=128u*1024u*1024u/4;
 volatile uint32_t *p=malloc(n*4); if(!p) return 1;
 for(size_t i=0;i<n;i++) p[i]=(uint32_t)i;
 t=now(); for(size_t i=0;i<n;i++) p[i]=(uint32_t)i^0x1ceb1du;
 printf("Sequential write: %.2f MiB/s\n",128/(now()-t));
 uint32_t sum=0; t=now(); for(size_t i=0;i<n;i++) sum+=p[i];
 sink=sum; printf("Sequential read: %.2f MiB/s (checksum %08x)\n",128/(now()-t),sum);
 for(size_t k=4096;k<=n;k*=8) {
   for(size_t i=0;i<k;i++) p[i]=(uint32_t)((i+1)&(k-1));
   x=0; t=now(); for(unsigned i=0;i<4000000u;i++) x=p[x];
   sink=x; printf("Dependent stride-1 load %zu KiB: %.2f ns/load\n",k*4/1024,(now()-t)*1e9/4000000);
 }
 x=1; sum=0; t=now(); for(unsigned i=0;i<4000000u;i++){x=x*1664525u+1013904223u;sum+=p[x&(n-1)];}
 sink=sum; printf("Random indexed read: %.2f M accesses/s\n",4/(now()-t));
 free((void*)p);
 const size_t frame=2u*1024u*1024u; unsigned char *a=malloc(frame),*b=malloc(frame);
 if(!a||!b){free(a);free(b);return 1;} memset(a,0x5a,frame);
 t=now(); for(unsigned i=0;i<120;i++){a[i]=(unsigned char)i;memcpy(b,a,frame);sink=b[i]; __asm__ volatile("" : : "r"(b) : "memory");}
 double elapsed=now()-t; printf("2 MiB framebuffer copy: %.2f MiB/s, %.2f ms/frame\n",240/elapsed,elapsed*1000/120);
 if(memcmp(a,b,frame)){free(a);free(b);return 3;} free(a);free(b);
 puts("PASS"); return 0;
}
