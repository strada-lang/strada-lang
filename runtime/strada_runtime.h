/* strada_runtime.h - Strada Runtime System */
#ifndef STRADA_RUNTIME_H
#define STRADA_RUNTIME_H

/* Feature test macros - must be defined before any system headers */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#include <TargetConditionals.h>
#if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE
#define STRADA_PLATFORM_IOS 1
#endif
#endif

#ifdef __ANDROID__
#define STRADA_PLATFORM_ANDROID 1
#endif

#if !defined(STRADA_PLATFORM_ANDROID)
#define STRADA_HAVE_EXECINFO 1
#endif
#if !defined(STRADA_PLATFORM_IOS)
#define STRADA_HAVE_SUBPROCESS 1
#endif
#if !defined(STRADA_PLATFORM_IOS) && !defined(STRADA_PLATFORM_ANDROID)
#define STRADA_HAVE_UCONTEXT 1
#endif
#if !defined(STRADA_PLATFORM_ANDROID) || (defined(__ANDROID_API__) && __ANDROID_API__ >= 28)
#define STRADA_HAVE_GLOB 1
#endif

/* Unified header support for TCC (--tcc, JIT-with-tcc, stage1 bootstrap) */
#if (defined(__TINYC__) || defined(STRADA_TCC_MODE)) && !defined(STRADA_RUNTIME_IMPL)
#define STRADA_TCC_COMPAT 1
#endif

#ifdef STRADA_TCC_COMPAT
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <ctype.h>
#ifndef _WIN32
#include <unistd.h>
#include <fcntl.h>
#endif
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <setjmp.h>
#ifdef HAVE_PCRE2
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#else
#include <regex.h>
#endif
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <netdb.h>
#include <dlfcn.h>
#ifdef STRADA_HAVE_EXECINFO
#include <execinfo.h>
#endif
#include <ctype.h>
#include <pthread.h>
#include <termios.h>
#include <fcntl.h>
#include <time.h>
#endif

#ifdef STRADA_TCC_COMPAT
#ifndef _TIME_T_DEFINED
#include <time.h>
#endif
typedef void regex_t;
typedef void pcre2_code;
typedef void pcre2_match_data;
#ifndef PCRE2_SIZE
#define PCRE2_SIZE size_t   /* as pcre2.h, which is not included here */
#endif
#ifndef __FILE_defined
# define __FILE_defined 1
struct _IO_FILE;
typedef struct _IO_FILE FILE;
#endif
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;
extern int fprintf(FILE *, const char *, ...);
#endif

#if defined(__OPTIMIZE__) && !defined(STRADA_TCC_COMPAT) && !defined(__TINYC__)
#define STRADA_HOT_INLINE static inline __attribute__((always_inline))
#else
#define STRADA_HOT_INLINE static inline
#endif

/* Forward declarations */
typedef struct StradaValue StradaValue;
typedef struct StradaArray StradaArray;
typedef struct StradaHash StradaHash;

/* Type enumeration */
typedef enum {
    STRADA_UNDEF,
    STRADA_INT,
    STRADA_NUM,
    STRADA_STR,
    STRADA_ARRAY,
    STRADA_HASH,
    STRADA_REF,
    STRADA_FILEHANDLE,
    STRADA_REGEX,
    STRADA_SOCKET,
    STRADA_CSTRUCT,    /* C struct wrapper */
    STRADA_CPOINTER,   /* Generic C pointer */
    STRADA_CLOSURE,    /* Anonymous function with captured environment */
    STRADA_FUTURE,     /* Async future for await */
    STRADA_CHANNEL,    /* Thread-safe communication channel */
    STRADA_ATOMIC,     /* Atomic integer for lock-free operations */
    STRADA_CELL        /* Heap-allocated shared closure capture cell */
} StradaType;

/* ===== TAGGED INTEGER SUPPORT =====
 * Integers are encoded directly in the StradaValue* pointer:
 *   bit 0 = 1 → tagged integer, upper bits = sign-extended value
 *   bit 0 = 0 → normal heap pointer (always aligned to >= 2 bytes)
 * On 64-bit: bits 1-63 = value, range -(2^62) to (2^62-1)
 * On 32-bit: bits 1-31 = value, range -(2^30) to (2^30-1)
 * Values outside the tagged range fall back to heap allocation.
 * Tagged ints are immortal (no allocation, no refcounting). */

/* Auto-detect pointer size if not provided by build system */
#ifndef STRADA_POINTER_SIZE
#if UINTPTR_MAX == 0xFFFFFFFF
#define STRADA_POINTER_SIZE 4
#else
#define STRADA_POINTER_SIZE 8
#endif
#endif

#define STRADA_IS_TAGGED_INT(sv) ((uintptr_t)(sv) & 1ULL)
#define STRADA_TAGGED_INT_VAL(sv) ((int64_t)((intptr_t)(sv) >> 1))
#define STRADA_MAKE_TAGGED_INT(val) ((StradaValue*)(((uintptr_t)(int64_t)(val) << 1) | 1ULL))

/* Perl-style (floored) integer modulo: the result takes the sign of the RIGHT
 * operand, unlike C's `%` which takes the sign of the left. So -7 %% 3 == 2 and
 * 7 %% -3 == -2. Caller must ensure b != 0. Used by both the runtime
 * (strada_safe_mod) and the codegen's inlined tagged-int modulo fast path. */
static inline int64_t strada_floored_mod(int64_t a, int64_t b) {
    if (b == 0) return 0;
    if (a == INT64_MIN && b == -1) return 0;
    int64_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) r += b;
    return r;
}

/* StradaValue.flags bit definitions (uint16_t).
 * Replaces both magic refcount sentinels (> 1000000000 / INT32_MAX / 2000000000)
 * and bit-stuffing in struct_size so struct_size holds only pure length/size. */
#define STRADA_SVf_IMMORTAL     ((uint16_t)(1u << 0))  /* static/immortal singleton; never rc-freed */
#define STRADA_SVf_POOLED       ((uint16_t)(1u << 1))  /* parked in free pool / neutralized; stale decref is no-op */
#define STRADA_SVf_ARENA        ((uint16_t)(1u << 2))  /* allocated from StradaArena bump block */
#define STRADA_SVf_ASCII        ((uint16_t)(1u << 3))  /* STRADA_STR: 7-bit pure ASCII (char len == byte len) */
#define STRADA_SVf_UTF8         ((uint16_t)(1u << 4))  /* STRADA_STR: character-oriented UTF-8 */
#define STRADA_SVf_UV           ((uint16_t)(1u << 5))  /* STRADA_INT: unsigned uint64_t > INT64_MAX */
#define STRADA_SVf_BOOL         ((uint16_t)(1u << 6))  /* STRADA_INT: canonical boolean (JSON true/false) */
#define STRADA_SVf_MAY_SELF_REF ((uint16_t)(1u << 7))  /* ARRAY/HASH: may hold direct self-cycle */
#define STRADA_SVf_CC_BUFFERED  ((uint16_t)(1u << 8))  /* Cycle GC purple root buffer membership */
#define STRADA_SVf_REF_TO_REF  ((uint16_t)(1u << 6))  /* STRADA_REF (shares the bit of the INT-only BOOL): made by \\[...] / \\{...} / \\\\X, a reference to a reference */
#define STRADA_SVf_SLOT_REF     ((uint16_t)(1u << 9))  /* STRADA_REF: stack StradaValue** slot reference */
#define STRADA_SVf_CELL_REF     ((uint16_t)(1u << 10)) /* STRADA_REF: closure cell StradaValue** reference */
/* bits 11-13: cycle-collector colour (BLACK=0 outside a collection); while
 * STRADA_SVf_CC_BUFFERED is set, struct_size holds the value's cc_roots index. */
#define STRADA_SVf_ELEM_REF     ((uint16_t)(1u << 14)) /* STRADA_REF (shares the bit of the ARRAY-only SPREAD_ARGS): made by \\$a[i] / \\$h{k}; the runtime knows its container and position (elem_ref_sync) */
#define STRADA_SVf_SPREAD_ARGS  ((uint16_t)(1u << 14)) /* ARRAY: a method-argument pack; a spread mask (tagged int) sits after its last element */
#define STRADA_SVf_LIST_LAST    ((uint16_t)(1u << 15)) /* ARRAY: the result of `return (a, b, c)`: a scalar caller takes its last item (strada_ucall_scalar) */
#define STRADA_SVf_HASH_DECL    ((uint16_t)(1u << 15)) /* HASH (shares the bit of the ARRAY-only LIST_LAST): the result of a function declared `hash`: a scalar caller takes the hash, not its count */
#define STRADA_SVf_LIST_TAIL    ((uint16_t)(1u << 5))  /* ARRAY (shares the bit of the INT-only STRADA_SVf_UV): with LIST_LAST, the scalar value is the tagged integer in the slot after the last element */
#define STRADA_SVf_CC_COLOR_SHIFT 11
#define STRADA_SVf_CC_COLOR_MASK ((uint16_t)(7u << 11))
#define STRADA_SVf_STR_MASK     ((uint16_t)(STRADA_SVf_ASCII | STRADA_SVf_UTF8))

/* Live arena SVs (STRADA_SVf_ARENA alone) remain refcounted while the arena is active
 * (only strada_free_value skips freeing them via ARENA_OWNS); only IMMORTAL and POOLED
 * skip refcounting. Keep `|| (sv)->refcount > 1000000000` ONLY for frozen bootstrap/stradac
 * compatibility (bootstrap/Combined.c emits `v_STDIN->refcount = 1000000001;` in stage1). */
#define STRADA_SV_IS_NONRC(sv) \
    ((((sv)->flags & (STRADA_SVf_IMMORTAL | STRADA_SVf_POOLED)) != 0) || ((sv)->refcount > 1000000000))

/* Set refcount = 2 (never 1) on immortals/pooled SVs so COW / sole-owner checks
 * treat singletons like __strada_undef_static as shared and never mutate in place. */
#define STRADA_MAKE_IMMORTAL_SV(sv) \
    do { (sv)->flags |= STRADA_SVf_IMMORTAL; (sv)->refcount = 2; } while (0)

#define STRADA_STR_BYTELEN(sv) ((sv)->struct_size)
#define STRADA_STR_IS_ASCII(sv) (((sv)->flags & STRADA_SVf_ASCII) != 0)
#define STRADA_STR_IS_UTF8(sv) (((sv)->flags & STRADA_SVf_UTF8) != 0)
/* True if either flag implies "treat as chars" (ASCII or UTF-8). */
#define STRADA_STR_IS_CHARS(sv) (((sv)->flags & STRADA_SVf_STR_MASK) != 0)
#define STRADA_SET_UTF8_FLAG(sv) do { (sv)->flags |= STRADA_SVf_UTF8; } while (0)
#define STRADA_CLEAR_UTF8_FLAG(sv) do { (sv)->flags &= (uint16_t)~STRADA_SVf_UTF8; } while (0)

/* Unsigned-integer & bool flags in StradaValue.flags for heap STRADA_INT */
#define STRADA_INT_IS_UV(sv) (!STRADA_IS_TAGGED_INT(sv) && (sv) && (sv)->type == STRADA_INT && (((sv)->flags & STRADA_SVf_UV) != 0))
#define STRADA_INT_IS_BOOL(sv) (!STRADA_IS_TAGGED_INT(sv) && (sv) && (sv)->type == STRADA_INT && (((sv)->flags & STRADA_SVf_BOOL) != 0))

/* Atomic load/store for lazily-populated static pointer caches in generated code.
 * TCC has no __atomic_* intrinsics, so keep a plain read/write fallback there. */
#ifdef __TINYC__
#define STRADA_STATIC_PTR_LOAD(pp) (*(pp))
#define STRADA_STATIC_PTR_STORE(pp, v) (*(pp) = (v))
#else
#define STRADA_STATIC_PTR_LOAD(pp) __atomic_load_n((pp), __ATOMIC_ACQUIRE)
#define STRADA_STATIC_PTR_STORE(pp, v) __atomic_store_n((pp), (v), __ATOMIC_RELEASE)
#endif

#if STRADA_POINTER_SIZE == 4
#define STRADA_TAGGED_INT_BITS 30
#define STRADA_TAGGED_INT_MIN (-(INT64_C(1) << 30))
#define STRADA_TAGGED_INT_MAX ((INT64_C(1) << 30) - 1)
#else
#define STRADA_TAGGED_INT_BITS 62
#define STRADA_TAGGED_INT_MIN (-(INT64_C(1) << 62))
#define STRADA_TAGGED_INT_MAX ((INT64_C(1) << 62) - 1)
#endif

/* Closure structure */
typedef struct StradaClosure {
    void *func_ptr;           /* Pointer to generated C function */
    int param_count;          /* Number of parameters (-1=cpointer/plain? -2=bound method -3=around) */
    int capture_count;        /* Number of captured variables */
    StradaValue ***captures;  /* Array of pointers to pointers (capture-by-reference) */
    unsigned char *capture_is_static; /* NULL or array of capture_count bytes; 1 = cell points to a static slot, do not free(cap) */
    char *prototype;          /* Perl prototype string (e.g. "$", "\\@") or NULL.
                                 Set by perla codegen when `sub (PROTO) { ... }`
                                 is used; consumed by Scalar::Util / prototype(\&). */
    unsigned char is_func_ref; /* 1 for \&fn wrapper without closure env parameter */
    unsigned char is_variadic; /* 1 for variadic target (trailing packed args array) */
    unsigned char is_void;     /* 1 if target C function returns void */
    unsigned char one_block;   /* STRADA_CLOSURE_ONE_BLOCK: made by the runtime's closure_record_new,
                                  captures and mode bytes stand behind the record */
    int fixed_params;          /* Fixed param count before trailing variadic array */
} StradaClosure;

#ifdef STRADA_TCC_COMPAT
/* Opaque concurrency handles in TCC compat mode (avoids <pthread.h>) */
typedef struct StradaThread StradaThread;
typedef struct StradaMutex StradaMutex;
typedef struct StradaCond StradaCond;
typedef struct StradaFuture StradaFuture;
typedef struct StradaTask StradaTask;
typedef struct StradaThreadPool StradaThreadPool;
typedef struct StradaChannel StradaChannel;
#else
/* Thread types - store pthread handles as opaque pointers */
typedef struct StradaThread {
    pthread_t thread;
    StradaValue *closure;     /* The closure to run */
    StradaValue *result;      /* Return value from thread */
    int detached;             /* 1 if detached (self-cleanup) */
    int finished;             /* 1 if worker finished */
    pthread_mutex_t mu;       /* Protects detached/finished handoff */
} StradaThread;

typedef struct StradaMutex {
    pthread_mutex_t mutex;
} StradaMutex;

typedef struct StradaCond {
    pthread_cond_t cond;
} StradaCond;

/* ============================================================
 * Async/Await Support - Thread Pool Model
 * ============================================================ */

/* Forward declarations */
typedef struct StradaFuture StradaFuture;
typedef struct StradaTask StradaTask;
typedef struct StradaThreadPool StradaThreadPool;

/* Task for thread pool queue */
struct StradaTask {
    StradaValue *closure;           /* Closure to execute */
    StradaFuture *future;           /* Associated future */
    struct StradaTask *next;        /* Next task in queue */
};

/* Thread pool for async operations */
struct StradaThreadPool {
    pthread_t *workers;             /* Worker threads */
    int worker_count;               /* Number of workers */
    int running;                    /* 1 if pool is active */

    /* Task queue */
    StradaTask *queue_head;
    StradaTask *queue_tail;
    int queue_size;

    /* Synchronization */
    pthread_mutex_t queue_mutex;
    pthread_cond_t queue_cond;      /* Workers wait on this */
    pthread_cond_t empty_cond;      /* For shutdown wait */
    int active;                     /* tasks currently executing (under queue_mutex) */
};
#endif /* STRADA_TCC_COMPAT */

/* Future states */
typedef enum {
    FUTURE_PENDING = 0,
    FUTURE_RUNNING = 1,
    FUTURE_COMPLETED = 2,
    FUTURE_CANCELLED = 3,
    FUTURE_TIMEOUT = 4
} StradaFutureState;

#ifndef STRADA_TCC_COMPAT
/* Future/Promise for async operations */
struct StradaFuture {
    pthread_mutex_t mutex;          /* Protects all fields */
    pthread_cond_t cond;            /* For waiting on completion */

    StradaValue *result;            /* Result value */
    StradaValue *error;             /* Error value (if failed) */
    StradaValue *closure;           /* The closure to run */

    StradaFutureState state;        /* Current state */
    int cancel_requested;           /* 1 if cancellation requested */

    /* For timeout support */
    struct timespec deadline;       /* Absolute deadline (0 = no timeout) */
    int has_deadline;
    int internal_refs;              /* Atomic internal refcount (SV + queued/running task) */
};
#endif

/* Global thread pool */
extern StradaThreadPool *strada_thread_pool;

/* Pool management */
void strada_pool_init(int num_workers);
void strada_pool_shutdown(void);
void strada_pool_submit(StradaFuture *future);

/* Future creation and operations */
StradaValue* strada_future_new(StradaValue *closure);
StradaValue* strada_future_await(StradaValue *future);
StradaValue* strada_future_await_timeout(StradaValue *future, int64_t timeout_ms);
int strada_future_is_done(StradaValue *future);
StradaValue* strada_future_try_get(StradaValue *future);
void strada_future_cancel(StradaValue *future);
int strada_future_is_cancelled(StradaValue *future);

/* Combinators */
StradaValue* strada_future_all(StradaValue *futures_array);
StradaValue* strada_future_race(StradaValue *futures_array);

/* Timeout wrapper for Strada */
StradaValue* strada_async_timeout(StradaValue *future, StradaValue *timeout_ms);

/* ============================================================
 * Channel - Thread-safe Communication
 * ============================================================ */

/* Channel node for linked list queue */
typedef struct StradaChannelNode {
    StradaValue *value;
    struct StradaChannelNode *next;
} StradaChannelNode;

#ifndef STRADA_TCC_COMPAT
/* Thread-safe channel for inter-thread communication */
typedef struct StradaChannel {
    pthread_mutex_t mutex;          /* Protects all fields */
    pthread_cond_t not_empty;       /* Signaled when items added */
    pthread_cond_t not_full;        /* Signaled when items removed */

    StradaChannelNode *head;        /* Front of queue */
    StradaChannelNode *tail;        /* Back of queue */
    int size;                       /* Current number of items */
    int capacity;                   /* Max items (0 = unbounded) */
    int closed;                     /* 1 if channel is closed */
} StradaChannel;
#endif

/* Channel operations */
StradaValue* strada_channel_new(int capacity);
void strada_channel_send(StradaValue *channel, StradaValue *value);
StradaValue* strada_channel_recv(StradaValue *channel);
int strada_channel_try_send(StradaValue *channel, StradaValue *value);
StradaValue* strada_channel_try_recv(StradaValue *channel);
void strada_channel_close(StradaValue *channel);
int strada_channel_is_closed(StradaValue *channel);
int strada_channel_len(StradaValue *channel);
/* async::select / sleep / cancelled / map (concurrency ergonomics) */
StradaValue* strada_channel_select(StradaValue *channels_ref, StradaValue *timeout_ms_sv);
StradaValue* strada_async_sleep(StradaValue *ms_sv);
StradaValue* strada_async_cancelled(void);
StradaValue* strada_async_map(StradaValue *fn, StradaValue *items_ref, StradaValue *workers_sv);
/* thread::tls_* — per-thread named values (freed at thread exit) */
StradaValue* strada_tls_set(StradaValue *name_sv, StradaValue *val);
StradaValue* strada_tls_get(StradaValue *name_sv);
StradaValue* strada_tls_exists(StradaValue *name_sv);
StradaValue* strada_tls_delete(StradaValue *name_sv);


/* ============================================================
 * Atomic - Lock-free Integer Operations
 * ============================================================ */

/* Atomic integer */
typedef struct StradaAtomicValue {
    volatile int64_t value;
} StradaAtomicValue;

/* Atomic operations */
StradaValue* strada_atomic_new(int64_t initial);
int64_t strada_atomic_load(StradaValue *atomic);
void strada_atomic_store(StradaValue *atomic, int64_t value);
int64_t strada_atomic_add(StradaValue *atomic, int64_t delta);
int64_t strada_atomic_sub(StradaValue *atomic, int64_t delta);
int strada_atomic_cas(StradaValue *atomic, int64_t expected, int64_t desired);
int64_t strada_atomic_inc(StradaValue *atomic);
int64_t strada_atomic_dec(StradaValue *atomic);

/* StringBuilder for efficient string building (O(1) amortized append) */
typedef struct StradaStringBuilder {
    char *buffer;       /* Pre-allocated buffer */
    size_t length;      /* Current string length */
    size_t capacity;    /* Total buffer capacity */
    int utf8;           /* a UTF-8 (character) string was appended: to_string flags the result */
} StradaStringBuilder;

/* Buffered socket for efficient I/O */
#define STRADA_SOCKET_BUFSIZE 8192
typedef struct StradaSocketBuffer {
    int fd;                              /* Socket file descriptor */
    /* Read buffer */
    char read_buf[STRADA_SOCKET_BUFSIZE];
    size_t read_pos;                     /* Current position in read buffer */
    size_t read_len;                     /* Amount of valid data in read buffer */
    /* Write buffer */
    char write_buf[STRADA_SOCKET_BUFSIZE];
    size_t write_len;                    /* Amount of data in write buffer */
} StradaSocketBuffer;

/* File handle metadata for special handles (pipes, in-memory I/O) */
typedef enum {
    FH_NORMAL = 0,        /* Regular fopen'd file */
    FH_PIPE = 1,          /* popen'd pipe — needs pclose */
    FH_MEMREAD = 2,       /* fmemopen for reading from string */
    FH_MEMWRITE = 3,      /* open_memstream for writing to string */
    FH_MEMWRITE_REF = 4   /* open_memstream with writeback to StradaValue ref on close */
} StradaFhType;

typedef struct StradaFhMeta {
    FILE *fh;                      /* The FILE* this metadata is for */
    StradaFhType fh_type;          /* Type of handle */
    char *mem_buf;                 /* Buffer for fmemopen/open_memstream */
    size_t mem_size;               /* Size for open_memstream */
    StradaValue *target_ref;       /* For FH_MEMWRITE_REF: the reference to write back to */
    struct StradaFhMeta *next;     /* Linked list */
} StradaFhMeta;

/* Cold metadata — only allocated for OOP, tied, weak, or CSTRUCT values */
typedef struct StradaMetadata {
    char *struct_name;       /* Name of C struct type (CSTRUCT/CPOINTER) */
    char *blessed_package;   /* Package name this ref is blessed into, or NULL */
    StradaValue *tied_obj;   /* Implementation object (NULL when !is_tied) */
    int64_t iv_override;     /* Dual-typed override: when has_iv_override is 1,
                              * strada_to_int/num returns this instead of
                              * parsing the string. Used for $! (errno) and
                              * other Perl dualvars where numification yields
                              * a different value than the string form. */
    uint8_t is_tied;         /* 0 = normal, 1 = tied */
    uint8_t is_weak;         /* 0 = strong reference, 1 = weak reference */
    uint8_t blessed_immortal;/* 1 = blessed_package was set via cached path (skip intern_release) */
    uint8_t has_iv_override; /* 1 = iv_override is valid; 0 = ignore it */
    uint8_t is_hash_locked;  /* Hash::Util::lock_keys flag — 1 = reject
                              * insert of new keys (existing keys still
                              * modifiable). locked_keys (below) holds
                              * the allowed-key set when populated. */
    uint8_t is_destroying;   /* 1 = DESTROY currently running on this SV */
    uint8_t tied_each_started; /* 1 after tied FIRSTKEY called */
    int32_t regex_pos;       /* Perl pos() value for /g matches; -1 = unset.
                              * Updated by /g matches outside while loops,
                              * read by the pos() builtin and assignable via
                              * `pos($sv) = N`. Cleared on string mutation. */
    void *locked_keys;       /* Pointer to a StradaArray* of allowed keys
                              * when is_hash_locked is set; NULL otherwise.
                              * Void-pointer to keep strada_runtime layer
                              * agnostic to the Hash::Util side-table. */
    StradaValue *glob_scalar_slot; /* The SCALAR slot of the glob this
                              * value represents — i.e. `${*$fh}`. perla
                              * models a filehandle as its own SV (no
                              * separate glob object), so `${*$fh} = X`
                              * stores X here and `${*$fh}` reads it.
                              * File::Temp->new stashes the temp filename
                              * in this slot. NULL until first assigned. */
    StradaValue *tied_cache; /* Cached FETCH result for tied scalar exprs */
    StradaValue *tied_each_key; /* Tied hash each() iterator state (last key) */
    StradaValue *tied_last;  /* What the variable holds after untie: a scalar's last value fetched
                              * or stored; an array's own elements, set aside while the array
                              * caches the tied ones (strada_deref_array) */
    void (*ext_destroy)(StradaValue *obj, void *ud); /* External interpreter DESTROY hook */
    void *ext_destroy_ud;    /* Userdata passed to ext_destroy */
} StradaMetadata;

/* Main value structure - like Perl's SV (32 bytes) */
struct StradaValue {
    uint16_t type;           /* 2B - StradaType */
    uint16_t flags;          /* 2B - STRADA_SVf_* flags */
    int refcount;            /* 4B */
    union {
        int64_t iv;      /* Integer value */
        double nv;       /* Numeric value */
        char *pv;        /* String value */
        StradaArray *av; /* Array reference */
        StradaHash *hv;  /* Hash reference */
        StradaValue *rv; /* Generic reference */
        FILE *fh;        /* File handle */
#ifdef HAVE_PCRE2
        pcre2_code *pcre2_rx;  /* Compiled PCRE2 regex */
#else
        regex_t *rx;     /* Compiled POSIX regex */
#endif
        StradaSocketBuffer *sock;  /* Buffered socket */
        void *ptr;       /* Generic C pointer */
    } value;                 /* 8B */
    size_t struct_size;      /* 8B - pure string byte length / struct size cache */
    StradaMetadata *meta;    /* 8B - NULL for most values */
};
typedef char strada_sv_size_assert[sizeof(StradaValue) == 32 ? 1 : -1];

#ifndef SV_BLESSED
#define SV_BLESSED(sv) ((!STRADA_IS_TAGGED_INT(sv) && (sv)->meta) ? (sv)->meta->blessed_package : NULL)
#endif

/* Array structure - like Perl's AV */
struct StradaArray {
    StradaValue **elements;
    size_t size;
    size_t capacity;
    int refcount;
    uint32_t move_gen;  /* bumped when elements change position or are all replaced (shift, unshift,
                         * splice, a refill by `@a = LIST`): a compound assignment whose right side
                         * did that drops its update. In what was padding. */
    size_t head;    /* Offset into elements[] where data starts (for O(1) shift) */
};

/* Slot references — reference to a C local variable's storage (StradaValue**).
 * Allows $$ref and $$ref = val to read/write the original variable.
 * Used for pass-by-reference patterns: func(\$var).
 * WARNING: The slot ref MUST NOT outlive the stack frame containing the variable. */
static inline int strada_is_slot_ref(StradaValue *sv) {
    return sv && !STRADA_IS_TAGGED_INT(sv) && sv->type == STRADA_REF &&
           (sv->flags & (STRADA_SVf_SLOT_REF | STRADA_SVf_CELL_REF)) != 0;
}

/* Refcounted string — single allocation for header + data.
 * Used for hash keys; will eventually replace char* in StradaValue. */
/* Refcounted string — single allocation for header + data. */
typedef struct StradaString {
    uint32_t refcount;
    uint32_t hash;              /* cached hash value */
    uint32_t len;
    char data[];                /* flexible array member — string bytes inline */
} StradaString;

/* StradaString operations */
StradaString *ss_new(const char *s, uint32_t len, uint32_t hash);
StradaString *strada_intern_attr_ss(const char *key, unsigned int hash);
char *strada_intern_pkg_name(const char *s);
void ss_decref_slow(StradaString *ss);  /* handles pool return or free */
/* Set once when the first thread is created (defined in the runtime).
 * Gates the atomic branch in refcount ops — single-threaded programs
 * keep the plain increment. */
extern int strada_threading_active;
/* SS refcounts must be atomic under threading, same as StradaValue
 * refcounts: strings cross threads both directly and via zero-copy
 * shares (keys()/each() hand out SVs sharing hash-key StradaStrings,
 * strada_to_str_ss hands out borrowed data pointers). A plain ++/--
 * raced and could double-free or leak the string backbone.
 * Same shape as strada_incref/strada_decref: the runtime exports real
 * functions (for tcc-compiled code and .so ABI); other TUs get the
 * static-inline fast path. */
#if defined(STRADA_RUNTIME_IMPL) || defined(STRADA_TCC_COMPAT)
void ss_incref(StradaString *ss);
void ss_decref(StradaString *ss);
#else
static inline void ss_incref(StradaString *ss) {
    if (!ss || ss->refcount >= 0x20000000u) return;
    if (strada_threading_active)
        __sync_add_and_fetch(&ss->refcount, 1);
    else
        ss->refcount++;
}
static inline void ss_decref(StradaString *ss) {
    if (!ss || ss->refcount >= 0x20000000u) return;
    if (strada_threading_active) {
        if (__sync_sub_and_fetch(&ss->refcount, 1) == 0) ss_decref_slow(ss);
    } else {
        if (--ss->refcount == 0) ss_decref_slow(ss);
    }
}
#endif

/* Recover StradaString header from a data pointer (value.pv points to ss->data).
 * sizeof(StradaString) equals the offset of data[] for flexible array members. */
#define SS_FROM_PV(pv) ((StradaString*)((char*)(pv) - sizeof(StradaString)))

/* Abort with diagnostic on >4GB string allocation */
__attribute__((noreturn)) void strada_str_oom_abort(size_t len);

/* Allocate a StradaString and return pointer to its data (for use as value.pv).
 * The returned char* is valid for all string ops; to free, use SS_FREE_PV(). */
static inline char *ss_alloc_pv(const char *s, size_t len) {
    if (__builtin_expect(len > UINT32_MAX, 0)) strada_str_oom_abort(len);
    StradaString *ss = ss_new(s, (uint32_t)len, 0);
    return ss->data;
}
/* Free a value.pv that was allocated by ss_alloc_pv */
static inline void ss_free_pv(char *pv) {
    if (pv) ss_decref(SS_FROM_PV(pv));
}

/* Open-addressing hash table with linear probing in hash_index,
 * separate ordered entries array for iteration */
#define HASH_EMPTY     UINT32_MAX
#define HASH_TOMBSTONE (UINT32_MAX - 1)

/* Hash entry — key is a refcounted StradaString */
typedef struct StradaHashEntry {
    StradaString *key;          /* NULL = free/deleted slot */
    StradaValue *value;
    uint32_t next;              /* free list link (HASH_EMPTY = end) */
    uint8_t key_bytes;          /* key came from a non-UTF-8 (byte) string: keys()/each() return it
                                 * without the UTF-8 flag; 0 = flag from the key's content */
} StradaHashEntry;

/* Hash structure - like Perl's HV */
struct StradaHash {
    StradaHashEntry *entries;   /* contiguous entry array (insertion order) */
    uint32_t *hash_index;       /* open-addressing table: entry index, HASH_EMPTY, or HASH_TOMBSTONE */
    size_t num_buckets;         /* hash_index size (power of 2) */
    size_t num_entries;         /* live entries */
    size_t capacity;            /* allocated entries array size */
    size_t next_slot;           /* next append position */
    size_t num_tombstones;      /* tombstone count in hash_index */
    uint32_t free_head;         /* internal free list head (HASH_EMPTY = none) */
    int refcount;
    uint32_t move_gen;          /* bumped when `%h = LIST` refills the hash (see StradaArray); in padding */
    size_t iter_index;          /* for each() */
    uint8_t index_dirty;        /* set when cross-boundary dispatch may have desynced
                                 * hash_index from entries[]; when 0, hash_linear_find
                                 * short-circuits (clean hashes never need a full scan). */
    uint8_t compact_alloc;      /* header allocated with inline index and entry storage */
    uint8_t seeded;             /* positions come from a keyed hash of the key bytes (a hash
                                 * that saw a long probe run: see strada_hv_keyed in the runtime) */
    uint32_t long_runs;         /* inserts since the last index rebuild that walked a long probe run */
};
/* Start of a probe run (before masking) for C code that reads hash_index
 * itself; see the definition. A keyed hash (seeded) keeps its keys away from
 * `hash & mask`. */
uint32_t strada_hv_pos0(const StradaHash *hv, uint32_t hash, const char *key, size_t len);
/* This runtime has keyed hashes (`seeded`, strada_hv_pos0, strada_hv_note_probes). */
#define STRADA_HV_HAS_SEEDED 1
/* Report the probes an insert done outside the runtime walked (call when it
 * exceeds 128); switches the hash to keyed positions when it should. */
void strada_hv_note_probes(StradaHash *hv, size_t iters);
void strada_hv_make_seeded(StradaHash *hv);
uint32_t strada_keyed_hash32(const char *key, size_t len);

/* Mark a hash's index as possibly out-of-sync with entries[]. Subsequent
 * probes will fall back to a linear scan + rebuild. Call this at the point
 * where dispatch crosses a dlopen boundary or wherever the index may have
 * been corrupted. Self-clears after the next rebuild. */
void strada_hash_mark_index_dirty(StradaHash *hv);

/* Value creation functions */
StradaValue* strada_new_undef(void);
StradaValue* strada_undef_static(void);  /* Static singleton for void returns */
StradaValue* strada_new_int(int64_t i);
#ifdef STRADA_TCC_COMPAT
#define strada_new_int_il strada_new_int
#else
STRADA_HOT_INLINE StradaValue* strada_new_int_il(int64_t i) {
    return __builtin_expect(i >= STRADA_TAGGED_INT_MIN && i <= STRADA_TAGGED_INT_MAX, 1)
        ? STRADA_MAKE_TAGGED_INT(i)
        : strada_new_int(i);
}
#endif
/* Scratch buffer (n StradaValue* slots) wrapped in a freeable STRADA_CSTRUCT —
 * used by the inlined merge-sort so a throwing comparator can't leak it. */
StradaValue* strada_sortbuf_new(int64_t n);
/* Type-preserving ++/-- step: int-valued operand -> int (tagged, no alloc),
 * else float. See strada_inc_value in strada_runtime.c. */
StradaValue* strada_inc_value(StradaValue *old, int64_t delta);
StradaValue* strada_new_uint(uint64_t u);  /* UV: >INT64_MAX stored UV-flagged, else as signed int */
StradaValue* strada_new_num(double n);
StradaValue* strada_safe_div(double a, double b);      /* Throws on b==0 */
/* Bit operators on untyped values work on 64 unsigned bits, as in Perl:
 * the operand as its bits (a double or a string above INT64_MAX becomes the
 * unsigned integer), and a result whose top bit is set is an unsigned
 * integer. int-typed code uses strada_to_int / strada_new_int_il. */
int64_t strada_to_bits_slow(StradaValue *sv);
int64_t strada_num_to_bits(double d);
static inline int64_t strada_to_bits(StradaValue *sv) {
    if (__builtin_expect(STRADA_IS_TAGGED_INT(sv), 1)) return STRADA_TAGGED_INT_VAL(sv);
    return sv ? strada_to_bits_slow(sv) : 0;
}
int64_t strada_to_bits_take(StradaValue *sv);
/* The right operand of an untyped << or >> */
int64_t strada_shift_count_slow(StradaValue *sv);
int64_t strada_shift_count_take(StradaValue *sv);
static inline int64_t strada_shift_count(StradaValue *sv) {
    if (__builtin_expect(STRADA_IS_TAGGED_INT(sv), 1)) return STRADA_TAGGED_INT_VAL(sv);
    return sv ? strada_shift_count_slow(sv) : 0;
}
static inline StradaValue *strada_new_bits_il(int64_t bits) {
    if (__builtin_expect((uint64_t)bits <= (uint64_t)STRADA_TAGGED_INT_MAX, 1)) return STRADA_MAKE_TAGGED_INT(bits);
    return strada_new_uint((uint64_t)bits);
}
/* `%` on untyped operands. l and r are their strada_to_bits; an operand above
 * INT64_MAX is unsigned, as in Perl. strada_mod_u says which are (bit 0 the
 * left, bit 1 the right one), while the values are still there; 4 when an
 * operand does not fit 64 bits: strada_mod_big then has the result. */
int strada_mod_u_slow(StradaValue *a, StradaValue *b, int64_t l, int64_t r);
StradaValue *strada_mod_big(int64_t l, int64_t r, int u);
static inline int strada_mod_u(StradaValue *a, StradaValue *b, int64_t l, int64_t r) {
    if (STRADA_IS_TAGGED_INT(a) && STRADA_IS_TAGGED_INT(b)) return 0;
    return __builtin_expect((l | r) < 0 || l == 0, 0) ? strada_mod_u_slow(a, b, l, r) : 0;   /* (0: the left one may be NaN) */
}
static inline StradaValue *strada_mod_res(int64_t l, int64_t r, int u) {
    if (__builtin_expect(u, 0)) return strada_mod_big(l, r, u);
    return strada_new_int_il(strada_floored_mod(l, r));
}
/* Division in a context that wants a double: same zero check as
 * strada_safe_div, no boxed result. */
void strada_div_zero_throw(void) __attribute__((noreturn, cold));
static inline double strada_num_div(double a, double b) {
    if (__builtin_expect(b == 0.0, 0)) strada_div_zero_throw();
    return a / b;
}
StradaValue* strada_safe_mod(int64_t a, int64_t b);    /* Throws on b==0 */
StradaValue* strada_new_str(const char *s);
StradaValue* strada_new_dualvar(int64_t iv, const char *s);  /* String + numeric override (e.g. $!) */
StradaValue* strada_new_str_take(char *s);  /* Take ownership of string */
StradaValue* strada_new_str_len(const char *s, size_t len);  /* Binary-safe string */
StradaValue* strada_new_str_len_ascii(const char *s, size_t len);  /* caller knows it is 7-bit ASCII */
StradaValue* strada_new_str_lit(const char *s, size_t len);  /* String literal (UTF-8 char-flagged when valid UTF-8) */
StradaValue* strada_new_str_len_utf8(const char *s, size_t len);  /* Set SVf_UTF8 flag */
StradaValue* strada_new_str_charflag(const char *s, const char *flag_src); /* UTF-8 flag iff flag_src is valid UTF-8 */
StradaValue* strada_new_str_charflag_len(const char *s, size_t len, const char *flag_src, size_t flag_len);
StradaValue* strada_new_str_len_utf8_flag(const char *s, size_t len, int want_utf8);
void         strada_set_utf8_flag(StradaValue *sv, int on);     /* Toggle UTF-8 flag */
void         strada_array_set_utf8_flag(StradaValue *arr_sv, int on); /* Stamp every STRADA_STR element */
size_t       byte_to_char_offset(const char *s, size_t byte_offset);
StradaValue* strada_new_str_like(const char *s, StradaValue *flag_src);  /* Mirror flag_src's SVf_UTF8 onto a new STR */
char* strada_tr_utf8(const char *subject, size_t subject_byte_len,
                     const char *from_set, const char *to_set,
                     int del, int comp, int squeeze, int *out_count);

/* Build a STRADA_STR from a C string literal, preserving embedded NUL bytes.
 * sizeof on a string literal is computed at translation time and reflects
 * the actual byte width (adjacent literals like "\x00""ABC" concatenate
 * before sizeof, so the length count is accurate). */
#define STRADA_NEW_STR_LIT(LIT) strada_new_str_lit((LIT), sizeof(LIT) - 1)

size_t strada_str_len(StradaValue *sv);  /* Get string length (binary-safe) */
StradaValue* strada_new_array(void);
StradaValue* strada_new_hash(void);
StradaValue* strada_new_hash_presized(int capacity);
/* Literal-keyed record constructors: (key, djb2 hash, value) triples.
 * _take_ph takes ownership of every value (caller pre-increfs borrowed
 * ones); _ph increfs like the classic strada_anon_hash. */
StradaValue* strada_anon_hash_ph(int count, ...);
StradaValue* strada_anon_hash_take_ph(int count, ...);
StradaValue* strada_anon_hash_mask_ph(int count, uint32_t take_mask, ...);
StradaValue* strada_new_filehandle(FILE *fh);

/* Reference counting and type conversion.
 * When STRADA_RUNTIME_IMPL is defined (in strada_runtime.c), these are regular
 * function declarations (exported for .so ABI). Otherwise, they're static inline
 * fast-path wrappers that call the _impl functions. */
#if defined(STRADA_RUNTIME_IMPL) || defined(STRADA_TCC_COMPAT)
/* Implementation file or TCC compat mode — declare as regular exported functions */
void strada_incref(StradaValue *sv);
void strada_decref(StradaValue *sv);
void strada_break_self_cycle_impl(StradaValue *sv);
#ifdef STRADA_TCC_COMPAT
void strada_incref_impl(StradaValue *sv);
void strada_decref_impl(StradaValue *sv);
#define strada_break_self_cycle strada_break_self_cycle_impl
void strada_rc_trace(StradaValue *sv, const char *op, void *ra);
int64_t strada_to_int_impl(StradaValue *sv);
double strada_to_num_impl(StradaValue *sv);
int64_t strada_to_int_take_impl(StradaValue *sv);
double strada_to_num_take_impl(StradaValue *sv);
int strada_to_bool_take_impl(StradaValue *sv);
#endif
StradaValue* strada_deref_array_value_owned(StradaValue *ref);
StradaValue* strada_deref_hash_value_owned(StradaValue *ref);
int64_t strada_to_int(StradaValue *sv);
double strada_to_num(StradaValue *sv);
int64_t strada_to_int_take(StradaValue *sv);
double strada_to_num_take(StradaValue *sv);
int strada_to_bool_take(StradaValue *sv);
#else
/* Header-only inline fast paths for callers */
void strada_incref_impl(StradaValue *sv);
void strada_decref_impl(StradaValue *sv);
void strada_break_self_cycle_impl(StradaValue *sv);
StradaValue* strada_deref_array_value_owned(StradaValue *ref);
StradaValue* strada_deref_hash_value_owned(StradaValue *ref);
int64_t strada_to_int_impl(StradaValue *sv);
double strada_to_num_impl(StradaValue *sv);
int64_t strada_to_int_take_impl(StradaValue *sv);
double strada_to_num_take_impl(StradaValue *sv);
int strada_to_bool_take_impl(StradaValue *sv);
#ifdef STRADA_RC_TRACE
extern StradaValue *strada_trace_sv;
void strada_rc_trace(StradaValue *sv, const char *op, void *ra);
#define STRADA_RC_HOOK(sv, op) do { if ((sv) == strada_trace_sv && strada_trace_sv) strada_rc_trace((sv), (op), __builtin_return_address(0)); } while (0)
#else
#define STRADA_RC_HOOK(sv, op) do {} while (0)
#endif

STRADA_HOT_INLINE void strada_incref(StradaValue *sv) {
    STRADA_RC_HOOK(sv, "incref");
    if (!sv || STRADA_IS_TAGGED_INT(sv)) return;
    strada_incref_impl(sv);
}
STRADA_HOT_INLINE void strada_decref(StradaValue *sv) {
    STRADA_RC_HOOK(sv, "decref");
    if (!sv || STRADA_IS_TAGGED_INT(sv)) return;
    strada_decref_impl(sv);
}
STRADA_HOT_INLINE int64_t strada_to_int(StradaValue *sv) {
    if (STRADA_IS_TAGGED_INT(sv)) return STRADA_TAGGED_INT_VAL(sv);
    return strada_to_int_impl(sv);
}
STRADA_HOT_INLINE double strada_to_num(StradaValue *sv) {
    if (STRADA_IS_TAGGED_INT(sv)) return (double)STRADA_TAGGED_INT_VAL(sv);
    return strada_to_num_impl(sv);
}
STRADA_HOT_INLINE int64_t strada_to_int_take(StradaValue *sv) {
    if (STRADA_IS_TAGGED_INT(sv)) return STRADA_TAGGED_INT_VAL(sv);
    return strada_to_int_take_impl(sv);
}
STRADA_HOT_INLINE double strada_to_num_take(StradaValue *sv) {
    if (STRADA_IS_TAGGED_INT(sv)) return (double)STRADA_TAGGED_INT_VAL(sv);
    return strada_to_num_take_impl(sv);
}
STRADA_HOT_INLINE int strada_to_bool_take(StradaValue *sv) {
    if (STRADA_IS_TAGGED_INT(sv)) return STRADA_TAGGED_INT_VAL(sv) != 0;
    return strada_to_bool_take_impl(sv);
}
/* Fast-path inline: most calls in hot loops are on unique-held SVs that
 * cannot possibly form a cycle (rc<2). Skip the function call entirely
 * in that case; the impl version handles the rare slow path where rc>=2
 * and we actually need to scan for self-refs.
 *
 * Safety proof: if `sv` is held by only one reference (rc<2), no other
 * live object can point to it, so its contents cannot reach back to it.
 * For REF wrappers, both the outer REF and inner container must be rc<2
 * to guarantee no cycle. */
STRADA_HOT_INLINE void strada_break_self_cycle(StradaValue *sv) {
    if (!sv || STRADA_IS_TAGGED_INT(sv)) return;
    /* Only live heap ARRAY (4), HASH (5), or REF (6) can participate in a
     * direct self-cycle. Guard non-RC SVs before inspecting container fields. */
    if (!STRADA_SV_IS_NONRC(sv)
        && (unsigned int)(sv->type - STRADA_ARRAY) <= (unsigned int)(STRADA_REF - STRADA_ARRAY)) {
        if (sv->type != STRADA_REF && !(sv->flags & STRADA_SVf_MAY_SELF_REF)) return;
        strada_break_self_cycle_impl(sv);
    }
}
#endif

static inline int strada_sv_is_signed_int_val(StradaValue *sv, int64_t *out) {
    if (STRADA_IS_TAGGED_INT(sv)) {
        *out = STRADA_TAGGED_INT_VAL(sv);
        return 1;
    }
    if (sv && sv->type == STRADA_INT && !(sv->flags & STRADA_SVf_UV) &&
        (!sv->meta || (!sv->meta->is_tied && !sv->meta->has_iv_override && !sv->meta->blessed_package))) {
        *out = sv->value.iv;
        return 1;
    }
    return 0;
}

StradaValue *strada_int_arith_slow(StradaValue *l, StradaValue *r, int op);  /* exact +,-,* with IV->UV->NV promotion */
/* True when strada_int_arith_slow may give an exact integer: a UV int or a
 * string (an integer-looking string stays exact, e.g. "9223372036854775807"+0). */
static inline int strada_sv_maybe_exact(StradaValue *sv) {
    if (STRADA_IS_TAGGED_INT(sv)) return 1;
    return sv && (sv->type == STRADA_INT || sv->type == STRADA_STR || (sv->type == STRADA_UNDEF && !sv->meta));   /* (a plain undef is 0; a tied scalar has the type undef too) */
}

StradaValue *strada_int_arith_ii(int64_t a, int64_t b, int op);  /* exact int64 op int64 -> IV/UV/NV */
/* Boxed results of int-typed + - * : promote on overflow instead of
 * wrapping (4294967296 * 4294967296 was 0). */
static inline StradaValue* strada_int_add_ii(int64_t a, int64_t b) {
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) return strada_int_arith_ii(a, b, '+');
    return strada_new_int_il(a + b);
}
static inline StradaValue* strada_int_sub_ii(int64_t a, int64_t b) {
    if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b)) return strada_int_arith_ii(a, b, '-');
    return strada_new_int_il(a - b);
}
static inline StradaValue* strada_int_mul_ii(int64_t a, int64_t b) {
    if (a >= -2147483648LL && a <= 2147483647LL && b >= -2147483648LL && b <= 2147483647LL) return strada_new_int_il(a * b);
    return strada_int_arith_ii(a, b, '*');
}

static inline StradaValue* strada_sv_add_full(StradaValue *l, StradaValue *r) {
    int64_t a, b;
    if (strada_sv_is_signed_int_val(l, &a) && strada_sv_is_signed_int_val(r, &b)) {
        if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) {
            return strada_int_arith_slow(l, r, '+');
        }
        return strada_new_int_il(a + b);
    }
    if (strada_sv_maybe_exact(l) && strada_sv_maybe_exact(r)) return strada_int_arith_slow(l, r, '+');
    return strada_new_num(strada_to_num(l) + strada_to_num(r));
}

static inline StradaValue* strada_sv_sub_full(StradaValue *l, StradaValue *r) {
    int64_t a, b;
    if (strada_sv_is_signed_int_val(l, &a) && strada_sv_is_signed_int_val(r, &b)) {
        if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b)) {
            return strada_int_arith_slow(l, r, '-');
        }
        return strada_new_int_il(a - b);
    }
    if (strada_sv_maybe_exact(l) && strada_sv_maybe_exact(r)) return strada_int_arith_slow(l, r, '-');
    return strada_new_num(strada_to_num(l) - strada_to_num(r));
}

static inline StradaValue* strada_sv_mul_full(StradaValue *l, StradaValue *r) {
    int64_t a, b;
    if (strada_sv_is_signed_int_val(l, &a) && strada_sv_is_signed_int_val(r, &b)) {
        if (a >= -2147483648LL && a <= 2147483647LL && b >= -2147483648LL && b <= 2147483647LL) {
            return strada_new_int_il(a * b);
        }
        if (a == 0 || b == 0) return strada_new_int_il(0);
        int neg = (a < 0) ^ (b < 0);
        uint64_t ua = (a < 0) ? (uint64_t)(-(a + 1)) + 1ULL : (uint64_t)a;
        uint64_t ub = (b < 0) ? (uint64_t)(-(b + 1)) + 1ULL : (uint64_t)b;
        uint64_t limit = neg ? ((uint64_t)INT64_MAX + 1ULL) : (uint64_t)INT64_MAX;
        if (ua <= limit / ub) {
            uint64_t prod = ua * ub;
            int64_t res = neg ? (prod == ((uint64_t)INT64_MAX + 1ULL) ? INT64_MIN : -(int64_t)prod) : (int64_t)prod;
            return strada_new_int_il(res);
        }
        return strada_int_arith_slow(l, r, '*');
    }
    if (strada_sv_maybe_exact(l) && strada_sv_maybe_exact(r)) return strada_int_arith_slow(l, r, '*');
    return strada_new_num(strada_to_num(l) * strada_to_num(r));
}

/* Generic + - * : two tagged ints (|v| < 2^62) cannot overflow int64 when
 * added or subtracted, so the common case is a few inlined instructions;
 * everything else (boxed ints, UV/NV promotion, strings, numbers) takes the
 * full path. The full bodies are too big for gcc to inline everywhere. */
static inline __attribute__((always_inline)) StradaValue* strada_sv_add(StradaValue *l, StradaValue *r) {
    if (STRADA_IS_TAGGED_INT(l) && STRADA_IS_TAGGED_INT(r))
        return strada_new_int_il(STRADA_TAGGED_INT_VAL(l) + STRADA_TAGGED_INT_VAL(r));
    return strada_sv_add_full(l, r);
}
static inline __attribute__((always_inline)) StradaValue* strada_sv_sub(StradaValue *l, StradaValue *r) {
    if (STRADA_IS_TAGGED_INT(l) && STRADA_IS_TAGGED_INT(r))
        return strada_new_int_il(STRADA_TAGGED_INT_VAL(l) - STRADA_TAGGED_INT_VAL(r));
    return strada_sv_sub_full(l, r);
}
static inline __attribute__((always_inline)) StradaValue* strada_sv_mul(StradaValue *l, StradaValue *r) {
#if !defined(__TINYC__)
    if (STRADA_IS_TAGGED_INT(l) && STRADA_IS_TAGGED_INT(r)) {
        int64_t mres;
        if (!__builtin_mul_overflow(STRADA_TAGGED_INT_VAL(l), STRADA_TAGGED_INT_VAL(r), &mres))
            return strada_new_int_il(mres);
    }
#endif
    return strada_sv_mul_full(l, r);
}

/* Stack-allocated 1-element array for fast method calls.
 * Usage: STRADA_STACK_ARGS1(args, self_val);
 *        method_func(&args.sv);
 * Avoids heap allocation for the common $self->method() pattern. */
/* `elems` must directly follow `av`: that is how the runtime recognizes an
 * element buffer it may not realloc() or free() (array_elems_inline). When the
 * callee grows the array (push/unshift/splice on @_), the elements move to the
 * heap; strada_stack_args1_done() frees that buffer. */
typedef struct {
    StradaArray av;
    StradaValue *elems[1];
    StradaValue sv;
} StradaStackArgs1;

static inline void strada_stack_args1_init(StradaStackArgs1 *sa, StradaValue *elem) {
    sa->elems[0] = elem;
    sa->av.elements = sa->elems;
    sa->av.size = 1;
    sa->av.capacity = 1;
    sa->av.refcount = 2;  /* prevent freeing — StradaArray has no incref/decref API */
    sa->av.head = 0;
    sa->sv.type = STRADA_ARRAY;
    sa->sv.flags = STRADA_SVf_IMMORTAL;
    sa->sv.refcount = 2;
    sa->sv.value.av = &sa->av;
    sa->sv.meta = NULL;
    sa->sv.struct_size = 0;
    strada_incref(elem);
}

/* Call when the frame holding `sa` ends, after releasing the elements: frees
 * the element buffer if the callee grew the array onto the heap. */
static inline void strada_stack_args1_done(StradaStackArgs1 *sa) {
    if (sa->av.elements != sa->elems) {
        free(sa->av.elements);
        sa->av.elements = sa->elems;
        sa->av.size = 0;
        sa->av.capacity = 1;
        sa->av.head = 0;
    }
}
char* strada_to_str(StradaValue *sv);    /* Returns strdup'd char* — free with free() (backward compat) */
char* strada_to_str_ss(StradaValue *sv); /* Returns StradaString-backed char* — free with strada_cstr_free() */
StradaValue* strada_to_str_sv(StradaValue *sv); /* Returns owned STRADA_STR StradaValue* (cleanup-stack friendly) */
void strada_cstr_free(char *s);          /* Free a strada_to_str_ss() result (handles both SS and malloc'd) */
const char* strada_to_str_buf(StradaValue *sv, char *buf, size_t buflen);  /* Non-allocating variant */
int strada_num_g15(double nv, char *buf, size_t buflen);   /* "%.15g" */
const char* strada_path_buf(StradaValue *sv, char *buf, size_t buflen); /* "" if the path contains a NUL byte */
const char* strada_path_pv(StradaValue *str_sv);
StradaValue* strada_autoviv_slot_array(StradaValue **slot); /* push(@$v,..) with $v undef */
StradaValue* strada_autoviv_slot_ref(StradaValue **slot, int want_array);
StradaValue* strada_ref_same(StradaValue *r, char kind, int own); /* \\%{$r} */
StradaValue* strada_autoviv_global(const char *name, int want_array); /* $v->{k} = x with $v undef */
void strada_print2(StradaValue *a, StradaValue *b, int newline);   /* print/say(a, b): a may be a filehandle */
void strada_print_list(StradaValue *first, StradaValue *rest, int newline);
void strada_printf_list(StradaValue *all);  /* printf(LIST): optional leading filehandle */
StradaHash *strada_hash_iter_reset(StradaHash *hv);  /* keys()/values(): reset each() */
void strada_list_slice_end(StradaValue *res, StradaArray *src);
StradaValue *strada_scalar_ctx(StradaValue *sv);   /* scalar(X): count of an array/aref, else X */
int64_t strada_num_to_i64_sat(double d);  /* NaN -> 0, out of range saturates */
/* `my int $n; $n += EXPR` with an untyped EXPR: an integer value is
 * integer arithmetic that wraps at 64 bits, like an int-typed EXPR and like
 * the VM (the double route rounded above 2^53); any other value takes the
 * double route and saturates, as before. The _take form releases an owned
 * EXPR. */
int64_t strada_int_arith_sv_slow(int64_t a, StradaValue *b, int op);
static inline int64_t strada_int_arith_sv(int64_t a, StradaValue *b, int op) {
    if (STRADA_IS_TAGGED_INT(b)) {
        uint64_t ua = (uint64_t)a, ub = (uint64_t)STRADA_TAGGED_INT_VAL(b);
        return (int64_t)(op == 0 ? ua + ub : op == 1 ? ua - ub : ua * ub);
    }
    return strada_int_arith_sv_slow(a, b, op);
}
/* -x for an int-typed x as a value: -INT64_MIN is the unsigned 2**63 (it
 * wrapped back to INT64_MIN; stored into an `int` it still is that). */
static inline StradaValue *strada_neg_i64(int64_t x) {
    if (__builtin_expect(x == INT64_MIN, 0)) return strada_new_uint((uint64_t)1 << 63);
    return strada_new_int(-x);
}
static inline int64_t strada_int_arith_sv_take(int64_t a, StradaValue *b, int op) {
    if (STRADA_IS_TAGGED_INT(b)) return strada_int_arith_sv(a, b, op);
    int64_t r = strada_int_arith_sv(a, b, op);
    strada_decref(b);
    return r;
}
int64_t strada_str_to_i64(const char *p);
int strada_to_bool(StradaValue *sv);

/* ===== Memory-management features (compile-time: STRADA_CYCLE_GC / STRADA_ARENA) =====
 * These symbols are ALWAYS declared and ALWAYS defined in strada_runtime.c — as
 * the real implementation when the feature macro is set (default via ./configure),
 * or as no-op stubs otherwise. So generated code and the compiler can call them
 * unconditionally regardless of how the runtime was configured. */
void strada_gc_collect(void);            /* Force a cycle collection now */
void strada_gc_set_enabled(int on);      /* Enable/disable automatic collection */
void strada_gc_set_threshold(long n);    /* Candidate-root count that triggers auto-collect */
unsigned long strada_gc_collections(void); /* Stats: collections run */
unsigned long strada_gc_objects_freed(void); /* Stats: cyclic objects reclaimed */
void strada_gc_blocking_enter(void);     /* about to block outside the runtime: count as GC-safe */
void strada_gc_blocking_leave(void);     /* ...returned (parks if a collection is running) */
void strada_gc_mutex_lock(pthread_mutex_t *mtx); /* pthread_mutex_lock that is GC-safe while waiting */
/* Global interpreter lock (on by default once a thread starts; a program
 * built with --no-gil has none): only its holder runs Strada code.
 * C code doing long work that touches no Strada values brackets it with
 * strada_gil_release()/strada_gil_acquire(); no-ops when the lock is off. */
void strada_gil_release(void);
void strada_gil_acquire(void);
int strada_gil_enabled(void);
StradaValue* strada_regex_jit_after(StradaValue *uses);
void strada_set_no_regex_jit(int on);       /* build option --no-regex-jit */
void strada_set_no_pool(int on);            /* build option --no-pool */
void strada_set_debug_bless(int on);        /* build option --debug-bless */
void strada_set_exit_task_wait_ms(long ms); /* build option --exit-task-wait-ms */
int strada_gil_configure(int enabled, long interval_us);
StradaValue *strada_gil_info(void);
int strada_gil_file_blocks(FILE *fp);  /* lock on and fp is a pipe/terminal/socket: a read may block */
extern int strada_gil_on;              /* the interpreter lock is on and in use */
/* Writing to a FILE* without holding the lock (strada_runtime.c, "Writing to a
 * FILE*"); how: 1 a newline follows, 2 flush. Only with strada_gil_on. */
int strada_fp_waits(FILE *fp, size_t len, int how);
size_t strada_fp_write_wait(FILE *fp, void *const *home, const char *s, size_t len, int how, int own, int *ok);
void strada_fp_close_wait(FILE *fp);
void strada_fp_closed(void);           /* call when a stream a handle named is closed */
char *strada_fp_read(FILE *fp, void *const *home, int64_t n, size_t *got, const char **err);
void strada_flush_all(void);           /* fflush(NULL) */
void strada_gil_yield_slow(void);
extern int strada_gil_drop_request;
static inline void strada_gil_poll(void) {
#if defined(__TINYC__) || defined(STRADA_TCC_MODE)
    /* tcc has no __atomic builtins; a plain read of the flag is enough here */
    if (strada_gil_drop_request) strada_gil_yield_slow();
#else
    if (__builtin_expect(__atomic_load_n(&strada_gil_drop_request, __ATOMIC_RELAXED), 0))
        strada_gil_yield_slow();
#endif
}
void strada_arena_begin(void);           /* Start a request arena (bump region) */
void strada_arena_end(void);             /* Free the current arena wholesale */
void strada_arena_end_release(void);     /* ...and drop the references its containers hold on values outside it */
int  strada_arena_active(void);          /* 1 if an arena is currently active */

/* String comparison with C literals (no temporaries) */
int strada_sv_strcmp(StradaValue *a, StradaValue *b);  /* binary-safe <0, 0, >0 */
int strada_str_eq_lit(StradaValue *sv, const char *lit);
int strada_str_ne_lit(StradaValue *sv, const char *lit);
/* `$x eq "text"` as generated: LEN is the literal's length, never a NUL in it.
 * A plain string is decided here; numbers, objects, undef, tied values (and
 * a string whose length is not recorded: 0) go to the function. */
static inline int strada_str_eq_litn(StradaValue *sv, const char *lit, size_t len) {
    if (sv && !STRADA_IS_TAGGED_INT(sv) && sv->type == STRADA_STR && !sv->meta && sv->struct_size)
        return sv->struct_size == len && memcmp(sv->value.pv, lit, len) == 0;
    return strada_str_eq_lit(sv, lit);
}
int strada_str_lt_lit(StradaValue *sv, const char *lit);
int strada_str_gt_lit(StradaValue *sv, const char *lit);
int strada_str_le_lit(StradaValue *sv, const char *lit);
int strada_str_ge_lit(StradaValue *sv, const char *lit);

/* Increment/decrement operations */
StradaValue* strada_chomp_array(StradaValue *arr);
StradaValue* strada_postincr(StradaValue **pv);  /* $i++ */
StradaValue* strada_postdecr(StradaValue **pv);  /* $i-- */
StradaValue* strada_preincr(StradaValue **pv);   /* ++$i */
StradaValue* strada_predecr(StradaValue **pv);   /* --$i */

/* Array operations */
StradaArray* strada_array_new(void);
void strada_array_push(StradaArray *av, StradaValue *sv);
void strada_array_push_take(StradaArray *av, StradaValue *sv);
StradaValue* strada_array_pop(StradaArray *av);
StradaValue* strada_array_shift(StradaArray *av);
void strada_array_unshift(StradaArray *av, StradaValue *sv);
StradaValue* strada_array_get(StradaArray *av, int64_t idx);
/* Same as strada_array_get but increfs the result so the caller owns
 * a separate reference. Used by codegen for $h{k}[i] / $h{k}->[i]
 * where the source is an owned-ref temp that will be decref'd
 * immediately afterward — without this, the element could be freed
 * with the temp's array. */
StradaValue* strada_array_get_owned(StradaArray *av, int64_t idx);
StradaValue* strada_array_get_safe(StradaValue *arr, int64_t idx);  /* For destructuring */
int64_t strada_av_norm_idx(StradaArray *av, int64_t idx);
void strada_array_set(StradaArray *av, int64_t idx, StradaValue *sv);
int strada_array_exists_idx(StradaArray *av, int64_t idx);
StradaValue* strada_array_delete_idx(StradaArray *av, int64_t idx);
StradaValue* strada_hash_delete_take(StradaHash *hv, const char *key);
StradaValue* strada_hash_delete_take_sv(StradaHash *hv, StradaValue *key_sv);
size_t strada_array_length(StradaArray *av);
void strada_array_reverse(StradaArray *av);
/* Inline element read for loops: the in-bounds, non-hole case without a
 * call; everything else (negative index, out of range, deleted slot) goes
 * through strada_array_get. The elements pointer and length are re-read on
 * every call, so the body may change the array. */
static inline StradaValue* strada_array_elem_il(StradaArray *av, int64_t idx) {
    if (__builtin_expect(av && idx >= 0 && (size_t)idx < av->size, 1)) {
        StradaValue *e = av->elements[av->head + (size_t)idx];
        if (__builtin_expect(e != NULL, 1)) return e;
    }
    return strada_array_get(av, idx);
}
static inline size_t strada_array_length_il(StradaArray *av) {
    return av ? av->size : 0;
}
/* Element as an int64: a tagged int is read directly, anything else is
 * converted like strada_to_int. */
static inline int64_t strada_array_int_at(StradaArray *av, int64_t idx) {
    StradaValue *e = strada_array_elem_il(av, idx);
    if (__builtin_expect(((uintptr_t)e & 1) != 0, 1)) return (int64_t)((intptr_t)e >> 1);
    return strada_to_int(e);
}
int64_t strada_get_array_default_capacity(void);
void strada_set_array_default_capacity(int64_t capacity);
void strada_array_reserve(StradaArray *av, size_t capacity);
void strada_reserve_sv(StradaValue *sv, int64_t capacity);
int64_t strada_size(StradaValue *sv);
StradaValue* strada_new_array_from_av(StradaArray *av);
StradaValue* strada_sort_copy_input(StradaValue *arr);
StradaValue* strada_sort(StradaValue *arr);   /* Sort array alphabetically */
StradaValue* strada_nsort(StradaValue *arr);  /* Sort array numerically */
StradaValue* strada_range(StradaValue *start, StradaValue *end);  /* Create array from range */

/* Hash operations */
StradaHash* strada_hash_new(void);
int64_t strada_get_hash_default_capacity(void);
void strada_set_hash_default_capacity(int64_t capacity);
void strada_hash_set(StradaHash *hv, const char *key, StradaValue *sv);
void strada_hash_set_ph_len(StradaHash *hv, const char *key, uint32_t key_len, unsigned int hash, StradaValue *sv);
void strada_hash_set_take(StradaHash *hv, const char *key, StradaValue *sv);
void strada_hash_set_take_ph(StradaHash *hv, const char *key, unsigned int hash, StradaValue *sv);
void strada_hash_set_take_ph_len(StradaHash *hv, const char *key, uint32_t key_len, unsigned int hash, StradaValue *sv);
int strada_hash_exists_with_hash_len(StradaHash *hv, const char *key, uint32_t key_len, unsigned int hash);
/* Single-probe lvalue: pointer to the value slot (autoviv -> undef when absent
 * and autoviv!=0, else NULL). For read-modify-write without a second probe. */
StradaValue **strada_hv_fetch_lvalue(StradaHash *hv, const char *key, int autoviv);
/* StradaValue wrapper: derefs sv to its hash and returns the value-slot ptr.
 * Returns NULL for a tied or non-hash sv (caller must fall back to the
 * fetch/store path so tie FETCH/STORE magic still fires). */
StradaValue **strada_hv_fetch_lvalue_sv(StradaValue *sv, const char *key, int autoviv);
/* Same, but takes the key as a StradaValue: a STR key reuses its pv with no
 * strdup. Returns NULL for tied/non-hash sv (caller falls back). */
StradaValue **strada_hv_fetch_lvalue_sv_key(StradaValue *sv, StradaValue *key_sv, int autoviv);
void strada_hash_set_ss_take(StradaHash *hv, StradaString *key_ss, StradaValue *sv);
StradaValue* strada_hash_get(StradaHash *hv, const char *key);
StradaValue* strada_autoviv_hash(StradaValue *sv, const char *key);
StradaValue* strada_autoviv_hash_sv(StradaValue *sv, StradaValue *key_sv);   /* binary-safe key */
StradaValue* strada_autoviv_array_sv(StradaValue *sv, StradaValue *key_sv);
StradaValue* strada_autoviv_array(StradaValue *sv, const char *key);
StradaValue* strada_autoviv_elem_hash(StradaValue *arr_sv, int64_t idx);
StradaValue* strada_autoviv_elem_array(StradaValue *arr_sv, int64_t idx);
int strada_hash_exists(StradaHash *hv, const char *key);
void strada_hash_delete(StradaHash *hv, const char *key);
/* _sv variants: accept StradaValue* key directly (avoids strada_to_str/strdup) */
void strada_hash_set_sv(StradaHash *hv, StradaValue *key_sv, StradaValue *sv);
StradaValue* strada_hash_get_sv(StradaHash *hv, StradaValue *key_sv);
int strada_hash_exists_sv(StradaHash *hv, StradaValue *key_sv);
void strada_hash_delete_sv(StradaHash *hv, StradaValue *key_sv);
StradaArray* strada_hash_keys(StradaHash *hv);
StradaArray* strada_hash_values(StradaHash *hv);
StradaArray* strada_hash_keys_sv(StradaValue *sv);
StradaArray* strada_hash_values_sv(StradaValue *sv);
StradaValue* strada_hash_each_sv(StradaValue *sv);
int strada_hash_clear_if_tied(StradaValue *sv);
int strada_array_assign_if_tied(StradaValue *target, StradaValue *newval);
void strada_av_push_list_sv(StradaValue *sv, StradaValue *list, int at_front);
int strada_hash_assign_if_tied(StradaValue *target, StradaValue *newval);
int strada_scalar_is_tied(StradaValue *sv);
/* The same test, inline, for a function's entry (a parameter that holds a
 * tied scalar is read once there). */
static inline int strada_scalar_is_tied_il(StradaValue *sv) {
    return sv && !STRADA_IS_TAGGED_INT(sv) && sv->meta && sv->meta->is_tied && sv->meta->tied_obj;
}
/* A slurpy parameter's list: each tied scalar in it is replaced by the
 * value its FETCH returns (the list is the callee's own copy). */
void strada_args_detie(StradaValue *list);
void strada_tied_each_reset(StradaValue *sv);
void strada_hash_reserve(StradaHash *hv, size_t capacity);
void strada_hash_reserve_sv(StradaValue *sv, int64_t capacity);

/* String operations (UTF-8 aware) */
char* strada_concat(const char *a, const char *b);
char* strada_concat_free(char *a, char *b);  /* Concat and free inputs (avoids leaks) */
StradaValue* strada_concat_sv(StradaValue *a, StradaValue *b);  /* Fast concat on StradaValues */
StradaValue* strada_concat_inplace(StradaValue *a, StradaValue *b);  /* In-place concat: consumes a, borrows b */
StradaValue* strada_concat_inplace_cstr(StradaValue *a, const char *str_b, size_t len_b);  /* In-place concat with C string literal */
void strada_global_append_cstr(const char *name, StradaValue *b);   /* `our $x; $x .= b;` */
void strada_deref_append(StradaValue *ref, StradaValue *b);          /* `$$ref .= b;` */
StradaValue* strada_concat_slot_inplace(StradaValue **slot, StradaValue *b);  /* Slot-aware in-place concat: consumes *slot only after hook-safe eval */
StradaValue* strada_concat_slot_inplace_cstr(StradaValue **slot, const char *str_b, size_t len_b);  /* Slot-aware in-place concat with C string literal */
size_t strada_length(const char *s);      /* Returns character count (UTF-8 codepoints) */
size_t strada_length_chars_sv(StradaValue *sv);  /* Binary-safe UTF-8 char count */
size_t strada_length_sv(StradaValue *sv); /* Binary-safe length using struct_size */
size_t strada_bytes(const char *s);       /* Returns byte count */
StradaValue* strada_char_at(StradaValue *str, StradaValue *index);  /* Fast char code by index */
StradaValue* strada_byte_at(StradaValue *str, StradaValue *index);  /* Preferred alias for char_at */
StradaValue* strada_idiv(StradaValue *a, StradaValue *b);           /* Integer division (truncated) */
StradaValue* strada_substr(StradaValue *str, int64_t offset, int64_t length);
StradaValue* strada_substr_bytes(StradaValue *str, int64_t offset, int64_t length);
StradaValue* strada_substr_replace(StradaValue *str, int64_t offset, int64_t length,
                                    StradaValue *repl, StradaValue **out_removed);
int strada_index(const char *haystack, const char *needle);
int64_t strada_index_sv(StradaValue *haystack_sv, const char *needle);
int64_t strada_index_sv2(StradaValue *haystack_sv, StradaValue *needle_sv, int64_t offset);
int strada_index_offset(const char *haystack, const char *needle, int offset);
int64_t strada_byte_index(StradaValue *haystack_sv, StradaValue *needle_sv, int64_t offset);
StradaValue* strada_new_bool(int b);
int strada_is_bool(StradaValue *sv);
int strada_rindex(const char *haystack, const char *needle);
int strada_rindex_from(const char *haystack, const char *needle, int max_char_pos);
int64_t strada_rindex_sv(StradaValue *haystack_sv, StradaValue *needle_sv, int64_t offset, int has_offset);
char* strada_upper(const char *str);
char* strada_lower(const char *str);
char* strada_uc(const char *str);  /* Alias for upper */
char* strada_lc(const char *str);  /* Alias for lower */
char* strada_ucfirst(const char *str);
char* strada_lcfirst(const char *str);
/* ASCII-only case mapping (a-z<->A-Z, bytes >=128 untouched) — used for
 * strings without the UTF8 flag, matching Perl's byte-semantics uc/lc. */
char* strada_uc_ascii(const char *str);
char* strada_lc_ascii(const char *str);
char* strada_ucfirst_ascii(const char *str);
char* strada_lcfirst_ascii(const char *str);
StradaValue* strada_uc_sv(StradaValue *sv);
StradaValue* strada_lc_sv(StradaValue *sv);
StradaValue* strada_ucfirst_sv(StradaValue *sv);
StradaValue* strada_lcfirst_sv(StradaValue *sv);
char* strada_trim(const char *str);
char* strada_ltrim(const char *str);
char* strada_rtrim(const char *str);
StradaValue* strada_trim_sv(StradaValue *sv, int mode);
char* strada_reverse(const char *str);
StradaValue* strada_reverse_sv(StradaValue *sv);  /* Generic reverse for strings and arrays */
char* strada_repeat(const char *str, int count);
StradaValue* strada_repeat_sv(StradaValue *sv, int64_t count);
void strada_repeat_fill(char *to, const char *s, size_t len, size_t total);
StradaValue* strada_replace_sv(StradaValue *str_sv, StradaValue *find_sv, StradaValue *repl_sv, int global);
char* strada_chr(int code);
StradaValue* strada_chr_sv(int code);  /* Binary-safe version that handles NUL bytes */
StradaValue* strada_byte_chr(int code); /* core::byte(n): single raw byte, never UTF-8 */
int strada_ord(const char *str);
int strada_ord_sv(StradaValue *sv);
int strada_ord_byte(StradaValue *sv);  /* Binary-safe: returns raw byte value 0-255 */
int strada_get_byte(StradaValue *sv, int64_t pos);  /* Get byte at position, returns 0-255 or -1 */
StradaValue* strada_set_byte(StradaValue *sv, int64_t pos, int val);  /* Set byte, returns new string */
int strada_byte_length(StradaValue *sv);  /* Get byte length (not UTF-8 char count) */
StradaValue* strada_byte_substr(StradaValue *sv, int64_t start, int64_t len);  /* Substring by byte positions */
StradaValue* strada_pack(const char *fmt, StradaValue *args);  /* Pack values into binary string */
/* vec(EXPR, OFFSET, BITS) — perl's bit-vector accessor. BITS in
 * {1,2,4,8,16,32,64}. Sub-byte fields are MSB-first within each byte;
 * multi-byte fields are big-endian. strada_vec_set extends sv in
 * place (zero-fills new bytes). */
int64_t strada_vec_get(StradaValue *sv, int64_t offset, int bits);
void strada_vec_set(StradaValue *sv, int64_t offset, int bits, int64_t value);
void strada_vec_set_slot(StradaValue **slot, int64_t offset, int bits, int64_t value);
StradaValue* strada_unpack(const char *fmt, StradaValue *data);  /* Unpack binary string to array */
StradaValue* strada_pack_sv(StradaValue *fmt, StradaValue *args);    /* the same with the template as a value: */
StradaValue* strada_unpack_sv(StradaValue *fmt, StradaValue *data);  /* nothing leaks when they throw */
StradaValue* strada_base64_encode(StradaValue *sv);  /* Encode string to base64 */
StradaValue* strada_base64_decode(StradaValue *sv);  /* Decode base64 to string */
StradaValue* strada_oct(StradaValue *sv);  /* Perl oct(): 0x/0b/0o prefixes, octal default */
StradaValue* strada_hex(StradaValue *sv);  /* Convert hex string to integer: hex("ff") -> 255 */
StradaValue* strada_array_copy(StradaValue *src);  /* Deep copy array: new array with incref'd elements */
char* strada_chomp(const char *str);
StradaValue* strada_chomp_sv(StradaValue *ssv);
/* The text chomp / chop work on; undef stays undef. */
StradaValue* strada_chomp_text(StradaValue *sv);
static inline int strada_is_undef_sv(StradaValue *sv) {
    return sv == NULL || (!STRADA_IS_TAGGED_INT(sv) && sv->type == STRADA_UNDEF);
}
StradaValue* strada_chomp_keep(StradaValue *cur, StradaValue *text, StradaValue *chomped);
int strada_sv_is_qr_object(StradaValue *sv);
StradaValue* strada_chop_sv(StradaValue *ssv);
char* strada_chop(const char *str);
int strada_strcmp(const char *s1, const char *s2);
int strada_strncmp(const char *s1, const char *s2, int n);
char* strada_join(const char *sep, StradaArray *arr);
StradaValue* strada_join_sv(StradaValue *sep_sv, StradaArray *arr);

/* StringBuilder functions for efficient string building */
StradaValue* strada_sb_new(void);                              /* Create new StringBuilder */
StradaValue* strada_sb_new_cap(StradaValue *capacity);         /* Create with initial capacity */
void strada_sb_append(StradaValue *sb, StradaValue *str);      /* Append string */
void strada_sb_append_str(StradaValue *sb, const char *str);   /* Append C string */
StradaValue* strada_sb_to_string(StradaValue *sb);             /* Get final string */
StradaValue* strada_sb_length(StradaValue *sb);                /* Get current length */
void strada_sb_clear(StradaValue *sb);                         /* Clear buffer */
void strada_sb_free(StradaValue *sb);                          /* Free StringBuilder */

/* I/O functions */
void strada_print(StradaValue *sv);
void strada_say(StradaValue *sv);
void strada_print_fh(StradaValue *sv, StradaValue *fh);
/* Hook: route `print $fh ...` to a custom writer (e.g. IO::Socket::SSL's
 * SSL_write). Returns non-zero if it consumed the write. NULL = default. */
extern int (*strada_fh_write_hook)(StradaValue *sv, StradaValue *fh);
void strada_say_fh(StradaValue *sv, StradaValue *fh);
StradaValue* strada_readline(void);
void strada_printf(const char *format, ...);
StradaValue* strada_sprintf(const char *format, ...);
StradaValue* strada_sprintf_sv(StradaValue *format_sv, int arg_count, ...);
StradaValue* strada_sprintf_sv_arr(StradaValue *format_sv, StradaValue *args_sv);
void strada_warn(const char *format, ...);

/* File I/O functions */
StradaValue* strada_open(const char *filename, const char *mode);
StradaValue* strada_open_str(const char *content, const char *mode);  /* In-memory I/O */
StradaValue* strada_open_str_sv(StradaValue *content_sv, StradaValue *mode_sv);
StradaValue* strada_open_sv(StradaValue *first_arg, StradaValue *mode_arg);  /* Type-dispatch open */
StradaValue* strada_str_from_fh(StradaValue *fh);  /* Extract string from memstream */
StradaValue* strada_close(StradaValue *fh);  /* returns tagged int: 1 closed, 0 nothing to close */
StradaValue* strada_read_file(StradaValue *fh);
StradaValue* strada_read_file_n(StradaValue *fh, int64_t n);
int64_t strada_write_file_n(StradaValue *fh, StradaValue *data, int64_t n);  /* bytes written */
int64_t strada_fwrite_sv(StradaValue *fh, StradaValue *data);
int64_t strada_fwrite_sv_n(StradaValue *fh, StradaValue *data, int64_t n);
StradaValue* strada_read_line(StradaValue *fh);
StradaValue* strada_read_line_max(StradaValue *fh, StradaValue *max_sv);  /* max <= 0: unlimited */
StradaValue* strada_read_all_lines(StradaValue *fh);
void strada_write_file(StradaValue *fh, const char *content);
int strada_file_exists(const char *filename);
StradaValue* strada_file_mtime(StradaValue *path);  /* mtime as int sv, -1 on failure */
StradaValue* sys_file_mtime(StradaValue *path);     /* alias used by bootstrap codegen */
StradaValue* strada_slurp(const char *filename);  /* Read entire file */
StradaValue* strada_slurp_fh(StradaValue *fh_sv);  /* Read from FILE handle to end */
StradaValue* strada_slurp_fd(StradaValue *fd_sv);  /* Read from file descriptor to end */
void strada_spew(const char *filename, const char *content);  /* Write entire file */
int strada_spew_sv(const char *filename, StradaValue *content_sv);  /* Binary-safe write; 1 = ok, 0 = failed */
void strada_spew_len(const char *filename, const char *content, size_t len);  /* Length-aware write */
void strada_spew_fh(StradaValue *fh_sv, StradaValue *content_sv);  /* Write to FILE handle */
void strada_spew_fd(StradaValue *fd_sv, StradaValue *content_sv);  /* Write to file descriptor */

/* Built-in functions */
void strada_dump(StradaValue *sv, int indent);
StradaValue* strada_dumper(StradaValue *sv);       /* Returns dump as string */
StradaValue* strada_dumper_str(StradaValue *sv);  /* Alias for strada_dumper */
StradaValue* strada_defined(StradaValue *sv);
int strada_defined_bool(StradaValue *sv);  /* Non-allocating version */
StradaValue* strada_ref(StradaValue *sv);

/* Utility functions */
void strada_die(const char *format, ...);
void strada_die_sv(StradaValue *msg);
void strada_exit(int code);
void strada_stacktrace(void);
void strada_backtrace(void);
char* strada_stacktrace_str(void);  /* Returns stack trace as string */
const char* strada_caller(int level);

/* Exception handling (try/catch/throw) */
#define STRADA_MAX_TRY_DEPTH 64
typedef struct {
    jmp_buf buf;
    int active;
    int cleanup_mark;   /* cleanup-stack depth when the try began (drained by the throw) */
    int stack_mark;     /* logical call depth when the try began (restored by the throw) */
    size_t tmps_mark;   /* mortal temp-stack depth when the try began (freed by the throw) */
} StradaTryContext;

/* THREAD-LOCAL (see runtime): per-thread try frames + exception slots.
 * tcc-compiled code uses strada_try_push_slot()/strada_try_pop_slot() and
 * strada_get_exception()/strada_throw* rather than referencing __thread vars. */
#ifndef STRADA_TCC_COMPAT
#ifdef STRADA_NO_TLS
extern StradaTryContext strada_try_stack[STRADA_MAX_TRY_DEPTH];
extern int strada_try_depth;
#else
extern __thread StradaTryContext strada_try_stack[STRADA_MAX_TRY_DEPTH];
extern __thread int strada_try_depth;
#endif
#endif
/* The captures ($1, $&, captures()) belong to the function whose match set
 * them: a function that contains a match takes a level on entry and gives it
 * back on return. In a program with `try` the level is also on the cleanup
 * stack (strada_pm_guard), for a throw. The first match that succeeds on a level
 * puts the caller's state aside (pm_scope_push in the runtime); leaving the
 * level brings it back. A function that matches nothing pays for the count. */
void strada_pm_pop_to(int depth);
int strada_pm_enter_fn(void);
void strada_pm_leave_fn(int depth);
void strada_pm_guard(int depth);
#ifdef STRADA_TCC_COMPAT
#define strada_pm_enter() strada_pm_enter_fn()
#define strada_pm_leave(d) strada_pm_leave_fn(d)
#else
#ifdef STRADA_NO_TLS
extern int strada_pm_depth, strada_pm_owner;
#else
extern __thread int strada_pm_depth, strada_pm_owner;
#endif
static inline int strada_pm_enter(void) { return strada_pm_depth++; }
static inline void strada_pm_leave(int depth) {
    strada_pm_depth = depth;
    if (strada_pm_owner > depth) strada_pm_pop_to(depth);
}
#endif
jmp_buf *strada_try_push_slot(void);   /* tcc-callable macro twins */
int strada_try_pop_slot(void);
StradaValue* strada_exception_trace_get(void);  /* core::exception_trace */
#ifndef STRADA_TCC_COMPAT
#ifdef STRADA_NO_TLS
extern char *strada_exception_msg;
extern StradaValue *strada_exception_value;
#else
extern __thread char *strada_exception_msg;
extern __thread StradaValue *strada_exception_value;
#endif
#endif
/* Hook for `use overload '""' => sub { ... }`. Perla sets this in perla_init.
 * Returns a strdup'd string when an overload sub is installed for `sv`'s
 * blessed package, or NULL to fall through to the default REF(0x…) format. */
extern char *(*strada_overload_stringify_hook)(StradaValue *sv);
/* Hooks for `0+` (numeric) and `bool` overloads.
 * numeric: returns 1 + sets *out if overload fired, else 0.
 * bool:    returns -1 (no overload), 0 (false), 1 (true). */
extern int (*strada_overload_numeric_hook)(StradaValue *sv, double *out);
extern int (*strada_overload_bool_hook)(StradaValue *sv);
/* DESTROY hook — Perl-style packages register DESTROY via perla_code_set,
 * not the strada OOP table that strada_call_destroy walks. If set,
 * strada_call_destroy calls this BEFORE its own lookup. Returns 1 if it
 * handled the call (skip default path), 0 if not. */
extern int (*strada_destroy_hook)(StradaValue *obj);

/* Optional die-path hooks for embedders. Both default to NULL.
 *
 *  strada_die_trace_hook(msg, try_depth) — called on every throw/die
 *  before unwind. Embedder uses this to log a diagnostic with its own
 *  call-stack info (e.g. Perla checks $ENV{PERLA_DIE_TRACE} and dumps
 *  perla_call_stack). The hook does NOT abort or alter control flow.
 *
 *  strada_die_continue_hook() — consulted ONLY when a die is fatal
 *  (no enclosing try block). Returns 1 to suppress exit(1) and warn-
 *  and-continue instead. Embedder uses this for "limp along to see
 *  what dies next" debugging (e.g. PERLA_DIE_WARN). */
extern void (*strada_die_trace_hook)(const char *msg, int try_depth);
extern int (*strada_die_continue_hook)(void);
/* Fills `out` with " at FILE line N." (with leading space) for the
 * current call site, used to suffix die messages that lack a trailing
 * newline (Perl semantics). NULL → no suffix appended. */
extern void (*strada_die_location_hook)(char *out, size_t outlen);

__attribute__((noreturn)) void strada_throw(const char *msg);
__attribute__((noreturn)) void strada_throw_value(StradaValue *sv);
void strada_throw_release(int on);
StradaValue* strada_get_exception(void);
void strada_clear_exception(void);
int strada_in_try_block(void);

/* Pending cleanup for function call args and local vars in try blocks.
 * Thread-local + internal to strada_runtime.c (see there): push/pop are real
 * functions, not inline, so the per-thread storage never crosses the ABI
 * boundary (a tcc-built program linking the gcc runtime calls these rather than
 * touching the __thread variable, which tcc cannot express). */
/* The pending-cleanup stack grows on demand (runtime); this is only the
 * historical size, kept for code that sized buffers with it. */
#define STRADA_MAX_PENDING_CLEANUP 16384
void strada_cleanup_push(StradaValue *sv);
void strada_cleanup_push_slot(StradaValue **slot);  /* a variable: its CURRENT value is released on unwind */
void strada_cleanup_push_cell(StradaValue **cell_slot);  /* a boxed PerlaCell: decrefs cell + current *cell_slot */
void strada_cleanup_pop(void);
void strada_cleanup_pop_decref(StradaValue *sv);
void strada_cleanup_pop_decref_n(int n);
void strada_cleanup_drain(void);
int strada_cleanup_mark(void);         /* Get current depth */
void strada_cleanup_restore(int mark); /* Restore to depth (no decref) */
void strada_cleanup_drain_to(int mark); /* Drain to depth (with decref) */
void strada_inflight_push(StradaValue *sv);
void strada_inflight_pop(void);
/* Return-path forms: a tagged integer is never freed, so it needs no slot. */
static inline void strada_inflight_push_rv(StradaValue *sv) {
    if (!STRADA_IS_TAGGED_INT(sv)) strada_inflight_push(sv);
}
static inline void strada_inflight_pop_rv(StradaValue *sv) {
    if (!STRADA_IS_TAGGED_INT(sv)) strada_inflight_pop();
}
/* An owned value kept on the cleanup stack across one call: a tagged integer
 * is never freed, so it needs no slot. Push and pop must get the same value. */
static inline void strada_cleanup_push_v(StradaValue *sv) {
    if (!STRADA_IS_TAGGED_INT(sv)) strada_cleanup_push(sv);
}
static inline void strada_cleanup_pop_v(StradaValue *sv) {
    if (!STRADA_IS_TAGGED_INT(sv)) strada_cleanup_pop();
}
/* Numeric comparison, exact for integers (see strada_ncmp_slow in the
 * runtime). Two tagged integers are compared here: their tagged forms order
 * like their values. The slow functions return -1, 0, 1, or 2 for a NaN. */
int strada_ncmp_slow(StradaValue *a, StradaValue *b);
int strada_ncmp_slow_i(StradaValue *a, int64_t b);
#define STRADA_BOTH_TAGGED(a, b) ((((uintptr_t)(a)) & ((uintptr_t)(b)) & 1u) != 0)
/* NAME(a, b): two values. NAME_own(a, b, oa, ob): the same, and releases
 * the operands flagged as owned temporaries (nothing to release when both
 * are tagged integers). NAME_i(a, k) / NAME_i_own(a, k): a value against a
 * C integer. TAGGED is the test on the tagged forms or values, SLOW the test
 * on the slow functions' result c. */
#define STRADA_NCMP_DEF(NAME, TAGOP, SLOW) \
static inline int NAME(StradaValue *a, StradaValue *b) { \
    if (STRADA_BOTH_TAGGED(a, b)) return (intptr_t)a TAGOP (intptr_t)b; \
    int c = strada_ncmp_slow(a, b); \
    return SLOW; \
} \
static inline int NAME##_own(StradaValue *a, StradaValue *b, int oa, int ob) { \
    if (STRADA_BOTH_TAGGED(a, b)) return (intptr_t)a TAGOP (intptr_t)b; \
    int c = strada_ncmp_slow(a, b); \
    if (oa && !STRADA_IS_TAGGED_INT(a)) strada_decref(a); \
    if (ob && !STRADA_IS_TAGGED_INT(b)) strada_decref(b); \
    return SLOW; \
} \
static inline int NAME##_i(StradaValue *a, int64_t b) { \
    if (STRADA_IS_TAGGED_INT(a)) return STRADA_TAGGED_INT_VAL(a) TAGOP b; \
    int c = strada_ncmp_slow_i(a, b); \
    return SLOW; \
} \
static inline int NAME##_i_own(StradaValue *a, int64_t b) { \
    if (STRADA_IS_TAGGED_INT(a)) return STRADA_TAGGED_INT_VAL(a) TAGOP b; \
    int c = strada_ncmp_slow_i(a, b); \
    strada_decref(a); \
    return SLOW; \
}
STRADA_NCMP_DEF(strada_num_eq, ==, c == 0)
STRADA_NCMP_DEF(strada_num_ne, !=, c != 0)
STRADA_NCMP_DEF(strada_num_lt, <, c == -1)
STRADA_NCMP_DEF(strada_num_gt, >, c == 1)
STRADA_NCMP_DEF(strada_num_le, <=, (unsigned)(c + 1) <= 1u)
STRADA_NCMP_DEF(strada_num_ge, >=, (unsigned)c <= 1u)
#undef STRADA_NCMP_DEF
/* <=> : -1, 0 or 1 (0 for a NaN, as before) */
static inline int strada_num_cmp3(StradaValue *a, StradaValue *b) {
    if (STRADA_BOTH_TAGGED(a, b)) return ((intptr_t)a > (intptr_t)b) - ((intptr_t)a < (intptr_t)b);
    int c = strada_ncmp_slow(a, b);
    return c == 2 ? 0 : c;
}
/* a value against an unsigned literal above INT64_MAX: -1, 0, 1, or 2 */
int strada_ncmp_slow_u(StradaValue *a, uint64_t b);
static inline int strada_num_cmpu(StradaValue *a, uint64_t b) {
    if (STRADA_IS_TAGGED_INT(a)) return -1;
    return strada_ncmp_slow_u(a, b);
}

/* An exact number without a boxed value, for arithmetic that is an operand
 * of a comparison (`$x + 1 == $y`): k 0 an int64 (i), 1 a uint64 above
 * INT64_MAX (its bits in i), 2 a double (d). Integers stay integers through
 * + - * and promote IV -> UV -> double on overflow, as strada_sv_add does;
 * a comparison of two integers is exact, anything else compares doubles. */
typedef struct { int64_t i; double d; int k; } StradaXN;
StradaXN strada_xn_sv_slow(StradaValue *sv);
StradaXN strada_xn_arith_slow(int op, StradaXN a, StradaXN b);
int strada_xn_cmp_slow(StradaXN a, StradaXN b);
static inline __attribute__((always_inline)) StradaXN strada_xn_i(int64_t v) { StradaXN x; x.i = v; x.d = 0; x.k = 0; return x; }
static inline __attribute__((always_inline)) StradaXN strada_xn_u(uint64_t v) { StradaXN x; x.i = (int64_t)v; x.d = 0; x.k = (v > (uint64_t)INT64_MAX) ? 1 : 0; return x; }
static inline __attribute__((always_inline)) StradaXN strada_xn_d(double v) { StradaXN x; x.i = 0; x.d = v; x.k = 2; return x; }
static inline __attribute__((always_inline)) StradaXN strada_xn_sv(StradaValue *sv) {
    if (__builtin_expect(STRADA_IS_TAGGED_INT(sv), 1)) return strada_xn_i(STRADA_TAGGED_INT_VAL(sv));
    if (sv && sv->type == STRADA_NUM && !sv->meta) return strada_xn_d(sv->value.nv);
    return strada_xn_sv_slow(sv);
}
#if defined(__TINYC__)
/* tcc has no overflow builtins (it took `__builtin_add_overflow` for an
 * undeclared function, so a program with `$x + 1 == $y` could not be built
 * with tcc at all): two integers go to the runtime, which is exact. */
#define STRADA_XN_ARITH(NAME, BUILTIN, OPCH, COP) \
static inline StradaXN NAME(StradaXN a, StradaXN b) { \
    if ((a.k | b.k) != 0 && a.k != 1 && b.k != 1) { \
        double p = a.k ? a.d : (double)a.i, q = b.k ? b.d : (double)b.i; \
        return strada_xn_d(p COP q); \
    } \
    return strada_xn_arith_slow(OPCH, a, b); \
}
#else
#define STRADA_XN_ARITH(NAME, BUILTIN, OPCH, COP) \
static inline __attribute__((always_inline)) StradaXN NAME(StradaXN a, StradaXN b) { \
    if (__builtin_expect((a.k | b.k) == 0, 1)) { \
        int64_t r; \
        if (__builtin_expect(!BUILTIN(a.i, b.i, &r), 1)) return strada_xn_i(r); \
    } else if (a.k != 1 && b.k != 1) { \
        double p = a.k ? a.d : (double)a.i, q = b.k ? b.d : (double)b.i; \
        return strada_xn_d(p COP q); \
    } \
    return strada_xn_arith_slow(OPCH, a, b); \
}
#endif
STRADA_XN_ARITH(strada_xn_add, __builtin_add_overflow, '+', +)
STRADA_XN_ARITH(strada_xn_sub, __builtin_sub_overflow, '-', -)
STRADA_XN_ARITH(strada_xn_mul, __builtin_mul_overflow, '*', *)
StradaXN strada_xn_div_slow(StradaXN a, StradaXN b);
StradaXN strada_xn_pow(StradaXN a, StradaXN b);
StradaValue *strada_xn_box(StradaXN x);
StradaValue *strada_div_sv(StradaValue *l, StradaValue *r);   /* `/` on two values (Perl: exact integer quotients stay integers) */
StradaValue *strada_pow_sv(StradaValue *l, StradaValue *r);   /* `**` on two values */
static inline __attribute__((always_inline)) StradaXN strada_xn_div(StradaXN a, StradaXN b) {
    if (a.k != 1 && b.k != 1
        && (a.k == 2 || b.k == 2 || (uint64_t)(a.i + ((int64_t)1 << 53)) <= ((uint64_t)1 << 54))) {
        double p = a.k ? a.d : (double)a.i, q = b.k ? b.d : (double)b.i;
        return strada_xn_d(strada_num_div(p, q));
    }
    return strada_xn_div_slow(a, b);
}
#define STRADA_XN_CMP(NAME, COP, SLOWTEST) \
static inline __attribute__((always_inline)) int NAME(StradaXN a, StradaXN b) { \
    if (__builtin_expect((a.k | b.k) == 0, 1)) return a.i COP b.i; \
    if (a.k != 1 && b.k != 1) { \
        double p = a.k ? a.d : (double)a.i, q = b.k ? b.d : (double)b.i; \
        return p COP q; \
    } \
    int c = strada_xn_cmp_slow(a, b); \
    return SLOWTEST; \
}
STRADA_XN_CMP(strada_xn_eq, ==, c == 0)
STRADA_XN_CMP(strada_xn_ne, !=, c != 0)
STRADA_XN_CMP(strada_xn_lt, <, c == -1)
STRADA_XN_CMP(strada_xn_gt, >, c == 1)
STRADA_XN_CMP(strada_xn_le, <=, (unsigned)(c + 1) <= 1u)
STRADA_XN_CMP(strada_xn_ge, >=, (unsigned)c <= 1u)
static inline int strada_xn_cmp3(StradaXN a, StradaXN b) {
    return strada_xn_lt(a, b) ? -1 : (strada_xn_gt(a, b) ? 1 : 0);
}
/* One step of int-typed arithmetic inside a comparison: *r is the wrapped
 * result, the return value says whether it overflowed (the comparison is
 * then redone with StradaXN, which promotes as Perl does). */
#if defined(__TINYC__)
static inline int strada_ovf_add(int64_t a, int64_t b, int64_t *r) {
    *r = (int64_t)((uint64_t)a + (uint64_t)b);
    return ((a ^ *r) & (b ^ *r)) < 0;
}
static inline int strada_ovf_sub(int64_t a, int64_t b, int64_t *r) {
    *r = (int64_t)((uint64_t)a - (uint64_t)b);
    return ((a ^ b) & (a ^ *r)) < 0;
}
static inline int strada_ovf_mul(int64_t a, int64_t b, int64_t *r) {
    *r = (int64_t)((uint64_t)a * (uint64_t)b);
    if (a == 0 || b == 0) return 0;
    if ((a == -1 && b == INT64_MIN) || (b == -1 && a == INT64_MIN)) return 1;
    return *r / b != a;
}
#else
#define strada_ovf_add(A, B, R) __builtin_add_overflow((A), (B), (R))
#define strada_ovf_sub(A, B, R) __builtin_sub_overflow((A), (B), (R))
#define strada_ovf_mul(A, B, R) __builtin_mul_overflow((A), (B), (R))
#endif
/* strada_autoviv_slot_ref with the usual case (the variable already holds a
 * value) decided here. */
static inline StradaValue* strada_autoviv_slot_ref_il(StradaValue **slot, int want_array) {
    StradaValue *cur = *slot;
    if (cur && !STRADA_IS_TAGGED_INT(cur) && cur->type == (want_array ? STRADA_ARRAY : STRADA_HASH)) return cur;
    if (__builtin_expect(cur && !STRADA_IS_TAGGED_INT(cur) && cur->type == STRADA_REF && !strada_is_slot_ref(cur), 1)) {
        StradaValue *t = cur->value.rv;
        if (__builtin_expect(t && !STRADA_IS_TAGGED_INT(t) && t->type == (want_array ? STRADA_ARRAY : STRADA_HASH), 1)) return cur;
    }
    return strada_autoviv_slot_ref(slot, want_array);   /* undef: a new one; no container: throws */
}
/* Literal at a call site as one immortal string value (made on first use).
 * Used for sprintf formats and literal sprintf arguments. */
StradaValue* strada_str_lit_site(StradaValue **slot, const char *s, size_t len);
static inline StradaValue* strada_str_lit_site_il(StradaValue **slot, const char *s, size_t len) {
    StradaValue *sv = STRADA_STATIC_PTR_LOAD(slot);
    return sv ? sv : strada_str_lit_site(slot, s, len);
}
#define STRADA_STR_LIT_SITE(slot, LIT) strada_str_lit_site_il((slot), (LIT), sizeof(LIT) - 1)
typedef struct StradaSprintfSite {
    StradaValue *fmt;   /* the literal format, immortal */
    void *plan;         /* its parsed plan (runtime-private) */
} StradaSprintfSite;
StradaValue* strada_sprintf_site(StradaSprintfSite *site, const char *fmt, size_t fmt_len,
                                 int arg_count, ...);
StradaValue *strada_mortal(StradaValue *sv);
StradaValue *strada_mortal_copy(StradaValue *sv);
StradaValue *strada_hold(StradaValue *sv);
size_t strada_tmps_mark(void);
void strada_tmps_free(size_t mark);
void strada_tmps_free_scope(size_t mark);
/* Inline forms for the function, loop and block marks of a function that
 * holds operands (compiler: tm_mark / tm_free): the mark is one load, and a
 * release with nothing to release is one compare. tcc-compiled code has no
 * thread-local access and calls the functions. */
#define STRADA_TMPS_INLINE_CAP 512
#if defined(STRADA_TCC_COMPAT) || defined(__TINYC__) || defined(STRADA_TCC_MODE)
#define strada_tmps_mark_il() strada_tmps_mark()
#define strada_tmps_free_il(m) strada_tmps_free(m)
#define strada_hold_il(sv) strada_hold(sv)
#else
#ifdef STRADA_NO_TLS
extern size_t strada_tmps_sp;
extern size_t strada_tmps_cap;
extern StradaValue **strada_tmps_heap;
extern StradaValue *strada_tmps_inline[STRADA_TMPS_INLINE_CAP];
#else
extern __thread size_t strada_tmps_sp;
extern __thread size_t strada_tmps_cap;
extern __thread StradaValue **strada_tmps_heap;
extern __thread StradaValue *strada_tmps_inline[STRADA_TMPS_INLINE_CAP];
#endif
static inline size_t strada_tmps_mark_il(void) { return strada_tmps_sp; }
static inline void strada_tmps_free_il(size_t mark) {
    if (strada_tmps_sp > mark) strada_tmps_free(mark);
}
#endif

/* Macros for try/catch - used by generated code */
#ifdef STRADA_TCC_COMPAT
#define STRADA_TRY_PUSH() strada_try_push_slot()
#define STRADA_TRY_POP()  strada_try_pop_slot()
#else
#define STRADA_TRY_PUSH() (strada_try_depth < STRADA_MAX_TRY_DEPTH ? \
    (strada_try_stack[strada_try_depth].active = 1, strada_try_stack[strada_try_depth].cleanup_mark = strada_cleanup_mark(), \
     strada_try_stack[strada_try_depth].stack_mark = strada_stack_mark(), \
     strada_try_stack[strada_try_depth].tmps_mark = strada_tmps_mark(), \
     &strada_try_stack[strada_try_depth++].buf) : strada_try_push_slot())
#define STRADA_TRY_POP() (strada_try_depth > 0 && strada_try_depth <= STRADA_MAX_TRY_DEPTH ? \
    (strada_try_stack[--strada_try_depth].active = 0, 1) : strada_try_pop_slot())
#endif

/* Call stack for stack traces */
#define STRADA_MAX_CALL_DEPTH 256
typedef struct {
    const char *func_name;   /* Function name */
    const char *file_name;   /* Source file name */
    int line;                /* Current line number */
    int cs_mark;             /* cleanup-check builds: pending-cleanup depth at entry.
                              * Kept in the frame (in what was padding), so a
                              * coroutine switch, which swaps the frames, swaps
                              * the marks with them: in a separate array, host
                              * and coroutine frames at the same depth overwrote
                              * each other's marks and the check misfired. */
} StradaStackFrame;

/* Slot 0 is a permanent sentinel frame; live frames occupy 1..depth. This
 * lets the per-call-site line store (strada_stack_line_il) be a single
 * unconditional write — depth 0 harmlessly hits the sentinel.
 * THREAD-LOCAL: each thread tracks its own frames — a shared stack
 * interleaved pushes/pops across threads (garbled traces, and a racy
 * depth check could write one slot past the array). */
#ifndef STRADA_TCC_COMPAT
#ifdef STRADA_NO_TLS
extern StradaStackFrame strada_call_stack[STRADA_MAX_CALL_DEPTH + 1];
extern int strada_call_depth;
extern int strada_call_overflow;
#else
extern __thread StradaStackFrame strada_call_stack[STRADA_MAX_CALL_DEPTH + 1];
extern __thread int strada_call_depth;
extern __thread int strada_call_overflow;
#endif
#endif
/* Cleanup-stack balance checking (debug builds: -DSTRADA_CLEANUP_CHECK, set by
 * `strada --check-cleanup` or STRADA_CHECK_CLEANUP=1 when compiling;
 * `--check-cleanup=warn` adds -DSTRADA_CLEANUP_CHECK_WARN). Each frame records the
 * pending-cleanup depth at entry; a normal return with a different depth means
 * codegen pushed without popping (or popped twice) -- reported and aborted. */
#ifndef STRADA_TCC_COMPAT
#ifdef STRADA_NO_TLS
extern int strada_cs_marks[STRADA_MAX_CALL_DEPTH + 2];
#else
extern __thread int strada_cs_marks[STRADA_MAX_CALL_DEPTH + 2];
#endif
#endif
int strada_cleanup_mark(void);
void strada_cleanup_check_fail(const char *func_name, int entry_mark, int exit_mark);
void strada_cleanup_check_warn(const char *func_name, int entry_mark, int exit_mark);
#ifdef STRADA_CLEANUP_CHECK_WARN   /* strada --check-cleanup=warn: report, do not abort */
#define strada_cleanup_check_fail strada_cleanup_check_warn
#endif
extern int strada_recursion_limit;  /* Configurable limit (default 1000, 0 = disabled) */
extern int strada_pending_call_line;  /* set by codegen at each call site; strada_stack_push consumes */

void strada_stack_push(const char *func_name, const char *file_name);
void strada_stack_pop(void);
void strada_depth_push(const char *func_name, const char *file_name);
void strada_depth_pop(void);
__attribute__((noreturn)) void strada_raw_depth_exceeded(int depth, const char *func_name, const char *file_name);
int strada_current_depth(void);
void strada_stack_set_line(int line);
int strada_stack_mark(void);          /* logical call depth, incl. calls too deep to record */
void strada_stack_restore(int mark);  /* reset it (exception unwound to a try frame) */

#ifdef STRADA_TCC_COMPAT
#define strada_stack_push_il strada_stack_push
#define strada_stack_pop_il  strada_stack_pop
#define strada_depth_push_il strada_depth_push
#define strada_depth_pop_il  strada_depth_pop
#define strada_current_depth_il strada_current_depth
#define strada_stack_line_il strada_stack_set_line
#else
/* Pending-signal flag (set by the async-signal-safe wrapper). Function entry
 * is a safe point for running Strada signal handlers, as in the out-of-line
 * strada_stack_push/strada_depth_push; without this check a program whose
 * only blocking call is not a dispatch point (e.g. Async::Loop's epoll
 * wait) never ran its handlers. */
#include <signal.h>
extern volatile sig_atomic_t strada_sig_pending_any;
void strada_dispatch_signals(void);
/* child processes of system / qx, shared with the VM (strada_runtime.c) */
pid_t strada_child_wait(pid_t pid, int *status);
pid_t strada_child_shell(const char *cmd, int *out_fd);
int strada_child_read(int fd, char **buf, size_t *len, size_t *cap);
/* Inline fast paths — emitted by the codegen at every function entry/exit
 * and call site, so they must not be out-of-line calls (profiled at ~4.5%
 * of a call-heavy workload). The out-of-line versions above remain the
 * compat ABI for bootstrap-generated C and previously compiled .so
 * modules, and serve as the slow path (recursion limit / overflow). */
static inline void strada_stack_push_il(const char *func_name, const char *file_name) {
    int d = strada_call_depth;
    if (__builtin_expect(d >= STRADA_MAX_CALL_DEPTH
                         || (unsigned)d > (unsigned)(strada_recursion_limit - 1), 0)) {
        if (d >= STRADA_MAX_CALL_DEPTH
            && (strada_recursion_limit <= 0 || d + strada_call_overflow < strada_recursion_limit)) {
            strada_call_overflow++;
            return;
        }
        strada_stack_push(func_name, file_name);  /* limit exceeded */
        return;
    }
    strada_call_depth = d + 1;
    StradaStackFrame *f = &strada_call_stack[d + 1];
    f->func_name = func_name;
    f->file_name = file_name;
    f->line = 0;
#ifdef STRADA_CLEANUP_CHECK
    f->cs_mark = strada_cleanup_mark();
#endif
    if (__builtin_expect(strada_sig_pending_any != 0, 0)) strada_dispatch_signals();
}
static inline void strada_stack_pop_il(void) {
    if (__builtin_expect(strada_call_overflow > 0, 0)) { strada_call_overflow--; return; }
#ifdef STRADA_CLEANUP_CHECK
    if (strada_call_depth > 0) {
        int __csm = strada_cleanup_mark();
        if (__builtin_expect(__csm != strada_call_stack[strada_call_depth].cs_mark, 0))
            strada_cleanup_check_fail(strada_call_stack[strada_call_depth].func_name,
                                      strada_call_stack[strada_call_depth].cs_mark, __csm);
    }
#endif
    if (strada_call_depth > 0) strada_call_depth--;
}
/* Lightweight recursion-depth-only guard (mode 2: files without
 * try/throw/caller/stack_trace). Tracks depth in strada_call_overflow
 * without writing StradaStackFrame slots or hitting the 256-frame cap. */
static inline void strada_depth_push_il(const char *func_name, const char *file_name) {
    int o = strada_call_overflow;
    if (__builtin_expect((unsigned)o > (unsigned)(strada_recursion_limit - 1), 0)) {
        strada_depth_push(func_name, file_name);
        return;
    }
    strada_call_overflow = o + 1;
    if (__builtin_expect(strada_sig_pending_any != 0, 0)) strada_dispatch_signals();
}
static inline void strada_depth_pop_il(void) {
    strada_call_overflow--;
}
static inline int strada_current_depth_il(void) {
    return strada_call_depth + strada_call_overflow;
}
static inline void strada_stack_line_il(int line) {
    strada_call_stack[strada_call_depth].line = line;
}
#endif /* STRADA_TCC_COMPAT */
/* A C `return` inside a __C__ block (generated code defines `return` around
 * such a block): restore the pending-cleanup depth of function entry without
 * releasing anything, and leave the call frame, as the skipped epilogue
 * would. kind is the function's frame tracking: 1 frames, 2 depth only. */
static inline void strada_cblock_leave(int mark, int kind) {
    strada_cleanup_restore(mark);
    if (kind == 1) strada_stack_pop_il();
    else if (kind == 2) strada_depth_pop_il();
}
StradaValue* strada_caller_info(StradaValue *level);
void strada_print_stack_trace(FILE *out);
char* strada_capture_stack_trace(void);
void strada_set_recursion_limit(int limit);  /* Set max recursion depth (0 = disabled) */
int strada_get_recursion_limit(void);        /* Get current limit */

/* Dynamic return type (wantarray) support */
/* Context values: 0=scalar, 1=array, 2=hash, 4=nobody reads the value */
#ifdef STRADA_TCC_COMPAT
#define strada_call_context (*strada_call_context_ptr())
#else
#ifdef STRADA_NO_TLS
extern int strada_call_context;
#else
extern __thread int strada_call_context;
#endif
#endif
void strada_set_call_context(int ctx);
int *strada_call_context_ptr(void);
int strada_wantarray(void);
StradaValue *strada_wantarray_sv(void);
int strada_wantscalar(void);
int strada_wanthash(void);

/* UTF-8 namespace functions */
int strada_utf8_is_valid(const char *str, size_t len);
StradaValue* strada_utf8_is_utf8(StradaValue *sv);
StradaValue* strada_utf8_valid(StradaValue *sv);
StradaValue* strada_utf8_encode(StradaValue *sv);
StradaValue* strada_utf8_decode(StradaValue *sv);
StradaValue* strada_utf8_decode_slot(StradaValue **slot);
StradaValue* strada_utf8_downgrade(StradaValue *sv, int fail_ok);
StradaValue* strada_utf8_downgrade_slot(StradaValue **slot, int fail_ok);
StradaValue* strada_utf8_upgrade(StradaValue *sv);
StradaValue* strada_utf8_upgrade_slot(StradaValue **slot);
StradaValue* strada_utf8_unicode_to_native(StradaValue *sv);

/* Unicode normalization (UAX#15 — NFC / NFD / NFKC / NFKD). Backed
 * by the generated UCD tables in strada_norm_tables.h. */
StradaValue *strada_unicode_normalize(StradaValue *sv, int compose, int compat);
StradaValue *strada_utf8_nfc(StradaValue *sv);
StradaValue *strada_utf8_nfd(StradaValue *sv);
StradaValue *strada_utf8_nfkc(StradaValue *sv);
StradaValue *strada_utf8_nfkd(StradaValue *sv);
StradaValue *strada_utf8_normalize(StradaValue *sv, StradaValue *form);

/* Type introspection and casting */
const char* strada_typeof(StradaValue *sv);
int strada_is_int(StradaValue *sv);
int strada_is_num(StradaValue *sv);
int strada_is_str(StradaValue *sv);
int strada_is_array(StradaValue *sv);
int strada_is_hash(StradaValue *sv);
StradaValue* strada_int(StradaValue *sv);    /* Cast to int */
StradaValue* strada_num(StradaValue *sv);    /* Cast to num */
StradaValue* strada_str(StradaValue *sv);    /* Cast to str */
StradaValue* strada_bool(StradaValue *sv);   /* Convert to boolean */
int strada_scalar(StradaValue *sv);          /* Scalar context evaluation */

/* Reference system */
StradaValue* strada_ref_create(StradaValue *sv);      /* Create reference (shared ownership) */
StradaValue* strada_ref_create_take(StradaValue *sv); /* Create reference (take ownership) */
/* Fused blessed-object constructors. Codegen emits a call to one of these
 * for Pkg::new(k1, v1, k2, v2[, k3, v3]) when all has-attrs in the package
 * chain are set explicitly (no defaults to fill). Saves 4-5 function calls
 * per object construction by inlining the allocation + bless + small-hash
 * inserts. Keys must be statically-interned StradaString*; values are taken
 * with no incref. */
/* Directly-blessed HASH ctor — skips the REF wrapper for tight ctor+drop
 * loops where the result doesn't need a REF wrapper (the common case for
 * methods accessed via $obj->method that go through strada_deref_hash,
 * which handles both REF→HASH and direct HASH). Saves ~20-30ns per
 * object alloc on hot paths. \@blessed_hash still produces a REF→HASH
 * when the user explicitly takes a reference, so external semantics
 * are preserved. */
StradaValue* strada_new_blessed_1attr_hv_take(
        char *interned_pkg,
        StradaString *k1, StradaValue *v1);
StradaValue* strada_new_blessed_2attr_hv_take(
        char *interned_pkg,
        StradaString *k1, StradaValue *v1,
        StradaString *k2, StradaValue *v2);
StradaValue* strada_new_blessed_3attr_hv_take(
        char *interned_pkg,
        StradaString *k1, StradaValue *v1,
        StradaString *k2, StradaValue *v2,
        StradaString *k3, StradaValue *v3);

StradaValue* strada_new_blessed_2attr_take(
    char *interned_pkg,
    StradaString *k1, StradaValue *v1,
    StradaString *k2, StradaValue *v2);
StradaValue* strada_new_blessed_3attr_take(
    char *interned_pkg,
    StradaString *k1, StradaValue *v1,
    StradaString *k2, StradaValue *v2,
    StradaString *k3, StradaValue *v3);
void strada_overwrite_in_place(StradaValue *dst, StradaValue *src);
StradaValue* strada_ref_deref(StradaValue *ref);      /* Dereference */
int strada_is_ref(StradaValue *sv);                   /* Check if reference */
const char* strada_reftype(StradaValue *ref);         /* Get type of referent */
const char* strada_reftype_raw(StradaValue *ref);     /* reftype(): ignoring bless */
StradaValue* strada_ref_scalar(StradaValue **ptr);    /* Reference to scalar variable */
StradaValue* strada_ref_array(StradaArray **ptr);     /* Reference to array */
StradaValue* strada_ref_hash(StradaHash **ptr);       /* Reference to hash */

/* New Perl-style reference functions */
StradaValue* strada_new_ref(StradaValue *target, char ref_type);  /* \$var, \@arr, \%hash */
StradaValue* strada_new_ref_take(StradaValue *target, char ref_type);
StradaValue* strada_new_ref_to_ref(StradaValue *target, int take);   /* \[...]: ref() is "REF" */
StradaValue* strada_elem_ref_av(StradaValue *container, int64_t idx);   /* \$a[i]: aliases the element */
StradaValue* strada_elem_ref_hv(StradaValue *container, StradaValue *key); /* \$h{k}: aliases the element */  /* takes ownership — no incref */
StradaValue* strada_call_named_guarded(StradaValue *name_sv, StradaValue *arg_sv);  /* dlsym + try frame; [status, payload] */

/* Slot references — reference to a C local variable's storage (StradaValue**). */
StradaValue* strada_slot_ref_create(StradaValue **slot);
StradaValue* strada_deref(StradaValue *ref);          /* $$ref - deref scalar ref */
StradaValue* strada_deref_set(StradaValue *ref, StradaValue *new_value); /* deref_set($ref, $val) */
StradaValue* strada_deref_inc(StradaValue *ref, int64_t delta, int is_prefix); /* $$ref++ / --$$ref */
StradaValue* strada_deref_assign_container(StradaValue *ref, StradaValue *value, int sigil); /* %{$ref} = LIST, @{$ref} = LIST */
/* `@a = LIST` / `%h = LIST`: the variable's container is refilled when
 * something else holds it, replaced otherwise (strada_runtime.c). */
StradaValue *strada_container_assign_shared(StradaValue **slot, StradaValue *nv);
int strada_av_elem_is(StradaValue *arr_sv, int64_t idx, StradaValue *old);   /* compound assignment: is the element still the one read? */
int strada_hv_elem_is_sv(StradaValue *hv_sv, StradaValue *key, StradaValue *old);
int strada_hv_elem_is(StradaValue *hv_sv, const char *key, uint32_t len, StradaValue *old);
/* compound assignment whose right side runs code: the element's state
 * before it, and whether the update still has an element to go to */
uint64_t strada_av_elem_state(StradaValue *arr_sv, int64_t idx);
int strada_av_elem_keeps(StradaValue *arr_sv, int64_t idx, uint64_t st);
uint64_t strada_hv_elem_state_sv(StradaValue *hv_sv, StradaValue *key);
int strada_hv_elem_keeps_sv(StradaValue *hv_sv, StradaValue *key, uint64_t st);
uint64_t strada_hv_elem_state(StradaValue *hv_sv, const char *key, uint32_t len);
int strada_hv_elem_keeps(StradaValue *hv_sv, const char *key, uint32_t len, uint64_t st);
StradaValue *strada_global_assign_cont_cstr(const char *key, StradaValue *nv);
static inline __attribute__((always_inline)) StradaValue *strada_container_assign(StradaValue **slot, StradaValue *nv) {
    StradaValue *old = *slot;
    /* a new value something else holds (`%h = $x->{k}`) is copied first:
     * the variable must not become that container */
    if (nv && !STRADA_IS_TAGGED_INT(nv)) {
        StradaValue *nin = (nv->type == STRADA_REF && !(nv->flags & (STRADA_SVf_SLOT_REF | STRADA_SVf_CELL_REF))) ? nv->value.rv : NULL;
        if (__builtin_expect(nv->refcount > 1 || (nin && !STRADA_IS_TAGGED_INT(nin) && nin->refcount > 1), 0))
            return strada_container_assign_shared(slot, nv);
    }
    if (old && !STRADA_IS_TAGGED_INT(old)) {
        /* shared: the variable's value, or the array / hash behind it */
        StradaValue *in = (old->type == STRADA_REF && !(old->flags & (STRADA_SVf_SLOT_REF | STRADA_SVf_CELL_REF))) ? old->value.rv : NULL;
        if (__builtin_expect(old->refcount > 1 || old->meta != NULL || (in && !STRADA_IS_TAGGED_INT(in) && in->refcount > 1), 0))
            return strada_container_assign_shared(slot, nv);
    }
    *slot = nv;
    if (old) strada_decref(old);
    return nv;
}
/* $s->{k} / $s->[i] read from a string, a number or a reference to something
 * else is an error (undef reads as undef). C code that looks at values of
 * unknown kind (the runtime, the VM, the compiler front end) is compiled with
 * STRADA_LENIENT_READS and gets undef. */
void strada_read_denied(StradaValue *v, int want_array);
#ifdef STRADA_LENIENT_READS
#define STRADA_RD_HV(sv) ((void)0)
#else
#define STRADA_RD_HV(sv) strada_read_denied((sv), 0)
#endif
StradaHash* strada_deref_hash(StradaValue *ref);      /* For $ref->{key} */
StradaArray* strada_deref_array(StradaValue *ref);    /* For $ref->[index] */
/* Fast path for $ref->[i]: a plain (not slot, not tied) reference to an
 * array. Everything else goes to the out-of-line function, which keeps its
 * exported name (written `(strada_deref_array)(...)` to bypass the macro). */
static inline StradaArray* strada_deref_array_il(StradaValue *ref) {
    if (ref && !STRADA_IS_TAGGED_INT(ref) && ref->type == STRADA_REF
        && !(ref->flags & (STRADA_SVf_SLOT_REF | STRADA_SVf_CELL_REF))) {
        StradaValue *t = ref->value.rv;
        if (t && !STRADA_IS_TAGGED_INT(t) && t->type == STRADA_ARRAY
            && (!t->meta || !t->meta->is_tied)) {
            return t->value.av;
        }
    }
    return (strada_deref_array)(ref);
}
#define strada_deref_array(r) strada_deref_array_il(r)
#ifndef STRADA_LENIENT_READS
#define strada_deref_hash_rd(r) ({ StradaValue *__rd_v = (r); StradaHash *__rd_h = strada_deref_hash(__rd_v); if (__builtin_expect(__rd_h == NULL && __rd_v != NULL, 0)) strada_read_denied(__rd_v, 0); __rd_h; })
#else
#define strada_deref_hash_rd(r) strada_deref_hash(r)
#endif
/* The array of an element read ($s->[i]): a string or number is an error. */
static inline StradaArray* strada_deref_array_rd_il(StradaValue *ref) {
    StradaArray *av = strada_deref_array_il(ref);
#ifndef STRADA_LENIENT_READS
    if (__builtin_expect(av == NULL && ref != NULL, 0)) strada_read_denied(ref, 1);
#endif
    return av;
}
StradaValue* strada_deref_hash_value(StradaValue *ref);  /* deref_hash() builtin */
StradaValue* strada_deref_array_value(StradaValue *ref); /* deref_array() builtin */
StradaValue* strada_anon_hash_lists(int count, ...);   /* { k => f() } when a call gave a list: (key, value) values */
StradaValue* strada_anon_hash_from_list(StradaValue *list);
StradaValue* strada_anon_hash(int count, ...);        /* { key => val, ... } */
StradaValue* strada_anon_array(int count, ...);       /* [ elem, ... ] */
StradaValue* strada_anon_array_take(int count, uint32_t take_mask, ...);
StradaValue* strada_anon_array_owned(int count, ...);
StradaValue* strada_array_from_ref(StradaValue *ref); /* Copy array from ref */
StradaValue* strada_hash_from_ref(StradaValue *ref);  /* Copy hash from ref */
StradaValue* strada_hash_from_flat_array(StradaValue *arr); /* Convert flat array [k,v,k,v,...] to hash */
StradaValue *strada_generic_new(const char *pkg, StradaValue *args); /* ctor-less Pkg::new(LIST); consumes args */
StradaValue* strada_hash_to_flat_array(StradaValue *hash); /* Convert hash to flat array [k,v,k,v,...] */

/* OOP - Blessed references (like Perl's bless) */
typedef StradaValue* (*StradaMethod)(StradaValue *self, StradaValue *args);
StradaValue* strada_bless(StradaValue *ref, const char *package); /* Bless ref into package, returns ref */
StradaValue* strada_bless_cached(StradaValue *ref, char *interned_pkg_name);
StradaValue* strada_blessed(StradaValue *ref);                  /* Get package name or undef */
void strada_set_package(const char *package);                   /* Set current package context */
const char* strada_current_package(void);                       /* Get current package */
void strada_inherit(const char *child, const char *parent);     /* Set up inheritance (2 args) */
void strada_inherit_from(const char *parent);                   /* Inherit from parent (1 arg, uses current package) */
void strada_method_register(const char *package, const char *name, StradaMethod func);
void strada_modifier_register(const char *package, const char *method, int type, StradaMethod func);
void strada_oop_clear_modifiers(const char *package);
void strada_oop_reset_package(const char *package);
StradaValue* strada_method_call(StradaValue *obj, const char *method, StradaValue *args);
StradaValue* strada_method_call_ph(StradaValue *obj, const char *method, StradaValue *args, unsigned int method_hash);
/* Per-call-site monomorphic inline cache for method dispatch. Codegen emits
 * one `static StradaCallSite` per literal-name call site; the common case
 * (same receiver class as last time, no before/after/around modifiers on
 * the method) dispatches with two compares and an indirect call. Entries
 * are validated by a generation stamp bumped on method/inherit/modifier
 * registration, so they never serve stale resolutions. Zero-initialized
 * statics start stale (gen 0 never matches). */
typedef struct StradaCallSite {
    const char *pkg;   /* blessed-package pointer last dispatched (identity) */
    StradaMethod fn;
    uint32_t gen;      /* generation stamp; 0 = never filled */
    int8_t has_mod;    /* 1 = method has modifiers in its MRO (skip fast path) */
} StradaCallSite;
extern uint32_t strada_mc_cache_gen;
/* Per-site cache for a literal-class isa test (typed catch): the last
 * blessed-package pointer seen and its answer, valid while
 * strada_mc_cache_gen is unchanged (inherit() bumps it). */
typedef struct StradaIsaSite {
    const char *pkg;
    uint32_t gen;
    int result;
} StradaIsaSite;
int strada_isa(StradaValue *obj, const char *package);
static inline int strada_isa_cs(StradaValue *obj, const char *package, StradaIsaSite *site) {
    const char *bp = (obj && !STRADA_IS_TAGGED_INT(obj) && obj->meta) ? obj->meta->blessed_package : NULL;
    if (bp && !strada_threading_active) {
        if (site->pkg == bp && site->gen == strada_mc_cache_gen) return site->result;
        int r = strada_isa(obj, package);
        site->pkg = bp; site->gen = strada_mc_cache_gen; site->result = r;
        return r;
    }
    return strada_isa(obj, package);
}
/* Release of a function parameter's entry reference at return. While other
 * references remain this is a plain decrement, as STRADA_CL_UNPIN does for a
 * called closure: the entry incref and this release cancel out, so the value
 * is not offered to the cycle collector as a candidate root on every call
 * (a recursive tree walk buffered every node it visited). */
static inline void strada_param_release(StradaValue *v) {
    if (!v || STRADA_IS_TAGGED_INT(v)) return;
    if (!strada_threading_active && v->refcount > 1 && !STRADA_SV_IS_NONRC(v)) {
        v->refcount--;
        return;
    }
    strada_decref(v);
}
/* strada_hold (see the runtime) inline: the single-threaded push. */
#if !(defined(STRADA_TCC_COMPAT) || defined(__TINYC__) || defined(STRADA_TCC_MODE))
static inline StradaValue *strada_hold_il(StradaValue *sv) {
    if (!sv || STRADA_IS_TAGGED_INT(sv) || STRADA_SV_IS_NONRC(sv)) return sv;
    if (__builtin_expect(strada_threading_active || strada_tmps_sp >= strada_tmps_cap, 0)) return strada_hold(sv);
    sv->refcount++;
    (strada_tmps_heap ? strada_tmps_heap : strada_tmps_inline)[strada_tmps_sp++] =
        (StradaValue *)((uintptr_t)sv | (uintptr_t)1);
    return sv;
}
#endif
StradaValue* strada_method_call_cs(StradaValue *obj, const char *method, StradaValue *args, unsigned int method_hash, StradaCallSite *cs);
STRADA_HOT_INLINE StradaValue* strada_method_call_cs0_il(StradaValue *obj, const char *method,
                                                         unsigned int method_hash, StradaCallSite *cs) {
    if (__builtin_expect(!strada_threading_active && cs && obj != NULL && !STRADA_IS_TAGGED_INT(obj), 1)) {
        const char *bp = obj->meta ? obj->meta->blessed_package : NULL;
        if (__builtin_expect(bp != NULL && cs->gen == strada_mc_cache_gen
                             && cs->pkg == bp && cs->has_mod == 0, 1)) {
            return cs->fn(obj, NULL);
        }
    }
    return strada_method_call_cs(obj, method, NULL, method_hash, cs);
}
STRADA_HOT_INLINE StradaValue* strada_method_call_cs_il(StradaValue *obj, const char *method,
                                                        StradaValue *args, unsigned int method_hash,
                                                        StradaCallSite *cs) {
    if (__builtin_expect(!strada_threading_active && cs && obj != NULL && !STRADA_IS_TAGGED_INT(obj), 1)) {
        const char *bp = obj->meta ? obj->meta->blessed_package : NULL;
        if (__builtin_expect(bp != NULL && cs->gen == strada_mc_cache_gen
                             && cs->pkg == bp && cs->has_mod == 0, 1)) {
            if (args) strada_cleanup_push(args);
            StradaValue *result = cs->fn(obj, args);
            if (args) { strada_cleanup_pop(); strada_decref(args); }
            return result;
        }
    }
    return strada_method_call_cs(obj, method, args, method_hash, cs);
}
const char* strada_method_lookup_package(const char *package, const char *method);
const char* strada_get_parent_package(const char *package);     /* Get parent package */
int strada_isa(StradaValue *obj, const char *package);          /* Check inheritance */
/* Private methods and dynamic dispatch: a `private func` may be called by a
 * name held in a variable, and is seen by can(), only from its own package
 * or one related to it by inheritance (either way). strada_private_any is 0
 * until a class registers a private method. */
extern int strada_private_any;
void strada_method_mark_private(const char *package, const char *name);
void strada_private_check(StradaValue *obj, const char *method, const char *caller, StradaValue *args);
#define STRADA_PRIVATE_GUARD(OBJ, NAME, CALLER, ARGS) \
    do { if (__builtin_expect(strada_private_any, 0)) strada_private_check((OBJ), (NAME), (CALLER), (ARGS)); } while (0)
int strada_can_from(StradaValue *obj, const char *method, const char *caller);
StradaValue *strada_method_call_can(StradaValue *obj, const char *method, StradaValue *args, const char *caller);   /* $obj->can(NAME) */
int strada_can(StradaValue *obj, const char *method);           /* Check method exists */
void strada_oop_init(void);  /* Initialize OOP system */

/* SUPER:: and DESTROY support */
StradaValue* strada_super_call(StradaValue *obj, const char *from_package,
                               const char *method, StradaValue *args);
void strada_call_destroy(StradaValue *obj);  /* Call DESTROY method */
void strada_set_method_package(const char *pkg);  /* Set current method's package */
const char* strada_get_method_package(void);      /* Get current method's package */

/* Operator overloading */
void strada_overload_register(const char *package, const char *op, StradaMethod func);
void strada_overload_register_method(const char *package, const char *op, const char *method_name);
StradaValue* strada_overload_binary(StradaValue *left, StradaValue *right, const char *op);
StradaValue* strada_overload_unary(StradaValue *operand, const char *op);
StradaValue* strada_overload_stringify(StradaValue *val);
StradaValue *strada_negate(StradaValue *sv);  /* unary minus (Perl semantics, non-consuming) */

/* Variadic function support */
StradaValue* strada_pack_args(int count, ...);        /* Pack args into array */
StradaValue* strada_pack_args_spread(uint64_t mask, int count, ...);  /* same, noting which args Perl would spread */
StradaValue* strada_args_spread(StradaValue *args);   /* a new pack with those args spread, or NULL if ARGS has none */
#define STRADA_ARGS_HAVE_SPREAD(a) ((a) && !STRADA_IS_TAGGED_INT(a) && ((a)->flags & STRADA_SVf_SPREAD_ARGS))
void strada_args_mark_spread(StradaValue *args, uint64_t mask);
/* Perl's return rules (see "what a call to a user function yields" in
 * strada_runtime.c). */
StradaValue* strada_method_call_cs_sp(StradaValue *obj, const char *method, StradaValue *args, unsigned int method_hash, StradaCallSite *cs);
StradaValue* strada_empty_ret(void);
StradaValue* strada_ret_list(StradaValue *v, int comma);
StradaValue* strada_ret_hash(StradaValue *v);
StradaValue* strada_ret_array(StradaValue *v, int comma);
StradaValue* strada_ret_list_tail(StradaValue *v, StradaValue *tail);
StradaValue* strada_ret_scalar_slow(StradaValue *v);
StradaValue* strada_ucall_item_slow(StradaValue *v);
StradaValue* strada_ucall_scalar_slow(StradaValue *v);
StradaValue* strada_ucall_array(StradaValue *v);
StradaValue* strada_ucall_foreach(StradaValue *v);
StradaValue* strada_ucall_snap(StradaValue *v);
StradaValue* strada_ucall_hash(StradaValue *v);
StradaValue* strada_pack_args_cand(uint64_t cand, uint64_t mask, int count, ...);
void strada_args_mark_dyn(StradaValue *args, uint64_t cand, uint64_t mask);
void strada_method_mark_list(StradaMethod func);   /* this method wrapper takes a list (variadic / @_ form) */
StradaValue* strada_method_call_spread(StradaValue *obj, const char *method, StradaValue *args);
/* $obj->$code(ARGS): the code is called with the object in front of ARGS */
#define STRADA_IS_CODE(V) ((V) && !STRADA_IS_TAGGED_INT(V) && (V)->type == STRADA_CLOSURE)
StradaValue* strada_code_method_call(StradaValue *code, StradaValue *obj, StradaValue *args);
StradaValue* strada_super_call_spread(StradaValue *obj, const char *from_package, const char *method, StradaValue *args);  /* flag an argument pack built by hand (SUPER::m) */
StradaValue* strada_pack_args_take(int count, uint32_t take_mask, ...);

/* Memory management */
void strada_free(StradaValue *sv);  /* Explicitly free (decref) a value */
StradaValue* strada_release(StradaValue *ref);  /* Free via ref and set to undef */
StradaValue* strada_undef(StradaValue *sv);  /* Set to undef and return it */
int strada_refcount(StradaValue *sv);  /* Get reference count */

/* Weak references */
void strada_weaken(StradaValue **ref_ptr);   /* Make a reference weak */
void strada_weaken_hv_entry(StradaHash *hv, const char *key);  /* Weaken a hash entry value */
void strada_weaken_hv_entry_sv(StradaHash *hv, StradaValue *key_sv);  /* binary-safe key */
void strada_array_weaken_elem(StradaValue *arr_sv, int64_t idx);  /* Weaken an array element */
int strada_isweak(StradaValue *ref);
StradaValue *strada_strong_copy_take(StradaValue *sv);  /* weak ref copy -> strong ref; consumes */        /* Check if reference is weak */
extern int weak_registry_has_entries;       /* nonzero once any weak reference exists */
void strada_weak_registry_init(void);       /* Initialize weak reference registry */
void strada_weak_registry_remove_target(StradaValue *target);  /* Notify weak refs when target dies */
void strada_weak_registry_unregister(StradaValue *ref);        /* Remove a weak ref from registry */

/* FFI - Foreign Function Interface */
typedef void* (*StradaCFunc)(void*, void*, void*, void*, void*);

/* C struct support */
StradaValue* strada_cstruct_new(const char *struct_name, size_t size);
void* strada_cstruct_ptr(StradaValue *sv);
void strada_cstruct_set_field(StradaValue *sv, const char *field, size_t offset, void *value, size_t size);
void* strada_cstruct_get_field(StradaValue *sv, const char *field, size_t offset, size_t size);

/* C pointer support */
StradaValue* strada_cpointer_new(void *ptr);
void* strada_cpointer_get(StradaValue *sv);

/* Closure support (uses triple pointers for capture-by-reference) */
StradaValue* strada_closure_new(void *func, int params, int captures, StradaValue ***cap_array);
StradaValue* strada_closure_new_shared(void *func, int params, int captures, StradaValue ***cap_array, unsigned char *is_static);
StradaValue* strada_funcref_new(void *func, int params, int is_variadic, int is_void, int fixed_params);
StradaValue* strada_closure_call(StradaValue *closure, int argc, ...);
#ifdef HAVE_PCRE2
/* matching through PCRE2's machine code (strada_runtime.c) */
#define STRADA_RX_JIT_USES 16
#define STRADA_RX_JIT_MADE UINT32_MAX        /* in `uses`: asked for already */
extern uint32_t strada_rx_jit_uses;          /* core::regex_jit_after(N) */
void strada_rx_jit_make(pcre2_code *re);
int strada_rx_match(pcre2_code *re, const unsigned char *str, size_t len, size_t off, uint32_t opts, pcre2_match_data *md);
static inline void strada_rx_used(pcre2_code *re, uint32_t *uses) {
    if (*uses != STRADA_RX_JIT_MADE && ++*uses >= strada_rx_jit_uses) {
        *uses = STRADA_RX_JIT_MADE;
        strada_rx_jit_make(re);
    }
}
pcre2_code *strada_pcre2_compile_perl(const char *pattern, size_t pat_len, uint32_t options,
                                      int *errcode, PCRE2_SIZE *erroffset);
#endif
void strada_register_end_block(void (*fn)(void), int is_library);
/* function attributes of units loaded next to other objects (see the
 * definitions in strada_runtime.c) */
void strada_attr_defer(void (*fn)(void));
void strada_attr_run_pending(void);
StradaValue* strada_closure_call0(StradaValue *closure);
StradaValue* strada_closure_call1(StradaValue *closure, StradaValue *a0);
StradaValue* strada_closure_call2(StradaValue *closure, StradaValue *a0, StradaValue *a1);
StradaValue* strada_closure_call3(StradaValue *closure, StradaValue *a0, StradaValue *a1, StradaValue *a2);
StradaValue* strada_closure_call4(StradaValue *closure, StradaValue *a0, StradaValue *a1, StradaValue *a2, StradaValue *a3);
/* Inline fast path of strada_closure_call0..4: a plain closure whose
 * parameter count matches is called directly (no call into the runtime);
 * anything else goes to the out-of-line function, which keeps its exported
 * name (written `(strada_closure_callN)(...)` to bypass the macro). */
#define STRADA_CL_FAST_IL(c, n) \
    ((c) && !STRADA_IS_TAGGED_INT(c) && (c)->type == STRADA_CLOSURE && (c)->value.ptr \
     && ((StradaClosure *)(c)->value.ptr)->param_count == (n) \
     && !((StradaClosure *)(c)->value.ptr)->is_variadic \
     && !((StradaClosure *)(c)->value.ptr)->is_func_ref \
     && !((StradaClosure *)(c)->value.ptr)->is_void \
     && ((StradaClosure *)(c)->value.ptr)->func_ptr)
#define STRADA_CL_ARG_IL(a) ((a) ? (a) : strada_undef_static())
static inline StradaValue* strada_closure_call0_il(StradaValue *c) {
    if (STRADA_CL_FAST_IL(c, 0)) {
        StradaClosure *cl = (StradaClosure *)c->value.ptr;
        return ((StradaValue *(*)(StradaValue ***))cl->func_ptr)(cl->captures);
    }
    return (strada_closure_call0)(c);
}
static inline StradaValue* strada_closure_call1_il(StradaValue *c, StradaValue *a0) {
    if (STRADA_CL_FAST_IL(c, 1)) {
        StradaClosure *cl = (StradaClosure *)c->value.ptr;
        return ((StradaValue *(*)(StradaValue ***, StradaValue *))cl->func_ptr)(cl->captures, STRADA_CL_ARG_IL(a0));
    }
    return (strada_closure_call1)(c, a0);
}
static inline StradaValue* strada_closure_call2_il(StradaValue *c, StradaValue *a0, StradaValue *a1) {
    if (STRADA_CL_FAST_IL(c, 2)) {
        StradaClosure *cl = (StradaClosure *)c->value.ptr;
        return ((StradaValue *(*)(StradaValue ***, StradaValue *, StradaValue *))cl->func_ptr)(
            cl->captures, STRADA_CL_ARG_IL(a0), STRADA_CL_ARG_IL(a1));
    }
    return (strada_closure_call2)(c, a0, a1);
}
#define strada_closure_call0(c) strada_closure_call0_il(c)
#define strada_closure_call1(c, a0) strada_closure_call1_il(c, a0)
#define strada_closure_call2(c, a0, a1) strada_closure_call2_il(c, a0, a1)
/* The same, holding a reference to the closure for the duration of the call. */
StradaValue* strada_closure_call0_pin(StradaValue *closure);
StradaValue* strada_closure_call1_pin(StradaValue *closure, StradaValue *a0);
StradaValue* strada_closure_call2_pin(StradaValue *closure, StradaValue *a0, StradaValue *a1);
StradaValue* strada_closure_call3_pin(StradaValue *closure, StradaValue *a0, StradaValue *a1, StradaValue *a2);
StradaValue* strada_closure_call4_pin(StradaValue *closure, StradaValue *a0, StradaValue *a1, StradaValue *a2, StradaValue *a3);
StradaValue* strada_closure_call_array(StradaValue *closure, StradaValue *args_sv);
StradaValue* strada_closure_call_lists(StradaValue *closure, StradaValue *args_sv, uint64_t mask, uint64_t cand);
void strada_method_arity(StradaMethod func, int min, int max);
StradaValue* strada_closure_set_variadic(StradaValue *closure, int fixed_params);
StradaValue* strada_foreach_list_take(StradaValue *v);
StradaValue* strada_reverse_list1(StradaValue *sv);
StradaValue* strada_destruct_src_take(StradaValue *sv);
StradaValue* strada_ret_list_rev(StradaValue *v);
StradaValue* strada_ret_list_first(StradaValue *v);   /* return unpack(...): the first value to a scalar */
StradaValue* strada_ret_list_rep(StradaValue *v, int64_t times, StradaValue *last, int rev);
StradaValue* strada_ret_list_tail_rev(StradaValue *v, StradaValue *tail);
StradaValue* strada_ret_list_tail_last(StradaValue *v, StradaValue *tail);
StradaValue* strada_int_fit(StradaValue *v, StradaValue *kind);
/* An owned temporary about to be converted (CodeGenBuiltins guard_push /
 * guard_rel). What the test looks at does not change while it is held. */
static inline int strada_guard_wanted(StradaValue *v) {
    return v && !STRADA_IS_TAGGED_INT(v) && (v->type > STRADA_STR || v->meta != NULL);
}
static inline void strada_guard_il(StradaValue *v) { if (__builtin_expect(strada_guard_wanted(v), 0)) strada_cleanup_push(v); }
static inline void strada_unguard_il(StradaValue *v) {
    if (__builtin_expect(strada_guard_wanted(v), 0)) strada_cleanup_pop_decref(v);
    else strada_decref(v);
}
extern int strada_any_destroy;   /* some class has a DESTROY method */
StradaValue* strada_tmp_keep_slow(StradaValue *v);
/* The result of a call that no variable takes: an object lives until the
 * statement ends (the hold is dropped by its strada_tmps_free), as in Perl.
 * Nothing to do for plain values, or while no class has a DESTROY. */
static inline StradaValue *strada_tmp_keep(StradaValue *v) {
    if (!strada_any_destroy || !v || STRADA_IS_TAGGED_INT(v)) return v;
    return strada_tmp_keep_slow(v);
}
StradaValue* strada_reverse_scalar(StradaValue *sv);
StradaValue* strada_reverse_scalar1(StradaValue *sv);
StradaValue* strada_list_last_take(StradaValue *list);
StradaValue* strada_list_result_take_slow(StradaValue *lr);
StradaValue* strada_list_result_take1(StradaValue *lr);
char* strada_to_str_take(StradaValue *sv);   /* strada_to_str, then release sv (bootstrap-generated code) */
/* An `int` parameter's value as an integer (borrowed in, borrowed out):
 * tagged / plain heap ints as is, anything else converted once at entry. */
StradaValue* strada_int_param_coerce_slow(StradaValue *p);
static inline StradaValue* strada_int_param_coerce(StradaValue *p) {
    if (STRADA_IS_TAGGED_INT(p)) return p;
    return strada_int_param_coerce_slow(p);
}
StradaValue*** strada_closure_get_captures(StradaValue *closure);
typedef StradaValue* (*StradaCustomClosureCallFn)(void *ctx, int argc, StradaValue **argv);
typedef void (*StradaCustomClosureFreeFn)(void *ctx);
StradaValue* strada_custom_closure_new(StradaCustomClosureCallFn call_fn, StradaCustomClosureFreeFn free_fn, void *ctx);
void* strada_custom_closure_get_ctx(StradaValue *closure, StradaCustomClosureCallFn expected_call_fn);

/* Closure prototype string accessors (Perl-compat).
 *   - set: copies the C string into the closure (owns the copy).
 *   - get: borrowed pointer to the closure's prototype; NULL if none.
 * Used by perla codegen for `sub (PROTO) { ... }` and by
 * Scalar::Util / prototype(\\&anon) introspection. */
void strada_closure_set_prototype(StradaValue *closure, const char *proto);
const char *strada_closure_get_prototype(StradaValue *closure);

/* Refcounted closure capture cells.
 *
 * Two closures created in the same scope that capture the same lexical share
 * one heap cell — both closures' captures[i] pointers reference the same
 * malloc'd slot so writes are visible across them. Without refcounting, each
 * closure tries to free the cell at teardown → double-free.
 *
 * Layout: the cell is a small header (refcount + slot). Code holds a pointer
 * to &header.slot; arithmetic recovers the header. Initial refcount is 1; the
 * SECOND, THIRD, ... closure sharing the cell calls strada_cell_incref. */
#define STRADA_CELL_SV_FROM_SLOT(slot) ((StradaValue *)((char *)(slot) - offsetof(StradaValue, value.rv)))

StradaValue **strada_cell_alloc(void);
void strada_cell_incref(StradaValue **slot);
int strada_cell_decref(StradaValue **slot);
void strada_cell_release(StradaValue **slot);
StradaValue* strada_cell_ref_create(StradaValue **cell_slot);

/* Enhanced FFI */
StradaValue* strada_c_call(const char *func_name, StradaValue **args, int arg_count);
void* strada_dlopen(const char *library);
void* strada_dlsym(void *handle, const char *symbol);
void strada_dlclose(void *handle);

/* Dynamic loading - StradaValue wrappers */
StradaValue* strada_dl_open(StradaValue *library);
StradaValue* strada_dl_sym(StradaValue *handle, StradaValue *symbol);
StradaValue* strada_dl_close(StradaValue *handle);
StradaValue* strada_dl_error(void);
StradaValue* strada_dl_call_int(StradaValue *func_ptr, StradaValue *args);
StradaValue* strada_dl_call_num(StradaValue *func_ptr, StradaValue *args);
StradaValue* strada_dl_call_str(StradaValue *func_ptr, StradaValue *arg);
StradaValue* strada_dl_call_void(StradaValue *func_ptr, StradaValue *args);
StradaValue* strada_dl_call_int_sv(StradaValue *func_ptr, StradaValue *args);
StradaValue* strada_dl_call_str_sv(StradaValue *func_ptr, StradaValue *args);
StradaValue* strada_dl_call_void_sv(StradaValue *func_ptr, StradaValue *args);
StradaValue* strada_dl_call_sv(StradaValue *func_ptr, StradaValue *args);

/* Raw dlopen/dlsym for import_lib compile-time metadata extraction */
StradaValue* strada_dl_open_raw(StradaValue *path);
StradaValue* strada_dl_sym_raw(StradaValue *handle_sv, StradaValue *symbol);
StradaValue* strada_dl_close_raw(StradaValue *handle_sv);
StradaValue* strada_dl_call_export_info(StradaValue *fn_ptr_sv);
StradaValue* strada_deep_stack(StradaValue *on);  /* room for deep expressions (compiler-callable) */
StradaValue* strada_regex_error(StradaValue *pattern, StradaValue *flags);  /* "" or why the pattern does not compile (compiler-callable) */
StradaValue* strada_file_mtime_ns(StradaValue *path_val);  /* mtime in ns, -1 if missing (compiler-callable) */
StradaValue* strada_read_meta_section(StradaValue *path_sv);  /* read .strada_meta from an ELF .o/.so, no dlopen */
StradaValue* strada_dl_call_version(StradaValue *fn_ptr_sv);

/* import_lib guarded devirtualization (metadata fingerprint + fallback) */
int64_t strada_export_meta_hash_cstr(const char *s);
const char* strada_blessed_name_cstr(StradaValue *sv);

/* Pointer access for FFI */
StradaValue* strada_int_ptr(StradaValue *ref);       /* Get pointer to int variable */
StradaValue* strada_num_ptr(StradaValue *ref);       /* Get pointer to num variable */
StradaValue* strada_str_ptr(StradaValue *ref);       /* Get pointer to string data */
StradaValue* strada_ptr_deref_int(StradaValue *ptr); /* Read int from pointer */
StradaValue* strada_ptr_deref_num(StradaValue *ptr); /* Read num from pointer */
StradaValue* strada_ptr_deref_str(StradaValue *ptr); /* Read string from pointer */
StradaValue* strada_ptr_set_int(StradaValue *ptr, StradaValue *val);  /* Write int to pointer */
StradaValue* strada_ptr_set_num(StradaValue *ptr, StradaValue *val);  /* Write num to pointer */

/* C type conversions */
int8_t strada_to_int8(StradaValue *sv);
int16_t strada_to_int16(StradaValue *sv);
int32_t strada_to_int32(StradaValue *sv);
uint8_t strada_to_uint8(StradaValue *sv);
uint16_t strada_to_uint16(StradaValue *sv);
uint32_t strada_to_uint32(StradaValue *sv);
uint64_t strada_to_uint64(StradaValue *sv);
int strada_sv_is_uint(StradaValue *sv);  /* non-negative integer in (INT64_MAX, UINT64_MAX] (UV-flagged int or UV-range string) */
float strada_to_float(StradaValue *sv);
void* strada_to_pointer(StradaValue *sv);

/* Create from C types */
StradaValue* strada_from_int8(int8_t val);
StradaValue* strada_from_int16(int16_t val);
StradaValue* strada_from_int32(int32_t val);
StradaValue* strada_from_uint8(uint8_t val);
StradaValue* strada_from_uint16(uint16_t val);
StradaValue* strada_from_uint32(uint32_t val);
StradaValue* strada_from_uint64(uint64_t val);
StradaValue* strada_from_float(float val);
StradaValue* strada_from_pointer(void *ptr);

/* Regex functions */
StradaValue* strada_regex_compile(const char *pattern, const char *flags);
/* qr/PATTERN/FLAGS: a string "(?^FLAGS:PATTERN)" blessed into Regexp; the
 * pattern is compiled when the object is made. strada_qr_text builds the
 * text (malloc'd) or gives NULL and a message in err. */
StradaValue* strada_qr_new(StradaValue *pattern, StradaValue *flags);
char *strada_qr_text(const char *pat, size_t pat_len, const char *flags, int utf8,
                     size_t *out_len, char *err, size_t errsz);
int strada_regex_match(const char *str, const char *pattern);
int strada_regex_match_with_capture(const char *str, const char *pattern, const char *flags);
/* the same for a pattern held in a value: a qr// object uses its own compiled pattern */
int strada_regex_match_with_capture_psv(const char *str, StradaValue *pat_sv, const char *pattern);

/* Tell the regex matchers the subject's byte length up front. Without this
 * they fall back to strlen(str), which silently truncates strings containing
 * NUL bytes. Set BEFORE the regex_match_* call, CLEAR after (or before the
 * next call with a different subject). Thread-local. */
void strada_regex_set_subject_len(size_t n);
void strada_regex_set_subject_utf8(int is_utf8);
void strada_regex_clear_subject_len(void);
void strada_regex_set_subject_for_sv(StradaValue *sv);

StradaValue* strada_captures(void);
StradaValue* strada_capture_var(int n);
StradaValue* strada_last_paren_match(void);
StradaValue* strada_prematch(void);
StradaValue* strada_postmatch(void);
/* @- and @+ — match start/end offset arrays (index 0 = whole match,
 * index N = N-th capture group). Borrowed references; caller increfs. */
StradaValue* strada_match_starts(void);
StradaValue* strada_match_ends(void);
int perl_looks_like_number_c(const char *s);
/* List-context match: returns an array.
 * Match with capture groups → array of capture strings ($1, $2, ...).
 * Match without capture groups → array containing just integer 1.
 * No match → empty array. */
StradaValue* strada_regex_match_list(const char *str, const char *pattern, const char *flags);
StradaValue* strada_regex_match_all(const char *str, const char *pattern);
char* strada_regex_replace(const char *str, const char *pattern, const char *replacement, const char *flags);
char* strada_regex_replace_all(const char *str, const char *pattern, const char *replacement, const char *flags);
int strada_regex_replace_capture(const char *str, const char *pattern, const char *replacement, const char *flags, int global, char **result_out);
int strada_regex_replace_capture_len(const char *str, size_t subject_length, int is_utf8, const char *pattern, const char *replacement, const char *flags, int global, char **result_out, size_t *out_len);
int strada_regex_replace_capture_len2(const char *str, size_t subject_length, int is_utf8, const char *pattern, size_t pat_len, const char *replacement, size_t repl_len, const char *flags, int global, char **result_out, size_t *out_len);
StradaValue* strada_regex_replace_sv(StradaValue *str_sv, StradaValue *pat_sv, StradaValue *repl_sv, const char *flags, int global);
StradaArray* strada_string_split(const char *str, const char *delim);
StradaArray* strada_string_split_n(const char *str, const char *delim, size_t delim_len);
StradaArray* strada_regex_split(const char *str, const char *pattern);
StradaArray* strada_regex_split_limit(const char *str, const char *pattern, int limit);
StradaArray* strada_regex_capture(const char *str, const char *pattern);
StradaValue* strada_named_captures(void);
StradaValue* strada_regex_find_all(const char *str, const char *pattern, const char *flags, int global);
StradaValue *strada_regex_list(const char *str, const char *pattern, const char *flags, int global); /* match in list context */
void strada_set_captures_sv(StradaValue *match);
StradaValue* strada_regex_build_result(const char *src, StradaValue *matches, StradaValue *replacements);

/* Socket functions */
StradaValue* strada_socket_create(void);
int strada_socket_connect(StradaValue *sock, const char *host, int port);
int strada_socket_bind(StradaValue *sock, int port);
int strada_socket_listen(StradaValue *sock, int backlog);
StradaValue* strada_socket_accept(StradaValue *sock);
int strada_socket_send(StradaValue *sock, const char *data);
int strada_socket_send_sv(StradaValue *sock, StradaValue *data);  /* Binary-safe version */
StradaValue* strada_socket_recv(StradaValue *sock, int max_len);
StradaValue* strada_socket_close(StradaValue *sock);
StradaValue* strada_socket_flush(StradaValue *sock);  /* Flush write buffer */
StradaValue* strada_socket_server(int port);
StradaValue* strada_socket_server_backlog(int port, int backlog);
StradaValue* strada_socket_server_host(const char *host, int port, int backlog);
StradaValue* strada_socket_client(const char *host, int port);
StradaValue* strada_socket_client_sv(StradaValue *host, int port);
int strada_cloexec_fd(int fd);      /* mark fd > 2 close-on-exec; returns fd */
StradaValue *strada_split_pat_sv(StradaValue *pat);   /* split() separator: NUL bytes kept as \\x00 */
/* A 64-bit count for a C `int` parameter: clamped, not cut. (int)4294967297
 * was 1: a channel of capacity 1, a pool of one worker. */
static inline int strada_clamp_int(int64_t v) {
    return v > 2147483647 ? 2147483647 : (v < -2147483647 - 1 ? -2147483647 - 1 : (int)v);
}
void strada_cloexec_fp(FILE *fp);
StradaValue* strada_socket_server_host_sv(StradaValue *host, int port, int backlog);
int strada_udp_sendto_hsv(StradaValue *sock, StradaValue *data, StradaValue *host, int port);
StradaValue* strada_unix_server(StradaValue *path, StradaValue *backlog); /* AF_UNIX listen */
StradaValue* strada_unix_client(StradaValue *path);                      /* AF_UNIX connect */
StradaValue* strada_initgroups(StradaValue *user, StradaValue *gid);
StradaValue* strada_setgroups(StradaValue *gids);
StradaValue* strada_environ(void);
StradaValue* strada_uname(void);
StradaValue* strada_nproc(void);
StradaValue* strada_refaddr(StradaValue *sv);
StradaValue* strada_pass_captures(void);
StradaValue* strada_socketpair(void);
StradaValue* strada_mkfifo(StradaValue *path, StradaValue *mode);
StradaValue* strada_rewinddir(StradaValue *dh);
StradaValue* strada_getservbyname(StradaValue *name, StradaValue *proto);
StradaValue* strada_crc32(StradaValue *sv);
StradaValue* strada_pf_enc(StradaValue *v);       /* Parallel::Fork's encoding; undef: not done */
StradaValue* strada_pf_dec(StradaValue *bytes);
StradaValue* strada_pf_dec_plain(StradaValue *bytes);
StradaValue* strada_uuid(void);
StradaValue* strada_socket_select(StradaValue *sockets, int timeout_ms);
int strada_socket_fd(StradaValue *sock);
StradaValue* strada_select_fds(StradaValue *fds, int timeout_ms);
int strada_socket_set_nonblocking(StradaValue *sock, int nonblock);

/* UDP socket functions */
StradaValue* strada_udp_socket(void);
int strada_udp_bind(StradaValue *sock, int port);
StradaValue* strada_udp_server(int port);
StradaValue* strada_udp_recvfrom(StradaValue *sock, int max_len);
int strada_udp_sendto(StradaValue *sock, const char *data, int data_len, const char *host, int port);
int strada_udp_sendto_sv(StradaValue *sock, StradaValue *data, const char *host, int port);

/* Memory management */
void strada_free_value(StradaValue *sv);
void strada_free_array(StradaArray *av);
void strada_free_hash(StradaHash *hv);

/* Additional utility functions */
StradaValue* strada_clone(StradaValue *sv);            /* Deep copy */
StradaValue* strada_abs(StradaValue *sv);              /* Absolute value */
StradaValue* strada_sqrt(StradaValue *sv);             /* Square root */
StradaValue* strada_rand(void);                        /* Random 0-1 */
StradaValue* strada_time(void);                        /* Current timestamp */
StradaValue* strada_localtime(StradaValue *timestamp); /* Local time hash */
StradaValue* strada_gmtime(StradaValue *timestamp);    /* UTC time hash */
StradaValue* strada_mktime(StradaValue *time_hash);    /* Hash to timestamp */
StradaValue* strada_strftime(StradaValue *format, StradaValue *time_hash); /* Format time */
StradaValue* strada_ctime(StradaValue *timestamp);     /* Timestamp to string */
StradaValue* strada_sleep(StradaValue *seconds);       /* Sleep seconds */
StradaValue* strada_usleep(StradaValue *usecs);        /* Sleep microseconds */

/* High-resolution time functions */
StradaValue* strada_gettimeofday(void);                /* Get time with usec precision */
StradaValue* strada_hires_time(void);                  /* Get time as float seconds */
StradaValue* strada_tv_interval(StradaValue *start, StradaValue *end); /* Time interval */
StradaValue* strada_nanosleep_ns(StradaValue *nanosecs); /* Sleep nanoseconds */
StradaValue* strada_clock_gettime(StradaValue *clock_id); /* Get clock time */
StradaValue* strada_clock_getres(StradaValue *clock_id);  /* Get clock resolution */

/* CStruct helper functions */
void strada_cstruct_set_int(StradaValue *sv, const char *field, size_t offset, int64_t value);
int64_t strada_cstruct_get_int(StradaValue *sv, const char *field, size_t offset);

/* String helper functions */
char* strada_reverse(const char *str);
char* strada_repeat(const char *str, int count);
char* strada_replace_all(const char *str, const char *find, const char *replace);
char* strada_replace_first(const char *str, const char *find, const char *replace);
void strada_subst_sv(StradaValue **target_ptr, const char *find, const char *replace, int global);
int64_t strada_subst_sv_cnt(StradaValue **target_ptr, const char *find, const char *replace, int global);

/* Additional CStruct helper functions */
void strada_cstruct_set_int(StradaValue *sv, const char *field, size_t offset, int64_t value);
int64_t strada_cstruct_get_int(StradaValue *sv, const char *field, size_t offset);
char* strada_replace_all(const char *str, const char *find, const char *replace);
char* strada_chomp(const char *str);
char* strada_chop(const char *str);
StradaValue* strada_sv_replace_first(StradaValue *sv, const char *find, const char *replace);
void strada_substr_assign(StradaValue **sv_ptr, int64_t offset, int64_t length, const char *replacement);
int strada_substr_span(int64_t L, int64_t off, int64_t len, int64_t *start, int64_t *count);
void strada_substr_assign_sv(StradaValue **sv_ptr, int64_t offset, int64_t length, StradaValue *repl);
int strada_regex_match_global(const char *str, const char *pattern, const char *flags, size_t *pos);
/* A match that ran into PCRE2's step limit throws. C code that must not be
 * jumped out of turns that into a note: defer_limit(1), match, was_hit(),
 * defer_limit(0). */
int strada_regex_is_limit(int rc);
void strada_regex_limit_text(const char *pattern, size_t plen, char *out, size_t cap);
void strada_regex_defer_limit(int on);
int strada_regex_limit_was_hit(void);
StradaValue* strada_sv_replace_all(StradaValue *sv, const char *find, const char *replace);
StradaValue* strada_concat_cstr_sv(const char *prefix, size_t prefix_len, StradaValue *b);
StradaValue* strada_concat_sv_cstr(StradaValue *a, const char *suffix, size_t suffix_len);
/* Multi-part concat (codegen-emitted for `.` chains / string interpolation).
 * Varargs groups of (int kind, payload): 0 = ASCII literal (const char*,
 * size_t), 2 = non-ASCII literal (same), 1 = StradaValue*. */
StradaValue* strada_concat_multi(int nparts, ...);
void strada_cstruct_set_string(StradaValue *sv, const char *field, size_t offset, const char *value);
void strada_cstruct_set_double(StradaValue *sv, const char *field, size_t offset, double value);
char* strada_cstruct_get_string(StradaValue *sv, const char *field, size_t offset);
double strada_cstruct_get_double(StradaValue *sv, const char *field, size_t offset);
char* strada_cstruct_get_string(StradaValue *sv, const char *field, size_t offset);
double strada_cstruct_get_double(StradaValue *sv, const char *field, size_t offset);

/* C string helpers for extern functions */
char* strada_cstr_concat(const char *a, const char *b);  /* Concatenate two C strings, returns malloc'd string */
char* strada_int_to_cstr(int64_t n);                     /* Convert int to C string, returns malloc'd string */
char* strada_num_to_cstr(double n);                      /* Convert double to C string, returns malloc'd string */

/* Process control functions */
StradaValue* strada_sleep(StradaValue *seconds);
StradaValue* strada_usleep(StradaValue *microseconds);
StradaValue* strada_fork(void);
StradaValue* strada_wait(void);
StradaValue* strada_waitpid(StradaValue *pid, StradaValue *options);
StradaValue* strada_getpid(void);
StradaValue* strada_getppid(void);
StradaValue* strada_exit_status(StradaValue *status);

/* POSIX functions */
StradaValue* strada_getenv(StradaValue *name);
StradaValue* strada_setenv(StradaValue *name, StradaValue *value);
StradaValue* strada_unsetenv(StradaValue *name);
StradaValue* strada_getcwd(void);
StradaValue* strada_chdir(StradaValue *path);
StradaValue* strada_chroot(StradaValue *path);
StradaValue* strada_mkdir(StradaValue *path, StradaValue *mode);
StradaValue* strada_rmdir(StradaValue *path);
StradaValue* strada_unlink(StradaValue *path);
StradaValue* strada_link(StradaValue *oldpath, StradaValue *newpath);
StradaValue* strada_symlink(StradaValue *target, StradaValue *linkpath);
StradaValue* strada_readlink(StradaValue *path);
StradaValue* strada_rename(StradaValue *oldpath, StradaValue *newpath);
StradaValue* strada_chmod(StradaValue *path, StradaValue *mode);
StradaValue* strada_access(StradaValue *path, StradaValue *mode);
StradaValue* strada_umask(StradaValue *mask);
StradaValue* strada_getuid(void);
StradaValue* strada_geteuid(void);
StradaValue* strada_getgid(void);
StradaValue* strada_getegid(void);
StradaValue* strada_kill(StradaValue *pid, StradaValue *sig);
StradaValue* strada_alarm(StradaValue *seconds);
StradaValue* strada_signal(StradaValue *sig_name, StradaValue *handler);
void strada_dispatch_signals(void);
int strada_has_pending_signals(void);
StradaValue* strada_stat(StradaValue *path);
StradaValue* strada_lstat(StradaValue *path);
StradaValue* strada_isatty(StradaValue *fd);
StradaValue* strada_strerror(StradaValue *errnum);
StradaValue* strada_errno(void);

/* Pipe and IPC functions */
StradaValue* strada_pipe(void);
StradaValue* strada_dup2(StradaValue *oldfd, StradaValue *newfd);
StradaValue* strada_close_fd(StradaValue *fd);
StradaValue* strada_exec(StradaValue *cmd);
StradaValue* strada_exec_argv(StradaValue *program, StradaValue *args);
StradaValue* strada_system(StradaValue *cmd);
StradaValue* strada_system_argv(StradaValue *program, StradaValue *args);
StradaValue* strada_read_fd(StradaValue *fd, StradaValue *size);
StradaValue* strada_open_fd(StradaValue *filename, StradaValue *mode);
StradaValue* strada_open_fd_mode(StradaValue *filename, StradaValue *mode, StradaValue *perm);
StradaValue* strada_write_fd(StradaValue *fd, StradaValue *data);
StradaValue* strada_read_all_fd(StradaValue *fd);
StradaValue* strada_fdopen_read(StradaValue *fd);
StradaValue* strada_fdopen_write(StradaValue *fd);
StradaValue* strada_fsync(StradaValue *fd);
StradaValue* strada_fdatasync(StradaValue *fd);

/* Process name functions */
StradaValue* strada_setprocname(StradaValue *name);
StradaValue* strada_getprocname(void);
StradaValue* strada_program_name(void);  /* $0 */
void strada_init_proctitle(int argc, char **argv);
StradaValue* strada_setproctitle(StradaValue *title);
StradaValue* strada_getproctitle(void);

/* Directory functions */
StradaValue* strada_readdir(StradaValue *path);
StradaValue* strada_readdir_full(StradaValue *path);
StradaValue* strada_is_dir(StradaValue *path);
StradaValue* strada_is_file(StradaValue *path);
StradaValue* strada_file_is_text(StradaValue *path);
StradaValue* strada_file_is_binary(StradaValue *path);
StradaValue* strada_is_readable(StradaValue *path);
StradaValue* strada_is_writable(StradaValue *path);
StradaValue* strada_is_executable(StradaValue *path);
StradaValue* strada_is_zero_size(StradaValue *path);
StradaValue* strada_is_symlink(StradaValue *path);
StradaValue* strada_file_size(StradaValue *path);

/* Math functions */
StradaValue* strada_sin(StradaValue *x);
StradaValue* strada_cos(StradaValue *x);
StradaValue* strada_tan(StradaValue *x);
StradaValue* strada_asin(StradaValue *x);
StradaValue* strada_acos(StradaValue *x);
StradaValue* strada_atan(StradaValue *x);
StradaValue* strada_atan2(StradaValue *y, StradaValue *x);
StradaValue* strada_log(StradaValue *x);
StradaValue* strada_log10(StradaValue *x);
StradaValue* strada_exp(StradaValue *x);
StradaValue* strada_pow(StradaValue *base, StradaValue *exponent);
StradaValue* strada_floor(StradaValue *x);
StradaValue* strada_ceil(StradaValue *x);
StradaValue* strada_round(StradaValue *x);
StradaValue* strada_fabs(StradaValue *x);
StradaValue* strada_fmod(StradaValue *x, StradaValue *y);
StradaValue* strada_sinh(StradaValue *x);
StradaValue* strada_cosh(StradaValue *x);
StradaValue* strada_tanh(StradaValue *x);

/* File seek functions */
StradaValue* strada_seek(StradaValue *fh, StradaValue *offset, StradaValue *whence);
StradaValue* strada_tell(StradaValue *fh);
StradaValue* strada_rewind(StradaValue *fh);
StradaValue* strada_eof(StradaValue *fh);
StradaValue* strada_flush(StradaValue *fh);
StradaValue* strada_autoflush(StradaValue *fh, StradaValue *flag);

/* DNS/Hostname functions */
StradaValue* strada_gethostbyname(StradaValue *hostname);
StradaValue* strada_gethostbyname_all(StradaValue *hostname);
StradaValue* strada_gethostname(void);
StradaValue* strada_getaddrinfo_first(StradaValue *hostname, StradaValue *service);

/* Path functions */
StradaValue* strada_realpath(StradaValue *path);
/* Alias used by the FROZEN bootstrap compiler's generated C: it predates the
 * sys::realpath -> strada_realpath codegen mapping and emits sys_realpath()
 * calls directly. Declared here so that code compiles without an implicit
 * (int-returning, pointer-truncating) declaration. */
StradaValue* sys_realpath(StradaValue *path);
/* Same bootstrap-alias story for core::mkdir (used by the import_object
 * probe-result cache in Parser.strada). */
StradaValue* sys_mkdir(StradaValue *path, StradaValue *mode);
StradaValue* strada_dirname(StradaValue *path);
StradaValue* strada_basename(StradaValue *path);
StradaValue* strada_glob(StradaValue *pattern);
StradaValue* strada_fnmatch(StradaValue *pattern, StradaValue *string);
StradaValue* strada_file_ext(StradaValue *path);
StradaValue* strada_path_join(StradaValue *parts);

/* ============================================================ */
/* NEW LIBC FUNCTIONS                                           */
/* ============================================================ */

/* Additional File I/O */
StradaValue* strada_fgetc(StradaValue *fh);
StradaValue* strada_fputc(StradaValue *ch, StradaValue *fh);
StradaValue* strada_fgets(StradaValue *fh, StradaValue *size);
StradaValue* strada_fputs(StradaValue *str, StradaValue *fh);
StradaValue* strada_ferror(StradaValue *fh);
StradaValue* strada_fileno(StradaValue *fh);
StradaValue* strada_clearerr(StradaValue *fh);

/* Temporary files */
StradaValue* strada_tmpfile(void);
StradaValue* strada_mkstemp(StradaValue *template);
StradaValue* strada_mkdtemp(StradaValue *template);

/* Command execution (popen) */
StradaValue* strada_popen(StradaValue *cmd, StradaValue *mode);
StradaValue* strada_pclose(StradaValue *fh);
StradaValue* strada_qx(StradaValue *cmd);  /* Backtick/qx - run command and capture output */
extern int strada_last_qx_status;  /* wait status from most recent strada_qx (pclose return) */

/* Aliases for bootstrap compiler compatibility (sys::foo -> sys_foo) */
StradaValue* sys_system(StradaValue *cmd);
StradaValue* sys_qx(StradaValue *cmd);
StradaValue* sys_unlink(StradaValue *path);
StradaValue* sys_rename(StradaValue *oldpath, StradaValue *newpath);

/* Additional file system */
StradaValue* strada_truncate(StradaValue *path, StradaValue *length);
StradaValue* strada_ftruncate(StradaValue *fd, StradaValue *length);
StradaValue* strada_chown(StradaValue *path, StradaValue *uid, StradaValue *gid);
StradaValue* strada_lchown(StradaValue *path, StradaValue *uid, StradaValue *gid);
StradaValue* strada_fchmod(StradaValue *fd, StradaValue *mode);
StradaValue* strada_fchown(StradaValue *fd, StradaValue *uid, StradaValue *gid);
StradaValue* strada_utime(StradaValue *path, StradaValue *atime, StradaValue *mtime);
StradaValue* strada_utimes(StradaValue *path, StradaValue *atime, StradaValue *mtime);

/* Session/process group control */
StradaValue* strada_setsid(void);
StradaValue* strada_getsid(StradaValue *pid);
StradaValue* strada_setpgid(StradaValue *pid, StradaValue *pgid);
StradaValue* strada_getpgid(StradaValue *pid);
StradaValue* strada_getpgrp(void);
StradaValue* strada_setpgrp(void);

/* User/group ID control */
StradaValue* strada_setuid(StradaValue *uid);
StradaValue* strada_setgid(StradaValue *gid);
StradaValue* strada_seteuid(StradaValue *uid);
StradaValue* strada_setegid(StradaValue *gid);
StradaValue* strada_setreuid(StradaValue *ruid, StradaValue *euid);
StradaValue* strada_setregid(StradaValue *rgid, StradaValue *egid);

/* Additional socket operations */
StradaValue* strada_setsockopt(StradaValue *sock, StradaValue *level, StradaValue *optname, StradaValue *optval);
StradaValue* strada_getsockopt(StradaValue *sock, StradaValue *level, StradaValue *optname);
StradaValue* strada_shutdown(StradaValue *sock, StradaValue *how);
StradaValue* strada_getpeername(StradaValue *sock);
StradaValue* strada_getsockname(StradaValue *sock);
StradaValue* strada_inet_pton(StradaValue *af, StradaValue *src);
StradaValue* strada_inet_ntop(StradaValue *af, StradaValue *src);
StradaValue* strada_inet_addr(StradaValue *cp);
StradaValue* strada_inet_ntoa(StradaValue *in);
StradaValue* strada_htons(StradaValue *hostshort);
StradaValue* strada_htonl(StradaValue *hostlong);
StradaValue* strada_ntohs(StradaValue *netshort);
StradaValue* strada_ntohl(StradaValue *netlong);
StradaValue* strada_poll(StradaValue *fds, StradaValue *timeout);

/* Random */
StradaValue* strada_srand(StradaValue *seed);
StradaValue* strada_srandom(StradaValue *seed);
StradaValue* strada_libc_rand(void);
StradaValue* strada_libc_random(void);
StradaValue* strada_random_bytes(StradaValue *num_bytes);
StradaValue* strada_random_bytes_hex(StradaValue *num_bytes);

/* Advanced signals */
StradaValue* strada_sigprocmask(StradaValue *how, StradaValue *set);
StradaValue* strada_raise(StradaValue *sig);
StradaValue* strada_killpg(StradaValue *pgrp, StradaValue *sig);
StradaValue* strada_pause(void);

/* User/Group database */
StradaValue* strada_getpwnam(StradaValue *name);
StradaValue* strada_getpwuid(StradaValue *uid);
StradaValue* strada_getgrnam(StradaValue *name);
StradaValue* strada_getgrgid(StradaValue *gid);
StradaValue* strada_getlogin(void);
StradaValue* strada_getgroups(void);

/* Resource/Priority */
StradaValue* strada_nice(StradaValue *inc);
StradaValue* strada_getpriority(StradaValue *which, StradaValue *who);
StradaValue* strada_setpriority(StradaValue *which, StradaValue *who, StradaValue *prio);
StradaValue* strada_getrusage(StradaValue *who);
StradaValue* strada_getrlimit(StradaValue *resource);
StradaValue* strada_setrlimit(StradaValue *resource, StradaValue *rlim);

/* Additional time functions */
StradaValue* strada_difftime(StradaValue *t1, StradaValue *t0);
StradaValue* strada_clock(void);
StradaValue* strada_times(void);

/* Additional memory functions */
StradaValue* strada_calloc(StradaValue *nmemb, StradaValue *size);
StradaValue* strada_realloc(StradaValue *ptr, StradaValue *size);
StradaValue* strada_mmap(StradaValue *addr, StradaValue *length, StradaValue *prot, StradaValue *flags, StradaValue *fd, StradaValue *offset);
StradaValue* strada_munmap(StradaValue *addr, StradaValue *length);
StradaValue* strada_mlock(StradaValue *addr, StradaValue *len);
StradaValue* strada_munlock(StradaValue *addr, StradaValue *len);

/* String conversion */
StradaValue* strada_strtol(StradaValue *str, StradaValue *base);
StradaValue* strada_strtod(StradaValue *str);
StradaValue* strada_atoi(StradaValue *str);
StradaValue* strada_atof(StradaValue *str);

/* Terminal/TTY */
StradaValue* strada_ttyname(StradaValue *fd);
StradaValue* strada_tcgetattr(StradaValue *fd);
StradaValue* strada_tcsetattr(StradaValue *fd, StradaValue *when, StradaValue *attrs);
StradaValue* strada_cfgetospeed(StradaValue *termios);
StradaValue* strada_cfsetospeed(StradaValue *termios, StradaValue *speed);
StradaValue* strada_cfgetispeed(StradaValue *termios);
StradaValue* strada_cfsetispeed(StradaValue *termios, StradaValue *speed);
StradaValue* strada_serial_open(const char *device, int baud, const char *config);
StradaValue* strada_tcflush(StradaValue *fd, StradaValue *queue);
StradaValue* strada_tcdrain(StradaValue *fd);

/* High-level terminal mode */
StradaValue* strada_term_enable_raw(void);
StradaValue* strada_term_disable_raw(void);
StradaValue* strada_term_rows(void);
StradaValue* strada_term_cols(void);
StradaValue* strada_read_byte(StradaValue *fd);

/* Directory iteration */
StradaValue* strada_opendir(StradaValue *path);
StradaValue* strada_readdir_next(StradaValue *dh);
StradaValue* strada_closedir(StradaValue *dh);

/* Advanced file operations */
StradaValue* strada_fcntl(StradaValue *fd, StradaValue *cmd, StradaValue *arg);
StradaValue* strada_flock(StradaValue *fd, StradaValue *operation);
StradaValue* strada_quotemeta(StradaValue *str);
StradaValue* strada_ioctl(StradaValue *fd, StradaValue *request, StradaValue *arg);
StradaValue* strada_statvfs(StradaValue *path);
StradaValue* strada_fstatvfs(StradaValue *fd);
StradaValue* strada_dup(StradaValue *oldfd);

/* Additional math functions */
StradaValue* strada_hypot(StradaValue *x, StradaValue *y);
StradaValue* strada_cbrt(StradaValue *x);
StradaValue* strada_isnan(StradaValue *x);
StradaValue* strada_isinf(StradaValue *x);
StradaValue* strada_isfinite(StradaValue *x);
StradaValue* strada_fmax(StradaValue *x, StradaValue *y);
StradaValue* strada_fmin(StradaValue *x, StradaValue *y);
StradaValue* strada_copysign(StradaValue *x, StradaValue *y);
StradaValue* strada_remainder(StradaValue *x, StradaValue *y);
StradaValue* strada_trunc(StradaValue *x);
StradaValue* strada_ldexp(StradaValue *x, StradaValue *exp);
StradaValue* strada_frexp(StradaValue *x);
StradaValue* strada_modf(StradaValue *x);
StradaValue* strada_scalbn(StradaValue *x, StradaValue *n);

/* Thread functions */
StradaValue* strada_thread_create(StradaValue *closure);
StradaValue* strada_thread_join(StradaValue *thread_val);
StradaValue* strada_thread_detach(StradaValue *thread_val);
StradaValue* strada_thread_self(void);

/* Mutex functions */
StradaValue* strada_mutex_new(void);
StradaValue* strada_mutex_lock(StradaValue *mutex);
StradaValue* strada_mutex_trylock(StradaValue *mutex);
StradaValue* strada_mutex_unlock(StradaValue *mutex);
StradaValue* strada_mutex_destroy(StradaValue *mutex);

/* Condition variable functions */
StradaValue* strada_cond_new(void);
StradaValue* strada_cond_wait(StradaValue *cond, StradaValue *mutex);
StradaValue* strada_cond_signal(StradaValue *cond);
StradaValue* strada_cond_broadcast(StradaValue *cond);
StradaValue* strada_cond_destroy(StradaValue *cond);

/* ============================================================
 * C Interop Helper Functions (c:: namespace)
 * For explicit memory management with extern "C" functions
 * ============================================================ */
StradaValue* strada_c_str_to_ptr(StradaValue *sv);           /* c::str_to_ptr - Strada string to C char* (allocs) */
StradaValue* strada_c_ptr_to_str(StradaValue *ptr_sv);       /* c::ptr_to_str - C char* to Strada string (copies) */
StradaValue* strada_c_ptr_to_str_n(StradaValue *ptr_sv, StradaValue *len_sv); /* c::ptr_to_str_n - with length */
StradaValue* strada_c_free(StradaValue *ptr_sv);             /* c::free - Free C-allocated memory */
StradaValue* strada_c_alloc(StradaValue *size_sv);           /* c::alloc - Allocate memory (malloc) */
/* c::callback — libffi trampoline minting a C function pointer (returned as
 * an int address) that invokes a Strada closure. Signature strings:
 * ret = void/int/int32/num/ptr; args = comma list of int/int32/num/ptr/str.
 * Dies at runtime when built without libffi. */
StradaValue* strada_ffi_callback_new(StradaValue *closure, StradaValue *ret_sv, StradaValue *args_sv);
StradaValue* strada_ffi_callback_free(StradaValue *cb_sv);
StradaValue* strada_c_realloc(StradaValue *ptr_sv, StradaValue *size_sv); /* c::realloc */
StradaValue* strada_c_null(void);                            /* c::null - Return NULL pointer */
StradaValue* strada_c_is_null(StradaValue *ptr_sv);          /* c::is_null - Check if NULL */
StradaValue* strada_c_ptr_add(StradaValue *ptr_sv, StradaValue *offset_sv); /* c::ptr_add - Pointer arithmetic */

/* c:: memory read functions */
StradaValue* strada_c_read_int8(StradaValue *ptr_sv);
StradaValue* strada_c_read_int16(StradaValue *ptr_sv);
StradaValue* strada_c_read_int32(StradaValue *ptr_sv);
StradaValue* strada_c_read_int64(StradaValue *ptr_sv);
StradaValue* strada_c_read_ptr(StradaValue *ptr_sv);
StradaValue* strada_c_read_float(StradaValue *ptr_sv);
StradaValue* strada_c_read_double(StradaValue *ptr_sv);

/* c:: memory write functions */
StradaValue* strada_c_write_int8(StradaValue *ptr_sv, StradaValue *val_sv);
StradaValue* strada_c_write_int16(StradaValue *ptr_sv, StradaValue *val_sv);
StradaValue* strada_c_write_int32(StradaValue *ptr_sv, StradaValue *val_sv);
StradaValue* strada_c_write_int64(StradaValue *ptr_sv, StradaValue *val_sv);
StradaValue* strada_c_write_ptr(StradaValue *ptr_sv, StradaValue *val_sv);
StradaValue* strada_c_write_float(StradaValue *ptr_sv, StradaValue *val_sv);
StradaValue* strada_c_write_double(StradaValue *ptr_sv, StradaValue *val_sv);

/* c:: size introspection */
StradaValue* strada_c_sizeof_int(void);
StradaValue* strada_c_sizeof_long(void);
StradaValue* strada_c_sizeof_ptr(void);
StradaValue* strada_c_sizeof_size_t(void);

/* c:: memory operations */
StradaValue* strada_c_memcpy(StradaValue *dest_sv, StradaValue *src_sv, StradaValue *n_sv);
StradaValue* strada_c_memset(StradaValue *dest_sv, StradaValue *c_sv, StradaValue *n_sv);

/* ============================================================
 * Profiling - Function timing and call counts
 * ============================================================ */
void strada_profile_init(void);
void strada_profile_enter(const char *func_name);
void strada_profile_exit(const char *func_name);
void strada_profile_report(void);

/* ============================================================
 * Full Profiling - Line-level timing (NYTProf-style)
 * ============================================================ */
void strada_full_profile_init(const char *output_file);
int strada_full_profile_register_file(const char *filename);
void strada_full_profile_line(int file_id, int line_no);
void strada_full_profile_enter(const char *func_name);
void strada_full_profile_exit(const char *func_name);
void strada_full_profile_start(const char *output_file);
void strada_full_profile_stop(void);
void strada_full_profile_write(void);

/* ============================================================
 * Global Variable Registry - Shared across all modules
 * ============================================================ */
void strada_global_set(StradaValue *name, StradaValue *val);
void strada_global_set_cstr(const char *name, StradaValue *val);

/* Shifts as in Perl: a negative count shifts the other way, 64 or more
 * leaves nothing (the sign, for a signed shift to the right). */
int64_t strada_shift_slow(int64_t l, int64_t r, int kind);   /* 0 <<, 1 >> unsigned, 2 >> signed, 3 << signed */
static inline int64_t strada_shl64(int64_t l, int64_t r) {
    return __builtin_expect((uint64_t)r < 64, 1) ? (int64_t)((uint64_t)l << (int)r) : strada_shift_slow(l, r, 0);
}
static inline int64_t strada_shl64s(int64_t l, int64_t r) {
    return __builtin_expect((uint64_t)r < 64, 1) ? (int64_t)((uint64_t)l << (int)r) : strada_shift_slow(l, r, 3);
}
static inline int64_t strada_shr64u(int64_t l, int64_t r) {
    return __builtin_expect((uint64_t)r < 64, 1) ? (int64_t)((uint64_t)l >> (int)r) : strada_shift_slow(l, r, 1);
}
static inline int64_t strada_shr64s(int64_t l, int64_t r) {
    return __builtin_expect((uint64_t)r < 64, 1) ? l >> (int)r : strada_shift_slow(l, r, 2);
}
/* scalar(keys(%h)): the count; like keys, it restarts each */
int64_t strada_keys_count(StradaValue *sv);
/* `our int $x` / `our num $x`: the value converted to the type (val is
 * consumed), and the store of it */
StradaValue* strada_int_value_take(StradaValue *val);
StradaValue* strada_num_value_take(StradaValue *val);
void strada_global_set_int_cstr(const char *name, StradaValue *val);
void strada_global_set_num_cstr(const char *name, StradaValue *val);
StradaValue* strada_global_get(StradaValue *name);
StradaValue* strada_global_get_cstr(const char *name);
StradaValue* strada_global_ref_create(const char *name);
void strada_global_weaken_cstr(const char *name);
int strada_global_exists(StradaValue *name);
void strada_global_delete(StradaValue *name);
StradaValue* strada_global_keys(void);

/* ============================================================
 * Memory Profiler - Track allocations by type
 * ============================================================ */
void strada_memprof_enable(void);
void strada_memprof_disable(void);
void strada_memprof_report(void);
void strada_memprof_reset(void);

/* ============================================================
 * String Repetition (x operator)
 * ============================================================ */
StradaValue* strada_string_repeat(StradaValue *sv, int64_t count);
StradaValue* strada_list_repeat(StradaValue *src, int64_t count);
/* @{$h{k}} as the target of push / unshift / splice: created when undef,
 * "Not an ARRAY reference" for anything else that is not one */
StradaValue* strada_autoviv_target(StradaValue *sv, const char *key);
StradaValue* strada_autoviv_target_sv(StradaValue *sv, StradaValue *key_sv);
StradaValue* strada_autoviv_elem_target(StradaValue *arr_sv, int64_t idx);

/* ============================================================
 * Array splice
 * ============================================================ */
StradaValue* strada_array_splice_sv(StradaValue *arr_sv, int64_t offset, int64_t length, StradaValue *repl_sv);

/* ============================================================
 * Hash each() iterator
 * ============================================================ */
StradaValue* strada_hash_each(StradaHash *hv);
void strada_hash_reset_iter(StradaHash *hv);

/* ============================================================
 * select() - Default output filehandle
 * ============================================================ */
StradaValue* strada_select(StradaValue *fh);
StradaValue* strada_select_get(void);

/* ============================================================
 * Transliteration (tr///)
 * ============================================================ */
StradaValue* strada_tr(StradaValue *sv, const char *search, const char *replace, const char *flags);
StradaValue* strada_tr_slot(StradaValue **slot, const char *search, const char *replace, const char *flags);
StradaValue* strada_tr_global(const char *key, const char *search, const char *replace, const char *flags);

/* ============================================================
 * local() - Dynamic scoping for our variables
 * ============================================================ */
#define STRADA_LOCAL_STACK_MAX 256
typedef struct {
    char *name;           /* For our-variable saves (global registry key) */
    StradaValue *saved_value;
    StradaValue *hash_ref; /* For hash element saves (NULL = our-variable save) */
    char *hash_key;        /* Hash key for element saves */
    size_t hash_key_len;   /* Byte length of hash_key (binary-safe) */
    StradaValue **slot;    /* For C-variable saves (`local $_`): NULL otherwise */
    int64_t arr_len;       /* array element saves: the array's length then, plus 1; else 0 */
    int64_t arr_idx;       /* `$_` saves: with home, the element $_ stood for (strada_topic_home) */
    StradaValue *home;
    uint32_t home_gen;
} StradaLocalSave;

void strada_local_save(const char *name);
void strada_local_save_slot(StradaValue **slot);
/* $_ (per thread / green task). STRADA_TOPIC is what generated code uses. */
StradaValue **strada_topic_slot(void);
/* $_ stands for element idx of the array arr (idx -1: for what the reference
 * arr refers to); strada_topic_put stores $_ there. */
void strada_topic_home(StradaValue *arr, int64_t idx);
void strada_topic_put(void);
#if defined(__TINYC__) || defined(STRADA_NO_TLS)
#define STRADA_TOPIC (*strada_topic_slot())
#else
extern __thread StradaValue *strada_topic_tls;
#define STRADA_TOPIC strada_topic_tls
#endif
typedef struct { StradaValue *arr; int64_t idx; uint32_t gen; } StradaTopicHome;
/* The same for a loop over the array av (the value arr), once per element. */
#if defined(__TINYC__) || defined(STRADA_NO_TLS)
#define strada_topic_home_av(arr, av, idx) strada_topic_home(arr, idx)
#else
extern __thread StradaTopicHome strada_topic_home_tls;
static inline void strada_topic_home_av(StradaValue *arr, StradaArray *av, int64_t idx) {
    StradaTopicHome *h = &strada_topic_home_tls;
    if (__builtin_expect(h->arr && av && h->arr->value.av == av, 1)) { h->idx = idx; h->gen = av->move_gen; }
    else strada_topic_home(arr, idx);
}
#endif
void strada_local_save_hash_elem(StradaValue *hash, const char *key);
void strada_local_save_hash_elem_sv(StradaValue *hash, StradaValue *key_sv);
int64_t strada_local_save_array_elem(StradaValue *arr, int64_t idx);
void strada_local_restore(void);
void strada_local_restore_n(int n);
int strada_local_depth_get(void);
void strada_local_restore_to(int depth);

/* ============================================================
 * tie/untie/tied - Tied variable support
 * ============================================================ */
/* Wrapper functions with __builtin_expect for zero overhead on untied vars */
static inline StradaValue* strada_hv_fetch(StradaValue *sv, const char *key);
static inline StradaValue* strada_hv_fetch_owned(StradaValue *sv, const char *key);
static inline void strada_hv_store(StradaValue *sv, const char *key, StradaValue *val);
static inline int strada_hv_exists(StradaValue *sv, const char *key);
static inline void strada_hv_delete(StradaValue *sv, const char *key);

/* Tied dispatch functions */
StradaValue* strada_tied_hash_fetch(StradaValue *sv, const char *key);
StradaValue* strada_tied_hash_fetch_len(StradaValue *sv, const char *key, uint32_t key_len);
void strada_tied_hash_store(StradaValue *sv, const char *key, StradaValue *val);
void strada_tied_hash_store_len(StradaValue *sv, const char *key, uint32_t key_len, StradaValue *val);
int strada_tied_hash_exists(StradaValue *sv, const char *key);
int strada_tied_hash_exists_len(StradaValue *sv, const char *key, uint32_t key_len);
void strada_tied_hash_delete(StradaValue *sv, const char *key);
void strada_tied_hash_delete_len(StradaValue *sv, const char *key, uint32_t key_len);
StradaValue* strada_tied_hash_fetch_sv(StradaValue *sv, StradaValue *key);
void strada_tied_hash_store_sv(StradaValue *sv, StradaValue *key, StradaValue *val);
int strada_tied_hash_exists_sv(StradaValue *sv, StradaValue *key);
void strada_tied_hash_delete_sv(StradaValue *sv, StradaValue *key);
StradaValue* strada_tied_hash_delete_take_sv(StradaValue *sv, StradaValue *key);
StradaValue* strada_tied_hash_firstkey(StradaValue *sv);
StradaValue* strada_tied_hash_nextkey(StradaValue *sv, const char *lastkey);
StradaValue* strada_tied_hash_nextkey_sv(StradaValue *sv, StradaValue *lastkey);
void strada_tied_hash_clear(StradaValue *sv);
StradaValue* strada_tied_hash_scalar(StradaValue *sv);
StradaValue* strada_tied_scalar_fetch(StradaValue *sv);
StradaValue* strada_tied_scalar_cache_take(StradaValue *sv, StradaValue *fetched);
StradaValue* strada_copy_scalar(StradaValue *sv);
#ifdef STRADA_TCC_COMPAT
#define strada_copy_scalar_il strada_copy_scalar
#else
STRADA_HOT_INLINE StradaValue* strada_copy_scalar_il(StradaValue *sv) {
    if (!sv || STRADA_IS_TAGGED_INT(sv)) return sv;
    if (__builtin_expect(sv->meta != NULL, 0)) return strada_copy_scalar(sv);
    strada_incref(sv);
    return sv;
}
#endif
int strada_tied_scalar_store(StradaValue *sv, StradaValue *val);
StradaValue* strada_tied_scalar_assign(StradaValue *sv, StradaValue *val);
StradaValue* strada_tied_scalar_compound(StradaValue *sv, StradaValue *rhs, int op, int want_result);

/* Tied-array dispatch — invokes TIEARRAY methods on the tied object.
 * Each helper no-ops or returns undef/0 on non-tied SVs. */
StradaValue* strada_tied_array_fetch(StradaValue *sv, int64_t idx);
void         strada_tied_array_store(StradaValue *sv, int64_t idx, StradaValue *val);
void         strada_foreach_tie_wb(StradaValue *arr, int64_t idx, StradaValue *org, StradaValue *cur);
int64_t      strada_tied_array_fetchsize(StradaValue *sv);
void         strada_tied_array_storesize(StradaValue *sv, int64_t n);
StradaValue* strada_tied_array_pop(StradaValue *sv);
StradaValue* strada_tied_array_shift(StradaValue *sv);
int64_t      strada_tied_array_push(StradaValue *sv, StradaValue *vals_array);
int64_t      strada_tied_array_unshift(StradaValue *sv, StradaValue *vals_array);
int          strada_tied_array_exists(StradaValue *sv, int64_t idx);
void         strada_tied_array_delete(StradaValue *sv, int64_t idx);
StradaValue* strada_tied_array_delete_take(StradaValue *sv, int64_t idx);
void         strada_tied_array_clear(StradaValue *sv);
StradaValue* strada_tied_array_splice(StradaValue *sv, int64_t offset, int64_t length, StradaValue *repl_sv);
void         strada_av_push_sv(StradaValue *sv, StradaValue *val);
void         strada_av_push_take_sv(StradaValue *sv, StradaValue *val);
StradaValue* strada_av_pop_sv(StradaValue *sv);
StradaValue* strada_av_shift_sv(StradaValue *sv);
void         strada_av_unshift_sv(StradaValue *sv, StradaValue *val);

/* Tied-aware array accessors. Use these instead of raw strada_array_get /
 * strada_array_push when operating on an SV that might be tied — they
 * dispatch FETCH/STORE/PUSH/etc. when sv->meta->is_tied. */
static inline StradaValue* strada_av_unwrap_tied(StradaValue *sv) {
    StradaValue *cur = sv;
    int depth = 0;
    while (cur && !STRADA_IS_TAGGED_INT(cur) && cur->type == STRADA_REF) {
        if (++depth > 1024) strada_die("Circular reference in deref");
        cur = strada_is_slot_ref(cur)
            ? (cur->value.ptr ? *(StradaValue**)cur->value.ptr : NULL)
            : cur->value.rv;
    }
    if (cur && !STRADA_IS_TAGGED_INT(cur) && cur->meta && cur->meta->is_tied) {
        return cur;
    }
    return NULL;
}
static inline StradaValue* strada_av_fetch_sv(StradaValue *sv, int64_t idx) {
    StradaValue *tsv = strada_av_unwrap_tied(sv);
    if (__builtin_expect(tsv != NULL, 0)) {
        return strada_tied_array_fetch(tsv, idx);
    }
    StradaArray *av = strada_deref_array(sv);
    StradaValue *el = strada_array_get(av, idx);
    if (el) strada_incref(el);
    return el ? el : strada_new_undef();
}
static inline void strada_av_store_sv(StradaValue *sv, int64_t idx, StradaValue *val) {
    StradaValue *tsv = strada_av_unwrap_tied(sv);
    if (__builtin_expect(tsv != NULL, 0)) {
        strada_tied_array_store(tsv, idx, val);
        return;
    }
    StradaArray *av = strada_deref_array(sv);
    strada_array_set(av, idx, val);
}
static inline int64_t strada_av_fetchsize_sv(StradaValue *sv) {
    StradaValue *tsv = strada_av_unwrap_tied(sv);
    if (__builtin_expect(tsv != NULL, 0)) {
        return strada_tied_array_fetchsize(tsv);
    }
    StradaArray *av = strada_deref_array(sv);
    return av ? (int64_t)strada_array_length(av) : 0;
}
static inline int64_t strada_av_size_sv(StradaValue *sv) {
    return strada_av_fetchsize_sv(sv);
}
static inline int strada_sv_is_array_or_aref(StradaValue *sv) {
    if (!sv || STRADA_IS_TAGGED_INT(sv)) return 0;
    if (sv->type == STRADA_ARRAY) return 1;
    if (sv->type == STRADA_REF && !strada_is_slot_ref(sv)
        && sv->value.rv && !STRADA_IS_TAGGED_INT(sv->value.rv)
        && sv->value.rv->type == STRADA_ARRAY) {
        return 1;
    }
    return 0;
}
/* A list builtin's result (core::readdir): undef is the empty list. */
static inline int strada_sv_is_list_or_undef(StradaValue *sv) {
    return strada_sv_is_array_or_aref(sv) || !sv || (!STRADA_IS_TAGGED_INT(sv) && sv->type == STRADA_UNDEF);
}
/* The fast halves of the return rules: most values are not containers. */
static inline StradaValue* strada_ret_scalar(StradaValue *v) {
    if (__builtin_expect(v != NULL && !STRADA_IS_TAGGED_INT(v) && (v->type == STRADA_ARRAY || v->type == STRADA_HASH), 0))
        return strada_ret_scalar_slow(v);
    return v;
}
/* `return core::stat($p);`: a builtin's hash is one value, a reference
 * to the hash, in a list too (as `my @a = core::stat($p)`) */
static inline StradaValue* strada_ret_builtin(StradaValue *v) {
    if (__builtin_expect(v != NULL && !STRADA_IS_TAGGED_INT(v) && v->type == STRADA_HASH, 0))
        return strada_ret_scalar_slow(v);
    return v;
}
static inline StradaValue* strada_ucall_scalar(StradaValue *v) {
    if (__builtin_expect(v != NULL && !STRADA_IS_TAGGED_INT(v) && (v->type == STRADA_ARRAY || v->type == STRADA_HASH || v->type == STRADA_UNDEF), 0))
        return strada_ucall_scalar_slow(v);
    return v;
}
/* ---- Perl argument passing (2026-12-12) ----
 * A call's arguments are one flat list. When an argument may be a list the
 * call site packs every argument into one array (strada_args_push_raw for
 * the result of a user call: its elements when it returned a list, itself
 * otherwise), checks that the list fits the parameters (strada_args_fit) and
 * hands the items out. */
int strada_arg_is_list_slow(StradaValue *v);
/* Is the raw result of a user call a list (a bare array or hash, or the
 * empty return)? A reference is one value. */
static inline int strada_arg_is_list(StradaValue *v) {
    if (v == NULL || STRADA_IS_TAGGED_INT(v)) return 0;
    if (__builtin_expect(v->type == STRADA_ARRAY || v->type == STRADA_HASH || v->type == STRADA_UNDEF, 0))
        return strada_arg_is_list_slow(v);
    return 0;
}
void strada_args_push_raw(StradaArray *dst, StradaValue *raw);
void strada_args_fit(StradaValue *args, int min, int max, const char *name);
void strada_args_fit_n(int64_t got, int min, int max, const char *name);
StradaValue* strada_array_tail(StradaValue *args, int from);
StradaValue* strada_slurpy_hash(StradaValue *sl, const char *name, int ro);
/* The last item of `return (A, f());`: notes what f gives a scalar caller,
 * for strada_ret_list_lastcall. */
StradaValue* strada_ucall_item_last(StradaValue *v);
StradaValue* strada_ret_list_lastcall(StradaValue *v);
static inline StradaValue* strada_ucall_item(StradaValue *v) {
    if (v == NULL || STRADA_IS_TAGGED_INT(v)) return v;
    if (__builtin_expect(v->type == STRADA_ARRAY || v->type == STRADA_HASH || v->type == STRADA_UNDEF, 0))
        return strada_ucall_item_slow(v);
    return v;
}
/* Is the result of a user call (after strada_ucall_item) a list to splice
 * in? Only a bare, unblessed array; a reference to an array is one item. */
static inline int strada_ucall_is_list(StradaValue *v) {
    return v != NULL && !STRADA_IS_TAGGED_INT(v) && v->type == STRADA_ARRAY && !SV_BLESSED(v);
}
/* my @a = CALL: the call's list, owned by the caller. A fresh list (one
 * reference to an array nothing else holds) is taken as it is; everything
 * else goes to strada_list_result_take_slow (a scalar becomes one item, a
 * list something else still holds is copied). */
static inline StradaValue* strada_list_result_take(StradaValue *lr) {
    if (__builtin_expect(lr != NULL && !STRADA_IS_TAGGED_INT(lr) && lr->refcount == 1 && !lr->meta, 1)) {
        if (lr->type == STRADA_ARRAY) return lr;
        if (lr->type == STRADA_REF && !strada_is_slot_ref(lr)) {
            StradaValue *t = lr->value.rv;
            if (t && !STRADA_IS_TAGGED_INT(t) && t->type == STRADA_ARRAY && t->refcount == 1 && !t->meta) return lr;
        }
    }
    return strada_list_result_take_slow(lr);
}
static inline void strada_av_append_all(StradaArray *dst, StradaValue *src) {
    if (!dst || !src || STRADA_IS_TAGGED_INT(src)) return;
    StradaValue *tsv = strada_av_unwrap_tied(src);
    if (__builtin_expect(tsv != NULL, 0)) {
        int64_t n = strada_tied_array_fetchsize(tsv);
        for (int64_t i = 0; i < n; i++) {
            strada_array_push_take(dst, strada_tied_array_fetch(tsv, i));
        }
        return;
    }
    StradaArray *av = strada_deref_array(src);
    if (av) {
        /* the size as it was: push(@b, @b) appends to the array it reads */
        size_t n = av->size;
        for (size_t i = 0; i < n; i++) {
            StradaValue *el = av->elements[av->head + i];
            if (el) strada_array_push(dst, el);
            else strada_array_push_take(dst, strada_new_undef());   /* a hole flattens to undef */
        }
    }
}
static inline int strada_av_exists_sv(StradaValue *sv, int64_t idx) {
    StradaValue *tsv = strada_av_unwrap_tied(sv);
    if (__builtin_expect(tsv != NULL, 0)) {
        return strada_tied_array_exists(tsv, idx);
    }
    StradaArray *av = strada_deref_array(sv);
    if (!av) return 0;
    int64_t len = (int64_t)strada_array_length(av);
    if (idx < 0) idx += len;
    if (idx < 0 || idx >= len) return 0;
    StradaValue *el = av->elements[av->head + idx];
    return el != NULL;
}
static inline void strada_av_delete_sv(StradaValue *sv, int64_t idx) {
    StradaValue *tsv = strada_av_unwrap_tied(sv);
    if (__builtin_expect(tsv != NULL, 0)) {
        strada_tied_array_delete(tsv, idx);
        return;
    }
    StradaArray *av = strada_deref_array(sv);
    StradaValue *old = strada_array_delete_idx(av, idx);
    strada_decref(old);
}
static inline StradaValue* strada_av_delete_take_idx(StradaValue *sv, int64_t idx) {
    StradaValue *tsv = strada_av_unwrap_tied(sv);
    if (__builtin_expect(tsv != NULL, 0)) {
        return strada_tied_array_delete_take(tsv, idx);
    }
    StradaArray *av = strada_deref_array(sv);
    return strada_array_delete_idx(av, idx);
}

/* Attach a metadata block to an SV if absent. Public so perla can set
 * is_tied/tied_obj on scalars without re-implementing the meta pool. */
struct StradaMetadata *strada_ensure_meta(StradaValue *sv);

/* Pluggable method-dispatch hook for tie callbacks. Perla sets this to
 * perla_method_dispatch so user-defined TIESCALAR/FETCH/STORE — which
 * live in perla's stash, not strada's OOP — are actually found by
 * strada's tied_method_call dispatch. NULL = use strada_method_call. */
extern StradaValue* (*strada_method_dispatch_hook)(StradaValue *obj, const char *method, StradaValue *args);
extern int (*strada_method_can_hook)(StradaValue *obj, const char *method);

/* tie/untie/tied built-ins */
StradaValue* strada_tie_hash(StradaValue *ref, const char *classname, int argc, ...);
StradaValue* strada_tie_array(StradaValue *ref, const char *classname, int argc, ...);
StradaValue* strada_tie_scalar(StradaValue *ref, const char *classname, int argc, ...);
StradaValue* strada_tie_scalar_slot(StradaValue **slot, const char *classname, int argc, ...);
StradaValue* strada_tie_global_scalar(const char *global_name, const char *pkg, int argc, ...);
void strada_untie(StradaValue *ref);
void strada_untie_global_scalar(const char *global_name);
StradaValue* strada_tied(StradaValue *ref);
StradaValue* strada_tied_global_scalar(const char *global_name);

/* Inline wrapper implementations */
static inline StradaValue* strada_hv_unwrap_meta_sv(StradaValue *sv) {
    /* The usual shapes need no loop: the hash itself, or one plain
     * reference to it. */
    if (__builtin_expect(sv && !STRADA_IS_TAGGED_INT(sv), 1)) {
        if (__builtin_expect(sv->type != STRADA_REF, 1)) return sv;
        if (!strada_is_slot_ref(sv)) {
            StradaValue *one = sv->value.rv;
            if (__builtin_expect(one && !STRADA_IS_TAGGED_INT(one) && one->type != STRADA_REF, 1)) return one;
        }
    }
    StradaValue *cur = sv;
    int depth = 0;
    while (cur && !STRADA_IS_TAGGED_INT(cur) && cur->type == STRADA_REF) {
        if (++depth > 1024) strada_die("Circular reference in deref");
        cur = strada_is_slot_ref(cur)
            ? (cur->value.ptr ? *(StradaValue**)cur->value.ptr : NULL)
            : cur->value.rv;
    }
    return (cur && !STRADA_IS_TAGGED_INT(cur)) ? cur : NULL;
}
static inline StradaValue* strada_hv_fetch(StradaValue *sv, const char *key) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return strada_undef_static(); }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) return strada_tied_hash_fetch(msv, key);
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    return strada_hash_get(hv, key);
}
StradaValue* strada_hash_get_with_hash(StradaHash *hv, const char *key, unsigned int hash);
StradaValue* strada_hash_get_with_hash_len_ext(StradaHash *hv, const char *key, uint32_t key_len, unsigned int hash);
static inline StradaValue* strada_hv_fetch_owned(StradaValue *sv, const char *key) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return strada_undef_static(); }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) return strada_tied_hash_fetch(msv, key);
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    StradaValue *result = strada_hash_get(hv, key);
    strada_incref(result);
    return result;
}
/* Pre-hashed + length-known fetch: probes the primary bucket inline and avoids strlen */
STRADA_HOT_INLINE StradaValue* strada_hv_fetch_owned_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return strada_undef_static(); }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) return strada_tied_hash_fetch_len(msv, key, key_len);
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv != NULL && key != NULL, 1)) {
        uint32_t pos = hash & (hv->num_buckets - 1);
        uint32_t idx = hv->hash_index[pos];
        if (__builtin_expect(idx < HASH_TOMBSTONE, 1)) {
            StradaHashEntry *e = &hv->entries[idx];
            if (__builtin_expect(e->key && e->key->hash == hash && e->key->len == key_len && memcmp(e->key->data, key, key_len) == 0, 1)) {
                StradaValue *result = e->value;
                strada_incref(result);
                return result;
            }
        }
    }
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    StradaValue *result = strada_hash_get_with_hash_len_ext(hv, key, key_len, hash);
    strada_incref(result);
    return result;
}
/* Pre-hashed fetch: caller provides DJB2 hash of key — skips re-hashing */
static inline StradaValue* strada_hv_fetch_owned_ph(StradaValue *sv, const char *key, unsigned int hash) {
    return strada_hv_fetch_owned_ph_len(sv, key, key ? (uint32_t)strlen(key) : 0, hash);
}
/* Pre-hashed int fetch with known key length: returns int64_t directly, skipping
 * StradaValue temp, incref/decref, and strlen. Used by inline int accessors. */
STRADA_HOT_INLINE int64_t strada_hv_fetch_int_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return 0; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) {
        size_t tm = strada_tmps_mark();
        StradaValue *r = strada_mortal(strada_tied_hash_fetch_len(msv, key, key_len));
        int64_t v = strada_to_int(r);
        strada_tmps_free(tm);
        return v;
    }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv != NULL && key != NULL, 1)) {
        uint32_t pos = hash & (hv->num_buckets - 1);
        uint32_t idx = hv->hash_index[pos];
        if (__builtin_expect(idx < HASH_TOMBSTONE, 1)) {
            StradaHashEntry *e = &hv->entries[idx];
            if (__builtin_expect(e->key && e->key->hash == hash && e->key->len == key_len && memcmp(e->key->data, key, key_len) == 0, 1)) {
                return strada_to_int(e->value);
            }
        }
    }
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    StradaValue *v = strada_hash_get_with_hash_len_ext(hv, key, key_len, hash);
    return strada_to_int(v);
}
/* The same for a num attribute: the slot's value as a double. */
STRADA_HOT_INLINE double strada_hv_fetch_num_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return 0.0; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) {
        size_t tm = strada_tmps_mark();
        StradaValue *r = strada_mortal(strada_tied_hash_fetch_len(msv, key, key_len));
        double v = strada_to_num(r);
        strada_tmps_free(tm);
        return v;
    }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv != NULL && key != NULL, 1)) {
        uint32_t pos = hash & (hv->num_buckets - 1);
        uint32_t idx = hv->hash_index[pos];
        if (__builtin_expect(idx < HASH_TOMBSTONE, 1)) {
            StradaHashEntry *e = &hv->entries[idx];
            if (__builtin_expect(e->key && e->key->hash == hash && e->key->len == key_len && memcmp(e->key->data, key, key_len) == 0, 1)) {
                StradaValue *ev = e->value;
                if (__builtin_expect(ev && !STRADA_IS_TAGGED_INT(ev) && ev->type == STRADA_NUM && !ev->meta, 1)) return ev->value.nv;
                return strada_to_num(ev);
            }
        }
    }
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    StradaValue *v = strada_hash_get_with_hash_len_ext(hv, key, key_len, hash);
    return strada_to_num(v);
}
STRADA_HOT_INLINE int64_t strada_hv_fetch_int_ph(StradaValue *sv, const char *key, unsigned int hash) {
    return strada_hv_fetch_int_ph_len(sv, key, key ? (uint32_t)strlen(key) : 0, hash);
}
/* Hash::Util::lock_keys check: if locked, reject inserts of keys not
 * in the allowed set. Existing keys may still be modified. Returns 1
 * if the operation is allowed, 0 if locked and rejected. On rejection
 * issues strada_die with Perl's canonical error format. Out-of-line in
 * strada_runtime.c because callers already gate it on __builtin_expect. */
int strada_hv_check_lock(StradaValue *sv, const char *key);
int strada_hv_check_lock_sv(StradaValue *sv, StradaValue *key);

/* In-place num store for accumulator assignments ($numvar = <numeric> /
 * $numvar += n). When a is the sole owner of a plain heap NUM, write the
 * double into it — no pool traffic, no refcount dispatch; otherwise
 * release a and box fresh. Returns the value to store back into the
 * variable. Shared/tied/weak values (refcount > 1 or meta set) take the
 * fresh-box path, so observable semantics are unchanged. */
static inline StradaValue* strada_num_set_inplace(StradaValue *a, double v) {
    if (a && !STRADA_IS_TAGGED_INT(a) && a->type == STRADA_NUM
        && a->refcount == 1 && !a->meta) {
        a->value.nv = v;
        return a;
    }
    strada_decref(a);
    return strada_new_num(v);
}

static inline void strada_hv_store(StradaValue *sv, const char *key, StradaValue *val) {
    if (!sv || STRADA_IS_TAGGED_INT(sv)) return;
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) { strada_tied_hash_store(msv, key, val); return; }
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_hash_locked, 0)) {
        if (!strada_hv_check_lock(msv, key)) return;
    }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    strada_hash_set(hv, key, val);
}
/* Pre-hashed + length-known store: probes the primary bucket inline for
 * existing non-ref value updates, avoiding strlen/hashing and call overhead. */
STRADA_HOT_INLINE void strada_hv_store_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash, StradaValue *val) {
    if (!sv || STRADA_IS_TAGGED_INT(sv)) return;
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) { strada_tied_hash_store_len(msv, key, key_len, val); return; }
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_hash_locked, 0)) {
        if (!strada_hv_check_lock(msv, key)) return;
    }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv != NULL && key != NULL, 1)) {
        uint32_t pos = hash & (hv->num_buckets - 1);
        uint32_t idx = hv->hash_index[pos];
        if (__builtin_expect(idx < HASH_TOMBSTONE, 1)) {
            StradaHashEntry *e = &hv->entries[idx];
            if (__builtin_expect(e->key && e->key->hash == hash && e->key->len == key_len && memcmp(e->key->data, key, key_len) == 0, 1)) {
                if (__builtin_expect(val && !STRADA_IS_TAGGED_INT(val) && ((val->type == STRADA_REF && !strada_is_slot_ref(val)) || (val->type == STRADA_HASH && val->value.hv == hv)), 0)) {
                    strada_hash_set_ph_len(hv, key, key_len, hash, val);
                    return;
                }
                StradaValue *old = e->value;
                strada_incref(val);
                e->value = val;
                if (old) strada_decref(old);
                return;
            }
        }
    }
    strada_hash_set_ph_len(hv, key, key_len, hash, val);
}
extern int weak_registry_has_entries;
/* ===== Attribute slot cache =====
 * One StradaAttrSite per attribute access site in generated code. It
 * remembers the entry index where the attribute was found last time. A later
 * access is a hit when that entry's key is the same interned key string
 * (pointer compare): the position then provably holds this attribute, in
 * whatever hash it is, so no probe and no key compare are needed. Anything
 * else (another layout, a deleted or re-added key, a key that is not the
 * interned string, a tied hash, a non-hash) is a miss and takes the ordinary
 * path, which may update the index. A read never changes the object. */
typedef struct StradaAttrSite {
    StradaString *ss;      /* interned key (strada_intern_attr_ss), NULL until first miss */
    uint32_t idx;          /* entry index of the last hit */
    uint16_t skip;         /* misses to let pass before trying to learn again */
    uint16_t fails;        /* consecutive failed learns (doubles the next skip) */
} StradaAttrSite;
void strada_attr_site_learn(StradaValue *sv, StradaAttrSite *site, const char *key, uint32_t key_len, unsigned int hash);
/* Store on a slot-cache miss. A plain hash that lacks the attribute gets it
 * under the interned key (so later accesses can hit); every other case is
 * the ordinary store. */
void strada_attr_store_miss(StradaValue *sv, StradaAttrSite *site, const char *key, uint32_t key_len, unsigned int hash, StradaValue *val);
/* A class's declared attribute (has): bless() gives the object's entry for
 * it the interned key string, so objects built by any constructor can hit
 * the slot cache. */
void strada_class_attr_register(const char *package, const char *attr);
STRADA_HOT_INLINE StradaHashEntry* strada_attr_entry(StradaValue *sv, StradaAttrSite *site) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) return NULL;
    StradaValue *m = sv;
    if (m->type == STRADA_REF) {
        if (__builtin_expect(strada_is_slot_ref(m), 0)) return NULL;
        m = m->value.rv;
        if (__builtin_expect(!m || STRADA_IS_TAGGED_INT(m), 0)) return NULL;
    }
    if (__builtin_expect(m->type != STRADA_HASH, 0)) return NULL;
    if (__builtin_expect(m->meta && (m->meta->is_tied || m->meta->is_hash_locked), 0)) return NULL;
    StradaHash *hv = m->value.hv;
    uint32_t i = site->idx;
    if (__builtin_expect(hv && (size_t)i < hv->next_slot, 1)) {
        StradaHashEntry *e = &hv->entries[i];
        if (__builtin_expect(e->key != NULL && e->key == site->ss, 1)) return e;
    }
    return NULL;
}
STRADA_HOT_INLINE void strada_attr_site_miss(StradaValue *sv, StradaAttrSite *site, const char *key, uint32_t key_len, unsigned int hash) {
    if (site->skip) { site->skip--; return; }
    strada_attr_site_learn(sv, site, key, key_len, hash);
}
STRADA_HOT_INLINE double strada_attr_fetch_num(StradaValue *sv, StradaAttrSite *site, const char *key, uint32_t key_len, unsigned int hash) {
    StradaHashEntry *e = strada_attr_entry(sv, site);
    if (__builtin_expect(e != NULL, 1)) {
        StradaValue *ev = e->value;
        if (__builtin_expect(ev && !STRADA_IS_TAGGED_INT(ev) && ev->type == STRADA_NUM && !ev->meta, 1)) return ev->value.nv;
        return strada_to_num(ev);
    }
    strada_attr_site_miss(sv, site, key, key_len, hash);
    return strada_hv_fetch_num_ph_len(sv, key, key_len, hash);
}
STRADA_HOT_INLINE int64_t strada_attr_fetch_int(StradaValue *sv, StradaAttrSite *site, const char *key, uint32_t key_len, unsigned int hash) {
    StradaHashEntry *e = strada_attr_entry(sv, site);
    if (__builtin_expect(e != NULL, 1)) {
        StradaValue *ev = e->value;
        if (__builtin_expect(STRADA_IS_TAGGED_INT(ev), 1)) return STRADA_TAGGED_INT_VAL(ev);
        return strada_to_int(ev);
    }
    strada_attr_site_miss(sv, site, key, key_len, hash);
    return strada_hv_fetch_int_ph_len(sv, key, key_len, hash);
}
/* Also used for every ASCII literal-key read of a plain hash ($h{"k"},
 * $r->{"k"}). A site that is backing off (keys not interned: a hash built by
 * a parser, a layout that changes) goes straight to the ordinary fetch. */
STRADA_HOT_INLINE StradaValue* strada_attr_fetch_owned(StradaValue *sv, StradaAttrSite *site, const char *key, uint32_t key_len, unsigned int hash) {
    /* The back-off counter is read only on a miss: a hit is right whatever
     * it says. */
    StradaHashEntry *e = strada_attr_entry(sv, site);
    if (__builtin_expect(e != NULL && e->value != NULL, 1)) {
        StradaValue *ev = e->value;
        strada_incref(ev);
        return ev;
    }
    if (!e) {
        if (site->skip) site->skip--;
        else strada_attr_site_learn(sv, site, key, key_len, hash);
    }
    return strada_hv_fetch_owned_ph_len(sv, key, key_len, hash);
}
/* An inlined `has num` / `has int` accessor read where a value is wanted
 * converts as the getter does (a num/int function's return: undef is 0,
 * "2.5q" is 2.5, 2.9 into int is 2). A slot that already holds a plain value
 * of the type is returned as it is. Takes ownership of V. */
STRADA_HOT_INLINE StradaValue* strada_attr_num_value(StradaValue *v) {
    if (__builtin_expect(v && !STRADA_IS_TAGGED_INT(v) && v->type == STRADA_NUM && !v->meta, 1)) return v;
    StradaValue *r = strada_new_num(v ? strada_to_num(v) : 0.0);
    if (v) strada_decref(v);
    return r;
}
STRADA_HOT_INLINE StradaValue* strada_attr_int_value(StradaValue *v) {
    if (__builtin_expect(STRADA_IS_TAGGED_INT(v), 1)) return v;
    StradaValue *r = strada_new_int(v ? strada_to_int(v) : 0);
    if (v) strada_decref(v);
    return r;
}
STRADA_HOT_INLINE void strada_hv_store_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash, StradaValue *val);
/* Store of any value: a hit swaps the slot's value. A reference (it may
 * create a cycle the hash must be told about) and every other special case
 * take the ordinary store. */
STRADA_HOT_INLINE void strada_attr_store(StradaValue *sv, StradaAttrSite *site, const char *key, uint32_t key_len, unsigned int hash, StradaValue *val) {
    StradaHashEntry *e = strada_attr_entry(sv, site);
    if (__builtin_expect(e != NULL, 1)) {
        if (__builtin_expect(val != NULL && (STRADA_IS_TAGGED_INT(val)
                || (val->type != STRADA_REF && val->type != STRADA_HASH && val->type != STRADA_ARRAY)), 1)) {
            StradaValue *old = e->value;
            strada_incref(val);
            e->value = val;
            if (old) strada_decref(old);
            return;
        }
    } else if (site->skip) {
        site->skip--;
    } else {
        strada_attr_store_miss(sv, site, key, key_len, hash, val);
        return;
    }
    strada_hv_store_ph_len(sv, key, key_len, hash, val);
}
STRADA_HOT_INLINE void strada_hv_store_num_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash, double d);
int strada_hv_has_plain_key(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash);
STRADA_HOT_INLINE void strada_attr_store_num(StradaValue *sv, StradaAttrSite *site, const char *key, uint32_t key_len, unsigned int hash, double d) {
    StradaHashEntry *e = strada_attr_entry(sv, site);
    if (__builtin_expect(e != NULL, 1)) {
        StradaValue *ev = e->value;
        if (__builtin_expect(ev && !STRADA_IS_TAGGED_INT(ev) && ev->type == STRADA_NUM && ev->refcount == 1 && !ev->meta && !weak_registry_has_entries, 1)) {
            ev->value.nv = d;
            return;
        }
    } else if (site->skip == 0 && !strada_hv_has_plain_key(sv, key, key_len, hash)) {
        StradaValue *nv = strada_new_num(d);
        strada_attr_store_miss(sv, site, key, key_len, hash, nv);
        strada_decref(nv);
        return;
    } else {
        strada_attr_site_miss(sv, site, key, key_len, hash);
    }
    strada_hv_store_num_ph_len(sv, key, key_len, hash, d);
}

/* Store a double under a literal key. When the slot already holds a plain
 * num that nothing else refers to (refcount 1, no meta: not weak-referenced,
 * tied or blessed), the number is written into it; any other case is the
 * ordinary store of a new value, so aliases, references to the element,
 * tied and key-locked hashes behave as before. */
STRADA_HOT_INLINE void strada_hv_store_num_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash, double d) {
    if (__builtin_expect(sv && !STRADA_IS_TAGGED_INT(sv), 1)) {
        StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
        if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH && key
                             && !(msv->meta && (msv->meta->is_tied || msv->meta->is_hash_locked)), 1)) {
            StradaHash *hv = msv->value.hv;
            uint32_t pos = hash & (hv->num_buckets - 1);
            uint32_t idx = hv->hash_index[pos];
            if (__builtin_expect(idx < HASH_TOMBSTONE, 1)) {
                StradaHashEntry *e = &hv->entries[idx];
                if (__builtin_expect(e->key && e->key->hash == hash && e->key->len == key_len && memcmp(e->key->data, key, key_len) == 0, 1)) {
                    StradaValue *ev = e->value;
                    if (__builtin_expect(ev && !STRADA_IS_TAGGED_INT(ev) && ev->type == STRADA_NUM && ev->refcount == 1 && !ev->meta && !weak_registry_has_entries, 1)) {
                        ev->value.nv = d;
                        return;
                    }
                }
            }
        }
    }
    StradaValue *nv = strada_new_num(d);
    strada_hv_store_ph_len(sv, key, key_len, hash, nv);
    strada_decref(nv);
}
/* _take variant: caller donates ownership of val (no incref) */
static inline void strada_hv_store_take(StradaValue *sv, const char *key, StradaValue *val) {
    if (!sv || STRADA_IS_TAGGED_INT(sv)) { strada_decref(val); return; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) {
        size_t tm = strada_tmps_mark();
        strada_mortal(val);
        strada_tied_hash_store(msv, key, val);
        strada_tmps_free(tm);
        return;
    }
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_hash_locked, 0)) {
        if (val) strada_cleanup_push(val);
        int ok = strada_hv_check_lock(msv, key);
        if (val) strada_cleanup_pop();
        if (!ok) { strada_decref(val); return; }
    }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    strada_hash_set_take(hv, key, val);
}
STRADA_HOT_INLINE void strada_hv_store_take_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash, StradaValue *val) {
    if (!sv || STRADA_IS_TAGGED_INT(sv)) { strada_decref(val); return; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) {
        size_t tm = strada_tmps_mark();
        strada_mortal(val);
        strada_tied_hash_store_len(msv, key, key_len, val);
        strada_tmps_free(tm);
        return;
    }
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_hash_locked, 0)) {
        if (val) strada_cleanup_push(val);
        int ok = strada_hv_check_lock(msv, key);
        if (val) strada_cleanup_pop();
        if (!ok) { strada_decref(val); return; }
    }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv != NULL && key != NULL, 1)) {
        uint32_t pos = hash & (hv->num_buckets - 1);
        uint32_t idx = hv->hash_index[pos];
        if (__builtin_expect(idx < HASH_TOMBSTONE, 1)) {
            StradaHashEntry *e = &hv->entries[idx];
            if (__builtin_expect(e->key && e->key->hash == hash && e->key->len == key_len && memcmp(e->key->data, key, key_len) == 0, 1)) {
                if (__builtin_expect(val && !STRADA_IS_TAGGED_INT(val) && ((val->type == STRADA_REF && !strada_is_slot_ref(val)) || (val->type == STRADA_HASH && val->value.hv == hv)), 0)) {
                    strada_hash_set_take_ph_len(hv, key, key_len, hash, val);
                    return;
                }
                StradaValue *old = e->value;
                e->value = val;
                if (old) strada_decref(old);
                return;
            }
        }
    }
    strada_hash_set_take_ph_len(hv, key, key_len, hash, val);
}
static inline int strada_hv_exists(StradaValue *sv, const char *key) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return 0; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) return strada_tied_hash_exists(msv, key);
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    return strada_hash_exists(hv, key);
}
STRADA_HOT_INLINE int strada_hv_exists_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return 0; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) return strada_tied_hash_exists_len(msv, key, key_len);
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv != NULL && key != NULL, 1)) {
        uint32_t pos = hash & (hv->num_buckets - 1);
        uint32_t idx = hv->hash_index[pos];
        if (__builtin_expect(idx < HASH_TOMBSTONE, 1)) {
            StradaHashEntry *e = &hv->entries[idx];
            if (__builtin_expect(e->key && e->key->hash == hash && e->key->len == key_len && memcmp(e->key->data, key, key_len) == 0, 1)) {
                return 1;
            }
        }
    }
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    return strada_hash_exists_with_hash_len(hv, key, key_len, hash);
}
static inline void strada_hv_delete(StradaValue *sv, const char *key) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) { strada_tied_hash_delete(msv, key); return; }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    strada_hash_delete(hv, key);
}
/* _sv inline wrappers: accept StradaValue* key directly */
static inline void strada_hv_store_sv_nk(StradaValue *sv, StradaValue *key, StradaValue *val) {
    if (!sv || STRADA_IS_TAGGED_INT(sv)) return;
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) { strada_tied_hash_store_sv(msv, key, val); return; }
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_hash_locked, 0)) {
        if (!strada_hv_check_lock_sv(msv, key)) return;
    }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    strada_hash_set_sv(hv, key, val);
}
static inline StradaValue* strada_hv_fetch_owned_sv_nk(StradaValue *sv, StradaValue *key) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return strada_undef_static(); }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) { return strada_tied_hash_fetch_sv(msv, key); }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    StradaValue *result = strada_hash_get_sv(hv, key);
    strada_incref(result);
    return result;
}
static inline int strada_hv_exists_sv_nk(StradaValue *sv, StradaValue *key) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return 0; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) { return strada_tied_hash_exists_sv(msv, key); }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    return strada_hash_exists_sv(hv, key);
}
static inline void strada_hv_delete_sv_nk(StradaValue *sv, StradaValue *key) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return; }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) { strada_tied_hash_delete_sv(msv, key); return; }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    strada_hash_delete_sv(hv, key);
}
/* Tied-aware variant of strada_hash_delete_take_sv: returns the deleted
 * value (caller owns). For tied hashes, FETCH-then-DELETE through the
 * tied vtable so user-defined DELETE handlers still fire. */
static inline StradaValue* strada_hv_delete_take_sv_nk(StradaValue *sv, StradaValue *key) {
    if (__builtin_expect(!sv || STRADA_IS_TAGGED_INT(sv), 0)) { if (sv) STRADA_RD_HV(sv); return strada_undef_static(); }
    StradaValue *msv = strada_hv_unwrap_meta_sv(sv);
    if (__builtin_expect(msv && !STRADA_IS_TAGGED_INT(msv) && msv->meta && msv->meta->is_tied, 0)) {
        return strada_tied_hash_delete_take_sv(msv, key);
    }
    StradaHash *hv = (msv && !STRADA_IS_TAGGED_INT(msv) && msv->type == STRADA_HASH) ? msv->value.hv : NULL;
    if (__builtin_expect(hv == NULL, 0)) STRADA_RD_HV(sv);
    return strada_hash_delete_take_sv(hv, key);
}


/* A key with metadata may be a tied scalar or an object whose "" overload
 * runs Strada code: take the guarded path (hv_key_guard in the runtime). */
#define STRADA_KEY_HAS_META(k) (__builtin_expect((k) && !STRADA_IS_TAGGED_INT(k) && (k)->meta != NULL, 0))
void strada_hv_store_sv_guard(StradaValue *sv, StradaValue *key, StradaValue *val);
static inline void strada_hv_store_sv(StradaValue *sv, StradaValue *key, StradaValue *val) {
    if (STRADA_KEY_HAS_META(key)) { strada_hv_store_sv_guard(sv, key, val); return; }
    strada_hv_store_sv_nk(sv, key, val);
}
StradaValue* strada_hv_fetch_owned_sv_guard(StradaValue *sv, StradaValue *key);
static inline StradaValue* strada_hv_fetch_owned_sv(StradaValue *sv, StradaValue *key) {
    if (STRADA_KEY_HAS_META(key)) return strada_hv_fetch_owned_sv_guard(sv, key);
    return strada_hv_fetch_owned_sv_nk(sv, key);
}
int strada_hv_exists_sv_guard(StradaValue *sv, StradaValue *key);
static inline int strada_hv_exists_sv(StradaValue *sv, StradaValue *key) {
    if (STRADA_KEY_HAS_META(key)) return strada_hv_exists_sv_guard(sv, key);
    return strada_hv_exists_sv_nk(sv, key);
}
void strada_hv_delete_sv_guard(StradaValue *sv, StradaValue *key);
static inline void strada_hv_delete_sv(StradaValue *sv, StradaValue *key) {
    if (STRADA_KEY_HAS_META(key)) { strada_hv_delete_sv_guard(sv, key); return; }
    strada_hv_delete_sv_nk(sv, key);
}
StradaValue* strada_hv_delete_take_sv_guard(StradaValue *sv, StradaValue *key);
static inline StradaValue* strada_hv_delete_take_sv(StradaValue *sv, StradaValue *key) {
    if (STRADA_KEY_HAS_META(key)) return strada_hv_delete_take_sv_guard(sv, key);
    return strada_hv_delete_take_sv_nk(sv, key);
}

/* Concat key operations: build key from prefix + suffix in stack buffer (zero allocations) */
/* Autovivifying fetch: delegate to strada_autoviv_hash so tied/locked hashes
 * and container-type checks stay identical across every call path. */
static inline StradaValue* strada_hv_autoviv(StradaValue *sv, const char *key) {
    return strada_autoviv_hash(sv, key);
}

StradaValue* strada_hv_fetch_owned_concat(StradaValue *sv, const char *prefix, size_t prefix_len, StradaValue *suffix);
void strada_hv_store_concat(StradaValue *sv, const char *prefix, size_t prefix_len, StradaValue *suffix, StradaValue *value);
void strada_hv_delete_concat(StradaValue *sv, const char *prefix, size_t prefix_len, StradaValue *suffix);
StradaValue* strada_hv_delete_take_concat(StradaValue *sv, const char *prefix, size_t prefix_len, StradaValue *suffix);
StradaValue* strada_hv_delete_concat_sv(StradaValue *sv, const char *prefix, size_t prefix_len, StradaValue *suffix);

/* Single-lookup hash-element compound assignment: $h{k} op= rhs.
 * op is '+', '-', '*', '/' or '.'; rhs is borrowed. One probe instead of
 * the fetch_owned + store pair; tied/locked hashes fall back to
 * FETCH/compute/STORE. _ph takes a precomputed strada_hash_string hash
 * (compile-time djb2 for ASCII literal keys). */
void strada_hv_compound_ph(StradaValue *sv, const char *key, unsigned int hash, StradaValue *rhs, int op);
void strada_hv_compound_ph_len(StradaValue *sv, const char *key, uint32_t key_len, unsigned int hash, StradaValue *rhs, int op);
void strada_hv_compound_concat(StradaValue *sv, const char *prefix, size_t prefix_len, StradaValue *suffix, StradaValue *rhs, int op);
void strada_hv_compound(StradaValue *sv, const char *key, StradaValue *rhs, int op);
void strada_hv_compound_sv(StradaValue *sv, StradaValue *key_sv, StradaValue *rhs, int op);
/* Single-pass array-element compound assignment ($a[i] op= rhs); rhs borrowed. */
void strada_array_compound(StradaValue *arr_sv, int64_t idx, StradaValue *rhs, int op);

/* Dynamic numeric coercion for single-quoted single-char literal ('x') paired
 * with a runtime-scalar operand: int/undef/ref peers compare by char_code,
 * float/str peers compare by the string numeric value sq_num. */
static inline double strada_sq_num_val(StradaValue *peer, int64_t char_code, double sq_num) {
    StradaValue *fetched = NULL;
    StradaValue *p = peer;
    if (p && !STRADA_IS_TAGGED_INT(p) && p->meta && p->meta->is_tied && p->meta->tied_obj
        && p->type != STRADA_HASH && p->type != STRADA_ARRAY) {
        fetched = strada_tied_scalar_fetch(p);
        p = fetched;
    }
    double res;
    if (!p || STRADA_IS_TAGGED_INT(p) || p->type == STRADA_INT || p->type == STRADA_UNDEF) {
        res = (double)char_code;
    } else if (p->type == STRADA_NUM || p->type == STRADA_STR) {
        res = sq_num;
    } else {
        res = (double)char_code;
    }
    if (fetched) strada_decref(fetched);
    return res;
}

/* Switch/case matcher for single-quoted char literals ('A', '\n', etc.):
 * unwraps tied scalar once; int/tagged-int compares against char_code,
 * undef compares as "", and other values compare byte contents against lit. */
static inline int strada_case_eq_char(StradaValue *sw, const char *lit, size_t lit_len, int64_t char_code) {
    if (!lit) { lit = ""; lit_len = 0; }
    size_t tm = strada_tmps_mark();
    StradaValue *s = sw;
    if (s && !STRADA_IS_TAGGED_INT(s) && s->meta && s->meta->is_tied && s->meta->tied_obj
        && s->type != STRADA_HASH && s->type != STRADA_ARRAY) {
        s = strada_mortal(strada_tied_scalar_fetch(s));
    }
    int eq = 0;
    if (!s || (!STRADA_IS_TAGGED_INT(s) && s->type == STRADA_UNDEF)) {
        eq = (lit_len == 0);
    } else if (STRADA_IS_TAGGED_INT(s)) {
        eq = (STRADA_TAGGED_INT_VAL(s) == char_code);
    } else if (s->type == STRADA_INT) {
        eq = (s->value.iv == char_code);
    } else if (!s->meta && s->type == STRADA_STR) {
        const char *pv = s->value.pv ? s->value.pv : "";
        size_t slen = STRADA_STR_BYTELEN(s);
        if (slen == 0 && pv[0] != '\0') slen = strlen(pv);
        eq = (slen == lit_len && memcmp(pv, lit, lit_len) == 0);
    } else {
        StradaValue *sv = strada_mortal(strada_to_str_sv(s));
        const char *pv = (sv && !STRADA_IS_TAGGED_INT(sv) && sv->value.pv) ? sv->value.pv : "";
        size_t slen = 0;
        if (sv && !STRADA_IS_TAGGED_INT(sv) && sv->value.pv) {
            slen = STRADA_STR_BYTELEN(sv);
            if (slen == 0 && pv[0] != '\0') slen = strlen(pv);
        }
        eq = (slen == lit_len && memcmp(pv, lit, lit_len) == 0);
    }
    strada_tmps_free(tm);
    return eq;
}


/* ---- Event loop support (Async::Loop): epoll/eventfd primitives,
 * non-blocking socket ops, IO-wait futures, stackful coroutines ---- */
StradaValue* strada_epoll_create(void);
StradaValue* strada_epoll_add(StradaValue *epfd, StradaValue *fd, StradaValue *mask);
StradaValue* strada_epoll_mod(StradaValue *epfd, StradaValue *fd, StradaValue *mask);
StradaValue* strada_epoll_del(StradaValue *epfd, StradaValue *fd);
StradaValue* strada_epoll_wait(StradaValue *epfd, StradaValue *timeout_ms);
StradaValue* strada_eventfd_new(void);
StradaValue* strada_eventfd_signal(StradaValue *fd);
StradaValue* strada_eventfd_drain(StradaValue *fd);
StradaValue* strada_socket_try_recv(StradaValue *sock, StradaValue *maxlen);
StradaValue* strada_socket_try_send(StradaValue *sock, StradaValue *data);
StradaValue* strada_socket_try_accept(StradaValue *sock);
StradaValue* strada_io_wait_async(StradaValue *fd, StradaValue *mask, StradaValue *timeout_ms);
StradaValue* strada_coro_create(StradaValue *closure);
StradaValue* strada_coro_resume(StradaValue *handle);
StradaValue* strada_coro_yield_io(StradaValue *fd, StradaValue *mask, StradaValue *timeout_ms);
StradaValue* strada_coro_state(StradaValue *handle);
StradaValue* strada_coro_wait_fd(StradaValue *handle);
StradaValue* strada_coro_wait_mask(StradaValue *handle);
StradaValue* strada_coro_wait_timeout(StradaValue *handle);
StradaValue* strada_coro_error(StradaValue *handle);
StradaValue* strada_coro_result(StradaValue *handle);
StradaValue* strada_coro_free(StradaValue *handle);
int strada_coro_in_task(void);                 /* inside a coroutine on this thread */
StradaValue* strada_mono_ms(void);
StradaValue* strada_socket_try_connect(StradaValue *host, StradaValue *port);
StradaValue* strada_socket_connect_check(StradaValue *sock);
StradaValue* strada_socket_try_readline(StradaValue *sock);
StradaValue* strada_socket_try_readline_max(StradaValue *sock, StradaValue *max_sv);
StradaValue* strada_resolve_async(StradaValue *host);

#ifdef STRADA_TCC_COMPAT
/* Fallback POSIX / termios constants when <termios.h> is omitted in TCC mode */
#ifndef O_RDONLY
#define O_RDONLY   0x0
#endif
#ifndef O_WRONLY
#define O_WRONLY   0x1
#endif
#ifndef O_RDWR
#define O_RDWR     0x2
#endif
#ifndef O_CREAT
#define O_CREAT    0x40
#endif
#ifndef O_EXCL
#define O_EXCL     0x80
#endif
#ifndef O_NOCTTY
#define O_NOCTTY   0x100
#endif
#ifndef O_TRUNC
#define O_TRUNC    0x200
#endif
#ifndef O_APPEND
#define O_APPEND   0x400
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0x800
#endif
#ifndef O_SYNC
#define O_SYNC     0x101000
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC  0x80000
#endif
#ifndef B0
#define B0       0x0
#define B50      0x1
#define B75      0x2
#define B110     0x3
#define B134     0x4
#define B150     0x5
#define B200     0x6
#define B300     0x7
#define B600     0x8
#define B1200    0x9
#define B1800    0xa
#define B2400    0xb
#define B4800    0xc
#define B9600    0xd
#define B19200   0xe
#define B38400   0xf
#define B57600   0x1001
#define B115200  0x1002
#define B230400  0x1003
#define B460800  0x1004
#define B500000  0x1005
#define B576000  0x1006
#define B921600  0x1007
#define B1000000 0x1008
#define B1152000 0x1009
#define B1500000 0x100a
#define B2000000 0x100b
#endif
#ifndef CSIZE
#define CSIZE    0x30
#define CS5      0x0
#define CS6      0x10
#define CS7      0x20
#define CS8      0x30
#define CSTOPB   0x40
#define CREAD    0x80
#define PARENB   0x100
#define PARODD   0x200
#define HUPCL    0x400
#define CLOCAL   0x800
#endif
#ifndef CRTSCTS
#define CRTSCTS  0x80000000u
#endif
#ifndef IGNBRK
#define IGNBRK   0x1
#define BRKINT   0x2
#define IGNPAR   0x4
#define PARMRK   0x8
#define INPCK    0x10
#define ISTRIP   0x20
#define INLCR    0x40
#define IGNCR    0x80
#define ICRNL    0x100
#define IXON     0x400
#define IXANY    0x800
#define IXOFF    0x1000
#endif
#ifndef OPOST
#define OPOST    0x1
#define ONLCR    0x4
#define OCRNL    0x8
#endif
#ifndef ISIG
#define ISIG     0x1
#define ICANON   0x2
#define ECHO     0x8
#define ECHOE    0x10
#define ECHOK    0x20
#define ECHONL   0x40
#define NOFLSH   0x80
#define TOSTOP   0x100
#define IEXTEN   0x8000
#endif
#ifndef TCSANOW
#define TCSANOW   0
#define TCSADRAIN 1
#define TCSAFLUSH 2
#endif
#ifndef TCIFLUSH
#define TCIFLUSH  0
#define TCOFLUSH  1
#define TCIOFLUSH 2
#endif
/* Legacy declarations kept for TCC compatibility */
int getpid(void);
int strada_is_true(StradaValue *sv);
int strada_is_defined(StradaValue *sv);
StradaValue* strada_new_array_with_capacity(size_t capacity);
StradaValue* strada_new_hash_with_capacity(size_t capacity);
int64_t strada_hash_size(StradaHash *hash);
int strada_exists(StradaValue *hash, StradaValue *key);
void strada_delete(StradaValue *hash, StradaValue *key);
int strada_num_cmp(StradaValue *a, StradaValue *b);
int strada_str_cmp(StradaValue *a, StradaValue *b);
int strada_str_eq(StradaValue *a, StradaValue *b);
int strada_str_ne(StradaValue *a, StradaValue *b);
int strada_str_lt(StradaValue *a, StradaValue *b);
int strada_str_gt(StradaValue *a, StradaValue *b);
int strada_str_le(StradaValue *a, StradaValue *b);
int strada_str_ge(StradaValue *a, StradaValue *b);
void strada_register_method(const char *package, const char *name, void *func);
StradaValue* strada_closure_call_method(StradaValue *closure, StradaValue *self, StradaValue *args);
char* strada_replace_first(const char *str, const char *find, const char *replace);
void strada_subst_sv(StradaValue **target_ptr, const char *find, const char *replace, int global);
int64_t strada_subst_sv_cnt(StradaValue **target_ptr, const char *find, const char *replace, int global);
StradaValue* strada_array_slice(StradaValue *arr, StradaValue *start, StradaValue *end);
StradaValue* strada_array_splice(StradaValue *arr, StradaValue *offset, StradaValue *length, StradaValue *replacement);
double strada_math_sin(double x);
double strada_math_cos(double x);
double strada_math_tan(double x);
double strada_math_sqrt(double x);
double strada_math_pow(double x, double y);
double strada_math_log(double x);
double strada_math_exp(double x);
double strada_math_floor(double x);
double strada_math_ceil(double x);
double strada_math_abs(double x);
int64_t strada_math_rand(void);
void strada_math_srand(int64_t seed);
char* strada_cstr_concat(const char *a, const char *b);
char* strada_int_to_cstr(int64_t n);
char* strada_num_to_cstr(double n);
void strada_cstruct_set_string(StradaValue *sv, const char *field, size_t offset, const char *value);
void strada_cstruct_set_double(StradaValue *sv, const char *field, size_t offset, double value);
#endif /* STRADA_TCC_COMPAT */

/* `LABEL: STRADA_LBL_UNUSED;` (generated redo labels). tcc cannot parse an
 * attribute on a label. */
#if defined(__TINYC__)
#define STRADA_LBL_UNUSED
#else
#define STRADA_LBL_UNUSED __attribute__((unused))
#endif

/* glibc's <sys/cdefs.h> defines __attribute__ away for a compiler that is
 * not gcc, so under tcc every attribute in the generated C used to vanish:
 * weak declarations became strong, the .strada_meta section and the
 * constructor were dropped. tcc 0.9.27 honours all three. A module object
 * compiled with tcc (`strada --tcc -M`, which passes -DSTRADA_TCC_ATTRS)
 * needs them, so the attributes are switched back on here, after this
 * header's own declarations. The other tcc paths (stage 1, --tcc programs
 * and libraries, the JIT) keep the old behaviour and their workarounds. */
#if defined(__TINYC__) && defined(STRADA_TCC_ATTRS)
#undef __attribute__
#endif

#endif /* STRADA_RUNTIME_H */
