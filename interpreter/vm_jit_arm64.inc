/* vm_jit_arm64.inc - the JIT's instruction layer for AArch64 (included by
 * vm.c; its twin is vm_jit_x64.inc). vm.c describes each opcode once, in
 * terms of the jb_* operations below; both files give them the same meaning.
 *
 * Register names are the x86 ones vm.c uses. x8 stands for rax, NOT x0: a C
 * function's result is moved there by jb_call_c, and JIT code returns its
 * status in x8 (the trampoline moves it to w0). x24 holds VM_TAG_INT_BASE.
 * Scratch, never visible to vm.c: x9, x16 (values), x17 (addresses).
 * x18 belongs to the platform.
 *
 * Flags: a compare is SUBS and a test is ANDS, so after either one the
 * condition codes mean what they mean on x86. Loads, stores and moves leave
 * the flags alone. Shifts set none, so nothing in vm.c may branch on one. */

enum {
    JR_RAX = 8, JR_RCX = 3, JR_RDX = 2, JR_RBX = 19,
    JR_RSP = 31, JR_RBP = 29, JR_RSI = 1, JR_RDI = 0,
    JR_R8  = 4, JR_R9  = 5, JR_R10 = 6, JR_R11 = 7,
    JR_R12 = 20, JR_R13 = 21, JR_R14 = 22, JR_R15 = 23,
    JR_TMP = 9                        /* jb_reload_all's own scratch register */
};
enum { JA_ZR = 31, JA_V = 16, JA_A = 17, JA_TAG = 24 };

static inline void ja_i(JitBuf *b, uint32_t insn) {
    jb_reserve(b, 4);
    if (!b->oom) { memcpy(b->buf + b->len, &insn, 4); b->len += 4; }
}

/* ---- immediates ---- */
static inline void jb_mov_imm64(JitBuf *b, int r, uint64_t imm) {
    int zeros = 0, ones = 0;
    for (int i = 0; i < 4; i++) {
        uint32_t h = (uint32_t)(imm >> (16 * i)) & 0xFFFF;
        zeros += (h == 0);
        ones += (h == 0xFFFF);
    }
    uint32_t skip = ones > zeros ? 0xFFFF : 0;   /* the half-words the first instruction gives */
    int first = 1;
    for (int i = 0; i < 4; i++) {
        uint32_t h = (uint32_t)(imm >> (16 * i)) & 0xFFFF;
        if (h == skip) continue;
        uint32_t at = ((uint32_t)i << 21) | (uint32_t)r;
        if (first) ja_i(b, skip ? 0x92800000u | at | ((~h & 0xFFFF) << 5) : 0xD2800000u | at | (h << 5));
        else ja_i(b, 0xF2800000u | at | (h << 5));
        first = 0;
    }
    if (first) ja_i(b, (skip ? 0x92800000u : 0xD2800000u) | (uint32_t)r);
}
static inline void jb_mov_imm32(JitBuf *b, int r, uint32_t imm) { jb_mov_imm64(b, r, imm); }

/* rd = rn + imm (negative: a subtraction). fl: set the flags. */
static inline void ja_addi(JitBuf *b, int rd, int rn, int64_t imm, int fl) {
    int sub = imm < 0;
    uint64_t v = sub ? (uint64_t)0 - (uint64_t)imm : (uint64_t)imm;
    uint32_t op = (sub ? 0xD1000000u : 0x91000000u) | (fl ? 0x20000000u : 0);
    if (v < 4096) { ja_i(b, op | ((uint32_t)v << 10) | ((uint32_t)rn << 5) | (uint32_t)rd); return; }
    if ((v & 4095) == 0 && v < (4096u << 12)) {
        ja_i(b, op | (1u << 22) | ((uint32_t)(v >> 12) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd);
        return;
    }
    jb_mov_imm64(b, JA_A, (uint64_t)imm);
    ja_i(b, (fl ? 0xAB000000u : 0x8B000000u) | ((uint32_t)JA_A << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
}

/* ---- registers ---- */
static inline void ja_rrr(JitBuf *b, uint32_t op, int rd, int rn, int rm) {
    ja_i(b, op | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
}
static inline void jb_mov_rr(JitBuf *b, int dst, int src) {
    if (dst == src) return;
    if (src == JR_RSP) ja_addi(b, dst, src, 0, 0);
    else ja_rrr(b, 0xAA000000u, dst, JA_ZR, src);
}
static inline void jb_add_rr(JitBuf *b, int dst, int src) { ja_rrr(b, 0xAB000000u, dst, dst, src); }
static inline void jb_sub_rr(JitBuf *b, int dst, int src) { ja_rrr(b, 0xEB000000u, dst, dst, src); }
static inline void jb_and_rr(JitBuf *b, int dst, int src) { ja_rrr(b, 0xEA000000u, dst, dst, src); }
static inline void jb_and32_rr(JitBuf *b, int dst, int src) { ja_rrr(b, 0x6A000000u, dst, dst, src); }
static inline void jb_or_rr(JitBuf *b, int dst, int src) { ja_rrr(b, 0xAA000000u, dst, dst, src); }
static inline void jb_cmp_rr(JitBuf *b, int left, int right) { ja_rrr(b, 0xEB000000u, JA_ZR, left, right); }
static inline void jb_tst(JitBuf *b, int r) { ja_rrr(b, 0xEA000000u, JA_ZR, r, r); }
static inline void jb_tst32(JitBuf *b, int r) { ja_rrr(b, 0x6A000000u, JA_ZR, r, r); }
static inline void jb_zero32(JitBuf *b, int r) { jb_mov_imm64(b, r, 0); }
static inline void jb_zero_rax(JitBuf *b) { jb_mov_imm64(b, JR_RAX, 0); }

/* (sp takes only the form without flags; nothing tests them there) */
static inline void jb_add_ri(JitBuf *b, int r, int32_t imm) { ja_addi(b, r, r, imm, r != JR_RSP); }
static inline void jb_sub_ri(JitBuf *b, int r, int32_t imm) { ja_addi(b, r, r, -(int64_t)imm, r != JR_RSP); }
static inline void jb_cmp_ri(JitBuf *b, int r, int32_t imm) {
    if (imm == 0) ja_i(b, 0xF1000000u | ((uint32_t)r << 5) | JA_ZR);      /* (cmn r, 0 has another carry) */
    else if (imm > -4096 && imm < 4096) ja_addi(b, JA_ZR, r, -(int64_t)imm, 1);
    else { jb_mov_imm64(b, JA_V, (uint64_t)(int64_t)imm); jb_cmp_rr(b, r, JA_V); }
}
static inline void jb_and_ri(JitBuf *b, int r, int32_t imm) {
    if (imm > 0 && ((uint32_t)imm & ((uint32_t)imm + 1)) == 0) {
        int ones = __builtin_popcount((uint32_t)imm);
        ja_i(b, 0xF2400000u | ((uint32_t)(ones - 1) << 10) | ((uint32_t)r << 5) | (uint32_t)r);
        return;
    }
    jb_mov_imm64(b, JA_V, (uint64_t)(int64_t)imm);
    jb_and_rr(b, r, JA_V);
}
static inline void jb_shl_ri(JitBuf *b, int r, uint8_t n) {
    ja_i(b, 0xD3400000u | (((64u - n) & 63) << 16) | ((63u - n) << 10) | ((uint32_t)r << 5) | (uint32_t)r);
}
static inline void jb_sar_ri(JitBuf *b, int r, uint8_t n) {
    ja_i(b, 0x9340FC00u | ((uint32_t)n << 16) | ((uint32_t)r << 5) | (uint32_t)r);
}
/* the 50-bit integer of a tagged value */
static inline void jb_untag(JitBuf *b, int r) {
    ja_i(b, 0x9340C400u | ((uint32_t)r << 5) | (uint32_t)r);             /* sbfx r, r, 0, 50 */
}
static inline void jb_tag_rax(JitBuf *b) {
    ja_i(b, 0xB24E3400u | ((uint32_t)JR_RAX << 5) | JR_RAX);             /* orr rax, rax, VM_TAG_INT_BASE */
}

/* ---- memory ----
 * u: the instruction in its unscaled form (LDUR...), from which the other two
 * addressing forms follow; sz: log2 of the access size. */
enum {
    JA_LD64 = 0xF8400000u, JA_ST64 = 0xF8000000u, JA_LD32 = 0xB8400000u, JA_ST32 = 0xB8000000u,
    JA_LDS32 = 0xB8800000u, JA_LD16 = 0x78400000u, JA_LD8 = 0x38400000u, JA_ST8 = 0x38000000u
};
static void ja_mem(JitBuf *b, uint32_t u, int sz, int rt, int base, int32_t disp) {
    uint32_t regs = ((uint32_t)base << 5) | (uint32_t)rt;
    if (disp >= 0 && (disp & ((1 << sz) - 1)) == 0 && (disp >> sz) < 4096)
        ja_i(b, u | 0x01000000u | ((uint32_t)(disp >> sz) << 10) | regs);
    else if (disp >= -256 && disp < 256)
        ja_i(b, u | (((uint32_t)disp & 0x1FF) << 12) | regs);
    else {
        jb_mov_imm64(b, JA_A, (uint64_t)(int64_t)disp);
        ja_i(b, u | 0x00206800u | ((uint32_t)JA_A << 16) | regs);
    }
}
static inline void jb_ld64(JitBuf *b, int r, int base, int32_t d) { ja_mem(b, JA_LD64, 3, r, base, d); }
static inline void jb_ld32(JitBuf *b, int r, int base, int32_t d) { ja_mem(b, JA_LD32, 2, r, base, d); }
static inline void jb_ld8(JitBuf *b, int r, int base, int32_t d) { ja_mem(b, JA_LD8, 0, r, base, d); }
static inline void jb_lds32(JitBuf *b, int r, int base, int32_t d) { ja_mem(b, JA_LDS32, 2, r, base, d); }
static inline void jb_lds32_far(JitBuf *b, int r, int base, int32_t d) { jb_lds32(b, r, base, d); }
static inline void jb_ld_objtype(JitBuf *b) { jb_ld8(b, JR_RCX, JR_RAX, 0); }
static inline void jb_st64(JitBuf *b, int r, int base, int32_t d) { ja_mem(b, JA_ST64, 3, r, base, d); }
static inline void jb_st32(JitBuf *b, int r, int base, int32_t d) { ja_mem(b, JA_ST32, 2, r, base, d); }
static inline void jb_st8(JitBuf *b, int r, int base, int32_t d) { ja_mem(b, JA_ST8, 0, r, base, d); }
static inline void jb_lea64(JitBuf *b, int r, int base, int32_t d) { ja_addi(b, r, base, d, 0); }

static inline int ja_imm_reg(JitBuf *b, int64_t imm) {
    if (imm == 0) return JA_ZR;
    jb_mov_imm64(b, JA_V, (uint64_t)imm);
    return JA_V;
}
static inline void jb_st64i(JitBuf *b, int base, int32_t d, int32_t imm) { jb_st64(b, ja_imm_reg(b, imm), base, d); }
static inline void jb_st32i(JitBuf *b, int base, int32_t d, uint32_t imm) { jb_st32(b, ja_imm_reg(b, imm), base, d); }
static inline void jb_st8i(JitBuf *b, int base, int32_t d, uint8_t imm) { jb_st8(b, ja_imm_reg(b, imm), base, d); }

/* compare x16 (64) or w16 with a number */
static inline void ja_cmp_v32(JitBuf *b, uint32_t imm) {
    if (imm < 4096) { ja_i(b, 0x71000000u | (imm << 10) | ((uint32_t)JA_V << 5) | JA_ZR); return; }
    jb_mov_imm64(b, JA_A, imm);
    ja_rrr(b, 0x6B000000u, JA_ZR, JA_V, JA_A);
}
static inline void jb_cmp64i(JitBuf *b, int base, int32_t d, int8_t imm) { jb_ld64(b, JA_V, base, d); jb_cmp_ri(b, JA_V, imm); }
static inline void jb_cmp32w(JitBuf *b, int base, int32_t d, uint32_t imm) { jb_ld32(b, JA_V, base, d); ja_cmp_v32(b, imm); }
static inline void jb_cmp32i(JitBuf *b, int base, int32_t d, int8_t imm) { jb_cmp32w(b, base, d, (uint32_t)(int32_t)imm); }
static inline void jb_cmp16i(JitBuf *b, int base, int32_t d, uint16_t imm) { ja_mem(b, JA_LD16, 1, JA_V, base, d); ja_cmp_v32(b, imm); }
static inline void jb_cmp8i(JitBuf *b, int base, int32_t d, uint8_t imm) { jb_ld8(b, JA_V, base, d); ja_cmp_v32(b, imm); }
/* The byte is read with acquire order: what another thread wrote before it
 * (VMChunk.jit_code before jit_state) is seen by the loads that follow. */
static inline void jb_cmp8i_acq(JitBuf *b, int base, int32_t d, uint8_t imm) {
    ja_addi(b, JA_A, base, d, 0);
    ja_i(b, 0x08DFFC00u | ((uint32_t)JA_A << 5) | JA_V);                 /* ldarb w16, [x17] */
    ja_cmp_v32(b, imm);
}
static inline void ja_tst_v32(JitBuf *b, uint32_t imm) {
    if (imm != 0 && imm != 0xFFFFFFFFu && (imm & (imm + 1)) == 0) {
        ja_i(b, 0x72000000u | ((uint32_t)(__builtin_popcount(imm) - 1) << 10) | ((uint32_t)JA_V << 5) | JA_ZR);
        return;
    }
    jb_mov_imm64(b, JA_A, imm);
    ja_rrr(b, 0x6A000000u, JA_ZR, JA_V, JA_A);
}
static inline void jb_tst8i(JitBuf *b, int base, int32_t d, uint8_t imm) { jb_ld8(b, JA_V, base, d); ja_tst_v32(b, imm); }
static inline void jb_tst32i(JitBuf *b, int base, int32_t d, uint32_t imm) { jb_ld32(b, JA_V, base, d); ja_tst_v32(b, imm); }
/* register against memory, memory against register */
static inline void jb_cmp64_rm(JitBuf *b, int r, int base, int32_t d) { jb_ld64(b, JA_V, base, d); jb_cmp_rr(b, r, JA_V); }
static inline void jb_cmp32_rm(JitBuf *b, int r, int base, int32_t d) { jb_ld32(b, JA_V, base, d); ja_rrr(b, 0x6B000000u, JA_ZR, r, JA_V); }
static inline void jb_cmp64_mr(JitBuf *b, int r, int base, int32_t d) { jb_ld64(b, JA_V, base, d); jb_cmp_rr(b, JA_V, r); }
static inline void jb_cmp32_mr(JitBuf *b, int r, int base, int32_t d) { jb_ld32(b, JA_V, base, d); ja_rrr(b, 0x6B000000u, JA_ZR, JA_V, r); }
static inline void jb_add64_rm(JitBuf *b, int r, int base, int32_t d) { jb_ld64(b, JA_V, base, d); jb_add_rr(b, r, JA_V); }
static inline void jb_inc64(JitBuf *b, int base, int32_t d) { jb_ld64(b, JA_V, base, d); ja_addi(b, JA_V, JA_V, 1, 0); jb_st64(b, JA_V, base, d); }
static inline void jb_dec64(JitBuf *b, int base, int32_t d) { jb_ld64(b, JA_V, base, d); ja_addi(b, JA_V, JA_V, -1, 0); jb_st64(b, JA_V, base, d); }
static inline void jb_inc32(JitBuf *b, int base, int32_t d) { jb_ld32(b, JA_V, base, d); ja_addi(b, JA_V, JA_V, 1, 0); jb_st32(b, JA_V, base, d); }

/* [base + idx * 8 + disp] */
static inline void jb_leax64(JitBuf *b, int r, int base, int idx, int32_t d) {
    ja_i(b, 0x8B000C00u | ((uint32_t)idx << 16) | ((uint32_t)base << 5) | (uint32_t)r);
    if (d) ja_addi(b, r, r, d, 0);
}
static inline void ja_memx(JitBuf *b, uint32_t u, int r, int base, int idx, int32_t d) {
    if (d == 0) { ja_i(b, u | 0x00207800u | ((uint32_t)idx << 16) | ((uint32_t)base << 5) | (uint32_t)r); return; }
    jb_leax64(b, JA_V, base, idx, 0);
    ja_mem(b, u, 3, r, JA_V, d);
}
static inline void jb_ldx64(JitBuf *b, int r, int base, int idx, int32_t d) { ja_memx(b, JA_LD64, r, base, idx, d); }
static inline void jb_stx64(JitBuf *b, int r, int base, int idx, int32_t d) { ja_memx(b, JA_ST64, r, base, idx, d); }
static inline void jb_stx64_zero(JitBuf *b, int base, int idx) { ja_memx(b, JA_ST64, JA_ZR, base, idx, 0); }

/* ---- jumps ----
 * A conditional branch reaches 1 MB. A chunk whose code needs more is compiled
 * again with b->far, where each is an inverted branch over a plain one. */
static uint32_t ja_cond(int cc) {
    switch (cc) {
    case JC_E: return 0;   case JC_NE: return 1;
    case JC_AE: return 2;  case JC_B: return 3;
    case JC_S: return 4;   case JC_NS: return 5;
    case JC_O: return 6;
    case JC_GE: return 10; case JC_L: return 11;
    case JC_G: return 12;  case JC_LE: return 13;
    }
    abort();
}
static inline uint32_t jb_jmp(JitBuf *b) {
    uint32_t off = (uint32_t)b->len;
    ja_i(b, 0x14000000u);
    return off;
}
static inline uint32_t jb_jcc(JitBuf *b, uint8_t cc) {
    uint32_t c = ja_cond(cc);
    if (b->far) { ja_i(b, 0x54000040u | (c ^ 1)); return jb_jmp(b); }
    uint32_t off = (uint32_t)b->len;
    ja_i(b, 0x54000000u | c);
    return off;
}
static inline void jb_patch_to(JitBuf *b, uint32_t patch_off, uint32_t target) {
    if (b->oom || (size_t)patch_off + 4 > b->len) return;
    int32_t rel = ((int32_t)target - (int32_t)patch_off) / 4;
    uint32_t in;
    memcpy(&in, b->buf + patch_off, 4);
    if ((in & 0x7C000000u) == 0x14000000u) {
        in = (in & 0xFC000000u) | ((uint32_t)rel & 0x03FFFFFFu);
    } else {
        if (rel < -(1 << 18) || rel >= (1 << 18)) { b->need_far = 1; return; }
        in = (in & 0xFF00001Fu) | (((uint32_t)rel & 0x7FFFFu) << 5);
    }
    memcpy(b->buf + patch_off, &in, 4);
}
static inline void jb_jmp_back(JitBuf *b, uint32_t target) { jb_patch_to(b, jb_jmp(b), target); }

/* Jump when rax is neither a heap pointer nor undef */
static inline uint32_t jb_j_tagged(JitBuf *b) {
    ja_i(b, 0xD372FC00u | ((uint32_t)JR_RAX << 5) | JR_TMP);             /* lsr x9, rax, 50 */
    uint32_t off = (uint32_t)b->len;
    if (b->far) { ja_i(b, 0xB4000040u | JR_TMP); return jb_jmp(b); }     /* cbz x9, +8 */
    ja_i(b, 0xB5000000u | JR_TMP);                                       /* cbnz x9 */
    return off;
}
/* Jump when reg is not a tagged integer / when not both are */
static uint32_t jb_j_not_int(JitBuf *b, int reg) {
    jb_cmp_rr(b, reg, JA_TAG);
    return jb_jcc(b, JC_B);
}
static uint32_t jb_j_not_both_int(JitBuf *b, int rA, int rB) {
    ja_rrr(b, 0x8A000000u, JR_TMP, rA, rB);
    return jb_j_not_int(b, JR_TMP);
}

/* ---- arithmetic with a fixed place ---- */
static inline void jb_setcc_rax(JitBuf *b, uint8_t cc) {
    ja_i(b, 0x1A9F07E0u | ((ja_cond(cc) ^ 1) << 12) | JR_RAX);
}
static inline void jb_set_cmp3_rax(JitBuf *b) {
    jb_setcc_rax(b, JC_G);
    ja_i(b, 0x1A9F07E0u | ((ja_cond(JC_L) ^ 1) << 12) | JR_TMP);
    ja_rrr(b, 0xCB000000u, JR_RAX, JR_RAX, JR_TMP);
}
/* rax *= rdx; gives the jump taken when the product does not fit 64 bits */
static inline uint32_t jb_mul_rax_rdx(JitBuf *b) {
    ja_rrr(b, 0x9B407C00u, JR_TMP, JR_RAX, JR_RDX);                      /* smulh: the high half */
    ja_rrr(b, 0x9B007C00u, JR_RAX, JR_RAX, JR_RDX);
    ja_rrr(b, 0xEB80FC00u, JA_ZR, JR_TMP, JR_RAX);                       /* cmp x9, rax, asr 63 */
    return jb_jcc(b, JC_NE);
}
static inline void jb_mul_ri(JitBuf *b, int r, uint32_t imm) {
    jb_mov_imm64(b, JA_V, imm);
    ja_rrr(b, 0x9B007C00u, r, r, JA_V);
}
/* rdx = rax % rcx (the sign of rax); rcx is not 0 */
static inline void jb_rem_rdx(JitBuf *b) {
    ja_rrr(b, 0x9AC00C00u, JR_TMP, JR_RAX, JR_RCX);
    ja_i(b, 0x9B008000u | ((uint32_t)JR_RCX << 16) | ((uint32_t)JR_RAX << 10) | ((uint32_t)JR_TMP << 5) | JR_RDX);
}

/* ---- calls ---- */
static inline void jb_call_c(JitBuf *b, void *fn) {
    jb_mov_imm64(b, JA_V, (uint64_t)(uintptr_t)fn);
    ja_i(b, 0xD63F0000u | ((uint32_t)JA_V << 5));
    jb_mov_rr(b, JR_RAX, 0);
}
/* compare an int a C function returned (its upper half is undefined) */
static inline void jb_cmp_rc(JitBuf *b, int v) { ja_i(b, 0x71000000u | ((uint32_t)v << 10) | ((uint32_t)JR_RAX << 5) | JA_ZR); }
/* JIT code to JIT code */
static inline void jb_call_rax(JitBuf *b) { ja_i(b, 0xD63F0000u | ((uint32_t)JR_RAX << 5)); }
static inline void jb_call_m(JitBuf *b, int base, int32_t d) { jb_ld64(b, JA_V, base, d); ja_i(b, 0xD63F0000u | ((uint32_t)JA_V << 5)); }
static inline void jb_jmp_m(JitBuf *b, int base, int32_t d) { jb_ld64(b, JA_V, base, d); ja_i(b, 0xD61F0000u | ((uint32_t)JA_V << 5)); }
static inline void jb_call_start(JitBuf *b) { ja_i(b, 0x94000000u | ((uint32_t)(-(int32_t)(b->len / 4)) & 0x03FFFFFFu)); }
static inline void jb_enter(JitBuf *b) { ja_i(b, 0xA9BF7BFDu); }         /* stp x29, x30, [sp, -16]! */
static inline void jb_leave(JitBuf *b) { ja_i(b, 0xA8C17BFDu); }         /* ldp x29, x30, [sp], 16 */
static inline void jb_leave_ret(JitBuf *b) { jb_leave(b); ja_i(b, 0xD65F03C0u); }
static inline void jb_save_rax(JitBuf *b) { ja_i(b, 0xF81F0FE0u | JR_RAX); }
static inline void jb_restore_rax(JitBuf *b) { ja_i(b, 0xF84107E0u | JR_RAX); }

static void jb_reload_all(JitBuf *b);
/* (jb_reload_all touches rcx and JR_TMP only here) */
static inline void jb_reload_keep_rax(JitBuf *b) { jb_reload_all(b); }
static inline void jb_reload_rax_from_r8(JitBuf *b) { jb_reload_all(b); jb_mov_rr(b, JR_RAX, JR_R8); }

static inline void ja_pair(JitBuf *b, uint32_t op, int r1, int r2, int off) {
    ja_i(b, op | (((uint32_t)(off / 8) & 0x7F) << 15) | ((uint32_t)r2 << 10) | (31u << 5) | (uint32_t)r1);
}
/* int trampoline(VM *vm, void *entry, int is_entry0): x0, x1, w2 */
static void jb_build_trampoline(JitBuf *b) {
    ja_pair(b, 0xA9800000u, 29, 30, -64);          /* stp x29, x30, [sp, -64]! */
    ja_pair(b, 0xA9000000u, 19, 20, 16);
    ja_pair(b, 0xA9000000u, 21, 22, 32);
    ja_pair(b, 0xA9000000u, 23, 24, 48);
    jb_mov_rr(b, JR_RBX, JR_RDI);
    jb_mov_imm64(b, JA_TAG, VM_TAG_INT_BASE);
    jb_reload_all(b);
    jb_tst32(b, JR_RDX);
    uint32_t j_osr = jb_jcc(b, JC_E);
    ja_i(b, 0xD63F0000u | ((uint32_t)JR_RSI << 5));
    uint32_t j_done = jb_jmp(b);
    /* into the middle of a chunk: make the frame its jb_leave_ret expects */
    jb_patch_to(b, j_osr, (uint32_t)b->len);
    ja_i(b, 0x94000002u);                          /* bl +8 */
    uint32_t j_done2 = jb_jmp(b);
    jb_enter(b);
    ja_i(b, 0xD61F0000u | ((uint32_t)JR_RSI << 5));
    jb_patch_to(b, j_done, (uint32_t)b->len);
    jb_patch_to(b, j_done2, (uint32_t)b->len);
    jb_mov_rr(b, 0, JR_RAX);
    ja_pair(b, 0xA9400000u, 19, 20, 16);
    ja_pair(b, 0xA9400000u, 21, 22, 32);
    ja_pair(b, 0xA9400000u, 23, 24, 48);
    ja_pair(b, 0xA8C00000u, 29, 30, 64);           /* ldp x29, x30, [sp], 64 */
    ja_i(b, 0xD65F03C0u);
}
