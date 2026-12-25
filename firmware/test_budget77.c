// SPDX-License-Identifier: GPL-2.0-only
// Exhaust the charged budget and tag/backing decisions, including
// reserved counts and every nonzero high-byte/low-byte combination.
#include <stdio.h>
#include <stdint.h>
static inline unsigned path(unsigned s,unsigned n,unsigned p,unsigned b) {
    unsigned result,tmp;
    asm volatile("rsb %0,%2,%3,lsl #24\n"
                 "rsbs %0,%0,%2,lsl #24\n"
                 "teqhs %4,%6\n"
                 "bne 4f\n"
                 "cmp %5,%6\n"
                 "beq 1f\n"
                 "b 5f\n"
                 "4: bhs 5f\n"
                 "b 2f\n"
                 "5:\n"
                 "mov %1,#2\n"
                 "b 3f\n"
                 "1: mov %1,#0\n"
                 "b 3f\n"
                 "2: mov %1,#1\n"
                 "3:"
                 :"=&r"(tmp),"=&r"(result):"r"(s),"r"(n),"r"(p),"r"(b),"r"(0):"cc");
    return result;
}
int main(void) {
    unsigned k=0;
    for(unsigned s=1;s<=65535;s++)
    for(unsigned n=0;n<256;n++)
    for(unsigned p=0;p<2;p++)
    for(unsigned b=0;b<2;b++) {
        unsigned v=path(s,n,p,b),want=(!n||n>(s&255)) ? 1:(p||b)?2:0;
        if(v!=want) { printf("FAIL %u,%u,%u,%u: %u != %u\n",s,n,p,b,v,want); return 1; }
        k++;
    }
    printf("PASS: %u budget/permission combinations\n",k);
}
