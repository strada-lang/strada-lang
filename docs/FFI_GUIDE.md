# Strada FFI Guide

This guide covers integrating Strada with C code through the Foreign Function Interface (FFI).

## Table of Contents

1. [Overview](#overview)
2. [Calling C from Strada](#calling-c-from-strada)
3. [Writing C Libraries for Strada](#writing-c-libraries-for-strada)
4. [Calling Strada from C](#calling-strada-from-c)
5. [C Callbacks (`c::callback`)](#c-callbacks-ccallback)
6. [`__C__` Blocks](#__c__-blocks)
7. [Advanced Topics](#advanced-topics)
8. [Best Practices](#best-practices)

---

## Overview

Strada provides multiple ways to integrate with C:

| Method | Use Case | Difficulty |
|--------|----------|------------|
| Dynamic FFI | Call existing C libraries at runtime | Easy |
| StradaValue FFI | C libraries designed for Strada | Medium |
| `__C__` blocks | Inline C in Strada | Medium |
| Embedding | Call Strada from C programs | Advanced |

---

## Calling C from Strada

### Loading Shared Libraries

```strada
# Load a shared library
my int $lib = core::dl_open("libfoo.so");

# Check for errors
if ($lib == 0) {
    die("Failed to load library: " . core::dl_error());
}

# Get a function pointer
my int $func = core::dl_sym($lib, "function_name");

if ($func == 0) {
    die("Function not found: " . core::dl_error());
}

# ... use the function ...

# Close when done
core::dl_close($lib);
```

### Library Search Paths

```strada
# Absolute path
my int $lib = core::dl_open("/usr/lib/libfoo.so");

# Relative path
my int $lib = core::dl_open("./libfoo.so");

# System library (uses LD_LIBRARY_PATH)
my int $lib = core::dl_open("libfoo.so.1");

# Common system libraries
my int $libm = core::dl_open("libm.so.6");       # Math
my int $libc = core::dl_open("libc.so.6");       # C standard
my int $libssl = core::dl_open("libssl.so.3");   # OpenSSL
```

### Basic FFI Calls

For C functions that take simple numeric arguments:

```strada
# int64_t func(int64_t a, int64_t b, ...)
my int $result = core::dl_call_int($func_ptr, [$arg1, $arg2]);

# double func(double a, double b, ...)
my num $result = core::dl_call_num($func_ptr, [$arg1, $arg2]);

# void func(args...)
core::dl_call_void($func_ptr, [$arg1, $arg2]);
```

**Example: Calling libm**

```strada
func main() int {
    my int $libm = core::dl_open("libm.so.6");

    # double sqrt(double x)
    my int $sqrt = core::dl_sym($libm, "sqrt");
    my num $result = core::dl_call_num($sqrt, [16.0]);
    say("sqrt(16) = " . $result);  # 4

    # double pow(double x, double y)
    my int $pow = core::dl_sym($libm, "pow");
    $result = core::dl_call_num($pow, [2.0, 10.0]);
    say("pow(2, 10) = " . $result);  # 1024

    core::dl_close($libm);
    return 0;
}
```

### StradaValue FFI Calls

For C functions designed to work with Strada values:

```strada
# C function receives StradaValue* arguments
my int $result = core::dl_call_int_sv($func_ptr, [$sv1, $sv2]);
my str $result = core::dl_call_str_sv($func_ptr, [$sv1, $sv2]);
core::dl_call_void_sv($func_ptr, [$sv1, $sv2]);
```

The `_sv` variants pass `StradaValue*` pointers directly to the C function.

---

## Writing C Libraries for Strada

### Basic Structure

```c
// mylib.c
#include "strada_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Function that adds two integers
int64_t my_add(StradaValue *a, StradaValue *b) {
    int64_t va = strada_to_int(a);
    int64_t vb = strada_to_int(b);
    return va + vb;
}

// Function that returns a string
char* my_greet(StradaValue *name) {
    char *n = strada_to_str(name);       // allocated copy - must free
    char *result = malloc(strlen(n) + 10);
    sprintf(result, "Hello, %s!", n);
    free(n);
    return result;  // Strada copies this string; it does not free() it
}

// Function that modifies data
void my_double_array(StradaValue *arr) {
    StradaArray *a = strada_deref_array(arr);
    for (size_t i = 0; i < a->size; i++) {
        int64_t val = strada_to_int(a->elements[a->head + i]);
        a->elements[a->head + i] = strada_new_int(val * 2);
    }
}
```

### Building the Library

```bash
# Basic build
gcc -shared -fPIC -o libmylib.so mylib.c -I/path/to/strada/runtime

# With optimization
gcc -O2 -shared -fPIC -o libmylib.so mylib.c -I/path/to/strada/runtime

# With debugging
gcc -g -shared -fPIC -o libmylib.so mylib.c -I/path/to/strada/runtime
```

### Using the Library

```strada
func main() int {
    my int $lib = core::dl_open("./libmylib.so");

    # Call my_add
    my int $add = core::dl_sym($lib, "my_add");
    my int $sum = core::dl_call_int_sv($add, [10, 20]);
    say("10 + 20 = " . $sum);

    # Call my_greet
    my int $greet = core::dl_sym($lib, "my_greet");
    my str $msg = core::dl_call_str_sv($greet, ["World"]);
    say($msg);

    core::dl_close($lib);
    return 0;
}
```

### Runtime API Reference

Key functions for C library authors:

```c
// Type conversions
int64_t strada_to_int(StradaValue *sv);
double strada_to_num(StradaValue *sv);
char* strada_to_str(StradaValue *sv);  // caller must free()
int strada_to_bool(StradaValue *sv);

// Value constructors
StradaValue* strada_new_int(int64_t value);
StradaValue* strada_new_num(double value);
StradaValue* strada_new_str(const char *value);
StradaValue* strada_new_array(void);
StradaValue* strada_new_hash(void);
StradaValue* strada_new_undef(void);

// Array operations
void strada_array_push(StradaArray *arr, StradaValue *val);
StradaValue* strada_array_get(StradaArray *arr, int64_t index);
void strada_array_set(StradaArray *arr, int64_t index, StradaValue *val);
size_t strada_array_length(StradaArray *arr);

// Hash operations
void strada_hash_set(StradaHash *h, const char *key, StradaValue *val);
StradaValue* strada_hash_get(StradaHash *h, const char *key);
int strada_hash_exists(StradaHash *h, const char *key);

// Reference operations
StradaValue* strada_deref(StradaValue *ref);
StradaArray* strada_deref_array(StradaValue *ref);
StradaHash* strada_deref_hash(StradaValue *ref);

// Memory management
void strada_incref(StradaValue *sv);
void strada_decref(StradaValue *sv);
```

---

## Calling Strada from C

### With `extern func` (plain C types)

An `extern func` with a body is exported under its own name with a plain C
signature. Its body is ordinary Strada (strings, hashes, `our` variables,
other functions, `try`/`throw`); the compiler adds a C wrapper that converts
the arguments and the result.

```strada
# textlib.strada
package TextLib;
our int $calls = 0;

extern func shout(str $s) str {
    $calls++;
    return uc($s) . "!";
}
extern func add(int $a, int $b) int { return $a + $b; }
extern func calls() int { return $calls; }
```

| Strada type | C type | Notes |
|-------------|--------|-------|
| `int` | `int64_t` | |
| `num` | `double` | |
| `str` parameter | `char *` | copied, never modified; `NULL` arrives as undef |
| `str` result | `char *` | a `malloc`'d copy: the caller frees it; `NULL` for undef |
| `void` | `void` | |
| `int8` ... `uint64`, `size_t`, `float`, `double` | the same C type | |
| `scalar`, `array`, `hash` | `StradaValue *` | a result is a new reference: release it with `strada_decref` |

Build the library with `--shared`. A `--shared` library does not contain the
Strada runtime, so the C program links it: `strada --embed-ldflags` prints the
flags (the runtime object, its libraries, and `-rdynamic` so the library finds
the runtime in the program).

```c
/* host.c */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <dlfcn.h>

int main(void) {
    void *lib = dlopen("./textlib.so", RTLD_NOW);
    if (!lib) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    char *(*shout)(const char *) = (char *(*)(const char *))dlsym(lib, "shout");
    int64_t (*add)(int64_t, int64_t) = (int64_t (*)(int64_t, int64_t))dlsym(lib, "add");

    char *s = shout("hello");
    printf("%s %ld\n", s, (long)add(40, 2));   /* HELLO! 42 */
    free(s);
    return 0;
}
```

```bash
strada --shared textlib.strada
cc -o host host.c $(strada --embed-ldflags)
./host
```

Strada code calls these functions like any other: `shout("x")` in the same
file or package, `TextLib::shout("x")` from a program that pulls the file in
with `use` or loads the compiled library with `import_lib "textlib.so"`. In a
package, `extern func NAME` is also the ordinary function `Pkg::NAME`, so a
package cannot define both an `extern func` and a `func` with the same name. An exception that escapes an `extern func` called from
C ends the program with the usual uncaught-exception report; catch inside the
function and return an error value if the C caller must continue.

### Low level: `StradaValue*` functions

### Basic Setup

```c
// main.c
#include "strada_runtime.h"
#include <stdio.h>

// Required globals
StradaValue *ARGV = NULL;
StradaValue *ARGC = NULL;

// Declare Strada functions (from compiled .c file).
// The C symbol is the package name + "_" + the function name.
StradaValue* mylib_add(StradaValue *a, StradaValue *b);
StradaValue* mylib_greet(StradaValue *name);

int main(int argc, char **argv) {
    // Initialize globals
    ARGV = strada_new_array();
    for (int i = 0; i < argc; i++) {
        strada_array_push_take(ARGV->value.av, strada_new_str(argv[i]));
    }
    ARGC = strada_new_int(argc);

    // Call Strada functions
    StradaValue *result = mylib_add(strada_new_int(10), strada_new_int(20));
    printf("10 + 20 = %ld\n", strada_to_int(result));

    StradaValue *name = strada_new_str("World");
    StradaValue *msg = mylib_greet(name);
    char *text = strada_to_str(msg);     // allocated copy - must free
    printf("%s\n", text);
    free(text);
    strada_decref(msg);
    strada_decref(name);

    return 0;
}
```

### Strada Library Code

```strada
# mylib.strada
package mylib;

func add(int $a, int $b) int {
    return $a + $b;
}

func greet(str $name) str {
    return "Hello, " . $name . "!";
}
```

### Building

```bash
# Compile Strada to C (no main function since it's a library)
./stradac mylib.strada mylib.c

# Compile and link
gcc -o myprogram main.c mylib.c runtime/strada_runtime.c \
    -Iruntime -ldl -lm
```

### Creating Shared Libraries from Strada

```bash
# Compile Strada to C
./stradac mylib.strada mylib.c

# Create shared library
gcc -shared -fPIC -rdynamic -o libmylib.so mylib.c \
    runtime/strada_runtime.c -Iruntime -ldl -lm
```

A library that uses function attributes, or `use` lines that call an
`import` function, and was built over module objects applies them after it
is loaded: `import_lib` and `core::dl_open` do that themselves. A C program
that loads it with `dlopen` calls `strada_attr_run_pending()` once the load
has returned.

### A hand-written wrapper in a `__C__` block

`extern func` covers `int`, `num`, `str` and `StradaValue*`. When the C side
needs a signature it cannot express (a struct pointer, a callback with a
`void *` context, an `int32` result), write the wrapper yourself in a
top-level `__C__` block of the library. Any function there that is not
`static` is an exported C symbol. It calls the Strada function by its C name
(package and function name joined with `_`; in package `main` just the
function name), with `StradaValue*` for every parameter and the result. The
result is a new reference.

```strada
# pointlib.strada
package Geo::Point;

__C__ {
typedef struct { double x, y; } point_t;

StradaValue *Geo_Point_describe(StradaValue *x, StradaValue *y);   /* the Strada function below */

/* Exported: not static. */
char *point_describe(const point_t *p) {
    StradaValue *x = strada_new_num(p->x);
    StradaValue *y = strada_new_num(p->y);
    StradaValue *r = Geo_Point_describe(x, y);
    char *out = strada_to_str(r);     /* malloc'd copy: the caller frees it */
    strada_decref(r);
    strada_decref(x);
    strada_decref(y);
    return out;
}
}

func describe(num $x, num $y) str {
    return "(" . $x . ", " . $y . ") is " . math::sqrt($x * $x + $y * $y) . " from the origin";
}
```

Build it with `strada --shared pointlib.strada` and call `point_describe`
from C as in the `extern func` example (`dlsym`, program linked with
`$(strada --embed-ldflags)`). Passing `{3, 4}` prints
`(3, 4) is 5 from the origin`.

What you take on compared with `extern func`:

- Conversion and reference counting are yours: release every value you create
  and every result you receive, and free every `strada_to_str` copy.
- The declaration depends on the build. In a `--shared`, `--object` or
  `--static-lib` build Strada functions are global, as declared above. In a
  plain executable they are `static inline`, so the declaration must be
  `static inline StradaValue *describe(StradaValue *x, StradaValue *y);`, and
  an optimized executable may drop a C function that nothing in the program
  calls.
- Your function shares one namespace with the C library, the runtime and
  every Strada function's C name.
- The C function is not part of the module's Strada interface. Strada code
  keeps calling `Geo::Point::describe()`.
- The C-to-Strada call is compiled-only. Under `strada-interp` a Strada
  function is not a C symbol, so a block that calls one by name fails to
  load. C functions that only do C work run in the interpreter as usual.

---

## C Callbacks (`c::callback`)

The reverse direction of FFI: hand a **Strada closure to C code that
expects a function pointer** — qsort comparators, libcurl write
callbacks, GTK signal handlers. `c::callback` mints a fresh C function
pointer (a libffi trampoline) that unmarshals its C arguments, invokes
your closure, and marshals the return value back.

```strada
# Sort a C int64 array with a Strada comparator
my scalar $buf = c::alloc(8 * 4);
c::write_int64($buf,      42);
c::write_int64($buf + 8,   7);
c::write_int64($buf + 16, 99);
c::write_int64($buf + 24, -5);

my scalar $cmp = c::callback(fn (scalar $pa, scalar $pb) int {
    my int $a = c::read_int64($pa);
    my int $b = c::read_int64($pb);
    return $a <=> $b;
}, "int", "ptr,ptr");

__C__ {
    typedef int (*qsort_cmp_t)(const void *, const void *);
    qsort((void *)(intptr_t)strada_to_int(buf), 4, 8,
          (qsort_cmp_t)(intptr_t)strada_to_int(cmp));
}

c::callback_free($cmp);   # optional — exit-time sweep frees survivors
c::free($buf);
```

### Signature strings

- **Return**: `void`, `int` (int64), `int32`, `num` (double), `ptr`
- **Arguments** (comma-separated, max 8): `int`, `int32`, `num`, `ptr`, `str`
- `ptr` values travel as int addresses — pair them with `c::read_*` /
  `c::write_*` / `c::ptr_to_str`.
- `str` arguments arrive as Strada strings (a NULL `char*` becomes
  undef). `str` **returns** are not supported — there is no safe
  ownership story for handing a C caller an allocated string.

### Semantics and lifetime

- Closure captures and `our` globals work inside the callback.
- The trampoline holds a reference on the closure until
  `c::callback_free($cb)` or process exit (an exit-time registry sweep
  frees stragglers, so valgrind stays clean either way).
- Only invoke the pointer from threads the Strada runtime knows about —
  a foreign thread (e.g. a curl multi worker thread) calling into the
  runtime is undefined behavior, the same as any other runtime entry.
- **No link dependency**: binaries never link `-lffi`. `ffi.h` is needed
  at build time only (`./configure` auto-detects it; `--without-libffi`
  opts out); `libffi.so` is dlopen'd lazily at the first `c::callback`
  call. If it isn't installed on the deploy box, `c::callback` dies with
  a clear message naming the library — programs that never mint a
  callback have no libffi requirement at all.

---

## `__C__` Blocks

The preferred way to embed C code directly in Strada files:

### Top-Level `__C__` Blocks

For includes, globals, and helper C functions:

```strada
__C__ {
    #include <math.h>
    #include <string.h>

    static int helper_function(int a, int b) {
        return a + b;
    }
}
```

### Statement-Level `__C__` Blocks

For inline C code inside Strada functions:

```strada
func add_numbers(int $a, int $b) int {
    __C__ {
        int64_t va = strada_to_int(a);
        int64_t vb = strada_to_int(b);
        return strada_new_int(va + vb);
    }
}

func main() int {
    my int $result = add_numbers(10, 20);
    say("Result: " . $result);
    return 0;
}
```

### Key Functions for C Interop

| Function | Description |
|----------|-------------|
| `strada_to_int(sv)` | Extract int64_t from StradaValue* (handles both tagged and heap ints) |
| `strada_to_num(sv)` | Extract double from StradaValue* |
| `strada_to_str(sv)` | Extract string (must free!) |
| `strada_new_int(i)` | Create StradaValue* from int64_t (returns tagged pointer, no heap alloc) |
| `strada_new_num(n)` | Create StradaValue* from double |
| `strada_new_str(s)` | Create StradaValue* from string |
| `strada_new_undef()` | Return a fresh undef value |

**Tagged Integers**: Integer values are encoded directly in `StradaValue*` pointers with the low bit set. This means `StradaValue*` parameters in `__C__` blocks may be tagged pointers rather than valid heap addresses. Always use `strada_to_int()` to extract integer values -- never dereference the pointer directly. `strada_decref()` and `strada_incref()` are safe to call on tagged integers (they are no-ops).

---

## Advanced Topics

### Pointer Manipulation

```strada
# Get raw pointer to variable
my int $x = 42;
my int $ptr = core::int_ptr(\$x);

# Read through pointer
my int $val = core::ptr_deref_int($ptr);

# Write through pointer
core::ptr_set_int($ptr, 100);
say($x);  # 100

# num works the same way
my num $n = 1.5;
my int $nptr = core::num_ptr(\$n);
core::ptr_set_num($nptr, 2.5);
say($n);  # 2.5

# String pointer (the char* of the string's bytes)
my str $s = "hello";
my int $str_ptr = core::str_ptr(\$s);
say(core::ptr_deref_str($str_ptr));  # hello
```

Note: pass `\$var` to `core::int_ptr()`. Called with a plain integer value
(`core::int_ptr($x)`) it returns 0, because ordinary integers are tagged values
encoded in the pointer and have no address.

### Callbacks

C code can call back into Strada using closures:

```c
// C side
// A Strada closure is a StradaValue*, not a bare C function pointer:
// invoke it with strada_closure_call(closure, argc, args...).
// (For C APIs that need a real function pointer, see c::callback above.)
void process_with_callback(StradaValue *data, StradaValue *cb) {
    // Process data
    StradaValue *result = strada_closure_call(cb, 1, data);
    // Use result
    strada_decref(result);
}
```

```strada
# Strada side
my scalar $callback = func (scalar $val) {
    return $val * 2;
};

# Pass to C function
process_with_callback($data, $callback);
```

### Memory Management

When working with C:

```c
// Creating values that Strada will own
StradaValue* create_data() {
    StradaValue *arr = strada_new_array();
    strada_array_push_take(arr->value.av, strada_new_int(1));
    strada_array_push_take(arr->value.av, strada_new_int(2));
    return arr;  // Strada takes ownership, will free later
}

// Borrowing values (don't free)
void process_data(StradaValue *data) {
    // Use data, don't free it
    int64_t val = strada_to_int(data);
}

// Taking ownership (must free or return)
void consume_data(StradaValue *data) {
    // Use data
    strada_decref(data);  // Explicitly release
}
```

### Thread Safety

```c
// Reference counting is thread-safe
void thread_func(void *arg) {
    StradaValue *val = (StradaValue*)arg;
    strada_incref(val);  // Take a reference

    // Use val...

    strada_decref(val);  // Release reference
}
```

### Error Handling

```c
// Return undef on error
StradaValue* safe_divide(StradaValue *a, StradaValue *b) {
    int64_t divisor = strada_to_int(b);
    if (divisor == 0) {
        return strada_new_undef();
    }
    return strada_new_int(strada_to_int(a) / divisor);
}
```

```strada
my scalar $result = safe_divide(10, 0);
if (!defined($result)) {
    say("Division failed");
}
```

---

## Best Practices

### 1. Check for Errors

```strada
my int $lib = core::dl_open("libfoo.so");
if ($lib == 0) {
    die("Failed to load: " . core::dl_error());
}

my int $func = core::dl_sym($lib, "function");
if ($func == 0) {
    core::dl_close($lib);
    die("Symbol not found: " . core::dl_error());
}
```

### 2. Create Wrapper Functions

```strada
package MyLib;

my int $lib = 0;
my int $fn_add = 0;
my int $fn_greet = 0;

func init() int {
    $lib = core::dl_open("./libmylib.so");
    if ($lib == 0) {
        return 0;
    }

    $fn_add = core::dl_sym($lib, "my_add");
    $fn_greet = core::dl_sym($lib, "my_greet");

    return 1;
}

func cleanup() void {
    if ($lib != 0) {
        core::dl_close($lib);
        $lib = 0;
    }
}

func add(int $a, int $b) int {
    return core::dl_call_int_sv($fn_add, [$a, $b]);
}

func greet(str $name) str {
    return core::dl_call_str_sv($fn_greet, [$name]);
}
```

### 3. Use Type-Safe Wrappers in C

```c
// Good: Type-safe wrapper
StradaValue* safe_add(StradaValue *a, StradaValue *b) {
    if (!a || !b) return strada_new_undef();
    // Integers are normally tagged pointers: never read ->type or ->value
    // without checking STRADA_IS_TAGGED_INT() first.
    int a_is_int = STRADA_IS_TAGGED_INT(a) || a->type == STRADA_INT;
    int b_is_int = STRADA_IS_TAGGED_INT(b) || b->type == STRADA_INT;
    if (!a_is_int || !b_is_int) {
        return strada_new_undef();
    }
    return strada_new_int(strada_to_int(a) + strada_to_int(b));
}
```

### 4. Document Memory Ownership

```c
/**
 * Creates a new array with the given values.
 * @return New StradaValue* - caller takes ownership
 */
StradaValue* create_array(void);

/**
 * Processes data without modifying it.
 * @param data Borrowed reference - do not free
 */
void process_data(StradaValue *data);
```

### 5. Link with rdynamic for Callbacks

```bash
# Required for C code to call back into Strada runtime
gcc -rdynamic -o program program.c runtime/strada_runtime.c \
    -Iruntime -ldl -lm
```

---

## Complete Example: OpenSSL Wrapper

### C Library (ssl_wrapper.c)

```c
#include "strada_runtime.h"
#include <openssl/ssl.h>
#include <openssl/err.h>

static int initialized = 0;

int64_t ssl_init(void) {
    if (!initialized) {
        SSL_library_init();
        OpenSSL_add_all_algorithms();
        SSL_load_error_strings();
        initialized = 1;
    }
    return 1;
}

int64_t ssl_connect(StradaValue *host_sv, StradaValue *port_sv) {
    char *host = strada_to_str(host_sv);   // allocated copy - must free
    int port = (int)strada_to_int(port_sv);

    // Create connection...
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    // ... setup and connect ...
    free(host);

    return (int64_t)ctx;  // Return handle
}

char* ssl_read(StradaValue *handle_sv, StradaValue *len_sv) {
    SSL *ssl = (SSL*)strada_to_int(handle_sv);
    int len = (int)strada_to_int(len_sv);

    char *buffer = malloc(len + 1);
    int bytes = SSL_read(ssl, buffer, len);
    buffer[bytes] = '\0';

    return buffer;
}

void ssl_close(StradaValue *handle_sv) {
    SSL *ssl = (SSL*)strada_to_int(handle_sv);
    SSL_shutdown(ssl);
    SSL_free(ssl);
}
```

### Build

```bash
gcc -shared -fPIC -o libssl_wrapper.so ssl_wrapper.c \
    -I/path/to/strada/runtime -lssl -lcrypto
```

### Strada Wrapper (lib/ssl.strada)

```strada
package ssl;

my int $lib = 0;
my int $fn_init = 0;
my int $fn_connect = 0;
my int $fn_read = 0;
my int $fn_close = 0;

func _load() int {
    if ($lib != 0) {
        return 1;
    }

    $lib = core::dl_open("lib/ssl/libssl_wrapper.so");
    if ($lib == 0) {
        return 0;
    }

    $fn_init = core::dl_sym($lib, "ssl_init");
    $fn_connect = core::dl_sym($lib, "ssl_connect");
    $fn_read = core::dl_sym($lib, "ssl_read");
    $fn_close = core::dl_sym($lib, "ssl_close");

    return 1;
}

func init() int {
    if (!_load()) { return 0; }
    return core::dl_call_int($fn_init, []);
}

func connect(str $host, int $port) int {
    if (!_load()) { return 0; }
    return core::dl_call_int_sv($fn_connect, [$host, $port]);
}

func read(int $handle, int $len) str {
    return core::dl_call_str_sv($fn_read, [$handle, $len]);
}

func close(int $handle) void {
    core::dl_call_void_sv($fn_close, [$handle]);
}
```

### Usage

```strada
use ssl;

func main() int {
    ssl::init();

    my int $conn = ssl::connect("example.com", 443);
    if ($conn == 0) {
        die("Connection failed");
    }

    # ... send request ...

    my str $response = ssl::read($conn, 4096);
    say($response);

    ssl::close($conn);
    return 0;
}
```

---

## See Also

- [Runtime API](RUNTIME_API.md) - Complete C API reference
- [Examples](EXAMPLES.md) - More FFI examples
- [Perl Integration](PERL_INTEGRATION.md) - Calling Perl from Strada
