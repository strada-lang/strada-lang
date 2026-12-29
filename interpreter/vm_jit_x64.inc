/* vm_jit_x64.inc - the JIT's instruction layer for x86-64 (included by vm.c;
 * its twin is vm_jit_arm64.inc). rbx = VM, r12 = frame, r13 = locals,
 * r14 = stack, r15 = stack_top, everything else is scratch. */

enum {
    JR_RAX = 0, JR_RCX = 1, JR_RDX = 2, JR_RBX = 3,
    JR_RSP = 4, JR_RBP = 5, JR_RSI = 6, JR_RDI = 7,
    JR_R8  = 8, JR_R9  = 9, JR_R10 = 10, JR_R11 = 11,
    JR_R12 = 12, JR_R13 = 13, JR_R14 = 14, JR_R15 = 15,
    JR_TMP = 0                        /* jb_reload_all's own scratch register */
};

static inline void jb_u8(JitBuf *b, uint8_t v) {
    jb_reserve(b, 1);
    if (!b->oom) b->buf[b->len++] = v;
}

static inline void jb_u16(JitBuf *b, uint16_t v) {
    jb_reserve(b, 2);
    if (!b->oom) { memcpy(b->buf + b->len, &v, 2); b->len += 2; }
}

static inline void jb_u32(JitBuf *b, uint32_t v) {
    jb_reserve(b, 4);
    if (!b->oom) { memcpy(b->buf + b->len, &v, 4); b->len += 4; }
}

static inline void jb_u64(JitBuf *b, uint64_t v) {
    jb_reserve(b, 8);
    if (!b->oom) { memcpy(b->buf + b->len, &v, 8); b->len += 8; }
}

static inline void jb_rex(JitBuf *b, int w, int reg, int idx, int rm) {
    uint8_t rex = 0x40 | (w ? 8 : 0) | ((reg >= 8) ? 4 : 0) | ((idx >= 8) ? 2 : 0) | ((rm >= 8) ? 1 : 0);
    if (rex != 0x40) jb_u8(b, rex);
}

static inline void jb_rr(JitBuf *b, int w, uint8_t op, int reg, int rm) {
    jb_rex(b, w, reg, 0, rm);
    jb_u8(b, op);
    jb_u8(b, (uint8_t)(0xC0 | ((reg & 7) << 3) | (rm & 7)));
}

static inline void jb_mem(JitBuf *b, int w, uint8_t op, int reg, int base, int32_t disp) {
    int mod = (disp == 0 && (base & 7) != 5) ? 0 : (disp >= -128 && disp <= 127) ? 1 : 2;
    jb_rex(b, w, reg, 0, base);
    jb_u8(b, op);
    jb_u8(b, (uint8_t)((mod << 6) | ((reg & 7) << 3) | (base & 7)));
    if ((base & 7) == 4) jb_u8(b, 0x24);
    if (mod == 1) jb_u8(b, (uint8_t)(int8_t)disp);
    else if (mod == 2) jb_u32(b, (uint32_t)disp);
}

static inline void jb_sib8(JitBuf *b, int w, uint8_t op, int reg, int base, int idx, int32_t disp) {
    int mod = (disp == 0 && (base & 7) != 5) ? 0 : (disp >= -128 && disp <= 127) ? 1 : 2;
    jb_rex(b, w, reg, idx, base);
    jb_u8(b, op);
    jb_u8(b, (uint8_t)((mod << 6) | ((reg & 7) << 3) | 4));
    jb_u8(b, (uint8_t)((3 << 6) | ((idx & 7) << 3) | (base & 7)));
    if (mod == 1) jb_u8(b, (uint8_t)(int8_t)disp);
    else if (mod == 2) jb_u32(b, (uint32_t)disp);
}

static inline void jb_push(JitBuf *b, int r) {
    if (r >= 8) jb_u8(b, 0x41);
    jb_u8(b, (uint8_t)(0x50 + (r & 7)));
}

static inline void jb_pop(JitBuf *b, int r) {
    if (r >= 8) jb_u8(b, 0x41);
    jb_u8(b, (uint8_t)(0x58 + (r & 7)));
}

static inline void jb_mov_rr(JitBuf *b, int dst, int src) {
    if (dst != src) jb_rr(b, 1, 0x89, src, dst);
}

static inline void jb_mov_imm64(JitBuf *b, int r, uint64_t imm) {
    jb_rex(b, 1, 0, 0, r);
    jb_u8(b, (uint8_t)(0xB8 + (r & 7)));
    jb_u64(b, imm);
}

static inline void jb_mov_imm32(JitBuf *b, int r, uint32_t imm) {
    if (r >= 8) jb_u8(b, 0x41);
    jb_u8(b, (uint8_t)(0xB8 + (r & 7)));
    jb_u32(b, imm);
}

static inline void jb_alu_ri32(JitBuf *b, int subop, int r, int32_t imm) {
    jb_rex(b, 1, 0, 0, r);
    if (imm >= -128 && imm <= 127) {
        jb_u8(b, 0x83);
        jb_u8(b, (uint8_t)(0xC0 | (subop << 3) | (r & 7)));
        jb_u8(b, (uint8_t)(int8_t)imm);
    } else {
        jb_u8(b, 0x81);
        jb_u8(b, (uint8_t)(0xC0 | (subop << 3) | (r & 7)));
        jb_u32(b, (uint32_t)imm);
    }
}

static inline void jb_shift_ri8(JitBuf *b, int w, int subop, int r, uint8_t imm8) {
    jb_rex(b, w, 0, 0, r);
    jb_u8(b, 0xC1);
    jb_u8(b, (uint8_t)(0xC0 | (subop << 3) | (r & 7)));
    jb_u8(b, imm8);
}

static inline uint32_t jb_jmp(JitBuf *b) {
    jb_u8(b, 0xE9);
    uint32_t off = (uint32_t)b->len;
    jb_u32(b, 0);
    return off;
}

static inline uint32_t jb_jcc(JitBuf *b, uint8_t cc) {
    jb_u8(b, 0x0F);
    jb_u8(b, cc);
    uint32_t off = (uint32_t)b->len;
    jb_u32(b, 0);
    return off;
}

static inline void jb_patch_to(JitBuf *b, uint32_t patch_off, uint32_t target) {
    if (b->oom || (size_t)patch_off + 4 > b->len) return;
    int32_t rel = (int32_t)target - (int32_t)(patch_off + 4);
    memcpy(b->buf + patch_off, &rel, 4);
}

static inline void jb_call_c(JitBuf *b, void *fn) {
    jb_mov_imm64(b, JR_RAX, (uint64_t)(uintptr_t)fn);
    jb_u8(b, 0xFF); jb_u8(b, 0xD0); /* call rax */
}

/* ---- the operations vm.c uses ---- */
static inline void jb_ld64(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 1, 0x8B, r, base, d); }
static inline void jb_ld32(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 0, 0x8B, r, base, d); }
static inline void jb_ld8(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 0, 0x8A, r, base, d); }
static inline void jb_lds32(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 1, 0x63, r, base, d); }
static inline void jb_st64(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 1, 0x89, r, base, d); }
static inline void jb_st32(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 0, 0x89, r, base, d); }
static inline void jb_st8(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 0, 0x88, r, base, d); }
static inline void jb_lea64(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 1, 0x8D, r, base, d); }
static inline void jb_cmp64_rm(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 1, 0x3B, r, base, d); }
static inline void jb_cmp32_rm(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 0, 0x3B, r, base, d); }
static inline void jb_cmp64_mr(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 1, 0x39, r, base, d); }
static inline void jb_cmp32_mr(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 0, 0x39, r, base, d); }
static inline void jb_add64_rm(JitBuf *b, int r, int base, int32_t d) { jb_mem(b, 1, 0x03, r, base, d); }
/* movsxd with a 32-bit displacement, whatever its size */
static inline void jb_lds32_far(JitBuf *b, int r, int base, int32_t d) {
    jb_rex(b, 1, r, 0, base); jb_u8(b, 0x63); jb_u8(b, (uint8_t)(0x80 | ((r & 7) << 3) | (base & 7)));
    if ((base & 7) == 4) jb_u8(b, 0x24);
    jb_u32(b, (uint32_t)d);
}
static inline void jb_st64i(JitBuf *b, int base, int32_t d, int32_t imm) { jb_mem(b, 1, 0xC7, 0, base, d); jb_u32(b, (uint32_t)imm); }
static inline void jb_st32i(JitBuf *b, int base, int32_t d, uint32_t imm) { jb_mem(b, 0, 0xC7, 0, base, d); jb_u32(b, imm); }
static inline void jb_st8i(JitBuf *b, int base, int32_t d, uint8_t imm) { jb_mem(b, 0, 0xC6, 0, base, d); jb_u8(b, imm); }
static inline void jb_cmp64i(JitBuf *b, int base, int32_t d, int8_t imm) { jb_mem(b, 1, 0x83, 7, base, d); jb_u8(b, (uint8_t)imm); }
static inline void jb_cmp32i(JitBuf *b, int base, int32_t d, int8_t imm) { jb_mem(b, 0, 0x83, 7, base, d); jb_u8(b, (uint8_t)imm); }
static inline void jb_cmp32w(JitBuf *b, int base, int32_t d, uint32_t imm) { jb_mem(b, 0, 0x81, 7, base, d); jb_u32(b, imm); }
static inline void jb_cmp8i(JitBuf *b, int base, int32_t d, uint8_t imm) { jb_mem(b, 0, 0x80, 7, base, d); jb_u8(b, imm); }
static inline void jb_tst8i(JitBuf *b, int base, int32_t d, uint8_t imm) { jb_mem(b, 0, 0xF6, 0, base, d); jb_u8(b, imm); }
static inline void jb_tst32i(JitBuf *b, int base, int32_t d, uint32_t imm) { jb_mem(b, 0, 0xF7, 0, base, d); jb_u32(b, imm); }
static inline void jb_cmp16i(JitBuf *b, int base, int32_t d, uint16_t imm) { jb_u8(b, 0x66); jb_mem(b, 0, 0x81, 7, base, d); jb_u16(b, imm); }
/* (every load has acquire order here) */
static inline void jb_cmp8i_acq(JitBuf *b, int base, int32_t d, uint8_t imm) { jb_cmp8i(b, base, d, imm); }
static inline void jb_inc64(JitBuf *b, int base, int32_t d) { jb_mem(b, 1, 0xFF, 0, base, d); }
static inline void jb_inc32(JitBuf *b, int base, int32_t d) { jb_mem(b, 0, 0xFF, 0, base, d); }
static inline void jb_dec64(JitBuf *b, int base, int32_t d) { jb_mem(b, 1, 0xFF, 1, base, d); }
static inline void jb_call_m(JitBuf *b, int base, int32_t d) { jb_mem(b, 1, 0xFF, 2, base, d); }
static inline void jb_jmp_m(JitBuf *b, int base, int32_t d) { jb_mem(b, 1, 0xFF, 4, base, d); }
static inline void jb_ldx64(JitBuf *b, int r, int base, int idx, int32_t d) { jb_sib8(b, 1, 0x8B, r, base, idx, d); }
static inline void jb_stx64(JitBuf *b, int r, int base, int idx, int32_t d) { jb_sib8(b, 1, 0x89, r, base, idx, d); }
static inline void jb_leax64(JitBuf *b, int r, int base, int idx, int32_t d) { jb_sib8(b, 1, 0x8D, r, base, idx, d); }
static inline void jb_stx64_zero(JitBuf *b, int base, int idx) { jb_sib8(b, 1, 0xC7, 0, base, idx, 0); jb_u32(b, 0); }
static inline void jb_add_rr(JitBuf *b, int dst, int src) { jb_rr(b, 1, 0x01, src, dst); }
static inline void jb_sub_rr(JitBuf *b, int dst, int src) { jb_rr(b, 1, 0x29, src, dst); }
static inline void jb_and_rr(JitBuf *b, int dst, int src) { jb_rr(b, 1, 0x21, src, dst); }
static inline void jb_and32_rr(JitBuf *b, int dst, int src) { jb_rr(b, 0, 0x21, src, dst); }
static inline void jb_or_rr(JitBuf *b, int dst, int src) { jb_rr(b, 1, 0x09, src, dst); }
static inline void jb_cmp_rr(JitBuf *b, int dst, int src) { jb_rr(b, 1, 0x39, src, dst); }
static inline void jb_tst(JitBuf *b, int r) { jb_rr(b, 1, 0x85, r, r); }
static inline void jb_tst32(JitBuf *b, int r) { jb_rr(b, 0, 0x85, r, r); }
static inline void jb_zero32(JitBuf *b, int r) { jb_rr(b, 0, 0x31, r, r); }
static inline void jb_add_ri(JitBuf *b, int r, int32_t imm) { jb_alu_ri32(b, 0, r, imm); }
static inline void jb_and_ri(JitBuf *b, int r, int32_t imm) { jb_alu_ri32(b, 4, r, imm); }
static inline void jb_sub_ri(JitBuf *b, int r, int32_t imm) { jb_alu_ri32(b, 5, r, imm); }
static inline void jb_cmp_ri(JitBuf *b, int r, int32_t imm) { jb_alu_ri32(b, 7, r, imm); }
static inline void jb_shl_ri(JitBuf *b, int r, uint8_t n) { jb_shift_ri8(b, 1, 4, r, n); }
static inline void jb_sar_ri(JitBuf *b, int r, uint8_t n) { jb_shift_ri8(b, 1, 7, r, n); }
/* the 50-bit integer of a tagged value */
static inline void jb_untag(JitBuf *b, int r) { jb_shl_ri(b, r, 14); jb_sar_ri(b, r, 14); }
static inline void jb_mul_ri(JitBuf *b, int r, uint32_t imm) { jb_rr(b, 1, 0x69, r, r); jb_u32(b, imm); }
static inline void jb_ld_objtype(JitBuf *b) { jb_u8(b, 0x0F); jb_u8(b, 0xB6); jb_u8(b, 0x08); }      /* movzx ecx, byte [rax] */
static inline void jb_tag_rax(JitBuf *b) { jb_mov_imm64(b, JR_RDX, VM_TAG_INT_BASE); jb_or_rr(b, JR_RAX, JR_RDX); }
static inline void jb_zero_rax(JitBuf *b) { jb_zero32(b, JR_RAX); }
static inline void jb_setcc_rax(JitBuf *b, uint8_t cc) {
    jb_u8(b, 0x0F); jb_u8(b, (uint8_t)(cc + 0x10)); jb_u8(b, 0xC0);   /* setcc al */
    jb_u8(b, 0x0F); jb_u8(b, 0xB6); jb_u8(b, 0xC0);                   /* movzx eax, al */
}
/* rax = (greater) - (less), after a compare */
static inline void jb_set_cmp3_rax(JitBuf *b) {
    jb_u8(b, 0x0F); jb_u8(b, 0x9F); jb_u8(b, 0xC0);                   /* setg al */
    jb_u8(b, 0x0F); jb_u8(b, 0x9C); jb_u8(b, 0xC1);                   /* setl cl */
    jb_u8(b, 0x28); jb_u8(b, 0xC8);                                   /* sub al, cl */
    jb_u8(b, 0x48); jb_u8(b, 0x0F); jb_u8(b, 0xBE); jb_u8(b, 0xC0);   /* movsx rax, al */
}
/* rax *= rdx; gives the jump taken when the product does not fit 64 bits */
static inline uint32_t jb_mul_rax_rdx(JitBuf *b) {
    jb_rex(b, 1, JR_RAX, 0, JR_RDX); jb_u8(b, 0x0F); jb_u8(b, 0xAF); jb_u8(b, 0xC2);
    return jb_jcc(b, JC_O);
}
/* rdx = rax % rcx (the sign of rax); rcx is not 0 */
static inline void jb_rem_rdx(JitBuf *b) { jb_u8(b, 0x48); jb_u8(b, 0x99); jb_rr(b, 1, 0xF7, 7, JR_RCX); }   /* cqo; idiv rcx */
/* Jump when rax is neither a heap pointer nor undef */
static inline uint32_t jb_j_tagged(JitBuf *b) {
    jb_mov_rr(b, JR_RCX, JR_RAX);
    jb_shift_ri8(b, 1, 5, JR_RCX, 50); /* shr rcx, 50 */
    return jb_jcc(b, JC_NE);
}
static inline void jb_jmp_back(JitBuf *b, uint32_t target) { jb_patch_to(b, jb_jmp(b), target); }
static inline void jb_cmp_rc(JitBuf *b, int v) { jb_cmp_ri(b, JR_RAX, v); }        /* an int a C function returned */
static inline void jb_call_rax(JitBuf *b) { jb_u8(b, 0xFF); jb_u8(b, 0xD0); }
/* call this code's own entry (offset 0) */
static inline void jb_call_start(JitBuf *b) { jb_u8(b, 0xE8); jb_u32(b, (uint32_t)(-(int32_t)(b->len + 4))); }
static inline void jb_enter(JitBuf *b) { jb_push(b, JR_RBP); }
static inline void jb_leave(JitBuf *b) { jb_pop(b, JR_RBP); }
static inline void jb_leave_ret(JitBuf *b) { jb_pop(b, JR_RBP); jb_u8(b, 0xC3); }
static inline void jb_save_rax(JitBuf *b) { jb_push(b, JR_RAX); }
static inline void jb_restore_rax(JitBuf *b) { jb_pop(b, JR_RAX); }

static void jb_reload_all(JitBuf *b);
static inline void jb_reload_keep_rax(JitBuf *b) { jb_push(b, JR_RAX); jb_reload_all(b); jb_pop(b, JR_RAX); }
static inline void jb_reload_rax_from_r8(JitBuf *b) { jb_push(b, JR_R8); jb_reload_all(b); jb_pop(b, JR_RAX); }

/* Emit VM_IS_INT(reg): fails (jumps to rel32) if reg < VM_TAG_INT_BASE */
static uint32_t jb_j_not_int(JitBuf *b, int reg) {
    jb_mov_rr(b, JR_RCX, reg);
    jb_sar_ri(b, JR_RCX, 50); /* sar rcx, 50 */
    jb_cmp_ri(b, JR_RCX, -1);     /* cmp rcx, -1 */
    return jb_jcc(b, JC_NE); /* jne slow */
}

/* Emit VM_BOTH_INT(rA, rB): jumps if !(both are tagged int) */
static uint32_t jb_j_not_both_int(JitBuf *b, int rA, int rB) {
    jb_mov_rr(b, JR_RCX, rA);
    jb_and_rr(b, JR_RCX, rB);     /* and rcx, rB */
    jb_sar_ri(b, JR_RCX, 50); /* sar rcx, 50 */
    jb_cmp_ri(b, JR_RCX, -1);     /* cmp rcx, -1 */
    return jb_jcc(b, JC_NE); /* jne slow */
}

/* int trampoline(VM *vm, void *entry, int is_entry0) */
static void jb_build_trampoline(JitBuf *b) {
    /* rdi = vm, rsi = entry, edx = is_entry0 */
    jb_push(b, JR_RBX);
    jb_push(b, JR_RBP);
    jb_push(b, JR_R12);
    jb_push(b, JR_R13);
    jb_push(b, JR_R14);
    jb_push(b, JR_R15);
    jb_alu_ri32(b, 5, JR_RSP, 8); /* 16-byte stack alignment */

    jb_mov_rr(b, JR_RBX, JR_RDI);
    jb_reload_all(b);

    /* test edx, edx; jz L_osr */
    jb_rr(b, 0, 0x85, JR_RDX, JR_RDX);
    uint32_t j_osr = jb_jcc(b, JC_E);
    /* call rsi */
    jb_u8(b, 0xFF); jb_u8(b, 0xD6);
    uint32_t j_done = jb_jmp(b);

    jb_patch_to(b, j_osr, (uint32_t)b->len);
    /* call L_osr_stub */
    jb_u8(b, 0xE8);
    uint32_t p_stub = (uint32_t)b->len;
    jb_u32(b, 0);
    uint32_t j_done2 = jb_jmp(b);

    /* L_osr_stub: push rbp; jmp rsi (matches target's `pop rbp; ret`) */
    jb_patch_to(b, p_stub, (uint32_t)b->len);
    jb_push(b, JR_RBP);
    jb_u8(b, 0xFF); jb_u8(b, 0xE6);

    jb_patch_to(b, j_done, (uint32_t)b->len);
    jb_patch_to(b, j_done2, (uint32_t)b->len);
    jb_alu_ri32(b, 0, JR_RSP, 8);
    jb_pop(b, JR_R15);
    jb_pop(b, JR_R14);
    jb_pop(b, JR_R13);
    jb_pop(b, JR_R12);
    jb_pop(b, JR_RBP);
    jb_pop(b, JR_RBX);
    jb_u8(b, 0xC3);
}
