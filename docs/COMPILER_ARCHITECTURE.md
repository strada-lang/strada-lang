# Strada Compiler Architecture

## Overview

Strada uses a two-stage compilation process:

```
Strada Source (.strada)
        │
        ▼
┌───────────────────┐
│  Strada Compiler  │  ← Self-hosting (written in Strada)
│    (./stradac)    │
└───────────────────┘
        │
        ▼
   C Source (.c)
        │
        ▼
┌───────────────────┐
│   C Compiler      │
│   (gcc/clang)     │
└───────────────────┘
        │
        ▼
 Native Executable
```

## Bootstrapping Process

The Strada compiler is **self-hosting**, meaning it's written in Strada itself. This creates a bootstrapping challenge: how do you compile a compiler written in a language that doesn't have a compiler yet?

```
┌─────────────────────┐
│  Bootstrap Compiler │  Written in C (~6,100 lines)
│  (bootstrap/stradac)│  FROZEN - no longer modified
└──────────┬──────────┘
           │ compiles
           ▼
┌─────────────────────┐
│ Self-Hosting Compiler│  Written in Strada (~37,100 lines)
│    (./stradac)      │  PRIMARY - all development here
└──────────┬──────────┘
           │ compiles
           ▼
┌─────────────────────┐
│  Your Strada Code   │
└─────────────────────┘
```

**The bootstrap compiler is frozen.** All new features and bug fixes should be made to the self-hosting compiler (`compiler/*.strada`), not the bootstrap compiler.

## Compiler Components

### 1. Bootstrap Compiler (`bootstrap/`) - FROZEN

The bootstrap compiler is written in C. It exists only to compile the self-hosting compiler and should not be modified for new features.

| File | Lines | Description |
|------|-------|-------------|
| `lexer.c/h` | ~600 | Tokenizer |
| `parser.c/h` | ~1,350 | Recursive descent parser |
| `ast.c/h` | ~1,150 | AST node definitions |
| `codegen.c/h` | ~2,850 | C code generator |
| `main.c` | ~120 | Entry point |

**Total: ~6,100 lines of C**

### 2. Self-Hosting Compiler (`compiler/`) - PRIMARY

The self-hosting compiler is written in Strada. This is where all development happens.

| File | Lines | Description |
|------|-------|-------------|
| `AST.strada` | ~1,200 | AST node types and constructors |
| `Lexer.strada` | ~2,450 | Tokenizer |
| `Parser.strada` | ~6,900 | Recursive descent parser |
| `Semantic.strada` | ~1,900 | Semantic analysis |
| `CodeGen.strada` | ~4,450 | C code generator (core) |
| `CodeGenBuiltins.strada` | ~9,050 | Built-in function code generation |
| `CodeGenExpr.strada` | ~5,900 | Expression code generation |
| `CodeGenStmt.strada` | ~4,750 | Statement code generation |
| `Main.strada` | ~460 | Entry point |

**Total: ~37,100 lines of Strada**

The self-hosting compiler is combined into a single `Combined.strada` file during build. The bootstrap compiler compiles that to `Combined_stage1.c`, which is built into a throwaway stage-1 compiler (`stradac_stage1`); the stage-1 compiler then recompiles `Combined.strada` into 25 C files (`compiler/shards/shard_NN.c`, with `--split-dir compiler/shards --split-main`), which are compiled in parallel at `-O0` (`STRADAC_OPT`; `make STRADAC_OPT=-O1` for a faster compiler) and linked into the final `./stradac`. A shard whose C did not change keeps its object, so an edit recompiles only the shards holding the changed functions. `compiler/Combined.c` (one file) is still made for `make quick` and `make update-bootstrap`.

### 3. Runtime Library (`runtime/`)

The runtime provides memory management, data structures, and built-in functions.

| File | Lines | Description |
|------|-------|-------------|
| `strada_runtime.c` | ~29,600 | Runtime implementation |
| `strada_runtime.h` | ~2,300 | Runtime header |

## Interpreter (Alternative Execution Path)

In addition to the compile-to-C pipeline, Strada includes an interpreter (`strada-interp`) with two backends:

```
Strada Source (.strada)
        │
        ▼
┌───────────────────┐
│  Lexer + Parser   │  ← Shared with compiler
└───────────────────┘
        │
        ▼
   AST (in memory)
        │
   ┌────┴─────────┐
   │              │
   ▼              ▼
CodeGen      Bytecode VM
(C out)     (strada-interp)
```

### Bytecode VM

The interpreter compiles the AST to bytecode, then executes it via a computed goto dispatch loop:

```
AST → Bytecode Compiler → Bytecode Instructions → VM Dispatch Loop
```

Key characteristics:
- **VMValue**: Tagged pointer representation (8 bytes) with zero-allocation integer arithmetic
- **Computed goto dispatch**: Uses GCC's computed goto extension for efficient opcode dispatch
- **`__C__` block JIT**: `__C__` blocks are compiled to `.so` files by gcc, cached in `~/.cache/strada/cblocks/` with 7-day LRU eviction
- **Performance**: 4-5x faster than Perl 5.38 on compute benchmarks

Source files:
- `interpreter/vm_compiler.c` - AST to bytecode compiler
- `interpreter/vm.c` - Bytecode dispatch loop
- `lib/Strada/Interpreter.strada` - Persistent VM session manager (shared with `use Eval;` and REPL)

### Powered by the interpreter:

- **`strada-interp`** - Standalone bytecode VM interpreter with REPL and `-e` (`interpreter/Main.strada`)
- **`Strada::Interpreter::eval_string()`** - Embedded VM eval from compiled programs (`use Eval;`)
- **`Strada::JIT::eval()`** - JIT eval (compiles to .so at runtime; uses the compile path, not the interpreter)

The interpreter supports the full language including closures, OOP, try/catch, regex, foreach, map/grep/sort, import_lib, and operator overloading. Async/await is not supported. See `docs/INTERPRETER.md` for details.

## Compilation Pipeline

### Stage 1: Lexical Analysis (Lexer)

Converts source code into tokens:

```strada
my int $x = 42;
```

Becomes:

```
[MY] [TYPE_INT] [DOLLAR] [IDENT:"x"] [ASSIGN] [INT_LITERAL:42] [SEMI]
```

**Token Types:**
- Keywords: `func` (or `fn`), `my`, `if`, `while`, `for`, `return`, `local`, etc.
- Types: `int`, `num`, `str`, `array`, `hash`, `void`, etc.
- Operators: `+`, `-`, `*`, `/`, `x`, `==`, `!=`, `&&`, `||`, etc.
- Delimiters: `(`, `)`, `{`, `}`, `[`, `]`, `;`, `,`
- Literals: integers, floats, strings, `TR_LITERAL` (transliteration `tr///` / `y///`)
- Identifiers: variable and function names
- Special: `LOCAL` token for `local` declarations

### Stage 2: Parsing (Parser)

Converts tokens into an Abstract Syntax Tree (AST):

```
Program
└── Function "main"
    ├── ReturnType: int
    ├── Params: []
    └── Body: Block
        └── VarDecl
            ├── Name: "x"
            ├── Type: int
            └── Init: IntLiteral(42)
```

**Parser Design:**
- Recursive descent parser
- Operator precedence climbing for expressions
- Three-token lookahead for complex constructs

**Precedence (lowest to highest):**
1. Assignment: `=`, `+=`, `-=`, `.=`
2. Logical OR: `||`
3. Logical AND: `&&`
4. Equality: `==`, `!=`, `eq`, `ne`
5. Relational: `<`, `>`, `<=`, `>=`, `lt`, `gt`, `le`, `ge`
6. Additive: `+`, `-`, `.`
7. Multiplicative: `*`, `/`, `%`
8. Repetition: `x` (string repeat)
9. Unary: `-`, `!`, `\`
10. Postfix: `->`, `[]`, `{}`

**Regex `/e` Flag:**

The `/e` modifier on substitutions (`s/pattern/expr/e`) causes the replacement to be evaluated as an expression rather than a literal string. The parser detects the `e` flag during regex parsing and marks the substitution node accordingly. CodeGen emits code that evaluates the replacement expression and converts the result to a string for substitution.

**Transliteration Parsing:**

The `tr///` and `y///` operators are handled by the lexer as `TR_LITERAL` tokens. The lexer reads the search list and replacement list directly (they are character lists, not regex patterns). The parser constructs a `NODE_TR` AST node containing the search characters, replacement characters, and modifier flags (`d`, `s`, `c`).

### Stage 3: Code Generation (CodeGen)

Transforms AST into C code:

**Strada:**
```strada
my int $x = 42;
say($x);
```

**Generated C:**
```c
StradaValue *x = strada_new_int(42);
strada_say(x);
```

**Key Transformations:**

| Strada | C |
|--------|---|
| `my int $x` | `StradaValue *x` |
| `42` | `strada_new_int(42)` |
| `"hello"` | `strada_new_str("hello")` |
| `$a + $b` (int) | `STRADA_MAKE_TAGGED_INT(STRADA_TAGGED_INT_VAL(a) + STRADA_TAGGED_INT_VAL(b))` |
| `$a + $b` (other) | `strada_new_num(strada_to_num(a) + strada_to_num(b))` |
| `$arr[$i]` | `strada_array_get(arr->value.av, strada_to_int(i))` |
| `$hash{"key"}` | `strada_hash_get(hash->value.hv, "key")` |
| `say($x)` | `strada_say(x)` |

## AST Node Types

### Declarations
- `NODE_PROGRAM` - Root node
- `NODE_FUNC` - Function definition
- `NODE_PARAM` - Function parameter
- `NODE_VAR_DECL` - Variable declaration

### Statements
- `NODE_BLOCK` - Code block
- `NODE_IF_STMT` - If/elsif(else if)/else
- `NODE_WHILE_STMT` - While loop
- `NODE_FOR_STMT` - For loop
- `NODE_RETURN_STMT` - Return statement
- `NODE_EXPR_STMT` - Expression statement
- `NODE_LAST` - Break (last)
- `NODE_NEXT` - Continue (next)
- `NODE_REDO` - Redo (restart iteration)
- `NODE_FOREACH_STMT` - Foreach loop
- `NODE_DO_WHILE_STMT` - Do-while loop

### Expressions
- `NODE_BINARY_OP` - Binary operation
- `NODE_UNARY_OP` - Unary operation
- `NODE_CALL` - Function call
- `NODE_VARIABLE` - Variable reference
- `NODE_INT_LITERAL` - Integer literal
- `NODE_NUM_LITERAL` - Number literal
- `NODE_STR_LITERAL` - String literal
- `NODE_ASSIGN` - Assignment
- `NODE_SUBSCRIPT` - Array subscript
- `NODE_HASH_ACCESS` - Hash access

### References
- `NODE_REF` - Create reference
- `NODE_DEREF_HASH` - Hash dereference
- `NODE_DEREF_ARRAY` - Array dereference
- `NODE_DEREF_SCALAR` - Scalar dereference
- `NODE_ANON_HASH` - Anonymous hash
- `NODE_ANON_ARRAY` - Anonymous array

### Closures
- `NODE_ANON_FUNC` - Anonymous function definition
- `NODE_CLOSURE_CALL` - Closure invocation (`$f->()`)

### Transliteration and Scoping
- `NODE_TR` - Transliteration operator (`tr///` / `y///`)
- `NODE_LOCAL_DECL` - Dynamic scoping declaration (`local $var = ...;`)

## Closure Implementation

### Anonymous Functions (Closures)

Anonymous functions are first-class values that can capture variables from their enclosing scope.

**Strada:**
```strada
my int $x = 10;
my scalar $f = func (int $n) { return $n * $x; };
say($f->(5));  # 50
```

**Generated C:**
```c
// Forward declaration: captures arrive as an array of capture cells
StradaValue* __anon_func_0(StradaValue ***__captures, StradaValue *n);

// In the enclosing function (x is boxed in a shared PerlaCell when captured):
StradaValue **__cell_x = strada_cell_alloc();
*__cell_x = strada_new_int(10);
StradaValue *f = strada_closure_new_shared((void*)&__anon_func_0, 1, 1, (StradaValue***[]){__cell_x}, (unsigned char[]){0});
strada_say(strada_closure_call(f, 1, strada_new_int(5)));

// Anonymous function definition:
StradaValue* __anon_func_0(StradaValue ***__captures, StradaValue *n) {
    return strada_new_num(strada_to_num(n) * strada_to_num((*__captures[0])));
}
```

### Capture Mechanism

Closures receive their captures through triple pointers. Captured lexical variables are boxed into shared refcounted `PerlaCell`s (`StradaValue **`), so scalars, arrays, and hashes all share true lexical bindings across closures and the enclosing scope:

1. **At closure creation**: Shared cells (or global storage pointers) and capture modes are passed to `strada_closure_new_shared()`
   - Each captured variable holds an incremented reference to the same `PerlaCell`, keeping the binding alive after the enclosing scope exits

2. **Function signature**: Anonymous functions receive captures as first parameter
   - `StradaValue ***__captures` - pointer to array of double pointers

3. **Capture access**: Variables are accessed through double dereference
   - `(*__captures[idx])` - dereference to get the actual StradaValue*

4. **Mutation**: Assignments to captured variables update the shared cell
   - `(*__captures[idx]) = new_value` - persists across calls and is immediately visible to the enclosing scope and sibling closures

### Capture Detection

During code generation, the compiler tracks:
- `in_anon_func` - Whether currently inside an anonymous function
- `anon_param_str` - Comma-separated list of parameter names
- `anon_local_str` - Comma-separated list of local variable names
- `anon_capture_str` - Comma-separated list of captured variable names
- `anon_capture_count` - Number of captured variables

When generating a variable reference inside an anonymous function:
1. Check if it's a parameter → use directly
2. Check if it's a local variable → use directly
3. Otherwise → it's a capture → emit `(*__captures[idx])`

### Closure Call Syntax

The `->()` syntax invokes a closure:

**Strada:**
```strada
my int $result = $closure->(arg1, arg2);
```

**Generated C:**
```c
StradaValue *result = strada_closure_call(closure, 2, arg1, arg2);
```

The runtime's `strada_closure_call` handles dispatching to the actual function with the correct number of arguments.

## Runtime System

### StradaValue Structure

All Strada values are represented as `StradaValue`:

```c
typedef enum {
    STRADA_UNDEF, STRADA_INT, STRADA_NUM, STRADA_STR, STRADA_ARRAY, STRADA_HASH,
    STRADA_REF, STRADA_FILEHANDLE, STRADA_REGEX, STRADA_SOCKET, STRADA_CSTRUCT,
    STRADA_CPOINTER, STRADA_CLOSURE, STRADA_FUTURE, STRADA_CHANNEL, STRADA_ATOMIC
} StradaType;

typedef struct StradaValue {
    StradaType type;
    int refcount;
    union {
        int64_t iv;               // Integer
        double nv;                // Number
        char *pv;                 // String
        StradaArray *av;          // Array
        StradaHash *hv;           // Hash
        struct StradaValue *rv;   // Reference (flat pointer to target)
        FILE *fh;                 // File handle
        void *ptr;                // C struct / pointer
    } value;
    size_t struct_size;           // string-length cache
    StradaMetadata *meta;         // blessed package, weak/tied flags (NULL usually)
} StradaValue;
```

### Tagged Integer Optimization

Integers are encoded directly in pointers using tagged pointer representation: `(value << 1) | 1`. When the low bit of a `StradaValue*` is set, the remaining 63 bits hold the integer value (range: -(2^62) to (2^62-1)).

```c
#define STRADA_IS_TAGGED_INT(sv)    ((uintptr_t)(sv) & 1)
#define STRADA_TAGGED_INT_VAL(sv)   ((int64_t)((intptr_t)(sv) >> 1))
#define STRADA_MAKE_TAGGED_INT(val) ((StradaValue*)((((intptr_t)(val)) << 1) | 1))
```

Key properties:
- **Zero heap allocation** for integer values
- **Immortal** -- `strada_incref()`/`strada_decref()` are no-ops for tagged ints
- `strada_new_int()` returns a tagged pointer, not a heap-allocated struct
- `strada_to_int()` extracts the value from either tagged or heap-allocated form
- All runtime functions that access `sv->type` must guard with `STRADA_IS_TAGGED_INT(sv)` first
- References to tagged ints are **unboxed** to heap values in `strada_ref_create()` (references need stable pointer targets)
- Supersedes the old small int pool (-1..255)

### Concat Key Skip-Intern Optimization

Hash keys built by concatenation (e.g., `"item_" . $i`) are typically unique, so interning them wastes time; such keys are stored without going through the intern table (`strada_hv_store_concat()`). `strada_intern_release()` handles both interned and non-interned keys transparently.

Combined with tagged integers, Strada achieves 3.4-3.5x faster performance than Python/Perl on hash-heavy integer workloads.

### Memory Management

Strada uses reference counting for heap-allocated values (strings, arrays, hashes, refs, nums). Tagged integers bypass reference counting entirely.

```c
// Increment reference count (no-op for tagged integers)
void strada_incref(StradaValue *sv);

// Decrement reference count, frees if zero (no-op for tagged integers)
void strada_decref(StradaValue *sv);
```

### Type Conversions

```c
int64_t strada_to_int(StradaValue *sv);
double strada_to_num(StradaValue *sv);
char* strada_to_str(StradaValue *sv);
int strada_to_bool(StradaValue *sv);
```

## Package System

### Module Resolution

When you write:
```strada
use Math::Utils;
```

The compiler searches, in order:
1. Paths given with `-L` on the command line
2. Paths from `use lib "..."` statements
3. Low-priority `-LL` paths (the `strada` driver passes its bundled `lib/` here, so the standard library modules are always found)

There is no implicit search of the current directory: a project-local module directory must be named with `use lib` or `-L`.

### Namespace Prefixing

Functions in packages get prefixed:

```strada
# In Math::Utils
func add(int $a, int $b) int { ... }
```

Generates:
```c
StradaValue* Math_Utils_add(StradaValue* a, StradaValue* b) { ... }
```

### Selective Imports

`use Math::Utils qw(add multiply);` is accepted and the names are recorded as the module's import list, but no unqualified aliases are generated: call module functions by their qualified name (`Math::Utils::add(1, 2)`).

### Import Calls and Function Attributes

Both are front-end rewrites into `BEGIN` blocks, so the VM and the code
generator see ordinary code:

- `use Mod LIST;`, when `Mod` defines `import`, adds a block that calls
  `Mod::import("PACKAGE", LIST)` at the `use` line (`use_import_block` in
  Parser.strada).
- `func f(...) :A :B(x) { }`: the lexer makes one `ATTR` token for
  `:NAME(text)` when `{` or another attribute follows; `parse_func_attrs`
  stores the texts and `attr_begin_block` adds, right after the function, a
  block that calls `PKG->MODIFY_CODE_ATTRIBUTES(...)` and dies on what it
  returns.

A unit without `main()` that is a module object, or links objects, does not
run these blocks from its constructor (constructors run in link order). It
emits `__strada_attr_apply`, registers it with `strada_attr_defer` and
marks its metadata `attrd:1`; the program runs the pending functions at the
start of `main()` (`attr_defer_mode` in CodeGenStmt.strada).

`--static-lib` passes `--archive-unit` to stradac: the unit then refers to
one function of every module object it links, so the linker keeps archive
members that are reached only through `use`.

## `__C__` Blocks

C code can be embedded directly using `__C__` blocks:

**Top-level block (includes, globals):**
```strada
__C__ {
    #include <math.h>
    static int helper(int a, int b) { return a + b; }
}
```

**Statement-level block (inline C):**
```strada
func c_add(int $a, int $b) int {
    __C__ {
        int64_t va = strada_to_int(a);
        int64_t vb = strada_to_int(b);
        return strada_new_int(va + vb);
    }
}
```

**Generated C:**
```c
StradaValue* c_add(StradaValue* a, StradaValue* b) {
    /* Begin __C__ block */
    int64_t va = strada_to_int(a);
    int64_t vb = strada_to_int(b);
    return strada_new_int(va + vb);
    /* End __C__ block */
}
```

Key points:
- Top-level blocks appear at file scope in generated C
- Statement-level blocks have access to Strada variables (as `StradaValue*`)
- Use `strada_to_int()`, `strada_to_str()` etc. to extract values
- Return `StradaValue*` using `strada_new_int()`, `strada_new_str()` etc.

## Build System

### Makefile Targets

| Target | Description |
|--------|-------------|
| `make` | Build self-hosting compiler (default) |
| `make quick` | Fast rebuild of `./stradac` using the existing `./stradac` (no bootstrap chain) |
| `make test-suite` | Run the full test suite (`t/run_tests.sh`) |
| `make run PROG=x` | Compile and run example with self-hosting compiler |
| `make run-bootstrap PROG=x` | Compile example with bootstrap compiler |
| `make examples` | Build all example programs |
| `make test` | Run runtime tests |
| `make test-selfhost` | Test self-compilation (stage 2) |
| `make clean` | Remove build artifacts |
| `make help` | Show all targets |
| `make info` | Show project info |

### Build Flow

```bash
# 1. Build everything (default)
make

# This does:
#   a. Build bootstrap compiler (C) if needed
#   b. Combine compiler/*.strada into Combined.strada
#   c. Compile Combined.strada to Combined_stage1.c using bootstrap
#   d. Build the throwaway stage-1 compiler (stradac_stage1) from it
#      (with tcc when tcc is installed, otherwise $(CC) -O0)
#   e. Stage 1 recompiles Combined.strada into 25 C files
#      (compiler/shards/shard_NN.c, --split-dir --split-main)
#   f. Compile the shards in parallel (gcc -O0, STRADAC_OPT) + link with
#      the runtime into ./stradac
#   g. Build the strada-driver binary behind the ./strada shim,
#      then the tools (tools/) and libraries (lib/)

# Fast edit/test loop while hacking on compiler/*.strada (needs an existing
# ./stradac; skips the bootstrap chain, so run a full `make` and
# `make test-selfhost` before committing):
make quick

# 2. Compile a program with self-hosting compiler
./stradac program.strada program.c
gcc -o program program.c runtime/strada_runtime.c -Iruntime -ldl -lm
./program

# Or use the shortcut:
make run PROG=program_name
```

### Adding New Features

To add new language features:

1. **Modify the self-hosting compiler** (`compiler/*.strada`)
2. Rebuild: `make`
3. Test: `make run PROG=your_test`

Do NOT modify the bootstrap compiler unless absolutely necessary for bootstrapping.

## Profiling Instrumentation

### Function-Level Profiling (`-p`)

When the `-p` flag is set, CodeGen wraps each function body with `strada_profile_enter()`/`strada_profile_exit()` calls that track call counts and cumulative wall-clock time. At program exit, a summary is printed to stderr.

### Line-Level Profiling (`--full-profile`)

The `--full-profile` flag enables comprehensive line-level instrumentation, similar to Perl's Devel::NYTProf. It implies `-g` (debug/line info).

**CodeGen behavior**: When full profiling is enabled, the code generator inserts a `strada_full_profile_line(file_id, line)` call before each statement. This records the source file, line number, and high-resolution timestamp.

**Runtime behavior**: The profiled program writes a binary `strada-prof.out` file on exit containing per-line execution counts and timing data.

**Report tools** (built by `make`, installed by `make install`):
- `strada-proftext` -- generates text reports (function summary + per-file line breakdown)
- `strada-profhtml` -- generates HTML reports with sortable tables and heat-colored source views

**Programmatic API**: `core::full_profile_start(file)` and `core::full_profile_stop()` allow enabling/disabling profiling at runtime for targeted analysis of specific code sections.

## Error Handling

Compile-time diagnostics are reported as `file:line[:col]: message` followed by the offending source line and a caret, and one run reports every error found (parse errors recover at function boundaries; semantic errors accumulate).

### Lexer Errors
- Unexpected character
- Unterminated string
- Invalid number format

### Parser Errors
- Unexpected token
- Missing semicolon
- Mismatched braces

### Runtime Errors
- Division by zero
- Array index out of bounds
- Undefined value access

## Compiler Optimizations

The self-hosting compiler applies several automatic optimizations during code generation:

- **Int arithmetic inlining**: When both operands of `+`, `-`, or `*` are `int`-typed expressions, the compiler emits direct tagged integer arithmetic (`STRADA_MAKE_TAGGED_INT(... + ...)`) instead of going through `strada_to_num()`/`strada_new_num()`. This avoids heap allocation entirely for integer math.
- **Inline accessor calls**: Zero-argument `has`-generated attribute accessors bypass method dispatch and inline a direct hash lookup.
- **Inline constructor for classes with `extends`**: The auto-generated `new()` constructor optimization (which inlines attribute setup instead of parsing variadic args at runtime) now works for classes that use `extends` to inherit from parent classes, not just base classes without parents.
- **Concat key optimization**: Hash keys built with `"prefix" . $i` use stack buffers and skip string interning.
- **Tagged integer constants**: Integer literals compile to `STRADA_MAKE_TAGGED_INT(N)` with zero heap allocation.
- **Int parameter skip**: Parameters declared as `int` skip `strada_incref`/`strada_decref`/`strada_cleanup_push`/`strada_cleanup_pop` since tagged integers are immortal (~8 fewer overhead calls per int-param function invocation).
- **Function return type tracking**: `expr_is_int_typed()` consults a `func_ret_int` lookup table to recognize `NODE_CALL` expressions that return `int`, enabling tagged int arithmetic for call results (e.g., `$sum += add3($a, $b, $c)`).
- **Int parameter type tracking**: Parameters declared as `int` are added to `int_vars`, so int arithmetic within the function body uses the direct tagged int path.
- **LTO at -O2+**: The `strada` driver adds `-flto` at `-O2` and above, and `-march=native` at `-O3`/`-Ofast`. LTO enables GCC to inline runtime functions (e.g., `strada_incref`, `strada_decref`, `strada_to_int`) across translation units, dramatically improving function call performance. A program that loads libraries (`import_lib`, `dlopen`, `tie`, the VM) is linked with `-rdynamic`, which exports every runtime function; it links the runtime's native code (`runtime/strada_runtime_native.o`, the runtime object without its LTO bitcode), since an LTO link would recompile the whole exported runtime (about 10 s). Its own code is still LTO-compiled.

## Future Improvements

1. **Optimization passes** - Dead code elimination, more constant folding
2. **Type checking** - done for files that say `use strict "types";` (mismatches are errors; `array<T>`/`hash<T>` element types). Class element types (`array<Dog>`) are checked too. Still open: nested element types, and using element types for unboxed storage
3. **LLVM backend** - Alternative to C generation

---

## File Map

```
strada/
├── stradac              # Self-hosting compiler executable (built)
├── Makefile             # Build system
├── README.md            # Project overview
│
├── bootstrap/           # C bootstrap compiler (FROZEN)
│   ├── lexer.c/h       # Tokenizer
│   ├── parser.c/h      # Parser
│   ├── ast.c/h         # AST definitions
│   ├── codegen.c/h     # Code generator
│   └── main.c          # Entry point
│
├── compiler/           # Self-hosting compiler (PRIMARY)
│   ├── AST.strada      # AST node types
│   ├── Lexer.strada    # Tokenizer
│   ├── Parser.strada   # Parser
│   ├── Semantic.strada # Semantic analysis
│   ├── CodeGen.strada  # Code generator (core)
│   ├── CodeGenBuiltins.strada # Built-in function codegen
│   ├── CodeGenExpr.strada     # Expression codegen
│   ├── CodeGenStmt.strada     # Statement codegen
│   ├── Main.strada     # Entry point
│   ├── Combined.strada # Combined source (generated)
│   ├── shards/         # Compiler C as 25 files + objects (generated)
│   └── Combined.c      # One-file C, for make quick (generated)
│
├── interpreter/        # Bytecode VM interpreter
│   ├── Main.strada    # Driver (REPL + file execution)
│   ├── vm_compiler.c  # AST to bytecode compiler
│   ├── vm.c       # Bytecode VM dispatch loop
│   └── Combined.strada # Combined source (generated)
│
├── runtime/            # Runtime library
│   ├── strada_runtime.c
│   └── strada_runtime.h
│
├── examples/           # Example programs
│   ├── test_simple.strada
│   └── ...
│
├── lib/               # Standard library modules
│   └── Strada/
│       ├── Interpreter.strada  # Interpreter library
│       └── JIT.strada          # JIT eval library
│
└── docs/              # Documentation
    ├── LANGUAGE_GUIDE.md
    ├── QUICK_REFERENCE.md
    ├── COMPILER_ARCHITECTURE.md
    └── RUNTIME_API.md
```

## Development Workflow

### Making Changes to the Compiler

1. Edit files in `compiler/*.strada`
2. Run `make` to rebuild `./stradac`
3. Test with `make run PROG=test_program`

### Testing Self-Compilation

The self-hosting compiler should be able to compile itself:

```bash
# Stage 1: Bootstrap compiles self-hosting compiler
make

# Stage 2: Self-hosting compiler compiles its own modules
make test-selfhost
```

### Debugging

If the self-hosting compiler has issues:

1. Compare output with bootstrap: `make run-bootstrap PROG=x`
2. Check generated C code in `compiler/shards/shard_NN.c` (`compiler/Combined.c` after `make quick`)
3. Add debug output with `say()` in compiler source
