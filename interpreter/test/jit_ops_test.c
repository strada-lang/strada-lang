/* Runs each jb_* operation of the JIT's instruction layer (vm_jit_x64.inc or
 * vm_jit_arm64.inc, whichever this machine uses) on edge values and compares
 * it with the same operation in C. Built and run by t/t_jit_ops.sh. */
#include "../vm.c"
#ifndef VM_JIT
int main(void) { puts("no JIT on this machine"); return 0; }
#else
static long g_checks, g_bad;
static uint64_t g_mem[1200];
static uint8_t *g_page;
#define BASE ((uint8_t *)(g_mem + 600))

/* The generated function gets a in rax and rcx's partner b in rdx; r12 is BASE,
 * r13 a small index. It returns rax in *out through r14. */
static uint64_t run(JitBuf *b, uint64_t (*g)[4]) {
    uint64_t out = 0; (void)g;
    if (b->oom || b->len > 65536) { puts("no buffer"); exit(1); }
    mprotect(g_page, 65536, PROT_READ | PROT_WRITE);
    memcpy(g_page, b->buf, b->len);
    __builtin___clear_cache((char *)g_page, (char *)g_page + b->len);
    mprotect(g_page, 65536, PROT_READ | PROT_EXEC);
    static VM *vm;
    static VMFrame fr[2];
    if (!vm) vm = calloc(1, sizeof(VM));
    vm->frames = fr; vm->frame_count = 1; vm->stack = (VMValue *)&g_mem[0];
    vm->jit_ret_val = 0;
    vm_jit_get_trampoline()(vm, g_page, 1);
    out = vm->jit_ret_val;
    b->len = 0;
    return out;
}
static void begin(JitBuf *b, uint64_t a, uint64_t d) {
    b->len = 0;
    jb_enter(b);
    jb_mov_imm64(b, JR_R12, (uint64_t)(uintptr_t)BASE);
    jb_mov_imm64(b, JR_RAX, a);
    jb_mov_imm64(b, JR_RDX, d);
}
static uint64_t finish(JitBuf *b) {
    jb_st64(b, JR_RAX, JR_RBX, (int32_t)offsetof(VM, jit_ret_val));
    jb_zero_rax(b);
    jb_leave_ret(b);
    return run(b, NULL);
}
static void is(const char *what, uint64_t a, uint64_t d, uint64_t got, uint64_t want) {
    g_checks++;
    if (got == want) return;
    if (g_bad++ < 20) printf("%s a=%llx b=%llx: got %llx, expected %llx\n", what, (unsigned long long)a,
                             (unsigned long long)d, (unsigned long long)got, (unsigned long long)want);
}
/* rax = the condition, by a jump */
static void by_jump(JitBuf *b, uint8_t cc) {
    uint32_t j = jb_jcc(b, cc);
    jb_mov_imm64(b, JR_RAX, 0);
    uint32_t e = jb_jmp(b);
    jb_patch_here(b, j);
    jb_mov_imm64(b, JR_RAX, 1);
    jb_patch_here(b, e);
}
static const uint8_t CC[] = { JC_B, JC_AE, JC_E, JC_NE, JC_S, JC_NS, JC_L, JC_GE, JC_LE, JC_G, JC_O };
static int cond(uint8_t cc, uint64_t a, uint64_t b) {
    int64_t r;
    int o = __builtin_sub_overflow((int64_t)a, (int64_t)b, &r);
    switch (cc) {
    case JC_B: return a < b;   case JC_AE: return a >= b;
    case JC_E: return a == b;  case JC_NE: return a != b;
    case JC_S: return r < 0;   case JC_NS: return r >= 0;
    case JC_L: return (int64_t)a < (int64_t)b;   case JC_GE: return (int64_t)a >= (int64_t)b;
    case JC_LE: return (int64_t)a <= (int64_t)b; case JC_G: return (int64_t)a > (int64_t)b;
    }
    return o;
}
static const uint64_t V[] = { 0, 1, 2, 7, 255, 4095, 4096, 65536, 0x7FFFFFFF, 0x80000000u, 0xFFFFFFFFu, 0x100000000ull,
    0x1FFFFFFFFFFFFull, 0x2000000000000ull, 0x7FFFFFFFFFFFFFFFull, 0x8000000000000000ull, 0xFFFC000000000000ull,
    0xFFFC000000000005ull, 0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFEull, 0xFFFBFFFFFFFFFFFFull, 0xFFFF0000FFFF0000ull, 0x123456789ABCDEFull };
static const int32_t IM[] = { 0, 1, -1, 2, 7, 8, 50, 127, 128, -128, -129, 255, 4095, 4096, 4097, -4095, -4096, -4097, 65535, 65536, 0x123456, -0x123456, 0x1000000, INT32_MAX, INT32_MIN, 0xFFF000 };
static const int32_t DI[] = { 0, 8, -8, 16, 120, 128, -128, -136, 248, 256, -256, -264, 1024, -1024, 4096, -4096, 4, 12, -4, 1, 3, -255, -257, 257 };
/* what jb_cmp_rc compares: arm64 only the int, x86 the register (upper half always 0 there) */
#ifdef VM_JIT_X64
#define RC(a) (a)
#else
#define RC(a) (uint32_t)(a)
#endif
#define N(x) ((int)(sizeof(x) / sizeof((x)[0])))

int main(void) {
    JitBuf jb = {0}, *b = &jb;
    g_page = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (g_page == MAP_FAILED) { puts("mmap failed"); return 1; }
    for (int far = 0; far < 2; far++) {
    b->far = far;
    for (int i = 0; i < N(V); i++) {
        uint64_t a = V[i];
        begin(b, a, 0); is("mov", a, 0, finish(b), a);
        begin(b, 0, 0); jb_mov_imm32(b, JR_RAX, (uint32_t)a); is("mov32", a, 0, finish(b), (uint32_t)a);
        begin(b, a, 0); jb_untag(b, JR_RAX); is("untag", a, 0, finish(b), (uint64_t)((int64_t)(a << 14) >> 14));
        begin(b, a, 0); jb_tag_rax(b); is("tag", a, 0, finish(b), a | VM_TAG_INT_BASE);
        begin(b, a, 0); { uint32_t j = jb_j_tagged(b); jb_mov_imm64(b, JR_RAX, 0); uint32_t e = jb_jmp(b); jb_patch_here(b, j); jb_mov_imm64(b, JR_RAX, 1); jb_patch_here(b, e); }
        is("j_tagged", a, 0, finish(b), (a >> 50) != 0);
        begin(b, a, 0); { uint32_t j = jb_j_not_int(b, JR_RAX); jb_mov_imm64(b, JR_RAX, 0); uint32_t e = jb_jmp(b); jb_patch_here(b, j); jb_mov_imm64(b, JR_RAX, 1); jb_patch_here(b, e); }
        is("j_not_int", a, 0, finish(b), !VM_IS_INT(a));
        static const uint8_t SH[] = { 1, 2, 5, 14, 50, 63 };
        for (int s = 0; s < N(SH); s++) {
            begin(b, a, 0); jb_shl_ri(b, JR_RAX, SH[s]); is("shl", a, SH[s], finish(b), a << SH[s]);
            begin(b, a, 0); jb_sar_ri(b, JR_RAX, SH[s]); is("sar", a, SH[s], finish(b), (uint64_t)((int64_t)a >> SH[s]));
        }
        begin(b, a, 0); jb_tst(b, JR_RAX); by_jump(b, JC_E); is("tst e", a, 0, finish(b), a == 0);
        begin(b, a, 0); jb_tst(b, JR_RAX); by_jump(b, JC_S); is("tst s", a, 0, finish(b), (int64_t)a < 0);
        begin(b, a, 0); jb_tst32(b, JR_RAX); by_jump(b, JC_NE); is("tst32", a, 0, finish(b), (uint32_t)a != 0);
        begin(b, a, 0); jb_cmp_rc(b, 2); by_jump(b, JC_E); is("cmp_rc", a, 2, finish(b), (sizeof(int) == 4 && RC(a) == 2));
        begin(b, a, 0); jb_mov_rr(b, JR_RCX, JR_RAX); jb_mul_ri(b, JR_RCX, 56); jb_mov_rr(b, JR_RAX, JR_RCX); is("mul_ri", a, 56, finish(b), a * 56);
        for (int k = 0; k < N(IM); k++) {
            int32_t im = IM[k]; uint64_t e = (uint64_t)(int64_t)im;
            begin(b, a, 0); jb_add_ri(b, JR_RAX, im); is("add_ri", a, e, finish(b), a + e);
            begin(b, a, 0); jb_sub_ri(b, JR_RAX, im); is("sub_ri", a, e, finish(b), a - e);
            begin(b, a, 0); jb_and_ri(b, JR_RAX, im); is("and_ri", a, e, finish(b), a & e);
            { int64_t t; begin(b, a, 0); jb_add_ri(b, JR_RAX, im); by_jump(b, JC_O); is("add_ri o", a, e, finish(b), __builtin_add_overflow((int64_t)a, (int64_t)e, &t)); }
            { int64_t t; begin(b, a, 0); jb_sub_ri(b, JR_RAX, im); by_jump(b, JC_O); is("sub_ri o", a, e, finish(b), __builtin_sub_overflow((int64_t)a, (int64_t)e, &t)); }
            for (int c = 0; c < N(CC); c++) { begin(b, a, 0); jb_cmp_ri(b, JR_RAX, im); by_jump(b, CC[c]); is("cmp_ri", a, e, finish(b), cond(CC[c], a, e)); }
        }
        for (int k = 0; k < N(V); k++) {
            uint64_t d = V[k];
            begin(b, a, d); jb_add_rr(b, JR_RAX, JR_RDX); is("add", a, d, finish(b), a + d);
            begin(b, a, d); jb_sub_rr(b, JR_RAX, JR_RDX); is("sub", a, d, finish(b), a - d);
            begin(b, a, d); jb_and_rr(b, JR_RAX, JR_RDX); is("and", a, d, finish(b), a & d);
            begin(b, a, d); jb_and32_rr(b, JR_RAX, JR_RDX); is("and32", a, d, finish(b), (uint32_t)(a & d));
            begin(b, a, d); jb_or_rr(b, JR_RAX, JR_RDX); is("or", a, d, finish(b), a | d);
            { int64_t t; begin(b, a, d); jb_add_rr(b, JR_RAX, JR_RDX); by_jump(b, JC_O); is("add o", a, d, finish(b), __builtin_add_overflow((int64_t)a, (int64_t)d, &t)); }
            { int64_t t; int o = __builtin_mul_overflow((int64_t)a, (int64_t)d, &t);
              begin(b, a, d); uint32_t j = jb_mul_rax_rdx(b); uint32_t e = jb_jmp(b); jb_patch_here(b, j); jb_mov_imm64(b, JR_RAX, 77); jb_patch_here(b, e);
              is("mul", a, d, finish(b), o ? 77 : (uint64_t)t); }
            if (d && !(a == 1ull << 63 && d == ~0ull)) { begin(b, a, 0); jb_mov_imm64(b, JR_RCX, d); jb_rem_rdx(b); jb_mov_rr(b, JR_RAX, JR_RDX); is("rem", a, d, finish(b), (uint64_t)((int64_t)a % (int64_t)d)); }
            begin(b, a, d); jb_cmp_rr(b, JR_RAX, JR_RDX); jb_set_cmp3_rax(b); is("cmp3", a, d, finish(b), (uint64_t)(int64_t)(((int64_t)a > (int64_t)d) - ((int64_t)a < (int64_t)d)));
            begin(b, a, d); { uint32_t j = jb_j_not_both_int(b, JR_RAX, JR_RDX); jb_mov_imm64(b, JR_RAX, 0); uint32_t e = jb_jmp(b); jb_patch_here(b, j); jb_mov_imm64(b, JR_RAX, 1); jb_patch_here(b, e); }
            is("j_not_both_int", a, d, finish(b), !VM_BOTH_INT(a, d));
            for (int c = 0; c < N(CC); c++) {
                begin(b, a, d); jb_cmp_rr(b, JR_RAX, JR_RDX); by_jump(b, CC[c]); is("cmp", a, d, finish(b), cond(CC[c], a, d));
                begin(b, a, d); jb_cmp_rr(b, JR_RAX, JR_RDX); jb_setcc_rax(b, CC[c]); is("setcc", a, d, finish(b), cond(CC[c], a, d));
                g_mem[600] = d;
                begin(b, a, 0); jb_cmp64_rm(b, JR_RAX, JR_R12, 0); by_jump(b, CC[c]); is("cmp64_rm", a, d, finish(b), cond(CC[c], a, d));
                begin(b, a, 0); jb_cmp64_mr(b, JR_RAX, JR_R12, 0); by_jump(b, CC[c]); is("cmp64_mr", a, d, finish(b), cond(CC[c], d, a));
            }
            g_mem[600] = d;
            begin(b, a, 0); jb_cmp32_rm(b, JR_RAX, JR_R12, 0); by_jump(b, JC_B); is("cmp32_rm", a, d, finish(b), (uint32_t)a < (uint32_t)d);
            begin(b, a, 0); jb_cmp32_mr(b, JR_RAX, JR_R12, 0); by_jump(b, JC_G); is("cmp32_mr", a, d, finish(b), (int32_t)d > (int32_t)a);
        }
        for (int k = 0; k < N(DI); k++) {
            int32_t o = DI[k]; uint8_t *p = BASE + o; uint64_t w = a ^ 0x5A5A, m; uint32_t m4; uint16_t m2; int32_t s4;
            #define PUT() memset(g_mem, 0x11, sizeof(g_mem)); memcpy(p, &w, 8)
            PUT(); memcpy(&m4, p, 4); memcpy(&s4, p, 4); memcpy(&m2, p, 2);
            begin(b, 0, 0); jb_ld64(b, JR_RAX, JR_R12, o); is("ld64", w, o, finish(b), w);
            begin(b, 0, 0); jb_ld32(b, JR_RAX, JR_R12, o); is("ld32", w, o, finish(b), m4);
            begin(b, 0, 0); jb_lds32(b, JR_RAX, JR_R12, o); is("lds32", w, o, finish(b), (uint64_t)(int64_t)s4);
            begin(b, 0, 0); jb_lds32_far(b, JR_RAX, JR_R12, o); is("lds32_far", w, o, finish(b), (uint64_t)(int64_t)s4);
            begin(b, 0, 0); jb_ld8(b, JR_RAX, JR_R12, o); is("ld8", w, o, finish(b) & 255, p[0]);
            begin(b, 0, 0); jb_lea64(b, JR_RAX, JR_R12, o); is("lea64", w, o, finish(b), (uint64_t)(uintptr_t)p);
            begin(b, a, 0); jb_add64_rm(b, JR_RAX, JR_R12, o); is("add64_rm", a, o, finish(b), a + w);
            begin(b, 0, 0); jb_mov_imm64(b, JR_R13, 3); jb_ldx64(b, JR_RAX, JR_R12, JR_R13, o - 24); is("ldx64", w, o, finish(b), w);
            begin(b, 0, 0); jb_mov_imm64(b, JR_R13, 3); jb_leax64(b, JR_RAX, JR_R12, JR_R13, o); is("leax64", w, o, finish(b), (uint64_t)(uintptr_t)p + 24);
            #define STORE(name, code, size, val) do { PUT(); uint64_t v_ = (uint64_t)(val); begin(b, a, 0); code; (void)finish(b); m = w; memcpy(&m, &v_, size); \
                uint64_t got_; memcpy(&got_, p, 8); is(name, a, (uint64_t)(int64_t)o, got_, m); is(name " (next byte)", a, 0, p[8] + 256 * p[-1], 0x1111); } while (0)
            STORE("st64", jb_st64(b, JR_RAX, JR_R12, o), 8, a);
            STORE("st32", jb_st32(b, JR_RAX, JR_R12, o), 4, a);
            STORE("st8", jb_st8(b, JR_RAX, JR_R12, o), 1, a);
            STORE("st64i", jb_st64i(b, JR_R12, o, -5), 8, (int64_t)-5);
            STORE("st64i 0", jb_st64i(b, JR_R12, o, 0), 8, 0);
            STORE("st32i", jb_st32i(b, JR_R12, o, 0x80000001u), 4, 0x80000001u);
            STORE("st8i", jb_st8i(b, JR_R12, o, 200), 1, 200);
            STORE("stx64", (jb_mov_imm64(b, JR_R13, 3), jb_stx64(b, JR_RAX, JR_R12, JR_R13, o - 24)), 8, a);
            STORE("inc64", jb_inc64(b, JR_R12, o), 8, w + 1);
            STORE("dec64", jb_dec64(b, JR_R12, o), 8, w - 1);
            STORE("inc32", jb_inc32(b, JR_R12, o), 4, m4 + 1);
            if ((o & 7) == 0) STORE("stx64_zero", (jb_mov_imm64(b, JR_R13, (uint64_t)(int64_t)(o / 8)), jb_stx64_zero(b, JR_R12, JR_R13)), 8, 0);
            PUT();
            static const int8_t I8[] = { 0, 1, 2, -1, 100, -128 };
            for (int q = 0; q < N(I8); q++) for (int c = 0; c < 10; c++) {
                int8_t im = I8[q];
                begin(b, 0, 0); jb_cmp64i(b, JR_R12, o, im); by_jump(b, CC[c]); is("cmp64i", w, (uint64_t)(int64_t)im, finish(b), cond(CC[c], w, (uint64_t)(int64_t)im));
                uint64_t hi = (uint64_t)m4 << 32, hj = (uint64_t)(uint32_t)(int32_t)im << 32;
                begin(b, 0, 0); jb_cmp32i(b, JR_R12, o, im); by_jump(b, CC[c]); is("cmp32i", w, (uint64_t)(int64_t)im, finish(b), cond(CC[c], hi, hj));
            }
            begin(b, 0, 0); jb_cmp32w(b, JR_R12, o, m4); by_jump(b, JC_E); is("cmp32w =", w, o, finish(b), 1);
            begin(b, 0, 0); jb_cmp32w(b, JR_R12, o, 0x12345678); by_jump(b, JC_AE); is("cmp32w", w, o, finish(b), m4 >= 0x12345678);
            begin(b, 0, 0); jb_cmp16i(b, JR_R12, o, m2); by_jump(b, JC_E); is("cmp16i =", w, o, finish(b), 1);
            begin(b, 0, 0); jb_cmp16i(b, JR_R12, o, 0x1234); by_jump(b, JC_E); is("cmp16i", w, o, finish(b), m2 == 0x1234);
            begin(b, 0, 0); jb_cmp8i(b, JR_R12, o, p[0]); by_jump(b, JC_E); is("cmp8i =", w, o, finish(b), 1);
            begin(b, 0, 0); jb_cmp8i(b, JR_R12, o, 2); by_jump(b, JC_NE); is("cmp8i", w, o, finish(b), p[0] != 2);
            begin(b, 0, 0); jb_cmp8i_acq(b, JR_R12, o, 2); by_jump(b, JC_AE); is("cmp8i_acq", w, o, finish(b), p[0] >= 2);
            static const uint32_t TI[] = { 1, 2, 4, 3, 5, 0x80, 0xFF };
            for (int q = 0; q < N(TI); q++) {
                begin(b, 0, 0); jb_tst8i(b, JR_R12, o, (uint8_t)TI[q]); by_jump(b, JC_E); is("tst8i", w, TI[q], finish(b), (p[0] & TI[q]) == 0);
                begin(b, 0, 0); jb_tst32i(b, JR_R12, o, TI[q] << 9); by_jump(b, JC_NE); is("tst32i", w, TI[q], finish(b), (m4 & (TI[q] << 9)) != 0);
            }
        }
    }
    /* a value saved on the machine stack; a loop with a jump back */
    begin(b, 41, 0); jb_save_rax(b); jb_mov_imm64(b, JR_RAX, 5); jb_restore_rax(b); is("save", 41, 0, finish(b), 41);
    begin(b, 0, 10); { uint32_t top = (uint32_t)b->len; jb_add_ri(b, JR_RAX, 3); jb_sub_ri(b, JR_RDX, 1); jb_cmp_ri(b, JR_RDX, 0); uint32_t j = jb_jcc(b, JC_E); jb_jmp_back(b, top); jb_patch_here(b, j); }
    is("loop", 0, 10, finish(b), 30);
    }
    printf("%ld checks, %ld wrong\n", g_checks, g_bad);
    return g_bad != 0;
}
#endif
