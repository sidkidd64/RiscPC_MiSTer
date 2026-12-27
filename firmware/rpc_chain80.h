// SPDX-License-Identifier: GPL-2.0-only
// Intentionally included twice to keep the everyday path probe-free.
static __attribute__((target("arm"),naked,noipa,used,section("rpc_links"))) uint64_t J_FUNCTION80(
    uint32_t *regs, const uint32_t *fetch, struct mapping *rw, unsigned tag,
    struct j_block *first, unsigned entry_budget, const uint32_t *pool,
    uintptr_t snapshot_bias, unsigned keymask, unsigned bias, struct j_block *cache
#ifdef J_RECORD80
    , struct j_edge80 *record
#endif
    )
{
    __asm__ volatile(
        "push {r4-r11,lr}\n"
        "sub sp,sp,#12\n"           // 48-byte frame, AAPCS alignment
        // C already holds the exact validated descriptor and cell. No
        // need to convert the pointer to a slot and back, or to invent
        // a previous block before the first successful link.
        "ldrd r10,r11,[sp,#48]\n"
        "ldr r8,[sp,#56]\n"
#ifdef RPC_BASE78
        "ldr r4,[r0,#60]\n"
        "ldr r5,[r0,#64]\n"
#else
        // R15 and CPSR are adjacent words in arm.reg. A32 LDRD
        // and STRD on ARMv7-A require only word alignment here.
        "ldrd r4,r5,[r0,#60]\n"
#endif
        "mov r12,r11,lsr #16\n"     // C-selected initial cell
        "uxth r11,r11\n"
        "b 1f\n"
        // Compact continuations shared by low-resolution blocks. The
        // saved return into A32 code comes from MOV r8/r9,pc, never a
        // guest value. Preserve LR for the normal chain/slow exit, the
        // pending VA/writeback, and all the chain's live registers.
        "88:\n"
        "push {r0-r3,r9,lr}\n"
        "mov r0,r6\n"               // r1 still names the current fetch page
        "mov r2,r12\n"              // exact guest instruction address
        "mov r3,r8\n"               // packed source register or STM list
        "bl rpc_store_page88\n"
        "cmp r0,#0\n"
        "pop {r0-r3,r9,lr}\n"
        "bx r9\n"
        "89:\n"
        "push {r0-r3,r8,lr}\n"
        "mov r0,r12\n"              // exact read tag, r12 is dead after this
        "bl rpc_read_page88\n"
        "mov r9,r0\n"               // same backing as a normal grant hit
        "cmp r0,#0\n"
        "pop {r0-r3,r8,lr}\n"
        "bx r8\n"
        // A non-link return lands here, bypassing the hot edge.
        "6:\n"
        "cmp r12,#128\n"
        "beq 7f\n"                  // guard before the first instruction
        "and r6,r12,#63\n"          // guard 128+n or known decoder tail 192+n
        "sub r11,r11,r6\n"
        "b 15f\n"
#if !defined(RPC_BASE78) && !defined(RPC_CHAIN76)
        // Unshifted TEQ at 22 preserves C. Only a short budget
        // branches away. A cross-page hit falls through to the grant.
        "19:\n"
        "blo 20f\n"
#endif
        "2:\n"
        // Cross-page edge. The fetch table starts 2048 bytes before
        // the read table. Load tag and base independently, so a valid
        // trusted destination falls straight into the next body. On
        // mismatch exit before using either candidate, even for an
        // alias sharing the same physical backing as the caller.
        "ubfx r9,lr,#8,#8\n"
        "add r7,r2,r9,lsl #3\n"
        "ldr r3,[r7,#-2048]\n"
        "ldr r1,[r7,#-2044]\n"
#if defined(RPC_BASE78) || defined(RPC_CHAIN76)
        "cmp r3,r6\n"
        "bne 8f\n"
        "cmp r8,r1\n"
        "bne 18f\n"
#else
        // Never accept a matching backing if the grant differs.
        // On either mismatch recheck the full tag at 28 before
        // permitting the independent snapshot validation.
        "cmp r3,r6\n"
        "cmpeq r8,r1\n"
        "bne 28f\n"
#endif
        "4:\n"
        "ldr r8,[sp,#56]\n"         // shared pool load after all successful checks
        "mov r12,r12,lsr #16\n"
        "1:\n"
#ifdef RPC_POOL88
        "add r8,r8,r12,lsl #7\n"
#else
        "add r8,r8,r12,lsl #6\n"
#endif
        "blx r8\n"
        ".if (. - 6b) != " J_TEXT(J_SLOW_DELTA) "\n"
        ".error \"j_chain slow return offset changed\"\n"
        ".endif\n"
        ".if (. - 88b) != " J_TEXT(J_STORE_DELTA88) "\n"
        ".error \"j_chain store continuation offset changed\"\n"
        ".endif\n"
        ".if (. - 89b) != " J_TEXT(J_READ_DELTA88) "\n"
        ".error \"j_chain read continuation offset changed\"\n"
        ".endif\n"
#ifdef J_RECORD80
        // Twelfth AAPCS argument, beyond the 48-byte frame. At most
        // one event per retired guest word. Failed final links are
        // excluded by the ordinary rollback and returned hop count.
        "ldr r6,[sp,#76]\n"
        "stmia r6!,{r4,r10,r11,r12}\n"
        "str r6,[sp,#76]\n"
#endif
        "ldrsh r6,[r10,#8]\n"
        // Relative hints use the active descriptor as base. The
        // actual PC and mode still have to match the full target key.
        "ldrd r8,r9,[sp,#64]\n"
        "sub r11,r11,r12\n"
#ifdef RPC_DISPATCH85
        // Don't probe or heat a successor when no instruction fits.
        // r10 still owns the retirement site. The subtraction included
        // a speculative hop; finish as an ordinary budget exit.
        "tst r11,#255\n"
        "beq 85f\n"
#endif
        "sub r7,r4,r9\n"
        // The saved r11 includes the next hop, r12 is the negative
        // link result. A failed candidate restores the retired PC's
        // descriptor, removes that hop and reconstructs its prefix.
        "stm sp,{r10,r11,r12}\n"
        "add r10,r10,r6,lsl #4\n"
        "and r7,r7,r8\n"
        "ldmia r10,{r6,r8,r12,lr}\n"  // key, backing, link/cell, count/fetch/other
        "cmp r6,r7\n"
        "bne 5f\n"
        "9:\n"
        // The common case is a published full body that fits. Check
        // the companion table only for short budgets at label 20.
        // The charged state s in r11 now satisfies 0 < s < 2^16,
        // even at an exact fit with no earlier hops. For low bytes n
        // and b, (n<<24)-s < (b<<24) iff 0 < n <= b. A zero count
        // wraps above every possible budget, including b=0. Fold the
        // shift into RSB. A trusted self-link uses the same backing
        // check as any other edge. Snapshot reuse is handled at 18.
        "rsb r7,r11,lr,lsl #24\n"
#ifdef RPC_CHAIN76
        "rsbs r7,r7,r11,lsl #24\n"
        "blo 20f\n"
        "22:\n"
        // r3:r1 is the active fetch grant. The matched destination
        // key includes the ISA width. Compare its entire virtual page
        // after inserting the current permission suffix. No native
        // path can change mappings or privilege. Even a short body
        // must independently match its backing or pass the snapshot.
        "bfi r6,r3,#0,#10\n"
        "cmp r3,r6\n"
        "bne 2b\n"
        "cmp r8,r1\n"
        "beq 4b\n"
#else
        // BFI uses only the matched key and the current grant. Label
        // 20 preserves the result. RSBS cannot set Z because s is
        // nonzero and below 2^16. Failure leaves C=0,Z=0. On success
        // (also on the short-form BHS to 22), unshifted TEQ tests the
        // complete tag while preserving C=1 for the cross-page path.
        "bfi r6,r3,#0,#10\n"
        "rsbs r7,r7,r11,lsl #24\n"
        "22:\n"
        "teqhs r3,r6\n"
#ifdef RPC_BASE78
        "bne 19f\n"
#else
        "bne 19b\n"
#endif
        "cmp r8,r1\n"
        "beq 4b\n"
#endif
        "18:\n"
#ifndef J_RECORD80
        ".global rpc_snapshot_begin\n"
        "rpc_snapshot_begin:\n"
#endif
        // An immediate self-link has already checked every word on
        // entry. No native store can write r1, even through an alias.
        // This holds for short forms too, since validation covers the
        // full body. All other untrusted targets require a new check.
        "ldr r9,[sp]\n"
        "cmp r10,r9\n"
        "beq 4b\n"
        // Never compare a trusted mismatch or a revoked trace.
        // The 96-byte snapshot of a 16-byte descriptor is at
        // snapshot_bias + 6*r10, using ordinary A32 modulo arithmetic.
        // r10 has already matched a slot in the bounded host table.
        "orrs r8,r8,lr,lsr #31\n"
        "bne 8f\n"
        "ldr r9,[sp,#60]\n"
        "uxtb r8,lr\n"
        "add r6,r10,r10,lsl #1\n"
        // The matched target's offset is always in bits 9..2 of
        // the unpipelined R15 in either mode, even at the grant end.
        "sub r7,r4,#8\n"
        "add r9,r9,r6,lsl #1\n"
        "ubfx r7,r7,#2,#8\n"
        "subs r8,r8,#4\n"
        "add lr,r1,r7,lsl #2\n"
        "blo 26f\n"
        // Only the four-word loop borrows r11:r12. Preserve the
        // selected cell in the consumed state argument slot.
        "str r12,[sp,#48]\n"
        // Compare four words per back edge. The second pair can
        // load unconditionally: all four words are inside the grant.
        // LDM preserves Z so an earlier mismatch cannot be masked.
        "3:\n"
        "ldmia lr!,{r6,r7}\n"
        "ldmia r9!,{r11,r12}\n"
        "cmp r6,r11\n"
        "cmpeq r7,r12\n"
        "ldmia lr!,{r6,r7}\n"
        "ldmia r9!,{r11,r12}\n"
        "cmpeq r6,r11\n"
        "cmpeq r7,r12\n"
        "bne 8f\n"
        "subs r8,r8,#4\n"
        "bhs 3b\n"
        "cmn r8,#4\n"
        "beq 27f\n"
        // r8 is -3..-1. Its low bits give the exact remainder.
        "tst r8,#2\n"
        "beq 12f\n"
        "ldmia lr!,{r6,r7}\n"
        "ldmia r9!,{r11,r12}\n"
        "cmp r6,r11\n"
        "cmpeq r7,r12\n"
        "bne 8f\n"
        "12:\n"
        "tst r8,#1\n"
        "ldrne r7,[lr]\n"
        "ldrne r12,[r9]\n"
        "cmpne r7,r12\n"
        "bne 8f\n"
        "27:\n"
        "ldr r11,[sp,#4]\n"
        "ldr r12,[sp,#48]\n"
        "b 4b\n"
        // Tiny bodies have one to three words. Keep both the budget
        // and selected cell in registers. Never read a word beyond
        // the block, even if the last word ends the fetch grant.
        "26:\n"
        "ldr r6,[lr]\n"
        "ldr r7,[r9]\n"
        "cmp r6,r7\n"
        "bne 8f\n"
        "cmn r8,#3\n"
        "beq 4b\n"
        "ldr r6,[lr,#4]\n"
        "ldr r7,[r9,#4]\n"
        "cmp r6,r7\n"
        "bne 8f\n"
        "cmn r8,#2\n"
        "beq 4b\n"
        "ldr r6,[lr,#8]\n"
        "ldr r7,[r9,#8]\n"
        "cmp r6,r7\n"
        "bne 8f\n"
        "b 4b\n"
#ifndef J_RECORD80
        ".global rpc_snapshot_end\n"
        "rpc_snapshot_end:\n"
#endif
        "5:\n"
#ifdef RPC_DISPATCH86
        // The usual hot edge pays no exact-fit tax. With a matching
        // primary key, a zero budget already fails the full length
        // check at 9. On a primary miss, do not rotate a hint, warm a
        // new target or touch its mapping if the slice has ended.
        "tst r11,#255\n"
        "beq 23f\n"
#endif
        // Fetch the second candidate once just like the first.
        // Only a full set hit needs to rotate the old trace bit.
        "ldr r9,[sp]\n"
        "ldrh r6,[r9,#14]\n"
        "sbfx r6,r6,#0,#15\n"
        "add r10,r9,r6,lsl #4\n"
        "ldmia r10,{r6,r8,r12,lr}\n"
        "cmp r6,r7\n"
        "beq 9b\n"
        // Search j_lookup's exact four-way set after two hint misses.
        "ldr r8,[sp,#72]\n"
#if defined(RPC_V81) && !defined(RPC_NO_RAS81)
        // Multiple callers share this return site. A previously observed
        // BL/return pair predicts a *slot*, keyed by the actual retired
        // address. Skip the four-way lookup AND hint rotation on a hit.
        // Even a stale entry cannot bypass the full key and all checks
        // at 9. On a miss retain r8 (table), r9 (origin), r7 (key).
        "add r12,r8,#393216\n"
        "eor r6,r7,r7,lsr #10\n"
        "and r6,r6,#1020\n"
        "ldr r6,[r12,r6]\n"
        // An empty bucket underflows with C=0 and Z=0. Never even
        // read a candidate in that case, including on a cold reset.
        "subs r6,r6,#1\n"
        "addhs r10,r8,r6,lsl #4\n"
        "ldrhs r6,[r10]\n"
        "cmphs r6,r7\n"
#ifdef J_RECORD80
        "ldr r12,[sp,#76]\n"
        "mov r6,#1\n"
        "moveq r6,#2\n"
        "strb r6,[r12,#-5]\n"
#endif
        "ldmeq r10,{r6,r8,r12,lr}\n"
        "beq 9b\n"
#endif
#ifdef RPC_DISPATCH85
        // Share the C predictor only on a miss of both edge hints and
        // the return hint. r7 holds the actual key, never a host address.
        // j_table.entry85 is written from bounded slots only. A matching
        // descriptor enters at 13 for normal rotation and validation.
        "add r12,r8,#393216\n"
        "add r12,r12,#1024\n"
        "eor r6,r7,r7,lsr #10\n"
        "ubfx r6,r6,#2,#10\n"
        "ldr r6,[r12,r6,lsl #2]\n"
        "add r10,r8,r6,lsl #4\n"
        "ldr r6,[r10]\n"
        "cmp r7,r6\n"
        "beq 13f\n"
#endif
        "mov r6,r7,lsr #2\n"
        "eor r6,r6,r7,lsr #13\n"
        "eor r6,r6,r7,lsr #21\n"
        "ubfx r6,r6,#0,#12\n"
        "add r10,r8,r6,lsl #6\n"
        "ldr r6,[r10]\n"
        "cmp r7,r6\n"
        "beq 13f\n"
        ".rept 2\n"
        "ldr r6,[r10,#16]!\n"
        "cmp r7,r6\n"
        "beq 13f\n"
        ".endr\n"
        "ldr r6,[r10,#16]!\n"
        "cmp r7,r6\n"
        "bne 8f\n"
        "13:\n"
        // A four-way hit has already compared the key. Rotate both
        // hints with a single pair load, retaining the trace bit and
        // all entry metadata. Only this context uses the live table.
        "ldrd r6,r7,[r9,#8]\n"
        "sub r8,r10,r9\n"
        "bfi r7,r6,#16,#15\n"
        "mov r8,r8,asr #4\n"
        "bfi r6,r8,#0,#16\n"
        "strd r6,r7,[r9,#8]\n"
        "ldmia r10,{r6,r8,r12,lr}\n"
        "b 9b\n"
#if !defined(RPC_CHAIN76) && defined(RPC_BASE78)
        "19:\n"
        "bhs 2b\n"  // page mismatch, otherwise try a short form
#endif
        "20:\n"
#ifndef RPC_CHAIN77
        "uxtb r7,r11\n"
        "tst lr,#255\n"
#else
        "uxtb r9,lr\n"
        "uxtb r7,r11\n"
        "cmp r9,#0\n"
#endif
        "beq 21f\n"
        // Candidate r10 is a matched, published slot. A short body
        // still needs all grant, backing and snapshot checks. Keep
        // lr unchanged so the entire snapshot is checked at 18.
        "cmp r7,#4\n"
        "blo 23f\n"
        "ldr r12,[sp,#72]\n"
        "sub r9,r10,r12\n"
        "add r12,r12,#262144\n"
        "add r9,r12,r9,lsr #1\n"   // 8 bytes per 16-byte descriptor
        // Fetch both adjacent forms once. The lengths live in their
        // low halves. Shift away the host cell, preserving the selected
        // word for the common validation at 22. UINT16_MAX never fits.
        "ldr r12,[r9]\n"
        "ldr r9,[r9,#4]\n"
        "mov r7,r7,lsl #16\n"
        "cmp r7,r9,lsl #16\n"
        "movhs r12,r9\n"
        "cmplo r7,r12,lsl #16\n"
        "bhs 22b\n"
        "23:\n"
        "ldmia sp,{r10,r11,r12}\n"
#ifdef RPC_DISPATCH85
        "85:\n"
#endif
        "sub r11,r11,#256\n"
        "add r12,r12,#512\n"       // n-256 -> n|256: published count exceeds budget
        "b 15f\n"
        // A matched, unpublished descriptor would just decrement heat in
        // the C loop and return to the decoder. Do it here. Let C compile
        // at heat==1 and keep the last retired PC intact on a short tail.
        "21:\n"
#ifdef RPC_DISPATCH86
        // r7 is the low budget byte. A matched, unpublished target
        // with zero left is still an exact exit of the previous body.
        "cmp r7,#1\n"
        "blo 23b\n"
        "beq 8f\n"
#else
        "cmp r7,#2\n"
        "blo 8f\n"
#endif
        "ubfx r7,lr,#16,#8\n"
        "cmp r7,#1\n"
        "bls 8f\n"
        "sub r7,r7,#1\n"
        "strb r7,[r10,#14]\n"
        "ldmia sp,{r10,r11,r12}\n"
        "sub r11,r11,#256\n"
        "add r12,r12,#768\n"       // n-256 -> n|512: cold target
        "b 15f\n"
#if !defined(RPC_BASE78) && !defined(RPC_CHAIN76)
        "28:\n"
        "cmp r3,r6\n"
        "beq 18b\n"
#endif
        "8:\n"
        "ldmia sp,{r10,r11,r12}\n"
        "sub r11,r11,#256\n"
        "add r12,r12,#256\n"       // n-256 -> n
        "b 15f\n"
        "7:\n"
        // Prefix zero on the initial body has no predecessor. r10
        // already names it and r11 includes any completed local laps.
        // The rollback frame exists only after a link (1..199 hops).
        "cmp r11,#256\n"
        "blo 15f\n"
        "ldr r7,[sp,#4]\n"
        "eor r8,r7,r11\n"
        "tst r8,#255\n"            // unchanged budget: no completed lap
        "ldreq r10,[sp]\n"
        "ldreq r12,[sp,#8]\n"
        "addeq r12,r12,#384\n"     // completed link, n-256 -> n|128
        "15:\n"
#ifdef RPC_BASE78
        "str r4,[r0,#60]\n"
        "str r5,[r0,#64]\n"
#else
        "strd r4,r5,[r0,#60]\n"
#endif
        // Return the same bounded host pointer instead of taking a
        // difference and re-indexing in C. The other word holds the
        // exit code (16 bits), hop count (8) and budget (8).
        "mov r0,r10\n"
        "orr r1,r11,r12,lsl #16\n"
        "add sp,sp,#12\n"
        "pop {r4-r11,pc}\n"
    );
}
