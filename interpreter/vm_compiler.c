/* vm_compiler.c — Compile Strada AST to bytecode for the VM.
 * Full language support: closures, try/catch, OOP, regex, I/O, etc. */

#include "vm_compiler.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <math.h>
#include <limits.h>
#include <stddef.h>

/* AST node type constants */
#define NI_PROGRAM       1
#define NI_FUNC          2
#define NI_PARAM         3
#define NI_BLOCK         4
#define NI_VAR_DECL      5
#define NI_IF_STMT       6
#define NI_WHILE_STMT    7
#define NI_FOR_STMT      8
#define NI_RETURN_STMT   9
#define NI_EXPR_STMT     10
#define NI_BINARY_OP     11
#define NI_UNARY_OP      12
#define NI_CALL          13
#define NI_VARIABLE      14
#define NI_INT_LITERAL   15
#define NI_NUM_LITERAL   16
#define NI_STR_LITERAL   17
#define NI_ASSIGN        18
#define NI_SUBSCRIPT     19
#define NI_HASH_ACCESS   20
#define NI_REF           21
#define NI_DEREF_HASH    22
#define NI_DEREF_ARRAY   23
#define NI_DEREF_SCALAR  24
#define NI_ANON_HASH     25
#define NI_ANON_ARRAY    26
#define NI_FIELD_ACCESS  30
#define NI_FUNC_REF      31
#define NI_METHOD_CALL   32
#define NI_DUNDER_PACKAGE 33
#define NI_REGEX_MATCH   34
#define NI_REGEX_SUBST   35
#define NI_DUNDER_FILE   36
#define NI_DUNDER_LINE   37
#define NI_LAST          100
#define NI_NEXT          101
#define NI_UNDEF         102
#define NI_MAP           103
#define NI_SORT          104
#define NI_GREP          105
#define NI_TRY_CATCH     106
#define NI_THROW         107
#define NI_LABEL         108
#define NI_GOTO          109
#define NI_FOREACH_STMT  110
#define NI_ANON_FUNC     111
#define NI_CLOSURE_CALL  112
#define NI_TERNARY       113
#define NI_C_TEMP        139   /* the value of a `lg_name` ?: (ast_logic_to_tern) */
#define NI_SWITCH        114
#define NI_SUPER_CALL    116
#define NI_INCREMENT     117
#define NI_ENUM_DECL     118
#define NI_C_BLOCK       119
#define NI_SPREAD        120
#define NI_CATCH_CLAUSE  121
#define NI_ASYNC_FUNC    122
#define NI_AWAIT         123
#define NI_READLINE      124
#define NI_DESTRUCTURE   125
#define NI_DO_WHILE_STMT 126
#define NI_CONST_DECL    127
#define NI_BEGIN_BLOCK   128
#define NI_END_BLOCK     129
#define NI_ARRAY_SLICE   130
#define NI_HASH_SLICE    131
#define NI_OUR_DECL      132
#define NI_RANGE         115
#define NI_REDO          133
#define NI_TR            134
#define NI_LOCAL_DECL    135
#define NI_CAPTURE_VAR   136
#define NI_DYN_METHOD_CALL 137
#define NI_DO_EXPR       138

/* Internal op codes for the VM compiler */
enum {
    OP_AST_ADD = 1, OP_AST_SUB, OP_AST_MUL, OP_AST_DIV, OP_AST_MOD,
    OP_AST_POW = 6,
    OP_AST_CONCAT = 7,
    OP_AST_REPEAT = 8,
    OP_AST_NUM_EQ = 10, OP_AST_NUM_NE, OP_AST_NUM_LT, OP_AST_NUM_GT,
    OP_AST_NUM_LE, OP_AST_NUM_GE,
    OP_AST_STR_EQ = 20, OP_AST_STR_NE, OP_AST_STR_LT, OP_AST_STR_GT, OP_AST_STR_LE, OP_AST_STR_GE,
    OP_AST_LOG_AND = 30, OP_AST_LOG_OR, OP_AST_DEFOR,
    OP_AST_SPACESHIP = 40, OP_AST_STR_CMP = 41,
    OP_AST_BIT_AND = 50, OP_AST_BIT_OR, OP_AST_BIT_XOR, OP_AST_BIT_SHL, OP_AST_BIT_SHR,
};

/* ===== AST helpers ===== */

static StradaValue *ast_deref(StradaValue *v) {
    while (v && !STRADA_IS_TAGGED_INT(v) && v->type == STRADA_REF && !strada_is_slot_ref(v) && v->value.rv) {
        v = v->value.rv;
    }
    return v;
}

static StradaValue *ast_get(StradaValue *node, const char *key) {
    StradaValue *n = ast_deref(node);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return NULL;
    return strada_hash_get(n->value.hv, key);
}

static int64_t ast_int(StradaValue *node, const char *key) {
    StradaValue *v = ast_get(node, key);
    if (v && !STRADA_IS_TAGGED_INT(v) && v->type == STRADA_STR && v->value.pv) {
        const char *p = v->value.pv;
        int neg = 0;
        if (*p == '-') { neg = 1; p++; }
        else if (*p == '+') { p++; }
        uint64_t uv = 0;
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            uv = strtoull(p + 2, NULL, 16);
        } else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B')) {
            uv = strtoull(p + 2, NULL, 2);
        } else if (p[0] == '0' && (p[1] == 'o' || p[1] == 'O')) {
            uv = strtoull(p + 2, NULL, 8);
        } else {
            uv = strtoull(p, NULL, 10);
        }
        return neg ? (int64_t)(0ULL - uv) : (int64_t)uv;
    }
    return strada_to_int(v);
}

static const char *ast_str(StradaValue *node, const char *key) {
    StradaValue *v = ast_get(node, key);
    if (!v || STRADA_IS_TAGGED_INT(v) || v->type != STRADA_STR) return "";
    return v->value.pv ? v->value.pv : "";
}

static const char *ast_str_len(StradaValue *node, const char *key, size_t *out_len) {
    StradaValue *v = ast_get(node, key);
    if (!v || STRADA_IS_TAGGED_INT(v) || v->type != STRADA_STR || !v->value.pv) {
        if (out_len) *out_len = 0;
        return "";
    }
    size_t bl = STRADA_STR_BYTELEN(v);
    if (bl == 0 && v->value.pv[0] != '\0') bl = strlen(v->value.pv);
    if (out_len) *out_len = bl;
    return v->value.pv;
}

static StradaValue *ast_arr_get(StradaValue *arr, int idx) {
    StradaValue *a = ast_deref(arr);
    if (!a || STRADA_IS_TAGGED_INT(a) || a->type != STRADA_ARRAY) return NULL;
    return strada_array_get(a->value.av, idx);
}

static int ast_op_code(StradaValue *node) {
    StradaValue *v = ast_get(node, "op");
    if (!v) return -1;
    if (!STRADA_IS_TAGGED_INT(v) && v->type == STRADA_STR && v->value.pv) {
        const char *s = v->value.pv;
        if (s[0] == '+' && s[1] == '\0') return OP_AST_ADD;
        if (s[0] == '-' && s[1] == '\0') return OP_AST_SUB;
        if (s[0] == '*' && s[1] == '\0') return OP_AST_MUL;
        if (s[0] == '/' && s[1] == '\0') return OP_AST_DIV;
        if (s[0] == '%' && s[1] == '\0') return OP_AST_MOD;
        if (s[0] == '.' && s[1] == '\0') return OP_AST_CONCAT;
        if (s[0] == 'x' && s[1] == '\0') return OP_AST_REPEAT;
        if (strcmp(s, "**") == 0) return OP_AST_POW;
        if (strcmp(s, "==") == 0) return OP_AST_NUM_EQ;
        if (strcmp(s, "!=") == 0) return OP_AST_NUM_NE;
        if (s[0] == '<' && s[1] == '\0') return OP_AST_NUM_LT;
        if (s[0] == '>' && s[1] == '\0') return OP_AST_NUM_GT;
        if (strcmp(s, "<=") == 0) return OP_AST_NUM_LE;
        if (strcmp(s, ">=") == 0) return OP_AST_NUM_GE;
        if (strcmp(s, "&&") == 0) return OP_AST_LOG_AND;
        if (strcmp(s, "||") == 0) return OP_AST_LOG_OR;
        if (strcmp(s, "//") == 0) return OP_AST_DEFOR;
        if (strcmp(s, "eq") == 0) return OP_AST_STR_EQ;
        if (strcmp(s, "ne") == 0) return OP_AST_STR_NE;
        if (strcmp(s, "lt") == 0) return OP_AST_STR_LT;
        if (strcmp(s, "gt") == 0) return OP_AST_STR_GT;
        if (strcmp(s, "le") == 0) return OP_AST_STR_LE;
        if (strcmp(s, "ge") == 0) return OP_AST_STR_GE;
        if (strcmp(s, "<=>") == 0) return OP_AST_SPACESHIP;
        if (strcmp(s, "cmp") == 0) return OP_AST_STR_CMP;
        if (s[0] == '&' && s[1] == '\0') return OP_AST_BIT_AND;
        if (s[0] == '|' && s[1] == '\0') return OP_AST_BIT_OR;
        if (s[0] == '^' && s[1] == '\0') return OP_AST_BIT_XOR;
        if (strcmp(s, "<<") == 0) return OP_AST_BIT_SHL;
        if (strcmp(s, ">>") == 0) return OP_AST_BIT_SHR;
        /* Don't print error for unsupported ops — just return -1 */
        return -1;
    }
    return (int)strada_to_int(v);
}

/* ===== Compiler context ===== */

/* Loop context for last/next/redo */
typedef struct LoopCtx {
    int tk_base;              /* CompCtx.tk_n where the loop starts */
    size_t *break_patches;
    int break_count;
    int break_cap;
    size_t *next_patches;
    int next_count;
    int next_cap;
    size_t continue_target;     /* address to jump to for 'next' (set after body) */
    size_t redo_target;         /* address to jump to for 'redo' (body start, after condition) */
    const char *label;          /* label name or NULL */
    int local_restore_depth;
    int break_local_count;
    int next_local_count;
    int redo_local_count;
    struct LoopCtx *parent;
    /* foreach over an array whose variable the body writes: where a store
     * into the element goes (al_sync) */
    const char *fe_name;
    int fe_arr, fe_idx, fe_slot, fe_cap;
    int fe_org;          /* slot of the value the variable was given, or -1 */
    int fe_gen;          /* slot of the array's stamp then (BUILTIN_CONT_STAMP), or -1 */
    const char *fe_gkey;
} LoopCtx;

static void loop_add_break_patch(LoopCtx *lc, size_t off) {
    if (lc->break_count >= lc->break_cap) {
        lc->break_cap = lc->break_cap > 0 ? lc->break_cap * 2 : 16;
        lc->break_patches = realloc(lc->break_patches, (size_t)lc->break_cap * sizeof(size_t));
    }
    lc->break_patches[lc->break_count++] = off;
}

static void loop_add_next_patch(LoopCtx *lc, size_t off) {
    if (lc->next_count >= lc->next_cap) {
        lc->next_cap = lc->next_cap > 0 ? lc->next_cap * 2 : 16;
        lc->next_patches = realloc(lc->next_patches, (size_t)lc->next_cap * sizeof(size_t));
    }
    lc->next_patches[lc->next_count++] = off;
}

static void loop_free_patches(LoopCtx *lc) {
    free(lc->break_patches);
    free(lc->next_patches);
    lc->break_patches = NULL;
    lc->next_patches = NULL;
    lc->break_count = lc->break_cap = 0;
    lc->next_count = lc->next_cap = 0;
}

/* Capture tracking for closures */
typedef struct {
    char *name;
    char sigil;
    int outer_slot;   /* slot in enclosing function */
    uint8_t var_type; /* 0 = untyped, 1 = TYPE_INT, 2 = TYPE_NUM */
} CaptureInfo;

/* 1 when strada-interp runs a whole program file (Main.strada's
 * run_vm_program). */
int g_vm_whole_program = 0;
/* The compiled backend's static call checks (too few arguments to a builtin,
 * too many to a function): on for a program file, and in eval and the REPL
 * for the code of this input. The functions of earlier inputs are compiled
 * again with every input and stand before the function
 * __strada_eval_top_start__; they are not checked, because a later input may
 * redefine what they call. */
int g_vm_eval_checks = 0;      /* set by eval_string_vm_ex */
static int g_vm_check_calls = 0;
#include "vm_builtin_min_args.inc"
#include "vm_unknown_builtins.inc"
#include "vm_const_builtins.inc"
/* the program's functions, for try_inline_ctor */
static StradaValue *g_vm_ast_funcs = NULL;
static int g_vm_ast_func_count = 0;
static int g_vm_ctor_inline_off = 0;

/* set per program by vm_compile_program (vm_ast_uses_introspect) */
static int g_vm_no_tail_calls = 0;   /* 1 none, 2 only a function calling itself */

/* Global name tracking for our variables */
static char **g_our_vars = NULL;
static int g_our_count = 0;
static int g_our_cap = 0;

static void register_our_var(const char *name) {
    if (!name) return;
    for (int i = 0; i < g_our_count; i++)
        if (strcmp(g_our_vars[i], name) == 0) return;
    if (g_our_count >= g_our_cap) {
        int ncap = g_our_cap ? g_our_cap * 2 : 256;
        g_our_vars = realloc(g_our_vars, (size_t)ncap * sizeof(char *));
        g_our_cap = ncap;
    }
    g_our_vars[g_our_count++] = strdup(name);
}

static const char *find_our_var_ptr(const char *name) {
    if (!name || !name[0]) return NULL;
    for (int i = 0; i < g_our_count; i++)
        if (strcmp(g_our_vars[i], name) == 0) return g_our_vars[i];
    return NULL;
}

/* const declarations: parsed references are plain $NAME variables, and the
 * decls land in the program's globals list (compiled in __globals_init), so
 * they behave exactly like our-globals — registered here, stored/loaded via
 * OP_STORE_GLOBAL/OP_LOAD_GLOBAL. */
static char **g_const_vars = NULL;
static int g_const_count = 0;
static int g_const_cap = 0;

static void register_const_var(const char *name) {
    if (!name) return;
    for (int i = 0; i < g_const_count; i++)
        if (strcmp(g_const_vars[i], name) == 0) return;
    if (g_const_count >= g_const_cap) {
        int ncap = g_const_cap ? g_const_cap * 2 : 256;
        g_const_vars = realloc(g_const_vars, (size_t)ncap * sizeof(char *));
        g_const_cap = ncap;
    }
    g_const_vars[g_const_count++] = strdup(name);
}

static const char *find_const_var_ptr(const char *name) {
    if (!name || !name[0]) return NULL;
    for (int i = 0; i < g_const_count; i++)
        if (strcmp(g_const_vars[i], name) == 0) return g_const_vars[i];
    return NULL;
}

typedef struct {
    char *name;
    int64_t val;
} VMEnumEntry;

static VMEnumEntry *g_enums = NULL;
static int g_enum_count = 0;
static int g_enum_cap = 0;
static char *g_source_file = NULL;

static void register_enum_val(const char *name, int64_t val) {
    if (!name || !name[0]) return;
    for (int i = 0; i < g_enum_count; i++) {
        if (strcmp(g_enums[i].name, name) == 0) {
            g_enums[i].val = val;
            return;
        }
    }
    if (g_enum_count >= g_enum_cap) {
        int ncap = g_enum_cap > 0 ? g_enum_cap * 2 : 64;
        VMEnumEntry *ne = realloc(g_enums, (size_t)ncap * sizeof(VMEnumEntry));
        if (!ne) return;
        g_enums = ne;
        g_enum_cap = ncap;
    }
    g_enums[g_enum_count].name = strdup(name);
    g_enums[g_enum_count].val = val;
    g_enum_count++;
}

static int find_enum_val(const char *name, int64_t *out_val) {
    if (!name || !name[0]) return 0;
    for (int i = 0; i < g_enum_count; i++) {
        if (strcmp(g_enums[i].name, name) == 0) {
            *out_val = g_enums[i].val;
            return 1;
        }
    }
    return 0;
}

typedef struct {
    char *bare_name;
    char *pkg;          /* package that defines it */
    int func_idx;
} VMPkgFuncAlias;

static VMPkgFuncAlias *g_pkg_aliases = NULL;
static int g_pkg_alias_count = 0;
static int g_pkg_alias_cap = 0;

static void reset_pkg_func_aliases(void) {
    for (int i = 0; i < g_pkg_alias_count; i++) {
        free(g_pkg_aliases[i].bare_name);
        free(g_pkg_aliases[i].pkg);
    }
    free(g_pkg_aliases);
    g_pkg_aliases = NULL;
    g_pkg_alias_count = 0;
    g_pkg_alias_cap = 0;
}

static void register_pkg_func_alias(const char *bare_name, const char *pkg, int func_idx) {
    if (!bare_name || !bare_name[0] || func_idx < 0) return;
    for (int i = 0; i < g_pkg_alias_count; i++) {
        if (strcmp(g_pkg_aliases[i].bare_name, bare_name) == 0) return;
    }
    if (g_pkg_alias_count >= g_pkg_alias_cap) {
        g_pkg_alias_cap = g_pkg_alias_cap ? g_pkg_alias_cap * 2 : 32;
        g_pkg_aliases = realloc(g_pkg_aliases, (size_t)g_pkg_alias_cap * sizeof(VMPkgFuncAlias));
    }
    g_pkg_aliases[g_pkg_alias_count].bare_name = strdup(bare_name);
    g_pkg_aliases[g_pkg_alias_count].pkg = strdup(pkg ? pkg : "");
    g_pkg_aliases[g_pkg_alias_count].func_idx = func_idx;
    g_pkg_alias_count++;
}

/* An unqualified name defined by some package. Code whose package is
 * known only reaches its own package's functions (compiled Semantic:
 * "undefined function" for another package's); code compiled without a
 * package context (global initializers) keeps the any-package match. */
static int find_pkg_func_alias(const char *name, const char *cur_pkg) {
    if (!name || !name[0]) return -1;
    for (int i = 0; i < g_pkg_alias_count; i++) {
        if (strcmp(g_pkg_aliases[i].bare_name, name) == 0) {
            if (cur_pkg && cur_pkg[0] && strcmp(cur_pkg, g_pkg_aliases[i].pkg) != 0) continue;
            return g_pkg_aliases[i].func_idx;
        }
    }
    return -1;
}

/* `use Module qw(name)`: program "qw_imports" maps "<pkg>::name" to the
 * qualified target (as Semantic resolves it) */
static StradaValue *g_qw_imports = NULL;

/* File-level `my` declarations are lexical (Perl, compiled Semantic): a
 * name declared again later (another package in the same file) is a new
 * variable, registered as NAME__shadowN, and a function sees the nearest
 * declaration before it in its own file. */
typedef struct {
    char *name;      /* declared name */
    char *key;       /* registry key (name, or name__shadowN) */
    char *file;      /* "" for the main file, else the module file */
    char *pkg;       /* package it was declared in */
    char sigil;
    int is_const;
    int line;
    int tpos;   /* token index in its file */
} VMFileMyDecl;
static VMFileMyDecl *g_file_my = NULL;
static int g_file_my_count = 0;
static StradaValue *g_cur_func_node = NULL;

static const char *vm_node_file_key(StradaValue *n) {
    if (!n || STRADA_IS_TAGGED_INT(n)) return "";
    if ((int)ast_int(n, "from_use") != 1) return "";
    const char *f = ast_str(n, "file");
    return f ? f : "";
}

static void reset_file_my(void) {
    for (int i = 0; i < g_file_my_count; i++) {
        free(g_file_my[i].name); free(g_file_my[i].key); free(g_file_my[i].file); free(g_file_my[i].pkg);
    }
    free(g_file_my);
    g_file_my = NULL;
    g_file_my_count = 0;
    g_cur_func_node = NULL;
}

/* Pkg::CONST: the const NAME declared in package PKG */
static const char *file_const_pkg_key(const char *name, const char *pkg) {
    for (int i = 0; i < g_file_my_count; i++)
        if (g_file_my[i].is_const && strcmp(g_file_my[i].name, name) == 0 && strcmp(g_file_my[i].pkg, pkg) == 0)
            return g_file_my[i].key;
    return NULL;
}

/* Registry key for a reference to file-level `my` NAME from the function
 * being compiled, or NULL when the name has a single declaration. */
static const char *file_my_lexical_key(const char *name, char sig) {
    int n = 0;
    /* sig 0: the caller does not know it (the scalar, when names of several
     * kinds are declared) */
    for (int i = 0; i < g_file_my_count && sig != '$'; i++) {
        if (strcmp(g_file_my[i].name, name) != 0) continue;
        if (sig == 0) sig = g_file_my[i].sigil;
        else if (sig != g_file_my[i].sigil) sig = '$';
    }
    for (int i = 0; i < g_file_my_count; i++)
        if (g_file_my[i].sigil == sig && strcmp(g_file_my[i].name, name) == 0) n++;
    if (n < 2 || !g_cur_func_node) return NULL;
    const char *fkey = vm_node_file_key(g_cur_func_node);
    int fline = (int)ast_int(g_cur_func_node, "line");
    int fpos = (int)ast_int(g_cur_func_node, "tpos");
    const char *best = NULL;
    const char *first_in_file = NULL;
    int best_line = -1;
    for (int i = 0; i < g_file_my_count; i++) {
        VMFileMyDecl *d = &g_file_my[i];
        if (d->sigil != sig || strcmp(d->name, name) != 0 || strcmp(d->file, fkey) != 0) continue;
        if (!first_in_file) first_in_file = d->key;
        /* by place in the file when known (two on one line), else by line */
        int at = (fpos > 0 && d->tpos > 0) ? d->tpos : d->line;
        int fat = (fpos > 0 && d->tpos > 0) ? fpos : fline;
        if (at < fat && at > best_line) { best_line = at; best = d->key; }
    }
    /* none before the function: the first one in its file (Semantic's
     * file_fallback_node) */
    return best ? best : first_in_file;
}

/* Registry keys of the scalars declared `our int` / `our num` / file-level
 * `my int` / `my num`, and their types (1 int, 2 num) */
static unsigned char *g_int_global_types = NULL;
static char **g_int_globals = NULL;
static int g_int_global_count = 0;
static int global_scalar_type(const char *key) {
    for (int i = 0; i < g_int_global_count; i++) if (strcmp(g_int_globals[i], key) == 0) return g_int_global_types[i];
    return 0;
}
static int is_int_global(const char *key) { return global_scalar_type(key) == 1; }
static void note_typed_global(const char *key, int type) {
    if ((type != 1 && type != 2) || global_scalar_type(key)) return;
    g_int_global_types = realloc(g_int_global_types, (size_t)(g_int_global_count + 1));
    g_int_global_types[g_int_global_count] = (unsigned char)type;
    g_int_globals = realloc(g_int_globals, (size_t)(g_int_global_count + 1) * sizeof(char*));
    g_int_globals[g_int_global_count++] = strdup(key);
}

static void reset_compiler_globals(void) {
    for (int i = 0; i < g_int_global_count; i++) free(g_int_globals[i]);
    free(g_int_globals);
    g_int_globals = NULL;
    free(g_int_global_types);
    g_int_global_types = NULL;
    g_int_global_count = 0;
    g_vm_ast_funcs = NULL;
    g_vm_ast_func_count = 0;
    for (int i = 0; i < g_our_count; i++) {
        free(g_our_vars[i]);
    }
    free(g_our_vars);
    g_our_vars = NULL;
    g_our_count = 0;
    g_our_cap = 0;
    for (int i = 0; i < g_const_count; i++) {
        free(g_const_vars[i]);
    }
    free(g_const_vars);
    g_const_vars = NULL;
    g_const_count = 0;
    g_const_cap = 0;
    for (int i = 0; i < g_enum_count; i++) {
        free(g_enums[i].name);
    }
    free(g_enums);
    g_enums = NULL;
    g_enum_count = 0;
    g_enum_cap = 0;
    free(g_source_file);
    g_source_file = NULL;
    reset_pkg_func_aliases();
    reset_file_my();
}

#define VM_MAX_GOTO_SCOPE 64

typedef struct TryCtx {
    int handlers_active;        /* number of active OP_TRY_BEGIN frames on exc_stack for this try */
    StradaValue *finally_block; /* non-NULL if this try statement has a finally block */
    LoopCtx *enclosing_loop;    /* ctx->loop_ctx when this try was entered */
    int local_restore_depth;    /* ctx->local_restore_count when this try was entered */
    int enclosing_scope_depth;  /* ctx->scope_depth when this try was entered */
    int local_count;            /* ctx->local_count when this try was entered */
    struct TryCtx *parent;
} TryCtx;

typedef struct {
    char *name;
    size_t offset;
    int has_offset;
    int try_handler_depth;
    int local_restore_depth;
    int actual_local_count;
    int has_actual_lc;
    int scope_depth;
    void *scope_path[VM_MAX_GOTO_SCOPE];
} VMLabelDef;

typedef struct {
    char *name;
    size_t patch_off;
} VMGotoPatch;

typedef struct {
    VMChunk *chunk;
    VMProgram *prog;
    char *local_names[256];
    char local_sigils[256];
    uint8_t local_types[256]; /* 0 = untyped, 1 = TYPE_INT, 2 = TYPE_NUM */
    uint8_t local_rawint[256]; /* an `int` parameter: holds the caller's value as passed
                                * (compiled: int params convert at use sites) */
    int local_count;
    int max_local_count;
    int param_locals;         /* the first locals are the parameters */
    int has_non_scalar;
    int may_box_locals;
    const char *local_struct[256]; /* C struct type of a local (borrowed AST string) or NULL */
    size_t tail_call_end;
    size_t ucall_end;         /* code_len right after the last direct user-function call was emitted */
    const char *func_name;
    int is_synth_ctor;        /* compiling a generated constructor (Parser.strada's has/new) */
    int tk_hi;                /* the most tk_n reached inside the innermost open try */
    int tk_n;                 /* hidden locals __tkN holding the temporaries of the open statements */
    int tk_slot[48];
    uint8_t stmt_hid[256];    /* hidden locals (__x) the statement being compiled has used (g_prog_dtor) */
    const char *cur_package;  /* enclosing package for unqualified-call fallback */
    int errors;
    LoopCtx *loop_ctx;
    TryCtx *try_ctx;
    int assign_depth;
    int call_context;
    /* Closure support */
    CaptureInfo captures[64];
    int capture_count;
    int is_sort_cmp;           /* locals 0 and 1 are $a and $b */
    int is_closure;
    /* Parent context for nested functions */
    void *parent_ctx;
    /* Local restore tracking */
    char **local_restores;
    int local_restore_count;
    int local_restore_cap;
    /* Label & goto tracking */
    const char *pending_loop_label;
    VMLabelDef *labels;
    int label_count;
    int label_cap;
    VMGotoPatch *gotos;
    int goto_count;
    int goto_cap;
    void *scope_nodes[VM_MAX_GOTO_SCOPE];
    int scope_saved_lc[VM_MAX_GOTO_SCOPE];
    int scope_depth;
    StradaValue *lr_body;     /* this function's body and parameters (vm_lr_name_shared) */
    StradaValue *lr_params;
    int lr_depth;             /* hidden locals in use by late-read operand lists (vm_late_read) */
    /* `our NAME;` in the open blocks: NAME is the package variable until the
     * block ends, also over a local (hidden: saved is its name) or an
     * enclosing function's variable */
    struct { char *name; char sigil; int slot; char *saved; } our_hide[32];
    int our_hide_n;
} CompCtx;

static inline void ctx_push_scope(CompCtx *ctx, void *scope_node, int saved_lc) {
    if (ctx->scope_depth < VM_MAX_GOTO_SCOPE) {
        ctx->scope_nodes[ctx->scope_depth] = scope_node;
        ctx->scope_saved_lc[ctx->scope_depth] = saved_lc;
        ctx->scope_depth++;
    }
}

static inline void ctx_pop_scope(CompCtx *ctx) {
    if (ctx->scope_depth > 0) {
        ctx->scope_depth--;
    }
}

/* Resolve an `our` or `const` variable name using package qualification (matching compiled C)
 * while still finding unqualified eval-promoted or file-scope globals. Returned pointer stays
 * valid for the entire vm_compile_program() invocation. */
static const char *resolve_global_var_key_plain(CompCtx *ctx, const char *name) {
    if (!name || !name[0]) return NULL;
    /* $_ outside any topicalizer is the program-wide global (Perl; the
     * compiled backend's C global `_`) */
    if (strcmp(name, "_") == 0 || strcmp(name, "main::_") == 0) return "main::_";
    const char *p = NULL;
    if (g_file_my_count > 1 && !strchr(name, ':')) {
        const char *lk = file_my_lexical_key(name, 0);
        if (lk) {
            p = find_our_var_ptr(lk);
            if (!p) p = find_const_var_ptr(lk);
            if (p) return p;
        }
    }
    if (strncmp(name, "main::", 6) == 0) {
        p = find_our_var_ptr(name);
        if (p) return p;
        p = find_our_var_ptr(name + 6);
        if (p) return p;
        return find_const_var_ptr(name + 6);
    }
    if (strchr(name, ':') != NULL) {
        p = find_our_var_ptr(name);
        if (p) return p;
        return find_const_var_ptr(name);
    }
    if (ctx && ctx->cur_package && ctx->cur_package[0] &&
        strcmp(ctx->cur_package, "main") != 0) {
        char qbuf[256];
        snprintf(qbuf, sizeof(qbuf), "%s::%s", ctx->cur_package, name);
        p = find_our_var_ptr(qbuf);
        if (p) return p;
    }
    p = find_our_var_ptr(name);
    if (p) return p;
    return find_const_var_ptr(name);
}

/* `our @x` / `our %x` are registered as "@x" / "Pkg::@x" (like the compiled
 * backend's PKG::@x registry keys), so they never collide with `our $x`.
 * Falls back to the plain name for anything registered without a sigil. */
static const char *resolve_global_var_key_sig(CompCtx *ctx, const char *name, char sigil) {
    if (name && (sigil == '@' || sigil == '%') && g_file_my_count > 1 && !strchr(name, ':')) {
        /* a file-level `my %h` declared in several packages: the nearest
         * declaration (file_my_lexical_key), registered as "%KEY" */
        const char *lk = file_my_lexical_key(name, sigil);
        if (lk) {
            char lkb[300];
            snprintf(lkb, sizeof(lkb), "%c%s", sigil, lk);
            const char *lp = find_our_var_ptr(lkb);
            if (lp) return lp;
        }
    }
    if (name && (sigil == '@' || sigil == '%')) {
        char sbuf[300];
        const char *last = strrchr(name, ':');
        if (last && last > name && last[-1] == ':') {
            snprintf(sbuf, sizeof(sbuf), "%.*s%c%s", (int)(last + 1 - name), name, sigil, last + 1);
        } else {
            snprintf(sbuf, sizeof(sbuf), "%c%s", sigil, name);
        }
        const char *r = resolve_global_var_key_plain(ctx, sbuf);
        if (r) return r;
    }
    return resolve_global_var_key_plain(ctx, name);
}

/* A lookup by bare name (call sites that do not know the sigil): the
 * scalar / const name, else an array or hash of that name. */
static const char *resolve_global_var_key(CompCtx *ctx, const char *name) {
    const char *r = resolve_global_var_key_plain(ctx, name);
    if (r || !name || !name[0]) return r;
    r = resolve_global_var_key_sig(ctx, name, '%');
    return r ? r : resolve_global_var_key_sig(ctx, name, '@');
}

static const char *g_vm_src_file;
static StradaValue *g_vm_prog_ast;       /* the program being compiled (borrowed) */
static int g_vm_cur_line = 0;            /* line of the statement being compiled */
static int g_prog_main_private = 0;      /* a `private func` in package main */
/* "FILE:LINE" of a compile error, "line N" where no file is known (eval) */
static const char *vm_ce_at(int line) {
    static __thread char buf[512];
    if (line <= 0) line = g_vm_cur_line;
    const char *f = (g_vm_whole_program && g_cur_func_node) ? ast_str(g_cur_func_node, "file") : NULL;
    if ((!f || !f[0]) && g_vm_whole_program) f = g_vm_src_file;
    if (f && f[0]) snprintf(buf, sizeof(buf), "%s:%d", f, line);
    else snprintf(buf, sizeof(buf), "line %d", line);
    return buf;
}

static void vm_report_undeclared_var(CompCtx *ctx, StradaValue *node, const char *sigil, const char *name) {
    int line = (int)ast_int(node, "line");
    if (line <= 0) line = g_vm_cur_line;
    if (line > 0) {
        fprintf(stderr, "VM compile error (%s): undeclared variable '%s%s'\n",
                vm_ce_at(line), sigil ? sigil : "$", name ? name : "");
    } else {
        fprintf(stderr, "VM compile error: undeclared variable '%s%s'\n",
                sigil ? sigil : "$", name ? name : "");
    }
    ctx->errors++;
}

static int lookup_enum_for_ctx(CompCtx *ctx, const char *name, int64_t *out_val) {
    if (!name || !name[0]) return 0;
    if (find_enum_val(name, out_val)) return 1;
    if (!strchr(name, ':') && ctx && ctx->cur_package && ctx->cur_package[0] &&
        strcmp(ctx->cur_package, "main") != 0) {
        char qbuf[256];
        snprintf(qbuf, sizeof(qbuf), "%s::%s", ctx->cur_package, name);
        if (find_enum_val(qbuf, out_val)) return 1;
    }
    return 0;
}

static void collect_vm_mro_rec(VMProgram *prog, const char *cls, const char **out, int max, int *n);

/* Does the program define anything in this package (a function, or a class
 * relation)? The rule of Semantic's known_packages. */
static int vm_package_known(VMProgram *prog, const char *pkg) {
    char cp[256];
    size_t n = 0;
    for (const char *p = pkg; *p && n < sizeof(cp) - 2; p++) {
        if (p[0] == ':' && p[1] == ':') { cp[n++] = '_'; p++; }
        else cp[n++] = *p;
    }
    cp[n++] = '_';
    cp[n] = 0;
    size_t pl = strlen(pkg);
    for (size_t i = 0; i < (size_t)prog->func_count; i++) {
        const char *fn = prog->func_names[i];
        if (fn && (strncmp(fn, cp, n) == 0 || (strncmp(fn, pkg, pl) == 0 && fn[pl] == ':'))) return 1;
    }
    StradaValue *inh = ast_get(g_vm_prog_ast, "inherits");
    int nih = (int)ast_int(g_vm_prog_ast, "inherit_count");
    for (int i = 0; i < nih; i++) {
        StradaValue *ih = ast_arr_get(inh, i);
        if (strcmp(ast_str(ih, "child"), pkg) == 0 || strcmp(ast_str(ih, "parent"), pkg) == 0) return 1;
    }
    return 0;
}

static int resolve_func_in_pkg(VMProgram *prog, const char *pkg, const char *name) {
    char pkgname[512];
    snprintf(pkgname, sizeof(pkgname), "%s_%s", pkg, name);
    int fidx = vm_program_find_func(prog, pkgname);
    if (fidx < 0 && strchr(pkg, ':')) {
        char spkg[256];
        size_t pj = 0;
        for (size_t k = 0; pkg[k] && pj < sizeof(spkg) - 1; k++) {
            if (pkg[k] == ':' && pkg[k + 1] == ':') {
                spkg[pj++] = '_';
                k++;
            } else {
                spkg[pj++] = pkg[k];
            }
        }
        spkg[pj] = '\0';
        snprintf(pkgname, sizeof(pkgname), "%s_%s", spkg, name);
        fidx = vm_program_find_func(prog, pkgname);
    }
    if (fidx < 0) {
        snprintf(pkgname, sizeof(pkgname), "%s::%s", pkg, name);
        fidx = vm_program_find_func(prog, pkgname);
    }
    return fidx;
}

/* Builtins that a function of the program replaces, in the package that
 * defines it: another package's close() is not what close($fh) calls. */
static int vm_overridable_builtin(const char *name) {
    static const char *const t[] = { "close", "hex", "oct", "abs", "wantarray", "wanthash", "weaken" };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) if (strcmp(name, t[i]) == 0) return 1;
    return 0;
}

static int resolve_func_idx_for_ctx(CompCtx *ctx, const char *name, char *norm_buf, size_t norm_sz) {
    if (norm_buf && norm_sz > 0) norm_buf[0] = '\0';
    if (!ctx || !ctx->prog || !name || !name[0]) return -1;
    int fidx = vm_program_find_func(ctx->prog, name);
    if (fidx < 0 && !strchr(name, ':') && ctx->cur_package && ctx->cur_package[0] &&
        strcmp(ctx->cur_package, "main") != 0) {
        const char *mro[64];
        int mro_n = 0;
        collect_vm_mro_rec(ctx->prog, ctx->cur_package, mro, 64, &mro_n);
        for (int mi = 0; mi < mro_n && fidx < 0; mi++) {
            fidx = resolve_func_in_pkg(ctx->prog, mro[mi], name);
        }
    }
    if (strchr(name, ':')) {
        char local_norm[256];
        char *dst = norm_buf ? norm_buf : local_norm;
        size_t dsz = norm_buf ? norm_sz : sizeof(local_norm);
        size_t j = 0;
        for (size_t k = 0; name[k] && j < dsz - 1; k++) {
            if (name[k] == ':' && name[k + 1] == ':') {
                dst[j++] = '_';
                k++;
            } else {
                dst[j++] = name[k];
            }
        }
        dst[j] = '\0';
        if (fidx < 0) {
            fidx = vm_program_find_func(ctx->prog, dst);
        }
    }
    if (fidx < 0 && strncmp(name, "main::", 6) == 0) {
        fidx = vm_program_find_func(ctx->prog, name + 6);
    }
    /* `::f()` inside package Pkg::Sub arrives as "Pkg_Sub_f" (the parser
     * builds the C name); functions from `use`d modules are registered as
     * "Pkg::Sub::f" */
    if (fidx < 0 && !strchr(name, ':') && ctx->cur_package && ctx->cur_package[0] &&
        strcmp(ctx->cur_package, "main") != 0) {
        char san[256];
        size_t sj = 0;
        for (size_t k = 0; ctx->cur_package[k] && sj < sizeof(san) - 1; k++) {
            if (ctx->cur_package[k] == ':' && ctx->cur_package[k + 1] == ':') { san[sj++] = '_'; k++; }
            else san[sj++] = ctx->cur_package[k];
        }
        san[sj] = 0;
        if (sj > 0 && strncmp(name, san, sj) == 0 && name[sj] == '_' && name[sj + 1])
            fidx = resolve_func_in_pkg(ctx->prog, ctx->cur_package, name + sj + 1);
    }
    if (fidx < 0 && !strchr(name, ':') && g_qw_imports) {
        char qk[320];
        const char *qp = (ctx->cur_package && ctx->cur_package[0]) ? ctx->cur_package : "main";
        snprintf(qk, sizeof(qk), "%s::%s", qp, name);
        const char *tgt = ast_str(g_qw_imports, qk);
        if (tgt && tgt[0] && strchr(tgt, ':')) fidx = resolve_func_idx_for_ctx(ctx, tgt, NULL, 0);
    }
    if (fidx < 0 && !strchr(name, ':') && !vm_overridable_builtin(name)) {
        fidx = find_pkg_func_alias(name, ctx->cur_package);
    }
    return fidx;
}

static const char *normalize_local_global_key(CompCtx *ctx, const char *name, const char *our_key,
                                              char *buf, size_t bufsz) {
    const char *cand = (our_key && our_key[0]) ? our_key : name;
    if (!cand || !cand[0]) return "";
    const char *res = resolve_global_var_key(ctx, cand);
    if (res) return res;
    /* `local $h{k}` on `our %h` (registered as "%h") / `local $a[i]` */
    res = resolve_global_var_key_sig(ctx, cand, '%');
    if (res) return res;
    res = resolve_global_var_key_sig(ctx, cand, '@');
    if (res) return res;
    if (strncmp(cand, "main::", 6) == 0) return cand + 6;
    if (strchr(cand, ':') == NULL && ctx && ctx->cur_package && ctx->cur_package[0] &&
        strcmp(ctx->cur_package, "main") != 0) {
        snprintf(buf, bufsz, "%s::%s", ctx->cur_package, cand);
        return buf;
    }
    return cand;
}

/* Is there a variable SIGIL NAME outside this function's own locals: one of
 * an enclosing function, or a file-level / `our` variable? Then a local of
 * the same name with another sigil is a different variable. */
static const char *resolve_global_var_key_sig(CompCtx *ctx, const char *name, char sigil);
static int vm_sigil_var_outside(CompCtx *ctx, const char *name, char sigil) {
    if (name[0] == '_') return 0;   /* the compiler's own names; @_ */
    for (int i = 0; i < ctx->capture_count; i++)
        if (ctx->captures[i].sigil == sigil && strcmp(ctx->captures[i].name, name) == 0) return 1;
    for (CompCtx *c = ctx; c->is_closure && c->parent_ctx; ) {
        c = (CompCtx*)c->parent_ctx;
        for (int i = c->local_count - 1; i >= 0; i--)
            if (c->local_sigils[i] == sigil && strcmp(c->local_names[i], name) == 0) return 1;
    }
    const char *key = resolve_global_var_key_sig(ctx, name, sigil);
    if (!key) return 0;
    if (sigil == '$') return strchr(key, '@') == NULL && strchr(key, '%') == NULL;
    return strchr(key, sigil) != NULL;
}

static int ctx_find_local_sigil(CompCtx *ctx, const char *name, char sigil) {
    /* Pass 1: exact sigil match (allows $x, @x, %x to coexist in one scope) */
    if (sigil != 0) {
        for (int i = ctx->local_count - 1; i >= 0; i--) {
            if (ctx->local_sigils[i] == sigil && strcmp(ctx->local_names[i], name) == 0)
                return i;
        }
    }
    /* Pass 2: fallback without sigil (e.g. my array $arr accessed as $arr[0]).
     * $_ never falls back to a no-parens function's @_ (unrelated in Perl). */
    for (int i = ctx->local_count - 1; i >= 0; i--) {
        if (strcmp(ctx->local_names[i], name) == 0) {
            if (sigil == '$' && ctx->local_sigils[i] == '@' && name[0] == '_' && name[1] == 0) continue;
            /* nor @a / %a to a sort block's $a */
            if (ctx->is_sort_cmp && i < 2 && (sigil == '@' || sigil == '%')) continue;
            if (sigil != 0 && sigil != ctx->local_sigils[i] && vm_sigil_var_outside(ctx, name, sigil)) return -1;
            return i;
        }
    }
    return -1;
}

static void emit_post_old(CompCtx *ctx) {
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_POST_OLD);
    vm_chunk_emit(ctx->chunk, 1);
}

static int ctx_find_local(CompCtx *ctx, const char *name) {
    return ctx_find_local_sigil(ctx, name, 0);
}

static int ctx_add_local(CompCtx *ctx, const char *name, char sigil) {
    if (sigil != '$' && sigil != '\0') {
        ctx->has_non_scalar = 1;
    }
    /* local_names[]/local_sigils[] are fixed 256-entry arrays. Without this
     * bound check, a function/scope with >=256 accumulated locals overflowed
     * them (stack buffer overflow when compiling untrusted source). Fail with
     * a clear diagnostic rather than corrupt the compiler's stack. */
    if (ctx->local_count >= (int)(sizeof(ctx->local_names) / sizeof(ctx->local_names[0]))) {
        fprintf(stderr, "VM compile error: too many local variables in one scope (max %d); "
                        "this function is too large for the bytecode VM backend\n",
                (int)(sizeof(ctx->local_names) / sizeof(ctx->local_names[0])));
        ctx->errors++;
        return 255;
    }
    int slot = ctx->local_count;
    if (name[0] == '_' && name[1] == '_') ctx->stmt_hid[slot] = 1;
    if (ctx->local_names[slot]) free(ctx->local_names[slot]);
    ctx->local_names[slot] = strdup(name);
    ctx->local_sigils[slot] = sigil;
    ctx->local_types[slot] = 0;
    ctx->local_rawint[slot] = 0;
    ctx->local_struct[slot] = NULL;
    ctx->local_count++;
    if (ctx->local_count > ctx->max_local_count) ctx->max_local_count = ctx->local_count;
    return slot;
}

static void vm_tk_hold(CompCtx *ctx);
static void vm_tk_release(CompCtx *ctx, int from);
static int ctx_get_or_add_local(CompCtx *ctx, const char *name, char sigil) {
    for (int i = ctx->local_count - 1; i >= 0; i--) {
        if (ctx->local_sigils[i] == sigil && strcmp(ctx->local_names[i], name) == 0) {
            if (name[0] == '_' && name[1] == '_') ctx->stmt_hid[i] = 1;
            return i;
        }
    }
    return ctx_add_local(ctx, name, sigil);
}

static int g_prog_has_overloads;

static int compound_op_to_opcode(const char *op) {
    if (strcmp(op, "+=") == 0)  return OP_ADD;
    if (strcmp(op, "-=") == 0)  return OP_SUB;
    if (strcmp(op, "*=") == 0)  return OP_MUL;
    if (strcmp(op, "/=") == 0)  return OP_DIV;
    if (strcmp(op, "%=") == 0)  return OP_MOD;
    if (strcmp(op, ".=") == 0)  return OP_CONCAT;
    if (strcmp(op, "**=") == 0) return OP_POWER;
    if (strcmp(op, "x=") == 0)  return OP_STR_REPEAT;
    if (strcmp(op, "&=") == 0)  return OP_BIT_AND;
    if (strcmp(op, "|=") == 0)  return OP_BIT_OR;
    if (strcmp(op, "^=") == 0)  return OP_BIT_XOR;
    if (strcmp(op, "<<=") == 0) return OP_BIT_SHL;
    if (strcmp(op, ">>=") == 0) return OP_BIT_SHR;
    return -1;
}

static int is_shortcircuit_assign(const char *op) {
    return strcmp(op, "&&=") == 0 || strcmp(op, "||=") == 0 || strcmp(op, "//=") == 0;
}

static int ctx_find_capture(CompCtx *ctx, const char *name, char sigil) {
    for (int i = 0; i < ctx->capture_count; i++) {
        if (ctx->captures[i].sigil == sigil && strcmp(ctx->captures[i].name, name) == 0) return i;
    }
    return -1;
}

static int ctx_add_capture(CompCtx *ctx, const char *name, char sigil, int outer_slot, uint8_t var_type) {
    /* captures[] is a fixed 64-entry array (and the parallel outer_slots[64]
     * at the call site is indexed by the same count). Without this bound, a
     * closure capturing >=64 distinct enclosing variables overflowed them. */
    if (ctx->capture_count >= (int)(sizeof(ctx->captures) / sizeof(ctx->captures[0]))) {
        fprintf(stderr, "VM compile error: closure captures too many variables (max %d)\n",
                (int)(sizeof(ctx->captures) / sizeof(ctx->captures[0])));
        ctx->errors++;
        return 63;
    }
    int idx = ctx->capture_count;
    ctx->captures[idx].name = strdup(name);
    ctx->captures[idx].sigil = sigil;
    ctx->captures[idx].outer_slot = outer_slot;
    ctx->captures[idx].var_type = var_type;
    ctx->capture_count++;
    return idx;
}

static int ctx_resolve_capture(CompCtx *ctx, const char *name, char sigil) {
    for (int i = ctx->our_hide_n - 1; i >= 0; i--)
        if (ctx->our_hide[i].sigil == sigil && strcmp(ctx->our_hide[i].name, name) == 0) return -1;
    int cap = ctx_find_capture(ctx, name, sigil);
    if (cap >= 0) return cap;
    if (!ctx->is_closure || !ctx->parent_ctx) return -1;
    CompCtx *parent = (CompCtx*)ctx->parent_ctx;
    int parent_slot = ctx_find_local_sigil(parent, name, sigil);
    if (parent_slot >= 0) return ctx_add_capture(ctx, name, sigil, parent_slot, parent->local_types[parent_slot]);
    int pcap = ctx_resolve_capture(parent, name, sigil);
    if (pcap >= 0) return ctx_add_capture(ctx, name, sigil, -1, parent->captures[pcap].var_type);
    return -1;
}

static void emit_push_int(VMChunk *chunk, int64_t val) {
    if (val >= INT8_MIN && val <= INT8_MAX) {
        vm_chunk_emit(chunk, OP_PUSH_I8);
        vm_chunk_emit(chunk, (uint8_t)(int8_t)val);
    } else if (val >= INT32_MIN && val <= INT32_MAX) {
        vm_chunk_emit(chunk, OP_PUSH_I32);
        vm_chunk_emit_u32(chunk, (uint32_t)(int32_t)val);
    } else {
        vm_chunk_emit(chunk, OP_PUSH_INT);
        vm_chunk_emit_i64(chunk, val);
    }
}

static int find_local_var_slot(CompCtx *ctx, StradaValue *node) {
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node) || (int)ast_int(node, "type") != NI_VARIABLE) return -1;
    const char *name = ast_str(node, "name");
    const char *sigil = ast_str(node, "sigil");
    char sc = (sigil && sigil[0]) ? sigil[0] : '$';
    if (sc == '$' && name[0] >= '1' && name[0] <= '9' && name[1] == '\0') return -1;
    return ctx_find_local_sigil(ctx, name, sc);
}


static inline void vm_chunk_set_rawint(VMChunk *c, const uint8_t *flags) {
    int any = 0;
    for (int i = 0; i < 256; i++) if (flags[i]) { any = 1; break; }
    free(c->rawint_slots);
    c->rawint_slots = NULL;
    if (any) {
        c->rawint_slots = malloc(256);
        memcpy(c->rawint_slots, flags, 256);
    }
}
static int infer_expr_scalar_type(StradaValue *node);
/* Statically int-typed (compiled expr_is_int_typed): int literals, `int`
 * variables, and + - * % of int-typed operands. */
static int vm_bit_typed(CompCtx *ctx, StradaValue *n);
static int ctx_expr_is_int(CompCtx *ctx, StradaValue *node) {
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node)) return 0;
    int t = (int)ast_int(node, "type");
    if (t == NI_VARIABLE) {
        int sl = find_local_var_slot(ctx, node);
        return sl >= 0 && sl < 256 && ctx->local_types[sl] == 1;
    }
    if (t == NI_BINARY_OP) {
        int op = ast_op_code(node);
        if (op == OP_AST_ADD || op == OP_AST_SUB || op == OP_AST_MUL || op == OP_AST_MOD)
            return ctx_expr_is_int(ctx, ast_get(node, "left")) && ctx_expr_is_int(ctx, ast_get(node, "right"));
        if (op >= OP_AST_BIT_AND && op <= OP_AST_BIT_SHR) return vm_bit_typed(ctx, node);
    }
    if (t == NI_UNARY_OP && strcmp(ast_str(node, "op"), "~") == 0) return vm_bit_typed(ctx, node);
    return infer_expr_scalar_type(node) == 1;
}

/* Bit operators: signed int64 between operands declared `int`, 64 unsigned
 * bits otherwise (Perl). The rule of bit_typed / bit_op_signed / bit_width in
 * compiler/CodeGen.strada; keep the two in step. */
static int resolve_vm_func_idx(CompCtx *ctx, const char *name);
static int vm_bit_signed(CompCtx *ctx, StradaValue *n);
static int vm_progname_assign(CompCtx *ctx, StradaValue *node);
static const char *resolve_global_var_key_sig(CompCtx *ctx, const char *name, char sigil);
static int vm_bit_capture_or_global_int(CompCtx *ctx, StradaValue *n) {
    const char *nm = ast_str(n, "name"), *sg = ast_str(n, "sigil");
    if (!nm || !sg || sg[0] != '$') return 0;
    int cap = ctx_resolve_capture(ctx, nm, '$');
    if (cap >= 0) return ctx->captures[cap].var_type == 1;
    if (g_int_global_count == 0) return 0;
    const char *k = resolve_global_var_key_sig(ctx, nm, '$');
    return k && is_int_global(k);
}

static int vm_int_lit_big(const char *lt, char *dec, size_t dec_sz);
static int vm_is_bit_op(int op) {
    return op == OP_AST_BIT_AND || op == OP_AST_BIT_OR || op == OP_AST_BIT_XOR ||
           op == OP_AST_BIT_SHL || op == OP_AST_BIT_SHR;
}

static StradaValue *vm_bit_node(StradaValue *n) {
    n = ast_deref(n);
    return (n && !STRADA_IS_TAGGED_INT(n) && n->type == STRADA_HASH) ? n : NULL;
}

static int vm_bit_lit_only(StradaValue *n) {
    n = vm_bit_node(n);
    if (!n) return 0;
    int t = (int)ast_int(n, "type");
    if (t == NI_INT_LITERAL) return 1;
    if (t == NI_UNARY_OP) {
        const char *o = ast_str(n, "op");
        return (strcmp(o, "-") == 0 || strcmp(o, "~") == 0) && vm_bit_lit_only(ast_get(n, "operand"));
    }
    if (t != NI_BINARY_OP) return 0;
    int op = ast_op_code(n);
    if (!vm_is_bit_op(op) && op != OP_AST_ADD && op != OP_AST_SUB && op != OP_AST_MUL) return 0;
    return vm_bit_lit_only(ast_get(n, "left")) && vm_bit_lit_only(ast_get(n, "right"));
}

/* not negative and below 2 to this many bits; 64: not known */
static int vm_bit_width(CompCtx *ctx, StradaValue *n, int depth) {
    n = vm_bit_node(n);
    if (!n || depth > 20) return 64;
    int t = (int)ast_int(n, "type");
    if (t == NI_INT_LITERAL) {
        StradaValue *lv = ast_get(n, "value");
        char bd[64];
        if (lv && !STRADA_IS_TAGGED_INT(lv) && lv->type == STRADA_STR && lv->value.pv &&
            vm_int_lit_big(lv->value.pv, bd, sizeof(bd))) return 64;
        int64_t v = ast_int(n, "value");
        int w = 0;
        if (v < 0) return 64;
        while (v > 0) { w++; v >>= 1; }
        return w;
    }
    if (t == NI_CALL) {
        const char *nm = ast_str(n, "name");
        if (nm && (strcmp(nm, "length") == 0 || strcmp(nm, "size") == 0 || strcmp(nm, "ord") == 0) &&
            resolve_vm_func_idx(ctx, nm) < 0) return 48;
        return 64;
    }
    if (t != NI_BINARY_OP) return 64;
    int op = ast_op_code(n);
    StradaValue *r = vm_bit_node(ast_get(n, "right"));
    int rlit = r && (int)ast_int(r, "type") == NI_INT_LITERAL;
    if (op == OP_AST_MOD) return rlit ? vm_bit_width(ctx, r, depth + 1) : 64;
    if (!vm_is_bit_op(op)) return 64;
    int a = vm_bit_width(ctx, ast_get(n, "left"), depth + 1);
    if (op == OP_AST_BIT_SHL || op == OP_AST_BIT_SHR) {
        int64_t k = rlit ? ast_int(r, "value") : -1;
        if (k < 0 || k > 63) return 64;
        if (op == OP_AST_BIT_SHL) return a + k > 63 ? 64 : a + (int)k;
        if (a == 64 && vm_bit_signed(ctx, n)) return 64;
        return a <= k ? 0 : a - (int)k;
    }
    int b = vm_bit_width(ctx, r, depth + 1);
    if (op == OP_AST_BIT_AND) return a < b ? a : b;
    return a > b ? a : b;
}

static int vm_bit_typed(CompCtx *ctx, StradaValue *n) {
    n = vm_bit_node(n);
    if (!n) return 0;
    int t = (int)ast_int(n, "type");
    if (t == NI_INT_LITERAL) return infer_expr_scalar_type(n) == 1;
    if (t == NI_VARIABLE) {
        int sl = find_local_var_slot(ctx, n);
        if (sl >= 0) return sl < 256 && ctx->local_types[sl] == 1;
        return vm_bit_capture_or_global_int(ctx, n);
    }
    if (t == NI_CALL) {
        const char *nm = ast_str(n, "name");
        if (!nm || !ctx->prog) return 0;
        if (ast_int(n, "is_constant") == 1) return 1;   /* an enum value */
        int fidx = resolve_vm_func_idx(ctx, nm);
        if (fidx >= 0) return ctx->prog->funcs[fidx].return_type == 1;
        if (strncmp(nm, "core::", 6) == 0) nm += 6;
        else if (strncmp(nm, "sys::", 5) == 0) nm += 5;
        static const char *const ib[] = { "length", "size", "ord", "index", "rindex", "char_at",
                                          "byte_index", "ord_byte", "get_byte", "byte_length", NULL };
        for (int i = 0; ib[i]; i++) if (strcmp(nm, ib[i]) == 0) return 1;
        return 0;
    }
    if (t == NI_UNARY_OP) {
        const char *o = ast_str(n, "op");
        if (strcmp(o, "-") == 0) return vm_bit_typed(ctx, ast_get(n, "operand"));
        return strcmp(o, "~") == 0 && vm_bit_signed(ctx, n);
    }
    if (t != NI_BINARY_OP) return 0;
    int op = ast_op_code(n);
    if (vm_is_bit_op(op)) return vm_bit_signed(ctx, n) || vm_bit_width(ctx, n, 0) <= 63;
    if (op != OP_AST_ADD && op != OP_AST_SUB && op != OP_AST_MUL && op != OP_AST_MOD) return 0;
    return vm_bit_typed(ctx, ast_get(n, "left")) && vm_bit_typed(ctx, ast_get(n, "right"));
}

static int vm_bit_signed(CompCtx *ctx, StradaValue *n) {
    n = vm_bit_node(n);
    if (!n || vm_bit_lit_only(n)) return 0;
    if ((int)ast_int(n, "type") == NI_UNARY_OP) return vm_bit_typed(ctx, ast_get(n, "operand"));
    return vm_bit_typed(ctx, ast_get(n, "left")) && vm_bit_typed(ctx, ast_get(n, "right"));
}

/* A bit operator whose result is an int64 already */
static int vm_bit_root_typed(CompCtx *ctx, StradaValue *n) {
    n = vm_bit_node(n);
    if (!n) return 0;
    int t = (int)ast_int(n, "type");
    if (t == NI_UNARY_OP) return strcmp(ast_str(n, "op"), "~") == 0 && vm_bit_typed(ctx, n);
    return t == NI_BINARY_OP && vm_is_bit_op(ast_op_code(n)) && vm_bit_typed(ctx, n);
}

/* The opcode of a compound assignment: `$x |= E` on an untyped target */
static int vm_bit_cop(int cop, int target_int) {
    if (target_int) return cop;
    switch (cop) {
        case OP_BIT_AND: return OP_BIT_UAND;
        case OP_BIT_OR:  return OP_BIT_UOR;
        case OP_BIT_XOR: return OP_BIT_UXOR;
        case OP_BIT_SHL: return OP_BIT_USHL;
        case OP_BIT_SHR: return OP_BIT_USHR;
    }
    return cop;
}

/* The operator of `$x OP= E`: both operands are on the stack. */
static void emit_assign_op(CompCtx *ctx, int opcode) {
    if (g_prog_has_overloads) {
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_OV_ASSIGN);
        vm_chunk_emit(ctx->chunk, 0);
        vm_chunk_emit(ctx->chunk, OP_POP);
    }
    vm_chunk_emit(ctx->chunk, (uint8_t)opcode);
}

/* In front of the append that `$x = $x . E` is compiled to. */
static void emit_plain_append_mark(CompCtx *ctx, int slot, int on_stack) {
    if (!g_prog_has_overloads) return;
    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
    vm_chunk_emit_i64(ctx->chunk, slot);
    if (on_stack) { vm_chunk_emit(ctx->chunk, OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 1); }
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_OV_ASSIGN);
    vm_chunk_emit(ctx->chunk, on_stack ? 2 : 1);
    vm_chunk_emit(ctx->chunk, OP_POP);
}

/* An `int` parameter read as an operand of int arithmetic: its integer
 * value ("7.5" passed to `int $a` makes `$a * 2` 14, as compiled). */
static int ctx_is_rawint_param(CompCtx *ctx, StradaValue *node) {
    int sl = find_local_var_slot(ctx, node);
    return sl >= 0 && sl < 256 && ctx->local_rawint[sl];
}

/* The slot operand of ++ / -- (OP_INCR, OP_DECR, OP_POST_INCR, OP_POST_DECR
 * and the fused increment/compare/jump ops) on a variable declared `int`
 * carries VM_STEP_INT_DECL: the decoder turns it into the instruction's
 * flags, and the slow paths then wrap as int64 where an untyped variable
 * promotes to an unsigned integer or a double. Slots are below 256. */
static inline uint16_t ctx_step_slot(CompCtx *ctx, int slot) {
    if (slot >= 0 && slot < 256 && ctx->local_types[slot] == 1) return (uint16_t)(slot | VM_STEP_INT_DECL);
    return (uint16_t)slot;
}

enum { CF_NONE = 0, CF_INT = 1, CF_FLOAT = 2, CF_STR = 3 };

typedef struct {
    int kind;
    int64_t iv;
    double dv;
    const char *sv;
    size_t slen;
    int owned;
} VMConstFold;

static inline void cf_free(VMConstFold *c) {
    if (c->owned && c->sv) {
        free((void*)c->sv);
        c->sv = NULL;
    }
    c->owned = 0;
    c->kind = CF_NONE;
}

/* 1 when an integer literal's text is above INT64_MAX: a decimal one, or a
 * hex one of up to 16 digits with the top bit set (the compiled backend's
 * int_lit_kind). DEC gets its decimal text when it fits 64 bits, else the
 * literal text itself. Such a literal is an unsigned integer or a float at
 * run time (BUILTIN_NUMIFY_EXACT), never a wrapped int64. */
static int vm_int_lit_big(const char *lt, char *dec, size_t dec_sz) {
    size_t ll = lt ? strlen(lt) : 0;
    if (ll == 0) return 0;
    if (ll > 2 && lt[0] == '0' && (lt[1] == 'x' || lt[1] == 'X')) {
        const char *h = lt + 2;
        while (*h == '0' && h[1]) h++;
        size_t hl = strlen(h);
        for (size_t q = 0; q < hl; q++)
            if (!((h[q] >= '0' && h[q] <= '9') || (h[q] >= 'a' && h[q] <= 'f') || (h[q] >= 'A' && h[q] <= 'F'))) return 0;
        if (hl != 16 || !strchr("89abcdefABCDEF", h[0])) return 0;
        snprintf(dec, dec_sz, "%llu", (unsigned long long)strtoull(h, NULL, 16));
        return 1;
    }
    for (size_t q = 0; q < ll; q++) if (lt[q] < '0' || lt[q] > '9') return 0;
    if (ll > 19 || (ll == 19 && strcmp(lt, "9223372036854775807") > 0)) {
        snprintf(dec, dec_sz, "%s", lt);
        return 1;
    }
    return 0;
}

static int try_eval_const_ast(StradaValue *node, VMConstFold *out, int depth) {
    memset(out, 0, sizeof(*out));
    if (depth > 32) return 0;
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node)) return 0;
    int t = (int)ast_int(node, "type");
    if (t == NI_INT_LITERAL) {
        /* a decimal literal above INT64_MAX is an unsigned integer or a
         * float (BUILTIN_NUMIFY_EXACT at run time), not a wrapped int64:
         * `$v < 18446744073709551615` was folded to `$v < -1` */
        StradaValue *lv = ast_get(node, "value");
        if (lv && !STRADA_IS_TAGGED_INT(lv) && lv->type == STRADA_STR && lv->value.pv) {
            char bigdec[64];
            if (vm_int_lit_big(lv->value.pv, bigdec, sizeof(bigdec))) return 0;
        }
        out->kind = CF_INT;
        out->iv = ast_int(node, "value");
        return 1;
    }
    if (t == NI_NUM_LITERAL) {
        StradaValue *v = ast_get(node, "value");
        double d = 0.0;
        if (v && !STRADA_IS_TAGGED_INT(v)) {
            if (v->type == STRADA_STR && v->value.pv) d = strtod(v->value.pv, NULL);
            else d = strada_to_num(v);
        } else {
            d = (double)ast_int(node, "value");
        }
        out->kind = CF_FLOAT;
        out->dv = d;
        return 1;
    }
    if (t == NI_STR_LITERAL) {
        size_t slen = 0;
        const char *s = ast_str_len(node, "value", &slen);
        out->kind = CF_STR;
        out->sv = s ? s : "";
        out->slen = slen;
        out->owned = 0;
        return 1;
    }
    if (t == NI_UNARY_OP) {
        const char *op = ast_str(node, "op");
        VMConstFold sub;
        if (!try_eval_const_ast(ast_get(node, "operand"), &sub, depth + 1)) return 0;
        if (strcmp(op, "-") == 0) {
            if (sub.kind == CF_INT && sub.iv != INT64_MIN) {
                out->kind = CF_INT;
                out->iv = -sub.iv;
                return 1;
            }
            if (sub.kind == CF_FLOAT) {
                out->kind = CF_FLOAT;
                out->dv = -sub.dv;
                return 1;
            }
        } else if (strcmp(op, "~") == 0 && sub.kind == CF_INT && sub.iv < 0) {
            out->kind = CF_INT;
            out->iv = ~sub.iv;
            return 1;
        } else if (strcmp(op, "!") == 0 || strcmp(op, "not") == 0) {
            int truthy = 0;
            if (sub.kind == CF_INT) truthy = (sub.iv != 0);
            else if (sub.kind == CF_FLOAT) truthy = (sub.dv != 0.0 && !isnan(sub.dv));
            else if (sub.kind == CF_STR) truthy = (sub.slen > 0 && !(sub.slen == 1 && sub.sv[0] == '0'));
            cf_free(&sub);
            out->kind = CF_INT;
            out->iv = truthy ? 0 : 1;
            return 1;
        }
        cf_free(&sub);
        return 0;
    }
    if (t == NI_BINARY_OP) {
        int op = ast_op_code(node);
        if (op == OP_AST_LOG_AND || op == OP_AST_LOG_OR || op == OP_AST_DEFOR) return 0;
        StradaValue *ln = ast_get(node, "left");
        StradaValue *rn = ast_get(node, "right");
        int is_num_cmp = (op == OP_AST_NUM_EQ || op == OP_AST_NUM_NE ||
                          op == OP_AST_NUM_LT || op == OP_AST_NUM_GT ||
                          op == OP_AST_NUM_LE || op == OP_AST_NUM_GE ||
                          op == OP_AST_SPACESHIP);
        if (is_num_cmp) {
            StradaValue *lsq = ast_get(ln, "from_sq_str");
            StradaValue *rsq = ast_get(rn, "from_sq_str");
            if ((lsq && !STRADA_IS_TAGGED_INT(lsq) && lsq->type == STRADA_STR) ||
                (rsq && !STRADA_IS_TAGGED_INT(rsq) && rsq->type == STRADA_STR)) return 0;
        }
        VMConstFold l, r;
        if (!try_eval_const_ast(ln, &l, depth + 1)) return 0;
        if (!try_eval_const_ast(rn, &r, depth + 1)) { cf_free(&l); return 0; }

        if (l.kind == CF_STR && r.kind == CF_STR) {
            if (op == OP_AST_CONCAT && l.slen + r.slen <= 65536) {
                char *buf = malloc(l.slen + r.slen + 1);
                if (buf) {
                    if (l.slen > 0) memcpy(buf, l.sv, l.slen);
                    if (r.slen > 0) memcpy(buf + l.slen, r.sv, r.slen);
                    buf[l.slen + r.slen] = '\0';
                    out->kind = CF_STR;
                    out->sv = buf;
                    out->slen = l.slen + r.slen;
                    out->owned = 1;
                    cf_free(&l); cf_free(&r);
                    return 1;
                }
            } else if (op == OP_AST_STR_EQ || op == OP_AST_STR_NE || op == OP_AST_STR_LT ||
                       op == OP_AST_STR_GT || op == OP_AST_STR_LE || op == OP_AST_STR_GE ||
                       op == OP_AST_STR_CMP) {
                size_t minl = l.slen < r.slen ? l.slen : r.slen;
                int c = minl > 0 ? memcmp(l.sv, r.sv, minl) : 0;
                if (c == 0) c = (l.slen < r.slen) ? -1 : ((l.slen > r.slen) ? 1 : 0);
                int64_t iv = 0;
                if (op == OP_AST_STR_EQ) iv = (c == 0);
                else if (op == OP_AST_STR_NE) iv = (c != 0);
                else if (op == OP_AST_STR_LT) iv = (c < 0);
                else if (op == OP_AST_STR_GT) iv = (c > 0);
                else if (op == OP_AST_STR_LE) iv = (c <= 0);
                else if (op == OP_AST_STR_GE) iv = (c >= 0);
                else iv = (c < 0) ? -1 : ((c > 0) ? 1 : 0);
                cf_free(&l); cf_free(&r);
                out->kind = CF_INT;
                out->iv = iv;
                return 1;
            }
            cf_free(&l); cf_free(&r);
            return 0;
        }
        if (l.kind == CF_INT && r.kind == CF_INT) {
            int64_t res = 0;
            int ok = 1;
            switch (op) {
            case OP_AST_ADD:
                if (__builtin_add_overflow(l.iv, r.iv, &res) || res < VM_INT_MIN || res > VM_INT_MAX) ok = 0;
                break;
            case OP_AST_SUB:
                if (__builtin_sub_overflow(l.iv, r.iv, &res) || res < VM_INT_MIN || res > VM_INT_MAX) ok = 0;
                break;
            case OP_AST_MUL:
                if (__builtin_mul_overflow(l.iv, r.iv, &res) || res < VM_INT_MIN || res > VM_INT_MAX) ok = 0;
                break;
            case OP_AST_DIV:
                /* above 2**53 an exact quotient is an integer: left to run time */
                if (l.iv > ((int64_t)1 << 53) || l.iv < -((int64_t)1 << 53)) return 0;
                if (r.iv != 0) {
                    out->kind = CF_FLOAT;
                    out->dv = (double)l.iv / (double)r.iv;
                    return 1;
                }
                ok = 0;
                break;
            case OP_AST_MOD:
                if (r.iv != 0 && !(l.iv == INT64_MIN && r.iv == -1)) {
                    res = l.iv % r.iv;
                    if (res != 0 && ((res < 0) != (r.iv < 0))) res += r.iv;
                } else ok = 0;
                break;
            case OP_AST_BIT_AND: res = l.iv & r.iv; if (res < 0) ok = 0; break;   /* unsigned: at run time */
            case OP_AST_BIT_OR:  res = l.iv | r.iv; if (res < 0) ok = 0; break;
            case OP_AST_BIT_XOR: res = l.iv ^ r.iv; if (res < 0) ok = 0; break;
            case OP_AST_BIT_SHL:
                if (r.iv < 0) ok = 0;   /* the other way: at run time */
                else if (r.iv < 64) {
                    res = (int64_t)((uint64_t)l.iv << (int)r.iv);
                    if (res < 0 || res > VM_INT_MAX) ok = 0;
                } else res = 0;
                break;
            case OP_AST_BIT_SHR:
                if (l.iv < 0 || r.iv < 0) ok = 0;
                else if (r.iv < 64) res = l.iv >> (int)r.iv;
                else res = 0;
                break;
            case OP_AST_NUM_EQ: res = (l.iv == r.iv); break;
            case OP_AST_NUM_NE: res = (l.iv != r.iv); break;
            case OP_AST_NUM_LT: res = (l.iv < r.iv); break;
            case OP_AST_NUM_GT: res = (l.iv > r.iv); break;
            case OP_AST_NUM_LE: res = (l.iv <= r.iv); break;
            case OP_AST_NUM_GE: res = (l.iv >= r.iv); break;
            case OP_AST_SPACESHIP: res = (l.iv < r.iv) ? -1 : ((l.iv > r.iv) ? 1 : 0); break;
            default: ok = 0; break;
            }
            if (ok) {
                out->kind = CF_INT;
                out->iv = res;
                return 1;
            }
            return 0;
        }
        if ((l.kind == CF_INT || l.kind == CF_FLOAT) && (r.kind == CF_INT || r.kind == CF_FLOAT)) {
            double da = (l.kind == CF_FLOAT) ? l.dv : (double)l.iv;
            double db = (r.kind == CF_FLOAT) ? r.dv : (double)r.iv;
            if (!isnan(da) && !isnan(db)) {
                switch (op) {
                case OP_AST_ADD: out->kind = CF_FLOAT; out->dv = da + db; return 1;
                case OP_AST_SUB: out->kind = CF_FLOAT; out->dv = da - db; return 1;
                case OP_AST_MUL: out->kind = CF_FLOAT; out->dv = da * db; return 1;
                case OP_AST_DIV:
                    if (db != 0.0) { out->kind = CF_FLOAT; out->dv = da / db; return 1; }
                    return 0;
                case OP_AST_NUM_EQ: out->kind = CF_INT; out->iv = (da == db); return 1;
                case OP_AST_NUM_NE: out->kind = CF_INT; out->iv = (da != db); return 1;
                case OP_AST_NUM_LT: out->kind = CF_INT; out->iv = (da < db); return 1;
                case OP_AST_NUM_GT: out->kind = CF_INT; out->iv = (da > db); return 1;
                case OP_AST_NUM_LE: out->kind = CF_INT; out->iv = (da <= db); return 1;
                case OP_AST_NUM_GE: out->kind = CF_INT; out->iv = (da >= db); return 1;
                case OP_AST_SPACESHIP: out->kind = CF_INT; out->iv = (da < db) ? -1 : ((da > db) ? 1 : 0); return 1;
                default: break;
                }
            }
        }
        cf_free(&l); cf_free(&r);
    }
    return 0;
}

static void emit_folded_const(CompCtx *ctx, VMConstFold *c) {
    if (c->kind == CF_INT) {
        emit_push_int(ctx->chunk, c->iv);
    } else if (c->kind == CF_FLOAT) {
        vm_chunk_emit(ctx->chunk, OP_PUSH_FLOAT);
        vm_chunk_emit_f64(ctx->chunk, c->dv);
    } else if (c->kind == CF_STR) {
        size_t idx = vm_chunk_add_str_const_len(ctx->chunk, c->sv, c->slen);
        vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx);
    }
    cf_free(c);
}

static int try_const_int32(StradaValue *node, int32_t *out_imm) {
    VMConstFold cf;
    if (!try_eval_const_ast(node, &cf, 0)) return 0;
    int ok = (cf.kind == CF_INT && cf.iv >= INT32_MIN && cf.iv <= INT32_MAX);
    if (ok) *out_imm = (int32_t)cf.iv;
    cf_free(&cf);
    return ok;
}

static int try_const_str_key(CompCtx *ctx, StradaValue *node, size_t *out_kidx) {
    VMConstFold cf;
    if (!try_eval_const_ast(node, &cf, 0)) return 0;
    if (cf.kind == CF_STR) {
        *out_kidx = vm_chunk_add_str_const_len(ctx->chunk, cf.sv, cf.slen);
        cf_free(&cf);
        return 1;
    }
    cf_free(&cf);
    return 0;
}

/* Return 1 if node always produces a tagged/boxed int, 2 if always num/double, else 0. */
static int infer_expr_scalar_type(StradaValue *node) {
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node)) return 0;
    int t = (int)ast_int(node, "type");
    if (t == NI_INT_LITERAL) {
        /* a literal above INT64_MAX is an unsigned value at run time: into
         * an `int` it is converted (keeps its bits, as compiled) */
        StradaValue *blv = ast_get(node, "value");
        if (blv && !STRADA_IS_TAGGED_INT(blv) && blv->type == STRADA_STR && blv->value.pv) {
            char bd[64];
            if (vm_int_lit_big(blv->value.pv, bd, sizeof(bd))) return 0;
        }
        return 1;
    }
    if (t == NI_NUM_LITERAL) return 2;
    if (t == NI_UNARY_OP) {
        const char *uop = ast_str(node, "op");
        if (strcmp(uop, "!") == 0 || strcmp(uop, "not") == 0) return 1;
        if (strcmp(uop, "-") == 0) return infer_expr_scalar_type(ast_get(node, "operand"));
        return 0;
    }
    if (t == NI_BINARY_OP) {
        int op = ast_op_code(node);
        if (op == OP_AST_DIV || op == OP_AST_POW) {
            int lt = infer_expr_scalar_type(ast_get(node, "left"));
            int rt = infer_expr_scalar_type(ast_get(node, "right"));
            /* a double only when an operand is one: two integers can give
             * an exact integer quotient or power */
            if (lt != 0 && rt != 0 && (lt == 2 || rt == 2)) return 2;
            return 0;
        }
        if ((op >= OP_AST_NUM_EQ && op <= OP_AST_NUM_GE) ||
            (op >= OP_AST_STR_EQ && op <= OP_AST_STR_GE) ||
            op == OP_AST_SPACESHIP || op == OP_AST_STR_CMP) return 1;
        if (op == OP_AST_ADD || op == OP_AST_SUB || op == OP_AST_MUL || op == OP_AST_MOD) {
            int lt = infer_expr_scalar_type(ast_get(node, "left"));
            int rt = infer_expr_scalar_type(ast_get(node, "right"));
            if (lt == 1 && rt == 1) return 1;
            if (op != OP_AST_MOD && (lt == 1 || lt == 2) && (rt == 1 || rt == 2) && (lt == 2 || rt == 2)) return 2;
            return 0;
        }
    }
    return 0;
}

/* Mark the int-typed + - * operations below the root of one that is
 * stored into an `int` ("int_wrap"): compile_expr writes OP_CAST_ASSIGN_INT
 * after each, which is what makes its slow path wrap. */
static void vm_int_wrap_mark(CompCtx *ctx, StradaValue *node, int depth) {
    node = ast_deref(node);
    if (depth > 60 || !node || STRADA_IS_TAGGED_INT(node) || node->type != STRADA_HASH) return;
    if ((int)ast_int(node, "type") != NI_BINARY_OP) return;
    int op = ast_op_code(node);
    if (op != OP_AST_ADD && op != OP_AST_SUB && op != OP_AST_MUL) return;
    if (!ctx_expr_is_int(ctx, node)) return;
    strada_hash_set(node->value.hv, "int_wrap", STRADA_MAKE_TAGGED_INT(1));
    vm_int_wrap_mark(ctx, ast_get(node, "left"), depth + 1);
    vm_int_wrap_mark(ctx, ast_get(node, "right"), depth + 1);
}

/* + - * whose operands are both statically int: stored into an `int` it
 * wraps at 64 bits (the cast after it is OP_CAST_ASSIGN_INT, which the
 * arithmetic slow paths look for; on an integer it is OP_CAST_INT). */
static int vm_typed_int_arith(CompCtx *ctx, StradaValue *node) {
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node) || (int)ast_int(node, "type") != NI_BINARY_OP) return 0;
    int op = ast_op_code(node);
    if (op != OP_AST_ADD && op != OP_AST_SUB && op != OP_AST_MUL) return 0;
    return ctx_expr_is_int(ctx, node);
}

/* Before the value of an `int` target is compiled: the inner steps of
 * int-typed arithmetic wrap too, as in compiled code ($u * $v * 4 into an
 * int is native int64 arithmetic there), so each gets its own cast. */
static void vm_int_wrap_prep(CompCtx *ctx, StradaValue *node) {
    if (!vm_typed_int_arith(ctx, node)) return;
    node = ast_deref(node);
    vm_int_wrap_mark(ctx, ast_get(node, "left"), 0);
    vm_int_wrap_mark(ctx, ast_get(node, "right"), 0);
}

/* Coerce top-of-stack value to the declared scalar storage/return type (int or num).
 * When preserve_blessed is non-zero (compound assignments), blessed objects retain
 * their overloaded object identity rather than being stripped to a primitive number. */
static void emit_scalar_type_coerce_ex(CompCtx *ctx, int var_type, int preserve_blessed) {
    if (var_type == 1) {
        vm_chunk_emit(ctx->chunk, preserve_blessed ? OP_CAST_ASSIGN_INT : OP_CAST_INT);
    } else if (var_type == 2) {
        vm_chunk_emit(ctx->chunk, preserve_blessed ? OP_CAST_ASSIGN_NUM : OP_CAST_NUM);
    }
}

static void emit_scalar_type_coerce(CompCtx *ctx, int var_type) {
    emit_scalar_type_coerce_ex(ctx, var_type, 0);
}

static int vm_try_char_code(CompCtx *ctx, StradaValue *v);
static void vm_int_wrap_prep(CompCtx *ctx, StradaValue *v);
static int vm_typed_int_arith(CompCtx *ctx, StradaValue *v);
static void compile_assign_var_rhs(CompCtx *ctx, char sigil, StradaValue *value);
/* set by compile_void_expr: an assignment whose value nobody reads, so an
 * append may be made in place (reading the value would mark it shared) */
static StradaValue *g_void_assign = NULL;

/* `X = X . A . B;` (self_cat: ast_mark_self_cat, AST.strada) becomes
 * `X .= A . B;`, which appends in place. */
static void vm_self_cat_to_append(StradaValue *as) {
    StradaValue *up = NULL, *w = ast_deref(ast_get(as, "value"));
    while (w && !STRADA_IS_TAGGED_INT(w) && w->type == STRADA_HASH && (int)ast_int(w, "type") == NI_BINARY_OP) {
        StradaValue *l = ast_deref(ast_get(w, "left"));
        if (!l || STRADA_IS_TAGGED_INT(l) || l->type != STRADA_HASH) return;
        if ((int)ast_int(l, "type") != NI_BINARY_OP) {
            StradaValue *a = ast_get(w, "right");
            if (up) strada_hash_set(up->value.hv, "left", a);
            else strada_hash_set(as->value.hv, "value", a);
            strada_hash_set_take(as->value.hv, "op", strada_new_str(".="));
            return;
        }
        up = w;
        w = l;
    }
}

/* the value of `$g = VALUE` for a typed global: as for a local variable */
static void compile_typed_global_rhs(CompCtx *ctx, int type, StradaValue *value) {
    if (type == 1 && vm_try_char_code(ctx, value)) return;
    if (type == 1) vm_int_wrap_prep(ctx, value);
    compile_assign_var_rhs(ctx, '$', value);
    if (type == 1 && vm_typed_int_arith(ctx, value)) vm_chunk_emit(ctx->chunk, OP_CAST_ASSIGN_INT);
    else emit_scalar_type_coerce(ctx, type);
}

/* C structs (`struct P { int x; str s; }`) are modelled as hashes of their
 * fields; field stores mimic the C storage (int: 32-bit, num: double,
 * str: at most 63 bytes) as in the compiled backend. */
static StradaValue *g_vm_structs = NULL;
static char *prog_link_flags_pending = NULL;   /* program AST "structs" (borrowed) */

static StradaValue *vm_struct_def(const char *sname) {
    if (!sname || !sname[0] || !g_vm_structs) return NULL;
    StradaValue *m = ast_deref(g_vm_structs);
    if (!m || STRADA_IS_TAGGED_INT(m) || m->type != STRADA_HASH) return NULL;
    StradaValue *d = strada_hash_get(m->value.hv, sname);
    d = ast_deref(d);
    return (d && !STRADA_IS_TAGGED_INT(d) && d->type == STRADA_HASH) ? d : NULL;
}

/* 1 = int (32-bit), 2 = num, 3 = str (63 bytes), 0 = other/unknown */
static int vm_struct_type_kind(int64_t t) {
    if (t == 1 || t == 10 || t == 11 || t == 12 || t == 9) return 1;
    if (t == 2) return 2;
    if (t == 3) return 3;
    return 0;
}

static int vm_struct_field_kind(CompCtx *ctx, StradaValue *obj, const char *field) {
    StradaValue *o = ast_deref(obj);
    if (!o || STRADA_IS_TAGGED_INT(o) || (int)ast_int(o, "type") != NI_VARIABLE || !field) return 0;
    int slot = ctx_find_local_sigil(ctx, ast_str(o, "name"), '$');
    if (slot < 0 || !ctx->local_struct[slot]) return 0;
    StradaValue *def = vm_struct_def(ctx->local_struct[slot]);
    StradaValue *fm = def ? ast_deref(ast_get(def, "field_map")) : NULL;
    if (!fm || STRADA_IS_TAGGED_INT(fm) || fm->type != STRADA_HASH) return 0;
    StradaValue *fi = ast_deref(strada_hash_get(fm->value.hv, field));
    if (!fi || STRADA_IS_TAGGED_INT(fi)) return 0;
    return vm_struct_type_kind(ast_int(fi, "type"));
}

/* Push a new struct value: a hash with every field at its zero value. */
static void vm_emit_struct_new(CompCtx *ctx, const char *sname) {
    vm_chunk_emit(ctx->chunk, OP_NEW_HASH);
    vm_chunk_emit_u32(ctx->chunk, 4);
    StradaValue *def = vm_struct_def(sname);
    StradaValue *fl = def ? ast_deref(ast_get(def, "fields")) : NULL;
    if (!fl || STRADA_IS_TAGGED_INT(fl) || fl->type != STRADA_ARRAY) return;
    for (size_t i = 0; i < fl->value.av->size; i++) {
        StradaValue *fi = ast_deref(strada_array_get(fl->value.av, (int64_t)i));
        if (!fi || STRADA_IS_TAGGED_INT(fi) || fi->type != STRADA_HASH) continue;
        int k = vm_struct_type_kind(ast_int(fi, "type"));
        size_t kidx = vm_chunk_add_str_const(ctx->chunk, ast_str(fi, "name"));
        vm_chunk_emit(ctx->chunk, OP_DUP);
        if (k == 3) {
            size_t e = vm_chunk_add_str_const(ctx->chunk, "");
            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)e);
        } else if (k == 1 || k == 2) {
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 0);
        } else {
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        }
        vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONST);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)kidx);
    }
}

/* Does the AST under n assign the scalar variable `name` ($x = ..., $x op=,
 * ++/--, s///, tr///, chomp/chop)? Closures are scanned too (conservative). */
/* Does a map/grep block call anything (so another function could read $_)? */
static int vm_node_has_call(StradaValue *n, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || depth > 2000) return 0;
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_node_has_call(av->elements[av->head + i], depth + 1)) return 1;
        return 0;
    }
    if (n->type != STRADA_HASH) return 0;
    if (strada_hash_get(n->value.hv, "type")) {
        int t = (int)ast_int(n, "type");
        if (t == NI_CALL || t == NI_METHOD_CALL || t == NI_CLOSURE_CALL || t == NI_SUPER_CALL || t == NI_DYN_METHOD_CALL)
            return 1;
    }
    StradaHash *hv = n->value.hv;
    for (uint32_t i = 0; hv && i < hv->next_slot; i++) {
        StradaValue *c = hv->entries[i].value;
        if (!hv->entries[i].key || !c || STRADA_IS_TAGGED_INT(c)) continue;
        if (c->type == STRADA_REF || c->type == STRADA_HASH || c->type == STRADA_ARRAY)
            if (vm_node_has_call(c, depth + 1)) return 1;
    }
    return 0;
}

/* foreach (LIST) over $_, or `local $_`, somewhere under n */
static int vm_node_has_topic(StradaValue *n, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || depth > 2000) return 0;
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_node_has_topic(av->elements[av->head + i], depth + 1)) return 1;
        return 0;
    }
    if (n->type != STRADA_HASH) return 0;
    if (strada_hash_get(n->value.hv, "type")) {
        int t = (int)ast_int(n, "type");
        const char *nm = t == NI_FOREACH_STMT ? ast_str(n, "var_name") : t == NI_LOCAL_DECL ? ast_str(n, "name") : NULL;
        if (nm && strcmp(nm, "_") == 0) return 1;
    }
    StradaHash *hv = n->value.hv;
    for (uint32_t i = 0; hv && i < hv->next_slot; i++) {
        StradaValue *c = hv->entries[i].value;
        if (!hv->entries[i].key || !c || STRADA_IS_TAGGED_INT(c)) continue;
        if (c->type == STRADA_REF || c->type == STRADA_HASH || c->type == STRADA_ARRAY)
            if (vm_node_has_topic(c, depth + 1)) return 1;
    }
    return 0;
}

/* a call, an assignment or ++/-- somewhere under n */
/* Does the expression ask about a container as a whole (its keys, its size,
 * whether it has an element)? ast_looks_at_container in CodeGen.strada:
 * change both. */
static int vm_looks_at_container(StradaValue *n, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || depth > 2000) return 0;
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_looks_at_container(av->elements[av->head + i], depth + 1)) return 1;
        return 0;
    }
    if (n->type != STRADA_HASH) return 0;
    int t = (int)ast_int(n, "type");
    if (t == NI_ANON_FUNC) return 0;
    if (t == NI_VARIABLE || t == NI_DEREF_SCALAR) {
        const char *sg = ast_str(n, "sigil");
        if (sg && (sg[0] == '@' || sg[0] == '%')) return 1;
    }
    if (t == NI_CALL) {
        const char *nm = ast_str(n, "name");
        if (nm && (strcmp(nm, "exists") == 0 || strcmp(nm, "defined") == 0 || strcmp(nm, "ref") == 0 || strcmp(nm, "is_ref") == 0)) return 1;
    }
    StradaHash *hv = n->value.hv;
    for (size_t i = 0; hv && i < hv->next_slot; i++) {
        StradaHashEntry *e = &hv->entries[i];
        if (!e->key || !e->value || STRADA_IS_TAGGED_INT(e->value)) continue;
        if ((t == NI_SUBSCRIPT && strcmp(e->key->data, "array") == 0) || (t == NI_HASH_ACCESS && strcmp(e->key->data, "hash") == 0)) continue;
        StradaValue *cv = ast_deref(e->value);
        if (cv && !STRADA_IS_TAGGED_INT(cv) && (cv->type == STRADA_HASH || cv->type == STRADA_ARRAY) &&
            vm_looks_at_container(cv, depth + 1)) return 1;
    }
    return 0;
}
/* $q->{"n"}{"m"} = { %$q }: the chain creates $q->{"n"}, so such a right side
 * runs first. */
static int vm_chain_after_rhs(StradaValue *cont, StradaValue *value) {
    StradaValue *cl = ast_deref(cont);
    int clt = (cl && !STRADA_IS_TAGGED_INT(cl)) ? (int)ast_int(cl, "type") : 0;
    if (clt != NI_HASH_ACCESS && clt != NI_DEREF_HASH && clt != NI_SUBSCRIPT && clt != NI_DEREF_ARRAY) return 0;
    return vm_looks_at_container(value, 0);
}
static int vm_node_has_effect(StradaValue *n, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || depth > 2000) return 0;
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_node_has_effect(av->elements[av->head + i], depth + 1)) return 1;
        return 0;
    }
    if (n->type != STRADA_HASH) return 0;
    if (strada_hash_get(n->value.hv, "type")) {
        int t = (int)ast_int(n, "type");
        if (t == NI_CALL || t == NI_METHOD_CALL || t == NI_CLOSURE_CALL || t == NI_SUPER_CALL || t == NI_DYN_METHOD_CALL
            || t == NI_ASSIGN || t == NI_INCREMENT)
            return 1;
    }
    StradaHash *hv = n->value.hv;
    for (uint32_t i = 0; hv && i < hv->next_slot; i++) {
        StradaValue *c = hv->entries[i].value;
        if (!hv->entries[i].key || !c || STRADA_IS_TAGGED_INT(c)) continue;
        if (c->type == STRADA_REF || c->type == STRADA_HASH || c->type == STRADA_ARRAY)
            if (vm_node_has_effect(c, depth + 1)) return 1;
    }
    return 0;
}

static int vm_lr_late_form(StradaValue *n);
/* CONT[SUB] = VALUE: does VALUE run before the target (Perl's order)? Only
 * asked for when it can be seen: VALUE does something, or the target does
 * (`$a[f()] = $n + 1`) and VALUE is computed. A plain variable or element is
 * read when the store runs, after f, and so are the variables of a `.` chain
 * (asg_value_late in CodeGen.strada: change both). */
static int vm_lr_moves(StradaValue *n, StradaValue *elem, const char *root, int depth);
static int vm_lr_early_bits(int r);
static StradaValue *vm_lr_elem_root(StradaValue *e);
static int vm_asg_value_late(StradaValue *value, int depth, StradaValue *sub) {
    StradaValue *v = ast_deref(value);
    if (!v || STRADA_IS_TAGGED_INT(v) || v->type != STRADA_HASH || depth > 60) return 0;
    int t = (int)ast_int(v, "type");
    if (t == NI_INT_LITERAL || t == NI_NUM_LITERAL || t == NI_STR_LITERAL) return 1;
    if (t == NI_BINARY_OP && depth == 0 && strcmp(ast_str(v, "op"), ".") == 0) {
        /* "$x" alone is the text of $x, computed */
        StradaValue *lf = ast_deref(ast_get(v, "left"));
        if (lf && !STRADA_IS_TAGGED_INT(lf) && lf->type == STRADA_HASH && (int)ast_int(lf, "type") == NI_STR_LITERAL && !ast_str(lf, "value")[0]) return 0;
    }
    if (t == NI_BINARY_OP && strcmp(ast_str(v, "op"), ".") == 0)
        return vm_asg_value_late(ast_get(v, "left"), depth + 1, sub) && vm_asg_value_late(ast_get(v, "right"), depth + 1, sub);
    StradaValue *er = vm_lr_elem_root(v);
    if (er && vm_lr_early_bits(vm_lr_moves(sub, v, ast_str(er, "name"), 0))) return 0;
    return vm_lr_late_form(v) != 0;
}
static int vm_rhs_before_target(StradaValue *cont, StradaValue *sub, StradaValue *value) {
    if (vm_node_has_effect(value, 0) || vm_chain_after_rhs(cont, value)) return 1;
    if (vm_asg_value_late(value, 0, sub)) return 0;
    return vm_node_has_effect(sub, 0) || vm_node_has_effect(cont, 0);
}
static int vm_node_writes_var(StradaValue *n, const char *name, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || depth > 3000) return 0;
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_node_writes_var(av->elements[av->head + i], name, depth + 1)) return 1;
        return 0;
    }
    if (n->type != STRADA_HASH) return 0;
    int t = (int)ast_int(n, "type");
    StradaValue *tg = NULL;
    if (t == NI_ASSIGN) {
        tg = ast_get(n, "target");
        StradaValue *sd = ast_deref(tg);
        if (sd && !STRADA_IS_TAGGED_INT(sd) && sd->type == STRADA_HASH && (int)ast_int(sd, "type") == NI_CALL) {
            const char *sn = ast_str(sd, "name");      /* substr($v, ...) = X */
            if (sn && strcmp(sn, "substr") == 0) tg = ast_arr_get(ast_get(sd, "args"), 0);
        }
    }
    else if (t == NI_TR) {
        const char *tf = ast_str(n, "flags");
        if (!tf || !strchr(tf, 'r')) tg = ast_get(n, "target");
    }
    else if (t == NI_DESTRUCTURE && ast_int(n, "is_decl") == 0) {   /* ($v, $x) = LIST */
        StradaValue *dv = ast_get(n, "vars");
        int dn = (int)ast_int(n, "var_count");
        for (int i = 0; i < dn; i++) {
            StradaValue *d1 = ast_deref(ast_arr_get(dv, i));
            if (!d1 || STRADA_IS_TAGGED_INT(d1) || d1->type != STRADA_HASH) continue;
            const char *vn = ast_str(d1, "name");
            if (vn && strcmp(vn, name) == 0) return 1;
        }
    }
    else if (t == NI_INCREMENT) tg = ast_get(n, "operand");
    else if (t == NI_REGEX_SUBST) tg = ast_get(n, "target");
    else if (t == NI_CALL) {
        const char *cn = ast_str(n, "name");
        if (cn && (strcmp(cn, "chomp") == 0 || strcmp(cn, "chop") == 0)) {
            StradaValue *ca = ast_get(n, "args");
            tg = ast_arr_get(ca, 0);
        } else if (cn && strcmp(cn, "substr") == 0 && ast_int(n, "arg_count") >= 4) {
            tg = ast_arr_get(ast_get(n, "args"), 0);
        }
    }
    if (tg) {
        StradaValue *td = ast_deref(tg);
        if (td && !STRADA_IS_TAGGED_INT(td) && (int)ast_int(td, "type") == NI_VARIABLE) {
            const char *tn = ast_str(td, "name");
            const char *ts = ast_str(td, "sigil");
            if (tn && strcmp(tn, name) == 0 && (!ts || !ts[0] || ts[0] == '$')) return 1;
        }
    }
    StradaHash *hv = n->value.hv;
    for (size_t i = 0; hv && i < hv->next_slot; i++) {
        if (!hv->entries[i].key || !hv->entries[i].value) continue;
        StradaValue *cv = hv->entries[i].value;
        if (STRADA_IS_TAGGED_INT(cv)) continue;
        if (cv->type == STRADA_HASH || cv->type == STRADA_ARRAY || cv->type == STRADA_REF)
            if (vm_node_writes_var(cv, name, depth + 1)) return 1;
    }
    return 0;
}

/* Does the program call tie() anywhere? (the compiled backend's Semantic
 * `uses_tie`; foreach does not restore its loop variable in such programs) */
static int g_vm_uses_tie = 0;
static int vm_ast_uses_tie(StradaValue *n, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || depth > 4000) return 0;
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_ast_uses_tie(av->elements[av->head + i], depth + 1)) return 1;
        return 0;
    }
    if (n->type != STRADA_HASH) return 0;
    if ((int)ast_int(n, "type") == NI_CALL) {
        const char *cn = ast_str(n, "name");
        if (cn && strcmp(cn, "tie") == 0) return 1;
    }
    StradaHash *hv = n->value.hv;
    for (size_t i = 0; hv && i < hv->next_slot; i++) {
        if (!hv->entries[i].key || !hv->entries[i].value) continue;
        StradaValue *cv = hv->entries[i].value;
        if (STRADA_IS_TAGGED_INT(cv)) continue;
        if (cv->type == STRADA_HASH || cv->type == STRADA_ARRAY || cv->type == STRADA_REF)
            if (vm_ast_uses_tie(cv, depth + 1)) return 1;
    }
    return 0;
}

/* A one-character single-quoted literal stored into an int is its character
 * code ('(' -> 40), as in the compiled backend (has_char_code). */
static int vm_try_char_code(CompCtx *ctx, StradaValue *v) {
    StradaValue *d = ast_deref(v);
    if (!d || STRADA_IS_TAGGED_INT(d) || (int)ast_int(d, "type") != NI_STR_LITERAL) return 0;
    if (ast_int(d, "has_char_code") != 1) return 0;
    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
    vm_chunk_emit_i64(ctx->chunk, ast_int(d, "char_code"));
    return 1;
}

static int vm_is_splice_call(StradaValue *v) {
    StradaValue *d = ast_deref(v);
    if (!d || STRADA_IS_TAGGED_INT(d) || (int)ast_int(d, "type") != NI_CALL) return 0;
    const char *n = ast_str(d, "name");
    return n && strcmp(n, "splice") == 0;
}

/* $_ stands for element idx_slot of arr_slot (tp_loops in AST.strada). */
static void emit_topic_home(CompCtx *ctx, int arr_slot, int idx_slot) {
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
    vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_TOPIC_HOME); vm_chunk_emit(ctx->chunk, 2);
    vm_chunk_emit(ctx->chunk, OP_POP);
}

static int g_prog_dtor;
static void emit_local_restore(VMChunk *chunk, const char *lr_name) {
    if (strcmp(lr_name, "__HASH_ELEM__") == 0) {
        vm_chunk_emit(chunk, OP_RESTORE_HASH_ELEM);
    } else {
        size_t key_idx = vm_chunk_add_str_const(chunk, lr_name);
        vm_chunk_emit(chunk, OP_RESTORE_GLOBAL);
        vm_chunk_emit_u16(chunk, (uint16_t)key_idx);
    }
}

static void emit_clear_locals_range(VMChunk *chunk, int from_lc, int to_lc) {
    if (to_lc > from_lc && from_lc >= 0 && to_lc <= 0xFFFF) {
        vm_chunk_emit(chunk, OP_CLEAR_LOCALS);
        vm_chunk_emit_u16(chunk, (uint16_t)from_lc);
        vm_chunk_emit_u16(chunk, (uint16_t)to_lc);
    }
}

/* the same on the way into a catch (OP_CLEAR_LOCALS with the high bit): what
 * a DESTROY throws there is dropped */
static void emit_clear_locals_unwind(VMChunk *chunk, int from_lc, int to_lc) {
    if (!g_prog_dtor || to_lc >= 0x8000) { emit_clear_locals_range(chunk, from_lc, to_lc); return; }
    if (to_lc > from_lc && from_lc >= 0) {
        vm_chunk_emit(chunk, OP_CLEAR_LOCALS);
        vm_chunk_emit_u16(chunk, (uint16_t)from_lc);
        vm_chunk_emit_u16(chunk, (uint16_t)(to_lc | 0x8000));
    }
}

static void emit_reset_store_local(CompCtx *ctx, int slot) {
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
}

/* Extract container and key/index expressions from subscript or hash access nodes */
/* Does C source CODE contain NAME as an identifier token? */
static int vm_code_names_ident(const char *code, const char *name) {
    if (!code || !name || !name[0]) return 0;
    size_t nl = strlen(name);
    for (const char *p = strstr(code, name); p; p = strstr(p + 1, name)) {
        char before = (p == code) ? ' ' : p[-1];
        char after = p[nl];
        int bw = isalnum((unsigned char)before) || before == '_';
        int aw = isalnum((unsigned char)after) || after == '_';
        if (!bw && !aw) return 1;
    }
    return 0;
}

static int extract_cont_idx(StradaValue *node, int *is_hash, StradaValue **cont_node, StradaValue **idx_node) {
    int nt = (node && !STRADA_IS_TAGGED_INT(node)) ? (int)ast_int(node, "type") : 0;
    if (nt == NI_HASH_ACCESS) {
        *is_hash = 1;
        *cont_node = ast_get(node, "hash");
        *idx_node = ast_get(node, "key");
        return 1;
    } else if (nt == NI_DEREF_HASH) {
        *is_hash = 1;
        *cont_node = ast_get(node, "ref");
        if (!*cont_node) *cont_node = ast_get(node, "target");
        *idx_node = ast_get(node, "key");
        return 1;
    } else if (nt == NI_SUBSCRIPT) {
        *is_hash = 0;
        *cont_node = ast_get(node, "array");
        *idx_node = ast_get(node, "index");
        return 1;
    } else if (nt == NI_DEREF_ARRAY) {
        *is_hash = 0;
        *cont_node = ast_get(node, "ref");
        if (!*cont_node) *cont_node = ast_get(node, "target");
        *idx_node = ast_get(node, "index");
        return 1;
    }
    return 0;
}

static size_t emit_patch_u16(CompCtx *ctx) {
    size_t off = ctx->chunk->code_len;
    vm_chunk_emit_u16(ctx->chunk, 0);
    return off;
}

static void patch_u16(CompCtx *ctx, size_t off, uint16_t val) {
    ctx->chunk->code[off] = val & 0xFF;
    ctx->chunk->code[off+1] = (val >> 8) & 0xFF;
}

/* Forward declarations */
static void compile_expr(CompCtx *ctx, StradaValue *node);
static void compile_viv_target_container(CompCtx *ctx, StradaValue *target, StradaValue *cont, int is_hash);

/* Set per program: does any package declare `use overload`? String builtins
 * then emit OP_STR_OV after their string operands so an object with a ""
 * overload is seen as its string (programs without overloads pay nothing). */
static int g_prog_has_overloads;
static int g_prog_has_private = 0;   /* a `private func` outside package main */
/* The program defines a DESTROY: statements end with OP_DTOR_POLL, so the VM
 * destroys an object when its last reference goes (vm_dz_* in vm.c). */
static int g_prog_dtor = 0;
static int ast_program_has_destroy(StradaValue *ast) {
    StradaValue *fns = ast_deref(ast_get(ast, "functions"));
    if (!fns || STRADA_IS_TAGGED_INT(fns) || fns->type != STRADA_ARRAY) return 0;
    for (size_t i = 0; i < fns->value.av->size; i++) {
        StradaValue *f = ast_deref(strada_array_get(fns->value.av, (int64_t)i));
        if (!f || STRADA_IS_TAGGED_INT(f) || f->type != STRADA_HASH) continue;
        const char *nm = ast_str(f, "name");
        if (nm && strstr(nm, "DESTROY")) return 1;
    }
    return 0;
}

/* The operands of a `.` chain, left to right, through nested `.` on either
 * side (concatenation of plain strings is associative). 0 when there are
 * more than max. */
static int collect_concat_leaves(StradaValue *node, StradaValue **out, int *n, int max) {
    StradaValue *nd = ast_deref(node);
    if (nd && !STRADA_IS_TAGGED_INT(nd) && (int)ast_int(nd, "type") == NI_BINARY_OP &&
        ast_op_code(nd) == OP_AST_CONCAT && ast_int(nd, "list_or_empty") != 1) {
        return collect_concat_leaves(ast_get(nd, "left"), out, n, max) &&
               collect_concat_leaves(ast_get(nd, "right"), out, n, max);
    }
    if (*n >= max) return 0;
    out[(*n)++] = node;
    return 1;
}

static int ast_program_has_overloads(StradaValue *ast) {
    StradaValue *packages = ast_deref(ast_get(ast, "packages"));
    if (packages && !STRADA_IS_TAGGED_INT(packages) && packages->type == STRADA_ARRAY) {
        for (size_t p = 0; p < packages->value.av->size; p++) {
            StradaValue *pkg = ast_deref(strada_array_get(packages->value.av, p));
            if (!pkg || STRADA_IS_TAGGED_INT(pkg) || pkg->type != STRADA_HASH) continue;
            StradaValue *ovs = ast_deref(ast_get(pkg, "overloads"));
            if (ovs && !STRADA_IS_TAGGED_INT(ovs) && ovs->type == STRADA_ARRAY && ovs->value.av->size > 0)
                return 1;
        }
    }
    StradaValue *po = ast_deref(ast_get(ast, "overloads"));
    if (po && !STRADA_IS_TAGGED_INT(po) && po->type == STRADA_HASH && po->value.hv->num_entries > 0) return 1;
    return 0;
}

static void emit_str_ov(CompCtx *ctx) {
    if (g_prog_has_overloads) vm_chunk_emit(ctx->chunk, OP_STR_OV);
}

/* a number operand of an opcode that reads integers: an object's 0+ */
static void compile_int_operand(CompCtx *ctx, StradaValue *node) {
    compile_expr(ctx, node);
    if (g_prog_has_overloads) vm_chunk_emit(ctx->chunk, OP_CAST_INT);
}

/* compile_expr for an operand used as a string */
static void compile_str_expr(CompCtx *ctx, StradaValue *node) {
    compile_expr(ctx, node);
    emit_str_ov(ctx);
}

/* a subscript: hash keys are strings */
/* a subscript (hash key / array index): OP_HASH_* and OP_ARRAY_GET/SET
 * convert an object key or index at run time, so nothing is emitted */
static void compile_idx_expr(CompCtx *ctx, StradaValue *node, int is_hash) {
    (void)is_hash;
    compile_expr(ctx, node);
}

/* split's pattern, rewritten as in the compiled backend (CodeGenBuiltins):
 * a /regex/ literal's i/x/s/m flags become an inline (?flags) prefix, `/^/`
 * means /^/m, and `/ /` is a single-space separator (only the string " " is
 * awk mode). */
static int compile_rx_dynamic_pattern(CompCtx *ctx, StradaValue *owner, const char *p, size_t len, const char *flags);
static int compile_regex_list(CompCtx *ctx, StradaValue *node);
static void compile_split_pattern(CompCtx *ctx, StradaValue *pat) {
    if (pat && !STRADA_IS_TAGGED_INT(pat) && (int)ast_int(pat, "type") == NI_STR_LITERAL
        && ast_int(pat, "is_regex") != 0) {
        size_t vlen = 0;
        const char *val = ast_str_len(pat, "value", &vlen);
        const char *fl = ast_str(pat, "regex_flags");
        /* split(/$sep/, ...): interpolated pattern */
        if (compile_rx_dynamic_pattern(ctx, pat, val, vlen, fl)) return;
        char inl[8]; size_t ni = 0;
        for (const char *f = fl ? fl : ""; *f && ni < 5; f++)
            if (*f == 'i' || *f == 'x' || *f == 's' || *f == 'm') inl[ni++] = *f;
        inl[ni] = '\0';
        if (vlen == 1 && val[0] == '^' && !strchr(inl, 'm')) { inl[ni++] = 'm'; inl[ni] = '\0'; }
        const char *out = NULL; size_t olen = 0; char *buf = NULL;
        if (ni > 0) {
            buf = (char *)malloc(vlen + ni + 4);
            if (!buf) { compile_expr(ctx, pat); return; }
            olen = (size_t)sprintf(buf, "(?%s)", inl);
            memcpy(buf + olen, val, vlen); olen += vlen;
            out = buf;
        } else if (vlen == 1 && val[0] == ' ') {
            out = "[ ]"; olen = 3;
        }
        if (out) {
            size_t idx = vm_chunk_add_str_const_len(ctx->chunk, out, olen);
            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx);
            free(buf);
            return;
        }
    }
    compile_str_expr(ctx, pat);
}
static void compile_tr(CompCtx *ctx, StradaValue *node);
static size_t add_pattern_const(CompCtx *ctx, const char *pattern, size_t pat_len, const char *flags);
static void compile_stmt(CompCtx *ctx, StradaValue *node);
static int vm_bless_arg_is_fresh(CompCtx *ctx, StradaValue *arg);
static const char *g_vm_src_file = NULL;
static void compile_list_src(CompCtx *ctx, StradaValue *e);
static int vm_is_hash_sigil_node(StradaValue *e);
static int vm_array_flatten_kind(CompCtx *ctx, StradaValue *elem);

/* The slot of the lexical $_ (a map / grep block's element); not the @_ of a
 * function without a parameter list, which the block can use. */
static int ctx_find_topic_local(CompCtx *ctx) {
    for (int i = ctx->local_count - 1; i >= 0; i--)
        if (ctx->local_sigils[i] == '$' && strcmp(ctx->local_names[i], "_") == 0) return i;
    return -1;
}
/* @h{...} and @{$r}{...} name a hash: the source node of a hash slice is
 * written with '@' (compiled as the array it is not, a package hash was not
 * found and a reference was "Not an ARRAY reference"). */
static void vm_hash_slice_source(StradaValue *slice) {
    StradaValue *hs = ast_deref(ast_get(slice, "source"));
    if (!hs || STRADA_IS_TAGGED_INT(hs) || hs->type != STRADA_HASH) return;
    int t = (int)ast_int(hs, "type");
    if (t != NI_VARIABLE && t != NI_DEREF_SCALAR) return;
    if (ast_str(hs, "sigil") && ast_str(hs, "sigil")[0] == '@')
        strada_hash_set_take(hs->value.hv, "sigil", strada_new_str("%"));
}
static int vm_tern_has_builtin_branch(CompCtx *ctx, StradaValue *n);
static int vm_ucall_kind(CompCtx *ctx, StradaValue *n);

/* ===== Generated constructors at the call site (BUILTIN_CTOR_NEW) =====
 * Pkg::new("k1", v1, ...) whose target is the constructor Parser.strada
 * generates for `has` attributes (flush_has_constructor) is built in one
 * step when every key is a string literal, no value can be a list, every
 * default in the constructor is a literal, and no required attribute is
 * left out. The steps are read from the generated code itself, so any
 * shape this does not recognize keeps the call. */

static StradaValue *ctor_n(StradaValue *n) {
    n = ast_deref(n);
    return (n && !STRADA_IS_TAGGED_INT(n) && n->type == STRADA_HASH) ? n : NULL;
}
static int ctor_is(StradaValue *n, int t) { return n && (int)ast_int(n, "type") == t; }

/* $self{"NAME"} -> NAME */
static const char *ctor_self_key(StradaValue *n) {
    n = ctor_n(n);
    if (!ctor_is(n, NI_HASH_ACCESS)) return NULL;
    StradaValue *h = ctor_n(ast_get(n, "hash")), *k = ctor_n(ast_get(n, "key"));
    if (!ctor_is(h, NI_VARIABLE) || strcmp(ast_str(h, "name"), "self") != 0) return NULL;
    if (!ctor_is(k, NI_STR_LITERAL)) return NULL;
    return ast_str(k, "value");
}

static int ctor_literal(StradaValue *n, VMValue *out) {
    n = ctor_n(n);
    if (ctor_is(n, NI_INT_LITERAL)) {
        StradaValue *lv = ast_get(n, "value");
        if (lv && !STRADA_IS_TAGGED_INT(lv) && lv->type == STRADA_STR) {
            const char *t = lv->value.pv;
            size_t tl = t ? strlen(t) : 0;
            if (tl == 0 || tl > 15) return 0;
            for (size_t q = 0; q < tl; q++) if (t[q] < '0' || t[q] > '9') return 0;
        }
        int64_t iv = ast_int(n, "value");
        if (iv < -(1LL << 40) || iv > (1LL << 40)) return 0;
        *out = VM_MAKE_INT(iv);
        return 1;
    }
    if (ctor_is(n, NI_NUM_LITERAL)) {
        StradaValue *v = ast_get(n, "value");
        double d;
        if (v && !STRADA_IS_TAGGED_INT(v)) {
            if (v->type == STRADA_STR && v->value.pv) d = strtod(v->value.pv, NULL);
            else d = strada_to_num(v);
        } else {
            d = (double)ast_int(n, "value");
        }
        *out = VM_MAKE_FLOAT(d);
        return 1;
    }
    if (ctor_is(n, NI_STR_LITERAL) && (int)ast_int(n, "has_char_code") != 1) {
        size_t vl = 0;
        const char *v = ast_str_len(n, "value", &vl);
        *out = vm_const_str_new(v ? v : "", v ? vl : 0);
        return 1;
    }
    return 0;
}

static int ctor_name_in(const char **names, int n, const char *nm) {
    for (int i = 0; i < n; i++) if (strcmp(names[i], nm) == 0) return i;
    return -1;
}

static int try_inline_ctor(CompCtx *ctx, int fidx, StradaValue *args, int argc) {
    if (!g_vm_whole_program || g_prog_has_overloads || g_vm_ctor_inline_off || !g_vm_ast_funcs) return 0;
    if (argc % 2 != 0 || argc > 128) return 0;
    const char *cname = ctx->prog->funcs[fidx].name;
    if (!cname) return 0;
    StradaValue *fn = NULL;
    for (int i = 0; i < g_vm_ast_func_count; i++) {
        StradaValue *f = ctor_n(ast_arr_get(g_vm_ast_funcs, i));
        if (!f || strcmp(ast_str(f, "name"), cname) != 0) continue;
        if (fn) return 0;
        fn = f;
    }
    if (!fn || (int)ast_int(fn, "is_synthesized") != 1 || strcmp(ast_str(fn, "bare_name"), "new") != 0) return 0;

    /* entries of the new hash: the call's distinct keys in order, then
     * the defaulted ones; present[] holds them, slot = position */
    const char *present[200];
    size_t present_len[200];
    int npresent = 0;
    uint16_t pair_slot[64];
    for (int i = 0; i < argc; i += 2) {
        StradaValue *k = ctor_n(ast_arr_get(args, i)), *v = ctor_n(ast_arr_get(args, i + 1));
        if (!ctor_is(k, NI_STR_LITERAL) || !v || ctor_is(v, NI_SPREAD)) return 0;
        size_t kl = 0;
        const char *ks = ast_str_len(k, "value", &kl);
        if (!ks || strlen(ks) != kl) return 0;
        if (vm_array_flatten_kind(ctx, v) >= 1) return 0;
        int uk = vm_ucall_kind(ctx, v);
        if (uk == 1 || uk == 2) return 0;
        int at = ctor_name_in(present, npresent, ks);
        if (at < 0) { at = npresent; present[npresent] = ks; present_len[npresent] = kl; npresent++; }
        pair_slot[i / 2] = (uint16_t)at;
    }

    StradaValue *body = ctor_n(ast_get(fn, "body"));
    if (!body) return 0;
    StradaValue *stmts = ast_get(body, "statements");
    int count = (int)ast_int(body, "statement_count");
    if (count < 4) return 0;
    StradaValue *s0 = ctor_n(ast_arr_get(stmts, 0)), *s1 = ctor_n(ast_arr_get(stmts, 1));
    StradaValue *s2 = ctor_n(ast_arr_get(stmts, 2)), *sl = ctor_n(ast_arr_get(stmts, count - 1));
    if (!ctor_is(s0, NI_VAR_DECL) || strcmp(ast_str(s0, "name"), "self") != 0) return 0;
    if (!ctor_is(s1, NI_VAR_DECL) || strcmp(ast_str(s1, "name"), "__i") != 0) return 0;
    if (!ctor_is(s2, NI_WHILE_STMT) || !ctor_is(sl, NI_RETURN_STMT)) return 0;
    StradaValue *bl = ctor_n(ast_get(sl, "value"));
    if (!ctor_is(bl, NI_CALL) || strcmp(ast_str(bl, "name"), "bless") != 0 || (int)ast_int(bl, "arg_count") != 2) return 0;
    StradaValue *bcls = ctor_n(ast_arr_get(ast_get(bl, "args"), 1));
    if (!ctor_is(bcls, NI_STR_LITERAL)) return 0;
    const char *cls = ast_str(bcls, "value");
    if (!cls || !cls[0]) return 0;

    VMCtorStep steps[400];
    int nsteps = 0;
    int ok = 1;
    for (int i = 3; ok && i < count - 1; i++) {
        StradaValue *st = ctor_n(ast_arr_get(stmts, i));
        if (nsteps >= 400 || npresent >= 200) { ok = 0; break; }
        if (ctor_is(st, NI_EXPR_STMT)) {
            /* $self{A} = $self{A} // LITERAL */
            StradaValue *as = ctor_n(ast_get(st, "expr"));
            StradaValue *rhs = as ? ctor_n(ast_get(as, "value")) : NULL;
            const char *a = ctor_is(as, NI_ASSIGN) && strcmp(ast_str(as, "op"), "=") == 0 ? ctor_self_key(ast_get(as, "target")) : NULL;
            const char *b = ctor_is(rhs, NI_BINARY_OP) && strcmp(ast_str(rhs, "op"), "//") == 0 ? ctor_self_key(ast_get(rhs, "left")) : NULL;
            VMValue dv;
            if (!a || !b || strcmp(a, b) != 0 || !ctor_literal(ast_get(rhs, "right"), &dv)) { ok = 0; break; }
            int at = ctor_name_in(present, npresent, a);
            steps[nsteps].def = dv;
            if (at >= 0) {
                steps[nsteps].op = VM_CTOR_IF_UNDEF;
            } else {
                steps[nsteps].op = VM_CTOR_DEFAULT;
                at = npresent;
                present[npresent] = a; present_len[npresent] = strlen(a); npresent++;
            }
            steps[nsteps].slot = (uint16_t)at;
            nsteps++;
            continue;
        }
        if (ctor_is(st, NI_IF_STMT) && (int)ast_int(st, "elsif_count") == 0 && !ctor_n(ast_get(st, "else_block"))) {
            StradaValue *c = ctor_n(ast_get(st, "condition"));
            if (ctor_is(c, NI_UNARY_OP) && strcmp(ast_str(c, "op"), "!") == 0) {
                /* if (!exists(%self, A)) { throw ... }: A must be there */
                StradaValue *ex = ctor_n(ast_get(c, "operand"));
                StradaValue *ea = ex ? ast_get(ex, "args") : NULL;
                StradaValue *e1 = ea ? ctor_n(ast_arr_get(ea, 1)) : NULL;
                if (!ctor_is(ex, NI_CALL) || strcmp(ast_str(ex, "name"), "exists") != 0 ||
                    (int)ast_int(ex, "arg_count") != 2 || !ctor_is(e1, NI_STR_LITERAL) ||
                    ctor_name_in(present, npresent, ast_str(e1, "value")) < 0) { ok = 0; break; }
                continue;
            }
            if (ctor_is(c, NI_CALL) && strcmp(ast_str(c, "name"), "defined") == 0 && (int)ast_int(c, "arg_count") == 1) {
                /* if (defined($self{A})) { $self{A} = int($self{A}) | 0 + $self{A}; } */
                const char *a = ctor_self_key(ast_arr_get(ast_get(c, "args"), 0));
                StradaValue *tb = ctor_n(ast_get(st, "then_block"));
                StradaValue *es = (tb && (int)ast_int(tb, "statement_count") == 1) ? ctor_n(ast_arr_get(ast_get(tb, "statements"), 0)) : NULL;
                StradaValue *as = ctor_is(es, NI_EXPR_STMT) ? ctor_n(ast_get(es, "expr")) : NULL;
                StradaValue *rhs = as ? ctor_n(ast_get(as, "value")) : NULL;
                const char *t = ctor_is(as, NI_ASSIGN) && strcmp(ast_str(as, "op"), "=") == 0 ? ctor_self_key(ast_get(as, "target")) : NULL;
                if (!a || !t || strcmp(a, t) != 0 || !rhs) { ok = 0; break; }
                int op = 0;
                if (ctor_is(rhs, NI_CALL) && strcmp(ast_str(rhs, "name"), "int") == 0 && (int)ast_int(rhs, "arg_count") == 1) {
                    const char *r = ctor_self_key(ast_arr_get(ast_get(rhs, "args"), 0));
                    if (r && strcmp(r, a) == 0) op = VM_CTOR_CAST_INT;
                } else if (ctor_is(rhs, NI_BINARY_OP) && strcmp(ast_str(rhs, "op"), "+") == 0) {
                    StradaValue *l = ctor_n(ast_get(rhs, "left"));
                    const char *r = ctor_self_key(ast_get(rhs, "right"));
                    if (ctor_is(l, NI_INT_LITERAL) && ast_int(l, "value") == 0 && r && strcmp(r, a) == 0) op = VM_CTOR_CAST_NUM;
                }
                if (!op) { ok = 0; break; }
                int at = ctor_name_in(present, npresent, a);
                if (at >= 0) {
                    steps[nsteps].def = VM_UNDEF_VAL;
                    steps[nsteps].op = (uint8_t)op;
                    steps[nsteps].slot = (uint16_t)at;
                    nsteps++;
                }
                continue;
            }
        }
        ok = 0;
    }
    if (!ok) {
        for (int i = 0; i < nsteps; i++) {
            if (VM_IS_PTR(steps[i].def) && VM_PTR_TYPE(steps[i].def) == VM_OBJ_STR)
                free((char*)VM_TO_PTR(steps[i].def) - offsetof(VMConstString, str));
        }
        return 0;
    }

    VMProgram *p = ctx->prog;
    p->ctor_descs = realloc(p->ctor_descs, (size_t)(p->ctor_desc_count + 1) * sizeof(VMCtorDesc));
    VMCtorDesc *d = &p->ctor_descs[p->ctor_desc_count];
    d->cls = strdup(cls);
    d->npairs = argc / 2;
    d->pair_slot = malloc((size_t)(d->npairs > 0 ? d->npairs : 1) * sizeof(uint16_t));
    memcpy(d->pair_slot, pair_slot, (size_t)d->npairs * sizeof(uint16_t));
    d->nkeys = npresent;
    d->keys = malloc((size_t)(npresent > 0 ? npresent : 1) * sizeof(VMValue));
    for (int i = 0; i < npresent; i++) d->keys[i] = vm_const_str_new(present[i], present_len[i]);
    d->nsteps = nsteps;
    d->steps = malloc((size_t)(nsteps > 0 ? nsteps : 1) * sizeof(VMCtorStep));
    memcpy(d->steps, steps, (size_t)nsteps * sizeof(VMCtorStep));
    emit_push_int(ctx->chunk, p->ctor_desc_count);
    p->ctor_desc_count++;
    for (int i = 1; i < argc; i += 2) compile_expr(ctx, ast_arr_get(args, i));
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_CTOR_NEW);
    vm_chunk_emit(ctx->chunk, (uint8_t)(argc / 2 + 1));
    return 1;
}
static int compile_ucall_as_list(CompCtx *ctx, StradaValue *expr);
static void compile_expr_in_ctx(CompCtx *ctx, StradaValue *expr, int call_ctx);
static void compile_block(CompCtx *ctx, StradaValue *block);
static void compile_map_expr(CompCtx *ctx, StradaValue *node);
static void compile_grep_expr(CompCtx *ctx, StradaValue *node);
static void compile_sort_expr(CompCtx *ctx, StradaValue *node);
static VMNativeEntry *vm_find_native(VMProgram *prog, const char *name);

static int loop_in_chain(LoopCtx *chain, LoopCtx *target) {
    for (LoopCtx *cur = chain; cur != NULL; cur = cur->parent) {
        if (cur == target) return 1;
    }
    return 0;
}

static void ctx_push_local_restore(CompCtx *ctx, const char *key) {
    if (ctx->local_restore_count >= ctx->local_restore_cap) {
        int ncap = ctx->local_restore_cap ? ctx->local_restore_cap * 2 : 32;
        ctx->local_restores = realloc(ctx->local_restores, (size_t)ncap * sizeof(char *));
        ctx->local_restore_cap = ncap;
    }
    ctx->local_restores[ctx->local_restore_count++] = strdup(key);
}

static void ctx_free_local_restores(CompCtx *ctx) {
    for (int i = 0; i < ctx->local_restore_count; i++) free(ctx->local_restores[i]);
    free(ctx->local_restores);
    ctx->local_restores = NULL;
    ctx->local_restore_count = 0;
    ctx->local_restore_cap = 0;
}

static char **ctx_snapshot_local_restores(CompCtx *ctx, int count, char **stack_buf, size_t stack_len) {
    if (count <= 0) return NULL;
    char **ptrs = ((size_t)count <= stack_len) ? stack_buf : malloc((size_t)count * sizeof(char *));
    memcpy(ptrs, ctx->local_restores, (size_t)count * sizeof(char *));
    return ptrs;
}

/* The finally block of a try that a return / next / last / goto leaves,
 * compiled at the jump: it sees the variables in scope at the try, not the
 * ones declared since (their slots stay in use). */
static char vm_hidden_name[] = "\1";
static void compile_left_finally(CompCtx *ctx, TryCtx *tc) {
    int from = tc->local_count, to = ctx->local_count;
    char *names[256];
    for (int i = from; i < to; i++) { names[i] = ctx->local_names[i]; ctx->local_names[i] = vm_hidden_name; }
    compile_block(ctx, tc->finally_block);
    for (int i = from; i < to; i++) ctx->local_names[i] = names[i];
}

/* Unwind all active try/finally contexts and local saves in the current function
 * before OP_RETURN. Expects return value on VM stack top, leaves it there. */
static void emit_try_unwind_for_return(CompCtx *ctx) {
    int saved_lr_count = ctx->local_restore_count;
    char *lr_sbuf[32];
    char **saved_lr_ptrs = ctx_snapshot_local_restores(ctx, saved_lr_count, lr_sbuf, 32);
    int cur_lr = saved_lr_count;

    if (!ctx->try_ctx) {
        while (cur_lr > 0) {
            emit_local_restore(ctx->chunk, saved_lr_ptrs[--cur_lr]);
        }
        if (saved_lr_ptrs && saved_lr_ptrs != lr_sbuf) free(saved_lr_ptrs);
        return;
    }

    int any_finally = 0;
    for (TryCtx *tc = ctx->try_ctx; tc != NULL; tc = tc->parent) {
        if (tc->finally_block) { any_finally = 1; break; }
    }
    int ret_slot = -1, note_slot = -1;
    if (any_finally) {
        ret_slot = ctx_get_or_add_local(ctx, "__ret_tmp", '$');
        emit_reset_store_local(ctx, ret_slot);
        note_slot = ctx_get_or_add_local(ctx, "__ret_note", '$');
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)ret_slot);
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_LIST_NOTE);
        vm_chunk_emit(ctx->chunk, 1);
        emit_reset_store_local(ctx, note_slot);
    }

    TryCtx *saved_try = ctx->try_ctx;
    int saved_sd = ctx->scope_depth;
    for (TryCtx *tc = saved_try; tc != NULL; tc = tc->parent) {
        while (cur_lr > tc->local_restore_depth) {
            emit_local_restore(ctx->chunk, saved_lr_ptrs[--cur_lr]);
        }
        for (int h = 0; h < tc->handlers_active; h++) {
            vm_chunk_emit(ctx->chunk, OP_TRY_END);
        }
        if (tc->finally_block) {
            ctx->try_ctx = tc->parent;
            ctx->local_restore_count = cur_lr;
            ctx->scope_depth = tc->enclosing_scope_depth;
            for (int j = cur_lr; j < saved_lr_count; j++) ctx->local_restores[j] = NULL;
            compile_left_finally(ctx, tc);
        }
    }
    ctx->scope_depth = saved_sd;
    ctx->try_ctx = saved_try;
    ctx->local_restore_count = saved_lr_count;
    if (saved_lr_count > 0) {
        memcpy(ctx->local_restores, saved_lr_ptrs, (size_t)saved_lr_count * sizeof(char *));
    }
    while (cur_lr > 0) {
        emit_local_restore(ctx->chunk, saved_lr_ptrs[--cur_lr]);
    }
    if (saved_lr_ptrs && saved_lr_ptrs != lr_sbuf) free(saved_lr_ptrs);
    if (any_finally) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)ret_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)note_slot);
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_LIST_NOTE);
        vm_chunk_emit(ctx->chunk, 2);
    }
}

/* Unwind active try/finally contexts and local saves nested inside `target` loop before last/next/redo. */
static void emit_try_unwind_for_loop(CompCtx *ctx, LoopCtx *target) {
    if (!target) return;
    int saved_lr_count = ctx->local_restore_count;
    char *lr_sbuf[32];
    char **saved_lr_ptrs = ctx_snapshot_local_restores(ctx, saved_lr_count, lr_sbuf, 32);
    int cur_lr = saved_lr_count;

    if (ctx->try_ctx) {
        TryCtx *saved_try = ctx->try_ctx;
        int saved_sd = ctx->scope_depth;
        for (TryCtx *tc = saved_try; tc != NULL && loop_in_chain(tc->enclosing_loop, target); tc = tc->parent) {
            while (cur_lr > tc->local_restore_depth && cur_lr > target->local_restore_depth) {
                emit_local_restore(ctx->chunk, saved_lr_ptrs[--cur_lr]);
            }
            for (int h = 0; h < tc->handlers_active; h++) {
                vm_chunk_emit(ctx->chunk, OP_TRY_END);
            }
            if (tc->finally_block) {
                ctx->try_ctx = tc->parent;
                ctx->local_restore_count = cur_lr;
                ctx->scope_depth = tc->enclosing_scope_depth;
                for (int j = cur_lr; j < saved_lr_count; j++) ctx->local_restores[j] = NULL;
                compile_left_finally(ctx, tc);
            }
        }
        ctx->scope_depth = saved_sd;
        ctx->try_ctx = saved_try;
        ctx->local_restore_count = saved_lr_count;
        if (saved_lr_count > 0) {
            memcpy(ctx->local_restores, saved_lr_ptrs, (size_t)saved_lr_count * sizeof(char *));
        }
    }
    while (cur_lr > target->local_restore_depth) {
        emit_local_restore(ctx->chunk, saved_lr_ptrs[--cur_lr]);
    }
    if (saved_lr_ptrs && saved_lr_ptrs != lr_sbuf) free(saved_lr_ptrs);
}

static VMLabelDef *vm_ctx_find_label(CompCtx *ctx, const char *name) {
    if (!name || !name[0]) return NULL;
    for (int i = 0; i < ctx->label_count; i++) {
        if (ctx->labels[i].name && strcmp(ctx->labels[i].name, name) == 0) {
            return &ctx->labels[i];
        }
    }
    return NULL;
}

static VMLabelDef *vm_ctx_ensure_label(CompCtx *ctx, const char *name) {
    VMLabelDef *existing = vm_ctx_find_label(ctx, name);
    if (existing) return existing;
    if (ctx->label_count >= ctx->label_cap) {
        ctx->label_cap = ctx->label_cap ? ctx->label_cap * 2 : 16;
        ctx->labels = realloc(ctx->labels, (size_t)ctx->label_cap * sizeof(VMLabelDef));
    }
    VMLabelDef *lbl = &ctx->labels[ctx->label_count++];
    memset(lbl, 0, sizeof(*lbl));
    lbl->name = strdup(name);
    return lbl;
}

static void vm_label_record_scope(VMLabelDef *lbl, void **scope_stack, int scope_d) {
    int n = scope_d < VM_MAX_GOTO_SCOPE ? scope_d : VM_MAX_GOTO_SCOPE;
    lbl->scope_depth = n;
    for (int i = 0; i < n; i++) {
        lbl->scope_path[i] = scope_stack[i];
    }
}

static int ast_may_box_locals(StradaValue *node, int depth) {
    if (!node || STRADA_IS_TAGGED_INT(node)) return 0;
    if (depth >= 63) return 1;
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node)) return 0;
    if (node->type == STRADA_ARRAY) {
        StradaArray *av = node->value.av;
        if (!av) return 0;
        int len = strada_array_length(av);
        for (int i = 0; i < len; i++) {
            if (ast_may_box_locals(strada_array_get(av, i), depth + 1)) return 1;
        }
        return 0;
    }
    if (node->type != STRADA_HASH || !node->value.hv) return 0;
    int type = (int)ast_int(node, "type");
    if (type == NI_ANON_FUNC || type == NI_ASYNC_FUNC || type == NI_REF || type == NI_SORT) {
        return 1;
    }
    if (type == NI_UNARY_OP) {
        const char *op = ast_str(node, "op");
        if (op && op[0] == '\\') return 1;
    } else if (type == NI_CALL) {
        const char *name = ast_str(node, "name");
        if (name && (strcmp(name, "tie") == 0 || strcmp(name, "refto") == 0)) return 1;
    }
    StradaHash *hv = node->value.hv;
    for (size_t i = 0; i < hv->next_slot; i++) {
        if (hv->entries[i].key != NULL && ast_may_box_locals(hv->entries[i].value, depth + 1)) {
            return 1;
        }
    }
    return 0;
}

static int prescan_vm_labels_ex(CompCtx *ctx, StradaValue *node, int try_h, int local_d,
                                void **scope_stack, int scope_d) {
    if (!node || STRADA_IS_TAGGED_INT(node)) return local_d;
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node)) return local_d;
    if (node->type == STRADA_ARRAY) {
        StradaArray *av = node->value.av;
        if (av) {
            int len = strada_array_length(av);
            for (int i = 0; i < len; i++) {
                prescan_vm_labels_ex(ctx, strada_array_get(av, i), try_h, local_d, scope_stack, scope_d);
            }
        }
        return local_d;
    }
    if (node->type != STRADA_HASH) return local_d;

    int type = (int)ast_int(node, "type");
    switch (type) {
    case NI_ANON_FUNC:
    case NI_ASYNC_FUNC:
        return local_d;
    case NI_SORT:
        prescan_vm_labels_ex(ctx, ast_get(node, "array"), try_h, local_d, scope_stack, scope_d);
        return local_d;
    case NI_MAP:
    case NI_GREP: {
        prescan_vm_labels_ex(ctx, ast_get(node, "array"), try_h, local_d, scope_stack, scope_d);
        StradaValue *blk = ast_get(node, "block");
        if (!blk || STRADA_IS_TAGGED_INT(blk)) blk = ast_get(node, "body");
        prescan_vm_labels_ex(ctx, blk, try_h, local_d, scope_stack, scope_d);
        return local_d;
    }
    case NI_DO_EXPR: {
        StradaValue *blk = ast_get(node, "block");
        if (!blk || STRADA_IS_TAGGED_INT(blk)) blk = ast_get(node, "body");
        prescan_vm_labels_ex(ctx, blk, try_h, local_d, scope_stack, scope_d);
        return local_d;
    }
    case NI_LOCAL_DECL:
        return (local_d < 32) ? local_d + 1 : local_d;
    case NI_LABEL: {
        const char *name = ast_str(node, "name");
        if (name && name[0]) {
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, name);
            lbl->try_handler_depth = try_h;
            lbl->local_restore_depth = local_d;
            vm_label_record_scope(lbl, scope_stack, scope_d);
        }
        return prescan_vm_labels_ex(ctx, ast_get(node, "statement"), try_h, local_d, scope_stack, scope_d);
    }
    case NI_BLOCK: {
        int pushed = 0;
        if (scope_d < VM_MAX_GOTO_SCOPE) {
            scope_stack[scope_d++] = (void *)node;
            pushed = 1;
        }
        StradaValue *stmts = ast_get(node, "statements");
        int count = (int)ast_int(node, "statement_count");
        int cur_ld = local_d;
        for (int i = 0; i < count; i++) {
            cur_ld = prescan_vm_labels_ex(ctx, ast_arr_get(stmts, i), try_h, cur_ld, scope_stack, scope_d);
        }
        if (pushed) scope_d--;
        return local_d;
    }
    case NI_IF_STMT: {
        prescan_vm_labels_ex(ctx, ast_get(node, "condition"), try_h, local_d, scope_stack, scope_d);
        prescan_vm_labels_ex(ctx, ast_get(node, "then_block"), try_h, local_d, scope_stack, scope_d);
        StradaValue *elsif_conds = ast_get(node, "elsif_conditions");
        StradaValue *elsif_blocks = ast_get(node, "elsif_blocks");
        int elsif_count = (int)ast_int(node, "elsif_count");
        for (int i = 0; i < elsif_count; i++) {
            if (elsif_conds) prescan_vm_labels_ex(ctx, ast_arr_get(elsif_conds, i), try_h, local_d, scope_stack, scope_d);
            prescan_vm_labels_ex(ctx, ast_arr_get(elsif_blocks, i), try_h, local_d, scope_stack, scope_d);
        }
        prescan_vm_labels_ex(ctx, ast_get(node, "else_block"), try_h, local_d, scope_stack, scope_d);
        return local_d;
    }
    case NI_WHILE_STMT:
    case NI_DO_WHILE_STMT: {
        const char *lbl_name = ast_str(node, "label");
        if (lbl_name && lbl_name[0]) {
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, lbl_name);
            lbl->try_handler_depth = try_h;
            lbl->local_restore_depth = local_d;
            vm_label_record_scope(lbl, scope_stack, scope_d);
        }
        prescan_vm_labels_ex(ctx, ast_get(node, "condition"), try_h, local_d, scope_stack, scope_d);
        prescan_vm_labels_ex(ctx, ast_get(node, "body"), try_h, local_d, scope_stack, scope_d);
        return local_d;
    }
    case NI_FOREACH_STMT: {
        const char *lbl_name = ast_str(node, "label");
        if (lbl_name && lbl_name[0]) {
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, lbl_name);
            lbl->try_handler_depth = try_h;
            lbl->local_restore_depth = local_d;
            vm_label_record_scope(lbl, scope_stack, scope_d);
        }
        prescan_vm_labels_ex(ctx, ast_get(node, "array"), try_h, local_d, scope_stack, scope_d);
        prescan_vm_labels_ex(ctx, ast_get(node, "iterable"), try_h, local_d, scope_stack, scope_d);
        int pushed = 0;
        if (scope_d < VM_MAX_GOTO_SCOPE) {
            scope_stack[scope_d++] = (void *)node;
            pushed = 1;
        }
        prescan_vm_labels_ex(ctx, ast_get(node, "body"), try_h, local_d, scope_stack, scope_d);
        if (pushed) scope_d--;
        return local_d;
    }
    case NI_FOR_STMT: {
        const char *lbl_name = ast_str(node, "label");
        if (lbl_name && lbl_name[0]) {
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, lbl_name);
            lbl->try_handler_depth = try_h;
            lbl->local_restore_depth = local_d;
            vm_label_record_scope(lbl, scope_stack, scope_d);
        }
        int pushed = 0;
        if (scope_d < VM_MAX_GOTO_SCOPE) {
            scope_stack[scope_d++] = (void *)node;
            pushed = 1;
        }
        int cur_ld = prescan_vm_labels_ex(ctx, ast_get(node, "init"), try_h, local_d, scope_stack, scope_d);
        prescan_vm_labels_ex(ctx, ast_get(node, "condition"), try_h, cur_ld, scope_stack, scope_d);
        prescan_vm_labels_ex(ctx, ast_get(node, "increment"), try_h, cur_ld, scope_stack, scope_d);
        prescan_vm_labels_ex(ctx, ast_get(node, "body"), try_h, cur_ld, scope_stack, scope_d);
        if (pushed) scope_d--;
        return local_d;
    }
    case NI_SWITCH: {
        prescan_vm_labels_ex(ctx, ast_get(node, "expr"), try_h, local_d, scope_stack, scope_d);
        StradaValue *blocks = ast_get(node, "blocks");
        int case_count = (int)ast_int(node, "case_count");
        for (int i = 0; i < case_count; i++) {
            prescan_vm_labels_ex(ctx, ast_arr_get(blocks, i), try_h, local_d, scope_stack, scope_d);
        }
        prescan_vm_labels_ex(ctx, ast_get(node, "default_block"), try_h, local_d, scope_stack, scope_d);
        return local_d;
    }
    case NI_TRY_CATCH: {
        StradaValue *catches = ast_get(node, "catch_clauses");
        int catch_count = (int)ast_int(node, "catch_count");
        StradaValue *finally_block = ast_get(node, "finally_block");
        int has_finally = (finally_block && !STRADA_IS_TAGGED_INT(finally_block)) ? 1 : 0;
        int try_inner_h = try_h + ((has_finally && catch_count > 0) ? 2 : 1);
        prescan_vm_labels_ex(ctx, ast_get(node, "try_block"), try_inner_h, local_d, scope_stack, scope_d);
        int catch_inner_h = try_h + (has_finally ? 1 : 0);
        for (int i = 0; i < catch_count; i++) {
            StradaValue *cc = ast_deref(ast_arr_get(catches, i));
            int pushed = 0;
            if (cc && scope_d < VM_MAX_GOTO_SCOPE) {
                scope_stack[scope_d++] = (void *)cc;
                pushed = 1;
            }
            prescan_vm_labels_ex(ctx, ast_get(cc, "catch_block"), catch_inner_h, local_d, scope_stack, scope_d);
            if (pushed) scope_d--;
        }
        if (has_finally) {
            prescan_vm_labels_ex(ctx, finally_block, try_h, local_d, scope_stack, scope_d);
        }
        return local_d;
    }
    default: {
        StradaHash *hv = node->value.hv;
        if (hv) {
            for (size_t i = 0; i < hv->next_slot; i++) {
                if (!hv->entries[i].key) continue;
                StradaValue *cv = ast_deref(hv->entries[i].value);
                if (cv && !STRADA_IS_TAGGED_INT(cv) &&
                    (cv->type == STRADA_HASH || cv->type == STRADA_ARRAY)) {
                    prescan_vm_labels_ex(ctx, cv, try_h, local_d, scope_stack, scope_d);
                }
            }
        }
        return local_d;
    }
    }
}

static int prescan_vm_labels(CompCtx *ctx, StradaValue *node, int try_h, int local_d) {
    void *scope_stack[VM_MAX_GOTO_SCOPE];
    return prescan_vm_labels_ex(ctx, node, try_h, local_d, scope_stack, 0);
}

static void emit_try_unwind_to_depth(CompCtx *ctx, int target_try_h, int target_local_d) {
    int saved_lr_count = ctx->local_restore_count;
    char *lr_sbuf[32];
    char **saved_lr_ptrs = ctx_snapshot_local_restores(ctx, saved_lr_count, lr_sbuf, 32);
    int cur_lr = saved_lr_count;

    int cur_try_h = 0;
    for (TryCtx *tc = ctx->try_ctx; tc != NULL; tc = tc->parent) {
        cur_try_h += tc->handlers_active;
    }

    if (ctx->try_ctx && cur_try_h > target_try_h) {
        TryCtx *saved_try = ctx->try_ctx;
        int saved_sd = ctx->scope_depth;
        int remaining_h = cur_try_h;
        for (TryCtx *tc = saved_try; tc != NULL && remaining_h > target_try_h; tc = tc->parent) {
            while (cur_lr > tc->local_restore_depth && cur_lr > target_local_d) {
                emit_local_restore(ctx->chunk, saved_lr_ptrs[--cur_lr]);
            }
            int to_pop = tc->handlers_active;
            if (remaining_h - to_pop < target_try_h) {
                to_pop = remaining_h - target_try_h;
            }
            for (int h = 0; h < to_pop; h++) {
                vm_chunk_emit(ctx->chunk, OP_TRY_END);
            }
            remaining_h -= to_pop;
            if (tc->finally_block && remaining_h >= target_try_h) {
                ctx->try_ctx = tc->parent;
                ctx->local_restore_count = cur_lr;
                ctx->scope_depth = tc->enclosing_scope_depth;
                for (int j = cur_lr; j < saved_lr_count; j++) ctx->local_restores[j] = NULL;
                compile_left_finally(ctx, tc);
            }
        }
        ctx->scope_depth = saved_sd;
        ctx->try_ctx = saved_try;
        ctx->local_restore_count = saved_lr_count;
        if (saved_lr_count > 0) {
            memcpy(ctx->local_restores, saved_lr_ptrs, (size_t)saved_lr_count * sizeof(char *));
        }
    }
    while (cur_lr > target_local_d) {
        emit_local_restore(ctx->chunk, saved_lr_ptrs[--cur_lr]);
    }
    if (saved_lr_ptrs && saved_lr_ptrs != lr_sbuf) free(saved_lr_ptrs);
}

static void resolve_vm_gotos(CompCtx *ctx) {
    for (int i = 0; i < ctx->goto_count; i++) {
        VMLabelDef *lbl = vm_ctx_find_label(ctx, ctx->gotos[i].name);
        if (!lbl || !lbl->has_offset) {
            fprintf(stderr, "VM compile error: unresolved goto label '%s'\n",
                    ctx->gotos[i].name ? ctx->gotos[i].name : "");
            ctx->errors++;
        } else {
            patch_u16(ctx, ctx->gotos[i].patch_off, (uint16_t)lbl->offset);
        }
        free(ctx->gotos[i].name);
    }
    free(ctx->gotos);
    ctx->gotos = NULL;
    ctx->goto_count = ctx->goto_cap = 0;
    for (int i = 0; i < ctx->label_count; i++) {
        free(ctx->labels[i].name);
    }
    free(ctx->labels);
    ctx->labels = NULL;
    ctx->label_count = ctx->label_cap = 0;
}

static void emit_param_defaults(CompCtx *ctx, StradaValue *params, int param_count, int is_synth, int func_idx) {
    for (int i = 0; i < param_count; i++) {
        StradaValue *param = ast_arr_get(params, i);
        const char *psigil = ast_str(param, "sigil");
        int is_variadic = (int)ast_int(param, "is_variadic");
        if (is_variadic || strcmp(psigil, "...@") == 0 || (is_synth && psigil[0] == '@')) {
            continue;
        }
        int has_def = (int)ast_int(param, "has_default") || (int)ast_int(param, "is_optional");
        StradaValue *def_expr = ast_deref(ast_get(param, "default"));
        if (!def_expr || STRADA_IS_TAGGED_INT(def_expr) || def_expr->type == STRADA_UNDEF) {
            def_expr = ast_deref(ast_get(param, "default_value"));
        }
        if (has_def && def_expr && !STRADA_IS_TAGGED_INT(def_expr) && def_expr->type == STRADA_HASH) {
            vm_chunk_emit(ctx->chunk, OP_ARG_PRESENT);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)i);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
            size_t skip_patch = emit_patch_u16(ctx);
            compile_expr(ctx, def_expr);
            if (func_idx >= 0) ctx->chunk = &ctx->prog->funcs[func_idx];
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)i);
            patch_u16(ctx, skip_patch, (uint16_t)ctx->chunk->code_len);
        }
    }
}

/* Detect "str_literal" . expr pattern for hash concat key optimization */
static int is_concat_key(StradaValue *key_node, const char **prefix, StradaValue **suffix) {
    key_node = ast_deref(key_node);
    if (!key_node || STRADA_IS_TAGGED_INT(key_node)) return 0;
    if ((int)ast_int(key_node, "type") != NI_BINARY_OP) return 0;
    if (ast_op_code(key_node) != OP_AST_CONCAT) return 0;
    StradaValue *left = ast_deref(ast_get(key_node, "left"));
    if (!left || STRADA_IS_TAGGED_INT(left) || (int)ast_int(left, "type") != NI_STR_LITERAL) return 0;
    *prefix = ast_str(left, "value");
    *suffix = ast_get(key_node, "right");
    return 1;
}

/* ===== Expression compilation ===== */

static void emit_default_scalar_init(CompCtx *ctx, int64_t var_type) {
    if (var_type == 1) {
        emit_push_int(ctx->chunk, 0);
    } else if (var_type == 2) {
        vm_chunk_emit(ctx->chunk, OP_PUSH_FLOAT);
        vm_chunk_emit_f64(ctx->chunk, 0.0);
    } else if (var_type == 3) {
        size_t idx = vm_chunk_add_str_const(ctx->chunk, "");
        vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx);
    } else {
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
    }
}

static void compile_viv_container(CompCtx *ctx, StradaValue *cont, int cont_is_ref, int want_hash);
static void compile_live_scalar_ref(CompCtx *ctx, StradaValue *target) {
    ctx->has_non_scalar = 1;
    StradaValue *t = ast_deref(target);
    if (t && !STRADA_IS_TAGGED_INT(t) && (int)ast_int(t, "type") == NI_VARIABLE) {
        const char *vname = ast_str(t, "name");
        const char *vsigil = ast_str(t, "sigil");
        char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
        if (sc == '$' || sc == 's' || sc == 0) sc = '$';
        if (sc == '$') {
            int slot = ctx_find_local_sigil(ctx, vname, '$');
            if (slot >= 0) {
                vm_chunk_emit(ctx->chunk, OP_MAKE_SREF_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                return;
            }
            int cap = ctx_resolve_capture(ctx, vname, '$');
            if (cap >= 0) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE_CELL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                vm_chunk_emit(ctx->chunk, OP_MAKE_SREF_VAL);
                return;
            }
            const char *gkey = resolve_global_var_key_sig(ctx, vname, '$');
            if (gkey) {
                size_t gk = vm_chunk_add_str_const(ctx->chunk, gkey);
                vm_chunk_emit(ctx->chunk, OP_MAKE_SREF_GLOBAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk);
                return;
            }
        } else {
            compile_expr(ctx, t);
            vm_chunk_emit(ctx->chunk, OP_HASH_REF);
            return;
        }
    }
    /* \$a[i], \$r->[i], \$h{k}, \$r->{k}: writes through the reference
     * reach the element (BUILTIN_ELEM_SREF); the container autovivifies as
     * for an element store. A tied container gives a reference to a copy. */
    {
        int eh = 0;
        StradaValue *ec = NULL, *ei = NULL;
        if (t && !STRADA_IS_TAGGED_INT(t) && extract_cont_idx(t, &eh, &ec, &ei)) {
            int ent = (int)ast_int(t, "type");
            compile_viv_container(ctx, ec, ent == NI_DEREF_HASH || ent == NI_DEREF_ARRAY, eh);
            compile_idx_expr(ctx, ei, eh);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_ELEM_SREF);
            vm_chunk_emit(ctx->chunk, 2);
            return;
        }
    }
    compile_expr(ctx, target);
    vm_chunk_emit(ctx->chunk, OP_MAKE_SREF_VAL);
}

static void compile_tie_target(CompCtx *ctx, StradaValue *arg0) {
    StradaValue *t = ast_deref(arg0);
    if (t && !STRADA_IS_TAGGED_INT(t)) {
        int tt = (int)ast_int(t, "type");
        if (tt == NI_VARIABLE) {
            const char *vsigil = ast_str(t, "sigil");
            char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
            if (sc == '$' || sc == 's' || sc == 0) {
                compile_live_scalar_ref(ctx, t);
                return;
            }
        } else if (tt == NI_DEREF_SCALAR) {
            StradaValue *ref_node = ast_get(t, "ref");
            if (!ref_node) ref_node = ast_get(t, "target");
            compile_expr(ctx, ref_node);
            return;
        }
    }
    compile_expr(ctx, arg0);
}

static void compile_expr_in_ctx(CompCtx *ctx, StradaValue *expr, int call_ctx) {
    /* a list is wanted from a call nobody has claimed yet: its list as an
     * array (map/grep/sort input, ...) */
    if (call_ctx == 1) {
        StradaValue *xd = ast_deref(expr);
        if (xd && !STRADA_IS_TAGGED_INT(xd) && xd->type == STRADA_HASH && ast_int(xd, "uc_ctx") == 0 &&
            ast_int(xd, "uc_arg") == 0 && vm_ucall_kind(ctx, xd) != 0 && compile_ucall_as_list(ctx, expr) != 0)
            return;
    }
    int saved_cc = ctx->call_context;
    /* sort/map input `C ? f() : g()` of one-value functions: a one-item list */
    StradaValue *tn = ast_deref(expr);
    int tern_one = call_ctx == 1 && tn && !STRADA_IS_TAGGED_INT(tn) && tn->type == STRADA_HASH &&
                   (int)ast_int(tn, "type") == NI_TERNARY && ast_int(tn, "lr_busy") == 0 && vm_array_flatten_kind(ctx, tn) == 0;
    ctx->call_context = call_ctx;
    compile_expr(ctx, expr);
    ctx->call_context = saved_cc;
    if (tern_one) {
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_UCALL_ARRAY);
        vm_chunk_emit(ctx->chunk, 1);
    }
}

static void emit_call_context(CompCtx *ctx, int call_ctx) {
    if (call_ctx != 0) {
        vm_chunk_emit(ctx->chunk, OP_SET_CALL_CTX);
        vm_chunk_emit(ctx->chunk, (uint8_t)call_ctx);
    }
}

/* $s =~ /re/ in list context (compiled: list_ctx -> strada_regex_list): the
 * capture groups, (1) without groups, every match with /g; () on failure. */
static int compile_regex_list(CompCtx *ctx, StradaValue *node) {
    StradaValue *d = ast_deref(node);
    if (!d || STRADA_IS_TAGGED_INT(d) || (int)ast_int(d, "type") != NI_REGEX_MATCH) return 0;
    const char *op = ast_str(d, "op");
    if (!op || strcmp(op, "=~") != 0) return 0;
    size_t plen = 0;
    const char *pat = ast_str_len(d, "pattern", &plen);
    const char *fl = ast_str(d, "flags");
    char f2[16]; int fi = 0, glob = 0;
    for (const char *f = fl ? fl : ""; *f && fi < 15; f++) {
        if (*f == 'g') glob = 1; else f2[fi++] = *f;
    }
    f2[fi] = 0;
    compile_str_expr(ctx, ast_get(d, "target"));
    if (!compile_rx_dynamic_pattern(ctx, d, pat, plen, NULL)) {
        size_t pidx = vm_chunk_add_str_const_len(ctx->chunk, pat ? pat : "", plen);
        vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)pidx);
    }
    size_t fidx = vm_chunk_add_str_const(ctx->chunk, f2);
    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)fidx);
    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
    vm_chunk_emit_i64(ctx->chunk, glob);
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_REGEX_LIST);
    vm_chunk_emit(ctx->chunk, 4);
    return 1;
}

static int compile_readline_list(CompCtx *ctx, StradaValue *init);
/* `my array @a[N]` / `my hash %h[N]`: the capacity hint. The parser stores
 * an expression node; a constant one gives the hint (capped), anything else
 * keeps the default. Reading the node with ast_int used its address as the
 * capacity: vm_hash_new then looped forever doubling an int past 2^31. */
static int64_t vm_decl_capacity(StradaValue *node) {
    if (!node || STRADA_IS_TAGGED_INT(node)) return 0;
    StradaValue *c = ast_get(node, "initial_capacity");
    if (!c) return 0;
    VMConstFold f;
    if (!try_eval_const_ast(c, &f, 0) || f.kind != CF_INT) return 0;
    if (f.iv <= 0) return 0;
    return f.iv > (1 << 20) ? (1 << 20) : f.iv;
}

/* `()` itself, or a ?: with `()` as a branch (nested too). */
static int vm_is_empty_list_node(StradaValue *n) {
    n = ast_deref(n);
    return n && !STRADA_IS_TAGGED_INT(n) && n->type == STRADA_HASH &&
           (int)ast_int(n, "type") == NI_ANON_HASH && ast_int(n, "is_empty_list") == 1;
}
static int vm_has_empty_list_branch(StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    if (vm_is_empty_list_node(n)) return 1;
    if ((int)ast_int(n, "type") != NI_TERNARY) return 0;
    return vm_has_empty_list_branch(ast_get(n, "true_expr")) || vm_has_empty_list_branch(ast_get(n, "false_expr"));
}
/* `return @a` / `return C ? X : @a` from an int/num function: an array named
 * by its sigil is its count. A VM array value does not say whether the
 * source named an array or held a reference (whose number is its address),
 * so the count is taken here, from the form. */
static int vm_node_named_array(StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    int t = (int)ast_int(n, "type");
    if (t != NI_VARIABLE && t != NI_DEREF_SCALAR) return 0;
    const char *sg = ast_str(n, "sigil");
    return sg && sg[0] == '@';
}
static int vm_has_named_array_branch(StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    if (vm_node_named_array(n)) return 1;
    if ((int)ast_int(n, "type") != NI_TERNARY || ast_int(n, "list_tern") == 1) return 0;
    return vm_has_named_array_branch(ast_get(n, "true_expr")) || vm_has_named_array_branch(ast_get(n, "false_expr"));
}
static void compile_num_ret(CompCtx *ctx, StradaValue *n) {
    StradaValue *d = ast_deref(n);
    if (vm_is_empty_list_node(d)) {
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
    } else if (vm_node_named_array(d)) {
        compile_expr(ctx, n);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
    } else if (vm_has_named_array_branch(d) || vm_has_empty_list_branch(d)) {
        compile_expr(ctx, ast_get(d, "condition"));
        vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
        size_t else_patch = emit_patch_u16(ctx);
        compile_num_ret(ctx, ast_get(d, "true_expr"));
        vm_chunk_emit(ctx->chunk, OP_JMP);
        size_t end_patch = emit_patch_u16(ctx);
        patch_u16(ctx, else_patch, (uint16_t)ctx->chunk->code_len);
        compile_num_ret(ctx, ast_get(d, "false_expr"));
        patch_u16(ctx, end_patch, (uint16_t)ctx->chunk->code_len);
    } else {
        compile_expr_in_ctx(ctx, n, 0);
    }
}
/* The value of such an expression where an array is wanted: `()` is an
 * empty array, any other branch its ordinary value. */
static void compile_empty_list_as(CompCtx *ctx, StradaValue *n, int as_undef) {
    StradaValue *d = ast_deref(n);
    if (vm_is_empty_list_node(d)) {
        if (as_undef) {
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        } else {
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, 4);
        }
    } else if (vm_has_empty_list_branch(d)) {
        compile_expr(ctx, ast_get(d, "condition"));
        vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
        size_t else_patch = emit_patch_u16(ctx);
        compile_empty_list_as(ctx, ast_get(d, "true_expr"), as_undef);
        vm_chunk_emit(ctx->chunk, OP_JMP);
        size_t end_patch = emit_patch_u16(ctx);
        patch_u16(ctx, else_patch, (uint16_t)ctx->chunk->code_len);
        compile_empty_list_as(ctx, ast_get(d, "false_expr"), as_undef);
        patch_u16(ctx, end_patch, (uint16_t)ctx->chunk->code_len);
    } else {
        compile_expr_in_ctx(ctx, n, as_undef ? 0 : 1);
    }
}
static void compile_empty_list_as_array(CompCtx *ctx, StradaValue *n) {
    compile_empty_list_as(ctx, n, 0);
}

/* The compiler's builtin_gives_list (AST.strada): change both. */
static int vm_builtin_gives_list(const char *nm) {
    static const char *const names = " split keys values reverse splice sort nsort each captures capture glob unpack readdir readdir_full getgroups gethostbyname_all getaddrinfo pipe socketpair socket_select select_fds epoll_wait mkstemp strtod strtol times argv global_keys deref_array ";
    const char *c = strrchr(nm, ':');
    char buf[64];
    int n = snprintf(buf, sizeof(buf), " %s ", c ? c + 1 : nm);
    return n > 0 && n < (int)sizeof(buf) && strstr(names, buf) != NULL;
}
/* A builtin that gives one value, which may be undef, as `my @a = BUILTIN()` or
 * (any_name 0: only core:: / utf8:: ones, which a list consumer flattens) as a
 * list item. */
static int vm_builtin_one_value(CompCtx *ctx, StradaValue *init, int any_name) {
    StradaValue *d = ast_deref(init);
    if (!d || STRADA_IS_TAGGED_INT(d) || d->type != STRADA_HASH || (int)ast_int(d, "type") != NI_CALL) return 0;
    const char *nm = ast_str(d, "name");
    if (!nm || vm_builtin_gives_list(nm)) return 0;
    if (!any_name && strncmp(nm, "core::", 6) != 0 && strncmp(nm, "sys::", 5) != 0 && strncmp(nm, "utf8::", 6) != 0) return 0;
    return resolve_vm_func_idx(ctx, nm) < 0;
}
static void compile_array_init_expr_inner(CompCtx *ctx, StradaValue *node, StradaValue *init, int shallow_copy) {
    int init_type = (init && !STRADA_IS_TAGGED_INT(init)) ? (int)ast_int(init, "type") : 0;
    if (init_type == NI_READLINE && compile_readline_list(ctx, init)) return;
    if (init_type == NI_BINARY_OP) (void)vm_array_flatten_kind(ctx, init);   /* flags `A // ()` */
    /* () is parsed as empty ANON_HASH — treat as empty array for @ sigil */
    if (init_type == NI_ANON_HASH && ast_int(init, "is_empty_list") == 1) {
        init_type = 0;
    }
    if ((init_type == NI_VARIABLE || init_type == NI_DEREF_SCALAR) && ast_str(init, "sigil")[0] == '%') {
        /* @a = %h: the key/value pairs (a fresh array) */
        compile_list_src(ctx, init);
        return;
    }
    if (init_type == NI_REGEX_MATCH && compile_regex_list(ctx, init)) {
        return;   /* my @m = $s =~ /(..)/g: the captures */
    }
    if (init_type == NI_BINARY_OP && ast_str(init, "op") && strcmp(ast_str(init, "op"), "x") == 0) {
        StradaValue *rl = ast_deref(ast_get(init, "left"));
        int rlt = (rl && !STRADA_IS_TAGGED_INT(rl)) ? (int)ast_int(rl, "type") : 0;
        if ((rlt == NI_ANON_ARRAY && ast_int(rl, "is_list") == 1) || (rl && !STRADA_IS_TAGGED_INT(rl) && ast_int(rl, "in_parens") == 1)) {
            /* my @a = (LIST) x N / (X) x N */
            if (rlt == NI_ANON_ARRAY && ast_int(rl, "is_list") == 1) {
                compile_expr(ctx, rl);
            } else {
                vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
                vm_chunk_emit_u32(ctx->chunk, 1);
                vm_chunk_emit(ctx->chunk, OP_DUP);
                compile_list_src(ctx, rl);
                vm_chunk_emit(ctx->chunk, vm_array_flatten_kind(ctx, rl) != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
            }
            compile_expr(ctx, ast_get(init, "right"));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_LIST_REPEAT);
            vm_chunk_emit(ctx->chunk, 2);
            return;
        }
    }
    /* my @b = ([1, 2]) / ({...}) / (\$v): a parenthesized single reference is
     * ONE element; a bare `my @a = [1, 2]` copies the elements (Strada) */
    if (((init_type == NI_ANON_ARRAY && ast_int(init, "is_list") == 0) || init_type == NI_ANON_HASH || init_type == NI_REF)
        && ast_int(init, "in_parens") == 1) {
        if (!(init_type == NI_ANON_HASH && ast_int(init, "is_empty_list") == 1)) {
            /* my @b = ([1, 2]) / ({...}) / (\$v): ONE element, a reference */
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, 1);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            compile_expr(ctx, init);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
            return;
        }
    }
    {
        /* my @a = $s / $a[i] / $h{k} / $$r / C ? $p : $q: ONE element, also
         * when the scalar holds an array reference (the compiled backend's
         * is_scalar_expr; the copy below would take the referenced array's
         * elements, since the VM keeps the container itself in a scalar). */
        int one = 0;
        if (init_type == NI_VARIABLE || init_type == NI_DEREF_SCALAR) {
            const char *isg = ast_str(init, "sigil");
            one = (isg && isg[0] == '$');
        } else if (init_type == NI_SUBSCRIPT || init_type == NI_HASH_ACCESS || init_type == NI_DEREF_ARRAY || init_type == NI_DEREF_HASH) {
            one = 1;
        } else if (init_type == NI_TERNARY) {
            /* An array takes each branch as a list of its own (compiled:
             * sem_tern_as_lists). A branch that is a builtin call may give a
             * list (core::unpack, core::glob): the value says, at run time. */
            StradaValue *ti = ast_deref(init);
            if (ti && !STRADA_IS_TAGGED_INT(ti) && ti->type == STRADA_HASH && ast_int(ti, "list_tern") != 1
                && vm_tern_has_builtin_branch(ctx, ti)) {
                strada_hash_set(ti->value.hv, "list_tern", STRADA_MAKE_TAGGED_INT(1));
            }
            one = (vm_array_flatten_kind(ctx, init) == 0);
        } else if (init_type == NI_BINARY_OP) {
            one = (vm_array_flatten_kind(ctx, init) == 0);   /* my @a = $x || [1, 2]: one element */
        } else if (init_type == NI_UNDEF) {
            one = 1;   /* my @a = (undef): one element (Perl) */
        }
        if (one) {
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, 1);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            compile_expr(ctx, init);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
            return;
        }
    }
    if (init_type != 0) {
        /* my @a = f(): the call's list, or its one value as one item */
        if (compile_ucall_as_list(ctx, init) == 0) {
            compile_expr_in_ctx(ctx, init, 1);
            if (vm_builtin_one_value(ctx, init, 1)) {
                /* a builtin that gave undef: one item */
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_UNDEF_ITEM);
                vm_chunk_emit(ctx->chunk, 1);
            }
        }
        if (shallow_copy && init_type != NI_ANON_ARRAY) {
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARRAY_SHALLOW_COPY);
            vm_chunk_emit(ctx->chunk, 1);
        }
    } else {
        int64_t cap = vm_decl_capacity(node);
        vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
        vm_chunk_emit_u32(ctx->chunk, cap > 0 ? (uint32_t)cap : 4);
    }
}

static int vm_list_has_flatten(CompCtx *ctx, StradaValue *lst) {
    StradaValue *elems = ast_deref(ast_get(lst, "elements"));
    int n = (int)ast_int(lst, "element_count");
    for (int i = 0; i < n; i++) {
        StradaValue *e = ast_deref(ast_arr_get(elems, i));
        if (!e || STRADA_IS_TAGGED_INT(e)) continue;
        int t = (int)ast_int(e, "type");
        if (t == NI_SPREAD || vm_array_flatten_kind(ctx, e) != 0) return 1;
    }
    return 0;
}

/* Push the handle of <NAME>: a local, capture or global $NAME, or the
 * process stream for STDIN. */
static void compile_readline_fh(CompCtx *ctx, StradaValue *node) {
    const char *name = ast_str(node, "varname");
    int slot = ctx_find_local_sigil(ctx, name, '$');
    if (slot >= 0) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
        return;
    }
    int cap = ctx_resolve_capture(ctx, name, '$');
    if (cap >= 0) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
        return;
    }
    const char *gkey = resolve_global_var_key_sig(ctx, name, '$');
    if (gkey) {
        size_t key_idx = vm_chunk_add_str_const(ctx->chunk, gkey);
        vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
    } else if (name && (strcmp(name, "STDIN") == 0 || strcmp(name, "STDOUT") == 0 ||
                        strcmp(name, "STDERR") == 0)) {
        emit_push_int(ctx->chunk, name[3] == 'I' ? 0 : name[3] == 'O' ? 1 : 2);
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_STD_HANDLE);
        vm_chunk_emit(ctx->chunk, 1);
    } else {
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
    }
}

/* @a = <$fh>: every remaining line (list context, newlines removed like
 * the compiled strada_read_all_lines) */
static int compile_readline_list(CompCtx *ctx, StradaValue *init) {
    StradaValue *d = ast_deref(init);
    if (!d || STRADA_IS_TAGGED_INT(d) || (int)ast_int(d, "type") != NI_READLINE) return 0;
    compile_readline_fh(ctx, d);
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_READ_ALL_LINES);
    vm_chunk_emit(ctx->chunk, 1);
    return 1;
}

static void compile_hash_init_expr_inner(CompCtx *ctx, StradaValue *node, StradaValue *init, int shallow_copy) {
    if (init && !STRADA_IS_TAGGED_INT(init) && (int)ast_int(init, "type") != 0) {
        init = ast_deref(init);
        int init_type = (int)ast_int(init, "type");
        if (init_type == NI_ANON_HASH) {
            compile_expr(ctx, init);
        } else if (init_type == NI_ANON_ARRAY && vm_list_has_flatten(ctx, init)) {
            /* (%a, k => v) / (@l, ...): build the flat list, then pair it */
            compile_expr(ctx, init);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_SHALLOW_COPY);
            vm_chunk_emit(ctx->chunk, 1);
        } else if (init_type == NI_ANON_ARRAY) {
            StradaValue *elems = ast_deref(ast_get(init, "elements"));
            int elem_count = (int)ast_int(init, "element_count");
            vm_chunk_emit(ctx->chunk, OP_NEW_HASH);
            vm_chunk_emit_u32(ctx->chunk, elem_count > 0 ? elem_count : 4);
            for (int ei = 0; ei < elem_count; ei++) {
                StradaValue *elem = ast_deref(ast_arr_get(elems, ei));
                int et = elem ? (int)ast_int(elem, "type") : 0;
                if (et == NI_ANON_ARRAY && ast_int(elem, "is_pair") == 1) {
                    StradaValue *pair_elems = ast_deref(ast_get(elem, "elements"));
                    int pair_count = (int)ast_int(elem, "element_count");
                    if (pair_count >= 2) {
                        vm_chunk_emit(ctx->chunk, OP_DUP);
                        size_t kidx = 0;
                        if (try_const_str_key(ctx, ast_arr_get(pair_elems, 0), &kidx)) {
                            compile_expr(ctx, ast_arr_get(pair_elems, 1));
                            vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONST);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)kidx);
                        } else {
                            compile_expr(ctx, ast_arr_get(pair_elems, 0));
                            compile_expr(ctx, ast_arr_get(pair_elems, 1));
                            vm_chunk_emit(ctx->chunk, OP_HASH_SET);
                        }
                    }
                } else {
                    /* (an odd list: the last key gets undef, as in Perl) */
                    int has_v = ei + 1 < elem_count;
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    size_t kidx = 0;
                    if (try_const_str_key(ctx, elem, &kidx)) {
                        if (has_v) compile_expr(ctx, ast_arr_get(elems, ei + 1));
                        else vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                        vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONST);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)kidx);
                    } else {
                        compile_expr(ctx, elem);
                        if (has_v) compile_expr(ctx, ast_arr_get(elems, ei + 1));
                        else vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                        vm_chunk_emit(ctx->chunk, OP_HASH_SET);
                    }
                    ei++;
                }
            }
        } else {
            /* my %h = f(): the call's pairs (or its hash) as a new hash */
            int hinit_uc = init->type == STRADA_HASH && vm_ucall_kind(ctx, init) != 0;
            if (hinit_uc) strada_hash_set(init->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
            compile_expr_in_ctx(ctx, init, 2);
            if (shallow_copy || hinit_uc) {
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_SHALLOW_COPY);
                vm_chunk_emit(ctx->chunk, 1);
            }
        }
    } else {
        int64_t cap = vm_decl_capacity(node);
        vm_chunk_emit(ctx->chunk, OP_NEW_HASH);
        vm_chunk_emit_u32(ctx->chunk, cap > 0 ? (uint32_t)cap : 4);
    }
}

/* an initializer list is walked by these, not by compile_expr: its
 * operands get their late reads here */
typedef struct VMLrState VMLrState;
static VMLrState *vm_lr_begin(CompCtx *ctx, StradaValue *node);
static void vm_lr_end(CompCtx *ctx, VMLrState *st);
static void compile_array_init_expr(CompCtx *ctx, StradaValue *node, StradaValue *init, int shallow_copy) {
    VMLrState *lrs = vm_lr_begin(ctx, init);
    compile_array_init_expr_inner(ctx, node, init, shallow_copy);
    vm_lr_end(ctx, lrs);
}
static void compile_hash_init_expr(CompCtx *ctx, StradaValue *node, StradaValue *init, int shallow_copy) {
    VMLrState *lrs = vm_lr_begin(ctx, init);
    compile_hash_init_expr_inner(ctx, node, init, shallow_copy);
    vm_lr_end(ctx, lrs);
}

static void compile_assign_var_rhs(CompCtx *ctx, char sigil, StradaValue *value) {
    if (sigil == '@') {
        compile_array_init_expr(ctx, NULL, value, 1);
    } else if (sigil == '%') {
        compile_hash_init_expr(ctx, NULL, value, 1);
    } else {
        compile_expr(ctx, value);
    }
}

static void emit_in_place_xform(CompCtx *ctx, int kind);
static void compile_in_place_str_op(CompCtx *ctx, StradaValue *arg0, int is_chop) {
    StradaValue *t = ast_deref(arg0);
    int ttype = (t && !STRADA_IS_TAGGED_INT(t)) ? (int)ast_int(t, "type") : 0;
    StradaValue *cont = NULL, *idx = NULL;
    int is_hash = 0;

    if (ttype == NI_VARIABLE) {
        const char *vname = ast_str(t, "name");
        const char *vsigil = ast_str(t, "sigil");
        char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
        int slot = ctx_find_local_sigil(ctx, vname, sc);
        int cap = (slot < 0) ? ctx_resolve_capture(ctx, vname, sc) : -1;
        const char *gkey = (slot < 0 && cap < 0) ? resolve_global_var_key_sig(ctx, vname, sc) : NULL;
        if (slot >= 0 || cap >= 0 || gkey != NULL) {
            if (slot >= 0) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
            } else if (cap >= 0) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
            } else {
                size_t gk = vm_chunk_add_str_const(ctx->chunk, gkey);
                vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk);
            }
            emit_in_place_xform(ctx, is_chop);
            if (slot < 0 && cap < 0) emit_scalar_type_coerce(ctx, global_scalar_type(gkey));
            vm_chunk_emit(ctx->chunk, OP_DUP);
            if (slot >= 0) {
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
            } else if (cap >= 0) {
                vm_chunk_emit(ctx->chunk, OP_STORE_CAPTURE);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
            } else {
                size_t gk = vm_chunk_add_str_const(ctx->chunk, gkey);
                vm_chunk_emit(ctx->chunk, OP_STORE_GLOBAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk);
            }
            return;
        }
    } else if (extract_cont_idx(t, &is_hash, &cont, &idx)) {
        int d = ctx->assign_depth++;
        char cbuf[32], kbuf[32], vbuf[32];
        snprintf(cbuf, sizeof(cbuf), "__cip_c%d", d);
        snprintf(kbuf, sizeof(kbuf), "__cip_k%d", d);
        snprintf(vbuf, sizeof(vbuf), "__cip_v%d", d);
        int c_slot = ctx_get_or_add_local(ctx, cbuf, '$');
        int k_slot = ctx_get_or_add_local(ctx, kbuf, '$');
        int v_slot = ctx_get_or_add_local(ctx, vbuf, '$');

        compile_viv_target_container(ctx, t, cont, is_hash);
        emit_reset_store_local(ctx, c_slot);

        compile_idx_expr(ctx, idx, is_hash);
        emit_reset_store_local(ctx, k_slot);

        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
        vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_GET : OP_ARRAY_GET);

        emit_in_place_xform(ctx, is_chop);

        emit_reset_store_local(ctx, v_slot);

        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
        vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_SET : OP_ARRAY_SET);

        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
        ctx->assign_depth--;
        return;
    } else if (ttype == NI_DEREF_SCALAR) {
        StradaValue *ref_node = ast_get(t, "ref");
        if (!ref_node || STRADA_IS_TAGGED_INT(ref_node)) ref_node = ast_get(t, "target");
        int d = ctx->assign_depth++;
        char rbuf[32], vbuf[32];
        snprintf(rbuf, sizeof(rbuf), "__cip_r%d", d);
        snprintf(vbuf, sizeof(vbuf), "__cip_v%d", d);
        int r_slot = ctx_add_local(ctx, rbuf, '$');
        int v_slot = ctx_add_local(ctx, vbuf, '$');
        compile_expr(ctx, ref_node);
        emit_reset_store_local(ctx, r_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
        vm_chunk_emit(ctx->chunk, OP_DEREF_SCALAR);
        emit_in_place_xform(ctx, is_chop);
        emit_reset_store_local(ctx, v_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
        vm_chunk_emit(ctx->chunk, OP_STORE_SREF);
        vm_chunk_emit(ctx->chunk, OP_POP);   /* the store leaves the value: one too many here */
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
        ctx->assign_depth--;
        return;
    }

    compile_expr(ctx, arg0);
    emit_in_place_xform(ctx, is_chop);
}

/* In-place string transforms (compile_in_place_str_op): the current value
 * is on the stack; leave the new value. kind 0 = chomp, 1 = chop,
 * 2 = substr replacement using the operand slots in g_sr_slots
 * (offset, length, replacement, scratch for the [new, removed] pair). */
static int g_sr_slots[4];
static void emit_in_place_xform(CompCtx *ctx, int kind) {
    if (kind == 1) {
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_STR_CHOP);
        vm_chunk_emit(ctx->chunk, 1);
    } else if (kind == 2) {
        for (int i = 0; i < 3; i++) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)g_sr_slots[i]);
        }
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_SUBSTR_REPL);
        vm_chunk_emit(ctx->chunk, 4);
        emit_reset_store_local(ctx, g_sr_slots[3]);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)g_sr_slots[3]);
        vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
        vm_chunk_emit_i64(ctx->chunk, 0);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
    } else {
        vm_chunk_emit(ctx->chunk, OP_CHOMP);
    }
}

/* substr(TARGET, OFF[, LEN]) with a replacement: 4-arg substr (result = the
 * removed part, want_removed = 1) or lvalue `substr(...) = REPL` (result =
 * REPL). TARGET is rewritten in place. */
static void compile_substr_replace(CompCtx *ctx, StradaValue *sargs, int sargc, StradaValue *repl, int want_removed) {
    int d = ctx->assign_depth++;
    char nb[32];
    int slots[4];
    const char *nm[4] = { "__sr_o", "__sr_l", "__sr_r", "__sr_p" };
    for (int i = 0; i < 4; i++) {
        snprintf(nb, sizeof(nb), "%s%d", nm[i], d);
        slots[i] = ctx_get_or_add_local(ctx, nb, '$');
    }
    /* A first argument that cannot be written to (a call, a literal, an
     * expression) is a temporary: it is evaluated first, like any first
     * argument (it used to run after the offset, length and replacement). */
    StradaValue *sr_a0 = ast_deref(ast_arr_get(sargs, 0));
    int sr_a0t = (sr_a0 && !STRADA_IS_TAGGED_INT(sr_a0)) ? (int)ast_int(sr_a0, "type") : 0;
    int sr_plain = !(sr_a0t == NI_VARIABLE || sr_a0t == NI_SUBSCRIPT || sr_a0t == NI_HASH_ACCESS ||
                     sr_a0t == NI_DEREF_ARRAY || sr_a0t == NI_DEREF_HASH || sr_a0t == NI_DEREF_SCALAR);
    int sr_tslot = -1;
    if (sr_plain) {
        snprintf(nb, sizeof(nb), "__sr_t%d", d);
        sr_tslot = ctx_get_or_add_local(ctx, nb, '$');
        compile_expr(ctx, ast_arr_get(sargs, 0));
        emit_reset_store_local(ctx, sr_tslot);
    }
    compile_expr(ctx, ast_arr_get(sargs, 1));
    emit_reset_store_local(ctx, slots[0]);
    if (sargc >= 3) compile_expr(ctx, ast_arr_get(sargs, 2));
    else { vm_chunk_emit(ctx->chunk, OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, VM_INT_MAX); }
    emit_reset_store_local(ctx, slots[1]);
    compile_expr(ctx, repl);
    emit_reset_store_local(ctx, slots[2]);
    int saved[4];
    memcpy(saved, g_sr_slots, sizeof(saved));
    memcpy(g_sr_slots, slots, sizeof(slots));
    if (sr_plain) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)sr_tslot);
        emit_in_place_xform(ctx, 2);
    } else {
        compile_in_place_str_op(ctx, ast_arr_get(sargs, 0), 2);
    }
    memcpy(g_sr_slots, saved, sizeof(saved));
    vm_chunk_emit(ctx->chunk, OP_POP);
    if (want_removed) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)slots[3]);
        vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
        vm_chunk_emit_i64(ctx->chunk, 1);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
    } else {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)slots[2]);
    }
    ctx->assign_depth--;
}


typedef enum {
    LV_NONE = 0,
    LV_LOCAL,
    LV_CAPTURE,
    LV_GLOBAL,
    LV_INDEX,
    LV_SREF
} VMLValueKind;

typedef struct {
    VMLValueKind kind;
    int slot;
    int key_slot;
    int is_hash;
    int depth_pushed;
    const char *global_name;
} VMLValueTarget;

static void compile_viv_target_container(CompCtx *ctx, StradaValue *target, StradaValue *cont, int is_hash);

/* Prepare an lvalue target for read+writeback without re-evaluating container/index/ref side effects. */
static VMLValueTarget compile_lvalue_prepare(CompCtx *ctx, StradaValue *target) {
    VMLValueTarget lv = {0};
    target = ast_deref(target);
    if (!target || STRADA_IS_TAGGED_INT(target)) return lv;
    int nt = (int)ast_int(target, "type");
    if (nt == NI_VARIABLE) {
        const char *vname = ast_str(target, "name");
        const char *vsigil = ast_str(target, "sigil");
        char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
        int slot = ctx_find_local_sigil(ctx, vname, sc);
        if (slot >= 0) { lv.kind = LV_LOCAL; lv.slot = slot; return lv; }
        int cap = ctx_resolve_capture(ctx, vname, sc);
        if (cap >= 0) { lv.kind = LV_CAPTURE; lv.slot = cap; return lv; }
        const char *gkey = resolve_global_var_key_sig(ctx, vname, sc);
        if (gkey) { lv.kind = LV_GLOBAL; lv.global_name = gkey; return lv; }
        return lv;
    }
    StradaValue *cont = NULL, *idx = NULL;
    int is_hash = 0;
    if (extract_cont_idx(target, &is_hash, &cont, &idx)) {
        int d = ctx->assign_depth++;
        char cbuf[32], kbuf[32];
        snprintf(cbuf, sizeof(cbuf), "__lv_c%d", d);
        snprintf(kbuf, sizeof(kbuf), "__lv_k%d", d);
        lv.slot = ctx_get_or_add_local(ctx, cbuf, '$');
        lv.key_slot = ctx_get_or_add_local(ctx, kbuf, '$');
        lv.is_hash = is_hash;
        lv.depth_pushed = 1;
        lv.kind = LV_INDEX;
        compile_viv_target_container(ctx, target, cont, is_hash);
        emit_reset_store_local(ctx, lv.slot);
        compile_idx_expr(ctx, idx, is_hash);
        emit_reset_store_local(ctx, lv.key_slot);
        return lv;
    }
    if (nt == NI_DEREF_SCALAR) {
        StradaValue *ref_node = ast_get(target, "ref");
        if (!ref_node) ref_node = ast_get(target, "target");
        int d = ctx->assign_depth++;
        char rbuf[32];
        snprintf(rbuf, sizeof(rbuf), "__lv_r%d", d);
        lv.slot = ctx_get_or_add_local(ctx, rbuf, '$');
        lv.depth_pushed = 1;
        lv.kind = LV_SREF;
        compile_expr(ctx, ref_node);
        emit_reset_store_local(ctx, lv.slot);
        return lv;
    }
    return lv;
}

static void compile_lvalue_load(CompCtx *ctx, const VMLValueTarget *lv) {
    switch (lv->kind) {
    case LV_LOCAL:
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        break;
    case LV_CAPTURE:
        vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        break;
    case LV_GLOBAL: {
        size_t gk = vm_chunk_add_str_const(ctx->chunk, lv->global_name);
        vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk);
        break;
    }
    case LV_INDEX:
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->key_slot);
        vm_chunk_emit(ctx->chunk, lv->is_hash ? OP_HASH_GET : OP_ARRAY_GET);
        break;
    case LV_SREF:
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        vm_chunk_emit(ctx->chunk, OP_DEREF_SCALAR);
        break;
    default:
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        break;
    }
}

static void compile_lvalue_store_slot(CompCtx *ctx, const VMLValueTarget *lv, int val_slot, int leave_on_stack) {
    switch (lv->kind) {
    case LV_LOCAL:
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)val_slot);
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        if (leave_on_stack) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        }
        break;
    case LV_CAPTURE:
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)val_slot);
        if (leave_on_stack) vm_chunk_emit(ctx->chunk, OP_DUP);
        vm_chunk_emit(ctx->chunk, OP_STORE_CAPTURE);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        break;
    case LV_GLOBAL: {
        size_t gk = vm_chunk_add_str_const(ctx->chunk, lv->global_name);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)val_slot);
        emit_scalar_type_coerce(ctx, global_scalar_type(lv->global_name));
        if (leave_on_stack) vm_chunk_emit(ctx->chunk, OP_DUP);
        vm_chunk_emit(ctx->chunk, OP_STORE_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk);
        break;
    }
    case LV_INDEX:
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->key_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)val_slot);
        vm_chunk_emit(ctx->chunk, lv->is_hash ? OP_HASH_SET : OP_ARRAY_SET);
        if (leave_on_stack) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)val_slot);
        }
        break;
    case LV_SREF:
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)lv->slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)val_slot);
        vm_chunk_emit(ctx->chunk, OP_STORE_SREF);
        if (!leave_on_stack) vm_chunk_emit(ctx->chunk, OP_POP);
        break;
    default:
        if (leave_on_stack) vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        break;
    }
}

static void compile_lvalue_finish(CompCtx *ctx, const VMLValueTarget *lv) {
    if (lv->depth_pushed) ctx->assign_depth--;
}

/* Push the container an element store writes into, autovivifying it (Perl,
 * compiled backend): `$h{a}{b} = v`, `$a[1][2] = v`, `$r->{p}{q} = v` create
 * the missing intermediate hash/array and store it back into its slot.
 * CONT is the container node of an element access; CONT_IS_REF says it is
 * the `ref` child of a ->/deref access, WANT_HASH what kind to create.
 * An undef local scalar root (`my $u; $u->{k} = v`) becomes a new hash /
 * array reference; anything else compiles as a plain read. */
static void emit_viv_new(CompCtx *ctx, int want_hash) {
    vm_chunk_emit(ctx->chunk, want_hash ? OP_NEW_HASH : OP_NEW_ARRAY);
    vm_chunk_emit_u32(ctx->chunk, 4);
}

static void compile_viv_container(CompCtx *ctx, StradaValue *cont, int cont_is_ref, int want_hash) {
    StradaValue *n = ast_deref(cont);
    if (!n || STRADA_IS_TAGGED_INT(n)) { compile_expr(ctx, cont); return; }
    int nt = (int)ast_int(n, "type");
    StradaValue *icont = NULL, *iidx = NULL;
    int ihash = 0;
    if (extract_cont_idx(n, &ihash, &icont, &iidx)) {
        int d = ctx->assign_depth++;
        char cbuf[32], kbuf[32], vbuf[32];
        snprintf(cbuf, sizeof(cbuf), "__av_c%d", d);
        snprintf(kbuf, sizeof(kbuf), "__av_k%d", d);
        snprintf(vbuf, sizeof(vbuf), "__av_v%d", d);
        int cs = ctx_get_or_add_local(ctx, cbuf, '$');
        int ks = ctx_get_or_add_local(ctx, kbuf, '$');
        int vs = ctx_get_or_add_local(ctx, vbuf, '$');
        compile_viv_container(ctx, icont, nt == NI_DEREF_HASH || nt == NI_DEREF_ARRAY, ihash);
        emit_reset_store_local(ctx, cs);
        size_t ckidx = 0;
        if (ihash && try_const_str_key(ctx, iidx, &ckidx)) {
            /* constant key (`$h{"a"}{"b"}`): no key local, const-key ops */
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)cs);
            vm_chunk_emit(ctx->chunk, OP_HASH_GET_CONST);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)ckidx);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t cdone = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_POP);
            emit_viv_new(ctx, want_hash);
            emit_reset_store_local(ctx, vs);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)cs);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)vs);
            vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONST);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)ckidx);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)vs);
            patch_u16(ctx, cdone, (uint16_t)ctx->chunk->code_len);
            ctx->assign_depth--;
            return;
        }
        compile_idx_expr(ctx, iidx, ihash);
        emit_reset_store_local(ctx, ks);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cs);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)ks);
        vm_chunk_emit(ctx->chunk, ihash ? OP_HASH_GET : OP_ARRAY_GET);
        vm_chunk_emit(ctx->chunk, OP_DUP);
        vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
        vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
        size_t done = emit_patch_u16(ctx);
        vm_chunk_emit(ctx->chunk, OP_POP);
        emit_viv_new(ctx, want_hash);
        emit_reset_store_local(ctx, vs);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cs);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)ks);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)vs);
        vm_chunk_emit(ctx->chunk, ihash ? OP_HASH_SET : OP_ARRAY_SET);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)vs);
        patch_u16(ctx, done, (uint16_t)ctx->chunk->code_len);
        ctx->assign_depth--;
        return;
    }
    /* `my $u; $u->{k} = v` / `$u->[0] = v`: an undef scalar root becomes a
     * new hash / array reference (Perl; the compiled backend's
     * strada_autoviv_slot_ref). A local only: plain store, so a variable
     * shared with a closure keeps its cell. */
    if (cont_is_ref && nt == NI_VARIABLE && ast_str(n, "sigil")[0] == '$') {
        const char *vn = ast_str(n, "name");
        int vslot = vn ? ctx_find_local_sigil(ctx, vn, '$') : -1;
        if (vslot >= 0 && !(vn[0] == '_' && vn[1] == 0)) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)vslot);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t rdone = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_POP);
            emit_viv_new(ctx, want_hash);
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)vslot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)vslot);
            patch_u16(ctx, rdone, (uint16_t)ctx->chunk->code_len);
            return;
        }
        /* a captured or package variable */
        int vcap = (vn && vslot < 0) ? ctx_resolve_capture(ctx, vn, '$') : -1;
        const char *vgk = (vn && vslot < 0 && vcap < 0 && !(vn[0] == '_' && vn[1] == 0)) ? resolve_global_var_key_sig(ctx, vn, '$') : NULL;
        if (vcap >= 0 || vgk) {
            uint16_t at = vcap >= 0 ? (uint16_t)vcap : (uint16_t)vm_chunk_add_str_const(ctx->chunk, vgk);
            vm_chunk_emit(ctx->chunk, vcap >= 0 ? OP_LOAD_CAPTURE : OP_LOAD_GLOBAL);
            vm_chunk_emit_u16(ctx->chunk, at);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t gdone = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_POP);
            emit_viv_new(ctx, want_hash);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, vcap >= 0 ? OP_STORE_CAPTURE : OP_STORE_GLOBAL);
            vm_chunk_emit_u16(ctx->chunk, at);
            patch_u16(ctx, gdone, (uint16_t)ctx->chunk->code_len);
            return;
        }
    }
    compile_expr(ctx, cont);
}

/* The container of element-access TARGET, autovivified (see above). */
static void compile_viv_target_container(CompCtx *ctx, StradaValue *target, StradaValue *cont, int is_hash) {
    StradaValue *t = ast_deref(target);
    int tt = (t && !STRADA_IS_TAGGED_INT(t)) ? (int)ast_int(t, "type") : 0;
    compile_viv_container(ctx, cont, tt == NI_DEREF_HASH || tt == NI_DEREF_ARRAY, is_hash);
}

/* Compile tr/// — pushes the result value (count, or the modified copy when
 * the /r flag is used). The subject variable or lvalue is updated in place unless /r. */
static void compile_tr(CompCtx *ctx, StradaValue *node) {
    StradaValue *target = ast_get(node, "target");
    target = ast_deref(target);
    const char *from = ast_str(node, "search");
    const char *to = ast_str(node, "replace");
    const char *tr_flags = ast_str(node, "flags");
    if (!tr_flags) tr_flags = "";
    int has_r = (strchr(tr_flags, 'r') != NULL);

    size_t from_idx = vm_chunk_add_str_const(ctx->chunk, from);
    size_t to_idx = vm_chunk_add_str_const(ctx->chunk, to);
    size_t flags_idx = vm_chunk_add_str_const(ctx->chunk, tr_flags);

    if (has_r) {
        compile_expr(ctx, target);
        emit_str_ov(ctx);
        vm_chunk_emit(ctx->chunk, OP_TR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)from_idx);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)to_idx);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)flags_idx);
        vm_chunk_emit(ctx->chunk, 0);
        vm_chunk_emit_u16(ctx->chunk, 0xFFFF);
        return;
    }

    VMLValueTarget lv = compile_lvalue_prepare(ctx, target);
    if (lv.kind == LV_LOCAL || lv.kind == LV_CAPTURE || lv.kind == LV_GLOBAL) {
        uint8_t store_kind = (lv.kind == LV_LOCAL) ? 1 : (lv.kind == LV_CAPTURE ? 2 : 3);
        uint16_t store_idx = (lv.kind == LV_GLOBAL)
            ? (uint16_t)vm_chunk_add_str_const(ctx->chunk, lv.global_name)
            : (uint16_t)lv.slot;
        compile_lvalue_load(ctx, &lv);
        emit_str_ov(ctx);
        vm_chunk_emit(ctx->chunk, OP_TR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)from_idx);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)to_idx);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)flags_idx);
        vm_chunk_emit(ctx->chunk, store_kind);
        vm_chunk_emit_u16(ctx->chunk, store_idx);
        compile_lvalue_finish(ctx, &lv);
        return;
    }
    if (lv.kind == LV_INDEX || lv.kind == LV_SREF) {
        int str_slot = ctx_add_local(ctx, "__tr_s", '$');
        int cnt_slot = ctx_add_local(ctx, "__tr_cnt", '$');
        vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)str_slot);
        compile_lvalue_load(ctx, &lv);
        emit_str_ov(ctx);
        vm_chunk_emit(ctx->chunk, OP_TR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)from_idx);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)to_idx);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)flags_idx);
        vm_chunk_emit(ctx->chunk, 1);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)str_slot);
        emit_reset_store_local(ctx, cnt_slot);
        compile_lvalue_store_slot(ctx, &lv, str_slot, 0);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cnt_slot);
        compile_lvalue_finish(ctx, &lv);
        return;
    }

    compile_expr(ctx, target);
    emit_str_ov(ctx);
    vm_chunk_emit(ctx->chunk, OP_TR);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)from_idx);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)to_idx);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)flags_idx);
    vm_chunk_emit(ctx->chunk, 0);
    vm_chunk_emit_u16(ctx->chunk, 0xFFFF);
}


/* Compile s/PAT/EXPR/e[g]: an inline find/eval/append loop. The parser has
 * already parsed the replacement source into node->{eval_expr}; each match
 * sets the VM capture state, then the expression is evaluated inline and
 * appended. Pushes the rebuilt string AND stores it back into the target lvalue. */
/* ---- regex pattern interpolation ($name, ${name}, $h{K}, $a[I]) ----
 * Mirrors the compiled backend (regex_pattern_has_interp /
 * analyze_regex_interp_n): the variable's value is inserted raw, so its
 * metacharacters are live. Escaped "\$" and a "$" not followed by a name
 * stay literal. */
static int rx_ident_start(char c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int rx_ident_char(char c) { return rx_ident_start(c) || (c >= '0' && c <= '9'); }

static StradaValue *rx_mk_node(int type) {
    StradaValue *n = strada_new_hash();
    strada_hash_set_take(n->value.hv, "type", strada_new_int(type));
    return n;
}
static StradaValue *rx_mk_var(const char *name, size_t nlen, const char *sigil) {
    StradaValue *n = rx_mk_node(NI_VARIABLE);
    strada_hash_set_take(n->value.hv, "name", strada_new_str_len(name, nlen));
    strada_hash_set_take(n->value.hv, "sigil", strada_new_str(sigil));
    return n;
}
static size_t rx_subs(const char *p, size_t len, size_t i) {
    size_t q = i;
    while (q < len) {
        size_t o = q;
        if (q + 2 < len && p[q] == '-' && p[q + 1] == '>') o = q + 2;
        char c = p[o], e = c == '[' ? ']' : '}';
        if (c != '[' && c != '{') return q - i;
        int d = 0; size_t k = o, end = 0;
        for (; k < len && !end; k++) {
            if (p[k] == '\\') k++;
            else if (p[k] == c) d++;
            else if (p[k] == e && --d == 0) end = k;
        }
        if (!end || end == o + 1) return q - i;
        q = end + 1;
    }
    return q - i;
}
static int rx_var_declared(CompCtx *ctx, const char *name, size_t nlen, char sigil) {
    char nb[256];
    if (nlen >= sizeof(nb)) return 0;
    memcpy(nb, name, nlen); nb[nlen] = 0;
    /* of exactly this sigil: in /f$c{2}/ with only `my $c`, {2} is a quantifier */
    int li = ctx_find_local_sigil(ctx, nb, sigil);
    if (li >= 0 && ctx->local_sigils[li] == sigil) return 1;
    int ci = li >= 0 ? -1 : ctx_resolve_capture(ctx, nb, sigil);
    if (ci >= 0 && ctx->captures[ci].sigil == sigil) return 1;
    const char *gk = resolve_global_var_key_sig(ctx, nb, sigil);
    if (gk) return sigil == '$' || strchr(gk, sigil) != NULL;
    return 0;
}
/* The length of a quoted key at p[k], the first thing after a bracket: the
 * brackets in {"}"} are text (rx_quoted_key_len in Parser.strada). */
static size_t rx_quoted_key(const char *p, size_t len, size_t k) {
    if (k < 1 || (p[k] != '"' && p[k] != '\'') || (p[k - 1] != '{' && p[k - 1] != '[')) return 0;
    for (size_t j = k + 1; j < len; j++) {
        if (p[j] == '\\') j++;
        else if (p[j] == p[k]) {
            size_t n = j + 1;
            while (n < len && p[n] == ' ') n++;
            return n < len && p[n] == (p[k - 1] == '{' ? '}' : ']') ? j + 1 - k : 0;
        }
    }
    return 0;
}
/* Element form at pattern[i] ('{' or '['); returns its length (0 = not one)
 * and sets *out to the element-access node. */
static size_t rx_elem(CompCtx *ctx, const char *p, size_t len, size_t i, const char *vn, size_t vnl, StradaValue **out) {
    *out = NULL;
    if (i >= len) return 0;
    char open = p[i], close;
    if (open == '{') close = '}'; else if (open == '[') close = ']'; else return 0;
    if (!rx_var_declared(ctx, vn, vnl, open == '{' ? '%' : '@')) return 0;
    int depth = 0; size_t j = i, end = (size_t)-1;
    while (j < len && end == (size_t)-1) {
        size_t qk = rx_quoted_key(p, len, j);
        if (qk) { j += qk; continue; }
        if (p[j] == '\\') j++;
        else if (p[j] == open) depth++;
        else if (p[j] == close) { if (--depth == 0) end = j; }
        j++;
    }
    if (end == (size_t)-1 || end == i + 1) return 0;
    const char *in = p + i + 1; size_t il = end - i - 1;
    StradaValue *key = NULL;
    if (in[0] == '$') {
        if (il < 2 || !rx_ident_start(in[1])) return 0;
        for (size_t k = 2; k < il; k++) if (!rx_ident_char(in[k])) return 0;
        key = rx_mk_var(in + 1, il - 1, "$");
    } else if (open == '[') {
        size_t k = (in[0] == '-') ? 1 : 0;
        if (k >= il) return 0;
        for (size_t q = k; q < il; q++) if (in[q] < '0' || in[q] > '9') return 0;
        key = rx_mk_node(NI_INT_LITERAL);
        strada_hash_set_take(key->value.hv, "value", strada_new_int(strtoll(in, NULL, 10)));
    } else if ((in[0] == '"' || in[0] == '\'') && il >= 2 && in[il - 1] == in[0]) {
        key = rx_mk_node(NI_STR_LITERAL);
        strada_hash_set_take(key->value.hv, "value", strada_new_str_len(in + 1, il - 2));
    } else {
        for (size_t q = 0; q < il; q++) if (!rx_ident_char(in[q]) && in[q] != '-') return 0;
        key = rx_mk_node(NI_STR_LITERAL);
        strada_hash_set_take(key->value.hv, "value", strada_new_str_len(in, il));
    }
    StradaValue *n;
    if (open == '{') {
        n = rx_mk_node(NI_HASH_ACCESS);
        strada_hash_set_take(n->value.hv, "hash", rx_mk_var(vn, vnl, "%"));
        strada_hash_set_take(n->value.hv, "key", key);
    } else {
        n = rx_mk_node(NI_SUBSCRIPT);
        strada_hash_set_take(n->value.hv, "array", rx_mk_var(vn, vnl, "@"));
        strada_hash_set_take(n->value.hv, "index", key);
    }
    *out = n;
    return end - i + 1;
}

/* If the pattern interpolates, emit code that pushes the built pattern
 * string (with the (?imsx) prefix) and return 1; else emit nothing, return 0. */
static int compile_rx_dynamic_pattern(CompCtx *ctx, StradaValue *owner, const char *p, size_t len, const char *flags) {
    if (!p) return 0;
    int any = 0;
    for (size_t i = 0; i + 1 < len; i++) {
        if (p[i] == '\\') { i++; continue; }
        if (p[i] == '$' && (rx_ident_start(p[i + 1]) || p[i + 1] == '{')) { any = 1; break; }
    }
    if (!any) return 0;
    char mods[8]; int mi = 0;
    if (flags) {
        if (strchr(flags, 'i')) mods[mi++] = 'i';
        if (strchr(flags, 's')) mods[mi++] = 's';
        if (strchr(flags, 'm')) mods[mi++] = 'm';
        const char *x = strchr(flags, 'x');
        if (x) { mods[mi++] = 'x'; if (strchr(x + 1, 'x')) mods[mi++] = 'x'; }
    }
    mods[mi] = 0;
    char pre[16] = "";
    if (mi) snprintf(pre, sizeof(pre), "(?%s)", mods);
    size_t cidx = vm_chunk_add_str_const(ctx->chunk, pre);
    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)cidx);
    size_t lit_start = 0, i = 0;
#define RX_FLUSH(upto) do { if ((upto) > lit_start) { \
        size_t li = vm_chunk_add_str_const_len(ctx->chunk, p + lit_start, (upto) - lit_start); \
        vm_chunk_emit(ctx->chunk, OP_PUSH_STR); vm_chunk_emit_u16(ctx->chunk, (uint16_t)li); \
        vm_chunk_emit(ctx->chunk, OP_CONCAT); } } while (0)
    while (i < len) {
        if (p[i] == '\\' && i + 1 < len) { i += 2; continue; }
        if (p[i] != '$' || i + 1 >= len) { i++; continue; }
        size_t st = i, j = i + 1;
        const char *vn = NULL; size_t vnl = 0; int braced = 0;
        if (p[j] == '{') {
            size_t b = j + 1;
            while (b < len && p[b] != '}') b++;
            if (b < len && b > j + 1 && rx_ident_start(p[j + 1])) {
                int ok = 1;
                int qual = 0;
                for (size_t q = j + 2; q < b; q++) {
                    if (p[q] == ':') qual = 1;            /* ${Pkg::name} */
                    else if (!rx_ident_char(p[q])) ok = 0;
                }
                if (ok) { vn = p + j + 1; vnl = b - j - 1; j = b + 1; braced = 1; }
                if (ok && qual && vnl < 250) {
                    /* a package's variable: a global whether or not declared */
                    char qn[256];
                    memcpy(qn, vn, vnl); qn[vnl] = '\0';
                    register_our_var(strncmp(qn, "main::", 6) == 0 ? qn + 6 : qn);
                }
            }
        } else if (rx_ident_start(p[j])) {
            vn = p + j;
            while (j < len && rx_ident_char(p[j])) j++;
            vnl = (size_t)(p + j - vn);
        }
        if (!vn) { i++; continue; }
        StradaValue *expr = NULL;
        size_t el = 0;
        size_t cl = braced ? 0 : rx_subs(p, len, j);
        StradaValue *srcs = cl ? ast_deref(ast_get(ast_deref(owner), "rx_src")) : NULL;
        if (srcs && !STRADA_IS_TAGGED_INT(srcs) && srcs->type == STRADA_HASH && st + 1 == (size_t)(vn - p)
            && rx_var_declared(ctx, vn, vnl, p[j] == '{' ? '%' : p[j] == '[' ? '@' : '$')) {
            /* $r->{k}, $h{a}{b}: parsed with the program (rx_note_elems) */
            char *key = strndup(p + st, j + cl - st);
            expr = ast_get(srcs, key);
            free(key);
            if (expr) { strada_incref(expr); el = cl; }
        }
        if (!expr && !braced) el = rx_elem(ctx, p, len, j, vn, vnl, &expr);
        if (!expr) expr = rx_mk_var(vn, vnl, "$");
        RX_FLUSH(st);
        compile_expr(ctx, expr);
        vm_chunk_emit(ctx->chunk, OP_CONCAT);
        /* the regex node owns the synthesized node (it lives as long as
         * the AST, in case compiled code refers back to it) */
        {
            StradaValue *own = ast_deref(owner);
            StradaValue *keep = (own && !STRADA_IS_TAGGED_INT(own) && own->type == STRADA_HASH) ? ast_get(own, "__rx_nodes") : NULL;
            if (own && !STRADA_IS_TAGGED_INT(own) && own->type == STRADA_HASH) {
                if (!keep) {
                    StradaValue *arr = strada_new_array();
                    strada_hash_set_take(own->value.hv, "__rx_nodes", strada_ref_create_take(arr));
                    keep = ast_get(own, "__rx_nodes");
                }
                StradaValue *ka = ast_deref(keep);
                if (ka && !STRADA_IS_TAGGED_INT(ka) && ka->type == STRADA_ARRAY) strada_array_push_take(ka->value.av, expr);
                else strada_decref(expr);
            } else {
                strada_decref(expr);
            }
        }
        i = j + el;
        lit_start = i;
    }
    RX_FLUSH(len);
#undef RX_FLUSH
    return 1;
}

/* Condition of while (TARGET =~ /re/g): match from the loop's position
 * slot, advance it past the match, push 1/0 (negated for !~). */
static void compile_regex_g_cond(CompCtx *ctx, StradaValue *node, int gpos) {
    size_t pat_len = 0;
    const char *pattern = ast_str_len(node, "pattern", &pat_len);
    const char *op = ast_str(node, "op");
    const char *mflags = ast_str(node, "flags");
    int negated = (op && strcmp(op, "!~") == 0);
    int subj = ctx_add_local(ctx, "__gsubj", '$');
    int ms = ctx_add_local(ctx, "__gms", '$');
    int me = ctx_add_local(ctx, "__gme", '$');
    compile_str_expr(ctx, ast_get(node, "target"));
    emit_reset_store_local(ctx, subj);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)subj);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)gpos);
    if (compile_rx_dynamic_pattern(ctx, node, pattern, pat_len, mflags)) {
        vm_chunk_emit(ctx->chunk, OP_REGEX_FIND); vm_chunk_emit_u16(ctx->chunk, 0xFFFF);
    } else {
        size_t pidx = add_pattern_const(ctx, pattern, pat_len, mflags);
        vm_chunk_emit(ctx->chunk, OP_REGEX_FIND); vm_chunk_emit_u16(ctx->chunk, (uint16_t)pidx);
    }
    emit_reset_store_local(ctx, me);
    emit_reset_store_local(ctx, ms);
    /* no match: push 0 */
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)ms);
    vm_chunk_emit(ctx->chunk, OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 0);
    vm_chunk_emit(ctx->chunk, OP_LT);
    vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
    size_t fail_patch = emit_patch_u16(ctx);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)subj);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)ms);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)me);
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_REGEX_GPOS_NEXT);
    vm_chunk_emit(ctx->chunk, 3);
    emit_reset_store_local(ctx, gpos);
    vm_chunk_emit(ctx->chunk, OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, negated ? 0 : 1);
    vm_chunk_emit(ctx->chunk, OP_JMP);
    size_t done_patch = emit_patch_u16(ctx);
    patch_u16(ctx, fail_patch, (uint16_t)ctx->chunk->code_len);
    vm_chunk_emit(ctx->chunk, OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, negated ? 1 : 0);
    patch_u16(ctx, done_patch, (uint16_t)ctx->chunk->code_len);
}

static int compile_regex_subst_e(CompCtx *ctx, StradaValue *node) {
    StradaValue *target = ast_get(node, "target");
    target = ast_deref(target);
    StradaValue *eval_expr = ast_get(node, "eval_expr");
    if (!eval_expr || STRADA_IS_TAGGED_INT(eval_expr)) return 0;
    size_t pat_len = 0;
    const char *pattern = ast_str_len(node, "pattern", &pat_len);
    const char *flags = ast_str(node, "flags");
    int is_global = flags && strchr(flags, 'g') != NULL;
    int is_nondestruct = flags && strchr(flags, 'r') != NULL;

    VMLValueTarget lv = {0};
    if (!is_nondestruct) lv = compile_lvalue_prepare(ctx, target);
    if (lv.kind == LV_NONE && !is_nondestruct) return 0;

    size_t pat_idx = add_pattern_const(ctx, pattern, pat_len, flags);
    int w = ctx_add_local(ctx, "__se_w", '$');   /* subject */
    int o = ctx_add_local(ctx, "__se_o", '$');   /* output */
    int pp = ctx_add_local(ctx, "__se_p", '$');  /* position */
    int ms = ctx_add_local(ctx, "__se_s", '$');  /* match start */
    int me = ctx_add_local(ctx, "__se_e", '$');  /* match end */
    int wl = ctx_add_local(ctx, "__se_l", '$');  /* byte length of subject */
    int cnt = ctx_add_local(ctx, "__se_cnt", '$'); /* substitution count */
    int is_u8 = ctx_add_local(ctx, "__se_u8", '$'); /* subject UTF-8 flag */
    int stp = ctx_add_local(ctx, "__se_stp", '$');  /* zero-width advance bytes */
    int ub = ctx_add_local(ctx, "__se_ub", '$');    /* lead byte for UTF-8 step */
    int se_dyn = -1;                                /* interpolated pattern */
    if (compile_rx_dynamic_pattern(ctx, node, pattern, pat_len, flags)) {
        se_dyn = ctx_add_local(ctx, "__se_pat", '$');
        emit_reset_store_local(ctx, se_dyn);
    }

#define E8(op)   vm_chunk_emit(ctx->chunk, (op))
#define E16(v)   vm_chunk_emit_u16(ctx->chunk, (uint16_t)(v))
#define LD(sl)   do { E8(OP_LOAD_LOCAL); E16(sl); } while (0)
#define ST(sl)   do { E8(OP_RESET_LOCAL); E16(sl); E8(OP_STORE_LOCAL); E16(sl); } while (0)

    /* W = target; O = ""; P = 0; WL = bytes(W); CNT = 0; IS_U8 = utf8::is_utf8(W) */
    if (lv.kind != LV_NONE) {
        compile_lvalue_load(ctx, &lv);
    } else {
        compile_expr(ctx, target);
    }
    ST(w);
    LD(w); E8(OP_BYTES); ST(wl);
    LD(w); E8(OP_BUILTIN); E16(BUILTIN_UTF8_IS_UTF8); E8(1); ST(is_u8);
    size_t empty_idx = vm_chunk_add_str_const(ctx->chunk, "");
    E8(OP_PUSH_STR); E16(empty_idx); ST(o);
    E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 0); ST(pp);
    E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 0); ST(cnt);

    size_t loop_top = ctx->chunk->code_len;
    /* (S, E) = find(W, P) */
    LD(w); LD(pp);
    if (se_dyn >= 0) { LD(se_dyn); E8(OP_REGEX_FIND); E16(0xFFFF); }
    else { E8(OP_REGEX_FIND); E16(pat_idx); }
    ST(me); ST(ms);
    /* if S < 0 goto done */
    LD(ms); E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 0); E8(OP_LT);
    E8(OP_JMP_IF_TRUE); size_t done_patch = emit_patch_u16(ctx);
    /* O = O . byte_slice(W, P, S-P) */
    LD(o); LD(w); LD(pp); LD(ms); LD(pp); E8(OP_SUB); E8(OP_BUILTIN); E16(BUILTIN_REGEX_BYTE_SLICE); E8(3); E8(OP_CONCAT); ST(o);

    size_t after_tail_patches[4];
    int atp_count = 0;

    /* O = O . <eval_expr> (captures are live); CNT++ */
    LD(o); compile_expr(ctx, eval_expr); E8(OP_CONCAT); ST(o);
    E8(OP_INCR); E16(cnt);

    if (is_global) {
        /* If zero-width match (E == S): if E >= wl finish, else advance by 1 UTF-8 char/byte */
        LD(me); LD(ms); E8(OP_EQ);
        E8(OP_JMP_IF_FALSE); size_t non_empty_patch = emit_patch_u16(ctx);
        LD(me); LD(wl); E8(OP_GE);
        E8(OP_JMP_IF_TRUE); after_tail_patches[atp_count++] = emit_patch_u16(ctx);
        E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 1); ST(stp);
        LD(is_u8); E8(OP_JMP_IF_FALSE); size_t not_u8_patch = emit_patch_u16(ctx);
        LD(w); LD(me); E8(OP_BUILTIN); E16(BUILTIN_BYTE_AT); E8(2); ST(ub);
        LD(ub); E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 240); E8(OP_GE);
        E8(OP_JMP_IF_FALSE); size_t lt4_patch = emit_patch_u16(ctx);
        E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 4); ST(stp);
        E8(OP_JMP); size_t done_u8_1 = emit_patch_u16(ctx);
        patch_u16(ctx, lt4_patch, (uint16_t)ctx->chunk->code_len);
        LD(ub); E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 224); E8(OP_GE);
        E8(OP_JMP_IF_FALSE); size_t lt3_patch = emit_patch_u16(ctx);
        E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 3); ST(stp);
        E8(OP_JMP); size_t done_u8_2 = emit_patch_u16(ctx);
        patch_u16(ctx, lt3_patch, (uint16_t)ctx->chunk->code_len);
        LD(ub); E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 192); E8(OP_GE);
        E8(OP_JMP_IF_FALSE); size_t done_u8_3 = emit_patch_u16(ctx);
        E8(OP_PUSH_INT); vm_chunk_emit_i64(ctx->chunk, 2); ST(stp);
        patch_u16(ctx, done_u8_1, (uint16_t)ctx->chunk->code_len);
        patch_u16(ctx, done_u8_2, (uint16_t)ctx->chunk->code_len);
        patch_u16(ctx, done_u8_3, (uint16_t)ctx->chunk->code_len);
        LD(me); LD(stp); E8(OP_ADD); LD(wl); E8(OP_GT);
        E8(OP_JMP_IF_FALSE); size_t clamp_ok = emit_patch_u16(ctx);
        LD(wl); LD(me); E8(OP_SUB); ST(stp);
        patch_u16(ctx, clamp_ok, (uint16_t)ctx->chunk->code_len);
        patch_u16(ctx, not_u8_patch, (uint16_t)ctx->chunk->code_len);
        LD(o); LD(w); LD(me); LD(stp); E8(OP_BUILTIN); E16(BUILTIN_REGEX_BYTE_SLICE); E8(3); E8(OP_CONCAT); ST(o);
        LD(me); LD(stp); E8(OP_ADD); ST(pp);
        E8(OP_JMP); size_t back1 = emit_patch_u16(ctx);
        patch_u16(ctx, back1, (uint16_t)loop_top);
        patch_u16(ctx, non_empty_patch, (uint16_t)ctx->chunk->code_len);
        LD(me); ST(pp);
        E8(OP_JMP); size_t back2 = emit_patch_u16(ctx);
        patch_u16(ctx, back2, (uint16_t)loop_top);
    } else {
        LD(me); ST(pp);
    }

    patch_u16(ctx, done_patch, (uint16_t)ctx->chunk->code_len);
    /* O = O . byte_slice(W, P, wl-P) */
    LD(o); LD(w); LD(pp); LD(wl); LD(pp); E8(OP_SUB); E8(OP_BUILTIN); E16(BUILTIN_REGEX_BYTE_SLICE); E8(3); E8(OP_CONCAT); ST(o);
    for (int pi = 0; pi < atp_count; pi++) {
        patch_u16(ctx, after_tail_patches[pi], (uint16_t)ctx->chunk->code_len);
    }
    if (is_nondestruct) {
        if (lv.kind != LV_NONE) compile_lvalue_finish(ctx, &lv);
        LD(o);
    } else {
        compile_lvalue_store_slot(ctx, &lv, o, 0);
        compile_lvalue_finish(ctx, &lv);
        LD(cnt);
    }
    return 1;

#undef E8
#undef E16
#undef LD
#undef ST
}


/* Add a regex pattern string constant, folding Perl match flags (i/s/m/x)
 * into an inline (?...) prefix so the runtime needs no per-match options. */
static size_t add_pattern_const(CompCtx *ctx, const char *pattern, size_t pat_len, const char *flags) {
    char mods[8];
    int mi = 0;
    if (flags) {
        if (strchr(flags, 'i')) mods[mi++] = 'i';
        if (strchr(flags, 's')) mods[mi++] = 's';
        if (strchr(flags, 'm')) mods[mi++] = 'm';
        const char *x = strchr(flags, 'x');
        if (x) { mods[mi++] = 'x'; if (strchr(x + 1, 'x')) mods[mi++] = 'x'; }
    }
    if (mi == 0) return vm_chunk_add_str_const_len(ctx->chunk, pattern, pat_len);
    mods[mi] = 0;
    size_t plen = pat_len + (size_t)mi + 8;
    char *buf = malloc(plen);
    int pre = snprintf(buf, plen, "(?%s)", mods);
    if (pat_len > 0 && pattern) memcpy(buf + pre, pattern, pat_len);
    buf[pre + pat_len] = '\0';
    size_t idx = vm_chunk_add_str_const_len(ctx->chunk, buf, (size_t)pre + pat_len);
    free(buf);
    return idx;
}

#define AST_TYPE_ARRAY 4
#define AST_TYPE_HASH_RET 5

static int resolve_vm_func_idx(CompCtx *ctx, const char *name) {
    int idx = resolve_func_idx_for_ctx(ctx, name, NULL, 0);
    /* A::B::f where the module declares `package A_B;` (lib/Digest/SHA):
     * compiled code finds it, since both spell the C name A_B_f. Try the
     * package part with "::" written as "_". */
    if (idx < 0 && name) {
        const char *last = NULL;
        for (const char *q = name; (q = strstr(q, "::")) != NULL; q += 2) last = q;
        const char *first = strstr(name, "::");
        if (last && first && first != last && strlen(name) < 250) {
            char alt[256];
            size_t o = 0;
            for (const char *q = name; q < last; ) {
                if (q[0] == ':' && q[1] == ':') { alt[o++] = '_'; q += 2; }
                else alt[o++] = *q++;
            }
            strcpy(alt + o, last);
            idx = resolve_func_idx_for_ctx(ctx, alt, NULL, 0);
        }
    }
    return idx;
}

/* Compile a list-context element. %h / %$r become a flat key/value array
 * (Perl); everything else compiles as usual. */
/* The array operand of push/unshift/splice. @{EXPR} / @$x on an lvalue
 * autovivifies (undef -> a new array stored back) and a defined non-array
 * throws "Not an ARRAY reference" (compiled: strada_autoviv_slot_array). */
static VMLValueTarget compile_lvalue_prepare(CompCtx *ctx, StradaValue *target);
static void compile_lvalue_load(CompCtx *ctx, const VMLValueTarget *lv);
static void compile_lvalue_store_slot(CompCtx *ctx, const VMLValueTarget *lv, int val_slot, int leave_on_stack);
static void compile_lvalue_finish(CompCtx *ctx, const VMLValueTarget *lv);
static void compile_mutable_array_target(CompCtx *ctx, StradaValue *a) {
    StradaValue *d = ast_deref(a);
    if (d && !STRADA_IS_TAGGED_INT(d) && (int)ast_int(d, "type") == NI_DEREF_SCALAR) {
        const char *sg = ast_str(d, "sigil");
        StradaValue *inner = ast_get(d, "ref");
        if (!inner) inner = ast_get(d, "target");
        StradaValue *di = ast_deref(inner);
        int it = (di && !STRADA_IS_TAGGED_INT(di)) ? (int)ast_int(di, "type") : 0;
        int ok_inner = (it == NI_HASH_ACCESS || it == NI_SUBSCRIPT || it == NI_DEREF_ARRAY ||
                        (it == NI_VARIABLE && ast_str(di, "sigil")[0] == '$'));
        if (it == NI_DEREF_HASH) ok_inner = 1;
        if (sg && sg[0] == '@' && ok_inner) {
            VMLValueTarget lv = compile_lvalue_prepare(ctx, inner);
            if (lv.kind != LV_NONE && g_vm_uses_tie) {
                /* in a program with tie the array is stored back only when
                 * it was just created: storing an existing one called a tied
                 * container's STORE (compiled code and Perl do not) */
                compile_lvalue_load(ctx, &lv);
                int oslot = ctx_add_local(ctx, "__avv_o", '$');
                emit_reset_store_local(ctx, oslot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)oslot);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_AUTOVIV_ARRAY);
                vm_chunk_emit(ctx->chunk, 1);
                int tslot = ctx_add_local(ctx, "__avv_t", '$');
                emit_reset_store_local(ctx, tslot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)oslot);
                vm_chunk_emit(ctx->chunk, OP_DEFINED);
                vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                size_t had_patch = emit_patch_u16(ctx);
                compile_lvalue_store_slot(ctx, &lv, tslot, 0);
                patch_u16(ctx, had_patch, (uint16_t)ctx->chunk->code_len);
                compile_lvalue_finish(ctx, &lv);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)tslot);
                return;
            }
            if (lv.kind != LV_NONE) {
                compile_lvalue_load(ctx, &lv);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_AUTOVIV_ARRAY);
                vm_chunk_emit(ctx->chunk, 1);
                int tslot = ctx_add_local(ctx, "__avv_t", '$');
                emit_reset_store_local(ctx, tslot);
                compile_lvalue_store_slot(ctx, &lv, tslot, 0);
                compile_lvalue_finish(ctx, &lv);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)tslot);
                return;
            }
        }
    }
    compile_expr(ctx, a);
}

static int vm_args_have_flatten(CompCtx *ctx, StradaValue *args, int argc, int from) {
    for (int i = from; i < argc; i++) {
        StradaValue *a = ast_deref(ast_arr_get(args, i));
        if (!a || STRADA_IS_TAGGED_INT(a)) continue;
        if ((int)ast_int(a, "type") == NI_SPREAD || vm_array_flatten_kind(ctx, a) != 0) return 1;
    }
    return 0;
}

/* Push one array holding every argument, list-valued ones flattened. */
static void compile_flat_arg_list(CompCtx *ctx, StradaValue *args, int argc) {
    vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
    vm_chunk_emit_u32(ctx->chunk, (uint32_t)(argc > 0 ? argc * 2 : 4));
    for (int i = 0; i < argc; i++) {
        StradaValue *a = ast_arr_get(args, i);
        StradaValue *d = ast_deref(a);
        vm_chunk_emit(ctx->chunk, OP_DUP);
        if (d && !STRADA_IS_TAGGED_INT(d) && (int)ast_int(d, "type") == NI_SPREAD) {
            compile_list_src(ctx, ast_get(d, "target"));
            vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
        } else {
            /* asked first: the answer marks a call as made in list context */
            int k = vm_array_flatten_kind(ctx, a);
            compile_list_src(ctx, a);
            vm_chunk_emit(ctx->chunk, k != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
        }
    }
}

static int vm_is_hash_sigil_node(StradaValue *e);

/* `%h`, `%$r` and, with COPY, `@a`, `@$r` as a new plain array of the items:
 * what an object's or a tied container gives where a list is taken. 0 = the
 * node is something else, nothing was compiled. */
static int compile_container_items(CompCtx *ctx, StradaValue *a, int copy) {
    StradaValue *d = ast_deref(a);
    if (!d || STRADA_IS_TAGGED_INT(d) || d->type != STRADA_HASH) return 0;
    if (vm_is_hash_sigil_node(d)) { compile_list_src(ctx, d); return 1; }
    int t = (int)ast_int(d, "type");
    const char *sig = ast_str(d, "sigil");
    if (!copy || (t != NI_VARIABLE && t != NI_DEREF_SCALAR) || !sig || sig[0] != '@') return 0;
    vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
    vm_chunk_emit_u32(ctx->chunk, 4);
    vm_chunk_emit(ctx->chunk, OP_DUP);
    compile_list_src(ctx, d);
    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
    return 1;
}

/* One argument onto the list under it (OP_DUP already emitted). Beside a
 * ...spread (flat) every argument is an item of the same flat list. */
static void compile_arg_onto_list(CompCtx *ctx, StradaValue *arg, int flat) {
    if (arg && (int)ast_int(arg, "type") == NI_SPREAD) {
        compile_list_src(ctx, ast_get(arg, "target"));
        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
    } else if (flat && vm_array_flatten_kind(ctx, arg) != 0) {
        compile_list_src(ctx, arg);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
    } else {
        if (!compile_container_items(ctx, arg, g_vm_uses_tie)) compile_expr(ctx, arg);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
    }
}

static int vm_is_hash_sigil_node(StradaValue *e) {
    StradaValue *d = ast_deref(e);
    if (!d || STRADA_IS_TAGGED_INT(d)) return 0;
    int t = (int)ast_int(d, "type");
    if (t != NI_VARIABLE && t != NI_DEREF_SCALAR) return 0;
    const char *sig = ast_str(d, "sigil");
    return sig && sig[0] == '%';
}

static void compile_list_src(CompCtx *ctx, StradaValue *e) {
    StradaValue *d = ast_deref(e);
    if (d && !STRADA_IS_TAGGED_INT(d)) {
        int t = (int)ast_int(d, "type");
        /* a list ?: is flagged by the question, which some callers ask
         * only after compiling the source */
        if (t == NI_TERNARY || t == NI_CALL || t == NI_BINARY_OP || t == NI_CLOSURE_CALL || t == NI_METHOD_CALL
            || t == NI_DYN_METHOD_CALL || t == NI_SUPER_CALL) (void)vm_array_flatten_kind(ctx, d);
        if (t == NI_VARIABLE || t == NI_DEREF_SCALAR) {
            const char *sig = ast_str(d, "sigil");
            if (sig && sig[0] == '%') {
                compile_expr(ctx, e);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_FLAT);
                vm_chunk_emit(ctx->chunk, 1);
                return;
            }
        }
    }
    compile_expr(ctx, e);
    if (vm_builtin_one_value(ctx, d, 0)) {
        /* undef from a builtin is one item, not an empty list */
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_UNDEF_ITEM);
        vm_chunk_emit(ctx->chunk, 1);
    }
}

/* One argument of a say/print with several: an array-valued one prints its
 * elements, as it does alone and in compiled code (it printed ARRAY(0x..)). */
static void compile_say_arg(CompCtx *ctx, StradaValue *a) {
    int flat = vm_array_flatten_kind(ctx, a) >= 1;   /* before compiling: it flags a list ?: */
    if (compile_container_items(ctx, a, 1)) flat = 1;
    else compile_expr(ctx, a);
    if (flat) {
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_SAY_ARG);
        vm_chunk_emit(ctx->chunk, 1);
    }
}

static void vm_sc_replace(StradaValue *node, const char *key);
/* A call to a function declared to return `array` (Semantic
 * sem_call_returns_array): where one value is wanted it is the count. */
static int vm_call_returns_array(CompCtx *ctx, StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH || (int)ast_int(n, "type") != NI_CALL) return 0;
    const char *nm = ast_str(n, "name");
    if (!nm) return 0;
    int fidx = resolve_vm_func_idx(ctx, nm);
    return fidx >= 0 && ctx->prog->funcs[fidx].return_type == AST_TYPE_ARRAY;
}

/* A method-call argument that Perl would spread: an array or hash by its
 * sigil, a list literal, a range/slice, map/grep/sort, a list ?:, or a call
 * declared to return an array (vm_tern_branch_is_list's set). */
static int vm_tern_branch_is_list(CompCtx *ctx, StradaValue *b);
static int vm_tern_has_builtin_branch(CompCtx *ctx, StradaValue *n);
static int vm_tern_light(CompCtx *ctx, StradaValue *n);
static void vm_tern_light_mark(CompCtx *ctx, StradaValue *n, int slot, int64_t bit);
static int vm_method_arg_spreads(CompCtx *ctx, StradaValue *a) {
    if (vm_tern_light(ctx, ast_deref(a))) return 0;   /* vm_method_dyn_args */
    return vm_tern_branch_is_list(ctx, a);
}

/* Arguments of a method call that are themselves calls: whether one is
 * spread is known when it has run. They are flagged (uc_ctx 2, uc_list:
 * called in list context); each adds its bit to a hidden local (zeroed
 * here, before anything of the call is compiled) when it handed back a list
 * (BUILTIN_UCALL_IS). Returns that local's slot, or -1. VM_DYN_MASK_BIT in
 * the static mask keeps the spread path chosen. */
#define VM_DYN_MASK_BIT ((uint64_t)1 << 61)
static int vm_method_dyn_args(CompCtx *ctx, StradaValue *args, int first, int argc) {
    if (argc - first > 60 || argc <= first) return -1;
    for (int i = first; i < argc; i++) {
        StradaValue *a = ast_deref(ast_arr_get(args, i));
        if (a && !STRADA_IS_TAGGED_INT(a) && (int)ast_int(a, "type") == NI_SPREAD) return -1;
    }
    int slot = -1;
    static int mdm_serial = 0;
    for (int i = first; i < argc; i++) {
        StradaValue *a = ast_deref(ast_arr_get(args, i));
        if (!a || STRADA_IS_TAGGED_INT(a) || a->type != STRADA_HASH) continue;
        /* C ? f() : g(): both branches as lists (the static mask spreads it) */
        int light = vm_tern_light(ctx, a);
        if (!light && (int)ast_int(a, "type") == NI_TERNARY) { vm_array_flatten_kind(ctx, a); continue; }
        if (vm_ucall_kind(ctx, a) == 2 && ast_int(a, "uc_ctx") == 0) {
            /* a function declared `array`: its list (the static mask spreads it) */
            strada_hash_set(a->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
            strada_hash_set(a->value.hv, "uc_list", STRADA_MAKE_TAGGED_INT(1));
            continue;
        }
        if (!light && vm_ucall_kind(ctx, a) != 1) continue;
        if (!light && ast_int(a, "rla_slot") == 0 && (ast_int(a, "uc_ctx") != 0 || ast_int(a, "uc_arg") != 0)) continue;
        if (slot < 0) {
            char nm[48];
            snprintf(nm, sizeof(nm), "__mdm%d", mdm_serial++);
            slot = ctx_get_or_add_local(ctx, nm, '$');
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 0);
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
        }
        if (light) {
            vm_tern_light_mark(ctx, a, slot + 1, (int64_t)((uint64_t)1 << (i - first)));
            continue;
        }
        strada_hash_set(a->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
        strada_hash_set(a->value.hv, "uc_list", STRADA_MAKE_TAGGED_INT(1));
        strada_hash_set_take(a->value.hv, "rla_slot", strada_new_int(slot + 1));
        strada_hash_set_take(a->value.hv, "rla_bit", strada_new_int((int64_t)((uint64_t)1 << (i - first))));
    }
    return slot;
}
/* the mask operand: the static bits, plus the hidden local's */
/* Before OP_DYN_METHOD_CALL / OP_CAN in a program that has a private
 * function: the package this code is written in. */
static void vm_emit_dyn_caller(CompCtx *ctx) {
    if (!g_prog_has_private) return;
    const char *pkg = (ctx->cur_package && ctx->cur_package[0]) ? ctx->cur_package : "main";
    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)vm_chunk_add_str_const(ctx->chunk, pkg));
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_DYN_CALLER);
    vm_chunk_emit(ctx->chunk, 1);
    vm_chunk_emit(ctx->chunk, OP_POP);
}

static void vm_emit_spread_mask(CompCtx *ctx, uint64_t mask, int dyn_slot) {
    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
    vm_chunk_emit_i64(ctx->chunk, (int64_t)(mask & ~VM_DYN_MASK_BIT));
    if (dyn_slot >= 0) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)dyn_slot);
        vm_chunk_emit(ctx->chunk, OP_ADD);
    }
}

/* $v = f() / $h{k} = f() with f declared `array`: the count */
static void vm_assign_array_call_count(CompCtx *ctx, StradaValue *node) {
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node) || node->type != STRADA_HASH) return;
    StradaValue *at = ast_deref(ast_get(node, "target"));
    int att = (at && !STRADA_IS_TAGGED_INT(at)) ? (int)ast_int(at, "type") : 0;
    const char *aop = ast_str(node, "op");
    if (aop && strcmp(aop, "=") == 0 &&
        ((att == NI_VARIABLE && ast_str(at, "sigil")[0] == '$') || att == NI_HASH_ACCESS || att == NI_SUBSCRIPT ||
         att == NI_DEREF_HASH || att == NI_DEREF_ARRAY) &&
        vm_call_returns_array(ctx, ast_get(node, "value")))
        vm_sc_replace(node, "value");
}

/* A branch of ?: that is certainly a list (the compiled backend's
 * tern_branch_is_list): an array or hash by sigil, a list literal, `()`, a
 * range/slice, map/grep/sort, or a call declared to return an array. A
 * runtime builtin that is only checked at run time does not count. */
/* 1 when a branch of a `?:` is a call that may return a list */
static int vm_tern_has_call(CompCtx *ctx, StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    if ((int)ast_int(n, "type") == NI_TERNARY)
        return vm_tern_has_call(ctx, ast_get(n, "true_expr")) || vm_tern_has_call(ctx, ast_get(n, "false_expr"));
    int uk = vm_ucall_kind(ctx, n);
    return uk == 1 || uk == 2;
}
static int vm_tern_branch_is_list(CompCtx *ctx, StradaValue *b) {
    b = ast_deref(b);
    if (!b || STRADA_IS_TAGGED_INT(b) || b->type != STRADA_HASH) return 0;
    int t = (int)ast_int(b, "type");
    if (t == NI_TERNARY) {
        if (ast_int(b, "list_tern") == 1) return 1;
        /* C ? f() : g(): what f returned decides (its list flattens). Only
         * inside a ?: -- callers ask about plain calls themselves. */
        if (vm_tern_has_call(ctx, b)) return 1;
        return vm_tern_branch_is_list(ctx, ast_get(b, "true_expr")) ||
               vm_tern_branch_is_list(ctx, ast_get(b, "false_expr"));
    }
    if (t == NI_VARIABLE || t == NI_DEREF_SCALAR) {
        const char *sig = ast_str(b, "sigil");
        return sig && (sig[0] == '@' || sig[0] == '%');
    }
    if (t == NI_ANON_ARRAY && (int)ast_int(b, "is_list") == 1) return 1;
    if (vm_is_empty_list_node(b)) return 1;
    if (t == NI_RANGE || t == NI_ARRAY_SLICE || t == NI_HASH_SLICE) return 1;
    if (t == NI_MAP || t == NI_GREP || t == NI_SORT) return 1;
    if (t == NI_REGEX_MATCH) return ast_int(b, "list_ctx") == 1;
    if (t == NI_BINARY_OP && ast_str(b, "op") && strcmp(ast_str(b, "op"), "x") == 0) {   /* C ? (5) x 3 : 0 */
        StradaValue *xl = ast_deref(ast_get(b, "left"));
        if (!(xl && !STRADA_IS_TAGGED_INT(xl) && (int)ast_int(xl, "type") == NI_ANON_ARRAY && ast_int(xl, "is_list") == 1)) return 0;
        strada_hash_set(b->value.hv, "list_rep", STRADA_MAKE_TAGGED_INT(1));   /* compile_expr repeats the list */
        return 1;
    }
    if (t == NI_CALL) {
        const char *nm = ast_str(b, "name");
        if (!nm) return 0;
        if (strcmp(nm, "reverse") == 0 && (int)ast_int(b, "scalar_ctx") == 1) return 0;
        if (strcmp(nm, "split") == 0 || strcmp(nm, "keys") == 0 ||
            strcmp(nm, "values") == 0 || strcmp(nm, "reverse") == 0 ||
            strcmp(nm, "splice") == 0 || strcmp(nm, "each") == 0 || strcmp(nm, "sort") == 0 || strcmp(nm, "nsort") == 0 ||
            strcmp(nm, "captures") == 0 || strcmp(nm, "glob") == 0 ||
            strcmp(nm, "sys::unpack") == 0 || strcmp(nm, "core::unpack") == 0) return 1;
        int fidx = resolve_vm_func_idx(ctx, nm);
        if (fidx >= 0 && (ctx->prog->funcs[fidx].return_type == AST_TYPE_ARRAY || ctx->prog->funcs[fidx].return_type == 25)) return 1;
    }
    return 0;
}

/* One branch of a list ?: as a new array: `()` empty, a list its elements,
 * anything else one element. */
/* How the result of a call node is read (compiled cg_ucall_kind): 0 not a
 * user call or one that cannot return a list, 1 a method, a closure call or
 * a function declared scalar/dynamic/hash, 2 a function declared `array`. */
static int vm_ucall_kind(CompCtx *ctx, StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    int t = (int)ast_int(n, "type");
    if (t == NI_METHOD_CALL) {
        const char *mn = ast_str(n, "method");
        if (mn && (strcmp(mn, "isa") == 0 || strcmp(mn, "can") == 0)) return 0;
        return 1;
    }
    if (t == NI_DYN_METHOD_CALL || t == NI_SUPER_CALL || t == NI_CLOSURE_CALL) return 1;
    if (t == NI_CALL) {
        const char *nm = ast_str(n, "name");
        if (!nm || !ctx->prog) return 0;
        /* the builtin, also in a package with a function of that name */
        if (ast_int(n, "bi_bare") == 1) return 0;
        int fidx = resolve_vm_func_idx(ctx, nm);
        if (fidx < 0) return 0;
        int rt = ctx->prog->funcs[fidx].return_type;
        if (rt == AST_TYPE_ARRAY) return 2;
        /* every return is one plain value: one value in every context */
        if (rt == 6 && ctx->prog->funcs[fidx].ret_never_list) return 3;
        if (rt == 6 /* scalar */ || rt == 25 /* dynamic */ || rt == AST_TYPE_HASH_RET) return 1;
    }
    return 0;
}

/* Perl argument passing (compiled arg_list_cap): can this argument of a
 * user call be a list? 0 one value; 1 a list by its form; 2 the result of
 * a user call, a list only if its `return` was one. Looks only. */
/* A `?:` whose branches are each one plain value or a call that may return
 * a list, with at least one such call (compiled tern_light): its value is
 * read like a call's result, without a temporary array. 0 no, 1 plain
 * values only, 2 yes. */
static int vm_tern_light_part(CompCtx *ctx, StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    int t = (int)ast_int(n, "type");
    if (t == NI_TERNARY) {
        if (ast_int(n, "list_tern") == 1) return 0;
        int a = vm_tern_light_part(ctx, ast_get(n, "true_expr"));
        int b = a ? vm_tern_light_part(ctx, ast_get(n, "false_expr")) : 0;
        return !b ? 0 : (a == 2 || b == 2) ? 2 : 1;
    }
    switch (t) {
    case NI_INT_LITERAL: case NI_NUM_LITERAL: case NI_SUBSCRIPT: case NI_HASH_ACCESS:
    case NI_DEREF_ARRAY: case NI_DEREF_HASH: case NI_ANON_FUNC: case NI_C_TEMP:
        return 1;
    case NI_STR_LITERAL: return ast_int(n, "is_regex") ? 0 : 1;
    case NI_VARIABLE: case NI_DEREF_SCALAR: {
        const char *sig = ast_str(n, "sigil");
        return (sig && (sig[0] == '@' || sig[0] == '%')) ? 0 : 1;
    }
    case NI_BINARY_OP: {
        const char *op = ast_str(n, "op");
        return (op && op[0] && !op[1] && strchr(".+-*/%", op[0])) ? 1 : 0;
    }
    case NI_ANON_ARRAY: return ast_int(n, "is_list") == 1 ? 0 : 1;
    case NI_ANON_HASH: return vm_is_empty_list_node(n) ? 0 : 1;
    default: break;
    }
    int k = vm_ucall_kind(ctx, n);
    if (k == 3) return 1;
    if (k != 1) return 0;
    if (t == NI_CALL) {
        if (ast_int(n, "scalar_ctx") == 1) return 0;
        int fidx = resolve_vm_func_idx(ctx, ast_str(n, "name"));
        if (fidx >= 0 && ctx->prog->funcs[fidx].return_type == 25) return 0;
    }
    return 2;
}
static int vm_tern_light(CompCtx *ctx, StradaValue *n) {
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH || (int)ast_int(n, "type") != NI_TERNARY) return 0;
    return vm_tern_light_part(ctx, n) == 2;
}
/* Its calls run in list context and hand back what they returned; SLOT
 * (+1, or 0) and BIT as in vm_method_dyn_args. */
static void vm_tern_light_mark(CompCtx *ctx, StradaValue *n, int slot, int64_t bit) {
    n = ast_deref(n);
    if ((int)ast_int(n, "type") == NI_TERNARY) {
        vm_tern_light_mark(ctx, ast_get(n, "true_expr"), slot, bit);
        vm_tern_light_mark(ctx, ast_get(n, "false_expr"), slot, bit);
        return;
    }
    if (vm_ucall_kind(ctx, n) != 1) return;
    strada_hash_set(n->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
    strada_hash_set(n->value.hv, "uc_list", STRADA_MAKE_TAGGED_INT(1));
    if (slot > 0) {
        strada_hash_set_take(n->value.hv, "rla_slot", strada_new_int(slot));
        strada_hash_set_take(n->value.hv, "rla_bit", strada_new_int(bit));
    }
}

static int vm_arg_list_cap(CompCtx *ctx, StradaValue *a) {
    a = ast_deref(a);
    if (!a || STRADA_IS_TAGGED_INT(a) || a->type != STRADA_HASH) return 0;
    int t = (int)ast_int(a, "type");
    if (t == NI_SPREAD) return 1;
    if (t == NI_VARIABLE || t == NI_DEREF_SCALAR) {
        const char *sig = ast_str(a, "sigil");
        return (sig && (sig[0] == '@' || sig[0] == '%')) ? 1 : 0;
    }
    if (t == NI_ANON_ARRAY) return (int)ast_int(a, "is_list") == 1 ? 1 : 0;
    if (vm_is_empty_list_node(a)) return 1;
    if (t == NI_RANGE || t == NI_ARRAY_SLICE || t == NI_HASH_SLICE) return 1;
    if (t == NI_MAP || t == NI_GREP || t == NI_SORT) return 1;
    if (t == NI_REGEX_MATCH) return ast_int(a, "list_ctx") == 1;
    if (t == NI_BINARY_OP) {
        if (ast_int(a, "list_or_empty") == 1) return 1;
        const char *oop = ast_str(a, "op");
        if (oop && strcmp(oop, "x") == 0) {
            StradaValue *xl = ast_deref(ast_get(a, "left"));
            if (xl && !STRADA_IS_TAGGED_INT(xl) && (int)ast_int(xl, "type") == NI_ANON_ARRAY && ast_int(xl, "is_list") == 1) return 1;
        }
        if (oop && (strcmp(oop, "//") == 0 || strcmp(oop, "||") == 0) && vm_is_empty_list_node(ast_get(a, "right"))) return 1;
        return 0;
    }
    if (t == NI_TERNARY && vm_tern_light(ctx, a)) return 2;
    if (t == NI_TERNARY) return (ast_int(a, "list_tern") == 1 || vm_tern_branch_is_list(ctx, a)) ? 1 : 0;
    if (t == NI_METHOD_CALL || t == NI_DYN_METHOD_CALL || t == NI_SUPER_CALL || t == NI_CLOSURE_CALL)
        return vm_ucall_kind(ctx, a) == 1 ? 2 : 0;
    if (t == NI_CALL) {
        if ((int)ast_int(a, "scalar_ctx") == 1) return 0;
        const char *nm = ast_str(a, "name");
        if (!nm) return 0;
        const char *cn = nm;
        if (strncmp(nm, "core::", 6) == 0 || strncmp(nm, "sys::", 5) == 0) cn = strchr(nm, ':') + 2;
        if (strcmp(cn, "split") == 0 || strcmp(cn, "keys") == 0 || strcmp(cn, "values") == 0 || strcmp(cn, "reverse") == 0
            || strcmp(nm, "splice") == 0 || strcmp(nm, "each") == 0 || strcmp(nm, "sort") == 0 || strcmp(nm, "nsort") == 0
            || strcmp(nm, "captures") == 0 || strcmp(nm, "glob") == 0 || (cn != nm && strcmp(cn, "unpack") == 0)) return 1;
        int uk = vm_ucall_kind(ctx, a);
        if (uk == 2) return 1;
        if (uk == 1) return 2;
    }
    return 0;
}

/* The literal { k1 => v1, ... } as a list node (compiler/AST.strada
 * ast_anon_hash_list; written in C because lib/Eval renames Strada's
 * functions). */
static StradaValue *vm_anon_hash_list(StradaValue *node) {
    StradaValue *keys = ast_deref(ast_get(node, "keys")), *kx = ast_deref(ast_get(node, "key_exprs"));
    StradaValue *vals = ast_deref(ast_get(node, "values"));
    int n = (int)ast_int(node, "pair_count");
    StradaValue *ln = strada_new_hash(), *el = strada_new_array();
    for (int i = 0; i < n; i++) {
        StradaValue *k = kx ? ast_deref(ast_arr_get(kx, i)) : NULL;
        if (k && !STRADA_IS_TAGGED_INT(k) && k->type == STRADA_HASH) strada_array_push(el->value.av, k);
        else {
            StradaValue *kn = strada_new_hash();
            strada_hash_set_take(kn->value.hv, "type", strada_new_int(NI_STR_LITERAL));
            strada_hash_set(kn->value.hv, "value", strada_array_get(keys->value.av, i));
            strada_array_push_take(el->value.av, kn);
        }
        StradaValue *v = ast_deref(ast_arr_get(vals, i));
        int vt = (v && !STRADA_IS_TAGGED_INT(v) && v->type == STRADA_HASH) ? (int)ast_int(v, "type") : 0;
        if (vt == NI_ARRAY_SLICE || vt == NI_HASH_SLICE) strada_hash_set_take(v->value.hv, "scalar_ctx", strada_new_int(0));
        strada_array_push(el->value.av, v);
    }
    strada_hash_set_take(ln->value.hv, "type", strada_new_int(NI_ANON_ARRAY));
    strada_hash_set_take(ln->value.hv, "elements", el);
    strada_hash_set_take(ln->value.hv, "element_count", strada_new_int(n * 2));
    strada_hash_set_take(ln->value.hv, "is_list", strada_new_int(1));
    return ln;
}

/* { k => f() } (compiled: anon_hash_lists). 0 no value can be a list, 1 one
 * is by its form (hl_list: the literal as a list), 2 results of calls may be. */
static int vm_hash_lists(CompCtx *ctx, StradaValue *node) {
    if (ast_int(node, "hl_seen") == 1) return (int)ast_int(node, "hl_mode");
    StradaValue *vals = ast_deref(ast_get(node, "values"));
    int n = (int)ast_int(node, "pair_count"), mode = 0;
    if (!vals || STRADA_IS_TAGGED_INT(vals) || vals->type != STRADA_ARRAY) return 0;
    for (int i = 0; i < n; i++) {
        StradaValue *v = ast_deref(ast_arr_get(vals, i));
        int cap = vm_arg_list_cap(ctx, v);
        if (cap == 0 && v && !STRADA_IS_TAGGED_INT(v) && v->type == STRADA_HASH && (int)ast_int(v, "type") == NI_TERNARY
            && vm_array_flatten_kind(ctx, v) != 0) cap = 1;
        if (cap == 2 && ast_int(v, "uc_ctx") != 0 && ast_int(v, "rla_slot") == 0) cap = 1;
        if (cap == 1) mode = 1;
        else if (cap == 2 && !mode) mode = 2;
    }
    if (mode == 2 && n > 60) mode = 1;
    strada_hash_set(node->value.hv, "hl_seen", STRADA_MAKE_TAGGED_INT(1));
    strada_hash_set(node->value.hv, "hl_mode", STRADA_MAKE_TAGGED_INT(mode));
    if (mode == 1) strada_hash_set_take(node->value.hv, "hl_list", vm_anon_hash_list(node));
    return mode;
}

/* Arguments of a user call are a list (Perl): an argument that is itself a
 * call is made in list context and passed as it came back. A variadic
 * callee flattens it (vm_array_flatten_kind takes over), a fixed parameter
 * receives it whole (BUILTIN_UCALL_ARG). Method arguments are handled by
 * vm_method_dyn_args. */
static void vm_ucall_args_mark(CompCtx *ctx, StradaValue *node) {
    int t = (int)ast_int(node, "type");
    if (t != NI_CALL) return;   /* closure and method arguments: vm_method_dyn_args */
    StradaValue *args = ast_get(node, "args");
    int argc = (int)ast_int(node, "arg_count");
    for (int i = 0; i < argc; i++) {
        StradaValue *a = ast_deref(ast_arr_get(args, i));
        if (!a || STRADA_IS_TAGGED_INT(a) || a->type != STRADA_HASH) continue;
        if ((int)ast_int(a, "type") == NI_SPREAD) {
            a = ast_deref(ast_get(a, "target"));
            if (!a || STRADA_IS_TAGGED_INT(a) || a->type != STRADA_HASH) continue;
            if (vm_ucall_kind(ctx, a) != 0 && ast_int(a, "uc_ctx") == 0) {
                strada_hash_set(a->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
                strada_hash_set(a->value.hv, "uc_list", STRADA_MAKE_TAGGED_INT(1));
            }
            continue;
        }
        int auk = vm_ucall_kind(ctx, a);
        if ((auk == 1 || auk == 2) && ast_int(a, "uc_ctx") == 0 && ast_int(a, "uc_arg") == 0)
            strada_hash_set(a->value.hv, "uc_arg", STRADA_MAKE_TAGGED_INT(1));
    }
}

/* A list consumer that reads a call's raw result itself (my @a = f(),
 * foreach (f()), my ($x, $y) = f()): compile the call in list context and
 * turn what came back into the list (BUILTIN_UCALL_ARRAY). Returns 0 when
 * the expression is not a user call (nothing is emitted). */
static int compile_ucall_as_list(CompCtx *ctx, StradaValue *expr) {
    StradaValue *d = ast_deref(expr);
    if (!d || STRADA_IS_TAGGED_INT(d) || d->type != STRADA_HASH || vm_ucall_kind(ctx, d) == 0) return 0;
    strada_hash_set(d->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
    strada_hash_set(d->value.hv, "uc_list", STRADA_MAKE_TAGGED_INT(1));
    ctx->ucall_end = (size_t)-1;
    compile_expr_in_ctx(ctx, expr, 1);
    if ((int)ast_int(d, "type") != NI_CALL || ctx->ucall_end == ctx->chunk->code_len) {
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_UCALL_ARRAY);
        vm_chunk_emit(ctx->chunk, 1);
        return 1;
    }
    return 2;   /* compiled as a builtin */
}

/* Is what `return EXPR` hands back an array other code can still reach (a
 * package or captured variable, @{$r})? A list caller gets a copy then
 * (VM_RET_LIVE), as in Perl: the caller's loop, or a later operand, may
 * change the array. */
#define VM_RET_LIVE 32
static int vm_lr_var_private(CompCtx *ctx, StradaValue *var);
static int vm_ret_live(CompCtx *ctx, StradaValue *v) {
    if (!v || STRADA_IS_TAGGED_INT(v) || v->type != STRADA_HASH) return 0;
    int t = (int)ast_int(v, "type");
    if (t != NI_VARIABLE && t != NI_DEREF_SCALAR) return 0;
    const char *sig = ast_str(v, "sigil");
    if (!sig || sig[0] != '@') return 0;
    if (t == NI_VARIABLE && vm_lr_var_private(ctx, v)) return 0;
    return VM_RET_LIVE;
}

/* A function declared `array`: every return is its list, read by the
 * caller's context (BUILTIN_RET_LIST). */
static void emit_array_fn_ret(CompCtx *ctx, int rform, int live) {
    emit_push_int(ctx->chunk, (rform == 2 ? 2 : 1) | live);
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_RET_LIST);
    vm_chunk_emit(ctx->chunk, 2);
}

/* ast_is_plain_value (compiler/AST.strada): a literal, or arithmetic /
 * concatenation. */
static int vm_is_plain_value_node(StradaValue *d) {
    if (!d || STRADA_IS_TAGGED_INT(d) || d->type != STRADA_HASH) return 0;
    int t = (int)ast_int(d, "type");
    if (t == NI_INT_LITERAL || t == NI_NUM_LITERAL) return 1;
    if (t == NI_STR_LITERAL) return ast_int(d, "is_regex") != 1;
    if (t == NI_BINARY_OP) {
        const char *o = ast_str(d, "op");
        return o && (!strcmp(o, ".") || !strcmp(o, "+") || !strcmp(o, "-") || !strcmp(o, "*") ||
                     !strcmp(o, "/") || !strcmp(o, "%") || !strcmp(o, "**"));
    }
    return 0;
}

/* A call to a builtin (no function of the program by that name), whose
 * result may be a list or one value. */
static int vm_node_builtin_call(CompCtx *ctx, StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    if ((int)ast_int(n, "type") != NI_CALL) return 0;
    const char *nm = ast_str(n, "name");
    if (!nm || !nm[0]) return 0;
    if (strcmp(nm, "scalar") == 0 || strcmp(nm, "int") == 0 || strcmp(nm, "num") == 0) return 0;
    return resolve_vm_func_idx(ctx, nm) < 0;
}
/* A builtin that hands back one stored value, a reference included
 * (ast_is_item_builtin in AST.strada: change both). */
static int vm_is_item_builtin(CompCtx *ctx, StradaValue *n) {
    n = ast_deref(n);
    if (!vm_node_builtin_call(ctx, n) || ast_int(n, "del_slice") == 1) return 0;
    const char *nm = ast_str(n, "name");
    static const char *const names[] = { "shift", "pop", "delete", "clone", "sys::clone", "bless", "tied", "deref", "hash_get",
        "async::recv", "async::try_recv", "thread::tls_get", "sys::global_get", NULL };
    /* (core::X is written sys::X in the table: the compiler's own spelling) */
    int core = strncmp(nm, "core::", 6) == 0;
    for (int i = 0; names[i]; i++) {
        if (strcmp(nm, names[i]) == 0) return 1;
        if (core && strncmp(names[i], "sys::", 5) == 0 && strcmp(nm + 6, names[i] + 5) == 0) return 1;
    }
    return 0;
}
static int vm_tern_has_builtin_branch(CompCtx *ctx, StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    if ((int)ast_int(n, "type") != NI_TERNARY) return vm_node_builtin_call(ctx, n);
    return vm_tern_has_builtin_branch(ctx, ast_get(n, "true_expr")) ||
           vm_tern_has_builtin_branch(ctx, ast_get(n, "false_expr"));
}

/* The condition of a ?:. For A && LIST and the like (ast_logic_to_tern) A is
 * evaluated once, into a hidden local that the other branch reads. */
static void compile_tern_cond(CompCtx *ctx, StradaValue *node) {
    compile_expr(ctx, ast_get(node, "condition"));
    const char *nm = ast_str(node, "lg_name");
    if (!nm || !nm[0]) return;
    int slot = ctx_get_or_add_local(ctx, nm, '$');
    emit_reset_store_local(ctx, slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
    if (ast_int(node, "lg_def") == 1) vm_chunk_emit(ctx->chunk, OP_DEFINED);
}
static void compile_tern_list_branch(CompCtx *ctx, StradaValue *b) {
    StradaValue *d = ast_deref(b);
    if (d && !STRADA_IS_TAGGED_INT(d) && (int)ast_int(d, "type") == NI_TERNARY &&
        vm_array_flatten_kind(ctx, d) != 0 && ast_int(d, "tern_item") != 1) {
        compile_expr(ctx, b);            /* a nested list ?: is an array already */
        return;
    }
    vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
    vm_chunk_emit_u32(ctx->chunk, 4);
    if (vm_is_empty_list_node(d)) return;
    if (d && !STRADA_IS_TAGGED_INT(d) && (int)ast_int(d, "type") == NI_ANON_ARRAY && ast_int(d, "is_pair") == 1) {
        /* (k => v): two items */
        StradaValue *pe = ast_deref(ast_get(d, "elements"));
        for (int pi = 0; pi < 2; pi++) {
            vm_chunk_emit(ctx->chunk, OP_DUP);
            compile_expr(ctx, ast_arr_get(pe, pi));
            vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
        }
        return;
    }
    vm_chunk_emit(ctx->chunk, OP_DUP);
    if (vm_array_flatten_kind(ctx, b) == 0 && vm_node_builtin_call(ctx, b) && !vm_is_item_builtin(ctx, b)) {
        /* a builtin's result: its elements when it is an array, else one item */
        compile_expr(ctx, b);
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_REV_LISTIFY);
        vm_chunk_emit(ctx->chunk, 1);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
        return;
    }
    compile_list_src(ctx, b);
    vm_chunk_emit(ctx->chunk, vm_array_flatten_kind(ctx, b) != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
}

static int vm_array_flatten_kind(CompCtx *ctx, StradaValue *elem) {
    elem = ast_deref(elem);
    if (!elem || STRADA_IS_TAGGED_INT(elem)) return 0;
    int t = (int)ast_int(elem, "type");
    /* C ? LIST : LIST in a list: the chosen branch's elements (Perl). The
     * node is flagged the first time a list context asks; compile_expr then
     * makes every branch a new array. */
    if (t == NI_BINARY_OP && elem->type == STRADA_HASH) {
        /* A // () / A || () in a list: A as one item, or nothing (Perl) */
        if (ast_int(elem, "list_or_empty") == 1) return 2;
        const char *oop = ast_str(elem, "op");
        /* (LIST) x N as a list item: the repeated list's elements */
        if (ast_int(elem, "list_rep") == 1) return 2;
        if (oop && strcmp(oop, "x") == 0) {
            StradaValue *xl = ast_deref(ast_get(elem, "left"));
            if (xl && !STRADA_IS_TAGGED_INT(xl) && (int)ast_int(xl, "type") == NI_ANON_ARRAY && ast_int(xl, "is_list") == 1) {
                strada_hash_set(elem->value.hv, "list_rep", STRADA_MAKE_TAGGED_INT(1));
                return 2;
            }
        }
        if (oop && (strcmp(oop, "//") == 0 || strcmp(oop, "||") == 0) && vm_is_empty_list_node(ast_get(elem, "right"))) {
            strada_hash_set(elem->value.hv, "list_or_empty", STRADA_MAKE_TAGGED_INT(1));
            return 2;
        }
    }
    if (t == NI_TERNARY) {
        if (ast_int(elem, "list_tern") == 1 || ast_int(elem, "tern_item") == 1) return 2;
        if (vm_tern_light(ctx, elem)) {
            vm_tern_light_mark(ctx, elem, 0, 0);
            strada_hash_set(elem->value.hv, "tern_item", STRADA_MAKE_TAGGED_INT(1));
            return 2;
        }
        if (elem->type == STRADA_HASH && vm_tern_branch_is_list(ctx, elem)) {
            strada_hash_set(elem->value.hv, "list_tern", STRADA_MAKE_TAGGED_INT(1));
            return 2;
        }
        return 0;
    }
    /* %h / %$r in list context: its key/value pairs (OP_ARRAY_EXTEND
     * flattens a hash source into pairs) */
    if (t == NI_VARIABLE) {
        const char *sig = ast_str(elem, "sigil");
        if (sig[0] == '@' || sig[0] == '%') return 1;
        return 0;
    }
    if (t == NI_DEREF_SCALAR) {
        const char *sig = ast_str(elem, "sigil");
        if (sig && (sig[0] == '@' || sig[0] == '%')) return 1;
        return 0;
    }
    if (t == NI_ANON_ARRAY && (int)ast_int(elem, "is_list") == 1) return 2;
    if (vm_is_empty_list_node(elem)) return 2;
    if (t == NI_REGEX_MATCH) return ast_int(elem, "list_ctx") == 1 ? 2 : 0;
    if (t == NI_MAP || t == NI_GREP || t == NI_SORT) return 2;
    /* A call to a user function, method or closure as a list item: its
     * elements when it returned a list, itself as one item otherwise
     * (compiled array_flatten_kind / cg_ucall_kind). */
    if ((t == NI_METHOD_CALL || t == NI_DYN_METHOD_CALL || t == NI_SUPER_CALL || t == NI_CLOSURE_CALL || t == NI_CALL) &&
        elem->type == STRADA_HASH) {
        int uk = vm_ucall_kind(ctx, elem);
        if (uk == 3) return 0;   /* never a list: one item */
        if (uk != 0 && !(t == NI_CALL && ast_int(elem, "scalar_ctx") == 1)) {
            strada_hash_set(elem->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(1));
            return 2;
        }
        if (t != NI_CALL) return 0;
    }
    /* as compiled array_flatten_kind: ranges, slices and @{...} derefs */
    if (t == NI_RANGE || t == NI_ARRAY_SLICE || t == NI_HASH_SLICE) return 2;
    if (t == NI_CALL) {
        const char *nm = ast_str(elem, "name");
        const char *check_nm = nm;
        char nbuf[256];
        /* reverse(...) in scalar context is a string */
        if (nm && (strcmp(nm, "reverse") == 0 || strcmp(nm, "splice") == 0) && (int)ast_int(elem, "scalar_ctx") == 1) return 0;
        if (strncmp(nm, "core::", 6) == 0) {
            snprintf(nbuf, sizeof(nbuf), "sys::%s", nm + 6);
            check_nm = nbuf;
        }
        if (strcmp(check_nm, "split") == 0 || strcmp(check_nm, "keys") == 0 ||
            strcmp(check_nm, "values") == 0 || strcmp(check_nm, "reverse") == 0 ||
            strcmp(check_nm, "splice") == 0 || strcmp(check_nm, "each") == 0 || strcmp(check_nm, "sys::split") == 0 || strcmp(check_nm, "sys::keys") == 0 ||
            strcmp(check_nm, "sys::values") == 0 || strcmp(check_nm, "sys::reverse") == 0) {
            return 2;
        }
        int fidx = resolve_vm_func_idx(ctx, nm);
        if (fidx >= 0 && ctx->prog->funcs[fidx].return_type == AST_TYPE_ARRAY) {
            return 2;
        }
        /* a `dynamic` function as a list item: list context, flattened when
         * it returns an array (compiled array_flatten_kind) */
        if (fidx >= 0 && ctx->prog->funcs[fidx].return_type == 25 && elem->type == STRADA_HASH) {
            strada_hash_set(elem->value.hv, "want_list", STRADA_MAKE_TAGGED_INT(1));
            return 2;
        }
        /* runtime builtins returning a list (core::unpack, re::captures, ...) */
        if (fidx < 0) {
            const char *dc = strstr(check_nm, "::");
            if (dc) {
                size_t nl = (size_t)(dc - check_nm);
                if ((nl == 3 && (strncmp(check_nm, "sys", 3) == 0 || strncmp(check_nm, "str", 3) == 0)) ||
                    (nl == 4 && (strncmp(check_nm, "math", 4) == 0 || strncmp(check_nm, "utf8", 4) == 0)) ||
                    (nl == 2 && strncmp(check_nm, "re", 2) == 0))
                    return 2;
            }
            if (strcmp(check_nm, "captures") == 0 || strcmp(check_nm, "sort") == 0 ||
                strcmp(check_nm, "nsort") == 0 || strcmp(check_nm, "glob") == 0)
                return 2;
        }
    }
    return 0;
}

/* The expression is a whole array/hash (@a, %h, @{$r}), not a scalar that
 * may hold a reference: the VM keeps the container itself in a scalar, so
 * typeof/dump need the distinction from the source. */
static int vm_node_is_container(StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n)) return 0;
    int t = (int)ast_int(n, "type");
    if (t != NI_VARIABLE && t != NI_DEREF_SCALAR) return 0;
    const char *sg = ast_str(n, "sigil");
    return sg && (sg[0] == '@' || sg[0] == '%');
}

/* ===== Late operand read =====
 * Perl reads an operand that is a variable or an element when the operator
 * runs, not where it is written: `$x . f()` with f assigning $x gives the
 * new value, and so do `$a[0] + f()`, `($h{k}, f())` and `g($x, f())`. The
 * stack machine reads an operand when it is compiled, so for an operator,
 * call or list literal that has such an operand in front of one with
 * effects, every other operand up to the last one with effects is
 * evaluated first, in order, into a hidden local, and stands in the
 * operand list as that local. The element's own subscripts are evaluated
 * where they are written, the same way. Nothing changes for an operand
 * list without that shape. (Compiled code: ord_auto_ops / ord_hoist in
 * CodeGen.strada.) */
#define VM_LR_MAX 64
typedef struct {
    StradaValue *owner;      /* the hash node that holds the operand, or NULL */
    const char *key;         /* its field */
    StradaArray *arr;        /* or the array that holds it */
    size_t idx;
    StradaValue *orig;       /* the operand, while a stand-in is in its place */
    StradaValue *synth;
    int list;                /* 1: a list consumer reads this operand */
} VMLrOp;

static StradaValue *vm_lr_get(VMLrOp *o) {
    if (o->arr) return o->idx < o->arr->size ? o->arr->elements[o->arr->head + o->idx] : NULL;
    StradaValue *h = ast_deref(o->owner);
    if (!h || STRADA_IS_TAGGED_INT(h) || h->type != STRADA_HASH) return NULL;
    return strada_hash_get(h->value.hv, o->key);
}

static void vm_lr_swap_in(VMLrOp *o, StradaValue *synth) {
    o->orig = vm_lr_get(o);
    o->synth = synth;
    if (o->arr) {
        o->arr->elements[o->arr->head + o->idx] = synth;
    } else {
        strada_incref(o->orig);
        strada_hash_set(ast_deref(o->owner)->value.hv, o->key, synth);
    }
}

static void vm_lr_swap_out(VMLrOp *o) {
    if (!o->synth) return;
    if (o->arr) {
        o->arr->elements[o->arr->head + o->idx] = o->orig;
    } else {
        strada_hash_set(ast_deref(o->owner)->value.hv, o->key, o->orig);
        strada_decref(o->orig);
    }
    strada_decref(o->synth);
    o->synth = NULL;
}

static int vm_lr_is_const(StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 1;
    int t = (int)ast_int(n, "type");
    return t == NI_INT_LITERAL || t == NI_NUM_LITERAL || t == NI_STR_LITERAL || t == NI_UNDEF;
}

/* the variable at the bottom of $a[i] / $h{k}{j} / $r->[i]{k}, or NULL */
static StradaValue *vm_lr_root(StradaValue *n) {
    for (int guard = 0; guard < 64; guard++) {
        n = ast_deref(n);
        if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return NULL;
        int t = (int)ast_int(n, "type");
        if (t == NI_VARIABLE) return n;
        if (t == NI_SUBSCRIPT) n = ast_get(n, "array");
        else if (t == NI_HASH_ACCESS) n = ast_get(n, "hash");
        else if (t == NI_DEREF_ARRAY || t == NI_DEREF_HASH) n = ast_get(n, "ref");
        else return NULL;
    }
    return NULL;
}

/* What the operands behind an element operand do to containers: 1 one removes
 * from or shifts the element's container, 2 another one, 4 assigns something in
 * the element's container, 8 runs code that may assign anything. (ord_moves in
 * CodeGen.strada: change both.) */
static int vm_lr_moves(StradaValue *n, StradaValue *elem, const char *root, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || depth > 200) return 0;
    int r = 0;
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++) r |= vm_lr_moves(av->elements[av->head + i], elem, root, depth + 1);
        return r;
    }
    if (n->type != STRADA_HASH) return 0;
    int t = strada_hash_get(n->value.hv, "type") ? (int)ast_int(n, "type") : 0;
    if (t == NI_ANON_FUNC) return 0;
    StradaValue *tg = NULL;
    int removes = 0;
    if (t == NI_CALL) {
        const char *nm = ast_str(n, "name");
        int del = strcmp(nm, "delete") == 0;
        if (del || strcmp(nm, "shift") == 0 || strcmp(nm, "pop") == 0 || strcmp(nm, "splice") == 0 || strcmp(nm, "unshift") == 0) {
            removes = 1;
            tg = ast_deref(ast_arr_get(ast_get(n, "args"), 0));
            if (del && tg && !STRADA_IS_TAGGED_INT(tg) && tg->type == STRADA_HASH) {
                /* another key of the same hash, both written out: not this one */
                StradaValue *k1 = ast_deref(ast_get(tg, "key")), *k2 = ast_deref(ast_get(elem, "key"));
                StradaValue *c1 = ast_deref(ast_get(tg, "hash")), *c2 = ast_deref(ast_get(elem, "hash"));
                if (!c1) c1 = ast_deref(ast_get(tg, "ref"));
                if (!c2) c2 = ast_deref(ast_get(elem, "ref"));
                int plain = c1 && c2 && !STRADA_IS_TAGGED_INT(c1) && !STRADA_IS_TAGGED_INT(c2) && c1->type == STRADA_HASH && c2->type == STRADA_HASH
                    && (int)ast_int(c1, "type") == NI_VARIABLE && (int)ast_int(c2, "type") == NI_VARIABLE;
                if (plain && k1 && k2 && !STRADA_IS_TAGGED_INT(k1) && !STRADA_IS_TAGGED_INT(k2) && k1->type == STRADA_HASH && k2->type == STRADA_HASH
                    && (int)ast_int(k1, "type") == NI_STR_LITERAL && (int)ast_int(k2, "type") == NI_STR_LITERAL
                    && strcmp(ast_str(k1, "value"), ast_str(k2, "value")) != 0) { removes = 0; tg = NULL; }
            }
        } else if (ast_int(n, "bi_bare") != 1 && strncmp(nm, "sys::", 5) != 0 && strncmp(nm, "math::", 6) != 0) r |= 8;
    } else if (t == NI_METHOD_CALL || t == NI_DYN_METHOD_CALL || t == NI_SUPER_CALL || t == NI_CLOSURE_CALL) r |= 8;
    else if (t == NI_ASSIGN || t == NI_REGEX_SUBST || t == NI_TR) { tg = ast_get(n, "target"); r |= 8; }
    else if (t == NI_INCREMENT) { tg = ast_get(n, "operand"); r |= 8; }
    tg = ast_deref(tg);
    if (removes && !tg) r |= 2;
    if (tg && !STRADA_IS_TAGGED_INT(tg) && tg->type == STRADA_HASH) {
        if ((int)ast_int(tg, "type") == NI_DEREF_SCALAR && ast_get(tg, "ref")) tg = ast_get(tg, "ref");
        StradaValue *tr = vm_lr_root(tg);
        int same = tr && strcmp(ast_str(tr, "name"), root) == 0;
        if (removes) r |= same ? 1 : 2;
        else if (same) r |= 4;
    }
    StradaHash *hv = n->value.hv;
    for (uint32_t i = 0; hv && i < hv->next_slot; i++) {
        StradaValue *c = hv->entries[i].value;
        if (!hv->entries[i].key || !c || STRADA_IS_TAGGED_INT(c)) continue;
        if (c->type == STRADA_REF || c->type == STRADA_HASH || c->type == STRADA_ARRAY) r |= vm_lr_moves(c, elem, root, depth + 1);
    }
    return r;
}
/* 1 when the element operand must be read where it is written, because what
 * follows takes elements out of its container: `($a[0], shift(@a))`. */
static int vm_lr_early_bits(int r) {
    if (r & 4) return 0;
    return (r & 1) || ((r & 2) && !(r & 8));
}
static StradaValue *vm_lr_elem_root(StradaValue *e) {
    if (!e || STRADA_IS_TAGGED_INT(e) || e->type != STRADA_HASH) return NULL;
    int t = (int)ast_int(e, "type");
    if (t != NI_SUBSCRIPT && t != NI_HASH_ACCESS && t != NI_DEREF_ARRAY && t != NI_DEREF_HASH) return NULL;
    return vm_lr_root(e);
}

/* 1 a scalar variable, 2 an element of a variable, 0 anything else */
static int vm_lr_late_form(StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    int t = (int)ast_int(n, "type");
    if (t == NI_VARIABLE) {
        const char *sg = ast_str(n, "sigil");
        return (!sg[0] || sg[0] == '$') ? 1 : 0;
    }
    if (t == NI_DEREF_SCALAR) {   /* $$r: read late; $r itself where it is written */
        const char *sg = ast_str(n, "sigil");
        return (!sg[0] || sg[0] == '$') ? 2 : 0;
    }
    if (t != NI_SUBSCRIPT && t != NI_HASH_ACCESS && t != NI_DEREF_ARRAY && t != NI_DEREF_HASH) return 0;
    return vm_lr_root(n) ? 2 : 0;
}

/* Does any text under n name `name` as an identifier? (Variable nodes,
 * regex and replacement text, __C__ code: every string of the subtree.) */
static int vm_lr_mentions(StradaValue *n, const char *name, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n)) return 0;
    if (depth > 200) return 1;
    if (n->type == STRADA_STR) return vm_code_names_ident(n->value.pv, name);
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_lr_mentions(av->elements[av->head + i], name, depth + 1)) return 1;
        return 0;
    }
    if (n->type != STRADA_HASH || !n->value.hv) return 0;
    StradaHash *hv = n->value.hv;
    for (size_t i = 0; i < hv->next_slot; i++)
        if (hv->entries[i].key && vm_lr_mentions(hv->entries[i].value, name, depth + 1)) return 1;
    return 0;
}

/* Can code outside the running expression reach the local `name`? Only
 * through one of the forms ast_may_box_locals looks for (a closure, a
 * reference, a sort block, tie) that names it. */
static int vm_lr_name_shared(StradaValue *n, const char *name, int depth) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n)) return 0;
    if (depth > 200) return 1;
    if (n->type == STRADA_ARRAY) {
        StradaArray *av = n->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_lr_name_shared(av->elements[av->head + i], name, depth + 1)) return 1;
        return 0;
    }
    if (n->type != STRADA_HASH || !n->value.hv) return 0;
    int type = (int)ast_int(n, "type");
    int boxes = (type == NI_ANON_FUNC || type == NI_ASYNC_FUNC || type == NI_REF || type == NI_SORT);
    if (type == NI_UNARY_OP) {
        const char *op = ast_str(n, "op");
        if (op && op[0] == '\\') boxes = 1;
    } else if (type == NI_CALL) {
        const char *cn = ast_str(n, "name");
        if (cn && (strcmp(cn, "tie") == 0 || strcmp(cn, "refto") == 0)) boxes = 1;
    }
    if (boxes) return vm_lr_mentions(n, name, depth + 1);
    StradaHash *hv = n->value.hv;
    for (size_t i = 0; i < hv->next_slot; i++)
        if (hv->entries[i].key && vm_lr_name_shared(hv->entries[i].value, name, depth + 1)) return 1;
    return 0;
}

/* A scalar variable only the running expression itself can write: a local
 * slot of a named function that no closure, reference, sort block or tie
 * names. */
static int vm_lr_var_private(CompCtx *ctx, StradaValue *var) {
    const char *name = ast_str(var, "name");
    if (find_local_var_slot(ctx, var) < 0 || ctx->is_closure) return 0;
    if (!ctx->may_box_locals) return 1;
    if (!ctx->lr_body) return 0;
    return !vm_lr_name_shared(ctx->lr_body, name, 0) && !vm_lr_name_shared(ctx->lr_params, name, 0);
}

/* Can code in the operands behind position `from` change scalar variable
 * `var`? A private local can only be written by the expression itself. */
static int vm_lr_var_at_risk(CompCtx *ctx, StradaValue *var, VMLrOp *ops, int n, int from) {
    const char *name = ast_str(var, "name");
    if (!vm_lr_var_private(ctx, var)) return 1;
    for (int i = from; i < n; i++)
        if (vm_node_writes_var(vm_lr_get(&ops[i]), name, 0)) return 1;
    return 0;
}

static StradaValue *vm_lr_var_node(const char *name, char sigil) {
    StradaValue *h = strada_new_hash();
    char sg[2] = { sigil, 0 };
    strada_hash_set_take(h->value.hv, "type", strada_new_int(NI_VARIABLE));
    strada_hash_set_take(h->value.hv, "name", strada_new_str(name));
    strada_hash_set_take(h->value.hv, "sigil", strada_new_str(sg));
    return h;
}

static int ctx_expr_is_int(CompCtx *ctx, StradaValue *node);

/* Evaluate the operand in *o now, into a new hidden local, and leave that
 * local in its place. */
static void vm_lr_hoist(CompCtx *ctx, VMLrOp *o) {
    StradaValue *op = vm_lr_get(o);
    char nm[32];
    int as_list = o->list && vm_arg_list_cap(ctx, op) != 0;
    snprintf(nm, sizeof(nm), as_list ? "__lra%d" : "__lr%d", ctx->lr_depth++);
    if (as_list) {
        /* the operand's items, as the list consumer would have taken them */
        StradaValue *ln = strada_new_hash();
        StradaValue *el = strada_new_array();
        strada_array_push(el->value.av, op);
        strada_hash_set_take(ln->value.hv, "type", strada_new_int(NI_ANON_ARRAY));
        strada_hash_set_take(ln->value.hv, "elements", el);
        strada_hash_set_take(ln->value.hv, "element_count", strada_new_int(1));
        strada_hash_set_take(ln->value.hv, "is_list", strada_new_int(1));
        compile_expr(ctx, ln);
        strada_decref(ln);
        int slot = ctx_get_or_add_local(ctx, nm, '@');
        emit_reset_store_local(ctx, slot);
        vm_lr_swap_in(o, vm_lr_var_node(nm, '@'));
        return;
    }
    int is_int = ctx_expr_is_int(ctx, op);
    compile_expr(ctx, op);
    int slot = ctx_get_or_add_local(ctx, nm, '$');
    if (slot >= 0 && slot < 256) ctx->local_types[slot] = is_int ? 1 : 0;
    emit_reset_store_local(ctx, slot);
    vm_lr_swap_in(o, vm_lr_var_node(nm, '$'));
}

/* builtins whose arguments are not all plain values evaluated once */
static int vm_lr_skip_builtin(const char *nm, int argc) {
    static const char *const skip[] = {
        "pop", "shift", "splice", "delete", "exists", "defined", "chomp", "chop", "each", "keys",
        "values", "tie", "tied", "untie", "undef", "scalar", "map", "grep", "sort", "nsort",
        "weaken", "isweak", "reserve", "array_reserve", "lock_keys", "wantarray", "refcount",
        "int_ptr", "num_ptr", "free", "release", "local", "reverse", "__strong_copy", "deref_set",
        "bless", "die", NULL };
    const char *cn = nm;
    if (strncmp(nm, "core::", 6) == 0 || strncmp(nm, "sys::", 5) == 0) cn = strchr(nm, ':') + 2;
    for (int i = 0; skip[i]; i++) if (strcmp(cn, skip[i]) == 0) return 1;
    if (strcmp(cn, "substr") == 0 && argc >= 4) return 1;
    return 0;
}

/* builtins that take a list after their first `skip` arguments; -1: every
 * argument is one value */
static int vm_lr_builtin_list_from(const char *nm) {
    if (strcmp(nm, "push") == 0 || strcmp(nm, "unshift") == 0) return 1;
    if (strcmp(nm, "join") == 0 || strcmp(nm, "sprintf") == 0 || strcmp(nm, "pack") == 0
        || strcmp(nm, "core::sprintf") == 0 || strcmp(nm, "core::pack") == 0) return 1;
    if (strcmp(nm, "printf") == 0) return 1;
    if (strcmp(nm, "print") == 0 || strcmp(nm, "say") == 0) return 0;
    return -1;
}

static int vm_lr_add(VMLrOp *ops, int n, StradaValue *owner, const char *key, StradaArray *arr, size_t idx, int list) {
    if (n >= VM_LR_MAX) return n + 1;
    memset(&ops[n], 0, sizeof(ops[n]));
    ops[n].owner = owner; ops[n].key = key; ops[n].arr = arr; ops[n].idx = idx; ops[n].list = list;
    return n + 1;
}

/* the leaves of a chain of `.`, as operands */
static int vm_lr_concat_leaves(StradaValue *node, VMLrOp *ops, int n, int depth) {
    static const char *const sides[2] = { "left", "right" };
    for (int s = 0; s < 2; s++) {
        StradaValue *c = ast_deref(ast_get(node, sides[s]));
        if (c && !STRADA_IS_TAGGED_INT(c) && c->type == STRADA_HASH && depth < 200
            && (int)ast_int(c, "type") == NI_BINARY_OP && strcmp(ast_str(c, "op"), ".") == 0
            && ast_int(c, "list_or_empty") == 0)
            n = vm_lr_concat_leaves(c, ops, n, depth + 1);
        else
            n = vm_lr_add(ops, n, node, sides[s], NULL, 0, 0);
        if (n > VM_LR_MAX) return n;
    }
    return n;
}

/* Collect the operands of node in the order they run. Returns the count,
 * 0 when node is not an operator, call or list literal. */
static int vm_lr_ops(CompCtx *ctx, StradaValue *node, VMLrOp *ops) {
    int t = (int)ast_int(node, "type");
    int n = 0;
    if (t == NI_BINARY_OP) {
        const char *op = ast_str(node, "op");
        if (ast_int(node, "list_or_empty") == 1) return 0;
        if (strcmp(op, "&&") == 0 || strcmp(op, "||") == 0 || strcmp(op, "//") == 0 || strcmp(op, "=~") == 0
            || strcmp(op, "!~") == 0 || strcmp(op, "and") == 0 || strcmp(op, "or") == 0 || strcmp(op, "xor") == 0)
            return 0;
        if (strcmp(op, ".") == 0) return vm_lr_concat_leaves(node, ops, 0, 0);
        /* (LIST) x N repeats a list: its left side is not one value */
        if (strcmp(op, "x") == 0 && vm_arg_list_cap(ctx, ast_get(node, "left")) != 0) return 0;
        n = vm_lr_add(ops, n, node, "left", NULL, 0, 0);
        n = vm_lr_add(ops, n, node, "right", NULL, 0, 0);
        return n;
    }
    if (t == NI_RANGE) {
        n = vm_lr_add(ops, n, node, "start", NULL, 0, 0);
        n = vm_lr_add(ops, n, node, "end", NULL, 0, 0);
        return n;
    }
    StradaValue *list = NULL;
    int from = 0, list_from = 0;
    if (t == NI_CALL) {
        const char *nm = ast_str(node, "name");
        list = ast_deref(ast_get(node, "args"));
        if (!nm[0] || !list || STRADA_IS_TAGGED_INT(list) || list->type != STRADA_ARRAY) return 0;
        if (!ctx->prog || resolve_vm_func_idx(ctx, nm) < 0) {
            if (vm_lr_skip_builtin(nm, (int)list->value.av->size)) return 0;
            if (strcmp(nm, "push") == 0 || strcmp(nm, "unshift") == 0) from = 1;
            list_from = vm_lr_builtin_list_from(nm);
            if (list_from < 0) list_from = 1 << 30;
        }
    } else if (t == NI_METHOD_CALL || t == NI_DYN_METHOD_CALL) {
        /* the receiver is the first operand: `$o->m(($o = X::new()))` calls
         * m on the new object (Perl). A receiver that is not a variable or
         * an element runs first, as before: nothing is done for the call. */
        /* (the call is compiled from base_object) */
        const char *rk = "base_object";
        StradaValue *recv = ast_deref(ast_get(node, rk));
        if (!recv || STRADA_IS_TAGGED_INT(recv) || recv->type != STRADA_HASH) { rk = "object"; recv = ast_deref(ast_get(node, rk)); }
        if (!recv || STRADA_IS_TAGGED_INT(recv) || recv->type != STRADA_HASH) return 0;
        if (!vm_lr_late_form(recv)) {
            if (vm_node_has_effect(recv, 0)) return 0;
        } else {
            n = vm_lr_add(ops, n, node, rk, NULL, 0, 0);
        }
        list = ast_deref(ast_get(node, "args"));
    } else if (t == NI_CLOSURE_CALL || t == NI_SUPER_CALL) {
        list = ast_deref(ast_get(node, "args"));
    } else if (t == NI_ANON_ARRAY) {
        list = ast_deref(ast_get(node, "elements"));
    } else if (t == NI_ANON_HASH) {
        StradaValue *kx = ast_deref(ast_get(node, "key_exprs"));
        StradaValue *vs = ast_deref(ast_get(node, "values"));
        if (!vs || STRADA_IS_TAGGED_INT(vs) || vs->type != STRADA_ARRAY) return 0;
        size_t cnt = vs->value.av->size;
        for (size_t i = 0; i < cnt; i++) {
            if (kx && !STRADA_IS_TAGGED_INT(kx) && kx->type == STRADA_ARRAY && i < kx->value.av->size) {
                StradaValue *k = ast_deref(strada_array_get(kx->value.av, i));
                if (k && !STRADA_IS_TAGGED_INT(k) && k->type == STRADA_HASH)
                    n = vm_lr_add(ops, n, NULL, NULL, kx->value.av, i, 0);
            }
            n = vm_lr_add(ops, n, NULL, NULL, vs->value.av, i, 0);
            if (n > VM_LR_MAX) return n;
        }
        return n;
    } else {
        return 0;
    }
    if (!list || STRADA_IS_TAGGED_INT(list) || list->type != STRADA_ARRAY) return 0;
    size_t cnt = list->value.av->size;
    if (t == NI_METHOD_CALL || t == NI_DYN_METHOD_CALL || t == NI_CLOSURE_CALL || t == NI_SUPER_CALL || t == NI_ANON_ARRAY)
        list_from = 0;
    for (size_t i = (size_t)from; i < cnt; i++) {
        n = vm_lr_add(ops, n, NULL, NULL, list->value.av, i, (int)i >= list_from ? 1 : 0);
        if (n > VM_LR_MAX) return n;
    }
    return n;
}

struct VMLrState {
    VMLrOp ops[VM_LR_MAX];
    VMLrOp subs[VM_LR_MAX];
    int n, nsub, saved_depth;
    StradaValue *node;
};

static int is_shortcircuit_assign(const char *op);

/* Prepare node's operand list for late reads: evaluate what must run first
 * into hidden locals and put those in the operands' places. Returns the
 * state to hand to vm_lr_end after node has been compiled, or NULL when
 * node needs nothing (the usual case). */
static VMLrState *vm_lr_begin(CompCtx *ctx, StradaValue *node) {
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node) || node->type != STRADA_HASH) return NULL;
    if (ast_int(node, "lr_busy") != 0) return NULL;
    int t = (int)ast_int(node, "type");
    if (t == NI_ASSIGN) {
        /* `$x OP= E` with effects in E: E runs before $x is read */
        const char *op = ast_str(node, "op");
        StradaValue *tg = ast_deref(ast_get(node, "target"));
        if (!op[0] || strcmp(op, "=") == 0 || is_shortcircuit_assign(op)) return NULL;
        if (!tg || STRADA_IS_TAGGED_INT(tg) || tg->type != STRADA_HASH) return NULL;
        int tt = (int)ast_int(tg, "type");
        const char *sg = ast_str(tg, "sigil");
        if ((tt != NI_VARIABLE && tt != NI_DEREF_SCALAR) || (sg[0] && sg[0] != '$')) return NULL;
        if (!vm_node_has_effect(ast_get(node, "value"), 0)) return NULL;
        /* a target nothing but this statement can write is the same before and after E */
        if (tt == NI_VARIABLE && vm_lr_var_private(ctx, tg)
            && !vm_node_writes_var(ast_get(node, "value"), ast_str(tg, "name"), 0)) return NULL;
        VMLrState *st = malloc(sizeof(*st));
        if (!st) return NULL;
        st->node = node;
        st->saved_depth = ctx->lr_depth;
        memset(&st->ops[0], 0, sizeof(st->ops[0]));
        st->ops[0].owner = node; st->ops[0].key = "value";
        st->n = 1; st->nsub = 0;
        if (tt == NI_DEREF_SCALAR) {   /* which variable: decided before E runs */
            memset(&st->subs[0], 0, sizeof(st->subs[0]));
            st->subs[0].owner = tg; st->subs[0].key = ast_get(tg, "ref") ? "ref" : "target";
            st->nsub = 1;
            vm_lr_hoist(ctx, &st->subs[0]);
        }
        vm_lr_hoist(ctx, &st->ops[0]);
        strada_hash_set(node->value.hv, "lr_busy", STRADA_MAKE_TAGGED_INT(1));
        return st;
    }
    if (t != NI_BINARY_OP && t != NI_RANGE && t != NI_CALL && t != NI_METHOD_CALL && t != NI_DYN_METHOD_CALL
        && t != NI_CLOSURE_CALL && t != NI_SUPER_CALL && t != NI_ANON_ARRAY && t != NI_ANON_HASH) return NULL;
    /* the scan works on the stack (vm_lr_add clears each entry it fills);
     * the state is allocated only when something is hoisted: this runs for
     * every operator, call and list of a program */
    VMLrOp scan[VM_LR_MAX];
    VMLrState *st = NULL;
    VMLrOp *ops = scan;
    int n = vm_lr_ops(ctx, node, ops);
    if (n < 2 || n > VM_LR_MAX) return NULL;
    /* cheap first: an operand that could be read late, not in last place */
    int first = -1;
    for (int i = 0; i < n - 1; i++)
        if (vm_lr_late_form(vm_lr_get(&ops[i]))) { first = i; break; }
    if (first < 0) return NULL;
    int last = -1;
    for (int i = n - 1; i > first; i--)
        if (vm_node_has_effect(vm_lr_get(&ops[i]), 0)) { last = i; break; }
    if (last < 0) return NULL;
    /* is there an operand in front of `last` whose late read can differ? */
    uint8_t late[VM_LR_MAX];
    int any = 0;
    for (int i = 0; i < last; i++) {
        StradaValue *o = ast_deref(vm_lr_get(&ops[i]));
        int lf = vm_lr_late_form(o);
        late[i] = 0;
        if (lf == 1) late[i] = vm_lr_var_at_risk(ctx, o, ops, n, i + 1) ? 1 : 2;   /* 2: stays as it is */
        else if (lf == 2) {
            late[i] = 1;
            StradaValue *er = vm_lr_elem_root(o);
            if (er) {
                int r = 0;
                for (int j = i + 1; j <= last; j++) r |= vm_lr_moves(vm_lr_get(&ops[j]), o, ast_str(er, "name"), 0);
                if (vm_lr_early_bits(r)) { late[i] = 0; any = 1; }
            }
        }
        if (late[i] == 1) any = 1;
    }
    if (!any) return NULL;
    st = malloc(sizeof(*st));
    if (!st) return NULL;
    memcpy(st->ops, scan, (size_t)n * sizeof(VMLrOp));
    ops = st->ops;
    st->node = node;
    st->n = last + 1;
    st->nsub = 0;
    st->saved_depth = ctx->lr_depth;
    for (int i = 0; i <= last; i++) {
        StradaValue *o = ast_deref(vm_lr_get(&ops[i]));
        if (vm_lr_is_const(o)) continue;
        if (i < last && late[i] == 2) continue;
        if (i < last && late[i] == 1) {
            /* the element's subscripts run here; the element is read later */
            StradaValue *e = o;
            for (int guard = 0; guard < 64 && e; guard++) {
                int et = (int)ast_int(e, "type");
                const char *sk = NULL, *nk = NULL;
                if (et == NI_SUBSCRIPT) { sk = "index"; nk = "array"; }
                else if (et == NI_HASH_ACCESS) { sk = "key"; nk = "hash"; }
                else if (et == NI_DEREF_ARRAY) { sk = "index"; nk = "ref"; }
                else if (et == NI_DEREF_HASH) { sk = "key"; nk = "ref"; }
                else if (et == NI_DEREF_SCALAR && guard == 0) sk = ast_get(e, "ref") ? "ref" : "target";
                else break;
                StradaValue *sub = ast_deref(ast_get(e, sk));
                if (sub && !vm_lr_is_const(sub) && st->nsub < VM_LR_MAX) {
                    int keep = 0;
                    if (vm_lr_late_form(sub) == 1 && !vm_lr_var_at_risk(ctx, sub, ops, n, i + 1)) keep = 1;
                    if (!keep) {
                        VMLrOp *so = &st->subs[st->nsub++];
                        memset(so, 0, sizeof(*so));
                        so->owner = e; so->key = sk;
                        vm_lr_hoist(ctx, so);
                    }
                }
                if (!nk) break;
                e = ast_deref(ast_get(e, nk));
                if (!e || STRADA_IS_TAGGED_INT(e) || e->type != STRADA_HASH) break;
            }
            continue;
        }
        vm_lr_hoist(ctx, &ops[i]);
    }
    strada_hash_set(node->value.hv, "lr_busy", STRADA_MAKE_TAGGED_INT(1));
    return st;
}

static void vm_lr_end(CompCtx *ctx, VMLrState *st) {
    if (!st) return;
    strada_hash_set(st->node->value.hv, "lr_busy", STRADA_MAKE_TAGGED_INT(0));
    for (int i = 0; i < st->n; i++) vm_lr_swap_out(&st->ops[i]);
    for (int i = 0; i < st->nsub; i++) vm_lr_swap_out(&st->subs[i]);
    ctx->lr_depth = st->saved_depth;
    free(st);
}

static void compile_expr(CompCtx *ctx, StradaValue *node) {
    if (!node || STRADA_IS_TAGGED_INT(node)) {
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        return;
    }
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node)) {
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        return;
    }
    if (node->type == STRADA_HASH && ast_int(node, "int_wrap") == 1) {
        strada_hash_set(node->value.hv, "int_wrap", STRADA_MAKE_TAGGED_INT(2));
        compile_expr(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_CAST_ASSIGN_INT);
        strada_hash_set(node->value.hv, "int_wrap", STRADA_MAKE_TAGGED_INT(1));
        return;
    }
    if (g_prog_dtor == 1 && node->type == STRADA_HASH && ast_int(node, "tk") == 1) {
        strada_hash_set(node->value.hv, "tk", STRADA_MAKE_TAGGED_INT(2));
        compile_expr(ctx, node);
        strada_hash_set(node->value.hv, "tk", STRADA_MAKE_TAGGED_INT(1));
        vm_tk_hold(ctx);
        return;
    }
    if (node->type == STRADA_HASH && (int)ast_int(node, "type") == NI_ANON_HASH && ast_int(node, "is_empty_list") == 0
        && ast_int(node, "hl_busy") == 0) {
        int hl = vm_hash_lists(ctx, node);
        if (hl == 1) {              /* a value is a list by its form: { LIST } */
            compile_expr(ctx, ast_get(node, "hl_list"));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_LIT);
            vm_chunk_emit(ctx->chunk, 1);
            return;
        }
        if (hl == 2) {              /* results of calls may be: their bits collect in a hidden local */
            StradaValue *hvs = ast_get(node, "values");
            int hslot = vm_method_dyn_args(ctx, hvs, 0, (int)ast_int(node, "pair_count"));
            strada_hash_set(node->value.hv, "hl_busy", STRADA_MAKE_TAGGED_INT(1));
            strada_hash_set_take(node->value.hv, "hl_slot", strada_new_int(hslot + 1));
            compile_expr(ctx, node);
            strada_hash_set(node->value.hv, "hl_busy", STRADA_MAKE_TAGGED_INT(0));
            return;
        }
    }
    if (node->type == STRADA_HASH && ast_int(node, "uc_busy") == 0) {
        VMLrState *lrs = vm_lr_begin(ctx, node);
        if (lrs) {
            compile_expr(ctx, node);
            vm_lr_end(ctx, lrs);
            return;
        }
    }

    /* The result of a call to a user function, method or closure is read by
     * the caller's context (Perl's return rules; BUILTIN_RET_LIST in vm.c).
     * The callee decides by the context its frame was called in, so a call
     * in a list position says so (OP_SET_CALL_CTX 1) and reads the result
     * with the BUILTIN_UCALL_* that fits: uc_ctx 1 an item of a list, 2 the
     * consumer reads it itself (uc_list: as a list; uc_arg: an argument;
     * uc_pass: `return f()`, the caller's own context). Anything else is a
     * scalar call and needs nothing. */
    if (node->type == STRADA_HASH && ast_int(node, "uc_busy") == 0) {
        int uk = vm_ucall_kind(ctx, node);
        /* a function that never returns a list needs nothing here, unless a
         * list consumer wants its one value as a list (compile_ucall_as_list) */
        if (uk == 3 && ast_int(node, "uc_list") == 0) uk = 0;
        if (uk == 0 && ast_int(node, "ret_ctx") == 1) {
            /* return f(), one value: f still sees this function's context */
            int saved_rc = ctx->call_context;
            ctx->call_context = 255;
            strada_hash_set(node->value.hv, "uc_busy", STRADA_MAKE_TAGGED_INT(1));
            compile_expr(ctx, node);
            strada_hash_set(node->value.hv, "uc_busy", STRADA_MAKE_TAGGED_INT(0));
            ctx->call_context = saved_rc;
            return;
        }
        if (uk != 0) {
            int ucx = (int)ast_int(node, "uc_ctx");
            int as_list = (ucx == 1) || ast_int(node, "uc_list") == 1 || ast_int(node, "uc_arg") == 1;
            int saved_cc = ctx->call_context;
            vm_ucall_args_mark(ctx, node);
            if (ast_int(node, "uc_pass") == 1 || ast_int(node, "ret_ctx") == 1) ctx->call_context = 255;
            else if (as_list) ctx->call_context = 1;
            strada_hash_set(node->value.hv, "uc_busy", STRADA_MAKE_TAGGED_INT(1));
            ctx->ucall_end = (size_t)-1;
            compile_expr(ctx, node);
            strada_hash_set(node->value.hv, "uc_busy", STRADA_MAKE_TAGGED_INT(0));
            ctx->call_context = saved_cc;
            /* a name that resolved to a function but compiled as a builtin
             * (a package's own `sort`, ...) is not a user call */
            if ((int)ast_int(node, "type") == NI_CALL && ctx->ucall_end != ctx->chunk->code_len) return;
            int consumer = -1;
            if (ucx == 1 && uk == 1) consumer = BUILTIN_UCALL_ITEM;
            else if (ast_int(node, "uc_arg") == 1) consumer = BUILTIN_UCALL_ARG;
            int rla_slot = (int)ast_int(node, "rla_slot") - 1;
            if (rla_slot >= 0) {
                /* an argument of a method call: it stays as it is, and its
                 * bit joins that call's spread mask when it is a list */
                vm_chunk_emit(ctx->chunk, OP_DUP);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_UCALL_IS);
                vm_chunk_emit(ctx->chunk, 1);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, ast_int(node, "rla_bit"));
                vm_chunk_emit(ctx->chunk, OP_MUL);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)rla_slot);
                vm_chunk_emit(ctx->chunk, OP_ADD);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)rla_slot);
            } else if (consumer >= 0) {
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)consumer);
                vm_chunk_emit(ctx->chunk, 1);
                if (consumer == BUILTIN_UCALL_ITEM) {
                    /* an OP_ARRAY_EXTEND right after this is fused with it */
                    vm_peep_item_chunk = ctx->chunk;
                    vm_peep_item_end = ctx->chunk->code_len;
                }
            }
            return;
        }
    }

    int expr_call_ctx = ctx->call_context;
    ctx->call_context = 0;

    int type = (int)ast_int(node, "type");
    /* a `dynamic` call flagged as a list item (vm_array_flatten_kind) */
    if (type == NI_CALL && ast_int(node, "want_list") == 1) expr_call_ctx = 1;
    /* written where a list is wanted (the parser's ctx_mark_program), by a
     * function that gives one value in any context */
    if (type == NI_CALL && expr_call_ctx == 0 && ast_int(node, "list_pos") == 1) {
        int lpk = vm_ucall_kind(ctx, node);
        if (lpk == 0 || lpk == 3) expr_call_ctx = 1;
    }
    /* a statement whose value nobody reads (ctx_mark_void): wantarray is undef */
    if (expr_call_ctx == 0 && node->type == STRADA_HASH && ast_int(node, "void_pos") == 1) expr_call_ctx = 4;

    switch (type) {
    case NI_INT_LITERAL: {
        /* a literal above INT64_MAX is a uint64 (or a double past
         * UINT64_MAX), as in the compiled backend (int_lit_kind) */
        StradaValue *lv = ast_get(node, "value");
        if (lv && !STRADA_IS_TAGGED_INT(lv) && lv->type == STRADA_STR && lv->value.pv) {
            char bigdec[64];
            if (vm_int_lit_big(lv->value.pv, bigdec, sizeof(bigdec))) {
                size_t li = vm_chunk_add_str_const(ctx->chunk, bigdec);
                vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)li);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_NUMIFY_EXACT);
                vm_chunk_emit(ctx->chunk, 1);
                break;
            }
        }
        int64_t val = ast_int(node, "value");
        emit_push_int(ctx->chunk, val);
        break;
    }

    case NI_NUM_LITERAL: {
        StradaValue *v = ast_get(node, "value");
        double d = 0.0;
        if (v && !STRADA_IS_TAGGED_INT(v)) {
            if (v->type == STRADA_STR && v->value.pv) d = strtod(v->value.pv, NULL);
            else d = strada_to_num(v);
        } else {
            d = (double)ast_int(node, "value");
        }
        vm_chunk_emit(ctx->chunk, OP_PUSH_FLOAT);
        vm_chunk_emit_f64(ctx->chunk, d);
        break;
    }

    case NI_STR_LITERAL: {
        size_t vlen = 0;
        const char *val = ast_str_len(node, "value", &vlen);
        size_t idx = vm_chunk_add_str_const_len(ctx->chunk, val, vlen);
        vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx);
        break;
    }

    case NI_UNDEF:
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        break;

    case NI_VARIABLE: {
        const char *name = ast_str(node, "name");
        const char *sigil = ast_str(node, "sigil");

        /* Check capture vars ($1, $2, etc) */
        if (sigil[0] == '$' && name[0] >= '1' && name[0] <= '9' && name[1] == '\0') {
            vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE_VAR);
            vm_chunk_emit(ctx->chunk, (uint8_t)(name[0] - '0'));
            break;
        }

        /* $0: the program's file (compiled: the executable's path). It
         * was "undeclared variable '$__program_name'". */
        if (sigil[0] == '$' && strcmp(name, "__program_name") == 0) {
            const char *pf = (g_vm_src_file && g_vm_src_file[0]) ? g_vm_src_file : "-e";
            size_t pidx = vm_chunk_add_str_const(ctx->chunk, pf);
            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)pidx);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_PROGNAME);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        {
            /* Pkg::CONST (the parser leaves the bare name and records Pkg) */
            const char *cpkg = ast_str(node, "const_pkg");
            const char *ck = (cpkg && cpkg[0]) ? file_const_pkg_key(name, cpkg) : NULL;
            const char *cp = ck ? find_const_var_ptr(ck) : NULL;
            if (cp) {
                size_t key_idx = vm_chunk_add_str_const(ctx->chunk, cp);
                vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
                break;
            }
        }
        int slot = ctx_find_local_sigil(ctx, name, sigil[0]);
        if (slot >= 0) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
        } else {
            /* Try capture (including transitive multi-level parent captures) */
            int cap = ctx_resolve_capture(ctx, name, sigil[0]);
            if (cap >= 0) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
            } else {
                const char *gkey = resolve_global_var_key_sig(ctx, name, sigil[0]);
                /* @_ exists only in a function without a parameter list; the
                 * global $_ is not it */
                if (sigil[0] == '@' && strcmp(name, "_") == 0) {
                    gkey = NULL;
                    if (ast_int(node, "amp_args") == 1) {   /* bare &f without an @_: no arguments */
                        vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
                        vm_chunk_emit_u32(ctx->chunk, 4);
                        break;
                    }
                }
                if (gkey) {
                    /* our variable or const inside closure / function */
                    size_t key_idx = vm_chunk_add_str_const(ctx->chunk, gkey);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
                } else if (strcmp(name, "ARGV") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_ARGV);
                    vm_chunk_emit(ctx->chunk, 0);
                } else if (sigil[0] == '$' && (strcmp(name, "STDIN") == 0 || strcmp(name, "STDOUT") == 0 ||
                                               strcmp(name, "STDERR") == 0)) {
                    emit_push_int(ctx->chunk, name[3] == 'I' ? 0 : name[3] == 'O' ? 1 : 2);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_STD_HANDLE);
                    vm_chunk_emit(ctx->chunk, 1);
                } else if (strcmp(name, "ARGC") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_ARGV);
                    vm_chunk_emit(ctx->chunk, 0);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
                } else {
                    int64_t eval = 0;
                    if (lookup_enum_for_ctx(ctx, name, &eval)) {
                        emit_push_int(ctx->chunk, eval);
                    } else {
                        vm_report_undeclared_var(ctx, node, sigil, name);
                        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    }
                }
            }
        }
        break;
    }

    case NI_BINARY_OP: {
        if (ast_int(node, "list_rep") == 1) {
            /* flagged by vm_array_flatten_kind: (LIST) x N as a new array */
            compile_expr(ctx, ast_get(node, "left"));
            compile_expr(ctx, ast_get(node, "right"));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_LIST_REPEAT);
            vm_chunk_emit(ctx->chunk, 2);
            break;
        }
        if (ast_int(node, "list_or_empty") == 1) {
            /* flagged by vm_array_flatten_kind: a new 0- or 1-element array */
            int oe_slot = ctx_get_or_add_local(ctx, "__oe_tmp", '$');
            compile_expr(ctx, ast_get(node, "left"));
            emit_reset_store_local(ctx, oe_slot);
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, 4);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)oe_slot);
            if (strcmp(ast_str(node, "op"), "//") == 0) vm_chunk_emit(ctx->chunk, OP_DEFINED);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t oe_skip = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)oe_slot);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
            patch_u16(ctx, oe_skip, (uint16_t)ctx->chunk->code_len);
            break;
        }
        VMConstFold folded;
        if (try_eval_const_ast(node, &folded, 0)) {
            emit_folded_const(ctx, &folded);
            break;
        }
        int op = ast_op_code(node);

        if (g_prog_has_overloads && ast_int(ast_get(node, "left"), "ov_asg") == 1) {
            /* `$x /= E` (also %= **= x=), which the parser writes as
             * `$x = $x / E` */
            char aop[8];
            snprintf(aop, sizeof(aop), "%s=", ast_str(node, "op"));
            int acop = compound_op_to_opcode(aop);
            if (acop >= 0) {
                compile_expr(ctx, ast_get(node, "left"));
                compile_expr(ctx, ast_get(node, "right"));
                emit_assign_op(ctx, acop);
                break;
            }
        }

        /* `$s =~ $pattern` / `$s !~ EXPR`: the right side is a pattern
         * string (compiled: strada_regex_match_with_capture). It used to
         * fall to the unknown-operator default and yield undef. */
        {
            const char *bop = ast_str(node, "op");
            if (bop && (strcmp(bop, "=~") == 0 || strcmp(bop, "!~") == 0)) {
                compile_str_expr(ctx, ast_get(node, "left"));
                compile_str_expr(ctx, ast_get(node, "right"));
                vm_chunk_emit(ctx->chunk, bop[0] == '!' ? OP_REGEX_NOT_MATCH : OP_REGEX_MATCH);
                vm_chunk_emit_u16(ctx->chunk, 0xFFFF);
                vm_chunk_emit(ctx->chunk, 0);
                break;
            }
        }

        /* Short-circuit: && */
        if (op == OP_AST_LOG_AND) {
            compile_expr(ctx, ast_get(node, "left"));
            vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t patch = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_POP);
            compile_expr(ctx, ast_get(node, "right"));
            patch_u16(ctx, patch, (uint16_t)ctx->chunk->code_len);
            break;
        }
        /* Short-circuit: || */
        if (op == OP_AST_LOG_OR) {
            compile_expr(ctx, ast_get(node, "left"));
            vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
            size_t patch = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_POP);
            compile_expr(ctx, ast_get(node, "right"));
            patch_u16(ctx, patch, (uint16_t)ctx->chunk->code_len);
            break;
        }
        /* Defined-or: // */
        if (op == OP_AST_DEFOR) {
            compile_expr(ctx, ast_get(node, "left"));
            vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t patch = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_POP);
            compile_expr(ctx, ast_get(node, "right"));
            patch_u16(ctx, patch, (uint16_t)ctx->chunk->code_len);
            break;
        }

        /* A `.` chain of three or more operands (interpolation desugars to
         * these): OP_CONCAT_N builds the result in one pass. Pairwise
         * OP_CONCAT made an intermediate string per operand, garbage for the
         * collector. Programs with overloads keep the pairwise path, which
         * dispatches `.` and `""`. */
        if (op == OP_AST_CONCAT && !g_prog_has_overloads) {
            StradaValue *leaves[255];
            int nl = 0;
            if (collect_concat_leaves(node, leaves, &nl, 255) && nl >= 3) {
                for (int li = 0; li < nl; li++) compile_expr(ctx, leaves[li]);
                vm_chunk_emit(ctx->chunk, OP_CONCAT_N);
                vm_chunk_emit(ctx->chunk, (uint8_t)nl);
                break;
            }
        }

        StradaValue *lnode = ast_get(node, "left");
        StradaValue *rnode = ast_get(node, "right");
        int is_num_cmp = (op == OP_AST_NUM_EQ || op == OP_AST_NUM_NE ||
                          op == OP_AST_NUM_LT || op == OP_AST_NUM_GT ||
                          op == OP_AST_NUM_LE || op == OP_AST_NUM_GE ||
                          op == OP_AST_SPACESHIP);
        int bit_uns = vm_is_bit_op(op) && !vm_bit_signed(ctx, node);
        StradaValue *l_sq = is_num_cmp ? ast_get(lnode, "from_sq_str") : NULL;
        StradaValue *r_sq = is_num_cmp ? ast_get(rnode, "from_sq_str") : NULL;
        if (l_sq && (STRADA_IS_TAGGED_INT(l_sq) || l_sq->type != STRADA_STR)) l_sq = NULL;
        if (r_sq && (STRADA_IS_TAGGED_INT(r_sq) || r_sq->type != STRADA_STR)) r_sq = NULL;

        if (!l_sq && !r_sq) {
            if (op == OP_AST_ADD) {
                StradaValue *ban = NULL;
                int32_t add_imm = 0;
                if (try_const_int32(rnode, &add_imm)) ban = ast_deref(lnode);
                else if (try_const_int32(lnode, &add_imm)) ban = ast_deref(rnode);
                if (ban && !STRADA_IS_TAGGED_INT(ban) && vm_bit_typed(ctx, ban) && (int)ast_int(ban, "type") == NI_BINARY_OP &&
                    ast_op_code(ban) == OP_AST_BIT_AND) {
                    StradaValue *bl = ast_get(ban, "left");
                    StradaValue *br = ast_get(ban, "right");
                    int32_t mask_imm = 0;
                    int bslot = find_local_var_slot(ctx, bl);
                    if (bslot >= 0 && try_const_int32(br, &mask_imm)) {
                        vm_chunk_emit(ctx->chunk, OP_BIT_AND_ADD_I32);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)bslot);
                        vm_chunk_emit_u32(ctx->chunk, (uint32_t)mask_imm);
                        vm_chunk_emit_u32(ctx->chunk, (uint32_t)add_imm);
                        break;
                    }
                    bslot = find_local_var_slot(ctx, br);
                    if (bslot >= 0 && try_const_int32(bl, &mask_imm)) {
                        vm_chunk_emit(ctx->chunk, OP_BIT_AND_ADD_I32);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)bslot);
                        vm_chunk_emit_u32(ctx->chunk, (uint32_t)mask_imm);
                        vm_chunk_emit_u32(ctx->chunk, (uint32_t)add_imm);
                        break;
                    }
                }
            }
            if (op == OP_AST_SUB || op == OP_AST_ADD || op == OP_AST_MUL ||
                op == OP_AST_BIT_AND || op == OP_AST_MOD) {
                int sa = find_local_var_slot(ctx, lnode);
                if (sa >= 0) {
                    int32_t imm = 0;
                    if (op != OP_AST_MUL && try_const_int32(rnode, &imm) && (op != OP_AST_BIT_AND || imm >= 0 || !bit_uns)) {
                        if (op == OP_AST_SUB || op == OP_AST_ADD) {
                            vm_chunk_emit(ctx->chunk, (op == OP_AST_SUB) ? OP_SUB_LOCAL_I32 : OP_ADD_LOCAL_I32);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sa);
                            vm_chunk_emit_u32(ctx->chunk, (uint32_t)imm);
                            break;
                        } else if (op == OP_AST_BIT_AND) {
                            vm_chunk_emit(ctx->chunk, OP_BIT_AND_LOCAL_I32);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sa);
                            vm_chunk_emit_u32(ctx->chunk, (uint32_t)imm);
                            break;
                        } else if (op == OP_AST_MOD && imm != 0) {
                            vm_chunk_emit(ctx->chunk, OP_MOD_LOCAL_I32);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sa);
                            vm_chunk_emit_u32(ctx->chunk, (uint32_t)imm);
                            break;
                        }
                    }
                    if (op == OP_AST_ADD || op == OP_AST_SUB || op == OP_AST_MUL) {
                        int sb = find_local_var_slot(ctx, rnode);
                        if (sb >= 0) {
                            uint8_t opc = (op == OP_AST_ADD) ? OP_ADD_LOCALS :
                                          (op == OP_AST_SUB) ? OP_SUB_LOCALS : OP_MUL_LOCALS;
                            vm_chunk_emit(ctx->chunk, opc);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sa);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sb);
                            break;
                        }
                    }
                } else if ((op == OP_AST_BIT_AND || op == OP_AST_ADD) && !g_prog_has_overloads) {
                    int sb = find_local_var_slot(ctx, rnode);
                    int32_t imm = 0;
                    if (sb >= 0 && try_const_int32(lnode, &imm) && (op != OP_AST_BIT_AND || imm >= 0 || !bit_uns)) {
                        vm_chunk_emit(ctx->chunk, (op == OP_AST_BIT_AND) ? OP_BIT_AND_LOCAL_I32 : OP_ADD_LOCAL_I32);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)sb);
                        vm_chunk_emit_u32(ctx->chunk, (uint32_t)imm);
                        break;
                    }
                }
            }
        }

        /* (the fused local ops above truncate an int parameter in their
         * slow paths through chunk->rawint_slots) */
        int int_arith = (op == OP_AST_ADD || op == OP_AST_SUB || op == OP_AST_MUL || op == OP_AST_MOD) &&
                        (ctx_is_rawint_param(ctx, lnode) || ctx_is_rawint_param(ctx, rnode)) &&
                        ctx_expr_is_int(ctx, lnode) && ctx_expr_is_int(ctx, rnode);
        if (int_arith && !l_sq && !r_sq) {
            compile_expr(ctx, lnode);
            if (ctx_is_rawint_param(ctx, lnode)) vm_chunk_emit(ctx->chunk, OP_CAST_INT);
            compile_expr(ctx, rnode);
            if (ctx_is_rawint_param(ctx, rnode)) vm_chunk_emit(ctx->chunk, OP_CAST_INT);
            vm_chunk_emit(ctx->chunk, op == OP_AST_ADD ? OP_ADD : op == OP_AST_SUB ? OP_SUB :
                                      op == OP_AST_MUL ? OP_MUL : OP_MOD);
            break;
        }

        /* int-typed arithmetic that is an operand of a bit operator is int64
         * arithmetic, as in compiled code (emit_int_operand): every step
         * wraps. (1 << 63) - 1 is the mask of 63 ones, not a double. */
        if (op == OP_AST_BIT_AND || op == OP_AST_BIT_OR || op == OP_AST_BIT_XOR ||
            op == OP_AST_BIT_SHL || op == OP_AST_BIT_SHR) {
            vm_int_wrap_mark(ctx, lnode, 0);
            vm_int_wrap_mark(ctx, rnode, 0);
        }
        compile_expr(ctx, lnode);
        compile_expr(ctx, rnode);

        if (l_sq && !r_sq) {
            const char *lstr = l_sq->value.pv ? l_sq->value.pv : "";
            size_t llen = STRADA_STR_BYTELEN(l_sq);
            if (llen == 0 && lstr[0] != '\0') llen = strlen(lstr);
            size_t sidx = vm_chunk_add_str_const_len(ctx->chunk, lstr, llen);
            vm_chunk_emit(ctx->chunk, OP_SQ_COERCE);
            vm_chunk_emit(ctx->chunk, 0);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sidx);
        } else if (r_sq && !l_sq) {
            const char *rstr = r_sq->value.pv ? r_sq->value.pv : "";
            size_t rlen = STRADA_STR_BYTELEN(r_sq);
            if (rlen == 0 && rstr[0] != '\0') rlen = strlen(rstr);
            size_t sidx = vm_chunk_add_str_const_len(ctx->chunk, rstr, rlen);
            vm_chunk_emit(ctx->chunk, OP_SQ_COERCE);
            vm_chunk_emit(ctx->chunk, 1);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sidx);
        }

        switch (op) {
        case OP_AST_ADD:    vm_chunk_emit(ctx->chunk, OP_ADD); break;
        case OP_AST_SUB:    vm_chunk_emit(ctx->chunk, OP_SUB); break;
        case OP_AST_MUL:    vm_chunk_emit(ctx->chunk, OP_MUL); break;
        case OP_AST_DIV:    vm_chunk_emit(ctx->chunk, OP_DIV); break;
        case OP_AST_MOD:    vm_chunk_emit(ctx->chunk, OP_MOD); break;
        case OP_AST_CONCAT: vm_chunk_emit(ctx->chunk, OP_CONCAT); break;
        case OP_AST_REPEAT: vm_chunk_emit(ctx->chunk, OP_STR_REPEAT); break;
        case OP_AST_POW:    vm_chunk_emit(ctx->chunk, OP_POWER); break;
        case OP_AST_NUM_EQ: vm_chunk_emit(ctx->chunk, OP_EQ); break;
        case OP_AST_NUM_NE: vm_chunk_emit(ctx->chunk, OP_NE); break;
        case OP_AST_NUM_LT: vm_chunk_emit(ctx->chunk, OP_LT); break;
        case OP_AST_NUM_GT: vm_chunk_emit(ctx->chunk, OP_GT); break;
        case OP_AST_NUM_LE: vm_chunk_emit(ctx->chunk, OP_LE); break;
        case OP_AST_NUM_GE: vm_chunk_emit(ctx->chunk, OP_GE); break;
        case OP_AST_STR_EQ: vm_chunk_emit(ctx->chunk, OP_STR_EQ); break;
        case OP_AST_STR_NE: vm_chunk_emit(ctx->chunk, OP_STR_NE); break;
        case OP_AST_STR_LT: vm_chunk_emit(ctx->chunk, OP_STR_LT); break;
        case OP_AST_STR_GT: vm_chunk_emit(ctx->chunk, OP_STR_GT); break;
        case OP_AST_STR_LE: vm_chunk_emit(ctx->chunk, OP_STR_LE); break;
        case OP_AST_STR_GE: vm_chunk_emit(ctx->chunk, OP_STR_GE); break;
        case OP_AST_SPACESHIP: vm_chunk_emit(ctx->chunk, OP_SPACESHIP); break;
        case OP_AST_STR_CMP: vm_chunk_emit(ctx->chunk, OP_STR_CMP); break;
        case OP_AST_BIT_AND: vm_chunk_emit(ctx->chunk, bit_uns ? OP_BIT_UAND : OP_BIT_AND); break;
        case OP_AST_BIT_OR:  vm_chunk_emit(ctx->chunk, bit_uns ? OP_BIT_UOR : OP_BIT_OR); break;
        case OP_AST_BIT_XOR: vm_chunk_emit(ctx->chunk, bit_uns ? OP_BIT_UXOR : OP_BIT_XOR); break;
        case OP_AST_BIT_SHL: vm_chunk_emit(ctx->chunk, bit_uns ? OP_BIT_USHL : OP_BIT_SHL); break;
        case OP_AST_BIT_SHR: vm_chunk_emit(ctx->chunk, bit_uns ? OP_BIT_USHR : OP_BIT_SHR); break;
        default:
            vm_chunk_emit(ctx->chunk, OP_POP);
            vm_chunk_emit(ctx->chunk, OP_POP);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }
        break;
    }

    case NI_UNARY_OP: {
        VMConstFold folded;
        if (try_eval_const_ast(node, &folded, 0)) {
            emit_folded_const(ctx, &folded);
            break;
        }
        const char *op = ast_str(node, "op");
        compile_expr(ctx, ast_get(node, "operand"));
        if (strcmp(op, "-") == 0) vm_chunk_emit(ctx->chunk, OP_NEGATE);
        else if (strcmp(op, "!") == 0 || strcmp(op, "not") == 0) vm_chunk_emit(ctx->chunk, OP_NOT);
        else if (strcmp(op, "~") == 0) vm_chunk_emit(ctx->chunk, vm_bit_signed(ctx, node) ? OP_BIT_NOT : OP_BIT_UNOT);
        else if (strcmp(op, "\\") == 0) vm_chunk_emit(ctx->chunk, OP_HASH_REF); /* ref operator */
        break;
    }

    case NI_C_TEMP:
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)ctx_get_or_add_local(ctx, ast_str(node, "c_name"), '$'));
        break;

    case NI_TERNARY: {
        if (ast_int(node, "list_tern") == 1) {
            /* flagged by vm_array_flatten_kind: the value is a new array */
            compile_tern_cond(ctx, node);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t lt_else = emit_patch_u16(ctx);
            compile_tern_list_branch(ctx, ast_get(node, "true_expr"));
            vm_chunk_emit(ctx->chunk, OP_JMP);
            size_t lt_end = emit_patch_u16(ctx);
            patch_u16(ctx, lt_else, (uint16_t)ctx->chunk->code_len);
            compile_tern_list_branch(ctx, ast_get(node, "false_expr"));
            patch_u16(ctx, lt_end, (uint16_t)ctx->chunk->code_len);
            break;
        }
        compile_tern_cond(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
        size_t else_patch = emit_patch_u16(ctx);
        /* (compile_expr, not compile_expr_in_ctx: whoever reads the ?: looks
         * at the raw result; claimed as a list here, one value would be
         * wrapped twice) */
        ctx->call_context = expr_call_ctx;
        compile_expr(ctx, ast_get(node, "true_expr"));
        vm_chunk_emit(ctx->chunk, OP_JMP);
        size_t end_patch = emit_patch_u16(ctx);
        patch_u16(ctx, else_patch, (uint16_t)ctx->chunk->code_len);
        ctx->call_context = expr_call_ctx;
        compile_expr(ctx, ast_get(node, "false_expr"));
        ctx->call_context = 0;
        patch_u16(ctx, end_patch, (uint16_t)ctx->chunk->code_len);
        if (ast_int(node, "tern_item") == 1) {
            /* flagged by vm_array_flatten_kind: read as a call's result is */
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_UCALL_ITEM);
            vm_chunk_emit(ctx->chunk, 1);
            vm_peep_item_chunk = ctx->chunk;
            vm_peep_item_end = ctx->chunk->code_len;
        }
        break;
    }

    case NI_SUBSCRIPT: {
        compile_expr(ctx, ast_get(node, "array"));
        compile_idx_expr(ctx, ast_get(node, "index"), 0);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
        break;
    }

    case NI_HASH_ACCESS: {
        const char *prefix; StradaValue *suffix;
        size_t kidx = 0;
        if (is_concat_key(ast_get(node, "key"), &prefix, &suffix)) {
            compile_expr(ctx, ast_get(node, "hash"));
            compile_expr(ctx, suffix);
            size_t pidx = vm_chunk_add_str_const(ctx->chunk, prefix);
            vm_chunk_emit(ctx->chunk, OP_HASH_GET_CONCAT);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)pidx);
        } else if (try_const_str_key(ctx, ast_get(node, "key"), &kidx)) {
            compile_expr(ctx, ast_get(node, "hash"));
            vm_chunk_emit(ctx->chunk, OP_HASH_GET_CONST);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)kidx);
        } else {
            compile_expr(ctx, ast_get(node, "hash"));
            compile_expr(ctx, ast_get(node, "key"));
            vm_chunk_emit(ctx->chunk, OP_HASH_GET);
        }
        break;
    }

    case NI_DEREF_HASH: {
        size_t kidx = 0;
        if (try_const_str_key(ctx, ast_get(node, "key"), &kidx)) {
            compile_expr(ctx, ast_get(node, "ref"));
            vm_chunk_emit(ctx->chunk, OP_HASH_GET_CONST);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)kidx);
        } else {
            compile_expr(ctx, ast_get(node, "ref"));
            compile_expr(ctx, ast_get(node, "key"));
            vm_chunk_emit(ctx->chunk, OP_HASH_GET);
        }
        break;
    }

    case NI_DEREF_ARRAY: {
        compile_expr(ctx, ast_get(node, "ref"));
        compile_expr(ctx, ast_get(node, "index"));
        vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
        break;
    }

    case NI_DEREF_SCALAR: {
        StradaValue *ref_node = ast_get(node, "ref");
        if (!ref_node) ref_node = ast_get(node, "target");
        compile_expr(ctx, ref_node);
        {   /* @{"text"} is an error (Perl), as compiled. (Before the value is
             * followed: the message depends on whether it is a reference.) */
            const char *dsg = ast_str(node, "sigil");
            if (dsg && dsg[0] == '@') vm_chunk_emit(ctx->chunk, OP_CHECK_AV);
            else if (dsg && dsg[0] == '%') vm_chunk_emit(ctx->chunk, OP_CHECK_HV);
        }
        vm_chunk_emit(ctx->chunk, OP_DEREF_SCALAR);
        break;
    }

    case NI_REF: {
        StradaValue *target = ast_get(node, "target");
        const char *ref_type = ast_str(node, "ref_type");
        if (strcmp(ref_type, "$") == 0 || strcmp(ref_type, "scalar") == 0) {
            compile_live_scalar_ref(ctx, target);
        } else if (strcmp(ref_type, "&") == 0 || strcmp(ref_type, "func") == 0) {
            compile_expr(ctx, target);
        } else {
            compile_expr(ctx, target);
            vm_chunk_emit(ctx->chunk, OP_HASH_REF);
        }
        break;
    }

    case NI_ANON_HASH: {
        StradaValue *keys_arr = ast_deref(ast_get(node, "keys"));
        StradaValue *vals_arr = ast_deref(ast_get(node, "values"));
        StradaValue *key_exprs = ast_deref(ast_get(node, "key_exprs"));
        int count = (int)ast_int(node, "pair_count");
        if (ast_int(node, "hl_busy") == 1) {
            for (int i = 0; i < count; i++) {
                StradaValue *kx = key_exprs ? ast_deref(ast_arr_get(key_exprs, i)) : NULL;
                if (kx && !STRADA_IS_TAGGED_INT(kx) && kx->type == STRADA_HASH) compile_expr(ctx, kx);
                else {
                    StradaValue *kv = strada_array_get(keys_arr->value.av, i);
                    size_t ki = vm_chunk_add_str_const_len(ctx->chunk, kv->value.pv ? kv->value.pv : "", STRADA_STR_BYTELEN(kv));
                    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)ki);
                }
                compile_expr(ctx, ast_arr_get(vals_arr, i));
            }
            int hslot = (int)ast_int(node, "hl_slot") - 1;
            if (hslot >= 0) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)hslot);
            } else emit_push_int(ctx->chunk, 0);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_LIT);
            vm_chunk_emit(ctx->chunk, (uint8_t)(count * 2 + 1));
            break;
        }
        uint32_t init_cap = count > 0 ? (count <= 3 ? 4 : (uint32_t)((count * 4 + 2) / 3)) : 4;
        vm_chunk_emit(ctx->chunk, OP_NEW_HASH);
        vm_chunk_emit_u32(ctx->chunk, init_cap);
        for (int i = 0; i < count; i++) {
            vm_chunk_emit(ctx->chunk, OP_DUP); /* hash on top */
            StradaValue *key_expr = key_exprs ? ast_arr_get(key_exprs, i) : NULL;
            key_expr = ast_deref(key_expr);
            int has_expr_key = (key_expr && !STRADA_IS_TAGGED_INT(key_expr) &&
                                key_expr->type == STRADA_HASH);
            int use_const = 0;
            size_t const_kidx = 0;
            if (has_expr_key) {
                if (try_const_str_key(ctx, key_expr, &const_kidx)) {
                    use_const = 1;
                } else {
                    compile_expr(ctx, key_expr);
                }
            } else if (keys_arr && !STRADA_IS_TAGGED_INT(keys_arr) && keys_arr->type == STRADA_ARRAY) {
                StradaValue *kv = strada_array_get(keys_arr->value.av, i);
                const char *ks = (kv && !STRADA_IS_TAGGED_INT(kv) && kv->type == STRADA_STR) ? kv->value.pv : "";
                size_t kl = (kv && !STRADA_IS_TAGGED_INT(kv) && kv->type == STRADA_STR) ? STRADA_STR_BYTELEN(kv) : 0;
                const_kidx = vm_chunk_add_str_const_len(ctx->chunk, ks ? ks : "", kl);
                use_const = 1;
            } else {
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            }
            if (vals_arr && !STRADA_IS_TAGGED_INT(vals_arr) && vals_arr->type == STRADA_ARRAY) {
                compile_expr(ctx, ast_arr_get(vals_arr, i));
            } else {
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            }
            if (use_const) {
                vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONST);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)const_kidx);
            } else {
                vm_chunk_emit(ctx->chunk, OP_HASH_SET);
            }
        }
        break;
    }

    case NI_ANON_ARRAY: {
        StradaValue *elements = ast_get(node, "elements");
        int count = (int)ast_int(node, "element_count");
        vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
        vm_chunk_emit_u32(ctx->chunk, count > 0 ? count : 4);
        for (int i = 0; i < count; i++) {
            StradaValue *elem = ast_deref(ast_arr_get(elements, i));
            int et = elem ? (int)ast_int(elem, "type") : 0;
            vm_chunk_emit(ctx->chunk, OP_DUP); /* array on top */
            if (et == NI_SPREAD) {
                compile_list_src(ctx, ast_get(elem, "target"));
                vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
            } else if (vm_array_flatten_kind(ctx, elem) != 0) {
                /* [@a, LIST...]: array values flatten (compiled array_flatten_kind) */
                compile_list_src(ctx, elem);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
            } else {
                compile_expr(ctx, elem);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
            }
        }
        break;
    }

    case NI_FIELD_ACCESS: {
        const char *field = ast_str(node, "field");
        compile_expr(ctx, ast_get(node, "object"));
        if (field && field[0]) {
            size_t midx = vm_chunk_add_str_const(ctx->chunk, field);
            emit_call_context(ctx, expr_call_ctx);
            vm_chunk_emit(ctx->chunk, OP_FIELD_ACCESS);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)midx);
            vm_chunk_emit(ctx->chunk, 0);
        }
        break;
    }

    case NI_METHOD_CALL: {
        const char *method = ast_str(node, "method");
        StradaValue *args = ast_get(node, "args");
        int argc = (int)ast_int(node, "arg_count");
        StradaValue *base_obj = ast_get(node, "base_object");

        /* Special: isa() */
        if (strcmp(method, "isa") == 0 && argc == 1) {
            compile_expr(ctx, base_obj);
            if (ctor_is(ast_arr_get(args, 0), NI_STR_LITERAL)) {     /* nothing runs in between: one step */
                compile_expr(ctx, ast_arr_get(args, 0));
                vm_chunk_emit(ctx->chunk, OP_ISA_OBJ);
                break;
            }
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_UNI_ISA_OBJ);
            vm_chunk_emit(ctx->chunk, 1);
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_ISA);
            break;
        }

        /* Special: can() */
        if (strcmp(method, "can") == 0 && argc == 1) {
            compile_expr(ctx, base_obj);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_UNI_CAN_OBJ);
            vm_chunk_emit(ctx->chunk, 1);
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_emit_dyn_caller(ctx);
            vm_chunk_emit(ctx->chunk, OP_CAN);
            break;
        }

        int has_spread = (argc > 255);   /* u8 argc operand */
        for (int i = 0; i < argc; i++) {
            StradaValue *arg = ast_deref(ast_arr_get(args, i));
            if (arg && (int)ast_int(arg, "type") == NI_SPREAD) {
                has_spread = 1;
                break;
            }
        }

        /* $obj->m(@a): an array, hash or list argument is spread when the
         * method it resolves to takes a list (decided at run time by
         * BUILTIN_METHOD_ARGS_FLAT; the mask names those arguments). */
        uint64_t flat_mask = 0;
        for (int i = 0; i < argc && i < 60; i++) {
            StradaValue *arg = ast_deref(ast_arr_get(args, i));
            if (arg && (int)ast_int(arg, "type") != NI_SPREAD && vm_method_arg_spreads(ctx, arg)) flat_mask |= ((uint64_t)1 << i);
        }
        /* with an explicit ...spread the positions move: keep the old path */
        for (int i = 0; i < argc; i++) {
            StradaValue *arg = ast_deref(ast_arr_get(args, i));
            if (arg && (int)ast_int(arg, "type") == NI_SPREAD) flat_mask = 0;
        }
        if (argc > 60) flat_mask = 0;
        int m_flat = has_spread;
        int mc_dyn = has_spread ? -1 : vm_method_dyn_args(ctx, args, 0, argc);
        if (mc_dyn >= 0) flat_mask |= VM_DYN_MASK_BIT;
        if (flat_mask != 0) has_spread = 1;

        if (has_spread) {
            compile_expr(ctx, base_obj);
            if (flat_mask != 0) vm_chunk_emit(ctx->chunk, OP_DUP);
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, argc > 0 ? (uint32_t)argc * 2 : 8);
            for (int i = 0; i < argc; i++) {
                StradaValue *arg = ast_deref(ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_DUP);
                compile_arg_onto_list(ctx, arg, m_flat);
            }
            size_t midx = vm_chunk_add_str_const(ctx->chunk, method);
            if (flat_mask != 0) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)midx);
                vm_emit_spread_mask(ctx, flat_mask, mc_dyn);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_METHOD_ARGS_FLAT);
                vm_chunk_emit(ctx->chunk, 4);
            }
            emit_call_context(ctx, expr_call_ctx);
            vm_chunk_emit(ctx->chunk, OP_METHOD_CALL_SPREAD);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)midx);
            break;
        }

        if (argc > 255) {
            fprintf(stderr, "VM compile error (%s): too many arguments to method '%s' (%d > 255)\n",
                    vm_ce_at((int)ast_int(node, "line")), method ? method : "", argc);
            ctx->errors++;
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }
        /* Push self first, then args */
        compile_expr(ctx, base_obj);
        for (int i = 0; i < argc; i++) {
            compile_expr(ctx, ast_arr_get(args, i));
        }

        /* Use dynamic method dispatch */
        size_t midx = vm_chunk_add_str_const(ctx->chunk, method);
        emit_call_context(ctx, expr_call_ctx);
        vm_chunk_emit(ctx->chunk, OP_METHOD_CALL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)midx);
        vm_chunk_emit(ctx->chunk, (uint8_t)argc);
        break;
    }

    case NI_DYN_METHOD_CALL: {
        StradaValue *args = ast_get(node, "args");
        int argc = (int)ast_int(node, "arg_count");
        StradaValue *base_obj = ast_get(node, "base_object");
        StradaValue *method_expr = ast_get(node, "method_expr");

        if (argc > 255) {
            int line = (int)ast_int(node, "line");
            fprintf(stderr, "VM compile error (%s): dynamic method call with %d arguments exceeds "
                            "the bytecode VM limit of 255\n", vm_ce_at(line), argc);
            ctx->errors++;
        }
        int dm_dyn = vm_method_dyn_args(ctx, args, 0, argc);
        /* Push self first, then args, then method name */
        compile_expr(ctx, base_obj);
        for (int i = 0; i < argc; i++) {
            StradaValue *darg = ast_deref(ast_arr_get(args, i));
            if (darg && (int)ast_int(darg, "type") == NI_SPREAD) compile_list_src(ctx, ast_get(darg, "target"));
            else if (!compile_container_items(ctx, darg, g_vm_uses_tie)) compile_expr(ctx, darg);
        }
        compile_expr(ctx, method_expr);
        {
            /* arguments Perl would spread into a list-taking method */
            uint64_t dmask = dm_dyn >= 0 ? VM_DYN_MASK_BIT : 0;
            for (int i = 0; i < argc && i < 60; i++) {
                StradaValue *arg = ast_deref(ast_arr_get(args, i));
                if (arg && ((int)ast_int(arg, "type") == NI_SPREAD || vm_method_arg_spreads(ctx, arg))) dmask |= ((uint64_t)1 << i);
            }
            if (dmask != 0 && argc <= 60) {
                vm_emit_spread_mask(ctx, dmask, dm_dyn);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_DYN_SPREAD_MASK);
                vm_chunk_emit(ctx->chunk, 1);
                vm_chunk_emit(ctx->chunk, OP_POP);
            }
        }

        vm_emit_dyn_caller(ctx);
        emit_call_context(ctx, expr_call_ctx);
        vm_chunk_emit(ctx->chunk, OP_DYN_METHOD_CALL);
        vm_chunk_emit(ctx->chunk, (uint8_t)argc);
        break;
    }

    case NI_CLOSURE_CALL: {
        /* $func_ref->(args) */
        StradaValue *callee = ast_get(node, "closure");
        StradaValue *args = ast_get(node, "args");
        int argc = (int)ast_int(node, "arg_count");

        int has_spread = (argc > 255);   /* u8 argc operand */
        for (int i = 0; i < argc; i++) {
            StradaValue *arg = ast_deref(ast_arr_get(args, i));
            if (arg && (int)ast_int(arg, "type") == NI_SPREAD) {
                has_spread = 1;
                break;
            }
        }
        /* $f->(@a) / $f->(g()): spread into a closure that takes a list
         * (decided at run time by BUILTIN_CLOSURE_ARGS_FLAT) */
        int cl_flat = has_spread;
        uint64_t cl_mask = 0;
        int cl_dyn = -1;
        if (!has_spread && argc > 0 && argc <= 60) {
            for (int i = 0; i < argc; i++) {
                if (vm_method_arg_spreads(ctx, ast_arr_get(args, i))) cl_mask |= ((uint64_t)1 << i);
            }
            cl_dyn = vm_method_dyn_args(ctx, args, 0, argc);
            if (cl_dyn >= 0) cl_mask |= VM_DYN_MASK_BIT;
            if (cl_mask != 0) has_spread = 1;
        }
        if (has_spread) {
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, argc > 0 ? (uint32_t)argc * 2 : 8);
            for (int i = 0; i < argc; i++) {
                StradaValue *arg = ast_deref(ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_DUP);
                compile_arg_onto_list(ctx, arg, cl_flat);
            }
            if (cl_mask != 0) {
                static int clf_serial = 0;
                char clf_nm[48];
                snprintf(clf_nm, sizeof(clf_nm), "__clf%d", clf_serial++);
                int clf_slot = ctx_get_or_add_local(ctx, clf_nm, '$');
                compile_expr(ctx, callee);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)clf_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)clf_slot);
                vm_emit_spread_mask(ctx, cl_mask, cl_dyn);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_CLOSURE_ARGS_FLAT);
                vm_chunk_emit(ctx->chunk, 3);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)clf_slot);
            } else {
                compile_expr(ctx, callee);
            }
            emit_call_context(ctx, expr_call_ctx);
            vm_chunk_emit(ctx->chunk, OP_CALL_CLOSURE_SPREAD);
            break;
        }

        if (argc > 255) {
            fprintf(stderr, "VM compile error (%s): too many arguments to closure call (%d > 255)\n",
                    vm_ce_at((int)ast_int(node, "line")), argc);
            ctx->errors++;
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }
        for (int i = 0; i < argc; i++) {
            compile_expr(ctx, ast_arr_get(args, i));
        }
        compile_expr(ctx, callee);
        emit_call_context(ctx, expr_call_ctx);
        vm_chunk_emit(ctx->chunk, OP_CALL_CLOSURE);
        vm_chunk_emit(ctx->chunk, (uint8_t)argc);
        break;
    }

    case NI_ASYNC_FUNC:
    case NI_ANON_FUNC: {
        /* Anonymous function / closure */
        StradaValue *params = ast_get(node, "params");
        int param_count = (int)ast_int(node, "param_count");
        StradaValue *body = ast_get(node, "body");

        /* Create a unique name for the closure function */
        char closurename[128];
        static int closure_counter = 0;
        snprintf(closurename, sizeof(closurename), "__closure_%d", closure_counter++);

        /* Save outer chunk index before adding new func (may realloc prog->funcs) */
        int outer_func_idx = -1;
        for (size_t fi = 0; fi < ctx->prog->func_count; fi++) {
            if (&ctx->prog->funcs[fi] == ctx->chunk) { outer_func_idx = fi; break; }
        }

        /* Compile the closure body into a new function */
        CompCtx inner = {0};
        inner.chunk = vm_program_add_func(ctx->prog, closurename);
        int inner_func_idx = (int)(ctx->prog->func_count - 1);

        /* Restore outer chunk pointer (may have been invalidated by realloc) */
        if (outer_func_idx >= 0) ctx->chunk = &ctx->prog->funcs[outer_func_idx];
        {
            const char *clf = ctx->chunk->src_file ? ctx->chunk->src_file : g_vm_src_file;
            if (clf && clf[0]) inner.chunk->src_file = strdup(clf);
            if (ctx->chunk->frame_pkg) inner.chunk->frame_pkg = strdup(ctx->chunk->frame_pkg);
        }

        inner.prog = ctx->prog;
        inner.func_name = closurename;
        inner.cur_package = ctx->cur_package;
        inner.is_closure = 1;
        inner.parent_ctx = ctx;
        inner.chunk->return_type = (int)ast_int(node, "return_type");

        /* Add parameters */
        int fixed_params = 0;
        for (int i = 0; i < param_count; i++) {
            StradaValue *param = ast_arr_get(params, i);
            const char *pname = ast_str(param, "name");
            const char *psigil = ast_str(param, "sigil");
            int is_variadic = (int)ast_int(param, "is_variadic");
            int pslot = ctx_add_local(&inner, pname, psigil[0] ? psigil[0] : '$');
            if (pslot >= 0 && (!psigil[0] || psigil[0] == '$')) {
                int pt = (int)ast_int(param, "param_type");
                if (pt == 1 || pt == 2) inner.local_types[pslot] = (uint8_t)pt;
                if (pt == 1 && pslot >= 0 && pslot < 256) inner.local_rawint[pslot] = 1;
            }
            if (is_variadic || strcmp(psigil, "...@") == 0) {
                inner.chunk->has_variadic = 1;
            } else {
                fixed_params++;
                if ((int)ast_int(param, "has_default") != 1) inner.chunk->required_param_count = fixed_params;
            }
        }
        inner.chunk->fixed_param_count = fixed_params;
        inner.may_box_locals = ast_may_box_locals(body, 0) || ast_may_box_locals(params, 0);
        inner.lr_body = body; inner.lr_params = params;
        emit_param_defaults(&inner, params, param_count, 0, inner_func_idx);
        /* `int` parameters are converted once at entry, like named functions */
        for (int i = 0; i < param_count; i++) {
            StradaValue *param = ast_arr_get(params, i);
            const char *psigil = ast_str(param, "sigil");
            if ((int)ast_int(param, "param_type") != 1 || (psigil[0] && psigil[0] != '$')) continue;
            if ((int)ast_int(param, "is_variadic")) continue;
            int ipslot = ctx_find_local_sigil(&inner, ast_str(param, "name"), '$');
            if (ipslot < 0) continue;
            /* already an integer or undef: skip the conversion (JIT-compilable) */
            vm_chunk_emit(inner.chunk, OP_JMP_IF_INT_LOCAL);
            vm_chunk_emit_u16(inner.chunk, (uint16_t)ipslot);
            size_t ip_fast = emit_patch_u16(&inner);
            vm_chunk_emit(inner.chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(inner.chunk, (uint16_t)ipslot);
            vm_chunk_emit(inner.chunk, OP_DEFINED);
            vm_chunk_emit(inner.chunk, OP_JMP_IF_FALSE);
            size_t ip_skip = emit_patch_u16(&inner);   /* an omitted argument stays undef */
            vm_chunk_emit(inner.chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(inner.chunk, (uint16_t)ipslot);
            vm_chunk_emit(inner.chunk, OP_CAST_INT);
            vm_chunk_emit(inner.chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(inner.chunk, (uint16_t)ipslot);
            patch_u16(&inner, ip_skip, (uint16_t)inner.chunk->code_len);
            patch_u16(&inner, ip_fast, (uint16_t)inner.chunk->code_len);
        }

        prescan_vm_labels(&inner, body, 0, 0);
        compile_block(&inner, body);

        /* Refresh chunk pointers after potential realloc from nested closures */
        inner.chunk = &ctx->prog->funcs[inner_func_idx];
        if (outer_func_idx >= 0) ctx->chunk = &ctx->prog->funcs[outer_func_idx];

        resolve_vm_gotos(&inner);

        /* Implicit return undef */
        vm_chunk_emit(inner.chunk, OP_PUSH_UNDEF);
        vm_chunk_emit(inner.chunk, OP_RETURN);
        if (inner.chunk->code_len > 0xFFFF) {
            fprintf(stderr, "VM compile error: closure '%s' compiles to %zu bytes of bytecode, "
                            "exceeding the VM backend's 65535-byte limit\n",
                    closurename, (size_t)inner.chunk->code_len);
            inner.errors++;
        }
        ctx->errors += inner.errors;

        int inner_final_lc = inner.max_local_count > inner.local_count ? inner.max_local_count : inner.local_count;
        inner.chunk->local_count = inner_final_lc;
        vm_chunk_set_rawint(inner.chunk, inner.local_rawint);
        inner.chunk->capture_count = inner.capture_count;
        if (inner.capture_count > 0) {
            inner.chunk->capture_names = calloc(inner.capture_count, sizeof(char*));
            for (int ci = 0; ci < inner.capture_count; ci++) {
                inner.chunk->capture_names[ci] = strdup(inner.captures[ci].name);
            }
        }

        /* Now emit code in the parent to create the closure */
        int fidx = vm_program_find_func(ctx->prog, closurename);

        /* Push captured variables onto stack and track outer slots */
        int outer_slots[64];
        for (int i = 0; i < inner.capture_count; i++) {
            int outer_slot = ctx_find_local_sigil(ctx, inner.captures[i].name, inner.captures[i].sigil);
            if (outer_slot >= 0) {
                /* OP_MAKE_CLOSURE boxes locals[outer_slots[i]] directly to preserve weakrefs/tied */
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                outer_slots[i] = outer_slot;
            } else {
                /* Try capture from parent (pass raw VMCell so multi-level closures share mutation) */
                int cap = ctx_find_capture(ctx, inner.captures[i].name, inner.captures[i].sigil);
                if (cap >= 0) {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE_CELL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                    outer_slots[i] = 0xFFFF; /* no outer local to store back to */
                } else {
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    outer_slots[i] = 0xFFFF;
                }
            }
        }

        vm_chunk_emit(ctx->chunk, OP_MAKE_CLOSURE);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)fidx);
        vm_chunk_emit(ctx->chunk, (uint8_t)inner.capture_count);
        /* Emit outer slot indices for capture-by-reference cell creation */
        for (int i = 0; i < inner.capture_count; i++) {
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)outer_slots[i]);
        }

        /* Cleanup inner context */
        for (int i = 0; i < inner_final_lc; i++) if (inner.local_names[i]) free(inner.local_names[i]);
        for (int i = 0; i < inner.capture_count; i++) free(inner.captures[i].name);
        ctx_free_local_restores(&inner);
        break;
    }

    case NI_FUNC_REF: {
        const char *fname = ast_str(node, "name");
        int fidx = resolve_func_idx_for_ctx(ctx, fname, NULL, 0);
        /* \&name still finds a uniquely named function of another package
         * (audit R9-TW2 parity with the old tree-walk interpreter) */
        if (fidx < 0 && fname && !strchr(fname, ':')) fidx = find_pkg_func_alias(fname, NULL);
        if (fidx >= 0) {
            vm_chunk_emit(ctx->chunk, OP_MAKE_CLOSURE);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)fidx);
            vm_chunk_emit(ctx->chunk, 0);
        } else {
            char msg[320];
            snprintf(msg, sizeof(msg), "Undefined function for reference: %s", fname ? fname : "");
            size_t midx = vm_chunk_add_str_const(ctx->chunk, msg);
            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)midx);
            vm_chunk_emit(ctx->chunk, OP_THROW);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        }
        break;
    }

    case NI_DUNDER_PACKAGE: {
        const char *dpkg = ast_str(node, "package");
        if (!dpkg || !dpkg[0]) {
            dpkg = (ctx->cur_package && ctx->cur_package[0]) ? ctx->cur_package : "main";
        }
        size_t sidx = vm_chunk_add_str_const(ctx->chunk, dpkg);
        vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)sidx);
        break;
    }

    case NI_DUNDER_FILE: {
        const char *dfile = (g_source_file && g_source_file[0]) ? g_source_file : "(eval)";
        const char *nfile = ast_str(node, "file_value");    /* a module's own file */
        if (g_source_file && nfile && nfile[0]) dfile = nfile;
        size_t sidx = vm_chunk_add_str_const(ctx->chunk, dfile);
        vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)sidx);
        break;
    }

    case NI_DUNDER_LINE: {
        int64_t lval = ast_int(node, "line_value");
        vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
        vm_chunk_emit_i64(ctx->chunk, lval);
        break;
    }

    case NI_AWAIT: {
        vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
        vm_chunk_emit_i64(ctx->chunk, 7);
        compile_expr(ctx, ast_get(node, "expr"));
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_ASYNC_OP);
        vm_chunk_emit(ctx->chunk, 2);
        break;
    }

    case NI_REGEX_MATCH: {
        /* where a list is wanted (ast_list_item): its captures */
        if (ast_int(node, "list_ctx") == 1 && compile_regex_list(ctx, node)) break;
        size_t pat_len = 0;
        const char *pattern = ast_str_len(node, "pattern", &pat_len);
        const char *op = ast_str(node, "op");
        const char *mflags = ast_str(node, "flags");
        int negated = (strcmp(op, "!~") == 0);
        compile_str_expr(ctx, ast_get(node, "target"));
        if (compile_rx_dynamic_pattern(ctx, node, pattern, pat_len, mflags)) {
            vm_chunk_emit(ctx->chunk, negated ? OP_REGEX_NOT_MATCH : OP_REGEX_MATCH);
            vm_chunk_emit_u16(ctx->chunk, 0xFFFF);
            vm_chunk_emit(ctx->chunk, 0);
            break;
        }
        size_t pidx = add_pattern_const(ctx, pattern, pat_len, mflags);
        vm_chunk_emit(ctx->chunk, negated ? OP_REGEX_NOT_MATCH : OP_REGEX_MATCH);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)pidx);
        vm_chunk_emit(ctx->chunk, 0); /* flags */
        break;
    }

    case NI_CAPTURE_VAR: {
        int num = (int)ast_int(node, "number");
        vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE_VAR);
        vm_chunk_emit(ctx->chunk, (uint8_t)num);
        break;
    }

    case NI_READLINE: {
        compile_readline_fh(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_READLINE);
        vm_chunk_emit(ctx->chunk, 1);
        break;
    }

    case NI_CALL: {
        const char *name = ast_str(node, "name");
        /* A bare builtin name is the builtin whatever the program defines
         * (the parser stamps the node, parser_note_call): no function of
         * the program is looked up for it, as in compiled code. The
         * program's own function is called as main::NAME / Pkg::NAME. */
        int bare_bi = (int)ast_int(node, "bi_bare");
#define VM_CALL_USERFN(c, n) (bare_bi ? -1 : resolve_vm_func_idx((c), (n)))
        /* another package's private function, as compiled code refuses it */
        if ((g_prog_has_private || g_prog_main_private) && name) {
            int pfi = VM_CALL_USERFN(ctx, name);
            const char *pown = pfi >= 0 ? ctx->prog->funcs[pfi].priv_pkg : NULL;
            const char *pcur = (ctx->cur_package && ctx->cur_package[0]) ? ctx->cur_package : "main";
            if (pown && strcmp(pown, pcur) != 0) {
                fprintf(stderr, "VM compile error (%s): cannot call private function '%s' from outside package '%s'\n",
                        vm_ce_at((int)ast_int(node, "line")), name, pown);
                ctx->errors++;
            }
        }
        /* core::sprintf / sys::sprintf are the sprintf builtin (compiled:
         * CodeGenBuiltins accepts both spellings) */
        if (name && (strcmp(name, "core::sprintf") == 0 || strcmp(name, "sys::sprintf") == 0))
            name = "sprintf";
        StradaValue *args = ast_get(node, "args");
        int argc = (int)ast_int(node, "arg_count");

        /* a function of the runtime that is no builtin: core::mortal(...) */
        if (g_vm_check_calls && name && vm_unknown_core_builtin(name) && resolve_vm_func_idx(ctx, name) < 0) {
            fprintf(stderr, "VM compile error (%s): unknown builtin function 'core::%s'\n",
                    vm_ce_at((int)ast_int(node, "line")), strchr(name, ':') + 2);
            ctx->errors++;
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }

        /* a builtin with an argument missing, as compiled code reports it
         * (it was "Undefined function" when the call ran) */
        if (g_vm_check_calls && name && (bare_bi || strchr(name, ':')) && argc < 8) {
            int bmin = vm_builtin_min_args(name);
            if (argc < bmin && resolve_vm_func_idx(ctx, bare_bi ? "" : name) < 0) {
                int spread = 0;
                for (int ai = 0; ai < argc && !spread; ai++) {
                    StradaValue *an = ast_deref(ast_arr_get(args, ai));
                    if (an && !STRADA_IS_TAGGED_INT(an) && (int)ast_int(an, "type") == NI_SPREAD) spread = 1;
                }
                if (!spread) {
                    fprintf(stderr, "VM compile error (%s): too few arguments to '%s' (got %d)\n",
                            vm_ce_at((int)ast_int(node, "line")), name, argc);
                    ctx->errors++;
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    break;
                }
            }
        }

        /* Built-in: say() / print() */
        if (strcmp(name, "say") == 0 || strcmp(name, "print") == 0) {
            int is_say = (strcmp(name, "say") == 0);
            if (argc == 0) {
                if (is_say) {
                    size_t empty_idx = vm_chunk_add_str_const(ctx->chunk, "");
                    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)empty_idx);
                    vm_chunk_emit(ctx->chunk, OP_SAY);
                }
            } else if (argc == 1) {
                StradaValue *sa0 = ast_arr_get(args, 0);
                /* say(@a) / say(LIST-call): the elements if it is an array
                 * at run time (a call guessed to return a list may return a
                 * string, e.g. utf8::nfc) */
                compile_say_arg(ctx, sa0);
                vm_chunk_emit(ctx->chunk, is_say ? OP_SAY : OP_PRINT);
            } else if (argc == 2) {
                /* say($fh, $str) / print($fh, $str) */
                compile_say_arg(ctx, ast_arr_get(args, 0));
                compile_say_arg(ctx, ast_arr_get(args, 1));
                vm_chunk_emit(ctx->chunk, is_say ? OP_SAY_FH : OP_PRINT_FH);
            } else {
                /* say($fh, A, B, ...) / print(A, B, C): the first argument is
                 * read first and decides at run time, as with two arguments
                 * (a handle: the rest goes to it; data: everything goes to
                 * the default output). Each argument used to be printed on
                 * its own to the default output, so three or more arguments
                 * never reached the handle: output meant for a file or a
                 * socket went to stdout. */
                compile_say_arg(ctx, ast_arr_get(args, 0));
                compile_say_arg(ctx, ast_arr_get(args, 1));
                emit_str_ov(ctx);   /* each argument is its own string: no `.` overload between them */
                for (int ai = 2; ai < argc; ai++) {
                    compile_say_arg(ctx, ast_arr_get(args, ai));
                    emit_str_ov(ctx);
                    vm_chunk_emit(ctx->chunk, OP_CONCAT);
                }
                vm_chunk_emit(ctx->chunk, is_say ? OP_SAY_FH : OP_PRINT_FH);
            }
            /* print/say return 1 (Perl, compiled backend) */
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 1);
            break;
        }

        /* Built-in: length() */
        if (strcmp(name, "length") == 0 && argc == 1) {
            compile_str_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_STR_LEN);
            break;
        }

        /* Built-in: push(@arr, LIST). Array-valued arguments flatten; with
         * several values they are gathered first so a tied target gets one
         * PUSH call with the whole list (Perl). */
        if ((strcmp(name, "push") == 0 || strcmp(name, "unshift") == 0) && argc == 1
            && VM_CALL_USERFN(ctx, name) < 0) {
            /* push(@a, ()) -- the empty list was dropped: nothing to add */
            compile_mutable_array_target(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
            break;
        }
        if (strcmp(name, "push") == 0 && argc >= 2) {
            compile_mutable_array_target(ctx, ast_arr_get(args, 0));
            if (argc == 2) {
                StradaValue *parg = ast_deref(ast_arr_get(args, 1));
                int pat = parg ? (int)ast_int(parg, "type") : 0;
                if (pat == NI_SPREAD) {
                    compile_list_src(ctx, ast_get(parg, "target"));
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                } else if (vm_array_flatten_kind(ctx, parg) >= 1) {
                    compile_list_src(ctx, parg);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                } else {
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    compile_expr(ctx, parg);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
                    vm_chunk_emit(ctx->chunk, OP_POP);
                }
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                break;
            }
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, (uint32_t)((argc - 1) * 2));
            for (int pi = 1; pi < argc; pi++) {
                StradaValue *parg = ast_deref(ast_arr_get(args, pi));
                int pat = parg ? (int)ast_int(parg, "type") : 0;
                vm_chunk_emit(ctx->chunk, OP_DUP);
                if (pat == NI_SPREAD) {
                    compile_list_src(ctx, ast_get(parg, "target"));
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                } else if (vm_array_flatten_kind(ctx, parg) >= 1) {
                    compile_list_src(ctx, parg);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                } else {
                    compile_expr(ctx, parg);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
                }
            }
            vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }

        /* Built-in: pop() */
        if (strcmp(name, "pop") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_ARRAY_POP);
            break;
        }

        /* Built-in: shift() */
        if (strcmp(name, "shift") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_ARRAY_SHIFT);
            break;
        }

        /* Built-in: unshift() */
        if (strcmp(name, "unshift") == 0 && argc >= 2) {
            int has_spread = 0;
            for (int i = 1; i < argc; i++) {
                StradaValue *ua = ast_deref(ast_arr_get(args, i));
                if (ua && ((int)ast_int(ua, "type") == NI_SPREAD || vm_array_flatten_kind(ctx, ua) >= 1)) {
                    has_spread = 1;
                    break;
                }
            }
            if (has_spread || argc > 2) {
                compile_mutable_array_target(ctx, ast_arr_get(args, 0));
                vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
                vm_chunk_emit_u32(ctx->chunk, (uint32_t)(argc > 1 ? (argc - 1) * 2 : 4));
                for (int i = 1; i < argc; i++) {
                    StradaValue *ua = ast_deref(ast_arr_get(args, i));
                    int ut = ua ? (int)ast_int(ua, "type") : 0;
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    if (ut == NI_SPREAD) {
                        compile_list_src(ctx, ast_get(ua, "target"));
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                    } else if (vm_array_flatten_kind(ctx, ua) >= 1) {
                        compile_list_src(ctx, ua);
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                    } else {
                        compile_expr(ctx, ua);
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
                    }
                }
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARRAY_UNSHIFT_LIST);
                vm_chunk_emit(ctx->chunk, 2);
            } else {
                compile_mutable_array_target(ctx, ast_arr_get(args, 0));
                compile_expr(ctx, ast_arr_get(args, 1));
                vm_chunk_emit(ctx->chunk, OP_ARRAY_UNSHIFT);
            }
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }

        /* core::int_ptr / num_ptr: a raw pointer into a variable's storage.
         * Through the runtime bridge it pointed into a temporary copy
         * (dangling; writes were lost). Compiled-only: fail clearly. */
        if (strcmp(name, "sys::int_ptr") == 0 || strcmp(name, "core::int_ptr") == 0 ||
            strcmp(name, "sys::num_ptr") == 0 || strcmp(name, "core::num_ptr") == 0) {
            char ipm[160];
            snprintf(ipm, sizeof(ipm), "%s() is not available in the bytecode VM (raw pointers into variables are compiled-only)", name);
            size_t ipi = vm_chunk_add_str_const(ctx->chunk, ipm);
            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)ipi);
            vm_chunk_emit(ctx->chunk, OP_THROW);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }
        if (strcmp(name, "strada_call_named_guarded") == 0 && argc == 2) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_CALL_NAMED_GUARDED);
            vm_chunk_emit(ctx->chunk, 2);
            break;
        }

        /* Built-in: reverse() -- list context reverses the list (a single
         * non-array value is a one-element list); scalar context joins it and
         * reverses the string (vm_sc_pass marks scalar_ctx) */
        int rev_scalar = (strcmp(name, "reverse") == 0 && (int)ast_int(node, "scalar_ctx") == 1);
        if (rev_scalar && VM_CALL_USERFN(ctx, name) < 0) {
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, (uint32_t)(argc > 0 ? argc : 1));
            if (argc == 0) {
                vm_chunk_emit(ctx->chunk, OP_DUP);
                StradaValue *dv = rx_mk_var("_", 1, "$");
                compile_expr(ctx, dv);
                strada_decref(dv);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
            }
            for (int ri = 0; ri < argc; ri++) {
                StradaValue *ra = ast_arr_get(args, ri);
                int rk = vm_array_flatten_kind(ctx, ra);   /* asked first: it marks the node */
                vm_chunk_emit(ctx->chunk, OP_DUP);
                compile_list_src(ctx, ra);
                vm_chunk_emit(ctx->chunk, rk != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
            }
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_REV_JOINSTR);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        if (strcmp(name, "reverse") == 0 && argc == 1 && ast_int(node, "rev_one") == 0 && !vm_is_hash_sigil_node(ast_arr_get(args, 0))) {
            StradaValue *ra0 = ast_arr_get(args, 0);
            if (vm_ucall_kind(ctx, ra0) != 0) {
                compile_expr_in_ctx(ctx, ra0, 1);    /* reverse(f()): f's list */
            } else if (vm_array_flatten_kind(ctx, ra0) != 0) {
                compile_mutable_array_target(ctx, ra0);
            } else {
                compile_expr(ctx, ra0);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_REV_LISTIFY);
                vm_chunk_emit(ctx->chunk, 1);
            }
            vm_chunk_emit(ctx->chunk, OP_ARRAY_REVERSE);
            break;
        }
        if (strcmp(name, "reverse") == 0 && VM_CALL_USERFN(ctx, name) < 0) {
            /* reverse(LIST): flatten every argument (%h gives its pairs) */
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, (uint32_t)(argc > 0 ? argc : 1));
            for (int ri = 0; ri < argc; ri++) {
                StradaValue *ra = ast_arr_get(args, ri);
                int rk = vm_array_flatten_kind(ctx, ra);   /* asked first: it marks the node */
                vm_chunk_emit(ctx->chunk, OP_DUP);
                compile_list_src(ctx, ra);
                vm_chunk_emit(ctx->chunk, rk != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
            }
            vm_chunk_emit(ctx->chunk, OP_ARRAY_REVERSE);
            break;
        }

        /* Built-in: scalar(@arr) or size(@arr) */
        if ((strcmp(name, "scalar") == 0 || strcmp(name, "size") == 0) && argc == 1) {
            StradaValue *sc0 = ast_deref(ast_arr_get(args, 0));
            if (strcmp(name, "scalar") == 0 && sc0 && !STRADA_IS_TAGGED_INT(sc0) && (int)ast_int(sc0, "type") == NI_CALL &&
                ast_str(sc0, "name") && strcmp(ast_str(sc0, "name"), "reverse") == 0 && (int)ast_int(sc0, "scalar_ctx") == 1) {
                compile_expr(ctx, sc0);    /* scalar(reverse(...)): the reversed string */
                break;
            }
            if (strcmp(name, "scalar") == 0 && (vm_ucall_kind(ctx, sc0) != 0
                || (sc0 && !STRADA_IS_TAGGED_INT(sc0) && (int)ast_int(sc0, "scalar_ctx") == 1))) {
                /* scalar(f()): f in scalar context; a reference it returns
                 * as one value is counted as scalar($ref) always was */
                compile_expr(ctx, sc0);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_SCALAR_OF);
                vm_chunk_emit(ctx->chunk, 1);
                break;
            }
            /* scalar(EXPR) of a value: the value itself, or the size of an
             * array it refers to (scalar @z + 1 is scalar(@z + 1)) */
            if (strcmp(name, "scalar") == 0 && sc0 && !STRADA_IS_TAGGED_INT(sc0)) {
                int st0 = (int)ast_int(sc0, "type");
                const char *ssg = (st0 == NI_VARIABLE || st0 == NI_DEREF_SCALAR) ? ast_str(sc0, "sigil") : NULL;
                if ((ssg && ssg[0] == '$') || st0 == NI_BINARY_OP || st0 == NI_UNARY_OP || st0 == NI_INT_LITERAL || st0 == NI_UNDEF ||
                    st0 == NI_NUM_LITERAL || st0 == NI_STR_LITERAL || st0 == NI_SUBSCRIPT || st0 == NI_HASH_ACCESS ||
                    st0 == NI_DEREF_HASH || st0 == NI_DEREF_ARRAY || st0 == NI_INCREMENT || st0 == NI_ASSIGN ||
                    st0 == NI_TERNARY || st0 == NI_DO_EXPR || st0 == NI_METHOD_CALL || st0 == NI_REGEX_MATCH ||
                    (st0 == NI_CALL && (vm_builtin_one_value(ctx, sc0, 1) ||
                     /* a function declared int, num or str (it was the size of a "list") */
                     ((int)ast_int(sc0, "bi_bare") == 0 && ast_str(sc0, "name") && resolve_vm_func_idx(ctx, ast_str(sc0, "name")) >= 0)))) {
                    compile_expr(ctx, sc0);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_SCALAR_VAL);
                    vm_chunk_emit(ctx->chunk, 1);
                    break;
                }
            }
            /* scalar(keys(%h)): the count, without making the list */
            if (!g_vm_uses_tie && sc0 && !STRADA_IS_TAGGED_INT(sc0) && (int)ast_int(sc0, "type") == NI_CALL &&
                ast_str(sc0, "name") && strcmp(ast_str(sc0, "name"), "keys") == 0 && (int)ast_int(sc0, "arg_count") == 1) {
                StradaValue *kh = ast_deref(ast_arr_get(ast_get(sc0, "args"), 0));
                int kt = kh && !STRADA_IS_TAGGED_INT(kh) ? (int)ast_int(kh, "type") : 0;
                if ((kt == NI_VARIABLE || kt == NI_DEREF_SCALAR) && ast_str(kh, "sigil")[0] == '%') {
                    compile_expr(ctx, kh);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_KEYS_COUNT);
                    vm_chunk_emit(ctx->chunk, 1);
                    break;
                }
            }
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
            break;
        }

        /* Built-in: keys(%hash) */
        if (strcmp(name, "keys") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_HASH_KEYS);
            break;
        }

        /* Built-in: exists() with 2 args: exists(\%hash, "key") */
        if (strcmp(name, "exists") == 0 && argc == 2) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            vm_chunk_emit(ctx->chunk, OP_HASH_EXISTS);
            break;
        }

        /* Built-in: exists() */
        if (strcmp(name, "exists") == 0 && argc == 1) {
            StradaValue *arg0 = ast_deref(ast_arr_get(args, 0));
            if (arg0 && !STRADA_IS_TAGGED_INT(arg0)) {
                int atype = (int)ast_int(arg0, "type");
                if (atype == NI_HASH_ACCESS) {
                    compile_expr(ctx, ast_get(arg0, "hash"));
                    compile_expr(ctx, ast_get(arg0, "key"));
                    vm_chunk_emit(ctx->chunk, OP_HASH_EXISTS);
                } else if (atype == NI_DEREF_HASH) {
                    StradaValue *rnode = ast_get(arg0, "ref");
                    if (!rnode) rnode = ast_get(arg0, "target");
                    compile_expr(ctx, rnode);
                    compile_expr(ctx, ast_get(arg0, "key"));
                    vm_chunk_emit(ctx->chunk, OP_HASH_EXISTS);
                } else if (atype == NI_SUBSCRIPT) {
                    compile_expr(ctx, ast_get(arg0, "array"));
                    vm_chunk_emit(ctx->chunk, OP_CHECK_AV);
                    compile_expr(ctx, ast_get(arg0, "index"));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARRAY_EXISTS);
                    vm_chunk_emit(ctx->chunk, 2);
                } else if (atype == NI_DEREF_ARRAY) {
                    StradaValue *rnode = ast_get(arg0, "ref");
                    if (!rnode) rnode = ast_get(arg0, "target");
                    compile_expr(ctx, rnode);
                    vm_chunk_emit(ctx->chunk, OP_CHECK_AV);
                    compile_expr(ctx, ast_get(arg0, "index"));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARRAY_EXISTS);
                    vm_chunk_emit(ctx->chunk, 2);
                } else {
                    compile_expr(ctx, arg0);
                    vm_chunk_emit(ctx->chunk, OP_DEFINED);
                }
            } else {
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 0);
            }
            break;
        }

        /* Built-in: delete() with 2 args: delete(\%hash, "key") */
        if (strcmp(name, "delete") == 0 && argc == 2) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            vm_chunk_emit(ctx->chunk, OP_HASH_DELETE);
            break;
        }

        /* Built-in: delete() */
        if (strcmp(name, "delete") == 0 && argc == 1) {
            StradaValue *arg0 = ast_deref(ast_arr_get(args, 0));
            int handled = 0;
            if (arg0 && !STRADA_IS_TAGGED_INT(arg0)) {
                int atype = (int)ast_int(arg0, "type");
                if (atype == NI_HASH_SLICE) {
                    /* delete @h{LIST} */
                    StradaValue *keys = ast_get(arg0, "items");
                    int kc = (int)ast_int(arg0, "item_count");
                    vm_hash_slice_source(arg0);
                    compile_expr(ctx, ast_get(arg0, "source"));
                    vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
                    vm_chunk_emit_u32(ctx->chunk, (uint32_t)(kc > 0 ? kc : 4));
                    for (int ki = 0; ki < kc; ki++) {
                        StradaValue *ke = ast_arr_get(keys, ki);
                        vm_chunk_emit(ctx->chunk, OP_DUP);
                        compile_list_src(ctx, ke);
                        vm_chunk_emit(ctx->chunk, vm_array_flatten_kind(ctx, ke) != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
                    }
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_DELETE_SLICE);
                    vm_chunk_emit(ctx->chunk, 2);
                    handled = 1;
                } else if (atype == NI_HASH_ACCESS) {
                    compile_expr(ctx, ast_get(arg0, "hash"));
                    compile_expr(ctx, ast_get(arg0, "key"));
                    vm_chunk_emit(ctx->chunk, OP_HASH_DELETE);
                    handled = 1;
                } else if (atype == NI_DEREF_HASH) {
                    StradaValue *rnode = ast_get(arg0, "ref");
                    if (!rnode) rnode = ast_get(arg0, "target");
                    compile_expr(ctx, rnode);
                    compile_expr(ctx, ast_get(arg0, "key"));
                    vm_chunk_emit(ctx->chunk, OP_HASH_DELETE);
                    handled = 1;
                } else if (atype == NI_SUBSCRIPT) {
                    compile_expr(ctx, ast_get(arg0, "array"));
                    compile_expr(ctx, ast_get(arg0, "index"));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARRAY_DELETE);
                    vm_chunk_emit(ctx->chunk, 2);
                    handled = 1;
                } else if (atype == NI_DEREF_ARRAY) {
                    StradaValue *rnode = ast_get(arg0, "ref");
                    if (!rnode) rnode = ast_get(arg0, "target");
                    compile_expr(ctx, rnode);
                    compile_expr(ctx, ast_get(arg0, "index"));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARRAY_DELETE);
                    vm_chunk_emit(ctx->chunk, 2);
                    handled = 1;
                }
            }
            if (!handled) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            }
            break;
        }

        /* Built-in: split() */
        if (strcmp(name, "split") == 0 && (argc == 2 || argc == 3)) {
            if (argc == 3) {
                compile_int_operand(ctx, ast_arr_get(args, 2)); /* limit */
                compile_split_pattern(ctx, ast_arr_get(args, 0)); /* delimiter */
                compile_str_expr(ctx, ast_arr_get(args, 1)); /* string */
                vm_chunk_emit(ctx->chunk, OP_STR_SPLIT_LIMIT);
            } else {
                compile_split_pattern(ctx, ast_arr_get(args, 0));
                compile_str_expr(ctx, ast_arr_get(args, 1));
                vm_chunk_emit(ctx->chunk, OP_STR_SPLIT);
            }
            break;
        }

        /* join(SEP) / join(SEP, ()): no list (the parser drops `()` from
         * arguments), so "" after SEP is evaluated, as compiled and Perl.
         * It used to reach the user-function lookup: "Undefined function: join". */
        if (strcmp(name, "join") == 0 && argc == 1 && resolve_vm_func_idx(ctx, "join") < 0) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_POP);
            size_t eidx = vm_chunk_add_str_const(ctx->chunk, "");
            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)eidx);
            break;
        }

        /* Built-in: join() */
        if (strcmp(name, "join") == 0 && argc >= 2) {
            /* join(SEP, LIST): array values flatten, every other argument
             * (a reference too) is one element, as in the compiled backend */
            compile_expr(ctx, ast_arr_get(args, 0));
            StradaValue *ja1 = ast_arr_get(args, 1);
            const char *ja1_sig = (ja1 && (((int)ast_int(ja1, "type")) == NI_VARIABLE || ((int)ast_int(ja1, "type")) == NI_DEREF_SCALAR)) ? ast_str(ja1, "sigil") : NULL;
            if (argc == 2 && compile_ucall_as_list(ctx, ja1)) {
                /* join(SEP, f()): f's list, or its one value */
            } else if (argc == 2 && vm_array_flatten_kind(ctx, ja1) != 0 && !(ja1_sig && ja1_sig[0] == '%')
                       && (int)ast_int(ast_deref(ja1), "type") != NI_TERNARY) {   /* (C ? f() : 0 may give one value) */
                compile_expr(ctx, ja1);
            } else {
                vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
                vm_chunk_emit_u32(ctx->chunk, (uint32_t)(argc > 1 ? argc - 1 : 1));
                for (int ji = 1; ji < argc; ji++) {
                    StradaValue *ja = ast_arr_get(args, ji);
                    StradaValue *jd = ast_deref(ja);
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    if (jd && !STRADA_IS_TAGGED_INT(jd) && (int)ast_int(jd, "type") == NI_SPREAD) {
                        compile_list_src(ctx, ast_get(jd, "target"));
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                    } else if (vm_array_flatten_kind(ctx, ja) != 0) {
                        compile_list_src(ctx, ja);
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                    } else {
                        compile_expr(ctx, ja);
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
                    }
                }
            }
            vm_chunk_emit(ctx->chunk, OP_ARRAY_JOIN);
            break;
        }

        /* Built-in: bless() */
        if (strcmp(name, "bless") == 0 && argc == 2) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_str_expr(ctx, ast_arr_get(args, 1));
            vm_chunk_emit(ctx->chunk, OP_HASH_BLESS);
            if (g_prog_dtor && vm_bless_arg_is_fresh(ctx, ast_arr_get(args, 0))) vm_chunk_emit(ctx->chunk, OP_DZ_FRESH);
            break;
        }

        /* Built-in: substr() */
        if (strcmp(name, "substr") == 0 && argc == 4) {
            compile_substr_replace(ctx, args, 4, ast_arr_get(args, 3), 1);
            break;
        }
        if (strcmp(name, "substr") == 0 && (argc == 2 || argc == 3)) {
            compile_str_expr(ctx, ast_arr_get(args, 0));
            compile_int_operand(ctx, ast_arr_get(args, 1));
            if (argc == 3) {
                compile_int_operand(ctx, ast_arr_get(args, 2));
            } else {
                /* substr with 2 args: rest of string (clamp within 63-bit tagged int range) */
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, VM_INT_MAX);
            }
            vm_chunk_emit(ctx->chunk, OP_SUBSTR);
            break;
        }

        /* Built-in: index() */
        if (strcmp(name, "index") == 0 && (argc == 2 || argc == 3)) {
            compile_str_expr(ctx, ast_arr_get(args, 0));
            compile_str_expr(ctx, ast_arr_get(args, 1));
            if (argc == 3) {
                compile_expr(ctx, ast_arr_get(args, 2));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_STR_INDEX_3);
                vm_chunk_emit(ctx->chunk, 3);
            } else {
                vm_chunk_emit(ctx->chunk, OP_STR_INDEX);
            }
            break;
        }

        /* Built-in: uc() / upper() */
        if ((strcmp(name, "uc") == 0 || strcmp(name, "upper") == 0) && argc == 1) {
            compile_str_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_STR_UPPER);
            break;
        }

        /* Built-in: lc() / lower() */
        if ((strcmp(name, "lc") == 0 || strcmp(name, "lower") == 0) && argc == 1) {
            compile_str_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_STR_LOWER);
            break;
        }

        /* Built-in: ucfirst() */
        if (strcmp(name, "ucfirst") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_UCFIRST);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: lcfirst() */
        if (strcmp(name, "lcfirst") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_LCFIRST);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: trim() */
        if (strcmp(name, "trim") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_TRIM);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: replace($str, $pat, $repl) */
        if (strcmp(name, "replace") == 0 && argc == 3) {
            for (int i = 0; i < 3; i++) compile_expr(ctx, ast_arr_get(args, i));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_REPLACE);
            vm_chunk_emit(ctx->chunk, 3);
            break;
        }

        /* Built-in: replace_all($str, $find, $repl) */
        if (strcmp(name, "replace_all") == 0 && argc == 3) {
            for (int i = 0; i < 3; i++) compile_expr(ctx, ast_arr_get(args, i));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_REPLACE_ALL);
            vm_chunk_emit(ctx->chunk, 3);
            break;
        }

        /* Built-in: match($str, $pat) */
        if (strcmp(name, "match") == 0 && argc == 2) {
            for (int i = 0; i < 2; i++) compile_expr(ctx, ast_arr_get(args, i));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_MATCH);
            vm_chunk_emit(ctx->chunk, 2);
            break;
        }

        /* Built-in: sort(@arr) — default alpha sort, no block */
        if (strcmp(name, "sort") == 0 && argc == 1) {
            if (vm_ucall_kind(ctx, ast_arr_get(args, 0)) != 0) compile_expr_in_ctx(ctx, ast_arr_get(args, 0), 1);
            else compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_SORT_DEFAULT);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: hex() */
        /* bare wantarray()/wanthash() (Perl): the builtin unless a user
         * function of that name exists */
        if ((strcmp(name, "wantarray") == 0 || strcmp(name, "wanthash") == 0) && argc == 0 &&
            VM_CALL_USERFN(ctx, name) < 0) {
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, name[4] == 'a' ? BUILTIN_CORE_WANTARRAY : BUILTIN_CORE_WANTHASH);
            vm_chunk_emit(ctx->chunk, 0);
            break;
        }
        /* hex()/oct(): a user function of that name takes precedence
         * (as in the compiled backend) */
        /* close($fh): core::close, when the program defines no close() */
        if (strcmp(name, "close") == 0 && argc == 1 && VM_CALL_USERFN(ctx, name) < 0) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_CLOSE);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        if (strcmp(name, "hex") == 0 && argc == 1 && VM_CALL_USERFN(ctx, name) < 0) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_HEX);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: oct() */
        if (strcmp(name, "oct") == 0 && argc == 1 && VM_CALL_USERFN(ctx, name) < 0) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_OCT);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: chr() */
        if (strcmp(name, "chr") == 0 && argc == 1) {
            compile_int_operand(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_CHR);
            break;
        }

        /* Built-in: ord() */
        if (strcmp(name, "ord") == 0 && argc == 1) {
            compile_str_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_ORD);
            break;
        }

        /* Built-in: char_at() */
        if (strcmp(name, "char_at") == 0 && argc == 2) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            vm_chunk_emit(ctx->chunk, OP_CHAR_AT);
            break;
        }

        /* Built-in: bytes() */
        if (strcmp(name, "bytes") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BYTES);
            break;
        }

        /* Built-in: chomp() */
        if (strcmp(name, "chomp") == 0 && argc == 1 && vm_array_flatten_kind(ctx, ast_arr_get(args, 0)) == 1
            && !vm_is_hash_sigil_node(ast_arr_get(args, 0))) {
            /* chomp(@lines) */
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_CHOMP_ARRAY);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        if (strcmp(name, "chomp") == 0 && argc == 1) {
            compile_in_place_str_op(ctx, ast_arr_get(args, 0), 0);
            break;
        }

        /* Built-in: rindex() */
        if (strcmp(name, "rindex") == 0 && argc >= 2) {
            for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_STR_RINDEX);
            vm_chunk_emit(ctx->chunk, (uint8_t)argc);
            break;
        }

        /* Built-in: ltrim() */
        if (strcmp(name, "ltrim") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_STR_LTRIM);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: rtrim() */
        if (strcmp(name, "rtrim") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_STR_RTRIM);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: chop() */
        if (strcmp(name, "chop") == 0 && argc == 1) {
            compile_in_place_str_op(ctx, ast_arr_get(args, 0), 1);
            break;
        }

        /* Built-in: values() */
        if (strcmp(name, "values") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_VALUES);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: splice() */
        if (strcmp(name, "splice") == 0 && argc >= 1) {
            compile_mutable_array_target(ctx, ast_arr_get(args, 0));
            if (argc >= 2) {
                compile_expr(ctx, ast_arr_get(args, 1));
            }
            if (argc >= 3) {
                compile_expr(ctx, ast_arr_get(args, 2));
            }
            int emit_argc = argc;
            if (argc >= 4) {
                /* the replacement is a list: each argument contributes its
                 * elements (array, hash, range, list call) or itself (a
                 * reference is one element) */
                vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
                vm_chunk_emit_u32(ctx->chunk, (uint32_t)((argc - 3) * 2));
                for (int i = 3; i < argc; i++) {
                    StradaValue *rarg = ast_deref(ast_arr_get(args, i));
                    int rt = rarg ? (int)ast_int(rarg, "type") : 0;
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    if (rt == NI_SPREAD) {
                        compile_list_src(ctx, ast_get(rarg, "target"));
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                    } else if (vm_array_flatten_kind(ctx, rarg) != 0 || vm_is_hash_sigil_node(rarg)) {
                        compile_list_src(ctx, ast_arr_get(args, i));
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                    } else {
                        compile_expr(ctx, ast_arr_get(args, i));
                        vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
                    }
                }
                emit_argc = 4;
            }
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARRAY_SPLICE);
            vm_chunk_emit(ctx->chunk, (uint8_t)emit_argc);
            /* one value wanted: the last removed element */
            if (ast_int(node, "scalar_ctx") == 1) vm_chunk_emit(ctx->chunk, OP_ARRAY_POP);
            break;
        }

        /* Built-in: each() */
        if (strcmp(name, "each") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_EACH);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }

        /* Built-in: sprintf() */
        if (strcmp(name, "sprintf") == 0) {
            if (argc > 255) {
                fprintf(stderr, "VM compile error: sprintf() with %d arguments exceeds the bytecode VM limit of 255\n", argc);
                ctx->errors++;
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                break;
            }
            if (vm_args_have_flatten(ctx, args, argc, 1)) {
                /* sprintf(FMT, @list): flatten the arguments (Perl) */
                compile_flat_arg_list(ctx, args, argc);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_SPRINTF_LIST);
                vm_chunk_emit(ctx->chunk, 1);
                break;
            }
            for (int i = 0; i < argc; i++) {
                compile_expr(ctx, ast_arr_get(args, i));
            }
            vm_chunk_emit(ctx->chunk, OP_SPRINTF);
            vm_chunk_emit(ctx->chunk, (uint8_t)argc);
            break;
        }

        /* $_ and the element it stands for (tp_program in AST.strada) */
        if (name[0] == '_' && strncmp(name, "__topic_", 8) == 0) {
            if (argc >= 1) compile_expr(ctx, ast_arr_get(ast_get(node, "args"), 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, strcmp(name, "__topic_put") == 0 ? BUILTIN_TOPIC_PUT : BUILTIN_TOPIC_HOME);
            vm_chunk_emit(ctx->chunk, (uint8_t)argc);
            break;
        }
        /* Built-in: abs(), unless the program defines one (as compiled) */
        if (strcmp(name, "abs") == 0 && argc == 1 && VM_CALL_USERFN(ctx, name) < 0) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_ABS);
            break;
        }

        /* Built-in: defined() */
        if (strcmp(name, "defined") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_DEFINED);
            break;
        }

        /* Built-in: ref() */
        if (strcmp(name, "ref") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_REF_TYPE);
            break;
        }

        /* Built-in: select() */
        if (strcmp(name, "select") == 0 && argc <= 1) {
            if (argc == 1) compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_SELECT);
            vm_chunk_emit(ctx->chunk, (uint8_t)argc);
            break;
        }

        /* Built-in: throw() */
        if (strcmp(name, "throw") == 0 && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_THROW);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }

        /* core:: and sys:: builtins */
        if (strncmp(name, "core::", 6) == 0 || strncmp(name, "sys::", 5) == 0) {
            const char *fn = strncmp(name, "core::", 6) == 0 ? name + 6 : name + 5;

            if (strcmp(fn, "arena_begin") == 0 || strcmp(fn, "arena_end") == 0 || strcmp(fn, "arena_end_release") == 0) {
                for (int i = 0; i < argc; i++) {
                    compile_expr(ctx, ast_arr_get(args, i));
                    vm_chunk_emit(ctx->chunk, OP_POP);
                }
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                break;
            }

            if (strcmp(fn, "gc_collect") == 0 && argc == 0) {
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_GC_COLLECT);
                vm_chunk_emit(ctx->chunk, 0);
                break;
            }

            if (strcmp(fn, "vec_set") == 0 && argc == 4) {
                VMLValueTarget lv = compile_lvalue_prepare(ctx, ast_arr_get(args, 0));
                if (lv.kind != LV_NONE) {
                    compile_lvalue_load(ctx, &lv);
                    for (int i = 1; i < 4; i++) compile_expr(ctx, ast_arr_get(args, i));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_VEC_SET);
                    vm_chunk_emit(ctx->chunk, 4);
                    int val_slot = ctx_add_local(ctx, "__vs_v", '$');
                    emit_reset_store_local(ctx, val_slot);
                    compile_lvalue_store_slot(ctx, &lv, val_slot, 0);
                    compile_lvalue_finish(ctx, &lv);
                } else {
                    for (int i = 0; i < 4; i++) compile_expr(ctx, ast_arr_get(args, i));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_VEC_SET);
                    vm_chunk_emit(ctx->chunk, 4);
                    vm_chunk_emit(ctx->chunk, OP_POP);
                }
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                break;
            }

            if ((strcmp(fn, "weaken") == 0 || strcmp(fn, "isweak") == 0) && argc == 1) {
                uint8_t wop = (strcmp(fn, "weaken") == 0) ? OP_WEAKEN_SLOT : OP_ISWEAK_SLOT;
                StradaValue *arg0 = ast_deref(ast_arr_get(args, 0));
                int atype = (arg0 && !STRADA_IS_TAGGED_INT(arg0)) ? (int)ast_int(arg0, "type") : 0;
                int is_hash = 0;
                StradaValue *cont = NULL, *idx = NULL;
                if (atype == NI_VARIABLE) {
                    const char *vname = ast_str(arg0, "name");
                    const char *vsigil = ast_str(arg0, "sigil");
                    char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
                    int slot = ctx_find_local_sigil(ctx, vname, sc);
                    int cap = (slot < 0) ? ctx_resolve_capture(ctx, vname, sc) : -1;
                    const char *gkey = (slot < 0 && cap < 0) ? resolve_global_var_key_sig(ctx, vname, sc) : NULL;
                    if (slot >= 0) {
                        vm_chunk_emit(ctx->chunk, wop);
                        vm_chunk_emit(ctx->chunk, 0);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                    } else if (cap >= 0) {
                        vm_chunk_emit(ctx->chunk, wop);
                        vm_chunk_emit(ctx->chunk, 1);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                    } else if (gkey != NULL) {
                        size_t gk = vm_chunk_add_str_const(ctx->chunk, gkey);
                        vm_chunk_emit(ctx->chunk, wop);
                        vm_chunk_emit(ctx->chunk, 2);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk);
                    } else {
                        compile_expr(ctx, arg0);
                        vm_chunk_emit(ctx->chunk, wop);
                        vm_chunk_emit(ctx->chunk, 5);
                        vm_chunk_emit_u16(ctx->chunk, 0);
                    }
                } else if (extract_cont_idx(arg0, &is_hash, &cont, &idx)) {
                    compile_expr(ctx, cont);
                    compile_idx_expr(ctx, idx, is_hash);
                    vm_chunk_emit(ctx->chunk, wop);
                    vm_chunk_emit(ctx->chunk, is_hash ? 3 : 4);
                    vm_chunk_emit_u16(ctx->chunk, 0);
                } else {
                    compile_expr(ctx, arg0);
                    vm_chunk_emit(ctx->chunk, wop);
                    vm_chunk_emit(ctx->chunk, 5);
                    vm_chunk_emit_u16(ctx->chunk, 0);
                }
                break;
            }

            if (strcmp(fn, "qr_new") == 0 && argc >= 1) {
                /* qr/pattern/flags: the pattern is a regex literal value,
                 * interpolated like the pattern of a match */
                StradaValue *qp = ast_arr_get(args, 0);
                int qdone = 0;
                if (qp && !STRADA_IS_TAGGED_INT(qp) && (int)ast_int(qp, "type") == NI_STR_LITERAL
                    && ast_int(qp, "is_regex") != 0) {
                    size_t qlen = 0;
                    const char *qval = ast_str_len(qp, "value", &qlen);
                    qdone = compile_rx_dynamic_pattern(ctx, qp, qval, qlen, NULL);
                }
                if (!qdone) compile_expr(ctx, qp);
                if (argc >= 2) {
                    compile_expr(ctx, ast_arr_get(args, 1));
                } else {
                    size_t qfidx = vm_chunk_add_str_const(ctx->chunk, "");
                    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)qfidx);
                }
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)BUILTIN_QR_NEW);
                vm_chunk_emit(ctx->chunk, 2);
                break;
            }

            int bid = -1;
            if (strcmp(fn, "open") == 0) bid = BUILTIN_CORE_OPEN;
            else if (strcmp(fn, "open_str") == 0) bid = BUILTIN_CORE_OPEN_STR;
            else if (strcmp(fn, "str_from_fh") == 0) bid = BUILTIN_CORE_STR_FROM_FH;
            else if (strcmp(fn, "close") == 0) bid = BUILTIN_CORE_CLOSE;
            else if (strcmp(fn, "readline") == 0) bid = BUILTIN_CORE_READLINE;
            else if (strcmp(fn, "eof") == 0) bid = BUILTIN_CORE_EOF;
            else if (strcmp(fn, "seek") == 0) bid = BUILTIN_CORE_SEEK;
            else if (strcmp(fn, "tell") == 0) bid = BUILTIN_CORE_TELL;
            else if (strcmp(fn, "rewind") == 0) bid = BUILTIN_CORE_REWIND;
            else if (strcmp(fn, "flush") == 0) bid = BUILTIN_CORE_FLUSH;
            else if (strcmp(fn, "fwrite") == 0) bid = BUILTIN_CORE_FWRITE;
            else if (strcmp(fn, "fread") == 0) bid = BUILTIN_CORE_FREAD;
            else if (strcmp(fn, "slurp") == 0) bid = BUILTIN_CORE_SLURP;
            else if (strcmp(fn, "spew") == 0) bid = BUILTIN_CORE_SPEW;
            else if (strcmp(fn, "qx") == 0) bid = BUILTIN_CORE_QX;
            else if (strcmp(fn, "system") == 0) bid = BUILTIN_CORE_SYSTEM;
            else if (strcmp(fn, "getenv") == 0) bid = BUILTIN_CORE_GETENV;
            else if (strcmp(fn, "setenv") == 0) bid = BUILTIN_CORE_SETENV;
            else if (strcmp(fn, "time") == 0) bid = BUILTIN_CORE_TIME;
            else if (strcmp(fn, "hires_time") == 0) bid = BUILTIN_CORE_HIRES_TIME;
            else if (strcmp(fn, "global_set") == 0) bid = BUILTIN_CORE_GLOBAL_SET;
            else if (strcmp(fn, "global_get") == 0) bid = BUILTIN_CORE_GLOBAL_GET;
            else if (strcmp(fn, "global_exists") == 0) bid = BUILTIN_CORE_GLOBAL_EXISTS;
            else if (strcmp(fn, "global_delete") == 0) bid = BUILTIN_CORE_GLOBAL_DELETE;
            else if (strcmp(fn, "global_keys") == 0) bid = BUILTIN_CORE_GLOBAL_KEYS;
            else if (strcmp(fn, "set_recursion_limit") == 0) bid = BUILTIN_CORE_SET_RECURSION_LIMIT;
            else if (strcmp(fn, "get_recursion_limit") == 0) bid = BUILTIN_CORE_GET_RECURSION_LIMIT;
            else if (strcmp(fn, "file_exists") == 0) bid = BUILTIN_CORE_FILE_EXISTS;
            else if (strcmp(fn, "is_dir") == 0) bid = BUILTIN_FILE_TEST_D;
            else if (strcmp(fn, "is_file") == 0) bid = BUILTIN_FILE_TEST_F;
            else if (strcmp(fn, "unlink") == 0) bid = BUILTIN_CORE_UNLINK;
            else if (strcmp(fn, "exit") == 0) bid = BUILTIN_CORE_EXIT;
            else if (strcmp(fn, "_exit") == 0) bid = BUILTIN_CORE__EXIT;
            /* sleep, usleep: handled by generic runtime bridge so signals dispatch
             * and return values match compiled Strada */
            else if (strcmp(fn, "getpid") == 0) bid = BUILTIN_CORE_GETPID;
            else if (strcmp(fn, "getppid") == 0) bid = BUILTIN_CORE_GETPPID;
            else if (strcmp(fn, "chdir") == 0) bid = BUILTIN_CORE_CHDIR;
            else if (strcmp(fn, "getcwd") == 0) bid = BUILTIN_CORE_GETCWD;
            else if (strcmp(fn, "mkdir") == 0) bid = BUILTIN_CORE_MKDIR;
            else if (strcmp(fn, "rmdir") == 0) bid = BUILTIN_CORE_RMDIR;
            else if (strcmp(fn, "rename") == 0) bid = BUILTIN_CORE_RENAME;
            else if (strcmp(fn, "dirname") == 0) bid = BUILTIN_CORE_DIRNAME;
            else if (strcmp(fn, "basename") == 0) bid = BUILTIN_CORE_BASENAME;
            else if (strcmp(fn, "stat") == 0) bid = BUILTIN_CORE_STAT;
            else if (strcmp(fn, "lstat") == 0) bid = BUILTIN_CORE_LSTAT;
            else if (strcmp(fn, "chmod") == 0) bid = BUILTIN_CORE_CHMOD;
            else if (strcmp(fn, "readdir") == 0) bid = BUILTIN_CORE_READDIR;
            else if (strcmp(fn, "popen") == 0) bid = BUILTIN_CORE_POPEN;
            else if (strcmp(fn, "pclose") == 0) bid = BUILTIN_CORE_PCLOSE;
            else if (strcmp(fn, "errno") == 0) bid = BUILTIN_CORE_ERRNO;
            else if (strcmp(fn, "strerror") == 0) bid = BUILTIN_CORE_STRERROR;
            else if (strcmp(fn, "isatty") == 0) bid = BUILTIN_CORE_ISATTY;
            else if (strcmp(fn, "argv") == 0) bid = BUILTIN_CORE_ARGV;
            else if (strcmp(fn, "realpath") == 0) bid = BUILTIN_CORE_REALPATH;
            /* link: handled by the generic runtime bridge (raw syscall return,
             * matching compiled semantics — the old BUILTIN_CORE_LINK used 1/0) */
            /* symlink: handled by the generic runtime bridge (raw syscall return,
             * matching compiled semantics — the old BUILTIN_CORE_SYMLINK used 1/0) */
            else if (strcmp(fn, "readlink") == 0) bid = BUILTIN_CORE_READLINK;
            else if (strcmp(fn, "fork") == 0) bid = BUILTIN_CORE_FORK;
            else if (strcmp(fn, "wait") == 0) bid = BUILTIN_CORE_WAIT;
            else if (strcmp(fn, "waitpid") == 0) bid = BUILTIN_CORE_WAITPID;
            /* kill, signal: handled by generic runtime bridge */
            else if (strcmp(fn, "alarm") == 0) bid = BUILTIN_CORE_ALARM;
            else if (strcmp(fn, "pipe") == 0) bid = BUILTIN_CORE_PIPE;
            else if (strcmp(fn, "dup2") == 0) bid = BUILTIN_CORE_DUP2;
            else if (strcmp(fn, "ord_byte") == 0) bid = BUILTIN_CORE_ORD_BYTE;
            else if (strcmp(fn, "byte") == 0) bid = BUILTIN_CORE_BYTE;
            else if (strcmp(fn, "get_byte") == 0) bid = BUILTIN_CORE_GET_BYTE;
            else if (strcmp(fn, "byte_length") == 0) bid = BUILTIN_CORE_BYTE_LENGTH;
            else if (strcmp(fn, "byte_index") == 0) bid = BUILTIN_BYTE_INDEX;
            else if (strcmp(fn, "caller") == 0) bid = BUILTIN_CORE_CALLER;
            else if (strcmp(fn, "stack_trace") == 0) bid = BUILTIN_CORE_STACK_TRACE;
            else if (strcmp(fn, "pack") == 0) {
                bid = BUILTIN_CORE_PACK;
                if (vm_args_have_flatten(ctx, args, argc, 1)) {
                    compile_flat_arg_list(ctx, args, argc);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_PACK_LIST);
                    vm_chunk_emit(ctx->chunk, 1);
                    bid = -2;   /* emitted */
                }
            }
            else if (strcmp(fn, "unpack") == 0) bid = BUILTIN_CORE_UNPACK;
            else if (strcmp(fn, "base64_encode") == 0) bid = BUILTIN_CORE_BASE64_ENCODE;
            else if (strcmp(fn, "base64_decode") == 0) bid = BUILTIN_CORE_BASE64_DECODE;
            else if (strcmp(fn, "quotemeta") == 0) bid = BUILTIN_CORE_QUOTEMETA;
            else if (strcmp(fn, "fnmatch") == 0) bid = BUILTIN_CORE_FNMATCH;
            else if (strcmp(fn, "file_ext") == 0) bid = BUILTIN_CORE_FILE_EXT;
            else if (strcmp(fn, "path_join") == 0) {
                bid = BUILTIN_CORE_PATH_JOIN;
                /* several arguments, one of them a list: the parts are the
                 * flattened list (compiled code packs them into [...]) */
                if (argc > 1 && vm_args_have_flatten(ctx, args, argc, 0)) {
                    compile_flat_arg_list(ctx, args, argc);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_PATH_JOIN);
                    vm_chunk_emit(ctx->chunk, 1);
                    bid = -2;   /* emitted */
                }
            }
            else if (strcmp(fn, "getuid") == 0) bid = BUILTIN_CORE_GETUID;
            else if (strcmp(fn, "geteuid") == 0) bid = BUILTIN_CORE_GETEUID;
            else if (strcmp(fn, "getgid") == 0) bid = BUILTIN_CORE_GETGID;
            else if (strcmp(fn, "getegid") == 0) bid = BUILTIN_CORE_GETEGID;
            else if (strcmp(fn, "umask") == 0) bid = BUILTIN_CORE_UMASK;
            else if (strcmp(fn, "exec") == 0) bid = BUILTIN_CORE_EXEC;
            else if (strcmp(fn, "srand") == 0) bid = BUILTIN_CORE_SRAND;
            else if (strcmp(fn, "rand") == 0) bid = BUILTIN_CORE_RAND;
            /* truncate, nanosleep, access: handled by the generic runtime bridge
             * (raw syscall return, signal dispatch, and compiled semantics parity) */
            else if (strcmp(fn, "gethostname") == 0) bid = BUILTIN_CORE_GETHOSTNAME;
            else if (strcmp(fn, "glob") == 0) bid = BUILTIN_CORE_GLOB;
            /* Socket */
            else if (strcmp(fn, "socket_client") == 0) bid = BUILTIN_CORE_SOCKET_CLIENT;
            else if (strcmp(fn, "socket_server") == 0) bid = BUILTIN_CORE_SOCKET_SERVER;
            else if (strcmp(fn, "socket_server_backlog") == 0) bid = BUILTIN_CORE_SOCKET_SERVER_BACKLOG;
            else if (strcmp(fn, "socket_server_host") == 0) bid = BUILTIN_CORE_SOCKET_SERVER_HOST;
            else if (strcmp(fn, "socket_accept") == 0) bid = BUILTIN_CORE_SOCKET_ACCEPT;
            else if (strcmp(fn, "socket_recv") == 0) bid = BUILTIN_CORE_SOCKET_RECV;
            else if (strcmp(fn, "socket_send") == 0) bid = BUILTIN_CORE_SOCKET_SEND;
            else if (strcmp(fn, "socket_close") == 0) bid = BUILTIN_CORE_SOCKET_CLOSE;
            else if (strcmp(fn, "socket_flush") == 0) bid = BUILTIN_CORE_SOCKET_FLUSH;
            else if (strcmp(fn, "socket_select") == 0) bid = BUILTIN_CORE_SOCKET_SELECT;
            else if (strcmp(fn, "socket_fd") == 0) bid = BUILTIN_CORE_SOCKET_FD;
            else if (strcmp(fn, "socket_set_nonblocking") == 0) bid = BUILTIN_CORE_SOCKET_SET_NONBLOCKING;
            else if (strcmp(fn, "udp_socket") == 0) bid = BUILTIN_CORE_UDP_SOCKET;
            else if (strcmp(fn, "udp_bind") == 0) bid = BUILTIN_CORE_UDP_BIND;
            else if (strcmp(fn, "udp_server") == 0) bid = BUILTIN_CORE_UDP_SERVER;
            else if (strcmp(fn, "udp_recvfrom") == 0) bid = BUILTIN_CORE_UDP_RECVFROM;
            else if (strcmp(fn, "udp_sendto") == 0) bid = BUILTIN_CORE_UDP_SENDTO;
            /* Terminal */
            else if (strcmp(fn, "term_enable_raw") == 0) bid = BUILTIN_CORE_TERM_ENABLE_RAW;
            else if (strcmp(fn, "term_disable_raw") == 0) bid = BUILTIN_CORE_TERM_DISABLE_RAW;
            else if (strcmp(fn, "term_rows") == 0) bid = BUILTIN_CORE_TERM_ROWS;
            else if (strcmp(fn, "term_cols") == 0) bid = BUILTIN_CORE_TERM_COLS;
            else if (strcmp(fn, "read_byte") == 0) bid = BUILTIN_CORE_READ_BYTE;
            else if (strcmp(fn, "ttyname") == 0) bid = BUILTIN_CORE_TTYNAME;
            /* Dynamic loading */
            else if (strcmp(fn, "dl_open") == 0) bid = BUILTIN_CORE_DL_OPEN;
            else if (strcmp(fn, "dl_sym") == 0) bid = BUILTIN_CORE_DL_SYM;
            else if (strcmp(fn, "dl_close") == 0) bid = BUILTIN_CORE_DL_CLOSE;
            else if (strcmp(fn, "dl_error") == 0) bid = BUILTIN_CORE_DL_ERROR;
            else if (strcmp(fn, "dl_call_int") == 0) bid = BUILTIN_CORE_DL_CALL_INT;
            else if (strcmp(fn, "dl_call_str") == 0) bid = BUILTIN_CORE_DL_CALL_STR;
            else if (strcmp(fn, "dl_call_void") == 0) bid = BUILTIN_CORE_DL_CALL_VOID;
            else if (strcmp(fn, "dl_call_int_sv") == 0) bid = BUILTIN_CORE_DL_CALL_INT_SV;
            else if (strcmp(fn, "dl_call_str_sv") == 0) bid = BUILTIN_CORE_DL_CALL_STR_SV;
            else if (strcmp(fn, "dl_call_void_sv") == 0) bid = BUILTIN_CORE_DL_CALL_VOID_SV;
            /* CStruct */
            else if (strcmp(fn, "cstruct_new") == 0) bid = BUILTIN_CORE_CSTRUCT_NEW;
            else if (strcmp(fn, "cstruct_ptr") == 0) bid = BUILTIN_CORE_CSTRUCT_PTR;
            else if (strcmp(fn, "cstruct_set_int") == 0) bid = BUILTIN_CORE_CSTRUCT_SET_INT;
            else if (strcmp(fn, "cstruct_get_int") == 0) bid = BUILTIN_CORE_CSTRUCT_GET_INT;
            else if (strcmp(fn, "cstruct_set_string") == 0 || strcmp(fn, "cstruct_set_str") == 0) bid = BUILTIN_CORE_CSTRUCT_SET_STRING;
            else if (strcmp(fn, "cstruct_get_string") == 0 || strcmp(fn, "cstruct_get_str") == 0) bid = BUILTIN_CORE_CSTRUCT_GET_STRING;
            else if (strcmp(fn, "cstruct_set_double") == 0 || strcmp(fn, "cstruct_set_num") == 0) bid = BUILTIN_CORE_CSTRUCT_SET_DOUBLE;
            else if (strcmp(fn, "cstruct_get_double") == 0 || strcmp(fn, "cstruct_get_num") == 0) bid = BUILTIN_CORE_CSTRUCT_GET_DOUBLE;
            /* OOP */
            else if (strcmp(fn, "weaken") == 0) bid = BUILTIN_CORE_WEAKEN;
            else if (strcmp(fn, "isweak") == 0) bid = BUILTIN_CORE_ISWEAK;
            /* Misc */
            else if (strcmp(fn, "wantarray") == 0) bid = BUILTIN_CORE_WANTARRAY;
            else if (strcmp(fn, "wantscalar") == 0) bid = BUILTIN_CORE_WANTSCALAR;
            else if (strcmp(fn, "wanthash") == 0) bid = BUILTIN_CORE_WANTHASH;
            else if (strcmp(fn, "select_fds") == 0) bid = BUILTIN_CORE_SELECT_FDS;
            else if (strcmp(fn, "set_byte") == 0) bid = BUILTIN_CORE_SET_BYTE;
            else if (strcmp(fn, "byte_substr") == 0) bid = BUILTIN_CORE_BYTE_SUBSTR;
            else if (strcmp(fn, "substr_bytes") == 0 && (argc == 2 || argc == 3)) bid = BUILTIN_SUBSTR_BYTES;
            else if (strcmp(fn, "byte_at") == 0 && argc == 2) bid = BUILTIN_BYTE_AT;
            else if (strcmp(fn, "clone") == 0 && argc == 1) bid = BUILTIN_CLONE;
            else if (strcmp(fn, "vec_get") == 0 && argc == 3) bid = BUILTIN_VEC_GET;
            else if (strcmp(fn, "write_fd") == 0 && argc == 2) bid = BUILTIN_CORE_WRITE_FD;
            else if (strcmp(fn, "close_fd") == 0 && argc == 1) bid = BUILTIN_CORE_CLOSE_FD;
            else if (strcmp(fn, "stacktrace") == 0 && argc == 0) bid = BUILTIN_STACKTRACE;
            else if (strcmp(fn, "stacktrace_str") == 0 && argc == 0) bid = BUILTIN_STACKTRACE_STR;
            else if (strcmp(fn, "reserve") == 0 && argc == 2) bid = BUILTIN_RESERVE;
            else if (strcmp(fn, "deref_set") == 0 && argc == 2) bid = BUILTIN_DEREF_SET;
            else if (strcmp(fn, "deref_array") == 0 && argc == 1) bid = BUILTIN_DEREF_ARRAY;
            else if (strcmp(fn, "deref_hash") == 0 && argc == 1) bid = BUILTIN_DEREF_HASH;
            else if (strcmp(fn, "dump") == 0 && (argc == 1 || argc == 2)) bid = BUILTIN_DUMP;
            else if ((strcmp(fn, "dumper") == 0 || strcmp(fn, "dumper_str") == 0) && argc == 1) bid = BUILTIN_DUMPER_STR;
            else if (strcmp(fn, "hex") == 0 && argc == 1) bid = BUILTIN_HEX;
            else if (strcmp(fn, "oct") == 0 && argc == 1) bid = BUILTIN_OCT;

            if (bid == -2) break;
            if (bid >= 0) {
                if (argc > 255) {
                    fprintf(stderr, "VM compile error (%s): too many arguments to '%s' (%d > 255)\n",
                            vm_ce_at((int)ast_int(node, "line")), name ? name : "", argc);
                    ctx->errors++;
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    break;
                }
                for (int i = 0; i < argc; i++) {
                    compile_expr(ctx, ast_arr_get(args, i));
                }
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)bid);
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
        }

        /* math:: builtins */
        if (strncmp(name, "math::", 6) == 0) {
            const char *fn = name + 6;
            int bid = -1;
            if (strcmp(fn, "sqrt") == 0) bid = BUILTIN_MATH_SQRT;
            else if (strcmp(fn, "floor") == 0) bid = BUILTIN_MATH_FLOOR;
            else if (strcmp(fn, "ceil") == 0) bid = BUILTIN_MATH_CEIL;
            else if (strcmp(fn, "pow") == 0) bid = BUILTIN_MATH_POW;
            else if (strcmp(fn, "abs") == 0) bid = BUILTIN_MATH_ABS;
            else if (strcmp(fn, "sin") == 0) bid = BUILTIN_MATH_SIN;
            else if (strcmp(fn, "cos") == 0) bid = BUILTIN_MATH_COS;
            else if (strcmp(fn, "tan") == 0) bid = BUILTIN_MATH_TAN;
            else if (strcmp(fn, "asin") == 0) bid = BUILTIN_MATH_ASIN;
            else if (strcmp(fn, "acos") == 0) bid = BUILTIN_MATH_ACOS;
            else if (strcmp(fn, "atan") == 0) bid = BUILTIN_MATH_ATAN;
            else if (strcmp(fn, "atan2") == 0) bid = BUILTIN_MATH_ATAN2;
            else if (strcmp(fn, "sinh") == 0) bid = BUILTIN_MATH_SINH;
            else if (strcmp(fn, "cosh") == 0) bid = BUILTIN_MATH_COSH;
            else if (strcmp(fn, "tanh") == 0) bid = BUILTIN_MATH_TANH;
            else if (strcmp(fn, "log") == 0) bid = BUILTIN_MATH_LOG;
            else if (strcmp(fn, "log10") == 0) bid = BUILTIN_MATH_LOG10;
            else if (strcmp(fn, "exp") == 0) bid = BUILTIN_MATH_EXP;
            else if (strcmp(fn, "round") == 0) bid = BUILTIN_MATH_ROUND;
            else if (strcmp(fn, "fmod") == 0) bid = BUILTIN_MATH_FMOD;
            else if (strcmp(fn, "fabs") == 0) bid = BUILTIN_MATH_FABS;
            else if (strcmp(fn, "rand") == 0) bid = BUILTIN_MATH_RAND;
            else if (strcmp(fn, "srand") == 0) bid = BUILTIN_MATH_SRAND;
            else if (strcmp(fn, "hypot") == 0) bid = BUILTIN_MATH_HYPOT;
            else if (strcmp(fn, "cbrt") == 0) bid = BUILTIN_MATH_CBRT;
            else if (strcmp(fn, "isnan") == 0) bid = BUILTIN_MATH_ISNAN;
            else if (strcmp(fn, "isinf") == 0) bid = BUILTIN_MATH_ISINF;
            else if (strcmp(fn, "isfinite") == 0) bid = BUILTIN_MATH_ISFINITE;

            if (bid >= 0) {
                for (int i = 0; i < argc; i++) {
                    compile_expr(ctx, ast_arr_get(args, i));
                }
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)bid);
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
        }

        /* c:: builtins */
        if (strncmp(name, "c::", 3) == 0) {
            const char *fn = name + 3;
            int bid = -1;
            if (strcmp(fn, "str_to_ptr") == 0) bid = BUILTIN_C_STR_TO_PTR;
            else if (strcmp(fn, "ptr_to_str") == 0) bid = BUILTIN_C_PTR_TO_STR;
            else if (strcmp(fn, "ptr_to_str_n") == 0) bid = BUILTIN_C_PTR_TO_STR_N;
            else if (strcmp(fn, "alloc") == 0) bid = BUILTIN_C_ALLOC;
            else if (strcmp(fn, "free") == 0) bid = BUILTIN_C_FREE;
            else if (strcmp(fn, "realloc") == 0) bid = BUILTIN_C_REALLOC;
            else if (strcmp(fn, "null") == 0) bid = BUILTIN_C_NULL;
            else if (strcmp(fn, "is_null") == 0) bid = BUILTIN_C_IS_NULL;
            else if (strcmp(fn, "ptr_add") == 0) bid = BUILTIN_C_PTR_ADD;
            else if (strcmp(fn, "read_int8") == 0) bid = BUILTIN_C_READ_INT8;
            else if (strcmp(fn, "read_int16") == 0) bid = BUILTIN_C_READ_INT16;
            else if (strcmp(fn, "read_int32") == 0) bid = BUILTIN_C_READ_INT32;
            else if (strcmp(fn, "read_int64") == 0) bid = BUILTIN_C_READ_INT64;
            else if (strcmp(fn, "read_ptr") == 0) bid = BUILTIN_C_READ_PTR;
            else if (strcmp(fn, "read_float") == 0) bid = BUILTIN_C_READ_FLOAT;
            else if (strcmp(fn, "read_double") == 0) bid = BUILTIN_C_READ_DOUBLE;
            else if (strcmp(fn, "write_int8") == 0) bid = BUILTIN_C_WRITE_INT8;
            else if (strcmp(fn, "write_int16") == 0) bid = BUILTIN_C_WRITE_INT16;
            else if (strcmp(fn, "write_int32") == 0) bid = BUILTIN_C_WRITE_INT32;
            else if (strcmp(fn, "write_int64") == 0) bid = BUILTIN_C_WRITE_INT64;
            else if (strcmp(fn, "write_ptr") == 0) bid = BUILTIN_C_WRITE_PTR;
            else if (strcmp(fn, "write_float") == 0) bid = BUILTIN_C_WRITE_FLOAT;
            else if (strcmp(fn, "write_double") == 0) bid = BUILTIN_C_WRITE_DOUBLE;
            else if (strcmp(fn, "sizeof_int") == 0) bid = BUILTIN_C_SIZEOF_INT;
            else if (strcmp(fn, "sizeof_long") == 0) bid = BUILTIN_C_SIZEOF_LONG;
            else if (strcmp(fn, "sizeof_ptr") == 0) bid = BUILTIN_C_SIZEOF_PTR;
            else if (strcmp(fn, "sizeof_size_t") == 0) bid = BUILTIN_C_SIZEOF_SIZE_T;
            else if (strcmp(fn, "memcpy") == 0) bid = BUILTIN_C_MEMCPY;
            else if (strcmp(fn, "memset") == 0) bid = BUILTIN_C_MEMSET;
            if (bid >= 0) {
                if (argc > 255) {
                    fprintf(stderr, "VM compile error (%s): too many arguments to '%s' (%d > 255)\n",
                            vm_ce_at((int)ast_int(node, "line")), name ? name : "", argc);
                    ctx->errors++;
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    break;
                }
                for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)bid);
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
        }

        /* async:: builtins */
        if (strncmp(name, "async::", 7) == 0) {
            const char *fn = name + 7;
            /* futures over the runtime pool (BUILTIN_ASYNC_OP) */
            int aop = -1;
            if (strcmp(fn, "spawn") == 0 && argc == 1) aop = 8;
            else if (strcmp(fn, "timeout") == 0 && argc == 2) aop = 0;
            else if (strcmp(fn, "sleep") == 0 && argc == 1) aop = 1;
            else if (strcmp(fn, "cancelled") == 0 && argc == 0) aop = 2;
            else if (strcmp(fn, "map") == 0 && (argc == 2 || argc == 3)) aop = 3;
            else if (strcmp(fn, "cancel") == 0 && argc == 1) aop = 4;
            else if (strcmp(fn, "is_done") == 0 && argc == 1) aop = 5;
            else if (strcmp(fn, "is_cancelled") == 0 && argc == 1) aop = 6;
            else if (strcmp(fn, "await") == 0 && argc == 1) aop = 7;
            else if (strcmp(fn, "io_wait") == 0 && argc == 3) aop = 9;
            else if (strcmp(fn, "resolve") == 0 && argc == 1) aop = 10;
            else if (strcmp(fn, "pool_init") == 0 && argc <= 1) aop = 11;
            else if (strcmp(fn, "pool_shutdown") == 0 && argc == 0) aop = 12;
            if (aop >= 0) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, aop);
                for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_ASYNC_OP);
                vm_chunk_emit(ctx->chunk, (uint8_t)(argc + 1));
                break;
            }
            const char *rtn = NULL;
            int rta = 0;
            if (strcmp(fn, "all") == 0) { rtn = "strada_future_all"; rta = 1; }
            else if (strcmp(fn, "race") == 0) { rtn = "strada_future_race"; rta = 1; }
            else if (strcmp(fn, "try_get") == 0) { rtn = "strada_future_try_get"; rta = 1; }
            else if (strcmp(fn, "select") == 0) { rtn = "strada_channel_select"; rta = 2; }
            if (rtn && argc <= rta) {
                int gi = vm_generic_builtin_find_min(rtn, argc);
                if (gi >= 0) {
                    for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)(VM_GENERIC_BID_BASE + gi));
                    vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                    break;
                }
            }
            int bid = -1;
            if (strcmp(fn, "channel") == 0) bid = BUILTIN_ASYNC_CHANNEL;
            else if (strcmp(fn, "send") == 0) bid = BUILTIN_ASYNC_SEND;
            else if (strcmp(fn, "recv") == 0) bid = BUILTIN_ASYNC_RECV;
            else if (strcmp(fn, "try_send") == 0) bid = BUILTIN_ASYNC_TRY_SEND;
            else if (strcmp(fn, "try_recv") == 0) bid = BUILTIN_ASYNC_TRY_RECV;
            else if (strcmp(fn, "close") == 0) bid = BUILTIN_ASYNC_CLOSE;
            else if (strcmp(fn, "is_closed") == 0) bid = BUILTIN_ASYNC_IS_CLOSED;
            else if (strcmp(fn, "len") == 0) bid = BUILTIN_ASYNC_LEN;
            else if (strcmp(fn, "mutex") == 0) bid = BUILTIN_ASYNC_MUTEX;
            else if (strcmp(fn, "lock") == 0) bid = BUILTIN_ASYNC_LOCK;
            else if (strcmp(fn, "unlock") == 0) bid = BUILTIN_ASYNC_UNLOCK;
            else if (strcmp(fn, "try_lock") == 0) bid = BUILTIN_ASYNC_TRY_LOCK;
            else if (strcmp(fn, "mutex_destroy") == 0) bid = BUILTIN_ASYNC_MUTEX_DESTROY;
            else if (strcmp(fn, "atomic") == 0) bid = BUILTIN_ASYNC_ATOMIC;
            else if (strcmp(fn, "atomic_load") == 0) bid = BUILTIN_ASYNC_ATOMIC_LOAD;
            else if (strcmp(fn, "atomic_store") == 0) bid = BUILTIN_ASYNC_ATOMIC_STORE;
            else if (strcmp(fn, "atomic_add") == 0) bid = BUILTIN_ASYNC_ATOMIC_ADD;
            else if (strcmp(fn, "atomic_sub") == 0) bid = BUILTIN_ASYNC_ATOMIC_SUB;
            else if (strcmp(fn, "atomic_inc") == 0) bid = BUILTIN_ASYNC_ATOMIC_INC;
            else if (strcmp(fn, "atomic_dec") == 0) bid = BUILTIN_ASYNC_ATOMIC_DEC;
            else if (strcmp(fn, "atomic_cas") == 0) bid = BUILTIN_ASYNC_ATOMIC_CAS;
            if (bid >= 0) {
                for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)bid);
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
        }

        /* thread:: builtins */
        if (strncmp(name, "thread::", 8) == 0) {
            const char *fn = name + 8;
            int bid = -1;
            if (strcmp(fn, "create") == 0) bid = BUILTIN_THREAD_CREATE;
            else if (strcmp(fn, "join") == 0) bid = BUILTIN_THREAD_JOIN;
            else if (strcmp(fn, "detach") == 0) bid = BUILTIN_THREAD_DETACH;
            else if (strcmp(fn, "self") == 0) bid = BUILTIN_THREAD_SELF;
            if (bid < 0) {
                /* mutex_* / cond_* / tls_*: the runtime's strada_<name> via
                 * the generic bridge (which marks a blocking call GC-safe) */
                char tbuf[96];
                snprintf(tbuf, sizeof(tbuf), "strada_%s", fn);
                int tgi = vm_generic_builtin_find_min(tbuf, argc);
                if (tgi >= 0) {
                    for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)(VM_GENERIC_BID_BASE + tgi));
                    vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                    break;
                }
            }
            if (bid >= 0) {
                for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)bid);
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
        }

        /* utf8:: builtins */
        if (strncmp(name, "utf8::", 6) == 0) {
            const char *fn = name + 6;
            if (argc >= 1 && (strcmp(fn, "decode") == 0 ||
                              strcmp(fn, "downgrade") == 0 ||
                              strcmp(fn, "upgrade") == 0)) {
                VMLValueTarget lv = compile_lvalue_prepare(ctx, ast_arr_get(args, 0));
                if (lv.kind != LV_NONE) {
                    compile_lvalue_load(ctx, &lv);
                    for (int i = 1; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                    uint16_t wb_bid = (strcmp(fn, "decode") == 0) ? BUILTIN_UTF8_DECODE_WB
                                    : (strcmp(fn, "downgrade") == 0 ? BUILTIN_UTF8_DOWNGRADE_WB
                                                                    : BUILTIN_UTF8_UPGRADE_WB);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, wb_bid);
                    vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                    int pair_slot = ctx_add_local(ctx, "__u8_p", '$');
                    int val_slot = ctx_add_local(ctx, "__u8_v", '$');
                    emit_reset_store_local(ctx, pair_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)pair_slot);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                    vm_chunk_emit_i64(ctx->chunk, 0);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                    emit_reset_store_local(ctx, val_slot);
                    compile_lvalue_store_slot(ctx, &lv, val_slot, 0);
                    compile_lvalue_finish(ctx, &lv);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)pair_slot);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                    vm_chunk_emit_i64(ctx->chunk, 1);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                    break;
                }
            }
            int bid = -1;
            if (strcmp(fn, "is_utf8") == 0) bid = BUILTIN_UTF8_IS_UTF8;
            else if (strcmp(fn, "nfc") == 0) bid = BUILTIN_UTF8_NFC;
            else if (strcmp(fn, "nfd") == 0) bid = BUILTIN_UTF8_NFD;
            else if (strcmp(fn, "nfkc") == 0) bid = BUILTIN_UTF8_NFKC;
            else if (strcmp(fn, "nfkd") == 0) bid = BUILTIN_UTF8_NFKD;
            else if (strcmp(fn, "valid") == 0) bid = BUILTIN_UTF8_VALID;
            else if (strcmp(fn, "encode") == 0) bid = BUILTIN_UTF8_ENCODE;
            else if (strcmp(fn, "decode") == 0) bid = BUILTIN_UTF8_DECODE;
            else if (strcmp(fn, "downgrade") == 0) bid = BUILTIN_UTF8_DOWNGRADE;
            else if (strcmp(fn, "upgrade") == 0) bid = BUILTIN_UTF8_UPGRADE;
            else if (strcmp(fn, "unicode_to_native") == 0) bid = BUILTIN_UTF8_UNICODE_TO_NATIVE;
            if (bid >= 0) {
                for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)bid);
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
        }

        /* Bare function builtins: sb_*, str_replace, regex_replace, tie/untie/tied */
        if (strcmp(name, "sb_new") == 0) { vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_SB_NEW); vm_chunk_emit(ctx->chunk, 0); break; }
        if (strcmp(name, "sb_new_cap") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_SB_NEW_CAP); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "sb_append") == 0 && argc == 2) { compile_expr(ctx, ast_arr_get(args, 0)); compile_expr(ctx, ast_arr_get(args, 1)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_SB_APPEND); vm_chunk_emit(ctx->chunk, 2); break; }
        if (strcmp(name, "sb_to_string") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_SB_TO_STRING); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "sb_length") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_SB_LENGTH); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "sb_clear") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_SB_CLEAR); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "sb_free") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_SB_FREE); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "str_replace") == 0 && argc == 3) { for (int i = 0; i < 3; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_STR_REPLACE_PLAIN); vm_chunk_emit(ctx->chunk, 3); break; }
        if (strcmp(name, "str_replace_first") == 0 && argc == 3) { for (int i = 0; i < 3; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_STR_REPLACE_FIRST); vm_chunk_emit(ctx->chunk, 3); break; }
        if (strcmp(name, "regex_replace") == 0 && argc == 3) { for (int i = 0; i < 3; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_REGEX_REPLACE); vm_chunk_emit(ctx->chunk, 3); break; }
        if (strcmp(name, "regex_replace_all") == 0 && argc == 3) { for (int i = 0; i < 3; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_REGEX_REPLACE_ALL); vm_chunk_emit(ctx->chunk, 3); break; }
        if (strcmp(name, "die") == 0) { for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_DIE); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if (strcmp(name, "warn") == 0) { for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_WARN); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if (strcmp(name, "named_captures") == 0 && argc == 0) { vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_NAMED_CAPTURES); vm_chunk_emit(ctx->chunk, 0); break; }
        if (strcmp(name, "captures") == 0 && argc == 0) { vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CAPTURES); vm_chunk_emit(ctx->chunk, 0); break; }
        if (strcmp(name, "capture") == 0 && argc < 2 && ast_int(node, "bi_bare") == 1) {
            /* compiled: "too few arguments to 'capture'" at compile time */
            fprintf(stderr, "VM compile error (%s): too few arguments to 'capture': expected 2, got %d\n",
                    vm_ce_at((int)ast_int(node, "line")), argc);
            ctx->errors++;
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }
        if (strcmp(name, "capture") == 0 && argc == 2) { compile_expr(ctx, ast_arr_get(args, 0)); compile_expr(ctx, ast_arr_get(args, 1)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CAPTURE); vm_chunk_emit(ctx->chunk, 2); break; }
        if (strcmp(name, "repeat") == 0 && argc == 2) { compile_expr(ctx, ast_arr_get(args, 0)); compile_expr(ctx, ast_arr_get(args, 1)); vm_chunk_emit(ctx->chunk, OP_STR_REPEAT); break; }
        if (strcmp(name, "slurp") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_SLURP); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "spew") == 0 && argc == 2) { compile_expr(ctx, ast_arr_get(args, 0)); compile_expr(ctx, ast_arr_get(args, 1)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_SPEW); vm_chunk_emit(ctx->chunk, 2); break; }
        if (strcmp(name, "hash_new") == 0 && argc == 0) { vm_chunk_emit(ctx->chunk, OP_NEW_HASH); vm_chunk_emit_u32(ctx->chunk, 4); break; }
        if ((strcmp(name, "core::poll") == 0 || strcmp(name, "sys::poll") == 0) && argc == 2
            && VM_CALL_USERFN(ctx, name) < 0) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_POLL);
            vm_chunk_emit(ctx->chunk, 2);
            break;
        }
        /* core::coro_*: green tasks on the runtime's coroutines; a task's
         * VM code runs in its own worker VM (vm_exported_closure_call) */
        {
            const char *cn0 = name;
            if (strncmp(cn0, "core::", 6) == 0) cn0 += 6;
            else if (strncmp(cn0, "sys::", 5) == 0) cn0 += 5;
            else cn0 = NULL;
            int cop = -1;
            if (cn0 && strncmp(cn0, "coro_", 5) == 0 && VM_CALL_USERFN(ctx, name) < 0) {
                const char *cs = cn0 + 5;
                if (strcmp(cs, "create") == 0) cop = 0;
                else if (strcmp(cs, "resume") == 0) cop = 1;
                else if (strcmp(cs, "yield_io") == 0) cop = 2;
                else if (strcmp(cs, "state") == 0) cop = 3;
                else if (strcmp(cs, "wait_fd") == 0) cop = 4;
                else if (strcmp(cs, "wait_mask") == 0) cop = 5;
                else if (strcmp(cs, "wait_timeout") == 0) cop = 6;
                else if (strcmp(cs, "error") == 0) cop = 7;
                else if (strcmp(cs, "result") == 0) cop = 8;
                else if (strcmp(cs, "free") == 0) cop = 9;
            }
            if (cop >= 0) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, cop);
                for (int ci = 0; ci < argc; ci++) compile_expr(ctx, ast_arr_get(args, ci));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORO_OP);
                vm_chunk_emit(ctx->chunk, (uint8_t)(argc + 1));
                break;
            }
        }
        if ((strcmp(name, "core::exception_trace") == 0 || strcmp(name, "sys::exception_trace") == 0) && argc == 0) {
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_EXC_TRACE);
            vm_chunk_emit(ctx->chunk, 0);
            break;
        }
        /* utf8::normalize(s, form) / c::callback(fn, ret, args) /
         * c::callback_free(cb): the runtime functions (a VM closure crosses
         * as an exported closure, so C code can call back into the VM) */
        {
            const char *rn = NULL;
            int ra = 0;
            if (strcmp(name, "utf8::normalize") == 0 && (argc == 1 || argc == 2)) { rn = "strada_utf8_normalize"; ra = 2; }
            else if (strcmp(name, "c::callback") == 0 && argc == 3) { rn = "strada_ffi_callback_new"; ra = 3; }
            else if (strcmp(name, "c::callback_free") == 0 && argc == 1) { rn = "strada_ffi_callback_free"; ra = 1; }
            if (rn) {
                int rgi = vm_generic_builtin_find_min(rn, ra);
                if (rgi >= 0) {
                    for (int ri = 0; ri < argc; ri++) compile_expr(ctx, ast_arr_get(args, ri));
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)(VM_GENERIC_BID_BASE + rgi));
                    vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                    break;
                }
            }
        }
        /* core::gc_* / spew_fh / *_default_capacity */
        {
            const char *cn = name;
            if (strncmp(cn, "core::", 6) == 0) cn += 6;
            else if (strncmp(cn, "sys::", 5) == 0) cn += 5;
            else cn = NULL;
            int gop = -1;
            if (cn) {
                if (strcmp(cn, "gc_collect") == 0) gop = 0;
                else if (strcmp(cn, "gc_enable") == 0) gop = 1;
                else if (strcmp(cn, "gc_disable") == 0) gop = 2;
                else if (strcmp(cn, "gc_threshold") == 0) gop = 3;
                else if (strcmp(cn, "gc_collections") == 0) gop = 4;
                else if (strcmp(cn, "gc_freed") == 0) gop = 5;
            }
            if (gop >= 0) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, gop);
                int ga = 1;
                if (gop == 3 && argc >= 1) { compile_expr(ctx, ast_arr_get(args, 0)); ga = 2; }
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_GC_OP);
                vm_chunk_emit(ctx->chunk, (uint8_t)ga);
                break;
            }
            if (cn && (strcmp(cn, "spew_fh") == 0 || strcmp(cn, "spew_fd") == 0) && argc == 2) {
                compile_expr(ctx, ast_arr_get(args, 0));
                compile_expr(ctx, ast_arr_get(args, 1));
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, strcmp(cn, "spew_fd") == 0 ? 1 : 0);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_SPEW_FH);
                vm_chunk_emit(ctx->chunk, 3);
                break;
            }
            if (cn && (strcmp(cn, "hash_default_capacity") == 0 || strcmp(cn, "array_default_capacity") == 0) && argc <= 1) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, cn[0] == 'h' ? 0 : 1);
                if (argc == 1) compile_expr(ctx, ast_arr_get(args, 0));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_DEFAULT_CAP);
                vm_chunk_emit(ctx->chunk, (uint8_t)(argc + 1));
                break;
            }
        }
        /* printf([FH,] FORMAT, LIST): all arguments flattened into one list;
         * the runtime decides whether the first one is a filehandle */
        if (strcmp(name, "printf") == 0 && VM_CALL_USERFN(ctx, name) < 0) {
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, (uint32_t)(argc > 0 ? argc : 1));
            for (int pi = 0; pi < argc; pi++) {
                StradaValue *pa = ast_arr_get(args, pi);
                vm_chunk_emit(ctx->chunk, OP_DUP);
                compile_list_src(ctx, pa);
                vm_chunk_emit(ctx->chunk, vm_array_flatten_kind(ctx, pa) != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
            }
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_PRINTF);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        /* free(\$x) / core::free / core::release: the variable becomes undef
         * (memory is the VM GC's business); any other argument: no-op */
        if ((strcmp(name, "free") == 0 || strcmp(name, "core::free") == 0 || strcmp(name, "core::release") == 0
             || strcmp(name, "sys::free") == 0 || strcmp(name, "sys::release") == 0) && argc == 1
            && VM_CALL_USERFN(ctx, name) < 0) {
            StradaValue *fa = ast_deref(ast_arr_get(args, 0));
            StradaValue *ftgt = (fa && !STRADA_IS_TAGGED_INT(fa) && (int)ast_int(fa, "type") == NI_REF) ? ast_get(fa, "target") : NULL;
            if (ftgt && (int)ast_int(ftgt, "type") == NI_VARIABLE && ast_str(ftgt, "sigil")[0] == '$') {
                VMLValueTarget flv = compile_lvalue_prepare(ctx, ftgt);
                if (flv.kind != LV_NONE) {
                    int fslot = ctx_add_local(ctx, "__free_v", '$');
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    emit_reset_store_local(ctx, fslot);
                    compile_lvalue_store_slot(ctx, &flv, fslot, 0);
                    compile_lvalue_finish(ctx, &flv);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    break;
                }
            }
            /* release($sref): the referenced variable becomes undef (a
             * non-reference is left alone) */
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_SREF_ONLY);
            vm_chunk_emit(ctx->chunk, 1);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            vm_chunk_emit(ctx->chunk, OP_STORE_SREF);
            vm_chunk_emit(ctx->chunk, OP_POP);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }
        if ((strcmp(name, "core::getaddrinfo") == 0 || strcmp(name, "sys::getaddrinfo") == 0) && (argc == 1 || argc == 2)) {
            int gai = vm_generic_builtin_find("strada_getaddrinfo_first", 2);
            if (gai >= 0) {
                compile_expr(ctx, ast_arr_get(args, 0));
                if (argc == 2) compile_expr(ctx, ast_arr_get(args, 1));
                else vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)(VM_GENERIC_BID_BASE + gai));
                vm_chunk_emit(ctx->chunk, 2);
                break;
            }
        }
        /* Legacy bare builtins (as in the compiled backend) */
        if ((strcmp(name, "hash_get") == 0 || strcmp(name, "core::hash_get") == 0) && argc == 2) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            vm_chunk_emit(ctx->chunk, OP_HASH_GET);
            break;
        }
        if ((strcmp(name, "hash_set") == 0 || strcmp(name, "core::hash_set") == 0) && argc == 3) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            compile_expr(ctx, ast_arr_get(args, 2));
            vm_chunk_emit(ctx->chunk, OP_HASH_SET);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }
        if (strcmp(name, "readline") == 0 && argc <= 2) {
            if (argc == 0) {
                /* readline() reads STDIN, like <STDIN> */
                const char *gkey = resolve_global_var_key(ctx, "STDIN");
                if (gkey) {
                    size_t key_idx = vm_chunk_add_str_const(ctx->chunk, gkey);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
                } else {
                    emit_push_int(ctx->chunk, 0);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_STD_HANDLE);
                    vm_chunk_emit(ctx->chunk, 1);
                }
            } else {
                compile_expr(ctx, ast_arr_get(args, 0));
            }
            if (argc == 2) compile_expr(ctx, ast_arr_get(args, 1));   /* byte limit */
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_READLINE);
            vm_chunk_emit(ctx->chunk, (uint8_t)(argc == 2 ? 2 : 1));
            break;
        }
        if ((strcmp(name, "set_package") == 0 || strcmp(name, "core::set_package") == 0) && argc == 1) {
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_SET_PACKAGE);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        if (strcmp(name, "inherit") == 0 && argc == 1) {
            /* inherit(PARENT): the package set by set_package() inherits */
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_INHERIT);
            vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        if (strcmp(name, "inherit") == 0 && argc == 2) { compile_expr(ctx, ast_arr_get(args, 0)); compile_expr(ctx, ast_arr_get(args, 1)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_INHERIT); vm_chunk_emit(ctx->chunk, 2); break; }
        if (strcmp(name, "blessed") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_BLESSED); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "refcount") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_REFCOUNT); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "typeof") == 0 && argc == 1) {
            int ty_container = vm_node_is_container(ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_TYPEOF); vm_chunk_emit(ctx->chunk, 1);
            if (!ty_container) {
                vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_TYPEOF_TO_REF); vm_chunk_emit(ctx->chunk, 1);
            }
            break;
        }
        if (strcmp(name, "refto") == 0 && argc == 1) { compile_live_scalar_ref(ctx, ast_arr_get(args, 0)); break; }
        if (strcmp(name, "sys::pass_captures") == 0 || strcmp(name, "core::pass_captures") == 0) { vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_PASS_CAPTURES); vm_chunk_emit(ctx->chunk, 0); break; }
        if ((strcmp(name, "sys::refaddr") == 0 || strcmp(name, "core::refaddr") == 0) && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_REFADDR); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "reftype") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_REFTYPE); vm_chunk_emit(ctx->chunk, 1); break; }
        if ((strcmp(name, "deref") == 0 || strcmp(name, "derefto") == 0) && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_DEREF); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "is_ref") == 0 && argc == 1) {
            /* is_ref(@a) / is_ref(%h) / is_ref(@{$r}): an array or hash
             * value is not a reference (compiled backend); the VM holds
             * both as the same container object, so decide statically. */
            StradaValue *ra = ast_deref(ast_arr_get(args, 0));
            int rat = (ra && !STRADA_IS_TAGGED_INT(ra)) ? (int)ast_int(ra, "type") : 0;
            const char *ras = (rat == NI_VARIABLE || rat == NI_DEREF_SCALAR) ? ast_str(ra, "sigil") : NULL;
            if (ras && (ras[0] == '@' || ras[0] == '%')) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 0);
                break;
            }
        }
        if (strcmp(name, "is_ref") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_IS_REF); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "is_refto") == 0 && (argc == 1 || argc == 2)) { for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_IS_REFTO); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if ((strcmp(name, "dumper_str") == 0 || strcmp(name, "dumper") == 0) && argc == 1) {
            /* a scalar holding an array/hash is a reference (compiled prints \[ ) */
            int dc = vm_node_is_container(ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, dc ? BUILTIN_DUMPER_STR : BUILTIN_DUMPER_STR_R); vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        if (strcmp(name, "nsort") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_NSORT); vm_chunk_emit(ctx->chunk, 1); break; }
        if ((strcmp(name, "cast_int") == 0 || strcmp(name, "int") == 0) && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_CAST_INT); break; }
        if (strcmp(name, "num") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_CAST_NUM); break; }
        if (strcmp(name, "cast_num") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_CAST_NUM); break; }
        if (strcmp(name, "cast_str") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CAST_STR); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "byte_index") == 0 && (argc == 2 || argc == 3)) { for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_BYTE_INDEX); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if (strcmp(name, "substr_bytes") == 0 && (argc == 2 || argc == 3)) { for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_SUBSTR_BYTES); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if (strcmp(name, "byte_substr") == 0 && (argc == 2 || argc == 3)) { for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_BYTE_SUBSTR); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if (strcmp(name, "byte_at") == 0 && argc == 2) { for (int i = 0; i < 2; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_BYTE_AT); vm_chunk_emit(ctx->chunk, 2); break; }
        if (strcmp(name, "clone") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CLONE); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "deref_set") == 0 && argc == 2) { compile_expr(ctx, ast_arr_get(args, 0)); compile_expr(ctx, ast_arr_get(args, 1)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_DEREF_SET); vm_chunk_emit(ctx->chunk, 2); break; }
        if (strcmp(name, "deref_array") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_DEREF_ARRAY); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "deref_hash") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_DEREF_HASH); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "dump") == 0 && (argc == 1 || argc == 2)) {
            int dc = vm_node_is_container(ast_arr_get(args, 0));
            for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, dc ? BUILTIN_DUMP : BUILTIN_DUMP_R); vm_chunk_emit(ctx->chunk, (uint8_t)argc);
            break;
        }
        if (strcmp(name, "reserve") == 0 && argc == 2) { compile_expr(ctx, ast_arr_get(args, 0)); compile_expr(ctx, ast_arr_get(args, 1)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_RESERVE); vm_chunk_emit(ctx->chunk, 2); break; }
        if (strcmp(name, "unlink") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_UNLINK); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "exit") == 0 && argc <= 1) { for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_EXIT); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if (strcmp(name, "getpid") == 0 && argc == 0) { vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_GETPID); vm_chunk_emit(ctx->chunk, 0); break; }
        if (strcmp(name, "write_fd") == 0 && argc == 2) { compile_expr(ctx, ast_arr_get(args, 0)); compile_expr(ctx, ast_arr_get(args, 1)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_WRITE_FD); vm_chunk_emit(ctx->chunk, 2); break; }
        if (strcmp(name, "close_fd") == 0 && argc == 1) { compile_expr(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_CLOSE_FD); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "stacktrace") == 0 && argc == 0) { vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_STACKTRACE); vm_chunk_emit(ctx->chunk, 0); break; }
        if (strcmp(name, "stacktrace_str") == 0 && argc == 0) { vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_STACKTRACE_STR); vm_chunk_emit(ctx->chunk, 0); break; }
        if (strcmp(name, "stack_trace") == 0 && argc == 0) { vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_STACK_TRACE); vm_chunk_emit(ctx->chunk, 0); break; }
        if (strcmp(name, "caller") == 0 && (argc == 0 || argc == 1)) { for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_CALLER); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if (strcmp(name, "tie") == 0 && argc >= 2) { compile_tie_target(ctx, ast_arr_get(args, 0)); for (int i = 1; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_TIE); vm_chunk_emit(ctx->chunk, (uint8_t)argc); break; }
        if (strcmp(name, "untie") == 0 && argc == 1) { compile_tie_target(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_UNTIE); vm_chunk_emit(ctx->chunk, 1); break; }
        if (strcmp(name, "tied") == 0 && argc == 1) { compile_tie_target(ctx, ast_arr_get(args, 0)); vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_TIED); vm_chunk_emit(ctx->chunk, 1); break; }

        /* Function-form isa()/can() — same opcodes as the method forms */
        if ((strcmp(name, "isa") == 0 || strcmp(name, "UNIVERSAL::isa") == 0) && argc == 2) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            vm_chunk_emit(ctx->chunk, OP_ISA);
            break;
        }
        if ((strcmp(name, "can") == 0 || strcmp(name, "UNIVERSAL::can") == 0) && argc == 2) {
            compile_expr(ctx, ast_arr_get(args, 0));
            compile_expr(ctx, ast_arr_get(args, 1));
            vm_emit_dyn_caller(ctx);
            vm_chunk_emit(ctx->chunk, OP_CAN);
            break;
        }

        /* Generic runtime-bridged builtins: any sys::/math:: name not handled
         * by a dedicated opcode above falls through to the harvested table
         * (vm_generic_builtins.inc) and calls the Strada runtime directly.
         * Same precedence as the compiler: builtin namespaces win over user
         * functions. Arity must match the runtime prototype exactly. */
        /* Bare runtime function names (strada_new_undef(), ...) that older
         * programs call directly: the compiled backend emits a C call. */
        if (strncmp(name, "strada_", 7) == 0 && VM_CALL_USERFN(ctx, name) < 0) {
            int bidx = vm_generic_builtin_find(name, argc);
            if (bidx >= 0) {
                for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)(VM_GENERIC_BID_BASE + bidx));
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
        }
        if (strchr(name, ':')) {
            char gbuf[256];
            const char *gname = name;
            if (strncmp(name, "core::", 6) == 0) {
                snprintf(gbuf, sizeof(gbuf), "sys::%s", name + 6);
                gname = gbuf;
            }
            int gidx = vm_generic_builtin_find(gname, argc);
            if (gidx < 0 && strncmp(gname, "sys::", 5) == 0) {
                /* sys::NAME -> the runtime's strada_NAME (uniform prototype) */
                char rbuf[256];
                snprintf(rbuf, sizeof(rbuf), "strada_%s", gname + 5);
                gidx = vm_generic_builtin_find_min(rbuf, argc);
                if (gidx < 0) gidx = vm_generic_builtin_find_min(gname, argc);
            }
            if (gidx < 0 && argc == 0 && strcmp(gname, "sys::srandom") == 0) {
                gidx = vm_generic_builtin_find("sys::srandom", 1);
                if (gidx >= 0) {
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)(VM_GENERIC_BID_BASE + gidx));
                    vm_chunk_emit(ctx->chunk, 1);
                    break;
                }
            }
            if (gidx >= 0) {
                for (int i = 0; i < argc; i++) {
                    compile_expr(ctx, ast_arr_get(args, i));
                }
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)(VM_GENERIC_BID_BASE + gidx));
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
        }

        if (argc == 0) {
            int64_t eval = 0;
            if (lookup_enum_for_ctx(ctx, name, &eval)) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, eval);
                break;
            }
        }

        /* User function call */
        char normalized[256];
        int fidx = -1;
        normalized[0] = '\0';
        if (!bare_bi) fidx = resolve_func_idx_for_ctx(ctx, name, normalized, sizeof(normalized));
        /* A::B::f for a module that declares `package A_B;` */
        if (!bare_bi && fidx < 0 && name && strstr(name, "::")) fidx = resolve_vm_func_idx(ctx, name);
#undef VM_CALL_USERFN
        if (fidx < 0) {
            /* Check for native (import_lib) functions */
            VMNativeEntry *native = vm_find_native(ctx->prog, name);
            if (!native && normalized[0]) {
                native = vm_find_native(ctx->prog, normalized);
            }
            if (native) {
                if (argc > 255) {
                    fprintf(stderr, "VM compile error (%s): too many arguments to native '%s' (%d > 255)\n",
                            vm_ce_at((int)ast_int(node, "line")), name ? name : "", argc);
                    ctx->errors++;
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    break;
                }
                /* Emit native call */
                int native_idx = (int)(native - ctx->prog->natives);
                for (int i = 0; i < argc; i++) {
                    compile_expr(ctx, ast_arr_get(args, i));
                }
                emit_call_context(ctx, expr_call_ctx);
                vm_chunk_emit(ctx->chunk, OP_CALL_NATIVE);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)native_idx);
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                break;
            }
            /* Pkg::new(k => v, ...) on a package without a constructor: a
             * hash of the pairs blessed into Pkg (compiled: inline hash
             * construction / strada_generic_new) */
            {
                size_t nl = name ? strlen(name) : 0;
                if (nl > 5 && strcmp(name + nl - 5, "::new") == 0) {
                    char gpkg[256];
                    size_t pl = nl - 5;
                    if (pl < sizeof(gpkg)) {
                        memcpy(gpkg, name, pl);
                        gpkg[pl] = 0;
                        /* an odd count of plain arguments can't be name => value
                         * pairs: compiled reports the call (an inherited
                         * constructor is not found through Pkg::new, as in Perl) */
                        int gn_flat = 0;
                        for (int gi = 0; gi < argc; gi++) {
                            StradaValue *ga = ast_deref(ast_arr_get(args, gi));
                            if (!ga || (int)ast_int(ga, "type") == NI_SPREAD || vm_array_flatten_kind(ctx, ga) >= 1) { gn_flat = 1; break; }
                        }
                        if (!gn_flat && (argc % 2) == 1) {
                            fprintf(stderr, "VM compile error (%s): undefined function '%s' (%s has no constructor; Pkg::new without one takes name => value pairs)\n",
                                    vm_ce_at((int)ast_int(node, "line")), name, gpkg);
                            ctx->errors++;
                        } else if (g_vm_check_calls && !vm_package_known(ctx->prog, gpkg)) {
                            fprintf(stderr, "VM compile error (%s): undefined function '%s'\n",
                                    vm_ce_at((int)ast_int(node, "line")), name);
                            ctx->errors++;
                        }
                        compile_flat_arg_list(ctx, args, argc);
                        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                        vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_SHALLOW_COPY);
                        vm_chunk_emit(ctx->chunk, 1);
                        size_t pidx = vm_chunk_add_str_const(ctx->chunk, gpkg);
                        vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)pidx);
                        vm_chunk_emit(ctx->chunk, OP_HASH_BLESS);
                        if (g_prog_dtor) vm_chunk_emit(ctx->chunk, OP_DZ_FRESH);   /* the copy was made right here */
                        break;
                    }
                }
            }
            int64_t cbv;
            if (argc == 0 && name && vm_const_builtin(name, &cbv)) {     /* core::B9600() ... */
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, cbv);
                break;
            }
            if (g_vm_check_calls && name && name[0]) {
                /* a whole program: compiled code reports the call too */
                fprintf(stderr, "VM compile error (%s): undefined function '%s'\n",
                        vm_ce_at((int)ast_int(node, "line")), name);
                ctx->errors++;
            }
            char umsg[320];
            snprintf(umsg, sizeof(umsg), "Undefined function: %s", name ? name : "");
            for (int i = 0; i < argc; i++) {
                compile_expr(ctx, ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_POP);
            }
            size_t midx = vm_chunk_add_str_const(ctx->chunk, umsg);
            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)midx);
            vm_chunk_emit(ctx->chunk, OP_THROW);
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }

        if (try_inline_ctor(ctx, fidx, args, argc)) break;
        /* (looked up each time: a closure among the arguments adds a function,
         * which can move the table) */
#define callee (&ctx->prog->funcs[fidx])
        vm_ucall_args_mark(ctx, node);   /* arguments that are calls: list context */
        if (callee->is_async) {
            /* calling an async func returns a future: the call runs on the
             * runtime pool (BUILTIN_ASYNC_OP 8: closure + argument list) */
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 8);
            vm_chunk_emit(ctx->chunk, OP_MAKE_CLOSURE);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)fidx);
            vm_chunk_emit(ctx->chunk, 0);
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, (uint32_t)(argc > 0 ? argc : 1));
            for (int i = 0; i < argc; i++) {
                StradaValue *arg = ast_deref(ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_DUP);
                if (arg && (int)ast_int(arg, "type") == NI_SPREAD) {
                    compile_list_src(ctx, ast_get(arg, "target"));
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                } else {
                    compile_expr(ctx, arg);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
                }
            }
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_ASYNC_OP);
            vm_chunk_emit(ctx->chunk, 3);
            break;
        }
        /* more than 255 arguments: the u8 argc operand can't hold them, the
         * spread form passes an array */
        int need_spread = (argc > 255);
        for (int i = 0; i < argc; i++) {
            StradaValue *arg = ast_deref(ast_arr_get(args, i));
            int atype = arg ? (int)ast_int(arg, "type") : 0;
            if (atype == NI_SPREAD) {
                need_spread = 1;
                break;
            }
            if (callee->has_variadic && i >= callee->fixed_param_count &&
                vm_array_flatten_kind(ctx, arg) >= 1) {
                need_spread = 1;
                break;
            }
        }
        /* Perl argument passing: an argument that fills scalar parameters
         * may be a list; the arguments are then packed flat, checked
         * against the parameters and handed out (OP_CALL_SPREAD). */
        int flat_zone = callee->has_variadic ? callee->fixed_param_count : argc;
        int args_flat = 0;
        if (callee->arity_known) {
            for (int i = 0; i < argc && i < flat_zone; i++) {
                if (vm_arg_list_cap(ctx, ast_arr_get(args, i)) != 0) { args_flat = 1; need_spread = 1; break; }
            }
        }

        /* When the only possible lists are results of calls, the arguments
         * go on the stack as for any call, and only if one of them did come
         * back as a list (a bit in a hidden local, vm_method_dyn_args) are
         * they packed. */
        if (args_flat && !callee->has_variadic && argc <= 60 &&
            argc >= callee->required_param_count && argc <= callee->fixed_param_count) {
            int direct = 1;
            for (int i = 0; i < argc && direct; i++) {
                StradaValue *arg = ast_deref(ast_arr_get(args, i));
                int cap = vm_arg_list_cap(ctx, arg);
                if (cap == 1) direct = 0;
                else if (cap == 2 && (int)ast_int(arg, "type") != NI_TERNARY &&
                         (vm_ucall_kind(ctx, arg) != 1 ||
                          (ast_int(arg, "uc_ctx") != 0 && ast_int(arg, "rla_slot") == 0))) direct = 0;
            }
            if (direct) {
                for (int i = 0; i < argc; i++) {
                    StradaValue *arg = ast_deref(ast_arr_get(args, i));
                    if (vm_arg_list_cap(ctx, arg) == 2) strada_hash_set(arg->value.hv, "uc_arg", STRADA_MAKE_TAGGED_INT(0));
                }
                int mslot = vm_method_dyn_args(ctx, args, 0, argc);
                for (int i = 0; i < argc; i++) compile_expr(ctx, ast_arr_get(args, i));
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)mslot);
                vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                size_t packed = emit_patch_u16(ctx);
                emit_call_context(ctx, expr_call_ctx);
                vm_chunk_emit(ctx->chunk, OP_CALL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)fidx);
                vm_chunk_emit(ctx->chunk, (uint8_t)argc);
                vm_chunk_emit(ctx->chunk, OP_JMP);
                size_t done = emit_patch_u16(ctx);
                patch_u16(ctx, packed, (uint16_t)ctx->chunk->code_len);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)mslot);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARGS_PACK);
                vm_chunk_emit(ctx->chunk, (uint8_t)(argc + 1));
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, fidx);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 0);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARGS_FIT);
                vm_chunk_emit(ctx->chunk, 3);
                emit_call_context(ctx, expr_call_ctx);
                vm_chunk_emit(ctx->chunk, OP_CALL_SPREAD);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)fidx);
                patch_u16(ctx, done, (uint16_t)ctx->chunk->code_len);
                ctx->ucall_end = ctx->chunk->code_len;
                break;
            }
        }

        if (need_spread) {
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, argc > 0 ? (uint32_t)argc * 2 : 8);
            for (int i = 0; i < argc; i++) {
                StradaValue *arg = ast_deref(ast_arr_get(args, i));
                int atype = arg ? (int)ast_int(arg, "type") : 0;
                vm_chunk_emit(ctx->chunk, OP_DUP);
                if (atype == NI_SPREAD) {
                    compile_list_src(ctx, ast_get(arg, "target"));
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                } else if (callee->has_variadic && i >= callee->fixed_param_count &&
                           vm_array_flatten_kind(ctx, arg) >= 1) {
                    compile_list_src(ctx, arg);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                } else if (args_flat && i < flat_zone && vm_arg_list_cap(ctx, arg) != 0 &&
                           vm_array_flatten_kind(ctx, arg) >= 1) {
                    compile_list_src(ctx, arg);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
                } else {
                    compile_expr(ctx, arg);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
                }
            }
            if (callee->arity_known && argc <= 255) {
                /* a list that does not fit the parameters is an error (Perl) */
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, fidx);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 0);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_ARGS_FIT);
                vm_chunk_emit(ctx->chunk, 3);
            }
            emit_call_context(ctx, expr_call_ctx);
            vm_chunk_emit(ctx->chunk, OP_CALL_SPREAD);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)fidx);
            ctx->ucall_end = ctx->chunk->code_len;
            break;
        }

        if (g_vm_check_calls && callee->arity_known && !callee->has_variadic && argc > callee->fixed_param_count && callee->name) {
            /* compiled Semantic: "too many arguments" (the VM used to drop
             * the extras, so sum(1, 2, 3) into `array @n` returned 0) */
            fprintf(stderr, "VM compile error (%s): too many arguments to '%s': expected %d, got %d\n",
                    vm_ce_at((int)ast_int(node, "line")), callee->name, callee->fixed_param_count, argc);
            ctx->errors++;
        }
        if (g_vm_check_calls && callee->arity_known && argc < callee->required_param_count && !args_flat && callee->name) {
            fprintf(stderr, "VM compile error (line %d): too few arguments to '%s': expected %d, got %d\n",
                    (int)ast_int(node, "line"), callee->name, callee->required_param_count, argc);
            ctx->errors++;
        }
        if (argc > 255) {
            fprintf(stderr, "VM compile error (%s): too many arguments to '%s' (%d > 255)\n",
                    vm_ce_at((int)ast_int(node, "line")), name ? name : "", argc);
            ctx->errors++;
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            break;
        }
        for (int i = 0; i < argc; i++) {
            compile_expr(ctx, ast_arr_get(args, i));
        }

        emit_call_context(ctx, expr_call_ctx);
        vm_chunk_emit(ctx->chunk, OP_CALL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)fidx);
        vm_chunk_emit(ctx->chunk, (uint8_t)argc);
#undef callee
        ctx->tail_call_end = ctx->chunk->code_len;
        ctx->ucall_end = ctx->chunk->code_len;
        break;
    }

    case NI_SUPER_CALL: {
        const char *method = ast_str(node, "method");
        const char *def_pkg = (ctx->cur_package && ctx->cur_package[0]) ? ctx->cur_package : "";
        StradaValue *args = ast_get(node, "args");
        int argc = (int)ast_int(node, "arg_count");
        int call_argc = 0;

        if (argc <= 0) {
            int self_slot = ctx_find_local(ctx, "self");
            if (self_slot >= 0) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)self_slot);
            } else {
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            }
            call_argc = 0;
        } else {
            int has_spread = (argc - 1 >= 255) ? 1 : 0;
            for (int i = 1; i < argc && !has_spread; i++) {
                StradaValue *sarg = ast_deref(ast_arr_get(args, i));
                if (sarg && (int)ast_int(sarg, "type") == NI_SPREAD) has_spread = 1;
            }
            int sup_flat = has_spread;
            /* SUPER::m($self, @a): spread when the parent's method takes a list */
            uint64_t sup_mask = 0;
            if (!has_spread && argc - 1 <= 60) {
                for (int i = 1; i < argc; i++) {
                    if (vm_method_arg_spreads(ctx, ast_arr_get(args, i))) sup_mask |= ((uint64_t)1 << (i - 1));
                }
            }
            int sup_dyn = has_spread ? -1 : vm_method_dyn_args(ctx, args, 1, argc);
            if (sup_dyn >= 0) sup_mask |= VM_DYN_MASK_BIT;
            if (sup_mask != 0) has_spread = 1;
            if (has_spread) {
                compile_expr(ctx, ast_arr_get(args, 0));
                if (sup_mask != 0) vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
                vm_chunk_emit_u32(ctx->chunk, argc > 1 ? (uint32_t)(argc - 1) * 2 : 8);
                for (int i = 1; i < argc; i++) {
                    StradaValue *sarg = ast_deref(ast_arr_get(args, i));
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    compile_arg_onto_list(ctx, sarg, sup_flat);
                }
                if (sup_mask != 0) {
                    size_t sm_idx = vm_chunk_add_str_const(ctx->chunk, method);
                    size_t sp_idx = vm_chunk_add_str_const(ctx->chunk, def_pkg);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)sm_idx);
                    vm_emit_spread_mask(ctx, sup_mask, sup_dyn);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)sp_idx);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_METHOD_ARGS_FLAT);
                    vm_chunk_emit(ctx->chunk, 5);
                }
                call_argc = 255;
            } else {
                for (int i = 0; i < argc; i++) {
                    compile_expr(ctx, ast_arr_get(args, i));
                }
                call_argc = argc - 1;
            }
        }

        size_t pkg_idx = vm_chunk_add_str_const(ctx->chunk, def_pkg);
        size_t midx = vm_chunk_add_str_const(ctx->chunk, method);
        emit_call_context(ctx, expr_call_ctx);
        vm_chunk_emit(ctx->chunk, OP_SUPER_CALL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)pkg_idx);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)midx);
        vm_chunk_emit(ctx->chunk, (uint8_t)call_argc);
        break;
    }

    case NI_ASSIGN: {
        StradaValue *target = ast_get(node, "target");
        if (vm_progname_assign(ctx, node)) break;
        vm_assign_array_call_count(ctx, node);
        StradaValue *value = ast_get(node, "value");
        /* $struct->field = VALUE (paren-less field on a C-struct value,
         * which the VM keeps as a hash) */
        {
            StradaValue *fa_t = ast_deref(ast_get(node, "target"));
            const char *fa_op = ast_str(node, "op");
            int fa_cop = (fa_op && strcmp(fa_op, "=") != 0) ? compound_op_to_opcode(fa_op) : -1;
            if (fa_t && !STRADA_IS_TAGGED_INT(fa_t) && (int)ast_int(fa_t, "type") == NI_FIELD_ACCESS &&
                fa_op && (strcmp(fa_op, "=") == 0 || fa_cop >= 0)) {
                const char *ffield = ast_str(fa_t, "field");
                size_t fk = vm_chunk_add_str_const(ctx->chunk, ffield ? ffield : "");
                int fv_slot = ctx_add_local(ctx, "__fa_v", '$');
                int fo_slot = ctx_add_local(ctx, "__fa_o", '$');
                compile_expr(ctx, ast_get(fa_t, "object"));
                emit_reset_store_local(ctx, fo_slot);
                if (fa_cop >= 0) {
                    /* $s->f OP= v: read, combine, store */
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)fo_slot);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)fk);
                    vm_chunk_emit(ctx->chunk, OP_HASH_GET);
                    compile_expr(ctx, value);
                    emit_assign_op(ctx, fa_cop);
                } else {
                    compile_expr(ctx, value);
                }
                int fkind = vm_struct_field_kind(ctx, ast_get(fa_t, "object"), ffield);
                if (fkind > 0) {
                    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                    vm_chunk_emit_i64(ctx->chunk, fkind);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_STRUCT_FIELD_STORE);
                    vm_chunk_emit(ctx->chunk, 2);
                }
                emit_reset_store_local(ctx, fv_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)fo_slot);
                vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)fk);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)fv_slot);
                vm_chunk_emit(ctx->chunk, OP_HASH_SET);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)fv_slot);
                break;
            }
        }
        const char *op = ast_str(node, "op");
        target = ast_deref(target);

        int target_type = target ? (int)ast_int(target, "type") : 0;

        /* Lvalue substr: substr(TARGET, OFF[, LEN]) = VALUE */
        if (target_type == NI_CALL && strcmp(op, "=") == 0 && strcmp(ast_str(target, "name"), "substr") == 0) {
            StradaValue *sargs = ast_get(target, "args");
            int sargc = (int)ast_int(target, "arg_count");
            if (sargc == 2 || sargc == 3) {
                compile_substr_replace(ctx, sargs, sargc, value, 0);
                break;
            }
        }

        /* Assignment to array or hash slice (@a[i, j] = ..., @h{k1, k2} = ...) */
        if ((target_type == NI_ARRAY_SLICE || target_type == NI_HASH_SLICE) && strcmp(op, "=") == 0) {
            int is_hash_slice = (target_type == NI_HASH_SLICE);
            StradaValue *slice_src = ast_get(target, "source");
            if (is_hash_slice) {
                /* @h{...} names the hash %h, as in the NI_HASH_SLICE case */
                StradaValue *hs = ast_deref(slice_src);
                if (hs && !STRADA_IS_TAGGED_INT(hs) && hs->type == STRADA_HASH && (int)ast_int(hs, "type") == NI_VARIABLE
                    && ast_str(hs, "sigil") && ast_str(hs, "sigil")[0] == '@')
                    strada_hash_set_take(hs->value.hv, "sigil", strada_new_str("%"));
            }
            StradaValue *items = ast_get(target, "items");
            int count = (int)ast_int(target, "item_count");
            int d = ctx->assign_depth++;
            char rbuf[32], sbuf[32], jbuf[32];
            snprintf(rbuf, sizeof(rbuf), "__asg_sr%d", d);
            snprintf(sbuf, sizeof(sbuf), "__asg_ss%d", d);
            snprintf(jbuf, sizeof(jbuf), "__asg_sj%d", d);
            int rhs_slot = ctx_get_or_add_local(ctx, rbuf, '@');
            int src_slot = ctx_get_or_add_local(ctx, sbuf, '$');
            int j_slot = ctx_get_or_add_local(ctx, jbuf, '$');

            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, 8);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            compile_list_src(ctx, value);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_EXTEND);
            emit_reset_store_local(ctx, rhs_slot);

            compile_expr(ctx, slice_src);
            emit_reset_store_local(ctx, src_slot);

            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 0);
            emit_reset_store_local(ctx, j_slot);

            for (int i = 0; i < count; i++) {
                StradaValue *item = ast_arr_get(items, i);
                int itype = (item && !STRADA_IS_TAGGED_INT(item)) ? (int)ast_int(item, "type") : 0;
                if (!is_hash_slice && itype == NI_RANGE) {
                    char ibuf[32], ebuf[32];
                    snprintf(ibuf, sizeof(ibuf), "__asg_si%d", d);
                    snprintf(ebuf, sizeof(ebuf), "__asg_se%d", d);
                    int idx_slot = ctx_get_or_add_local(ctx, ibuf, '$');
                    int end_slot = ctx_get_or_add_local(ctx, ebuf, '$');

                    compile_expr(ctx, ast_get(item, "start"));
                    emit_reset_store_local(ctx, idx_slot);
                    compile_expr(ctx, ast_get(item, "end"));
                    emit_reset_store_local(ctx, end_slot);

                    size_t loop_top = ctx->chunk->code_len;
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)end_slot);
                    vm_chunk_emit(ctx->chunk, OP_LE);
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                    size_t end_patch = emit_patch_u16(ctx);

                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)rhs_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_SET);

                    vm_chunk_emit(ctx->chunk, OP_INCR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                    vm_chunk_emit_i64(ctx->chunk, 1);
                    vm_chunk_emit(ctx->chunk, OP_ADD);
                    emit_reset_store_local(ctx, idx_slot);
                    vm_chunk_emit(ctx->chunk, OP_JMP);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);

                    patch_u16(ctx, end_patch, (uint16_t)ctx->chunk->code_len);
                } else {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
                    compile_expr(ctx, item);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)rhs_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                    vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                    vm_chunk_emit(ctx->chunk, is_hash_slice ? OP_HASH_SET : OP_ARRAY_SET);

                    vm_chunk_emit(ctx->chunk, OP_INCR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                }
            }

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
            ctx->assign_depth--;
            break;
        }

        /* Assignment to hash element ($h{k} or $hr->{k}) or array element ($a[i] or $ar->[i]) */
        if (target_type == NI_HASH_ACCESS || target_type == NI_DEREF_HASH ||
            target_type == NI_SUBSCRIPT || target_type == NI_DEREF_ARRAY) {
            int is_hash = (target_type == NI_HASH_ACCESS || target_type == NI_DEREF_HASH);
            StradaValue *cont_node = NULL;
            StradaValue *idx_node = NULL;
            if (target_type == NI_HASH_ACCESS) {
                cont_node = ast_get(target, "hash");
                idx_node = ast_get(target, "key");
            } else if (target_type == NI_DEREF_HASH) {
                cont_node = ast_get(target, "ref");
                if (!cont_node) cont_node = ast_get(target, "target");
                idx_node = ast_get(target, "key");
            } else if (target_type == NI_SUBSCRIPT) {
                cont_node = ast_get(target, "array");
                idx_node = ast_get(target, "index");
            } else {
                cont_node = ast_get(target, "ref");
                if (!cont_node) cont_node = ast_get(target, "target");
                idx_node = ast_get(target, "index");
            }

            int d = ctx->assign_depth++;
            char vbuf[32];
            snprintf(vbuf, sizeof(vbuf), "__asg_v%d", d);
            int v_slot = ctx_get_or_add_local(ctx, vbuf, '$');

            if (strcmp(op, "=") == 0) {
                const char *prefix; StradaValue *suffix;
                size_t kidx = 0;
                /* A right side that calls something is evaluated first, into
                 * the hidden local: the call may replace the container, and
                 * the store belongs in the one the variable holds afterwards
                 * (Perl evaluates the right side before the left; compiled
                 * code does the same, gen_assign_pre). */
                int rhs_first = vm_rhs_before_target(cont_node, idx_node, value);
                int key_kind = 2;   /* 0 concat key, 1 constant key, 2 computed */
                if (target_type == NI_HASH_ACCESS && is_concat_key(idx_node, &prefix, &suffix)) key_kind = 0;
                else if (is_hash && try_const_str_key(ctx, idx_node, &kidx)) key_kind = 1;
                int k_slot = -1;
                if (rhs_first) {
                    /* Perl's order: the value, then the container, then
                     * the subscript */
                    compile_expr(ctx, value);
                    emit_reset_store_local(ctx, v_slot);
                }
#define ASG_PUSH_KEY(GEN) do { (void)k_slot; GEN; } while (0)
#define ASG_PUSH_VALUE() do { \
                    if (rhs_first) { \
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); \
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot); \
                    } else { \
                        compile_expr(ctx, value); \
                        vm_chunk_emit(ctx->chunk, OP_DUP); \
                        emit_reset_store_local(ctx, v_slot); \
                    } } while (0)
                if (key_kind == 0) {
                    compile_viv_target_container(ctx, target, cont_node, is_hash);
                    ASG_PUSH_KEY(compile_expr(ctx, suffix));
                    ASG_PUSH_VALUE();
                    size_t pidx = vm_chunk_add_str_const(ctx->chunk, prefix);
                    vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONCAT);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)pidx);
                } else if (key_kind == 1) {
                    compile_viv_target_container(ctx, target, cont_node, is_hash);
                    ASG_PUSH_VALUE();
                    vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONST);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)kidx);
                } else {
                    compile_viv_target_container(ctx, target, cont_node, is_hash);
                    ASG_PUSH_KEY(compile_idx_expr(ctx, idx_node, is_hash));
                    ASG_PUSH_VALUE();
                    vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_SET : OP_ARRAY_SET);
                }
#undef ASG_PUSH_KEY
#undef ASG_PUSH_VALUE
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
            } else if (is_shortcircuit_assign(op)) {
                /* Short-circuit compound assignment on element: evaluate container & key once */
                char cbuf[32], kbuf[32];
                snprintf(cbuf, sizeof(cbuf), "__asg_c%d", d);
                snprintf(kbuf, sizeof(kbuf), "__asg_k%d", d);
                int c_slot = ctx_get_or_add_local(ctx, cbuf, '$');
                int k_slot = ctx_get_or_add_local(ctx, kbuf, '$');

                compile_viv_target_container(ctx, target, cont_node, is_hash);
                emit_reset_store_local(ctx, c_slot);

                compile_idx_expr(ctx, idx_node, is_hash);
                emit_reset_store_local(ctx, k_slot);

                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
                vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_GET : OP_ARRAY_GET);

                vm_chunk_emit(ctx->chunk, OP_DUP);
                if (strcmp(op, "//=") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                } else if (strcmp(op, "||=") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                } else { /* &&= */
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                }
                size_t skip_sc = emit_patch_u16(ctx);
                vm_chunk_emit(ctx->chunk, OP_POP);

                compile_expr(ctx, value);
                emit_reset_store_local(ctx, v_slot);

                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
                vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_SET : OP_ARRAY_SET);

                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
                patch_u16(ctx, skip_sc, (uint16_t)ctx->chunk->code_len);
            } else {
                /* Compound assignment (+=, -=, *=, /=, %=, .=, **=, &=, |=, ^=, <<=, >>=): evaluate container, key/idx, and RHS once */
                char cbuf[32], kbuf[32];
                snprintf(cbuf, sizeof(cbuf), "__asg_c%d", d);
                snprintf(kbuf, sizeof(kbuf), "__asg_k%d", d);
                int c_slot = ctx_get_or_add_local(ctx, cbuf, '$');
                int k_slot = ctx_get_or_add_local(ctx, kbuf, '$');

                compile_viv_target_container(ctx, target, cont_node, is_hash);
                emit_reset_store_local(ctx, c_slot);

                compile_idx_expr(ctx, idx_node, is_hash);
                emit_reset_store_local(ctx, k_slot);

                /* A right side with effects runs before the element is
                 * read (Perl: the target is the element itself, so
                 * `$h{n} += f()` adds to what f left there). The update is
                 * dropped when f removed the element, or moved or refilled
                 * the container's elements (BUILTIN_ELEM_KEEPS; compiled:
                 * strada_av_elem_keeps). Not in a program with tie, where
                 * the element is read first, as before. */
                int late = vm_node_has_effect(value, 0) && !g_vm_uses_tie;
                int in_place = g_void_assign && ast_deref(node) == g_void_assign && strcmp(op, ".=") == 0
                    && !g_vm_uses_tie && !g_prog_has_overloads;
                size_t ap_done = 0, ap_gone = 0;
                g_void_assign = NULL;
                int s_slot = -1, r_slot = -1;
                if (late) {
                    char sbuf[32], rbuf[32];
                    snprintf(sbuf, sizeof(sbuf), "__asg_s%d", d);
                    snprintf(rbuf, sizeof(rbuf), "__asg_r%d", d);
                    s_slot = ctx_get_or_add_local(ctx, sbuf, '$');
                    r_slot = ctx_get_or_add_local(ctx, rbuf, '$');
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_ELEM_STATE);
                    vm_chunk_emit(ctx->chunk, 2);
                    emit_reset_store_local(ctx, s_slot);
                    compile_expr(ctx, value);
                    emit_reset_store_local(ctx, r_slot);
                }
                if (in_place) {
                    if (late) {
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)s_slot);
                        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                        vm_chunk_emit_u16(ctx->chunk, BUILTIN_ELEM_KEEPS);
                        vm_chunk_emit(ctx->chunk, 3);
                        vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                        ap_gone = emit_patch_u16(ctx);
                    } else {
                        char rbuf[32];
                        snprintf(rbuf, sizeof(rbuf), "__asg_r%d", d);
                        r_slot = ctx_get_or_add_local(ctx, rbuf, '$');
                        compile_expr(ctx, value);
                        emit_reset_store_local(ctx, r_slot);
                    }
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_ELEM_APPEND);
                    vm_chunk_emit(ctx->chunk, 3);
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                    ap_done = emit_patch_u16(ctx);
                }

                /* Fetch current element */
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
                vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_GET : OP_ARRAY_GET);

                /* Evaluate RHS once and apply compound op */
                if (late || in_place) {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                } else {
                    compile_expr(ctx, value);
                }
                int cop = compound_op_to_opcode(op);
                if (cop >= 0) emit_assign_op(ctx, vm_bit_cop(cop, 0));

                emit_reset_store_local(ctx, v_slot);

                size_t skip_store = 0;
                if (late && !in_place) {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)s_slot);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_ELEM_KEEPS);
                    vm_chunk_emit(ctx->chunk, 3);
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                    skip_store = emit_patch_u16(ctx);
                }

                /* Store back into container[key/idx] */
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
                vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_SET : OP_ARRAY_SET);
                if (late && !in_place) patch_u16(ctx, skip_store, (uint16_t)ctx->chunk->code_len);
                if (in_place) {
                    patch_u16(ctx, ap_done, (uint16_t)ctx->chunk->code_len);
                    if (late) patch_u16(ctx, ap_gone, (uint16_t)ctx->chunk->code_len);
                }

                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
            }
            ctx->assign_depth--;
            break;
        }

        /* @{EXPR} = LIST / %{EXPR} = LIST / @$r = ... : write through */
        if (target_type == NI_DEREF_SCALAR && strcmp(op, "=") == 0) {
            const char *dsig = ast_str(target, "sigil");
            if (dsig && (dsig[0] == '@' || dsig[0] == '%')) {
                StradaValue *ref_node = ast_get(target, "ref");
                if (!ref_node) ref_node = ast_get(target, "target");
                /* an undef variable or element becomes a reference to a new
                 * container */
                StradaValue *rn = ast_deref(ref_node);
                int rnt = (rn && !STRADA_IS_TAGGED_INT(rn)) ? (int)ast_int(rn, "type") : 0;
                int viv = rnt == NI_HASH_ACCESS || rnt == NI_SUBSCRIPT || rnt == NI_DEREF_ARRAY || rnt == NI_DEREF_HASH ||
                          (rnt == NI_VARIABLE && ast_str(rn, "sigil")[0] == '$');
                if (vm_node_has_effect(value, 0)) {
                    /* the right side runs before the reference is read (Perl) */
                    char lbuf[32];
                    snprintf(lbuf, sizeof(lbuf), "__dc_v%d", ctx->assign_depth++);
                    int l_slot = ctx_get_or_add_local(ctx, lbuf, '$');
                    if (dsig[0] == '@') compile_array_init_expr(ctx, NULL, value, 0);
                    else compile_hash_init_expr(ctx, NULL, value, 0);
                    emit_reset_store_local(ctx, l_slot);
                    if (viv) {
                        compile_viv_container(ctx, ref_node, 1, dsig[0] == '%');
                        vm_chunk_emit(ctx->chunk, dsig[0] == '@' ? OP_CHECK_AV : OP_CHECK_HV);
                    } else compile_expr(ctx, target);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)l_slot);
                    ctx->assign_depth--;
                } else {
                    if (viv) {
                        compile_viv_container(ctx, ref_node, 1, dsig[0] == '%');
                        vm_chunk_emit(ctx->chunk, dsig[0] == '@' ? OP_CHECK_AV : OP_CHECK_HV);
                    } else compile_expr(ctx, target);
                    if (dsig[0] == '@') compile_array_init_expr(ctx, NULL, value, 0);
                    else compile_hash_init_expr(ctx, NULL, value, 0);
                }
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_CONTAINER_REPLACE);
                vm_chunk_emit(ctx->chunk, 2);
                (void)ref_node;
                break;
            }
        }

        /* Assignment to scalar ref dereference ($$r = val, $$r += 5, etc.) */
        if (target_type == NI_DEREF_SCALAR) {
            StradaValue *ref_node = ast_get(target, "ref");
            if (!ref_node) ref_node = ast_get(target, "target");
            int d = ctx->assign_depth++;
            char rbuf[32], vbuf[32];
            snprintf(rbuf, sizeof(rbuf), "__ds_r%d", d);
            snprintf(vbuf, sizeof(vbuf), "__ds_v%d", d);
            int r_slot = ctx_get_or_add_local(ctx, rbuf, '$');
            int v_slot = ctx_get_or_add_local(ctx, vbuf, '$');

            int sr_app = g_void_assign && ast_deref(node) == g_void_assign && strcmp(op, ".=") == 0
                && !g_vm_uses_tie && !g_prog_has_overloads;
            g_void_assign = NULL;
            /* `$$r = E`: E runs before $r is read (Perl) */
            int val_first = strcmp(op, "=") == 0 && vm_node_has_effect(value, 0);
            if (val_first) {
                compile_expr(ctx, value);
                emit_reset_store_local(ctx, v_slot);
            }
            compile_expr(ctx, ref_node);
            emit_reset_store_local(ctx, r_slot);

            if (sr_app) {
                /* the text grows in place; the right side runs before the
                 * target is read (Perl) */
                compile_expr(ctx, value);
                emit_reset_store_local(ctx, v_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_SREF_APPEND);
                vm_chunk_emit(ctx->chunk, 2);
                vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                size_t sr_done = emit_patch_u16(ctx);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                vm_chunk_emit(ctx->chunk, OP_DEREF_SCALAR);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
                vm_chunk_emit(ctx->chunk, OP_CONCAT);
                vm_chunk_emit(ctx->chunk, OP_STORE_SREF);
                vm_chunk_emit(ctx->chunk, OP_POP);
                patch_u16(ctx, sr_done, (uint16_t)ctx->chunk->code_len);
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                ctx->assign_depth--;
                break;
            }
            if (is_shortcircuit_assign(op)) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                vm_chunk_emit(ctx->chunk, OP_DEREF_SCALAR);
                vm_chunk_emit(ctx->chunk, OP_DUP);
                if (strcmp(op, "//=") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                } else if (strcmp(op, "||=") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                } else {
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                }
                size_t skip_sc = emit_patch_u16(ctx);
                vm_chunk_emit(ctx->chunk, OP_POP);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                compile_expr(ctx, value);
                vm_chunk_emit(ctx->chunk, OP_STORE_SREF);
                patch_u16(ctx, skip_sc, (uint16_t)ctx->chunk->code_len);
            } else {
                int cop = compound_op_to_opcode(op);
                if (cop >= 0) {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                    vm_chunk_emit(ctx->chunk, OP_DEREF_SCALAR);
                    compile_expr(ctx, value);
                    emit_assign_op(ctx, vm_bit_cop(cop, 0));
                    emit_reset_store_local(ctx, v_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
                } else {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                    if (val_first) {
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)v_slot);
                    } else {
                        compile_expr(ctx, value);
                    }
                }
                vm_chunk_emit(ctx->chunk, OP_STORE_SREF);
            }
            ctx->assign_depth--;
            break;
        }

        /* Assignment to variable */
        if (target_type == NI_VARIABLE) {
            const char *vname = ast_str(target, "name");
            const char *vsigil = ast_str(target, "sigil");
            int slot = ctx_find_local_sigil(ctx, vname, vsigil[0]);

            if (slot < 0) {
                /* Try capture (including transitive parent captures) */
                int cap = ctx_resolve_capture(ctx, vname, vsigil[0]);
                if (cap >= 0) {
                    int cop = compound_op_to_opcode(op);
                    if (is_shortcircuit_assign(op)) {
                        vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                        vm_chunk_emit(ctx->chunk, OP_DUP);
                        if (strcmp(op, "//=") == 0) {
                            vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
                            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                        } else if (strcmp(op, "||=") == 0) {
                            vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                        } else {
                            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                        }
                        size_t skip_sc = emit_patch_u16(ctx);
                        vm_chunk_emit(ctx->chunk, OP_POP);
                        compile_expr(ctx, value);
                        emit_scalar_type_coerce(ctx, ctx->captures[cap].var_type);
                        vm_chunk_emit(ctx->chunk, OP_DUP);
                        vm_chunk_emit(ctx->chunk, OP_STORE_CAPTURE);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                        patch_u16(ctx, skip_sc, (uint16_t)ctx->chunk->code_len);
                        break;
                    } else if (cop >= 0) {
                        vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                        compile_expr(ctx, value);
                        emit_assign_op(ctx, vm_bit_cop(cop, ctx->captures[cap].var_type == 1));
                    } else if (strcmp(op, "=") == 0 && (vsigil[0] == '@' || vsigil[0] == '%')) {
                        /* a captured container is refilled like any other */
                        vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                        compile_assign_var_rhs(ctx, vsigil[0], value);
                        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                        vm_chunk_emit_u16(ctx->chunk, BUILTIN_TIE_ASSIGN);
                        vm_chunk_emit(ctx->chunk, 2);
                    } else if (strcmp(op, "=") == 0) {
                        compile_assign_var_rhs(ctx, vsigil[0], value);
                    } else {
                        compile_expr(ctx, value);
                    }
                    emit_scalar_type_coerce(ctx, ctx->captures[cap].var_type);
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    vm_chunk_emit(ctx->chunk, OP_STORE_CAPTURE);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                    break;
                }
                /* Try our variable */
                const char *tgs = ast_str(target, "sigil");
                const char *gkey = resolve_global_var_key_sig(ctx, vname, (tgs && tgs[0]) ? tgs[0] : '$');
                if (gkey) {
                    size_t key_idx = vm_chunk_add_str_const(ctx->chunk, gkey);
                    int cop = compound_op_to_opcode(op);
                    if (is_shortcircuit_assign(op)) {
                        vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
                        vm_chunk_emit(ctx->chunk, OP_DUP);
                        if (strcmp(op, "//=") == 0) {
                            vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
                            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                        } else if (strcmp(op, "||=") == 0) {
                            vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                        } else {
                            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                        }
                        size_t skip_sc = emit_patch_u16(ctx);
                        vm_chunk_emit(ctx->chunk, OP_POP);
                        compile_expr(ctx, value);
                        if (vsigil[0] == '$') emit_scalar_type_coerce(ctx, global_scalar_type(gkey));
                        vm_chunk_emit(ctx->chunk, OP_DUP);
                        vm_chunk_emit(ctx->chunk, OP_STORE_GLOBAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
                        patch_u16(ctx, skip_sc, (uint16_t)ctx->chunk->code_len);
                        break;
                    } else if (cop >= 0) {
                        vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
                        compile_expr(ctx, value);
                        emit_assign_op(ctx, vm_bit_cop(cop, vm_bit_typed(ctx, target)));
                    } else if (strcmp(op, "=") == 0 && (vsigil[0] == '@' || vsigil[0] == '%')) {
                        /* refill the global's container (BUILTIN_TIE_ASSIGN
                         * yields the container to store back) */
                        vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
                        compile_assign_var_rhs(ctx, vsigil[0], value);
                        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                        vm_chunk_emit_u16(ctx->chunk, BUILTIN_TIE_ASSIGN);
                        vm_chunk_emit(ctx->chunk, 2);
                    } else if (strcmp(op, "=") == 0 && vsigil[0] == '$' && global_scalar_type(gkey)) {
                        compile_typed_global_rhs(ctx, global_scalar_type(gkey), value);
                    } else if (strcmp(op, "=") == 0) {
                        compile_assign_var_rhs(ctx, vsigil[0], value);
                    } else {
                        compile_expr(ctx, value);
                    }
                    if (cop >= 0 && vsigil[0] == '$') emit_scalar_type_coerce(ctx, global_scalar_type(gkey));
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    vm_chunk_emit(ctx->chunk, OP_STORE_GLOBAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
                    break;
                }
                /* @ARGV = LIST: replace the argument array in place. */
                if (vsigil[0] == '@' && strcmp(vname, "ARGV") == 0 && strcmp(op, "=") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_CORE_ARGV);
                    vm_chunk_emit(ctx->chunk, 0);
                    compile_array_init_expr(ctx, NULL, value, 0);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_CONTAINER_REPLACE);
                    vm_chunk_emit(ctx->chunk, 2);
                    break;
                }
                vm_report_undeclared_var(ctx, target, vsigil, vname);
                compile_expr(ctx, value);
                break;
            }

            if (is_shortcircuit_assign(op)) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                vm_chunk_emit(ctx->chunk, OP_DUP);
                if (strcmp(op, "//=") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_IS_UNDEF);
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                } else if (strcmp(op, "||=") == 0) {
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                } else {
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                }
                size_t skip_sc = emit_patch_u16(ctx);
                vm_chunk_emit(ctx->chunk, OP_POP);
                compile_expr(ctx, value);
                emit_scalar_type_coerce(ctx, ctx->local_types[slot]);
                vm_chunk_emit(ctx->chunk, OP_DUP);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                patch_u16(ctx, skip_sc, (uint16_t)ctx->chunk->code_len);
                break;
            } else if (strcmp(op, ".=") == 0 && ctx->local_types[slot] == 0) {
                /* Optimization: if RHS is a string literal, use OP_APPEND_CONST (no alloc) */
                StradaValue *val_node = ast_deref(value);
                if (val_node && !STRADA_IS_TAGGED_INT(val_node) &&
                    (int)ast_int(val_node, "type") == NI_STR_LITERAL) {
                    size_t slen = 0;
                    const char *sval = ast_str_len(val_node, "value", &slen);
                    size_t si = vm_chunk_add_str_const_len(ctx->chunk, sval, slen);
                    vm_chunk_emit(ctx->chunk, OP_APPEND_CONST);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)si);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                } else {
                    compile_expr(ctx, value);
                    vm_chunk_emit(ctx->chunk, OP_APPEND_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                }
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                break;
            } else {
                int cop = compound_op_to_opcode(op);
                if (strcmp(op, "=") == 0 && (vsigil[0] == '@' || vsigil[0] == '%')) {
                    /* @a = LIST / %h = LIST: a tied target keeps its tie and
                     * gets CLEAR + STORE (BUILTIN_TIE_ASSIGN yields what to
                     * store back: the target itself when tied). */
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                    compile_assign_var_rhs(ctx, vsigil[0], value);
                    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                    vm_chunk_emit_u16(ctx->chunk, BUILTIN_TIE_ASSIGN);
                    vm_chunk_emit(ctx->chunk, 2);
                } else if (strcmp(op, "=") == 0) {
                    if (ctx->local_types[slot] == 1 && strcmp(op, "=") == 0) vm_int_wrap_prep(ctx, value);
                    compile_assign_var_rhs(ctx, vsigil[0], value);
                } else if (cop >= 0) {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                    if (ctx->local_types[slot] == 1 && strcmp(op, "=") == 0) vm_int_wrap_prep(ctx, value);
                    compile_expr(ctx, value);
                    emit_assign_op(ctx, vm_bit_cop(cop, ctx->local_types[slot] == 1));
                } else if (!(strcmp(op, "=") == 0 && ctx->local_types[slot] == 1 && vm_try_char_code(ctx, value))) {
                    if (ctx->local_types[slot] == 1 && strcmp(op, "=") == 0) vm_int_wrap_prep(ctx, value);
                    compile_expr(ctx, value);
                }
            }

            if (ctx->local_types[slot] == 1 && strcmp(op, "=") == 0 && vm_typed_int_arith(ctx, value)) {
                vm_chunk_emit(ctx->chunk, OP_CAST_ASSIGN_INT);
            } else if (ctx->local_types[slot] != 0 &&
                (strcmp(op, "=") != 0 || (infer_expr_scalar_type(value) != ctx->local_types[slot] && !(ctx->local_types[slot] == 1 && vm_bit_root_typed(ctx, value))))) {
                /* += -= *= on an `int` variable wrap at 64 bits (the cast the
                 * arithmetic slow paths look for); with overloads in the
                 * program the plain cast, which turns an object into its number */
                if (ctx->local_types[slot] == 1 && !g_prog_has_overloads
                    && (strcmp(op, "+=") == 0 || strcmp(op, "-=") == 0 || strcmp(op, "*=") == 0))
                    vm_chunk_emit(ctx->chunk, OP_CAST_ASSIGN_INT);
                else
                    emit_scalar_type_coerce(ctx, ctx->local_types[slot]);
            }
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
        } else {
            compile_expr(ctx, value);
        }
        break;
    }

    case NI_INCREMENT: {
        StradaValue *operand = ast_deref(ast_get(node, "operand"));
        int is_pre = (int)ast_int(node, "is_prefix");
        const char *inc_op = ast_str(node, "op");
        int is_inc = (strcmp(inc_op, "++") == 0);
        int otype = (operand && !STRADA_IS_TAGGED_INT(operand)) ? (int)ast_int(operand, "type") : 0;

        StradaValue *cont = NULL, *idx = NULL;
        int is_hash = 0;

        if (otype == NI_VARIABLE) {
            const char *vname = ast_str(operand, "name");
            const char *vsigil = ast_str(operand, "sigil");
            char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
            int slot = ctx_find_local_sigil(ctx, vname, sc);
            if (slot >= 0) {
                if (is_pre) {
                    vm_chunk_emit(ctx->chunk, is_inc ? OP_INCR : OP_DECR);
                    vm_chunk_emit_u16(ctx->chunk, ctx_step_slot(ctx, slot));
                    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                } else {
                    vm_chunk_emit(ctx->chunk, is_inc ? OP_POST_INCR : OP_POST_DECR);
                    vm_chunk_emit_u16(ctx->chunk, ctx_step_slot(ctx, slot));
                }
            } else {
                int cap = ctx_resolve_capture(ctx, vname, sc);
                const char *gkey = (cap < 0) ? resolve_global_var_key_sig(ctx, vname, sc) : NULL;
                if (cap >= 0 || gkey != NULL) {
                    uint8_t load_op = (cap >= 0) ? OP_LOAD_CAPTURE : OP_LOAD_GLOBAL;
                    uint8_t store_op = (cap >= 0) ? OP_STORE_CAPTURE : OP_STORE_GLOBAL;
                    uint16_t target_idx = (cap >= 0) ? (uint16_t)cap : (uint16_t)vm_chunk_add_str_const(ctx->chunk, gkey);
                    if (is_pre) {
                        vm_chunk_emit(ctx->chunk, load_op);
                        vm_chunk_emit_u16(ctx->chunk, target_idx);
                        vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                        vm_chunk_emit_i64(ctx->chunk, is_inc ? 1 : -1);
                        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                        vm_chunk_emit_u16(ctx->chunk, BUILTIN_INCR_VALUE);
                        vm_chunk_emit(ctx->chunk, 2);
                        if (gkey) emit_scalar_type_coerce(ctx, global_scalar_type(gkey));
                        vm_chunk_emit(ctx->chunk, OP_DUP);
                        vm_chunk_emit(ctx->chunk, store_op);
                        vm_chunk_emit_u16(ctx->chunk, target_idx);
                    } else {
                        vm_chunk_emit(ctx->chunk, load_op);
                        vm_chunk_emit_u16(ctx->chunk, target_idx);
                        if (is_inc) emit_post_old(ctx);
                        vm_chunk_emit(ctx->chunk, OP_DUP);
                        vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                        vm_chunk_emit_i64(ctx->chunk, is_inc ? 1 : -1);
                        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                        vm_chunk_emit_u16(ctx->chunk, BUILTIN_INCR_VALUE);
                        vm_chunk_emit(ctx->chunk, 2);
                        if (gkey) emit_scalar_type_coerce(ctx, global_scalar_type(gkey));
                        vm_chunk_emit(ctx->chunk, store_op);
                        vm_chunk_emit_u16(ctx->chunk, target_idx);
                    }
                } else {
                    vm_report_undeclared_var(ctx, operand, vsigil, vname);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                }
            }
        } else if (extract_cont_idx(operand, &is_hash, &cont, &idx)) {
            int d = ctx->assign_depth++;
            char cbuf[32], kbuf[32], obuf[32], nbuf[32];
            snprintf(cbuf, sizeof(cbuf), "__inc_c%d", d);
            snprintf(kbuf, sizeof(kbuf), "__inc_k%d", d);
            snprintf(obuf, sizeof(obuf), "__inc_o%d", d);
            snprintf(nbuf, sizeof(nbuf), "__inc_n%d", d);
            int c_slot = ctx_get_or_add_local(ctx, cbuf, '$');
            int k_slot = ctx_get_or_add_local(ctx, kbuf, '$');
            int o_slot = ctx_get_or_add_local(ctx, obuf, '$');
            int n_slot = ctx_get_or_add_local(ctx, nbuf, '$');

            compile_viv_target_container(ctx, operand, cont, is_hash);
            emit_reset_store_local(ctx, c_slot);

            compile_idx_expr(ctx, idx, is_hash);
            emit_reset_store_local(ctx, k_slot);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
            vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_GET : OP_ARRAY_GET);
            emit_reset_store_local(ctx, o_slot);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)o_slot);
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, is_inc ? 1 : -1);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_INCR_VALUE);
            vm_chunk_emit(ctx->chunk, 2);
            emit_reset_store_local(ctx, n_slot);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)c_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)n_slot);
            vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_SET : OP_ARRAY_SET);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)(is_pre ? n_slot : o_slot));
            if (!is_pre && is_inc) emit_post_old(ctx);
            ctx->assign_depth--;
        } else if (otype == NI_DEREF_SCALAR) {
            StradaValue *ref_node = ast_get(operand, "ref");
            if (!ref_node) ref_node = ast_get(operand, "target");
            int d = ctx->assign_depth++;
            char rbuf[32], obuf[32], nbuf[32];
            snprintf(rbuf, sizeof(rbuf), "__inc_r%d", d);
            snprintf(obuf, sizeof(obuf), "__inc_o%d", d);
            snprintf(nbuf, sizeof(nbuf), "__inc_n%d", d);
            int r_slot = ctx_get_or_add_local(ctx, rbuf, '$');
            int o_slot = ctx_get_or_add_local(ctx, obuf, '$');
            int n_slot = ctx_get_or_add_local(ctx, nbuf, '$');

            compile_expr(ctx, ref_node);
            emit_reset_store_local(ctx, r_slot);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
            vm_chunk_emit(ctx->chunk, OP_DEREF_SCALAR);
            emit_reset_store_local(ctx, o_slot);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)o_slot);
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, is_inc ? 1 : -1);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_INCR_VALUE);
            vm_chunk_emit(ctx->chunk, 2);
            emit_reset_store_local(ctx, n_slot);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)n_slot);
            vm_chunk_emit(ctx->chunk, OP_STORE_SREF);
            vm_chunk_emit(ctx->chunk, OP_POP);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)(is_pre ? n_slot : o_slot));
            if (!is_pre && is_inc) emit_post_old(ctx);
            ctx->assign_depth--;
        } else {
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        }
        break;
    }

    case NI_TR: {
        /* expression form: value = count (or modified copy with /r) */
        compile_tr(ctx, node);
        break;
    }

    case NI_REGEX_SUBST: {
        StradaValue *target = ast_get(node, "target");
        const char *pattern = ast_str(node, "pattern");
        const char *replacement = ast_str(node, "replacement");
        const char *flags = ast_str(node, "flags");
        if (!flags) flags = "";

        size_t pat_len = 0, repl_len = 0;
        const char *pattern_s = ast_str_len(node, "pattern", &pat_len);
        const char *repl_s = ast_str_len(node, "replacement", &repl_len);
        if (strchr(flags, 'e') && compile_regex_subst_e(ctx, node)) break;

        int is_nondestruct = (strchr(flags, 'r') != NULL);
        VMLValueTarget lv = {0};
        if (!is_nondestruct) lv = compile_lvalue_prepare(ctx, target);
        if (is_nondestruct || lv.kind != LV_NONE) {
            if (!is_nondestruct && lv.kind != LV_NONE) {
                compile_lvalue_load(ctx, &lv);
            } else {
                compile_expr(ctx, target);
            }

            if (!compile_rx_dynamic_pattern(ctx, node, pattern_s, pat_len, flags)) {
                size_t pat_idx = add_pattern_const(ctx, pattern_s, pat_len, flags);
                vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)pat_idx);
            }

            /* the replacement interpolates $var / ${var} / $h{k} / $a[i]
             * like the pattern (the compiled backend inserts the value
             * raw too); $1.. stay for the runtime */
            if (!compile_rx_dynamic_pattern(ctx, node, repl_s, repl_len, NULL)) {
                size_t repl_idx = vm_chunk_add_str_const_len(ctx->chunk, repl_s, repl_len);
                vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)repl_idx);
            }

            size_t flags_idx = vm_chunk_add_str_const(ctx->chunk, flags);
            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)flags_idx);

            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_REGEX_SUBST);
            vm_chunk_emit(ctx->chunk, 4);

            int pair_slot = ctx_add_local(ctx, "__rs_p", '$');
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)pair_slot);

            if (is_nondestruct) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)pair_slot);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 0);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
            } else {
                int val_slot = ctx_add_local(ctx, "__rs_v", '$');
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)pair_slot);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 0);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)val_slot);
                compile_lvalue_store_slot(ctx, &lv, val_slot, 0);
                compile_lvalue_finish(ctx, &lv);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)pair_slot);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 1);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
            }
            break;
        }
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        break;
    }

    case NI_MAP: {
        compile_map_expr(ctx, node);
        break;
        /* OLD CODE BELOW — not reached */
        StradaValue *body = ast_get(node, "body");
        StradaValue *array = ast_get(node, "array");

        /* Compile array */
        compile_expr(ctx, array);
        int arr_slot = ctx_add_local(ctx, "__map_arr", '$');
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);

        /* Result array */
        vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
        vm_chunk_emit_u32(ctx->chunk, 8);
        int res_slot = ctx_add_local(ctx, "__map_res", '@');
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);

        /* Loop index */
        vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
        vm_chunk_emit_i64(ctx->chunk, 0);
        int idx_slot = ctx_add_local(ctx, "__map_i", '$');
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);

        /* Ensure $_ exists */
        int underscore_slot = ctx_find_local(ctx, "_");
        if (underscore_slot < 0) underscore_slot = ctx_add_local(ctx, "_", '$');

        /* Loop: while ($i < size(@arr)) */
        size_t loop_top = ctx->chunk->code_len;

        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
        vm_chunk_emit(ctx->chunk, OP_LT);
        vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
        size_t exit_patch = emit_patch_u16(ctx);

        /* $_ = $arr[$i] */
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);

        /* Compile body — result is on stack */
        compile_block(ctx, body);
        /* The block leaves its last expression... but blocks are statements.
         * For map, we need the expression result. The body is typically an EXPR_STMT
         * whose result we need. Actually, map body is a block with statements.
         * We need the result of the last expression. This is tricky.
         * For now, load $_ as fallback — the block may have modified it.
         * Actually, the map body in test is `$_ * 2;` which is an EXPR_STMT that
         * pops the result. We need to capture it before the pop.
         * Solution: compile the last statement's expression directly. */
        /* Re-approach: let's handle map specially by compiling body as expression */
        /* Actually, let's just use the last statement's expr result.
         * We already compiled the block above which popped results.
         * Instead, let's not compile via compile_block — compile the body expression. */
        /* Hmm, this is complex. Let's use a simpler approach: the map block
         * typically has one statement which is an EXPR_STMT. Let's extract and eval it. */

        /* Push result onto result array */
        /* Since the block already compiled and popped, let's re-evaluate the expression.
         * Actually, let me fix this: don't compile the block, compile the expression. */

        /* Well, compile_block already ran. The result was popped.
         * For a quick fix: load $_ (which the block may have used) */
        /* This won't give correct results. Let me restructure. */

        /* Result: the last value computed is in $_ context or last expr.
         * Let's just push onto result. The result of the block EXPR_STMT was
         * popped by compile_stmt. We need to handle this differently. */

        /* Actually the simplest approach: for map/grep, extract the body expression
         * and compile it as an expression, not a block. */
        /* We compiled the block above already, oops. Let's just re-run the expression. */
        /* Get the last statement's expression */
        StradaValue *stmts = ast_get(body, "statements");
        int stmt_count = (int)ast_int(body, "statement_count");
        if (stmt_count > 0) {
            StradaValue *last_stmt = ast_arr_get(stmts, stmt_count - 1);
            last_stmt = ast_deref(last_stmt);
            if (last_stmt && !STRADA_IS_TAGGED_INT(last_stmt) &&
                (int)ast_int(last_stmt, "type") == NI_EXPR_STMT) {
                /* This was already compiled and popped. Re-compile the expression
                 * for the push. This means the side effect runs twice for the last iteration. */
                /* Actually, the bytecode already compiled the whole block. The issue is
                 * compile_stmt(EXPR_STMT) does compile_expr + POP.
                 * For map, we need to NOT pop the last expression.
                 *
                 * Better approach: undo the block compilation above and redo properly.
                 * But we can't undo. So let's just compile the expression again. */
                compile_expr(ctx, ast_get(last_stmt, "expr"));
            } else {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
            }
        } else {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
        }

        /* Wait — we compiled the block above which ran all statements including POP.
         * The re-compilation of the expression will produce the right value but
         * with double side-effects. For map body `$_ * 2`, this is fine since it's
         * a pure expression. */

        /* Actually let's fix this properly: DON'T compile the block above.
         * Instead, compile the expression directly. We need to revert the block. */
        /* Since we can't easily revert bytecode, let me restructure this whole case. */

        /* HACK: The block was compiled but its results were popped. Recompile just
         * the last expression for the push. This works for pure expressions. */

        /* Push onto result */
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);
        /* swap: we have [val, arr] but need [arr, val] for ARRAY_PUSH */
        /* Actually ARRAY_PUSH pops val then arr */
        /* Stack: [expr_result, result_arr] — but we loaded result_arr on top */
        /* Let me fix: push result first, then the value */

        /* REDO THIS SECTION PROPERLY */
        /* At this point: the block compiled and popped its results.
         * We just re-compiled the expression, so stack has: [expr_value]
         * Now push result array and swap for ARRAY_PUSH which expects [arr, val] → pop val, pop arr */
        /* ARRAY_PUSH: pops value, then array */
        /* Remove the LOAD_LOCAL we just emitted above (the result_arr load) */
        /* Actually I realize the above is wrong — let me just redo the map section cleanly. */

        /* Let me cheat: just truncate back and redo. */
        break; /* We'll handle map differently below */
    }

    case NI_ARRAY_SLICE: {
        if (ast_int(node, "scalar_ctx") == 1 && ast_int(node, "__sc_in") == 0) {
            StradaValue *scn = ast_deref(node);
            strada_hash_set_take(scn->value.hv, "__sc_in", strada_new_int(1));
            compile_expr(ctx, node);
            strada_hash_set_take(scn->value.hv, "__sc_in", strada_new_int(0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_LIST_LAST); vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        compile_expr(ctx, ast_get(node, "source"));
        vm_chunk_emit(ctx->chunk, OP_CHECK_AV);
        StradaValue *indices = ast_get(node, "items");
        int count = (int)ast_int(node, "item_count");

        int src_slot = ctx_add_local(ctx, "__slice_src", '$');
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);

        vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
        vm_chunk_emit_u32(ctx->chunk, count > 0 ? count : 8);
        int res_slot2 = ctx_add_local(ctx, "__slice_res", '@');
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot2);

        if (ast_int(node, "items_first")) {
            /* a later subscript runs code: all of them before the first read */
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot2);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY); vm_chunk_emit_u32(ctx->chunk, (uint32_t)count);
            for (int i = 0; i < count; i++) {
                StradaValue *ix = ast_arr_get(indices, i);
                if (vm_is_empty_list_node(ix)) continue;
                vm_chunk_emit(ctx->chunk, OP_DUP);
                compile_list_src(ctx, ix);
                vm_chunk_emit(ctx->chunk, vm_array_flatten_kind(ctx, ix) != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
            }
            vm_chunk_emit(ctx->chunk, OP_SLICE_IDXS);
            count = 0;
        }
        for (int i = 0; i < count; i++) {
            StradaValue *idx_expr = ast_arr_get(indices, i);
            int idx_type = (idx_expr && !STRADA_IS_TAGGED_INT(idx_expr))
                               ? (int)ast_int(idx_expr, "type") : 0;
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot2);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
            if (idx_type == NI_RANGE || vm_array_flatten_kind(ctx, idx_expr) != 0) {
                /* @arr[A..B] / @arr[@idx]: an index array */
                compile_list_src(ctx, idx_expr);
                vm_chunk_emit(ctx->chunk, OP_SLICE_IDXS);
            } else {
                compile_expr(ctx, idx_expr);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
            }
        }
        if (ast_int(node, "list_slice") == 1) {
            /* (LIST)[i]: nothing when the list is empty (Perl) */
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
            size_t ls_some = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, 1);
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot2);
            patch_u16(ctx, ls_some, (uint16_t)ctx->chunk->code_len);
        }
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot2);
        break;
    }

    case NI_HASH_SLICE: {
        if (ast_int(node, "scalar_ctx") == 1 && ast_int(node, "__sc_in") == 0) {
            StradaValue *scn = ast_deref(node);
            strada_hash_set_take(scn->value.hv, "__sc_in", strada_new_int(1));
            compile_expr(ctx, node);
            strada_hash_set_take(scn->value.hv, "__sc_in", strada_new_int(0));
            vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_LIST_LAST); vm_chunk_emit(ctx->chunk, 1);
            break;
        }
        vm_hash_slice_source(node);
        compile_expr(ctx, ast_get(node, "source"));
        vm_chunk_emit(ctx->chunk, OP_CHECK_HV);
        StradaValue *keys = ast_get(node, "items");
        int count = (int)ast_int(node, "item_count");

        int hsrc_slot = ctx_add_local(ctx, "__hslice_src", '%');
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)hsrc_slot);

        vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
        vm_chunk_emit_u32(ctx->chunk, count > 0 ? count : 8);
        int hres_slot = ctx_add_local(ctx, "__hslice_res", '@');
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)hres_slot);

        int hs_flat = ast_int(node, "items_first") ? 1 : 0;
        for (int i = 0; i < count; i++)
            if (vm_array_flatten_kind(ctx, ast_arr_get(keys, i)) != 0 || vm_is_empty_list_node(ast_arr_get(keys, i))) hs_flat = 1;
        if (hs_flat) {
            /* @h{@k} / @h{LIST}: build the key list, then fetch each */
            int kslot = ctx_add_local(ctx, "__hslice_keys", '@');
            int islot = ctx_add_local(ctx, "__hslice_i", '$');
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, (uint32_t)(count > 0 ? count : 4));
            for (int i = 0; i < count; i++) {
                StradaValue *ke = ast_arr_get(keys, i);
                if (vm_is_empty_list_node(ke)) continue;
                vm_chunk_emit(ctx->chunk, OP_DUP);
                compile_list_src(ctx, ke);
                vm_chunk_emit(ctx->chunk, vm_array_flatten_kind(ctx, ke) != 0 ? OP_ARRAY_EXTEND : OP_ARRAY_PUSH);
            }
            emit_reset_store_local(ctx, kslot);
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 0);
            emit_reset_store_local(ctx, islot);
            size_t hs_top = ctx->chunk->code_len;
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)islot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)kslot);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
            vm_chunk_emit(ctx->chunk, OP_LT);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t hs_exit = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)hres_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)hsrc_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)kslot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)islot);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
            vm_chunk_emit(ctx->chunk, OP_HASH_GET);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)islot);
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 1);
            vm_chunk_emit(ctx->chunk, OP_ADD);
            emit_reset_store_local(ctx, islot);
            vm_chunk_emit(ctx->chunk, OP_JMP);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)hs_top);
            patch_u16(ctx, hs_exit, (uint16_t)ctx->chunk->code_len);
        }
        for (int i = 0; !hs_flat && i < count; i++) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)hres_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)hsrc_slot);
            compile_expr(ctx, ast_arr_get(keys, i));
            vm_chunk_emit(ctx->chunk, OP_HASH_GET);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
        }
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)hres_slot);
        break;
    }

    case NI_GREP: {
        compile_grep_expr(ctx, node);
        break;
    }

    case NI_SORT: {
        compile_sort_expr(ctx, node);
        break;
    }

    case NI_RANGE: {
        /* start..end — create array of integers */
        StradaValue *from = ast_get(node, "start");
        StradaValue *to = ast_get(node, "end");
        compile_expr(ctx, from);
        compile_expr(ctx, to);
        /* Use OP_BUILTIN for range since there's no dedicated opcode */
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_RANGE);
        vm_chunk_emit(ctx->chunk, 2);
        break;
    }

    case NI_DO_EXPR: {
        int saved_lc = ctx->local_count;
        int saved_lr = ctx->local_restore_count;
        StradaValue *block = ast_deref(ast_get(node, "block"));
        ctx_push_scope(ctx, (void *)block, saved_lc);
        StradaValue *stmts = block ? ast_get(block, "statements") : NULL;
        int count = block ? (int)ast_int(block, "statement_count") : 0;
        if (count <= 0) {
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        } else {
            for (int i = 0; i < count - 1; i++) {
                compile_stmt(ctx, ast_arr_get(stmts, i));
            }
            StradaValue *last = ast_deref(ast_arr_get(stmts, count - 1));
            int last_type = (last && !STRADA_IS_TAGGED_INT(last)) ? (int)ast_int(last, "type") : 0;
            if (last_type == NI_EXPR_STMT) {
                compile_expr(ctx, ast_get(last, "expr"));
            } else {
                compile_stmt(ctx, last);
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            }
        }
        ctx_pop_scope(ctx);
        while (ctx->local_restore_count > saved_lr) {
            ctx->local_restore_count--;
            char *lr_name = ctx->local_restores[ctx->local_restore_count];
            ctx->local_restores[ctx->local_restore_count] = NULL;
            emit_local_restore(ctx->chunk, lr_name);
            free(lr_name);
        }
        emit_clear_locals_range(ctx->chunk, saved_lc, ctx->local_count);
        ctx->local_count = saved_lc;
        break;
    }

    default:
        /* fprintf(stderr, "VM compile: unhandled expression node type %d\n", type); */
        vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        break;
    }
}

/* ===== Map/grep/sort compilation (done properly without blocks) ===== */

/* Compile a multi-statement block in expression position (for map/grep/sort blocks),
 * leaving the last expression's value on the stack. */
static void compile_block_expr(CompCtx *ctx, StradaValue *body, int fallback_slot);

/* Shape of a map block's value: 1 = one element, whatever it holds ([..],
 * {..}, \X, a scalar, an element, a call that cannot return a list),
 * 2 = a hash (%h / %$r: its pairs), 0 = a list, or decided at run time.
 * Asked before the block is compiled: vm_array_flatten_kind marks a user
 * call as an item of a list, and a ?: with list branches. */
static int vm_map_value_kind(CompCtx *ctx, StradaValue *body) {
    StradaValue *b = ast_deref(body);
    if (!b || STRADA_IS_TAGGED_INT(b)) return 0;
    int n = (int)ast_int(b, "statement_count");
    if (n <= 0) return 0;
    StradaValue *ls = ast_deref(ast_arr_get(ast_get(b, "statements"), n - 1));
    if (!ls || STRADA_IS_TAGGED_INT(ls) || (int)ast_int(ls, "type") != NI_EXPR_STMT) return 0;
    StradaValue *e = ast_deref(ast_get(ls, "expr"));
    if (!e || STRADA_IS_TAGGED_INT(e)) return 0;
    int t = (int)ast_int(e, "type");
    if (t == NI_ANON_ARRAY && (int)ast_int(e, "is_list") == 0 && (int)ast_int(e, "is_pair") == 0) return 1;
    if (t == NI_ANON_HASH && (int)ast_int(e, "is_empty_list") == 0) return 1;
    if (t == NI_ANON_HASH) return 2;   /* () : an empty hash has no pairs */
    if (t == NI_REF) return 1;
    if ((t == NI_VARIABLE || t == NI_DEREF_SCALAR) && ast_str(e, "sigil")[0] == '%') return 2;
    if (t == NI_DO_EXPR) return vm_map_value_kind(ctx, ast_get(e, "block")) == 1 ? 1 : 0;
    int flat = vm_array_flatten_kind(ctx, e);
    if (flat != 0) return 0;
    if (t == NI_VARIABLE || t == NI_DEREF_SCALAR || t == NI_SUBSCRIPT || t == NI_HASH_ACCESS || t == NI_DEREF_HASH ||
        t == NI_DEREF_ARRAY || t == NI_TERNARY || t == NI_BINARY_OP || t == NI_CLOSURE_CALL || t == NI_METHOD_CALL ||
        t == NI_DYN_METHOD_CALL || t == NI_SUPER_CALL)
        return 1;
    if (t == NI_CALL && vm_ucall_kind(ctx, e) != 0) return 1;
    return 0;
}

static void compile_block_expr_inner(CompCtx *ctx, StradaValue *body, int fallback_slot) {
    if (!body || STRADA_IS_TAGGED_INT(body)) {
        if (fallback_slot >= 0) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)fallback_slot);
        } else {
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 0);
        }
        return;
    }
    StradaValue *stmts = ast_get(body, "statements");
    int stmt_count = (int)ast_int(body, "statement_count");
    if (stmt_count <= 0) {
        if (fallback_slot >= 0) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)fallback_slot);
        } else {
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 0);
        }
        return;
    }
    for (int i = 0; i < stmt_count - 1; i++) {
        compile_stmt(ctx, ast_arr_get(stmts, i));
    }
    StradaValue *last_stmt = ast_deref(ast_arr_get(stmts, stmt_count - 1));
    if (last_stmt && !STRADA_IS_TAGGED_INT(last_stmt)) {
        int ltype = (int)ast_int(last_stmt, "type");
        if (ltype == NI_EXPR_STMT) {
            compile_expr(ctx, ast_get(last_stmt, "expr"));
            return;
        }
        if (ltype == NI_IF_STMT) {
            compile_expr(ctx, ast_get(last_stmt, "condition"));
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t else_patch = emit_patch_u16(ctx);
            compile_block_expr(ctx, ast_get(last_stmt, "then_block"), fallback_slot);

            StradaValue *elsif_conds = ast_get(last_stmt, "elsif_conditions");
            StradaValue *elsif_blocks = ast_get(last_stmt, "elsif_blocks");
            int elsif_count = (int)ast_int(last_stmt, "elsif_count");
            size_t *end_patches = malloc((size_t)(elsif_count + 2) * sizeof(size_t));
            int end_patch_count = 0;

            vm_chunk_emit(ctx->chunk, OP_JMP);
            end_patches[end_patch_count++] = emit_patch_u16(ctx);
            patch_u16(ctx, else_patch, (uint16_t)ctx->chunk->code_len);

            for (int i = 0; i < elsif_count; i++) {
                compile_expr(ctx, ast_arr_get(elsif_conds, i));
                vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                size_t next_patch = emit_patch_u16(ctx);
                compile_block_expr(ctx, ast_arr_get(elsif_blocks, i), fallback_slot);
                vm_chunk_emit(ctx->chunk, OP_JMP);
                end_patches[end_patch_count++] = emit_patch_u16(ctx);
                patch_u16(ctx, next_patch, (uint16_t)ctx->chunk->code_len);
            }
            StradaValue *else_block = ast_get(last_stmt, "else_block");
            if (else_block && !STRADA_IS_TAGGED_INT(else_block)) {
                compile_block_expr(ctx, else_block, fallback_slot);
            } else {
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            }
            for (int i = 0; i < end_patch_count; i++) {
                patch_u16(ctx, end_patches[i], (uint16_t)ctx->chunk->code_len);
            }
            free(end_patches);
            return;
        }
        compile_stmt(ctx, last_stmt);
    }
    if (fallback_slot >= 0) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)fallback_slot);
    } else {
        vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
        vm_chunk_emit_i64(ctx->chunk, 0);
    }
}

static void compile_block_expr_1(CompCtx *ctx, StradaValue *block, int uslot);
/* A block that yields a value: what its last expression made and nothing
 * keeps goes when the block is over, once per element for map and grep. */
static void compile_block_expr(CompCtx *ctx, StradaValue *block, int uslot) {
    int from = ctx->tk_n;
    compile_block_expr_1(ctx, block, uslot);
    vm_tk_release(ctx, from);
    ctx->tk_n = from;
}

static void compile_block_expr_1(CompCtx *ctx, StradaValue *body, int fallback_slot) {
    int saved_lrc = ctx->local_restore_count;
    int saved_lc = ctx->local_count;
    StradaValue *db = body ? ast_deref(body) : NULL;
    int pushed = 0;
    if (db && !STRADA_IS_TAGGED_INT(db)) {
        ctx_push_scope(ctx, (void *)db, saved_lc);
        pushed = 1;
    }
    compile_block_expr_inner(ctx, body, fallback_slot);
    if (pushed) ctx_pop_scope(ctx);
    while (ctx->local_restore_count > saved_lrc) {
        ctx->local_restore_count--;
        emit_local_restore(ctx->chunk, ctx->local_restores[ctx->local_restore_count]);
        free(ctx->local_restores[ctx->local_restore_count]);
        ctx->local_restores[ctx->local_restore_count] = NULL;
    }
    emit_clear_locals_range(ctx->chunk, saved_lc, ctx->local_count);
    ctx->local_count = saved_lc;
}

static void compile_map_expr(CompCtx *ctx, StradaValue *node) {
    /* map { BLOCK } @array */
    StradaValue *body = ast_get(node, "block");
    if (!body) body = ast_get(node, "body");
    StradaValue *array = ast_get(node, "array");

    compile_expr_in_ctx(ctx, array, 1);
    int saved_lc = ctx->local_count;
    int arr_slot = ctx_add_local(ctx, "__mg_arr", '$');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);

    vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
    vm_chunk_emit_u32(ctx->chunk, 8);
    int res_slot = ctx_add_local(ctx, "__mg_res", '@');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);

    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
    vm_chunk_emit_i64(ctx->chunk, 0);
    int idx_slot = ctx_add_local(ctx, "__mg_i", '$');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);

    int prev_u = ctx_find_topic_local(ctx);
    char *saved_u_name = NULL;
    if (prev_u >= 0) {
        saved_u_name = ctx->local_names[prev_u];
        ctx->local_names[prev_u] = strdup("__shadow_u");
    }
    /* a block that publishes its element reads the global $_ (what it
     * calls may change it) */
    int mg_pub = vm_node_has_call(body, 0) || vm_node_has_topic(body, 0);
    int underscore_slot = ctx_add_local(ctx, mg_pub ? "__mg_e" : "_", '$');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);

    int tmp_slot = ctx_add_local(ctx, "__mg_tmp", '$');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)tmp_slot);

    /* A block that can call out publishes the element as the global $_
     * (Perl aliases $_); saved like `local $_` around the loop */
    int mg_topic_lr = -1;
    size_t mg_topic_k = 0;
    if (mg_pub) {
        mg_topic_k = vm_chunk_add_str_const(ctx->chunk, "main::_");
        vm_chunk_emit(ctx->chunk, OP_SAVE_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)mg_topic_k);
        mg_topic_lr = ctx->local_restore_count;
        ctx_push_local_restore(ctx, "main::_");
    }

    LoopCtx lctx = {0};
    lctx.parent = ctx->loop_ctx;
        lctx.tk_base = ctx->tk_n;
    lctx.local_restore_depth = ctx->local_restore_count;
    lctx.break_local_count = ctx->local_count;
    lctx.next_local_count = ctx->local_count;
    lctx.redo_local_count = ctx->local_count;
    ctx->loop_ctx = &lctx;

    size_t loop_top = ctx->chunk->code_len;
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
    vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
    vm_chunk_emit(ctx->chunk, OP_LT);
    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
    size_t exit_patch = emit_patch_u16(ctx);

    /* $_ = $arr[$i] */
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
    vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
    lctx.redo_target = ctx->chunk->code_len;   /* redo gives the global $_ its element again */
    if (mg_topic_lr >= 0) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
        vm_chunk_emit(ctx->chunk, OP_STORE_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)mg_topic_k);
        if (ast_int(node, "tp_home")) emit_topic_home(ctx, arr_slot, idx_slot);
    }

    /* Compile body block */
    int iter_lc = ctx->local_count;
    int saved_max_lc = ctx->max_local_count;
    ctx->max_local_count = iter_lc;
    /* A block whose value is one item yields ONE element (OP_MAP_PUSH would
     * flatten an array value, and the VM cannot tell an array from an array
     * ref at run time); a %h value yields its pairs. */
    int mv_kind = vm_map_value_kind(ctx, body);
    compile_block_expr(ctx, body, underscore_slot);
    int body_max_lc = ctx->max_local_count;
    if (saved_max_lc > ctx->max_local_count) ctx->max_local_count = saved_max_lc;

    /* Store expr value to tmp, then push res_arr, tmp for OP_MAP_PUSH. */
    if (mv_kind == 2) {
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_HASH_FLAT);
        vm_chunk_emit(ctx->chunk, 1);
    }
    emit_reset_store_local(ctx, tmp_slot);

    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)tmp_slot);
    if (mv_kind == 1) {
        vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
    } else {
        vm_chunk_emit(ctx->chunk, OP_MAP_PUSH);
    }

    for (int i = 0; i < lctx.next_count; i++) {
        patch_u16(ctx, lctx.next_patches[i], (uint16_t)ctx->chunk->code_len);
    }
    if (lctx.next_count > 0 && body_max_lc > iter_lc) {
        emit_clear_locals_range(ctx->chunk, iter_lc, body_max_lc);
    }

    vm_chunk_emit(ctx->chunk, OP_INCR);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);

    vm_chunk_emit(ctx->chunk, OP_JMP);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);

    patch_u16(ctx, exit_patch, (uint16_t)ctx->chunk->code_len);
    for (int i = 0; i < lctx.break_count; i++) {
        patch_u16(ctx, lctx.break_patches[i], (uint16_t)ctx->chunk->code_len);
    }
    loop_free_patches(&lctx);
    ctx->loop_ctx = lctx.parent;
    if (mg_topic_lr >= 0) {
        while (ctx->local_restore_count > mg_topic_lr) {
            ctx->local_restore_count--;
            emit_local_restore(ctx->chunk, ctx->local_restores[ctx->local_restore_count]);
            free(ctx->local_restores[ctx->local_restore_count]);
            ctx->local_restores[ctx->local_restore_count] = NULL;
        }
    }
    if (prev_u >= 0) {
        free(ctx->local_names[prev_u]);
        ctx->local_names[prev_u] = saved_u_name;
    }

    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);
    int clear_end = (body_max_lc > ctx->local_count) ? body_max_lc : ctx->local_count;
    emit_clear_locals_range(ctx->chunk, saved_lc, clear_end);
    for (int j = saved_lc; j < ctx->local_count; j++) {
        if (ctx->local_names[j]) { free(ctx->local_names[j]); ctx->local_names[j] = NULL; }
    }
    ctx->local_count = saved_lc;
}

static void compile_grep_expr(CompCtx *ctx, StradaValue *node) {
    StradaValue *body = ast_get(node, "block");
    if (!body) body = ast_get(node, "body");
    StradaValue *array = ast_get(node, "array");

    compile_expr_in_ctx(ctx, array, 1);
    int saved_lc = ctx->local_count;
    int arr_slot = ctx_add_local(ctx, "__gr_arr", '$');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);

    vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
    vm_chunk_emit_u32(ctx->chunk, 8);
    int res_slot = ctx_add_local(ctx, "__gr_res", '@');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);

    vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
    vm_chunk_emit_i64(ctx->chunk, 0);
    int idx_slot = ctx_add_local(ctx, "__gr_i", '$');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);

    int prev_u = ctx_find_topic_local(ctx);
    char *saved_u_name = NULL;
    if (prev_u >= 0) {
        saved_u_name = ctx->local_names[prev_u];
        ctx->local_names[prev_u] = strdup("__shadow_u");
    }
    /* a block that publishes its element reads the global $_ (what it
     * calls may change it) */
    int mg_pub = vm_node_has_call(body, 0) || vm_node_has_topic(body, 0);
    int underscore_slot = ctx_add_local(ctx, mg_pub ? "__mg_e" : "_", '$');
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);

    /* A block that can call out publishes the element as the global $_
     * (Perl aliases $_); saved like `local $_` around the loop */
    int mg_topic_lr = -1;
    size_t mg_topic_k = 0;
    if (mg_pub) {
        mg_topic_k = vm_chunk_add_str_const(ctx->chunk, "main::_");
        vm_chunk_emit(ctx->chunk, OP_SAVE_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)mg_topic_k);
        mg_topic_lr = ctx->local_restore_count;
        ctx_push_local_restore(ctx, "main::_");
    }

    LoopCtx lctx = {0};
    lctx.parent = ctx->loop_ctx;
        lctx.tk_base = ctx->tk_n;
    lctx.local_restore_depth = ctx->local_restore_count;
    lctx.break_local_count = ctx->local_count;
    lctx.next_local_count = ctx->local_count;
    lctx.redo_local_count = ctx->local_count;
    ctx->loop_ctx = &lctx;

    size_t loop_top = ctx->chunk->code_len;
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
    vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
    vm_chunk_emit(ctx->chunk, OP_LT);
    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
    size_t exit_patch = emit_patch_u16(ctx);

    /* $_ = $arr[$i] */
    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
    vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
    lctx.redo_target = ctx->chunk->code_len;   /* redo gives the global $_ its element again */
    if (mg_topic_lr >= 0) {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
        vm_chunk_emit(ctx->chunk, OP_STORE_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)mg_topic_k);
        if (ast_int(node, "tp_home")) emit_topic_home(ctx, arr_slot, idx_slot);
    }

    /* Compile condition block */
    int iter_lc = ctx->local_count;
    int saved_max_lc = ctx->max_local_count;
    ctx->max_local_count = iter_lc;
    compile_block_expr(ctx, body, underscore_slot);
    int body_max_lc = ctx->max_local_count;
    if (saved_max_lc > ctx->max_local_count) ctx->max_local_count = saved_max_lc;

    /* If condition is true, push $_ to result */
    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
    size_t skip_patch = emit_patch_u16(ctx);

    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);
    if (mg_topic_lr >= 0 && ast_int(node, "tp_home")) {     /* what the block called may have changed it */
        vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)mg_topic_k);
    } else {
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)underscore_slot);
    }
    vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);

    patch_u16(ctx, skip_patch, (uint16_t)ctx->chunk->code_len);
    for (int i = 0; i < lctx.next_count; i++) {
        patch_u16(ctx, lctx.next_patches[i], (uint16_t)ctx->chunk->code_len);
    }
    if (lctx.next_count > 0 && body_max_lc > iter_lc) {
        emit_clear_locals_range(ctx->chunk, iter_lc, body_max_lc);
    }

    vm_chunk_emit(ctx->chunk, OP_INCR);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
    vm_chunk_emit(ctx->chunk, OP_JMP);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);

    patch_u16(ctx, exit_patch, (uint16_t)ctx->chunk->code_len);
    for (int i = 0; i < lctx.break_count; i++) {
        patch_u16(ctx, lctx.break_patches[i], (uint16_t)ctx->chunk->code_len);
    }
    loop_free_patches(&lctx);
    ctx->loop_ctx = lctx.parent;
    if (mg_topic_lr >= 0) {
        while (ctx->local_restore_count > mg_topic_lr) {
            ctx->local_restore_count--;
            emit_local_restore(ctx->chunk, ctx->local_restores[ctx->local_restore_count]);
            free(ctx->local_restores[ctx->local_restore_count]);
            ctx->local_restores[ctx->local_restore_count] = NULL;
        }
    }
    if (prev_u >= 0) {
        free(ctx->local_names[prev_u]);
        ctx->local_names[prev_u] = saved_u_name;
    }

    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)res_slot);
    int clear_end = (body_max_lc > ctx->local_count) ? body_max_lc : ctx->local_count;
    emit_clear_locals_range(ctx->chunk, saved_lc, clear_end);
    for (int j = saved_lc; j < ctx->local_count; j++) {
        if (ctx->local_names[j]) { free(ctx->local_names[j]); ctx->local_names[j] = NULL; }
    }
    ctx->local_count = saved_lc;
}

static void compile_sort_expr(CompCtx *ctx, StradaValue *node) {
    StradaValue *body = ast_get(node, "block");
    if (!body) body = ast_get(node, "body");
    StradaValue *array = ast_get(node, "array");

    if (!body || STRADA_IS_TAGGED_INT(body) || (body->type == STRADA_INT && body->value.iv == 0)) {
        compile_expr_in_ctx(ctx, array, 1);
        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
        vm_chunk_emit_u16(ctx->chunk, BUILTIN_SORT_DEFAULT);
        vm_chunk_emit(ctx->chunk, 1);
        return;
    }

    /* Compile the comparison function */
    char cmpname[128];
    static int sort_counter = 0;
    snprintf(cmpname, sizeof(cmpname), "__sort_cmp_%d", sort_counter++);

    /* Save outer chunk index */
    int sort_outer_idx = -1;
    for (size_t fi = 0; fi < ctx->prog->func_count; fi++) {
        if (&ctx->prog->funcs[fi] == ctx->chunk) { sort_outer_idx = fi; break; }
    }

    CompCtx cmp_ctx = {0};
    cmp_ctx.chunk = vm_program_add_func(ctx->prog, cmpname);
    int cmp_func_idx = (int)(ctx->prog->func_count - 1);

    /* Restore outer chunk pointer */
    if (sort_outer_idx >= 0) ctx->chunk = &ctx->prog->funcs[sort_outer_idx];

    cmp_ctx.prog = ctx->prog;
    cmp_ctx.func_name = cmpname;
    cmp_ctx.cur_package = ctx->cur_package;
    cmp_ctx.is_closure = 1;
    cmp_ctx.is_sort_cmp = 1;
    cmp_ctx.parent_ctx = ctx;

    /* Add $a and $b as locals */
    ctx_add_local(&cmp_ctx, "a", '$');
    ctx_add_local(&cmp_ctx, "b", '$');
    cmp_ctx.chunk->fixed_param_count = 2;

    /* Compile the comparison expression */
    prescan_vm_labels(&cmp_ctx, body, 0, 0);
    compile_block_expr(&cmp_ctx, body, -1);
    cmp_ctx.chunk = &ctx->prog->funcs[cmp_func_idx];
    if (sort_outer_idx >= 0) ctx->chunk = &ctx->prog->funcs[sort_outer_idx];
    resolve_vm_gotos(&cmp_ctx);
    vm_chunk_emit(cmp_ctx.chunk, OP_RETURN);
    if (cmp_ctx.chunk->code_len > 0xFFFF) {
        fprintf(stderr, "VM compile error: sort comparator '%s' compiles to %zu bytes of bytecode, "
                        "exceeding the VM backend's 65535-byte limit\n",
                cmpname, (size_t)cmp_ctx.chunk->code_len);
        cmp_ctx.errors++;
    }
    ctx->errors += cmp_ctx.errors;
    int cmp_final_lc = cmp_ctx.max_local_count > cmp_ctx.local_count ? cmp_ctx.max_local_count : cmp_ctx.local_count;
    cmp_ctx.chunk->local_count = cmp_final_lc;
    cmp_ctx.chunk->capture_count = cmp_ctx.capture_count;
    if (cmp_ctx.capture_count > 0) {
        cmp_ctx.chunk->capture_names = calloc(cmp_ctx.capture_count, sizeof(char*));
        for (int ci = 0; ci < cmp_ctx.capture_count; ci++) {
            cmp_ctx.chunk->capture_names[ci] = strdup(cmp_ctx.captures[ci].name);
        }
        int outer_slots[64];
        int cap_emit_count = cmp_ctx.capture_count < 64 ? cmp_ctx.capture_count : 64;
        for (int ci = 0; ci < cap_emit_count; ci++) {
            int outer_slot = ctx_find_local_sigil(ctx, cmp_ctx.captures[ci].name, cmp_ctx.captures[ci].sigil);
            if (outer_slot >= 0) {
                /* OP_MAKE_CLOSURE boxes locals[outer_slots[ci]] directly to preserve weakrefs/tied */
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                outer_slots[ci] = outer_slot;
            } else {
                int cap = ctx_find_capture(ctx, cmp_ctx.captures[ci].name, cmp_ctx.captures[ci].sigil);
                if (cap >= 0) {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE_CELL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                    outer_slots[ci] = 0xFFFF;
                } else {
                    vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                    outer_slots[ci] = 0xFFFF;
                }
            }
        }
        vm_chunk_emit(ctx->chunk, OP_MAKE_CLOSURE);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cmp_func_idx);
        vm_chunk_emit(ctx->chunk, (uint8_t)cap_emit_count);
        for (int ci = 0; ci < cap_emit_count; ci++) {
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)outer_slots[ci]);
        }
    }

    for (int i = 0; i < cmp_final_lc; i++) if (cmp_ctx.local_names[i]) free(cmp_ctx.local_names[i]);
    for (int i = 0; i < cmp_ctx.capture_count; i++) free(cmp_ctx.captures[i].name);
    ctx_free_local_restores(&cmp_ctx);

    /* Now compile: OP_ARRAY_SORT func_idx (or 0xFFFF for closure comparator) */
    compile_expr_in_ctx(ctx, array, 1);
    if (sort_outer_idx >= 0) ctx->chunk = &ctx->prog->funcs[sort_outer_idx];
    if (cmp_ctx.capture_count > 0) {
        vm_chunk_emit(ctx->chunk, OP_ARRAY_SORT);
        vm_chunk_emit_u16(ctx->chunk, 0xFFFF);
    } else {
        int cmp_fidx = vm_program_find_func(ctx->prog, cmpname);
        vm_chunk_emit(ctx->chunk, OP_ARRAY_SORT);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cmp_fidx);
    }
}

/* ===== Statement compilation ===== */

static int is_pure_append_rhs(StradaValue *node) {
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node)) return 0;
    int t = (int)ast_int(node, "type");
    return (t == NI_STR_LITERAL || t == NI_INT_LITERAL || t == NI_NUM_LITERAL ||
            t == NI_UNDEF || t == NI_VARIABLE);
}

static int is_self_concat_rhs(StradaValue *value, const char *vname, char vsigil, StradaValue **rhs_out) {
    StradaValue *vn = ast_deref(value);
    if (!vn || STRADA_IS_TAGGED_INT(vn)) return 0;
    if ((int)ast_int(vn, "type") != NI_BINARY_OP || ast_op_code(vn) != OP_AST_CONCAT) return 0;
    StradaValue *ln = ast_deref(ast_get(vn, "left"));
    if (!ln || STRADA_IS_TAGGED_INT(ln) || (int)ast_int(ln, "type") != NI_VARIABLE) return 0;
    const char *ln_name = ast_str(ln, "name");
    const char *ln_sigil = ast_str(ln, "sigil");
    char ls = (ln_sigil && ln_sigil[0]) ? ln_sigil[0] : '$';
    if (ls != vsigil || strcmp(ln_name, vname) != 0) return 0;
    StradaValue *rn = ast_deref(ast_get(vn, "right"));
    if (!is_pure_append_rhs(rn)) return 0;
    *rhs_out = rn;
    return 1;
}

/* $x = $x . A . B ... (left-associated): the parts after $x, when each is a
 * literal or a variable other than $x. Appending them one by one gives the
 * same string without copying $x each time (the chain was quadratic in a
 * loop). Not used with tie or overloads, where the steps are observable. */
#define VM_SELF_CHAIN_MAX 16
static int is_self_concat_chain(StradaValue *value, const char *vname, char vsigil,
                                StradaValue **parts, int *nparts) {
    StradaValue *rev[VM_SELF_CHAIN_MAX];
    int n = 0;
    StradaValue *vn = ast_deref(value);
    while (vn && !STRADA_IS_TAGGED_INT(vn) && (int)ast_int(vn, "type") == NI_BINARY_OP &&
           ast_op_code(vn) == OP_AST_CONCAT) {
        if (n >= VM_SELF_CHAIN_MAX) return 0;
        StradaValue *rn = ast_deref(ast_get(vn, "right"));
        if (!is_pure_append_rhs(rn)) return 0;
        if ((int)ast_int(rn, "type") == NI_VARIABLE) {
            const char *rs = ast_str(rn, "sigil");
            char rsc = (rs && rs[0]) ? rs[0] : '$';
            if (rsc == vsigil && strcmp(ast_str(rn, "name"), vname) == 0) return 0;
        }
        rev[n++] = rn;
        vn = ast_deref(ast_get(vn, "left"));
    }
    if (n < 2 || !vn || STRADA_IS_TAGGED_INT(vn) || (int)ast_int(vn, "type") != NI_VARIABLE) return 0;
    const char *ln_sigil = ast_str(vn, "sigil");
    char ls = (ln_sigil && ln_sigil[0]) ? ln_sigil[0] : '$';
    if (ls != vsigil || strcmp(ast_str(vn, "name"), vname) != 0) return 0;
    for (int i = 0; i < n; i++) parts[i] = rev[n - 1 - i];
    *nparts = n;
    return 1;
}

static int is_self_unit_step(StradaValue *value, const char *vname, char vsigil, int *is_inc_out) {
    StradaValue *vn = ast_deref(value);
    if (!vn || STRADA_IS_TAGGED_INT(vn)) return 0;
    if ((int)ast_int(vn, "type") != NI_BINARY_OP) return 0;
    int op = ast_op_code(vn);
    if (op != OP_AST_ADD && op != OP_AST_SUB) return 0;
    StradaValue *ln = ast_deref(ast_get(vn, "left"));
    StradaValue *rn = ast_deref(ast_get(vn, "right"));
    if (!ln || STRADA_IS_TAGGED_INT(ln) || (int)ast_int(ln, "type") != NI_VARIABLE) return 0;
    if (!rn || STRADA_IS_TAGGED_INT(rn) || (int)ast_int(rn, "type") != NI_INT_LITERAL) return 0;
    if (ast_int(rn, "value") != 1) return 0;
    const char *ln_name = ast_str(ln, "name");
    const char *ln_sigil = ast_str(ln, "sigil");
    char ls = (ln_sigil && ln_sigil[0]) ? ln_sigil[0] : '$';
    if (ls != vsigil || strcmp(ln_name, vname) != 0) return 0;
    *is_inc_out = (op == OP_AST_ADD);
    return 1;
}

/* $0 = TEXT and $0 .= TEXT; leaves the new value on the stack */
static int vm_progname_assign(CompCtx *ctx, StradaValue *node) {
    StradaValue *t = ast_deref(ast_get(node, "target"));
    if (!t || STRADA_IS_TAGGED_INT(t) || (int)ast_int(t, "type") != NI_VARIABLE) return 0;
    if (strcmp(ast_str(t, "name"), "__program_name") != 0 || ast_str(t, "sigil")[0] != '$') return 0;
    const char *op = ast_str(node, "op");
    int cat = strcmp(op, ".=") == 0;
    if (!cat && strcmp(op, "=") != 0) return 0;
    size_t e = vm_chunk_add_str_const(ctx->chunk, "");
    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)e);
    if (cat) compile_expr(ctx, t);
    compile_expr(ctx, ast_get(node, "value"));
    if (cat) vm_chunk_emit(ctx->chunk, OP_CONCAT);
    vm_chunk_emit(ctx->chunk, OP_BUILTIN);
    vm_chunk_emit_u16(ctx->chunk, BUILTIN_PROGNAME);
    vm_chunk_emit(ctx->chunk, 2);
    return 1;
}

static void compile_void_expr(CompCtx *ctx, StradaValue *expr) {
    {
        /* (late operand reads: see vm_lr_begin) */
        StradaValue *lrn = ast_deref(expr);
        if (lrn && !STRADA_IS_TAGGED_INT(lrn) && lrn->type == STRADA_HASH) {
            VMLrState *lrs = vm_lr_begin(ctx, lrn);
            if (lrs) {
                compile_void_expr(ctx, expr);
                vm_lr_end(ctx, lrs);
                return;
            }
        }
    }
    expr = ast_deref(expr);
    if (expr && !STRADA_IS_TAGGED_INT(expr)) {
        int etype = (int)ast_int(expr, "type");
        if (etype == NI_TR || etype == NI_REGEX_SUBST) {
            compile_stmt(ctx, expr);
            return;
        }
        if (etype == NI_ASSIGN && vm_progname_assign(ctx, expr)) { vm_chunk_emit(ctx->chunk, OP_POP); return; }
        if (etype == NI_ASSIGN) vm_assign_array_call_count(ctx, expr);
        if (etype == NI_INCREMENT) {
            StradaValue *operand = ast_deref(ast_get(expr, "operand"));
            if (operand && !STRADA_IS_TAGGED_INT(operand) && (int)ast_int(operand, "type") == NI_VARIABLE) {
                const char *vname = ast_str(operand, "name");
                const char *vsigil = ast_str(operand, "sigil");
                char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
                int slot = ctx_find_local_sigil(ctx, vname, sc);
                if (slot >= 0) {
                    int is_inc = (strcmp(ast_str(expr, "op"), "++") == 0);
                    vm_chunk_emit(ctx->chunk, is_inc ? OP_INCR : OP_DECR);
                    vm_chunk_emit_u16(ctx->chunk, ctx_step_slot(ctx, slot));
                    return;
                }
            }
        } else if (etype == NI_ASSIGN) {
            StradaValue *t = ast_deref(ast_get(expr, "target"));
            if (ast_int(expr, "self_cat") == 1 && !g_vm_uses_tie && !g_prog_has_overloads && t && !STRADA_IS_TAGGED_INT(t) &&
                strcmp(ast_str(expr, "op"), "=") == 0 &&
                !((int)ast_int(t, "type") == NI_VARIABLE && ctx_find_local_sigil(ctx, ast_str(t, "name"), '$') >= 0))
                vm_self_cat_to_append(expr);
            const char *op = ast_str(expr, "op");
            if (t && !STRADA_IS_TAGGED_INT(t) && (int)ast_int(t, "type") == NI_VARIABLE &&
                !is_shortcircuit_assign(op)) {
                const char *vname = ast_str(t, "name");
                const char *vsigil = ast_str(t, "sigil");
                char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
                int slot = ctx_find_local_sigil(ctx, vname, sc);
                if (slot >= 0) {
                    StradaValue *value = ast_get(expr, "value");
                    if (strcmp(op, ".=") == 0 && ctx->local_types[slot] == 0) {
                        StradaValue *val_node = ast_deref(value);
                        if (val_node && !STRADA_IS_TAGGED_INT(val_node) &&
                            (int)ast_int(val_node, "type") == NI_STR_LITERAL) {
                            size_t slen = 0;
                            const char *sval = ast_str_len(val_node, "value", &slen);
                            size_t si = vm_chunk_add_str_const_len(ctx->chunk, sval, slen);
                            vm_chunk_emit(ctx->chunk, OP_APPEND_CONST);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)si);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                        } else {
                            compile_expr(ctx, value);
                            vm_chunk_emit(ctx->chunk, OP_APPEND_LOCAL);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                        }
                        return;
                    }
                    StradaValue *append_rhs = NULL;
                    if (strcmp(op, "=") == 0 && ctx->local_types[slot] == 0 && sc == '$' &&
                        is_self_concat_rhs(value, vname, '$', &append_rhs)) {
                        if ((int)ast_int(append_rhs, "type") == NI_STR_LITERAL) {
                            size_t slen = 0;
                            const char *sval = ast_str_len(append_rhs, "value", &slen);
                            size_t si = vm_chunk_add_str_const_len(ctx->chunk, sval, slen);
                            emit_plain_append_mark(ctx, slot, 0);
                            vm_chunk_emit(ctx->chunk, OP_APPEND_CONST);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)si);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                        } else {
                            compile_expr(ctx, append_rhs);
                            emit_plain_append_mark(ctx, slot, 1);
                            vm_chunk_emit(ctx->chunk, OP_APPEND_LOCAL);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                        }
                        return;
                    }
                    StradaValue *chain_parts[VM_SELF_CHAIN_MAX];
                    int chain_n = 0;
                    if (strcmp(op, "=") == 0 && ctx->local_types[slot] == 0 && sc == '$' &&
                        !g_vm_uses_tie && !g_prog_has_overloads &&
                        is_self_concat_chain(value, vname, '$', chain_parts, &chain_n)) {
                        for (int pi = 0; pi < chain_n; pi++) {
                            StradaValue *pn = chain_parts[pi];
                            if ((int)ast_int(pn, "type") == NI_STR_LITERAL) {
                                size_t slen = 0;
                                const char *sval = ast_str_len(pn, "value", &slen);
                                size_t si = vm_chunk_add_str_const_len(ctx->chunk, sval, slen);
                                vm_chunk_emit(ctx->chunk, OP_APPEND_CONST);
                                vm_chunk_emit_u16(ctx->chunk, (uint16_t)si);
                                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                            } else {
                                compile_expr(ctx, pn);
                                vm_chunk_emit(ctx->chunk, OP_APPEND_LOCAL);
                                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                            }
                        }
                        return;
                    }
                    int is_inc = 0;
                    if (strcmp(op, "=") == 0 && ctx->local_types[slot] == 1 && sc == '$' &&
                        is_self_unit_step(value, vname, '$', &is_inc)) {
                        vm_chunk_emit(ctx->chunk, is_inc ? OP_INCR : OP_DECR);
                        vm_chunk_emit_u16(ctx->chunk, ctx_step_slot(ctx, slot));
                        return;
                    }
                    if (strcmp(op, "=") == 0 && !g_prog_has_overloads) {
                        StradaValue *vn = ast_deref(value);
                        if (vn && !STRADA_IS_TAGGED_INT(vn) && (int)ast_int(vn, "type") == NI_BINARY_OP &&
                            ast_op_code(vn) == OP_AST_ADD) {
                            int lslot = find_local_var_slot(ctx, ast_get(vn, "left"));
                            int rslot = find_local_var_slot(ctx, ast_get(vn, "right"));
                            if (lslot == slot && rslot >= 0) {
                                vm_chunk_emit(ctx->chunk, OP_ADD_TO_LOCAL);
                                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                                vm_chunk_emit_u16(ctx->chunk, (uint16_t)rslot);
                                vm_chunk_emit(ctx->chunk, ctx->local_types[slot]);
                                return;
                            }
                        }
                    }
                    int cop = compound_op_to_opcode(op);
                    if (strcmp(op, "=") == 0 && (sc == '@' || sc == '%')) {
                        /* tied target: CLEAR + STORE, keep the tie */
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                        compile_assign_var_rhs(ctx, sc, value);
                        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                        vm_chunk_emit_u16(ctx->chunk, BUILTIN_TIE_ASSIGN);
                        vm_chunk_emit(ctx->chunk, 2);
                    } else if (strcmp(op, "=") == 0 && sc == '$' && ctx->local_types[slot] == 1 && vm_try_char_code(ctx, value)) {
                        /* $c = '(' on an int: the character code */
                    } else if (strcmp(op, "=") == 0) {
                        if (sc == '$' && ctx->local_types[slot] == 1) vm_int_wrap_prep(ctx, value);
                        compile_assign_var_rhs(ctx, sc, value);
                    } else if (cop >= 0) {
                        if (cop == OP_ADD && sc == '$') {
                            int rslot = find_local_var_slot(ctx, value);
                            if (rslot >= 0) {
                                vm_chunk_emit(ctx->chunk, OP_ADD_TO_LOCAL);
                                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                                vm_chunk_emit_u16(ctx->chunk, (uint16_t)rslot);
                                vm_chunk_emit(ctx->chunk, ctx->local_types[slot]);
                                return;
                            }
                        }
                        if ((cop == OP_ADD || cop == OP_SUB) && sc == '$') {
                            int32_t imm = 0;
                            if (ctx->local_types[slot] == 1 && try_const_int32(value, &imm) && imm == 1) {
                                vm_chunk_emit(ctx->chunk, (cop == OP_ADD) ? OP_INCR : OP_DECR);
                                vm_chunk_emit_u16(ctx->chunk, ctx_step_slot(ctx, slot));
                                return;
                            }
                            if (ctx->local_types[slot] == 1 && strcmp(op, "=") == 0) vm_int_wrap_prep(ctx, value);
                            compile_expr(ctx, value);
                            vm_chunk_emit(ctx->chunk, (cop == OP_ADD) ? OP_ADD_TO_LOCAL_VAL : OP_SUB_TO_LOCAL_VAL);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                            vm_chunk_emit(ctx->chunk, ctx->local_types[slot]);
                            return;
                        }
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                        if (ctx->local_types[slot] == 1 && strcmp(op, "=") == 0) vm_int_wrap_prep(ctx, value);
                        compile_expr(ctx, value);
                        emit_assign_op(ctx, vm_bit_cop(cop, ctx->local_types[slot] == 1));
                    } else {
                        if (ctx->local_types[slot] == 1 && strcmp(op, "=") == 0) vm_int_wrap_prep(ctx, value);
                        compile_expr(ctx, value);
                    }
                    if (ctx->local_types[slot] == 1 && strcmp(op, "=") == 0 && vm_typed_int_arith(ctx, value)) {
                        vm_chunk_emit(ctx->chunk, OP_CAST_ASSIGN_INT);
                    } else if (ctx->local_types[slot] != 0 &&
                        (strcmp(op, "=") != 0 || (infer_expr_scalar_type(value) != ctx->local_types[slot] && !(ctx->local_types[slot] == 1 && vm_bit_root_typed(ctx, value))))) {
                        /* += -= *= on an `int` variable wrap at 64 bits (the cast the
                 * arithmetic slow paths look for); with overloads in the
                 * program the plain cast, which turns an object into its number */
                if (ctx->local_types[slot] == 1 && !g_prog_has_overloads
                    && (strcmp(op, "+=") == 0 || strcmp(op, "-=") == 0 || strcmp(op, "*=") == 0))
                    vm_chunk_emit(ctx->chunk, OP_CAST_ASSIGN_INT);
                else
                    emit_scalar_type_coerce(ctx, ctx->local_types[slot]);
                    }
                    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                    return;
                }
                if (sc == '$' && strcmp(op, ".=") == 0 && !g_vm_uses_tie && !g_prog_has_overloads) {
                    int acap = ctx_resolve_capture(ctx, vname, sc);
                    const char *agk = acap < 0 ? resolve_global_var_key_sig(ctx, vname, '$') : NULL;
                    int aty = acap >= 0 ? ctx->captures[acap].var_type : (agk ? global_scalar_type(agk) : 1);
                    if (aty != 1 && aty != 2) {
                        char rbuf[32];
                        int d = ctx->assign_depth++;
                        snprintf(rbuf, sizeof(rbuf), "__asg_r%d", d);
                        int r_slot = ctx_get_or_add_local(ctx, rbuf, '$');
                        size_t gki = agk ? vm_chunk_add_str_const(ctx->chunk, agk) : 0;
                        uint16_t tix = acap >= 0 ? (uint16_t)acap : (uint16_t)gki;
                        compile_expr(ctx, ast_get(expr, "value"));
                        emit_reset_store_local(ctx, r_slot);
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                        if (acap >= 0) {
                            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                            vm_chunk_emit_i64(ctx->chunk, acap);
                        } else {
                            vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)gki);
                        }
                        vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                        vm_chunk_emit_u16(ctx->chunk, acap >= 0 ? BUILTIN_CAPTURE_APPEND : BUILTIN_GLOBAL_APPEND);
                        vm_chunk_emit(ctx->chunk, 2);
                        vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                        size_t done = emit_patch_u16(ctx);
                        vm_chunk_emit(ctx->chunk, acap >= 0 ? OP_LOAD_CAPTURE : OP_LOAD_GLOBAL);
                        vm_chunk_emit_u16(ctx->chunk, tix);
                        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)r_slot);
                        vm_chunk_emit(ctx->chunk, OP_CONCAT);
                        vm_chunk_emit(ctx->chunk, acap >= 0 ? OP_STORE_CAPTURE : OP_STORE_GLOBAL);
                        vm_chunk_emit_u16(ctx->chunk, tix);
                        patch_u16(ctx, done, (uint16_t)ctx->chunk->code_len);
                        ctx->assign_depth--;
                        return;
                    }
                }
            }
            if (strcmp(op, "=") == 0) {
                int is_hash = 0;
                StradaValue *cont_node = NULL, *idx_node = NULL;
                /* a right side that calls something takes the general path
                 * below, which evaluates it before the container */
                if (extract_cont_idx(t, &is_hash, &cont_node, &idx_node)
                    && !vm_rhs_before_target(cont_node, idx_node, ast_get(expr, "value"))) {
                    StradaValue *value = ast_get(expr, "value");
                    const char *prefix; StradaValue *suffix;
                    size_t kidx = 0;
                    if (is_hash && (int)ast_int(t, "type") == NI_HASH_ACCESS &&
                        is_concat_key(idx_node, &prefix, &suffix)) {
                        compile_viv_target_container(ctx, t, cont_node, is_hash);
                        compile_expr(ctx, suffix);
                        compile_expr(ctx, value);
                        size_t pidx = vm_chunk_add_str_const(ctx->chunk, prefix);
                        vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONCAT);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)pidx);
                        return;
                    } else if (is_hash && try_const_str_key(ctx, idx_node, &kidx)) {
                        compile_viv_target_container(ctx, t, cont_node, is_hash);
                        compile_expr(ctx, value);
                        vm_chunk_emit(ctx->chunk, OP_HASH_SET_CONST);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)kidx);
                        return;
                    } else {
                        compile_viv_target_container(ctx, t, cont_node, is_hash);
                        compile_idx_expr(ctx, idx_node, is_hash);
                        compile_expr(ctx, value);
                        vm_chunk_emit(ctx->chunk, is_hash ? OP_HASH_SET : OP_ARRAY_SET);
                        return;
                    }
                }
            }
        }
    }
    g_void_assign = (expr && !STRADA_IS_TAGGED_INT(expr) && (int)ast_int(expr, "type") == NI_ASSIGN) ? ast_deref(expr) : NULL;
    compile_expr(ctx, expr);
    g_void_assign = NULL;
    vm_chunk_emit(ctx->chunk, OP_POP);
}

static size_t emit_cond_jmp_false(CompCtx *ctx, StradaValue *cond) {
    StradaValue *cn = ast_deref(cond);
    if (cn && !STRADA_IS_TAGGED_INT(cn) && (int)ast_int(cn, "type") == NI_BINARY_OP) {
        int op = ast_op_code(cn);
        if (op == OP_AST_NUM_LT || op == OP_AST_NUM_LE) {
            StradaValue *ln = ast_get(cn, "left");
            StradaValue *rn = ast_get(cn, "right");
            StradaValue *lsq = ast_get(ln, "from_sq_str");
            StradaValue *rsq = ast_get(rn, "from_sq_str");
            if (lsq && (STRADA_IS_TAGGED_INT(lsq) || lsq->type != STRADA_STR)) lsq = NULL;
            if (rsq && (STRADA_IS_TAGGED_INT(rsq) || rsq->type != STRADA_STR)) rsq = NULL;
            if (!lsq && !rsq) {
                int sa = find_local_var_slot(ctx, ln);
                if (sa >= 0) {
                    int32_t imm = 0;
                    if (try_const_int32(rn, &imm)) {
                        vm_chunk_emit(ctx->chunk, (op == OP_AST_NUM_LT) ? OP_LT_LOCAL_I32_JMP_F : OP_LE_LOCAL_I32_JMP_F);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)sa);
                        vm_chunk_emit_u32(ctx->chunk, (uint32_t)imm);
                        return emit_patch_u16(ctx);
                    }
                    if (op == OP_AST_NUM_LT) {
                        int sb = find_local_var_slot(ctx, rn);
                        if (sb >= 0) {
                            vm_chunk_emit(ctx->chunk, OP_LT_LOCAL_LOCAL_JMP_F);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sa);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)sb);
                            return emit_patch_u16(ctx);
                        }
                    }
                }
            }
        }
    }
    compile_expr(ctx, cond);
    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
    return emit_patch_u16(ctx);
}

static int match_local_unit_incr(CompCtx *ctx, StradaValue *step, int *out_slot) {
    if (!step || STRADA_IS_TAGGED_INT(step)) return 0;
    StradaValue *s = ast_deref(step);
    if (!s || STRADA_IS_TAGGED_INT(s)) return 0;
    int etype = (int)ast_int(s, "type");
    if (etype == NI_INCREMENT) {
        if (strcmp(ast_str(s, "op"), "++") != 0) return 0;
        StradaValue *operand = ast_deref(ast_get(s, "operand"));
        if (!operand || STRADA_IS_TAGGED_INT(operand) || (int)ast_int(operand, "type") != NI_VARIABLE) return 0;
        const char *vsigil = ast_str(operand, "sigil");
        char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
        if (sc != '$') return 0;
        int slot = ctx_find_local_sigil(ctx, ast_str(operand, "name"), '$');
        if (slot < 0) return 0;
        *out_slot = slot;
        return 1;
    }
    if (etype == NI_ASSIGN) {
        StradaValue *t = ast_deref(ast_get(s, "target"));
        const char *op = ast_str(s, "op");
        if (!t || STRADA_IS_TAGGED_INT(t) || (int)ast_int(t, "type") != NI_VARIABLE) return 0;
        const char *vname = ast_str(t, "name");
        const char *vsigil = ast_str(t, "sigil");
        char sc = (vsigil && vsigil[0]) ? vsigil[0] : '$';
        if (sc != '$') return 0;
        int slot = ctx_find_local_sigil(ctx, vname, '$');
        if (slot < 0) return 0;
        StradaValue *value = ast_get(s, "value");
        if (strcmp(op, "+=") == 0) {
            int32_t imm = 0;
            if (ctx->local_types[slot] == 1 && try_const_int32(value, &imm) && imm == 1) {
                *out_slot = slot;
                return 1;
            }
        } else if (strcmp(op, "=") == 0 && ctx->local_types[slot] == 1) {
            int is_inc = 0;
            if (is_self_unit_step(value, vname, '$', &is_inc) && is_inc) {
                *out_slot = slot;
                return 1;
            }
        }
    }
    return 0;
}

static int match_for_loop_fuse(CompCtx *ctx, StradaValue *cond, StradaValue *step,
                               int *out_slot, int *out_kind, int32_t *out_imm, int *out_bslot) {
    int step_slot = -1;
    if (!match_local_unit_incr(ctx, step, &step_slot)) return 0;
    StradaValue *cn = ast_deref(cond);
    if (!cn || STRADA_IS_TAGGED_INT(cn) || (int)ast_int(cn, "type") != NI_BINARY_OP) return 0;
    int op = ast_op_code(cn);
    if (op != OP_AST_NUM_LT && op != OP_AST_NUM_LE) return 0;
    StradaValue *ln = ast_get(cn, "left");
    StradaValue *rn = ast_get(cn, "right");
    StradaValue *lsq = ast_get(ln, "from_sq_str");
    StradaValue *rsq = ast_get(rn, "from_sq_str");
    if (lsq && (STRADA_IS_TAGGED_INT(lsq) || lsq->type != STRADA_STR)) lsq = NULL;
    if (rsq && (STRADA_IS_TAGGED_INT(rsq) || rsq->type != STRADA_STR)) rsq = NULL;
    if (lsq || rsq) return 0;
    if (find_local_var_slot(ctx, ln) != step_slot) return 0;
    int32_t imm = 0;
    if (try_const_int32(rn, &imm)) {
        *out_slot = step_slot;
        *out_kind = (op == OP_AST_NUM_LT) ? 0 : 1;
        *out_imm = imm;
        *out_bslot = -1;
        return 1;
    }
    if (op == OP_AST_NUM_LT) {
        int sb = find_local_var_slot(ctx, rn);
        if (sb >= 0) {
            *out_slot = step_slot;
            *out_kind = 2;
            *out_imm = 0;
            *out_bslot = sb;
            return 1;
        }
    }
    return 0;
}

/* Register C code as a __C__ block of the current function (JIT-compiled
 * with the program's other blocks) and emit the opcode that runs it. */
static void vm_emit_cblock(CompCtx *ctx, const char *code) {
    /* Add C block to program with current local variable bindings */
    VMProgram *prog = ctx->prog;
    if (!prog->cblocks) {
        prog->cblock_cap = 8;
        prog->cblocks = calloc(prog->cblock_cap, sizeof(VMCBlock));
    }
    if (prog->cblock_count >= prog->cblock_cap) {
        prog->cblock_cap *= 2;
        prog->cblocks = realloc(prog->cblocks, prog->cblock_cap * sizeof(VMCBlock));
    }
    int idx = prog->cblock_count++;
    prog->cblocks[idx].code = strdup(code);
    prog->cblocks[idx].var_names = calloc(ctx->local_count, sizeof(char*));
    prog->cblocks[idx].var_slots = calloc(ctx->local_count, sizeof(int));
    /* Dedupe by name (last slot wins — innermost shadowing decl):
     * the JIT wrapper declares one C variable per entry, so two
     * locals sharing a name would be a C redefinition error. */
    int vc = 0;
    for (int vi = 0; vi < ctx->local_count; vi++) {
        int later = 0;
        for (int vj = vi + 1; vj < ctx->local_count; vj++)
            if (strcmp(ctx->local_names[vi], ctx->local_names[vj]) == 0) { later = 1; break; }
        if (later) continue;
        /* Only locals the block names (as a C identifier) cross the
         * boundary. Every local used to be marshalled to a
         * StradaValue and back, and the way back rebuilt a
         * reference-holding local (an object, a hashref) as a new
         * copy: `$handle{"_dbh"} = $dbh` after a block then stored
         * a second DBI::db object whose DESTROY disconnected the
         * already-freed handle (dbi_* examples crashed at exit). */
        if (!vm_code_names_ident(code, ctx->local_names[vi])) continue;
        prog->cblocks[idx].var_names[vc] = strdup(ctx->local_names[vi]);
        prog->cblocks[idx].var_slots[vc] = vi;
        vc++;
    }
    prog->cblocks[idx].var_count = vc;
    prog->cblocks[idx].dl_handle = NULL;
    prog->cblocks[idx].fn = NULL;

    vm_chunk_emit(ctx->chunk, OP_C_BLOCK);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx);
}

/* C type of an extern func parameter / return (compiled: type_to_c_raw) */
static const char *vm_extern_c_type(int t) {
    switch (t) {
    case 1: return "int"; case 14: return "bool"; case 2: return "double"; case 3: return "char*";
    case 7: return "void"; case 10: return "int32_t"; case 11: return "int64_t"; case 12: return "float";
    case 13: return "double"; case 15: return "int8_t"; case 16: return "int16_t"; case 17: return "uint8_t";
    case 18: return "uint16_t"; case 19: return "uint32_t"; case 20: return "uint64_t"; case 21: return "size_t";
    case 22: return "char"; case 23: return "long double"; case 24: return "int";
    default: return "void*";
    }
}
static int vm_extern_is_intlike(int t) {
    return t == 1 || t == 14 || t == 24 || (t >= 15 && t <= 22) || t == 10 || t == 11;
}
static int vm_extern_is_numlike(int t) { return t == 2 || t == 12 || t == 13 || t == 23; }

/* The C body for a body-less `extern func NAME(...) RET;` naming a C
 * function (defined in a __C__ block or a link_lib library): declare it
 * with the C types the compiled backend uses, convert the arguments, call,
 * and convert the result back. Caller frees. */
static char *vm_extern_func_cbody(const char *name, StradaValue *params, int param_count, int ret_type) {
    size_t cap = 1024, len = 0;
    char *b = malloc(cap);
    if (!b) return NULL;
    b[0] = 0;
#define XAPP(...) do { int __n = snprintf(NULL, 0, __VA_ARGS__); \
        while (len + (size_t)__n + 1 > cap) { cap *= 2; b = realloc(b, cap); } \
        snprintf(b + len, cap - len, __VA_ARGS__); len += (size_t)__n; } while (0)
    char cname[256];
    size_t ci = 0;
    for (const char *q = name; *q && ci + 1 < sizeof(cname); q++) {
        if (q[0] == ':' && q[1] == ':') { cname[ci++] = '_'; q++; } else cname[ci++] = *q;
    }
    cname[ci] = 0;
    XAPP("\n    extern %s %s(", vm_extern_c_type(ret_type), cname);
    if (param_count == 0) XAPP("void");
    for (int i = 0; i < param_count; i++) {
        StradaValue *pm = ast_arr_get(params, i);
        XAPP("%s%s", i ? ", " : "", vm_extern_c_type((int)ast_int(pm, "param_type")));
    }
    XAPP(");\n");
    for (int i = 0; i < param_count; i++) {
        StradaValue *pm = ast_arr_get(params, i);
        int pt = (int)ast_int(pm, "param_type");
        const char *pn = ast_str(pm, "name");
        if (vm_extern_is_intlike(pt)) XAPP("    %s __xa%d = (%s)strada_to_int(%s);\n", vm_extern_c_type(pt), i, vm_extern_c_type(pt), pn);
        else if (vm_extern_is_numlike(pt)) XAPP("    %s __xa%d = (%s)strada_to_num(%s);\n", vm_extern_c_type(pt), i, vm_extern_c_type(pt), pn);
        else XAPP("    char *__xa%d = strada_to_str(%s);\n", i, pn);
    }
    if (ret_type == 7) XAPP("    %s(", cname);
    else XAPP("    %s __xr = %s(", vm_extern_c_type(ret_type), cname);
    for (int i = 0; i < param_count; i++) {
        StradaValue *pm = ast_arr_get(params, i);
        int pt = (int)ast_int(pm, "param_type");
        if (!vm_extern_is_intlike(pt) && !vm_extern_is_numlike(pt) && pt != 3) XAPP("%s(void*)__xa%d", i ? ", " : "", i);
        else XAPP("%s__xa%d", i ? ", " : "", i);
    }
    XAPP(");\n");
    for (int i = 0; i < param_count; i++) {
        int pt = (int)ast_int(ast_arr_get(params, i), "param_type");
        if (!vm_extern_is_intlike(pt) && !vm_extern_is_numlike(pt)) XAPP("    free(__xa%d);\n", i);
    }
    if (ret_type == 7) XAPP("    return strada_new_undef();\n");
    else if (ret_type == 3) XAPP("    return __xr ? strada_new_str(__xr) : strada_new_undef();\n");
    else if (vm_extern_is_intlike(ret_type)) XAPP("    return strada_new_int((int64_t)__xr);\n");
    else if (vm_extern_is_numlike(ret_type)) XAPP("    return strada_new_num((double)__xr);\n");
    else XAPP("    return strada_new_int((int64_t)(intptr_t)__xr);\n");
#undef XAPP
    return b;
}

/* Line table: the source line each statement's bytecode starts at, for
 * caller(), stack traces and exception traces (vm_frame_line). */
static void vm_chunk_mark_line(VMChunk *c, int line) {
    if (!c || line <= 0) return;
    if (c->ln_count > 0) {
        if (c->ln_line[c->ln_count - 1] == line) return;
        if (c->ln_pc[c->ln_count - 1] == (uint32_t)c->code_len) { c->ln_line[c->ln_count - 1] = line; return; }
    }
    if (c->ln_count >= c->ln_cap) {
        int nc = c->ln_cap ? c->ln_cap * 2 : 32;
        c->ln_pc = realloc(c->ln_pc, (size_t)nc * sizeof(uint32_t));
        c->ln_line = realloc(c->ln_line, (size_t)nc * sizeof(int));
        c->ln_cap = nc;
    }
    c->ln_pc[c->ln_count] = (uint32_t)c->code_len;
    c->ln_line[c->ln_count] = line;
    c->ln_count++;
}
/* (defined near the top: $0 reads it) */

/* bless(X, ...): was X allocated by this call of the function, for
 * certain? A literal (`{...}`, `[...]`) or a reference to one of the
 * function's own `my` arrays / hashes (its slot starts empty at every call,
 * so the container in it was made during this one). OP_DZ_FRESH then tells
 * the VM that no frame further down can hold the object. Anything else (a
 * scalar that may have come from a parameter, a global) is not claimed. */
static int vm_bless_arg_is_fresh(CompCtx *ctx, StradaValue *arg) {
    arg = ast_deref(arg);
    if (!arg || STRADA_IS_TAGGED_INT(arg) || arg->type != STRADA_HASH) return 0;
    int t = (int)ast_int(arg, "type");
    if (t == NI_ANON_HASH || t == NI_ANON_ARRAY) return 1;
    if (t != NI_REF) return 0;
    const char *rt = ast_str(arg, "ref_type");
    if (!rt || !(strcmp(rt, "%") == 0 || strcmp(rt, "@") == 0 || strcmp(rt, "hash") == 0 || strcmp(rt, "array") == 0)) return 0;
    StradaValue *tg = ast_deref(ast_get(arg, "target"));
    if (!tg || STRADA_IS_TAGGED_INT(tg) || tg->type != STRADA_HASH || (int)ast_int(tg, "type") != NI_VARIABLE) return 0;
    const char *vn = ast_str(tg, "name");
    if (!vn || !vn[0]) return 0;
    /* main(int $argc, array @argv) gets the argument array itself */
    if (ctx->func_name && strcmp(ctx->func_name, "main") == 0) return 0;
    char sg = (strcmp(rt, "%") == 0 || strcmp(rt, "hash") == 0) ? '%' : '@';
    for (int i = ctx->local_count - 1; i >= 0; i--)
        if (ctx->local_sigils[i] == sg && ctx->local_names[i] && strcmp(ctx->local_names[i], vn) == 0) return 1;
    return 0;
}

/* The result of a call nothing keeps (`tk`, compiler/AST.strada tk_walk)
 * stays in a hidden local until its statement ends, so that an object in it
 * is destroyed then, as in Perl. */
static void vm_tk_hold(CompCtx *ctx) {
    if (ctx->tk_n >= 48 || ctx->local_count > 200) return;
    char nm[16];
    snprintf(nm, sizeof(nm), "__tk%d", ctx->tk_n);
    int slot = ctx_get_or_add_local(ctx, nm, '$');
    ctx->tk_slot[ctx->tk_n++] = slot;
    if (ctx->tk_n > ctx->tk_hi) ctx->tk_hi = ctx->tk_n;
    vm_chunk_emit(ctx->chunk, OP_DUP);
    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
}
/* Empties the held temporaries from number `from` on, the newest first. */
static void vm_tk_release(CompCtx *ctx, int from) {
    if (ctx->tk_n <= from) return;
    for (int k = ctx->tk_n - 1; k >= from; k--)
        if (ctx->tk_slot[k] < ctx->local_count)   /* (a scope that ended cleared its own) */
        emit_clear_locals_range(ctx->chunk, ctx->tk_slot[k], ctx->tk_slot[k] + 1);
    vm_chunk_emit(ctx->chunk, OP_DTOR_POLL);
}

static void compile_stmt_1(CompCtx *ctx, StradaValue *node);
/* The loop variable of a foreach into its element. */
static void emit_fe_writeback(CompCtx *ctx, LoopCtx *fl) {
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)fl->fe_arr);
    vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)fl->fe_idx);
    if (fl->fe_slot >= 0) { vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)fl->fe_slot); }
    else if (fl->fe_cap >= 0) { vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE); vm_chunk_emit_u16(ctx->chunk, (uint16_t)fl->fe_cap); }
    else { size_t gkw = vm_chunk_add_str_const(ctx->chunk, fl->fe_gkey); vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)gkw); }
    if (fl->fe_org >= 0) { vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)fl->fe_org); }
    int nargs = fl->fe_org >= 0 ? 4 : 3;
    if (fl->fe_gen >= 0) {
        /* (array, idx, value, org or undef, stamp[, undef when there is an org]) */
        if (fl->fe_org < 0) vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)fl->fe_gen);
        nargs = 5;
        if (fl->fe_org >= 0) { vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF); nargs = 6; }
    }
    vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_FE_WRITEBACK); vm_chunk_emit(ctx->chunk, (uint8_t)nargs);
    vm_chunk_emit(ctx->chunk, OP_POP);
}
/* 1 when a name that is no local or capture is a file-level `my`. */
static int vm_gkey_is_file_my(const char *gkey) {
    for (int i = 0; i < g_file_my_count; i++)
        if (g_file_my[i].sigil == '$' && strcmp(g_file_my[i].key, gkey) == 0) return 1;
    return 0;
}
static void compile_stmt_p(CompCtx *ctx, StradaValue *node);
static void compile_stmt(CompCtx *ctx, StradaValue *node) {
    if (ctx->is_synth_ctor != 0) {
        /* an inherited attribute's default is code of the class that
         * declares it (Parser: eval_package) */
        StradaValue *en = (node && !STRADA_IS_TAGGED_INT(node)) ? ast_deref(node) : NULL;
        const char *ep = (en && !STRADA_IS_TAGGED_INT(en) && en->type == STRADA_HASH) ? ast_str(en, "eval_package") : NULL;
        if (ep && ep[0]) {
            const char *saved_pkg = ctx->cur_package;
            ctx->cur_package = ep;
            compile_stmt_p(ctx, node);
            ctx->cur_package = saved_pkg;
            return;
        }
    }
    compile_stmt_p(ctx, node);
}
static void compile_stmt_p(CompCtx *ctx, StradaValue *node) {
    if (!g_prog_dtor || ctx->is_synth_ctor != 0) { compile_stmt_1(ctx, node); return; }
    uint8_t outer[256];
    memcpy(outer, ctx->stmt_hid, sizeof(outer));
    memset(ctx->stmt_hid, 0, sizeof(ctx->stmt_hid));
    int tk_from = ctx->tk_n;
    compile_stmt_1(ctx, node);
    StradaValue *n = (node && !STRADA_IS_TAGGED_INT(node)) ? ast_deref(node) : NULL;
    if (n && !STRADA_IS_TAGGED_INT(n) && n->type == STRADA_HASH && (int)ast_int(n, "type") != NI_RETURN_STMT) {
        int st = (int)ast_int(n, "type");
        vm_tk_release(ctx, tk_from);
        /* The statement's own temporaries (hidden locals named __x) would
         * keep what they hold alive until the block ends: empty them. Not
         * one an enclosing statement was already using, and not a variable
         * the statement declares, whatever its name (the parser makes
         * some: @__wlN, %__ahlN). */
        if (st != NI_DESTRUCTURE && st != NI_LOCAL_DECL) {
            const char *dn = (st == NI_VAR_DECL || st == NI_OUR_DECL) ? ast_str(n, "name") : NULL;
            int run = -1;
            for (int sl = 0; sl <= 256; sl++) {
                int hid = 0;
                if (sl < 256 && ctx->stmt_hid[sl] && !outer[sl]) {
                    const char *ln = ctx->local_names[sl];
                    hid = sl >= ctx->local_count ||
                          (ln && ln[0] == '_' && ln[1] == '_' && !(dn && strcmp(ln, dn) == 0));
                }
                if (hid && run < 0) run = sl;
                if (!hid && run >= 0) { emit_clear_locals_range(ctx->chunk, run, sl); run = -1; }
            }
        }
        vm_chunk_emit(ctx->chunk, OP_DTOR_POLL);
    }
    ctx->tk_n = tk_from;
    memcpy(ctx->stmt_hid, outer, sizeof(outer));   /* what the enclosing statement itself is using */
}
static void compile_stmt_1(CompCtx *ctx, StradaValue *node) {
    {
        StradaValue *ln_n = ast_deref(node);
        if (ln_n && !STRADA_IS_TAGGED_INT(ln_n) && ln_n->type == STRADA_HASH) {
            vm_chunk_mark_line(ctx->chunk, (int)ast_int(ln_n, "line"));
            if (ast_int(ln_n, "line") > 0) g_vm_cur_line = (int)ast_int(ln_n, "line");
        }
    }
    if (!node || STRADA_IS_TAGGED_INT(node)) return;
    node = ast_deref(node);
    if (!node || STRADA_IS_TAGGED_INT(node)) return;

    int type = (int)ast_int(node, "type");

    /* A generated constructor's named-argument loop
     *   while ($__i + 1 < scalar(@args)) { $self{$args[$__i]} = $args[$__i + 1]; $__i = $__i + 2; }
     * runs as one BUILTIN_CTOR_PAIRS; the loop itself stays behind it for
     * a key that is not a plain string. */
    if (type == NI_WHILE_STMT && ctx->is_synth_ctor == 1) {
        StradaValue *wc = ast_deref(ast_get(node, "condition"));
        StradaValue *wl = (wc && !STRADA_IS_TAGGED_INT(wc)) ? ast_deref(ast_get(wc, "left")) : NULL;
        StradaValue *wll = (wl && !STRADA_IS_TAGGED_INT(wl)) ? ast_deref(ast_get(wl, "left")) : NULL;
        int ss = ctx_find_local_sigil(ctx, "self", '%');
        int as = ctx_find_local_sigil(ctx, "args", '@');
        if (wll && !STRADA_IS_TAGGED_INT(wll) && (int)ast_int(wll, "type") == NI_VARIABLE &&
            strcmp(ast_str(wll, "name"), "__i") == 0 && ss >= 0 && as >= 0) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)ss);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)as);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN);
            vm_chunk_emit_u16(ctx->chunk, BUILTIN_CTOR_PAIRS);
            vm_chunk_emit(ctx->chunk, 2);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
            size_t cp_skip = emit_patch_u16(ctx);
            ctx->is_synth_ctor = 2;   /* the loop itself compiles normally */
            compile_stmt(ctx, node);
            ctx->is_synth_ctor = 1;
            patch_u16(ctx, cp_skip, (uint16_t)ctx->chunk->code_len);
            return;
        }
    }

    switch (type) {
    case NI_EXPR_STMT: {
        const char *fsn = ast_str(node, "fe_sync");
        if (fsn && fsn[0]) {
            for (LoopCtx *fl = ctx->loop_ctx; fl; fl = fl->parent)
                if (fl->fe_name && strcmp(fl->fe_name, fsn) == 0) { emit_fe_writeback(ctx, fl); break; }
            break;
        }
        compile_void_expr(ctx, ast_get(node, "expr"));
        break;
    }

    case NI_VAR_DECL: {
        const char *name = ast_str(node, "name");
        if (ast_int(node, "fe_exist") == 1) {
            /* `foreach $x (...)` over a list of references (al_foreach):
             * `my` for a lexical variable, `local` for a package's */
            StradaHash *xh = ast_deref(node)->value.hv;
            strada_hash_set(xh, "fe_exist", STRADA_MAKE_TAGGED_INT(0));
            int xs = ctx_find_local_sigil(ctx, name, '$');
            int xc = xs < 0 ? ctx_resolve_capture(ctx, name, '$') : -1;
            const char *xk = (xs < 0 && xc < 0) ? resolve_global_var_key_sig(ctx, name, '$') : NULL;
            if (xk && !vm_gkey_is_file_my(xk)) {
                strada_hash_set(xh, "type", STRADA_MAKE_TAGGED_INT(NI_LOCAL_DECL));
                compile_stmt_1(ctx, node);
                break;
            }
            int xt = xs >= 0 ? (xs < 256 ? ctx->local_types[xs] : 0) : xc >= 0 ? ctx->captures[xc].var_type : xk ? global_scalar_type(xk) : 0;
            if (xt == 1 || xt == 2) strada_hash_set(xh, "var_type", STRADA_MAKE_TAGGED_INT(xt));
        }
        const char *sigil = ast_str(node, "sigil");
        /* my $n = f() with f declared `array`: the count (Perl) */
        {
            /* my array $v = f(): declared an array, so f's list (called in
             * list context), though the variable is written with `$` */
            StradaValue *adi = ast_deref(ast_get(node, "init"));
            if (sigil && sigil[0] == '$' && (int)ast_int(node, "var_type") == AST_TYPE_ARRAY && adi && !STRADA_IS_TAGGED_INT(adi) &&
                adi->type == STRADA_HASH && vm_ucall_kind(ctx, adi) != 0 && ast_int(adi, "uc_ctx") == 0) {
                strada_hash_set(adi->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
                strada_hash_set(adi->value.hv, "uc_list", STRADA_MAKE_TAGGED_INT(1));
            }
        }
        if (sigil && sigil[0] == '$' && (int)ast_int(node, "var_type") != AST_TYPE_ARRAY && vm_call_returns_array(ctx, ast_get(node, "init"))) vm_sc_replace(node, "init");
        /* The new variable is in scope only after this statement (Perl):
         * `my $x = $x + 1` reads the outer / previous $x, so the slot is
         * added after the initializer compiles. */
        int vt = (sigil[0] == '$') ? (int)ast_int(node, "var_type") : 0;
        uint8_t ltype = (vt == 1 || vt == 2) ? (uint8_t)vt : 0;
        StradaValue *init = ast_get(node, "init");

        if (sigil[0] == '@') {
            compile_array_init_expr(ctx, node, init, 1);
        } else if (sigil[0] == '%') {
            compile_hash_init_expr(ctx, node, init, 1);
        } else if (init && !STRADA_IS_TAGGED_INT(init) && (int)ast_int(init, "type") == NI_ANON_HASH &&
                   ast_int(init, "is_empty_list") == 1) {
            /* my $x = (): undef */
            emit_default_scalar_init(ctx, vt);
        } else if (init && !STRADA_IS_TAGGED_INT(init) && vt == 1 && vm_try_char_code(ctx, init)) {
            /* my int $c = '(' */
        } else if (init && !STRADA_IS_TAGGED_INT(init) && vm_is_splice_call(init)) {
            /* my $x = splice(...): scalar context is the last removed element */
            compile_expr(ctx, init);
            if (ast_int(init, "scalar_ctx") != 1) vm_chunk_emit(ctx->chunk, OP_ARRAY_POP);
            if (ltype != 0) emit_scalar_type_coerce(ctx, ltype);
        } else if (init && !STRADA_IS_TAGGED_INT(init)) {
            if (ltype == 1) vm_int_wrap_prep(ctx, init);
            compile_expr(ctx, init);
            if (ltype == 1 && vm_typed_int_arith(ctx, init)) {
                vm_chunk_emit(ctx->chunk, OP_CAST_ASSIGN_INT);
            } else if (ltype != 0 && infer_expr_scalar_type(init) != ltype && !(ltype == 1 && vm_bit_root_typed(ctx, init))) {
                emit_scalar_type_coerce(ctx, ltype);
            }
        } else if (ast_str(node, "struct_name") && ast_str(node, "struct_name")[0]) {
            /* my StructType $v; -- the VM models a C struct as a hash of its
             * fields ($v->x = 1 / $v->x) */
            vm_emit_struct_new(ctx, ast_str(node, "struct_name"));
        } else {
            emit_default_scalar_init(ctx, vt);
        }
        /* `my $c` twice in one block is an error (compiled Semantic) */
        if (ctx->scope_depth > 0 && name && !(name[0] == '_' && name[1] == '_')) {
            int rd_lo = ctx->scope_saved_lc[ctx->scope_depth - 1];
            for (int ri = ctx->local_count - 1; ri >= rd_lo && ri >= 0; ri--) {
                if (ctx->local_sigils[ri] == sigil[0] && ctx->local_names[ri] && strcmp(ctx->local_names[ri], name) == 0) {
                    fprintf(stderr, "VM compile error (%s): variable '%s%s' already declared in this scope\n",
                            vm_ce_at((int)ast_int(node, "line")), sigil, name);
                    ctx->errors++;
                    break;
                }
            }
            /* ... and so is a parameter's name in the function's own block */
            for (int ri = 0; g_vm_check_calls && ctx->scope_depth == 1 && ri < ctx->param_locals && ri < rd_lo; ri++) {
                if (ctx->local_sigils[ri] == sigil[0] && ctx->local_names[ri] && strcmp(ctx->local_names[ri], name) == 0) {
                    fprintf(stderr, "VM compile error (%s): variable '%s%s' redeclares parameter '%s%s'\n",
                            vm_ce_at((int)ast_int(node, "line")), sigil, name, sigil, name);
                    ctx->errors++;
                    break;
                }
            }
        }
        int slot = ctx_add_local(ctx, name, sigil[0]);
        if (slot >= 0 && slot < 256 && ast_str(node, "struct_name") && ast_str(node, "struct_name")[0])
            ctx->local_struct[slot] = ast_str(node, "struct_name");
        if (slot >= 0) ctx->local_types[slot] = ltype;
        if (ctx->may_box_locals) {
            vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
        }
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
        break;
    }

    case NI_OUR_DECL: {
        /* our variable — use global registry (package-qualified when non-main) */
        const char *name = ast_str(node, "name");
        const char *sigil = ast_str(node, "sigil");
        /* my $n = f() with f declared `array`: the count (Perl) */
        {
            /* my array $v = f(): declared an array, so f's list (called in
             * list context), though the variable is written with `$` */
            StradaValue *adi = ast_deref(ast_get(node, "init"));
            if (sigil && sigil[0] == '$' && (int)ast_int(node, "var_type") == AST_TYPE_ARRAY && adi && !STRADA_IS_TAGGED_INT(adi) &&
                adi->type == STRADA_HASH && vm_ucall_kind(ctx, adi) != 0 && ast_int(adi, "uc_ctx") == 0) {
                strada_hash_set(adi->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
                strada_hash_set(adi->value.hv, "uc_list", STRADA_MAKE_TAGGED_INT(1));
            }
        }
        if (sigil && sigil[0] == '$' && (int)ast_int(node, "var_type") != AST_TYPE_ARRAY && vm_call_returns_array(ctx, ast_get(node, "init"))) vm_sc_replace(node, "init");
        const char *pkg = ast_str(node, "package");
        StradaValue *init = ast_get(node, "init");

        char qbuf[256];
        const char *qname = name;
        if (pkg && pkg[0] && strcmp(pkg, "main") != 0 && !strchr(name, ':')) {
            snprintf(qbuf, sizeof(qbuf), "%s::%s", pkg, name);
            qname = qbuf;
        } else if (strncmp(name, "main::", 6) == 0) {
            qname = name + 6;
        }
        if (sigil && sigil[0] == '$') note_typed_global(qname, (int)ast_int(node, "var_type"));
        /* `our @x` / `our %x`: "@x" / "Pkg::@x" (resolve_global_var_key_sig) */
        char sqbuf[300];
        if (sigil && (sigil[0] == '@' || sigil[0] == '%')) {
            const char *last = strrchr(qname, ':');
            if (last && last > qname && last[-1] == ':')
                snprintf(sqbuf, sizeof(sqbuf), "%.*s%c%s", (int)(last + 1 - qname), qname, sigil[0], last + 1);
            else
                snprintf(sqbuf, sizeof(sqbuf), "%c%s", sigil[0], qname);
            qname = sqbuf;
        }

        register_our_var(qname);

        size_t key_idx = vm_chunk_add_str_const(ctx->chunk, qname);

        if (sigil[0] == '@') {
            compile_array_init_expr(ctx, node, init, 1);
        } else if (sigil[0] == '%') {
            compile_hash_init_expr(ctx, node, init, 1);
        } else if (init && !STRADA_IS_TAGGED_INT(init) && global_scalar_type(qname)) {
            compile_typed_global_rhs(ctx, global_scalar_type(qname), init);
        } else if (init && !STRADA_IS_TAGGED_INT(init)) {
            compile_expr(ctx, init);
        } else {
            /* `our int $n;` holds its type's empty value (0, 0.0, ""), like
             * `my int $n;`; OP_INIT_GLOBAL keeps a value already there */
            emit_default_scalar_init(ctx, (sigil[0] == '$') ? ast_int(node, "var_type") : 0);
        }
        vm_chunk_emit(ctx->chunk, (init && !STRADA_IS_TAGGED_INT(init)) ? OP_STORE_GLOBAL : OP_INIT_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
        if (sigil && sigil[0] && ctx->our_hide_n < 32) {
            int sl = -1;
            for (int i = ctx->local_count - 1; i >= 0 && sl < 0; i--)
                if (ctx->local_sigils[i] == sigil[0] && strcmp(ctx->local_names[i], name) == 0) sl = i;
            if (sl >= 0 || ctx->is_closure) {
                int hn = ctx->our_hide_n++;
                ctx->our_hide[hn].name = strdup(name);
                ctx->our_hide[hn].sigil = sigil[0];
                ctx->our_hide[hn].slot = sl;
                ctx->our_hide[hn].saved = sl >= 0 ? ctx->local_names[sl] : NULL;
                if (sl >= 0) ctx->local_names[sl] = vm_hidden_name;
            }
        }
        break;
    }

    case NI_LOCAL_DECL: {
        const char *name = ast_str(node, "name");
        StradaValue *init = ast_get(node, "init");

        if (ast_int(node, "is_hash_elem") == 1) {
            int ld = ctx->assign_depth++;
            char hbuf[32], kbuf[32];
            snprintf(hbuf, sizeof(hbuf), "__lhh%d", ld);
            snprintf(kbuf, sizeof(kbuf), "__lhk%d", ld);
            int h_slot = ctx_get_or_add_local(ctx, hbuf, '$');
            int k_slot = ctx_get_or_add_local(ctx, kbuf, '$');

            /* local $r->{k}, $a[i], ...: name is a scalar holding the container's reference */
            char h_sg = ast_int(node, "elem_ref") == 1 ? '$' : '%';
            int h_local = ctx_find_local_sigil(ctx, name, h_sg);
            if (h_local >= 0) {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)h_local);
            } else {
                int h_cap = ctx_resolve_capture(ctx, name, h_sg);
                if (h_cap >= 0) {
                    vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)h_cap);
                } else {
                    char lgbuf[256];
                    const char *hkey_name = normalize_local_global_key(ctx, name, ast_str(node, "our_key"), lgbuf, sizeof(lgbuf));
                    size_t hk = vm_chunk_add_str_const(ctx->chunk, hkey_name);
                    vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)hk);
                }
            }
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)h_slot);

            compile_expr(ctx, ast_get(node, "hash_key"));
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)h_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
            vm_chunk_emit(ctx->chunk, OP_SAVE_HASH_ELEM);

            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)h_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)k_slot);
            if (init && !STRADA_IS_TAGGED_INT(init)) {
                compile_expr(ctx, init);
            } else {
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
            }
            vm_chunk_emit(ctx->chunk, ast_int(node, "is_arr_elem") == 1 ? OP_ARRAY_SET : OP_HASH_SET);

            ctx_push_local_restore(ctx, "__HASH_ELEM__");
            ctx->assign_depth--;
            break;
        }

        {
            const char *lsig = ast_str(node, "sigil");
            char lsc = (lsig && lsig[0]) ? lsig[0] : '$';
            if (g_vm_check_calls && strcmp(name, "_") != 0 &&
                (ctx_find_local_sigil(ctx, name, lsc) >= 0 || ctx_resolve_capture(ctx, name, lsc) >= 0)) {
                fprintf(stderr, "VM compile error (%s): Can't localize lexical variable %c%s\n",
                        vm_ce_at((int)ast_int(node, "line")), lsc, name);
                ctx->errors++;
                break;
            }
        }
        char lbuf[256];
        const char *lkey = normalize_local_global_key(ctx, name, ast_str(node, "our_key"), lbuf, sizeof(lbuf));
        size_t key_idx = vm_chunk_add_str_const(ctx->chunk, lkey);

        /* The new value first (`local $x = $x . "a"` reads the old one),
         * then save the current one and store */
        int has_init = init && !STRADA_IS_TAGGED_INT(init);
        if (has_init && global_scalar_type(lkey)) {
            compile_typed_global_rhs(ctx, global_scalar_type(lkey), init);
        } else if (has_init) {
            compile_expr(ctx, init);
        } else if (global_scalar_type(lkey)) {
            emit_push_int(ctx->chunk, 0);
            has_init = 1;
        } else {
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        }
        vm_chunk_emit(ctx->chunk, OP_SAVE_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
        vm_chunk_emit(ctx->chunk, has_init ? OP_STORE_GLOBAL : OP_INIT_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);

        /* Track for restore on scope exit / return */
        ctx_push_local_restore(ctx, lkey);
        break;
    }

    case NI_CONST_DECL: {
        /* const — a program-wide named value. The decl is compiled inside
         * __globals_init (consts live in the program's globals list) while
         * references compile inside other functions as plain $NAME variables,
         * so a local slot is invisible to them: store to the global registry
         * and register the name for the variable-load fallback. */
        const char *name = ast_str(node, "name");
        register_const_var(name);
        if ((int)ast_int(node, "var_type") == 1) note_typed_global(name, 1);
        StradaValue *init = ast_get(node, "init");
        if (init && !STRADA_IS_TAGGED_INT(init)) {
            compile_expr(ctx, init);
        } else {
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 0);
        }
        size_t key_idx = vm_chunk_add_str_const(ctx->chunk, name);
        vm_chunk_emit(ctx->chunk, (init && !STRADA_IS_TAGGED_INT(init)) ? OP_STORE_GLOBAL : OP_INIT_GLOBAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)key_idx);
        break;
    }

    case NI_RETURN_STMT: {
        StradaValue *val = ast_get(node, "value");
        int ret_type = ctx->chunk ? ctx->chunk->return_type : 0;
        StradaValue *rvd = ast_deref(val);
        int rform = (int)ast_int(node, "ret_form");
        if (ret_type == 6 /* scalar, the default */ || ret_type == 25 /* dynamic */) {
            /* Perl's return rules (ast_return_form): a list-form return is
             * read by the caller's context (BUILTIN_RET_LIST); a one-value
             * return needs nothing; `return f()` passes f's result on,
             * called in this function's own context. */
            int has_val = rvd && !STRADA_IS_TAGGED_INT(rvd) && rvd->type == STRADA_HASH;
            if (!has_val || rform == 8) {
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                emit_push_int(ctx->chunk, 8);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_RET_LIST);
                vm_chunk_emit(ctx->chunk, 2);
                emit_try_unwind_for_return(ctx);
                vm_chunk_emit(ctx->chunk, OP_RETURN);
                break;
            }
            size_t rev_else = 0;
            StradaValue *rone = ast_deref(ast_get(node, "ret_one"));
            int rone_call = rform == 2 && rone && !STRADA_IS_TAGGED_INT(rone) && rone->type == STRADA_HASH;   /* return (A, f()) */
            if (rform == 9 || rform == 10 || rform == 11 || rone_call) {
                /* return reverse(LIST): to a scalar caller the text reversed */
                vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
                emit_push_int(ctx->chunk, 10);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_RET_LIST);   /* 10: does the caller want a list? */
                vm_chunk_emit(ctx->chunk, 2);
                vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
                rev_else = emit_patch_u16(ctx);
                if (rform == 10 || rform == 11 || rone_call) {
                    compile_expr(ctx, rone);
                } else {
                strada_hash_set(rvd->value.hv, "scalar_ctx", STRADA_MAKE_TAGGED_INT(1));
                compile_expr(ctx, val);
                strada_hash_set(rvd->value.hv, "scalar_ctx", STRADA_MAKE_TAGGED_INT(0));
                }
                emit_try_unwind_for_return(ctx);
                vm_chunk_emit(ctx->chunk, OP_RETURN);
                patch_u16(ctx, rev_else, (uint16_t)ctx->chunk->code_len);
                rform = 1;
            }
            /* a builtin's array (core::pipe(), each(%h)) is its list */
            if (rform == 4 && (int)ast_int(rvd, "type") == NI_CALL && vm_ucall_kind(ctx, rvd) == 0 && !vm_is_item_builtin(ctx, rvd) && vm_array_flatten_kind(ctx, rvd) != 0) rform = 1;
            if (rform == 1 || rform == 2 || rform == 3) {
                int rl_argc = 2;
                if ((int)ast_int(rvd, "type") == NI_BINARY_OP) (void)vm_array_flatten_kind(ctx, rvd);   /* return (5) x 3 */
                if (rform == 3) compile_expr(ctx, val);
                else compile_expr_in_ctx(ctx, val, 1);
                emit_push_int(ctx->chunk, rform == 1 ? (rform | vm_ret_live(ctx, rvd)) : rform);
                if (rform == 2) {
                    /* (a, b, @c): a scalar caller gets scalar(@c) */
                    /* (also a map, keys, reverse ...: parser_ret_last) */
                    StradaValue *rtail = ast_deref(ast_get(node, "ret_tail"));
                    if (rtail && !STRADA_IS_TAGGED_INT(rtail) && rtail->type == STRADA_HASH) {
                        compile_expr(ctx, rtail);
                        rl_argc = 3;
                    }
                }
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_RET_LIST);
                vm_chunk_emit(ctx->chunk, (uint8_t)rl_argc);
                emit_try_unwind_for_return(ctx);
                vm_chunk_emit(ctx->chunk, OP_RETURN);
                break;
            }
            if (rform == 4 && vm_ucall_kind(ctx, rvd) != 0) {
                strada_hash_set(rvd->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
                strada_hash_set(rvd->value.hv, "uc_pass", STRADA_MAKE_TAGGED_INT(1));
            }
        }
        if (rvd && !STRADA_IS_TAGGED_INT(rvd) && rvd->type == STRADA_HASH &&
            (int)ast_int(rvd, "type") == NI_ANON_HASH && ast_int(rvd, "is_empty_list") == 1 &&
            ret_type != AST_TYPE_ARRAY && ret_type != AST_TYPE_HASH_RET) {
            /* return () from a scalar function: undef (compiled Semantic) */
            val = NULL;
        } else if ((ret_type == 1 || ret_type == 2) && vm_has_named_array_branch(rvd)) {
            compile_num_ret(ctx, val);
            emit_scalar_type_coerce(ctx, ret_type);
            emit_try_unwind_for_return(ctx);
            vm_chunk_emit(ctx->chunk, OP_RETURN);
            break;
        } else if (ret_type != AST_TYPE_ARRAY && ret_type != AST_TYPE_HASH_RET && ret_type != 7 && ret_type != 25 /* void, dynamic */
                   && vm_has_empty_list_branch(rvd)) {
            /* return C ? X : () from a scalar function: the `()` branch is
             * undef, as a bare `return ()` is */
            compile_empty_list_as(ctx, val, 1);
            emit_scalar_type_coerce(ctx, ret_type);
            emit_try_unwind_for_return(ctx);
            vm_chunk_emit(ctx->chunk, OP_RETURN);
            break;
        } else if (ret_type == AST_TYPE_ARRAY && vm_has_empty_list_branch(rvd)) {
            /* return () / return C ? LIST : () from an array function: `()`
             * is an empty array. As an empty hash the caller could not tell
             * it from one hash value. */
            compile_empty_list_as_array(ctx, val);
            emit_array_fn_ret(ctx, rform, 0);
            emit_try_unwind_for_return(ctx);
            vm_chunk_emit(ctx->chunk, OP_RETURN);
            break;
        }
        if (ret_type == AST_TYPE_ARRAY && vm_is_plain_value_node(rvd)) {
            /* one plain value from an array function: a one-item list */
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, 4);
            vm_chunk_emit(ctx->chunk, OP_DUP);
            compile_expr(ctx, val);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);
            emit_array_fn_ret(ctx, 2, 0);
            emit_try_unwind_for_return(ctx);
            vm_chunk_emit(ctx->chunk, OP_RETURN);
            break;
        }
        if (val && !STRADA_IS_TAGGED_INT(val) && (val->type == STRADA_HASH || val->type == STRADA_REF)) {
            int can_tc = (!ctx->try_ctx && ctx->local_restore_count == 0 && g_vm_no_tail_calls != 1);
            if (ret_type == AST_TYPE_ARRAY && rvd && !STRADA_IS_TAGGED_INT(rvd) && rvd->type == STRADA_HASH && vm_ucall_kind(ctx, rvd) != 0) {
                /* return f() from an array function: f in this function's
                 * own context; what comes back is this function's list */
                strada_hash_set(rvd->value.hv, "uc_ctx", STRADA_MAKE_TAGGED_INT(2));
                strada_hash_set(rvd->value.hv, "uc_pass", STRADA_MAKE_TAGGED_INT(1));
            }
            StradaValue *vn = can_tc ? ast_deref(val) : NULL;
            int is_direct_call = (vn && !STRADA_IS_TAGGED_INT(vn) && (int)ast_int(vn, "type") == NI_CALL);
            ctx->tail_call_end = (size_t)-1;
            if (ret_type == 1) vm_int_wrap_prep(ctx, val);
            compile_expr(ctx, val);
            if (is_direct_call && ctx->tail_call_end == ctx->chunk->code_len &&
                ctx->chunk->code_len >= 4 && ctx->chunk->code[ctx->chunk->code_len - 4] == OP_CALL) {
                uint16_t cfidx = (uint16_t)ctx->chunk->code[ctx->chunk->code_len - 3] |
                                 ((uint16_t)ctx->chunk->code[ctx->chunk->code_len - 2] << 8);
                VMChunk *cc = (cfidx < ctx->prog->func_count) ? &ctx->prog->funcs[cfidx] : NULL;
                if (cc && (g_vm_no_tail_calls == 0 || cc == ctx->chunk) && (ret_type == 0 || cc == ctx->chunk || cc->return_type == ret_type)) {
                    ctx->chunk->code[ctx->chunk->code_len - 4] = OP_TAIL_CALL;
                    break;
                }
            }
            if (ret_type == 1 && vm_typed_int_arith(ctx, val)) vm_chunk_emit(ctx->chunk, OP_CAST_ASSIGN_INT);
            else emit_scalar_type_coerce(ctx, ret_type);
            if (ret_type == AST_TYPE_ARRAY) emit_array_fn_ret(ctx, rform, vm_ret_live(ctx, rvd));
            if (ret_type == AST_TYPE_HASH_RET) {
                /* a `hash` function called as a list item gives its pairs,
                 * and the hash itself where one value is wanted */
                emit_push_int(ctx->chunk, 9);
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_RET_LIST);
                vm_chunk_emit(ctx->chunk, 2);
            }
        } else if (ret_type == AST_TYPE_ARRAY) {
            /* `return;` in an `array` function: the empty list (it was
             * undef, which the caller read as one item) */
            vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
            vm_chunk_emit_u32(ctx->chunk, 0);
            emit_array_fn_ret(ctx, 1, 0);
        } else {
            vm_chunk_emit(ctx->chunk, OP_PUSH_UNDEF);
        }
        /* Unwind any enclosing try/finally blocks and local saves in LIFO order */
        emit_try_unwind_for_return(ctx);
        vm_chunk_emit(ctx->chunk, OP_RETURN);
        break;
    }

    case NI_IF_STMT: {
        size_t else_patch = emit_cond_jmp_false(ctx, ast_get(node, "condition"));

        compile_block(ctx, ast_get(node, "then_block"));

        StradaValue *elsif_conds = ast_get(node, "elsif_conditions");
        StradaValue *elsif_blocks = ast_get(node, "elsif_blocks");
        int elsif_count = (int)ast_int(node, "elsif_count");

        size_t *end_patches = malloc((size_t)(elsif_count + 2) * sizeof(size_t));
        int end_patch_count = 0;

        vm_chunk_emit(ctx->chunk, OP_JMP);
        end_patches[end_patch_count++] = emit_patch_u16(ctx);

        patch_u16(ctx, else_patch, (uint16_t)ctx->chunk->code_len);

        for (int i = 0; i < elsif_count; i++) {
            size_t next_patch = emit_cond_jmp_false(ctx, ast_arr_get(elsif_conds, i));
            compile_block(ctx, ast_arr_get(elsif_blocks, i));
            vm_chunk_emit(ctx->chunk, OP_JMP);
            end_patches[end_patch_count++] = emit_patch_u16(ctx);
            patch_u16(ctx, next_patch, (uint16_t)ctx->chunk->code_len);
        }

        StradaValue *else_block = ast_get(node, "else_block");
        if (else_block && !STRADA_IS_TAGGED_INT(else_block)) {
            compile_block(ctx, else_block);
        }

        for (int i = 0; i < end_patch_count; i++) {
            patch_u16(ctx, end_patches[i], (uint16_t)ctx->chunk->code_len);
        }
        free(end_patches);
        break;
    }

    case NI_WHILE_STMT: {
        LoopCtx lctx = {0};
        lctx.parent = ctx->loop_ctx;
        lctx.tk_base = ctx->tk_n;
        lctx.local_restore_depth = ctx->local_restore_count;
        lctx.break_local_count = ctx->local_count;
        lctx.next_local_count = ctx->local_count;
        lctx.redo_local_count = ctx->local_count;
        const char *wlabel = ast_str(node, "label");
        if ((!wlabel || !wlabel[0]) && ctx->pending_loop_label && ctx->pending_loop_label[0]) {
            wlabel = ctx->pending_loop_label;
            ctx->pending_loop_label = NULL;
        }
        if (wlabel && wlabel[0]) {
            lctx.label = wlabel;
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, wlabel);
            lbl->offset = ctx->chunk->code_len;
            lbl->has_offset = 1;
            lbl->actual_local_count = ctx->local_count;
            lbl->has_actual_lc = 1;
        }
        ctx->loop_ctx = &lctx;

        /* while ($s =~ /re/g): the match position lives for this loop
         * (compiled: a size_t __gpos_N per while statement) */
        StradaValue *wcond = ast_deref(ast_get(node, "condition"));
        int gpos_slot = -1;
        if (wcond && !STRADA_IS_TAGGED_INT(wcond) && (int)ast_int(wcond, "type") == NI_REGEX_MATCH) {
            const char *wfl = ast_str(wcond, "flags");
            if (wfl && strchr(wfl, 'g')) {
                gpos_slot = ctx_add_local(ctx, "__gpos", '$');
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 0);
                emit_reset_store_local(ctx, gpos_slot);
            }
        }

        size_t loop_top = ctx->chunk->code_len;
        lctx.continue_target = loop_top; /* next jumps to loop_top to re-check condition */

        size_t exit_patch;
        if (gpos_slot >= 0) {
            compile_regex_g_cond(ctx, wcond, gpos_slot);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            exit_patch = emit_patch_u16(ctx);
        } else {
            exit_patch = emit_cond_jmp_false(ctx, ast_get(node, "condition"));
        }

        vm_tk_release(ctx, lctx.tk_base);   /* the condition's, before the body (Perl) */
        /* redo jumps here — after condition check, at body start */
        lctx.redo_target = ctx->chunk->code_len;

        compile_block(ctx, ast_get(node, "body"));

        /* Patch next jumps to here (re-evaluate condition) */
        for (int i = 0; i < lctx.next_count; i++) {
            patch_u16(ctx, lctx.next_patches[i], (uint16_t)ctx->chunk->code_len);
        }

        vm_chunk_emit(ctx->chunk, OP_JMP);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);

        patch_u16(ctx, exit_patch, (uint16_t)ctx->chunk->code_len);

        /* Patch break jumps */
        for (int i = 0; i < lctx.break_count; i++) {
            patch_u16(ctx, lctx.break_patches[i], (uint16_t)ctx->chunk->code_len);
        }

        loop_free_patches(&lctx);
        ctx->loop_ctx = lctx.parent;
        break;
    }

    case NI_DO_WHILE_STMT: {
        LoopCtx lctx = {0};
        lctx.parent = ctx->loop_ctx;
        lctx.tk_base = ctx->tk_n;
        lctx.local_restore_depth = ctx->local_restore_count;
        lctx.break_local_count = ctx->local_count;
        lctx.next_local_count = ctx->local_count;
        lctx.redo_local_count = ctx->local_count;
        const char *dlabel = ast_str(node, "label");
        if ((!dlabel || !dlabel[0]) && ctx->pending_loop_label && ctx->pending_loop_label[0]) {
            dlabel = ctx->pending_loop_label;
            ctx->pending_loop_label = NULL;
        }
        if (dlabel && dlabel[0]) {
            lctx.label = dlabel;
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, dlabel);
            lbl->offset = ctx->chunk->code_len;
            lbl->has_offset = 1;
            lbl->actual_local_count = ctx->local_count;
            lbl->has_actual_lc = 1;
        }
        ctx->loop_ctx = &lctx;

        size_t loop_top = ctx->chunk->code_len;
        lctx.redo_target = loop_top;

        compile_block(ctx, ast_get(node, "body"));

        /* Patch next jumps to condition check */
        for (int i = 0; i < lctx.next_count; i++) {
            patch_u16(ctx, lctx.next_patches[i], (uint16_t)ctx->chunk->code_len);
        }

        compile_expr(ctx, ast_get(node, "condition"));
        vm_tk_release(ctx, lctx.tk_base);
        vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);

        for (int i = 0; i < lctx.break_count; i++) {
            patch_u16(ctx, lctx.break_patches[i], (uint16_t)ctx->chunk->code_len);
        }

        loop_free_patches(&lctx);
        ctx->loop_ctx = lctx.parent;
        break;
    }

    case NI_FOR_STMT: {
        int saved_for_lc = ctx->local_count;
        const char *flabel = ast_str(node, "label");
        if ((!flabel || !flabel[0]) && ctx->pending_loop_label && ctx->pending_loop_label[0]) {
            flabel = ctx->pending_loop_label;
            ctx->pending_loop_label = NULL;
        }
        if (flabel && flabel[0]) {
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, flabel);
            lbl->offset = ctx->chunk->code_len;
            lbl->has_offset = 1;
            lbl->actual_local_count = ctx->local_count;
            lbl->has_actual_lc = 1;
        }
        ctx_push_scope(ctx, (void *)ast_deref(node), saved_for_lc);
        StradaValue *init = ast_get(node, "init");
        if (init && !STRADA_IS_TAGGED_INT(init)) compile_stmt(ctx, init);

        LoopCtx lctx = {0};
        lctx.parent = ctx->loop_ctx;
        lctx.tk_base = ctx->tk_n;
        lctx.local_restore_depth = ctx->local_restore_count;
        lctx.break_local_count = ctx->local_count;
        lctx.next_local_count = ctx->local_count;
        lctx.redo_local_count = ctx->local_count;
        if (flabel && flabel[0]) lctx.label = flabel;
        ctx->loop_ctx = &lctx;

        size_t loop_top = ctx->chunk->code_len;

        StradaValue *cond = ast_get(node, "condition");
        StradaValue *step = ast_get(node, "update");
        if (!step) step = ast_get(node, "step");
        int fuse_slot = -1, fuse_kind = 0, fuse_bslot = -1;
        int32_t fuse_imm = 0;
        int can_fuse = (cond && !STRADA_IS_TAGGED_INT(cond) && step && !STRADA_IS_TAGGED_INT(step) &&
                        match_for_loop_fuse(ctx, cond, step, &fuse_slot, &fuse_kind, &fuse_imm, &fuse_bslot));
        size_t exit_patch;
        if (cond && !STRADA_IS_TAGGED_INT(cond)) {
            exit_patch = emit_cond_jmp_false(ctx, cond);
        } else {
            emit_push_int(ctx->chunk, 1);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            exit_patch = emit_patch_u16(ctx);
        }

        if (cond && !STRADA_IS_TAGGED_INT(cond)) vm_tk_release(ctx, lctx.tk_base);
        /* redo jumps here — body start */
        size_t body_start = ctx->chunk->code_len;
        lctx.redo_target = body_start;

        compile_block(ctx, ast_get(node, "body"));

        /* next jumps to step */
        for (int i = 0; i < lctx.next_count; i++) {
            patch_u16(ctx, lctx.next_patches[i], (uint16_t)ctx->chunk->code_len);
        }

        if (can_fuse) {
            if (fuse_kind == 2) {
                vm_chunk_emit(ctx->chunk, OP_INCR_LT_LOCAL_JMP_T);
                vm_chunk_emit_u16(ctx->chunk, ctx_step_slot(ctx, fuse_slot));
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)fuse_bslot);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)body_start);
            } else {
                vm_chunk_emit(ctx->chunk, (fuse_kind == 0) ? OP_INCR_LT_I32_JMP_T : OP_INCR_LE_I32_JMP_T);
                vm_chunk_emit_u16(ctx->chunk, ctx_step_slot(ctx, fuse_slot));
                vm_chunk_emit_u32(ctx->chunk, (uint32_t)fuse_imm);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)body_start);
            }
        } else {
            if (step && !STRADA_IS_TAGGED_INT(step)) {
                int step_tk = ctx->tk_n;
                compile_void_expr(ctx, step);
                vm_tk_release(ctx, step_tk);
            }

            vm_chunk_emit(ctx->chunk, OP_JMP);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);
        }

        patch_u16(ctx, exit_patch, (uint16_t)ctx->chunk->code_len);

        for (int i = 0; i < lctx.break_count; i++) {
            patch_u16(ctx, lctx.break_patches[i], (uint16_t)ctx->chunk->code_len);
        }

        loop_free_patches(&lctx);
        ctx->loop_ctx = lctx.parent;
        ctx_pop_scope(ctx);
        emit_clear_locals_range(ctx->chunk, saved_for_lc, ctx->local_count);
        ctx->local_count = saved_for_lc;
        break;
    }

    case NI_FOREACH_STMT: {
        /* foreach my $var (@array) { body } */
        const char *var_name = ast_str(node, "var_name");
        StradaValue *var_decl = ast_deref(ast_get(node, "var_decl"));
        int is_lex_var = (var_decl && !STRADA_IS_TAGGED_INT(var_decl) && var_decl->type == STRADA_HASH);
        const char *vname = (var_name && var_name[0]) ? var_name : "_";
        StradaValue *array_expr = ast_get(node, "array");
        {
            /* foreach (C ? LIST : LIST): each branch is a list of its own
             * (a scalar branch iterated zero times) */
            StradaValue *ft = ast_deref(array_expr);
            if (ft && !STRADA_IS_TAGGED_INT(ft) && ft->type == STRADA_HASH && (int)ast_int(ft, "type") == NI_TERNARY)
                strada_hash_set(ft->value.hv, "list_tern", STRADA_MAKE_TAGGED_INT(1));
        }

        /* foreach my $x (A..B) with int-typed bounds (the compiled backend's
         * native-loop rule) counts in a hidden local instead of building the
         * list: stack [A, B] here, stored as __fe_i / __fe_arr below. */
        int fe_range = 0;
        {
            StradaValue *rn = ast_deref(array_expr);
            if (is_lex_var && strcmp(vname, "_") != 0 && rn && !STRADA_IS_TAGGED_INT(rn) && (int)ast_int(rn, "type") == NI_RANGE) {
                StradaValue *ra = ast_get(rn, "start"), *rb = ast_get(rn, "end");
                if (ctx_expr_is_int(ctx, ra) && ctx_expr_is_int(ctx, rb) &&
                    !ctx_is_rawint_param(ctx, ra) && !ctx_is_rawint_param(ctx, rb)) {
                    fe_range = 1;
                    compile_expr(ctx, ra);
                    vm_chunk_emit(ctx->chunk, OP_CAST_INT);
                    compile_expr(ctx, rb);
                    vm_chunk_emit(ctx->chunk, OP_CAST_INT);
                }
            }
        }

        /* Compile array */
        int fe_ucall = 0;
        if (!fe_range) {
            fe_ucall = compile_ucall_as_list(ctx, array_expr);
            if (fe_ucall == 0) compile_expr_in_ctx(ctx, array_expr, 1);
        }
        if (!fe_range && fe_ucall != 1) {
            /* a call returning a plain scalar is a one-element list (Perl) */
            StradaValue *fe_ae = ast_deref(array_expr);
            int fe_aet = (fe_ae && !STRADA_IS_TAGGED_INT(fe_ae)) ? (int)ast_int(fe_ae, "type") : 0;
            if (fe_aet == NI_CALL || fe_aet == NI_METHOD_CALL || fe_aet == NI_CLOSURE_CALL || fe_aet == NI_DYN_METHOD_CALL) {
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_FE_LISTIFY);
                vm_chunk_emit(ctx->chunk, 1);
            }
        }

        /* Non-lexical loop variables resolve to existing local/capture/our or create enclosing local */
        int var_slot = -1;
        int var_cap = -1;
        const char *var_gkey = NULL;
        int fe_own_type = -1;
        /* foreach over $_ aliases the global $_ (Perl): saved like `local $_`
         * so return/last/next restore it too */
        int fe_topic_lr = -1;
        if (strcmp(vname, "_") == 0) {
            is_lex_var = 0;
            var_gkey = "main::_";
            size_t tk = vm_chunk_add_str_const(ctx->chunk, "main::_");
            vm_chunk_emit(ctx->chunk, OP_SAVE_GLOBAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)tk);
            fe_topic_lr = ctx->local_restore_count;
            ctx_push_local_restore(ctx, "main::_");
        } else if (!is_lex_var) {
            var_slot = ctx_find_local_sigil(ctx, vname, '$');
            if (var_slot < 0) var_cap = ctx_resolve_capture(ctx, vname, '$');
            if (var_slot < 0 && var_cap < 0) var_gkey = resolve_global_var_key_sig(ctx, vname, '$');
            /* an existing `my` variable: the loop has one of its own (Perl);
             * a package's variable is localized */
            if (var_slot >= 0 || var_cap >= 0 || (var_gkey && vm_gkey_is_file_my(var_gkey))) {
                fe_own_type = var_slot >= 0 ? (var_slot < 256 ? ctx->local_types[var_slot] : 0)
                            : var_cap >= 0 ? ctx->captures[var_cap].var_type : global_scalar_type(var_gkey);
                is_lex_var = 1; var_slot = -1; var_cap = -1; var_gkey = NULL;
            } else if (var_gkey) {
                size_t gk1 = vm_chunk_add_str_const(ctx->chunk, var_gkey);
                vm_chunk_emit(ctx->chunk, OP_SAVE_GLOBAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk1);
                fe_topic_lr = ctx->local_restore_count;
                ctx_push_local_restore(ctx, var_gkey);
            }
            if (!is_lex_var && !var_gkey) {
                if (g_vm_check_calls && !(vname[0] == '_' && vname[1] == '_')) vm_report_undeclared_var(ctx, node, "$", vname);
                var_slot = ctx_add_local(ctx, vname, '$');
            }
        }
        /* aliasing: an element of @array / @{...} is written back when the
         * body assigns the loop variable */
        StradaValue *fe_src = ast_deref(array_expr);
        int fe_src_t = (fe_src && !STRADA_IS_TAGGED_INT(fe_src)) ? (int)ast_int(fe_src, "type") : 0;
        const char *fe_src_sig = (fe_src_t == NI_VARIABLE || fe_src_t == NI_DEREF_SCALAR) ? ast_str(fe_src, "sigil") : NULL;
        int fe_alias = (fe_src_sig && fe_src_sig[0] == '@' && vm_node_writes_var(ast_get(node, "body"), vname, 0));
        int saved_fe_lc = ctx->local_count;
        ctx_push_scope(ctx, (void *)ast_deref(node), saved_fe_lc);

        int arr_slot = ctx_add_local(ctx, "__fe_arr", '$'); /* range: the end value */
        emit_reset_store_local(ctx, arr_slot);

        /* Index (range: the current value, from the start bound on the stack) */
        if (!fe_range) {
            vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
            vm_chunk_emit_i64(ctx->chunk, 0);
        }
        int idx_slot = ctx_add_local(ctx, "__fe_i", '$');
        emit_reset_store_local(ctx, idx_slot);
        /* a program that uses tie: the value the variable was given, so that
         * only an assigned one is STOREd */
        int org_slot = (fe_alias && g_vm_uses_tie) ? ctx_add_local(ctx, "__fe_org", '$') : -1;
        /* a body that may move the array's elements: their stamp, taken when
         * the variable got its element */
        int gen_slot = (fe_alias && !fe_range && ast_int(node, "fe_mv")) ? ctx_add_local(ctx, "__fe_gen", '$') : -1;

        /* Lexical loop variable shadows outer declarations and stays loop-scoped */
        if (is_lex_var) {
            var_slot = ctx_add_local(ctx, vname, '$');
            int vt = fe_own_type >= 0 ? fe_own_type : (int)ast_int(var_decl, "var_type");
            if (fe_own_type < 0 && vt != 1 && vt != 2) vt = (int)ast_int(node, "var_type");
            if (var_slot >= 0 && var_slot < 256) {
                ctx->local_types[var_slot] = (vt == 1 || vt == 2) ? (uint8_t)vt : 0;
            }
        }

        LoopCtx lctx = {0};
        lctx.parent = ctx->loop_ctx;
        lctx.tk_base = ctx->tk_n;
        lctx.local_restore_depth = ctx->local_restore_count;
        lctx.break_local_count = ctx->local_count;
        lctx.next_local_count = ctx->local_count;
        lctx.redo_local_count = ctx->local_count;
        if (fe_alias) {
            lctx.fe_name = vname;
            lctx.fe_arr = arr_slot; lctx.fe_idx = idx_slot; lctx.fe_org = -1; lctx.fe_gen = gen_slot;
            lctx.fe_slot = var_slot; lctx.fe_cap = var_cap; lctx.fe_gkey = var_gkey;
        }
        const char *felabel = ast_str(node, "label");
        if ((!felabel || !felabel[0]) && ctx->pending_loop_label && ctx->pending_loop_label[0]) {
            felabel = ctx->pending_loop_label;
            ctx->pending_loop_label = NULL;
        }
        if (felabel && felabel[0]) {
            lctx.label = felabel;
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, felabel);
            lbl->offset = ctx->chunk->code_len;
            lbl->has_offset = 1;
            lbl->actual_local_count = ctx->local_count;
            lbl->has_actual_lc = 1;
        }
        ctx->loop_ctx = &lctx;

        size_t loop_top = ctx->chunk->code_len;

        /* Condition: $i < size(@arr), or for a range $i <= end */
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
        vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
        if (fe_range) {
            vm_chunk_emit(ctx->chunk, OP_LE);
        } else {
            vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
            vm_chunk_emit(ctx->chunk, OP_LT);
        }
        vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
        size_t exit_patch = emit_patch_u16(ctx);
        /* A range loop makes the test above once. Each iteration then ends
         * with `$i >= end ? leave : $i++`, so the counter never passes END:
         * with the test at the top, a range ending at the largest integer
         * incremented past it and never ended. Same number of opcodes per
         * iteration. */
        if (fe_range) loop_top = ctx->chunk->code_len;

        /* Reset lexical loop var slot per iteration so closures get distinct cells */
        if (is_lex_var) {
            vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)var_slot);
        }

        /* $var = $arr[$i] (range: $var = $i) */
        if (fe_range) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
        } else {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
            vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
        }
        if (var_slot >= 0) {
            if (var_slot < 256) emit_scalar_type_coerce(ctx, ctx->local_types[var_slot]);
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)var_slot);
        } else if (var_cap >= 0) {
            emit_scalar_type_coerce(ctx, ctx->captures[var_cap].var_type);
            vm_chunk_emit(ctx->chunk, OP_STORE_CAPTURE);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)var_cap);
        } else {
            size_t gk = vm_chunk_add_str_const(ctx->chunk, var_gkey);
            emit_scalar_type_coerce(ctx, global_scalar_type(var_gkey));
            vm_chunk_emit(ctx->chunk, OP_STORE_GLOBAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk);
        }

        if (org_slot >= 0) {
            if (var_slot >= 0) { vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)var_slot); }
            else if (var_cap >= 0) { vm_chunk_emit(ctx->chunk, OP_LOAD_CAPTURE); vm_chunk_emit_u16(ctx->chunk, (uint16_t)var_cap); }
            else { size_t gko = vm_chunk_add_str_const(ctx->chunk, var_gkey); vm_chunk_emit(ctx->chunk, OP_LOAD_GLOBAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)gko); }
            emit_reset_store_local(ctx, org_slot);
        }

        if (gen_slot >= 0) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL); vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
            vm_chunk_emit(ctx->chunk, OP_BUILTIN); vm_chunk_emit_u16(ctx->chunk, BUILTIN_CONT_STAMP); vm_chunk_emit(ctx->chunk, 1);
            emit_reset_store_local(ctx, gen_slot);
        }
        if (ast_int(node, "tp_home")) emit_topic_home(ctx, arr_slot, idx_slot);

        /* redo jumps here — body start */
        lctx.redo_target = ctx->chunk->code_len;

        compile_block(ctx, ast_get(node, "body"));

        /* Patch next jumps to increment */
        for (int i = 0; i < lctx.next_count; i++) {
            patch_u16(ctx, lctx.next_patches[i], (uint16_t)ctx->chunk->code_len);
        }

#define FE_WRITEBACK() emit_fe_writeback(ctx, &lctx)
        int fe_synced = (int)ast_int(node, "fe_synced");
        if (!fe_synced) lctx.fe_org = org_slot;
        if (fe_alias && !fe_synced) FE_WRITEBACK();

        size_t fe_range_exit = 0;
        if (fe_range) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)arr_slot);
            vm_chunk_emit(ctx->chunk, OP_GE);
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_TRUE);
            fe_range_exit = emit_patch_u16(ctx);
        }

        /* $i++ */
        vm_chunk_emit(ctx->chunk, OP_INCR);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)idx_slot);

        vm_chunk_emit(ctx->chunk, OP_JMP);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);

        size_t fe_brk_target = ctx->chunk->code_len;
        if (fe_alias && !fe_synced && lctx.break_count > 0) {
            /* `last`: write the current element back, then leave */
            FE_WRITEBACK();
        }
#undef FE_WRITEBACK
        size_t fe_after = ctx->chunk->code_len;
        (void)fe_after;

        patch_u16(ctx, exit_patch, (uint16_t)ctx->chunk->code_len);
        if (fe_range) patch_u16(ctx, fe_range_exit, (uint16_t)ctx->chunk->code_len);

        for (int i = 0; i < lctx.break_count; i++) {
            patch_u16(ctx, lctx.break_patches[i], (uint16_t)fe_brk_target);
        }
        if (fe_topic_lr >= 0) {
            while (ctx->local_restore_count > fe_topic_lr) {
                ctx->local_restore_count--;
                emit_local_restore(ctx->chunk, ctx->local_restores[ctx->local_restore_count]);
                free(ctx->local_restores[ctx->local_restore_count]);
                ctx->local_restores[ctx->local_restore_count] = NULL;
            }
        }
        loop_free_patches(&lctx);
        ctx->loop_ctx = lctx.parent;
        ctx_pop_scope(ctx);
        emit_clear_locals_range(ctx->chunk, saved_fe_lc, ctx->local_count);
        ctx->local_count = saved_fe_lc;
        break;
    }

    case NI_LAST: {
        const char *label = ast_str(node, "label");
        LoopCtx *target = ctx->loop_ctx;
        if (label[0]) {
            /* Search for labeled loop */
            while (target && (!target->label || strcmp(target->label, label) != 0))
                target = target->parent;
        }
        if (target) {
            emit_try_unwind_for_loop(ctx, target);
            vm_tk_release(ctx, target->tk_base);
            emit_clear_locals_range(ctx->chunk, target->break_local_count, ctx->local_count);
            vm_chunk_emit(ctx->chunk, OP_JMP);
            loop_add_break_patch(target, emit_patch_u16(ctx));
        }
        break;
    }

    case NI_NEXT: {
        const char *label = ast_str(node, "label");
        LoopCtx *target = ctx->loop_ctx;
        if (label[0]) {
            /* Search for labeled loop */
            while (target && (!target->label || strcmp(target->label, label) != 0))
                target = target->parent;
        }
        if (target) {
            emit_try_unwind_for_loop(ctx, target);
            vm_tk_release(ctx, target->tk_base);
            emit_clear_locals_range(ctx->chunk, target->next_local_count, ctx->local_count);
            vm_chunk_emit(ctx->chunk, OP_JMP);
            loop_add_next_patch(target, emit_patch_u16(ctx));
        }
        break;
    }

    case NI_REDO: {
        const char *label = ast_str(node, "label");
        LoopCtx *target = ctx->loop_ctx;
        if (label[0]) {
            while (target && (!target->label || strcmp(target->label, label) != 0))
                target = target->parent;
        }
        if (target) {
            emit_try_unwind_for_loop(ctx, target);
            vm_tk_release(ctx, target->tk_base);
            emit_clear_locals_range(ctx->chunk, target->redo_local_count, ctx->local_count);
            vm_chunk_emit(ctx->chunk, OP_JMP);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)target->redo_target);
        }
        break;
    }

    case NI_LABEL: {
        const char *label = ast_str(node, "name");
        if (label && label[0]) {
            VMLabelDef *lbl = vm_ctx_ensure_label(ctx, label);
            lbl->offset = ctx->chunk->code_len;
            lbl->has_offset = 1;
            lbl->actual_local_count = ctx->local_count;
            lbl->has_actual_lc = 1;
        }
        StradaValue *stmt = ast_get(node, "statement");
        if (stmt && !STRADA_IS_TAGGED_INT(stmt)) {
            StradaValue *inner = ast_deref(stmt);
            if (inner && !STRADA_IS_TAGGED_INT(inner) && inner->type == STRADA_HASH) {
                int inner_type = (int)ast_int(inner, "type");
                if (label && label[0] && (inner_type == NI_WHILE_STMT || inner_type == NI_FOR_STMT ||
                    inner_type == NI_FOREACH_STMT || inner_type == NI_DO_WHILE_STMT)) {
                    ctx->pending_loop_label = label;
                }
                compile_stmt(ctx, stmt);
                ctx->pending_loop_label = NULL;
            }
        }
        break;
    }

    case NI_GOTO: {
        const char *target = ast_str(node, "target");
        if (!target || !target[0]) target = ast_str(node, "label");
        VMLabelDef *lbl = (target && target[0]) ? vm_ctx_find_label(ctx, target) : NULL;
        if (!lbl) {
            fprintf(stderr, "VM compile error: unknown goto label '%s'\n", target ? target : "");
            ctx->errors++;
            break;
        }
        int cur_try_h = 0;
        for (TryCtx *tc = ctx->try_ctx; tc != NULL; tc = tc->parent) {
            cur_try_h += tc->handlers_active;
        }
        int same_ancestry = 1;
        if (lbl->try_handler_depth > cur_try_h || lbl->scope_depth > ctx->scope_depth) {
            same_ancestry = 0;
        } else {
            for (int si = 0; si < lbl->scope_depth && si < VM_MAX_GOTO_SCOPE; si++) {
                if (ctx->scope_nodes[si] != lbl->scope_path[si]) {
                    same_ancestry = 0;
                    break;
                }
            }
        }
        if (!same_ancestry) {
            fprintf(stderr, "VM compile error: cannot goto into inner scope or try block '%s'\n", target ? target : "");
            ctx->errors++;
            break;
        }
        if (cur_try_h > lbl->try_handler_depth || ctx->local_restore_count > lbl->local_restore_depth) {
            emit_try_unwind_to_depth(ctx, lbl->try_handler_depth, lbl->local_restore_depth);
        }
        int clear_from = ctx->local_count;
        if (lbl->has_actual_lc) {
            clear_from = lbl->actual_local_count;
        } else if (lbl->scope_depth < ctx->scope_depth) {
            clear_from = ctx->scope_saved_lc[lbl->scope_depth];
        }
        if (ctx->local_count > clear_from) {
            emit_clear_locals_range(ctx->chunk, clear_from, ctx->local_count);
        }
        vm_chunk_emit(ctx->chunk, OP_JMP);
        size_t poff = emit_patch_u16(ctx);
        if (ctx->goto_count >= ctx->goto_cap) {
            ctx->goto_cap = ctx->goto_cap ? ctx->goto_cap * 2 : 16;
            ctx->gotos = realloc(ctx->gotos, (size_t)ctx->goto_cap * sizeof(VMGotoPatch));
        }
        ctx->gotos[ctx->goto_count].name = strdup(target);
        ctx->gotos[ctx->goto_count].patch_off = poff;
        ctx->goto_count++;
        break;
    }

    case NI_SWITCH: {
        /* switch ($expr) { case X { ... } default { ... } }
         * AST: expr, cases (array of exprs), blocks (array of blocks), default_block */
        compile_expr(ctx, ast_get(node, "expr"));
        int val_slot = ctx_add_local(ctx, "__sw_val", '$');
        emit_reset_store_local(ctx, val_slot);

        StradaValue *cases = ast_get(node, "cases");
        StradaValue *blocks = ast_get(node, "blocks");
        int case_count = (int)ast_int(node, "case_count");
        StradaValue *default_block = ast_get(node, "default_block");

        size_t *end_patches = malloc((size_t)(case_count + 1) * sizeof(size_t));
        int end_count = 0;

        for (int i = 0; i < case_count; i++) {
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)val_slot);
            StradaValue *case_expr = ast_arr_get(cases, i);
            StradaValue *ce_d = ast_deref(case_expr);
            if (ce_d && !STRADA_IS_TAGGED_INT(ce_d) &&
                (int)ast_int(ce_d, "type") == NI_STR_LITERAL &&
                ast_int(ce_d, "has_char_code")) {
                compile_expr(ctx, case_expr);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, ast_int(ce_d, "char_code"));
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_CASE_EQ_CHAR);
                vm_chunk_emit(ctx->chunk, 3);
            } else {
                compile_expr(ctx, case_expr);
                /* Use runtime type-aware equality so string variables/consts match as strings */
                vm_chunk_emit(ctx->chunk, OP_CASE_EQ);
            }
            vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
            size_t next_case = emit_patch_u16(ctx);

            compile_block(ctx, ast_arr_get(blocks, i));
            vm_chunk_emit(ctx->chunk, OP_JMP);
            end_patches[end_count++] = emit_patch_u16(ctx);

            patch_u16(ctx, next_case, (uint16_t)ctx->chunk->code_len);
        }

        if (default_block && !STRADA_IS_TAGGED_INT(default_block) &&
            (int)ast_int(node, "has_default")) {
            compile_block(ctx, default_block);
        }

        for (int i = 0; i < end_count; i++) {
            patch_u16(ctx, end_patches[i], (uint16_t)ctx->chunk->code_len);
        }
        free(end_patches);
        break;
    }

    case NI_TRY_CATCH: {
        /* try { ... } [catch ([Type] $e) { ... }]* [finally { ... }] */
        StradaValue *try_body = ast_get(node, "try_block");
        StradaValue *catches = ast_get(node, "catch_clauses");
        int catch_count = (int)ast_int(node, "catch_count");
        StradaValue *finally_block = ast_get(node, "finally_block");
        int has_finally = (finally_block && !STRADA_IS_TAGGED_INT(finally_block)) ? 1 : 0;

        TryCtx tctx = {0};
        tctx.finally_block = has_finally ? finally_block : NULL;
        tctx.enclosing_loop = ctx->loop_ctx;
        tctx.local_restore_depth = ctx->local_restore_count;
        tctx.enclosing_scope_depth = ctx->scope_depth;
        tctx.local_count = ctx->local_count;
        tctx.parent = ctx->try_ctx;

        size_t finally_rethrow_patch = 0;
        size_t catch_patch = 0;

        if (has_finally && catch_count > 0) {
            /* Outer handler catches any rethrown or catch-body exception to run finally */
            vm_chunk_emit(ctx->chunk, OP_TRY_BEGIN);
            finally_rethrow_patch = emit_patch_u16(ctx);
            vm_chunk_emit(ctx->chunk, OP_TRY_BEGIN);
            catch_patch = emit_patch_u16(ctx);
            tctx.handlers_active = 2;
        } else if (has_finally && catch_count == 0) {
            /* try { ... } finally { ... } with no catch clauses */
            vm_chunk_emit(ctx->chunk, OP_TRY_BEGIN);
            finally_rethrow_patch = emit_patch_u16(ctx);
            tctx.handlers_active = 1;
        } else {
            vm_chunk_emit(ctx->chunk, OP_TRY_BEGIN);
            catch_patch = emit_patch_u16(ctx);
            tctx.handlers_active = 1;
        }

        int try_saved_lc = ctx->local_count;
        int saved_try_max = ctx->max_local_count;
        ctx->max_local_count = try_saved_lc;
        ctx->try_ctx = &tctx;
        int tk_hi_outer = ctx->tk_hi;
        ctx->tk_hi = 0;
        compile_block(ctx, try_body);
        int tk_hi_try = ctx->tk_hi;
        ctx->tk_hi = tk_hi_outer > tk_hi_try ? tk_hi_outer : tk_hi_try;
        int try_max_lc = ctx->max_local_count;

        for (int h = 0; h < tctx.handlers_active; h++) {
            vm_chunk_emit(ctx->chunk, OP_TRY_END);
        }

        /* Jump over catch/rethrow handlers to normal finally / end */
        vm_chunk_emit(ctx->chunk, OP_JMP);
        size_t normal_end_patch = emit_patch_u16(ctx);

        size_t *catch_end_patches = (catch_count > 0) ? malloc((size_t)catch_count * sizeof(size_t)) : NULL;
        int catch_end_count = 0;

        if (catch_count > 0) {
            patch_u16(ctx, catch_patch, (uint16_t)ctx->chunk->code_len);
            /* what the interrupted statements were holding, newest first */
            for (int k = tk_hi_try - 1; k >= ctx->tk_n; k--)
                if (ctx->tk_slot[k] < try_saved_lc)
                    emit_clear_locals_unwind(ctx->chunk, ctx->tk_slot[k], ctx->tk_slot[k] + 1);
            emit_clear_locals_unwind(ctx->chunk, try_saved_lc, try_max_lc);
            if (tk_hi_try > ctx->tk_n) vm_chunk_emit(ctx->chunk, OP_DTOR_POLL);
            /* Inside catch blocks: inner try handler was popped by OP_THROW;
             * outer finally_rethrow handler remains active when has_finally. */
            tctx.handlers_active = has_finally ? 1 : 0;

            int had_catch_all = 0;
            for (int i = 0; i < catch_count; i++) {
                StradaValue *cc = ast_deref(ast_arr_get(catches, i));
                const char *var_name = ast_str(cc, "catch_var");
                const char *type_name = ast_str(cc, "catch_type");

                if (type_name[0]) {
                    /* Typed catch — ALWAYS check OP_ISA, including the last/only clause! */
                    vm_chunk_emit(ctx->chunk, OP_DUP);
                    size_t tn_idx = vm_chunk_add_str_const(ctx->chunk, type_name);
                    vm_chunk_emit(ctx->chunk, OP_PUSH_STR);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)tn_idx);
                    vm_chunk_emit(ctx->chunk, OP_ISA);
                    vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                    size_t next_catch = emit_patch_u16(ctx);

                    int saved_catch_lc = ctx->local_count;
                    if (cc) ctx_push_scope(ctx, (void *)cc, saved_catch_lc);
                    int slot = ctx_add_local(ctx, var_name[0] ? var_name : "__exc", '$');
                    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);

                    compile_block(ctx, ast_get(cc, "catch_block"));
                    if (cc) ctx_pop_scope(ctx);
                    emit_clear_locals_range(ctx->chunk, saved_catch_lc, ctx->local_count);
                    ctx->local_count = saved_catch_lc;

                    if (has_finally) {
                        vm_chunk_emit(ctx->chunk, OP_TRY_END);
                    }
                    vm_chunk_emit(ctx->chunk, OP_JMP);
                    catch_end_patches[catch_end_count++] = emit_patch_u16(ctx);

                    patch_u16(ctx, next_catch, (uint16_t)ctx->chunk->code_len);
                } else {
                    /* Untyped catch-all */
                    int saved_catch_lc = ctx->local_count;
                    if (cc) ctx_push_scope(ctx, (void *)cc, saved_catch_lc);
                    int slot = ctx_add_local(ctx, var_name[0] ? var_name : "__exc", '$');
                    vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);

                    compile_block(ctx, ast_get(cc, "catch_block"));
                    if (cc) ctx_pop_scope(ctx);
                    emit_clear_locals_range(ctx->chunk, saved_catch_lc, ctx->local_count);
                    ctx->local_count = saved_catch_lc;

                    if (has_finally) {
                        vm_chunk_emit(ctx->chunk, OP_TRY_END);
                    }
                    vm_chunk_emit(ctx->chunk, OP_JMP);
                    catch_end_patches[catch_end_count++] = emit_patch_u16(ctx);

                    had_catch_all = 1;
                    break;
                }
            }

            if (!had_catch_all) {
                /* None of the typed catch clauses matched — re-throw exception on stack
                 * (lands in finally_rethrow_patch if has_finally, else outer handler) */
                vm_chunk_emit(ctx->chunk, OP_THROW);
            }
        }

        int all_try_max_lc = ctx->max_local_count;
        if (saved_try_max > ctx->max_local_count) ctx->max_local_count = saved_try_max;
        ctx->try_ctx = tctx.parent;

        if (has_finally) {
            /* Exception unwind path: save pending exception, run finally, re-throw */
            patch_u16(ctx, finally_rethrow_patch, (uint16_t)ctx->chunk->code_len);
            emit_clear_locals_unwind(ctx->chunk, try_saved_lc, all_try_max_lc);
            int saved_fin_lc = ctx->local_count;
            int fin_exc_slot = ctx_add_local(ctx, "__fin_exc", '$');
            vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)fin_exc_slot);
            vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)fin_exc_slot);
            compile_block(ctx, finally_block);
            vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
            vm_chunk_emit_u16(ctx->chunk, (uint16_t)fin_exc_slot);
            emit_clear_locals_range(ctx->chunk, saved_fin_lc, ctx->local_count);
            ctx->local_count = saved_fin_lc;
            vm_chunk_emit(ctx->chunk, OP_THROW);
        }

        /* Normal exit path (try completed or catch handled): run finally if present */
        patch_u16(ctx, normal_end_patch, (uint16_t)ctx->chunk->code_len);
        for (int i = 0; i < catch_end_count; i++) {
            patch_u16(ctx, catch_end_patches[i], (uint16_t)ctx->chunk->code_len);
        }
        free(catch_end_patches);
        if (has_finally) {
            compile_block(ctx, finally_block);
        }
        break;
    }

    case NI_THROW: {
        StradaValue *expr = ast_get(node, "expr");
        if (!expr || STRADA_IS_TAGGED_INT(expr)) expr = ast_get(node, "value");
        compile_expr(ctx, expr);
        vm_chunk_emit(ctx->chunk, OP_THROW);
        break;
    }

    case NI_TR: {
        /* $var =~ tr/search/replace/flags — statement form: discard count */
        compile_tr(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_POP);
        break;
    }

    case NI_DESTRUCTURE: {
        /* my ($a, $b, $c) = @array or ($a, $b) = @array */
        StradaValue *vars = ast_get(node, "vars");
        int var_count = (int)ast_int(node, "var_count");
        int is_decl = (int)ast_int(node, "is_decl");
        StradaValue *source = ast_get(node, "init");

        /* Compile source expression (a regex match is in list context) */
        if (!compile_regex_list(ctx, source) && !compile_ucall_as_list(ctx, source)) {
            StradaValue *sd = ast_deref(source);
            int st = sd && !STRADA_IS_TAGGED_INT(sd) ? (int)ast_int(sd, "type") : 0;
            if (st == NI_TERNARY) (void)vm_array_flatten_kind(ctx, sd);   /* its branches as lists */
            compile_expr_in_ctx(ctx, source, 1);
            const char *ssg = (st == NI_VARIABLE || st == NI_DEREF_SCALAR) ? ast_str(sd, "sigil") : "";
            if (st != NI_ANON_ARRAY && !(ssg && (ssg[0] == '@' || ssg[0] == '%'))) {
                /* my ($x) = $s . "x": one value is a list of one */
                vm_chunk_emit(ctx->chunk, OP_BUILTIN);
                vm_chunk_emit_u16(ctx->chunk, BUILTIN_REV_LISTIFY);
                vm_chunk_emit(ctx->chunk, 1);
            }
        }
        int src_slot = ctx_add_local(ctx, "__destr_src", '$');
        vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
        vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);

        /* Extract each variable. The first array or hash takes every value
         * that is left; the variables behind it get nothing (Perl). */
        int taken = 0;
        for (int i = 0; i < var_count; i++) {
            StradaValue *var = ast_arr_get(vars, i);
            const char *vname = ast_str(var, "name");
            const char *vsigil_s = ast_str(var, "sigil");
            char vsigil = (vsigil_s && vsigil_s[0]) ? vsigil_s[0] : '$';
            int from = taken ? 1 << 30 : i;
            if (vsigil != '$') taken = 1;

            if (vsigil == '%') {
                int tmp_lc = ctx->local_count;
                vm_chunk_emit(ctx->chunk, OP_NEW_HASH);
                vm_chunk_emit_u32(ctx->chunk, 16);
                int slurp_slot = ctx_add_local(ctx, "__destr_slurp", '$');
                vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slurp_slot);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slurp_slot);

                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, from);
                int j_slot = ctx_add_local(ctx, "__destr_j", '$');
                vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);

                size_t loop_top = ctx->chunk->code_len;
                /* a last key without a value has undef */
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
                vm_chunk_emit(ctx->chunk, OP_LT);
                vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                size_t exit_patch = emit_patch_u16(ctx);

                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slurp_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 1);
                vm_chunk_emit(ctx->chunk, OP_ADD);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                vm_chunk_emit(ctx->chunk, OP_HASH_SET);

                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, 2);
                vm_chunk_emit(ctx->chunk, OP_ADD);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);

                vm_chunk_emit(ctx->chunk, OP_JMP);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);

                patch_u16(ctx, exit_patch, (uint16_t)ctx->chunk->code_len);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slurp_slot);
                emit_clear_locals_range(ctx->chunk, tmp_lc, ctx->local_count);
                for (int k = tmp_lc; k < ctx->local_count; k++) {
                    if (ctx->local_names[k]) { free(ctx->local_names[k]); ctx->local_names[k] = NULL; }
                }
                ctx->local_count = tmp_lc;
            } else if (vsigil == '@') {
                int tmp_lc = ctx->local_count;
                vm_chunk_emit(ctx->chunk, OP_NEW_ARRAY);
                vm_chunk_emit_u32(ctx->chunk, 8);
                int slurp_slot = ctx_add_local(ctx, "__destr_slurp", '$');
                vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slurp_slot);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slurp_slot);

                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, from);
                int j_slot = ctx_add_local(ctx, "__destr_j", '$');
                vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);

                size_t loop_top = ctx->chunk->code_len;
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_SIZE);
                vm_chunk_emit(ctx->chunk, OP_LT);
                vm_chunk_emit(ctx->chunk, OP_JMP_IF_FALSE);
                size_t exit_patch = emit_patch_u16(ctx);

                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slurp_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_PUSH);

                vm_chunk_emit(ctx->chunk, OP_INCR);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)j_slot);

                vm_chunk_emit(ctx->chunk, OP_JMP);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)loop_top);

                patch_u16(ctx, exit_patch, (uint16_t)ctx->chunk->code_len);
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slurp_slot);
                emit_clear_locals_range(ctx->chunk, tmp_lc, ctx->local_count);
                for (int k = tmp_lc; k < ctx->local_count; k++) {
                    if (ctx->local_names[k]) { free(ctx->local_names[k]); ctx->local_names[k] = NULL; }
                }
                ctx->local_count = tmp_lc;
            } else {
                vm_chunk_emit(ctx->chunk, OP_LOAD_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
                vm_chunk_emit(ctx->chunk, OP_PUSH_INT);
                vm_chunk_emit_i64(ctx->chunk, from);
                vm_chunk_emit(ctx->chunk, OP_ARRAY_GET);
            }

            int vt = (vsigil == '$') ? (int)ast_int(var, "var_type") : 0;
            uint8_t ltype = (vt == 1 || vt == 2) ? (uint8_t)vt : 0;
            if (is_decl != 0) {
                int slot = ctx_add_local(ctx, vname, vsigil);
                if (slot >= 0 && slot < 256) ctx->local_types[slot] = ltype;
                emit_scalar_type_coerce(ctx, ltype);
                vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
            } else {
                int slot = ctx_find_local_sigil(ctx, vname, vsigil);
                if (slot >= 0) {
                    if (slot < 256) emit_scalar_type_coerce(ctx, ctx->local_types[slot]);
                    vm_chunk_emit(ctx->chunk, OP_STORE_LOCAL);
                    vm_chunk_emit_u16(ctx->chunk, (uint16_t)slot);
                } else {
                    int cap = ctx_resolve_capture(ctx, vname, vsigil);
                    if (cap >= 0) {
                        emit_scalar_type_coerce(ctx, ctx->captures[cap].var_type);
                        vm_chunk_emit(ctx->chunk, OP_STORE_CAPTURE);
                        vm_chunk_emit_u16(ctx->chunk, (uint16_t)cap);
                    } else {
                        const char *gkey = resolve_global_var_key_sig(ctx, vname, vsigil);
                        if (gkey) {
                            size_t gk = vm_chunk_add_str_const(ctx->chunk, gkey);
                            if (vsigil == '$') emit_scalar_type_coerce(ctx, global_scalar_type(gkey));
                            vm_chunk_emit(ctx->chunk, OP_STORE_GLOBAL);
                            vm_chunk_emit_u16(ctx->chunk, (uint16_t)gk);
                        } else {
                            fprintf(stderr, "VM compile error: undeclared variable '%c%s' in destructuring assignment\n",
                                    vsigil, vname ? vname : "");
                            ctx->errors++;
                            vm_chunk_emit(ctx->chunk, OP_POP);
                        }
                    }
                }
            }
        }
        vm_chunk_emit(ctx->chunk, OP_RESET_LOCAL);
        vm_chunk_emit_u16(ctx->chunk, (uint16_t)src_slot);
        break;
    }

    case NI_REGEX_SUBST: {
        compile_expr(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_POP);
        break;
    }

    case NI_BLOCK: {
        /* Bare block { ... } — introduces a new scope */
        int saved_local_count = ctx->local_count;
        compile_block(ctx, node);
        ctx->local_count = saved_local_count;
        break;
    }

    case NI_MAP: {
        compile_map_expr(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_POP);
        break;
    }

    case NI_SORT: {
        compile_sort_expr(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_POP);
        break;
    }

    case NI_GREP: {
        compile_grep_expr(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_POP);
        break;
    }

    case NI_ASSIGN:
    case NI_INCREMENT:
        compile_void_expr(ctx, node);
        break;

    case NI_CALL:
    case NI_METHOD_CALL:
    case NI_SUPER_CALL:
    case NI_CLOSURE_CALL:
    case NI_DYN_METHOD_CALL:
    case NI_REGEX_MATCH:
        compile_expr(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_POP);
        break;

    case NI_C_BLOCK: {
        /* __C__ { ... } — register the C code for JIT compilation at runtime */
        const char *code = ast_str(node, "code");
        if (code && strlen(code) > 0) {
            vm_emit_cblock(ctx, code);
        }
        break;
    }

    case NI_DO_EXPR: {
        compile_expr(ctx, node);
        vm_chunk_emit(ctx->chunk, OP_POP);
        break;
    }

    default:
        /* fprintf(stderr, "VM compile: unhandled statement node type %d\n", type); */
        break;
    }
}

static void vm_our_unhide(CompCtx *ctx, int to) {
    while (ctx->our_hide_n > to) {
        int k = --ctx->our_hide_n;
        if (ctx->our_hide[k].slot >= 0) ctx->local_names[ctx->our_hide[k].slot] = ctx->our_hide[k].saved;
        free(ctx->our_hide[k].name);
    }
}

static void compile_block(CompCtx *ctx, StradaValue *block) {
    if (!block || STRADA_IS_TAGGED_INT(block)) return;
    block = ast_deref(block);
    if (!block || STRADA_IS_TAGGED_INT(block)) return;

    StradaValue *stmts = ast_get(block, "statements");
    int count = (int)ast_int(block, "statement_count");

    int saved_lr = ctx->local_restore_count;
    int saved_lc = ctx->local_count;
    int saved_oh = ctx->our_hide_n;
    ctx_push_scope(ctx, (void *)block, saved_lc);
    for (int i = 0; i < count; i++) {
        compile_stmt(ctx, ast_arr_get(stmts, i));
    }
    ctx_pop_scope(ctx);
    vm_our_unhide(ctx, saved_oh);
    while (ctx->local_restore_count > saved_lr) {
        ctx->local_restore_count--;
        char *lr_name = ctx->local_restores[ctx->local_restore_count];
        ctx->local_restores[ctx->local_restore_count] = NULL;
        emit_local_restore(ctx->chunk, lr_name);
        free(lr_name);
    }
    emit_clear_locals_range(ctx->chunk, saved_lc, ctx->local_count);
    ctx->local_count = saved_lc;
}

/* ===== Function compilation ===== */

static int compile_function(VMProgram *prog, StradaValue *func_node) {
    const char *name = ast_str(func_node, "name");
    g_cur_func_node = func_node;
    g_vm_cur_line = (int)ast_int(func_node, "line");
    /* Check if function was pre-registered; if so, reuse that slot */
    int existing_idx = vm_program_find_func(prog, name);
    VMChunk *chunk;
    if (existing_idx >= 0) {
        chunk = &prog->funcs[existing_idx];
        /* Reset the chunk for recompilation */
        char *saved_name = chunk->name;
        vm_chunk_free_jit(chunk);
        free(chunk->code);
        free(chunk->dt_code);
        free(chunk->dt_aux);
        free(chunk->int_consts);
        for (size_t ci = 0; ci < chunk->str_const_count; ci++) {
            free(chunk->str_consts[ci]);
            /* the interned constant values too (as vm_program_free does):
             * leaked on every redefinition, e.g. each lib/Eval call that
             * re-declares a function */
            if (chunk->str_const_vals && VM_IS_PTR(chunk->str_const_vals[ci]))
                free((char*)VM_TO_PTR(chunk->str_const_vals[ci]) - offsetof(VMConstString, str));
        }
        free(chunk->str_consts);
        free(chunk->str_const_lens);
        free(chunk->str_const_vals);
        for (int ci = 0; ci < chunk->capture_count; ci++) free(chunk->capture_names[ci]);
        free(chunk->capture_names);
        free(chunk->dt_pc); free(chunk->ln_pc); free(chunk->ln_line); free(chunk->src_file); free(chunk->frame_pkg);
        char *saved_priv = chunk->priv_pkg;   /* set when the names were registered */
        int saved_pkg_len = chunk->pkg_len, saved_pkg_colons = chunk->pkg_colons;
        memset(chunk, 0, sizeof(VMChunk));
        chunk->name = saved_name;
        chunk->priv_pkg = saved_priv;
        chunk->pkg_len = saved_pkg_len;
        chunk->pkg_colons = saved_pkg_colons;
        chunk->code_cap = 256;
        chunk->code = malloc(chunk->code_cap);
    } else {
        chunk = vm_program_add_func(prog, name);
    }

    CompCtx ctx = {0};
    ctx.chunk = chunk;
    ctx.prog = prog;
    ctx.func_name = name;
    ctx.cur_package = ast_str(func_node, "package");
    {
        const char *ff = ast_str(func_node, "file");
        if (!ff || !ff[0]) ff = g_vm_src_file;
        free(chunk->src_file);
        chunk->src_file = (ff && ff[0]) ? strdup(ff) : NULL;
        free(chunk->frame_pkg);
        chunk->frame_pkg = (ctx.cur_package && ctx.cur_package[0]) ? strdup(ctx.cur_package) : NULL;
    }

    /* Add parameters as locals, detect variadic */
    chunk->return_type = (int)ast_int(func_node, "return_type");
    chunk->ret_never_list = (int)ast_int(func_node, "ret_never_list") == 1;
    chunk->is_async = ((int)ast_int(func_node, "type") == NI_ASYNC_FUNC);
    int is_synth = (int)ast_int(func_node, "is_synthesized");
    {
        const char *bn = ast_str(func_node, "bare_name");
        ctx.is_synth_ctor = is_synth == 1 && bn && strcmp(bn, "new") == 0;
    }
    StradaValue *params = ast_get(func_node, "params");
    int param_count = (int)ast_int(func_node, "param_count");
    int fixed_params = 0;
    for (int i = 0; i < param_count; i++) {
        StradaValue *param = ast_arr_get(params, i);
        const char *pname = ast_str(param, "name");
        const char *psigil = ast_str(param, "sigil");
        int is_variadic = (int)ast_int(param, "is_variadic");
        if (g_vm_check_calls && pname && ctx_find_local_sigil(&ctx, pname, psigil[0] ? psigil[0] : '$') >= 0) {
            fprintf(stderr, "VM compile error (%s): duplicate parameter '%s%s'\n",
                    vm_ce_at((int)ast_int(func_node, "line")), psigil[0] ? psigil : "$", pname);
            ctx.errors++;
        }
        int pslot = ctx_add_local(&ctx, pname, psigil[0] ? psigil[0] : '$');
        if (pslot >= 0 && pslot < 256 && ast_str(param, "struct_name") && ast_str(param, "struct_name")[0])
            ctx.local_struct[pslot] = ast_str(param, "struct_name");
        if (pslot >= 0 && (!psigil[0] || psigil[0] == '$')) {
            int pt = (int)ast_int(param, "param_type");
            if (pt == 1 || pt == 2) ctx.local_types[pslot] = (uint8_t)pt;
            if (pt == 1 && pslot >= 0 && pslot < 256) ctx.local_rawint[pslot] = 1;
        }
        if (is_variadic || (is_synth && psigil[0] == '@')) {
            chunk->has_variadic = 1;
        } else {
            fixed_params++;
            if ((int)ast_int(param, "has_default") != 1) chunk->required_param_count = fixed_params;
        }
    }
    chunk->fixed_param_count = fixed_params;
    chunk->arity_known = 1;
    ctx.param_locals = ctx.local_count;
    emit_param_defaults(&ctx, params, param_count, is_synth, (int)(chunk - prog->funcs));
    chunk = ctx.chunk;
    /* An `int` parameter holds an integer: "7.5" passed in is 7 at every use
     * (strada_int_param_coerce in the compiled backend) */
    for (int i = 0; i < param_count; i++) {
        StradaValue *param = ast_arr_get(params, i);
        const char *psigil = ast_str(param, "sigil");
        if ((int)ast_int(param, "param_type") != 1 || (psigil[0] && psigil[0] != '$')) continue;
        if ((int)ast_int(param, "is_variadic")) continue;
        int ipslot = ctx_find_local_sigil(&ctx, ast_str(param, "name"), '$');
        if (ipslot < 0) continue;
        /* already an integer or undef: skip the conversion (JIT-compilable) */
        vm_chunk_emit(ctx.chunk, OP_JMP_IF_INT_LOCAL);
        vm_chunk_emit_u16(ctx.chunk, (uint16_t)ipslot);
        size_t ip_fast = emit_patch_u16(&ctx);
        vm_chunk_emit(ctx.chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx.chunk, (uint16_t)ipslot);
        vm_chunk_emit(ctx.chunk, OP_DEFINED);
        vm_chunk_emit(ctx.chunk, OP_JMP_IF_FALSE);
        size_t ip_skip = emit_patch_u16(&ctx);   /* an omitted argument stays undef */
        vm_chunk_emit(ctx.chunk, OP_LOAD_LOCAL);
        vm_chunk_emit_u16(ctx.chunk, (uint16_t)ipslot);
        vm_chunk_emit(ctx.chunk, OP_CAST_INT);
        vm_chunk_emit(ctx.chunk, OP_STORE_LOCAL);
        vm_chunk_emit_u16(ctx.chunk, (uint16_t)ipslot);
        patch_u16(&ctx, ip_skip, (uint16_t)ctx.chunk->code_len);
        patch_u16(&ctx, ip_fast, (uint16_t)ctx.chunk->code_len);
    }
    chunk = ctx.chunk;

    StradaValue *fn_body = ast_get(func_node, "body");
    if ((int)ast_int(func_node, "is_c_extern") == 1) {
        /* an extern "C" function: the compiled backend links the C symbol;
         * the VM cannot call it -- fail clearly instead of returning undef */
        char emsg[512];
        snprintf(emsg, sizeof(emsg), "extern \"C\" function %s() is not available in the bytecode VM (compiled backend only)", name ? name : "?");
        size_t eidx = vm_chunk_add_str_const(ctx.chunk, emsg);
        vm_chunk_emit(ctx.chunk, OP_PUSH_STR);
        vm_chunk_emit_u16(ctx.chunk, (uint16_t)eidx);
        vm_chunk_emit(ctx.chunk, OP_THROW);
        fn_body = NULL;
    } else if ((int)ast_int(func_node, "is_extern") == 1 && (int)ast_int(func_node, "is_strada_extern_decl") != 1 &&
               (!fn_body || (int)ast_int(func_node, "has_body") == 0) && (int)ast_int(func_node, "type") == 27) {
        /* body-less `extern func f(...) T;`: a C function (from a __C__
         * block or a link_lib library), called through a synthesized
         * __C__ block with the compiled backend's conversions */
        char *xcode = vm_extern_func_cbody(name ? name : "?", params, param_count,
                                           (int)ast_int(func_node, "return_type"));
        if (xcode) { vm_emit_cblock(&ctx, xcode); free(xcode); }
        fn_body = NULL;
    }
    ctx.may_box_locals = ast_may_box_locals(fn_body, 0) || ast_may_box_locals(params, 0);
    ctx.lr_body = fn_body; ctx.lr_params = params;
    prescan_vm_labels(&ctx, fn_body, 0, 0);
    if (fn_body) compile_block(&ctx, fn_body);

    /* Refresh chunk pointer — may have been invalidated by realloc during
     * closure compilation inside compile_block */
    chunk = ctx.chunk;

    /* Emit local restores before implicit return */
    for (int i = ctx.local_restore_count - 1; i >= 0; i--) {
        emit_local_restore(chunk, ctx.local_restores[i]);
    }

    resolve_vm_gotos(&ctx);

    /* Implicit return undef at end */
    vm_chunk_emit(chunk, OP_PUSH_UNDEF);
    vm_chunk_emit(chunk, OP_RETURN);

    /* Guard against 16-bit jump-offset truncation: every jump in this function
     * is patched with a u16 offset into chunk->code (patch_u16 casts code_len to
     * uint16_t). If the function's bytecode exceeds 65535 bytes those patches
     * silently wrap and the VM jumps to the wrong address. Since all jump
     * targets are <= the final code_len, this single check covers them all. */
    if (chunk->code_len > 0xFFFF) {
        fprintf(stderr, "VM compile error: function '%s' compiles to %zu bytes of bytecode, "
                        "exceeding the VM backend's 65535-byte limit (16-bit jump offsets)\n",
                name ? name : "(anon)", (size_t)chunk->code_len);
        ctx.errors++;
    }

    int final_lc = ctx.max_local_count > ctx.local_count ? ctx.max_local_count : ctx.local_count;
    chunk->local_count = final_lc;
    vm_chunk_set_rawint(chunk, ctx.local_rawint);

    /* Detect int-only functions */
    int all_int = ctx.has_non_scalar ? 0 : 1;
    for (int i = 0; i < final_lc; i++) {
        if (ctx.local_sigils[i] != '$' && ctx.local_sigils[i] != '\0') {
            all_int = 0;
        }
        if (ctx.local_names[i]) free(ctx.local_names[i]);
    }
    for (int i = 0; i < ctx.capture_count; i++) free(ctx.captures[i].name);
    ctx_free_local_restores(&ctx);
    chunk->int_only = all_int;
    return ctx.errors;
}

/* ===== Process OOP declarations ===== */

static void process_oop_decls(VMProgram *prog, StradaValue *ast) {
    StradaValue *packages = ast_get(ast, "packages");
    if (!packages) return;
    packages = ast_deref(packages);
    if (!packages || STRADA_IS_TAGGED_INT(packages) || packages->type != STRADA_ARRAY) return;

    int pkg_count = (int)packages->value.av->size;
    for (int p = 0; p < pkg_count; p++) {
        StradaValue *pkg = ast_deref(strada_array_get(packages->value.av, p));
        if (!pkg || STRADA_IS_TAGGED_INT(pkg) || pkg->type != STRADA_HASH) continue;

        const char *pkg_name = ast_str(pkg, "name");

        /* Process 'has' attributes */
        StradaValue *attrs = ast_get(pkg, "attributes");
        if (attrs) {
            attrs = ast_deref(attrs);
            if (attrs && !STRADA_IS_TAGGED_INT(attrs) && attrs->type == STRADA_ARRAY) {
                int attr_count = attrs->value.av->size;
                for (int a = 0; a < attr_count; a++) {
                    StradaValue *attr = ast_deref(strada_array_get(attrs->value.av, a));
                    if (!attr || STRADA_IS_TAGGED_INT(attr) || attr->type != STRADA_HASH) continue;
                    const char *aname = ast_str(attr, "name");
                    const char *atype = ast_str(attr, "type");
                    int is_rw = (int)ast_int(attr, "is_rw");
                    int is_required = (int)ast_int(attr, "is_required");
                    vm_program_add_attr(prog, pkg_name, aname, atype, is_rw, is_required, VM_UNDEF_VAL);
                }
            }
        }

        /* Process overloads */
        StradaValue *overloads = ast_get(pkg, "overloads");
        if (overloads) {
            overloads = ast_deref(overloads);
            if (overloads && !STRADA_IS_TAGGED_INT(overloads) && overloads->type == STRADA_ARRAY) {
                int ov_count = overloads->value.av->size;
                for (int o = 0; o < ov_count; o++) {
                    StradaValue *ov = ast_deref(strada_array_get(overloads->value.av, o));
                    if (!ov || STRADA_IS_TAGGED_INT(ov) || ov->type != STRADA_HASH) continue;
                    const char *op = ast_str(ov, "op");
                    const char *method = ast_str(ov, "method");
                    vm_program_add_overload(prog, pkg_name, op, method);
                }
            }
        }

        /* Process modifiers (before/after/around) */
        StradaValue *modifiers = ast_get(pkg, "modifiers");
        if (modifiers) {
            modifiers = ast_deref(modifiers);
            if (modifiers && !STRADA_IS_TAGGED_INT(modifiers) && modifiers->type == STRADA_ARRAY) {
                int mod_count = modifiers->value.av->size;
                for (int m = 0; m < mod_count; m++) {
                    StradaValue *mod = ast_deref(strada_array_get(modifiers->value.av, m));
                    if (!mod || STRADA_IS_TAGGED_INT(mod) || mod->type != STRADA_HASH) continue;
                    const char *method = ast_str(mod, "method");
                    const char *mod_func = ast_str(mod, "func_name");
                    int kind = (int)ast_int(mod, "kind");
                    vm_program_add_modifier(prog, pkg_name, method, mod_func, kind);
                }
            }
        }
    }
}

/* ===== import_lib processing ===== */

static int process_import_libs(VMProgram *prog, StradaValue *ast) {
    StradaValue *import_libs = ast_get(ast, "import_libs");
    int import_count = (int)ast_int(ast, "import_lib_count");
    int errors = 0;
    if (import_count <= 0 || !import_libs) return 0;

    import_libs = ast_deref(import_libs);
    if (!import_libs || STRADA_IS_TAGGED_INT(import_libs) || import_libs->type != STRADA_ARRAY) return 0;

    for (int li = 0; li < import_count; li++) {
        StradaValue *lib_info = ast_deref(strada_array_get(import_libs->value.av, li));
        if (!lib_info || STRADA_IS_TAGGED_INT(lib_info) || lib_info->type != STRADA_HASH) continue;

        const char *so_path = ast_str(lib_info, "so_path");
        const char *lib_name = ast_str(lib_info, "lib_name");
        if (!so_path[0]) continue;

        /* fprintf(stderr, "DBG: loading %s (lib=%s)\n", so_path, lib_name); */
        void *dl = dlopen(so_path, RTLD_NOW | RTLD_GLOBAL);
        if (!dl) {
            fprintf(stderr, "VM: failed to load %s: %s\n", so_path, dlerror());
            errors++;
            continue;
        }

        if (prog->dl_handle_count >= prog->dl_handle_cap) {
            int new_cap = prog->dl_handle_cap ? prog->dl_handle_cap * 2 : 8;
            void **new_handles = realloc(prog->dl_handles, (size_t)new_cap * sizeof(void *));
            if (new_handles) {
                prog->dl_handles = new_handles;
                prog->dl_handle_cap = new_cap;
            }
        }
        if (prog->dl_handle_count < prog->dl_handle_cap) {
            prog->dl_handles[prog->dl_handle_count++] = dl;
        }

        /* Call OOP init functions if present (with fallback to __<lib_name>_oop_init) */
        StradaValue *oop_arr = ast_deref(ast_get(lib_info, "oop_init_funcs"));
        int ran_oop = 0;
        if (oop_arr && !STRADA_IS_TAGGED_INT(oop_arr) && oop_arr->type == STRADA_ARRAY) {
            for (size_t oi = 0; oi < oop_arr->value.av->size; oi++) {
                StradaValue *fn_sv = ast_deref(strada_array_get(oop_arr->value.av, oi));
                if (fn_sv && !STRADA_IS_TAGGED_INT(fn_sv) && fn_sv->type == STRADA_STR &&
                    fn_sv->value.pv && fn_sv->value.pv[0]) {
                    void (*oop_init)(void) = dlsym(dl, fn_sv->value.pv);
                    if (oop_init) oop_init();
                    ran_oop = 1;
                }
            }
        }
        if (!ran_oop && lib_name[0]) {
            char oop_init_name[256];
            snprintf(oop_init_name, sizeof(oop_init_name), "__%s_oop_init", lib_name);
            void (*oop_init)(void) = dlsym(dl, oop_init_name);
            if (oop_init) oop_init();
        }

        /* Get exported functions from AST metadata */
        StradaValue *fn_arr = ast_get(lib_info, "functions");
        int fn_count = (int)ast_int(lib_info, "function_count");
        if (!fn_arr || fn_count <= 0) continue;
        fn_arr = ast_deref(fn_arr);
        if (!fn_arr || STRADA_IS_TAGGED_INT(fn_arr) || fn_arr->type != STRADA_ARRAY) continue;

        /* Ensure native array capacity */
        if (!prog->natives) {
            prog->native_cap = 32;
            prog->natives = calloc(prog->native_cap, sizeof(VMNativeEntry));
        }

        for (int fi = 0; fi < fn_count; fi++) {
            StradaValue *fn_info = ast_deref(strada_array_get(fn_arr->value.av, fi));
            if (!fn_info || STRADA_IS_TAGGED_INT(fn_info) || fn_info->type != STRADA_HASH) continue;

            const char *fn_name = ast_str(fn_info, "name");
            if (!fn_name[0]) continue;

            /* Look up the C symbol: try LibName_funcname first, then funcname */
            char sym_name[256];
            void *sym = NULL;
            snprintf(sym_name, sizeof(sym_name), "%s_%s", lib_name, fn_name);
            sym = dlsym(dl, sym_name);
            if (!sym) {
                /* Try without prefix */
                sym = dlsym(dl, fn_name);
            }
            if (!sym) {
                /* Try LibName__LibName_funcname (double prefix from OOP) */
                snprintf(sym_name, sizeof(sym_name), "%s__%s_%s", lib_name, lib_name, fn_name);
                sym = dlsym(dl, sym_name);
            }
            /* fprintf(stderr, "DBG: fn=%s sym=%p\n", fn_name, sym); */
            if (!sym) {
                fprintf(stderr, "VM: missing native symbol '%s' in %s\n", fn_name, so_path);
                errors++;
                continue;
            }

            /* Register the native function */
            if (prog->native_count >= prog->native_cap) {
                prog->native_cap *= 2;
                prog->natives = realloc(prog->natives, prog->native_cap * sizeof(VMNativeEntry));
            }
            VMNativeEntry *ne = &prog->natives[prog->native_count++];
            /* fn_name is already "LibName_funcname" from the AST metadata */
            ne->name = strdup(fn_name);
            ne->fn = NULL; /* we use sym directly */
            ne->dl_handle = dl;
            ne->sym = sym;
            ne->param_count = (int)ast_int(fn_info, "param_count");
            ne->is_variadic = (int)ast_int(fn_info, "is_variadic");
            ne->return_type = (int)ast_int(fn_info, "return_type");
        }
    }
    return errors;
}

/* Find a native function by name */
static VMNativeEntry *vm_find_native(VMProgram *prog, const char *name) {
    for (int i = 0; i < prog->native_count; i++) {
        if (strcmp(prog->natives[i].name, name) == 0)
            return &prog->natives[i];
    }
    return NULL;
}

/* ===== Program compilation ===== */


static void collect_vm_mro_rec(VMProgram *prog, const char *cls, const char **out, int max, int *n) {
    if (!cls || !cls[0] || *n >= max) return;
    for (int i = 0; i < *n; i++) {
        if (strcmp(out[i], cls) == 0) return;
    }
    out[(*n)++] = cls;
    for (int i = 0; i < prog->inherit_count; i++) {
        if (strcmp(prog->inherits[i].child, cls) == 0) {
            collect_vm_mro_rec(prog, prog->inherits[i].parent, out, max, n);
        }
    }
}

static int find_func_before(VMProgram *prog, const char *name, int limit) {
    for (int i = 0; i < limit && (size_t)i < prog->func_count; i++) {
        if (prog->func_names[i] && strcmp(prog->func_names[i], name) == 0) return i;
    }
    return -1;
}

static int find_vm_method_impl(VMProgram *prog, const char *cls, const char *method, int max_count) {
    char cand[280];
    snprintf(cand, sizeof(cand), "%s_%s", cls, method);
    int idx = (max_count >= 0) ? find_func_before(prog, cand, max_count) : vm_program_find_func(prog, cand);
    if (idx >= 0) return idx;
    snprintf(cand, sizeof(cand), "%s::%s", cls, method);
    idx = (max_count >= 0) ? find_func_before(prog, cand, max_count) : vm_program_find_func(prog, cand);
    if (idx >= 0) return idx;
    if (strchr(cls, ':')) {
        char sanitized[280];
        int si = 0;
        snprintf(cand, sizeof(cand), "%s_%s", cls, method);
        for (int fi = 0; cand[fi] && si < 278; fi++) {
            if (cand[fi] == ':' && cand[fi + 1] == ':') {
                sanitized[si++] = '_';
                fi++;
            } else {
                sanitized[si++] = cand[fi];
            }
        }
        sanitized[si] = '\0';
        idx = (max_count >= 0) ? find_func_before(prog, sanitized, max_count) : vm_program_find_func(prog, sanitized);
        if (idx >= 0) return idx;
    }
    return -1;
}

typedef struct {
    const char *cls;
    const char *method;
} ModWrapTarget;

/* Synthesize before/after modifier wrappers using full MRO and a two-pass
 * rename-then-wrap scheme so inheritance order never causes nested double-wrapping. */
static void synthesize_modifier_wrappers(VMProgram *prog) {
    int mod_total = prog->modifier_count;
    if (mod_total <= 0) return;

    const char **mod_methods = malloc((size_t)mod_total * sizeof(const char*));
    int mm_count = 0;
    for (int m = 0; m < mod_total; m++) {
        const char *mn = prog->modifiers[m].method;
        int dup = 0;
        for (int j = 0; j < mm_count; j++) {
            if (strcmp(mod_methods[j], mn) == 0) { dup = 1; break; }
        }
        if (!dup) mod_methods[mm_count++] = mn;
    }
    if (mm_count == 0) { free(mod_methods); return; }

    int cls_cap = mod_total + prog->inherit_count * 2 + 8;
    const char **classes = malloc((size_t)cls_cap * sizeof(const char*));
    int cls_count = 0;
    for (int m = 0; m < mod_total; m++) {
        const char *c = prog->modifiers[m].class_name;
        int dup = 0;
        for (int j = 0; j < cls_count; j++) if (strcmp(classes[j], c) == 0) { dup = 1; break; }
        if (!dup) classes[cls_count++] = c;
    }
    for (int i = 0; i < prog->inherit_count; i++) {
        const char *pair[2] = { prog->inherits[i].child, prog->inherits[i].parent };
        for (int p = 0; p < 2; p++) {
            int dup = 0;
            for (int j = 0; j < cls_count; j++) if (strcmp(classes[j], pair[p]) == 0) { dup = 1; break; }
            if (!dup) classes[cls_count++] = pair[p];
        }
    }

    int tgt_cap = cls_count * mm_count + 8;
    ModWrapTarget *targets = malloc((size_t)tgt_cap * sizeof(ModWrapTarget));
    int tgt_count = 0;
    for (int ci = 0; ci < cls_count; ci++) {
        const char *cls = classes[ci];
        const char *mro[64];
        int mro_n = 0;
        collect_vm_mro_rec(prog, cls, mro, 64, &mro_n);
        for (int mi = 0; mi < mm_count; mi++) {
            const char *method = mod_methods[mi];
            int has_mod = 0, has_impl = 0;
            for (int k = 0; k < mro_n; k++) {
                for (int m = 0; m < mod_total; m++) {
                    if (strcmp(prog->modifiers[m].class_name, mro[k]) == 0 &&
                        strcmp(prog->modifiers[m].method, method) == 0) {
                        has_mod = 1;
                        break;
                    }
                }
                if (find_vm_method_impl(prog, mro[k], method, -1) >= 0) has_impl = 1;
            }
            if (has_mod && has_impl) {
                targets[tgt_count].cls = cls;
                targets[tgt_count].method = method;
                tgt_count++;
            }
        }
    }

    int pre_wrap_count = prog->func_count;

    /* Generate MRO-complete __modwrap wrappers so static OP_CALL and SUPER:: still hit unwrapped targets */
    for (int t = 0; t < tgt_count; t++) {
        const char *cls = targets[t].cls;
        const char *method = targets[t].method;
        char wrap_name[280];
        snprintf(wrap_name, sizeof(wrap_name), "%s_%s__modwrap", cls, method);
        if (vm_program_find_func(prog, wrap_name) >= 0) continue;

        const char *mro[64];
        int mro_n = 0;
        collect_vm_mro_rec(prog, cls, mro, 64, &mro_n);

        int raw_orig = -1;
        for (int k = 0; k < mro_n && raw_orig < 0; k++) {
            raw_orig = find_vm_method_impl(prog, mro[k], method, pre_wrap_count);
        }
        if (raw_orig < 0) continue;

        vm_program_add_func(prog, wrap_name);
        int w_idx = (int)(prog->func_count - 1);
        if (prog->funcs[raw_orig].priv_pkg) prog->funcs[w_idx].priv_pkg = strdup(prog->funcs[raw_orig].priv_pkg);

        /* around hooks across MRO (base-first, registration order per package);
         * around_fidxs[around_n - 1] is outermost and around_fidxs[0] wraps raw_orig directly. */
        int around_fidxs[64];
        int around_n = 0;
        for (int k = mro_n - 1; k >= 0; k--) {
            for (int m = 0; m < mod_total && around_n < 64; m++) {
                VMModifier *am = &prog->modifiers[m];
                if (am->kind != 2 || strcmp(am->method, method) != 0 ||
                    strcmp(am->class_name, mro[k]) != 0) continue;
                int afidx = vm_program_find_func(prog, am->modifier_func);
                if (afidx >= 0) around_fidxs[around_n++] = afidx;
            }
        }

        int chain_idx[64];
        for (int ai = 0; ai < around_n; ai++) {
            char cname[320];
            snprintf(cname, sizeof(cname), "%s_%s__around_chain_%d", cls, method, ai);
            VMChunk *ac = vm_program_add_func(prog, cname);
            chain_idx[ai] = (int)(prog->func_count - 1);
            ac->fixed_param_count = 0;
            ac->has_variadic = 1;
            ac->local_count = 2;
            int inner_idx = (ai == 0) ? raw_orig : chain_idx[ai - 1];
            vm_chunk_emit(ac, OP_NEW_ARRAY); vm_chunk_emit_u32(ac, 4);
            vm_chunk_emit(ac, OP_STORE_LOCAL); vm_chunk_emit_u16(ac, 1);
            vm_chunk_emit(ac, OP_LOAD_LOCAL); vm_chunk_emit_u16(ac, 1);
            vm_chunk_emit(ac, OP_MAKE_CLOSURE); vm_chunk_emit_u16(ac, (uint16_t)inner_idx); vm_chunk_emit(ac, 0);
            vm_chunk_emit(ac, OP_ARRAY_PUSH);
            vm_chunk_emit(ac, OP_LOAD_LOCAL); vm_chunk_emit_u16(ac, 1);
            vm_chunk_emit(ac, OP_LOAD_LOCAL); vm_chunk_emit_u16(ac, 0);
            vm_chunk_emit(ac, OP_ARRAY_EXTEND);
            vm_chunk_emit(ac, OP_LOAD_LOCAL); vm_chunk_emit_u16(ac, 1);
            vm_chunk_emit(ac, OP_SET_CALL_CTX); vm_chunk_emit(ac, 255);
            vm_chunk_emit(ac, OP_CALL_SPREAD); vm_chunk_emit_u16(ac, (uint16_t)around_fidxs[ai]);
            vm_chunk_emit(ac, OP_RETURN);
        }

        VMChunk *w = &prog->funcs[w_idx];
        w->fixed_param_count = 0;
        w->has_variadic = 1;
        /* an `array` method stays one for BUILTIN_METHOD_RET_LIST */
        if (prog->funcs[raw_orig].return_type == AST_TYPE_ARRAY) w->return_type = AST_TYPE_ARRAY;
        w->local_count = 2; /* slot 0 = packed args [$self, ...], slot 1 = result */

        /* before hooks across MRO (derived-first, registration order per package) */
        for (int k = 0; k < mro_n; k++) {
            for (int m = 0; m < mod_total; m++) {
                VMModifier *bm = &prog->modifiers[m];
                if (bm->kind != 0 || strcmp(bm->method, method) != 0 ||
                    strcmp(bm->class_name, mro[k]) != 0) continue;
                int bidx = vm_program_find_func(prog, bm->modifier_func);
                if (bidx < 0) continue;
                if (!prog->funcs[bidx].has_variadic && prog->funcs[bidx].fixed_param_count == 0) {
                    vm_chunk_emit(w, OP_CALL); vm_chunk_emit_u16(w, (uint16_t)bidx); vm_chunk_emit(w, 0);
                } else {
                    vm_chunk_emit(w, OP_LOAD_LOCAL); vm_chunk_emit_u16(w, 0);
                    vm_chunk_emit(w, OP_CALL_SPREAD); vm_chunk_emit_u16(w, (uint16_t)bidx);
                }
                vm_chunk_emit(w, OP_POP);
            }
        }

        /* outermost around chain (or unwrapped original) */
        if (around_n > 0) {
            vm_chunk_emit(w, OP_LOAD_LOCAL); vm_chunk_emit_u16(w, 0);
            vm_chunk_emit(w, OP_SET_CALL_CTX); vm_chunk_emit(w, 255);
            vm_chunk_emit(w, OP_CALL_SPREAD); vm_chunk_emit_u16(w, (uint16_t)chain_idx[around_n - 1]);
        } else if (!prog->funcs[raw_orig].has_variadic && prog->funcs[raw_orig].fixed_param_count == 0) {
            vm_chunk_emit(w, OP_SET_CALL_CTX); vm_chunk_emit(w, 255);
            vm_chunk_emit(w, OP_CALL); vm_chunk_emit_u16(w, (uint16_t)raw_orig); vm_chunk_emit(w, 0);
        } else {
            vm_chunk_emit(w, OP_LOAD_LOCAL); vm_chunk_emit_u16(w, 0);
            vm_chunk_emit(w, OP_SET_CALL_CTX); vm_chunk_emit(w, 255);
            vm_chunk_emit(w, OP_CALL_SPREAD); vm_chunk_emit_u16(w, (uint16_t)raw_orig);
        }
        vm_chunk_emit(w, OP_STORE_LOCAL); vm_chunk_emit_u16(w, 1);

        /* after hooks across MRO (derived-first, registration order per package) */
        for (int k = 0; k < mro_n; k++) {
            for (int m = 0; m < mod_total; m++) {
                VMModifier *am = &prog->modifiers[m];
                if (am->kind != 1 || strcmp(am->method, method) != 0 ||
                    strcmp(am->class_name, mro[k]) != 0) continue;
                int aidx = vm_program_find_func(prog, am->modifier_func);
                if (aidx < 0) continue;
                if (!prog->funcs[aidx].has_variadic && prog->funcs[aidx].fixed_param_count == 0) {
                    vm_chunk_emit(w, OP_CALL); vm_chunk_emit_u16(w, (uint16_t)aidx); vm_chunk_emit(w, 0);
                } else {
                    vm_chunk_emit(w, OP_LOAD_LOCAL); vm_chunk_emit_u16(w, 0);
                    vm_chunk_emit(w, OP_CALL_SPREAD); vm_chunk_emit_u16(w, (uint16_t)aidx);
                }
                vm_chunk_emit(w, OP_POP);
            }
        }

        vm_chunk_emit(w, OP_LOAD_LOCAL); vm_chunk_emit_u16(w, 1);
        vm_chunk_emit(w, OP_RETURN);
    }

    free(targets);
    free(classes);
    free(mod_methods);
}

/* ===== Scalar-context pass (mirrors the compiler's Semantic rewrites) =====
 * The VM keeps @a and [..] as the same kind of value, so an array/hash value
 * reaching a scalar operation is treated as a reference (address, always
 * true, ARRAY(0x..)). Containers that Strada evaluates for their COUNT are
 * rewritten to scalar(...) here, before compilation, exactly where the
 * compiled backend counts them: operands of arithmetic, comparison and
 * string operators (@a, %h, @{..}, %{..}, map/grep), and `$x = @a` /
 * `my $x = @a` (an array variable assigned to a scalar variable). */
static int vm_sc_is_container(StradaValue *n, int with_hash) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return 0;
    int t = (int)ast_int(n, "type");
    if (t == NI_VARIABLE || t == NI_DEREF_SCALAR) {
        const char *sg = ast_str(n, "sigil");
        if (sg[0] == '@') return 1;
        if (with_hash && sg[0] == '%') return 1;
        return 0;
    }
    if (t == NI_MAP || t == NI_GREP) return 1;
    return 0;
}
/* keys/values/split assigned to a scalar variable: their count (Perl), as
 * the compiler's sem_is_count_in_scalar_call */
static int vm_sc_is_count_call(StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH || (int)ast_int(n, "type") != NI_CALL) return 0;
    const char *cn = ast_str(n, "name");
    return cn && (strcmp(cn, "keys") == 0 || strcmp(cn, "values") == 0 || strcmp(cn, "split") == 0 ||
                  strcmp(cn, "sys::split") == 0);
}
static StradaValue *vm_sc_wrap(StradaValue *child) {
    StradaValue *node = strada_new_hash();
    strada_hash_set_take(node->value.hv, "type", strada_new_int(NI_CALL));
    strada_hash_set_take(node->value.hv, "name", strada_new_str("scalar"));
    StradaValue *args = strada_new_array();
    strada_incref(child);
    strada_array_push_take(args->value.av, child);
    strada_hash_set_take(node->value.hv, "args", strada_ref_create_take(args));
    strada_hash_set_take(node->value.hv, "arg_count", strada_new_int(1));
    StradaValue *ln = ast_get(child, "line");
    if (ln) { strada_incref(ln); strada_hash_set_take(node->value.hv, "line", ln); }
    return node;
}
static void vm_sc_replace(StradaValue *node, const char *key) {
    StradaValue *child = ast_get(node, key);
    if (!child) return;
    StradaValue *w = vm_sc_wrap(child);
    strada_hash_set_take(ast_deref(node)->value.hv, key, w);
}
/* reverse(...) evaluated in scalar context: joined and string-reversed
 * (Perl); elsewhere the list is reversed. Mirrors Semantic sem_rev_scalar. */
static void vm_rev_scalar(StradaValue *n) {
    n = ast_deref(n);
    if (!n || STRADA_IS_TAGGED_INT(n) || n->type != STRADA_HASH) return;
    int rt = (int)ast_int(n, "type");
    /* a slice in scalar context is its last element (Perl) */
    if (rt == NI_ARRAY_SLICE || rt == NI_HASH_SLICE) { strada_hash_set_take(n->value.hv, "scalar_ctx", strada_new_int(1)); return; }
    if (rt != NI_CALL) return;
    const char *nm = ast_str(n, "name");
    if (nm && (strcmp(nm, "reverse") == 0 || strcmp(nm, "splice") == 0))
        strada_hash_set_take(n->value.hv, "scalar_ctx", strada_new_int(1));
}
/* `return reverse(...)` in a function returning a scalar type */
static void vm_rev_mark_returns(StradaValue *v, int depth) {
    v = ast_deref(v);
    if (!v || STRADA_IS_TAGGED_INT(v) || depth > 4000) return;
    if (v->type == STRADA_ARRAY) {
        StradaArray *av = v->value.av;
        for (size_t i = 0; av && i < av->size; i++) vm_rev_mark_returns(av->elements[av->head + i], depth + 1);
        return;
    }
    if (v->type != STRADA_HASH) return;
    if (strada_hash_get(v->value.hv, "type")) {
        int t = (int)ast_int(v, "type");
        if (t == NI_ANON_FUNC) return;
        if (t == NI_RETURN_STMT) { if (ast_int(v, "ret_form") != 2 && ast_int(v, "ret_form") != 9 && ast_int(v, "ret_form") != 11) vm_rev_scalar(ast_get(v, "value")); return; }
    }
    StradaHash *hv = v->value.hv;
    for (uint32_t i = 0; hv && i < hv->next_slot; i++) {
        StradaValue *c = hv->entries[i].value;
        if (!hv->entries[i].key || !c || STRADA_IS_TAGGED_INT(c)) continue;
        if (c->type == STRADA_REF || c->type == STRADA_HASH || c->type == STRADA_ARRAY) vm_rev_mark_returns(c, depth + 1);
    }
}
static void vm_sc_pass(StradaValue *v, int depth) {
    v = ast_deref(v);
    if (!v || STRADA_IS_TAGGED_INT(v) || depth > 4000) return;
    if (v->type == STRADA_ARRAY) {
        StradaArray *av = v->value.av;
        for (size_t i = 0; av && i < av->size; i++) vm_sc_pass(av->elements[av->head + i], depth + 1);
        return;
    }
    if (v->type != STRADA_HASH) return;
    StradaValue *tv = strada_hash_get(v->value.hv, "type");
    if (tv) {
        int t = (int)ast_int(v, "type");
        /* scalar contexts of reverse(...) */
        if (t == NI_BINARY_OP) {
            const char *rop = ast_str(v, "op");
            if (!rop || strcmp(rop, ",") != 0) { vm_rev_scalar(ast_get(v, "left")); vm_rev_scalar(ast_get(v, "right")); }
        } else if (t == NI_UNARY_OP) {
            vm_rev_scalar(ast_get(v, "operand"));
        } else if (t == NI_TERNARY) {
            vm_rev_scalar(ast_get(v, "condition"));
        } else if ((t == NI_VAR_DECL || t == NI_OUR_DECL) && ast_str(v, "sigil")[0] == '$') {
            vm_rev_scalar(ast_get(v, "init"));
        } else if (t == NI_ASSIGN) {
            StradaValue *rtg = ast_deref(ast_get(v, "target"));
            int rtt = (rtg && !STRADA_IS_TAGGED_INT(rtg)) ? (int)ast_int(rtg, "type") : 0;
            if ((rtt == NI_VARIABLE && ast_str(rtg, "sigil")[0] == '$') || rtt == NI_HASH_ACCESS ||
                rtt == NI_SUBSCRIPT || rtt == NI_DEREF_HASH || rtt == NI_DEREF_ARRAY)
                vm_rev_scalar(ast_get(v, "value"));
        } else if (t == NI_CALL) {
            const char *cn = ast_str(v, "name");
            StradaValue *cargs = ast_deref(ast_get(v, "args"));
            if (cn && cargs && !STRADA_IS_TAGGED_INT(cargs) && cargs->type == STRADA_ARRAY && cargs->value.av->size >= 1 &&
                (strcmp(cn, "length") == 0 || strcmp(cn, "lc") == 0 || strcmp(cn, "uc") == 0 || strcmp(cn, "lcfirst") == 0 ||
                 strcmp(cn, "ucfirst") == 0 || strcmp(cn, "ord") == 0 || strcmp(cn, "scalar") == 0 || strcmp(cn, "quotemeta") == 0 ||
                 strcmp(cn, "substr") == 0 || strcmp(cn, "index") == 0 || strcmp(cn, "rindex") == 0)) {
                vm_rev_scalar(ast_arr_get(cargs, 0));
                if (cargs->value.av->size >= 2 && (strcmp(cn, "index") == 0 || strcmp(cn, "rindex") == 0))
                    vm_rev_scalar(ast_arr_get(cargs, 1));
            }
        } else if (t == NI_FUNC) {
            int frt = (int)ast_int(v, "return_type");
            /* AST TYPE_ARRAY 4, TYPE_HASH 5, TYPE_VOID 7, TYPE_DYNAMIC 25: list or no value */
            if (frt != 4 && frt != 5 && frt != 7 && frt != 25) vm_rev_mark_returns(ast_get(v, "body"), 0);
        }
        if (t == NI_BINARY_OP) {
            const char *op = ast_str(v, "op");
            static const char *ops[] = { "+", "-", "*", "/", "%", "**", "==", "!=", "<", "<=", ">", ">=", "<=>",
                                         ".", "eq", "ne", "lt", "gt", "le", "ge", "cmp", NULL };
            int hit = 0;
            for (int k = 0; ops[k]; k++) if (strcmp(op, ops[k]) == 0) { hit = 1; break; }
            if (hit) {
                if (vm_sc_is_container(ast_get(v, "left"), 1)) vm_sc_replace(v, "left");
                if (vm_sc_is_container(ast_get(v, "right"), 1)) vm_sc_replace(v, "right");
            }
        } else if (t == NI_VAR_DECL || t == NI_OUR_DECL) {
            if (ast_str(v, "sigil")[0] == '$' && (vm_sc_is_container(ast_get(v, "init"), 0) ||
                                                   vm_sc_is_count_call(ast_get(v, "init")))) vm_sc_replace(v, "init");
        } else if (t == NI_ASSIGN) {
            StradaValue *tg = ast_deref(ast_get(v, "target"));
            if (strcmp(ast_str(v, "op"), "=") == 0 && tg && !STRADA_IS_TAGGED_INT(tg)
                && (int)ast_int(tg, "type") == NI_VARIABLE && ast_str(tg, "sigil")[0] == '$'
                && (vm_sc_is_container(ast_get(v, "value"), 0) || vm_sc_is_count_call(ast_get(v, "value")))) {
                vm_sc_replace(v, "value");
            } else if (strcmp(ast_str(v, "op"), "=") == 0 && tg && !STRADA_IS_TAGGED_INT(tg)
                       && vm_sc_is_container(ast_get(v, "value"), 0) &&
                       ((int)ast_int(ast_deref(ast_get(v, "value")), "type") == NI_VARIABLE ||
                        (int)ast_int(ast_deref(ast_get(v, "value")), "type") == NI_DEREF_SCALAR)) {
                /* $h{n} = @a: an array assigned to an element is its count */
                int tgt0 = (int)ast_int(tg, "type");
                if (tgt0 == NI_HASH_ACCESS || tgt0 == NI_SUBSCRIPT || tgt0 == NI_DEREF_HASH || tgt0 == NI_DEREF_ARRAY)
                    vm_sc_replace(v, "value");
            } else if (strcmp(ast_str(v, "op"), "=") == 0 && tg && !STRADA_IS_TAGGED_INT(tg)
                       && vm_sc_is_count_call(ast_get(v, "value"))) {
                /* $h{n} = keys(%h) / $a[0] = split(...): a count (Perl) */
                int tgt = (int)ast_int(tg, "type");
                if (tgt == NI_HASH_ACCESS || tgt == NI_SUBSCRIPT || tgt == NI_DEREF_HASH || tgt == NI_DEREF_ARRAY)
                    vm_sc_replace(v, "value");
            }
        }
    }
    StradaHash *hv = v->value.hv;
    for (uint32_t i = 0; hv && i < hv->next_slot; i++) {
        StradaValue *c = hv->entries[i].value;
        if (!hv->entries[i].key || !c || STRADA_IS_TAGGED_INT(c)) continue;
        if (c->type == STRADA_REF || c->type == STRADA_HASH || c->type == STRADA_ARRAY) vm_sc_pass(c, depth + 1);
    }
}

/* A body-less `extern func Pkg::f(...)` forward declaration of a function
 * this program also defines: it must not replace the definition. */
static int vm_is_redundant_extern_decl(StradaValue *funcs, int func_count, StradaValue *fn) {
    if ((int)ast_int(fn, "is_strada_extern_decl") != 1) return 0;
    /* the declaration is named Pkg::f, the definition Pkg_f */
    char nm[256];
    const char *raw = ast_str(fn, "name");
    size_t j = 0;
    for (size_t k = 0; raw[k] && j < sizeof(nm) - 1; k++) {
        if (raw[k] == ':' && raw[k + 1] == ':') { nm[j++] = '_'; k++; }
        else nm[j++] = raw[k];
    }
    nm[j] = 0;
    for (int i = 0; i < func_count; i++) {
        StradaValue *o = ast_arr_get(funcs, i);
        if (o == fn || (int)ast_int(o, "is_strada_extern_decl") == 1) continue;
        const char *on = ast_str(o, "name");
        if (strcmp(on, nm) == 0 || strcmp(on, raw) == 0) return 1;
    }
    return 0;
}

/* A program that inspects its call stack (caller, stack_trace, ...) keeps
 * every frame: no tail calls (the compiled backend never drops frames).
 * want_try: does it use try or throw? Then an exception's trace must name
 * every function; one that calls itself may still reuse its frame (it is in
 * the trace anyway, and deep recursion through `return f(...)` works). */
static int vm_ast_uses_introspect(StradaValue *v, int depth, int want_try) {
    v = ast_deref(v);
    if (!v || STRADA_IS_TAGGED_INT(v) || depth > 4000) return 0;
    if (v->type == STRADA_ARRAY) {
        StradaArray *av = v->value.av;
        for (size_t i = 0; av && i < av->size; i++)
            if (vm_ast_uses_introspect(av->elements[av->head + i], depth + 1, want_try)) return 1;
        return 0;
    }
    if (v->type != STRADA_HASH) return 0;
    if (want_try) {
        if (strada_hash_get(v->value.hv, "type") && ((int)ast_int(v, "type") == NI_TRY_CATCH || (int)ast_int(v, "type") == NI_THROW)) return 1;
    } else if (strada_hash_get(v->value.hv, "type") && (int)ast_int(v, "type") == NI_CALL) {
        const char *n = ast_str(v, "name");
        if (n) {
            const char *b = strrchr(n, ':');
            b = b ? b + 1 : n;
            if (strcmp(b, "caller") == 0 || strcmp(b, "stack_trace") == 0 || strcmp(b, "stacktrace") == 0 ||
                strcmp(b, "stacktrace_str") == 0 || strcmp(b, "exception_trace") == 0) return 1;
        }
    }
    StradaHash *hv = v->value.hv;
    for (uint32_t i = 0; hv && i < hv->next_slot; i++) {
        StradaValue *c = hv->entries[i].value;
        if (!hv->entries[i].key || !c || STRADA_IS_TAGGED_INT(c)) continue;
        if (c->type == STRADA_REF || c->type == STRADA_HASH || c->type == STRADA_ARRAY)
            if (vm_ast_uses_introspect(c, depth + 1, want_try)) return 1;
    }
    return 0;
}

/* Any before/after/around on a method named "new": generated
 * constructors are then never built at the call site (the modifier
 * wrappers are made after the functions compile). */
static int vm_ast_has_new_modifier(StradaValue *ast) {
    StradaValue *pm = ast_deref(ast_get(ast, "method_modifiers"));
    if (pm && !STRADA_IS_TAGGED_INT(pm) && pm->type == STRADA_ARRAY) {
        for (size_t i = 0; i < pm->value.av->size; i++) {
            StradaValue *m = ast_deref(strada_array_get(pm->value.av, (int64_t)i));
            if (m && !STRADA_IS_TAGGED_INT(m) && m->type == STRADA_HASH && strcmp(ast_str(m, "method_name"), "new") == 0) return 1;
        }
    }
    StradaValue *pk = ast_deref(ast_get(ast, "packages"));
    if (pk && !STRADA_IS_TAGGED_INT(pk) && pk->type == STRADA_ARRAY) {
        for (size_t i = 0; i < pk->value.av->size; i++) {
            StradaValue *pg = ast_deref(strada_array_get(pk->value.av, (int64_t)i));
            if (!pg || STRADA_IS_TAGGED_INT(pg) || pg->type != STRADA_HASH) continue;
            StradaValue *ms = ast_deref(ast_get(pg, "modifiers"));
            if (!ms || STRADA_IS_TAGGED_INT(ms) || ms->type != STRADA_ARRAY) continue;
            for (size_t j = 0; j < ms->value.av->size; j++) {
                StradaValue *m = ast_deref(strada_array_get(ms->value.av, (int64_t)j));
                if (m && !STRADA_IS_TAGGED_INT(m) && m->type == STRADA_HASH && strcmp(ast_str(m, "method"), "new") == 0) return 1;
            }
        }
    }
    return 0;
}

/* $Pkg::name variables the program names (the parser's record "pq", keys
 * "SIGIL:Pkg::name"): each is a global whether or not a package declares
 * it, as in compiled code. Keys as register_our_var gets them from an `our`
 * declaration: "Pkg::name", "Pkg::@name"; package main's without the prefix. */
static void vm_register_qualified_vars(StradaValue *ast) {
    StradaValue *bi = ast_deref(ast_get(ast, "bi"));
    if (!bi || STRADA_IS_TAGGED_INT(bi) || bi->type != STRADA_HASH) return;
    StradaValue *pq = ast_deref(ast_get(bi, "pq"));
    if (!pq || STRADA_IS_TAGGED_INT(pq) || pq->type != STRADA_HASH) return;
    StradaArray *keys = strada_hash_keys(pq->value.hv);
    if (!keys) return;
    for (size_t i = 0; i < keys->size; i++) {
        StradaValue *kv = strada_array_get(keys, (int64_t)i);
        if (!kv || STRADA_IS_TAGGED_INT(kv) || kv->type != STRADA_STR || !kv->value.pv) continue;
        const char *k = kv->value.pv;
        if (!k[0] || k[1] != ':') continue;
        char sg = k[0];
        const char *qname = k + 2;
        if (strncmp(qname, "main::", 6) == 0) qname += 6;
        char sqbuf[300];
        if (sg == '@' || sg == '%') {
            const char *last = strrchr(qname, ':');
            if (last && last > qname && last[-1] == ':')
                snprintf(sqbuf, sizeof(sqbuf), "%.*s%c%s", (int)(last + 1 - qname), qname, sg, last + 1);
            else
                snprintf(sqbuf, sizeof(sqbuf), "%c%s", sg, qname);
            qname = sqbuf;
        }
        register_our_var(qname);
    }
    strada_free_array(keys);
}

/* The length of the package part of function NAME (A_B_f of package A::B: 3),
 * -1 for package main, 0 when NAME does not start with it. */
/* A BEGIN or END block's frame: the file and package it is written in */
static void vm_block_frame(VMChunk *c, StradaValue *block) {
    const char *f = ast_str(block, "file"), *p = ast_str(block, "source_module");
    if (!f || !f[0]) f = g_vm_src_file;
    if (f && f[0]) c->src_file = strdup(f);
    if (p && p[0]) c->frame_pkg = strdup(p);
}

static int vm_func_pkg_len(const char *name, const char *pkg) {
    if (!pkg || !pkg[0] || strcmp(pkg, "main") == 0) return -1;
    int n = 0;
    for (const char *p = pkg; *p; p++) {
        char want = *p;
        if (p[0] == ':' && p[1] == ':') { want = '_'; p++; }
        if (!name || name[n] != want) return 0;
        n++;
    }
    return name[n] == '_' ? n : 0;
}

VMProgram *vm_compile_program(StradaValue *ast) {
    g_vm_structs = ast_get(ast, "structs");
    g_vm_src_file = ast_str(ast, "source_file");
    g_vm_prog_ast = ast;
    g_vm_no_tail_calls = vm_ast_uses_introspect(ast_get(ast, "functions"), 0, 0) ? 1
                       : vm_ast_uses_introspect(ast_get(ast, "functions"), 0, 1) ? 2 : 0;
    /* link_lib "z"; ... : libraries the program's __C__ blocks need */
    {
        StradaValue *ll = ast_deref(ast_get(ast, "link_libs"));
        if (ll && !STRADA_IS_TAGGED_INT(ll) && ll->type == STRADA_ARRAY && ll->value.av->size > 0) {
            size_t cap = 16, len = 0;
            char *fl = malloc(cap);
            fl[0] = 0;
            for (size_t i = 0; i < ll->value.av->size; i++) {
                StradaValue *nm = strada_array_get(ll->value.av, (int64_t)i);
                if (!nm || STRADA_IS_TAGGED_INT(nm) || nm->type != STRADA_STR || !nm->value.pv) continue;
                const char *n = nm->value.pv;
                int safe = n[0] != 0;
                for (const char *c = n; *c; c++)
                    if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-' || *c == '.' || *c == '+')) safe = 0;
                if (!safe) continue;
                size_t need = len + strlen(n) + 4;
                if (need >= cap) { cap = need * 2; fl = realloc(fl, cap); }
                len += (size_t)sprintf(fl + len, " -l%s", n);
            }
            prog_link_flags_pending = fl;
        }
    }
    g_vm_uses_tie = vm_ast_uses_tie(ast_get(ast, "functions"), 0);
    vm_sc_pass(ast, 0);
    reset_compiler_globals();
    vm_register_qualified_vars(ast);
    VMProgram *prog = vm_program_new();
    prog->cblock_link_flags = prog_link_flags_pending;
    prog_link_flags_pending = NULL;
    VM *saved_vm = NULL;
    vm_gc_set_compiling_prog(prog, &saved_vm);
    g_prog_has_overloads = ast_program_has_overloads(ast);
    {
        extern int g_vm_dz_force;
        g_prog_dtor = g_vm_whole_program ? (g_vm_dz_force || ast_program_has_destroy(ast)) : 0;
        /* a program that opens files or sockets (the parser notes the
         * calls: `hnd` in the shared record) follows its handles, so that
         * one dropped without close() is closed at once, as compiled */
        if (!g_prog_dtor && g_vm_whole_program) {
            StradaValue *pbi = ast_deref(ast_get(ast, "bi"));
            if (pbi && !STRADA_IS_TAGGED_INT(pbi) && pbi->type == STRADA_HASH && ast_int(pbi, "hnd") == 1) g_prog_dtor = 2;
        }
    }
    prog->dtor_mode = g_prog_dtor;
    {
        StradaValue *qwi = ast_deref(ast_get(ast, "qw_imports"));
        g_qw_imports = (qwi && !STRADA_IS_TAGGED_INT(qwi) && qwi->type == STRADA_HASH) ? qwi : NULL;
    }

    StradaValue *funcs = ast_get(ast, "functions");
    int func_count = (int)ast_int(ast, "function_count");
    g_vm_check_calls = g_vm_whole_program || g_vm_eval_checks;
    for (int i = 0; g_vm_eval_checks && i < func_count; i++) {
        if (strstr(ast_str(ast_arr_get(funcs, i), "name"), "__strada_eval_top_start__")) g_vm_check_calls = 0;
    }
    g_vm_ast_funcs = funcs;
    g_vm_ast_func_count = func_count;
    g_vm_ctor_inline_off = vm_ast_has_new_modifier(ast);

    StradaValue *inherits = ast_get(ast, "inherits");

    int total_errors = 0;

    /* Process import_lib declarations — must be done before function compilation
     * so that calls to imported functions can be resolved */
    total_errors += process_import_libs(prog, ast);

    {
        const char *sf = ast_str(ast, "source_file");
        if (!sf || !sf[0]) sf = ast_str(ast, "filename");
        g_source_file = strdup((sf && sf[0]) ? sf : "(eval)");
    }

    /* Register enum constants before compiling globals, BEGIN blocks, and functions */
    StradaValue *enums_arr = ast_get(ast, "enums");
    int enum_count = (int)ast_int(ast, "enum_count");
    for (int ei = 0; ei < enum_count; ei++) {
        StradaValue *en = ast_arr_get(enums_arr, ei);
        const char *ename = ast_str(en, "name");
        StradaValue *members = ast_get(en, "members");
        int mcount = (int)ast_int(en, "member_count");
        if (!ename || !ename[0]) continue;
        char norm_en[256];
        size_t nj = 0;
        for (size_t k = 0; ename[k] && nj < sizeof(norm_en) - 1; k++) {
            if (ename[k] == ':' && ename[k + 1] == ':') {
                norm_en[nj++] = '_';
                k++;
            } else {
                norm_en[nj++] = ename[k];
            }
        }
        norm_en[nj] = '\0';
        for (int mi = 0; mi < mcount; mi++) {
            StradaValue *mem = ast_arr_get(members, mi);
            const char *mname = ast_str(mem, "name");
            int64_t mval = ast_int(mem, "value");
            if (!mname || !mname[0]) continue;
            char k1[512], k2[512];
            snprintf(k1, sizeof(k1), "%s::%s", ename, mname);
            snprintf(k2, sizeof(k2), "%s_%s", norm_en, mname);
            register_enum_val(k1, mval);
            register_enum_val(k2, mval);
        }
    }

    g_prog_has_private = 0;
    g_prog_main_private = 0;
    for (int i = 0; i < func_count && !g_prog_has_private; i++) {
        StradaValue *pf = ast_arr_get(funcs, i);
        const char *pp = ast_str(pf, "package");
        if ((int)ast_int(pf, "is_private") == 1 && pp && pp[0] && strcmp(pp, "main") != 0) g_prog_has_private = 1;
        else if ((int)ast_int(pf, "is_private") == 1) g_prog_main_private = 1;
    }
    /* First pass: register all function names and signatures before globals,
     * BEGIN/END blocks, and functions compile so forward references work everywhere */
    for (int i = 0; i < func_count; i++) {
        StradaValue *func = ast_arr_get(funcs, i);
        const char *fname = ast_str(func, "name");
        if (vm_is_redundant_extern_decl(funcs, func_count, func)) continue;
        int existing = vm_program_find_func(prog, fname);
        if (existing >= 0 && g_vm_whole_program && !((int)ast_int(func, "is_extern") == 1 && (int)ast_int(func, "has_body") != 1)) {
            /* the second definition used to replace the first silently */
            const char *dfl = ast_str(func, "file");
            fprintf(stderr, "%s:%d: error: function '%s' already defined\n", (dfl && dfl[0]) ? dfl : "program",
                    (int)ast_int(func, "line"), fname);
            total_errors++;
        }
        VMChunk *fc = (existing < 0) ? vm_program_add_func(prog, fname) : &prog->funcs[existing];
        int fidx_pass1 = (existing < 0) ? (int)(prog->func_count - 1) : existing;
        const char *fpkg = ast_str(func, "package");
        if (fpkg && fpkg[0] && strcmp(fpkg, "main") != 0) {
            const char *fbare = ast_str(func, "bare_name");
            if (fbare && fbare[0] && strcmp(fbare, fname) != 0) {
                register_pkg_func_alias(fbare, fpkg, fidx_pass1);
            } else {
                size_t plen = strlen(fpkg);
                if (fname && strlen(fname) > plen + 1 && strncmp(fname, fpkg, plen) == 0 &&
                    fname[plen] == '_') {
                    register_pkg_func_alias(fname + plen + 1, fpkg, fidx_pass1);
                }
            }
        }
        if ((int)ast_int(func, "is_private") == 1 && !fc->priv_pkg)
            fc->priv_pkg = strdup((fpkg && fpkg[0]) ? fpkg : "main");
        fc->pkg_len = (int)ast_int(func, "is_extern") == 1 ? 0 : vm_func_pkg_len(fname, fpkg);
        fc->pkg_colons = 0;
        for (const char *pc = fpkg; pc && (pc = strstr(pc, "::")); pc += 2) fc->pkg_colons++;
        fc->return_type = (int)ast_int(func, "return_type");
        fc->ret_never_list = (int)ast_int(func, "ret_never_list") == 1;
        fc->is_async = ((int)ast_int(func, "type") == NI_ASYNC_FUNC);
        int is_synth = (int)ast_int(func, "is_synthesized");
        StradaValue *fparams = ast_get(func, "params");
        int fparam_count = (int)ast_int(func, "param_count");
        int ffixed = 0;
        for (int pi = 0; pi < fparam_count; pi++) {
            StradaValue *fp = ast_arr_get(fparams, pi);
            const char *psig = ast_str(fp, "sigil");
            int is_va = (int)ast_int(fp, "is_variadic");
            if (is_va || (is_synth && psig[0] == '@')) fc->has_variadic = 1;
            else {
                ffixed++;
                if ((int)ast_int(fp, "has_default") != 1) fc->required_param_count = ffixed;
            }
        }
        fc->fixed_param_count = ffixed;
        fc->arity_known = 1;
    }

    /* Process global (our) declarations */
    StradaValue *globals = ast_get(ast, "globals");
    int global_count = (int)ast_int(ast, "global_count");
    if (global_count > 0) {
        /* Create an init function for globals */
        char iname[] = "__globals_init";
        VMChunk *ichunk = vm_program_add_func(prog, iname);
        int ifunc_idx = (int)(prog->func_count - 1);
        CompCtx ictx = {0};
        ictx.chunk = ichunk;
        ictx.prog = prog;
        ictx.func_name = iname;
        int icur_ld = 0;
        for (int i = 0; i < global_count; i++) {
            icur_ld = prescan_vm_labels(&ictx, ast_arr_get(globals, i), 0, icur_ld);
        }
        for (int i = 0; i < global_count; i++) {
            StradaValue *gdecl = ast_arr_get(globals, i);
            /* File-scope `my` decls share the our-global machinery in the
             * VM: BEGIN/END blocks and functions compile as separate chunks
             * and can only reach them through the global registry (compiled
             * C hoists these to file-scope statics). Retag as our-decl. */
            StradaValue *gnode = ast_deref(gdecl);
            int g_is_const = (gnode && !STRADA_IS_TAGGED_INT(gnode) && gnode->type == STRADA_HASH &&
                              (int)ast_int(gnode, "type") == NI_CONST_DECL);
            if (gnode && !STRADA_IS_TAGGED_INT(gnode) && gnode->type == STRADA_HASH &&
                ((int)ast_int(gnode, "type") == NI_VAR_DECL || g_is_const)) {
                const char *gname = ast_str(gnode, "name");
                const char *gsig = ast_str(gnode, "sigil");
                if (gname && gname[0] && g_is_const) {
                    /* the same constant twice in one package and file is an
                     * error (compiled Semantic register_globals) */
                    const char *cpk = ast_str(gnode, "package");
                    const char *cfl = ast_str(gnode, "file");
                    for (int pj = 0; pj < i; pj++) {
                        StradaValue *pn = ast_deref(ast_arr_get(globals, pj));
                        if (!pn || STRADA_IS_TAGGED_INT(pn) || pn->type != STRADA_HASH ||
                            (int)ast_int(pn, "type") != NI_CONST_DECL) continue;
                        const char *ppk = ast_str(pn, "package");
                        const char *pfl = ast_str(pn, "file");
                        const char *pnm = ast_str(pn, "name");
                        if (pnm && strcmp(pnm, gname) == 0 && strcmp(ppk ? ppk : "", cpk ? cpk : "") == 0 &&
                            strcmp(pfl ? pfl : "", cfl ? cfl : "") == 0) {
                            fprintf(stderr, "VM compile error (%s): constant '%s' already defined (previous definition at line %d)\n",
                                    vm_ce_at((int)ast_int(gnode, "line")), gname, (int)ast_int(pn, "line"));
                            total_errors++;
                            break;
                        }
                    }
                }
                if (gname && gname[0]) {
                    int ndup = 0;
                    char gsc = (gsig && gsig[0]) ? gsig[0] : '$';
                    for (int k = 0; k < g_file_my_count; k++)
                        if (g_file_my[k].sigil == ((gsig && gsig[0]) ? gsig[0] : '$') && strcmp(g_file_my[k].name, gname) == 0) ndup++;
                    char keybuf[300];
                    if (ndup > 0) snprintf(keybuf, sizeof(keybuf), "%s__shadow%d", gname, ndup);
                    else snprintf(keybuf, sizeof(keybuf), "%s", gname);
                    g_file_my = realloc(g_file_my, (size_t)(g_file_my_count + 1) * sizeof(VMFileMyDecl));
                    VMFileMyDecl *fd = &g_file_my[g_file_my_count++];
                    fd->name = strdup(gname);
                    fd->key = strdup(keybuf);
                    fd->file = strdup(vm_node_file_key(gnode));
                    const char *gpkg = ast_str(gnode, "source_module");
                    fd->pkg = strdup((gpkg && gpkg[0]) ? gpkg : "main");
                    fd->is_const = g_is_const;
                    fd->sigil = (gsig && gsig[0]) ? gsig[0] : '$';
                    fd->line = (int)ast_int(gnode, "line");
                    fd->tpos = (int)ast_int(gnode, "tpos");
                    if (ndup > 0)
                        strada_hash_set_take(gnode->value.hv, "name", strada_new_str(keybuf));
                }
            }
            if (gnode && !STRADA_IS_TAGGED_INT(gnode) && gnode->type == STRADA_HASH &&
                (int)ast_int(gnode, "type") == NI_VAR_DECL) {
                strada_hash_set_take(gnode->value.hv, "type",
                                     strada_new_int(NI_OUR_DECL));
            }
            ictx.chunk = &prog->funcs[ifunc_idx];
            /* the package it is written in, for its calls */
            ictx.cur_package = gnode && !STRADA_IS_TAGGED_INT(gnode) && gnode->type == STRADA_HASH ? ast_str(gnode, "source_module") : NULL;
            g_cur_func_node = gnode;
            compile_stmt(&ictx, gdecl);
        }
        ichunk = &prog->funcs[ifunc_idx]; /* refresh after potential realloc */
        ictx.chunk = ichunk;
        resolve_vm_gotos(&ictx);
        vm_chunk_emit(ichunk, OP_PUSH_INT);
        vm_chunk_emit_i64(ichunk, 0);
        vm_chunk_emit(ichunk, OP_RETURN);
        if (ichunk->code_len > 0xFFFF) {
            fprintf(stderr, "VM compile error: __globals_init compiles to %zu bytes of bytecode, "
                            "exceeding the VM backend's 65535-byte limit\n",
                    (size_t)ichunk->code_len);
            ictx.errors++;
        }
        total_errors += ictx.errors;
        int ifinal_lc = ictx.max_local_count > ictx.local_count ? ictx.max_local_count : ictx.local_count;
        ichunk->local_count = ifinal_lc;
        for (int j = 0; j < ifinal_lc; j++) if (ictx.local_names[j]) free(ictx.local_names[j]);
        for (int j = 0; j < ictx.capture_count; j++) free(ictx.captures[j].name);
        ctx_free_local_restores(&ictx);

        int fidx = vm_program_find_func(prog, iname);
        /* Add as a BEGIN block so it runs first */
        prog->begin_blocks = realloc(prog->begin_blocks, (prog->begin_count + 1) * sizeof(int));
        prog->begin_blocks[prog->begin_count++] = fidx;
    }

    /* Compile BEGIN blocks */
    StradaValue *begin_blocks = ast_get(ast, "begin_blocks");
    int begin_count = (int)ast_int(ast, "begin_block_count");
    for (int i = 0; i < begin_count; i++) {
        StradaValue *block = ast_arr_get(begin_blocks, i);
        g_cur_func_node = ast_deref(block);     /* whose file-level names it sees */
        char bname[64];
        snprintf(bname, sizeof(bname), "__begin_%d", i);
        VMChunk *bchunk = vm_program_add_func(prog, bname);
        int bfunc_idx = (int)(prog->func_count - 1);
        CompCtx bctx = {0};
        bctx.chunk = bchunk;
        bctx.prog = prog;
        bctx.func_name = bname;
        bctx.cur_package = ast_str(block, "source_module");
        vm_block_frame(bchunk, block);
        prescan_vm_labels(&bctx, block, 0, 0);
        compile_block(&bctx, block);
        bchunk = &prog->funcs[bfunc_idx]; /* refresh after potential realloc */
        bctx.chunk = bchunk;
        resolve_vm_gotos(&bctx);
        vm_chunk_emit(bchunk, OP_PUSH_INT);
        vm_chunk_emit_i64(bchunk, 0);
        vm_chunk_emit(bchunk, OP_RETURN);
        if (bchunk->code_len > 0xFFFF) {
            fprintf(stderr, "VM compile error: BEGIN block '%s' compiles to %zu bytes of bytecode, "
                            "exceeding the VM backend's 65535-byte limit\n",
                    bname, (size_t)bchunk->code_len);
            bctx.errors++;
        }
        total_errors += bctx.errors;
        int bfinal_lc = bctx.max_local_count > bctx.local_count ? bctx.max_local_count : bctx.local_count;
        bchunk->local_count = bfinal_lc;
        for (int j = 0; j < bfinal_lc; j++) if (bctx.local_names[j]) free(bctx.local_names[j]);
        for (int j = 0; j < bctx.capture_count; j++) free(bctx.captures[j].name);
        ctx_free_local_restores(&bctx);

        int fidx = vm_program_find_func(prog, bname);
        prog->begin_blocks = realloc(prog->begin_blocks, (prog->begin_count + 1) * sizeof(int));
        prog->begin_blocks[prog->begin_count++] = fidx;
    }

    /* `use Module;` calls Module::import(PKG, []) before main runs (the
     * compiled backend's main prologue; the import list is not passed) */
    {
        StradaValue *icalls = ast_get(ast, "import_calls");
        int icount = (int)ast_int(ast, "import_call_count");
        int nemit = 0;
        VMChunk *mchunk = NULL;
        int mfidx = -1;
        CompCtx mctx = {0};
        for (int i = 0; i < icount; i++) {
            StradaValue *ci = ast_arr_get(icalls, i);
            if ((int)ast_int(ci, "is_import_lib") == 1) continue;
            const char *ifn = ast_str(ci, "func_name");
            const char *ipkg = ast_str(ci, "pkg_name");
            if (!mchunk) {
                mchunk = vm_program_add_func(prog, "__import_calls");
                mfidx = (int)(prog->func_count - 1);
                mctx.chunk = mchunk;
                mctx.prog = prog;
                mctx.func_name = "__import_calls";
            }
            int ifidx = resolve_func_idx_for_ctx(&mctx, ifn, NULL, 0);
            if (ifidx < 0) continue;
            mchunk = &prog->funcs[mfidx];
            mctx.chunk = mchunk;
            size_t pidx = vm_chunk_add_str_const(mchunk, (ipkg && ipkg[0]) ? ipkg : "main");
            vm_chunk_emit(mchunk, OP_PUSH_STR);
            vm_chunk_emit_u16(mchunk, (uint16_t)pidx);
            int iargc = 1;
            {
                /* `use Mod qw(a b);`: import(PKG, LIST) gets the list (Perl):
                 * each name is an argument (the list parameter is slurpy) */
                StradaValue *iargs = ast_deref(ast_get(ci, "args"));
                if (iargs && !STRADA_IS_TAGGED_INT(iargs) && iargs->type == STRADA_ARRAY) {
                    for (size_t ia = 0; ia < iargs->value.av->size && iargc < 250; ia++) {
                        StradaValue *aw = strada_array_get(iargs->value.av, (int64_t)ia);
                        char *aws = strada_to_str(aw);
                        size_t awi = vm_chunk_add_str_const(mchunk, aws ? aws : "");
                        free(aws);
                        vm_chunk_emit(mchunk, OP_PUSH_STR);
                        vm_chunk_emit_u16(mchunk, (uint16_t)awi);
                        iargc++;
                    }
                }
            }
            if (!prog->funcs[ifidx].has_variadic && prog->funcs[ifidx].arity_known && iargc > prog->funcs[ifidx].fixed_param_count) {
                /* an import() that declares no list parameter gets the package only */
                for (int ix = prog->funcs[ifidx].fixed_param_count > 1 ? prog->funcs[ifidx].fixed_param_count : 1; ix < iargc; ix++)
                    vm_chunk_emit(mchunk, OP_POP);
                iargc = prog->funcs[ifidx].fixed_param_count > 1 ? prog->funcs[ifidx].fixed_param_count : 1;
            }
            vm_chunk_emit(mchunk, OP_CALL);
            vm_chunk_emit_u16(mchunk, (uint16_t)ifidx);
            vm_chunk_emit(mchunk, (uint8_t)iargc);
            vm_chunk_emit(mchunk, OP_POP);
            nemit++;
        }
        if (mchunk) {
            vm_chunk_emit(mchunk, OP_PUSH_INT);
            vm_chunk_emit_i64(mchunk, 0);
            vm_chunk_emit(mchunk, OP_RETURN);
            mchunk->local_count = 0;
            if (nemit > 0) {
                prog->begin_blocks = realloc(prog->begin_blocks, (prog->begin_count + 1) * sizeof(int));
                prog->begin_blocks[prog->begin_count++] = mfidx;
            }
        }
    }

    /* Compile END blocks */
    StradaValue *end_blocks_arr = ast_get(ast, "end_blocks");
    int end_count = (int)ast_int(ast, "end_block_count");
    for (int i = 0; i < end_count; i++) {
        StradaValue *block = ast_arr_get(end_blocks_arr, i);
        g_cur_func_node = ast_deref(block);
        char ename[64];
        snprintf(ename, sizeof(ename), "__end_%d", i);
        VMChunk *echunk = vm_program_add_func(prog, ename);
        int efunc_idx = (int)(prog->func_count - 1);
        CompCtx ectx = {0};
        ectx.chunk = echunk;
        ectx.prog = prog;
        ectx.func_name = ename;
        ectx.cur_package = ast_str(block, "source_module");
        vm_block_frame(echunk, block);
        prescan_vm_labels(&ectx, block, 0, 0);
        compile_block(&ectx, block);
        echunk = &prog->funcs[efunc_idx]; /* refresh after potential realloc */
        ectx.chunk = echunk;
        resolve_vm_gotos(&ectx);
        vm_chunk_emit(echunk, OP_PUSH_INT);
        vm_chunk_emit_i64(echunk, 0);
        vm_chunk_emit(echunk, OP_RETURN);
        if (echunk->code_len > 0xFFFF) {
            fprintf(stderr, "VM compile error: END block '%s' compiles to %zu bytes of bytecode, "
                            "exceeding the VM backend's 65535-byte limit\n",
                    ename, (size_t)echunk->code_len);
            ectx.errors++;
        }
        total_errors += ectx.errors;
        int efinal_lc = ectx.max_local_count > ectx.local_count ? ectx.max_local_count : ectx.local_count;
        echunk->local_count = efinal_lc;
        for (int j = 0; j < efinal_lc; j++) if (ectx.local_names[j]) free(ectx.local_names[j]);
        for (int j = 0; j < ectx.capture_count; j++) free(ectx.captures[j].name);
        ctx_free_local_restores(&ectx);

        int fidx = vm_program_find_func(prog, ename);
        prog->end_blocks = realloc(prog->end_blocks, (prog->end_count + 1) * sizeof(int));
        prog->end_after = realloc(prog->end_after, (size_t)(prog->end_count + 1) * sizeof(int));
        prog->end_after[prog->end_count] = (int)ast_int(block, "after_begins");
        prog->end_blocks[prog->end_count++] = fidx;
    }

    /* Second pass: compile all non-main functions */
    for (int i = 0; i < func_count; i++) {
        StradaValue *func = ast_arr_get(funcs, i);
        const char *fname = ast_str(func, "name");
        if (g_vm_eval_checks && strstr(fname, "__strada_eval_top_start__")) g_vm_check_calls = 1;

        if (strcmp(fname, "main") != 0 && !vm_is_redundant_extern_decl(funcs, func_count, func)) {
            total_errors += compile_function(prog, func);
        }
    }

    /* Compile main last */
    for (int i = 0; i < func_count; i++) {
        StradaValue *func = ast_arr_get(funcs, i);
        const char *fname = ast_str(func, "name");
        if (strcmp(fname, "main") == 0) {
            total_errors += compile_function(prog, func);
        }
    }

    if (total_errors > 0) {
        fprintf(stderr, "%d error%s during compilation\n", total_errors, total_errors > 1 ? "s" : "");
        vm_gc_set_compiling_prog(NULL, &saved_vm);
        reset_compiler_globals();
        vm_program_free(prog);
        return NULL;
    }

    /* Store inheritance info */
    if (inherits) {
        StradaValue *inh_arr = ast_deref(inherits);
        if (inh_arr && !STRADA_IS_TAGGED_INT(inh_arr) && inh_arr->type == STRADA_ARRAY) {
            int count = (int)inh_arr->value.av->size;
            prog->inherits = calloc(count, sizeof(VMInherit));
            prog->inherit_count = 0;
            for (int i = 0; i < count; i++) {
                StradaValue *entry = ast_deref(strada_array_get(inh_arr->value.av, i));
                if (!entry || STRADA_IS_TAGGED_INT(entry) || entry->type != STRADA_HASH) continue;
                StradaValue *child_sv = strada_hash_get(entry->value.hv, "child");
                StradaValue *parent_sv = strada_hash_get(entry->value.hv, "parent");
                if (!child_sv || !parent_sv) continue;
                prog->inherits[prog->inherit_count].child = strdup(child_sv->value.pv);
                prog->inherits[prog->inherit_count].parent = strdup(parent_sv->value.pv);
                prog->inherit_count++;
            }
        }
    }

    /* Process OOP declarations */
    /* Program-level __C__ blocks: in compiled mode these are emitted at C
     * file scope (static helpers, #includes) visible to every function-level
     * block. The JIT compiles blocks as separate .so units, so collect them
     * into a prelude prepended to each unit. */
    {
        StradaValue *pcb = ast_get(ast, "c_blocks");
        if (pcb) pcb = ast_deref(pcb);
        if (pcb && !STRADA_IS_TAGGED_INT(pcb) && pcb->type == STRADA_ARRAY) {
            size_t total = 0;
            int n = (int)pcb->value.av->size;
            for (int i = 0; i < n; i++) {
                StradaValue *cb = ast_deref(strada_array_get(pcb->value.av, i));
                if (cb && !STRADA_IS_TAGGED_INT(cb) && cb->type == STRADA_STR && cb->value.pv)
                    total += strlen(cb->value.pv) + 2;
            }
            if (total > 0) {
                char *prelude = malloc(total + 1);
                size_t off = 0;
                for (int i = 0; i < n; i++) {
                    StradaValue *cb = ast_deref(strada_array_get(pcb->value.av, i));
                    if (cb && !STRADA_IS_TAGGED_INT(cb) && cb->type == STRADA_STR && cb->value.pv) {
                        size_t l = strlen(cb->value.pv);
                        memcpy(prelude + off, cb->value.pv, l); off += l;
                        prelude[off++] = '\n';
                    }
                }
                prelude[off] = 0;
                prog->cblock_prelude = prelude;
            }
        }
    }

    process_oop_decls(prog, ast);

    /* Program-level method modifiers: `before "m" func(...)` parses into
     * $program->{method_modifiers} (mod_type/method_name/func_name/package),
     * NOT the per-package "modifiers" list process_oop_decls reads. */
    {
        StradaValue *pmods = ast_get(ast, "method_modifiers");
        if (pmods) pmods = ast_deref(pmods);
        if (pmods && !STRADA_IS_TAGGED_INT(pmods) && pmods->type == STRADA_ARRAY) {
            int pm_count = (int)pmods->value.av->size;
            for (int m = 0; m < pm_count; m++) {
                StradaValue *mod = ast_deref(strada_array_get(pmods->value.av, m));
                if (!mod || STRADA_IS_TAGGED_INT(mod) || mod->type != STRADA_HASH) continue;
                const char *mod_type = ast_str(mod, "mod_type");
                const char *method = ast_str(mod, "method_name");
                const char *mod_func = ast_str(mod, "func_name");
                const char *mpkg = ast_str(mod, "package");
                int kind = -1;
                if (strcmp(mod_type, "before") == 0) kind = 0;
                else if (strcmp(mod_type, "after") == 0) kind = 1;
                else if (strcmp(mod_type, "around") == 0) kind = 2;
                if (kind >= 0 && method[0] && mod_func[0] && mpkg[0]) {
                    vm_program_add_modifier(prog, mpkg, method, mod_func, kind);
                }
            }
        }
    }

    synthesize_modifier_wrappers(prog);

    /* Process program-level overloads */
    StradaValue *prog_overloads = ast_get(ast, "overloads");
    if (prog_overloads) {
        prog_overloads = ast_deref(prog_overloads);
        if (prog_overloads && !STRADA_IS_TAGGED_INT(prog_overloads) && prog_overloads->type == STRADA_HASH) {
            /* prog_overloads is a hash of package_name -> hash of op -> method_name */
            StradaHash *oh = prog_overloads->value.hv;
            for (size_t oi = 0; oi < oh->next_slot; oi++) {
                StradaHashEntry *oe = &oh->entries[oi];
                if (!oe->key) continue;
                const char *cls = oe->key->data;
                StradaValue *pkg_ols = ast_deref(oe->value);
                if (!pkg_ols || STRADA_IS_TAGGED_INT(pkg_ols) || pkg_ols->type != STRADA_HASH) continue;
                StradaHash *poh = pkg_ols->value.hv;
                for (size_t pi = 0; pi < poh->next_slot; pi++) {
                    StradaHashEntry *pe = &poh->entries[pi];
                    if (!pe->key) continue;
                    const char *op = pe->key->data;
                    StradaValue *method_sv = pe->value;
                    if (!method_sv || STRADA_IS_TAGGED_INT(method_sv) || method_sv->type != STRADA_STR) continue;
                    const char *method = method_sv->value.pv;
                    if (op[0] && method[0]) {
                        vm_program_add_overload(prog, cls, op, method);
                    }
                }
            }
        }
    }

    vm_gc_set_compiling_prog(NULL, &saved_vm);
    reset_compiler_globals();
    return prog;
}
