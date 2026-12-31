/* strada_vm.h — Bytecode VM for Strada interpreter
 * Full language support: closures, try/catch, OOP, regex, I/O, etc. */

#ifndef STRADA_VM_H
#define STRADA_VM_H

/* memmem: glibc before 2.31 or so declares it only under _GNU_SOURCE, and
 * these must be set before the first system header. Without the
 * declaration memmem is an implicit int function and its result is cut to
 * 32 bits. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

/* Opcodes */
/* capture groups the VM keeps per match ($0..$N); groups beyond are dropped */
#define VM_RX_MAX 256

typedef enum {
    OP_NOP = 0,
    OP_PUSH_INT,        /* push immediate int64 */
    OP_PUSH_STR,        /* push string constant (index into string pool) */
    OP_PUSH_UNDEF,      /* push undef */
    OP_POP,             /* discard top of stack */
    OP_DUP,             /* duplicate top of stack */

    OP_LOAD_LOCAL,      /* push local variable by slot index */
    OP_STORE_LOCAL,     /* pop and store into local variable slot */

    OP_ADD,             /* pop 2, push sum */
    OP_SUB,             /* pop 2, push difference */
    OP_MUL,             /* pop 2, push product */
    OP_DIV,             /* pop 2, push quotient */
    OP_MOD,             /* pop 2, push remainder */

    OP_CONCAT,          /* pop 2 strings, push concatenated */

    OP_EQ,              /* pop 2, push 1 if equal (numeric) */
    OP_NE,
    OP_LT,
    OP_GT,
    OP_LE,
    OP_GE,

    OP_STR_EQ,          /* string comparisons */
    OP_STR_NE,

    OP_JMP,             /* unconditional jump (u16 offset) */
    OP_JMP_IF_FALSE,    /* pop, jump if falsy */
    OP_JMP_IF_TRUE,     /* pop, jump if truthy (for ||) */

    OP_CALL,            /* call function (u16 func_index, u8 arg_count) */
    OP_RETURN,          /* return top of stack */

    OP_SAY,             /* pop and print with newline */
    OP_PRINT,           /* pop and print without newline */

    OP_INCR,            /* increment local variable in-place */
    OP_DECR,            /* decrement local variable in-place */

    /* Array operations */
    OP_NEW_ARRAY,       /* push empty array (u32 capacity hint follows) */
    OP_ARRAY_PUSH,      /* pop value, pop array, push to array */
    OP_ARRAY_GET,       /* pop index, pop array, push element */
    OP_ARRAY_SET,       /* pop value, pop index, pop array, set element */
    OP_ARRAY_SIZE,      /* pop array, push int size */

    /* Hash operations */
    OP_NEW_HASH,        /* push empty hash (u32 capacity hint follows) */
    OP_HASH_GET,        /* pop key(str), pop hash, push value */
    OP_HASH_SET,        /* pop value, pop key(str), pop hash, set key=value */
    OP_HASH_DELETE,     /* pop key(str), pop hash, delete key */
    OP_HASH_KEYS,       /* pop hash, push array of keys (as strings) */

    /* String operations */
    OP_STR_LEN,         /* pop string, push int length */
    OP_STR_SPLIT,       /* pop str, pop delimiter, push array */
    OP_STR_SPLIT_LIMIT, /* pop str, pop delimiter, pop limit(int), push array */
    OP_STR_REPLACE,     /* pop replacement, pop pattern, pop str, push new str */

    /* OOP */
    OP_HASH_BLESS,      /* pop class_name(str), pop hash, set __class__, push hash */
    OP_HASH_REF,        /* pop hash, wrap in ref (hash becomes object) */

    /* Defined-or */
    OP_IS_UNDEF,        /* pop, push 1 if undef, 0 otherwise */

    OP_ISA,             /* pop class_name(str), pop object(hash), push 1 if isa, 0 otherwise */

    OP_ISA_OBJ,         /* the same for $x->isa(..): throws when x is no object or class name */

    OP_APPEND_LOCAL,    /* pop value, append to string in local[u16] in-place (StringBuilder) */

    /* Fused hash ops with concat key */
    OP_HASH_GET_CONCAT,
    OP_HASH_SET_CONCAT,
    OP_HASH_DEL_CONCAT,

    OP_HALT,            /* stop execution */

    /* === Phase 2+ opcodes === */

    /* Builtins dispatch */
    OP_BUILTIN,         /* u16 builtin_id, u8 argc — generic builtin call */

    /* Closures */
    OP_MAKE_CLOSURE,    /* u16 func_idx, u8 capture_count — create closure */
    OP_LOAD_CAPTURE,    /* u16 capture_index — load from closure captures */
    OP_STORE_CAPTURE,   /* u16 capture_index — store to closure captures */
    OP_CALL_CLOSURE,    /* u8 argc — call closure on top of stack */

    /* Regex */
    OP_REGEX_MATCH,     /* u16 pattern_str_idx, u8 flags — match, push 1/0 */
    OP_REGEX_NOT_MATCH, /* u16 pattern_str_idx, u8 flags — negated match */
    OP_LOAD_CAPTURE_VAR,/* u8 capture_number ($1-$9) */

    /* Try/catch/throw */
    OP_TRY_BEGIN,       /* u16 catch_offset — push exception handler */
    OP_TRY_END,         /* pop exception handler */
    OP_THROW,           /* pop value, throw exception */

    /* String ops */
    OP_SUBSTR,          /* pop len, pop start, pop str, push substr */
    OP_STR_INDEX,       /* pop needle, pop haystack, push index */
    OP_STR_UPPER,       /* pop str, push uppercased */
    OP_STR_LOWER,       /* pop str, push lowercased */
    OP_CHR,             /* pop int, push char string */
    OP_ORD,             /* pop str, push first char code */
    OP_CHOMP,           /* pop str, push chomp'd str (also in-place variant) */
    OP_TR,              /* u16 from_str_idx, u16 to_str_idx — transliterate */
    OP_STR_REPEAT,      /* pop count, pop str, push repeated */

    /* I/O */
    OP_SAY_FH,          /* pop str, pop fh — say to filehandle */
    OP_PRINT_FH,        /* pop str, pop fh — print to filehandle */

    /* Globals (our/local) */
    OP_LOAD_GLOBAL,     /* u16 name_str_idx — load from global registry */
    OP_STORE_GLOBAL,    /* u16 name_str_idx — store to global registry */
    OP_SAVE_GLOBAL,     /* u16 name_str_idx — save current global for local restore */
    OP_RESTORE_GLOBAL,  /* u16 name_str_idx — restore saved global */

    /* Method dispatch */
    OP_METHOD_CALL,     /* u16 method_str_idx, u8 argc — dynamic method dispatch */
    OP_DYN_METHOD_CALL, /* u8 argc — method name on stack */
    OP_CAN,             /* pop method_name, pop obj, push 1/0 */

    /* Logic/math */
    OP_NEGATE,          /* pop, push negated */
    OP_NOT,             /* pop, push !value */
    OP_DEFINED,         /* pop, push 1 if defined, 0 if undef */
    OP_ABS,             /* pop, push abs value */
    OP_POWER,           /* pop exp, pop base, push base**exp */
    OP_SPRINTF,         /* u8 argc — format string + args on stack */

    /* Array extras */
    OP_ARRAY_POP,       /* pop array, push popped element */
    OP_ARRAY_SHIFT,     /* pop array, push shifted element */
    OP_ARRAY_UNSHIFT,   /* pop value, pop array — unshift */
    OP_ARRAY_REVERSE,   /* pop array, push reversed */
    OP_ARRAY_JOIN,      /* pop array, pop separator, push joined string */
    OP_ARRAY_SORT,      /* sort with comparison — uses callback */

    /* Hash extras */
    OP_HASH_EXISTS,     /* pop key, pop hash, push 1/0 */

    /* Control flow */
    OP_FOREACH,         /* u16 var_slot, u16 body_end — iterate array */

    /* Loop control */
    OP_LOOP_BREAK,      /* u16 target — last */
    OP_LOOP_NEXT,       /* u16 target — next */
    OP_LOOP_REDO,       /* u16 target — redo */

    /* Ref */
    OP_REF_TYPE,        /* pop value, push type string */

    /* Overload-aware arithmetic */
    OP_ADD_OV,          /* like ADD but checks overloads */

    /* Switch */
    OP_SWITCH,          /* complex switch dispatch */

    /* Misc */
    OP_CHAR_AT,         /* pop idx, pop str, push char code at idx */
    OP_BYTES,           /* pop str, push byte length */

    /* Comparison operators */
    OP_STR_LT,          /* string less than */
    OP_STR_GT,          /* string greater than */
    OP_STR_LE,          /* string less than or equal */
    OP_STR_GE,          /* string greater than or equal */
    OP_SPACESHIP,       /* <=> operator */
    OP_STR_CMP,         /* cmp operator (string three-way compare) */

    OP_CALL_NATIVE,     /* u16 native_idx, u8 argc — call native (import_lib) function */

    OP_C_BLOCK,         /* u16 cblock_idx — JIT-compile and execute __C__ block */

    /* Bitwise operations */
    OP_BIT_AND,         /* pop 2, push a & b */
    OP_BIT_OR,          /* pop 2, push a | b */
    OP_BIT_XOR,         /* pop 2, push a ^ b */
    OP_BIT_SHL,         /* pop 2, push a << b */
    OP_BIT_SHR,         /* pop 2, push a >> b */
    OP_BIT_NOT,         /* pop 1, push ~a */
    OP_BIT_UAND,        /* the same on untyped values: 64 unsigned bits, as in Perl */
    OP_BIT_UOR,
    OP_BIT_UXOR,
    OP_BIT_USHL,
    OP_BIT_USHR,
    OP_BIT_UNOT,

    OP_APPEND_CONST,    /* u16 str_idx, u16 local_slot — append string const to local (no alloc) */

    OP_SLICE_IDXS,      /* pop idx_array, src_array, res_array — append src[i] for each i */
    OP_REGEX_FIND,      /* u16 pat_idx — pop start_pos, subject; push match_start, match_end (-1,-1 if none); sets captures */
    OP_SUPER_CALL,      /* u16 pkg_str_idx, u16 method_str_idx, u8 argc — SUPER::method($self, ...) */
    OP_ARRAY_EXTEND,    /* pop src, pop dst_array — append elements of src (if array) or src itself */
    OP_CALL_SPREAD,     /* u16 func_index — pop args_array, unpack and call function */
    OP_METHOD_CALL_SPREAD,  /* u16 method_str_idx — pop args_array, unpack and dispatch method */
    OP_CALL_CLOSURE_SPREAD, /* pop closure, pop args_array, unpack and call closure */
    OP_PUSH_FLOAT,      /* push immediate IEEE-754 double (8 bytes) */
    OP_LOAD_CAPTURE_CELL, /* u16 cap_idx — push raw VMCell pointer from enclosing closure */
    OP_RESET_LOCAL,     /* u16 slot — unbox cell / reset local slot on fresh my decl */
    OP_CASE_EQ,         /* pop 2, push 1 if equal (string-aware for switch cases) */
    OP_SAVE_HASH_ELEM,  /* pop key, pop hash — save hash element state for local */
    OP_RESTORE_HASH_ELEM, /* restore most recent saved hash element */
    OP_MAKE_SREF_LOCAL, /* u16 local_slot — create live scalar ref to local */
    OP_MAKE_SREF_GLOBAL,/* u16 str_idx — create live scalar ref to global */
    OP_MAKE_SREF_VAL,   /* pop value or VMCell — wrap in VMScalarRef */
    OP_DEREF_SCALAR,    /* pop ref/val — deref VMScalarRef if SREF */
    OP_CHECK_AV,        /* @{X}: X (top) must be an array, or undef */
    OP_CHECK_HV,        /* %{X}: X (top) must be a hash, or undef */
    OP_STORE_SREF,      /* pop newv, pop ref — store newv through VMScalarRef, push newv */
    OP_ARG_PRESENT,     /* u16 param_idx — push 1 if param_idx < frame->passed_argc else 0 */
    OP_SQ_COERCE,       /* u8 side (0=left, 1=right), u16 str_idx — restore 'x' str when peer is float/str */
    OP_POST_INCR,       /* u16 local_slot — push pre-increment value, increment local/tied scalar */
    OP_POST_DECR,       /* u16 local_slot — push pre-decrement value, decrement local/tied scalar */
    OP_WEAKEN_SLOT,     /* u8 kind, u16 slot_or_str — weaken ref in slot/container, push undef */
    OP_ISWEAK_SLOT,     /* u8 kind, u16 slot_or_str — push 1 if slot holds live weakref else 0 */
    OP_CLEAR_LOCALS,    /* u16 from_slot, u16 to_slot — set frame->locals[from..to-1] = undef */
    OP_FIELD_ACCESS,    /* u16 field_str_idx, u8 argc — $obj->field without parens */
    OP_MAP_PUSH,        /* pop src, pop dst_array — append elements if array (else push src incl. undef) */
    OP_SET_CALL_CTX,    /* u8 ctx (0=scalar, 1=array, 2=hash) — set pending call context */
    OP_INIT_GLOBAL,     /* u16 name_str_idx — store to global registry only if not already set */
    OP_PUSH_I8,         /* push immediate sign-extended int8 (1 byte) */
    OP_PUSH_I32,        /* push immediate sign-extended int32 (4 bytes) */
    OP_CAST_INT,        /* coerce top of stack to int in-place */
    OP_CAST_NUM,        /* coerce top of stack to num in-place */
    OP_SUB_LOCAL_I32,   /* u16 local_slot, i32 imm — push locals[slot] - imm */
    OP_ADD_LOCAL_I32,   /* u16 local_slot, i32 imm — push locals[slot] + imm */
    OP_ADD_LOCALS,      /* u16 slot_a, u16 slot_b — push locals[a] + locals[b] */
    OP_ADD_TO_LOCAL,    /* u16 dst_slot, u16 src_slot, u8 coerce — locals[dst] += locals[src] */
    OP_LT_LOCAL_I32_JMP_F,   /* u16 slot, i32 imm, u16 off — jump if !(locals[slot] < imm) */
    OP_LE_LOCAL_I32_JMP_F,   /* u16 slot, i32 imm, u16 off — jump if !(locals[slot] <= imm) */
    OP_LT_LOCAL_LOCAL_JMP_F, /* u16 slot_a, u16 slot_b, u16 off — jump if !(locals[a] < locals[b]) */
    OP_ADD_TO_LOCAL_VAL,     /* u16 dst_slot, u8 coerce — pop rhs; locals[dst] += rhs */
    OP_SUB_TO_LOCAL_VAL,     /* u16 dst_slot, u8 coerce — pop rhs; locals[dst] -= rhs */
    OP_BIT_AND_LOCAL_I32,    /* u16 slot, i32 imm — push locals[slot] & imm */
    OP_MOD_LOCAL_I32,        /* u16 slot, i32 imm (imm != 0) — push locals[slot] % imm (floored) */
    OP_HASH_GET_CONST,       /* u16 kidx — pop hash, push hash[const_str[kidx]] */
    OP_HASH_SET_CONST,       /* u16 kidx — pop val, pop hash, hash[const_str[kidx]] = val */
    OP_SUB_LOCALS,           /* u16 sa, u16 sb — push locals[sa] - locals[sb] */
    OP_MUL_LOCALS,           /* u16 sa, u16 sb — push locals[sa] * locals[sb] */
    OP_INCR_LT_I32_JMP_T,    /* u16 slot, i32 imm, u16 off — ++locals[slot]; if (locals[slot] < imm) jmp */
    OP_INCR_LE_I32_JMP_T,    /* u16 slot, i32 imm, u16 off — ++locals[slot]; if (locals[slot] <= imm) jmp */
    OP_INCR_LT_LOCAL_JMP_T,  /* u16 sa, u16 sb, u16 off — ++locals[sa]; if (locals[sa] < locals[sb]) jmp */
    OP_BIT_AND_ADD_I32,      /* u16 slot, i32 mask_imm, i32 add_imm — push (locals[slot] & mask_imm) + add_imm */
    OP_TAIL_CALL,            /* u16 func_idx, u8 argc — reuse frame & tail-call callee */
    OP_CAST_ASSIGN_INT,      /* coerce top of stack to int in-place unless blessed object */
    OP_CAST_ASSIGN_NUM,      /* coerce top of stack to num in-place unless blessed object */
    OP_STR_OV,               /* top of stack: a blessed object with a "" overload becomes its string
                              * (emitted before string builtins only in programs with overloads) */
    OP_JMP_IF_INT_LOCAL,     /* u16 slot, u16 off — jump if locals[slot] is an integer or undef
                              * (skips an `int` parameter's conversion prologue; JIT-compiled) */

    OP_CONCAT_N,             /* u8 n — pop n operands, push their concatenation in one
                              * allocation (a `.` chain of 3+ operands; never emitted in
                              * programs with overloads) */

    OP_DTOR_POLL,            /* end of a statement in a program that defines DESTROY:
                              * destroy tracked objects no longer referenced (vm_dz_poll) */
    OP_DZ_FRESH,             /* (same programs, after a bless) the object on top of the stack
                              * was allocated by this call of the function: no frame below
                              * can hold it */

    OP_OPCODE_COUNT     /* must be last */
} StradaOpcode;

/* Builtin IDs for OP_BUILTIN dispatch */
enum {
    BUILTIN_CORE_OPEN = 1,
    BUILTIN_CORE_CLOSE,
    BUILTIN_CORE_READLINE,
    BUILTIN_CORE_EOF,
    BUILTIN_CORE_SEEK,
    BUILTIN_CORE_TELL,
    BUILTIN_CORE_REWIND,
    BUILTIN_CORE_FLUSH,
    BUILTIN_CORE_SLURP,
    BUILTIN_CORE_SPEW,
    BUILTIN_CORE_QX,
    BUILTIN_CORE_SYSTEM,
    BUILTIN_CORE_GETENV,
    BUILTIN_CORE_SETENV,
    BUILTIN_CORE_TIME,
    BUILTIN_CORE_HIRES_TIME,
    BUILTIN_CORE_GLOBAL_SET,
    BUILTIN_CORE_GLOBAL_GET,
    BUILTIN_CORE_GLOBAL_EXISTS,
    BUILTIN_CORE_GLOBAL_DELETE,
    BUILTIN_CORE_GLOBAL_KEYS,
    BUILTIN_CORE_SET_RECURSION_LIMIT,
    BUILTIN_MATH_SQRT,
    BUILTIN_MATH_FLOOR,
    BUILTIN_MATH_CEIL,
    BUILTIN_MATH_POW,
    BUILTIN_MATH_SIN,
    BUILTIN_MATH_COS,
    BUILTIN_SELECT,
    BUILTIN_CORE_POPEN,
    BUILTIN_SIZE,
    BUILTIN_CHOMP_INPLACE,
    BUILTIN_MATH_ABS,
    BUILTIN_UCFIRST,
    BUILTIN_LCFIRST,
    BUILTIN_REPLACE,
    BUILTIN_REPLACE_ALL,
    BUILTIN_MATCH,
    BUILTIN_SORT_DEFAULT,
    BUILTIN_CORE_FILE_EXISTS,
    BUILTIN_CORE_UNLINK,
    BUILTIN_TRIM,
    BUILTIN_HEX,
    BUILTIN_OCT,
    BUILTIN_FILE_TEST_D,
    BUILTIN_FILE_TEST_F,
    BUILTIN_RANGE,
    BUILTIN_MATH_TAN,
    BUILTIN_MATH_ASIN,
    BUILTIN_MATH_ACOS,
    BUILTIN_MATH_ATAN,
    BUILTIN_MATH_ATAN2,
    BUILTIN_MATH_SINH,
    BUILTIN_MATH_COSH,
    BUILTIN_MATH_TANH,
    BUILTIN_MATH_LOG,
    BUILTIN_MATH_LOG10,
    BUILTIN_MATH_EXP,
    BUILTIN_MATH_ROUND,
    BUILTIN_MATH_FMOD,
    BUILTIN_MATH_FABS,
    BUILTIN_MATH_RAND,
    BUILTIN_MATH_SRAND,
    BUILTIN_MATH_HYPOT,
    BUILTIN_MATH_CBRT,
    BUILTIN_MATH_ISNAN,
    BUILTIN_MATH_ISINF,
    BUILTIN_MATH_ISFINITE,
    BUILTIN_STR_RINDEX,
    BUILTIN_STR_LTRIM,
    BUILTIN_STR_RTRIM,
    BUILTIN_STR_CHOP,
    BUILTIN_STR_REVERSE,
    BUILTIN_HASH_VALUES,
    BUILTIN_ARRAY_SPLICE,
    BUILTIN_HASH_EACH,
    BUILTIN_CORE_EXIT,
    BUILTIN_CORE_SLEEP,
    BUILTIN_CORE_USLEEP,
    BUILTIN_CORE_GETPID,
    BUILTIN_CORE_CHDIR,
    BUILTIN_CORE_GETCWD,
    BUILTIN_CORE_MKDIR,
    BUILTIN_CORE_RMDIR,
    BUILTIN_CORE_RENAME,
    BUILTIN_CORE_DIRNAME,
    BUILTIN_CORE_BASENAME,
    BUILTIN_CORE_STAT,
    BUILTIN_CORE_CHMOD,
    BUILTIN_CORE_READDIR,
    BUILTIN_CORE_PCLOSE,
    BUILTIN_CORE_ERRNO,
    BUILTIN_CORE_STRERROR,
    BUILTIN_CORE_ISATTY,
    BUILTIN_CORE_ARGV,
    BUILTIN_CORE_REALPATH,
    BUILTIN_CORE_LINK,
    BUILTIN_CORE_SYMLINK,
    BUILTIN_CORE_READLINK,
    BUILTIN_CORE_FORK,
    BUILTIN_CORE_WAIT,
    BUILTIN_CORE_WAITPID,
    BUILTIN_CORE_KILL,
    BUILTIN_CORE_SIGNAL,
    BUILTIN_CORE_ALARM,
    BUILTIN_CORE_PIPE,
    BUILTIN_CORE_DUP2,
    BUILTIN_CORE_ORD_BYTE,
    BUILTIN_CORE_BYTE,
    BUILTIN_CORE_GET_BYTE,
    BUILTIN_CORE_BYTE_LENGTH,
    BUILTIN_CORE_CALLER,
    BUILTIN_CORE_STACK_TRACE,
    BUILTIN_CORE_PACK,
    BUILTIN_CORE_UNPACK,
    BUILTIN_CORE_BASE64_ENCODE,
    BUILTIN_CORE_BASE64_DECODE,
    BUILTIN_CORE_QUOTEMETA,
    BUILTIN_CORE_FNMATCH,
    BUILTIN_CORE_FILE_EXT,
    BUILTIN_CORE_PATH_JOIN,
    BUILTIN_CORE_GETPPID,
    BUILTIN_CORE_LSTAT,
    BUILTIN_CORE_GLOB,
    BUILTIN_CORE_GETUID,
    BUILTIN_CORE_GETEUID,
    BUILTIN_CORE_GETGID,
    BUILTIN_CORE_GETEGID,
    BUILTIN_CORE_UMASK,
    BUILTIN_CORE_EXEC,
    BUILTIN_CORE_SRAND,
    BUILTIN_CORE_RAND,
    BUILTIN_CORE_TRUNCATE,
    BUILTIN_CORE_NANOSLEEP,
    BUILTIN_CORE_GETHOSTNAME,
    BUILTIN_CORE_ACCESS,

    /* Socket/networking */
    BUILTIN_CORE_SOCKET_CLIENT,
    BUILTIN_CORE_SOCKET_SERVER,
    BUILTIN_CORE_SOCKET_SERVER_BACKLOG,
    BUILTIN_CORE_SOCKET_SERVER_HOST,
    BUILTIN_CORE_SOCKET_ACCEPT,
    BUILTIN_CORE_SOCKET_RECV,
    BUILTIN_CORE_SOCKET_SEND,
    BUILTIN_CORE_SOCKET_CLOSE,
    BUILTIN_CORE_SOCKET_FLUSH,
    BUILTIN_CORE_SOCKET_SELECT,
    BUILTIN_CORE_SOCKET_FD,
    BUILTIN_CORE_SOCKET_SET_NONBLOCKING,
    BUILTIN_CORE_UDP_SOCKET,
    BUILTIN_CORE_UDP_BIND,
    BUILTIN_CORE_UDP_SERVER,
    BUILTIN_CORE_UDP_RECVFROM,
    BUILTIN_CORE_UDP_SENDTO,

    /* C interop */
    BUILTIN_C_STR_TO_PTR,
    BUILTIN_C_PTR_TO_STR,
    BUILTIN_C_PTR_TO_STR_N,
    BUILTIN_C_ALLOC,
    BUILTIN_C_FREE,
    BUILTIN_C_REALLOC,
    BUILTIN_C_NULL,
    BUILTIN_C_IS_NULL,
    BUILTIN_C_PTR_ADD,
    BUILTIN_C_READ_INT8,
    BUILTIN_C_READ_INT16,
    BUILTIN_C_READ_INT32,
    BUILTIN_C_READ_INT64,
    BUILTIN_C_READ_PTR,
    BUILTIN_C_READ_FLOAT,
    BUILTIN_C_READ_DOUBLE,
    BUILTIN_C_WRITE_INT8,
    BUILTIN_C_WRITE_INT16,
    BUILTIN_C_WRITE_INT32,
    BUILTIN_C_WRITE_INT64,
    BUILTIN_C_WRITE_PTR,
    BUILTIN_C_WRITE_FLOAT,
    BUILTIN_C_WRITE_DOUBLE,
    BUILTIN_C_SIZEOF_INT,
    BUILTIN_C_SIZEOF_LONG,
    BUILTIN_C_SIZEOF_PTR,
    BUILTIN_C_SIZEOF_SIZE_T,
    BUILTIN_C_MEMCPY,
    BUILTIN_C_MEMSET,

    /* Terminal I/O */
    BUILTIN_CORE_TERM_ENABLE_RAW,
    BUILTIN_CORE_TERM_DISABLE_RAW,
    BUILTIN_CORE_TERM_ROWS,
    BUILTIN_CORE_TERM_COLS,
    BUILTIN_CORE_READ_BYTE,
    BUILTIN_CORE_TTYNAME,

    /* Async/threading */
    BUILTIN_THREAD_CREATE,
    BUILTIN_THREAD_JOIN,
    BUILTIN_THREAD_DETACH,
    BUILTIN_THREAD_SELF,
    BUILTIN_ASYNC_CHANNEL,
    BUILTIN_ASYNC_SEND,
    BUILTIN_ASYNC_RECV,
    BUILTIN_ASYNC_TRY_SEND,
    BUILTIN_ASYNC_TRY_RECV,
    BUILTIN_ASYNC_CLOSE,
    BUILTIN_ASYNC_IS_CLOSED,
    BUILTIN_ASYNC_LEN,
    BUILTIN_ASYNC_MUTEX,
    BUILTIN_ASYNC_LOCK,
    BUILTIN_ASYNC_UNLOCK,
    BUILTIN_ASYNC_TRY_LOCK,
    BUILTIN_ASYNC_MUTEX_DESTROY,
    BUILTIN_ASYNC_ATOMIC,
    BUILTIN_ASYNC_ATOMIC_LOAD,
    BUILTIN_ASYNC_ATOMIC_STORE,
    BUILTIN_ASYNC_ATOMIC_ADD,
    BUILTIN_ASYNC_ATOMIC_SUB,
    BUILTIN_ASYNC_ATOMIC_INC,
    BUILTIN_ASYNC_ATOMIC_DEC,
    BUILTIN_ASYNC_ATOMIC_CAS,

    /* Advanced OOP */
    BUILTIN_CORE_WEAKEN,
    BUILTIN_CORE_ISWEAK,
    BUILTIN_TIE,
    BUILTIN_UNTIE,
    BUILTIN_TIED,
    BUILTIN_SUBSTR_REPL, /* (cur, off, len, repl) -> [new string, removed part] (Perl substr range rule) */
    BUILTIN_TIE_ASSIGN,  /* (target, new): CLEAR+STORE into a tied target -> target; else new */

    /* String operations */
    BUILTIN_STR_REPLACE_PLAIN,
    BUILTIN_STR_REPLACE_FIRST,
    BUILTIN_REGEX_REPLACE,
    BUILTIN_REGEX_REPLACE_ALL,

    /* StringBuilder */
    BUILTIN_SB_NEW,
    BUILTIN_SB_NEW_CAP,
    BUILTIN_SB_APPEND,
    BUILTIN_SB_TO_STRING,
    BUILTIN_SB_LENGTH,
    BUILTIN_SB_CLEAR,
    BUILTIN_SB_FREE,

    /* Dynamic loading */
    BUILTIN_CORE_DL_OPEN,
    BUILTIN_CORE_DL_SYM,
    BUILTIN_CORE_DL_CLOSE,
    BUILTIN_CORE_DL_ERROR,
    BUILTIN_CORE_DL_CALL_INT,
    BUILTIN_CORE_DL_CALL_STR,
    BUILTIN_CORE_DL_CALL_VOID,
    BUILTIN_CORE_DL_CALL_INT_SV,
    BUILTIN_CORE_DL_CALL_STR_SV,
    BUILTIN_CORE_DL_CALL_VOID_SV,

    /* CStruct */
    BUILTIN_CORE_CSTRUCT_NEW,
    BUILTIN_CORE_CSTRUCT_PTR,
    BUILTIN_CORE_CSTRUCT_SET_INT,
    BUILTIN_CORE_CSTRUCT_GET_INT,
    BUILTIN_CORE_CSTRUCT_SET_STRING,
    BUILTIN_CORE_CSTRUCT_GET_STRING,
    BUILTIN_CORE_CSTRUCT_SET_DOUBLE,
    BUILTIN_CORE_CSTRUCT_GET_DOUBLE,

    /* UTF-8 */
    BUILTIN_UTF8_IS_UTF8,
    BUILTIN_UTF8_NFC, BUILTIN_UTF8_NFD, BUILTIN_UTF8_NFKC, BUILTIN_UTF8_NFKD,
    BUILTIN_UTF8_VALID,
    BUILTIN_UTF8_ENCODE,
    BUILTIN_UTF8_DECODE,
    BUILTIN_UTF8_DOWNGRADE,
    BUILTIN_UTF8_UPGRADE,
    BUILTIN_UTF8_UNICODE_TO_NATIVE,

    /* Misc core */
    BUILTIN_CORE_WANTARRAY,
    BUILTIN_CORE_WANTSCALAR,
    BUILTIN_CORE_WANTHASH,
    BUILTIN_CORE_SELECT_FDS,
    BUILTIN_CORE_SET_BYTE,
    BUILTIN_CORE_BYTE_SUBSTR,

    /* Common bare functions */
    BUILTIN_DIE,
    BUILTIN_WARN,
    BUILTIN_BLESSED,
    BUILTIN_REFCOUNT,
    BUILTIN_TYPEOF,
    BUILTIN_DUMPER_STR,
    BUILTIN_NSORT,
    BUILTIN_CAST_INT,
    BUILTIN_CAST_NUM,
    BUILTIN_CAST_STR,
    BUILTIN_CORE_GET_RECURSION_LIMIT,
    BUILTIN_INHERIT,
    BUILTIN_SET_PACKAGE,
    BUILTIN_PRINTF,
    BUILTIN_HASH_FLAT,
    BUILTIN_EXC_TRACE,
    BUILTIN_FE_LISTIFY,   /* foreach over a call result: scalar -> 1-element list */
    BUILTIN_REV_LISTIFY,  /* reverse(X), list context: array as is, else [X] */
    BUILTIN_REV_JOINSTR,  /* reverse(LIST), scalar context: joined string, reversed */
    BUILTIN_CALL_NAMED_GUARDED, /* strada_call_named_guarded(NAME, ARG) on the VM's own function */
    BUILTIN_SAY_ARG,      /* say/print's single argument: an array -> its elements joined */
    BUILTIN_TYPEOF_TO_REF,
    BUILTIN_STACKTRACE_STR, /* stacktrace_str(): plain frame names */
    BUILTIN_UNI_ISA_OBJ,    /* the receiver of ->isa: throws for what is no object or class name */
    BUILTIN_UNI_CAN_OBJ,
    BUILTIN_SCALAR_VAL,     /* scalar(EXPR): an array's size, else the value */
    BUILTIN_LIST_LAST,      /* a slice in scalar context: its last element */
    BUILTIN_DUMP_R,         /* dump of a scalar expression: an array/hash in it is a reference */
    BUILTIN_DUMPER_STR_R, /* typeof of a scalar expression: "array"/"hash" -> "ref" */    /* () -> call stack captured at the latest throw */
    BUILTIN_CORO_OP,      /* (subop, ...): core::coro_* over the runtime coroutines */
    BUILTIN_ASYNC_OP,     /* (subop, ...): futures over the runtime pool (see vm.c) */
    BUILTIN_NUMIFY_EXACT, /* (str) -> exact int / uint64 / double */
    BUILTIN_INCR_VALUE,   /* (v, +1/-1) -> ++/-- of v (magic string ++, IV/UV/NV promotion) */
    BUILTIN_FE_WRITEBACK, /* (array, idx, value): foreach alias write-back while idx is in range */
    BUILTIN_STRUCT_FIELD_STORE, /* (v, kind) -> v as a C struct field stores it (1 int32, 2 num, 3 str[64]) */
    BUILTIN_POLL,         /* (array of {fd, events}, timeout) -> count; writes revents */
    BUILTIN_HASH_DELETE_SLICE, /* (hash, keys) -> removed values */
    BUILTIN_CHOMP_ARRAY,  /* (array) -> chars removed */
    BUILTIN_LIST_REPEAT,  /* (list, n) -> list repeated */
    BUILTIN_AUTOVIV_ARRAY, /* (v) -> v if array, new array if undef, else throws */
    BUILTIN_REGEX_LIST,   /* (subject, pattern, flags, global) -> list of captures */
    BUILTIN_GC_OP,        /* (subop[, n]): 0 collect 1 enable 2 disable 3 threshold 4 collections 5 freed */
    BUILTIN_SPEW_FH,      /* (fh, data) -> undef */
    BUILTIN_DEFAULT_CAP,  /* (which: 0 hash 1 array[, n]) -> capacity */
    BUILTIN_SPRINTF_LIST, /* ([fmt, args...]) -> sprintf */
    BUILTIN_PACK_LIST,    /* ([fmt, args...]) -> core::pack */
    BUILTIN_CONTAINER_REPLACE, /* (container, LIST) -> container, contents replaced in place */    /* (HASH) -> new array of key, value, ... */       /* (ARRAY of [fh,] fmt, args) -> printf */  /* set_package(NAME): current package for 1-arg inherit() */
    BUILTIN_CAPTURES,
    BUILTIN_NAMED_CAPTURES,
    BUILTIN_BYTE_INDEX,
    BUILTIN_CORE_OPEN_STR,
    BUILTIN_CORE_STR_FROM_FH,
    BUILTIN_ARRAY_SHALLOW_COPY,
    BUILTIN_HASH_SHALLOW_COPY,
    BUILTIN_REFTYPE,
    BUILTIN_DEREF,
    BUILTIN_IS_REF,
    BUILTIN_IS_REFTO,
    BUILTIN_REGEX_SUBST,
    BUILTIN_ARRAY_DELETE,
    BUILTIN_ARRAY_EXISTS,
    BUILTIN_ARRAY_UNSHIFT_LIST,
    BUILTIN_STR_INDEX_3,
    BUILTIN_CASE_EQ_CHAR,
    BUILTIN_UTF8_DECODE_WB,
    BUILTIN_UTF8_DOWNGRADE_WB,
    BUILTIN_UTF8_UPGRADE_WB,
    BUILTIN_REGEX_BYTE_SLICE,
    BUILTIN_SUBSTR_BYTES,
    BUILTIN_BYTE_AT,
    BUILTIN_CLONE,
    BUILTIN_VEC_GET,
    BUILTIN_VEC_SET,
    BUILTIN_DEREF_SET,
    BUILTIN_DEREF_ARRAY,
    BUILTIN_DEREF_HASH,
    BUILTIN_DUMP,
    BUILTIN_RESERVE,
    BUILTIN_CORE_WRITE_FD,
    BUILTIN_CORE_CLOSE_FD,
    BUILTIN_CORE_FWRITE,
    BUILTIN_CORE_FREAD,
    BUILTIN_STACKTRACE,
    BUILTIN_CORE_GC_COLLECT,
    BUILTIN_CAPTURE,
    BUILTIN_POST_OLD,          /* (v): what $x++ gives: v, or 0 for undef */
    BUILTIN_REGEX_GPOS_NEXT,   /* (subject, mstart, mend) -> next /g position (zero-width: +1 char) */
    BUILTIN_STD_HANDLE,        /* (n) -> filehandle for stdin (0) / stdout (1) / stderr (2) */
    BUILTIN_READ_ALL_LINES,    /* (fh) -> array of the remaining lines, newlines removed */
    BUILTIN_METHOD_ARGS_FLAT,  /* (obj, args, name, mask) -> args with masked arrays/hashes spread when the method takes a list */
    BUILTIN_DYN_CALLER,        /* (package): the package the next OP_DYN_METHOD_CALL / OP_CAN is written in (private methods) */
    BUILTIN_DYN_SPREAD_MASK,   /* (mask): the next OP_DYN_METHOD_CALL spreads those arguments when its method takes a list */
    BUILTIN_RET_LIST,          /* (v, kind[, tail]): a list-form `return` (kind 1 list, 2 comma list, 3 hash, 8 nothing): to a list caller the list, noted in VM.list_ret; to a scalar caller its count / last item / undef */
    BUILTIN_UCALL_ITEM,        /* (r): a call that is a list item: the noted list as it is, any other array (or undef) as one item */
    BUILTIN_UCALL_ARRAY,       /* (r): my @a = f(): the noted list, or r as a one-item array */
    BUILTIN_UCALL_ARG,         /* (r): a call that is an argument of a function: as it came back (nothing is undef) */
    BUILTIN_UCALL_IS,          /* (r): 1 when r is the noted list (an argument of a method call: joins the spread mask) */
    BUILTIN_UCALL_APPEND,      /* (dst, r): BUILTIN_UCALL_ITEM + OP_ARRAY_EXTEND in one: the noted list's elements, or r as one item; yields dst */
    BUILTIN_KEYS_COUNT,        /* (%h): scalar(keys(%h)) without building the list (programs without tie) */
    BUILTIN_SCALAR_OF,         /* (v): scalar(f()): an array's count, a hash's key count, anything else itself */
    BUILTIN_CLOSURE_ARGS_FLAT, /* (args, closure, mask): the arguments flagged in mask spread when the closure takes a list */
    BUILTIN_CTOR_PAIRS,   /* (%self, @args): a generated constructor's named arguments in one pass;
                           * pushes 1, or 0 (nothing stored) when a key is not a plain string */
    BUILTIN_CTOR_NEW,     /* (desc, v1..vn): Pkg::new("k1", v1, ...) of a generated constructor
                           * built in one step (VMCtorDesc; vm_compiler.c try_inline_ctor) */
    BUILTIN_ELEM_SREF,    /* (container, idx|key): \$a[i] / \$h{k}: a scalar reference whose writes
                           * also store into the element (VMScalarRef.elem_mode) */
    BUILTIN_CORE__EXIT,   /* (code): core::_exit: leave at once: no END blocks, no finalizers,
                           * no stdio flush (a forked child that must not repeat the parent's) */
    BUILTIN_QR_NEW,       /* (pattern, flags): qr/pattern/flags: the string "(?^flags:pattern)"
                           * marked VM_STR_REGEX; throws when the pattern does not compile */
    BUILTIN_UNDEF_ITEM,   /* (v): a list of one undef for undef, else v (a builtin's value as a list item) */
    BUILTIN_LIST_NOTE,    /* (rv): what VM.list_ret says about rv (0 = nothing); (rv, note): say it again
                           * (a `finally` runs between a return's value and the return) */
    BUILTIN_SREF_ONLY,    /* free($x): $x when it refers to a variable, else undef */
    BUILTIN_HASH_LIT,     /* { LIST } / { k => f() }: see vm.c */
    BUILTIN_ARGS_PACK,    /* (a1, ..., an, mask): the arguments as one array, those flagged in mask spread */
    BUILTIN_ARGS_FIT,     /* (args, fidx, skip): Perl argument passing: the flattened argument list
                           * must fit the function's parameters (SKIP of them are not in the list:
                           * 1 for a method's invocant); throws "Too many/few arguments"; yields args */
    BUILTIN_CONT_STAMP,   /* (container): how many times the array / hash was reassigned whole
                           * (`@a = LIST`): a compound assignment to an element drops its
                           * update when this changed while its right side ran (Perl) */
    BUILTIN_VAL_SAME,     /* (a, b): 1 when both are the same value object (or both undef):
                           * the element a compound assignment read is still the one in
                           * the slot after its right side ran (not deleted, not replaced) */
    BUILTIN_ELEM_STATE,   /* (container, key): (assign_gen << 1) | exists, taken before the right
                           * side of a compound assignment with effects runs */
    BUILTIN_ELEM_KEEPS,   /* (container, key, state): 1 when the update still has an element to
                           * go to: the container's elements were not moved or refilled, and an
                           * element that existed still does */
    BUILTIN_ELEM_APPEND,  /* (container, key, text): `$h{k} .= text` in place; 1 when done, 0 when
                           * the ordinary read, concatenate and store must run */
    BUILTIN_REFADDR,        /* (value): core::refaddr */
    BUILTIN_PASS_CAPTURES,  /* (): core::pass_captures */
    BUILTIN_PROGNAME,       /* (file): $0; (file, text): $0 = text */
    BUILTIN_CAPTURE_APPEND, /* (text, capture index): `$x .= text` on a captured variable */
    BUILTIN_GLOBAL_APPEND,  /* (text, key): the same on a global */
    BUILTIN_SREF_APPEND,    /* (reference, text): `$$r .= text` */
    BUILTIN_OV_ASSIGN,      /* (): the operator that follows is that of an assignment
                             * (`$x += E`): an overload of `+` gets undef as its
                             * third argument. Only in programs with overloads.
                             * (slot [, 1]): the append that follows is `$x = $x . E`
                             * and not `$x .= E` */
    BUILTIN_TOPIC_HOME,     /* (array, index) or (reference): what $_ stands for in this loop */
    BUILTIN_TOPIC_PUT,      /* ([value]): $_ into its home; the value */
};

/* Heap object type tag */
enum VMObjType {
    VM_OBJ_STR = 0,
    VM_OBJ_ARRAY = 2,
    VM_OBJ_HASH = 4,
    VM_OBJ_STRBUF = 6,
    VM_OBJ_CLOSURE = 8,
    VM_OBJ_FILEHANDLE = 10,
    VM_OBJ_CELL = 12,     /* shared mutable cell for closure capture-by-reference */
    VM_OBJ_NATIVE_SV = 14, /* opaque StradaValue* from native library (passed through as-is) */
    /* 16 unused: doubles are unboxed NaN-tagged inside VMValue */
    VM_OBJ_SREF = 18,     /* live scalar reference */
    VM_OBJ_TIED_SCALAR = 20, /* TIESCALAR wrapper holding tied object */
    VM_OBJ_INT64 = 22,    /* boxed 64-bit integer outside 50-bit inline range */
    VM_OBJ_WEAKREF = 24,  /* weak reference wrapper; target cleared on GC when unmarked */
    VM_OBJ_UINT64 = 26,   /* boxed unsigned 64-bit integer (> INT64_MAX) */
};
typedef struct VMObjHeader {
    uint8_t obj_type;
    uint8_t gc_marked;
    uint8_t gc_immortal; /* 0 = normal GC, 1 = compile/orphan, 2 = static immortal singleton */
    uint8_t is_utf8;
    uint8_t gc_finalized;
    uint8_t pool_class;  /* VM_POOL_* (>0 when slab-allocated/recyclable by root VM) */
    uint8_t d_own;       /* DESTROY at the last reference: heap slots holding this object
                          * (array items, hash values, cells, captures, scalar refs);
                          * 255 = pinned (the collector decides). See vm_dz_* in vm.c */
    uint8_t d_flags;     /* VM_DZ_* */
    struct VMObjHeader *gc_next;
} VMObjHeader;

enum {
    VM_DZ_TRACK = 1,   /* blessed, or holds a tracked object: its death is an event */
    VM_DZ_INZ   = 2,   /* in vm->dz_un (location unknown or an operand slot) */
    VM_DZ_HOMED = 4,   /* in vm->dz_hm (sits in a local slot) */
    VM_DZ_GONE  = 8,   /* dead: DESTROY ran (or none) and its children were released */
    VM_DZ_MULTI = 16,  /* stored into a heap slot more than once: it may have (had)
                        * several holders. Without this, the one container that ever
                        * held it is the only way to it. */
    VM_DZ_STK   = 64,  /* poll scratch: the stack refers to it (vm_dz_mark_stack) */
    VM_DZ_OWNED = 128  /* a heap slot has held it at some time (or it is pinned, or was
                        * weakened): it can be on the stack of any frame. An object
                        * without this reaches another frame's stack only as an
                        * argument (upward), a result or a thrown value (downward),
                        * which is what lets the scans be bounded (see "Keeping the
                        * scans short" above vm_dz_poll) */
};
#define VM_DZ_PINNED 255
/* d_flags of a string (strings are never tracked for DESTROY): the string is a
 * qr// object, "(?^flags:pattern)". It is a string for every operation;
 * ref() and blessed() say "Regexp" (the compiled runtime's blessed string). */
#define VM_STR_REGEX 32

enum {
    VM_POOL_NONE = 0,
    VM_POOL_STR32 = 1,
    VM_POOL_HASH = 2,
    VM_POOL_ARRAY = 3,
    VM_POOL_CELL = 4,
    VM_POOL_SREF = 5,
    VM_POOL_CLOSURE = 6,
    VM_POOL_WEAKREF = 7,
    VM_POOL_COUNT = 8
};

#define VM_STR_SLAB_MAX 32
#define VM_POOL_MAX_PER_CLASS 4096
#define VM_POOL_MAX_CELL 16384
#define VM_KEY_INTERN_MAX 4096
#define VM_KEY_INTERN_SLOTS 8192
#define VM_KEY_INTERN_MAXLEN 64
void vm_gc_init_hdr(VMObjHeader *hdr, enum VMObjType type);

/* Forward declarations */
typedef struct VMArray VMArray;
typedef struct VMHash VMHash;
typedef struct VMStrBuf VMStrBuf;
typedef struct VMClosure VMClosure;

/* String buffer for O(1) amortized .= append */
struct VMStrBuf {
    VMObjHeader hdr;
    char *data;
    size_t len;
    size_t cap;
    uint8_t shared;
};

/* VMCell defined after VMValue */

/*
 * NaN-boxed 64-bit VMValue (offset-double representation):
 *   v == 0                                  : undef (preserves calloc/memset 0)
 *   0x0000000000000001 .. 0x0003FFFFFFFFFFFF : heap pointer (50-bit VA, zero-cost cast)
 *   0x0004000000000000 .. 0xFFF4000000000000 : IEEE-754 double biased by +VM_DOUBLE_BIAS
 *   0xFFFC000000000000 .. 0xFFFFFFFFFFFFFFFF : inline signed 50-bit integer [-2^49, 2^49 - 1]
 */
typedef uint64_t VMValue;

/* String object — inline flexible array member */
typedef struct {
    VMObjHeader hdr;
    uint32_t len;
    char data[];
} VMString;

/* Pre-hashed immortal constant string stored inside VMChunk->str_const_vals */
typedef struct {
    uint32_t hash;
    uint32_t _pad;
    VMString str;
} VMConstString;

/* Tagged / NaN-boxed value operations */
#define VM_DOUBLE_BIAS   0x0004000000000000ULL
#define VM_TAG_INT_BASE  0xFFFC000000000000ULL
#define VM_IS_UNDEF(v)   ((v) == 0)
#define VM_IS_INT(v)     ((uint64_t)(v) >= VM_TAG_INT_BASE)
#define VM_IS_PTR(v)     (((uint64_t)(v) - 1ULL) < (VM_DOUBLE_BIAS - 1ULL))
#define VM_IS_FLOAT(v)   (((uint64_t)(v) - VM_DOUBLE_BIAS) < (VM_TAG_INT_BASE - VM_DOUBLE_BIAS))
#define VM_BOTH_INT(a,b) (((uint64_t)(a) & (uint64_t)(b)) >= VM_TAG_INT_BASE)

#define VM_INT_MAX ((1LL << 49) - 1)
#define VM_INT_MIN (-(1LL << 49))
VMValue vm_box_int64(int64_t v);

static inline int64_t VM_INT_VAL(VMValue v) {
    return (int64_t)((uint64_t)v << 14) >> 14;
}
static inline VMValue VM_MAKE_INT_FAST(int64_t i) {
    return ((uint64_t)i) | VM_TAG_INT_BASE;
}
static inline VMValue VM_MAKE_INT(int64_t i) {
    if (__builtin_expect(((uint64_t)i + (1ULL << 49)) < (1ULL << 50), 1)) {
        return ((uint64_t)i) | VM_TAG_INT_BASE;
    }
    return vm_box_int64(i);
}
#define VM_UNDEF_VAL ((VMValue)0)
static inline VMValue VM_MAKE_PTR(void *p) { return (VMValue)(uintptr_t)p; }
static inline void *VM_TO_PTR(VMValue v) { return (void*)(uintptr_t)v; }

/* Type-safe object accessors */
static inline enum VMObjType VM_PTR_TYPE(VMValue v) {
    return ((VMObjHeader*)VM_TO_PTR(v))->obj_type;
}
typedef struct {
    VMObjHeader hdr;
    int64_t val;
} VMInt64;
static inline VMInt64 *VM_AS_INT64(VMValue v) { return (VMInt64*)VM_TO_PTR(v); }
typedef struct {
    VMObjHeader hdr;
    uint64_t val;
} VMUInt64;
static inline VMUInt64 *VM_AS_UINT64(VMValue v) { return (VMUInt64*)VM_TO_PTR(v); }
static inline int VM_IS_ANY_INT(VMValue v) {
    return VM_IS_INT(v) || (VM_IS_PTR(v) && VM_PTR_TYPE(v) == VM_OBJ_INT64);
}
static inline int64_t VM_ANY_INT_VAL(VMValue v) {
    if (VM_IS_INT(v)) return VM_INT_VAL(v);
    return VM_AS_INT64(v)->val;
}
static inline VMString *VM_AS_STR(VMValue v) { return (VMString*)VM_TO_PTR(v); }
static inline VMArray  *VM_AS_ARRAY(VMValue v) { return (VMArray*)VM_TO_PTR(v); }
static inline VMHash   *VM_AS_HASH(VMValue v) { return (VMHash*)VM_TO_PTR(v); }
static inline VMStrBuf *VM_AS_STRBUF(VMValue v) { return (VMStrBuf*)VM_TO_PTR(v); }
static inline VMClosure *VM_AS_CLOSURE(VMValue v) { return (VMClosure*)VM_TO_PTR(v); }

/* Shared mutable cell for closure capture-by-reference */
typedef struct {
    VMObjHeader hdr;
    VMValue val;
} VMCell;
static inline VMCell *VM_AS_CELL(VMValue v) { return (VMCell*)VM_TO_PTR(v); }

/* Live scalar reference (\$var, \$g, \expr) */
typedef struct {
    VMObjHeader hdr;
    VMValue cell;      /* VM_OBJ_CELL holding target value (when global_name == NULL) */
    char *global_name; /* non-NULL when referencing an `our` global */
    char *class_name;  /* blessed package name (NULL if unblessed) */
    /* \$a[i] / \$h{k} (2026-12-10): a write through the reference is also
     * stored into the element (vm_sref_elem_writeback), as the compiled
     * backend aliases the element's value. */
    int elem_mode;     /* 0 plain, 1 array element, 2 hash element */
    int64_t elem_idx;  /* array index (elem_mode 1) */
    VMValue elem_cont; /* the array / hash (elem_mode 1, 2) */
    char *elem_key;    /* hash key bytes (elem_mode 2, malloc'd) */
    size_t elem_klen;
    void *er_prev, *er_next;  /* list of live element references (vm_elem_refs_moved) */
    int weak_held;     /* a weak reference to an element looks here: lives as long as the container */
} VMScalarRef;
static inline VMScalarRef *VM_AS_SREF(VMValue v) { return (VMScalarRef*)VM_TO_PTR(v); }

/* Tied scalar box */
typedef struct {
    VMObjHeader hdr;
    VMValue tied_obj;
    VMValue last;      /* the value last fetched or stored: what the variable holds after untie */
} VMTiedScalar;
static inline VMTiedScalar *VM_AS_TIED_SCALAR(VMValue v) { return (VMTiedScalar*)VM_TO_PTR(v); }

/* Weak reference wrapper (target is ignored during GC mark and cleared pre-sweep if unmarked) */
typedef struct {
    VMObjHeader hdr;
    VMValue target;
    uint8_t is_sref;
} VMWeakRef;
static inline VMWeakRef *VM_AS_WEAKREF(VMValue v) { return (VMWeakRef*)VM_TO_PTR(v); }

/* Convenience: create a VM string (returns 0/1-char ASCII singletons + uses slab pool) */
VMValue vm_make_str_n(const char *s, size_t len);
#define VM_MAKE_STR_N(s, len) vm_make_str_n((s), (len))
static inline VMValue VM_MAKE_STR(const char *s) {
    return vm_make_str_n((s), (s) ? strlen(s) : 0);
}

static inline VMValue VM_MAKE_FLOAT(double d) {
    uint64_t bits;
    memcpy(&bits, &d, sizeof(bits));
    if (__builtin_expect((bits << 1) > 0xFFE0000000000000ULL, 0)) {
        bits = 0x7FF8000000000000ULL;
    }
    return bits + VM_DOUBLE_BIAS;
}
static inline double VM_FLOAT_VAL(VMValue v) {
    uint64_t bits = (uint64_t)v - VM_DOUBLE_BIAS;
    double d;
    memcpy(&d, &bits, sizeof(d));
    return d;
}

#define vm_int(i)  VM_MAKE_INT(i)
#define vm_float(d) VM_MAKE_FLOAT(d)
#define vm_undef() VM_UNDEF_VAL
#define vm_str(s)  VM_MAKE_STR(s)

/* Dynamic array */
#define VM_ARRAY_INLINE_CAP 4
struct VMArray {
    VMObjHeader hdr;
    VMValue *items;
    uint8_t *holes;     /* non-NULL only when sparse gaps / deleted holes exist (holes[i] == 1) */
    int size;
    int cap;
    uint32_t class_id;
    uint32_t class_prog_id;
    uint32_t assign_gen; /* whole-array assignments, shifts, unshifts and splices so far (BUILTIN_ELEM_STATE) */
    uint32_t d_ptag;     /* vm_dz: a tag of the container this array was last stored into
                          * (vm_dz_ptag; in what was padding). Meaningful only while d_own > 0 */
    VMValue tied_obj;   /* TIEARRAY implementation object (0/undef = untied) */
    char *class_name;   /* blessed package name (NULL if unblessed) */
    VMValue inline_items[VM_ARRAY_INLINE_CAP];
};

/* Hash table: entries[] is dense in insertion order (iteration order, as in
 * the compiled runtime); lookups go through index[]. Code that iterates may
 * keep scanning [0, capacity) for occupied == 1 (unused slots are 0). */
#define VM_HASH_INLINE_CAP 4
typedef struct {
    char *key;
    VMValue value;
    uint32_t hash;       /* cached hash value */
    uint32_t keylen;     /* cached key length */
    uint8_t occupied;
    uint8_t key_interned; /* 1 if key is owned by root VM key_intern table (never free per-entry) */
    uint8_t key_bytes;    /* key stored from a non-UTF-8 byte string: keys()/each() keep byte semantics */
} VMHashEntry;

struct VMHash {
    VMObjHeader hdr;
    VMHashEntry *entries;
    int capacity;        /* slots in entries[] (dense, insertion order) */
    int size;            /* live entries */
    int tombstones;      /* deleted entries still occupying dense slots */
    int used;            /* dense slots consumed: [0, used) live or deleted */
    int32_t *index;      /* open-addressed index -> entry slot (-1 empty);
                          * NULL for inline (<= VM_HASH_INLINE_CAP) hashes,
                          * which are scanned linearly */
    uint32_t index_mask; /* index size - 1 */
    uint32_t index_fill; /* index slots in use (incl. stale ones) */
    int32_t free_head;   /* LIFO list of deleted dense slots (linked through
                          * the dead entry's hash field), -1 = none; reused
                          * before appending, as in the compiled runtime */
    uint32_t class_id;
    uint32_t class_prog_id;
    uint32_t grow_gen;   /* bumped on grow/delete/reset to invalidate global_ic */
    char *class_name;
    int iter_pos;       /* iteration position for each() */
    /* Keyed mode: bit 0 of `hk` (the rest counts inserts that walked a long
     * probe run since the index was built). A hash whose inserts walked long
     * runs -- keys built to collide -- places its keys by a keyed hash of
     * the key bytes (strada_keyed_hash32). Its `index` block is then
     * { 0, kx_mask, kx[0..kx_mask] } with index_mask 0: every fast path and
     * the JIT, which read index[hash & index_mask], land on index[0] = entry
     * 0, fail their key compare (or rightly hit entry 0) and take the slow
     * path, which probes kx. None of them can see an empty slot, which some
     * read as "absent". (This field sits in what was padding.) */
    uint32_t hk;
    uint32_t assign_gen; /* whole-hash assignments so far (BUILTIN_CONT_STAMP) */
    uint32_t d_ptag;     /* as VMArray.d_ptag (in what was padding) */
    VMValue tied_obj;   /* tie(): implementation object (0/undef = untied) */
    VMValue tied_last_key; /* tie(): last key returned by each() */
    VMHashEntry inline_entries[VM_HASH_INLINE_CAP];
};

/* Closure */
struct VMClosure {
    VMObjHeader hdr;
    int func_idx;
    int capture_count;
    int pin_count;
    int has_bound_arg;
    VMValue bound_arg;
    VMValue *captures;  /* shared mutable capture slots */
    char *class_name;   /* blessed class name (NULL if unblessed) */
};

/* Filehandle wrapper for VM */
typedef struct {
    VMObjHeader hdr;
    void *fp;  /* FILE* */
    struct StradaValue *owner_sv;
    int is_pipe;
    int is_popen;
    char *mem_buf;
    size_t mem_len;
    int is_mem; /* 1 = fmemopen read, 2 = open_memstream write */
    VMValue mem_sref; /* backing scalar ref for open(\$var, ">"/"<") */
} VMFileHandle;

/* Opaque wrapper for native StradaValue* objects (e.g., from import_lib OOP) */
typedef struct {
    VMObjHeader hdr;
    struct StradaValue *sv;  /* owned StradaValue* — passed directly to native calls */
} VMNativeSV;

/* Pre-decoded fixed-width instruction for direct-threaded dispatch */
/* Set in the bytecode slot operand of a ++ / -- instruction whose variable
 * was declared `int` (vm_compiler.c ctx_step_slot); the decoder moves it to
 * VMInsn.flags. Local slots are below 256. */
#define VM_STEP_INT_DECL 0x8000

typedef struct VMInsn {
    const void *handler; /* direct-threaded label pointer (NULL if non-GNU) */
    uint8_t op;          /* StradaOpcode */
    uint8_t flags;       /* 8-bit immediate / sub-op (argc, capture, coerce, kind, side) */
    uint16_t a;          /* 16-bit operand 1 (slot, idx, fidx, target, sa) */
    uint16_t b;          /* 16-bit operand 2 (sb, target, to_idx) */
    uint16_t c;          /* 16-bit operand 3 (target for 2-local branches, flags_idx) */
    union {
        int64_t i64;
        double f64;
        struct {
            int32_t i0;
            int32_t i1;
        } i32;
        uint32_t u32;
    } imm;
} VMInsn;

/* Bytecode chunk — compiled function */
typedef struct {
    uint8_t *code;
    size_t code_len;
    size_t code_cap;
    VMInsn *dt_code;
    size_t dt_len;
    size_t dt_code_len_src;
    uint16_t *dt_aux;
    size_t dt_aux_len;
    uint32_t *dt_pc;        /* threaded insn index -> bytecode offset (line lookup) */
    uint32_t *ln_pc;        /* line table: bytecode offset where ln_line[i] starts */
    int *ln_line;
    int ln_count, ln_cap;
    char *src_file;         /* source file of the function (traces, caller()) */
    char *frame_pkg;        /* package it is written in (caller()); NULL is main */
    void *jit_code;
    size_t jit_size;
    uint32_t *jit_offs;
    uint32_t jit_hot;
    uint8_t jit_state;    /* 0=cold, 1=compiling, 2=ready, 3=ineligible */
    int64_t *int_consts;
    size_t int_const_count;
    char **str_consts;
    size_t *str_const_lens;
    VMValue *str_const_vals;
    size_t str_const_count;
    int local_count;
    int fixed_param_count;
    uint8_t *rawint_slots;   /* [256]: slot is an `int` parameter (converts where int arithmetic
                              * uses it: fused-op slow paths truncate it), or NULL */
    int is_async;          /* async func: calls return a future */
    int has_variadic;
    int arity_known;       /* fixed_param_count/has_variadic come from a declared parameter list */
    int required_param_count; /* the scalar parameters up to the last one without a default: the
                               * fewest items a flattened argument list must supply (BUILTIN_ARGS_FIT) */
    int ret_never_list;    /* every `return` is one plain value (the parser's ret_never_list): callers need no list check */
    int return_type;
    int int_only;
    /* A plain accessor: the whole body is `return $_[0]->{CONST}` with an
     * optional int/num cast (vm_chunk_accessor). 0 = not checked yet,
     * 1 = accessor, 2 = not one. Zero-argument method calls that resolve
     * to one read the slot without a frame. */
    uint8_t acc_state;
    uint8_t acc_cast;      /* 0 none, 1 OP_CAST_INT, 2 OP_CAST_NUM */
    uint16_t acc_kidx;     /* str_const index of the key */
    char *priv_pkg;        /* package of a `private func`, else NULL */
    int pkg_len;           /* NAME starts with this many characters of package (A_B of A_B_f);
                            * -1 a function of package main, 0 not known */
    int pkg_colons;        /* how many "::" that package's name has */
    char *name;
    /* Closure info */
    int capture_count;
    char **capture_names;    /* names of captured variables */
} VMChunk;

/* Inheritance mapping for OOP */
typedef struct {
    char *child;
    char *parent;
} VMInherit;

/* Overload mapping for OOP */
typedef struct {
    char *class_name;
    char *op;
    char *method;
} VMOverload;

/* A call Pkg::new("k1", v1, ...) of a generated constructor whose
 * defaults are literals, built by BUILTIN_CTOR_NEW: the call's keys in
 * order, then the constructor's steps in its own order. */
typedef struct {
    VMValue def;      /* literal default (VM_CTOR_DEFAULT / _IF_UNDEF) */
    uint16_t slot;    /* entry index in the new hash */
    uint8_t op;
} VMCtorStep;
enum { VM_CTOR_DEFAULT = 1,   /* key not given: store def */
       VM_CTOR_IF_UNDEF,      /* key given: def when the value is undef */
       VM_CTOR_CAST_INT,      /* int(value) when defined */
       VM_CTOR_CAST_NUM };    /* 0 + value when defined */
typedef struct {
    char *cls;
    int npairs;
    uint16_t *pair_slot;      /* call argument pair i -> entry index (a repeated key: the same) */
    int nkeys;                /* entries of the new hash: the call's keys, then defaulted ones */
    VMValue *keys;            /* permanent strings (VMConstString layout) */
    int nsteps;
    VMCtorStep *steps;
} VMCtorDesc;

/* Method modifier (before/after/around) */
typedef struct {
    char *class_name;
    char *method;
    char *modifier_func;
    int kind; /* 0=before, 1=after, 2=around */
} VMModifier;

/* Has attribute for OOP */
typedef struct {
    char *class_name;
    char *attr_name;
    char *attr_type;
    int is_rw;
    int is_required;
    VMValue default_val;
} VMHasAttr;

/* Exception handler */
typedef struct {
    VMInsn *catch_ip;
    size_t stack_base;
    size_t frame_count;
    uint16_t local_slot; /* where to store caught exception */
    int global_save_depth;
} VMExcHandler;

/* Global save for local() */
typedef struct {
    char *name;
    VMValue saved_value;
    int is_hash_elem;
    VMHash *hash;
    char *hash_key;
    size_t hash_keylen;
    int existed;
    int64_t arr_len;   /* array element (hash is the array): its length then, plus 1; else 0 */
    int64_t arr_idx;   /* main::_: with home, the element $_ stood for */
    VMValue home;
    uint32_t home_gen;
    struct VMRxSave *rx;   /* the caller's captures (vm_rx_scope), restored like a local */
} VMGlobalSave;

/* Native function pointer (for import_lib) */
typedef VMValue (*VMNativeFunc)(int argc, VMValue *args);

/* Native function entry */
typedef struct {
    char *name;
    VMNativeFunc fn;
    void *dl_handle;  /* dlopen handle */
    void *sym;        /* dlsym pointer to the actual C function */
    int param_count;
    int is_variadic;
    int return_type;
} VMNativeEntry;

/* JIT-compiled __C__ block */
typedef struct {
    char *code;            /* raw C source from the __C__ block */
    char **var_names;      /* local variable names referenced */
    int *var_slots;        /* corresponding local slot indices */
    int var_count;
    void *dl_handle;       /* cached dlopen handle (NULL = not yet compiled) */
    struct StradaValue *(*fn)(struct StradaValue **); /* cached entry point */
} VMCBlock;

/* VM program — collection of compiled functions */
typedef struct {
    VMChunk *funcs;
    size_t func_count;
    int dtor_mode;          /* compiled with OP_DTOR_POLL (the program defines a DESTROY) */
    size_t destroy_funcs;   /* functions named ...DESTROY: 0 lets a collection skip the finalizer scan */
    VMCtorDesc *ctor_descs;  /* BUILTIN_CTOR_NEW call sites */
    int ctor_desc_count;
    size_t func_cap;
    char **func_names;
    uint32_t *fn_index;      /* open-addressed name -> func idx + 1 (0 = empty);
                              * the first function registered under a name wins */
    size_t fn_index_cap;
    VMInherit *inherits;
    int inherit_count;
    VMOverload *overloads;
    int overload_count;
    int overload_cap;
    VMModifier *modifiers;
    int modifier_count;
    int modifier_cap;
    VMHasAttr *attrs;
    int attr_count;
    int attr_cap;
    int *begin_blocks;  /* func indices */
    int begin_count;
    int *end_blocks;    /* func indices */
    int end_count;
    int *end_after;     /* how many BEGIN blocks precede each END block */
    int begin_running;  /* index + 1 of the BEGIN block that runs, else 0 */
    /* Native functions from import_lib */
    VMNativeEntry *natives;
    int native_count;
    int native_cap;
    /* JIT __C__ blocks */
    VMCBlock *cblocks;
    int cblock_count;
    int cblock_cap;
    char *runtime_include_path; /* path to strada_runtime.h for gcc -I */
    char *cblock_prelude;       /* program-level __C__ blocks (file-scope
                                 * helpers/includes), prepended to every
                                 * function-level block's JIT unit */
    int cblock_jit_all_tried;   /* whole-program __C__ object attempted */
    char *cblock_link_flags;    /* " -lz -lssl ..." from link_lib, for __C__ JIT objects */
    VMObjHeader *compile_objects; /* compile-time immortal GC objects (e.g., default_val) */
    void **dl_handles;          /* all dlopen'd import_lib handles */
    int dl_handle_count;
    int dl_handle_cap;
    char **class_names;         /* interned class names for integer class_id lookup (1-based) */
    uint32_t class_count;
    uint32_t class_cap;
    uint32_t prog_id;           /* globally unique monotonic program ID */
    pthread_mutex_t class_mutex;
    int refcount;
} VMProgram;

/* Call frame */
typedef struct {
    VMChunk *chunk;
    VMInsn *ip;
    size_t local_base;   /* index into vm->stack where frame locals live */
    size_t stack_base;   /* index into vm->stack where caller expects return value */
    VMClosure *closure;  /* non-NULL if called as closure */
    int global_save_depth;
    int passed_argc;
    uint8_t call_context;
} VMFrame;

/* VM state */
typedef struct VM {
    char *cur_package;       /* set_package(); used by 1-arg inherit() */
    VMValue *stack;
    size_t stack_top;
    size_t stack_cap;
    VMFrame *frames;
    size_t frame_count;
    size_t frame_cap;
    int recursion_limit;     /* core::set/get_recursion_limit; 0 = unlimited */
    size_t jit_frame_limit;  /* min(frame_cap, recursion_limit or unlimited): JIT call fast-path bound (vm_frame_limit_update) */
    size_t dz_base;          /* exec_base of the run in which objects may be destroyed at
                              * their last reference (vm_dz_poll): 0, or that of a run JIT
                              * code started for an ordinary call */
    size_t exec_base;        /* frame watermark: vm_execute_call returns when
                              * frame_count pops back to this (re-entrancy) */
    VMProgram *program;
    /* Regex captures */
    char *regex_captures[VM_RX_MAX]; /* $1-$N (index 0 = $0/full match); NULL = group unset */
    size_t regex_capture_len[VM_RX_MAX]; /* byte length of regex_captures[i] (NUL-safe) */
    uint8_t regex_capture_utf8[VM_RX_MAX]; /* character-oriented UTF-8 flag */
    char *regex_capture_names[VM_RX_MAX]; /* named-group name per group number (or NULL) */
    int regex_hw;                  /* every capture slot >= regex_hw is unset (bounds clearing) */
    int regex_ngroups;               /* groups of the last successful match, $0 included */
    /* Exception handling */
    VMExcHandler *exc_stack;
    int exc_top;
    int exc_cap;
    VMValue current_exception;
    int has_exception;
    VMValue pending_exc;
    int has_pending_exc;
    int ov_assign;               /* set by BUILTIN_OV_ASSIGN for the next operator */
    /* Globals for our/local */
    VMHash *globals;
    VMHash *topic_globals;   /* this VM's own main::_ ($_ is per thread / task) */
    VMValue topic_home;      /* what $_ stands for: an array (element topic_home_idx) or a reference (-1) */
    int64_t topic_home_idx;
    uint32_t topic_home_gen; /* the array's assign_gen then */
    VMGlobalSave *global_saves;
    int global_save_count;
    int global_save_cap;
    /* Default output filehandle */
    VMValue default_fh;
    /* Command-line arguments */
    VMArray *argv;
    char *script_name;
    /* Inline method cache for OOP dispatch */
    struct {
        char *class_name;        /* owned copy */
        char *method;            /* owned copy */
        int func_idx;
    } method_cache[32];
    /* class name -> DESTROY func idx (-1 = none), valid while the program's
     * function and inheritance counts are unchanged */
    struct { char *cls; uint32_t hash; int fidx; } destroy_cache[64];
    void *destroy_cache_prog;
    size_t destroy_cache_funcs;
    int destroy_cache_inherits;
    /* Per-PC 2-way polymorphic inline cache for static OP_METHOD_CALL / OP_FIELD_ACCESS */
    struct {
        const VMInsn *ip;
        uint32_t prog_id;
        uint32_t class_id;
        int func_idx;
    } method_ic[256][2];
    /* Per-PC inline cache for vm->globals dense slot lookup (when single-threaded) */
    struct {
        const VMInsn *ip;
        VMHash *globals;
        uint32_t gen;
        uint32_t slot;
    } global_ic[64];
    /* Per-PC inline cache for OP_HASH_GET_CONST / OP_HASH_SET_CONST collision probes */
    struct {
        const VMInsn *ip;
        uint32_t slot;
    } hash_ic[64];
    /* Direct pointer cache for constant key interning in root VM */
    struct {
        const void *kstr;
        uint32_t prog_id;
        const char *ikey;
    } str_intern_cache[128];
    /* Per-root-VM object recycling freelists (bounded, drained on vm_free) */
    VMObjHeader *obj_pools[VM_POOL_COUNT];
    uint16_t obj_pool_len[VM_POOL_COUNT];
    /* Interned short hash keys owned by root VM */
    struct {
        char *key;
        uint32_t hash;
        uint32_t len;
    } *key_intern;
    uint32_t key_intern_cap;
    uint32_t key_intern_count;
    /* Mark-sweep GC state */
    VMObjHeader *gc_objects;
    size_t gc_count;
    uint64_t gc_runs;            /* core::gc_collections() */
    uint64_t gc_freed_total;     /* core::gc_freed(): objects reclaimed */
    int gc_user_disabled;        /* core::gc_disable(): no automatic runs */
    char *exc_trace;             /* core::exception_trace(): call stack at the latest throw */
    VMValue exc_trace_keep_val;  /* an exception a nested run passed up: its exc_trace is already */
    int exc_trace_keep;          /* the throw site's (set when it re-raises in the caller) */
    int exc_from_die;            /* the pending exception came from die() (uncaught: bare message) */
    size_t gc_threshold;
    size_t gc_live;    /* objects its last collection left */
    size_t gc_own_threshold;  /* a worker's own trigger (gc_threshold is also written by other threads) */
    size_t bi_top;     /* while a builtin / native call runs: the end of its arguments on the stack,
                        * which it has popped into C variables (0 none, SIZE_MAX not on the stack any more) */
    int gc_pause;
    int has_weakrefs;
    /* Re-entrant VM save/restore + exception trapping */
    struct VM *saved_active_vm;
    int trap_uncaught;
    int end_ran;
    int refcount;
    uint8_t pending_call_context;
    const char *dyn_caller;     /* set by BUILTIN_DYN_CALLER (a string constant), consumed by the next OP_DYN_METHOD_CALL / OP_CAN */
    uint64_t dyn_spread_mask;   /* set by BUILTIN_DYN_SPREAD_MASK, consumed by the next OP_DYN_METHOD_CALL */
    VMValue list_ret;           /* the list the last list-form `return` handed to a list caller (BUILTIN_RET_LIST); read and cleared by the BUILTIN_UCALL_* that follows the call */
    /* bless: class name text -> (shared name, class id), checked with strcmp
     * (vm_bless_class); the text is usually the same constant string */
    struct { const char *src; const char *cls; uint32_t pid, cid; } bless_cache[16];
    uint8_t list_ret_set;       /* 1 a list, 2 nothing (`return;`) */
    /* Thread safety + per-VM caches */
    pthread_t owner_thread;
    int is_worker_vm;
    struct VM *root_vm;
    struct VM *workers_head;
    struct VM *worker_next;
    pthread_mutex_t gc_mutex;
    pthread_mutex_t gc_wait_mutex;
    pthread_cond_t gc_start_cond;
    pthread_cond_t gc_parked_cond;
    uint32_t gc_requested;
    int gc_safe;
    pthread_mutex_t globals_mutex;
    void *regex_cache;
    VMValue jit_ret_val;
    uint32_t jit_sig_poll;
    size_t jit_stop_base;
    /* lib/Eval session bookkeeping (opaque to the VM; 0 for other VMs) */
    uint64_t eval_sync_gen;  /* session store generation last synced with */
    uint32_t eval_epoch;     /* session epoch (reset() starts a new one) */
    int eval_running;        /* executing an eval right now */
    /* Lazy regex captures: after a PCRE2 match the VM keeps a copy of the
     * subject and the offsets (rx_lazy = 1) instead of copying every group;
     * $N, captures() and named_captures() read them directly, and anything
     * else calls vm_rx_materialize() to fill regex_captures[] first. */
    char *rx_subj;
    size_t rx_subj_len;
    size_t rx_subj_cap;
    size_t rx_ov[2 * VM_RX_MAX];
    int rx_count;            /* groups recorded in rx_ov ($0 included) */
    int rx_lazy;
    uint8_t rx_subj_utf8;
    void *rx_name_re;        /* pcre2_code with a name table, or NULL */
    struct VMRxSave *rx_free;   /* unused VMRxSave nodes */
    char *rl_buf;            /* getline() buffer for <$fh> */
    size_t rl_cap;
    /* DESTROY at the last reference (vm_dz_* in vm.c). Tracked objects no
     * heap slot holds are in one of two lists: dz_hm, known to sit in a
     * local slot (looked at again only when that slot is overwritten or its
     * frame ends), and dz_un, everything else (looked at by every
     * OP_DTOR_POLL). */
    int dz_on;               /* this VM destroys at the last reference */
    int dz_busy;             /* inside vm_dz_poll */
    uint32_t dz_un_n;        /* JIT code reads this */
    uint32_t dz_un_cap;
    struct VMDzEnt *dz_un;
    uint32_t dz_hm_n;
    uint32_t dz_hm_cap;
    struct VMDzEnt *dz_hm;   /* sorted by home */
    size_t dz_ret_lim;       /* a frame whose local_base is below this must call
                              * vm_dz_frame_exit when it ends (SIZE_MAX while dz_un
                              * is not empty, else the largest home + 1, else 0) */
    VMObjHeader **dz_work;   /* poll: children of dying containers still to look at */
    size_t dz_work_n, dz_work_cap;
    VMObjHeader **dz_stk;    /* poll: objects flagged VM_DZ_STK */
    size_t dz_stk_n, dz_stk_cap;
    uint32_t dz_child_scans; /* poll: children looked for one by one so far */
    struct { const char *cls; size_t funcs; size_t inherits; int fidx; } dz_cc[16];   /* class -> its DESTROY */
    uint64_t dz_stat_polls, dz_stat_scans, dz_stat_deaths;
} VM;

typedef struct VMDzEnt {
    VMObjHeader *h;
    size_t home;             /* stack index, or SIZE_MAX */
    size_t flo;              /* dz_un: no stack slot below this index holds the object
                              * (the start of a frame; 0 = unknown). Only for an object
                              * without VM_DZ_OWNED. */
    size_t fev;              /* the lowest `flo` the object has ever had: what it holds
                              * with no other holder can be anywhere from here up */
} VMDzEnt;

/* 1 once a VM destroys at the last reference: heap stores keep d_own */
extern int g_vm_dz;
void vm_dz_enable(VM *vm);   /* call right after vm_new, before any code runs */

/* Program API */
void vm_chunk_free_jit(VMChunk *chunk);
void vm_set_no_jit(int on);  /* strada-interp --no-jit: whole process, set before any program runs */
VMProgram *vm_program_new(void);
void vm_program_retain(VMProgram *prog);
void vm_program_free(VMProgram *prog);
/* Set by the compiler right after it emits BUILTIN_UCALL_ITEM: an
 * OP_ARRAY_EXTEND emitted next (the same chunk, the same position) is fused
 * with it into BUILTIN_UCALL_APPEND (vm_chunk_emit). */
extern VMChunk *vm_peep_item_chunk;
extern size_t vm_peep_item_end;
VMChunk *vm_program_add_func(VMProgram *prog, const char *name);
int vm_program_find_func(VMProgram *prog, const char *name);

/* Chunk API */
void vm_chunk_emit(VMChunk *chunk, uint8_t byte);
void vm_chunk_emit_u16(VMChunk *chunk, uint16_t val);
void vm_chunk_emit_i64(VMChunk *chunk, int64_t val);
void vm_chunk_emit_f64(VMChunk *chunk, double val);
void vm_chunk_emit_u32(VMChunk *chunk, uint32_t val);
size_t vm_chunk_add_int_const(VMChunk *chunk, int64_t val);
size_t vm_chunk_add_str_const(VMChunk *chunk, const char *s);
size_t vm_chunk_add_str_const_len(VMChunk *chunk, const char *s, size_t len);

/* VM API */
const char *vm_program_find_parent(VMProgram *prog, const char *class_name);
VM *vm_new(VMProgram *prog);
void vm_retain(VM *vm);
void vm_suspend(VM *vm);
void vm_free(VM *vm);
void vm_gc_collect(VM *vm);
void vm_gc_set_compiling_prog(VMProgram *prog, VM **saved_vm);
int vm_run_end_blocks(VM *vm);   /* 1: a block died */
VMValue vm_execute(VM *vm, const char *func_name);

/* VMArray API */
VMArray *vm_array_new(int cap);
void vm_array_free(VMArray *a);
void vm_array_push(VMArray *a, VMValue v);
VMValue vm_array_get(VMArray *a, int64_t idx);
void vm_array_set(VMArray *a, int64_t idx, VMValue v);

/* VMHash API */
VMHash *vm_hash_new(int cap);
VMValue vm_const_str_new(const char *s, size_t len);
void vm_hash_free(VMHash *h);
void vm_hash_set(VMHash *h, const char *key, VMValue v);
VMValue vm_hash_get(VMHash *h, const char *key);
void vm_hash_delete(VMHash *h, const char *key);
VMArray *vm_hash_keys(VMHash *h);
int vm_hash_exists(VMHash *h, const char *key);

/* Overload/modifier helpers */
void vm_program_add_overload(VMProgram *prog, const char *cls, const char *op, const char *method);
void vm_program_add_modifier(VMProgram *prog, const char *cls, const char *method, const char *mod_func, int kind);
void vm_program_add_attr(VMProgram *prog, const char *cls, const char *name, const char *type, int is_rw, int is_required, VMValue default_val);

/* Generic runtime-bridged builtins (vm_generic_builtins.inc): OP_BUILTIN ids
 * at VM_GENERIC_BID_BASE+idx call the Strada runtime's StradaValue* functions
 * through the vm_to_sv/sv_to_vm bridge. Lookup is by normalized name
 * (core:: -> sys::) with exact arity match; returns table index or -1. */
#define VM_GENERIC_BID_BASE 20000
int vm_generic_builtin_find(const char *name, int argc);
int vm_generic_builtin_find_min(const char *name, int argc);

/* MI-aware isa walk over the inherits table */
int vm_class_isa(VMProgram *p, const char *cls, const char *target, int depth);

/* Re-entrant nested call: runs funcs[func_idx] with cargs to completion.
 * Safe to call from inside opcode handlers (sync stack_top/frame->ip first;
 * refresh cached stack/frame pointers after — both arrays may realloc). */
VMValue vm_execute_call(VM *vm, int func_idx, VMValue *cargs, int cargc);
struct StradaValue *vm_value_to_sv(VMValue v);
void vm_run_globals_init(VM *vm);
void vm_seed_globals(VM *vm, struct StradaValue *hash_sv, struct StradaValue *skip_hash_sv);
void vm_export_globals(VM *vm, struct StradaValue *hash_sv);

/* lib/Eval support. Conversions memoize by identity; begin/end widen the
 * memo over several conversions (no VM code may run inside a span). */
void vm_conv_begin(void);
void vm_conv_end(void);
struct StradaValue *vm_value_to_sv_scalar(VMValue v);  /* container -> ref */
VMValue vm_value_from_sv(struct StradaValue *sv);
extern void (*vm_foreign_vm_call_hook)(VM *target, int phase);
struct StradaValue *vm_host_method_call(VM *vm, const char *cls, const char *method, int argc, struct StradaValue **self_and_args);

#endif
