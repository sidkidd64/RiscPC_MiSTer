// SPDX-License-Identifier: GPL-2.0-only
// Some C runtimes report the failure to the CLI instead of calling
// Wimp_ReportError. Observe selected SWI arguments *before* exception
// entry. These markers are clues, not proof of output or SWI success.
// Acorn PRM volume 1, chapters 5 and 20 (errors and character output).
enum {
    RPC_TEXT_RMA=1, RPC_TEXT_FONT=2, RPC_TEXT_POSTMORTEM=4, RPC_TEXT_MODE=8,
    RPC_GENERATE_RMA=16, RPC_GENERATE_FONT=32, RPC_TEXT_LIMIT=512
};
struct rpc_text_prefix {
    unsigned long long last;
    uint32_t table;
    uint8_t pos[4];
};
// Nested supervisor output can repeat a user's bytes in the middle of
// two split writes. Match them independently. Never store guest strings.
static struct rpc_text_prefix rpc_text_prefixes[2];
static unsigned rpc_text_reported;

// The caller removes the X bit and gates the opt-in diagnostic.
static inline int rpc_errtext_call(unsigned number)
{
    return number<=2 || number==0x2b || number==0x46 || (number>>8)==1;
}

static unsigned rpc_text_byte(struct rpc_text_prefix *p, uint8_t c)
{
    static const char *const phrases[]={
        "reservedforrelocatablemodulesisfull", "reservedforfontsisfull",
        "postmortemrequested", "infunctionset_mode"
    };
    if (c==' ' || c=='\r' || c=='\n' || c=='\t') return 0;
    if (c>='A' && c<='Z') c+='a'-'A';
    unsigned found=0;
    for (unsigned i=0;i<4;i++) {
        const char *s=phrases[i];
        unsigned n=p->pos[i];
        // On a partial mismatch keep any prefix that also ends the
        // matched part. All comparisons are against fixed literals.
        while (n && c!=s[n]) {
            unsigned k=n;
            do --k; while (k && memcmp(s,s+n-k,k));
            n=k;
        }
        if (c==s[n] && !s[++n]) {
            found|=1u<<i;
            n=0;
        }
        p->pos[i]=n;
    }
    return found;
}

static __attribute__((cold,noinline)) unsigned rpc_errtext_swi(unsigned number)
{
    unsigned found=0;
    if (number==0x2b) { // OS_GenerateError, R0 points at the error number
        uint32_t err;
        if (!inspect(arm.reg[0],&err,sizeof err)) return 0;
        if (err==0x101) found=RPC_GENERATE_RMA;
        if (err==0x201) found=RPC_GENERATE_FONT;
    } else {
        struct rpc_text_prefix *p=&rpc_text_prefixes[!!ARM_MODE_PRIV(arm.mode)];
        if (steps-p->last>8000000 || p->table!=sysreg[2])
            memset(p->pos,0,sizeof p->pos);
        p->last=steps;
        p->table=sysreg[2];
        if (!number || (number>>8)==1) { // OS_WriteC, OS_WriteI
            found=rpc_text_byte(p,number ? number : arm.reg[0]);
        } else if (number==1 || number==2 || number==0x46) {
            // OS_WriteS (inline), OS_Write0 and OS_WriteN (counted).
            // A skipped or unsafe span must break a partial match.
            uint32_t ptr=number==1 ? current+4 : arm.reg[0];
            unsigned len=number==0x46 ? arm.reg[1] : RPC_TEXT_LIMIT+1;
            if (number==1 && ptr<current) {
                memset(p->pos,0,sizeof p->pos);
                return 0;
            }
            for (unsigned i=0;i<len;i++) {
                uint8_t c;
                if (i==RPC_TEXT_LIMIT || !inspect(ptr,&c,1)) {
                    memset(p->pos,0,sizeof p->pos);
                    break;
                }
                if (!c && number!=0x46) break;
                found|=rpc_text_byte(p,c);
                ptr++;
            }
        }
    }
    found&=~rpc_text_reported;
    rpc_text_reported|=found;
    static const char *const label[]={
        "rma_text","font_text","postmortem","set_mode","rma_generate","font_generate"
    };
    for (unsigned i=0;i<6;i++) if (found&(1u<<i))
        printf("Guest diagnostic marker=%s pc=%08x steps=%llu\n",label[i],current,steps);
    return found;
}
