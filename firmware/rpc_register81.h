// SPDX-License-Identifier: GPL-2.0-only
// On a straight run of data processing ops, the otherwise scratch r12
// can hold a fifth guest operand. No extra frame, load or save on entry.
// Return it to the ordinary emitter before *any* possible exit, PC read,
// memory access or PSR merge. Do not apply to the fused stereo-store
// path, whose pointer is live in r12, or across branch destinations.
struct j_slots81 {
    unsigned owner[5], dirty, cost;
};
static inline unsigned j_host81(unsigned i) { return i==4 ? 12 : 6+i; }

// Mirror j_reg's clean-victim preference. Simulate both widths before
// committing any code. In particular, a new slot can change which dirty
// register gets evicted later. Count the final dirty stores as well.
static inline __attribute__((section("rpc_build"))) unsigned j_slot81(
        struct j_slots81 *s,unsigned width,unsigned reg,
        unsigned read,unsigned *busy,struct j_emit *e)
{
    unsigned slot=width;
    for (unsigned i=0;i<width;++i) {
        if (s->owner[i]==reg+1) {
            *busy|=1u<<i;
            return i;
        }
        if (!(*busy&(1u<<i)) && (slot==width || !s->owner[i] ||
            (s->owner[slot] && (s->dirty&(1u<<slot)) && !(s->dirty&(1u<<i))))) slot=i;
    }
    // Only Rn and Rm can be pinned before Rd is allocated.
    if (s->dirty&(1u<<slot)) {
        if (e) j_store(e,s->owner[slot]-1,j_host81(slot));
        ++s->cost;
        s->dirty &= ~(1u<<slot);
    }
    if (read) {
        if (e) j_load(e,j_host81(slot),reg);
        ++s->cost;
    }
    s->owner[slot]=reg+1;
    *busy|=1u<<slot;
    return slot;
}

static inline __attribute__((section("rpc_build"))) void j_step81(
        struct j_slots81 *s,unsigned width,uint32_t op,struct j_emit *e)
{
    unsigned fn=(op>>21)&15, imm=(op>>25)&1, flags=(op>>20)&1;
    unsigned cc=op>>28, test=fn>=8 && fn<=11, unary=fn==13 || fn==15;
    unsigned pinned=0,rn=0,rd=0,arg=op&4095;
    if (!unary) rn=j_host81(j_slot81(s,width,(op>>16)&15,1,&pinned,e));
    if (!imm) arg=(op&0xff0)|j_host81(j_slot81(s,width,op&15,1,&pinned,e));
    if (!test) {
        unsigned dest=j_slot81(s,width,(op>>12)&15,cc!=14,&pinned,e);
        rd=j_host81(dest);
        s->dirty|=1u<<dest;
    }
    if (!e) return;
    // The transfers above leave NZCV alone. A false predicate retains
    // both the previous destination and, for an S op, the old flags.
    unsigned logical=fn<2 || fn==8 || fn==9 || fn>=12;
    if (cc!=14 || (!imm && (op&0xff0)==0x60) ||
        (flags && logical) || (fn>=5 && fn<=7)) j_restore(e);
    je(e,(op&0xfff00000u)|(rn<<16)|(rd<<12)|arg);
    if (flags) e->apsr=e->flags=1;
    e->pending+=4;
}

static inline __attribute__((section("rpc_build"))) void j_handoff81(
        struct j_emit *e,const struct j_slots81 *s)
{
    for (unsigned i=0;i<4;i++) e->owner[i+6]=s->owner[i];
    e->dirty=(s->dirty&15)<<6;
    if (s->dirty&16) j_store(e,s->owner[4]-1,12);
}

static __attribute__((noinline,cold,section("rpc_build"))) unsigned j_register81(
        struct j_emit *e,struct j_emit part[2],unsigned cut[2],
        const uint32_t *src,unsigned n,unsigned offset,unsigned cursor)
{
    if (e->dirty || e->flags || n+5>J_MAX || offset+5>254) return 0;
    unsigned used=0,count=0;
    for (;n+count<J_MAX && offset+count<254;++count) {
        uint32_t op=src[count];
        unsigned rn=(op>>16)&15,rd=(op>>12)&15,rm=op&15,fn=(op>>21)&15;
        unsigned imm=(op>>25)&1, unary=fn==13 || fn==15;
        // Only canonical ALU encodings. Exclude all special forms, PC,
        // register shifts, branches (even predicted ones) and PSR ops.
        if (op>>28==15 || (op&0x0c000000) || rn==15 || rd==15 ||
            (unary && rn) || (fn>=8 && fn<=11 && (!(op&(1u<<20)) || rd)) ||
            (!imm && ((op&16) || rm==15))) break;
        if (!unary) used|=1u<<rn;
        if (!imm) used|=1u<<rm;
        if (fn<8 || fn>11) used|=1u<<rd;
    }
    if (count<5 || __builtin_popcount(used)<5) return 0;
    struct j_slots81 regular={0}, wide={0};
    regular.owner[2]=wide.owner[2]=e->forwarded;
    for (unsigned i=0;i<count;i++) {
        j_step81(&regular,4,src[i],NULL);
        j_step81(&wide,5,src[i],NULL);
    }
    regular.cost+=__builtin_popcount(regular.dirty);
    wide.cost+=__builtin_popcount(wide.dirty);
    // Allow one APSR restore. Nothing in this run can invalidate it.
    if (wide.cost>=regular.cost || e->at+count+regular.cost+1>J_BODY-80) return 0;
    wide=(struct j_slots81){0};
    wide.owner[2]=e->forwarded;
    for (unsigned i=0;i<count;++i) {
        unsigned k=n+i;
        // Materialise the fifth operand only in the short copy. j_prefix
        // ends that copy with j_commit, which may then reuse r12 safely.
        if (i && k>=4 && k<=11 && e->at<=64) {
            unsigned index=k>=8;
            if (!cut[index] && (!index || k>=cut[0]+3)) {
                unsigned saved=e->at;
                j_handoff81(e,&wide);
                j_prefix(&part[index],e,k);
                cut[index]=k;
                e->at=saved;
            }
        }
        e->path[k]=cursor+4*i;
        e->starts[k]=e->at;
        j_step81(&wide,5,src[i],e);
    }
    j_handoff81(e,&wide);
    ++rpc_wide81;
    return count;
}
