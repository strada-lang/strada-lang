# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

Strada is a strongly-typed programming language inspired by Perl. It compiles to C, which is then compiled to native executables. The compiler is self-hosting (written in Strada itself).

## Related Projects

- **Cannoli** - Preforking web server and framework for Strada
  - Repository: https://github.com/strada-lang/cannoli

## Working Rules

- **Fix real bugs**, on both compiled code and the VM, even when other code may
  depend on them: Strada is not in production yet. Then check the projects
  built on Strada (comparing the C the old and new compiler generate for them
  finds dependents quickly).
- **Follow Perl** for lists and scalars; check against a real `perl`. Do not
  accept Perl syntax that would do nothing (bare `use strict;` is the one
  exception).
- **Every fix gets a regression test** in `t/bugfix_tests/`, and a leak test
  when it touches memory. A syntax change also needs the docs, the tree-sitter
  grammar and the editor files looked at.
- **Propose performance and VM changes before making them.** Bug fixes need no
  proposal.
- **Test at `-O0`**: `STRADAC_OPT=-O0` on every `make` call,
  `STRADA_DEFAULT_OPT=0` for the suites. Only `t/bench_gate.sh` uses `-O2`.

### The full gate

    t/gate.sh

Before every push, with nothing skipped (no `--cached`, no `QUICK`). It copies
the files as they are now (new ones too) to `~/.cache/strada/gate/tree`
(`GATE_DIR`), builds there and runs every step, so work can go on in this tree.
About 9 minutes on 16 cores; one gate at a time. Results:
`~/.cache/strada/gate/log/sum`, one log per step. It ends with `GATE PASSED` or
`GATE FAILED` (exit 1).

- Commit what was tested, then `t/gate.sh --tested`: says whether the full gate
  passed for exactly the files of that commit. Run it before the push.
- `--main` leaves out the slower checks, `--only STEP,STEP` runs some
  (`--list`); neither counts as the full gate.

| Step | What it runs |
|------|--------------|
| `build` | the compiler, interpreter, `lib/Eval.o`, tools and libs at `-O0` |
| `bench` | `t/bench_gate.sh` |
| `suite` | `t/run_tests.sh` |
| `vm`, `vmnojit` | `interpreter/test/run_tests.sh`, and with `--no-jit` |
| `leaks` | `t/leak_tests/run_leak_tests.sh` |
| `parity` | `t/examples_parity.sh --jit-both` |
| `selfhost` | `make test-selfhost` |
| `late`, `order` | `t/late_read_matrix`, `t/operand_order_matrix`: how operands are parsed or generated |
| `random` | `t/random_programs_test/gate.sh`: a fixed range of random programs; fails on a difference `known.txt` does not list |
| `hold` | `t/operand_hold_matrix`: how generated code holds values, the runtime's memory handling |

Not in it, run them after a change to their area: `t/random_programs_test/run.py`
with seeds nobody used (operand order, contexts, list building),
`interpreter/test/dz_check/` (object destruction in the VM),
`t/thread_server_test/` (threads, the VM's collector).

### Version and releases (2027-01-01, the user's decision: 0.9.0)

`VERSION` holds the number, nothing else does. `strada --version` prints
`strada 0.9.0 (14f7d22, 2027-01-01)`: in a source tree `tools/version-line.sh`
asks Git each time, `make install` writes the line to `$(INSTALL_LIB)/VERSION`.
It is not compiled into anything, so a new number does not make a project's
objects stale. Before 1.0 a change that can alter or break an existing program
raises the second number, fixes and speed the third. A release: `VERSION` and a
`CHANGELOG.md` section in one commit, the full gate, push, then an annotated tag
`vN.N.N` on that commit. Test: `t/t_version.sh`.

## Build Commands

```bash
./configure                 # Detect dependencies (MySQL, PostgreSQL, OpenSSL, etc.)
make                        # Build self-hosting compiler (./stradac) via full bootstrap chain
make quick                  # Fast compiler edit/test loop (~4s with tcc, ~30s without) — see below
QUICK=1 make test-suite     # Fast suite: tests via tcc, delegated builds at -O0 — see below
make DEV=1                  # Build everything at -O0 (fast compile, slower binaries)
make libs                   # Build libraries (DBI, crypt, ssl, readline)
make tools                  # Build tools (stradadoc, strada-soinfo, strada-proftext, strada-profhtml, etc.)
make run PROG=test_simple   # Compile and run an example program
make test                   # Test runtime system
make test-selfhost          # Verify self-compilation (stage 2)
make test-suite             # Run comprehensive test suite (269 tests)
make test-suite V=1         # Verbose test output
make examples               # Build all example programs
make install                # Install to /usr/local (or PREFIX=/path make install)
make clean                  # Remove build artifacts
```

### Fast Compiler Iteration (`make quick`)

A normal `make` runs the full bootstrap chain, which compiles the ~60k-line
generated C **twice** through gcc at `-O2` (once for the throwaway stage-1
compiler, once for the final), ~3.5 min each on a 2-core box — so a single edit
to `compiler/*.strada` costs ~7 min.

`make quick` collapses this to ~30s by using the **existing** `./stradac` to
recompile the compiler in place — one gcc pass at `-O0`, skipping the
bootstrap → stage-1 path entirely. Use it as the day-to-day edit/test loop. Two
caveats:

- It requires a working `./stradac` already on disk (run `make` once first).
- It does **not** exercise the frozen bootstrap or verify the self-host fixpoint.
  Before committing, run `make` (full bootstrap build) and `make test-selfhost`.

**tcc (2026-11)**: when `tcc` is on PATH, both throwaway compilers — `make quick`'s and
the stage-1 compiler of a full `make` — compile their generated C with tcc and
link with `$(CC)` (the `TCC_COMPILER` macro in the
Makefile): ~0.2s instead of ~20s of gcc `-O0`, so the `make quick` loop is ~4s and stage 1 builds in 0.3s instead of ~28s
(the stage-2 `Combined.c` it emits is byte-identical). Without
tcc it uses gcc `-O0` as before. The macro swaps only the anchored `#include`
line to `strada_runtime_tcc.h` (never a string literal — the compiler's own
source mentions the header name), treats tcc's "implicit declaration" WARNING as
a failure (a runtime function missing from `strada_runtime_tcc.h` would become
an implicit `int` → truncated pointer → a compiler that crashes at run time),
and falls back to gcc `-O0` on any tcc/link failure. If you see "tcc build
failed -- falling back", add the named prototype to `strada_runtime_tcc.h`.

**Build memory (2026-12-11)**: the final `./stradac` builds at `-O1` by default
since 2026-12-22 (`STRADAC_OPT`, Makefile; the user's decision). For development
and gates use `make STRADAC_OPT=-O0` (about 5 minutes faster); `make quick` is
always `-O0`. It was `-O0` by default from 2026-12-11 to 12-22. The level
`./stradac` was built at is recorded in `compiler/shards/built-level`; a `make`
that asks for another level rebuilds it (before, make saw an up-to-date
`./stradac` and kept the old level). So pass `STRADAC_OPT=-O0` to EVERY make
call of a development session (`make test-selfhost`, `make interpreter`,
`make lib/Eval.o`), or the next one rebuilds the compiler at `-O1`. gcc `-O1` on the generated `Combined.c` took 7.4 min and peaked
at 4.4 GB (Claude Code's low-memory reaper killed a gate there); `-O0` takes
about 15 s and 0.6 GB, and a full `make` peaks at 0.80 GB. The `-O0` stradac is
about 35% slower on its own 60k-line source and no slower in practice on small
programs; its output is byte-identical. Every gcc call that compiles generated C (the stradac and
interpreter front-end builds, and the driver's builds of user programs) passes
`--param ggc-min-expand=20 --param ggc-min-heapsize=32768`: gcc then collects
its own garbage more often, with the same machine code and about the same time
(`-O1` on `Combined.c`: 4.4 GB -> 2.5 GB; the interpreter front end at `-O1`:
0.92 GB -> 0.59 GB). The largest dispatch functions were split the same day
(170 helpers named `<function>_<branch>`, e.g. `gen_expression_regex_subst`,
`gen_binop_node_op_add`, `gen_builtin_g4_sprintf`): the largest generated
function went from 750 KB of C to 205 KB, gcc `-O0` on `Combined.c` from 15 s to
9 s, `-O1` from 442 s to 355 s, with unchanged compiler output. The `-O1` peak
barely moved (4.4 -> 4.1 GB): gcc holds the whole translation unit's optimized
bodies at once. Keep new code out of the big chains: add a helper per branch.

**The compiler is built as 25 C files (2026-12-11)**: stage 2 runs
`stradac_stage1 --split-dir compiler/shards --split-main` and the Makefile
compiles the shards in parallel (`STRADAC_JOBS`, default nproc; a sub-make,
since the shard list is in `compiler/shards/shards.txt`), objects in
`compiler/shards/obj<level>/`. `--split-main` lets the existing `--split-dir`
sharding (made for large `--shared` libraries) move package main's functions
out of `shard_00` and bucket them by a hash of the function name; without it
every package-main function stays in `shard_00`, as before. Use it only for
programs without file-level variables or `__C__` blocks outside functions.
`shard_00` keeps `main()`, the globals and init. Uncached `-O1` build: 335 s,
largest gcc 0.53 GB (single file: 355 s, 4.1 GB); `-O0`: about 11 s for the
shards on 2 cores. The `-O1` compiler compiles its own source in 5.2 s, the
`-O0` one in 7.4 s. A shard is rewritten only when its content changes, so a
compiler edit recompiles only the shards that hold changed functions.
`compiler/Combined.c` (one file) is now made only for `make quick` and
`make update-bootstrap`. stradac rejects `--split-main` without `--split-dir`.
The driver takes `strada --split-main` for any program (executables and
`--shared`, any `-O`): it passes `--split-dir <scratch>.shards --split-main`,
compiles the shards in parallel (`compile_shards`, shared with the automatic
large-`--shared` sharding) and links them; a shard whose content is unchanged
keeps its object. Errors with `--tcc`, `-c`, `--object`, `--static-lib`,
`--static`, `-M`; a program that uses `import_lib` is built as one file with a
warning (stradac drops `--split-dir` for it). Scans of the generated C for
link decisions (`dlopen`, tie) read the shards too (`gen_c_contains`). Test:
`t/split_main_test/run.sh`. Bootstrap trap found on the way: the frozen bootstrap
passes `split`'s pattern and string to the runtime swapped, so
`shard_c_idents` (CodeGen.strada) probes the order once (`split(",", "a,b")`).

**Builds use every core (2026-12-29)**: a plain `make` runs with `-j` of the
number of cores (`BUILD_JOBS`; an explicit `make -jN` wins; `make clean all`
stays in order), in the top directory, `interpreter/` and `vendor/pcre2/`.
Three steps are one large C file each (the runtime, the interpreter's front
end, `lib/Eval.o`): `tools/parallel-cc.sh` stands in for the compiler there
and has gcc optimize the file in parts (`-flto` to an intermediate file, then
`-flto=N -r` to one ordinary object). It compiles the plain way for clang,
`-O0`, `-g`, small files, fat LTO objects or when the parallel step fails
(with a message). Those objects are not byte-identical to a one-piece compile,
only equivalent; the compiler's shards and the runtime object user programs
link (`runtime/strada_runtime.o`) are compiled as before. A new target that
generates a file must be the prerequisite of whoever reads it: order in a
prerequisite list means nothing any more. Without ccache, 16 cores,
`STRADAC_OPT=-O0`: `make` 689 s -> 133 s, `make interpreter` 216 s -> 50 s.

**`QUICK` environment variable (opt-in; unset/empty/`0` = off)** — test-suite
shortcuts that change *what gets exercised*, so they are never the default:

- `QUICK=1 ./t/run_tests.sh` (or `QUICK=1 make test-suite`): implies
  `STRADA_TEST_TCC=1` (tests compile with tcc, link with gcc; gcc only for tests
  tcc can't compile) and `STRADA_DEFAULT_OPT=0` (the delegated `t/*/run.sh`
  scenarios build at `-O0` instead of `-O2`+LTO). ~35s vs ~85s+ warm. Explicit
  settings of either variable win. Run the suite without `QUICK` before committing.
- `STRADA_DEFAULT_OPT=0|1|2|3|s|fast` is a driver knob (`parse_args` in
  `tools/strada-driver.strada`): the opt level when no `-O` flag is given.

Unconditional (output-neutral) companions: the final `stradac` rule and the test
runner's gcc path compile and link as **two** commands, because ccache never
caches a command that links (the one-step forms were 100% cache misses). The
test runner compiles from inside its build dir on a relative file name — the dir
contains the run's PID, and an absolute path would defeat the cache.

Note also that the stage-1 compiler is throwaway (its only job is to regenerate
`Combined.c`), so it is now built at `-O0` (`FAST_CFLAGS`) regardless of `DEV`,
which roughly halves a clean `make` with no effect on the final compiler.

**Interpreter build (`make interpreter`, 2026-11)**: `interpreter/Makefile` compiles
`Combined.c`, `vm.c`, `vm_compiler.c` and the runtime as separate ccache-wrapped
objects (`interp_*.o`); the top-level target runs the sub-make with `-j$(nproc)`.
The generated front end (`Combined.c`) builds at `-O1` (gcc `-O2` on it took ~70s;
same trade as `STRADAC_CFLAGS`); the VM and runtime stay `-O2`. `DEV=1`/`QUICK=1`
→ `-O0` (~2s); override with `INTERP_FRONT_OPT=-O2`. The front-end object name
carries its opt level (`interp_Combined-O1.o`), so switching levels never reuses a
stale object. Note `make interpreter` depends on `stradac`, so after a
`compiler/*.strada` edit it first runs the FULL bootstrap. The fast loop after a
compiler edit is `make quick && make -C interpreter -j2 QUICK=1` (~9s). Compiled
Strada programs are unaffected by any of this.

### Configure Script

```bash
./configure                    # Detect all available libraries
./configure --with-mysql       # Require MySQL (fail if not found)
./configure --without-postgres # Skip PostgreSQL
./configure --prefix=/opt      # Set installation prefix
./configure --without-cycle-gc # Compile out the automatic cycle collector (default on)
./configure --without-arena    # Compile out the request arena (default on)
./configure --without-epoll    # Disable the epoll event loop (Async::Loop; Linux-only, auto-detected)
```

Detected libraries: MySQL, SQLite, PostgreSQL, libcrypt, OpenSSL, PCRE2, readline, zlib, libusb

**macOS / OpenSSL (2026-06)**: Apple ships LibreSSL and no OpenSSL headers in the
SDK, so OpenSSL comes from Homebrew (`brew install openssl@3`), kept *keg-only*
(off the default include/lib path). `./configure` detects it via `brew --prefix
openssl@3` and sets `SSL_CFLAGS=-I<prefix>/include`, `SSL_LIBS=-L<prefix>/lib
-lssl -lcrypto`. The driver injects `STRADA_SSL_CFLAGS` into the `lib/ssl`
compile (so the `#include <openssl/ssl.h>` __C__ block resolves) and adds the
`-L` dir for any ssl/crypto `link_lib` (so the keg-only libs link). Without
OpenSSL, `make` skips `lib/ssl` cleanly (the SSL lib build is gated on
`HAVE_SSL`). All of this is no-op on Linux, where OpenSSL is on the default path.

Memory-management features (compile-time, default on): cycle collector (`--with/--without-cycle-gc`), request arena (`--with/--without-arena`). See "Memory Management and Leak Detection" below.

## Compilation

```bash
# One-step compilation (recommended)
./strada input.strada           # Creates ./input executable
./strada -r input.strada        # Compile and run
./strada -c input.strada        # Keep the generated .c file
./strada -g input.strada        # Include debug symbols
./strada --shared mylib.strada  # Create shared library (mylib.so)
./strada --static-lib mylib.strada  # Create static library (mylib.a)
./strada --tcc input.strada     # Compile with tcc (fast, unoptimized), link with $CC
./strada --split-main input.strada  # Write the C as up to 25 files, compile them in parallel
./strada --no-pch input.strada      # Do not use the precompiled runtime header (see "Precompiled runtime header")
./strada --full-profile input.strada  # Line-level profiling (writes strada-prof.out)

# Optimization levels (passed through to gcc)
./strada -O2 input.strada            # Enables -flto (link-time optimization)
./strada -O3 input.strada            # Enables -flto and -march=native
./strada -Ofast input.strada         # Enables -flto and -march=native

# Two-step compilation (manual)
./stradac input.strada output.c
gcc -o output output.c -Iruntime $(./strada --embed-ldflags)
```

**LTO (Link-Time Optimization)**: At `-O2` and above, the `strada` script automatically adds `-flto` to the gcc invocation, enabling cross-function inlining across the generated C code and the runtime. At `-O3` and `-Ofast`, `-march=native` is also added for CPU-specific tuning. This dramatically improves function call performance by allowing GCC to inline small runtime functions.

**LTO link cost and the GCC 15 cache (2026-11-19)**: an `-O2` link spends
1-3.5 s recompiling, at `-O2`, the 100-200 runtime functions the program
reaches; reading the runtime's bitcode takes 0.05 s. Flags don't change that
(partitioning, `-flto=1`, uncompressed bitcode and gold were all within a few
percent, and smaller partitions were slower), and splitting the runtime into
per-feature objects would not either, since LTO already discards unreachable
code cheaply. Linking `-O2` against the runtime's native code instead costs
~10% more instructions (median over the benchmarks; hotpaths 22%), so `-O2`
keeps LTO. With GCC 15+, the driver adds `-flto-incremental=DIR`
(`lto_incremental_flag` in tools/strada-driver.strada; GCC major version
parsed from the `--version` probe `cc_is_clang` already runs), so rebuilds
reuse unchanged LTRANS partitions. Cache: `$STRADA_LTO_CACHE_DIR`, default
`$XDG_CACHE_HOME/strada/lto` (~/.cache/strada/lto), created 0700;
`STRADA_LTO_CACHE=0` disables it. GCC 13 (this dev box) is unaffected, so
the GCC 15 path was tested with a fake compiler reporting version 15.

**Library-loading programs link the runtime's native code (2026-12-11)**: a
program the driver links with `-rdynamic` (it uses `import_lib`, `dlopen`,
`tie` or the VM) exports every runtime function, so an `-O2` LTO link
against the runtime's bitcode recompiled the WHOLE runtime: about 10 s on
the 2-core dev box for any such program, a hello world included
(strada-driver's own `-O2` build 15.7 s -> 7.8 s with the change). Those
links now use `runtime/strada_runtime_native.o`, `strada_runtime.o` without
its `.gnu.lto_*` sections (`objcopy`; the Makefile makes it next to the
runtime object, `make install` installs it, and the driver's
`runtime_native_obj` remakes it when missing or older, falling back to the
bitcode object with an info line). The program's own code is still LTO
compiled; only the runtime is no longer inlined into it. Instruction counts,
benchmarks built as `-rdynamic` hosts, native against bitcode runtime:
bench_oop_so +2.1%, bench_binary_trees +3.7%, bench_hotpaths +0.5%, bench_oop -0.7%,
bench_closures -1.0%. Large programs gain little: Cannoli's link is
dominated by its own 4.8 MB of C (135 s -> 133 s). Dropping LTO altogether
for such programs is slower for large ones: LTO partitions the program's own
code over the cores (Cannoli 157 s with LTO, 189 s without). Ordinary
programs keep the bitcode runtime. Test: `t/native_runtime_link_test/run.sh`.

**`-fno-lto` at `-O0`/`-O1`/`-Os` (fast dev links, 2026-06)**: the precompiled `runtime.o` is built `-ffat-lto-objects` (native code **and** LTO bitcode) so `-O2+` user builds can cross-inline it. But that bitcode means the *linker* invokes the LTO plugin (`lto1`) even on a non-optimizing `-O0` build — ~0.55s of pure overhead. So at non-LTO opt levels the driver now passes `-fno-lto` explicitly, making the link use the runtime's native code instead: a small/dev build's link drops ~0.57s → ~0.03s (`strada -O0 hello`: 0.59s → 0.04s, competitive with `go build`). No effect on `-O2+` (which still LTO). The link, not stradac or even gcc's compile, was the dominant cost of small builds.

**`--tcc` (fast compile)**: Compiles the generated program with `tcc` (the Tiny C Compiler — ~10x faster than gcc, especially on large programs, at the cost of unoptimized output) and links the resulting object with `$CC`. Two constraints force this split: tcc can't parse the system headers the main runtime header pulls in (so the generated C's `#include` is swapped to the stripped `runtime/strada_runtime_tcc.h`, the same header the JIT uses), and tcc's own linker can't relocate the gcc-built runtime object — so `$CC` links the tcc-produced object against the full (gcc-built) runtime. Runtime features are fully preserved; only the program's own code is unoptimized. Good for edit/run iteration. Applies to executables and `--shared` (tcc compiles a PIC object, `$CC` links the .so — plus a `$CC`-compiled constructor shim, because tcc SILENTLY DROPS `__attribute__((constructor))` and the .so's `__strada_init_globals` would otherwise never run at dlopen: globals undef, OOP dispatch broken, build still succeeds; regression test `t/tcc_shared_test/run.sh`); `--object`/`--static-lib`/`--static` ignore it with a warning and compile with `$CC` (their outputs must match the gcc-built runtime ABI / bundle the runtime from source). `runtime/strada_runtime_tcc.h` must stay struct-for-struct in sync with `strada_runtime.h` (it shares the runtime ABI at run time).

**`--tcc -M` (module objects by tcc, 2026-12-22)**: `strada --tcc -M Mod.strada`
compiles the module object with tcc (it used to warn and use `$CC`). What
stopped it before was not tcc: glibc's `<sys/cdefs.h>` has
`#define __attribute__(xyz)` for any compiler that is not gcc, so under tcc
every attribute in the generated C vanished: weak declarations became strong
(the optional `__Pkg_oop_init` hooks), the `.strada_meta` section a consumer
reads was not made, and the constructor was dropped. tcc 0.9.27 honours all
three. For these builds the driver passes `-DSTRADA_TCC_ATTRS`, and the end of
`strada_runtime.h` then does `#undef __attribute__` (after the header's own
declarations). The one attribute tcc cannot parse is `unused` on a label:
generated redo labels are `LABEL: STRADA_LBL_UNUSED;` (empty under tcc).
tcc runs with `-Werror`; when it fails (typically a `__C__` block calling a
function from a header the tcc runtime header leaves out, like `snprintf`),
the driver says so and compiles that module with `$CC`. The object is written
under a temporary name and renamed. Plain `--object`, `--static-lib` and
`--static` still use `$CC`. The older tcc paths (stage 1, `--tcc` programs
and `--shared`, the JIT) do not define `STRADA_TCC_ATTRS` and keep their
workarounds (constructor shim, `objcopy --weaken-symbol`). The code is
unoptimized and nothing optimizes it at link time: development builds.
One evilcrm module (439 KB of C): gcc `-O0` 0.57 s, tcc 0.04 s. evilcrm full
`make` with every object older than the compiler, ccache off: 26.3 s with gcc,
13.2 s with tcc (8 s of that is stradac; one of 47 modules falls back to gcc);
its smoke test passes. Test: `t/tcc_shared_test/run.sh`.

## Architecture

### Dual Compiler System

```
Bootstrap Compiler (C)     →  bootstrap/stradac  (FROZEN - do not modify)
        ↓ compiles
Self-Hosting Compiler      →  ./stradac          (PRIMARY - all development here)
        ↓ compiles
Your Strada Programs
```

**Critical**: The bootstrap compiler (`bootstrap/`) exists only to compile the self-hosting compiler. All new features and bug fixes go in `compiler/*.strada`.

**Bootstrap memory fix (2026-11-18)**: the stage-1 compiler (the bootstrap's C
for the compiler, built with tcc) leaked so much that compiling
`Combined.strada` peaked near 5 GB; Claude Code's low-memory reaper killed
background builds. Its peak is now 0.77 GB; the self-built `./stradac`
needs 0.78 GB. (A note here used to say a full `make` peaked at 0.76 GB: that
was measured with the gcc step served from ccache. Uncached, gcc `-O1` on
`Combined.c` peaked at 4.4 GB; see "Build memory" above.) Stage 1 produces a byte-identical `Combined.c`. Changes in
`bootstrap/codegen.c` (ownership fixes only, no language changes):
- Every declared local owns its value: a borrowed initializer is increfed
  (`gen_decl_init`), and untracked declarations are recorded (`is_struct ==
  2`) so the innermost one decides `scope_is_tracked`.
- `$x = v` on a tracked local releases the old value.
- Owned values go into hashes with `strada_hash_set_take`.
- `foreach` bodies get their own scope, and a fresh list is released after
  the loop.
- `keys`/`values` of `%{$r}` read the hash in place, without copying it.
- `expr_is_owned` knows `%{}`/`@{}` copies and the builtins that return fresh
  values.
- String-builtin arguments go through `gen_str_arg`, which uses the runtime's
  `strada_to_str_take` for owned temporaries.

Making every local own its value was required: once stores stopped leaking,
borrowed aliases (`my $old = $h{k}; $h{k} = ...`) would otherwise dangle.

Second round (same day):
- Parameters own their values: non-main functions incref each parameter on entry and track it. Returns hand the caller a reference (`strada_incref` for a borrowed return value), and a non-void function falls through to `return strada_new_undef()`.
- `expr_is_owned` counts calls to this program's non-void functions, which excludes names in `bootstrap_builtin_names[]`. It also counts `sys::`/`core::` builtins and a longer list of fresh-value builtins.
- An expression statement whose owned call result is unused is released.
- `next`/`last` release the loop body's tracked locals (`emit_loop_exit_cleanup`). An early `return` also releases active foreach variables and owned foreach lists.
- `{ }`/`[ ]` literals release their owned values after construction.
- Conversions release owned arguments: `gen_str_arg` (`strada_to_str_take`) and `gen_conv_arg` (`strada_to_int`/`_num`/`_bool`).
- Each owned computed argument of a builtin is evaluated into a temporary and released after the call. This wrapper is at the top of `NODE_CALL` in `gen_expression`.
- `sb_append` releases an owned text argument.
- Void builtins (`delete`, `sb_*`) yield `strada_undef_static()`.
- About 0.6 MB still leaks per Lexer.strada compile, in small AST-walker sites.

### The `strada` Driver: Thin Shim + Compiled Driver (2026-06)

The `strada` command is a **~15-line bash shim** plus a **compiled Strada
program**, `tools/strada-driver.strada` → the `strada-driver` binary. The
shim does only what bash does well — find its own directory, source
`config.sh`, set the env contract — then `exec`s the driver. Everything else
(arg parsing, the preprocessor/compiler/linker orchestration, `--shared` /
`--object` / `--static-lib` / `--static` / `--tcc` paths, module-cache
warming, `-M`, `--repl`/`--script`/`--doc` hand-off) is Strada.

- **Env contract** (shim → driver): `STRADA_HOME` (lib/home root — `runtime/`,
  `lib/`, `stradapp`, `config.sh`), `STRADA_BIN` (binaries — `stradac`,
  `strada-jit`, `stradadoc`, `strada-interp`), `STRADA_SHIM` (the shim's own
  path, for sub-builds: `-M` directory walk, module-cache warmer). Dev tree:
  HOME = BIN = repo root. Installed: HOME = `<prefix>/lib/strada`, BIN =
  `<prefix>/bin` (the `install` rule patches the shim's two default lines).
- **Subprocess calls use `core::system_argv` / argv ARRAYS, not shell strings**
  — no quoting hazards. `system_argv` returns `WEXITSTATUS` directly (`== 0`
  is success; unlike `core::system`, which returns the raw waitpid status
  needing `>> 8`). The repl/script/doc/run-after "exec" hand-offs use
  system_argv + `core::exit($rc)` (fork+wait, behaviorally identical to exec
  for a one-shot CLI; `exec_argv` isn't in the Semantic builtin table).
- **A few probes are still `/bin/sh` strings** (`core::qx`/`core::system`): the
  `$CC --version` detection and the `link_lib` availability check. These
  interpolate `@CC` (from the `CC` env var). Two guards keep that injection-safe
  (CWE-78): (1) `setup()` rejects any `CC` token containing a shell
  metacharacter (`has_shell_meta`: `; | & $ ` ` ( ) < > \n \r`) — a real
  compiler command never has these; and (2) the probe sinks `sq()`-quote every
  token (`join(" ", map { sq($_) } @CC)`). The actual compile/link uses argv
  (`system_argv`), not these strings. When adding a probe, prefer argv; if a
  shell string is unavoidable, `sq()` every interpolated value. Regression:
  `t/codegen_escape_test/run.sh`.
- **Build** (`make strada-driver`): built directly with `stradac` + `$(CC)`,
  NOT via the `strada` shim (which would be circular — the shim execs this
  binary). The driver has no `use`/`-D`, so emit-C-then-link suffices. It is
  a dependency of `all`. `strada-driver` is gitignored (a build artifact).
- **Self-reference gotcha**: the driver greps the generated C for link
  markers (`__STRADA_OBJECT_FILES__:` etc.). Its OWN source mentions those
  tokens, so they're assembled from a variable tail (`"__STRADA_OBJECT_FILES__" . $COLON`)
  to keep the contiguous token out of its generated C — otherwise the
  compiling driver mis-greps its own string literals.
- **Strada-isms the rewrite surfaced — now FIXED** (list-flatten + `our`
  codegen, see CLAUDE_DEEP_DIVE.md "Perl-style list flattening"): the driver
  originally worked around three compiler
  bugs that have since been fixed: (1) `push`/element-set to an `our` array/
  hash from a function not persisting (an init-form bug — the container was
  mis-created); (2) literal sublists `(@g, ("a","b"))` not flattening; (3)
  array-returning calls `(@g, f())` not flattening. The driver's manual
  `@g = (@g, x)` accumulation style still works and is harmless. Spread
  `...@arr` works only in function-CALL arguments, not list literals.

The original ~1400-line bash wrapper lives in git history before this change.

### Self-Hosting Compiler Source (`compiler/`)

| File | Purpose |
|------|---------|
| AST.strada | AST node definitions |
| Lexer.strada | Tokenizer (note: `$q`, `$qq`, `$qw` are valid variable names, not quote operators after sigils) |
| Parser.strada | Recursive descent parser |
| CodeGen.strada | C code generator |
| Main.strada | Entry point |

These files are concatenated into `Combined.strada` during build, compiled to `Combined.c` by the bootstrap compiler, then linked with the runtime to produce `./stradac`.

### Runtime (`runtime/`)

- `strada_runtime.c/h` - C runtime library providing StradaValue type, reference counting, built-in functions
- All Strada programs link against this runtime

### Compilation Pipeline

1. **Lexer**: Tokenizes source code
2. **Parser**: Builds AST via recursive descent with operator precedence climbing
3. **CodeGen**: Transforms AST to C code using StradaValue structures
4. **gcc**: Compiles generated C to native executable

## Language Essentials

### Type System

- Scalar types: `int`, `num`, `str`, `scalar` (generic)
- Composite types: `array`, `hash`
- Special: `void`, `undef`, `dynamic` (context-sensitive return)
- C interop: `int8`, `int16`, `uint8`/`byte`, `uint16`, `uint32`, `uint64`, `size_t`, `char`, `float`, `double`
- `int`-declared variables hold canonical integers: initializing or assigning a value the compiler can't prove int-typed coerces it (`strada_to_int` semantics — `my int $x = "12abc"` makes $x the integer 12), and `int`-returning functions coerce non-int return values the same way. `int` parameters are converted once at entry (`strada_int_param_coerce`: a
tag check, so integers pass through for free; VM: `OP_CAST_INT` in the
prologue), in named functions and closures -- a function that needs the
caller's text unconverted must declare the parameter `scalar` (the parser's
`ast_new_int_literal` does, for `0x...` literal text).
- Type annotations are optional in `my`/`our` declarations and function signatures. The sigil determines the default: `$` → `scalar`, `@` → `array`, `%` → `hash`. Return types default to `scalar` if omitted.
- **`use strict "types";`** (2026-11-23/24): from that line to the end of the file, the stage-0 mismatches below are compile ERRORS, and `num` -> `int` needs `int(...)` (`sem_types_ok`). The parser stamps `strict_types` on every function (methods, `private`/`async`/`fn`, `extern func` bodies, `before`/`after`/`around` modifiers), BEGIN/END block and `my`/`our` declaration; Semantic switches per function (`sem_set_strict`: ctx `strict_err`, and `strict_types` = pragma or CLI flag) and reports through `sem_type_diag`. Element types: `array<T>`, `hash<T>`, `hash<str, T>` with T = `int`/`num`/`str`/`scalar`/class (`parse_elem_types`; `<int>` without spaces arrives as one DIAMOND token, and the lexer treats `%` after `hash<T>` as a sigil). Declarations, parameters and return types carry `elem_type`/`elem_class`; the scope entry carries `elem_type`. Checked: list initializers, `$a[i] = v`, `$h{k} = v`, `@a = LIST`, `%h = (k => v)` and hash literal initializers (`sem_check_hash_literal`; the pair list arrives as a flat NODE_ANON_ARRAY with `is_list` 0), `push`/`unshift`, foreach variable type, array arguments, and `our` scalar initializers inside functions; element reads and `shift`/`pop` have the element type (`stage0_expr_type`). Compile-time only: storage and generated C are unchanged (without the pragma the generated C of every example is byte-identical). strada-interp links Semantic.strada and runs `semantic_analyze($ast, 0, 2)` on a second parse of a program FILE that has a strict function (`vm_program_has_strict`). Mode 2 is types-only (ctx `types_only`): `semantic_error` drops everything not raised through `sem_type_diag` and warnings are silent, because the VM accepts programs the compiler rejects (unqualified cross-package calls, short argument lists). `-e` code and the REPL are not checked. Typing details that avoid false errors: `%` is always `int`; a STR literal with `has_char_code` (one single-quoted character) types as `scalar`, since it is a character code where an int is wanted; a hash pair list is checked only when every element is a plain scalar expression (`(%base, k => 1)` shifts which positions are values). Found by adding the pragma to all 287 examples/lib files and the 63 VM tests: do that again after changing `stage0_expr_type`. Not done: nested element types, method calls on objects whose class is not known (below). **Class element types (2026-11-25, third change)**: `array<Dog>` / `hash<str, Dog>` are checked. Semantic carries a class element type as `1000 + N` (`sem_node_et`, `sem_et_class`, `sem_et_plain`; every read of a node's `elem_type` goes through `sem_node_et`). `sem_et_compat` compares container element types (two classes must be related in either direction; no int/num/str into a class container; a class into a plain container is not flagged); a single value is checked through `sem_value_class` (exact class: must be the class or a descendant). Classes are compared only when both are in `known_packages` and no function calls `inherit()` (`sem_classes_static`). Two classes are related when one inherits from the other or some class inherits from both (`sem_classes_related`). In a program with any `use overload`, `stage0_expr_type` types an operator with a scalar-typed operand as scalar (`sem_prog_has_overloads`): the result is whatever the overload returns (`my int $n = $vec . "x"` was a false error). `sem_recv_class` gives a class to `$a[i]`, `$h{k}`, `shift`/`pop` on a class container and to `Pkg::new(...)`; `my $v = EXPR` and foreach variables record it, so method calls on elements are checked. No corpus file uses a class element type, so the stamped sweep does not cover this: the tests are `ce*.strada` in `t/strict_types_test/run.sh`. **`our`/file-level/returned containers (2026-11-25, second change)**: `parse_our_decl` stamps `elem_type`; `sem_name_elem_type` reads a file-level variable's element type from the declaration the reference binds to (`resolve_global_decl_node`), never from the root scope entry, which is one per bare name for every package, sigil and redeclaration (`sem_scalar_decl_type` does the same for `$x` next to `@x`: that was a false error); function-level `our`, the file-level initializer loop and `local @x = LIST` check `@`/`%` initializers; a `return` in a function with `return_elem_type` is checked through `sem_check_elem_value` / `sem_check_hash_literal` with ctx `elem_where` naming the function's result; `sem_src_elem_type` gives the element type of a whole-container source (a variable, or a call to a function whose return type carries one) for initializers, `=`, `push`, foreach and array arguments. `analyze_expression` records the function-table key a call resolved to on the node (`sem_fn_key`, `sem_fn_pkg`); `sem_call_fn_info` uses it (with a by-name fallback for checks that run before the arguments are analyzed, like `sem_check_typed_push`), so `stage0_expr_type` now types unqualified-in-package, `Pkg::f()` and `::f()` calls (before, only a node name equal to the table key). That widening found three real `num`-into-`int` initializers in the sweep (lib/Forma, lib/Template/Plugins; those files have no pragma). A function-level `our @x;` without an element type stays unchecked. **Method calls (2026-11-25)**: `sem_recv_class` gives a receiver's class for `$self` (parameter 0 named `self` in a non-main package; may be a subclass), a variable declared `my $v = Pkg::new(...)` (`sem_ctor_class`: generated constructor, no constructor, or `fn_ctor_own_class`, which now lives in Semantic.strada), a typed catch variable (may be a subclass), a class-name string (`Pkg->m()`); the class is recorded on the scope entry (`obj_class`/`obj_exact`, `sem_note_obj_class`, only inside a function) and holds only if the function never writes the variable again (`sem_assigned_walk`, run at the top of `analyze_function` before analysis renames nodes: `=`, `++`, `\$v`, list assignment, foreach over an existing variable, any `__C__` block; by name). `sem_method_target` resolves the method along the MRO (`collect_mro_dfs` over the program's `inherits`, which includes roles) and gives up when the method has an `around` modifier or, for a may-be-subclass receiver, when any descendant resolves the name to another function. `sem_check_method_args` checks arguments against parameters 1.. (only a spread moves positions: method arguments are not flattened), `SUPER::m()` resolves from the current package's parents, `stage0_expr_type` gives a method call its declared return type (void counts as scalar), and `sem_check_ctor_args` checks `Pkg::new(k => v)` against `has_attrs` types along the MRO for generated constructors. `sem_node_one_value` is the shared "stands for exactly one value" test (`%{$r}` / `@{$r}` are NODE_DEREF_SCALAR with a sigil; `$r->{k}` is NODE_DEREF_HASH); the hash-literal check uses it too (`(%$base, k => 1)` was a false error). Method-call nodes carry no line, so diagnostics fall back to `cur_stmt_line`. Unchecked: objects from parameters, calls, containers, file-level variables, `Pkg->new`, runtime `inherit()`. Sweep result: 661 typed-parameter checks and 188 attribute checks on outside projects (cannoli, s4, evilcrm, ...) with no new errors; in-repo 345/86 with only the deliberate mismatches of `t/bugfix_tests/typed_coercions_r20.strada`. The tree-sitter grammar knows `use strict [STRING];` and `type_arguments` (`array<int>`, `hash<str, T>`); `src/parser.c` was regenerated with tree-sitter-cli 0.27.2 (ABI 15) and the corpus sweep is clean. Bare `use strict;` is accepted as a no-op (the user's decision, 2026-11-24: "strada is strict by default"); it does not enable type checking. Example: `examples/checked_types.strada` (registered in `t/t_core.sh`; `t/strict_types_test/run.sh` uncomments each of its "would not compile" lines and requires an error on that line). The fast paths for accessors apply only where the call is inlined: `$self->x()` in the class's methods, reads on a variable in `known_types`, setters in the class's own package. Test: `t/strict_types_test/run.sh`.
- **`--strict-types`** (stage-0 gradual checking, warning-only): compares declared types against a best-effort static expression type (`stage0_expr_type` in Semantic.strada) at four sites — `my T $x = …` initializers, plain `=` assignments to declared scalars, call arguments vs declared params, and `return` vs declared return type. `scalar`/`dynamic`/unannotated are **bivariant** (compatible with everything, both directions) so untyped code never warns; the int/num/C-interop numeric family interconverts silently (documented coercions). Warnings, never errors — the runtime remains the soundness backstop. A `void` result used as a value warns even for untyped targets (it's a hard C error downstream).

### Sigils

- `$` - scalar variables (also for element access: `$arr[0]`, `$hash{"key"}`)
- `@` - arrays (whole-array operations only)
- `%` - hashes (whole-hash operations only)

Optional type examples:

```strada
my $x = 42;            # equivalent to: my scalar $x = 42
my @arr = (1, 2, 3);   # equivalent to: my array @arr = (1, 2, 3)
my %h = ("a" => 1);    # equivalent to: my hash %h = ("a" => 1)
our $count = 0;         # equivalent to: our scalar $count = 0

# Function params and return types are also optional (default to scalar)
func add($a, $b) { return $a + $b; }        # params default to scalar
func greet($name) { return "Hi, " . $name; } # return type defaults to scalar
my $fn = fn ($x) { return $x * 2; };        # anonymous functions too

# No-parens form: implicit @_ parameter (like Perl subs)
func process { say($_[0] . ": " . $_[1]); }  # args in @_, accessed via $_[N]
func total { my $s = 0; my $i = 0; while ($i < size(@_)) { $s = $s + $_[$i]; $i = $i + 1; } return $s; }
```

Scalar context and list flattening:

```strada
$n = @arr              # scalar context: returns array length
my @flat = (1, @arr, 2)  # @arr elements are flattened into the list
```

### References and Anonymous Constructors

```strada
\$var, \@arr, \%hash     # References
[ 1, 2, 3 ]              # Array reference
{ key => "value" }       # Hash reference
$$ref, @$ref, %$ref      # Dereference (shorthand)
${$ref}, @{$ref}, %{$ref}  # Dereference (braced)
```

### Weak References

Break circular reference cycles with `core::weaken($ref)`. A weak reference does not prevent its target from being freed. Check with `core::isweak($ref)`. When the target is freed, dereferencing returns undef.

Note: the automatic **cycle collector** (default on, see Memory Management below) reclaims most indirect cycles without `weaken()`. `weaken()` is still useful for closure-capture cycles the collector doesn't cover, for deterministic teardown, or when the collector is configured out.

## Development Workflow

### Adding New Language Features

1. Modify `compiler/Lexer.strada` for new tokens
2. Modify `compiler/Parser.strada` for parsing rules
3. Modify `compiler/AST.strada` for new AST nodes
4. Modify `compiler/CodeGen.strada` for C code generation
5. Update `runtime/strada_runtime.c` if new runtime functions needed
6. Add example in `examples/` to test
7. Rebuild with `make` and test with `make run PROG=your_example`

### Performance gate (`t/bench_gate.sh`, 2026-11-27)

Part of the gate before every commit that touches `compiler/`, `runtime/` or
`interpreter/` (the user's instruction, after a change that doubled
bench_binary_trees reached `main` on 2026-11-26 with every test green).

```bash
t/bench_gate.sh            # compare with benchmarks/gate_baseline-ARCH.txt; exit 1 on a regression
t/bench_gate.sh --update   # rewrite the baseline from this build
```

Counts are cached by what was measured (2026-12-26): a compiled benchmark
by the hash of its binary, a VM benchmark by the hash of `strada-interp`,
the scaled program and the modules it uses, in `~/.cache/strada/bench-gate`
(`STRADA_BENCH_CACHE_DIR`; `--no-cache` measures everything). A change that
leaves a benchmark's binary byte-identical costs its build and no valgrind
run: 13.5 minutes fell to 5.8 when only the interpreter had changed.

It counts instructions (cachegrind; callgrind until 2026-12-29) for every `benchmarks/bench_*.strada`,
compiled at `-O2` and in the VM (the VM on scaled copies: literals >= 10000
divided by 10), and fails when any needs more than 1% more than the baseline.
The programs run in a fixed environment (`env -i`, 2026-12-30): each
variable of the calling shell cost a start about 500 instructions, and the VM's
bench_startup failed with unchanged code. Counts do not depend on machine load; two identical runs differ by under
0.1%. One benchmark per core at a time (`BENCH_GATE_JOBS`): 55 seconds
on 16 cores; needs a full `make` and
`make interpreter` first (optimized builds, not `QUICK`/`DEV`). Left out:
bench_async (thread timing) and bench_oop_so (companion library). For an
intended cost, run `--update` and commit the baseline with the change, with
the reason in the commit message; tell the user about any increase. The
baseline belongs to the machine that wrote it (compiler and libc are in its
header; one file per processor type, `uname -m`).

### Testing Changes

```bash
make clean && make          # Full rebuild
make run PROG=test_simple   # Test specific example
make test-selfhost          # Verify compiler can compile itself
make test-suite             # Run comprehensive test suite (269 tests)
./t/run_tests.sh -v string  # Run tests matching "string" with verbose output
```

## Test Suite

Located in `t/`:

```bash
./t/run_tests.sh            # Run all 269 tests
./t/run_tests.sh -v         # Verbose output
./t/run_tests.sh -t         # TAP format for CI/CD
./t/run_tests.sh regex      # Run only tests matching "regex"
```

Test types: `test_compile`, `test_run`, `test_output`, `test_output_contains`, `test_exit_code`

**Repeat runs: `--cached` (2026-12-28)**, off by default, taken by
`t/run_tests.sh`, `t/leak_tests/run_leak_tests.sh`, `t/examples_parity.sh`
and `interpreter/test/run_tests.sh`. A test that passed before is not run
again while its fingerprint is the same (`t/pass_cache.sh`; store
`~/.cache/strada/test-pass`, `STRADA_TEST_CACHE_DIR`; safe to delete). Do one
run WITHOUT it before pushing.
- The fingerprint covers the test, the expected result, the tools and flags,
  the runtime, and either the compiler and all of `lib/` or the generated C.
  Leak tests: the built program and valgrind's version. Failures are never
  stored.
- Always run: tests that name files, the clock, random numbers, processes,
  threads or the network (`PC_WORDS`, matched broadly on purpose; leak tests
  may use files), and the `t/*/run.sh` scripts, which are most of what is
  left of a cached suite run.
- A new thing a test's result can depend on belongs in `pc_init` / `pc_key`.
  `t/t_pass_cache.sh` checks that a change is noticed.
- Suite jobs start slowest first, by the times of the last complete run
  (`~/.cache/strada/suite-times`).

**The gate uses every core (2026-12-29)**: every runner takes one job per core
(`STRADA_TEST_JOBS`, `PARITY_JOBS`, `STRADA_LEAK_JOBS`, `BENCH_GATE_JOBS`,
`MATRIX_JOBS`; 1 = one at a time).
- A suite file with a line `# PARTS: N` (`t_bugfixes.sh`, `t_core.sh`) runs as
  N jobs that share out its tests; the `test_*` helpers ask `suite_turn`, and a
  test written out in such a file must ask too.
- `late` and `order` spread their cases over several programs (`MATRIX_PARTS`),
  built and run side by side (`t/matrix_jobs.sh`): one program with all typed
  forms took 111 s to compile, longer than everything else together. Two
  builds of one source at a time must differ in their `-O` level: the driver's
  scratch files are not named after the C compiler.
- Two tests that can run together must not share a `/tmp` name or a port. The
  two modes of one interpreter test or example do share theirs: the runs with
  and without `--no-jit` stay one after the other.
- The runners put this tree first on `PATH`: Strada::JIT takes the first
  `stradac` there, and tested an installed one.
- Times on 16 cores, `-O0`: suite 75 s (its floor is `t/jobs_test`, 55 s of
  real waiting), leak tests 95 s, parity `--jit-both` 12 s, interpreter tests
  1 s, bench gate 55 s, `t/operand_hold_matrix` 2 minutes. Its programs link one shared
  ASan runtime with a precompiled header; 20 cases are compiled as one program
  (`group.py`), and each runs as a process of its own.
- Needed besides the build's own packages: valgrind and libc6-dbg, libperl-dev,
  zip, unzip, python3. Tests of a missing server or tool skip.

## Memory Management and Leak Detection

Strada uses reference counting with **tagged integer optimization**, plus two opt-in (default-on, compile-time) features: an automatic **cycle collector** and a **request arena**. Use valgrind to detect leaks:

```bash
valgrind --leak-check=full ./my_program 2>&1 | grep -A5 "LEAK SUMMARY"
```

### Cycle Collector (`STRADA_CYCLE_GC`, default on)

A Bacon–Rajan synchronous trial-deletion collector that automatically reclaims **indirect** reference cycles (`A→B→A`) which plain refcounting leaks — so `core::weaken()` is no longer required for the common hashref/arrayref/object-graph cycle. Implemented entirely in `runtime/strada_runtime.c` under `#ifdef STRADA_CYCLE_GC`; per-value state is three spare `flags` bits (colour) plus, while a value is buffered, its root-buffer index in `struct_size` (no side table, no struct size change). Key properties:

- **Hook**: only the survive path (`new_rc > 0`) of `strada_decref` buffers a candidate root; drop-to-zero is unchanged. Buffered roots are **pinned** (incref'd) so they can't be freed underneath the collector.
- **Scope**: covers `ARRAY`/`HASH`/`REF` roots and traverses closure captures and cells. Futures/channels and tied containers fall back to `core::weaken()`.
- **Threading**: works under threads via a **stop-the-world** pause. Mutators poll a safepoint in the threaded `strada_decref` path (after buffering, never before — parking before the buffer read would let the collector free the candidate underneath it); threads blocked in a syscall (sleep/recv/await/join/pool-idle) mark themselves safe via `cc_blocking_enter/leave` so the collector needn't wait for them. The collector requests a stop, waits (bounded by a 200ms timeout → a thread that can't reach a safepoint just causes a *skipped* collection, never a hang) for every other registered mutator to park/block, then runs the trial-deletion with the graph stable. Single-threaded keeps the original lock-free fast path. The candidate buffer + side table are mutex-protected only while threading is active.
- **Triggers**: automatically at a candidate-count threshold (default 10000, **adaptive**: a collection that frees nothing doubles the trigger, capped at ~1M candidates; one that frees cycles resets it to the base — so cycle-free programs converge to near-zero collection work) and a final sweep at exit; or explicitly via the API below. `core::gc_threshold($n)` sets the base and resets the current trigger.
- **DESTROY**: a cyclic blessed object reclaimed by the collector runs `DESTROY` (deferred until the cycle's internal refcounts are restored, `cc_def_dsv`). Closure-capture cycles (`$self->{cb} = func () { $self }`) are traversed too (`cc_each_child` STRADA_CLOSURE case) and reclaimed. Regression: `t/bugfix_tests/gc_destroy_closure_r20.strada`.
- Build `./configure --without-cycle-gc` to compile it out.

API (Strada): `core::gc_collect()`, `core::gc_enable()`, `core::gc_disable()`, `core::gc_threshold($n)`, `core::gc_collections()`, `core::gc_freed()`. Runtime C: `strada_gc_collect()`, `strada_gc_set_enabled()`, `strada_gc_set_threshold()`, `strada_gc_collections()`, `strada_gc_objects_freed()`.

### Request Arena (`STRADA_ARENA`, default on)

A bump allocator for request-scoped `StradaValue` structs. `core::arena_begin()` / `core::arena_end()` wrap a unit of request-local work; every value allocated in between is bump-allocated and reclaimed wholesale at `arena_end` (struct + backbones), skipping per-object malloc/free and refcount teardown. Implemented under `#ifdef STRADA_ARENA`; dormant until `arena_begin()` (safe to ship enabled). Detection of arena pointers (`ARENA_OWNS`) makes `strada_free_value` and the cycle collector no-op on arena values.

- **Escape safety (2026-06)**: `arena_end()` no longer `free()`s the arena
  blocks — it **neutralizes** every SV (immortal refcount sentinel + `UNDEF`
  type) and **retains the blocks on a reuse free-list** (recycled by the next
  `arena_begin`). So a value still referenced by a scoped variable past
  `arena_end` (which is the NORMAL case: `my $t = build(); …; arena_end()`
  leaves `$t` live until its scope-exit decref) is safe — its decref /
  `break_self_cycle` no-op on the immortal/inert SV instead of touching freed
  memory. `break_self_cycle` (header inline + `_impl`) gained the immortal
  short-circuit this requires. Nested containers and arrays no longer crash.
  Using `arena_begin/end` around short-lived request data is now safe with
  ordinary variables.
- **O(1) ownership (2026-06)**: `arena_owns()` (consulted on every container
  decref/free while an arena is open) is now a single **range check**, not an
  O(blocks) scan. All `ArenaBlock`s are carved from one `mmap`'d region (1 GiB
  virtual, lazily paged via `MAP_NORESERVE`); a pointer in `[region,
  high-water)` is necessarily in some carved block (the region only holds arena
  blocks), so the check is O(1) with no false positives — and **no per-value
  flag** (the `StradaValue` struct has no free byte, and `struct_size`/
  `refcount`/`meta` are clobbered per-type by constructors, so the once-mooted
  "struct_size flag bit" can't work universally). The freelist still recycles
  blocks within the region, so the high-water mark settles at peak arena size.
  Fallback: if `mmap` is unavailable or the region fills, blocks are `malloc`'d
  outside it and an `arena_overflow` flag re-enables the (rare) scan for just
  those. This removes the old "one huge arena is slower than no arena" cliff —
  e.g. wrapping all of `benchmarks/bench_binary_trees.strada` in a single arena
  is now the *fastest* config (0.807s), beating the per-short-lived-tree arena
  it currently uses. So the arena is now a viable bulk-free nursery for large
  request-scoped allocations, not just many small scopes.
- **DESTROY and outside references (2026-12-19)**: objects allocated in an
  arena run `DESTROY` when it ends (a pass before anything is torn down,
  skipped until some class registers a DESTROY method). An arena container
  that holds a *persistent* value (one from outside the arena) gives that
  reference back at `core::arena_end()` (2026-12-20, the user's decision;
  on 12-19 only the separate `core::arena_end_release()` did, which stays
  as an alias). Finding those references means looking at every element of
  every arena container: +12% instructions on bench_binary_trees, which is
  nothing but arena teardown; a program without an arena pays nothing. The
  destructor pass needs the cycle collector compiled in. What a closure
  captured is given back too since 2026-12-31 (`arena_closure_kids`; a value
  whose last holder was a closure made in the arena was lost). Tests:
  `arena_destroy_and_release`, `arena_closure_captures`.
- **Remaining caveats**: single-threaded scope only (fits a preforking worker). Don't *use* (read) an
  escaped arena value after `arena_end` — only cleanup of it is made safe.
- Build `./configure --without-arena` to compile it out.

API (Strada): `core::arena_begin()`, `core::arena_end()`, `core::arena_active()`. Runtime C: `strada_arena_begin()`, `strada_arena_end()`, `strada_arena_active()`.

**Note**: both features are compiled into the precompiled runtime (`runtime/strada_runtime.o`). After `./configure` changes their state, run `make clean && make` (the runtime object is not auto-rebuilt on a config change).

### Tagged Integers (Pointer Tagging)

Integers are encoded directly in `StradaValue*` pointers — no heap allocation:

```
bit 0 = 1 → tagged integer, bits 1-63 = sign-extended value
bit 0 = 0 → normal heap pointer (always aligned to ≥ 2 bytes)
Range: -(2^62) to (2^62-1)
```

Macros (defined in `strada_runtime.h` and `strada_runtime_tcc.h`):
- `STRADA_IS_TAGGED_INT(sv)` — check if pointer is a tagged integer
- `STRADA_TAGGED_INT_VAL(sv)` — extract integer value
- `STRADA_MAKE_TAGGED_INT(val)` — create tagged integer

Key rules:
- **CRITICAL**: Every function that accesses `sv->type`, `sv->value`, `sv->meta`, or `sv->refcount` MUST check `STRADA_IS_TAGGED_INT(sv)` first — tagged ints are not valid heap pointers
- Tagged ints are **immortal**: `strada_incref`/`strada_decref` are no-ops
- `strada_to_int()`, `strada_to_num()`, `strada_to_str()` all handle tagged ints transparently
- `strada_ref_create()` **unboxes** tagged ints to heap `STRADA_INT` values — reference targets (`rv`) must always be heap pointers
- Supersedes the old small int pool (-1..255)

### Common Leak Patterns in `__C__` Blocks

```strada
__C__ {
    char *str = strada_to_str(my_str);  // ALLOCATES - must free!
    use_string(str);
    free(str);

    strada_decref(ptr);  // Free old value before reassigning!
    ptr = strada_new_int((int64_t)new_value);
}
```

- `strada_to_int()`, `strada_to_num()` - Return plain values, no free needed. Handle tagged ints transparently.
- `strada_to_str()` - Returns allocated string, MUST free. Handles tagged ints transparently.
- **Important**: `StradaValue*` variables may be tagged integers (odd pointers). Never access `->type` or `->value` directly — always use `strada_to_int()`, `strada_to_str()`, etc.

### Compiler-Level Leak Tracking

The code generator tracks whether expressions need cleanup via `needs_temp_cleanup()` in `compiler/CodeGen.strada`:
- Returns 1 for expressions that create owned StradaValue* (need cleanup)
- Returns 0 for borrowed references (array subscript access, variables)
- **Hash access** (`NODE_HASH_ACCESS`, `NODE_DEREF_HASH`) returns **owned refs** via `strada_hv_fetch_owned()` — `needs_temp_cleanup` returns 1 for these

The code generator also uses `expr_is_int_typed()` to determine if an expression is statically known to be int-typed (int literals, int-declared variables, int accessor calls, or binary ops where both sides are int-typed). This enables int-specific optimizations: tagged int arithmetic (`STRADA_MAKE_TAGGED_INT` instead of `strada_new_num`), int compound assignment (`+=`/`-=`), and int comparisons in conditions (`strada_to_int` instead of `strada_to_num`).

**`int_vars`/`num_vars` are block-scoped** (saved/restored in `gen_block`): they are keyed by C name, so without scoping a nested or sibling block's `my int $result` leaked onto a different `my str $result` binding and poisoned later assignments with int coercion (`strada_to_int("text")` = 0 — root cause of the tree-walk s/// handler returning "0" in giant functions like `eval_node`). Any new code that registers per-variable type facts must follow the same block discipline.

### Adding New core:: Functions

When adding new `core::` functions to the compiler:

1. **Temp argument cleanup**: If the function takes StradaValue* args that may be temps, wrap in statement expression to capture and cleanup
2. **Add to `needs_temp_cleanup()`**: If function returns an owned StradaValue*, add its name to the list (~line 2038 in CodeGen.strada). Names use `sys::` prefix (since `core::` is normalized to `sys::` before the check).
3. **In runtime C implementation**: If it uses `strada_to_str()`, remember to `free()` the result
4. **Tagged int guards**: If the function accesses `sv->type`, `sv->value`, `sv->meta`, or `sv->refcount` on ANY parameter, add `STRADA_IS_TAGGED_INT(sv)` check before the access

### CodeGen Leak Prevention Checklist

When adding **inline codegen** for a new built-in function in `compiler/CodeGen.strada`:

1. **CRITICAL: Always check `needs_temp_cleanup()` on ALL arguments.** Hash access (`$hash{"key"}`, `$hash->{"key"}`) returns owned refs. If you embed `gen_expression($cg, $arg)` directly inside a C function call without cleanup, it will leak when the argument is a hash access. This is the **#1 source of leaks** in the codegen.

   **Required pattern for EVERY built-in function argument:**
   ```strada
   if ($cg->{"cleanup_enabled"} == 1 && needs_temp_cleanup($cg, $arg) == 1) {
       emit($cg, "({ StradaValue *__tmp = ");
       gen_expression($cg, $arg);
       emit($cg, "; RESULT_TYPE __res = c_function(__tmp); strada_decref(__tmp); __res; })");
   } else {
       emit($cg, "c_function(");
       gen_expression($cg, $arg);
       emit($cg, ")");
   }
   ```

2. **Never nest `strada_to_str()` inside function args.** The returned `char*` must be captured, used, then `free()`'d:
   ```
   # BAD:  emit($cg, "some_func(strada_to_str(ARG))");
   # GOOD: emit($cg, "({ StradaValue *__v = ARG; char *__s = strada_to_str(__v); TYPE __r = some_func(__s); free(__s); __r; })");
   ```

3. **Use `_take` variants for container ops in runtime C code.** When creating a new StradaValue and immediately pushing/storing it:
   ```c
   // BAD:  strada_hash_set(hv, key, strada_new_str("val"));    // leaks (refcount 2, freed to 1)
   // GOOD: strada_hash_set_take(hv, key, strada_new_str("val")); // takes ownership (refcount stays 1)
   // Same for: strada_array_push_take() instead of strada_array_push()
   ```

4. **Concatenation chains must clean up intermediates.** Don't use nested `strada_concat_sv()` chains — intermediates leak. Use sequential concat with `strada_concat_inplace()` (which decrefs its first arg) and capture literal parts for cleanup.

5. **Void-returning functions cannot use `StradaValue *__r = func(...)`.** If a runtime function returns void (e.g., `strada_spew`), use `func(...); (StradaValue*)NULL;` in statement expressions.

6. **Also check sub-expressions that receive hash access results.** These include:
   - Closure callee: `$hash{"fn"}->(args)` — capture callee, call, decref
   - Method call object: `$hash{"obj"}->method()` — capture object, call, decref
   - Array mutation targets: `push($hash{"arr"}, ...)` — capture array arg, operate, decref
   - Chained derefs: `$hash{"ref"}->{"key"}` — capture intermediate ref, deref, decref
   - StringBuilder args: `sb_append($hash{"sb"}, ...)` — capture SB, operate, decref

7. **Always run leak tests** after adding inline codegen: `./t/leak_tests/run_leak_tests.sh`

8. **CRITICAL — name-resolution must be UNIFIED across the codegen.** Any predicate that consults `$cg->{"functions"}` (or any other compile-time symbol table) **must use the same name-mangling and fallback rules as the call-emission path**. Otherwise the two diverge silently: emission works (it falls back to the package-prefixed name) but the predicate returns the wrong answer, and the cleanup wrapper around the call is skipped — every owned return from same-package unqualified calls in non-`main` packages leaks.

   This was the root cause of an enormous per-statement leak in perla (commit `b5f48978`): `needs_temp_cleanup()` did a plain `$cg->{"functions"}->{$c_name}` lookup, while the call emitter (`gen_call`, around line 12518) tries `$c_name` first AND falls back to `<c_pkg>_<c_name>` for unqualified calls inside non-`main` packages. The predicate missed the fallback, returned 0 (no cleanup needed), so `push(@arr, fn(...))` emitted `strada_array_push(av, fn(...))` without the `__push_v` / `strada_decref` wrapper — every owned return leaked. Each `my $X = N;` in a compiled Perl program leaked ~74 blocks before the fix; 0 after.

   **Rule of thumb:** every predicate that maps a function-call AST node to a behavior (cleanup needed? incref needed? owned-return type?) must call the same name-resolver as the emitter, or factor that resolver into a shared helper. Test in a **non-`main` package**, not just in `main` — `main` doesn't exercise the mangle/fallback path. Pure-Strada test cases living in `package main` (or using fully namespaced calls) never reproduce this class of bug.

### Cleanup stack and balance checking (2026-11)

The pending-cleanup stack (owned temps / variable slots released when an
exception unwinds) starts in a 256-entry per-thread inline buffer and grows on
the heap (`strada_pc_reserve`); it used to be a fixed 16384-entry array that
silently dropped pushes past the cap. `strada --check-cleanup` (or
`STRADA_CHECK_CLEANUP=1` in the environment, e.g. for a whole test-suite run)
compiles with full frame tracking and `-DSTRADA_CLEANUP_CHECK`: each frame
records the cleanup depth at entry and a normal return with a different depth
aborts with `cleanup stack imbalance in FUNC()` (build with
`--check-cleanup=warn` to report without aborting). Run it after touching codegen push/pop logic.

Codegen rule: an owned operand that stays in a C local while another operand
is evaluated must be on the cleanup stack -- `emit_arg_hold` /
`emit_arg_release`, or `cleanup_pd_str($pushed, "VAR")` for hand-written
release strings (CodeGenBuiltins). Borrowed holds (a variable's current value,
a container) must NOT be pushed.

Hash memory: insert/delete churn rehashes in place (no index doubling); a
mostly-empty hash shrinks its index after deletes and an emptied hash shrinks
its entries array on the next insert.
Small hashes live in one block (header, index and entries together). Only
`compact_alloc` (set by `strada_hash_new_presized`'s single-block path, kept by
the small-hash pool) says the header owns that inline storage:
`hv_idx_in_block`/`hv_ent_in_block` check it before comparing addresses,
because a separately allocated index or entries array may sit right after
the header with some allocators (2026-11-21).

Handle names (2026-12-10): `meta->struct_name` is normally a `strdup`'d
string, but StringBuilders share one static string, `strada_sb_kind`. That
makes the `sb::` handle check (`strada_sb_handle_ok`) a pointer compare,
with a `strcmp` fallback for copied names. Free `struct_name` only through
`strada_struct_name_free`, which skips the static string.

### Leak Test Suite

Run leak tests with: `./t/leak_tests/run_leak_tests.sh` (incl. `test_threads_cycles` — multithreaded cycle collection)

## IMPORTANT: Documentation Updates

**When making changes to Strada, ALWAYS update these documentation files:**

1. **`CLAUDE.md`** (this file)
2. **`CLAUDE_DEEP_DIVE.md`** - AST nodes, code gen patterns

## Claude skill (`claude/skills/strada`, 2026-11-19)

A skill that teaches Claude to write Strada: `SKILL.md` (workflow, Perl
pitfalls, `__C__` rules), `scripts/check-toolchain.sh`, `scripts/strada-run.sh`
(build to a temp dir, run, clean up; also a `prove --exec` runner). The
references are copied from `docs/STRADA_FOR_CLAUDE.md` (as
`reference/language.md`) and `docs/BUILTIN_FUNCTIONS.md` at package time, so
keep those two docs accurate: they are what Claude reads. `make claude-skill`
(`tools/build-claude-skill.sh`) builds `build/claude-skill/`: the folder, a zip
(claude.ai upload), a tarball (`~/.claude/skills/`), a Claude Code plugin and a
marketplace listing. `make claude-skill SITE=../strada-lang.github.io` installs
them into the website (`claude/`, `.claude-plugin/marketplace.json`, version
stamp in `docs/ai.html`); users then run
`/plugin marketplace add strada-lang/strada-lang.github.io`. Rebuild and
republish after doc or skill changes.

The skill uses the open Agent Skills format, so the same folder works in
OpenAI Codex (`~/.agents/skills/` or a repo's `.agents/skills/`). Google
Antigravity (2026-12-12, checked with agy 1.5.13): `agy plugin install
<site>/claude/plugins/strada` converts the Claude Code plugin (it lands in
`~/.gemini/config/plugins/strada`); `agy plugin validate` rejects the plugin
and the marketplace as they are (no `plugin.json` at the root), and
`agy plugin install strada@strada-lang/...` is not accepted, so the page
tells users to clone the site repo and install the directory. The site's
one page for all assistants is `docs/ai.html` (Claude Code, Codex, the Claude
apps, and other tools via `claude/strada/reference/language.md`, which is
served as raw Markdown because it has no front matter); `docs/claude.html` is
a redirect to it, kept for old links and installed plugins' homepage. Keep
SKILL.md free of assistant-specific instructions. `claude/install-skill.sh` is
published as `claude/install.sh` (`curl -fsSL .../claude/install.sh | sh`): it
downloads the tarball and installs it into `~/.claude/skills` (Claude Code,
which does not read `~/.agents/skills`) and `~/.agents/skills` (Codex);
`--claude`/`--codex` pick one, `--project` installs into the current
directory. It must keep working when piped into `sh` (no `$0`, POSIX only).

Publishing a new version:
1. Commit the strada-lang changes first. The skill's `VERSION` file records
   the HEAD commit at build time.
2. `make claude-skill SITE=../strada-lang.github.io`, then
   `claude plugin validate ../strada-lang.github.io` and
   `claude plugin validate build/claude-skill/plugins/strada`.
3. In the website repo, commit `claude/`, `.claude-plugin/` and
   `docs/ai.html`, and only those. The site often has unrelated uncommitted
   edits. Push only with the user's approval.
4. Check the live URLs once GitHub Pages has deployed (a minute or two):
   `docs/ai.html`, `claude/strada-skill.zip`, `claude/strada-skill.tar.gz`,
   `claude/strada/reference/language.md`.
   To test a real install without touching your own setup, run
   `CLAUDE_CONFIG_DIR=$(mktemp -d) claude plugin marketplace add strada-lang/strada-lang.github.io`,
   then `claude plugin install strada@strada-lang` with the same variable.

Gotchas:
- The version is the UTC build date (`2026.11.19`). Two releases on one day
  share a version, and `/plugin update` may not pick up the second one.
- GitHub Pages runs Jekyll, so `claude/strada/SKILL.md` is served as
  `SKILL.html` and the `.md` URL is a 404. Nothing links to it (the page
  links to the files on GitHub). Adding `.nojekyll` to the website repo
  would change how the whole site is built.
- Testing the skill: give a fresh agent only the built folder
  (`build/claude-skill/strada/`) and a few task descriptions, such as a CLI
  tool, a class with typed exceptions, a test file run under `prove`, and a
  `__C__` call into a C library. Fix whatever it had to guess.

## Key Documentation

- **`CLAUDE_DEEP_DIVE.md`** - AST nodes, codegen patterns, runtime internals (read this first!)
- `docs/LANGUAGE_GUIDE.md` - Language tutorial
- `docs/QUICK_REFERENCE.md` - Syntax cheat sheet
- `docs/DEBUGGING.md` - Using GDB with Strada programs
- `docs/COMPILER_ARCHITECTURE.md` - Compiler internals
- `docs/RUNTIME_API.md` - Runtime library reference

## Standard Library Additions (2026-06)

- **`lib/Test.strada`** — TAP-emitting test framework: `Test::ok/nok/is/isnt/is_num/like/unlike/pass/fail/skip/diag/plan`, `Test::done_testing()` returns the exit code. Runs under any TAP harness (`prove`).
- **`lib/List.strada`** — List::Util-style helpers: `reduce/any/all/none/first/sum/product/min/max/minstr/maxstr/uniq/zip/pairs`.
- **`lib/Exception.strada`** — chainable exceptions (see Error chaining above).
- **`lib/Parallel/Fork.strada`** (2026-12-11) — jobs in forked child processes:
  `Parallel::Fork::run($fn, ARGS)`, `start(...)` -> job with `result()` / `pid()` /
  `kill()`, `map($fn, \@items, $workers)` (results in input order, items split by
  stride over `core::nproc()` workers), and `freeze` / `thaw`. The result (or the
  thrown value) comes back through a pipe in the module's own tagged,
  length-prefixed byte format: undef, int, num (`%.17g`), byte strings and
  character strings (tag `T`, restored with `pack("U0a*")`: a pipe returns
  bytes, and a 2-character string would come back as 4), array/hash/scalar
  references and blessed values (class name, re-blessed in the parent, so typed
  `catch` matches a child's exception). Not JSON: `JSON::encode` writes an
  object as the text `Class=HASH(0x..)`. A closure, filehandle or other handle
  throws "cannot send a ..."; no reference identity is kept (a shared value
  arrives as two copies, a cycle hits the 400-level depth limit and throws),
  because `int($ref)` is not an address for blessed values compiled and not a
  real address in the VM. The child leaves with `core::_exit` after writing
  its frame, so END blocks and the parent's destructors do not run twice, and
  `start` flushes STDOUT/STDERR before `fork`. The parent closes each pipe's
  write end before the next fork (a later child would keep it open and the
  read would never end) and reads to end of file before `waitpid`. A job's
  arguments are passed with an explicit spread (`$fn->(...@a)`): `$fn->(@{$r})`
  into a closure with fixed parameters passes the count compiled and the array
  in the VM. `core::_exit` was compiled-only until this change (VM:
  `BUILTIN_CORE__EXIT`). Tests: `examples/test_parallel_fork.strada` (33 checks,
  in `t/t_core.sh` and the parity run), `t/bugfix_tests/parallel_fork_child_exits_once.strada`.
  Messages (2027-01-01): `start` also makes a socket pair; `$job->send` / `recv` /
  `ended` / `close_send`, `Parallel::Fork::send` / `recv` / `ended` in the child.
  A sender that has to wait reads what arrives, and `result` reads the child's
  messages while it waits, so neither blocks the other for ever. A child closes
  the parent's ends of other jobs (`%ends`), or their children would never see
  the end.
- **`lib/Async/Scope.strada`**, **`lib/Async/Actor.strada`** — structured concurrency + actors (see Async/Await).

**Perl-compatible modules (2026-11-20)**: `Getopt::Long` (rewritten to Perl's
API: `GetOptions("v+" => \$v, ...)`, hash storage, `Configure`,
`GetOptionsFromArray`; it changes `@ARGV` in place with splice/push; `@{core::argv()} = LIST`
did not change `@ARGV` in compiled code until 2026-11-26), `File::Basename`,
`File::Temp`, `File::Spec` (class-method style) + `File::Spec::Functions`,
`File::Path`, `File::Copy`, `Cwd`, `Carp`, `Scalar::Util`. `make install`
installs everything under `lib/`. They follow Perl's behaviour, including
error messages; `t/perl_modules_test/run.sh` runs each program compiled and in
the VM against expected output that was checked against Perl 5.38. The old
Getopt::Long `GetOptions([SPECS], \%opts)` form still works; `GetOptions(@specs,
%opts)` does not (the hash arrives as a copy: use `GetOptions(\%opts, @specs)`).
Limits: (`qr//` exists since 2026-12-23; File::Basename takes regex strings or regex objects); library functions
cannot provide `weaken` (arguments are copies), so Scalar::Util leaves it to
`core::weaken`. `join("/", File::Spec->splitdir($d))` gives the parts since
2026-11-26 (a method declared `array` flattens as a list item).
`use Mod qw(NAME)` no longer emits an unused `extern StradaValue* NAME();` when
NAME resolves to the module's function (it clashed with libc's `basename`,
`getcwd`; test `t/bugfix_tests/qw_import_libc_name.strada`).

**More Perl-compatible modules (2026-12-23, the user's request)**:
`Data::Dumper`, `Storable`, `Encode`, `MIME::Base64`, `Time::Local`,
`Time::Piece` (+ `Time::Seconds`), `Text::Wrap`, `Term::ANSIColor`,
`IO::Socket` / `IO::Socket::INET` / `IO::Socket::UNIX`, and `Logger` (a
Strada module: Perl has no core logging module, so it carries no Perl name).
All pure Strada, no runtime or compiler change. Each has a test program in
`t/perl_modules_test/` whose expected output is Perl 5.38's, from a twin
Perl program run when the file was written (compiled and VM must both
match); `t/leak_tests/test_perl_staple_modules.strada` runs them under
valgrind. Each module's header comment lists its differences from Perl.
- **Storable writes Perl's binary format** (2.11, network order): the bytes
  of `freeze` / `store` equal Perl's `nfreeze` / `nstore`, checked byte for
  byte, and it reads Perl's native images from a 64-bit little-endian Perl
  as well. Tags are counted the way Perl counts them (every stored scalar,
  reference and container takes one), which is what makes shared and cyclic
  structures line up. Hooks, tied values and code in an image throw.
- **Data::Dumper follows Perl's XS output**: an integer VALUE prints bare
  (quoted when longer than ten characters) and a numeric STRING prints
  quoted, so the rule is `typeof($v) eq "int"`, not a regex on the text;
  Indent 2 adds the key's width to the padding of nested values.
- **Time::Piece and Time::Seconds use `use overload`** (`""`, `cmp`,
  `<=>`, `+`, `-`), as Perl's do. A program that uses them is therefore
  compiled in overload mode (operand holding, pairwise concatenation).
  `localtime(OBJECT)` reinterprets the object's clock fields in the other
  zone, which is Perl's behaviour. `strptime` is a port of Perl's parser,
  quirks included (`%Z` accepts only "GMT", years before 1900 fail).
- **Encode** decides bytes against characters by `length($s) !=
  core::byte_length($s)`; a byte string is one character per byte (Latin-1).
  Byte strings are built with `core::pack("C*", ...)`, character strings
  with `core::pack("U*", ...)`.
- **IO::Socket has its own read buffer** over `core::socket_recv`, because
  Perl's `getline` keeps the newline and `core::readline` drops it.
  `read` / `sysread` / `recv` take the buffer as a REFERENCE
  (`$sock->read(\$buf, LEN [, OFFSET])`, since 2026-12-24): a method gets
  copies of its arguments on both backends (`$_[0] = x` does not reach the
  caller), so Perl's spelling would need a language change. Counts,
  offsets (negative, past the end: "\0" padding), "Offset outside string"
  and "Negative length" follow Perl 5.38
  (`t/perl_modules_test/io_socket_read`); a buffer that is not a reference
  throws. `read_bytes(N)` / `read_some(N)` return the data. UDP `recv`
  returns "HOST:PORT" where Perl returns a packed address.
- **Settings that Perl keeps in package variables** are set through
  functions (`Data::Dumper->Indent(1)`, `Text::Wrap::set_columns(60)`,
  `Term::ANSIColor::set_eachline("\n")`): `$Pkg::name` cannot be written
  from outside its package.
- Found on the way, VM: `my @a = C ? core::unpack(...) : core::unpack(...)`
  makes a one-element array in the VM (the builtin's list is one item
  there) and the list compiled. The modules use if/else.

**Standard library batch (2026-12-25, the user's request)**: 47 files,
all pure Strada (no `__C__`), each with a test program in
`t/perl_modules_test/` (compiled and VM) and a header comment listing its
differences from Perl. Web: `URI`, `URI::Escape`, `MIME::QuotedPrint`,
`HTTP::Tiny` (https only when the program says `use IO::Socket::SSL;`),
`HTTP::CookieJar`. Network and mail: `Sys::Hostname`,
`MIME::Lite` (its own SMTP client), `Net::DNS` (a subset: UDP with
TCP fallback, A AAAA MX TXT CNAME NS PTR SOA SRV), `Net::Ping` (tcp only),
`Redis`. Text and configuration: `Text::ParseWords`, `Text::Tabs`,
`Text::Abbrev`, `Text::Balanced` (no `pos()`), `Text::Table`,
`Config::Tiny`, `TOML` (1.0; checked against Python's tomllib). Files and
system: `File::Find`, `File::Glob`, `File::stat`, `File::Compare`,
`File::Slurper`, `Fcntl` and `Errno` (Linux x86-64 values),
`IPC::Open2` (descriptors, as IPC::Open3; `open2_handles` for handles),
`Pod::Usage` (needs `-input FILE`), `Benchmark`. Archives, digests, dates:
`Digest::HMAC` (+ `HMAC_MD5`, `HMAC_SHA1`), `Digest::CRC`, `Digest::SHA3`,
`Archive::Tar` (gzip through lib/compress), `Archive::Zip` (stored and
deflate), `Date::Parse`, `Time::Duration`. Lists, math, tie,
SQL: `List::MoreUtils`, `Hash::Util` (emulated with tie: the runtime's key
lock is not reachable from Strada), `Tie::Hash` / `Tie::Array` /
`Tie::Scalar`, `Memoize` (returns the caching closure: a named function
cannot be replaced), `Math::Trig`, `Math::Complex` (uses `use overload`),
`Math::Random` (xoshiro256**, same sequence on both backends; not CPAN's
API), `Unicode::Normalize`, `SQL::Abstract` (Perl's `\[SQL, BIND...]` literal form works since
2026-12-26; `SQL::Abstract::literal(...)` remains). Expected output is Perl 5.38's own module where
one could be run; not for HTTP::CookieJar, File::Slurper, Digest::CRC,
MIME::Lite, Net::DNS, Redis, Math::Random and TOML. `Unicode::Collate` was written on 2026-12-26 (below).
strada-interp now always sets `STRADA_USE_ARTIFACTS=0` (it did only when
the variable was unset): with `1` inherited, `use Digest::SHA;` resolved
to `lib/Digest/SHA.o` and the VM threw "Undefined function".

**Application modules (2026-12-26, the user's request: the gaps and the
missing modules)**. Each file's POD is its reference. The tests that need a
server start their own on a free port and skip when the program is not
installed (`t/t_security_modules.sh`, `t_data_services.sh`,
`t_network_clients.sh`, `t_documents.sh` run the `t/*_test/run.sh`); leak
tests are in the runner's list.
- **Which HTTP client**: `HTTP::Tiny` is the one for new programs. It has
  proxies (`proxy`, `http_proxy`, `https_proxy`, `no_proxy`: constructor
  options, never the environment), CONNECT, IPv6, and checks certificates
  by default. An unknown option is an error, as in `IO::Socket::SSL` and
  `MIME::Lite`. `LWP` stays for old programs.
- **Sockets**: `IO::Socket::IP` (IPv6 and IPv4); `IO::Socket::SSL` gained
  `start_SSL`, CA and client certificates and timeouts, on
  `ssl::attach_client`, `handshake_step`, `try_write`, `abandon` in
  lib/ssl.strada. A forked child must not send the parent's TLS goodbye:
  `close` looks at the pid.
- **Mail**: `MIME::Lite` `SSL => 1` (465) or `"starttls"` (587); it never
  falls back to plain text, and forgets what the server said before TLS.
  `IMAP` + `IMAP::Message` read mail (checked against dovecot and Python's
  `email`).
- **Storage**: `S3` (signature V4; checked against Amazon's published
  signatures and botocore, never a real S3 service), `SFTP` (runs the
  system's `ssh`, protocol version 3; key or agent login only).
- **Security**: `Crypto` (authenticated encryption, passwords, signatures,
  keys: OpenSSL 3 in `__C__`), `JWT` (the caller names the accepted
  algorithms and the key's type must fit), `TOTP` (pure Strada), `OAuth2`
  (OAuth 2.0 / OpenID Connect client, PKCE, state and nonce; never tried
  against a real provider).
- **Data**: `Redis` 2.0 (rewritten; pipelines, transactions, pub/sub,
  scripts, streams; an undef argument is an error, `lpop` / `rpop` with a
  count return lists). `DBI` on Postgres: the commit of a transaction that
  failed is an error (the server rolls it back). `Nesso` uses RETURNING on
  Postgres. `DBI::Pool` (connections shared by threads; closed after a
  fork), `Cache` (in memory, bounded, least recently used first out) and
  `Cache::Redis`, `Cron` (cron
  expressions with time zones and daylight-saving rules), `Jobs`
  (background jobs in a database table: forked workers, leases, retries,
  schedules). MySQL returns text as bytes: decode before `length`.
- **`CLI`** (subcommands, help, bash/zsh/fish completion) and **`Term::UI`**
  (progress, questions; not CPAN's), **`Validate`** (schemas for JSON and
  forms), **`Metrics`** (Prometheus text format; `dir` adds up several
  processes), **`File::Watch`** (polling, no inotify), **`Net::FTP`** (Perl's
  API, TLS; data connections resume the control connection's TLS session,
  `IO::Socket::SSL`'s `SSL_reuse_ctx`; checked with vsftpd, `t/ftp_test`). Compared with argparse, jsonschema,
  prometheus_client and Perl's client; never run on macOS.
- **`YAML` 2.0** (rewritten): YAML 1.2, checked with yaml-test-suite and
  PyYAML. Unknown escapes and application tags (`!Ref`) are errors.
- **`Test` 2.0** (subtests, `is_deeply` with a path to the difference,
  `throws`, `todo`, `bail_out`; the old calls keep working) and
  `Test::Mock` (objects made of closures that stand in for others and
  record their calls).
- **Documents**: `XLSX` (writes and reads .xlsx, rows streamed; text that
  starts with "=" stays text), `PDF` (pages, tables, pictures, TrueType
  subsets; no shaping, right-to-left text, kerning or CFF fonts),
  `Archive::Zip` 2.0 (zip64, members copied in pieces, stricter
  extraction), `Algorithm::Diff` and `Text::Diff` (as on CPAN, plus
  `Text::Diff::apply_unified`). Checked against openpyxl, poppler, qpdf,
  unzip and the Perl modules; never opened in Excel or Acrobat.
- `t/perl_modules_test/run.sh` runs its programs in parallel (`PM_JOBS`)
  and takes names; `--update NAME` rewrites an expected file.

**System additions (2026-11-22)**: `core::environ()` (hash of the whole
environment), `core::uname()` (hash), `core::nproc()` (CPUs this process may
use: affinity mask on Linux), `core::socketpair()` (`[fd0, fd1]`, the shape of
`core::pipe()`), `core::mkfifo(path, mode)`, `core::rewinddir($dh)`,
`core::getservbyname(name, proto)` (port or undef), `core::crc32(data)`,
`core::uuid()` (version 4). All are plain runtime functions wired like
`initgroups` (Semantic `$b`, one `gen_call_with_arg_cleanup`/zero-arg `emit`
handler in CodeGenBuiltins, `owned_set`), so the VM reaches them through the
generated bridge table. HMAC-SHA256 was already in `Digest::SHA`
(`hmac_sha256`, `hmac_sha256_hex`; `t/t_hmac.sh`). Not added, on purpose:
Perl-named aliases `getc`/`read`/`sysread`/`syswrite` (the existing
`fgetc`/`fread`/`read_fd`/`write_fd` have different signatures and return
values, so an alias would be a Perl name with non-Perl behaviour) and
`binmode` (handles have no layers and `"rb"` changes nothing on POSIX, so it
would be a no-op). Test: `t/bugfix_tests/sys_info_posix_additions.strada`.

Build tools with: `make tools` or `./strada tools/<tool>.strada`

## pacco, the package manager (2026-12-26)

`tools/pacco.strada` (pure Strada; git does all network work), man page
`docs/pacco.1.md`, test `t/pacco_test/run.sh` (75 checks, offline: a registry
in a directory and `file://` repositories). A package is a repository with a
`pacco.toml` and its modules in `lib/`; the registry is
`github.com/strada-lang/pacco-registry`, one file per version
(`packages/NAME/VERSION.toml`: commit, checksum, owners, modules).
- **What is taken from a repository** is decided in one place,
  `package_files`: `pacco.toml`, LICENSE / README files and `lib/**`. Links,
  submodules, odd names, names that differ only in case and compiled files
  are refused (a sibling `Foo.o` would be linked in place of `Foo.strada`).
  The checksum covers exactly these files. Nothing of a package runs at
  install; `check`, `publish` and `registry-check` compile it and run `t/`.
- **`entry_text` is the only writer of a registry entry.** `registry-check`
  recomputes the entry from the tagged commit and compares the text, so a
  change to its format makes every open pull request fail: change both the
  tool and the entries together.
- **`--user` / `--system`** (2026-12-27, the user's request): packages for
  every program, in `~/.local/share/strada/site` and
  `$STRADA_HOME/site`, each an ordinary project directory that `enter_site`
  changes into. The driver and strada-interp add their `pacco_modules` as the
  last search paths (`site_dirs`, the same function in both: change both), so
  they never replace a project's or Strada's module; `--no-site` leaves them
  out, which `pacco check` passes. `make uninstall` keeps `site`. Modules
  only: no commands are installed. An installed strada-interp finds
  `PREFIX/lib/strada/lib` and the runtime headers since the same day.
- `solve` takes the locked version first, then the newest that fits, and goes
  back on a conflict; one version per package. TOML booleans arrive as the
  texts "true" / "false" (`bool_field`; `"false"` is true in Strada).
- Installing builds `pacco_modules.newPID`, checks everything first and swaps;
  it refuses when installed files were changed (`--force`).
- `file://` repositories are accepted only with a registry in a directory.
- The registry's workflows (check, merge, index) and `merge.py`, which decides
  what is merged without a person, live in that repository. The website's
  `packages.html` reads `index.json` from its branch `index`.
- **`strada = "0.9"`** in `[package]` (2027-01-01): the Strada a package needs, with
  a dependency's rules (`runs_here`; `strada_here` asks `strada --version`, only
  when some package says it). The registry entry and the lock have the line only
  when the package does, so older entries read and compare as before.

## Perla (Perl 5 Compiler, experimental)

Perla is an experimental Perl 5 compiler built on Strada, not ready for production use (the user's decision, 2026-12-26: call it experimental in the docs, keep it off the website). It converts Perl 5 source to native executables (via C) or runs it through the Strada VM. **Note: Perla lives in a separate repository — the `perla/` directory described below is NOT in this tree** (only its runtime support stubs `runtime/perla_dbi.c` / `runtime/perla_stash.c` exist here, untracked). The section is kept as architecture reference.

```bash
# Build Perla
cd perla && make

# Compile and run a Perl script (default: native C compilation)
./perla input.pl

# Compile to executable only
./perla input.pl -c

# Run via Strada VM/interpreter (no compilation needed)
./perla --vm input.pl

# Output Strada source code
./perla --strada input.pl
```

**Architecture:** Lexer → Parser → AST → CodeGen (C) or StradaGen (Strada bytecode)

**Components** (`perla/lib/Perla/`):

| File | Purpose |
|------|---------|
| `Lexer.strada` | Perl 5 tokenizer |
| `Parser.strada` | AST generation with lib path resolution |
| `AST.strada` | Node type definitions |
| `CodeGen.strada` | C code generation (compiled mode) |
| `StradaGen.strada` | Strada code generation (VM mode) |
| `XS.strada` | XS/C extension module support |

**Testing:**

```bash
./perla/t/run_tests.sh          # Run all 53 tests (compiled mode)
./perla/t/run_tests.sh --vm     # Run all 53 tests (VM mode)
```

**Supported Perl features:** OOP (bless, inheritance, method dispatch), closures with variable capture, regex (s///e, backreferences, quantifiers), string interpolation, file I/O, map/grep/sort, try/catch (eval/die), destructuring, XS modules, `format`/`write` (Perl text-template reports, including `$~`/`$^`/`$=`/`$%`/`$^A`, `formline`, per-handle formats), `tie`/`untie`/`tied` on scalars, hashes, arrays, and filehandles, typeglobs and aliasing (`*A = *B`, `*A = \$x`), `goto LABEL`, `state` variables, `local` on slices, full UTF-8 string semantics (SVf_UTF8 flag), Unicode normalization (Unicode::Normalize / utf8::), and Encode transcoding (Latin1/CP1252/ASCII).

## Interpreter / VM

The Strada interpreter (`strada-interp`) executes Strada programs without generating C code via a bytecode VM backend. Located in `interpreter/`.

```bash
# Build the interpreter
make interpreter

# Run a program
./interpreter/strada-interp program.strada

# REPL
./interpreter/strada-interp
```

**Architecture:** Source → Lexer → Parser → AST → Bytecode Compiler (`vm_compiler.c`) → VM Execution (`vm.c`)

**Key files:**

| File | Purpose |
|------|---------|
| `interpreter/vm.h` | Opcode definitions, VM structures (120+ opcodes) |
| `interpreter/vm.c` | VM execution engine |
| `interpreter/vm_compiler.c` | AST-to-bytecode compiler |
| `interpreter/Main.strada` | REPL and file execution entry point |

**Testing:** `interpreter/test/run_tests.sh` (61 tests, bytecode VM) and `run_compiler_tests.sh` (the compiler test suite executed through the VM — **at parity: 108 pass / 0 fail**, 12 skips). See `docs/INTERPRETER.md`.

**VM parity notes (2026-06):** the VM executes the full compiler suite. Key machinery: a **generic runtime bridge** (`interpreter/vm_generic_builtins.inc`, generated by `tools/gen_vm_generic_builtins.py`) exposes ~235 `sys::`/`math::` runtime functions through `vm_to_sv`/`sv_to_vm` (both depth-capped — cyclic structures fall back safely); **`vm_execute_call` is re-entrant** (exec_base watermark instead of frame_count==0), which enables nested bytecode calls from opcode handlers — used by hash `tie` (TIEHASH/FETCH/STORE) and available for future traps; `before`/`after` method modifiers compile to **synthesized wrapper chunks** (dispatch can't run hooks mid-opcode); `s///e` compiles an inline find/eval/append loop over a new `OP_REGEX_FIND` opcode (the parser already supplies the parsed replacement as `eval_expr`); `tr///` delegates to the runtime's `strada_tr` (full d/c/s/r + count); regex `i/s/m/x` flags fold into an inline `(?...)` pattern prefix at compile time; named captures read the PCRE2 name table. **VM parity (Audit 20 M4)**: VM hashes iterate in insertion order with
the compiled runtime's LIFO reuse of deleted slots (`VMHash`: dense
`entries[]` + `index[]`, `free_head`; the JIT first-probe reads `index`);
regex match/`s///`/`s///e` patterns interpolate `$x`, `${x}`, `$h{k}`,
`$a[i]` (`compile_rx_dynamic_pattern`, pattern index 0xFFFF = pattern on the
stack); all `__C__` blocks of a program JIT into ONE shared object
(`cblock_jit_compile_n`) so file-scope statics are shared (per-block
fallback if that fails); `@{$r} = LIST` / `%{$r} = LIST` replace in place
(`BUILTIN_CONTAINER_REPLACE`); a map block whose value is `[..]`/`{..}`/`\X`
yields one element (`vm_map_value_kind`); `printf`, `free`/`release`,
`getaddrinfo`, `hash_get/hash_set`, `set_package`, `readline` and bare
`strada_*` runtime calls work. Also (M4 part 2): `$_` outside a
topicalizer is the global `main::_`; `reverse(LIST)`; list-valued slice
indices/keys; `sprintf`/`pack` list args (`BUILTIN_SPRINTF_LIST` /
`BUILTIN_PACK_LIST`); list-context regex (`compile_regex_list` ->
`strada_regex_list`); `s///` replacement interpolation; `split(/$p/)`;
`'('` into an int is 40 (`vm_try_char_code`); scalar `splice`;
autovivifying `push/unshift/splice` targets (`compile_mutable_array_target`,
`BUILTIN_AUTOVIV_ARRAY`); `keys` resets `each`; `delete @h{...}`;
`chomp(@a)`; `(LIST) x N`; `return ()` / `my $x = ()` are undef; `gc_*`,
`spew_fh`, `*_default_capacity`. The generic bridge maps `core::X` to the
runtime's `strada_X` when not harvested and passes NULL for omitted
trailing parameters (`vm_generic_builtin_find_min`); the generator also
harvests per-arity calls inside handler blocks (743 entries). M4 part 3: `::f()` in `use`d modules; `core::coro_yield_io` returns 0
(no green tasks in the VM yet, so Async::Task takes its blocking paths);
VM-native `core::poll` (writes revents into the caller's hashes); readline
limit + sockets; `+>>` and NUL-path rejection in open/spew (spew returns
1/0); print/say return 1; in-memory handles sync after bridged calls; lazy
builders (`ast_new_method_call` sets `base_object`); C structs modelled as
hashes with C field storage (`vm_emit_struct_new`,
`BUILTIN_STRUCT_FIELD_STORE`: int32 / double / 63-byte str); cstruct_* short
forms; constructor-less `Pkg::new`; string negation; `""`-only numification
and `-$obj` via `-`; tied-hash clear fallback; `release($sref)`; foreach
aliasing write-back (`vm_node_writes_var`, `BUILTIN_FE_WRITEBACK`) and
restore of a pre-existing loop variable (skipped in tie programs, like the
compiled backend's `uses_tie`); magic string ++ (`BUILTIN_INCR_VALUE`, JIT
slow path); string ranges; `ref(\$ref)` is "REF". M4 part 4: futures -- an `async func`
call / `async::spawn` hands an exported closure + argument list to the
runtime pool (`BUILTIN_ASYNC_OP`; `await`, all/race/timeout/cancel/is_done/
is_cancelled/sleep/cancelled/map/select/io_wait/resolve/pool_*); `thread::`
mutex/cond/tls via the bridge; trapped channel send; green tasks on the
runtime coroutines (`BUILTIN_CORO_OP`): a task's VM code runs in its own
worker VM (`vm_exported_closure_call` + `strada_coro_in_task()`),
`g_active_vm` follows resume/yield, and `local` is per task
(`vm_task_locals_swap`); exact IV/UV/NV integer promotion
(`vm_exact_int_arith`, `vm_from_int128`, UV literals via
`BUILTIN_NUMIFY_EXACT`; int-declared targets still wrap);
`core::exception_trace` (captured at OP_THROW); `c::callback` (interpreter
built with HAVE_LIBFFI); `utf8::normalize`; `link_lib` libraries are linked
into __C__ JIT objects (`cblock_link_flags`). VM limits that remain:
raw pointers into variables (`core::int_ptr`) are compiled-only, and
`refcount()` means nothing there. (DESTROY ran at GC time until 2026-12-20;
see "VM: DESTROY at the last reference" below.) `interpreter/Makefile`: the front-end object
depends on `vm.h` (its `__C__` blocks include it). VM stack-value convention: **only string temporaries are owned by the stack** — consume sites must use `vm_temp_free` (freeing a shared container/filehandle/closure is a use-after-free; this was the `defined($fh)` corruption bug).

**VM parity batch (Audit 20, 2026-11-18)**:
- **Overloads.** In a program that declares any `use overload` (`g_prog_has_overloads`, found by scanning the AST, because the overload table is filled only after the functions compile), the compiler emits `OP_STR_OV` after the string operands of `length`, `uc`, `lc`, `substr`, `index`, `ord`, `split` and the `=~` subject. The opcode leaves non-objects alone.
  - Hash keys and array indexes are converted at run time (`VM_KEY_OV` in `OP_HASH_GET`/`SET`/`EXISTS`/`DELETE`, `VM_IDX_OV` in `OP_ARRAY_GET`/`SET`), which covers every compile path (slices, lvalues).
  - `vm_exec_builtin` converts blessed arguments per builtin (`vm_builtin_ov_kind`: string, number via `0+`, or abs).
  - String compares and `x` stringify after `VM_TRY_BIN_OV` finds no operator overload (`VM_STR_OV_PAIR`). `join` stringifies each element and lets a throw propagate.
  - `vm_to_num_vm` and `vm_to_int_vm` honor `0+`; sprintf's numeric conversions do too.
  - `.=` dispatches `.` in `OP_APPEND_LOCAL` and `OP_APPEND_CONST`. The JIT step helper resumes the interpreter (`VM_JIT_INTERP`) for a blessed operand of NOT, CONCAT, APPEND, STR_LEN or BUILTIN.
  - `abs` with only `-` overloaded is `$x < 0 ? 0 - $x : $x`, compared through `<` (also in the runtime's `strada_overload_unary`).
- **Regex.** `while (S =~ /re/g)` keeps a per-loop position local and matches through `OP_REGEX_FIND` plus `BUILTIN_REGEX_GPOS_NEXT` (`compile_regex_g_cond`). It is reset when the while statement starts, like the compiled `__gpos_N`.
  - Captures hold `VM_RX_MAX` (256) groups; `regex_ngroups` is the pattern's group count, so `captures()` lists unmatched groups as undef.
  - An unset `$N` is undef.
- **I/O.**
  - `<$fh>` drops only the `\n`.
  - `@a = <$fh>` is `BUILTIN_READ_ALL_LINES`.
  - `STDIN`, `STDOUT` and `STDERR` are values (`BUILTIN_STD_HANDLE`, wrapping an immortal runtime filehandle, so it is never fclose'd by GC), and `<STDIN>` reads stdin.
- **Calls.** A call with more than 255 arguments uses the spread opcodes, since argc is a u8 operand.
- **Name resolution.**
  - An unqualified call resolves to the current package's function, then main's, then `qw_imports`. The any-package alias fallback applies only where no package is known.
  - File-level `my` and `const` are lexical. A redeclaration is registered as `NAME__shadowN`, and a function sees the nearest declaration before it in its own file (`file_my_lexical_key`). `Pkg::CONST` uses the `const_pkg` that the parser records (Semantic uses it too).
  - A redundant `extern func Pkg::f` declaration is skipped.
  - `use Mod;` calls `Mod::import(PKG, [])` from a synthesized `__import_calls` begin chunk.
- **Scoping and types.**
  - `my $x = INIT` adds the slot after compiling INIT.
  - An `int` parameter (`local_rawint`, `VMChunk.rawint_slots`) is converted where it is an operand of int `+ - * %`, as in compiled use-site conversion. The fused local ops do this in their slow paths (`vm_rawint_operand`), so fib-style code keeps its fast paths. The generic path emits `OP_CAST_INT`.
- **Builtins.** `core::getenv` of an unset name is undef, `core::stat`/`lstat` go through the runtime, and `tell` on a closed handle is -1.
- **Interpreter front end.** `VM error:` goes to stderr. The REPL's `is_balanced` waits for heredoc terminators and continues after a trailing binary operator.
  - Trailing `/`, `<` and `>` do not count as operators (`s/a/b/`, `<$fh>`); `->` and `=>` do.
  - In the REPL and eval, a module's `import()` runs once (`%g_eval_vm_imports_done`), and a redeclaration with an initializer is seeded with the earlier value (`keep_seed`).
- **One empty-hash element (2026-11-25).** `BUILTIN_ARRAY_SHALLOW_COPY` (array initializer/assignment from one value) no longer treats an empty hash as the empty list: `my @a = (Pkg::new())` lost an attribute-less object. `()` as a value is still an empty hash in the VM, so the places that relied on that case make an empty array themselves (`compile_empty_list_as_array`): `return ()` and `return C ? LIST : ()` in an `array` function, and `my @a = C ? LIST : ()` / `@a = C ? LIST : ()`. Compiled code got that last form wrong until 2026-11-26 (see "`?:` as the value of an array" under the 2026-11 semantics list). Test: `t/bugfix_tests/vm_one_empty_hash_element.strada`.
- `interpreter/test/run_tests.sh` accepts `test_X.stdin`, `test_X.stdout_only` and `repl_X.input`/`.expected` sessions.

**VM performance, tier 1 (2026-11-18)**: the user wants the VM fast before more parity work. Profile with callgrind (perf is blocked on the dev box), using a `-g` copy of `vm.c` linked against the existing `interp_*.o`.
- **`int` parameters keep the JIT.** The prologue that converts an `int` parameter starts with `OP_JMP_IF_INT_LOCAL`, which skips the conversion when the argument is already an integer or undef. The JIT compiles that opcode. The old prologue began with `OP_DEFINED`, which the JIT doesn't compile, so every function with an `int` parameter bailed out on every call (fib(32): 0.23s to 0.04s).
- **Function lookup by name is hashed.** `VMProgram.fn_index` is open-addressed, maintained by `vm_program_add_func`, and the first registration of a name wins.
- **The collector's `DESTROY` lookup is cached per VM.** `destroy_cache` is keyed by class name and reset when the program or its function/inheritance counts change. oop was spending 46% of its time on this lookup.
- **Regex captures are cleared only up to `regex_hw`.** That high-water mark is raised by every capture and capture-name writer.
- **`$x = $x . A . B ...` appends in place** when every part is a literal or a variable other than `$x` (`is_self_concat_chain`). This is skipped in programs that use `tie` or overloads. bench_utf8 was quadratic here.
- **The `__C__` JIT cache key includes the runtime and VM headers** (size and mtime) and the sizes of `VM`/`VMProgram`/`VMChunk`. A cached `.so` built against an older `vm.h` read stale struct offsets: lib/Eval's blocks segfaulted.
- Test: `interpreter/test/test_vm_perf_c20.strada`.
- Gate VM changes with the suites run twice, JIT on and off (`--no-jit` on both runners and on `t/examples_parity.sh`). After a `vm.h` change, rebuild `lib/Eval.o` (`make lib/Eval.o`).

**VM performance, tier 2 (2026-11-18)**: callgrind instruction counts fell by up to 47% (closures 47%, hotpaths 30%, binary_trees 21%, oop 15%, data 9%); details in CLAUDE_DEEP_DIVE.md.
- Closures and variadic functions run in the JIT, and JIT code calls an already-compiled callee directly (`vm_jit_call_prep` / `vm_jit_closure_prep` build the frame in C and return the entry).
- `%`, `!`, `scalar(@a)`, `defined` and int captures are native JIT code.
- The step helper handles only the plain case of `<=>`, hash get/set and `bless`. Anything else bails (`jit_step_bail`, `VM_JIT_INTERP`) and the interpreter's handler runs the opcode, so tie, weak refs and overloads stay in one place.
- Integers stringify without `snprintf` (`vm_i64_to_cstr`).
- Test: `interpreter/test/test_vm_perf_c20b.strada`.

**VM performance, round 3 (2026-11-18)**: compute -21%, functions -12%, binary_trees -12%, sort -10%, data -9%, everything else 0-8% fewer instructions; details in CLAUDE_DEEP_DIVE.md.
- JIT integer add/sub use the CPU overflow flag on values shifted into the top 50 bits; calls use the callee's constant facts; fib is 11% fewer instructions.
- Integers outside the 50-bit inline range come from the cell pool, and `+=` on them has a direct path (4.7x fewer instructions).
- Push, `{}`/`[]`, `.`, hash get/set, `bless` and `<=>` have their own JIT helpers (`jb_emit_op_helper`); `<=>` on ints is native.
- `try`, `sprintf`, `map`, `chr`, `uc`/`lc`, `split`, `delete`, `isa`, closure creation and constant-pattern regex no longer leave JIT code. Their interpreter code moved into shared `vm_op_*` functions.
- `core::exception_trace()` keeps the throw site's frames when a nested run re-raises the exception (`VM.exc_trace_keep`).
- Known VM parity gaps around int64 overflow (untyped `+`, `++`) are listed in CLAUDE_DEEP_DIVE.md.
- Test: `interpreter/test/test_vm_perf_c20c.strada`.

**VM performance, round 4 (2026-11-19)**: closures -21%, oop -20%, functions -14%, hotpaths -13%, compute -12%, binary_trees -5%, sort -4%; details in CLAUDE_DEEP_DIVE.md.
- JIT calls compare `frame_count` with one bound, `VM.jit_frame_limit` (min of `frame_cap` and `recursion_limit`; call `vm_frame_limit_update` after changing either). Self-calls are a direct `call rel32`, and compiled callees skip the `jit_state` check.
- RETURN takes the slow path only when the top try handler belongs to the returning frame, not whenever any `try` is active.
- `return <int expr>` hands the value to RETURN in a register (`ret_fuse_*`, `jb_return_after`), and `LOAD_LOCAL; PUSH_I8/LOAD_LOCAL; EQ..GE; JMP_IF_FALSE/TRUE` compares and branches in one step. Both keep the standalone code for other paths into it.
- Closure calls push their frame in JIT code; `vm_jit_closure_prep` is the fallback.
- Constant-key hash get/set in JIT code scan all slots of a small (inline) hash, not only the first.
- `vm_execute_call_cl` (calls from C: sort comparators, tie, overloads) runs an already-compiled function's JIT code directly; `vm_execute_call_full` is the interpreter, and resumes the frame if that code bails or throws.
- `foreach my $x (A..B)` with int-typed bounds counts in a hidden local instead of building the list (`fe_range` in vm_compiler.c), the compiled backend's rule.
- Test: `interpreter/test/test_vm_perf_c20d.strada`.

**VM performance, round 5 (2026-11-20)**: strings -69%, data -28%, regex -20%, binary -8%, pipeline -7% (scaled instruction counts); all other benchmarks unchanged. Only `interpreter/` changed.
- **Lazy regex captures.** After a PCRE2 match the VM keeps one copy of the matched span and the group offsets (`vm_rx_record`; `VM.rx_subj`/`rx_ov`/`rx_lazy`). `$N`, `captures()`, `named_captures()` and `capture()` read them directly (`vm_rx_get`; named groups come from the pattern's name table, `rx_name_re`). Any other code that touches `regex_captures[]` must call `vm_rx_materialize()` first. `vm_store_regex_capture` does that itself, and so does evicting the pattern from the regex cache.
- **`s///` with a plain-text replacement** (no `$` or `\`) runs in the VM (`vm_subst_native`): a literal pattern without flags is a `memmem` replace, anything else loops `pcre2_match` over the VM's cached pattern. Other replacements still use `strada_regex_replace_capture_len2` plus `vm_sync_runtime_captures`. Captures follow Perl. The first match is recorded. A pattern without groups sets `$&` and leaves `$1..` undef (2026-11-26; it kept the previous groups until then). The compiled literal fast path (`strada_subst_sv_cnt`) records its first match the same way (`strada_subst_record_literal`, 2026-11-20); before, it left `$&` at the previous match. It builds the previous match's captures only when that match had groups to keep (about 9% more instructions on a loop of literal `s///`, no wall-clock change). 
- **`split` on a separator without regex metacharacters** builds VM strings directly (`vm_split_literal`; `" "` awk mode and regexes still go through the runtime).
- **`vm_exec_builtin` no longer calls `setjmp`** (moved to `vm_substr_replace_guarded`). A `setjmp` anywhere in a function stops gcc from sharing stack slots between its blocks, so the case-local buffers added up to a 95 KB frame. `-fstack-clash-protection` probed it page by page on every builtin call, and it was a large share of a green task's stack. The frame is now 7.4 KB. Keep `setjmp` out of `vm_exec_builtin` and other large dispatch functions.
- **`<$fh>` and `@a = <$fh>`** read with `getline()` into `VM.rl_buf` (default `$/`; the limit form keeps the `fgetc` loop).
- **Tried and dropped:**
  - A 64K-object GC floor collected less often but added 13-32% instructions on gc/oop/closures.
  - A sprintf fast path through glibc `snprintf` was slower than the runtime's own formatters, even with the argument conversions.
- Test: `interpreter/test/test_vm_perf_c20e.strada`.

**VM performance, round 6 (2026-11-29)**: interp -48%, round5 -41%, gc -13%, data -13%, array_hash -10%, regex -8%, utf8 -7%, sort/pipeline/binary_trees -4%, oop -3% (scaled instruction counts; compiled counts unchanged). Only `interpreter/` changed; details in CLAUDE_DEEP_DIVE.md.
- A `.` chain of three or more operands (interpolation desugars to these) is one `OP_CONCAT_N` (`collect_concat_leaves` in vm_compiler.c, `vm_concat_n` in vm.c): one allocation instead of an intermediate string per operand. Not emitted in programs with overloads (`g_prog_has_overloads`), which keep pairwise `OP_CONCAT` and its `.`/`""` dispatch.
- `vm_hash_fn_n` ends with murmur3's 32-bit mixer. Index positions are `hash & mask`, and djb2 values of keys differing only at the end sat in neighbouring positions: linear probing ran about 7 probes per new key. Every VM hash value comes from this function (constant strings too), so nothing else changed.
- A collection skips the finalizer scan when no function name contains `DESTROY` (`VMProgram.destroy_funcs`, counted in `vm_program_add_func`, so `__modwrap` wrappers count).
- `join` on an untied array in a program without overloads is `vm_join_plain` (strings copied from their values; the old path malloc'd a copy of every element). `keys`, `join` and `x` have JIT helpers (`vm_jit_h_hash_keys`, `vm_jit_h_join`, `vm_jit_h_str_repeat`; a tied container or a program with overloads bails to the interpreter). Before, the first of them in a function sent the rest of the call to the interpreter until the next backward jump.
- Found on the way, fixed 2026-11-29: `join(",", ())` / `join(SEP)` in the VM threw "Undefined function: join" (the parser drops `()` from arguments, so the call had one argument). It is now "" after SEP is evaluated, as compiled and Perl (test `t/bugfix_tests/vm_join_without_list.strada`).
- Test: `interpreter/test/test_vm_perf_c20f.strada`.

**VM performance, round 7 (2026-11-29)**: round5 -23%, oop -18%, gc -3%, hotpaths -3%, exceptions -2%, sort -1.5% (scaled instruction counts; compiled unchanged). Only `interpreter/`; details in CLAUDE_DEEP_DIVE.md.
- A generated constructor's named-argument loop runs as one `BUILTIN_CTOR_PAIRS` (the VM compiler finds the `while ($__i + 1 < scalar(@args))` loop in a synthesized `new`, `CompCtx.is_synth_ctor`); the loop stays behind it for keys that are not plain strings.
- Object class names are one process-wide copy per name (`vm_cls_intern`, never freed): bless no longer strdups and objects no longer free them; every object `class_name` must point into that pool (clones share the pointer). `VMProgram.class_names` holds the shared copies and compares pointers; `VM.bless_cache` skips the lookups for a repeated class name.
- A zero-argument method call that resolves to a plain accessor reads the slot without a frame. `vm_chunk_accessor` recognizes the threaded code `LOAD_LOCAL 0; HASH_GET_CONST k; [CAST_INT|CAST_NUM]; RETURN` with one fixed parameter (`VMChunk.acc_state`/`acc_cast`/`acc_kidx`), which is what `has` getters compile to; overrides and modifiers resolve to other functions, so they never match. The read falls back to the call for a tied object, a weak reference in the slot, or a value the cast would change. JIT: the native call-site-cache path calls `vm_jit_acc_read` for such callees (checked before "callee compiled", since accessors read this way are never compiled).
- Interned hash keys are stored as permanent strings (the `VMConstString` layout), so `keys()` returns them without a copy (`vm_hash_keys`).
- Found on the way, fixed 2026-11-29 (the user's decision: a typed getter always returns a number): a `num` getter over a slot written raw (`$o->{v} = "2.5q"`) gave "2.5q" compiled and 2.5 in the VM. Only the compiled INLINED read returned the raw slot; a dynamic call, a `num` function and the VM converted. The inlined value read now goes through `strada_attr_num_value` / `strada_attr_int_value` (strada_runtime.h: a plain value of the type passes through, anything else is converted as a num/int function return: undef 0, 2.9 into int 2, a reference its address). Test `t/bugfix_tests/typed_accessor_read_converts.strada`.
- Test: `interpreter/test/test_vm_perf_c20g.strada`.

**VM performance, round 8 (2026-11-29)**: oop -48% (scaled instruction counts; compiled unchanged). Only `interpreter/`; details in CLAUDE_DEEP_DIVE.md.
- `Pkg::new("k", v, ...)` of a generated constructor is built at the call site by one `BUILTIN_CTOR_NEW` (`try_inline_ctor` in vm_compiler.c, `VMProgram.ctor_descs`): the steps (literal defaults, int/num conversion, required checks, bless) are read from the generated `new` itself, and the entry positions are fixed at compile time. Anything else keeps the call: non-literal defaults, a missing required attribute, overloads in the program, a modifier on any `new`, non-literal keys, list values, REPL/eval compiles. Per object 2503 -> 1125 instructions (compiled 280).
- Tests: `interpreter/test/test_vm_perf_c20h.strada`, `test_vm_ctor_inline_values.strada` (sources mutated after construction, defaulted strings changed per object, list contexts).

**VM JIT on 64-bit ARM (2026-12-29)**: the JIT was x86-64 only. vm.c describes each opcode once in `jb_*` operations; `interpreter/vm_jit_x64.inc` and `vm_jit_arm64.inc` hold them as machine code (register and condition names are x86's in both). Add an operation to both files and to `interpreter/test/jit_ops_test.c` (`t/t_jit_ops.sh`); no raw bytes in vm.c. Off on Apple processors, where nobody ran it (`-DVM_JIT_TRY_ARM64`). Whether a collection may run is `VM_GC_MAY_RUN(vm)`, not `exec_base == 0`: a function first called from JIT code never collected (550 MB for a loop that needs 12). Details in CLAUDE_DEEP_DIVE.md "VM: the JIT's two instruction layers".

**VM: DESTROY at the last reference (2026-12-20)**: a program run from a file that defines a `DESTROY` runs it when the object's last reference goes, as compiled code does; it used to run when the VM's collector next ran. Only `interpreter/` changed (compiled programs are unaffected; rebuild `lib/Eval.o`, which links the VM). The mechanism in full, the argument for the bounded scans and the list of remaining differences are in CLAUDE_DEEP_DIVE.md "VM: DESTROY at the last reference".
- **Mode.** On when the program defines a function named `...DESTROY` (`g_prog_dtor`, `VMProgram.dtor_mode`), is a whole program from a file, and its VM is the first of the process (`vm_dz_enable` in Main.strada). Off in the REPL, `-e`, lib/Eval and Strada::JIT, and from the moment a second VM exists (thread, task, eval: `vm_new_base` sets `g_dz_dead`): there the collector decides, as before. A program without `DESTROY` gets the bytecode it always got.
- **Mechanism.** The VM still counts no stack references. `VMObjHeader.d_own` (former padding) counts the HEAP slots holding an object (array items, hash values, cells, captures, scalar-reference cells): every store goes through `vm_dz_put` / `vm_dz_slot_set` / `vm_dz_cell_set`, every removal through `vm_dz_dec`; targets of uncounted edges (tie, element reference, in-memory handle) are pinned (`vm_dz_pin`). An object with `d_own` 0 is looked for on the VM stack. Only tracked objects are followed (`VM_DZ_TRACK`): blessed into a class with a `DESTROY`, a container that had a tracked value stored into it (its holder is found on the stack by `d_ptag`, `vm_dz_taint_up`), and every closure and scalar reference from birth (they hold captured variables' cells). Such an object is either known to sit in a local slot (`dz_hm`; looked at again only when that slot is overwritten or cleared or its frame ends) or in `dz_un`, which `OP_DTOR_POLL` (emitted after every statement, `compile_stmt`) resolves. `OP_CLEAR_LOCALS`, `OP_RETURN` and the catch entry destroy directly. `vm_dz_kill` runs `DESTROY` and releases the children, depth first.
- **Scans are bounded, by frames.** An object no heap slot ever held (`VM_DZ_OWNED` clear) reaches another frame only as an argument (up) or as a result or thrown value (down), and the downward moves are hooked. Each `dz_un` entry has `flo`, a frame start below which nothing holds the object: 0 unless the compiler said the object was allocated by the running call (`OP_DZ_FRESH` after `bless` of a literal or `\%local`), lowered when a frame ends. The poll scans upward from it, so a home is in the LOWEST frame holding the object and copies further up do not matter; when the home goes, only its frame is looked at, and when that frame returns, only the result. A child with one holder ever (`VM_DZ_MULTI` clear) is looked for from `fev`, the lowest `flo` its parent ever had. Without all this, 200 frames with one destructible local each ran 6.7x slower. Two wrong versions of the bound destroyed live objects (`c($o, ($o = undef))`: a frame that passes a value on and drops its own copy); read the deep-dive section before touching it.
- **Statement temporaries.** The compiler clears each statement's hidden locals (`__asg_v0`, `__fe_arr`, ...) at the end of the statement (`CompCtx.stmt_hid`); they kept values alive until the block ended.
- **Semantics matched to compiled code**: reverse declaration order at scope exit, depth-first teardown, `DESTROY` again after a resurrection, an exception from `DESTROY` reaches the code that dropped the object.
- **Remaining differences.** (Temporaries die at the end of their statement on both backends since 2026-12-27.) Deaths inside nested runs (sort comparator, tie / overload handler, `DESTROY` body) wait for the statement outside. Cycles, pinned objects, weak scalar references, a holder that was not on the stack when its inner container first got a tracked object, a class that gains `DESTROY` by a later `inherit()`, and programs with threads / tasks / eval: the collector. `refcount()` means nothing in the VM.
- **Safety and the checking tools.** Nothing here frees memory (the collector still does), so a mistake cannot corrupt memory: a missed decrement is a late `DESTROY`, a missed increment or a wrongly bounded scan an early one. `interpreter/test/dz_check/`: `build.sh` makes a checking interpreter (`-DVM_DZ_VERIFY`: a mark pass before every death, every `d_own` against the heap's true in-degree; `-DVM_DZ_FORCE`: mode on for every program, every blessed object tracked), `corpus.sh` runs programs under it, `fuzz.sh` + `gen.py` run random programs that move objects between variables, parameters, results, containers, closures and exceptions. On 2026-12-20: 0 failures over 627 programs per run (forced / unforced, JIT on / off) and 600 random programs on the final code (1,550 seeds over its last revisions); AddressSanitizer clean over 114 runs. Rerun after touching a store path, the scans or frame handling in vm.c. A new store into container storage needs `vm_dz_put` / `vm_dz_dec`; new native JIT stores into heap objects must not be emitted when `prog->dtor_mode` is set; a header built without `vm_gc_init_hdr` must zero `d_own` / `d_flags`.
- **Cost** (callgrind, scaled benchmarks, against 3eaab10). Programs without `DESTROY`: -2.0% to +0.5% on eight VM benchmarks measured by hand, and in `t/bench_gate.sh` nothing over 1% (up: bench_oop +0.91%, bench_strings +0.68%; down: binary_trees -1.97%, pipeline -1.81%): one flag test on the store paths the JIT does not specialize. With a `DESTROY` class defined and one live object in `main`, nothing dying: +4.6% to +12.6%, closures +35.1% (every closure is followed from birth). Each destroyed object adds about 750 instructions: bench_oop with an empty `DESTROY` on its hot class +28.6%; a function that only makes such an object and recurses, 200 deep, +51% (+570% before the scans were bounded).
- Tests: `t/bugfix_tests/vm_destroy_at_last_reference.strada` (27 cases), `vm_destroy_nested_owners.strada` (20), `vm_destroy_across_frames.strada` (15), `vm_destroy_passed_on_and_dropped.strada` (3), `vm_destroy_child_outlives_parent.strada` (2), `vm_destroy_loop_scope.strada` (8), each one expected line for compiled, VM and VM without JIT; the same programs as `interpreter/test/test_vm_destroy_*.strada`. Three tests lost their `VM-SKIP` (`oop_weaken_destroy_overload`, `instance_pool_children_released`, `mem_simplify`).
- Found on the way: `my %s = $hashref` aliased the caller's hash compiled and copied it in the VM. Compiled code copies since 2026-12-21 ("Ninth pass").

## Language Features Reference

### Namespaces

- **`core::`** (preferred) - System/libc functions: `core::open()`, `core::fork()`, `core::getenv()`, `core::caller()`, `core::full_profile_start()`, `core::full_profile_stop()`, etc.
- **`sys::`** - Legacy alias for `core::` (both work, `core::` normalized to `sys::` at compile time)
- **`math::`** - Math functions: `math::sin()`, `math::sqrt()`, `math::pow()`, etc.
- **`async::`** - Async/threading: `async::all()`, `async::channel()`, `async::mutex()`, etc.
- **`c::`** - Low-level memory: `c::alloc()`, `c::free()`, `c::is_null()`, etc. Plus **`c::callback($closure, "ret", "args")`** (libffi trampolines — see below)
- **`utf8::`** - UTF-8 validation: `utf8::is_utf8()`, `utf8::valid()`, `utf8::downgrade()`, etc.
- **`usb::`** - USB device access (requires libusb): `usb::open_device()`, `usb::bulk_transfer()`, etc.
- **`ssl::`** - TLS/SSL sockets: `ssl::connect()`, `ssl::read()`, `ssl::write()`, etc.
- **`re::`** - Regex function forms (preferred): `re::match()`, `re::replace()` (regex, **first** match), `re::replace_all()`, `re::capture()`, `re::captures()`, `re::named_captures()`
- **`str::`** - Literal (non-regex) string replace (preferred): `str::replace()` (**all** occurrences), `str::replace_first()`
- **`sb::`** - StringBuilder (preferred): `sb::new()`, `sb::append()`, `sb::to_string()`, `sb::length()`, `sb::clear()`, `sb::free()`

#### Namespaced builtin aliases (2026-06)

Strada-specific builtins that historically lived in the bare namespace now have preferred namespaced spellings; the bare names remain as legacy aliases. Besides `re::`/`str::`/`sb::` above, these bare builtins gained `core::`-qualified forms: `hash_new/hash_get/hash_set`, `deref/deref_array/deref_hash/deref_set`, `refto/is_refto/derefto/is_ref`, `refcount`, `dumper/dumper_str`, `stacktrace/stacktrace_str`, `set_package/inherit/blessed`. Perl-heritage builtins (`say`, `push`, `substr`, ...) stay unqualified.

**Mechanism** (keep it this way): all aliases normalize to the canonical bare names in ONE place — `ast_normalize_call_name()` in `compiler/AST.strada`, called from `ast_new_call()` at parse time. Semantic, CodeGen, and every codegen predicate (`needs_temp_cleanup` etc.) only ever see the canonical spelling, so there is nothing to keep in sync downstream (see the name-resolution unification rule in the CodeGen checklist). To add a new alias, extend that map — do NOT add per-name alias checks in CodeGen. One lexer assist makes `str::` possible: a word immediately followed by `::` is always lexed as IDENT, never as a keyword (so the `str` type keyword can name the namespace). `re`, `str`, and `sb` are effectively reserved package names for `pkg::func()` calls. Test: `examples/test_namespaced_builtins.strada` (registered in `t/t_core.sh`).

### OOP System

```strada
package Animal;
has ro str $species (required);    # Moose-style attributes
has rw int $energy = 100;          # rw = getter + set_NAME() setter

func speak(scalar $self) void {
    say($self->species());
}

package Dog;
extends Animal;                     # Inheritance
has ro str $name (required);

before "bark" func(scalar $self) void { say("[preparing]"); }
func bark(scalar $self) void { say($self->name() . " barks!"); }
after "bark" func(scalar $self) void { say("[done]"); }

package main;
func main() int {
    my scalar $d = Dog::new("name", "Rex", "species", "dog");
    $d->bark();           # before/bark/after hooks fire
    say($d->isa("Animal")); # 1
    return 0;
}
```

No-parens methods use `@_` (object prepended): `func bark { my $self = shift; say($self->name() . " barks!"); }`

Features: `has ro|rw`, `extends`, `with` (roles), `before`/`after`/`around` hooks, `(required)`, `(lazy)`, `(builder => "method")`, auto-generated constructor with named args, `isa()`, `can()`, `AUTOLOAD`.

`(required)` is enforced by the generated constructor (it throws "Missing required attribute ..."); a call that omits one is not inlined (`inline_ctor_missing_required`). An attribute with a builder gets an accessor that calls the builder on first read while unset and stores the result; such accessors are never inlined as plain hash reads. Named arguments may be written `Pkg::new(name => "x")`: in call arguments the fat comma is a comma (`ast_add_arg` spreads the pair the expression parser builds for `=>`).

### Function attributes (2026-12-24, the user's request, for porting Drogo)

`func name(PARAMS) TYPE :Name :Other(ARGUMENT) { }` (after the name for a
no-parens function). Before `main`, in source order, each attributed
function's package gets
`PKG->MODIFY_CODE_ATTRIBUTES(NAME, \&PKG::NAME, "Name", "Other(ARGUMENT)")`,
found by inheritance; the list it returns is the attributes it does not
know, which is a fatal "Invalid CODE attribute(s): ..." naming the
function, as is a package with no such method. The handler gets the name
as well as the reference (Perl gives only the reference). ARGUMENT is raw
text. In package main the handler is called as a function.
- **A front-end rewrite**, so both backends have it; the VM did not
  change, and the code generator and runtime only for module objects
  (below). Lexer: after `:` and a word character,
  `lex_try_attr` looks for `NAME(balanced text on one line)` followed by
  `{` or the `:` of another attribute, and makes one `ATTR` token whose
  value is the text as written. The check of what follows is what keeps
  `C ? X :f(1)` a ternary. A plain `:Name` is the tokens COLON IDENT.
  Parser: `parse_func_attrs` (called from `parse_function`) stores the
  texts in `$fn->{"attrs"}`; `attr_begin_block` writes the handler call as
  Strada source, parses it with a sub-parser and returns a BEGIN block
  (flagged `attr_block`), which the two function loops (`parse_program`,
  `load_module`) add right after the function. So attributes run where a
  `BEGIN` block written after the function would, interleaved with the
  program's own BEGIN blocks.
- **Zero impact without attributes**: no token, AST node or generated line
  differs. Checked by compiling 756 files (benchmarks, examples, lib,
  tools, the bug-fix and VM tests) with the compiler before and after:
  the C is byte-identical.
- **Units loaded next to other objects defer** (`attr_defer_mode`,
  CodeGenStmt.strada). A module object runs its start-up in its own
  constructor, and constructors run in link order: the object that holds
  the handler's data may not be initialized yet, and what the handler
  stored was lost without a message (measured: `our hash %flags = ();` in
  the handler's module, the attributed module's object linked first). So
  a unit without `main()` that is a module object (`-M`), or that links
  objects or archives, does not call its attribute blocks from the
  constructor: it emits `static void __strada_attr_apply(void)` (the
  calls of those `__begin_N`) and `strada_attr_defer(__strada_attr_apply)`,
  and its metadata carries `attrd:1` (`gen_export_attrd`; a library that
  links such a unit passes the line on; for an interface, whenever the
  module has an attributed function). The runtime keeps the handed-in
  functions and `strada_attr_run_pending()` runs them in order: emitted
  at the start of `main()` (after the program's own file-level data,
  before its BEGIN blocks) when a linked unit has `attrd:1`
  (`hold_state->{"attrd"}`, set in `note_artifact_hold`), emitted in an
  `import_lib` loader for a library with `attrd:1`, and called by
  `strada_dl_open` / `strada_dlopen` after a successful load when
  something is pending. A program with `main()` and a library built only
  from source run the blocks in place. Consequences: in object builds
  attributes are applied after every BEGIN block of the deferring units;
  a shared library that defers needs a host with this runtime (undefined
  `strada_attr_defer` otherwise: the load fails, it does not misbehave);
  a C host that loads one with its own `dlopen` must call
  `strada_attr_run_pending()`. The compiler's own `strada_dl_open_raw`
  (metadata of a library without the section) does not run them.
- **Runtime**: `strada_attr_defer`, `strada_attr_run_pending` (a list of
  function pointers; one compare after a library load). Nothing else.
- **Units without attributes are unchanged**: the C of 95 library modules
  and all 48 evilcrm modules built with `-M`, and of 444 programs, is
  byte-identical to the previous compiler's.
- **A static library built over module objects keeps them** (found here,
  older than attributes). `--static-lib` with prebuilt sibling objects
  bundles them as archive members, and the linker takes a member only
  when something refers to a symbol it defines: a module the library
  reached through `use` alone (a plugin registering itself in a BEGIN
  block, a class reached by method dispatch, attributed functions) was
  not in the program at all. The driver now passes `--archive-unit` to
  stradac for `--static-lib`; the unit then refers to one function of
  every object it links (`gen_archive_keep`, CodeGenStmt.strada: an
  `extern char` with an asm label per object, in a `used` array, so no
  prototype can clash; the name is the first `func:` line of the object's
  metadata, `keep_sym`). An object without any exported function is not
  kept. Test: `t/separate_compile_test/run.sh` T38.
- Perl's position (after the name, before the parameters) is a parse
  error that says where attributes go: `:Index (scalar $x)` cannot be told
  from an argument without making white space significant.
- Editors: tree-sitter `function_attribute` / `attribute_argument`, Vim
  `stradaFuncAttr`, Emacs font-lock. `strada-fmt` and `strada-lint` needed
  nothing.
- **`\&f` applies f's default parameter values** (found here, older
  than attributes). Compiled code made the reference straight to f's C
  function, so a call with fewer arguments left the missing parameters
  undef; the VM applied the defaults. Semantic
  (`sem_funcref_with_defaults`) now turns `\&f`, when f has a parameter
  with a default, into the closure
  `func (...@a) { return f(...@a); }` (a spread call fills the parameters
  and their defaults), with extra arguments cut off first, as every call
  through a code reference drops them. A function without defaults keeps
  the direct reference and its direct-call paths. Cost: a call through
  such a reference packs its arguments into a list. Test:
  `t/bugfix_tests/funcref_applies_defaults.strada`. Bootstrap trap met:
  `delete($ref->{$key})` does not compile in the frozen bootstrap (it
  segfaults in code generation); only `delete($hash{$key})` is used in
  compiler source.
- Tests: `t/bugfix_tests/function_attributes.strada`,
  `function_attribute_unknown.strada`,
  `function_attribute_no_handler.strada`,
  `function_attribute_before_params.strada`,
  `t/func_attrs_test/run.sh` (28 checks: handler inherited across
  modules, compiled and VM; a `--shared` library from source; module
  objects linked in either order, at `-O2`, inside a shared library loaded
  with `import_lib` and with `core::dl_open`, `import_object`, behind
  another module's object, compiled by tcc, made by the module cache; an
  unknown attribute in an object; static libraries from source and over
  objects; pages that get the handler through `use` alone). Also run on a
  scratch copy of the Drogo port with its test apps converted: its unit
  tests and its Cannoli / HTTP::Server integration test pass.


### `use` calls import where it is written (2026-12-24, the user's decision)

`use Mod LIST;` calls `Mod::import(PACKAGE, LIST)`: PACKAGE is the package
the `use` line is in, every `use` makes its own call, and the call runs in
order with the BEGIN blocks and attributes of the file, in a program, a
shared library and a module object, on both backends. What it was: one
call per module (the first `use`), with the MODULE's name as the first
argument, from the start of `main()` only, so never in a library, and
after every attribute had been applied. A framework could not make its
users subclasses from `use` alone, which is what Drogo's
`use Drogo::Dispatch (...)` does in Perl.
- **Front end only** (Parser.strada). The four places that found a
  module's import function (`load_module`, `do_import_lib_at`,
  `do_import_object_meta`, `do_import_archive_at`) call `use_note_import`,
  which records the call name and the argument limit in
  `$program->{"hold_state"}->{"imp"}` (shared by the parsers of a
  compile). `parse_use` (also on the "already loaded" path) and the three
  `import_*` statements call `use_import_block`, which adds a BEGIN block
  `{ Mod::import("" . 'PKG', ...); }` flagged `attr_block`: in a unit that
  defers its attributes the import calls are deferred with them, in order.
  `import_calls` stays empty, so the old emission in `main()` and the VM's
  `__import_calls` chunk no longer do anything.
- **Lists.** `use Mod (LIST);`: the tokens between the parentheses are
  kept and spliced into the call's argument list, so they are ordinary
  expressions (`mapping => { a => "X" }`). `use Mod qw(a b);` passes the
  words (and registers the function imports, as before). `use Mod ();`
  calls nothing. An import with a fixed parameter list gets at most that
  many arguments (one that takes the package only gets no list).
- **Begin blocks carry `imod`** (set where a module's blocks are
  transferred), which the interface form of `attrd:1` reads.
- Programs without an import function are unchanged (byte-identical C).
  The repository had one import function (a test helper); cannoli,
  evilcrm, smacs, bzmysqlproxy, sysync-strada and bz-strada have none.
- The tree-sitter grammar takes `use Mod (LIST);`.
- Tests: `t/bugfix_tests/use_import_per_package.strada`,
  `vm_use_calls_import.strada` (expectation changed: the package is
  `main`), `t/func_attrs_test/run.sh` ("use alone" cases).

### Closures inside BEGIN and END blocks (2026-12-24)

Compiled code declared the closure's C function and never emitted its
body: anonymous-function bodies were written out before BEGIN and END
blocks were generated, so `BEGIN { $f = func (...) { ... }; }` did not
link ("undefined reference to __anon_func_0"). `gen_program` now emits
what the blocks added (`anon_emitted_len`, CodeGenStmt.strada). Test:
`t/bugfix_tests/closure_in_begin_block.strada`.

### Dynamic Method Dispatch

```strada
my str $method = "speak";
$obj->$method();            # Call method named by variable
$obj->$method($arg1);       # With arguments
$obj->$method;              # Without parens (accessor style)
```

The method name is resolved at runtime via `strada_method_call()`. Supports spread arguments. No runtime changes needed — the variable is converted to a C string with `strada_to_str()` and passed to the existing dispatch.

### Operator Overloading

```strada
package Vector;
func add(scalar $self, scalar $other, int $reversed) scalar { ... }
func to_str(scalar $self) str { ... }
use overload "+" => "add", '""' => "to_str", "fallback" => 1;
```

Supported: `+`, `-`, `*`, `/`, `%`, `**`, `x`, `.`, `""`, `==`, `!=`, `<`, `>`, `<=`, `>=`, `<=>`, `eq`, `ne`, `cmp`, `neg`, `!`, `~`, `bool`. Zero overhead when not used.

### `__C__` Blocks (C Interop)

```strada
package mylib;

__C__ {
#include <mylib.h>
static int global_state = 0;
}

func process(str $data) int {
    my int $result = 0;
    __C__ {
        const char *str = strada_to_str(data);
        int ret = my_c_function(str);
        strada_decref(result);
        result = strada_new_int(ret);
        free((char*)str);
    }
    return $result;
}
```

Variables are `StradaValue*` pointers. Use `strada_to_int/str/num()` to extract, `strada_new_int/str/num()` to create. Always `strada_decref()` before reassigning, `free()` after `strada_to_str()`.

### `extern func` with a body (C-callable, 2026-11-19)

`extern func NAME(int $a, str $s) str { ... }` exports NAME with a plain C
signature (`int` -> `int64_t`, `num` -> `double`, `str` -> `char*`, a `str`
result is a malloc'd copy the caller frees or NULL for undef,
`scalar`/`array`/`hash` -> `StradaValue*`). The parser
(`extern_split_body`) moves the body into an ordinary Strada function
(`is_extern_body`): in a package it is `Pkg::NAME`, an ordinary package
function listed in the export metadata, so `import_lib` users call
`Pkg::NAME`; in package main (where NAME is the C symbol) it is
`NAME__xbody` (`extern_body_hidden`, left out of the metadata). The body gets
semantic analysis, `our`, cleanup and everything else; codegen emits NAME as a
C wrapper (`gen_extern_wrapper`, types from `extern_abi_c_type`). Strada
callers of NAME call the body function directly (NAME's function info has
`is_extern` 0 and `c_name` = the body function); the extern node keeps a
one-line forwarding body for the VM. An extern and a `func` of the same name
in one package are a "function already defined" error.
Before, the body was compiled with raw C parameters standing in for Strada
values and only arithmetic worked. A C program that loads such a `--shared`
library links the runtime with `$(strada --embed-ldflags)`. Test:
`t/extern_c_host_test/run.sh`.

### C Callbacks (`c::callback`, libffi trampolines)

Pass a Strada closure to C code expecting a function pointer (qsort comparators, libcurl/GTK callbacks):

```strada
my scalar $cmp = c::callback(fn (scalar $pa, scalar $pb) int {
    return c::read_int64($pa) <=> c::read_int64($pb);
}, "int", "ptr,ptr");          # returns the C function pointer as an int address

__C__ {
    qsort(buf, n, 8, (int(*)(const void*,const void*))(intptr_t)strada_to_int(cmp));
}
c::callback_free($cmp);        # optional; an exit-time registry sweep frees survivors
```

- Signature strings: return = `void`/`int` (int64)/`int32`/`num`/`ptr`; args = comma list of `int`/`int32`/`num`/`ptr`/`str` (max 8). `str` args arrive as Strada strings (NULL → undef); `str` returns are not supported (no safe ownership). `ptr` values travel as int addresses (pair with `c::read_*`/`c::write_*`).
- Argument/return marshaling and closure invocation go through `strada_ffi_callback_new` → libffi `ffi_prep_closure_loc` → `strada_closure_call`. Captures and `our` globals work inside the callback.
- The trampoline holds an incref on the closure until `c::callback_free` or process exit. Only invoke from threads the Strada runtime knows about.
- Requires `ffi.h` at build time only (`./configure` auto-detects; `--without-libffi` opts out). **No link dependency**: binaries never link `-lffi` — `libffi.so` is dlopen'd lazily at the first `c::callback` call, and a clear runtime error names the missing library if it isn't installed.

### Module System

```strada
use lib "lib";
import_lib "MyLib.so";       # Runtime dynamic loading
import_object "MyLib.o";     # Static linking (.o)
import_archive "MyLib.a";    # Static linking (.a)

MyLib::function(args);        # Namespace call syntax
```

- `use Module` - compile-time source inclusion
- `import_lib` - runtime dlopen, reads metadata from `__strada_export_info()`
- `version "1.0.0";` - Module versioning
- `func import(str $pkg, array @list) void` - called for every `use Mod LIST;` with the using package (see "`use` calls import where it is written")

### Guarded Cross-.so Devirtualization (import_lib, 2026-06)

Method calls on receivers whose class lives in an `import_lib` .so now
devirtualize to **direct calls through the host's import wrapper** — same
mechanism as local-class devirtualization (`known_types` from the
constructor + `all_func_names` lookup), closing most of the former
~1.6–2x dispatch gap on method-diverse cross-.so code. How it stays safe:

- **Metadata** (`__strada_export_info`): `func:` lines gained field 6 —
  the original qualified name, `::` encoded as `.` (e.g. `SoCounter.bump`)
  so the consumer recovers the real package/method split (the C-mangled
  name is ambiguous). New lines: `modinfo:1` (marker: this metadata
  carries modifier info — **libraries without it never devirtualize**)
  and `mod:NAME` per hook-bearing method name (`has_method_modifier`
  checks these via `$cg->{"lib_modified_methods"}`, blocking devirt and
  accessor inlining for that name).
- **Fingerprint guard against swapping the .so after the host is built**:
  the compiler hashes the metadata it compiled against (`export_meta_hash32`
  in Parser.strada — additive djb2 mod 2^32, pure Strada; MUST stay
  algorithm-identical to the runtime's `strada_export_meta_hash_cstr`).
  The generated per-lib `__import_lib_<lib>_ensure()` (dlopen + OOP inits,
  factored out of the wrappers) rehashes the loaded .so's metadata; a
  match sets `__import_lib_<lib>_devirt_ok`.
- **Fallback in the wrapper**: on mismatch, method-shaped wrappers
  (original name package-qualified, ≥1 param, non-variadic) re-dispatch
  by name via `strada_method_call_ph` when the first arg is blessed
  (`strada_blessed_name_cstr`) — late-bound, hooks/overrides included. So
  a swapped .so runs correctly at dynamic-dispatch speed instead of
  calling stale symbols. Unblessed first arg falls through to the direct
  call (pre-devirt behavior).
- **Wrappers are now `static`**: the .so defines the same-named global
  symbol, and its internal calls would interpose to the host's wrapper
  under `-rdynamic` — previously a harmless extra hop, but infinite
  recursion once the wrapper can re-enter dynamic dispatch. Do not make
  them global again.
- Devirt eligibility (consumer side, `all_func_names` build in
  CodeGenStmt): lib has `modinfo:1` + function is method-shaped + method
  name not `mod:`-listed (and not host-modified). Old .so / old metadata
  → no devirt, zero behavior change.
- **Statically linked units (2026-12-21)**: `import_object`,
  `import_archive` and a `use Mod;` resolved to a prebuilt `Mod.o` join
  the same lookup (`devirt_add_static_units`, CodeGenStmt.strada), by the
  same eligibility rule and with the unit's `mod:` names blocking by
  name. No fingerprint guard: the code is linked in, and the metadata the
  compiler read is that object's. Only in the program that holds
  `main()`: a module or library built on its own cannot see a hook the
  program or a sibling module adds, and its object is not rebuilt when
  the unit it calls into gains one, so its calls stay dispatched. A call
  that leaves a defaulted parameter out stays dispatched (as for
  `import_lib`); constructors are not inlined across the boundary.
  bench_oop_so with its library linked as `.o` or `.a`: -7.2%
  instructions (2,001,972,746 -> 1,856,969,767). Found on the way, both
  older than this change:
  - **A program that reopens a package a linked object defines** (a
    `before` hook, a method of its own) lost everything it added: both
    units defined `__PKG_oop_init`, the program's copy was weak (the weak
    declaration for the import came first) and the object's won. The
    program's copy is now `__0own_PKG_oop_init` (`oop_init_cname`) and
    both run. A unit WITHOUT `main()` that reopens a package got the
    same fix on 2026-12-22 ("Compiler identity, reopened packages,
    builtin names" below).
  - **A `wantarray` method reached through a prebuilt object or a
    shared library always saw scalar context**: `ctx_methods` looked only
    at the program's own functions. Units now export `ctxm:1` when a
    function outside package main asks for its context, and the consumer
    turns `ctx_methods` on (`units_want_ctx`; for older units, when a
    package function is declared `dynamic`). The other direction (a
    prebuilt unit calling a method of the program that uses `wantarray`)
    is not covered.
  - Tests: `t/import_object_devirt_test/run.sh`,
    `t/leak_tests/test_import_object_devirt.strada`.
- Tests: `t/import_lib_devirt_test/run.sh` (direct-call shape, `mod:`
  gating, swap fallback incl. new-hook firing);
  `t/leak_tests/test_import_lib_devirt.strada` (valgrind, with companion
  .so pre-built by the leak runner).

### Source file extensions (2026-12-28, the user's request)

`.strada` for any source file, `.sa` for a program, `.sm` for a module; the
compiler treats them the same. Strada's own library stays `.strada`.
- `strip_source_ext` (Parser.strada) and `strip_strada_ext` (the driver) are
  the only places that cut the extension off; `module_file_in` looks for
  `NAME.strada`, then `NAME.sm`. A `.sa` file is never found by `use`.
- `NAME.strada` and `NAME.sm` in one directory is an error (both would be
  `NAME.o`): in `resolve_use_module`, `strada -M DIR` and pacco.
- `unit_tag` adds `_sa`: a program `tool.sa` may use a module `tool.sm`.
- Tools that look for modules by name (stradadoc, strada-lsp, strada-soinfo,
  pacco) have their own lookup: change them too. Test:
  `t/extensions_test/run.sh`.

### Module Caching (`--module-cache`, 2026-06)

`strada --module-cache prog.strada` makes `use Foo;` link Foo's precompiled
module artifact instead of re-lexing/re-parsing its source on every build —
Go-package-archive-style separate compilation, fully automatic:

- **Cache**: `$STRADA_MODULE_CACHE_DIR` (default `~/.cache/strada/modules`),
  keyed by the module source's absolute path (works for read-only lib dirs
  like `/usr/local/lib/strada/lib`) **and by a fingerprint of the build's
  `-D` define set** (`STRADA_MODULE_CACHE_KEY`, set by the wrapper): module
  artifacts embed stradapp AND `__C__` `#ifdef` conditionals — e.g. DBI's
  MySQL driver exists only under `-DHAVE_MYSQL` — so builds with different
  defines must never share artifacts (a defineless cached DBI.o once
  poisoned MySQL builds with "unsupported driver" at runtime). The warmer
  forwards the defines to its `-M` sub-builds. A fresh **sibling** `Foo.o`
  (from `strada -M`) still takes priority — siblings are define-blind, so
  only use them in single-configuration projects. Freshness gates:
  artifact ≥ source mtime AND artifact ≥ the compiler identity file
  `stradac.id` (2026-12-22; the stradac binary's mtime where there is no
  such file), so compiler upgrades invalidate.
- **Warming**: after a build, any module that had to be inlined from source
  is precompiled into the cache (leaves first), so the first build after a
  change pays a one-time warm-up and later builds skip unchanged modules.
  Measured on sysync-web (13k lines, 12 modules): warm full build 0.47s vs
  1.7s uncached (stradac phase 0.36s vs 1.95s).
- **`.strada_meta` section — self-describing artifacts (2026-06, replaced
  `.smeta` sidecars)**: every compiled `.o`/`.so` embeds its export metadata
  (the text `__strada_export_info()` returns — functions, signatures,
  transitive `use:` deps, modifier info) in a dedicated `.strada_meta` ELF
  section, emitted by `gen_export_info` (CodeGenStmt.strada) as a `static
  const char __strada_meta[]` that the function also returns. A consumer
  resolving `use Foo;` / `import_object` / `import_lib` against an artifact
  reads that section **in-process** via `strada_read_meta_section` (runtime
  C): it parses the ELF section table directly — **no subprocess, no
  `objcopy`, no dlopen, no artifact code executed** at compile time, sub-ms.
  This single self-describing mechanism replaced BOTH the old `.smeta`
  sidecar files (a separate, losable/stale file that had to be
  written/installed/kept-fresh) and, on the hot path, the old
  compile-and-run probe (~150ms of `cc` per module). The metadata lives *in*
  the artifact, so there is nothing extra to write or install (the `.o` is
  still linked into the final binary either way — the section only removes
  the compile-time interface read, not the object). Resolution order in
  `extract_object_export_info` (Parser.strada): (1) `.strada_meta` section →
  read in-process; (2) else the probe-result cache (below); (3) else the
  **live probe** (build a tiny binary, link the `.o`, run it to print
  `__strada_export_info()`). The reader (`strada_read_meta_section`, runtime
  C) handles, in-process: **ELF64 + ELF32** (Linux), **thin 64-bit Mach-O**
  (macOS), and **`ar` archives** (`.a` — it scans members and reads the
  section from the member object). It is **format-based, not arch-based**, so
  every mainstream architecture works for free — an `aarch64`/`arm64` ELF
  section table is identical to x86-64's, and Apple-Silicon macOS produces the
  same `MH_MAGIC_64` thin Mach-O as Intel. The probe fires only for what the
  reader can't parse: **fat or 32-bit Mach-O, big-endian, or thin-LTO objects**
  (a plain `-flto` `.o` keeps its `__strada_meta` array in LTO bitcode, with no
  real section). To get a readable section, an artifact must materialize one:
  `-M` builds `-fno-lto`; `--object` and `--static-lib` build
  `-ffat-lto-objects` (real section **and** LTO bitcode — so consumers read the
  section in-process yet can still cross-inline across the library at link).
  `.so` consumption
  (`do_import_lib_at`) reads the section too, falling back to dlopen +
  `__strada_export_info` only for section-less `.so`s, so consuming a `.so` no
  longer runs its constructors/code in the compiler.
- **`strada_read_meta_section` is a runtime builtin** (`StradaValue*` in/out,
  wired like `strada_dl_open_raw`: Semantic + CodeGenBuiltins + `owned_set`).
  Adding it required a full `make`, NOT `make quick`: the existing `stradac`
  rejects a call to a builtin it doesn't yet know ("undefined function"),
  while the permissive frozen bootstrap emits the unknown call as a direct C
  call, and stage-1 onward (compiled from the registering source) then knows
  it. New compiler-callable runtime functions must follow this — `make quick`
  cannot introduce them.
- **Probe-result cache** (2026-06): for the rare artifacts that fall to the
  live probe (non-ELF / ELF32 / `.a`, where the `.strada_meta` section can't
  be read in-process), the probe's output is cached under
  `$STRADA_MODULE_CACHE_DIR/probe-meta/` keyed by the `.o`'s realpath+mtime
  (`extract_object_export_info` in Parser.strada) — a replaced `.o` gets a
  new key, so entries can't go stale. The probe then runs once per `.o`
  version instead of every build. (On Linux ELF the section path wins and
  this is never hit.)
- **Transitive deps**: export metadata now records `use:Module` lines;
  importing an artifact resolves its deps automatically (artifact
  preferred, source fallback) — main no longer needs to `use` everything
  its modules use. Object paths are realpath-canonicalized for dedup so an
  explicit CLI `.o` plus a metadata-resolved one don't double-link.
- **No link_lib probes for objects (2026-12-11)**: before a link the driver test-links
  each `link_lib` library (`cc -x c - -lNAME`, a link ccache cannot cache, about
  30 ms each) to drop the ones not installed. `-M` and `--object` builds link nothing,
  so they skip it; the program that links the object still probes. A DBI/ssl module
  rebuild went 0.35 s -> 0.24 s (evilcrm: 48 modules, 5 probes each).
- **Artifact codegen**: `-M` objects are built `-fno-lto` (LTO bitcode made
  every consumer link re-run a ~25s LTO pass) and `-fPIC` (same artifact
  links into executables and `--shared` libraries).
- Implies `--use-artifacts`. **Artifact use is now ON by default** (2026-06):
  a plain `use Foo;` prefers a fresh sibling `Foo.o`/`Foo.so` (read in-process
  via `.strada_meta`, no code executed at compile time). Disable with
  `--no-use-artifacts` (or `STRADA_USE_ARTIFACTS=0`) to always recompile from
  source. The default flipped from off→on because the in-process section reader
  closed the old compile-time code-execution risk; the residual is that the
  sibling `.o` is linked into your binary (trust the artifact over the source),
  guarded only by the two freshness gates. The gate lives in Parser.strada
  (`$__ua ne "0"` ⇒ default on). The explicit
  `import_object`/`import_lib`/`import_archive` forms are always honored.
- **Audit M2j (2026-11)**: a program that links any artifact (`.o`/`.a`/`.so`)
  emits no `static inline` functions, so an artifact can call a module the
  program compiled from source. Freshness compares nanosecond mtimes within
  the same second (`strada_file_mtime_ns`, a compiler-callable builtin;
  `core::stat` gained `mtime_ns`). The define-set cache key is set even
  without `--module-cache`. Link-marker paths are %-encoded (spaces, `*/`).
  `--static-lib` recreates the archive. `--tcc -g` passes `-g` (tcc writes
  stabs). Everything after `--doc` goes to stradadoc. The shim follows
  symlinks.
- `strada --clear-module-cache` wipes the cache directory (always safe —
  the next `--module-cache` build regenerates it).
- Artifacts are deliberately **not LTO-participating** (`-fno-lto`): fat-LTO
  objects made every consumer link re-run a full LTO pass (~25s). Cached
  module code is gcc-optimized within the module but doesn't cross-inline
  with the consumer; for maximum-performance release builds, compile
  without `--module-cache` (source inlining + LTO).
- **ccache-friendly build pipeline** (2026-06): the wrapper now (a) writes
  the generated `.c` (and stradapp output) to a STABLE per-source scratch
  path (`/tmp/strada-scratch-<uid>/<base>-<key>.c`, key = source realpath
  + define set + output mode — `scratch_path()` in `strada`), and (b)
  splits compile from link on the executable and `--shared` paths
  (`cc -c gen.c -o gen.o` then link). Both are required for ccache to ever
  hit: a random temp name changes cpp's `# 1 <path>` line markers (cache
  miss even on identical content), and ccache refuses to cache any
  invocation that links. Result on sysync-web (13k lines, 12 modules,
  -O0): warm rebuild 2.9s → **0.39s** when the generated C is unchanged;
  a real source change still pays one gcc compile (~1.5s). Known limit:
  two SIMULTANEOUS builds of the same source+defines share a scratch path.
- **stradapp shebang passthrough** (2026-06): `#!/usr/bin/env strada` on
  line 1 passes through the preprocessor instead of dying as an unknown
  directive — previously any `-D` build of a shebanged module failed, which
  silently broke module-cache warming (the warmer now also NAMES failing
  modules in its summary line instead of just counting them).
- Tests: `t/separate_compile_test/run.sh` (19 scenarios, incl. sidecars,
  transitive deps, cache dir, cold/warm, probe-result cache, shebang
  passthrough + warming).

### Module interfaces for `-M` builds (2026-12-22)

A full rebuild of a project made of module objects (evilcrm: 47 modules,
one `strada -M` each) spent most of its time re-reading other modules. A
`-M` compile ignores an object older than the compiler (and there is none
after `make clean`), so `use X;` fell back to X's source and everything X
uses: every compile lexed and parsed most of the project (one module:
14.5 G instructions, against 1.6 G when the objects are usable). Now:

- A `-M` compile that reads a module from source also writes that module's
  **interface**: the text the module's own object carries in
  `.strada_meta` (`iface_write_all`, CodeGenStmt.strada: `gen_export_body`
  with the module's items in place of the file's). Files:
  `<cache>/iface/<hash of path + define set>_<name>.smeta`, cache =
  `$STRADA_MODULE_CACHE_DIR` or `~/.cache/strada/modules`
  (`--clear-module-cache` removes them). One file per module and define
  set, overwritten in place (written under a temporary name and renamed).
- A later `-M` compile resolves `use X;` from that file
  (`resolve_use_module` -> `iface_lookup` -> `do_import_object_meta`) when
  no fresh object exists. Order: sibling object, module-cache object,
  interface, source.
- Valid only for the same compiler identity (the text of
  `$STRADA_DIR/stradac.id`; without that file, path + mtime of
  `$STRADA_DIR/stradac`), the same source (mtime), and while every source
  the writing compile had resolved is unchanged (`#dep` lines: a module's
  interface depends on other modules, e.g. a generated constructor exists
  because a base class elsewhere has attributes). A file without its
  `#iface-end` last line is ignored.
- Only `-M` compiles read them: nothing is linked there. A program or
  `--shared` build never does. A unit known by its interface only
  (`iface_only`) is left out of the `__STRADA_OBJECT_FILES__` list (its
  object may not exist yet).
- Each item carries the module it came from (`imod`, set in
  `load_module`; "-" for items a module imported from an object), which
  is what `export_skip` filters on while an interface is written.
  Whole-unit lines: `link:` lists what the module itself names (its
  consumer resolves the module's `use` lines for the rest); `ctxm:1` is
  computed over the module's own `use` graph (`iface_closure_flag`);
  `ovl:1` is the module's own overloads, or any tie in the writing
  compile; `hold:1` is the writing compile's setting.
- The C names of `before` / `after` / `around` bodies used to carry a
  sequence number that depended on what else the compile read
  (`K_Dog___before_speak_1` in the interface against `_0` in the object).
  Since the same day they are `PKG___before_METHOD_<index in the
  file>_<file tag>` (`unit_tag`: the file's base name), the same wherever
  the module is read.
- Checked: evilcrm, all interfaces equal the metadata of the real objects
  (apart from `link:` lines), and the C of all 42 modules compiled through
  interfaces alone is byte-identical to their C against fresh objects,
  apart from the object-list comment and the order of link libraries; 19
  modules of `lib/`; a module written to have every kind of line (const,
  enum, struct, has, inherit, roles, modifiers, overloads, an expression
  default, an `extern` declaration, a `wantarray` function).
- evilcrm full `make` with every object older than the compiler, quiet
  2-core box ("before" is the same binary with the cache directory made
  unwritable): time inside stradac 37.3 s -> 8.1 s; the whole `make`
  55.3 s -> 26.3 s with ccache off (the rest is gcc `-O0` on 47 files,
  serial because of the project's `.NOTPARALLEL`), 56.7 s -> 12.7 s with
  ccache on.
- **Compiler time per module (same day)**: -14.5% to -17.4% instructions
  on three evilcrm modules that use 40-odd others (a module that uses
  nothing: -0.5%); the 47 module compiles together 7.5 s -> 6.8 s. Output
  byte-identical on 419 files (evilcrm, examples, benchmarks, lib).
  `has_user_method_override` (asked at every method call site, a walk over
  every package) remembers its answers while the function, package and
  inheritance tables keep their size (`fn_reg_gen`); `meta_split` and
  `parse_export_line` cut interface lines with `index` on the rest of the
  line instead of character by character; the metadata fingerprint is
  computed only for shared libraries (an object is linked in). What is
  left in one such compile (1.9 G instructions): generating the module's
  own functions about 40%, reading interfaces about 20%, lexing 11%.
- **Reading metadata is linear, and objects are written by rename
  (2026-12-22, later).** `parse_export_metadata` cut its text into lines
  one character at a time, and `iface_lookup` and `meta_split` copied the
  rest of the text for every line or field (the frozen bootstrap ignores
  `index`'s third argument). `meta_sep_at` (Parser.strada) finds the next
  separator a 256-character window at a time; all three use it. One
  evilcrm module that uses 40-odd others, `-O0` compiler: 895M -> 713M
  instructions (-20%); the C of all 48 evilcrm files is byte-identical.
  Reading the interfaces is still about 30% of such a compile
  (`parse_export_line` building one record per function).
  The driver writes a `-M` / `--object` object under `NAME.o.<pid>.tmp`
  and renames it (the tcc path already did), so module objects can be
  built at the same time: a compile that reads another module's object
  sees the old one or the new one. What differs between a serial and a
  parallel build is what already differed by build order: the order of
  `link:` lines, and which imported units' init functions a module's own
  init calls (a module read from source contributes none). evilcrm's
  Makefile builds its objects with a `-j` sub-make; on the 2-thread dev
  box (one core) the object phase went 19.2 s -> 16.8 s. What dominates
  that build is gcc `-O0` on each module's own C (about 0.23 s per
  module; reading `strada_runtime.h` is about 0.035 s of that, not the
  0.25 s this note first said); `--tcc -M` avoids gcc altogether.
  Test: `t/separate_compile_test/run.sh` T32.
- **Precompiled runtime header (2026-12-22, the user's request).** Every
  generated C file starts with `#include "strada_runtime.h"`. The driver
  keeps a precompiled copy per compiler and flag set and uses it for the
  compiles of generated C (`run_cc_gen` / `pch_for`,
  tools/strada-driver.strada: module objects and `--object`, the compile
  step of programs and `--shared`, shards). Only without debug information
  and without LTO (so `-O0`, `-O1`, `-Os`, and `-M` objects at any level):
  with `-g` or LTO bitcode the object is not byte-identical, without them
  it is (all 47 evilcrm objects, gcc and clang).
  - gcc: `-I<cache dir>` in front of the runtime's `-I`; the directory
    holds only `strada_runtime.h.gch`. gcc checks the file itself and
    reads the real header when it does not fit (other flags, a define in
    front of the include, a damaged file). ccache hashes the real header,
    so its entries are the same with and without the precompiled file
    (checked: 49 of 49 hits either way round).
  - clang (the default `cc` on macOS): `-include-pch FILE`. clang FAILS
    when the file does not fit (a header's mtime or size changed, another
    SDK), so a failed compile is run again without it; when that second
    compile succeeds the file is removed (the next compile makes a new
    one). A real C error is printed twice and the file is kept. clang
    builds never use LTO here, so on macOS the default `-O2` build uses
    the header too. The driver adds
    `pch_defines,time_macros` to `CCACHE_SLOPPINESS` for such a compile
    (without it ccache calls the compile uncacheable). The key includes
    `MACOSX_DEPLOYMENT_TARGET` and `SDKROOT`. Tested with clang 21 on
    Linux only; not run on macOS.
  - Not used when anything but comments stands in front of the include
    (`pch_source_ok`: a `-D_NAME` feature define is injected there and
    must reach the system headers), with `--tcc`, `--static`,
    `--static-lib`, `--no-pch` or `STRADA_PCH=0`.
  - Cache: `$STRADA_PCH_CACHE_DIR`, default `$XDG_CACHE_HOME/strada/pch`
    (`~/.cache/strada/pch`), 0700; about 7 MB per gcc flag set, 1.6 MB
    per clang one. One directory per compiler (path and `--version`
    text), runtime header path and flag vector; its `stamp` file holds
    that key and the header's size and mtime, so a changed header
    replaces the file in place. Made under a temporary name and renamed
    (parallel module builds start with an empty cache at the same time).
    The precompile itself runs without ccache. Before a new directory
    is made, all but the 40 written most recently are removed
    (`pch_cache_trim`); `strada --clear-module-cache` removes the whole
    directory. The suite and the leak tests leave 13 directories (89 MB)
    on the dev box: one per distinct flag set and `-I` list.
  - One evilcrm module (240 KB of C): gcc 233 ms -> 195 ms, clang
    248 ms -> 127 ms. evilcrm full serial rebuild, gcc, ccache off:
    21.6-22.6 s -> 20.6-21.4 s.
  - A new compile site for generated C should call `run_cc_gen($cfile,
    @cmd)` in place of `run_argv(@cmd)`; a flag that changes how the
    header is read is covered by the key (the whole flag vector).
  - Test: `t/pch_test/run.sh` (gcc, and clang when installed).
- When gen_export_info gains a line, check whether it needs a per-module
  form in `gen_export_body` (anything read from `$program` or `$cg` as a
  whole is the WRITING compile's, not the module's), and tag any function
  the compiler adds later with its module (`synthesize_default_funcs`
  copies `imod`).
- The frozen bootstrap turns `core::rename` into `sys_rename`: the runtime
  has that alias now (like `sys_unlink`).
- Found on the way, fixed: **generated constructors of classes in a `use`
  cycle**. A module's constructors were made when the module had been
  parsed; in a cycle that is while the module holding the base class is
  half read, so the constructor did not set the base's attributes (a
  class with none of its own got no constructor, and `Kid::new()` built a
  plain blessed hash). They are now made when the whole program has been
  read (`flush_late_constructors`: end of `parse_program`, and after
  imports added once parsing is over). Both backends (the parser is
  shared). Programs with such a cycle that are built from source change
  behaviour (they get the defaults); the order of functions in the
  generated C changes for any program that reads a class module from
  source.
- Tests: `t/separate_compile_test/run.sh` T28 (cycle constructors,
  compiled and VM), T29 (interface written, used, dropped when a source
  changes, objects link, a program build reads sources).

### Compiler identity, reopened packages, builtin names (2026-12-22)

**Compiler identity (`stradac.id`).** Module objects and cached module
interfaces were checked against the stradac BINARY's mtime, so any relink
(or a build at another `STRADAC_OPT`) made every object of a project
stale, and an installed toolchain had no check at all and no interfaces
(its stradac is in `<prefix>/bin`, and the compiler looked for
`$STRADA_DIR/stradac`, the driver's home directory).
- Every Makefile rule that makes `./stradac` (stage 2, `make quick`) runs
  `WRITE_STRADAC_ID`: sha256 (shasum / cksum where there is none) of
  `compiler/Combined.strada`, `runtime/strada_runtime.h` and `config.sh`,
  written to `stradac.id` ONLY when it differs. `make install` copies it
  to `$(INSTALL_LIB)` (the installed driver's `STRADA_HOME`), also only
  when it differs from the installed one and with the time of the install:
  objects the previously installed compiler built are then stale.
- Compiler: `compiler_ref_path` (Parser.strada) is `$STRADA_DIR/stradac.id`
  when it exists, else `$STRADA_DIR/stradac`. `artifact_newer_than_compiler`
  compares an object's mtime with that file's; `compiler_ident` gives
  interface stamps `id=<text>` (else the old `cc=<mtime> at=<path>`).
  Driver: `compiler_ref_mtime` (cache warmer, shard stamp), the same rule.
- An object is still judged by time, not by which compiler made it: an
  object built by another toolchain after this one's identity file was
  written is accepted, as before.
- A project Makefile that lists the stradac binary as a prerequisite of
  its objects still rebuilds everything after a relink: make decides that,
  not the compiler. Depend on `stradac.id` instead (evilcrm:
  `STRADAC := $(firstword $(wildcard $(STRADA_TREE)/stradac.id $(STRADA_TREE)/stradac))`;
  checked on a copy: after `touch stradac`, nothing is rebuilt).
- Test: `t/separate_compile_test/run.sh` T30.

**A unit without `main()` that reopens another unit's package** (adds
methods or hooks to a class a module it uses defines) lost what it added:
its `__PKG_oop_init` was a second definition of the defining unit's. For a
class with attributes the link failed first, on a second generated
constructor; that also hit a program with `main()`.
- `oop_init_cname`: in a module object or library, a package that an
  imported unit also has (`collect_import_oop_inits`), or (module object)
  that a module read from source also has (`foreign_pkgs`), gets
  `__0own_<unit tag>_<PKG>_oop_init`. The unit's metadata lists it as
  `oinit:<C name>` (`gen_export_oinits`; for an interface, from the items
  tagged with the module and the units in its `use` closure); the parser
  adds `oinit:` names to the unit's `oop_init_funcs`, so whoever links
  the unit calls them.
- One generated constructor per class: `flush_has_constructor` makes none
  when an imported unit defines `PKG_new` (`program_import_defines`), and
  `ctor_left_to_other_unit` decides among the units of one compile (the
  one that declares `has` attributes in the package; among equals a
  module before the file being compiled, in loading order). A reopening
  unit that adds `has` attributes of its own to a class whose constructor
  is in an imported object does not get them set by that constructor.
- The unit tag (`unit_tag`) is the source file's base name, also in hook
  names: two files of the same base name in different directories that
  hook the same method of the same class at the same position, or reopen
  the same package, define the same C symbol (a link error, not a silent
  loss).
- Test: T31 (objects in both build orders, through an interface, a
  program with `main()` against the object and from source, VM).

**Builtin names the program also defines.** The rule, now the same on
both backends: a bare builtin name is the builtin, whatever the program
defines; the program's own function is called through its package
(`Pkg::NAME(...)`, `main::NAME(...)`, `::NAME(...)`). The names a
program's function replaces are `hex`, `oct`, `abs`, `wantarray`,
`wanthash`, `weaken`.
- Too many arguments to a builtin are an error also when the program
  defines the name (`bi_args_call_error`; the message says how to call the
  program's function). Compiled code called the builtin and dropped the
  argument; the VM called the program's function.
- In package main, `::trim()`, `main::trim()`, `__PACKAGE__::trim()` and
  `.::trim()` reach the program's `trim` in compiled code (they called the
  builtin): the parser keeps `main::NAME` for a builtin's name
  (`bare_builtin_name`, AST.strada), Semantic leaves it qualified, and
  `codegen_register_function` knows such a function as `main_NAME` too.
- VM: the parser stamps a call whose bare name is a builtin (`bi_bare`,
  `parser_note_call`), and the VM compiler looks up no function of the
  program for such a call (`VM_CALL_USERFN` in the `NI_CALL` case). It
  used to fall back to the program's function whenever its own handler
  for the builtin did not take the call's argument count. `abs` is the
  program's function when it defines one (it was the builtin).
- `main::NAME` / `::NAME` of a builtin's name that the program does not
  define in package main is the builtin, as before
  (`main_qualified_fix`, end of `parse_program`).
- Swept cannoli, evilcrm, sysync-strada, bz-strada, smacs, bzmysqlproxy,
  s4, lib, tools and examples with `--check`: no call is newly rejected
  (s4, an old copy of this tree, has the calls the eleventh pass already
  rejects). A who-wins matrix (127 builtin names, each defined by the
  program and called bare with 0 to 3 arguments, compiled against VM):
  no name where one backend calls the builtin and the other the
  program's function.
- Tests: `t/bugfix_tests/builtin_name_user_function.strada`,
  `builtin_name_user_function_extra_args.strada`.

**Cross-module forward declarations** (use-cycle workaround): when two modules `use` each other in a cycle, declare callees from the other side with a body-less qualified `extern func`:

```strada
extern func Other::emit(scalar $cg, str $s) void;
extern func Other::make_str(int $n) str;
```

These register in the codegen symbol table under the mangled C symbol (`Other_emit`, `Other_make_str`) so `needs_temp_cleanup` recognizes owned returns and call sites use the ordinary Strada calling convention (no raw-C-type conversion). Use this instead of `__C__ extern` for cross-module Strada calls.

**A unit compiled on its own warns about a call it cannot check (2026-12-24).**
In a module object (`-M`) or a library without `main()`, `Pkg::f(...)` to a
function the unit neither defines, uses nor declares is compiled as a call
to a function the final program supplies, with the arguments as written: the
pairs for a `hash %p` parameter are not packed, defaults are not filled in.
It was silent: a module that called another without a `use` line worked in a
whole-program build and passed wrong arguments as an object (the Drogo
port's dispatcher, every request a 500). Semantic now warns once per
function name, for the file being compiled only (`sem_warn_undeclared_call`):
"call to 'Pkg::f', which this file does not declare: add `use Pkg;`, or
`extern func Pkg::f(...) TYPE;` ...". `use Pkg ();` names a module without
running its import. A body-less `extern func Pkg::f(scalar $r, hash %p) str;`
now gets the slurpy rule (`parser_slurpy_params`): its final `array @p` /
`hash %p` takes the remaining arguments (it was "too many arguments").
lib/Template's sub-modules called each other without `use` lines and were
given them. Errors raised by the code generator name the file of the
function being generated (`cg_diag_file`, `cur_src_file`): an unknown
builtin in a `use`d module was reported against the main file. Tests:
`t/separate_compile_test/run.sh` T39, `t/diagnostics_test/run.sh`.

`::func()` in a `use`d module whose package is nested (`package Deep::Leaf;`)
reaches Semantic as `Deep_Leaf_func`; when no single `_` split matches, the
lookup strips the current package's C prefix and tries `Deep::Leaf::func`
(2026-11-21; test `t/test_use_nested_pkg_relative.strada`).

A module artifact's metadata carries the module's own body-less qualified
`extern func Pkg::name(...) ret;` declarations as `xdecl:` lines (same fields
as `func:`). A consumer that resolves `use Mod;` from `Mod.o` re-creates them
(`merge_imported_extern_decls`, objects only), so its calls compile as they
do when `Mod` is read from source (2026-11-21; `t/separate_compile_test`).

A `use` that resolves to the file being compiled (a use cycle back to the
input: A uses B, B uses A, compiling A) is skipped: `parse_program` records
the input's real path as `root_file` and `resolve_use_module` marks such a
module loaded instead of loading it again (2026-11-21).

In a module-only object (`-M`) a file-level `my` is a `static` C global: it
is lexical to the one file the object holds. Exported under its bare name it
collided with the same variable name in another module's object (2026-11-21).

### Exception Handling

```strada
try {
    throw FileNotFound::new("/tmp/missing.txt");
} catch (FileNotFound $e) {    # Typed catch (uses isa())
    say($e->{"path"});
} catch (IOException $e) {     # Multiple typed catches
    say($e->{"message"});
} catch ($e) {                 # Catch-all (must be last)
    say("Unknown: " . $e);
} finally {                    # Always runs: normal, caught, rethrow,
    cleanup();                 # catch-throws, return/next/last crossing
}
```

`finally` notes: runs after the try (or catch) completes, before an unmatched/re-thrown exception propagates, and before `return`/`next`/`last` leave the construct (return value is captured first, Java-style). `try { } finally { }` without catch is allowed. Labeled `next`/`last`/`redo` that leave a try run its finally blocks too, nested ones included, and leave the try stack balanced (test `t/bugfix_tests/labeled_exit_runs_finally.strada`; an older note said the finally was skipped).

**Error chaining**: `core::exception_trace()` returns the Strada call stack captured at the most recent `throw` in this thread (works for plain thrown values, readable inside `catch`). `lib/Exception.strada` provides structured exceptions: `Exception::new($msg)` (captures construction trace), `Exception::wrap($msg, $cause)` (chains any caught value), `->message/->cause/->trace/->describe()` (renders the whole chain).

### Value-Producing `do {}` Blocks

```strada
my int $x = do { my int $a = 40; $a + 2; };   # 42 — last EXPRESSION statement is the value
my scalar $u = do { my int $tmp = 5; };       # undef — non-expression tail
```

Block-local variables are cleaned up before the value is yielded (the result is safely owned even when it references block-locals). Restrictions: only a last *expression* statement yields a value (an `if`/`else` tail is a statement — use a ternary); a statement starting with bare `do {` parses as `do/while`, so parenthesize do-exprs in statement-head position; control-flow exits (`return`/`next`/`last`) inside a value-do are unsupported (GNU C statement-expression limitation).

### `fn` Shorthand

`fn` is an alias for `func` and can be used anywhere `func` is used: function definitions, closures, `extern`, `async`, `private`, `before`/`after` hooks, etc.

```strada
fn add(int $a, int $b) int { return $a + $b; }
my scalar $f = fn (int $x) int { return $x * 2; };
async fn fetch(str $url) str { ... }
private fn helper() void { ... }
```

### Closures

```strada
my scalar $f = func (int $n) int { return $n * $multiplier; };
$f->(42);  # Arrow syntax for calling
```

**Captured variables are shared, as in Perl**: a closure and its enclosing
scope (and sibling closures) share each captured scalar through a refcounted
cell (`strada_closure_new_shared`, PerlaCell mode), so a counter closure
updates the outer variable and later outer changes are visible inside; each
foreach iteration's `my` variable is a fresh cell. Arrays and hashes are
shared too. `examples/test_closures.strada` checks this.

**Capture analysis is lazy** (2026-11): a variable is captured the first time
codegen names it inside the anonymous function. So every codegen path that
emits a variable's C name by hand, instead of via `gen_expression` on a
`NODE_VARIABLE`, must call `scalar_var_c_ref($cg, $name, $c_name)` (CodeGen.strada),
which returns the capture slot `(*__captures[N])` and registers the capture. Paths
that emitted the bare name compiled fine in ordinary functions and failed in
closures with "'name' undeclared": `/$var/` and `!~` regex patterns, `++`/`--` on
int variables, `chomp($var)`/`chop($var)`. Likewise a declaration that bypasses
`gen_statement`'s `NODE_VAR_DECL` branch (the C-style `for (my int $i …)` init)
must add the name to `anon_local_str`, or it is treated as a capture. Regression:
`examples/test_closure_capture_sites.strada`.

**Regex pattern interpolation** (2026-11): match AND substitution patterns
interpolate `$name` and `${name}` (`regex_pattern_has_interp`,
`gen_regex_interpolated_pattern`, `gen_subst_pattern_prelude` in CodeGen.strada).
Substitution patterns used to be passed as the literal text `$var` and silently
matched nothing. The replacement side of `s///` interpolates the same way.
Element interpolation (Perl): `$name{KEY}` when `%name` is declared and
`$name[INDEX]` when `@name` is declared and INDEX is an integer or `$var`
(otherwise `[...]` stays a character class). The semantic pass parses and
analyzes the element (`regex_interp_elem`), stores it in the node's
`rx_elems`, and leaves a `$\x01N\x02` marker that codegen expands. Regex,
`s///` and `tr///` nodes carry their source line, so these diagnostics are
located.

**`//g` match state is lazy (2026-11-19)**: `strada_regex_match_global` records
the subject and ovector in `pm_state` like a single match (`pm_record`), so
`` $` ``, `$'`, `$1..$N`, `@-`/`@+` and `%+` are built only when read (named groups
are still built at match time, `pm_named_eager`). When the subject pointer is
the `value.pv` armed by `strada_regex_set_subject_for_sv` (and the buffer's
length header matches), `pm_state` holds a reference to that `StradaString`
(`shared_ss`) instead of copying it; copy-on-write keeps the bytes stable for
later `` $` ``/`$'`. Other callers (`char *` copies, e.g. Perla) still get one copy
per match. The compiled `while (S =~ /re/g)` now passes S's string value and
arms it (it used to strdup S and `strlen` it per iteration, which also cut the
subject at a NUL and lost the UTF-8 flag). 30k matches over a 90 KB string:
0.16 s to 0.003 s. Code reading `last_regex_captures` directly after a `//g`
match must call `pm_build_captures()` first (`strada_regex_match_list` does).
Test: `t/bugfix_tests/regex_g_lazy_state.strada`.

Transitive capture works: a closure nested inside another closure captures outer variables through the enclosing closure's `__captures` slots (gen at CodeGenExpr's capture-array emission forces the enclosing closure to capture pass-through names).

### Async/Await

```strada
async func fetch(str $url) str { return http_get($url); }
my scalar $future = fetch("http://example.com");
my str $result = await $future;
```

Thread pool backend (default 4 workers). Functions: `async::all()`, `async::race()`, `async::timeout()`, `async::cancel()`. Channels: `async::channel()`, `async::send()`, `async::recv()`. Mutexes: `async::mutex()`, `async::lock()`, `async::unlock()`. Atomics: `async::atomic()`, `async::atomic_add()`, `async::atomic_cas()`.

**Concurrency ergonomics (2026-06):**
- `async::spawn($fn)` — run any closure as a pool future (the function form of `async func`).
- `async::select(\@channels [, $timeout_ms])` — block until one channel has a value; atomically dequeues. Returns `[index, value]`; index `-1` = timeout, `-2` = all channels closed and drained.
- `async::sleep($ms)` — cancellation-aware: wakes early (returns 0) if this task's future is cancelled; returns 1 after a full sleep. `async::cancelled()` — has THIS task been asked to cancel (cooperative loops poll it).
- `async::map($fn, \@items [, $workers])` — data-parallel map, results in input order; work-shared via an atomic index; the first exception cancels remaining work and rethrows in the caller.
- `thread::tls_set/tls_get/tls_exists/tls_delete($name, ...)` — per-thread named values, freed at thread exit.
- **`Async::Scope`** (lib) — structured concurrency: `$scope->spawn($fn)` / `$scope->wait()` joins all, and a failure cancels the remaining siblings and rethrows. **`Async::Actor`** (lib) — message-driven actors: `tell` (fire-and-forget), `ask` (round-trip), strictly ordered handling, `stop` drains.

**Event loop + green tasks (2026-06, EXPERIMENTAL — branch `async-eventloop`):** `Async::Loop` (epoll reactor: `watch`/`unwatch`/`timer_after`/`run`/`stop`) + `Async::Task` (green tasks via `$loop->spawn`: `Async::Task::recv/send/accept/sleep` look blocking but park stackful ucontext coroutines; outside a task they fall back to blocking). `async::io_wait($fd, "r"/"w", $ms)` returns a future completed by a dedicated poller thread. Runtime primitives: `core::epoll_*`, `core::eventfd*`, `core::socket_try_recv/try_send/try_accept`, `core::mono_ms`, `core::coro_*` (compiled-only). Linux-only, configure-gated (`--without-epoll`); see **docs/EVENT_LOOP.md**. try/catch works inside tasks including across suspensions (the runtime swaps per-context try/cleanup/trace stacks at every switch); uncaught task exceptions are contained at the task boundary (`on_task_error`, default warn). Multiple watchers per fd (subscription ids, union masks). `Async::Task::connect/readline` + optional timeouts on recv/accept/connect; task sockets get TCP_NODELAY. Backends: epoll (Linux) or poll(2) (any POSIX) behind one internal `evb_*` API — the suite passes on both. `Async::TaskSSL` runs TLS handshake/IO over tasks (parks on WANT_READ/WANT_WRITE; `lib/ssl.strada` gained non-blocking primitives + `link_lib` auto-linking). Hostname resolution runs off-loop (`async::resolve`). Remaining caveats: one loop = one OS thread. Valgrind-clean including a 100-connection echo stress (the once-suspected per-park leak was a pre-existing `strada_socket_close` bug — it discarded `strada_socket_flush`'s owned return, one SV per connection close — fixed here; `STRADA_RC_TRACE` refcount-trace hook retained in `strada_runtime.h` for future hunts). Coroutine context switches swap the per-thread pending-cleanup and call-trace stacks (`coro_ctx_install/stash` in the runtime).

**Global interpreter lock (2026-11-21/22; on by default, building with `--no-gil` leaves it out)**: threads share data
and nothing in the runtime locks arrays, hashes or variables, so two threads
writing shared data corrupt memory (compiled and VM; see LANGUAGE_GUIDE
"Thread Safety Notes"). Once a program is multi-threaded only the lock holder
runs Strada code. Runtime only (`strada_gil_*` / `gil_*` in strada_runtime.c):
- The decision is made once, when the program first becomes multi-threaded
  (`strada_gil_activate`, called where `strada_threading_active` is set). The
  thread making that call takes the lock.
- `thread::create` bodies, pool workers and `async::map` workers take it
  before running (`gil_thread_begin`, before `cc_thread_register`, so a
  thread waiting to start is not counted by the collector's stop-the-world)
  and drop it when they end.
- Every `cc_blocking_enter`/`cc_blocking_leave(_mutex)` pair (37 sites: sleep,
  join, await, channel waits, mutex/cond waits, socket recv/select, idle
  workers, `strada_gc_mutex_lock`) hands it over. These are now wrappers:
  the collector's own hooks are `cc_stw_blocking_*`. A new blocking call in
  the runtime must use the wrappers.
- Lock order: never wait for the lock while holding a runtime mutex
  (`gil_blocking_leave_mutex` drops the caller's mutex first).
- Threads that run no Strada code (I/O poller, resolver) never take it.
- C code: `strada_gil_release()` / `strada_gil_acquire()` around long work
  that touches no Strada values; `strada_gil_poll()` (header inline) is the
  handover check for the later stages.
- **Stage 2 (compiled loops).** A waiter that has not got the lock within
  5 ms (`--gil-interval-us N` at build time overrides, for tests) sets
  `strada_gil_drop_request`; loops check it in their condition
  (`while ((strada_gil_poll(), COND))`, `gil_poll_prefix` in CodeGen.strada).
  - Only programs that can start threads get checks: Semantic sets
    `uses_threads` on a `thread::`/`async::` call, an `await` or an
    `async func`. A library built on its own gets none unless compiled with
    `--gil-polls`.
  - Only loops whose body calls something, contains another loop or is not
    leaf-safe get one. An innermost arithmetic loop has none: the check stops
    gcc from vectorizing or deleting such loops, so a thread inside one keeps
    the lock until it ends. There is no check at function entry either
    (measured: recursion-heavy code paid for it), so recursion without a loop
    does not hand over.
  - Cost, instruction counts against the previous commit: 0.0% on every
    benchmark that starts no thread; bench_async +7%.
- **Stage 3 (VM).** `VM_WORKER_SAFEPOINT` (every backward jump in the
  interpreter, root VM included) and `vm_jit_poll_sig_and_gc` (JIT code calls
  it at least every 256 loop iterations) call `vm_gil_yield`, which marks a
  worker GC-safe while it waits. No JIT code changed.
- **Closures stay alive while they run.** A closure that reassigned the
  variable it was called through (`$cb = func {...}` inside `$cb`) freed its
  own captures: a single-threaded segfault that lock handovers also made
  reachable from another thread. `strada_closure_callN_pin` and
  `strada_closure_call_argv` hold a reference for the call. Codegen uses the
  unpinned `strada_closure_callN` only when the callee is a plain local of the
  calling frame (`closure_callee_is_frame_local`). The pin bumps the refcount
  directly and uses the cleanup stack only inside a `try` (a full
  incref/decref pair buffered the closure as a cycle candidate on every call:
  bench_closures +19%). Test: `t/bugfix_tests/closure_replaces_itself.strada`.
- Verified with a reader/writer stress under AddressSanitizer at a 20 us
  handover interval (array under grep/map/foreach, hash under values/each,
  captured scalars passed down calls, nested structures, in-place append):
  clean after the closure fix. `t/bugfix_tests/gil_reader_writer.strada` is
  the short form.
- (A thread's garbage in the VM is collected while it runs since 2026-12-31, below.)
- **Stage 4 (blocking I/O).** `io_block_enter`/`io_block_leave` hand the lock
  over and keep the handle value alive (another thread may drop the last
  reference to a socket this thread is blocked on): socket accept, connect,
  recv, UDP recvfrom, socket line reads, `qx`, `pclose`, `flock`, raw fd
  reads, DNS lookups, `epoll_wait`. A read from a `FILE*` releases the lock
  only when it is not a regular file (`strada_gil_file_blocks`: pipe,
  terminal, FIFO), and never touches the `FILE*` after the read returns
  (another thread may have closed it; `fclose` waits for the stream lock).
  The file-kind answer is cached per thread while the stream has buffered
  input (glibc); one `fstat` per line made threaded file reads 4.5x slower.
  Still holding the lock: `close` of a pipe
  from a destructor, and C library calls in `__C__` blocks
  unless they use `strada_gil_release()`/`strada_gil_acquire()`.
- **VM and blocking calls.** The VM's own blocking builtins (qx, system,
  poll, usleep, nanosleep, waitpid, pclose, pipe `getline`) release the lock
  inside their GC-safe brackets. Rule: a worker that can wait for the lock
  must be GC-safe there, or the root's stop-the-world waits for a thread that
  cannot run. `vm_gc_stw_begin` therefore gives a collection up (returns -1,
  retried after 4096 more objects) when the lock is on and a worker is not
  safe; that was a real deadlock with `pclose`.
- **Stage 5.** On by default. `strada_ffi_handler` takes the lock when a C
  callback arrives on a thread that does not hold it.
- **Settings are build-time, never environment (2026-11-23).** `strada
  --no-gil`, `--gil-interval-us N`, `--gil-polls` (same flags on stradac;
  strada-interp takes the first two). `main()` calls
  `strada_gil_configure(enabled, interval_us)` first thing, so a built
  program behaves the same in every environment; the runtime no longer reads
  `STRADA_GIL` / `STRADA_GIL_INTERVAL_US` and stradac no longer reads
  `STRADA_GIL_POLLS`. The program holding `main` decides; a C host calls
  `strada_gil_configure` itself. `core::gil_info()` reports `enabled`,
  `active`, `interval_us`. Details in CLAUDE_DEEP_DIVE.md. Test:
  `t/gil_options_test/run.sh`.
- **No runtime setting comes from the environment (2026-11-23).** The other
  five variables the runtime used to read are build options too, applied by
  calls at the top of `main()`: `--no-gc` (was `STRADA_GC=off`; the program
  starts with the cycle collector off, `core::gc_enable()` turns it on),
  `--exit-task-wait-ms N` (was `STRADA_EXIT_TASK_WAIT_MS`), `--no-pool` (was
  `STRADA_NO_POOL`), `--debug-bless` (was `STRADA_DEBUG_BLESS`) and
  `--check-cleanup=warn` (was `STRADA_CLEANUP_CHECK_WARN`; a `-D` define, no
  call). strada-interp takes the first four. The Makefile builds stradac
  itself with `--no-gc` (stage 1, generated by the bootstrap, runs with the
  collector on: +0.3 s, +15 MB), so `make quick` needs a `./stradac` that
  knows the flag: run a full `make` once after pulling. The runtime still
  reads `LINES`/`COLUMNS` (terminal size). The VM's JIT switch is
  `strada-interp --no-jit` (`vm_set_no_jit`; it was `STRADA_NO_JIT=1`), so
  no `STRADA_*` variable changes how a program runs on either backend.
  Test: `t/runtime_options_test/run.sh`.
- Tests: `t/bugfix_tests/gil_shared_writes.strada`, `gil_reader_writer.strada`,
  `gil_blocking_io.strada` (hangs without the stage 4 changes).
- Per-object locking was considered and set aside: about 145 runtime
  functions, inline hash probes compiled into user code, the in-place
  `refcount == 1` shortcuts and the VM's own containers would all need it.
- Helgrind does not see these races (0 reports on a program that segfaults).
  Use ThreadSanitizer: build the runtime and the generated C with
  `-fsanitize=thread` and run under `setarch -R`.

### Perl argument passing (2026-12-12, the user's decision: "follow Perl fully")

**The rule (both backends).** The arguments of every call (function, method,
closure, method called by name) are one flat list. An array or hash
argument contributes its elements / pairs; so do a list literal, range,
slice, `map`/`grep`/`sort`, `split`/`keys`/`values`/`reverse`/`sort`, a call
to a function declared `array`, an explicit `...spread`, and the result of a
user function, method or closure call whose `return` was a list. A scalar (a
reference too) is one item; so is the result of a runtime builtin
(`core::x()`). Scalar parameters take the items in order. A final
`array @p` takes the rest and a final `hash %p` takes them as pairs: both
are COPIES and must be the last parameter (one only; anything else is a
parse error that says to pass a reference). A list that does not fit is an
error: "Too many arguments for subroutine 'f' (got 3; expected 2)", "Too
few arguments ...", "Odd name/value argument for subroutine 'f'" (Perl's
texts); at compile time when every argument is one value, at run time
otherwise. `f(...@a)` is the same as `f(@a)` (it used to fill and drop).
Before this, a fixed parameter received a list argument whole.

**Not changed:** a method or closure call whose arguments are all single
values and too few leaves the missing parameters undef (Perl would die);
`main(int $argc, array @argv)` receives the argument array itself
(`parser_slurpy_params` skips `main`); `@_`-form functions; `extern` C
functions.

**Front end (shared by both backends).** `parser_slurpy_params`
(Parser.strada, after a function's body is parsed; named functions,
anonymous ones, before/after/around hooks): a final `array @p` is marked
`is_variadic` (+ `slurpy`), so every existing variadic path applies. A final
`hash %p` becomes the variadic parameter `...@__sl_p` (`slurpy_hash`,
`sl_elem_type`) and the body starts with
`if (scalar(@__sl_p) % 2 == 1) { throw "Odd name/value argument ..."; }
my hash %p = (@__sl_p);`. `parser_container_param_last` is the parse error.
Semantic: `sem_arg_single` says an argument is certainly one item; the
"too few / too many arguments" errors are raised only when every argument
is (`sem_args_all_single`); strict-types argument checks apply up to the
first argument that may be a list, and check an array/hash argument's
element type against the slurpy parameter's.

**Compiled.** `arg_list_cap` (CodeGenBuiltins.strada; looks only, unlike
`array_flatten_kind`): 0 one value, 1 a list by its form, 2 the result of a
user call (`cg_ucall_kind` 1). `gen_user_call` looks at the arguments that
fill scalar parameters (all of them, or those before the slurpy one):
- none can be a list: the call is generated as before (`gen_user_call_plain`;
  it also raises the located count error Semantic could not, e.g. when an
  argument is a builtin call). Generated C for such calls is unchanged.
- one is a list by form: the flat path, `gen_user_call_is_variadic_call`
  with `flat_all` 1. Every argument is packed into `__va_arr`
  (`strada_args_push_raw` for user-call results), `strada_args_fit` checks
  the count, the scalar parameters are read from it (defaults for missing
  ones) and a slurpy parameter gets `strada_array_tail`.
- only user-call results can be lists: `gen_user_call_cand` evaluates the
  arguments once into C temporaries (`NODE_C_TEMP` nodes, a codegen-only
  AST node) and tests `strada_arg_is_list` on them; a list takes the flat
  path, otherwise the ordinary call is made. So `f(g())` costs one type
  check when g returns one value.
Methods: `method_spread_mask` / `strada_pack_args_cand` mark list arguments
as before; `oop_resolve_spread` now spreads for every method (it did only
for list-taking ones) and checks the count against `strada_method_arity`
(emitted next to `strada_method_register`; -1 = no upper limit).
Devirtualized calls are not used when an argument can be a list. Closures:
`strada_closure_call_lists` always spreads and checks `param_count` /
`fixed_params`. Runtime: `strada_args_fit`, `strada_args_fit_n`,
`strada_array_tail`, `strada_args_push_raw`, `strada_arg_is_list`.

**VM.** `vm_arg_list_cap` mirrors `arg_list_cap`. A function call with a
possibly-list argument in the scalar-parameter zone packs the arguments
(`compile_list_src` + `OP_ARRAY_EXTEND`), runs `BUILTIN_ARGS_FIT(args, fidx,
skip)` (`VMChunk.required_param_count`) and calls through `OP_CALL_SPREAD`.
`BUILTIN_METHOD_ARGS_FLAT`, `BUILTIN_CLOSURE_ARGS_FLAT` and
`OP_DYN_METHOD_CALL` spread for every callee when their mask is nonzero and
check the count (`vm_args_fit_msg`). There is no fast path yet for a
function call whose argument is a user call: it always packs.

**Slurpy pass-through (2026-12-12, the user's request: remove the copy
cost).** Compiled, direct function calls only, for functions compiled in the
same unit (`slurpy_pass` in the function info), in programs without `tie`:
when the only argument that reaches the slurpy parameter is one whole
container (`%h` / `%{$r}` for `hash %p`; `@a` / `@{$r}` for `array @p`),
the call is an ordinary call that passes the container itself.
- `hash %p`: the callee's `my hash %p = (@__sl_p)` is one runtime call,
  `strada_slurpy_hash(sl, name, ro)` (the parser flags the two prelude
  statements `sl_check` / `sl_hash_src`; `gen_statement` skips the first):
  the pair list is checked and built as before; a hash is copied once
  (`strada_hash_from_ref`), or used as it is when the function only reads it.
- `array @p`: passed through only when the function only reads it.
- "Only reads it" is `slurpy_param_info` / `sl_unsafe` (CodeGen.strada),
  stamped at `codegen_register_function`. It refuses on anything not known
  to be a read: any `__C__` block, an anonymous function or `local` that
  mentions the parameter, the parameter anywhere in the target of `=` /
  `op=` / `s///` / `tr///` / `\`, `++`/`--`, a non-declaring list
  assignment, `return @p` (the caller would get its own array back),
  `foreach` over it with a loop variable the body writes (or the implicit
  `$_`), `map`/`grep`/`sort` over it whose block writes `$_`, the mutating
  builtins (push/pop/shift/unshift/splice/delete/reserve/chomp/chop/each/
  tie/untie/weaken/bless/4-argument substr/lock_keys), and the whole
  container handed to a builtin outside a short read-only list. A new
  write form in the language must be added to `sl_unsafe`.
- Visible difference from a true copy (accepted by the user): a read-only
  callee sees a change the caller's container gets while the callee is
  still running (through a global, say).
- Methods, closures, imported libraries and the VM always copy.
- Instructions per call at `-O2` (old rule / new rule before this / now):
  read-only array of 10: 119 / 1148 / 119; read-only hash of 5: 45 / 6388 /
  310; writing array: 112 / 1136 / 1136; writing hash: 103 / 6472 / 2023.
  The 310 is fixed overhead (two cleanup-stack slots, the helper call, an
  incref/decref), not copying.
- Test: `t/bugfix_tests/slurpy_param_stays_a_copy.strada` (23 ways of
  writing the parameter leave the caller's data alone; readers; the odd and
  too-many errors).

**Follow-up fixes (2026-12-12).**
- `extern func` with a body gets slurpy parameters too (`extern_split_body`
  runs `parser_slurpy_params` before the split and copies the flags to the
  body function). It had been left out: `count_items(4, 5)` was "too many
  arguments". Test: `t/bugfix_tests/extern_slurpy_params.strada`.
- `foreach my $r ([1, 2])` runs once (`ast_new_foreach_stmt` wraps `[...]`,
  `{...}`, `\X` and an anonymous function in a one-item list, as it did
  scalars). The VM iterated over the referenced array. Test:
  `foreach_one_reference.strada`.
- **A reference in numeric context is its address, whatever it refers to.**
  Compiled: a bare blessed ARRAY/HASH (what generated constructors make) was
  its element/key count in `strada_to_int` / `strada_to_num`, so two objects
  of a `has` class with the same number of attributes were `==`. VM: an
  array value was its size (`vm_to_int_vm` / `vm_to_num_vm`), so `[1] ==
  [2]` was true. The count of `@a` / `@{$r}` as an operand of
  `+ - * / % ** == != < <= > >= <=>` and of `+= -= *= /= %= **=` is now
  written as `scalar(...)` by the parser (`ast_num_operand`, AST.strada),
  so it never depends on the run-time value. Test:
  `reference_identity.strada`.
- **`JSON::encode` of an object without a `""` overload is an error**
  (Perl's JSON text: "encountered object '...', but neither allow_blessed,
  convert_blessed nor allow_tags settings are enabled ..."), in `JSON` and
  `JSON::PS`. It wrote the text `Class=HASH(0x..)`. An object WITH a `""`
  overload is still its string (kept: three audit cycles test it; Perl
  would die). `encode_opts` takes `allow_blessed` (null) and
  `convert_blessed` (the object's `TO_JSON` method). The C encoder writes
  what it can itself (a `""` overload the runtime knows); for any other
  object it returns undef (`need_walk`) and `JSON::encode_objects` runs
  `JSON::objects_tree` in Strada (TO_JSON, string overloads: under
  strada-interp those belong to the VM and C cannot see them), then
  encodes again with flag 4 (`final_pass`), where an object left over is
  null or the error. A document without objects pays nothing. Tests:
  `json_encode_object.strada`, `json_ps_encode_object.strada`.
- In the VM, `return @a` / `return C ? X : @a` from an `int`/`num` function
  takes the count from the form (`compile_num_ret`), since the run-time
  value no longer gives it.
- **JSON encoder speed (same day)**: -30.2% instructions on a 42 KB
  document (536.6M -> 374.6M for 200 encodes; bench_json -9.3% compiled,
  -3.8% VM), output byte-identical. `jb_put_escaped` reserves the string's
  length once and copies the text between escapes in one piece
  (`jb_esc_tab`); `jb_put`/`jb_putc` are inline with a capacity fast path;
  the encoder notes a byte >= 0x80 (`has_hi`; only string text can hold
  one) and builds a pure-ASCII result with the new runtime
  `strada_new_str_len_ascii` (no scan). Not done: the final copy of the
  buffer into the result string, number formatting, per-element cleanup
  pushes.

**Migration.** Call sites were swept with a temporary reporting compiler
before the change. The forms that mean the same under both rules: a
`scalar` parameter with `\@a` / `\%h` for anything that is not last, is
modified by the callee, or is large; the value first and the list last
(`List::Util::first_idx($value, @list)`); `@{$r}` instead of `$r` into an
array parameter. The frozen bootstrap is unaffected: `compiler/*.strada`
has no array or hash parameters. Old objects: a library built by an older
compiler passes arrays whole to `array @p` parameters; rebuild libraries.
Tests: `t/arg_rules_test/run.sh` (1354 calls generated with their Perl
twin, expected output from Perl 5.38; compiled, VM, VM without JIT),
`t/bugfix_tests/arity_vm_r20.strada`, `arity_static_too_many.strada`,
`spread_into_fixed_params.strada`, `method_call_scalar_and_args.strada`.
Found on the way: gcc needs gigabytes for one function with 1354 `try`
blocks (the generator writes groups of 20 per function), and the frozen
bootstrap rejects `?:` in some compiler-source positions (use if/else).

### Variadic Functions and Spread

```strada
func sum(int ...@nums) int { ... }
sum(1, 2, 3);
my array @vals = (10, 20);
sum(1, ...@vals, 99);        # explicit spread
sum(@vals);                  # bare @array also flattens into a variadic call
sum(get_array());            # so does any array-VALUED argument (call/map/grep/sort/list)
```

**Flattening into a variadic call** (`gen_user_call`, the `is_variadic ||
has_spread` packing loop in CodeGenBuiltins): an argument flattens its elements
into the variadic array when it is an explicit `...spread`, **or** when it is
statically an array *value* per `array_flatten_kind` — a bare `@array` variable
(kind 1, borrowed) or an owned array temp (kind 2: an array-returning call,
`map`/`grep`/`sort`, a parenthesized list, `split`/`keys`/`values`/`reverse`).
Owned temps are decref'd after their elements are copied out (kind-1 borrowed
vars are not). So for a variadic target, `...` is only *required* to flatten
something `array_flatten_kind` can't prove is an array (e.g. a deref `@$ref`
where the static type is opaque); a bare array-returning call now flattens
correctly instead of being pushed as a single array-ref element (which silently
produced garbage when the callee read it as a scalar). Regression:
`examples/spread_operator.strada`.

Limits: spread is a *call-argument* form only — `(0, ...@a, 9)` in a list
literal is a parse error. (Since 2026-12-12 a list that does not fit is an error, see above.) Spread into a **fixed-arity** function fills the
parameters in order (missing ones 0 / undef, extra elements dropped; test
`t/bugfix_tests/spread_into_fixed_params.strada`). An older note here said it
reached gcc as "too few arguments"; that was no longer true by 2026-11-26.

### Regex (PCRE2)

PCRE2 is required (2026-12-28, the user's decision): `./configure` rejects
`--without-pcre2` and stops when no PCRE2 is found, and so does the Makefile.
`strada_runtime.c` compiled without `-DHAVE_PCRE2` is an `#error` (2027-01-02;
until then it had POSIX regexes there, with wrong results and no message). By
hand, link the built runtime: `gcc prog.c -Iruntime $(./strada --embed-ldflags)`.

```strada
if ($text =~ /(\w+)\s+(\d+)/) {
    say($1);  # Capture variable (or use captures()[1])
    my hash %nc = named_captures();  # For (?P<name>...)
}
$str =~ s/pattern/replacement/g;     # Substitution
$str =~ s/(\d+)/uc($1)/eg;          # /e eval replacement
$str =~ tr/a-z/A-Z/;                # Transliteration (tr///, y///)
```

**Build: dependency files and cheaper module compiles (2026-12-23, the
user's request)**.
- **`strada --deps[=FILE]`** writes a make dependency file: the output
  depends on the input and on the source of EVERY module the compile
  resolved (the list stradac already wrote for the cache warmer,
  `STRADA_DEPS_OUT`: a module is recorded in `resolve_use_module` before it
  is taken from source, object or interface, and an object's `use:` lines
  are resolved too, so modules reached only through another module are
  there). Each module source also gets an empty rule. Default FILE: the
  output with its extension replaced by `.d`; the directory is made.
  `write_deps_file` in tools/strada-driver.strada. Not listed: `#include`d
  files. This is the sound rule and a costly one: in evilcrm, touching one
  widely used module rebuilds 44 of 47 objects (5 with only the modules a
  file names). A list of interfaces instead of sources would be cheaper and
  is NOT sound today: a consumer that read a module from source knows
  body-derived facts the interface text does not carry (`ret_never_list`,
  read-only slurpy parameters). evilcrm's Makefile includes the files by
  default and has `make DEPS_MODE=direct` for the old behaviour. Test:
  `t/separate_compile_test/run.sh` T34. (`#include`d files are listed and
  `--deps-interfaces` exists since 2026-12-24, below.)
- **Compiler time per module**: one evilcrm module that uses 40-odd others,
  684.3M -> 560.9M instructions (-18%), its generated C 234 KB -> 142 KB.
  (1) `fn_ctor_own_class` walked every function body of the unit, twice,
  looking for `bless` (23% of the compile): the parser now counts `bless`
  calls (`bless_seen` in the shared record) and stamps each function
  (`bless_known`, `has_bless`), a body without one is not walked, and the
  answer is kept on the node. (2) **Imported function records are built on
  demand**: `do_import_object_meta` reads a module object's or interface's
  metadata with `parse_export_metadata_f(..., 1)`, which keeps a `func:`
  line as text unless its record is certainly needed (no original name, a
  `__` helper such as `NAME__dflt0`, or `new` / `import` / `DESTROY` /
  `AUTOLOAD`); `materialize_deferred_imports`, at the end of `parse_program`
  and after command-line libraries, builds the records whose function name
  or C name occurs as a word in the TOKENS of the compile
  (`collect_token_words`: the main file's and every source module's token
  list, so text brought in by `#include` counts, and so
  do strings, patterns, qw lists and `__C__` blocks). A record that is not
  built costs no parse, no registration in Semantic or the code generator
  and no `extern` line in the C (1732 -> 434 for that module). The scan
  only decides what is built EARLY: when a call names a function Semantic
  does not know, `sem_deferred_register` asks `deferred_import_fetch`
  (an index of the deferred C names, made on the first miss) and builds
  the record then. That matters because a missing record is not an error
  in a `-M` unit: the call would compile as a call to an undeclared host
  function, without variadic packing, defaults or the return type.
  `import_lib` and `import_archive` units are read whole, as before.
  Checked: the C of all 47 evilcrm modules and its entry library is
  identical to the previous compiler's apart from declarations, both with
  the word scan and with a test build that deferred every record (only the
  on-demand path); evilcrm's check passes (725). Test: T35.
- Seen in the profile and left: `fn_wants_tmps_mark` /
  `ast_has_expr_stmt_block` walk each function body again (14%).

**Language additions (2026-12-23, second batch; the user's request)**. All
in the shared front end unless noted, so both backends have them. Tests in
`t/bugfix_tests/`: `qualified_package_variables`, `bare_list_operators`,
`spread_in_list_literal`, `my_in_call_argument_open`,
`array_from_ternary_builtin_list`; nested types in
`t/strict_types_test/run.sh`.
- **`$Pkg::name`, `@Pkg::name`, `%Pkg::name`**: a package's `our` variable
  named from outside the package: read, assign, compound-assign, `local`,
  `\`, closures, `${Pkg::name}` in strings and patterns. A name no package
  declares is a new global (Perl). Parser: `parse_var_name_qualified` (any
  word may follow `::`, keywords too: `$Text::Wrap::break`); the node's name
  is the full `Pkg::name`. Semantic: `scope_lookup_var_sigil` sends a name
  containing `::` to `scope_lookup_qualified`, whose root-scope entry
  carries the C name and registry key the package's own declaration has
  (`sem_our_cname` / `sem_our_key`), so no other Semantic or codegen site
  changed; the entries (`pq_list` of the root scope, `$ast->{"pq_scope"}`)
  seed `our_vars` in `gen_program`, which is what makes it work when the
  declaring module is linked as an object. VM: it resolves names with `::`
  itself; the parser lists the qualified names in `$program->{"bi"}->{"pq"}`
  ("SIGIL:Pkg::name", the sigil of the VARIABLE: `$P::a[0]` is `@`) and
  `vm_register_qualified_vars` registers them after
  `reset_compiler_globals`. The new Perl-compatible modules now document
  Perl's spelling (`$Text::Wrap::columns = 60`); their setter functions stay.
- **List operators without parentheses**: `push @a, 1;`, `say "x";`,
  `my $s = join ",", @a;`, `die "no" unless $ok;`, for print say printf
  sprintf join push unshift splice die warn split reverse open
  (`parser_is_list_operator`, `parse_bare_list_call`). Only where the next
  token starts an operand (`parser_at_term_start`), so `say => 1`, `$h{print}`
  and `say;` are what they were. Arguments are parsed at assignment level:
  `or` / `and` and statement modifiers end the list. print / say / printf
  take Perl's handle in front (`say $fh "x"`, `print STDERR "x"`:
  `parse_bare_handle`). Lexer: a `/` after the word `split` starts a pattern,
  and `%` after print say reverse push unshift join die warn is a sigil.
  Not done: user functions without parentheses; `sort` / `map` / `grep`
  already had their own forms.
- **`...EXPR` in list and array literals** (`parse_list_item`): an array or
  hash named by its sigil and a call are left as they are (they flatten
  already), anything else becomes `@{EXPR}`.
- **`my $x` inside an expression of a statement** declares the variable in
  the enclosing block, in front of the statement (`parse_block_statement`
  collects `stmt_decls`), so it lives on afterwards: `open(my $fh, "<", $p)
  or die ...;`. Inside an if / while condition it is still scoped to that
  statement (`cond_decls`). `my @a` / `my %h` too since 2026-12-23 (below).
- **`open(VAR, MODE, PATH)`** (Perl): rewritten by the parser to
  `defined(VAR = core::open(PATH, MODE))` (`parser_finish_call`); VAR may be
  a variable or an element. **`close($fh)`** is `core::close` when the
  program defines no `close` (Semantic, next to bare `hex` / `oct`; VM the
  same). `core::open(PATH, MODE)`, which returns the handle, is unchanged.
- **Nested element types** under `use strict "types"`: `array<array<int>>`,
  `hash<str, array<Dog>>`, `array<hash<str, int>>`, to any depth;
  `array<array>` is an array of untyped arrays. Parser: `parse_elem_desc` /
  `parse_elem_inner` build a descriptor (`@int`, `%@Dog`); a declaration
  whose elements are containers has `elem_type` TYPE_ARRAY / TYPE_HASH and
  the INNER descriptor in `elem_class`; `>>` closes two levels
  (`parser_elem_close`). Semantic: `sem_desc_et` gives such a type an id from
  100000 (`nest_kind`, `nest_inner`; `sem_et_nest_kind`,
  `sem_et_nest_inner`, `sem_et_text`); `sem_check_nested_value` checks
  `[...]` / `{...}` literals item by item, `\@x` / `\%x` by the variable's
  declared type, plain numbers and strings are refused;
  `sem_elem_expr_et` types `$m[i][j]`, `$m[i]->[j]`, `$t{k}{j}` for stores,
  reads, `push(@{$m[i]}, v)` and `my array<T> @r = @{$m[i]}`. (The parser
  chains `[..][..]` as NODE_SUBSCRIPT whose `array` is an expression, not as
  NODE_DEREF_ARRAY.) Also new: a `[...]` or `{...}` literal stored where an
  int / num / str element is declared is an error. Compile-time only, as
  all element types.
- **VM: an array from `C ? builtin() : builtin()`** takes the list the
  builtin gives (`vm_tern_has_builtin_branch`, and `compile_tern_list_branch`
  reads a builtin's result with `BUILTIN_REV_LISTIFY`); it was one element.
- **REPL**: `is_balanced` skips `qr` and `m` literals
  (`repl_quoted_regex_end`), so `qr/(/` no longer waits for more input.
  Test: `interpreter/test/repl_regex_literal_brackets`.
- **Driver**: files written under a temporary name are tracked
  (`tmp_pending`) and removed by `cleanup()` and by a handler for INT / TERM
  / HUP (`on_stop_signal`), so an interrupted `strada -M` leaves no
  `NAME.o.<pid>.tmp`. Test: `t/separate_compile_test/run.sh` T33.
- Found on the way, not changed: `push` returns nothing (Perl: the new
  length), so `push @a, 1 or ...` runs the right side. Tree-sitter knows
  the spread items, nested types and qualified variables, and since
  2026-12-23 the list operators without parentheses (below).

**Regex objects, `qr/PATTERN/FLAGS` (2026-12-23, the user's request)**:
`my $re = qr/ab+/i;` is a value that can be stored, passed, compared,
matched against (`$s =~ $re`), put inside other patterns (`/^${re}$/`,
keeping its own flags), and given to `split`, `s///`, `grep`. `ref($re)` is
"Regexp" and its text is Perl's `(?^FLAGS:PATTERN)` (flags in the order
m s i x n; under x a newline goes before the ")" when a comment runs to the
end). Delimiters `/ { ( [ <` (brackets nest) and `! | # ~ ^`; flags
i m s x n; any other letter is a lexer error.
- **What it is.** Compiled: a STRING blessed into Regexp (the form the
  runtime already handled for Perla): every string and pattern path works
  on it unchanged, so nothing on a hot path knows about it. VM: a VMString
  with `VM_STR_REGEX` (bit 32 of the header's `d_flags`, which strings do
  not use otherwise); `vm_obj_class_name` reports "Regexp" for it, which is
  what `ref()` / `blessed()` read; `clone()`, `vm_to_sv` and `sv_to_vm` keep
  the mark; `OP_CONCAT`'s "other operand is empty" shortcut copies a marked
  string (`$re . ""` is a plain string). A new string made from it (concat,
  `lc`, `substr`, `s///`, `.=`) is plain on both backends.
- **Front end.** The lexer turns `qr` + delimiter into a `QR_LITERAL` token
  wherever a word may start (not after a sigil or `->`), so `qr` cannot be a
  function name; `lex_read_qr_literal` / `lex_read_qr_delimited`. The parser
  makes the call `core::qr_new(PATTERN, "flags")` whose first argument is a
  regex literal value (`is_regex` string node, as `split(/re/, ...)` has).
  Semantic runs `analyze_regex_interp_n` on it (element interpolation
  `$h{k}`, `$a[i]`); codegen sets `rx_elems` and emits `strada_qr_new`; the
  VM compiler uses `compile_rx_dynamic_pattern` and `BUILTIN_QR_NEW`.
- **Runtime.** `strada_qr_text` (shared by both backends) builds the text,
  compiles it once (a pattern that does not compile throws "Invalid regular
  expression in qr//: MESSAGE in /PATTERN/", PCRE2's message) and leaves the
  compiled pattern in the per-thread pattern cache. Without PCRE2 the text
  is the pattern itself and a flag is an error.
- **Compiled form of the object (same day, second change).** Two parts.
  (1) `strada_pcre2_compile_perl` compiles a pattern that is exactly one
  wrapper, `(?^FLAGS:PATTERN)`, as PATTERN with FLAGS as options
  (`qr_whole_wrapper`; the outer i m s x n options are dropped, as `(?^`
  resets them). The wrapper group cost 84 instructions per match. Refused
  when the last `)` might not be the wrapper's: `\Q`, `(?#`, an x-mode `#`,
  or the group closing early (`(?^:a)|(?^:b)`). Both backends and every
  pattern path get this. (2) Compiled code: `$s =~ $re` / `!~` with the
  pattern in a value calls `strada_regex_match_with_capture_psv(subject,
  VALUE, text)`; `qr_code_for` finds the object's compiled pattern in a
  per-thread table of 64 slots keyed by the object's address (a slot owns a
  copy of the text and one compiled pattern per subject mode, byte and
  UTF; a hit compares the text, so an object changed in place or another
  object at a reused address is compiled again; freed with the thread's
  pattern cache). No hash of the text, no cache probe. A value that is not
  a regex object takes the text path as before. Measured (callgrind,
  200,000 matches of one pattern, `-O2`): literal `/re/` 346.9M
  instructions, string pattern 369.1M, regex object 350.9M (it was 393.5M);
  VM 384.7M / 435.0M / 449.2M (it was 465.9M: the VM got part 1 only;
  373.9M / 377.1M / 377.1M since 2026-12-23, below). `/$re/`, `s/$re/../` and
  `split($re, ..)` get part 1 and the text cache.
- **Differences from Perl.** (In-place changes follow Perl since
  2026-12-23, below.) (`ref(\$re)` is "REF" since 2026-12-24.) `Scalar::Util::refaddr`
  is undef (a string has no address); the patterns are PCRE2's, so a few
  that Perl accepts do not compile (`a{2,1}`, duplicate group names). The
  REPL's line-continuation check does not know `qr/(/` (nor `m/(/`).
- `Data::Dumper` writes a regex object as `qr/PATTERN/FLAGS`;
  `Scalar::Util::reftype` says "REGEXP". Tree-sitter: `regex_qr` (no nested
  brackets); Vim: `qr/../` and `qr{..}`.
- Tests: `t/perl_modules_test/regex_objects.strada`,
  `regex_objects_more.strada` (expected output from Perl 5.38 twins;
  compiled and VM), `t/leak_tests/test_regex_objects.strada`.

**Follow-ups (2026-12-23, the user's request)**.
- **`my @a` / `my %h` inside an expression** (`parse_primary`, the `MY`
  branch): same scoping as the scalar form; a typed form keeps its element
  type. `while (my @row = ...)` / `while (my %h = ...)` leave the
  scalar-only branch of the while parser for `parse_cond_expr`.
- **An array or hash assignment used as a value follows Perl** (both
  backends, parser rewrites in AST.strada): where one value is wanted it is
  `scalar(@a = LIST)`, the number of elements the variable got
  (`ast_cont_assign_count`, called from `ast_regex_truth`,
  `ast_num_operand` and `ast_scalar_ctx_value`); as a call argument or list
  item it is the variable's elements, `@{ do { @a = LIST; \@a; } }`
  (`ast_cont_assign_list`, called from `ast_add_arg` and
  `ast_add_array_elem`; `scalar(...)` keeps the assignment). It was the
  array itself as one item (`cnt(@z = (4, 5, 6))` was 1, `my $n = (@w =
  (7, 8))` an array, and a `while` on it never ended in the VM). A hash
  assignment counts keys (Perl: the right side's elements). `chomp(my
  @lines = <$fh>)` chomps the elements.
- **`@m = ($s =~ /(.)(.)/)`** stores the capture groups in compiled code
  (Semantic sets `list_ctx` on the match, as for `my @m = ...`); it stored
  nothing. The VM was right.
- **In-place changes to a regex object follow Perl**, checked case by case
  against Perl 5.38: a `tr///` that writes leaves a plain string, also
  when no character changed (`tr_qr_to_plain` in `strada_tr`, so the VM's
  `OP_TR` gets it too); the counting form (`tr/a//`, no `/d`) and `tr///r`
  keep the object; a `chomp` that removes nothing keeps it
  (`strada_chomp_sv` returns the same value for a regex object; VM
  `OP_CHOMP`); VM: a `s///` that does not match keeps it
  (`BUILTIN_REGEX_SUBST`). `strada_sv_is_qr_object` is the runtime's test.
  Test: `t/perl_modules_test/regex_objects_inplace.strada`.
- **VM: a pattern held in a value.** (1) `$s =~ $re` with a string value
  (a regex object is one) stays in JIT code: `vm_jit_h_regex` runs it,
  where it used to bail to the interpreter for every pattern that was not
  a constant; the interpreter skips the `""` overload probe for a string.
  (2) `regex_cache_get` first looks the pattern up by the ADDRESS of its
  text (`rx_ptr_hint`, 8 per-thread slots holding cache, text pointer and
  entry) and compares the text; only a miss hashes it. A constant
  pattern's text has a fixed address, so literals gain too. Callgrind,
  200,000 matches: literal 384.7M -> 373.9M, string pattern 435.0M ->
  377.1M, regex object 449.2M -> 377.1M. No `vm.h` change. Test:
  `interpreter/test/test_vm_qr_pattern_paths.strada`.
- **Tree-sitter**: `list_operator_call` (print say printf sprintf join
  push unshift splice die warn split reverse open, with parentheses or
  without, a handle in front); the names are keywords of the grammar now,
  so the call form `say(...)` is that node too (highlighted
  `@function.builtin`). Also `and` / `or` / `xor` / `not` below assignment,
  and `my @a` / `my %h` in `my_expression`. Two declared conflicts
  (`say ("a")`: the parentheses are the call's). Corpus sweep (examples,
  lib, compiler, tools: 0 error nodes). Not in the grammar: named unary
  operators without parentheses (`keys %h`, `uc "x"`, `close $fh`), which
  is why 20 files under `t/` still have error nodes.
- **`stradadoc core`**: `docs/extended/sys.md` is `core.md`; `stradadoc
  sys` still finds it (`find_doc`).
- Not done (the user's decision): calling user functions without
  parentheses.

**Libraries, tools and build follow-ups (2026-12-24, the user's request)**.
All the library and tool code is pure Strada; the compiler and runtime
changed only for the last four items.
- **`IO::Select`** (lib/IO/Select.strada): Perl's API over `core::poll`
  (`new`, `add`, `remove`, `exists`, `handles`, `count`, `can_read`,
  `can_write`, `has_exception`, `IO::Select::select`). Handles are found by
  descriptor; an IO::Socket object that has read ahead counts as readable
  (`IO::Socket::buffered()`). **UDP** in `IO::Socket::INET` (`Proto =>
  "udp"`): `send`, `send_to(DATA, HOST, PORT)`, `recv_from(MAXLEN)` giving
  (data, host, port); as in Perl, `send` then answers the last sender.
  `core::udp_recvfrom` returns a hash reference (`data`, `ip`, `port`): the
  builtin table said an array. Test: `t/perl_modules_test/io_select_udp`
  (expected output from a Perl 5.38 twin).
- **`HTTP::Server`** (lib/HTTP/Server.strada, with `HTTP::Request` and
  `HTTP::Response` in the same file): one process, connections multiplexed
  with IO::Select, handlers run to completion. Routes with `:name` and
  `*rest`, 404 / 405 with `Allow`, HEAD through GET routes, keep-alive and
  pipelining, Content-Length and chunked request bodies, limits (413, 431),
  static files (path segments are decoded, `..` refused), header values
  have CR / LF replaced. `handle_once(SECONDS)` is one round of the loop
  (what the tests drive). Not for production load: Cannoli is.
- **`WebSocket`** (lib/WebSocket.strada): RFC 6455 handshake, frames,
  fragments, ping / pong, close codes, a server-side connection object that
  `HTTP::Server::websocket` routes use, and `WebSocket::Client::connect`.
  SHA-1 is written in Strada there (Digest::SHA is a `__C__` module), so
  the module works under strada-interp without tcc. No extensions. (TLS:
  next item.)
- **HTTPS and Cannoli for `HTTP::Server` (2026-12-24, the user's
  request)**. Library only. (1) `HTTP::Server::cannoli_dispatch($c)`: the
  server's routes answer a request Cannoli hands to a handler library.
  The route lookup and handler call moved out of the socket code into
  `resolve` (returns `[kind, response, route]`), which the socket loop and
  the adapter share. The adapter builds the request from `$c` (the path is
  `path_info()` under a mount, else `path()`; Cannoli has decoded it, so
  the request is flagged `decoded` and its segments are not decoded
  again), copies status, headers and body onto `$c` (`to_cannoli`; a
  repeated header such as Set-Cookie is stored as a list in
  `response_headers()`, which Cannoli accepts) and returns `$c->done()`,
  or `""` when nothing matches and there is no `not_found` handler. A
  websocket route calls `$c->ws_accept` and then loops on `$c->ws_recv` in
  that worker; the handlers get an `HTTP::Server::CannoliWS` object.
  `HTTP::Server->new(Listen => 0)` opens no socket. Checked against a
  stand-in for `$c` (`t/perl_modules_test/http_server_cannoli`, compiled
  and VM; also a leak test) and by hand against the real Cannoli binary
  over HTTP and HTTPS (routes, POST, two Set-Cookie headers, HEAD, 404,
  405, 500, ws and wss); Cannoli's tree was not changed. (2)
  `HTTP::Server::TLS` (lib/HTTP/Server/TLS.strada):
  `new(Cert => FILE, Key => FILE, ...)` returns an HTTP::Server whose
  listener and connections are TLS objects over lib/ssl.strada's
  non-blocking calls. HTTP::Server takes any listener through `Listener =>
  OBJ` (fileno / accept / sockport / close) and, for TLS, reads with
  `read_ready`, which returns "" while the handshake or a record is
  incomplete, so one slow client does not stop the loop; a connection's
  `buffered()` tells IO::Select about data OpenSSL already holds.
  HTTP::Server itself still loads no OpenSSL. (3) `IO::Socket::SSL`
  (lib/IO/Socket/SSL.strada), a client-only subset of Perl's module, and
  `WebSocket::Client::connect_over(SOCKET, HOST, PATH)` for wss://
  (`connect("wss://...")` dies with a message that names it). Test:
  `t/http_tls_test/run.sh` (compiled only; a forked IO::Socket::SSL
  client, then curl, with a certificate the openssl command makes; skips
  without OpenSSL). Not done: client certificates, SNI, HTTP/2 (Cannoli
  has them).
  Tests: `t/perl_modules_test/http_server` (one process, 48 lines of
  results) and `websocket_client` (client against a forked server).
- **`XML`** (lib/XML.strada, nodes are `XML::Node`): a well-formedness
  parser with line and column errors, CDATA, character references,
  attribute-value normalization, `xml:space`; DOCTYPE internal subsets are
  skipped and NOTHING is expanded (no external entities, no entity
  expansion). `find` / `first` / `find_all` / `at`, CSS-like `select`,
  building and editing, `to_string`. Its results on the test document and
  the eight malformed inputs agree with Perl's XML::Parser (expat).
  **`HTML`** (lib/HTML.strada) parses real-world HTML into the same nodes:
  void elements, raw-text elements, implied end tags, about 230 named
  entities; `HTML::to_html` writes it back. Parent links are weak
  references. Tests: `xml_parse`, `html_parse`;
  `t/leak_tests/test_net_markup_modules.strada` runs all of these under
  valgrind.
- **`Strada::Source`** (lib/Strada/Source.strada) cuts source text into
  tokens without parsing: code, strings (the regex and quote forms
  included), comments, heredoc bodies, POD, `__C__` blocks. Brackets in
  code balance in every Strada file of the repository under it (the check
  that found its three mistakes). **`Strada::Format`** changes white space
  only (indentation by nesting and statement continuation, trailing space,
  blank-line runs, a space in `) {`, `} else {`, `if (`, after a comma) and
  re-scans its result: if the token sequence differs it returns the input.
  All 815 Strada files format without that happening, a second pass
  changes nothing, and the changed files compile to the same C (line
  numbers aside). **`Strada::Lint`**: ten rules for mistakes Strada
  programs really make (`"$name"` in a string is literal text, `@a[0]`,
  `==` against a string, `if ($x = 5)`, empty `catch`, code after
  `return`, bare `use strict;`, duplicate literal keys, `$x = $x`) and
  four style rules behind an option; `# lint: ignore [RULE]` on the line.
  `lost-loop-write` (2026-12-29): a foreach variable changed after `shift` /
  `unshift` / `splice` of the loop's array in the same round (that change is
  not stored, a kept difference from Perl). `lw_walk` follows the body's
  control flow, so `if (C) { shift(@a); next; } $x = 1;` is not reported.
- **Tools** (`make tools` builds them, `make install` installs them):
  `strada-fmt` (`-w`, `--check`, `--diff`, `-`), `strada-lint` (adds the
  compiler's diagnostics from `strada --check -w`; gcc-style lines; exit 1
  on findings) and `strada-lsp`, a language server over stdio: diagnostics
  (linter on every change, compiler on open and save, run from the
  workspace root), document symbols, definition (file, open files, modules
  through `use lib`), hover (signature and the comment above, builtins from
  `docs/BUILTIN_FUNCTIONS.md`), completion, formatting. It writes its JSON
  by hand and reads with `JSON::PS`. Editor setup: `editors/README.md`.
  Test: `t/tools_test/run.sh` (the LSP session needs perl with JSON::PP).
- **`ref(\$re)` is "REF"** for a variable holding a regex object, in `ref`
  and `Scalar::Util::reftype`, both backends (`strada_sv_is_qr_object` at
  the three slot-reference sites of the runtime; `VM_STR_REGEX` in the
  VM's two). Test: `t/bugfix_tests/ref_of_regex_object_reference.strada`.
- **`--deps` lists `#include`d files.** The lexer notes each included file
  (real path) on the EOF token (`pp_incs`, nested includes merged upward);
  `note_token_includes` (Parser.strada) adds them to the dependency list
  as `#inc PATH` for the file being compiled and for every module read
  from source, and keeps the list for the unit's metadata, which gains
  `inc:PATH` lines (`gen_export_body`; per module for interfaces, from
  `$if_rec->{"incs"}`). A consumer that knows a module by its object
  reads those and lists them (`#oinc OBJECT<tab>PATH`), and a cached
  interface's `#dep` lines include them. The driver leaves out an included
  file that does not exist any more (a library built elsewhere), which
  make would otherwise rebuild for ever. Test: T36.
- **`strada --deps-interfaces`**: the cheaper, still sound dependency rule.
  The compiler records how each `use` was resolved (`#obj OBJECT<tab>
  SOURCE` when it read only a sibling or cached object's metadata). A `-M`
  build with the option writes `OBJECT.ifstamp`, the object's metadata
  text, and rewrites it only when the text changes
  (`write_iface_stamp`); the `.d` lists that stamp in place of the source
  of every module known through an object that has one, leaves that
  module's included files out, and carries the rule `STAMP: OBJECT ;` for
  its own stamp (the empty recipe is what makes make look at the stamp
  again after the object was rebuilt). A module read from source, or
  through a cached interface, is still listed by source: that compile
  knows facts the metadata does not carry (`ret_never_list`, read-only
  slurpy parameters), which is what made a pure interface list unsound.
  So a first build from nothing lists mostly sources, and the lists become
  precise as objects are rebuilt against objects. Under make (T37): a
  body change rebuilds one object, a new function or changed signature
  rebuilds the users, also the ones that reach the module through another.
  No make rule ties a stamp to its object: modules that use each other
  (evilcrm's do) would make that a circular dependency (a first version
  had the rule, and evilcrm rebuilt 76 objects on every run with 464
  "Circular ... dropped" warnings). A stamp is a plain file with an empty
  rule, and the project runs make over its objects in passes until one
  rebuilds nothing (each pass is a new make, which looks at the stamps
  again); the recipe is in docs/strada.1.md. evilcrm on a scratch copy,
  47 modules (`DEPS_MODE=interface`, now the default in its Makefile;
  `full` and `direct` remain): clean build 48 compiles, a build with
  nothing changed 0, touching one widely used module 61 the first time
  (objects that had read it from source during the clean build) and 8
  after that, against 44 in `full` mode; giving that module a new function
  44, as it must. Its check passes except two checks that fail for reasons
  of their own (one depends on the time of day, one replaces the last
  character of a signature with "0" and fails when it already was "0").
  Driver bug found on the way: `-f $obj . ".ifstamp"` tests `$obj` and
  then concatenates (always true), so stamps that did not exist were
  listed; the linter has a rule for it now (`file-test-precedence`), and
  it found nothing else in the repository. Tests: T37 (acyclic modules, a
  use cycle, a module known by an object without a stamp).
- **Hold pre-pass**: the "body walked again" cost was mostly the operand
  hold scan itself (10.7% of a large module compile), not
  `ast_has_expr_stmt_block` (2.6%). `ast_leaf_plain` (CodeGen.strada) lets
  `hold_calls`, `hold_mark`, `hold_lw_collect` and
  `ast_has_expr_stmt_block` skip the key scan of a node that has no child
  nodes (a leaf type without `rx_elems`, and without `args`: Semantic
  folds `ord("x")` into a literal in place and leaves the argument list).
  One evilcrm module that uses 40-odd others: 574.7M -> 556.1M
  instructions; `fn_wants_tmps_mark` 76.7M -> 57.5M. Checked with a build
  that died on any leaf with a HASH or ARRAY field (the compiler itself,
  evilcrm, every Strada file here), then by comparing generated C with the
  compiler before the change: 949 repository files and 48 evilcrm files
  identical. Trap met on the way: `hold_mark` and `hold_lw_collect` use
  their node flag as an in-progress mark and clear it on the way out, so
  a shortcut must return before setting it. When comparing `-M` output of
  two compiler builds, run the comparison twice: the first run after a
  rebuild reads sources (the objects are stale) and writes interfaces the
  second reads, and the C differs for that reason alone.

PCRE2 features: `*?`, `+?`, `\b`, `(?=...)`, `(?<=...)`, `(?:...)`, `(?P<name>...)`, `/s`, `/x`, `$1`-`$9` backreferences.

**Threading**: match state (`$1`/`captures()`/`$&`/pre-postmatch) and the compiled-pattern cache are **thread-local** — one thread's match never bleeds into another's view (Perl semantics). Worker threads free their regex TLS on exit.

### File Test Operators

```strada
if (-e $path) { say("exists"); }        # File or directory exists
if (-f $path) { say("is a file"); }     # Is a regular file
if (-d $path) { say("is a directory"); } # Is a directory
```

### STDIN, STDOUT, STDERR

Standard I/O filehandles available as bareword variables:

```strada
say(STDOUT, "to stdout");
say(STDERR, "error message");
my str $line = <STDIN>;          # Read line from stdin
print(STDERR, "debug info");
```

### Operators

- **Arithmetic**: `+`, `-`, `*`, `/`, `%`, `**`, `$i++`, `$i--`, `++$i`, `--$i`
- **String**: `.` (concat), `x` (repeat: `"ab" x 3`), `cmp` (comparison)
- **Logical**: `&&`, `||` (returns value, not bool), `//` (defined-or), `!`; low-precedence `not`, `and`, `or`, `xor` (below assignment, as in Perl)
- **Comparison**: `==`, `!=`, `<`, `>`, `<=`, `>=`, `<=>`, `eq`, `ne`, `lt`, `gt`
- **Assignment**: `=`, `+=`, `-=`, `*=`, `/=`, `.=`, `%=`, `**=`, `//=`, `x=` (`$n = @arr` gives array count)

`||` vs `//`: `||` treats `0` and `""` as falsy; `//` only treats `undef` as falsy.

### Control Flow

```strada
if/elsif/else (elsif and else if are interchangeable), unless/elsif/else, while, until, for, foreach
foreach (@arr) { say($_); }       # Implicit $_ when no variable specified (for (@arr) too)
LABEL: while (...) { next LABEL; last LABEL; redo LABEL; }
do { ... } while (COND);

# Statement modifiers
say("hello") if $verbose;
return 0 unless $ok;
$i++ while $i < 10;
```

### Destructuring

```strada
my ($a, $b, $c) = @array;
my (int $x, str $y) = @mixed;
my ($name, $city) = @user{"name", "city"};  # Hash slice
```

### Array/Hash Slices

```strada
my array @subset = @data[0, 2, 4];
my array @vals = @hash{"key1", "key2"};
my array @range = @data[0..5];

# Slice assignment (values pulled positionally from the RHS list; undef past its end)
@arr[0, 2] = ("X", "Z");
@arr[1..3] = (10, 20, 30);
@hash{"a", "c"} = (1, 3);
@{$aref}[0, 1] = ("p", "q");      # through a deref
@{$href}{"x", "y"} = (7, 8);
```

### File I/O

File handles are reference-counted `scalar` values, auto-closed on scope exit. See `docs/QUICK_REFERENCE.md` for full details.

```strada
my scalar $fh = core::open("file.txt", "r");  # Modes: "r","w","a","rb","<",">",">>"
my str $line = <$fh>;                          # Diamond operator (strips newline, undef at EOF)
say($fh, "output");                            # Print with newline to filehandle
core::close($fh);                              # Explicit close (optional — auto on scope exit)

my str $content = core::slurp("file.txt");     # Read entire file
core::spew("file.txt", $content);              # Write entire file
my str $output = core::qx("ls -la");           # Capture command output

# In-memory I/O, seek/tell/eof/flush, select(), pipe I/O — see docs/QUICK_REFERENCE.md
# core::autoflush($fh, 1)   — unbuffered writes on $fh (perl `$|=1` equivalent)
```

### `our` Variables and Global Registry

```strada
our int $count = 0;                    # Package-scoped global (backed by strada_global_set/get)
func modify() void { $count += 10; }  # Accessible from any function in package
```

Supports `local $var = expr;` for dynamic scoping. Low-level API: `core::global_set/get/exists/delete/keys()`. Works across `import_lib` boundaries.

### Constants and Enums

```strada
const int MAX_ITEMS = 100;       # Global → C #define
const str VERSION = "1.0.0";

enum Status { PENDING = 0, ACTIVE = 10, DONE = 20 }
my int $s = Status::ACTIVE;
```

### BEGIN/END Blocks

```strada
BEGIN { say("runs before main"); }
END { say("runs after main, LIFO order"); }
```

### Other Features

- **Map to hash**: `my hash %lookup = map { $_ => 1 } @fruits;`
- **`tie`/`untie`/`tied`**: Custom variable implementations dispatching FETCH/STORE/EXISTS/DELETE/FIRSTKEY/NEXTKEY/CLEAR. Zero overhead when untied. The kind of tie follows the variable's sigil (`tie($x, ...)` → TIESCALAR, `@` → TIEARRAY, `%` → TIEHASH). In a program that uses `tie` (`uses_tie`), `keys`/`values`/`each` go through the SV-level runtime entry points (`strada_hash_keys_sv` etc.), `%h = ()` calls CLEAR and keeps the tie (`strada_hash_clear_if_tied`), and a statement `$x = EXPR;` on a tied scalar calls STORE. `@a = LIST` / `%h = LIST` on a tied container call CLEAR then STORE per element/pair and keep the tie (`strada_array_assign_if_tied` / `strada_hash_assign_if_tied` via `emit_container_replace`; VM: `BUILTIN_TIE_ASSIGN`); `push`/`unshift` of a list make one PUSH/UNSHIFT call (`strada_av_push_list_sv`); negative indices are offset by FETCHSIZE; a void-context compound assignment on a tied scalar FETCHes once.
- **Private functions**: `private func helper(int $x) int { ... }` — `static` in C, not exported
- **Dynamic return type**: `func flexible() dynamic { ... }` with `core::wantarray()` / `core::wanthash()`
- **Package-qualified calls**: `::helper()` resolves to current package. Also `.::func()`, `__PACKAGE__::func()`. Plain `__PACKAGE__` is the package the code is written in, resolved at compile time.

### Semantics fixed in 2026-11 (each has a test in `t/bugfix_tests/`)

`t/t_bugfixes.sh` runs one small program per fixed bug; the first comment line
of each file states the expected output (`# EXPECT:`), a required failure
(`# EXPECT-STDERR:`) or a required compile error (`# COMPILE-ERROR:`). Add a
file there with every bug fix. Behaviours worth knowing when touching the
compiler:

- **`our` shadowing**: `our_vars` is keyed by name, so a parameter or `my`
  variable of the same name must blank the entry for its scope
  (`our_shadow_begin` / `our_shadow_restore`; `gen_block` and `gen_function`
  restore). Any new declaration form must call `our_shadow_begin`.
- **Bare `/re/` as a truth value** is `$_ =~ /re/`: the parser yields a bare
  regex as a string node flagged `is_regex` (what `split(/,/, …)` wants), and the
  AST constructors that take a condition route it through `ast_regex_truth`.
  `m/re/` is lexed where a regex may start.
- **List assignment** `($a, $b) = LIST;` becomes a `NODE_DESTRUCTURE` with
  `is_decl == 0` (`list_assign_as_destructure` in Parser.strada).
- **`local` in a bare or if/elsif/else block** is undone at the end of that
  block (`gen_block_local_scoped`); loops restore per iteration, the function
  exit restores the rest.
- **Method wrappers apply literal default parameters** (`wrapper_default_literal`):
  a dynamically dispatched call arrives with the argument missing.
- **Unknown builtin names** (`core::x`, `math::x`, `async::x`, `c::x`,
  `thread::x`, `utf8::x` that no handler claims) are a located compile error
  raised in `gen_user_call` (`unknown_builtin_name`), and `--check` now runs the
  code generator (output discarded) so it reports them too.
- **`&&` returns the deciding operand** (Perl): `1 && "v"` is `"v"`, `0 && x` is
  `0` -- compiled through `gen_short_circuit_or_op` with `!strada_to_bool`, the
  same path as `||`. It used to return 0/1.
- **`()` is an empty list**: the parser keeps it an empty `NODE_ANON_HASH` (so
  `my %h = ()` / `%h = ()` / `@a = ()` keep their dedicated paths) flagged
  `is_empty_list`; `ast_add_array_elem`/`ast_add_arg` drop it (`push(@a, ())`
  adds nothing, `(1, (), 2)` has 2 elements), as a value it is an empty array,
  Semantic turns `my $x = ()` into undef and `return ()` into undef / nothing /
  an empty hash by return type.
- **Mutating builtins autovivify `@{...}` targets** (`push`/`unshift`/`splice`):
  `push(@{$h{k}}, v)` creates the array, `push(@$u, v)` with `$u` undef stores
  a new array ref (`strada_autoviv_slot_array`), and a defined non-array target
  throws "Not an ARRAY reference" (`mutable_array_target_kind` /
  `gen_array_target` in CodeGenBuiltins). The static empty array/hash that
  failed dereferences return is replaced if anything ever got into it.
- **Filesystem paths containing a NUL byte are rejected** (`strada_path_buf`,
  `strada_path_pv`): every such call fails as if the file did not exist.
- **`core::spew` returns 1/0** (written fully / failed). `-e`/`file_exists` use
  stat (they used fopen: wrong for unreadable files, hung on FIFOs).
- **A method call on undef or a plain number throws** (catchable) instead of
  exiting the process.
- **Template**: names starting with `_`/`.` are private (TT's PRIVATE rule:
  not readable, callable or assignable from templates); `html` escapes `'`.
- **Compound assignment on an `int`/`num` variable with an overloaded operand**
  (`my int $n = 15; $n &= $obj;`) dispatches the overload, then coerces the
  result to the declared type (honoring `0+`), on every path: unboxed, boxed,
  and the VM (`vm_to_int_ov` / `vm_to_num_ov` in `OP_CAST_INT`/`OP_CAST_NUM`).
- **Tied containers**: `ref()`/`typeof()` of a tied scalar describe what `FETCH`
  returns; `clone()` copies tied arrays/hashes/scalars through
  `FETCHSIZE`/`FETCH`/`FIRSTKEY`/`NEXTKEY` into plain untied values; `splice`
  into a tied target reads a tied replacement array through `FETCH`. Tied
  `SPLICE` receives the replacement list flattened (`SPLICE($self, $off, $len,
  LIST...)`, as in Perl).
- **List flattening is decided statically** (`array_flatten_kind` in
  CodeGenExpr: 1 = `@var`/`@{...}`, 2 = owned list temp checked at run time
  with `strada_sv_is_array_or_aref`). It covers list literals, ranges, slices,
  `@a[@idx]`/`@h{@k}`, `push`/`unshift`/`join`/`sprintf`/`printf`/`pack`/
  `print`/`say` arguments (`emit_list_elem_append`), `reverse(LIST)`, `(LIST) x N`
  (only for an explicit comma list or `my @a = (x) x N`), and `map` block
  values (an arrayref value is kept as one element unless it is a list/pair).
  `qw(...)` and foreach lists are `is_list`.
- `scalar(X)` is the element count of an array or arrayref (Strada idiom),
  the key count of a hash, otherwise X (`strada_scalar_ctx`). `%h` in
  numeric context is its key count; `int($ref)` is the address (as `$ref+0`).
- List assignment: `($x) = @a` assigns the first element, element targets
  (`($h{a}, $a[1]) = ...`) work, `my $n = () = LIST` counts, and a
  non-lvalue target is a parse error.
- **Integer overflow promotes IV -> UV -> NV** (`+ - * ++ +=`, literals above
  INT64_MAX are UVs): `strada_int_add_ii`/`_sub_ii`/`_mul_ii` (header inline)
  and `strada_sv_add/sub/mul` with `strada_int_arith_slow` (exact via
  __int128, integer-looking strings stay exact). **`int`-declared storage is
  still int64 and wraps**: an int-typed `+ - *` assigned to an `int` variable
  goes through `emit_int_wrap_binop`; `/=`, `||=`, `&&=`, `//=` on an `int`
  variable truncate/coerce. num->int conversion saturates
  (`strada_num_to_i64_sat`); `int("1e3")` is 1000.
- Unary minus is `strada_negate` (Perl: ints stay exact, `-"foo"` is "-foo",
  `-"-foo"` is "+foo"); with an overloaded `-` and no `neg`, `-$obj` is
  `0 - $obj`. Numeric context of an object with only `""` overloaded numifies
  the string.
- **foreach** aliases array elements (the loop variable is written back each
  iteration and before `next`/`last`, `fe_writeback`), restores a
  pre-existing loop variable after the loop, and reads the live array length.
- Perl gaps implemented: magic string `++` ("az"++ is "ba"), string ranges
  ("a".."e", "x".."ab"), `ref(\$aref)` is "REF".
- `..` binds looser than `||`/`//` and tighter than `?:` (`parse_range` sits
  between `parse_ternary` and `parse_logical_or`).
- A bare `/re/` is a match against `$_` also in grep/map blocks, `my`
  initializers, `=` assignments and `return`.
- `$obj->name` without parens is a method call (it was the raw C `obj->name`);
  `LABEL: { ... }` is a once-loop (`last LABEL` works); `throw EXPR if COND;`;
  `Pkg::CONST`; enum values in hex/octal; `::f()`/`__PACKAGE__::f()` in
  package main; untyped `before`/`after` params; `async func ... void`.
- User functions named like any identifier the runtime/system headers declare
  are renamed in C (`c_reserved_idents` in CodeGen.strada, generated from
  `gcc -E` of strada_runtime.h + math.h).
- `Pkg::new(...)` on a package with no constructor builds a blessed hash
  (inlined when keys are literals, else `strada_generic_new`); an odd argument
  count (e.g. the inherited-ctor call `Kid::new("x")`) is a compile error.
- **References are always true** (a ref to an empty array/hash/object too,
  Perl). `@a`/`%h`/`@$r` in truth context (conditions, `!`, `&&`/`||`
  operands, `?:` conditions, grep blocks) are rewritten to `scalar(...)` by
  `ast_regex_truth`; value contexts (`return`, `=`, `my`, map blocks) use
  `ast_regex_value` (bare `/re/` only) -- never the truth form there, or
  `return @a` becomes a count.
- **Copies of weak refs are strong** (Perl): in a program that calls
  `weaken`, Semantic (`sem_strong_copy_walk`) wraps values copied out of
  variables/elements by `=`, `my` and push/unshift in `__strong_copy`
  (`strada_strong_copy_take`). `clone()` of a dead weak ref is undef;
  `weaken($h{"a\0b"})` is binary-safe (`strada_weaken_hv_entry_sv`).
- **Exception safety of builtin operands**: an owned operand must be on the
  cleanup stack while later operands are evaluated -- use `emit_arg_hold` /
  `emit_arg_release` (CodeGenBuiltins). `join` caps per-element guards at
  4096 (the pending-cleanup stack holds 16384). Hash insert/delete churn
  rehashes in place instead of doubling the index.
- **`?:` as the value of an array (2026-11-26)**: `my @a = C ? X : Y`, `our @a = ...` and `@a = ...` / `@{$r} = ...` take each branch as a list of its own. The code generator used to take the whole `?:` for one value, so `my @a = $t ? @m : ()` was a one-element array whichever branch ran. Semantic `sem_tern_as_lists` rewrites every branch into a list literal (`()` an empty one, a list or a bare `[...]` itself, anything else a one-item list; nested `?:` too) and flags the node `list_tern`; `is_scalar_expr` is 0 for it and the `my`/assignment paths take its value as a new array. Test: `t/bugfix_tests/array_ternary_list_branches.strada`.
- **`?:` as an item of a list flattens the chosen branch (2026-11-26, Perl)**: `(0, $t ? @a : @b)`, `push(@x, $t ? @a : ())`, `join`/`sprintf`/`say`/`print` arguments, `[...]`, map/grep/sort input, slices, `reverse`, variadic calls, `foreach ($t ? "s" : @m)`. It was one value (a nested array) in both backends. Compiled: `array_flatten_kind` returns 2 for a `?:` with a branch that is certainly a list (`tern_branch_is_list`: `@`/`%` by sigil, list literal, `()`, range/slice, map/grep/sort, split/keys/values/reverse, a call declared `array`; NOT the run-time-checked builtin class, so `say($ok ? core::getenv("X") : "none")` stays a plain `?:`), and rewrites it with `sem_tern_as_lists` the first time it is asked; Semantic does the same for every `?:` foreach list. VM: `vm_array_flatten_kind` sets `list_tern` on the node and `compile_expr` then makes each branch a new array (`compile_tern_list_branch`); `compile_list_src` asks first, because some callers ask only after compiling. A scalar branch is one item even when it holds an array reference. The VM's `say`/`print` with several arguments now print an array argument's elements (`compile_say_arg`; it printed `ARRAY(0x..)`, also for a plain `@a`). Test: `t/bugfix_tests/ternary_in_list_flattens.strada`.
- **Perl list/scalar rules, parser level (2026-11-26)**: these are rewrites in `compiler/AST.strada` / `Parser.strada`, so both backends get them from the shared front end.
  - `ast_scalar_ctx_value` (scalar `my`/`our` initializers; `=` with a `$var` or element target): a list literal is Perl's comma operator (`ast_scalar_list_value`: last item; earlier items with effects are kept in a `do { ...; last }`), a hash is its key count (`my $n = %h` kept the hash), `$x // ()` / `$x || ()` have undef for the `()` side, and a `?:` applies the context to its branches (`ast_tern_scalar`).
  - `ast_tern_scalar` also runs on operands of arithmetic/comparison/concatenation (`ast_new_binary_op`) and on conditions (`ast_regex_truth`): array/hash branches, map/grep and keys/values/split are counts, `()` is undef, a slice its last element. A call returning an array is left alone (`my $v = $t ? two() : 0` still yields the array, like `my $v = two()`).
  - `return C ? X : ()` from a non-array function: the `()` branch is undef; in an `int`/`num` function array branches are counts (Semantic `sem_tern_empty_undef`; VM `compile_empty_list_as`). `return $t ? @a : @b` from a `scalar` function still returns the array, as `return @a` does.
  - `foreach (C ? @a : @b)` with array branches only becomes `foreach (@{ C ? \@a : \@b })` (`ast_tern_to_refs` in `ast_new_foreach_stmt`), so the loop variable aliases the chosen array's elements.
  - `{ ITEM, ... }` with an item that is not `key => value` (`%base`, `$t ? (k => 1) : ()`, `f()`, `map {...} @a`) is `do { my hash %__ahlN = (LIST); \%__ahlN; }` (`parser_anon_hash_has_list_item`). Such literals were parse errors.
  - Tests: `t/bugfix_tests/ternary_scalar_context.strada`, `hash_literal_list_items.strada`.
- **`A // ()` / `A || ()` in a list (2026-11-26)**: A as one item, or nothing. The node is flagged `list_or_empty` (Semantic `sem_tern_as_lists` for array initializers/assignments, `array_flatten_kind` for list items; VM `vm_array_flatten_kind`) and compiles to a new 0- or 1-element array (`gen_expression` before `gen_binop_node`; VM hidden local `__oe_tmp`). Test: `t/bugfix_tests/or_empty_list.strada`.
- **`my @a = SCALAR` is one element (2026-11-26)**: `is_scalar_expr` now includes `$r->[i]` / `$r->{k}` (the element was taken for the array itself: no elements for a plain value). The VM's `compile_array_init_expr` pushes one element for `$s`, `$a[i]`, `$h{k}`, `$r->[i]`, `$r->{k}`, `$$r` and a non-list `?:` (it copied the elements of a referenced array). Use `@{...}` to copy. Test: `t/bugfix_tests/array_init_from_scalar_is_one_element.strada`.
- **A successful `s///` without groups leaves `$1..` undef (2026-11-26, Perl)**: both backends kept the previous match's groups (`pm_keep_groups_set_amp`, removed; VM `vm_subst_set_amp`). The earlier note that Perl keeps them was wrong: the test had `$1` restored by Perl's block scoping. Test: `t/bugfix_tests/subst_without_groups_clears_captures.strada`.
- **A `dynamic` function as a list item is called in list context (2026-11-26)** and flattens when it returns an array: `array_flatten_kind` sets `want_list` on the call node and returns 2 (`gen_user_call` reads it into the call context; VM `vm_array_flatten_kind` / `compile_expr`). `(0, f())` called `f` in scalar context on both backends. Test: `t/bugfix_tests/dynamic_call_in_list.strada`.
- **Method arguments are spread into list-taking methods (2026-11-26)**: `$obj->m(@a)`, `$obj->$name(@a)`, `Pkg->m(@a)` and `SUPER::m($self, @a)` spread an array, hash, list literal, range/slice, map/grep/sort, list `?:` or `array`-function call into a method that is variadic or uses the `@_` form, as a function call does (Perl). It used to arrive as one argument. A method with an `array @p` or scalar parameter still gets it whole. The caller cannot know the callee, so it only marks the arguments: `method_pack_open` / `method_spread_mask` (CodeGenExpr.strada) emit `strada_pack_args_spread(MASK, N, ...)`, which sets `STRADA_SVf_SPREAD_ARGS` on the pack and keeps the mask (a tagged int, at most 60 arguments) after the last element, outside `size`; SUPER calls use `strada_args_mark_spread`. Such a call is emitted through `strada_method_call_spread` / `strada_super_call_spread` (no call-site cache), which look the method up, spread the pack (`strada_args_spread`) when its wrapper was recorded as list-taking (`strada_method_mark_list(__wrap_F)`, emitted next to `strada_method_register` for variadic and `@_`-form methods; an unresolved name falls back to AUTOLOAD's wrapper), clear the mark otherwise, and then call the ordinary dispatch. A call without a list argument is emitted exactly as before, and no wrapper changed: an earlier version tested the flag inside each list-taking wrapper and cost 9% on a loop of `@_`-method calls, where this costs nothing (414,320,278 vs 414,320,562 instructions on that loop, the difference being the init-time marks). An array variable arrives as a REF to its container, which `strada_args_spread` looks through; a tied or blessed container is passed whole. VM: `BUILTIN_METHOD_ARGS_FLAT` (obj, args, name, mask[, SUPER package]) resolves the method (falling back to AUTOLOAD) and spreads when its chunk `has_variadic`, then `OP_METHOD_CALL_SPREAD` / `OP_SUPER_CALL` run as before; a dynamic name uses `BUILTIN_DYN_SPREAD_MASK` (sets `VM.dyn_spread_mask`, consumed by the next `OP_DYN_METHOD_CALL`). A call with an explicit `...spread` keeps the old path. Test: `t/bugfix_tests/method_args_flatten.strada`.
- **(Superseded the same day by "What a call yields follows Perl" below: any function, and the last item of a comma list.)** **A call to an `array` function where one value is wanted is its count (2026-11-26)**: `my $n = f()`, `our $n = f()`, `$v = f()`, `$h{k} = f()`, `$a[i] = f()`, `$r->{k} = f()` (Semantic `sem_call_returns_array`, wrapped in `scalar(...)`; VM `vm_call_returns_array` at the declaration and assignment cases, including `compile_void_expr`). It stored the array. Only functions DECLARED `array` are affected: an untyped function that does `return @a` still returns the array (most Strada code depends on that). To keep the list, write `my array @t = f(); my scalar $r = \@t;` (the compiler's `lex_tokenize*` callers were the only in-repo sites, 11 of them) or `[f()]`. Test: `t/bugfix_tests/array_call_in_scalar_is_count.strada`.
- **What a call yields follows Perl (2026-11-26, replaces the same day's name-based method rule)**: it depends on the form of the `return` that ran and on the caller's context, never on the declared type or on how the value was built. Applies to functions, methods, closures and code references alike.
  - **The rule.** `return @x;` / `return @{$r};` / `return map ...;` / ranges, slices, `keys`/`values`/`split`/`sort`/`reverse` give the elements to a list and the count to a scalar. `return (a, b, c);` gives the elements, and its last item to a scalar (`return (a, @b);`: `scalar(@b)`). `return %h;` gives the pairs. `return [..];` / `return \@x;` / `return $ref;` / `return $h{k};` are ONE value everywhere: `my @a = f()` is one element, `(0, f(), 9)` three. `return;` / `return ();` is the empty list (undef to a scalar); `return undef;` is one item. `return f();` passes f's result on in the caller's own context. `return C ? A : B;` with a list branch: the branch that runs.
  - **List contexts**: items of a list literal, `push`/`unshift`/`join`/`sprintf`/`say`/`print`, `[...]`, `{ ... }`, `my @a =` / `@a =` / `our @a =` / `@{$r} =`, `my ($x, $y) =`, `my %h =`, `foreach`, `map`/`grep`/`sort`/`reverse` input, arguments of any user function, method or closure. Everything else is scalar.
  - **Classification, once, in the parser**: `ast_return_form` (compiler/AST.strada) gives each `return` a form (1 list, 2 comma list, 3 hash, 4 call, 5 unsplit `?:`, 6 one value that may hold a container, 7 one value that cannot, 8 nothing) and `parser_make_return` stamps `ret_form` on the node; in a function whose return type is scalar (the default) or dynamic it also turns `return C ? A : B;` with a list branch into `if (C) { return A; } else { return B; }`. Both backends read the stamp.
  - **Compiled: the value says what it is.** `return_norm_call` (CodeGenStmt.strada, applied to the owned `__retval` in the return statement) by `ret_norm_kind` (1 scalar/dynamic, 2 `array`, 3 `hash`): a list form goes through `strada_ret_list` (a reference to an unblessed array or hash is unwrapped to the bare ARRAY/HASH, without copying and without touching the cycle collector when it was the only reference; a comma list sets `STRADA_SVf_LIST_LAST`; `(a, @b)` uses `strada_ret_list_tail`, which keeps `scalar(@b)` as a tagged integer in the slot after the last element, `STRADA_SVf_LIST_TAIL`); a one-value form goes through `strada_ret_scalar` (header inline; a bare unblessed container, e.g. an array a `__C__` block made in a scalar, is put behind a reference); `return;` is `strada_empty_ret()`, an immortal value of type UNDEF recognized by address where a list is built. A function declared `array` uses `strada_ret_array` for every return (a reference to an array is still its list: that is what the declaration says).
  - **Compiled: the caller reads by context.** `cg_ucall_kind` (0 not a user call or cannot be a list: builtins by the absence of `sem_fn_key`, functions declared int/num/str/void, `isa`/`can`; 1 methods, closure calls, functions declared scalar/dynamic/hash; 2 functions declared `array`; 3 a scalar-typed user function whose every `return` is one value, `ret_never_list`, stamped by `parse_function` and carried in the function info and `VMChunk.ret_never_list`: its callers emit no wrapper or check at all). The node's `uc_ctx` is set by the consumer before it is generated: 1 a list item (`array_flatten_kind`; `strada_ucall_item` passes a reference or plain value through untouched, no temporary one-item array, and the appending code tests it with `strada_ucall_is_list` instead of `strada_sv_is_array_or_aref`: `flat_pred_name`), 2 the consumer reads the raw result (arguments, `return f()`, a statement, foreach via `strada_ucall_foreach`), 3 an array target (`strada_ucall_array`: a fresh list is taken, a shared one copied, a value is one element), 4 a hash target (`strada_ucall_hash`); unset means one value is wanted and the hook at the top of `gen_expression` wraps the call in `strada_ucall_scalar` (count, or last item). `ucall_mark_list_source` marks list assignments; the same hook marks `map`/`grep`/`sort` input and `sort(...)`/`reverse(...)` arguments, and the arguments of every user call. `scalar(f())` reads f in scalar context. In a program where a function outside package main uses `wantarray` (`ctx_methods`), method and closure calls set the call context around the call.
  - **Arguments.** A call as an argument of a user call is made in list context and passed as it came back: a variadic function flattens it; a method or closure that takes a list gets it spread (`method_cand_mask` + `strada_pack_args_cand`, which looks at the values; `strada_method_call_cs_sp` keeps the call-site cache when nothing turned out to be a list; closures: `strada_closure_call_lists`, also for `$f->(@a)`, which used to pass the array whole); a fixed parameter receives it whole (kept: Perl would flatten it into `@_`).
  - **VM: the callee decides by its frame's call context.** A list-form return compiles to `BUILTIN_RET_LIST(v, kind[, tail])`: a scalar caller gets the count / last item / undef; a list caller gets the list, noted in `VM.list_ret` (an array `return $ref` hands back looks the same). A call in a list position is compiled with `OP_SET_CALL_CTX 1` (`uc_ctx`/`uc_list`/`uc_arg` on the node, hook at the top of `compile_expr`; `uc_pass` = 255, inherit, for `return f()`) and its result goes through `BUILTIN_UCALL_ITEM` (list item; the peephole in `vm_chunk_emit` fuses `UCALL_ITEM` + `OP_ARRAY_EXTEND` into `BUILTIN_UCALL_APPEND`, which pushes a single value without a temporary array), `BUILTIN_UCALL_ARRAY` (`compile_ucall_as_list`: array initializers, foreach, destructuring, map/grep/sort input), `BUILTIN_UCALL_ARG` (an argument of a function) or `BUILTIN_UCALL_IS` (an argument of a method or closure: joins the spread mask; `BUILTIN_CLOSURE_ARGS_FLAT`). One-value returns emit nothing. Functions declared `array` / `hash` use `BUILTIN_RET_LIST` for every return. `vm_ucall_kind` mirrors `cg_ucall_kind`; a name that resolved to a function but compiled as a builtin is detected by `ucall_end`. Tied `SPLICE` is called in list context.
  - **Superseded 2026-12-12** for arguments: see "Perl argument passing" under Variadic Functions and Spread (every call flattens its arguments; `array @p` / `hash %p` are slurpy).
  - **Kept, on purpose**: (the first item is no longer true, see the line above) a fixed parameter (`scalar $x`, `array @a`) receives a list argument whole; a function declared `array` that returns a reference still returns that array's list; `my %h = f()` accepts a hash reference; a bare hash from `return %h` read as a scalar is its count since 2026-12-27, but stays the hash when the function is declared `hash`; falling off the end of a function returns undef (one item in a list), not the value of the last statement; `return (a, f())` read as a scalar gives the last element, not f in scalar context.
  - **Cost** (instruction counts against e718a46, the commit before this work): about 5 instructions per dynamic call in scalar context (the callee's and the caller's type checks); functions declared int/num/str, never-list functions and their callers are unchanged; bench_closures +2.6%, bench_oop +1.5%, every other benchmark within 0.3%. As first pushed (b942d9b) a call returning a reference into a list built a temporary one-item array: bench_binary_trees +131% compiled and 4x in the VM, fixed the same day. VM: a loop of nothing but `[ $o->m(), $o->m() ]` is about 1.35x slower than before. Run the benchmarks against a baseline worktree before pushing a change to call or return paths.
  - **Old objects**: the entry points the 70b665c..ae9f7ba compilers emitted (`strada_method_call_lst`, `strada_ret_list_arm`, ...) remain as plain-call stubs. An object built by an older compiler returns un-normalized values: its `return @x` arrives as a reference and is read as one value by a new caller. Rebuild libraries.
  - Tests: `t/return_rules_test/run.sh` (778 cases generated with their Perl twins; expected output is Perl 5.38's; compiled, VM, VM without JIT), `t/bugfix_tests/method_call_in_list_flattens.strada`, `method_call_scalar_and_args.strada`, `array_call_in_scalar_is_count.strada`, `list_result_is_copied.strada`, `examples/test_array_from_scalar_call.strada`.
- **List slices (2026-11-26)**: `(LIST)[i, j]` and `(f())[0]` are `@{[LIST]}[i, j]` (parser, the `[` postfix branch). More than one index was a parse error. Test: `t/bugfix_tests/list_slice.strada`.
- **A C `return` inside a `__C__` block restores the cleanup stack (2026-11-26)**: it skipped the function's epilogue, leaving variable slots on the pending-cleanup stack that pointed into the dead C frame; a later throw released through them (a crash at `-O0`). The parser notes a function whose block contains `return` (`c_block_returns`); `gen_function` records `int __fn_cmark = strada_cleanup_mark();` and the block is emitted between `#define return for (strada_cblock_leave(__fn_cmark, KIND);;) return` and `#undef return` (restore the depth without releasing, drop the call frame). The locals' values are not released (the block may be returning one). Closures are covered too. Test: `t/bugfix_tests/cblock_return_restores_cleanup.strada`.
- **`--check-cleanup` and coroutines (2026-11-26)**: the check's entry mark moved from a per-thread array (`strada_cs_marks`) into `StradaStackFrame.cs_mark` (what was padding), so a coroutine switch swaps it with the frames. Host and coroutine frames at the same depth used to overwrite each other's marks: the four long-standing `STRADA_CHECK_CLEANUP=1` failures (Cycle 5, Cycle 8, Cycle 15, phase4) were three instances of that false report and one real C-`return` (above). Test: `t/bugfix_tests/cleanup_check_across_coroutines.strada`.
- **One plain value returned from an `array` function is a one-item list (2026-11-26)**: `return ("a");` / `return "a";` / `return $x + 1;` (the parentheses are gone by then). It returned the bare value: `my $n = one()` counted 0 and `use strict "types"` reported "returning a str value". `ast_is_plain_value` (AST.strada: a literal, or arithmetic / concatenation) decides, in Semantic's return handling and VM `vm_is_plain_value_node`. `if (f())` with `return 0;` in an `array` function is now true (one item), where it used to be false; no such function exists in the repo or the outside projects. Test: `t/bugfix_tests/array_func_returns_one_value.strada`.
- **`extern func NAME` with a name the C library or runtime declares is a compile error (2026-11-26)**, with or without a body (`parse_extern_function`; `c_ident_reserved` moved to AST.strada so the VM front end has it). It reached gcc as "conflicting types for 'strlen'", and the form with a body ran in the VM. A declaration whose C prototype happened to match exactly (`extern func getpid() int;`) used to compile and is an error too: use a `__C__` block or the `core::` builtin. Test: `t/bugfix_tests/extern_reserved_name.strada`.
- **`@{core::argv()} = LIST` replaces `@ARGV` (2026-11-26)**: `strada_deref_assign_container` took only references, and `core::argv()` (or a scalar copy of it) is the array itself, so compiled code changed nothing. VM: `@ARGV = LIST` was "undeclared variable". Test: `t/bugfix_tests/argv_replace_in_place.strada`.
- **Runtime fixes from Perla's reports (2026-11-27)**:
  - `pack`/`unpack` `W` is `U` (a character is a code point; it was silently ignored). `unpack("%NB*", ...)` / `%Nb` is the number of 1 bits (it summed the bit strings as integers). `w` packs unsigned integers of any size (`ber_from_decimal`: a digit string is taken exactly, anything else through its number), throws "Cannot compress negative numbers in pack", and `unpack` throws "Unterminated compressed integer in unpack" and returns values above 2^64 as decimal strings (`ber_to_decimal`); it used to clamp to int64 and return doubles. `a`/`A`/`Z` never set the UTF-8 flag on the result (pack makes bytes), so Perl's "`a0` with a UTF-8 argument upgrades the result" does not apply. Test: `t/bugfix_tests/pack_w_checksum_ber.strada`.
  - A tied hash's FETCH/STORE/EXISTS/DELETE and NEXTKEY receive the key value the caller wrote (`tied_key_arg`; a reference stays a reference, undef stays undef, a number a number), as in Perl and as the VM already did. The `_sv` entry points used to stringify it. Test: `t/bugfix_tests/tied_hash_key_passed_whole.strada`.
  - A blessed STR value (C code and Perla make them, e.g. `qr//` objects; Strada code blesses references) runs DESTROY: `strada_free_value` and `cc_sv_may_have_destroy` accept `STRADA_STR`. Test: `t/bugfix_tests/blessed_string_destroy.strada`.
  - `StradaStackArgs1` (header helper for a one-element argument array on the C stack; the Strada compiler does not emit it) has `elems` directly after `av`, so `array_elems_inline` sees a buffer it must not `realloc`/`free`: growing `@_` moves the elements to the heap. Callers end with `strada_stack_args1_done(&sa)`, which frees a grown buffer. Test: `t/bugfix_tests/stack_args1_grows.strada`.
  - `strada_runtime.h` under tcc with `-DHAVE_PCRE2` defines `PCRE2_SIZE` (it is a macro in pcre2.h, which that mode does not include). Checked in `t/tcc_shared_test/run.sh`.
- `$_` in a module without `main()` is a weak C definition (it was undeclared).
- (Superseded 2026-12-26: a tied scalar argument is read once on entry; assigning
  the parameter does not STORE. See "Thirteenth pass", fourth commit.)
- **Strings (M2g)**: `split(" ", S, LIMIT)` with a nonzero LIMIT keeps a
  trailing empty field and awk mode splits on Unicode spaces; split of `""` is
  always `()`; the VM rewrites `/ /`, `/^/` and regex flags exactly like the
  compiled side (`compile_split_pattern`). `tr///` lists process escapes
  (`\t \n \- \\ \xHH \x{..}` octal) and the first mapping of a repeated
  character wins (`tr_decode_and_expand_set_ex`). Byte-mode `\x{NNNN}` expands
  to a grouped UTF-8 sequence so quantifiers apply to the character;
  `\p{^Name}` negates; patterns go through `strada_pcre2_compile_perl` on both
  backends. `\L\u`/`\U\l` in replacements behave as in Perl via a patch to
  the vendored `pcre2_substitute.c` (a system PCRE2 keeps its own behaviour).
  `substr` follows Perl's range rule (`strada_substr_span`: undef when the range
  is left of the string or starts past it; 4-arg/lvalue substr outside the
  string dies); lvalue substr is binary-safe (`strada_substr_assign_sv`) and
  the VM supports lvalue and 4-arg substr (`BUILTIN_SUBSTR_REPL`).
  `index($s, "", POS)` clamps POS to the length. `chomp`/`chop` are binary-safe
  (`strada_chomp_sv`/`strada_chop_sv`); chomp removes one trailing `\n` or
  `\r\n` (Strada keeps CRLF stripping) but never a lone `\r`; chop of a byte
  string removes one byte. sprintf `%hhd`/`%hd` truncate; the VM formats plain
  scalar arguments with the runtime's sprintf. `uc("ß")` is "SS",
  `ucfirst("ß")` "Ss", `lc("İ")` "i\x{307}", `uc("ς")` "Σ", `uc("ı")` "I".
  NFC/NFKC use the UAX #15 composition loop. `sb::to_string`, `quotemeta` and
  literal `s///` keep or gain the UTF-8 flag.
- **Builtins (M2h)**: pack/unpack support `j J F`, `@`, `<`/`>` on `f d`, the `!`
  modifier (`x!N`, `X!N`, signed `n! v! N! V!`), `%N` checksums, and `A`
  strips all trailing whitespace; `pack("u")` has no extra trailer line.
  `vec` reads numbers through their string form. `core::file_ext` looks at
  the last path component only; glob brace expansion is left-to-right and
  `{x}` expands. `setrlimit` takes a hashref. Method resolution / `isa` walk
  any inheritance depth or width (`oop_walk_ancestors`, cached `oop_mro`;
  VM `VM_INHERIT_MAX_DEPTH` 4096). Bare `hex()`/`oct()` are builtins unless a
  user function of that name exists (`strada_oct`: 0x/0b/0o). Array copies and
  `[@a]` turn holes into undef. `keys`/`each` return a byte-string key without
  the UTF-8 flag (`StradaHashEntry.key_bytes`, VM `VMHashEntry.key_bytes`).
  `dumper` prints numbers like stringification. `core::socket_send` flushes
  earlier `print`s to the socket first; VM `print`/`say` reach runtime
  sockets. `async::timeout` no longer finishes the future (a later `await`
  gets the result); `async::is_cancelled` is true once cancel was requested;
  at exit, unstarted pool tasks are cancelled and running ones get
  the exit wait (default 1000 ms; build option `--exit-task-wait-ms N`) before the process exits anyway
  (status kept, glibc `on_exit`). END blocks: program first, then import_lib
  libraries (`strada_register_end_block`). Export metadata carries parameter
  defaults (field 7: literals, or `f<fn>` naming a generated
  `<func>__dflt<N>` function for expression defaults) and `ownctor:` lines;
  `Pkg::new` devirtualizes only for constructors that bless into their own
  class (`fn_ctor_own_class`).
- **Lists (M4)**: `k => v` added to any list is two elements
  (`ast_add_array_elem` splices `is_pair` nodes, like `ast_add_arg`), so
  `(a => 1, b => 2)` / `[a => 1]` are flat; `%h` / `%$r` in a list literal,
  `push`, `join`, `printf`, a variadic call or a map/grep input contribute
  their key/value pairs (`hash_list_arg` + `emit_hash_pairs_append`; VM:
  `compile_list_src` -> `BUILTIN_HASH_FLAT`); `map {...} ("x")` iterates
  once (`ast_hash_list_input` wraps a parenthesized single item); a hash in
  string/numeric context is its key count. `Math::BigInt::div` floors (bdiv).
- **Closure calls (M4)**: arguments are evaluated before the callee (Perl), so
  `$f->(($f = sub {...}) ? 1 : 1)` calls the new code; calling a non-code
  value dies catchably: "Can't use an undefined value as a subroutine
  reference" (undef) / "Not a CODE reference" (`strada_not_code_call`; VM
  `L_do_op_call_closure`). It used to return undef silently.
- **Cannoli report fixes (2026-11-17)**: the inline call-entry paths
  (`strada_stack_push_il`/`strada_depth_push_il`) and `strada_epoll_wait` are
  signal dispatch points (handlers used to never run under Async::Loop);
  calls in a file without `main()` to functions only the host defines get
  `extern StradaValue* Pkg_f();` (Semantic `host_extern`, emitted by the
  auto-extern path) -- `--shared` plugins calling host functions crashed;
  `ssl::server(..., $backlog)` / `ssl::server_host($host, ...)`;
  `Async::Task::send(..., $timeout_ms)` waits with poll(2) outside a task;
  `core::initgroups`, `core::setgroups`, `core::unix_server`/`unix_client`;
  `core::setsockopt` passes a non-numeric value as raw bytes (packed structs).
- **Perl forms the parser now takes**: named unary operators without
  parentheses before a variable, `\` or literal (`delete $h{k}`, `exists`,
  `defined`, `keys %h`, `values`, `each`, `scalar @a`, `shift @a`, `ref`,
  `lc`/`uc`, `length`, ... -- `parser_is_named_unary`), parsed at Perl's
  named-unary precedence (`parse_shift`: `keys %h > 2` is keys(%h) > 2); the
  lexer reads `%` after `keys`/`values`/`each`/`delete`/`exists`/`scalar`/
  `defined` as a sigil unless the word is itself a variable name (`$keys % 4`).
  `while (my ($k, $v) = LIST)` loops while the list is non-empty (desugared to
  a hidden `@__wlN`); `EXPR for LIST;` / `EXPR foreach LIST;` is
  `foreach (LIST) { EXPR; }` (2026-11-19); `my [TYPE] $x` may appear anywhere
  in an if/unless/elsif/while/until condition (`while (defined(my $l =
  <$fh>))`): `parse_cond_expr` turns on `cond_decl_on`, parse_primary
  records the declaration and yields the variable, and `wrap_cond_decls`
  puts the statement in a block that declares it first (statement scope).
  Elsewhere `my` in an expression is still a parse error; a parenthesized group of pairs in a hash literal joins
  the hash (`parse_anon_hash_entry`), while `(EXPR) => v` stays a computed key.
- **Audit 20 final batch (2026-11-18)**: `func { ... }` / `fn { ... }` (no
  parameter list) take their arguments in `@_` and `func ($a, ...@rest)` is
  variadic (`parse_anon_param`, `parse_anon_func_args`,
  `strada_closure_set_variadic`); `my %t; my @t; my $t;` in one scope are
  three variables (Semantic keeps the later ones under `@:t` with C name
  `t__sga` etc.); `$#a` / `$#{$r}` / `$#$r` (lexer token `DOLLAR_HASH`,
  parsed as `scalar(@a) - 1`); a `num` function returning a parameter coerces
  it; typed `has int`/`has num` attributes are converted by the constructor
  and setter (`parser_attr_coerce`; `inline_ctor_needs_coerce` keeps such
  calls off the inline-constructor path); `Pkg::CONST` reads that package's
  constant (const decls carry `package`, the variable node `const_pkg`);
  callers set the call context for any function that calls
  `wantarray`/`wanthash` (`uses_wantarray`), not only `dynamic` ones;
  `foreach (f())` with a plain scalar result iterates once
  (`strada_foreach_list_take`; undef stays the empty list); bare `abs()` is
  `math::abs` unless a user `abs` is visible, and abs of an object with only
  `-` overloaded decides the sign with its `<`/`<=>` overload; the
  unblessed-method error reads "on unblessed reference" (Perl).
  `lib/DBI.strada` includes the generated `lib/strada_config.inc` (configured
  drivers as `#define`s), so `use DBI;` compiled from source has the drivers.
- **Loose ends closed (2026-11-18)**: a typed scalar declared without a
  value holds its type's empty value (`my int $x;` 0, `my num` 0, `my str`
  "") in both backends, and so does `our` (set only while the global is
  undef, so another `our` of the same variable keeps its value); `$u->{k} = v` / `$u->[i] = v` on an undef scalar
  autovivify it (`strada_autoviv_slot_ref` from `gen_assign_container`; VM
  `compile_viv_container` root case); `$h{k} = @a` stores the count;
  `stacktrace_str()` returns the tracked Strada frames. VM: `our @x` / `our %x`
  register as "@x" / "Pkg::@x" (`resolve_global_var_key_sig`; a bare-name
  lookup falls back to them) so they never collide with `our $x`; lib/Eval
  keys session variables the same way (`eval_vm_gkey`) and Strada::JIT keys
  them by sigil + name (`jit_vk*`); calling an `extern "C"` function in the
  VM throws a clear error (it returned undef); `strada_call_named_guarded` in
  the VM calls the VM's own function (`BUILTIN_CALL_NAMED_GUARDED`) -- through
  the runtime bridge it called the interpreter binary's compiled copy with a
  copied argument, so lib/Eval's parser looped forever under strada-interp.
- **`reverse` follows context (2026-11-18)**: Semantic `sem_rev_scalar` (VM:
  `vm_rev_scalar` in `vm_sc_pass`) marks `reverse(...)` calls in scalar
  context (`scalar_ctx`: scalar `my`/`our`/assignment/element targets,
  operands of binary/unary ops and `?:` conditions, `length`/`lc`/`uc`/
  `substr`/`index`/`scalar`/... arguments, `return` in a scalar-typed
  function): the arguments joined and the string reversed
  (`strada_reverse_scalar`, VM `BUILTIN_REV_JOINSTR`). Elsewhere it reverses
  the list; a single argument that is not an array/array ref is a
  one-element list (`strada_reverse_list1`, VM `BUILTIN_REV_LISTIFY`).
  The VM's `say(@a)` / `say(LIST-call)` print the elements (they printed the
  array ref).
- **`$_` is Perl's global topic (2026-11)**: one `$_` per OS thread and per
  green task, owned by the runtime (`strada_topic_tls`; generated C has
  `#define _ STRADA_TOPIC`, which is the TLS variable under gcc and
  `(*strada_topic_slot())` under tcc, which has no TLS). Coroutine switches
  swap it (`StradaCoro.topic_saved/host_topic`); a finished task's `$_` is
  dropped. `foreach (LIST)` / `foreach $_ (...)` assign the global per
  iteration (Semantic drops the loop's `var_decl` `_` so the existing-variable
  path runs) and save it with `strada_local_save_slot(&_)` on the local()
  stack, so last/next/return/throw restore it (`stmt_has_local` counts such
  loops). `map`/`grep` blocks that can call out (`stmt_has_call`) publish the
  element the same way per iteration; blocks without calls keep the C local
  (nothing else can see `$_`). `local $_` is a slot save of `_` (it used to
  localize the unread registry entry `main::_`). `_` is never a closure
  capture (`scalar_var_c_ref`). The implicit `@_` of a no-parens function is
  C-named `__args_` (as `_` it hid `$_`). VM: `main::_` lives in a per-VM
  hash (`vm_gh_for`, `VM.topic_globals`; each thread/task runs its own VM);
  foreach over `$_` and calling map/grep blocks use OP_SAVE_GLOBAL + the
  local-restore list; `$_` never falls back to a local `@_`.
- **Perl scalar context for list operators (2026-11)**: `keys`/`values`/`split`
  assigned to a scalar give their count -- `my`, `our`, file-scope
  declarations, `$x = ...` and element targets (`$h{n} = keys(%h)`)
  (`sem_is_count_in_scalar_call`, `sem_scalar_decl_count`; VM
  `vm_sc_is_count_call` in `vm_sc_pass`). `our $n = @a` / file-scope
  `my $n = @a` / `= map/grep` count too. To keep the list in a scalar write
  `my $ks = [keys(%h)]` (compiler/*.strada uses `my array @ks_klist =
  keys(...); my scalar $ks = \@ks_klist;`, which the frozen bootstrap also
  compiles). `[LIST]` with a flattening element is a reference (it was the
  bare array, so `is_ref` said 0). `reftype` looks one level only: a
  reference to a scalar holding a reference is "REF" (it looked through to
  "ARRAY"), so `is_refto(\$aref, "ARRAY")` is false. `refto($var)` is
  `\$var` (Semantic rewrite): writing through it changes `$var` (compiled
  code referred to a copy).
- `foreach ("a")` iterates once; `chomp;` / `$u = uc;` act on `$_`;
  `use Mod qw(a b);` parses; `tr///r` returns a copy; `"\x{E9}"` is one
  character; `core::fread($fh, $n)` / `core::fwrite($fh, $data, $n)` /
  `is_refto($v, "KIND")` honour their extra argument.
- **Examples parity (2026-11-18)**: `t/examples_parity.sh` compiles and runs
  every `examples/*.strada` and runs it through the VM; output and exit
  status must match. `t/examples_parity_skip.txt` lists the examples that
  cannot be compared, each with its reason (libraries, servers, network,
  refcount()/DESTROY timing, compiled-only `int_ptr`). `--jit-both` compiles
  each example once and compares it with the VM with the JIT off and on
  (counts are per run). Examples compile in parallel (`PARITY_JOBS`, default
  nproc) and run one at a time, since many use fixed `/tmp` paths. Fixes it drove:
  - `my $n = @{$r}` / `$n = @$r` (scalar variable target) is the count; the
    compiled backend aliased the array. Element targets (`$h{k} = @a`,
    `$h{k} = @{$r}`) still store the array in both backends.
  - `my @a = deref_array($r)` / `@a = ...` and the `deref_hash` forms copy
    like `@{$r}` / `%{$r}` (Semantic rewrites them; they aliased).
  - `nsort(...)` flattens into list arguments (`join(", ", nsort(@a))`).
  - `stacktrace()` prints the tracked Strada frames (`  func` per line,
    innermost first, as the VM) instead of a libc address backtrace.
  - VM: element stores autovivify missing intermediate containers
    (`$h{a}{b} = 1`, `$a[1][2] = 1`, `$r->{p}{q} = 1`, compound ops, `++`,
    `push(@{$h{a}{b}}, ...)`; `compile_viv_container`). An undef scalar
    root (`my $u; $u->{k} = 1`) is vivified by neither backend.
  - VM: `say` to stdout flushes (as compiled `strada_say`), so output stays
    in order with stderr, `system()` and forked children.
  - VM: a `__C__` block receives only the locals it names
    (`vm_code_names_ident`); marshalling every local back rebuilt referenced
    containers as copies (a second DBI::db object freed the handle twice).
  - VM: `my hash %h[N]` / `my array @a[N]` read the capacity expression node
    as an integer (its address) -- `vm_hash_new` looped forever; now a
    constant capacity is a hint (`vm_decl_capacity`), anything else ignored.
  - VM: `$s =~ $str` / `!~` with a string pattern, `core::sprintf`,
    `our int $x;` is 0 like `my int $x;` (2026-11; it was undef), `is_ref(@a)` / `is_ref(%h)` are 0, clone() caps
    at 128 nested containers (= the compiled 256 ref+container levels) with
    the same warning, `__C__` JIT adds `-I<runtime>/../interpreter` (vm.h).
- **Website-check fixes (2026-11-18)** -- bugs found while verifying the
  website's examples:
  - VM traces match the compiled ones. Each chunk has a line table
    (`ln_pc`/`ln_line`, recorded per statement by `vm_chunk_mark_line`) and a
    source file (`src_file`). The threaded-code decoder keeps `dt_pc`
    (instruction index -> bytecode offset), so `vm_frame_line` finds a frame's
    current line. `vm_build_trace` produces `  at NAME (FILE[:LINE])`.
    - `core::caller()` has the real file and line.
    - `core::stack_trace()` and `core::exception_trace()` use the `at` form;
      `stacktrace_str()` lists plain frame names.
    - The trace is captured in `L_vm_throw_exc`, so a `die` gets one too.
    - An uncaught `throw` prints `Uncaught exception: MSG`, then
      `Stack trace:` and the trace. An uncaught `die` prints only its message
      (`exc_from_die`).
    - A program that calls `caller`, `stack_trace` or `exception_trace` gets no
      VM tail calls (`g_vm_no_tail_calls`), so no frames are missing.
  - `typeof($r)`, `dump($r)` and `dumper($r)` treat an array/hash in a scalar
    expression as a reference, as compiled does (`vm_node_is_container`,
    `BUILTIN_TYPEOF_TO_REF`, `BUILTIN_DUMP_R`, `BUILTIN_DUMPER_STR_R`).
  - VM `say`/`print` with a non-handle first argument print it as data, and
    a `__C__` block may `return` a value.
  - VM: a body-less `extern func f(int $x) int;` naming a C function (from a
    `__C__` block or a `link_lib` library) works. The VM synthesizes a
    `__C__` block that declares the function with the C types the compiled
    backend uses (`vm_extern_func_cbody`), converts the arguments, calls it
    and converts the result.
  - VM: `core::int_ptr`/`num_ptr` raise an error (through the bridge they
    pointed into a temporary copy).
  - VM: `core::global_get/set/exists/delete("main::x")` find package main's
    `our $x` (`vm_global_key_main`).
  - VM compile errors that compiled already reports:
    - a constant defined twice in one package and file;
    - redeclaring a variable in the same block;
    - too many arguments to a function with a fixed parameter list
      (`VMChunk.arity_known`);
    - an odd number of plain arguments to `Pkg::new` on a class without a
      constructor (an inherited constructor is not found through `Pkg::new`).
  - Parser:
    - `&f(...)` / `&Pkg::f(...)` is a call, and bare `&f` calls `f` with the
      caller's `@_` (Perl). `\&f` is the code reference (it used to be bare
      `&f`, which compiled to a raw C function pointer and crashed).
    - `scalar EXPR` takes any operand (`scalar keys %h`, `scalar f()`).
    - A named unary operator can take another one as its operand without
      parentheses (`defined ref $x`, `uc lc $s`; `parser_next_is_named_unary`).
    - Perl's low-precedence `and`, `or`, `xor` and `not` work. They sit below
      assignment, in `parse_expression` → `parse_low_or` / `parse_low_and` /
      `parse_low_not`. They build the same `||`, `&&` and `!` nodes, so they
      return the deciding operand; `xor` gives 1 or "".
      - The words count only as `IDENT` tokens not followed by `=>`, so
        `(and => 1)` is still a pair.
      - A `my`/`our` initializer is parsed at assignment level. In
        `my $x = f() or die(...)` the rest of the chain becomes
        `$decl->{"low_tail"}`, an expression statement that `parse_block`
        adds after the declaration (`parse_low_tail`). At file scope that is
        a parse error.
      - Bare `&f` in a scope without `@_` passes nothing (Semantic,
        `amp_call`).
  - Bare `wantarray()`/`wanthash()` are the builtins unless a user function
    of that name exists (Semantic and the VM).
  - A local variable named like a package-main function (`my $cnt = cnt();`)
    gets the C name `NAME__fnv` (`sem_local_hides_func`); in C it hid the
    function. This is skipped in functions with a `__C__` block, which refer
    to locals by name.
  - The same top-level constant defined twice in one package and file is an
    error.
  - Labeled loops no longer cause gcc `-Wunused-label` warnings: each label
    gets a dummy `if (0) goto L;`.
  - Too few arguments to a builtin are a located Strada error
    (`gen_call_with_arg_cleanup`; `--check` reports it); they used to reach gcc.
  - Driver: after `--`, `-lNAME`/`-LDIR` are link flags. `strada --shared
    x.strada -- -lz` used to write a library named `-lz`. Any other `-...`
    positional is an error.
  - stradadoc renders `=item * text` as one bullet, and `=item 2.` keeps its
    number.
  - perl/Strada: `t/02_oop.t` and `t/03_exceptions.t` skip before `use_ok`
    (no "Bad plan").
  - A slice in scalar context is its last element (Perl): `"" . @a[0]` is
    `$a[0]`. It was the count compiled and `ARRAY(0x..)` in the VM. Semantic
    `sem_rev_scalar` and VM `vm_rev_scalar` mark the slice `scalar_ctx`;
    codegen wraps it in `strada_list_last_take`, and the VM emits
    `BUILTIN_LIST_LAST`.
  - Forma:
    - `{{#if (helper args)}}` / `{{#unless (...)}}` test a helper call's
      output (`cond_value`).
    - `{{repeat "x" var}}` resolves a variable count.
    - `currency` rounds JPY/KRW to whole amounts.
  - `import_object` / `import_lib` / `import_archive` "cannot find" errors
    point at the filename (`parser_error_at`).
  - **Benchmark regressions vs the 2026-06-19 build, fixed.** Measured by
    building `efa7521` in a worktree and timing both builds interleaved,
    best of 5 (`bench_*`).
    - `fused_arg_pure`: the fused-constructor path accepts integer `+ - *`
      and `%` by a nonzero literal (bench_oop was 4.3x slower).
    - `hca_rhs_pure`: the self-append `$s = $s . X` and the single-lookup
      hash `op=` accept element reads and builtins that cannot throw
      (`chr`/`ord`/`length`/`uc`/`lc`/`ucfirst`/`lcfirst`).
    - `ast_hash_list_input` leaves a parenthesized range alone, so
      `map {...} (1..N)` uses the lazy loop again.
    - Literal `s///` has a fast path for plain strings, and short needles
      use `strada_memmem_short`.
    - `tr///` caches its width probe and expanded byte lists per thread.
    - `<$fh>` uses `getline()` for the default `$/` with no limit.
    - `strada_sv_add`/`sub`/`mul` have an always-inline fast path for two
      tagged ints.
    - The remaining gaps (1.1-1.6x on oop, exceptions, closures and
      array_hash) come from this cycle's semantics work: overflow
      promotion, shared closure cells, exact recursion tracking, pooled
      objects releasing their values, and index shrinking.
  - `t/t_bugfixes.sh`: a COMPILE-ERROR test may carry
    `# VM-COMPILE-ERROR: text`, and then strada-interp must reject it too.
  - `interpreter/test/run_compiler_tests.sh` runs `test_stacktrace` (the traces
    now match) and skips `test_ffi` (it uses `core::int_ptr`). It still gives
    108 pass / 12 skip.

### Runtime security audit (2026-12-18)

Threat model: a trusted program handling untrusted DATA (strings, lengths,
counts, ids, names from files and the network). Found with ASan+UBSan builds
of the runtime (`stradac --no-pool` so the pools do not hide frees); each
item has a test, `t/bugfix_tests/sec_*.strada`.

- **Ids are whole numbers** (`strada_sys_int_arg`, `strada_id_arg`): `setuid`,
  `setgid`, `seteuid`, `setegid`, `setreuid`, `setregid`, `chown`, `lchown`,
  `fchown`, `initgroups`, each element of `setgroups`, and the pid of `kill`.
  A name, "", undef, 1.5 or 2**32 used to go through `strada_to_int` and
  become 0: `setuid("nobody")` in a root daemon was `setuid(0)` and returned
  success; `kill("abc", SIG)` signalled the caller's process group. Now -1
  with errno EINVAL and no system call. -1 ("leave unchanged") is accepted
  only by chown and the setre*id calls. `setgroups` of a non-array was
  `setgroups(0, NULL)`.
- **Strings for the C library hold no NUL byte** (`strada_sys_str_arg`): C
  stops at the first NUL, so `"ls\0; rm x"` ran `ls`. `system`, `exec`, `qx`,
  `popen`, `system_argv`/`exec_argv` (program and every argument), `setenv`,
  `getenv`, `unsetenv`, `glob`, `mkstemp`, `mkdtemp`, `file_mtime`, `dl_open`,
  `gethostbyname`, `socket_try_connect`, `initgroups` and
  `strada_read_meta_section` now fail (EINVAL). `strada_path_buf` also checks
  a tied scalar's or overloaded object's string (it only checked plain
  strings), and such a value is no longer cut at 255 bytes as a command.
  The VM's own `qx`/`system`/`exec`/`getenv`/`setenv` handlers follow the same
  rule (`vm_str_has_nul`); VM `setenv` returns 0 / -1 (it returned undef).
  In an id, white space around the digits is allowed (a pid file's "1234\\n").
- **VM file calls refuse a NUL path** (`vm_path_cstr`): only `open` and `spew`
  had the check. `-e`/`-f`/`-d`, `is_file`, `slurp`, `unlink`, `rename`,
  `mkdir`, `rmdir`, `chdir`, `chmod`, `realpath`, `readlink`, `link`,
  `symlink`, `truncate`, `access` and `opendir` used the part before the NUL
  (compiled code has refused since 2026-11). Test:
  `sec_nul_paths_both_backends.strada`.
  Not covered: functions whose runtime entry takes `const char *`
  (`socket_client`, `socket_server_host`, `udp_sendto`): generated code has
  already cut the host name there.
- **argv is built before `fork`** (`strada_argv_build`): `system_argv` used to
  convert the arguments (which can run overload/tie code, and allocates) in
  the child.
- **`"abc" x N`** with `len * N == SIZE_MAX` allocated nothing and wrote
  N copies (heap overflow). A result over 4 GB is a catchable error.
- **`sprintf("%vd")` with no argument left** read past an empty string (the
  length was uninitialized).
- **`substr` of an overloaded/tied value** freed its temporary copy without
  dropping it from the UTF-8 cursor cache (`substr_tmp_free`).
- **`core::fread($fh, N)`** grows its buffer as it reads (it allocated N + 1
  first: a length from a record header ended the process). VM too.
- **`core::pclose`**: 128 + signal for a signalled child (it was 0).
- **`getsockname`/`getpeername`**: addr "" and port 0 for a family that is not
  IPv4/IPv6 (a Unix socket's path bytes, or stack bytes, were decoded as an
  IPv4 address). Ports outside 0..65535 are refused (they wrapped).
- **Brace expansion** counts every result against its 65536 cap ("{a,b}" 28
  times ran for minutes).
- **`core::random_bytes(n)`** with n > 1024 returned "": now up to 1 MiB, an
  error above.
- **Operands freed by another operand's code.** A tied scalar's FETCH or an
  object's overload runs Strada code, which can assign the variable another
  operand was read from; the runtime then read the freed value. Runtime
  operations with two or more values pin them for the call when one can run
  code (`SV_RUNS_CODE`, `sv_pin`; the public function is a small front for
  `NAME__g`): `strada_concat_sv`, `strada_sv_strcmp`, `strada_index_sv2`,
  `strada_rindex_sv`, `strada_byte_index`, `strada_substr_replace`, sprintf,
  `strada_nsort` (sorts a copy), `strada_print_fh`/`say_fh`/`print_list` (the
  handle), and the plain forms of hash access by a key with metadata:
  `$h{$k}` read, `$h{$k} = v`, `exists`, `delete` (`STRADA_KEY_HAS_META` in
  the header wrappers -> `strada_hv_*_sv_guard`, which converts the key first;
  the access then applies to the hash the caller passed, so a store is lost
  if the key's code replaced the variable, where Perl stores into the new
  hash). The caller's side (generated code) is the next item.
- **Operand holding in generated code (2026-12-18, second change).** The
  same lifetime bug in the C the compiler writes, and it did NOT need
  overloads or tie: generated code reads an array element, a dereference or
  a captured variable as a borrowed pointer, and a CALL in another operand
  of the same statement can free it. `$a[0] eq f()` where `f` empties `@a`
  compared freed memory; `$a[0] = f()` / `$h{"k"} = f()` where `f` replaces
  the container stored into a freed array or hash. Measured with 3,753
  generated one-statement programs under ASan (form x what is reassigned x
  trigger: plain call, overloaded object, tied scalar;
  `t/operand_hold_matrix/run.sh`): 263 of 1,241 plain-call cases and 402 of
  2,512 overload/tie cases read freed memory before; none after. (The
  matrix has 3,785 programs now: two regex forms were added.) The earlier note here that "a plain function call in
  an operand is already safe" was wrong (true for `.` only).
  - **What is held.** A read at risk is emitted as `strada_hold_il(V)`: one
    more reference, pushed on the mortal stack with bit 0 set and dropped by
    the `strada_tmps_free` that ends the statement (function, loop or block
    mark; conditions release before the branch, `emit_condition_cse`). An
    expression that runs once per iteration inside one statement releases
    per iteration too, so a long loop does not pile holds up: a `for`
    loop's step, a `sort` comparison, the last expression of a `map` /
    `grep` block, an `s///e` replacement. At
    risk: a captured variable (cell or capture slot), the global `$_`, an
    array element, a dereference, a step of an autovivifying chain, the
    container an lvalue form writes to. A plain local or parameter is at
    risk only from an assignment in the same statement (2026-12-21, see
    "Eighth pass": the original rule here, "no other code can reach it",
    missed that).
  - **When.** Only when other code can run between the read and its use,
    found by a pre-pass per function (`hold_scan_block` / `hold_mark` in
    CodeGen.strada, which sets `hold_need` on the nodes). `hold_calls`
    counts the units of such code in an expression: a user call (function,
    method, closure, `await`) in any program; in a program with
    `use overload` or tie (`hold_mode`) also every operand whose reading or
    conversion can run code (a variable that is not `int`/`num`, an
    element, a dereference, a builtin call, a regex whose text names a
    variable). A read is held when
    the expression has a unit outside the read itself and outside the nodes
    it sits under. So `$x = $a[$i];`, `length($a[0])`, `f($t->[0])` and
    `if ($a[$i] eq "lit")` hold nothing in any program; `$a[0] eq f()`
    holds everywhere; `$acc + $vs[$i]` holds in a hold_mode program. A read
    that is an argument of a user call is at risk only from the units in
    that call's other arguments (the callee owns its parameters; it
    converts an `int`/`num` parameter on entry, before it has taken its
    reference to the later ones, which is why another argument that can run
    code counts). The target of `=` is written, not converted: it and the
    container it names add no unit, its subscript does. Statements without
    such code compile exactly as before: with this change alone the
    generated C of all 24 benchmarks and of 257 of 264 examples was
    byte-identical (of 28 Cannoli source files that compile on their own, 6
    changed, with 8 holds between them). The third pass (below) adds one
    compare before every native range loop and new entry-point names, which
    changes the C of 4 benchmarks and 27 more examples, with no holds in
    any benchmark.
  - **Assignment order.** `CONT[i] = VALUE;` / `CONT{k} = VALUE;` as a
    statement, when CONT is held and VALUE or the subscript contains a call
    (or, in a hold_mode program, is not trivially pure): the subscript and
    VALUE are evaluated first, then the container is looked up
    (`gen_assign_pre`), so the store lands in the container the variable
    holds afterwards, as in Perl. It was lost in the old one. Kept
    difference: Strada evaluates the subscript before the value
    (`$a[k()] = v()` runs k then v, before and after this change; Perl runs
    v then k). Compound operators
    keep left-first order (Perl too): `$a[0] .= f()` changes the element the
    array had before `f` ran. `$v += E;` (also `-=`, `*=`) on a shared
    variable in a hold_mode program is generated as `$v = $v + E;`
    (`gen_assign_compound_held`): the compound paths released the old value
    a second time when the operation's code had assigned `$v`.
  - **Rules for new codegen.** A C expression that must be an lvalue (its
    address is taken, or it is assigned) is emitted with `gen_lvalue_expr`,
    or the node carries `no_hold`. A new construct that runs statements
    inside an expression must push its own mark on `loop_tmps_marks` (map,
    grep and value-`do` blocks do), or an inner statement releases the outer
    statement's holds; one that evaluates an expression per iteration must
    release per iteration (take a mark with `tm_mark`, release with
    `tm_free`, as `gen_expression_sort` does).
  - **`--hold-operands`** (stradac and the driver): the hold_mode rule for
    a program without overloads or tie of its own, e.g. a library whose
    callers pass it overloaded or tied values (the flags describe one
    compile unit).
  - **Cost.** Nothing where no hold is emitted, so the benchmark gate
    cannot see it (no benchmark has the pattern or uses overloads). Where
    one is: about 50 instructions per held read, release included. Measured
    by hand (callgrind, `-O2`): a plain program whose loop is nothing but
    the at-risk pattern +7.1%; a loop of overloaded operations on array
    elements +2.6%; the benchmarks built with `--hold-operands`
    (what they would cost if they used one overload or tie): binary_trees
    0%, oop 0%, array_hash 0%, strings 0%, sort +0.8%, data +4.3%, closures
    +5.4%. (Holding every borrowed read in such programs, the first
    version, cost binary_trees +14.8%.) Compile time: the pre-pass adds
    about 5% to stradac on its own source (6.9 s -> 7.2 s).
  - **A value whose own conversion drops it.** An object's `""` / `0+`
    handler can drop the last reference to the object itself (it empties
    the array it lives in). The dispatch keeps the object alive while the
    handler runs; nothing may touch it afterwards. Checked with 124
    one-statement programs: `strada_substr` read the value's type again
    after converting it (fixed: it decides before the conversion), and
    `$v + $v` is held like any read with another operand beside it. Test:
    `sec_value_drops_itself.strada`.
  - **Not covered.** (File-level initializers, prebuilt modules and DESTROY
    in units the compiler cannot see were closed 2026-12-19: see "Fifth
    pass" below.) An explicit `import_object` / `import_lib` /
    `import_archive` of a unit built without `--hold-operands` in a program
    with overloads or tie: the compiler warns, it cannot rebuild it.
    Another thread at a blocking builtin. Where code replaces a container
    mid-statement, forms other than `=` (`++`, `push`, a subscript call in
    a read, a nested chain) use the container as it was: the update goes to
    the old container and is lost, without touching freed memory. The VM
    (values are garbage collected, so nothing is freed early) still stores
    `$a[0] = f()` into the container it read before the call.
  - Tests: `t/bugfix_tests/sec_operand_held_across_call.strada`,
    `sec_operand_held_overload_tie.strada`,
    `sec_typed_param_entry_conversion.strada`,
    `assign_rhs_before_container.strada` (each fails with the compiler
    before this change, the third under ASan),
    `t/leak_tests/test_operand_hold_throw.strada`.
- **Third pass (2026-12-18): the items listed as "known, not changed", and
  the parts of the runtime and VM that had not been read** (threads, async,
  event loop, coroutines, FFI, raw memory, the VM's own handlers; four
  parallel readers with reproducers under ASan). Tests:
  `t/bugfix_tests/sec_fd_process_args.strada`, `sec_counts_and_limits.strada`,
  `sec_hash_collision_flood.strada`, `sec_async_handles.strada`,
  `sec_ffi_lengths_and_callbacks.strada`, `vm_print_many_args_to_handle.strada`.
  - **Close-on-exec.** Every descriptor the runtime opens above 2 is marked
    FD_CLOEXEC (`strada_cloexec_fd` / `_fp`; files, sockets, accepted
    connections, pipes, socketpairs, dup, mkstemp, popen's end; the VM's own
    open and pipe too), as Perl does with `$^F`. A program started by
    `system`/`qx`/`exec`/`popen` no longer inherits them. `dup2` onto 0-2 is
    unaffected (pipe + fork + dup2 + exec works). To pass one on purpose:
    `core::fcntl($fd, 2, 0)`. A new place that opens a descriptor must call
    the helper.
  - **Hash flooding.** A key's place in a hash is its djb2 hash, which is
    easy to collide ("Ez" and "FY", and every string built from them):
    60,000 such keys took 11.7 s to insert, quadratic in the count. A hash
    whose insert needs more than 1024 probes switches to keyed positions
    (`seeded`: SipHash-1-3 of the key bytes under a random per-process key,
    `strada_hv_keyed`); the same load takes 0.02 s. Entries keep their djb2
    hash (the equality pre-check and the header's inline first-probe code,
    which only ever concludes "found", still use it); only the start of the
    probe run changes (`HV_POS0`, used by every probe loop in the runtime
    and by `hash_rebuild_index`). An ordinary hash never switches and pays
    one predictable branch per operation (bench_array_hash +0.80% and
    bench_json +0.23% compiled, the only increases in the gate). The
    threshold is 1024 because probe runs of ordinary data reach about 300
    (measured over the benchmarks: sequential keys hash to overlapping
    progressions); at 96 ordinary hashes switched and bench_array_hash cost
    +8.4%. Keys built to stay just under it cost at most 1024 probes each:
    linear in their number, where it was quadratic. Any new probe loop must start at
    `HV_POS0(hv, hash, key, len) & mask`. Build the runtime with
    `-DSTRADA_HV_FORCE_SEEDED` to make every hash keyed and run the suite:
    that is how a missed loop shows. C code outside the runtime that walks
    `hash_index` itself (Perla's `perla_stash` does, from `hash & mask`) must
    start at `strada_hv_pos0(hv, hash, key, len)`: on a keyed hash its
    lookups miss. (Superseded 2026-12-19, below: the VM's table is keyed
    too.)
  - **Descriptor numbers** are whole numbers (`strada_fd_num`; undef, "" or
    a name is -1 / EBADF): `close_fd(undef)` used to close standard input.
    32 call sites, the epoll and poll functions included.
  - **Host names**: `socket_client`, `socket_server_host`, `udp_sendto`
    refuse a NUL byte (new `_sv` / `_hsv` entry points that take the value;
    generated code calls them). `dl_sym`, `getservbyname` too.
  - **`core::signal`** refuses a number as a handler (it was taken as a
    function address). `basename` / `dirname` split a string with a NUL byte
    on its whole length. `setrlimit` keeps a limit whose key is missing (it
    became "no limit") and refuses non-numbers. `waitpid` refuses a pid that
    is not a number and returns **undef** for "WNOHANG, nothing to reap" (0
    in a number as before, but `defined()` tells it from exit status 0).
    `read_fd` of an unallocatable size falls back to a 1 MiB read instead of
    returning "".
  - **Counts from data.** `unpack("w")` / `pack("w")`: one number is at most
    4096 groups (the conversion is quadratic). A range that ends at
    INT64_MAX is "Range iterator outside integer range" (the loop never
    ended; one compare before each native range loop), and a list range of
    more than 2^30 elements (VM 2^28) is a catchable error. Counts written
    in sprintf formats and pack templates are capped at 10^8. `split` keeps
    a NUL in a run-time separator (`strada_split_pat_sv` writes it as
    `\x00`; it was the empty separator) and clamps LIMIT
    (`strada_clamp_int`, also for `async::channel` and `pool_init`:
    4294967297 was 1). Poll/epoll timeouts are clamped, not cut.
  - **Threads and async.** `await`, `recv`, `send` keep their future or
    channel for the call, and `async::all` / `race` / `select` work on a
    private list of their handles: another thread dropping the last
    reference freed it under the waiter (a use-after-free; for a channel,
    every thread stuck on a destroyed mutex). `async::map` works on a fixed
    copy of its items (a callback that grew the array made the workers
    write past the result buffer). `pool_shutdown` from a pool task is an
    error. `pool_init` caps the count at 256 and counts only threads that
    started. A pool task that waits for another adds a worker first, up to
    256 (an async function awaiting itself hung at depth 5).
    `thread::tls_*` names are binary-safe. `async::select` with a negative
    timeout does not wait.
  - **FFI.** A `c::callback` freed while it runs is parked until no call is
    inside it (`strada_ffi_zombies`). `c::memset` / `c::memcpy` refuse a
    negative length. `core::caller` takes a 64-bit level.
  - **Event loop.** `socket_try_connect` checks its port;
    `socket_try_recv` reads at most 1 MiB per call; the 128-bit multiply in
    `strada_int_arith_slow` checks for overflow (2^64 x 2^64 came out
    negative); green-task stacks are 2 MiB, paged in on use (256 KB ran out
    inside the 1000-frame recursion limit).
  - **Generated code.** BEGIN and END blocks hold operands too. In a program
    with a DESTROY method (or one that links objects it cannot see), an
    assignment or a removing builtin inside an expression counts as code
    beside the other operands (`prog_has_destroy`, `hold_self_unit`).
  - **VM.** Array allocations are checked; ranges and `(LIST) x N` are
    bounded (catchable); a string becomes an integer the way compiled code
    does it (`vm_cstr_to_int`: "1e3" is 1000; with `atoll` a bounds check
    and the use disagreed); `"abc" x N` over the limit is catchable;
    `print($fh, A, B, C)` with three or more arguments goes to the handle
    (each argument used to go to the default output); 4-argument `substr`
    uses a `""` overload; `dup2`, `waitpid`, `dirname`/`basename` follow
    the runtime's rules.
  - **Left as they are, on purpose:** the recursion limit and the VM's
    value-stack limit end the process with a message (deliberate guards on
    both backends, not memory errors). A receiver blocked on a channel
    nobody else holds waits forever (it used to crash).
  - `lib/ssl` marks its sockets close-on-exec too. The hash key is one per
    process (weak globals), also when a static library bundles a second
    copy of the runtime.
- **Fourth pass (2026-12-19): the items the third pass left open.**
  - **VM hash table.** `VMHash` gets the same per-hash keyed mode (`seeded`).
    Its fast paths and the JIT read `index[hash & index_mask]`, and two of
    them take an empty slot as "absent, append". In keyed mode (bit 0 of
    `hk`, a field in what was padding: the struct did not grow) the `index`
    block is `{ 0, kx_mask, pending, kx[...] }` with `index_mask` 0: every
    fast path lands on `index[0]` = entry 0, fails its key compare (or
    rightly hits entry 0) and takes the slow path, which probes `kx` from
    `strada_keyed_hash32` of the key bytes (`vm_hash_keyed_find`). No fast
    path or JIT code changed. An ordinary hash pays one compare after a
    first-probe miss (`vm_hash_slot_idx_nh`) and one after an insert that
    collided (`vm_hash_append_slot`): bench_gc +0.5%, bench_oop +0.2% in the
    VM. (A first version with extra struct fields and a counter in the probe
    loop cost bench_gc +2.2%.) `vm_hash_append_slot` does not get the key:
    a keyed hash records the claimed slot as `pending` and the next keyed
    lookup or insert places it. 30,000 keys with the same low 16 hash bits:
    1,969 ms before, 160 ms now. Build `vm.c` with
    `-DSTRADA_HV_FORCE_SEEDED` to make every VM hash keyed. New internal code
    must use `vm_hash_index_free` / `vm_hash_index_clear`, never `free(h->index)`.
  - **Long runs as a rate.** Besides one insert over 1024 probes, a hash
    moves to keyed positions when inserts that walked more than 128 probes
    are more than one in eight since its index was last built, and at least
    256 (`strada_hv_note_probes`, `long_runs` in `StradaHash`; VM the same).
    That catches keys built in clusters that each stay under 1024. Ordinary
    data has such inserts about 1% of the time; no benchmark hash switches
    (checked with `-DSTRADA_HV_TRACE_SWITCH`). The fast path is still one
    compare of the probe count (now against 128).
  - **The keyed test sits on the "absent" path (2026-12-19, same day).** The
    runtime's lookup, store and delete loops (19 of them) start at the plain
    position and never read `hv->seeded`: a key found on that walk is the
    key in any hash. Where the walk ends without it they already called
    `hash_linear_find`; that is now one test of `index_dirty | seeded` and,
    for a keyed hash, a probe of the keyed run (`hash_absent_slow`: entry
    index, -1 absent, -2 absent in a keyed hash). An insert that gets -2
    takes its position from `hash_keyed_ins_pos`; delete loops restart from
    `HV_POS0`. So a hit costs an ordinary hash nothing: bench_array_hash
    -1.33% and bench_json -0.93% against the commit before (array_hash is
    0.54% under the baseline from before the security passes). A keyed hash
    pays a short plain walk first; a 60,000-key flood times the same. Loops
    that conclude "absent" without `hash_linear_find` (attribute sites,
    multi-key constructors, the rebuild) still start at `HV_POS0`. A new
    loop must do one or the other.
  - **Hooks for C code that owns its own hash loops (Perla).**
    `STRADA_HV_HAS_SEEDED` (feature macro), `strada_hv_pos0`,
    `strada_hv_note_probes(hv, iters)` (call when an insert or failed search
    walked more than 128 probes; it may rebuild the index, so search again
    if `hv->seeded` changed), `strada_hv_make_seeded`, `strada_keyed_hash32`.
    Perla's `perla_stash.c`/`.h` use them (Perla commit `b7335f6`).
  - **A range ending at INT64_MAX** runs to it and stops (Perl). Compiled
    native range loops (`foreach`, `map`, `grep`) count iterations in an
    unsigned counter (`__fr_n_N`), so the loop variable never passes END;
    only the full 2**64 span throws. The VM's range `foreach` tests once at
    the top and then `$i >= end ? leave : $i++` at the bottom (same opcode
    count per iteration); it never ended before. Test:
    `t/bugfix_tests/range_ends_at_int_max.strada`.
  - `-"foo\0bar"` keeps the bytes after the NUL (`strada_negate`). A string
    range of more than 2**26 strings is a catchable error (it returned the
    first 2**26 silently). A VM array store past INT_MAX/2 ends the process
    with a message (it was dropped silently).
  - **Checked and not changed.** (The claim here that no memory error
    reproduces in file-level initializers was wrong: `$va[0] eq f()` at
    file level read freed memory. Fixed in the fifth pass.) (A note here said `$a[0] . f()`, with `f` emptying
    `@a`, read the element after the call compiled and before it in the VM
    and Perl. Compiled code has read it first since operand holding; the
    claim about Perl was wrong, see "Eighth pass".) A thread joining itself returns undef, no leak. A throw inside a
    `c::callback` on a thread with no `try` is an uncaught exception (exit
    1). The recursion and VM value-stack limits and out-of-memory still end
    the process (deliberate guards). (Integer comparison through doubles
    was fixed in the fifth pass.)
  - Tests: `vm_hash_collision_flood.strada`, `sec_hash_flood_clusters.strada`,
    `negate_string_with_nul.strada`, `range_ends_at_int_max.strada`.

- **Fifth pass (2026-12-19): operand-holding gaps and exact integer
  comparison.**
  - **File-level initializers hold.** They run inside `main()` or the
    library constructor, before any function's release mark exists, so
    `my str $r = $va[0] eq f();` at file level read freed memory when `f`
    emptied `@va` (a plain call, no overloads needed). `ginit_hold_begin` /
    `ginit_hold_step` / `ginit_hold_end` (CodeGen.strada) scan the
    initializers like a function body and, when one needs a hold, open a
    block with its own mark, released after each initializer.
  - **File-level `my` scalars are shared variables.** They are C globals
    any function of the file can assign, but only cells, capture slots and
    `$_` counted: `$gs eq clob()` in a function, with `clob` assigning
    `$gs`, compared freed memory. `hold_var_shared` (which replaces the
    direct `hold_var_ref` tests) also returns 1 for a name in
    `file_my_vars` that no local hides (`func_locals_seen`). Not in the
    matrix before: its victims were locals and `our` variables.
  - **The DESTROY rule applies in hold_mode too.** An assignment or
    removing builtin inside an expression counts as code beside the other
    operands when a DESTROY may exist (`hold_self_unit`); a program with
    overloads, tie or `--hold-operands` skipped that test.
  - **A unit without `main()` assumes a DESTROY exists**
    (`prog_has_destroy` for module-only and library units): it cannot see
    the classes of the program that will use it.
  - **Holding across compile units.** Export metadata gains `hold:1` (the
    unit was built in hold_mode) and `ovl:1` (it defines overloads or uses
    tie). A linked unit with `ovl:1` puts its consumer in hold_mode
    (`art_ovl`). When the program needs holding and a `use Foo;` was
    resolved to a sibling or cached object without `hold:1`, the compiler
    lexes, parses and analyzes a second time with `require_hold` set
    (Main.strada, `parse_with_imports_hold`); that pass accepts only
    objects with `hold:1` (`artifact_hold_ok`) and takes the others from
    source. The compiler prefixes the dependency list with `#hold`, and the
    driver's cache warmer then builds those modules with `--hold-operands`
    under KEY + "ho", where the second pass looks. An explicit
    `import_object` / `import_lib` / `import_archive` without `hold:1` gets
    a warning naming `--hold-operands`. A fresh sibling object passed over
    in the second pass is named in one note ("compiled from source,
    because their objects were built without --hold-operands ..."): such a
    program recompiles those modules on every build until the objects are
    rebuilt with the flag (or `--module-cache` is used). The bookkeeping is
    one record, `$program->{"hold_state"}`, shared with every module
    sub-program (`load_module`). In-process, not an environment variable:
    the frozen bootstrap has no `core::setenv`.
  - **"A name both captured and redeclared in one closure"** did not
    reproduce in five shapes: a captured name is a boxed candidate of the
    enclosing function (`cand_boxed_vars`), which `hold_var_likely` tests
    first. Nothing changed for it.
  - **Cost of the holding changes:** the generated C of all 24 benchmarks,
    of `bench_oop_so_lib` built as a module and of 223 of 225 examples is
    byte-identical (the two that differ use overloads or tie).
  - **Integers compare exactly.** `== != < <= > >= <=>` of two values that
    are not statically `int` compared doubles, so any two integers that
    differ only below bit 53 were equal: `9223372036854775808 <=
    9223372036854775807` was true, and so was `9007199254740993 ==
    9007199254740992` for two untyped variables. A matrix of twelve values
    through every operand form had 450 wrong cells compiled and 355 in the
    VM; none now. Compiled: `gen_ncmp_exact` (CodeGen.strada) emits
    `strada_num_lt(a, b)` and friends when both operands are values, and
    `strada_num_lt_i(a, int64)` for a value against int-typed code
    (`ncmp_operand_kind`). The header inlines (`STRADA_NCMP_DEF`: `NAME`,
    `NAME_own` which also releases owned operands, `NAME_i`, `NAME_i_own`)
    compare two tagged integers in their tagged form, with no conversion
    to double, and call `strada_ncmp_slow` otherwise. That function first
    settles two floats, a float against an integer below 2**53, and plain
    integers or undef, then (`strada_ncmp_general`) two references or
    objects by address (`ncmp_addr`: what `strada_to_num` returns for them,
    without the call), then the general case: two integers (IV, UV,
    integer-looking string) as 128-bit integers; an integer against a
    double as Perl does (a whole-number double in the integer range is
    that integer, anything else two doubles); pins its operands when one
    can run code. An unsigned literal above INT64_MAX is
    `strada_num_cmpu(a, U)`; as a double it is `(double)<digits>ULL` (it
    was cast through int64 and came out negative). VM:
    `vm_pair_ncmp` in the slow part of the compare opcodes, the JIT step
    helper and `vm_slow_cmp_vals_lt`; fast paths (two inline ints, two
    floats) untouched. Found on the way in the VM: `$v < 18446744073709551615`
    as a condition was folded to `$v < -1` (`try_eval_const_ast` now
    refuses a literal above INT64_MAX), and `-9223372036854775808` was a
    float.
  - `nsort` orders elements that are equal as doubles and at least 2**53
    exactly (`strada_sort_cmp_num_decor`). Hex literals above INT64_MAX
    (`0xFFFFFFFFFFFFFFFF`) are unsigned in comparisons on both backends (VM:
    `vm_int_lit_big`; they were -1).
  - **Cost** (callgrind, `-O2`, one-million-iteration loops of nothing but
    the comparison, against bf9df60): two untyped integers -9.6%, two
    floats -37.5%, integer against float -13.9%, value against a literal
    -5.0%, numeric strings -40.7%, undef operands -37.8%, two objects
    -25.2%, two references -25.9%, `<=>` in a value -22.8%,
    `sort { $a <=> $b }` -3.9%; two call results (`f($x) < f($y)`) +1.0%,
    the one shape measured higher. A first version cost objects +68%,
    references +81% and integer-against-float +108%: keep the fast paths
    of `strada_ncmp_slow` ahead of anything that calls out.
  - (Superseded the same day, "Sixth pass" below: arithmetic operands are
    exact, and an integer against a double compares as two doubles.)
  - Tests: `t/bugfix_tests/sec_file_level_holds.strada`,
    `sec_hold_destroy_with_overloads.strada`, `int_compare_exact.strada`,
    `t/hold_artifact_test/run.sh`, `t/int_compare_test/run.sh` (expected
    output from Perl 5.38; compiled, `-O2`, VM, VM without JIT).

- **Sixth pass (2026-12-19): comparison operands, element references,
  integer steps, file-level containers, library holding, arena, JIT.**
  - **An integer against a double is two doubles** (runtime `ncmp_id`, VM
    `vm_ncmp_id`). The fifth pass compared a whole-number double as that
    integer, which is not Perl: Perl takes a double for an integer only when
    it is whole and below 2**53, and there the double comparison gives the
    same answer (`9007199254740992.0 == 9007199254740993` is true in Perl).
    The matrix had no doubles; it has `num` rows now.
  - **`+ - *` as an operand of a comparison is exact** (compiled; the VM
    was). `$x + 1 == $y` computed the sum as a double. `ncmp_operand_kind`
    returns 5 for such a tree when no leaf is statically a double
    (`ncmp_xn_tree`); `gen_ncmp_exact` then compares two `StradaXN` values
    (strada_runtime.h: an int64, a uint64 above INT64_MAX or a double, never
    boxed; `strada_xn_add` / `_sub` / `_mul` promote IV -> UV -> double like
    `strada_sv_add`, `emit_xn_operand` builds them, operands in source
    order). A leaf that is a double makes the whole expression one, as
    before. Cost (callgrind, 1M-iteration loops, against 99c41df):
    `$x + 1 < $y` -19%, untyped floats `$f + $h < $g` -17%, `$k * $k <= $n`
    with `$k - 1 == $i + 0` +2.0%, two floats `<` +1.4%, int against float
    -8%. Still doubles on both backends: `/` and `**` (Perl keeps an exact
    integer quotient or power an integer).
  - **A reference to an element follows assignments to it.** `my $r =
    \$a[0]; $a[0] = 99;` left `$$r` at the old value compiled (the store
    replaces the slot's value), and two references to one element did not
    share in the VM. Compiled: the reference is flagged
    `STRADA_SVf_ELEM_REF` (bit 14 on a REF; SPREAD_ARGS on an ARRAY) and a
    side table (`elem_ref_register`, keyed by the reference) holds its
    container and index or key; `strada_deref`, `strada_deref_set` and
    `strada_deref_inc` call `elem_ref_sync`, which points the reference at
    the value the position holds now. Nothing on element stores and one
    flag test where the slot-reference test already was. VM:
    `vm_sref_elem_readsync` before `OP_DEREF_SCALAR` reads the cell.
    `$$r = v` through such a reference is a store into the element
    (`elem_ref_store`). It used to write v into the slot's value in place,
    which also changed every variable sharing that value: `my $w = $a[0];
    ${\$a[0]} = "c";` changed `$w` (compiled only; older than this pass).
    Kept differences from Perl: after `shift` / `splice` / `unshift` the
    reference follows the index, not the element that moved; a weakened
    element reference does not follow; a container that holds a reference
    to its own element is released when the collector frees the reference,
    not as a plain cycle.
  - **Integer steps (found with a 4,157-row overflow matrix).** Compiled:
    `++$x;` / `--$x;` crossing 2**62 returned the new heap value without a
    reference and the caller's release freed the variable's value (a
    use-after-free; `strada_preincr` / `strada_predecr`). Element compound
    assignment past int64 went through a double (`hv_compound_combine`:
    `$h{p} += 1` at 2**63 did nothing); `-(-2**63)` was a double. An
    integer-looking string operand of an element `+= -= *=` now stays an
    integer (`strada_int_arith_slow`) where it was parsed as a double:
    bench_data -6.3% compiled. VM (all in
    slow paths): `$a + $b` on two locals wrapped; `--` wrapped at INT64_MIN
    and sent a UV through a double; unary minus; JIT `++`; the fused
    increment-compare-jump (a loop across 2**63 never ended); JIT `*`
    overflow. A declared `int` variable still wraps in both modes: the step
    opcodes carry `VM_STEP_INT_DECL` in their slot operand, and slow
    arithmetic wraps when the next instruction is a cast to int
    (`VM_AR_WRAP`). The slow paths of the fused subtract and multiply
    (`OP_SUB_LOCALS`, `OP_MUL_LOCALS`) left a value on the stack when the
    right operand was a string or large integer: `(1, $p - $q, 9)` with
    `$q = "9"` was `(1, 9)`. Known VM differences left: `-$a` on an `int`
    parameter holding INT64_MIN, and `int($a * $b)` / `my int $c = $u * $v`
    past int64 (wraps in the VM, saturates compiled).
  - **File-level arrays and hashes are shared variables** for operand
    holding (`file_my_vars` has every file-level `my`, not only scalars):
    `$a[0] = wa()` where `wa` assigns `@a` stored into the freed array, and
    the same on a hash crashed. The hold matrix writes every `my` victim at
    file level too (names starting with `fl`), 7,300 programs in all.
  - **VM element assignment with a right side that calls something**
    evaluates the subscript, then the value, then looks the container up
    (`rhs_first` in the NI_ASSIGN case; the void path defers to it): the
    order compiled code uses (`gen_assign_pre`), so `$r->[0] = f()` stores
    into the container `$r` holds after `f`. (Perl runs the value before the
    subscript; neither backend does.)
  - **What Perl does when code replaces a container mid-statement** (checked
    with a 23-case probe): only plain `=` writes to the new container;
    compound operators, `++`, `push` / `unshift`, `delete` and reads use
    the one the left side named before the other code ran. Both backends
    agree with that now, except (a) compiled code evaluates a subscript
    before the container (`$r->[k()] = 9`, `$r->[k()]` read: Perl uses the
    old container, compiled the new; the VM follows Perl) and (b) a NAMED
    container: `@a = LIST` gives the variable a new container on both
    backends where Perl refills the same one, so `push(@a, f())` with `f`
    assigning `@a` loses the pushed value and `my $r = \@a; @a = (9);`
    leaves `$r` on the old contents. (b) is an open decision, not changed
    here: making `@a = LIST` refill in place would also change programs
    that keep a reference as a snapshot (`push(@rows, \@row); @row = ();`).
  - **A unit without `main()` is built with operand holding**
    (`hold_mode`, `hold:1` in its metadata): it cannot know whether the
    program that links it has overloads or tie. An explicit `import_object`
    / `import_lib` / `import_archive` of a default-built unit is therefore
    safe, and a program with overloads no longer recompiles sibling module
    objects from source. `--no-hold-operands` (stradac and the driver)
    builds a unit without it; such an object gets the old treatment
    (compiled from source by a program with overloads, a warning for an
    explicit import). Cost: bench_oop_so with its library built this way
    +0.11%.
  - **Strada::JIT.** A file-level `our @x;` / `our %x;` without an
    initializer replaced the global with an empty container in every unit
    that declared it, so `our` arrays and hashes lost their contents on the
    next eval (compiler: both file-level init paths now create the
    container only while the global is undef). A tracked `my` that shares
    its bare name with a session `our` gets an unpredictable C name
    (`NAME__lsh<N>`): it is restored and saved with Strada statements
    (`jit_name_is_our`). Tracked `my` variables live under `repl::my:NAME`,
    apart from `our` variables of package repl. `reset()` deletes `our`
    containers. The old "`@x` and `$x` are one variable" limit is gone.
  - Tests: `t/bugfix_tests/sec_file_level_container_store.strada`,
    `elem_ref_follows_assignment.strada`, `int_steps_past_limits.strada`,
    `arena_destroy_and_release.strada`,
    `interpreter/test/test_vm_int_overflow_paths.strada`,
    `t/int_compare_test` (num and arithmetic rows), `t/hold_artifact_test`,
    `t/audit_r20/jit_v5.strada`.

- **Seventh pass (2026-12-20): Perl's rules for containers, order, `/`, `**`,
  element references and int conversion (the user's decisions).**
  - **`@a = LIST` / `%h = LIST` refill the variable's container** (Perl).
    The generated code gave the variable a new container, so `my $r = \@a;
    @a = (9);` left `$r` on the old contents and `push(@a, f())` lost its
    value when `f` assigned `@a`. Compiled: `strada_container_assign(&var,
    new)` (header inline; `emit_container_replace` and the empty-list
    forms) replaces as before when nothing else holds the container (the
    variable's value and the array / hash behind it both at refcount 1:
    nobody can tell the difference) and otherwise calls
    `strada_container_assign_shared`, which refills the old array / hash
    element by element (`container_refill`; code that read the variable
    before a call may hold a pointer to its storage, so the storage must
    stay). `our` containers: `strada_global_assign_cont_cstr`. VM:
    `BUILTIN_TIE_ASSIGN` (already given the old container and the new list)
    swaps the two objects' storage (`vm_array_swap_storage`,
    `vm_hash_swap_storage`; either may be using inline storage) and yields
    the old object; globals and captured containers go through it too. A
    loop over an array that the body assigns ends there; `$a[k()] .= x`
    with `k` emptying `@a` autovivifies into the same array; compiled `map`
    / `grep` read the live length. Swept this repo, Cannoli, smacs and
    bzmysqlproxy for code that kept `\@x` as a snapshot across a later `@x
    = ...`: none (one test did). Write `[@row]` for a copy.
  - **The right side of an element assignment runs before the subscript**
    (Perl): `$b[$n++] = substr($s, $n, 1)` reads the old `$n`. Compiled:
    `gen_assign_pre` evaluates the value into a C temporary first when the
    subscript and the value both have effects (`hca_rhs_pure` 0 for both);
    VM: `rhs_first` (value, then container, then subscript) when the value
    has a call, assignment or `++`. Everything else is generated as before.
    The same sweep found no statement whose result changes.
  - **Code that replaces the container a statement is working on** (second
    commit of the day; 22 forms checked against Perl in
    `t/bugfix_tests/container_replaced_mid_statement.strada`, all three
    runs agree). `$r->[k()] = 9`, `$r->[k()]` and `delete($r->{k()})` with
    `k` assigning `$r` use the container `$r` named before `k` ran:
    compiled code reads the reference into a C temporary first
    (`gen_assign_pre` `pre_c`, the `cf_busy` hook at the top of
    `gen_expression`, `__del_h0` in `gen_builtin_g2_delete`; C does not
    order a call's arguments, and gcc ran the subscript first). `$a[0] +=
    f()` with `f` assigning `@a` drops its update, which was computed from
    an element that is gone: compiled code asks `strada_av_elem_is` /
    `strada_hv_elem_is` whether the slot still holds the value it read,
    when the right side has effects; the VM compares the container's
    `assign_gen` (bumped by the storage swap) before and after
    (`BUILTIN_CONT_STAMP`). (A right side that deletes or replaces just
    that element: the VM re-created the key until the eighth pass. Since
    the tenth pass both backends read the element after the right side
    and decide with `strada_av_elem_keeps` / `BUILTIN_ELEM_KEEPS`.)
  - **`/` and `**` keep exact integers** (Perl). Two integers whose
    quotient is exact give an integer when the dividend is above 2**53
    (`strada_xn_div` / `strada_xn_div_slow`; below that the double is the
    same number and the code is what it was). An integer base that is not a
    power of two, raised to a non-negative integer power, is an exact
    integer when (bits in the base) * power <= 64 (`strada_xn_pow`):
    `15 ** 16` is 6568408355712890625, `3 ** 40` a double, as in Perl. In
    value context they are `strada_xn_box(...)` over the same StradaXN
    operands comparisons use; `expr_is_num_typed` no longer calls `/` of
    two int-typed operands a double. Element `/=` uses `strada_div_sv`;
    `$v /= E` on a plain variable is `$v = $v / E` (parser). VM:
    `vm_div_exact` / `vm_pow_exact` in the slow paths (inline integers are
    below 2**53, so the fast path cannot be affected); the constant folder
    leaves large quotients to run time.
  - **`num(EXPR)`**: the value as a double, the counterpart of `int(EXPR)`
    (parser: `num(` is a call; codegen `strada_new_num(emit_num_operand)`;
    VM `OP_CAST_NUM`). A `num` target or operand also keeps `/` and `**` in
    doubles: `my num $q = $a / $b`, `num($a) / $b`, `$a / 2.0`.
  - **A double prints as `%.15g`** on both backends (Perl). A positive
    whole-number double used to print as an integer (a rule from before
    unsigned integers existed): `2**53` as a double is now
    `9.00719925474099e+15`; exact integers (INT, unsigned) print in full.
  - **Element references follow the element, not the position.**
    `elem_ref_moved` (compiled; called from pop, shift, unshift, splice and
    the refill when any element reference exists) and `vm_elem_refs_moved`
    (VM; a list of live element references): a reference to a removed
    element takes its value and stops following, the ones behind it get
    their new index. Deleting a hash key does the same
    (`elem_ref_key_gone`). A weakened element reference follows too. (Weakening
    one: 2026-12-31, below.)
    Checked through `$$r`: `=`, `.=`, `x=`, `||=`, `+= *= --`, `s///`,
    `tr///`, `chomp`, lvalue `substr`: none changes a variable that shares
    the element's value.
  - **One rule for integers going into `int` storage, on both backends.**
    Untyped arithmetic promotes (IV -> unsigned -> double); storing the
    result in an `int` converts it: an unsigned value keeps its bits, a
    double saturates (NaN 0). Only arithmetic whose operands are both
    int-typed, and compound operators on an `int` variable with an integer
    right side, wrap at 64 bits. Compiled: `strada_int_arith_sv_slow` (a
    large or unsigned right side wrapped through a double), `strada_neg_i64`
    (`-$a` of an int-typed INT64_MIN as a value is the unsigned 2**63). VM:
    arithmetic wraps only before `OP_CAST_ASSIGN_INT`, which the compiler
    emits for int-typed `+ - *` into int storage (`vm_typed_int_arith`);
    `vm_to_int` / `vm_d2i_sat` saturate (they gave 0); tied-scalar `++` /
    `--` use `vm_int_step`.
  - **A unit built with `--no-hold-operands`, imported explicitly into a
    program with overloads or tie, is a compile error** (it was a warning).
  - **Found by the gate.** The refill releases the old elements last, in
    one step (`junk` in `container_refill`): dropping one can run a DESTROY
    that throws, and a refill abandoned half-way leaked. In a program with
    overloads, `/` and `**` on operands that may be objects go through
    `gen_overloaded_binary`, whose fallbacks are `strada_div_sv` /
    `strada_pow_sv` (they were doubles). The JIT's return fusion
    (`jb_return_after`) accepts `OP_CAST_ASSIGN_INT` like `OP_CAST_INT`:
    without that, VM bench_functions was +5%. `ncmp_xn_tree` gives up
    past 40 levels (a chain of thousands of `+` doubled the compiler's
    recursion depth).
  - **`strada_ssl_native(handle)`** (lib/ssl.strada, a C symbol): the
    connection struct behind an `ssl::` handle, for C code in other modules.
    Handles have been table ids, not pointers, since 8e46d0e; Cannoli cast
    them to pointers to reach the SSL_CTX and crashed on every TLS
    listener.
  - Tests: `t/bugfix_tests/container_assign_refills.strada`,
    `assign_value_before_subscript.strada`, `div_pow_exact_and_num.strada`,
    `elem_ref_follows_element.strada`, `int_storage_conversion.strada`;
    expectations changed in `assign_rhs_before_container`,
    `foreach_int_unboxed`, `sec_hold_destroy_with_overloads`,
    `sec_operand_freed_by_overload`, `sec_operand_held_overload_tie`,
    `arena_destroy_and_release`, `t/audit_r10`, `t/audit_r11`,
    `t/hold_artifact_test`.

- **Eighth pass (2026-12-20): operands run left to right.** C does not
  order the arguments of a call or the operands of an operator, and gcc
  runs them right to left (clang and tcc left to right, which is why the
  suite never showed it). Wherever the code generator put two operands
  into ONE C expression, the right one ran first under gcc:
  `my @x = (a(), b(), c())` called c, b, a; so did `[...]`, `{k => a(),
  j => b()}`, `fa() + fb()` on `int` / `num` functions, `$y[i()] . $y[j()]`,
  string compares and `x` of element reads, `A .. B`, and builtin
  arguments such as `substr($s, i(), j())`. `(shift(@q), shift(@q))` came
  out reversed. Mostly in programs without `try` (the cleanup-stack paths
  already used ordered temporaries). Found with three generated probes
  (about 1,400 one-statement forms, each operand a function that logs its
  name; gcc `-O0`, gcc `-O2`, clang and the VM compared). The VM was
  already left to right.
  - **Mechanism: `ord_open` / `ord_close`** (CodeGen.strada, "Operand
    order"). A site that emits several operands into one C expression
    brackets it and names the operands in the order they must run. When
    the order can be observed (an operand that is not `hca_rhs_pure`, and
    at least two operands that are not constants) the four operand
    emitters (`gen_expression`, `emit_int_operand`, `emit_num_operand`,
    `emit_xn_operand`) generate each named operand into a captured buffer
    and emit a temporary's name in its place; `ord_close` writes
    `({ T __oN_1 = LEFT; T __oN_2 = RIGHT; <the site's expression>; })`.
    The operand's text is exactly what the site would have emitted, so its
    C type (`StradaValue *`, `int64_t`, `double`, `StradaXN`), ownership
    and holds are the site's own. No run-time cost. `hca_rhs_pure` is
    conservative, so more statements change their C than can show a
    difference (`$a[$i + 1] . $b` with an untyped `$i`; every site in a
    program with tie or overloads). About 75 sites use it:
    list and hash literal constructors (`strada_anon_array_take` / `_owned`
    / plain, `strada_anon_hash` / `_mask_ph`), native `+ - * & | ^`, int
    and num comparisons, `/`, `**`, `strada_concat_sv`, `strada_sv_strcmp`,
    element reads (`container, index`), ranges, and two- and three-argument
    builtins.
  - **Rules for new codegen.** Two operand emitters whose output lands in
    one C expression (function arguments, `a OP b`) need `ord_open2` /
    `ord_open3` / `ord_open($cg, \@nodes)` before the expression's first
    emit and `ord_close` after its last. The bracketed text must be ONE C
    expression with balanced parentheses, its operands must be values (not
    assignment targets) that are evaluated unconditionally, and nothing
    emitted before them inside the bracket may need to run first. A site
    with its own temporaries must put a BORROWED operand in one too when a
    later operand has its own (`gen_binop_node_left_is_temp`: the right
    side was evaluated first whenever only it needed cleanup). Do not
    wrap a site that already sequences owned operands with cleanup pushes:
    the hoisted value would be evaluated before the push that protects it.
    `ord_open1` hoists a single operand (unused so far).
  - **Assignment order is Perl's: value, container, subscript.** The
    inline element-store sites name `(value, index)`; `gen_assign_pre`
    evaluates the chain that names the container before the last
    subscript (`$h{a()}{b()} = c()` runs c, a, b; it ran c, b, a).
  - **Nested reads.** `$h{a()}{b()}`, `exists(...)` and `delete(...)` of
    it evaluate the inner container before the outer key (they ran b
    first, under every C compiler: the key temporary was declared first).
  - **Literals inside `try` programs** (`__aa_el` / `__ah_val` paths): a
    borrowed non-constant element gets a temporary in its place too; it
    used to be read inside the constructor call, after every owned one.
  - **VM: a compound assignment whose right side deletes the element
    drops its update** (`$h{n} += f()` with f deleting `$h{n}`), as
    compiled code and Perl do; the VM stored it and re-created the key.
    (First done with `BUILTIN_VAL_SAME`, which also dropped the update
    when f ASSIGNED the element; since the tenth pass the element is read
    after f and `BUILTIN_ELEM_KEEPS` decides.)
  - **Perl reads operands late** (an operand that is a variable or
    element is an alias until the operator runs): done on both backends
    on 2026-12-21, see "Tenth pass". (This item used to say "not
    changed".)
  - **A local assigned by another operand of the same statement is held**
    (`hold_lw_scan` in the hold pre-pass, CodeGen.strada). `$x . ($x =
    f())`, `($x, $x = ...)`, `sprintf("%s%s", $x, ($x = ...))`,
    `$va[(@va = ()) ...]`: the read is a borrowed pointer and the
    assignment frees what it points at. Operand holding had ruled plain
    locals out ("no other code can reach it"); the statement itself can.
    Every write to a variable inside an expression is collected (`=` and
    compound operators on `$x` / `@a` / `%h`, `++` / `--`, `s///`,
    `tr///`, list assignment), keyed by sigil and name (`@x` and `%x`
    together: a hash slice names its hash with `@`); every read of such a
    variable in the expression gets `hold_lw` + `hold_need` and is emitted
    as `strada_hold_il(x)`, also where it is a container (`hold_emits`,
    `gen_assign_container`, `gen_array_target`). A read inside the value
    of the only write is consumed before the store (`$x = $x . "a"`) and
    is left alone. Unboxed `int` / `num` locals have nothing to hold.
  - **An assignment or removing builtin inside an expression is "code
    beside the other operands" in every program** (`hold_self_unit`:
    `=`, `delete`, `pop`, `shift`, `splice`, `undef`, `untie`, `release`,
    `free`). It counted only where a DESTROY might exist, so
    `$a[0] . shift(@a)` and `$a[0] . ($a[0] = f())` read a freed element
    in a program without one.
  - **How old these two were.** They needed no reordering: a new trigger
    in the hold matrix (`inl_*` / `inln_*`: the clobber written as
    `(do { ...; "v" })` in another operand, the victim a plain local) fails
    566 of 2,450 cases with the compiler from before this pass, under gcc.
    The first version of this pass (operands ordered, no local holds)
    failed 188, 28 of them new: gcc's right-to-left order had been hiding
    the left-operand cases and exposing the right-operand ones. The hold
    matrix covered only closures, overloads and tie as triggers, and a
    closure makes its victim a shared cell. None of the 288 benchmark and
    example programs generates different C from these two rules (HEAD
    against the commit before them). Compile time of the compiler's own
    source for the whole pass: 8.04 s -> 8.28 s. (A note here said
    `strada_runtime_tcc.h` does not declare `StradaXN`; the header does,
    what tcc lacked was the overflow builtins: see the ninth pass.)
  - Found here and fixed in the ninth pass: 4-argument `substr` on
    something that is not a variable, a builtin called with an extra
    argument, and the builtins that were still unordered.
  - Bootstrap trap: `$last` is not a variable name the frozen bootstrap
    accepts.
  - **Cost.** None by construction (a temporary per operand, the same
    work in a fixed order). Four benchmarks contain ordered temporaries
    (binary_trees, gc, hotpaths, oop); the gate shows nothing over 1%.
    Compiled bench_json reads +0.95% in the gate and is not a cost: its
    count takes one of a few fixed values depending on the PATH the binary
    is run from (heap layout), for the old compiler too. The same two
    binaries at six path lengths: identical three times (0.000%), the new
    one 1.75% lower three times, 0.95% higher under the gate's path. When a
    row of that benchmark moves by a round step, compare both builds at
    several path lengths before believing it.
  - Tests: `t/bugfix_tests/operands_run_left_to_right.strada` (52 forms,
    a program without `try`), `operands_run_left_to_right_in_try_program.strada`,
    `compound_assign_element_removed.strada`,
    `sec_local_assigned_in_statement.strada`,
    `sec_container_changed_in_statement.strada`;
    `t/operand_order_matrix/run.sh` (1,325 generated forms: gcc `-O0`, gcc
    `-O2`, clang when installed, VM, VM without JIT must log the same
    order; not part of the suite, run it after touching an operand
    emitter); `t/operand_hold_matrix` gained the `inl_` / `inln_` trigger
    (2,442 more programs; `MATRIX_STRADAC=/path/to/stradac` runs the matrix
    with another compiler binary).

- **Ninth pass (2026-12-21): hash copies, 4-argument substr, extra
  arguments, the last unordered builtins, tcc.**
  - **A hash variable given a value that holds a hash reference is a
    COPY** (the user's decision). `my %h = $r`, `%h = $r`, `my %h =
    $list[0]`, `my %h = $r // {}`, `my %h = \%other`, `my %h =
    $obj->config()`, a `?:` or a value-`do` of those, for locals,
    file-level and `our` hashes. Compiled code stored the reference itself
    in the variable (`s = r; strada_incref(s)`), so `$h{x} = 1` changed
    the caller's hash; the VM copied. The four fallbacks of the code
    generator that took "any other value" as the hash (`my hash`
    declaration, `%h = EXPR`, `our %h = EXPR` at file level and as an
    assignment) now pass it through `strada_ucall_hash`: a fresh plain
    hash nothing else holds is taken as it is (so is the target of a fresh
    reference to one: no copy for `my %h = {...}` or a builtin's result),
    a shared hash is copied, an array reference is read as pairs (the VM's
    rule), anything else is an empty hash (an undef source used to make
    the variable undef: a later store was lost). A method or closure call
    is marked for the same helper also when its kind is 0
    (`ucall_hash_source`). Not a parser rewrite to `%{EXPR}`: a first
    version did that and missed `$r // {}`, `$r || {}`, `&&` and
    value-`do`, and made `my %h = $aref_of_pairs` empty. Cost: one hash
    copy where there was an alias; write `$r->{k}` to work on the caller's
    hash. The generated C of 26 of 288 benchmark and example programs
    changes (a `strada_ucall_hash` around a builtin's or literal's fresh
    hash, which is taken without a copy). Outside sites (15 in Cannoli,
    s4, evilcrm; `my hash %dev = $devices[$i]` in the usb examples): the
    ones read are either read-only uses of the copy or calls to functions
    declared `hash`, which already went through the helper.
  - **4-argument `substr` on a temporary** (`substr(f(), 1, 2, g())`, a
    literal, an expression): string, offset, length and replacement are
    evaluated in that order, the range is checked ("substr outside of
    string") and the result is the part the replacement would have
    replaced. Compiled code fell through to 3-argument substr (no
    replacement expression, no range error); the VM evaluated the string
    last (`compile_substr_replace`: a first argument that is not a variable,
    element or dereference is evaluated first, into `__sr_tN`).
  - **A builtin given more arguments than it takes evaluates them**
    (`core::file_ext($p, next_id())` calls `next_id()`), after the call's
    own arguments. Handlers never look past their arity and there is no
    arity table, so `gen_expression_call` detects it: when the last
    argument has an effect (`bx_has_effect`: a call, assignment, `++`,
    `s///`, `tr///`) the handler's output is captured while the four
    operand emitters stamp the nodes they generate (`bx_track`,
    `gen_stamp`); a trailing argument none of whose nodes was generated is
    evaluated for effect in a statement expression around the call. A
    sweep of 709 files (examples, benchmarks, tests, lib, tools, both
    front ends) triggers it nowhere. NOT hca_rhs_pure as the test: it
    calls `\$x` and `our` variables impure, and `weaken($x)` /
    `refcount(\$o)` never generate their argument as a value (that first
    version evaluated them a second time in 8 files). Not covered:
    `defined(a, extra)` as a condition, and builtins emitted natively as
    integers. The extra arguments run AFTER the builtin, so
    `core::exit(0, f())` never calls `f` (the VM evaluates them before).
    Superseded 2026-12-21 ("Eleventh pass"): an extra argument to a
    builtin is a compile error on both backends. This path remains for a
    call the check leaves alone (below).
  - **Last unordered sites.** `set_byte`, `byte_substr`, `atomic_cas`
    with an owned first argument (their two integers were arguments of
    one C call), 3-argument `substr` / `substr_bytes` on a borrowed
    string, `socket_server_backlog`, `$h{"lit" . KEY} = VALUE` (value,
    then key) and `$x OP= E` on a boxed num variable
    (`strada_new_num(strada_to_num(x) OP E)`: `x` is read first).
  - **`$x += f()` where `f` assigns `$x`** on an unboxed `int` / `num`
    variable was left to C's unspecified order here (gcc and clang read
    `x` after the call, the VM before). Fixed in the tenth pass: the right
    side runs first on both backends.
  - **tcc.** `strada_runtime_tcc.h` is a wrapper around
    `strada_runtime.h` with `STRADA_TCC_MODE`; what broke tcc was
    `__builtin_add_overflow` / `_sub_` / `_mul_` in `STRADA_XN_ARITH`
    (tcc has no overflow builtins and took them for undeclared functions).
    Under `__TINYC__` the three helpers go to `strada_xn_arith_slow` for
    two integers. `make quick` and the stage-1 compiler had been falling
    back to gcc `-O0` since the exact-comparison work (the compiler's own
    source has such comparisons); they build with tcc again.
  - Tests: `t/bugfix_tests/hash_from_reference_is_a_copy.strada`,
    `substr_four_args_on_temporary.strada`,
    `builtin_extra_argument_evaluated.strada`,
    `builtin_operands_in_order.strada`;
    `t/leak_tests/test_hash_copy_substr_temp_extra_args.strada` (each new
    path, with a throw from every argument); five more forms in
    `t/operand_order_matrix`; `t/tcc_shared_test/run.sh` (exact arithmetic
    under tcc).

- **Tenth pass (2026-12-21): operands are read when their operator runs
  (the user's decision: follow Perl).**
  - **The rule (both backends).** An operand that is a scalar variable
    (`$x`) or an element of a variable (`$a[i]`, `$h{k}`, `$r->[i]`,
    `$h{a}{b}`) is read when the operator, call or list that it belongs to
    runs, after every operand of that same operator has been evaluated. So
    it sees what a later operand assigned: `$x . f()` with `f` assigning
    `$x` gives the new value, and so do `$a[0] + f()`, `$x == f()`,
    `($h{k}, f())`, `[$x, f()]`, `g($x, f())`, `join("-", $x, f())`,
    `push(@t, $x, f())`, `$x .. f()`, and a chain of `.` (one operator
    over all its leaves, as Perl's multiconcat). The subscripts of an
    element still run where they are written (`$a[i()] . f()` runs i, then
    f, then reads the element). A method's receiver is such an operand
    too: `$o->m(($o = X::new()))` calls `m` on the new object.
    Anything computed is a value of its own, taken where it is written:
    `uc($x) . f()`, `$x + 1 + f()`, `-$x + f()`, `"$x"`, a call's result.
    Operands still run left to right.
  - **Compound assignment reads its target after the right side**:
    `$x += f()`, `$h{n} .= f()`, `$a[0] *= f()`, `$x = $x + f()` use what
    `f` left in the target (Perl: 102 for 1 += f() with f storing 100 and
    returning 2). For an element, the container and subscript are
    evaluated first. The update is dropped when `f` removed the element
    (`delete`, `pop` of it), or moved or refilled the container's elements
    (`shift`, `unshift`, `splice`, `@a = LIST`, `%h = LIST`): Perl writes
    it into an element nobody holds any more. An `f` that only adds other
    elements (`push`, a new key) or pops a different one does not stop it.
    `||=` / `&&=` / `//=` read the target first, as they must.
  - **Compiled: every operator opens an ordering region.**
    `gen_expression`, `emit_int_operand`, `emit_num_operand`,
    `emit_xn_operand` and `emit_condition` call `ord_auto_open` (CodeGen.strada,
    "Late operand read") for a binary operator (not `&&`, `||`, `//`, a
    match), a range, a call (user function, method, closure; a builtin
    unless `ord_auto_skip_builtin` names it: those whose arguments are not
    all plain values evaluated once), `[...]` and `{...}`; `ord_auto_ops`
    lists the node's operands (the leaves of a `.` chain; the receiver
    first for a method call; `push` / `unshift` from their second
    argument). The region is the eighth pass's: when order can be observed
    each operand up to the last one with effects is generated into a
    temporary declared in front of the expression. What is new:
    `ord_hoist` leaves a variable or element operand (`ord_is_late_form`)
    in the final expression, which runs after every temporary, and claims
    its subscripts for temporaries of its slot (`ord_late_parts`); a site
    that sequences its own temporaries (`T l = LEFT; T r = RIGHT; op(l,
    r)`) is handed a temporary's name for RIGHT, so its LEFT is read after
    RIGHT has run, with no change to the site (about 80 such sites; a
    first version edited them one by one). An operand the site writes out
    more than once (two alternative branches of one C expression:
    `gen_user_call_cand`) is the same temporary every time (`ord_reuse`);
    an owned temporary that waits while a later operand runs is on the
    cleanup stack until the expression takes it (`ord_close` pops).
    Element compound assignment: `gen_hash_compound_assign` /
    `gen_array_compound_assign` evaluate the right side before fetching
    the element when it has effects, and ask `strada_hv_elem_keeps` /
    `strada_av_elem_keeps` (state taken before: `strada_*_elem_state`)
    whether to store. `StradaArray.move_gen` / `StradaHash.move_gen`
    (new, in what was padding) count shifts, unshifts, splices and
    refills. Scalar targets: the `our`, captured-`int`/`num` and `.=`
    generators evaluate the right side first; an unboxed `int` / `num`
    target uses `ord_open1` on its right side (C does not order
    `x = x OP f()`).
  - **Rules for new codegen.** A new node type with several operands that
    are all evaluated once, as values, belongs in `ord_auto_ops`; a
    builtin with an argument that is a target, a block or a test belongs
    in `ord_auto_skip_builtin`. A site must not generate an operand with
    effects twice and expect two evaluations.
  - **Known receiver types.** `$o->m(ARGS)` with ARGS assigning `$o`
    reads `$o` after ARGS: the class the variable was known to hold is not
    used for that call (`hold_lw` on the receiver node, checked where
    `known_types` is consulted: devirtualization, inlined accessors, the
    `isa` fold).
  - **VM.** `vm_lr_begin` / `vm_lr_end` (vm_compiler.c, "Late operand
    read"), called at the top of `compile_expr` and `compile_void_expr`
    and around the list initializers. For a node of the same kinds, when
    an operand that could be read late and can change (an element; a
    scalar variable that is global, captured, or written by a later
    operand: `vm_lr_var_at_risk`; a local that no closure, reference,
    sort block or tie in its function names is private,
    `vm_lr_var_private`) stands in front of an operand with
    effects, every other non-constant operand up to the last one with
    effects is compiled first, in order, into a hidden local (`__lrN`; a
    list-valued operand of a list consumer into `__lraN` through a
    one-item list node, so it flattens as it would have), and a variable
    node for that local stands in the operand list while the node is
    compiled (`vm_lr_hoist`, `vm_lr_swap_in` / `_out`). The element's
    subscripts are hoisted the same way. An operand list without that
    shape compiles exactly as before. The scan runs for every operator,
    call and list of a program: it works on the stack and allocates its
    state only when something is hoisted (zero-filling the 7 KB state per
    node cost 5% of a small program's compile). Compound assignment: a
    scalar target's right side with effects is hoisted (the `NI_ASSIGN`
    branch of `vm_lr_begin`) unless the target is a private local the
    right side does not write (`$sum += f($i)` compiles as before); an
    element target takes `BUILTIN_ELEM_STATE` before
    the right side and `BUILTIN_ELEM_KEEPS` before storing
    (`VMArray.assign_gen` now also counts shift, unshift and splice; the
    two builtins are one function outside `vm_exec_builtin`, whose frame
    every builtin pays for).
  - **A site that generates an operand without an operand emitter** (the
    `{...}` literal in a `try` program walks a literal value by hand)
    leaves it in the final expression: `ord_close` then finds an operand
    with effects that still carries the region's `ord_id`, and puts the
    temporaries of the later slots back into the expression as text
    (`ord_subst`), so they run after it. The two receiver nodes of a
    method call (`object`, `base_object`) are exempt (`ord_opt`): only
    one of them is generated.
  - **A method name held in a variable is read with the receiver**, after
    the arguments: `$o->$m(f())` with `f` assigning `$m` calls the new
    name (Perl).
  - **Where this still differs from Perl** (both backends agree with each
    other on all of these except the last):
    - the value of an assignment or `++$x` used as an operand is the value
      assigned, not the variable: `($x = 5) + ($x = 7)` is 12 (Perl 14);
      a `?:` yields a value, not its branch's variable;
    - an element that a FUNCTION called by a later operand removes or moves is
      read at its position when the operator runs: `$a[0] . f()` with `f`
      shifting `@a` reads the element that moved up (Perl: the element
      itself). Written in the operand (`($a[0], shift(@a))`) it is right since
      2026-12-31, below;
    - `$r->[0] . f()` with `f` replacing `$r` reads the new array's
      element (Perl: the old array's, if something keeps it alive);
    - a compound assignment whose right side does `unshift` is dropped
      (Perl follows the element to its new index);
    - `uc($x) . f()`: Perl itself reads `$x` late or early depending on
      the string's internal state; here it is always early;
    - a whole `@a` / `%h` as a list item next to code that changes it:
      compiled code flattens it when the list is built (sees the change),
      the VM where it is written. Older than this pass, not changed.
  - **Operand holding** is unchanged: a read that is at risk is still
    emitted as `strada_hold_il(V)`; it now happens after the other
    operands in the cases above.
  - Tests: `t/late_read_matrix/run.sh` (3,738 generated one-statement
    cases: 25 kinds of variable and element, each with a function, a
    closure or an inline block that assigns it in a later operand, in 79
    operator, list, call and compound-assignment forms; the expected
    output is Perl 5.38's, from a generated twin program; compiled at
    `-O0` and `-O2`, clang, VM with and without JIT, once without `try`
    and once with every statement inside one; before this pass 2,570
    cases differed compiled and 2,622 in the VM; not part of the suite),
    `t/bugfix_tests/operands_read_when_operator_runs.strada`. Expectations
    changed, each checked against a Perl translation where Perl defines
    the result: `compound_assign_element_removed`,
    `sec_local_assigned_in_statement` (all 16 forms equal Perl's),
    `operands_run_left_to_right` (two list forms),
    `sec_container_changed_in_statement`, `sec_file_level_holds`,
    `sec_hold_destroy_with_overloads`, `sec_operand_held_across_call`,
    `sec_operand_held_overload_tie`. `vm_destroy_passed_on_and_dropped`
    and `vm_destroy_child_outlives_parent` pass a copy
    (`c((do { $o; }), ($o = undef))`): a bare `$o` there now passes undef,
    as in Perl.

- **Eleventh pass (2026-12-21): a builtin given too many arguments is a
  compile error (the user's decision; Perl: "Too many arguments for ...").**
  Compiled code evaluated the extra arguments and went on (ninth pass); the
  VM threw "Undefined function: uc" at run time for unqualified builtins
  and evaluated them for `core::` / `math::` ones. Now both report
  `FILE:LINE: error: too many arguments to 'uc': expected at most 1, got 2`
  (`expected 0` for a builtin without arguments), every such call of the
  program in one run.
  - **The table**: `builtin_max_args($name)` (compiler/AST.strada), 607
    names with the most arguments each takes, written as a lookup
    function (names grouped by length and count, found with `index` in
    a literal). It was a hash built when the first parser started: 4.5M
    instructions at every strada-interp start (VM bench_startup +185%,
    the other VM benchmarks +1% to +2.5%); the function costs nothing
    until a call is parsed. A builtin that takes a list
    (`print`, `say`, `printf`, `sprintf`, `push`, `unshift`, `splice`,
    `join`, `reverse`, `sort`, `die`, `warn`, `tie`, `core::pack`,
    `core::path_join`) has no
    entry and is not checked. Made by measurement, not by hand: every
    builtin name was compiled with 1 to 8 arguments, once with a compiler
    patched to log which arguments the handler generated and once with
    marker literals looked for in the generated C; the two agreed on all
    but a few names read by hand (`weaken`, the `hash_get` family), and
    with the argument counts in `interpreter/vm_generic_builtins.inc`.
    When a builtin gains an argument, raise its count in the table.
  - **Where**: in the shared front end, so both backends have one rule.
    The seven argument loops of the parser (`name(...)` and `inherit(...)`) call `parser_note_call`, which
    notes a call written with more arguments than the table allows on a
    record shared by the program's parsers (`parser_bi`: modules, `${...}`
    interpolation, `s///e` replacements). `builtin_args_check($program,
    $file)` turns the notes into errors once the whole program is parsed:
    called from `parse_with_imports_hold` (every compile, `--check` too)
    and from strada-interp for a program file and for `-e` code (not the
    REPL or lib/Eval: they do not hold the whole program). `int(a, b)`,
    `num(a, b)` and `scalar(a, b)` were already parse errors. A program without such
    a call pays one hash lookup per call parsed (parse time of the
    compiler's own source unchanged; a first version that walked the
    finished tree added 22%).
  - **Left alone**: a call with an explicit spread. Calls the parser
    builds itself are not noted. (Until 2026-12-22 a bare builtin name
    the program also defines was left alone too: compiled code called the
    builtin and the VM the program's function. Closed: see "Compiler
    identity, reopened packages, builtin names".)
  - **Call sites it found** (all had an argument that was silently
    ignored): `examples/static_file_server.strada` passed
    `socket_server(0, $port)` and so listened on a random port;
    `setenv(NAME, VALUE, 1)` in one example and one leak test. Outside
    this repo: bz-strada `re::captures($s, $pat)`, sysync-strada
    `core::open($file, 577, 420)`.
  - **`core::path_join` takes a list** (found by the gate: the VM always
    joined `path_join("a/", "b/", "c")` and accepted `path_join()`;
    compiled code read the first argument only and rejected the empty
    call). The compiled handler packs any argument count other than one
    into a list literal for `strada_path_join`; the name has no table
    entry. Test: `t/bugfix_tests/path_join_list_arguments.strada`.
  - **`core::open_fd(path, mode, perm)`** (the user's request, after the
    sysync finding): the optional third argument is the permission bits of
    a file the call creates, less the umask, as in open(2) and Perl's
    `sysopen` (`strada_open_fd_mode`; the VM reaches it through the bridge
    table, where the two entries were added by hand because regenerating
    `vm_generic_builtins.inc` today changes 20 unrelated lines). Without
    it "w" / "a" / "rw" create 0644 and "wx" 0600, as before. A perm that
    is not a whole number 0..07777, or one given with "r", is -1 / EINVAL
    and nothing is created. Before, the only way to create a file with
    chosen permissions in one step was to change the process-wide umask.
    Test: `t/bugfix_tests/open_fd_permission.strada`.
  - Tests: `t/bugfix_tests/builtin_extra_argument_is_error.strada`,
    `builtin_extra_argument_all_reported.strada`,
    `builtin_argument_counts_accepted.strada`
    (`builtin_extra_argument_evaluated.strada` is gone).

- **Twelfth pass (2026-12-25): compiled against VM, three differences
  closed.** Found by probing the list of known differences; most were
  already closed.
  - **`$obj->name` without parentheses is a method call from the parser
    on.** It was a `NODE_FIELD_ACCESS` that the code generator turned
    into a call (`gen_expression_field_access`), after everything that
    decides list against scalar by the node's type had run: compiled
    `my @a = $o->list;` stored the count and `foreach (... $o->list)` ran
    zero times; both backends gave the count in `join(...)` and as a
    list item. The parser notes each such node that is not assigned to
    (next token not an `...ASSIGN`, `++`, `--`) in the shared record
    (`parser_bi`: `fa`), and `field_access_fix` (end of `parse_program`)
    turns the noted nodes into `NODE_METHOD_CALL` in place, unless the
    name is a field of some native struct (`sf`, plus the field maps of
    `$program->{"structs"}` for imported units). A struct field read or
    written is unchanged. VM consequence: `$h->key` on a plain hash now
    throws "Can't call method ... on unblessed reference", as compiled
    code and Perl do (OP_FIELD_ACCESS read the hash key); write
    `$h->{"key"}`. Not covered: the REPL and lib/Eval parse each input
    on its own, so a struct declared in an earlier input is not known.
  - **Nested int-typed `+ - *` as a value promotes at every step.**
    `$u * $v * 4` on `int` variables was `strada_int_mul_ii(native u*v,
    4)`: the inner step wrapped, so the value was 0 where the VM and
    Perl give 7.37869762948382e+19. `int_arith_nested` (CodeGen.strada)
    is 2 for an int-typed `+ - *` with such an operation as an operand;
    the three generators (`gen_binop_node_op_add` / `_sub` / `_mul`)
    then emit `strada_xn_box(emit_xn_operand(expr))`, and
    `emit_xn_operand` takes int-typed arithmetic as a tree (kind 5), not
    as one native int64. A lone operation is generated as before. Not
    past 40 levels (`xi_depth`).
  - **Int-typed `+ - *` into `int` storage wraps at every step, on both
    backends.** Compiled: `return EXPR;` in an `int` function is
    `emit_int_wrap_binop` (`gen_return_value`); it was the promoting
    path followed by a conversion (and with the change above would have
    been the exact path: bench_oop +29% until this). VM: only the last
    operation wrapped (the one in front of `OP_CAST_ASSIGN_INT`), so
    `my int $c = $u * $v * 4` stored 9223372036854775807 where compiled
    stores 0; `vm_int_wrap_prep` (called before the value of an `int`
    declaration, assignment or return is compiled) marks the inner
    int-typed operations (`int_wrap`) and `compile_expr` writes
    `OP_CAST_ASSIGN_INT` after each.
  - **Left as they are** (decisions for the user): a comparison of
    int-typed arithmetic (`$u * $v * 4 > 0`) is native and wraps
    compiled, exact in the VM (exact compiled would put an overflow
    check into every `$i + 1 < $n`); `(@x, do { push(@x, 3); 7 })` is
    `1,2,3,7` compiled and `1,2,7` in the VM and Perl; a temporary's
    DESTROY inside one statement.
  - Gate: bench_oop -1.87% and bench_closures -1.47% compiled, nothing
    over +1%.
  - Tests: `t/bugfix_tests/method_call_without_parens_is_a_list.strada`,
    `int_arith_nested_promotes.strada`;
    `interpreter/test/test_audit_r4_vm.strada` changed (plain hash).

- **Thirteenth pass (2026-12-26): bugs found by porting 45 Perl modules.**
  Reproducers were written by the porting agents; each fix has a test in
  `t/bugfix_tests/`.
  - **`my ($a, $b) = f();` / `($a, $b) = f();` call f in list context**
    compiled (`gen_statement_destructure` sets `want_list` on the call;
    `wantarray` was 0). Test `destructure_calls_in_list_context`.
  - **`{ k => [@x] }` / `[1, [@x]]` in a program with `try`**: the
    hand-built "new array, push each element" paths of the literal
    generators pushed `@x` as one value. They are used only when no
    element contributes a list (`anon_array_no_flatten`, CodeGenExpr).
    Test `nested_array_copy_in_literal_try_program`.
  - **`splice`'s replacement is a list** (both backends): only a whole
    `@x` / `@{$r}` as the single fourth argument is handed to the runtime
    as the list; anything else goes through `emit_list_elem_append` (VM:
    push or extend per argument), so `splice(@a, i, 0, [1, 2])` and
    `..., $ref)` insert ONE element. They inserted the referenced
    elements. Test `splice_inserts_reference_as_one_element`.
  - **`(LIST)[i]->m()` / `(LIST)[i]->{k}`** is `[LIST]->[i]` followed by
    the arrow (parser, list-slice branch); as a slice the method was
    called on an array. Test `list_slice_element_method_call`.
  - **`return;` in a function declared `array` / `hash`** is an empty
    array / hash (`bare_return_value`; VM `NI_RETURN_STMT`). It was undef,
    which the caller read as one item. Test
    `bare_return_in_array_function_is_empty`.
  - **`warn("text\n")`** prints one newline compiled (`strada_warn`).
  - **`core::exec_argv`** compiles (Semantic table, handler name).
  - **VM: `$0`** is the program's file (`__program_name` in the
    NI_VARIABLE case; compiled: the executable as invoked).
    **`core::flush`** returns 1 / 0 in the VM. **`STDIN == STDIN`** is
    true in the VM (a std handle's number is its stream's address).
  - **Anonymous functions and context.** `return reverse(LIST)` in an
    anonymous function is not marked scalar by Semantic (the VM never
    did). A `wantarray` call inside an anonymous function sets
    `anon_wants_ctx` on the program, which turns `ctx_methods` on:
    closure calls then state their context (it was always scalar
    compiled). Test `closure_call_context`.
  - **A BEGIN / END block may call its own package's private function**
    (Semantic took the caller for main). Test
    `begin_block_calls_private_function`.
  - **A NUL byte in an interpolated pattern** is written as `\x00`
    (`strada_split_pat_sv` at the three match / substitution sites; the
    engine takes a C string). Test `interpolated_pattern_with_nul`.
  - **VM: `A::B::f` when the module declares `package A_B;`**
    (lib/Digest/SHA) resolves (`resolve_vm_func_idx` tries the package
    with `::` as `_`; compiled code always found it by C name).
  - **File tests take their operand at named-unary precedence**
    (`parse_shift`): `-e $dir . "/x"` tests the joined path, as in Perl.
    It tested `$dir`. The linter's `file-test-precedence` rule is gone.
    Test `file_test_operand_precedence`.
  - **`-word => v`** is the string "-word" (parse_unary), and **a lone
    `(k => v)`** is a two-item list (it was one item, an array, on both
    backends: `my @a = ("k" => 1)` had one element). Test
    `single_pair_list_and_dash_word`.
  - **`capture(x)` with one argument** is a located compile error (it was
    invalid C). Test `capture_too_few_arguments`.
  - **strada-interp always sets `STRADA_USE_ARTIFACTS=0`.**
  - **Second commit (same day).** `strada -M` on a package with `port`
    and `_port`: the qualified alias of `port` (`Pkg__port`) is not
    emitted when a function of the unit has that C name (T40 in
    `t/separate_compile_test/run.sh`). VM: a literal above INT64_MAX
    stored in an `int` is converted (`infer_expr_scalar_type` no longer
    calls it int-typed), so it keeps its bits as compiled. VM: an
    exception from CLEAR / STORE / DELETE during `%h = LIST` / `@a = LIST`
    on a tied container is raised by `BUILTIN_TIE_ASSIGN` itself.
    `utf8::nfkd` / `nfkc`: the 33 characters whose compatibility
    decomposition has more than four code points come from
    `strada_norm_compat_long` (strada_runtime.c, generated with Perl's
    Unicode::Normalize, Unicode 15.0); the generated table holds four
    parts per entry. Tests `int_from_large_hex_literal`,
    `tied_assign_exception_at_statement`, `nfkd_long_decompositions`.
  - **Third commit (2026-12-26).**
    - **`m` and `s` take other delimiters** right after `=~` (and `m`
      after `!~`): `s|a|b|`, `s,a,b,`, `s!a!b!`, `s#a#b#`, `s{a}{b}`,
      `s{a} {b}`, `s(a)(b)`, `m|a|`, `m,a,`, `m{a}`. The set is qr's plus
      `,` (`lex_ms_delim_ok`); brackets nest; an escaped delimiter is that
      character, as in Perl (`m|a\|b|` is the alternation). Only in that
      position, so `m(1)` elsewhere is still a call. Lexer:
      `lex_read_match_delimited`, `lex_read_subst_delimited` over
      `lex_read_delimited_msg`; `expect_subst` is 2 after `!~`; both
      pre-scanners (`lex_pp_try_skip_quote_op`, the heredoc scan) know the
      forms. Strada::Source and the tree-sitter grammar already did. `tr`
      / `y` still take `/` only. Test `regex_other_delimiters`.
    - **`ref(\[...])`, `ref(\{...})`, `ref(\\$x)`, `ref(\func ...)` are
      "REF" compiled** (the VM and Perl said so; compiled said ARRAY / HASH
      / CODE). `strada_new_ref_to_ref` marks the reference
      `STRADA_SVf_REF_TO_REF` (bit 6 on a REF, shared with the INT-only
      BOOL); `strada_reftype` reads the mark before it looks through the
      chain. Only `\` applied to an anonymous array, hash, function or
      another `\` is marked: `\@a` and `\$x` are generated as before.
      Test `ref_of_reference_literal`.
    - **A frame names the file its function is written in** (compiled:
      `strada_stack_push_il` got the main file for every function, so
      `core::caller`, traces and Carp named the main file for module
      code; the VM named the module). Test `caller_file_of_module_function`.
    - **`(X) x N` where a list is wanted repeats the list**, for a single
      parenthesized item too: `join("/", ("s") x 3)` is "s/s/s" (it was
      "sss"). `ast_rep_list` (AST.strada) wraps the left side in
      `ast_add_array_elem` and, for list-taking builtins and user
      functions (`builtin_max_args` 0), in `ast_add_arg`; a scalar target
      is still string repetition. VM: `(LIST) x N` as a list item was the
      text `ARRAY(0x..)` for any list (`list_rep` flag in
      `vm_array_flatten_kind`, `vm_arg_list_cap`, `compile_expr`). Test
      `repeat_list_in_list_context`.
    - **A method call to a name that is only ever a private function of
      other packages is a compile error** on both backends ("method
      'secret' is private to package K and cannot be called from package
      main"). `private_method_check` (AST.strada, run from
      `builtin_args_check`) decides on names: the parser notes each
      `->name(...)` with its package (`mc` in the shared record); nothing
      is reported when a public function of that name exists anywhere in
      the program or when imported records are deferred. Private
      functions are still registered for dispatch, so a dynamic name
      (`$o->$n()`), a call without parentheses and `can()` still reach
      them. Tests `private_method_called_from_outside`,
      `private_method_inside_package`.
    - **VM, tied containers**: `@a = LIST` on a tied array calls
      `EXTEND(count)` before the stores (compiled and Perl did);
      `push(@{$h{k}}, v)` on an existing array no longer stores it back
      (a tied hash's STORE was called). The store-back is skipped only
      in programs that use tie (`g_vm_uses_tie`). Test
      `tied_array_assign_extend_and_push`.
    - **VM: `capture(x)` with one argument** is a compile error there too.
    - **Baseline rewritten** for this commit: VM bench_startup +1.61%
      (2,536,092 -> 2,576,949). Profiled against the previous commit from
      paths of equal length the difference is 18,070 instructions, 12,143
      of them `strcmp` in the dynamic loader (symbol lookups for the
      functions this change adds to the binary); the count moves by more
      than that with the binary's path alone. Once per interpreter start.
      `private_method_check` returns before building anything when the
      program has no private function (about 1,000 instructions).
  - **Fourth commit (2026-12-26, the user's "fix what remains").**
    - **A tied scalar passed as an argument is read once, on entry**
      (compiled; the VM always did, and it is what Perl's
      `my ($x) = @_` gives). It used to stay tied in the callee: every
      read called FETCH and an assignment called the caller's STORE (the
      2026-11 note "Assigning to a tied parameter STOREs into the
      caller's tied scalar" is no longer true). `gen_function`
      (CodeGenStmt.strada): in a unit with `uses_tie`, a `$` parameter
      that is not `int` is taken with `if (strada_scalar_is_tied(p)) p =
      strada_tied_scalar_fetch(p); else strada_incref(p);` (a boxed one
      the same way into its cell); such a parameter is never taken
      without a reference (`skip_wrap` 1 becomes 2). Only a unit that
      uses tie itself: a module object built on its own keeps a tied
      argument tied. Elements of a slurpy `array @p` are still the tied
      values (each is read when it is used). Test
      `tied_scalar_argument_read_once`.
    - **VM: a file handle or socket is closed at its last reference**, as
      compiled code does (it was closed at the next collection: a peer
      waited for end of input, and output written to a dropped handle
      was not in the file yet). `VMProgram.dtor_mode` 2: a whole program
      from a file that has no DESTROY but calls something that can make
      a handle (the parser notes call names containing open / socket /
      accept / pipe / unix_: `hnd` in the shared record) runs with the
      last-reference machinery on. `VM_DZ_TYPES` includes
      `VM_OBJ_FILEHANDLE` and `VM_OBJ_NATIVE_SV`; a handle wrapper is
      followed from birth (`vm_dz_track_handle`, at the six
      `vm_gc_init_hdr(.., VM_OBJ_FILEHANDLE)` sites and for a
      `STRADA_SOCKET` wrapped as a native value) and `vm_dz_kill` calls
      `vm_dz_close_handle`: fclose / pclose, or the runtime's close when
      the wrapper holds the value's only reference; in-memory handles,
      standard streams and a value another wrapper also holds are left
      to the collector. The wrapper's memory is still the collector's.
      In mode 2 closures and scalar references are NOT followed from
      birth (`g_dz_light`): a handle one of them holds is closed by the
      collector, later. In a program with a DESTROY (mode 1) handles are
      followed too. `vm_free` frees the `dz_un` / `dz_hm` / `dz_work` /
      `dz_stk` arrays (they leaked in every program with the mode on).
      Checked with `interpreter/test/dz_check` (775 programs, forced and
      unforced, JIT on and off: 0 failures). **Cost**: VM bench_data
      +3.25% (562,908,709 -> 581,175,316), the one benchmark that opens
      a file; baseline rewritten. Test `handle_closed_at_last_reference`.
    - **A method call records its line in the caller's frame** (compiled:
      only function calls did, so `core::caller` and traces had no line
      for a frame inside a method call). The parser stamps `line` on the
      call node; `gen_method_call_node` wraps the call in
      `(strada_stack_line_il(N), ...)` when the function tracks a frame.
      Test `method_call_line_in_trace`.
  - **Fifth commit (2026-12-26, the user's "fix all of the issues above").**
    - **`tr` and `y` take other delimiters** right after `=~`
      (`tr|a-z|A-Z|`, `y{lo}{01}`, `tr,o,0,`: `lex_read_tr_delimited`),
      and **`m{...}` / `m!...!` start a pattern anywhere** a word may
      start (`split(m{,}, $s)`; not `m!=` / `m!~`). The other `m`
      delimiters still need `=~` / `!~` in front: `m|`, `m,`, `m#`, `m(`
      mean something else after a name. Both pre-scanners know the forms;
      so do the tree-sitter grammar (also `,` for `m` and `s`; corpus
      sweep clean) and the Vim syntax file.
    - **`(my $t = $s) =~ s/a/b/` and `... =~ tr/a/b/` change `$t`**
      (both backends changed nothing; the VM's `s///` left `$t` empty).
      `ast_bind_assigned` (AST.strada, called where the parser builds
      the substitution / transliteration node): when the left side is an
      assignment to a scalar variable the node becomes
      `do { ASSIGN; $t =~ OP; }`.
    - **An array as a list item next to code that changes it** gives the
      elements it has where it is written (Perl, the VM):
      `(@x, do { push(@x, 3); 7; })` is `1,2,7` and `(@g, f())` with `f`
      pushing onto `@g` is `1,2,f` (compiled code flattened the array
      when the list was built). `hold_lw_target` counts `push` /
      `unshift` / `pop` / `shift` / `splice` as writes to their array;
      `array_flatten_kind` turns an `@x` item that carries `hold_lw` or
      `hold_need` (other code can run beside it) into the one-item list
      `(@x)`, an owned copy the ordering region evaluates in place. Cost:
      one extra array copy in such a list; a list without code beside
      the array is generated as before.
    - **A paren-less method call is in the private-method check**
      (`field_access_fix` notes the converted node in `mc`).
    - **Tied scalar arguments, the rest.** `tie_params` (CodeGenStmt):
      on in a program that uses tie and in any unit without `main()`
      (it cannot know what callers pass). A unit built on its own reads
      a tied argument on entry where the parameter is reference-counted
      anyway (the test is the header inline `strada_scalar_is_tied_il`);
      a leaf function, whose parameters are taken without a count, keeps
      the tied value (it cannot assign it). In a program that uses tie,
      a rest-of-arguments list (`array @p`, `...@p`) has its tied
      scalars replaced by their values on entry (`strada_args_detie`).
    - **`return f();` hands the caller's context on** (compiled; the VM
      did): `dyn_ctx_c` emits `__prev_ctx`, the context the returning
      function was called in, when that function's callers state their
      context (`fn_gets_ctx`: it is `dynamic`, calls `wantarray`, or is
      an anonymous function in a `ctx_methods` program). A function
      declared with another type that only passes a call on still gives
      its callee scalar context.
    - **A call that is an argument of a user call is made in list
      context** (compiled: `uc_list` on the argument, read for methods,
      closures and, in `gen_user_call`, functions; it was scalar, the VM
      list), and **`my %h = $obj->m()` calls the method in hash context
      compiled** (`wanthash`, as a function call there and as the VM; it
      was list context). Test `call_argument_and_hash_init_context`.
    - **Eight modules checked against the Perl modules** (HTTP::CookieJar,
      File::Slurper, Digest::CRC, MIME::Lite, Net::DNS against CPAN's;
      TOML against Python's tomllib on the 553 toml-test documents;
      Math::Random against a C xoshiro256** reference) and fixed where
      they differed: `crc64` was the wrong polynomial, MIME::Lite's
      default encodings were wrong, Net::DNS was largely rewritten.
      Redis was checked against a real server later that day.
    - **`Unicode::Collate`** (lib/Unicode/Collate.strada, table in
      lib/Unicode/Collate/Keys.strada, generated by
      tools/gen-unicode-collate-keys.pl from Perl's allkeys.txt, DUCET
      13.0.0): sort keys, comparison, sort, index / match / subst;
      1,149 expected lines from Perl's module, equal on both backends.
      The table is a module because `__FILE__` in a module names the
      main program's file. No Unicode::Collate::Locale.
    - **Library modules**: workarounds for the fixed bugs removed in 17
      modules (URI `_port`, SQL::Abstract `\[...]`, IPC::Open2 through
      `core::exec_argv`, Unicode::Normalize without its own table, ...).
    - Tests: `tr_other_delimiters_and_bound_assign`,
      `array_list_item_beside_change`, `private_method_without_parens`,
      `tied_slurpy_arguments_read_once`, `return_call_passes_context`.
    - **Open, the user's decision**: a temporary's DESTROY inside one
      statement.
  - **Sixth commit (2026-12-26, the user's "fix both of these").**
    - **Private methods by dynamic name and `can()`.** `$o->$name()`
      reaches a `private func` only from its own package or one related
      to it by inheritance, either way (so a base class can dispatch to a
      subclass's private handler); from elsewhere it throws "method 'x'
      is private to package K and cannot be called from package P", and
      `can` is 0. Compiled: `strada_method_mark_private` at
      registration, `STRADA_PRIVATE_GUARD` before a dynamic call (one
      test of `strada_private_any`, then a bit set over the names of
      private methods, then the lookup), `strada_can_from`,
      `strada_method_call_can`; `cg_caller_pkg_c` is the caller. VM:
      `VMChunk.priv_pkg` (`vm_compile_function` resets a chunk: keep the
      field), `BUILTIN_DYN_CALLER` before `OP_DYN_METHOD_CALL` / `OP_CAN`,
      emitted only when the program has a private function
      (`vm_private_denied`). Not covered: a literal `$o->x()` the
      compile-time check leaves alone because a public `x` exists
      elsewhere; `$o->$n("x")` with `$n` = "can" (says 1; the call is
      still refused); objects built before this change mark nothing.
    - **Comparisons of int-typed arithmetic are exact compiled**
      (`$u * $v * 4 > 0`, `$m + 1 > $m`, `<=>`, against a num or an
      untyped value too): `gen_int_cmp_checked`. Each `+ - *` step is
      native plus a test of the overflow flag (`strada_ovf_add` ...; tcc
      has its own); after an overflow the comparison is redone with
      StradaXN. No test when `int_expr_bits` bounds the tree below 2**62
      (literals, `length`, `size`, `% LITERAL`, `& LITERAL`); operands with
      effects or more than ten leaves use StradaXN throughout. An
      operand of `%`, `&` and the like still wraps, on both backends.
      Cost: gate rows of compiled benchmarks within 0.5%; loops of
      nothing but such a comparison and an add: 7 -> 9 instructions per
      iteration (about 0.1 ns), nested loops unchanged.
    - Tests `private_method_by_dynamic_name`, `int_compare_overflow`.
  - **Seventh commit (2026-12-26, the user's "do all of these" on the gaps
    of Nesso and Forma, and "fix the vm bug along the way").**
    - **VM: a `__C__` block leaves the program's objects alone.** The
      block works on StradaValue copies of the locals it names; writing
      them back rebuilt every container it was given from the copies.
      Nested objects got a second life: the collector ran DESTROY on the
      first one, which closed a DBI handle still in use; scalar and weak
      references inside a container lost their targets. `vm_run_cblock`
      (interpreter/vm.c) keeps the conversion memo of the way in
      (`g_conv_cb`; one memo for all the locals), seeds the way back with
      it, so a value the block was given comes back as the VM's own
      object, and then updates each container in place, only where it
      differs (`vm_cb_sync`, `vm_cb_same`). Containers are also written
      back when the block throws. A variable the block did not assign is
      not touched. The objects a running block was given are collector
      roots (`g_cb_spans`). A new object type in `vm_to_sv_depth` needs a
      memo entry there and a case in `vm_cb_sync`. Builtins called through
      the bridge still convert and copy, as before.
    - **VM: JSON true / false stay booleans** (they became 1 and 0):
      two immortal boxed integers, `g_vm_bool`, tested with `VM_IS_BOOL`;
      arithmetic and a conversion to `int` give plain integers.
    - **`substr`, `index`, `rindex` and `length` loops over a long
      non-ASCII string are linear.** Each call checked the whole text for
      valid UTF-8 again. Compiled: `utf8_is_valid_cached` keeps the answer
      in the position cache (`StradaUtf8Cursor.valid`). VM: it had no
      position cache; `VMU8Cur` is one, keyed by string object, data and
      length, valid until the next sweep (`g_vm_str_epoch`; anything new
      that frees string objects must call `VM_STR_EPOCH_BUMP()` first).
      Found on the way, compiled: the position cache was also used for the
      temporary text of an overloaded object, whose buffer has the same
      address every time, so `index($obj, ..)` could answer with another
      object's positions.
    - **DBI**: `in_transaction`, `do_direct` (a statement that cannot be
      prepared, such as SAVEPOINT on MySQL); `selectall_hashref` returns
      undef when reading a row fails (it returned the rows before it).
    - **Nesso rewritten** (lib/Nesso.strada; reference: its POD; run on
      SQLite and MySQL 8.0, the Postgres statements are checked as text). Every failure throws `Nesso: ...`, whatever RaiseError says:
      a failed statement, a rule that is not met, and an unknown column,
      option, rule, type, hook or relation (`update` used to skip unknown
      names silently). Nested transactions are savepoints, and a rollback
      also restores the records' state. Conditions, joins, aggregates,
      types, validation, hooks, soft delete, optimistic locking
      (`version`, opt-in), many-to-many, composite and uuid keys,
      `on_delete`, JSON, tables from the schema, and `Nesso::Migrate`. A
      model without types, rules or hooks skips that work: keep those
      tests (`_plain`, `_unchecked`, `_typed`) in the save and load paths.
      A database can end a transaction by itself (a MySQL deadlock, any
      error on Postgres): `_nesso_lost` on the DBI handle then makes every
      later statement and the commit throw; a program that caught the
      error used to commit only what came after it.
      Tests: `lib/Nesso/test_nesso_v3.strada`,
      `t/leak_tests/test_nesso_orm.strada`, and on MySQL
      `t/t_nesso_mysql.sh` (temporary databases `nesso_test_*` and a user
      that may touch only those, through the `mysql` client's default
      login): the v3 test again and `lib/Nesso/test_nesso_mysql.strada`.
    - **Forma, one engine**: `lib/Forma.strada` was rewritten (reference:
      `docs/FORMA.md`). `lex_template` (text to items) -> `build` (node
      tree) -> `execute` is the only path; `process_*`, `exec_*` and
      `helper_*` are wrappers over it. Expressions (`parse_or` ...
      `parse_operand`) serve `#if`, arguments, filters and `[...]`
      indexes; every built-in helper is one branch of `builtin()`, and a
      filter is the same helper with the piped value first. Mistakes throw
      `Forma: NAME line N: ...`; only a missing variable is silent. A
      child scope copies its parent's variables and carries `"@scope"`
      (`up`, `root`, `lv`, `kv`, `item`), which `set_var` follows
      outwards; partials have no `up`. Safe mode: `annotate` follows the
      HTML and JavaScript of the literal text once per template and
      starting state (the cache key of `get_ast`) and stamps each output
      node with its place (`m`, `q`), which `emit` escapes for; branches
      must end in the same place (`st_join`). Tests: `forma_engine`, `forma_partials_and_api`,
      `t/leak_tests/test_forma_engine.strada`.
      Templates inside the program (optional, the user's request):
      `tools/strada-forma DIR -o lib/Pages.strada` checks every template
      (`Forma::check`: structure, partials named outright) and writes a
      module whose `import` calls `Forma::add_template(NAME, TEXT)`;
      `load` / `template_exists` look there before the directory. The
      program decides with `#ifdef` around `use Pages;`. Texts with
      non-ASCII characters are written as `core::pack("a*", "...")`,
      because a file is read as bytes. Text only: parsed at first use.
      Test: `t/tools_test/run.sh`; man page `docs/strada-forma.1.md`.
    - Tests: `vm_cblock_leaves_objects_alone`, `vm_json_booleans`,
      `utf8_cursor_and_temporaries`.
  - **Eighth commit (2026-12-26): bugs found while writing the application
    modules.** Tests in `t/bugfix_tests/`.
    - **`$s .= f(...)` appends in place** (compiled). Every append whose
      right side is a call copied the whole string, so building a text in a
      loop was quadratic (320,000 appends of one byte: 1.4 s, now under 0.02 s).
      `gen_assign_node_variable3` evaluates the right side, then calls
      `strada_concat_slot_inplace`. Test `append_call_result_in_place`.
    - **A slice where one value is wanted is its last element**:
      `int((f())[2])` was the number of elements (compiled) or an address
      (VM). `builtin_takes_values` (AST.strada) names the builtins whose
      slice arguments are marked `scalar_ctx`; subscripts and `@{(f())[1]}`
      too (`ast_slice_scalar`). Test
      `slice_is_last_element_as_argument`.
    - **`splice(...)` as a list item gives its elements**, and its last
      removed element as an operand (`sem_rev_scalar`, `vm_rev_scalar`).
      Test `splice_and_slice_in_lists`.
    - **`({})` / `my @a = {}` is one empty hash**; only `()`
      (`is_empty_list`) is the empty list. Test `array_of_one_empty_hash`.
    - **A local named like a file-level variable, in a function with a
      `__C__` block**, keeps its C name (it was renamed and the block used
      the global). Test `cblock_local_named_like_a_global`.
    - **`??/` in a literal** reached C as a trigraph: a `?` after a `?` is
      written `\?`. A new literal writer must do it too. Test
      `string_literal_trigraphs`.
    - `num(EXPR)` as an argument leaked; `move_gen` was not set in malloc'd
      containers (valgrind reports, no wrong result); `core::close` in a
      `finally` block printed "sys:: is deprecated".
    - **`while (/re/g)` over a long non-ASCII text** checked the whole text
      for valid UTF-8 at every match (464 KB: 3.5 s, now 0.01 s;
      `utf8_is_valid_cached`, VM `vm_u8_cur`), and VM `core::byte_index`
      copied its string. Test `long_utf8_match_loop`. `JSON::PS` strings
      are read in runs, not character by character.
    - VM: `$x = $a + $a + $a` on `int` variables wraps as compiled (only
      `my` did), as do the operands of `& | ^ << >>`; `core::slurp` reads
      `/proc` files. Tests `int_arith_in_bit_operand_wraps`,
      `slurp_proc_file`.
  - **Ninth commit (2026-12-26): names inside packages** (found converting
    Cannoli to modules). `package_names_fix` (Parser.strada, end of
    `parse_program`, so both backends) works on the calls and `\&NAME`
    nodes `parser_note_name` kept.
    - **A bare `f(...)` / `\&f` in package P is P's own `f`** (or one P
      imported by name) when package main has an `f` too. It silently
      called package main's, on both backends: Semantic, the code generator
      and the VM all try the bare name first. The node is renamed to
      `P::f`, only when both exist; other calls are untouched.
    - **`func main` in a package** is `P::main` when the program has a main
      in package main, in a module object, and in a `use`d module unless it
      is the only main there is (`package_main_fix`). A file whose one main
      stands in a named package still starts there.
    - **`func P_C_f` in package P::C of a `use`d module is `P::C::f`**, as
      in one file or an object (`load_module`); `P::C::P_C_f(...)` still
      reaches it. A module with both `f` and `P_C_f` is an error, as it
      was in one file.
    - Test: `t/separate_compile_test/run.sh` T41,
      `t/bugfix_tests/package_function_before_main.strada`.
  - **Tenth commit (2026-12-26): map blocks.** The value of a `map` block is
    an item of the result list (`array_flatten_kind` /
    `vm_array_flatten_kind`, asked before the block's last expression is
    generated): `map { f($_); }` calls f in list context and flattens its
    list (it was called in scalar context: the count), and in the VM a
    scalar, element or call holding an array reference is one element
    (`vm_map_value_kind`; `map { $_; } @refs` flattened the arrays).
    (`C ? f() : g()` in a list: fourteenth commit.) `core::tcsetattr` leaves out what its hash
    does not name (a missing key was 0, so writing back `tcgetattr`'s result
    set the speed to 0); `core::ioctl` passes the argument's whole word.
    Test: `t/bugfix_tests/map_block_value_is_list_item.strada`.
    Also: beside a `...spread` the other arguments of a method, SUPER,
    dynamic or closure call are items of the same flat list
    (`m(...@a, @b)` passed `@b` as one argument on both backends); `$10` to
    `$255`; `{ ($c == 1) ? (k => 1) : () }`. VM: spread in `$o->$name(...)`,
    `core::readdir` failure is undef, `core::fnmatch` as compiled (`*` stops
    at a slash), `scalar(keys(%h))` does not build the
    list, private functions of other packages are refused.
    `IO::Socket::SSL::close` after a write ends its half and reads until the
    peer closes (2 s at most): unread TLS 1.3 tickets made the system reset
    the connection and a slow peer lost data (`t/http_tls_test`).
  - **Eleventh commit (2026-12-27)**, bugs found writing pacco packages.
    `...%h` as an argument of a method, dynamic-name, SUPER or closure call
    passed nothing compiled (the four spread sites now ask `hash_list_arg`,
    as function calls did). VM: the list of `core::unpack`, `captures()` and
    `glob` fills scalar parameters (`vm_arg_list_cap`). `=encoding` starts a
    POD block. A builtin's missing argument is a located Strada error for
    every builtin: a handler asks `gen_expression` for the node that is not
    there, and `gen_missing_argument` reports it against the call being
    generated (`bi_call`); checked by compiling 1,402 calls with too few
    arguments, of which about 250 used to reach gcc. The VM does not report
    these. `--split-main`: `$_` in a function outside shard_00 did not link.
    Tried and dropped: spreading `use`d modules' functions over the shards
    (Cannoli, `-O0`: 18 s to 20 s; less memory, 432 MB to 365 MB).
  - **Twelfth commit (2026-12-27): unsigned bits** (the user's decision:
    follow Perl). `& | ^ ~ << >>` give 64 unsigned bits unless every operand
    is declared `int`; then they are signed as before (`>>` keeps the sign).
    Literals alone are unsigned (`~0`). `bit_typed` / `bit_op_signed` /
    `bit_width` (CodeGen.strada) and `vm_bit_typed` / `vm_bit_signed` /
    `vm_bit_width` (vm_compiler.c) are one rule written twice: change both.
    It goes by declarations only (`my` / `our` / file-level / captured
    variables, functions, a few builtins), never by what the code generator
    happens to infer. An unsigned result known to fit 63 bits (`$x & 0xFF`)
    is still a native int. `%` takes operands above INT64_MAX as unsigned
    (`strada_mod_u`, VM `vm_mod_big`). `unpack("Q")` / `"J"` are unsigned.
    `uint8`..`uint64` declarations are enforced since the twenty-first commit. Two bugs fixed on
    the way: `can("name")` could say 0 for a public method when some private
    method's name hashed alike (`is_private` was not initialized), and
    `return f();` in an `array` function kept only the count for a scalar
    caller when f returned one value. Test: `t/bits_test/run.sh` (expected
    output from Perl 5.38).
  - **Thirteenth commit (2026-12-27): the known-bugs list.** Tests in
    `t/bugfix_tests/`.
    - **`our int` / `our num` and file-level `my int` / `my num` convert what
      is stored**, as locals do (`our int $n = "7x"` kept "7x"). Compiled:
      `our_types` / `our_set_open` / `gen_typed_rhs` (CodeGen.strada),
      `strada_global_set_int_cstr` / `_num_cstr`; every store to a registry
      variable must go through `our_set_open`. File-level `my` is in the
      type tables locals use (`file_int_vars`, `reset_type_vars`). VM:
      `global_scalar_type(key)` before each `OP_STORE_GLOBAL`. `.=` on any
      int / num variable converts too (`typed_append_to_assign`).
    - **VM: `.=` on an element, a captured or a package variable appends in
      place** (it copied the text each time). `vm_append_in_place` grows a
      `VMStrBuf` whose `shared` flag is clear; whatever reads the value sets
      the flag (`vm_val_copy`, the element loads). A new way of reading a
      string without either must set it:
      `append_never_changes_a_copy` tries 339 ways. (`$$r .= x` and
      `$h{k} = $h{k} . x` too since the sixteenth commit.)
    - **VM**: a function defined twice is a compile error, and so is a
      builtin's missing argument (`interpreter/vm_builtin_min_args.inc`,
      written by `tools/gen_builtin_min_args.py`: run it after adding a
      builtin). Program files only, not the REPL or eval.
    - `scalar(keys(%h))` restarts `each` (compiled: `strada_keys_count`).
      Shifts by a negative count shift the other way (`strada_shl64` ...).
      Forma safe mode: `{{upper (escape x)}}` escapes once.
    - Found on the way: `my @l = %{$r}` was empty compiled; `our @z = @{$r}`
      shared the array; `my ($k, $v) = %h` took nothing; `local $x = $x . "a"`
      did not see the old value; `local @l;` lost a later push and
      `local @l = @{$r}` shared the array; `local %h` did not parse. `local`
      of an array or hash is rewritten in the parser (`local_container_init`).
  - **Fourteenth commit (2026-12-27): `C ? f() : g()` in a list**, on both
    backends: a list item, an argument (function, method, closure),
    `map` / `grep` / `sort` / `reverse` input, `my ($a, $b) = ...`. The
    chosen call runs in list context and its list flattens; it was one
    value. Two forms: `tern_light` (VM `vm_tern_light`; every branch one
    plain value or a call that may return a list) keeps the `?:` as it is
    and marks its calls (`uc_ctx`), so the result is checked when it has
    run, as a plain call's is; anything else becomes list literals
    (`sem_tern_as_lists`). A new kind of plain value belongs in both
    `tern_light_part` functions. An `f(C ? g() : "")` costs the check a
    plain `f(g())` has (about 30 instructions compiled). VM: `c::memcpy` / `c::memset` / `c::ptr_to_str_n` with a
    negative length crashed (it was SIZE_MAX); they follow the runtime
    now, results included. Tests: `ternary_call_branches_in_list`,
    `sec_ffi_lengths_and_callbacks` (now also in the VM).
  - **Fifteenth commit (2026-12-27).** (1) `wantarray` by position: a
    function declared int / num / str, or whose every `return` is one
    value, saw scalar context in most lists. The parser marks the calls
    that stand where Perl gives list context (`list_pos`;
    `ctx_mark_program` in AST.strada, end of `parse_program`), only in a
    program that calls `wantarray` / `wanthash` or links a unit that does;
    both backends read it for the calls no list consumer marks. A new list
    form must be added to `ctx_mark_walk`. Test: `wantarray_by_position`.
    (2) VM: `f(1, $o->m())` puts its arguments on the stack as any call
    does and packs them only when one came back as a list
    (`BUILTIN_ARGS_PACK`, functions with fixed parameters): about 1950 ->
    850 instructions. Test: `vm_call_argument_direct`.
  - **Sixteenth commit (2026-12-27).**
    - **Three Perl rules, both backends.** `return %h` read as one value is
      the number of keys. A function DECLARED `hash` still gives the hash
      (`my $res = LWP::get(...)`): compiled `strada_ret_hash` marks it
      (`STRADA_SVf_HASH_DECL`, cleared by `strada_ret_list`), VM
      `BUILTIN_RET_LIST` kind 9. A slice of an empty list is empty
      (`list_slice` on the node, `(@a)[0]` included; `@a[0]` is not one).
      The last key of an odd list gets undef in every hash initializer
      (`ast_hash_one_value` for `my %h = ("z")`); `hash %p` parameters still
      throw. Test: `hash_return_odd_list_empty_slice`.
      A builtin's hash passed on (`return core::stat($p);`) is one value
      (`strada_ret_builtin`). A closure run by a thread, a task or a host has
      no caller context (VM `call_context` 3): its list comes back whole, as
      compiled. Test: `await_returned_list`.
    - **Appends in place everywhere.** Compiled: `our` variables
      (`strada_global_append_cstr`) and `$$r` (`strada_deref_append`,
      element references included). VM: `$$r` (`BUILTIN_SREF_APPEND`). Both:
      `X = X . A . B;` on a package variable, element or `$$r` is
      `X .= A . B;` (`ast_mark_self_cat` marks it, `self_cat_to_append` /
      `vm_self_cat_to_append` rewrite it; quiet operands only, not with tie
      or overloads). Only statements: `my $y = ($g .= "x")` copies. In the VM
      an element and a reference to it hold one unshared text; whatever
      takes the element out of its container must mark it shared
      (`vm_elem_refs_moved`, `vm_sref_elem_readsync`). Test:
      `append_through_refs_and_globals`.
    - **REPL and eval check calls** as a program file does (wrong argument
      counts, private methods, a function defined twice in one input).
      `g_vm_check_calls` is off for the functions of earlier inputs, which
      are compiled again each time and may call something redefined since.
      Tests: `eval_reports_call_errors`, `repl_call_errors`.
  - **Seventeenth commit (2026-12-27): `$$r` and element references.** `$$r`
    is a late operand like `$x` (`ord_is_late_form`, `vm_lr_late_form`): `$r`
    is read where it is written, the variable it refers to when the operator
    runs. `$$r OP= E` reads the target after E; `$$r = E` and `@{$r} = E` run
    E before reading `$r`. References to an element that has left its
    container (shift, pop, splice, delete, `@a = LIST`, `@$r = LIST`) share
    one variable from then on: compiled a cell, as `\$x` has
    (`elem_ref_new_cell`; writing through the reference used to change the
    value `shift` had returned, and an object lost its `DESTROY`), VM
    `vm_elem_ref_join` and `vm_elem_refs_hash_cleared`. A new way of emptying
    a container must call `ELEM_REF_MOVED` / `ELEM_REF_KEY_GONE` or the VM's
    twins first. VM: calls that JIT code makes through a run of its own (the
    callee is not compiled yet) destroy objects at once, as direct calls do
    (`vm_jit_execute_call`, `VM.dz_base`). `strada-interp` on
    `stack_overflow.strada` ends in SIGSEGV with a message, as the compiled
    program does: the test recurses for ever with the limit off. Tests:
    `removed_element_object_and_ref`, `vm_destroy_while_jit_warms_up`,
    `deref_operand_and_detached_refs`, `t/late_read_matrix` (`$$r` rows).
  - **Eighteenth commit (2026-12-27).** (1) `keys` / `values` / `split` /
    `sort` / `map` / `grep` where one value is wanted are written as
    `scalar(...)` by the parser (`ast_count_operand`, `ast_count_cond` in
    AST.strada): operands, conditions, subscripts, range ends, compound
    assignment. In the VM `keys(%h) == 2` compared an address and
    `if (keys(%empty))` was true. The right side of `&&` / `||` is counted
    only inside a condition. A new operator or condition form must call one
    of the two. (2) A reference's
    address, in text and numbers, is the slot it refers to: for `\$a[i]` the
    element's place in the container, so a store does not change it (compiled
    `STRADA_REF_ADDR`, VM `vm_sref_slot`); growing the container does.
    `ref(\$a[i])` is REF when the element holds a reference. That code is
    reached through pointers `elem_ref_register` sets: called directly from
    `strada_to_str` it was linked into every program, and the extra 8 KB
    changed gcc's inlining (bench_binary +1%). Tests:
    `list_operator_as_count`, `reference_identity_elements`.
  - **Nineteenth commit (2026-12-27): `A && LIST`, `A || LIST`, `A // LIST`
    where a list is wanted** give the list when the right side decides, and
    A as one item otherwise. The front end turns such a node into a `?:`
    (`ast_logic_to_tern` in AST.strada, called from the list-position walk
    `ctx_mark_pos`) whose condition is A, evaluated once into the temporary
    `lg_name` that the other branch (a NODE_C_TEMP) reads; everything that
    holds for a `?:` in a list then holds for it. The walk visits only
    functions the parser marked (`has_lg`). `return A && LIST;` becomes an
    `if` with two returns (`parser_return_logic`). Fixed with it, both
    backends unless named: `my ($x) = ONE VALUE` (undef), `return @a[1, 2]`
    in a list, `sort(@a), 0` (sorted the 0 too), `C ? (5) x 3 : 0`,
    `{ ($c && %h), k => 1 }`; compiled: file-level `my @a = (f())`; VM:
    `@h{...}` of a package hash, `my @a = $x || [1, 2]` (copied the
    array). Tests: `t/logic_list_test/run.sh`, `logic_operator_list`.
  - **Twentieth commit (2026-12-27): a reference is one value everywhere.**
    `my ($a, $b) = $ref` gives `$a` the reference, and `my @a = [1, 2]` /
    `my ($a, $b) = [1, 2]` one element; both unpacked the array
    (`ast_destruct_one`, `ast_array_one_value` in AST.strada; write
    `@{$ref}` or `(1, 2)`). A builtin's array reference
    (`my ($r, $w) = core::pipe()`) is still read as the list. `return
    reverse(LIST)` (ret_form 9) gives a list caller the reversed list and a
    scalar caller the text reversed: compiled the list travels with
    `STRADA_TAIL_REV` behind its last element and `strada_ucall_scalar`
    builds the text; the VM asks `BUILTIN_RET_LIST` kind 10 and runs one of
    two forms. So `say(rev("abc"))` prints "abc", as in Perl: declare `rev`
    `str` for a string function. `return splice(...)` likewise. The suite
    prints a delegated script's failing lines. Tests:
    `one_reference_is_one_value`, `return_reverse_by_context`.
  - **Twenty-first commit (2026-12-27).**
    - **(f57c6cb carries the message of c180c45 by mistake: it is the
      twentieth commit.)**
    - **Temporaries live until their statement ends** (Perl; both backends):
      an object only an expression uses. An `if` condition's live until the
      whole `if` is over, a loop condition's until the body starts.
      `tk_mark_program` (AST.strada, end of `parse_program`) marks such
      calls (`tk`), only when the program has a DESTROY, links units, or has
      no `main()`. Compiled: `strada_tmp_keep` puts the value on the hold
      stack with bit 1 set; scopes inside the statement end with
      `strada_tmps_free_scope` (`tm_scope_end`), which leaves those. A new
      scope inside an expression must use `tm_scope_end`, not
      `strada_tmps_free`. VM: hidden locals `__tkN` (`vm_tk_hold`,
      `vm_tk_release`), in programs with a DESTROY. Kept differences: what a
      `return` expression used goes when the function returns (Perl: when
      the caller's statement ends); Perl's C-style `for` and `do ... while`
      keep a condition's temporaries one step longer; the objects of one
      returned list go first to last where Perl goes last to first.
    - **Sized integers keep their range** (`sz_program`, AST.strada): stores
      to a scalar declared `uint8` etc. are rewritten as
      `core::int_fit(VALUE, KIND)`. Runs only when such a type is named.
      A new way of storing to a variable must be added to `sz_walk`.
    - **`return (LIST) x N`** by context (ret_form 10, `ret_one` on the node;
      `strada_ret_list_rep`, `STRADA_TAIL_REP`).
    - **`return (A, LAST)` read as one value** gives LAST read as one value:
      the count of a map, grep, keys, values, split, sort, `@$r` or hash, the
      text of a reverse (`parser_ret_last`: LAST goes into a variable of its
      own, `ret_tail` on the return node is what the VM computes;
      `STRADA_TAIL_REVN`). A call there still gives its last element.
      `reverse(f(), g())` with several calls gave references (compiled), and
      `my @a = (reverse(LIST)) x N` the reversed text (VM).
    - **A range where one value is wanted is a compile error**
      (`ast_range_one`). `sort` there is still the count (Perl: undefined).
    - **VM**: in a program with `try` / `throw` only a function that calls
      itself is a tail call, so traces have every function, as compiled.
    - **Kept**: a builtin that returns an array reference is a list
      (`my ($r, $w) = core::pipe()`), as Perl's own builtins are.
    - Tests: `statement_temporaries_destroyed_late`, `sized_integers_wrap`,
      `return_repeated_list`, `range_as_one_value`,
      `vm_trace_keeps_returning_function`,
      `return_list_last_item_as_scalar`, `reverse_of_calls`.
  - **Twenty-second commit (2026-12-28): the audit** (values and builtins,
    OOP / closures / exceptions, front end, memory; about 130 findings).
    Tests in `t/bugfix_tests/`, `t/perl_forms_test/run.sh` (93 forms, expected
    output from Perl 5.38: add a case to `cases.txt` and run `gen.py`). The
    front end's part is the entry "Front end audit" below.
    - **`{ k => LIST }` spreads the list** (the user's decision: as Perl and as
      `%h = (k => LIST)`): `ast_hash_value_is_list` decides by the form of the
      value (`@a`, `%h`, a slice, range, `(1, 2)`, map / grep / sort, keys ...).
      `\@a` or `[@a]` stores a reference. A CALL gives its list too
      (2026-12-28, the user's decision): `{ k => f() }` with f returning
      (1, 2, 3) is `{ k => 1, 2 => 3 }`, and `return;` leaves the key without
      its value. Compiled: `anon_hash_lists` (CodeGenExpr) decides: a list by
      its form builds the whole list (`strada_anon_hash_from_list`), a call is
      looked at when it has run (`gen_anon_hash_cand`; the ordinary literal
      when no list came back). VM: `vm_hash_lists`, `BUILTIN_HASH_LIT`. Cannoli's
      `Proxy::streamed` (declared `hash`, used as `{"res" => ...}`) was the one
      dependent in the user's projects.
    - **Reading `$s->{k}` / `$s->[i]` from a string, a number or a wrong
      reference is an error** (`exists`, `delete`, slices too); undef still
      reads as undef. Compiled: the failing branch of the header inlines calls
      `strada_read_denied` (`STRADA_RD_HV`, `strada_deref_array_rd_il`,
      `strada_deref_hash_rd`); generated code that only PROBES a value keeps
      `strada_deref_array`. C compiled with `-DSTRADA_LENIENT_READS` (the
      runtime, the VM, stradac, the interpreter front end, lib/Eval.o: they
      look at tree nodes of any kind) reads undef. VM: `vm_store_denied`, which
      also follows a reference to a variable that holds a container, as the
      compiled runtime does (`$r = \$h; $r->{x}`; Perl: an error).
    - `scalar($o->m())` was 0 compiled when m returns one plain value.
    - **Overloads**: an operator the class does not define is an error when the
      class has no `""` / `0+` / `bool` and no `"fallback" => 1`
      (`overload_denies`, VM `vm_overload_denies`; it worked on the address).
      `overload_no_method_fix` (Parser) turns dispatch on for every operator
      only in a program with such a class. With a conversion the value is used
      (Perl: an error without `fallback`). An operator name nothing dispatches
      (`"+="`) is a compile error. `abs` uses `neg`; `++` / `--` use `+` / `-`.
    - **`return (A, f());` read as one value** gives what f gives one
      (compiled: `strada_ucall_item_last` notes it, `strada_ret_list_lastcall`
      uses it; VM: `ret_one`). `return core::unpack(...)`: the first value.
    - **A `finally` that holds a `try`** was skipped, or its inner `finally` ran
      in its place, at the second `return` / `next` / `last` of the body
      (compiled, `emit_try_unwind_to`).
    - **Expression forms**: `map({...} LIST)`, `my ($a, undef, $b) = LIST`,
      `X or return / next / last`, bare `s///`, `\N{U+HEX}`, `$o->$code(ARGS)`,
      `\@{$h{k}}` creates the array, `push` gives the new length.
    - A `map` / `grep` / `sort` over ONE scalar has one item, whatever the
      scalar holds; `last` / `next` outside a loop is a compile error.
    - Array elements are destroyed last to first, as Perl does.
    - **A store into something that is no container** (`$s->{x} = 1` with a
      string in `$s`, `$h{k}[0] = 1`) throws `Can't use string ("abc") as a HASH
      ref` / `Not a HASH reference` (`store_container_check`, VM
      `vm_store_denied`). `deref_set` on an array or hash: "Not a SCALAR
      reference".
    - **Memory** (compiled): operands are released when their own `0+` / `""`
      handler or FETCH throws; freeing a parked green task released a
      temporary at a wrong address; an exception from a DESTROY no longer
      replaces the one being unwound. VM: loops that run interpreted collect
      garbage; parked tasks are freed with their loop.
    - **Kept differences**: a match as a fixed argument or a
      `{ k => ... }` value is one value; false comparisons are 0; `sort` read
      as one value is the count; `grep(/re/, LIST)` and `map(EXPR, LIST)` are
      parse errors; element types (`my uint8 @a`) are not enforced at run time;
      `X % NaN` is "Illegal modulus zero"; `@{$undef}` is empty (Perl: an
      error); `$r->{x}` with `$r = \$h` reads through; an object stored through
      an element reference and then replaced lives until that reference is
      used again or goes.
    - **`bless` marks the array / hash** (compiled; the VM did). A reference
      that is the only one keeps the class itself (`bless({...}, C)` is as
      before); when a variable or another reference holds the container too,
      `bless_container` marks it as well, and it runs DESTROY, once
      (`destroy_left_to_referent`, `cc_sv_may_have_destroy`). Look a class up
      with `SV_CLASS`, not `SV_BLESSED`, where an older reference may arrive.
      `\%{$r}` / `\@{$r}` is `$r` itself (`strada_ref_same`).
    - **`foreach $v (LIST)` over an existing variable** gives the loop its own
      variable (Perl): `$v` has its old value afterwards, a closure made before
      the loop keeps seeing that value, and a tied `$v` gets no STORE.
    - **END blocks**: one that dies does not stop the others; the exit status
      is 1 (VM: also from `core::exit()`, and the message is printed).
    - An exception from one object's DESTROY was lost when the next object of
      the same teardown had a `try` in its DESTROY (`waiting_exc`,
      `strada_run_destroy_guarded`).
    - The VM knows every builtin the code generator does: `core::B9600()` and
      the other constants (`vm_const_builtins.inc`, `gen_builtin_min_args.py
      --consts`), `serial_open`, `mmap`, `select()`, profiler controls (`vmg_*`
      in vm.c, for C signatures that are not all `StradaValue*`).
    - VM: a tied scalar's wrapper takes part in the last-reference counts
      (`VM_DZ_TYPES`). `$x->isa("C")` checks its receiver in `OP_ISA_OBJ`.
    - **`@{$s}` / `%{$s}`** with a string, a number or another kind of
      reference throws (VM `OP_CHECK_AV` / `OP_CHECK_HV`).
    - `return (A, f())` hands f the caller's context (`ret_ctx`, set by
      `ctx_mark_return`). `$$r = v` with `$r = \"text"` leaves a variable that
      shares the text alone. `core::strftime` takes an epoch or an object with
      `0+`. The VM rejects a call to an unknown function before the program
      starts. A failed link says where an `extern func` must come from.

- **Signals while a command runs (2026-12-29)**: `core::system`,
  `system_argv` and `qx` run a program's signal handler while the child runs,
  as Perl does; SIGINT and SIGQUIT wait until it has ended (a ^C is the
  child's), except while `qx` reads. Before, handlers waited for the child
  (`kill` on a driver that waited for a compiler did nothing), `qx` lost the
  output when a handled signal came, and the VM's `core::system` returned the
  exit status in place of the wait status (`>> 8`). A handler that throws
  leaves `qx` at once. Both backends use `strada_child_shell` / `_read` /
  `_wait` (runtime); VM: `vm_shell_cmd`. Tests:
  `signal_handler_runs_during_system`, `qx_output_survives_signal`.

- **Front end audit (2026-12-28)**. Tests in `t/bugfix_tests/`, T42 in
  `t/separate_compile_test/run.sh`.
  - **Assignment targets** are checked in the parser: anything that is not a
    variable, element, slice, dereference or lvalue `substr` is a located error
    on both backends. `($x += 2) *= 3` and `($c ? $x : $y) = v` work.
  - **Constants** cannot be assigned and hold their declared type. **Enums and
    native structs belong to their package** (`E::X`: the current package's,
    else the only one; ambiguous is an error); names are settled at the end of
    `parse_program`, errors go to `parser_bi`'s `ferr`.
  - **Operator levels as in Perl**: `|` and `^` are one level, `<=>` / `cmp`
    stand with `==`, comparisons chain, `not(X)` is a term.
  - **File-level names**: `my $cnt` beside `func cnt`, or beside a C or runtime
    name, gets the C name `cnt__fv` (`sem_file_name_taken`); every file-level
    `my` is `static` in C, libraries included. `tpos` (token position) on
    declarations and functions tells two declarations on one line apart.
  - **VM**: `our $q; our @q;` are two variables; END that dies sets the exit
    status; `isa` / `can` on undef, a number or a plain reference throw; it
    reports what the compiler does for `local` on a lexical, a duplicate or
    redeclared parameter, `foreach` over an undeclared variable, a private
    function of main, `new` of an unknown package. "VM compile error" names
    the file (`vm_ce_at`).
  - **Constant patterns are test-compiled** by the lexer (`lex_check_pattern`,
    runtime builtin `strada_regex_error`).
  - **`use strict "types"`** also checks `.=` on int / num, `my (int $a, ...) =
    (...)`, a foreach list literal, `[...]` / `{...}` into a scalar type, and
    each branch of `?:` (`sem_value_type`).
  - `#if` with an incomplete or trailing expression is an error (lexer and
    stradapp); a program without `main`, `-O7`, a directory as input are driver
    errors.
  - Metadata: `func:` field 8 `w` says that a function uses `wantarray`.

- **Random-program testing (2026-12-28)**. `t/random_programs_test/`
  (README.md there): `gen.py` writes the same random program in Strada and in
  Perl, `run.py` compares compiled code, the VM with and without the JIT, and
  Perl, `reduce.py` cuts a find down. Run it over a seed range nobody used yet
  after a change to operand order, contexts or list building. The suite runs
  the reduced finds (`cases/`) and a small fixed sample. What it changed:
  - **Operands that are lists keep the elements they had where they are
    written**: `(lst(...), f())`, `(@{$r}, f())`, `(%h, delete($h{k}))`,
    `$o->m(@a, f())`. `strada_ucall_snap` (a returned list),
    `hash_item_snap`, `push_items_as_list`; `ast_args_snap` (AST.strada, both
    backends) for method, closure and SUPER arguments.
  - **The right side of a slice assignment is a list** (`al_as_list`): a call
    runs in list context, one reference is one item. `@{$r}[..] = ` and
    `@{$q->{n}}{..} = ` create the container.
  - **The right side of `||=`, `//=`, `.=`, `+=` and `$$p =` is one value**
    (`$x //= @a` stored the array).
  - **`$q->{n}{m} = EXPR` runs EXPR before it creates `$q->{n}`** when EXPR
    looks at a whole container (`ast_looks_at_container`, VM
    `vm_looks_at_container`).
  - **A closure that only assigns a captured variable through
    `($x, $y) = LIST` shares it** (compiled: it had a copy).
  - `scalar(BUILTIN(...))` of a builtin with one value was 0 compiled
    (`scalar(length($s))`). `reverse(ONE VALUE)` in a list is that value; read
    as one value, a reference's text reversed.
  - `$a[-9] = v` and `splice` before the start of the array are errors on
    every path ("Modification of non-creatable array value attempted").
  - VM: a `?:` in a list compiles its branches raw (`compile_expr`, never
    `compile_expr_in_ctx`) and the consumer looks at the result; claimed twice
    it was wrapped twice.
  - `X if COND;` and the other statement modifiers work inside map / grep
    blocks. `local` has no limit of 256 values.

- **Second bug hunt (2026-12-28)**: hand-written programs and a grid of 110
  kinds of value in 22 places that take a list. `t/perl_cases_test/` keeps both
  (8,567 one-line cases with those of the later hunts; `set_*.txt` are
  cases with helper classes of their own; `cases.txt` is the place to add one; `known.txt`
  lists the kept differences, `run.py --update` rewrites it from Perl). Tests in
  `t/bugfix_tests/`; leak test `test_bug_hunt_1228`.
  - **A local named like a function** of the program (loop variable, parameter,
    `my (...)`, catch, closure parameter) did not compile
    (`sem_alloc_local_cname`: every new local takes its C name there).
  - **Operand holding covers the value of an assignment**
    (`($s .= "a", $s = "q")` read freed memory; `hold_assign_var`).
  - **Order in programs with tie**: reads of tied elements beside each other ran
    right to left (gcc). Late operands get temporaries of their own there
    (`ord_hoist`, `L<slot>`). `__strong_copy(X)` (programs with `weaken` or tie)
    is a late operand as X is.
  - `scalar(%tied)` is what SCALAR gives, else 1 / 0 by FIRSTKEY (Perl);
    compiled code counted the keys.
  - **One value or a list**: `foreach (-3)`, `my @a = ($i++)`, `($1)`,
    `(push(...))` are one item; a `do` block hands its context to its last
    expression (`my $n = do { @a; }` is the count, `ast_one_value_in`);
    `return do { ...; X; }` returns X; `return @a = LIST` / `($x, $y) = LIST`
    gives the values to a list; `(A, B) x N` read as one value repeats B;
    `(k => ())` is the key alone; `k => $x += 2` parses.
  - **`for (LIST)`** without a variable is `foreach (LIST)`
    (`parser_for_is_list`: no `;` of its own between the parentheses).
  - **VM**: `chop` / 4-argument `substr` of `$$r` inside an expression replaced
    the operand before it; `push(@{$r}, 1)` with `$r` a reference to a string
    did nothing; `return each(%h)` / `core::pipe()` was one value; with the JIT
    an object was destroyed at the end of the caller's statement when its
    function ran through an interpreter / JIT switch (`VM_JIT_HANDLE_RC`,
    `vm_jit_ran_call_poll`: a new way of returning into a caller must poll).
  - **Not supported, on purpose or not yet**: `undef $x;`, bare `quotemeta` (`core::quotemeta`), `$#a = N`, `$$$rr`,
    `EXPR, EXPR for LIST;`.

- **Third bug hunt (2026-12-28)**: generated grids (every way of changing a
  variable or element, one-value contexts, loops and exits, variables declared
  in loops and kept, loop aliases, container functions, formats, operators on
  odd values, `try` / `finally`), about 11,000 cases; every fourth or so is in
  `t/perl_cases_test/more.txt`. Leak test `test_bug_hunt_1228b`. The generated C
  of Cannoli, Gelato, bz-strada, sysync-strada and the evilcrm modules compared
  is unchanged.
  - **One value wanted**: `ast_one_value` (AST.strada) is the helper: the count
    of an array, the last item of a list / slice / splice, the text of a
    reverse. Used for subscripts, keys, `x N`, the left of `//`, and the
    arguments of int / abs / length / substr / index / uc ... (`"ab" x @a`,
    `length(@a)`, `$l[(4, 5)]`, `(4, 5) + 1` worked on an address or on the
    reference's text). `$h{k} = map {...}` / `= grep {...}` is the count, as for
    `$x`. `scalar((4, 5, 6))` stays 3.
  - **`return;` read as one value** is a plain undef: the marker got into
    variables (`strada_ucall_scalar_slow`) and vanished from later lists.
  - **undef stays undef** after `s///`, `tr///`, `chomp`, `chop`.
  - **`chomp(my $c = $x)`** (also `chop`, and `($h{k} = $x) =~ s///`) changed
    nothing (`al_assigned_target`).
  - **Loop conditions that read** (`ast_loop_cond`): `while ($l = <$fh>)`,
    `for (; $l = <$fh>; )`, `... while (<$fh>)`, `core::readdir_next` test
    `defined`; only `while (my $l = <$fh>)` did, the others stopped at the first
    empty line. A variable declared in a loop's condition
    is a new one for each round (`cond_decls_fresh`; made only when the body has
    a closure or takes a reference to it).
  - **`my (...)` in a condition**: `if (my ($k, $v) = $s =~ /.../)`,
    `for (my ($i, $j) = (0, 9); ...)` (they were parse errors). A list
    assignment as a statement of a map / sort block or as init / step of a `for`
    was invalid C.
  - **Loop aliases** (`al_list_kind`, `al_ref_items`): slices, `grep` and
    `reverse` hand out the elements, as `values` and `($x, $y)` did. Not `sort`
    (kept difference). VM: `vm_node_writes_var` knows `tr///`, `substr` as a
    target and list assignment.
  - `\$$r` is `$r`. `@{$h{k}} = LIST` as a list item or a value gives the
    elements / the count.

- **Fourth bug hunt (2026-12-28)**: grids for regexes (5,040 cases), string
  functions (2,576), operator precedence without parentheses (2,593 random
  expressions), overloads, method dispatch, `local`, tie and file handles. No
  difference in the first three beyond the kept ones. Tests in
  `t/bugfix_tests/`; leak test `test_bug_hunt_1229`.
  - **Counting an array copied it** (compiled, since the operand snapshots of
    2026-12-26): `$i < scalar(@a)`, `$i < @a` and `join(X, @a)`
    beside other code, in a program with overloads or tie and in EVERY unit
    without `main()`: a loop over an array was quadratic. `snap_done` is set on
    an operand whose elements nothing behind it can change (`gen_builtin`'s
    scalar, join). A new builtin that only looks at a whole array must set it.
  - **`""`, `0+`, `bool` stand in for each other** (`strada_overload_lookup`, VM
    `vm_find_overload` / `vm_resolve_overload_func`, both truth tests): text
    from `0+`, then `bool`; truth from `0+`, then `""`.
  - `local $h{k};` without a value is undef (compiled kept the old one).
  - VM: `$obj++` as a value is the object; a tied `++` past int64 under the JIT.
  - **Parser**: `print $fh join(...)`, `print STDERR f()`, `print STDOUT (...)`
    (`parse_bare_handle`), `print $fh <<EOT` / `say <<EOT` / `say <$fh>` (lexer
    `list_word`, `print_state`), `say $#a`, `lc scalar(@a)`, `1 + int $#a`,
    `my $x = not $y`, a trailing comma in call arguments.
  - `a+` handles start reading at the beginning (C), Perl's at the end.

- **Fifth bug hunt (2026-12-29)**: grids for forms of `return` in every context,
  sprintf, pack, loops and odd operands (about 7,200 cases, sampled in
  `t/perl_cases_test`), programs for overloads, threads and green tasks. Leak
  test `test_bug_hunt_1230`.
  - **`$_` in `map` / `grep`**: a block that calls something, or has a `$_` of its
    own (`foreach (LIST)`, `local $_`), publishes its element as the global `$_`
    AND reads it from there (`stmt_needs_topic`, `mg_topic_off`; VM `mg_pub`). A
    `foreach` in the block read the block's element on both backends, and a
    closure in it did not compile. Test `topic_inside_map_block`.
  - **One path for every named function** (`parse_named_body`): functions without
    a parameter list, hooks and `extern` bodies missed the marks other functions
    get (return forms, C `return`, `&&` lists). New bookkeeping belongs there. VM:
    DESTROY and tie handlers without a parameter list got no arguments
    (`vm_execute_call`). Test `parameterless_functions_like_others`.
  - `my (...) = LIST` at file level defined nothing; `our (...) = LIST` works
    everywhere (`parse_file_list_decl`, `parse_our_list`).
  - `($k, $v) = split(...)` splits into one field more than there are variables
    (`ast_split_limit`): `"key="` gives "" and not undef.
  - New forms: `return A, B;`, a map block ending in `A, B`, `wantarray` and
    `split` without parentheses, `&$f(ARGS)`, `before "x" func { ... }`.
    Tree-sitter: `comma_list`, `code_call`.
  - An anonymous function's `return f();` hands its context on (compiled).
  - **Kept differences**: a match returned to a list
    is 1 / 0, not its captures; `5 <=> NaN` is 0; string bit operators are
    numeric; `can` gives 1 / 0; pack's `a` / `A` / `Z` count UTF-8 bytes. Not
    supported: `pos()`, `%+`, `$$$r`, `%ENV`, `no warnings`, `->@*`.

- **A function that assigns its caller's `$_` changes the element (2026-12-29,
  the user's request)**, as in Perl, at once (also when it throws). Tests
  `callee_assigns_topic`, `callee_assigns_topic_in_map`, leak test `test_callee_assigns_topic`.
  - The loop says which element `$_` stands for, its "home"
    (`strada_topic_home`; VM `VM.topic_home`); the function that writes `$_`
    stores it there (`strada_topic_put`). The home is saved and restored with
    `$_` on the local stack, and a green task has its own.
  - Front end (AST.strada): `tp_writes` puts `__topic_put` after each write of a
    `$_` that is not the function's own (a new way of writing `$_` belongs in
    `tp_is_write`); `tp_program` marks the loops (`tp_home`). Loops get a home
    only in a program that has such a function, or in a unit that is not a
    whole program or links others: other programs' C is unchanged.
  - As in Perl, `while (<$fh>)` in a called function overwrites the caller's
    element; `local $_;` in front of it prevents that.
  - `foreach`, `map` and `grep` over other lists of elements (`values(%h)`,
    `($x, $y)`, slices) are rewritten to run over references (`tp_loops`,
    `$wide`). Not covered: those lists when the function is in another
    separately compiled unit, or in a program that uses tie; `sort`.

- **Sixth bug hunt (2026-12-29)**: random hash and array programs
  (hashes also with every hash keyed), code called in the middle of a
  statement or loop that changes the container it works on, and calls that may
  return a list in every place one is taken. Tests
  `container_replaced_through_reference`, `container_replaced_in_tie_program`,
  `slice_subscript_call_one_value`,
  `ternary_call_read_as_list_or_value`, `t/perl_cases_test/set_callkinds.txt`;
  leak test `test_container_replaced_in_statement`.
  - **A call that may return a list and returned one value** (closure,
    `$o->$name()`, a function that passes a call on): as a subscript of a slice
    it was left out (`@h{"a", $f->()}` compiled, `@a[0, $f->()]` in the VM too);
    `join(SEP, C ? f() : X)` was "", `my %h = (C ? f() : X)` empty and
    `scalar(C ? f() : X)` a count compiled. Code that takes a list from
    `array_flatten_kind` 2 must ask `flat_pred_name` about the value; in the VM
    ask `vm_array_flatten_kind` BEFORE compiling the node.
  - All subscripts of a slice run before the first element is read, when a later
    one calls code (`items_first`).
  - **`@{$r} = LIST` / `%{$r} = LIST` refill the same storage**, as `@a = LIST`
    does (`container_refill`): they swapped it, and a loop or slice over it read
    freed memory.
  - **`@{$r} = ($x)` stores one element** (`ast_deref_one_value`): compiled code
    dropped an undef and copied the elements of a reference; `@{$r} = {...}` was
    the hash's pairs in the VM. Test `deref_assign_one_value`.
  - `$r->[i] = f()` with a package variable `$r` stores into what `$r` holds
    after f (compiled).
  - **A foreach variable written after the elements moved or were replaced** in
    that round is not stored into the array (`fe_mv`, `al_may_move`: only loops
    whose body can do that have the check). Perl would change the element at its
    new place.
  - In a program that uses tie, a compiled foreach over an ordinary array read its
    length once, before the loop; it reads the live length now (`__fe_lav_N`).
  - VM: the element `$_` stands for (`topic_home`) counts as a holder
    (`vm_dz_*`).
  - **Kept**: `exists` / `delete` on `$n->{"a"}{"b"}` do not create `$n->{"a"}`;
    `my %h = f()` with one plain value is empty; `scalar($ref)` is a count.

- **Found writing the Perl converter (2026-12-29)**. Tests in
  `t/bugfix_tests/`; leak test `test_perl2strada_finds`.
  - `my (%h, $x);` / `my ($a, @all, $x) = LIST;`: the first array or hash takes
    everything that is left, what follows is undef or empty; stores to a hash
    that was not the last variable were lost. `list_decl_container_not_last`.
  - `my ($p, $q) = /re/;` matches `$_` (it gave the pattern's text). VM:
    `scalar(f())` of a function declared int / num / str was 0.
  - `SUPER::m($class)` works with a class name as the invocant (compiled).
  - `core::fgets` keeps what follows a NUL byte.
  - `$1.$2` / `$0."x"`: the number after a `$` is digits only (lexer).
  - `/\Q.../` without `\E`: `strada_qr_text` closes the quoting before the `)`
    it adds. The text of such a regex object shows the `\E`.
  - A bare `/re/` as a list item, as map / grep / sort / foreach input, as a
    list argument of a builtin (`join(",", /(\w)/g)`) and in a branch of `?:`
    is a match on `$_`; it was the pattern's text. An argument of your own
    function is still the text (kept: `Test::like($x, /re/)`).
  - A closure in a BEGIN / END block or a file-level initializer of a `use`d
    module sees that module's file-level `my` variables (compiled: "undefined
    variable"). A closure in a file-level initializer of a module object or
    library links (its body was never written out: `emit_late_anon_funcs`).
    `t/separate_compile_test/run.sh` T43.
  - **`CONT[SUB] = VALUE` where SUB (or CONT) does something**: VALUE is
    computed first (`$a[$i++] = $i + 1`, `$g[f()] = [@g]`), as in Perl; the VM
    did that only when VALUE did something too, compiled code not for
    int-typed or known-pure values. A plain variable or element, and a `.`
    chain of them (`"x$i"`), is read when the store runs, after SUB
    (`asg_value_late` in CodeGen.strada, `vm_asg_value_late`: change both).
    Kept: `$i . uc($i)` and `C ? $i : 0` are computed first.
  - VM: a call kept a pointer to its callee's `VMChunk` while its arguments were
    compiled; a closure there adds a function, which can move `prog->funcs`
    (use after free: a list argument arrived as one value). Keep an index into
    `funcs`, never a pointer, across anything that compiles an expression.
    Test: `vm_closures_grow_function_table`.
  - `foreach (INIT; COND; STEP)` is `for`.
  - `my @x` / `my %x` beside a parameter `$x` is another variable (compiled
    code called it a redeclaration; the VM did not).
  - `m{...}` / `m/.../` starts a pattern after a `}`, as `s/a/b/` does.
  - `print STDERR __PACKAGE__ . "x"` (also `__FILE__`, `__LINE__`) without
    parentheses.

- **Found converting CPAN modules and writing two web applications
  (2026-12-29)**. Tests in `t/bugfix_tests/`.
  - `core::refaddr($r)`: the address of what a reference refers to (undef for
    anything else), whatever the object overloads. `Scalar::Util::refaddr`
    uses it; numeric context runs `0+` / `""`.
  - `$h{"}"}` / `$h{'{'}` in a pattern or a replacement: a quoted key may hold a
    brace (`rx_quoted_key_len`, VM `rx_quoted_key`: change both).
  - VM: `delete @{$r}{...}` / `delete @$r{...}` deletes from the hash the
    reference names (`vm_hash_slice_source`); `@_` inside a map / grep block
    of a function without a parameter list is the function's
    (`ctx_find_topic_local`).
  - Template: `x = DIRECTIVE` stores what the directive prints (`x = BLOCK ...
    END`, `x = INCLUDE f`, `x = IF ...`): `parse_directive` / `capture_node`
    in lib/Template/Parser.strada. A `BLOCK` without a name prints in place.

- **Found converting CPAN modules, second batch (2026-12-29)**. Tests in
  `t/bugfix_tests/`.
  - **`1 .. @a` in the VM** used the array's address ("Range too large");
    `-@a`, `@a << 1`, `@a & 1` did so on both backends. Range ends go through
    `ast_one_value`, unary and bit operands through `ast_num_operand`.
  - **`a => b => c`** is three items in lists, arguments and hash literals (what
    followed the second was dropped); `C ? x : y => z` is `(C ? x : y), z`.
  - **`$!`** is "" (false) without an error, and errno where a number is wanted
    (`$! == 2`, `$! + 0`; the node's `is_errno`). `core::strerror(0)` is "".
    `$!` cannot be assigned; `core::nice(0)` sets errno to 0.
  - **`$0`** compiled is the path the program was started with (it was the
    kernel's 15-character name) and can be assigned in the VM
    (`BUILTIN_PROGNAME`).
  - `my ($n) = ...` beside `my @n` is another variable (compiled).
  - A bare `/re/` as the last value of a `do` block is a match on `$_`.
  - A NUL byte inside `\Q...\E` of a run-time pattern matches (compiled).
  - VM: `close`, `hex`, `oct`, `abs`, `wantarray`, `weaken` never call a function
    of that name in another package (`vm_overridable_builtin`).
  - `func q {...}`: `q`, `qq`, `qw` after `func` / `fn` are names.
  - `File::Temp->new(...)` and `->newdir(...)` take a class name;
    `Digest::MD5` / `Digest::SHA` functions join several arguments, as Perl's.

- **Found converting CPAN modules, third batch (2026-12-29)**.
  - `core::localtime` / `mktime` follow a changed `TZ` (`tzset()` first). Test
    `localtime_follows_tz`.
  - VM: a module under `use lib` wins over the standard library's of the same
    name, as compiled: only `-L` goes into `parse_program`'s first list, all
    other directories into the low one (`build_low_paths`; REPL and lib/Eval
    too). `import_lib` / `import_object` / `import_archive` look in the low
    list as well (`find_in_lib_paths`). `t/separate_compile_test/run.sh` T44.
  - Compiled: `\&main::f` lost the arguments of a function that takes them in
    `@_` or a list, and f's default values: main's functions are registered by
    their bare name (`resolve_callee_func_info`, `sem_call_fn_info`). Test
    `funcref_to_main_function`.
  - `(@a, $b) = LIST` on existing variables: the array takes everything (a C
    error compiled, nothing assigned in the VM). `list_assign_container_not_last`.
  - `ord` of a byte string is its first byte (it decoded UTF-8, where `length`
    and `substr` count bytes): `strada_ord_sv`. Test `ord_of_a_byte_string`.
  - `\(my $x = V)`, `\($h{k} = V)` refer to the variable or element, not to a copy
    (`parse_primary_backslash`). Test `ref_of_an_assignment`.
  - `\$h{k}` / `\$a[i]` refer to the element in programs that use `tie` too (they
    were copies there, on both backends); of a tied container it is a reference
    to what FETCH gives. Test `elem_ref_in_a_tie_program`.
  - VM: an uncaught exception object is printed through its `""` overload
    (`vm_uncaught_text`). Test `uncaught_object_text`. `File::Temp::tmpnam`.
  - `Digest::SHA` has SHA-224 / 384 / 512, the `_base64` forms and Perl's objects
    (`Digest::SHA->new(256)->add(...)->hexdigest`), `Digest::MD5` the objects, and
    `Digest->new("SHA-256")` picks one by name. The package was `Digest_SHA` (the
    C names are the same). Kept: `hmac_sha256(KEY, DATA)`, Perl has the data
    first. Test `t/perl_modules_test/digest_objects`.
  - `Carp` names the first call that came from another package, through
    inheritance and `@CARP_NOT` (`where` in lib/Carp.strada; it named the call one
    level up). Kept: inside one package no stack trace is added, and a closure
    called in the file of `main` counts as its own side. Test
    `carp_outside_package`.
  - A closure call, `$o->$name()` and `SUPER::m()` record their line in the
    caller's frame (compiled; `emit_call_line`). Test `closure_call_line_in_trace`.
  - VM: a method is looked up by its package (`VMChunk.pkg_len`), not only by the
    flattened name `A_B_m`; a closure's frame names its file. Test
    `vm_can_by_package`.
  - `X =~ $re` / `X =~ EXPR` gives its captures where a list is wanted, as
    `X =~ /re/` does (it gave 1): `ast_match_list` rewrites it to a match with the
    pattern `/${re}/`. A match in list context sets `$1`, `$&` and the named
    captures (`find_all_records`). A match in a branch of `?:` as an argument is a
    list. Tests `match_with_pattern_value_in_list`, `list_match_sets_captures`.
  - `X =~ /a$h{k}/` in list context was invalid C. Test `regex_list_match_element`.

- **Found converting Text::CSV (2026-12-30)**. Tests in `t/bugfix_tests/`; leak
  test `test_map_block_values`.
  - A `map` / `grep` / `do` block that ends in `if / elsif / else / unless` gives
    the value of the branch that ran (`block_tail_if` in the parser writes it as
    `?:`, `&&` or `||`); not when a branch leaves the block (`return`, `next`).
    `map { %$_ } LIST` gives the pairs (compiled: the references). Test
    `map_block_hash_and_if_value`.
  - `%_`, `$_{k}`, `local %_` are a hash of their own (`main::__topic_h`); they
    were mixed up with `$_`. Test `topic_hash_is_its_own`.
  - `@P::a` / `%P::h` that no package declares are new globals, as `$P::x` is
    (`qualified_containers_fix`); what was stored in them was lost. Test
    `undeclared_package_containers`.
  - `A && LIST`, `A || LIST`, `A // LIST` read as one value: the right side is
    one value too (`ast_one_value_in`), so `$f && grep {...} @a and ...` tests
    the count. In the VM it was the list, always true. Test
    `logic_right_side_one_value`.
  - `scalar(CALL)` of an object made of an array is the object (compiled counted
    its elements). Test `scalar_of_a_returned_object`.
  - A list for a hash whose first item is an array reference is keys and values
    like any other; both backends read it as a list of `[key, value]` pairs
    (`my %seen = ($aref => 1)`). Test `reference_as_first_hash_key`.
  - A function may be named `_` (compiled: a C error). `croak`, `confess`,
    `shortmess` with one reference pass it on as it is, as Perl's. Tests
    `function_named_underscore`, `carp_with_an_object`.
  - `wantarray()` is undef when the call is a statement of its own (it was 0):
    call context 4 on both backends. `ctx_mark_void` (AST.strada) marks such
    calls (`void_pos`), also behind `&&`, `||`, `?:` and statement modifiers,
    not as the last statement of a block that gives a value. New code that
    tests a call context must expect 4. Test `wantarray_in_void_context`.

- **`local` on elements, `$&`, the last `;` (2026-12-28, the user's request)**.
  Tests `local_on_elements`, `local_elements_per_task`; leak test
  `test_local_elements`.
  - `local $a[i]`, `local $r->{k}`, `local $h{a}{b}` with any chain, any
    container (`my` too): `parse_local_elem` (Parser.strada) writes
    `my $__lcN = \CONTAINER; my $__lkN = KEY; local $__lcN->{$__lkN} = V;`
    (`elem_ref`, `is_arr_elem` on the node). A missing container is made and
    stays; a missing element goes again. Runtime
    `strada_local_save_array_elem` (`StradaLocalSave.arr_len` / `arr_idx`), VM
    `OP_SAVE_HASH_ELEM` on an array, `vm_restore_array_elem`. Not in a list:
    `local ($r->{k}) = ...` is an error that says so.
  - VM: a localized hash element was not taken out while its green task was
    suspended (`vm_task_locals_swap`); a tied container's still is not.
  - `$&` is the token MATCH_VAR, capture number 0.
  - `parser_expect("SEMI")` accepts a `}` as the end of a block's last
    statement: use it for every statement end. A function without `return`
    still gives undef (Perl: its last value).
  - `\%{$u}` / `\@{$u}` with `$u` undef creates the container, as an element did.

- **Code references compare as in Perl (2026-12-30)**: `\&f == \&f`, their text
  and their hash key are the same each time (each had an address of its own). The
  address of a code reference without captured variables is its function's
  (`strada_closure_addr`, VM `vm_closure_addr`); `\&f` of an f with default
  values is made by one C function per f (`fr_key`). Test
  `code_reference_identity`. `Strada::JIT::tmpdir()` is the session's directory;
  `t_phase5_vm_eval_jit` guessed it from `/tmp` and failed when another JIT test
  ran beside it.

- **`<$fh>` removes the newline, on purpose** (the user's decision,
  2026-12-30, after weighing Perl's behaviour): do not change it to follow Perl.
  `docs/KNOWN_ISSUES.md` lists what differs.
- **A literal inside a literal reads its variables last (2026-12-30)**: in a
  program with `try`, `{ k => [$x, f()] }` read `$x` before f ran (compiled; the
  hand-written paths of the literal generators skip the ordering region). They
  are used only when `anon_items_quiet` says that no later item has an effect.
  Test `nested_literal_reads_last`. Makefile: `make install` rebuilt `lib/DBI.o`
  as root (`configure-check` is phony: order-only now).
- **`\` before a list is a list of references (2026-12-30)**, as in Perl:
  `\@h{@k}`, `\@a[0, 1]` and `\(@a)` refer to the elements, `\($x, @a)` is
  `(\$x, \@a)` (`ast_ref_list`, both backends; it was one reference to a copy).
  `\(%h)` is still a reference to `%h`. Test `reference_to_a_list`.
- **VM: a DESTROY that passes the object on (2026-12-30)**, to a function that
  takes its arguments in `@_`, ran for ever: the finished call's `@_` waits on
  `dz_un` and counted as a place the object had been stored in.
  `vm_dz_after_destroy` destroys what that run left behind before it asks. Test
  `vm_destroy_passes_self_on`. Still the collector's (known): `my ($self) = @_;
  return $self;` leaves `$self` counted by the dead `@_` when nothing in it
  needed a DESTROY yet, so an object stored in it later is destroyed late.
- `Test::is_deeply` takes an object with a `""` overload for its text next to
  plain text (Test::More). `P5::ft` no longer keeps a tested handle open.
- VM: `core::system_argv` / `exec_argv` take an object with a `""` overload in
  the argument array as its text (signature letter `l` in
  `vm_ov_generic_sigs`). Test `system_argv_objects_as_text`.
- **`each(%h)` as one value is the key (2026-12-30)**, undef at the end, on both
  backends (`ast_each_key`; it was a count compiled, the pair in the VM).
  `while (my $k = each(%h))` tests `defined`. As an argument of a method or
  closure it is the key and the value (it was one array reference). Test `each_as_one_value`.
- VM: a builtin that gives a list (`split`, `reverse`, `each` ...) was one item
  of a list in a package with a method of that name (`vm_ucall_kind` reads
  `bi_bare`). Test `builtin_list_beside_own_method`.
- **Escapes in strings (2026-12-30)**: `\x{1_00FF}` and `\x{ 41 }` as in Perl
  (the text from the first odd character on was taken literally, without a
  message; a wrong digit is an error now), `\o{101}`, `\cA` (both were text),
  `\400` to `\777`. One reader for all string forms: `lex_read_braced_code`,
  `lex_read_co_escape` (Lexer.strada). Test `string_number_escapes`.
  In the replacement of `s///`, `\0` and `\012` cancelled the substitution and
  `\101` deleted the text, without a message (PCRE2 takes them for groups):
  `ast_subst_wide_escapes` writes every number form as `\x{HEX}`. Test
  `subst_replacement_number_escapes`.
- **A loop over `C ? @a : $x` or `$_` works on them (2026-12-30)**, as in Perl:
  `for (C ? @a : $x) { s/a/b/ }` changed copies (only two arrays were aliased:
  `al_list_kind`, `al_ref_items`), and `for ($_) { s/a/b/ }` nothing (the loop
  saved and restored `$_` around it: `al_is_topic`, `al_topic_items`). A
  `return` out of a loop over a list that holds `$_` beside other items loses
  the change. `defined wantarray` parses. Test `foreach_ternary_aliases`.
  `($c ? $x : $_) = V` in a called function reaches the caller's element
  (`tp_place_is_topic`).
- **`map { f($_) or return; } LIST` (2026-12-30)**: a map, grep or `do` block
  that ends in `X or return / next / last` (also `||`, `//`, `and`) has the value
  X, as in Perl; it gave nothing (`block_tail_if`, `ctl_op` on the `if` that
  `parse_ctl_tail` makes). Test `block_value_or_return`.
- **`do { ... } if C;` (2026-12-30)**, `unless C`, `for LIST;`, `do { ... } or
  ...;` were parse errors: `do_goes_on` (Parser.strada) looks behind the block.
  Test `do_block_with_modifier`.
- **VM: `core::NAME` that is no builtin (2026-12-30)** is a compile error, as
  compiled: 229 functions of the runtime could be called that way
  (`core::select($h)` did nothing useful). `interpreter/vm_unknown_builtins.inc`
  is written by `tools/gen_builtin_min_args.py`: run it after adding a builtin or
  a bridge entry. Test `unknown_core_name`.
- `Test::is_deeply` takes two objects with a `""` overload and the same text for
  equal (Test::More). Test `is_deeply_two_objects_as_text`.
- **`__FILE__` is the file it is written in (2026-12-30)**, on both backends; in
  a module read from source it was the program's (`file_value` on the node).
  `t/separate_compile_test/run.sh` T45.
- `length shift`, `defined shift`, `lc pop` parse. Test
  `named_unary_before_shift`.
- **A function's matches are its own (2026-12-30, the user's decision)**: `$1`,
  `$&`, `captures()` are the caller's again when a function, method or closure
  returns or throws (they were those of the last match in the thread). Test
  `captures_belong_to_the_function`, leak test `test_function_captures`.
  - Compiled: the parser marks a function with a match in its own body
    (`has_rx`, `parser_note_rx`: anything new that sets captures must call it).
    Such a function emits `strada_pm_enter()` / `strada_pm_leave(d)` (a level
    number; `emit_stack_pop` leaves). The first successful match on a level
    pushes a `PmState` record (`pm_scope_push`: call it before writing the
    state); in a program with `try` the level is also an entry of the cleanup
    stack (`strada_pm_guard`), which a throw unwinds. Other
    functions' C is unchanged. A module object built before this change leaves
    its matches with the caller, as it did.
  - VM: before a call's first match the caller's captures go on the frame's list
    of saved locals (`VMGlobalSave.rx`, `vm_rx_scope`), at the bottom, so that a
    catch or the end of a `local` does not undo the function's own match.
  - A green task has its own state (`pm_ctx_swap`).
  - `core::pass_captures()` hands a function's match to its caller: for library
    functions that match for somebody else (`P5::match_g`; converted programs read
    `$1` after it). Test `pass_captures_to_caller`.
  - Kept: the end of a block inside a function restores nothing (Perl does).
  - Cost: a call whose match fails or is not reached 15-18 instructions
    compiled, none in the VM; one whose match succeeds about 130-165 compiled,
    195 in the VM.
- **A module's file-level `my $x = f();` calls the module's own `f` (2026-12-30)**:
  compiled it was looked up in package main ("undefined function", or main's f);
  the VM refused the module's private functions there, also in closures.
  `t/separate_compile_test/run.sh` T46. `exists` / `delete` of something that is no
  element is an error on both backends (`exists_needs_an_element`; the VM
  answered 1).
- **Long expressions (2026-12-30)**: 400 terms of a sum were past the recursion
  limit of the compiler. `strada_deep_stack(1)` (runtime, Linux) gives stradac and
  strada-interp's front end 120 MB of stack and a limit of 10000; strada-interp
  puts both back before the program runs. A predicate that walks an expression must
  not start another walk at every level (`expr_is_num_typed` did: 800 terms, 19 s).
  Test `long_expressions`.
- **Overloads and assignment operators (2026-12-30)**: `$x -= 1` through an
  overloaded `-` passes undef as the third argument (it was 0). The runtime takes
  the operator as "-=" (`strada_overload_binary`); an operator node that stands for
  an assignment has `ov_asg` on its left side; VM: `emit_assign_op`,
  `BUILTIN_OV_ASSIGN`. Compiled: `$x = $x . "b"` skipped an overloaded `.`. Test
  `overload_assignment_operators`.
- **An object's or a tied variable's items as a list (2026-12-30)**: `f(@$self)`,
  `$o->m(%$self)`, `return @$self;`, `return @tied;`, `print(@$self)` gave the
  container itself where the object was made by blessing a reference to a
  variable, or was tied (compiled: `strada_args_spread`, `strada_ret_list`; VM:
  `compile_container_items`, `BUILTIN_RET_LIST`). `tie(@a, CLASS, LIST)`: LIST is a
  list (`al_tie_list`; an array arrived as one reference). Tests
  `tie_arguments_are_a_list`,
  `t/perl_modules_test/object_and_tied_containers_as_lists`.
- **A conversion handler that gives another object (2026-12-30)**: that object's
  handler runs in turn; VM: it did not (`vm_convert_ov`), compiled: `ord`, `sort`
  and others gave "". One that gives its own object: the plain text (compiled
  code recursed for ever; `ov_same_object`). Test
  `t/perl_modules_test/overload_conversion_chain`.
- **VM: a BEGIN or END block, or a file-level initializer, of a module (2026-12-30)**
  used the file-level variables of another module that have the same name
  (`g_cur_func_node` must be set for whatever is compiled).
  `t/separate_compile_test/run.sh` T47.
- `(?u:..)`, `(?^u:..)`, `(?d:..)` in patterns compile (`drop_charset_flags`, only
  after PCRE2 has refused the pattern). Test `regex_charset_flags`.
- `print ++$n` parses. `List::MoreUtils` sets `$_` for its closures too.
- **A match that runs into PCRE2's step limit throws (2026-12-30, the user's
  decision)**: it was "no match" (`RX_GAVE_UP` in the runtime, after everything the
  function owns is released; `strada_regex_is_limit`). The VM's C code must not
  be jumped out of: it calls the runtime between `VM_RX_RT_BEGIN` and `VM_RX_RT_END`
  and sets `pending_exc`; whoever calls a match function there checks it. A new
  `pcre2_match` needs the same. Tests `regex_step_limit_is_an_error`,
  `regex_step_limit_uncaught`, leak test `test_regex_step_limit`.
- **The text of a handle (2026-12-30)**: a file handle's was "" in the VM and a
  socket's (`SOCKET(5)`), a StringBuilder's "" compiled, so such values used as
  hash keys were all the same key. Runtime: `SV_TEXT_NAMES_IT` is the one list of
  those types; use it in new string code. Test `file_handle_as_text`.
- `my $c = (my $f = 1);` works at file level (`parse_file_decl`; it was a parse
  error). VM: `return core::global_get(K)` of a stored array is one reference.
  Tests `my_in_file_level_initializer`, `return_of_a_stored_array`.
- `Test::can_ok` / `isa_ok` take a class name, as Test::More's do.
- **lib/Eval: the program's `our` variables (2026-12-30)**: `$main::g`, `@Pkg::x`
  and `our $x;` in eval code are the variables of the program that calls it (they
  read as undef, without a message). The VM works on copies: `eval_host_in` gives
  them, `eval_host_out` stores in place what the eval changed, also when it throws
  and around calls of closures it made ("The program's variables",
  lib/Strada/Interpreter.strada). Only names the text mentions are copied, so a
  big container named in every eval costs its size. Reaching into an object of the
  program (`$main::o->{k}`) throws; under strada-interp so do its methods. The
  program's functions are still unknown to eval code. Test
  `t/audit_r20/eval_host_vars.strada`, leak test `test_eval_host_vars`.
- `P5::eval_string` / `eval_text` / `eval_one` read data from a text (numbers,
  lists, Data::Dumper's output) and throw for code; `P5::binop`, `P5::op_text`.
  perl2strada writes them for `eval STRING`.
- `func break` in a package defined `last` (one token for both words).
  `local $x = f() or return ...;` and `local ($a, $b) = LIST if COND;` parse. Tests
  `function_named_break`, `local_with_or_and_modifier`.
- **Methods of package main (2026-12-30)**: `bless({}, "main")->f()`, `main->f()`
  and `main->can("f")` threw or said 0 compiled. The functions of package main are
  registered as methods when the program blesses into main or names it as a class
  (`main_cls`, `parser_note_main_class`); other programs' C is unchanged. Not in a
  unit without `main()`. Test `main_package_methods`.
- **`core::caller()` gives the frame's `package` (2026-12-30)**; BEGIN and END
  blocks are frames of their own (`BEGIN`, `END`), in traces too, and a closure's
  frame names the file it is written in. Compiled: the package stands behind the
  NUL of the frame's name literal (`frame_name_c`, `strada_frame_package`), so a
  call does nothing for it; C code that calls `strada_stack_push` must write its
  literals the same way. VM: `VMChunk.frame_pkg`. A file-level initializer of a
  module still counts as `main`. Test `caller_package`.
- `for (my @x = LIST; @x; ...)` parses. VM: a bare array, hash, `/re/` or
  `keys(...)` as the condition of a C-style `for` was always true
  (`ast_new_for_stmt`). Test `for_over_an_array_condition`.
- `sort`, `nsort` and `reverse` of a `core::readdir` that failed gave a list of one
  undef (`ast_list_or_failed`); `File::Path::remove_tree` recursed for ever on a
  directory it may not read. Test `failed_readdir_is_no_list`.
- `core::weaken($h{k} = $ref)` weakened a copy and left the element strong
  (`al_weaken_assigned`; the parser's call loops all ask `ast_weakens_assigned`).
  Test `weaken_of_an_assignment`. `P5::seek` answered the wrong way round
  (`core::seek` gives 1 when it worked).
- **`P5`** (lib/P5.strada, `P5::Test`, `P5::Temp`; 2026-12-30, the user's
  request): Perl's own behaviour where Strada differs (`P5::lines($fh)` keeps the
  line ends). It is what perl2strada's output calls, so that converted programs
  carry no helper code: a new helper of the converter goes here, and one that is
  removed or changed breaks programs converted earlier. Test:
  `t/perl_modules_test/p5_perl_behaviour`.

- **`my $x = C ? splice(...) : Y` (2026-12-31)** is the last element removed and
  `C ? reverse(...) : Y` the text reversed, on both backends; both were the list
  (`ast_tern_scalar_branch`). Test `ternary_splice_one_value`.
- `$STDOUT`, `$STDIN`, `$STDERR` are variables of their own beside the handles (a
  file-level one did not compile): the lexer names them `STDOUT__v`. Test
  `variable_named_like_a_handle`. `print x(3)` calls a function named `x` (test
  `print_function_named_x`); `m!...!` starts a pattern after a `}`.
- `Time::Local` functions ignore what follows the year (`timegm(localtime $t)`).
  `Encode` knows the one-byte encodings (iso-8859-2..16, cp125x, DOS code pages,
  koi8-r / u; tables in `lib/Encode/Byte.strada`, made from Perl's).
  `P5::eval_class` makes a class from a text that holds only parents, constants and
  accessors; `P5::tzname`; `P5::URI` gives URI objects Perl's `""` and `==`.

- **Regexes run as machine code, `eq` against a literal is inline (2026-12-31, the
  user's request)**. bench_regex -34% instructions compiled (0.92 s to 0.52 s), -26% in
  the VM; a loop of `$x eq "text"` -58% at `-O2`.
  - The bundled PCRE2 is built with its JIT (`JIT=0` in vendor/pcre2/Makefile leaves it
    out; about 200 KB per program that uses regexes). Both pattern caches count uses
    (`strada_rx_used`): the 16th (`core::regex_jit_after(N)`: one number
    for the process, 2027-01-01) makes the machine code, and so does the first
    match on a text of 8 KB or more. Compiling costs 2-8 us, so a pattern used once
    does not get it. Off on Apple processors, where nobody ran it
    (`-DSTRADA_RX_JIT_TRY_APPLE`).
  - Match only through `strada_rx_match` (runtime `rx_substitute` for
    substitutions), never `pcre2_match`: a match that needs more than the 32 KB of
    stack such code has gets a stack of its own there (up to 16 MB per thread), then
    the interpreter. A new pattern cache must call `strada_rx_used`
    for every use, the first included.
  - The step limit counts fewer steps in machine code, so a pattern near the limit can
    succeed after its 16th use where it gave up before.
  - `eq` / `ne` / `switch` cases with a literal: `strada_str_eq_litn(V, "text", LEN)`
    (header inline) decides plain strings, the rest calls `strada_str_eq_lit`.
  - `strada --no-regex-jit` (stradac, strada-interp too): matching without machine code
    (`strada_set_no_regex_jit`; a build option like `--no-gc`).
  - Valgrind reports "uninitialised" reads in `ffcs*` or in code without a name: PCRE2's
    search reads 16 aligned bytes at a time. `t/leak_tests/pcre2_jit.supp`, or build
    with `--no-regex-jit`.
  - Tests: `regex_machine_code`, leak test `test_regex_machine_code`,
    `t/runtime_options_test/run.sh`.
- **Found running converted modules compiled (2026-12-31)**. Tests in `t/bugfix_tests/`.
  - `return core::global_get(K)` of an array that `map` or `sort` filled was a list
    compiled (`ast_is_item_builtin` in `return_norm_call`). Test
    `return_global_get_of_map_result`.
  - `@h{KEYS} = LIST` / `@a[...] = LIST` where a list is wanted is the elements
    (it was their count, both backends): `ast_slice_assign_list`. Test
    `slice_assign_as_list`.
  - A variable, parameter or loop variable named like a macro or type of the C headers
    (`$SIGINT`, `$FILE`, `$unix`, `$st_mtime`: about 2,000 names) did not compile. Names in
    capitals, names in `_t` and a few more get another C name (`c_name_like_macro`),
    except in a function with a `__C__` block. There a macro's name is a located error
    (`c_name_is_macro`, a list made with gcc; not after `#undef NAME` in a block).
    Tests `variable_named_like_c_macro`, `macro_name_beside_c_block`,
    `macro_name_undefined_by_program`.
  - A tied scalar whose FETCH gives a reference: `@$x`, `%$x`, `$x->[i]`, `push(@$x, ..)`
    work on what FETCH gives (compiled: empty; the VM was right), and a store through one
    that gives undef makes the container and calls STORE. `deref_tied_scalar` in the runtime
    is asked only where no container was found. Test `tied_scalar_holding_a_reference`.

- **`ssl::close` after a write lost data (2026-12-31)**: a client that wrote and
  read no answer closed a socket holding the server's unread TLS 1.3 session
  tickets; the system then resets the connection and throws away what still waits
  to be sent. Such a client now ends its half and reads until the server closes, for
  2 s at most (`ssl_linger`; `unanswered` in the connection; not on a non-blocking
  socket). New code that reads or writes through `SSL_read` / `SSL_write` must keep
  `unanswered`. Test `t/t_ssl_close.sh`.

- **Compiled performance round (2026-12-31, the user's request)**: closures -23%, hotpaths
  -15%, json -12%, array_hash -10%, strings -6%, interp -6%, exceptions -5%, data -5%
  instructions; a page of a Gelato / Template / Nesso application -7%. Runtime and lib/JSON
  only. What the application needed, no benchmark had shown: profile a real program too.
  - **Texts of 33 to 123 bytes** come from free lists by block size (`ss_block_size`,
    `ss_block_new`); up to 32 bytes were pooled before. The list is found from the length
    alone, so code that makes a text longer in place must check that the block holds
    `ss_block_size(new length)` (`strada_str_append_in_place`). Allocate a `StradaString`
    only through `ss_block_new`.
  - **A closure is one block**: record, capture pointers, mode bytes (`closure_record_new`,
    `closure_record_free`), reused up to four captures. `one_block` in the record says so;
    a record that other C code allocated piece by piece is freed that way.
  - **Pending releases** (`strada_cleanup_push*`) keep a thread's state in one record,
    `strada_pc`, so a push works out one thread-local address: 45 instructions to 17, about
    10,000 pushes a page. The rare path is a function of its own (`strada_pc_push_slow`):
    without that every push makes a stack frame. The in-flight stack likewise.
  - `strada_fast_itoa` writes two digits at a time; `strada_hash_more` hashes four bytes at a
    time (same djb2 value); `"name" . $i` as a key is written straight into the key buffer.
  - lib/JSON takes a string without escapes from the input (`jp_string`: text, and a buffer
    to free only when there was an escape).
  - **Profile-guided builds**: `strada --pgo-record DIR prog`, a run, `strada --pgo-use DIR prog`
    (driver only: `pgo_check`, `pgo_flags`, `pgo_runtime`, `pgo_exit_obj`; gcc, programs). Both
    compile the runtime with the program's flags into DIR; the counts lie beside the objects. The
    recording program also writes them when SIGTERM / SIGINT / SIGHUP stops it. Measured, each
    trained on itself: closures -14% time, json -7%, interp and sort -1%; the application above
    -8% CPU with the runtime alone. Test `t/pgo_test/run.sh`.
  - Tests: `string_sizes_reuse`, `closure_records`, `json_strings_from_input`, leak test
    `test_reused_blocks`.

- **An element beside an operand that removes it (2026-12-31)**: in
  `($a[0], shift(@a))`, `f($h{k}, delete($h{k}))`, `$a[1] . splice(@a, 0, 1)` the
  first operand is the element, wherever it goes (Perl); both backends read the
  position afterwards. Such an operand is read where it is written: `ord_moves` /
  `ord_read_early` (CodeGen.strada), `vm_lr_moves` / `vm_lr_early_bits`
  (vm_compiler.c): one rule written twice, change both. An assignment to the same
  container in that operand keeps the late read. Not seen: removal inside a called
  function. Kept: a `splice`'s new elements are read where they are written. Tests
  `operand_element_moves`, `t/perl_cases_test/set_moved.txt`.
- **Weakened element references (2026-12-31)**: `weaken($r = \$a[0])` follows the
  element and does not keep the container (`$o->{me} = \$o->{n}` weakened leaked
  the object). Compiled: the entry in `elem_ref_tab` has `weak`, does not own
  `cont`, and the reference is in the weak lists of the value AND the container
  (`elem_ref_target_dies` tells the two deaths apart; release an entry only with
  `elem_ref_drop`; lock order: weak registry, then `elem_ref_mu`). VM: `weak_held`:
  the collector keeps the reference as long as the container; an object only its
  own weak element reference pointed at is destroyed by the collector, not at its
  last reference. A copy of a weak reference to a captured variable is strong
  (compiled), and such a reference is no longer read after it was freed at exit.
  That code is reached through pointers `elem_ref_add` sets (linked into every
  program it cost bench_startup 2%). Tests `weak_element_reference`,
  `weak_reference_to_captured`, leak test `test_weak_element_refs`.
- `core::fileno` of a socket is its descriptor (it was -1). Test
  `fileno_of_socket`.
- **Threaded server under load (2026-12-31)**: `t/thread_server_test/server.strada SECONDS
  [MAX_MB]`: 8 worker threads, 12 clients in 3 processes (JSON, regexes, objects,
  closures, exceptions, weak references, SQLite, cache, templates); every answer is
  compared with the one computed alone, all objects must be destroyed, memory must
  stay flat. Run it (and once under AddressSanitizer with a small
  `VM_GC_MIN_THRESHOLD` and `--gil-interval-us 20`) after changing threads or the
  VM's collector.
- **VM: a thread collects its own garbage while it runs (2026-12-31, the user's
  request)**; it was kept until the thread ended, and `core::gc_collect()` did
  nothing there. `vm_gc_collect_worker` (interpreter/vm.c), only with the
  interpreter lock (`--no-gil`: as before):
  - It frees only objects of its own list. Every object of another VM counts as in
    use, garbage or not (`vm_gc_mark_all(root, sweeping)`; the root's collection
    follows the same rule).
  - It gives up, and is tried again after 4096 objects, when another VM is where its
    values cannot be seen (`vm_gc_quiet`: in a run a builtin started, such as a sort
    block). `VM.bi_top` is the end of the arguments a blocked builtin has popped into
    C variables. New code that pops arguments and then blocks must set it.
  - The next collection is due after as many objects as survived (at least 8192, or a
    quarter of what survived in all threads). Never count other threads' garbage
    there: each raised the limit of the others, without end. A socket counts as 64
    objects (its buffers).
  - `core::gc_collect()` collects in the calling thread and asks the others to at
    their next safe point. `weaken()` alone does not collect in a thread; reading a
    weak reference does, unless its target is on the thread's own stack. It waits for
    a thread that is in a sort block or a DESTROY, 2 s at most (test
    `vm_weak_read_waits_for_thread`; it took a dead target for alive after 100 tries).
- **VM: a value handed to another thread or task is the value itself (2026-12-31)**:
  channels, futures, `thread::join`, `async::all` / `map` / `select` and `thread::tls_*`
  gave a copy, and DESTROY ran for both (a pooled database connection that had been
  waited for was closed while in use). It travels as a `VMBox` (`vm_box_sv`), which
  keeps the object alive; only in a program run from a file. A new builtin that
  stores a value for another thread must set `g_box_mask` or call `vm_box_sv`.
- **VM: programs that use eval under strada-interp (2026-12-31)** freed objects in use:
  the collection of the VM inside marked objects of the one outside
  (`g_cb_spans` is per root now), and a C block that made a VM left it active.
- Tests: `vm_thread_garbage_collected`, `values_shared_between_threads`,
  `vm_eval_collects_inside_block`, `t/thread_server_test/run.sh`.

- **`/xx` (2026-12-31)**: spaces and tabs inside `[...]` are ignored too, as in Perl; the
  second x was dropped on every path. The flags are read in several places (runtime
  `pcre2_get_options`, `qr_whole_wrapper`, `strada_qr_text`, `strada_regex_find_all`; VM
  `add_pattern_const`, `compile_rx_dynamic_pattern`, `vm_subst_native`): a new flag goes in
  all of them. Test `regex_xx_flag`.

- **`bless` of a value that cannot carry a class (2027-01-01)**: a standard handle or
  the shared undef of a missing element comes back unchanged, as in the VM (compiled
  code crashed). `strada_ensure_meta` gives NULL for such a value: test its result
  unless the value was just made. Test `bless_shared_value`.

- **Waiting to write hands the lock over (2027-01-01)**: a send never blocks while
  the lock is held; only the wait for room (`sock_wait_room`) is without it, so
  after one everything is looked at again (socket closed, last reference gone,
  the value's bytes: copied before the first wait). `FdWriter` keeps the
  messages of several threads apart; no Strada code may run between
  `fd_writer_begin` and `fd_writer_end` (a throw would skip the end). lib/ssl the
  same way: all its descriptors are non-blocking and only `ssl_wait_want`
  waits; afterwards use the connection only if `ssl_still(c, h)`, and call
  `ERR_clear_error()` before each OpenSSL operation. Still with the lock: what a
  dropped socket or handle still had buffered.
  Tests: `gil_blocking_writes`, `t/ssl_close_test/threads_wait.strada`.
- **Writing to a `FILE*` (2027-01-01)**: new code that prints uses `fp_out` /
  `fp_put_shared` (runtime) or `vm_write_shared` (VM), never `fwrite` on a handle.
  They keep the lock unless `strada_fp_waits` says that the call may take long;
  one thread at a time is inside stdio per stream (`FdWriter` keyed by the
  `FILE*`), since stdio's own lock would be waited for while holding ours. A
  close empties the handle FIRST, then calls `strada_fp_close_wait` and
  `strada_fp_closed`. `strada_flush_all`, not `fflush(NULL)`: that waits for a
  stream another thread is stuck in. Tests: `gil_blocking_files`,
  `gil_handles_closed_by_others`.

- **`Parallel::Fork`'s encoding is in the runtime (2027-01-01)**: `core::pf_enc` /
  `pf_dec` (`strada_pf_*`, internal) do ordinary data and give undef for the
  rest, which `slow_freeze` / `slow_thaw` in the module handle; both must write
  the same bytes, so a change to the format goes in both. In the VM objects and
  tied containers take the slow way (`strada_pf_dec_plain`, `vm_pf_enc`). Test:
  `parallel_fork_quick_encoding`.

  `pf_dec` also takes a job's whole frame ("SPAR1V" ... "."): `result` does not cut
  the value out first. What is left of a large result's time is the parent making
  the values again (0.5 us for a hash of three).
- **`long double` is slow or short on ARM (2027-01-02)**: 128 bits in software on
  Linux, a plain double on Apple's. New runtime code must not use it where speed
  or precision matters. `sprintf`'s fast `%f` / `%e` / `%g` use `spf_scale` there
  (doubles and a fused multiply-add, exact; ties go to `snprintf`), `long double`
  elsewhere. Test: `sprintf_floats_and_base64_input`. A number becomes text
  through `strada_num_g15` (runtime, VM, JSON): never `snprintf("%.15g")`, which
  is five times slower on ARM and writes "3,14" in some locales.
  Every program contains it, so it must not call libm: that loads libm.so at each
  start (bench_startup +16%).
- **Builtin handlers**: `gen_builtin_g1` ... `g8` are asked in that order, so a
  second handler for a name further down is never reached (64 were removed).

### Stack Traces and Introspection

- Uncaught exceptions automatically print stack traces
- `core::stack_trace()` - Manual stack trace as string
- `core::caller()` - Returns hash with `function`, `package`, `file`, `line` of calling frame
- `core::caller($level)` - Optional level: 0 = immediate caller, 1 = caller's caller, etc.
- `--no-stack-trace` flag to disable for performance
- `core::set_recursion_limit($n)` - Deep recursion protection (default: 1000). Part of stack-trace tracking, so only active in programs that use try/throw/caller/stack_trace (or `--stack-trace`). Calls deeper than the 256-entry frame array are counted (`strada_call_overflow`) rather than recorded, so the limit is exact; a try frame saves the logical depth (`strada_stack_mark`) and a throw restores it.

```strada
my scalar $info = core::caller();
say($info->{"function"});  # caller's function name
say($info->{"file"});      # source file
say($info->{"line"});      # line number
my scalar $grandparent = core::caller(1);  # one level up
```

### Binary Data

```strada
my str $packed = core::pack("NnC", 0x12345678, 80, 255);
my array @parts = core::unpack("NnC", $packed);
core::ord_byte($str);  core::get_byte($str, $pos);  core::byte_length($str);
my str $b64 = core::base64_encode($data);
my str $raw = core::byte(255);   # single raw byte 0xFF (length 1)
```

**`chr()` vs `core::byte()`**: `chr(n)` is **codepoint-oriented** — `chr(255)`
is the character U+00FF, which is 2 bytes in UTF-8 (`0xC3 0xBF`), and `chr(256+)`
is a wide character. `core::byte(n)` is **byte-oriented** — the single raw byte
`n & 0xFF`, never UTF-8 encoded. Build binary data (for base64 / pack / sockets
/ files) from `core::byte()`, not `chr()`; otherwise high bytes expand to
multi-byte UTF-8 before the binary sink sees them. `get_byte`/`ord` read either
back.

### Performance Hints

```strada
my array @data[1000];           # Pre-allocate array capacity
my hash %cache[500];            # Pre-allocate hash capacity
core::hash_default_capacity(1000);
reserve(@arr, $n);              # core::array_reserve(@arr, $n) is an alias
```

**Runtime optimizations** (automatic, no code changes needed):
- **Tagged integers**: Integers encoded in pointers — zero heap allocation
- **Inline accessor calls**: Zero-arg `has` accessors bypass method dispatch
- **Int arithmetic**: `expr_is_int_typed()` detects int-typed expressions → `STRADA_MAKE_TAGGED_INT()` instead of `strada_new_num()`. Applies to int literals, int variables, int return types, `+=`/`-=` on int vars, and int comparisons in conditions
- **Single-lookup hash compound-assign**: `$h{k} op= rhs` (`+=`, `-=`, `.=`, `/=`) compiles to one `strada_hv_compound{,_sv,_ph}()` call — one hash probe and an in-place slot update instead of the old fetch_owned + store pair (two probes, key hashed twice, incref/decref of the old value). ASCII literal keys pass a compile-time djb2 hash (`_ph`). A fresh key's first `+=` stays a tagged int (undef treated as int 0 when the RHS is tagged), and `.=` appends via `strada_concat_inplace` on the slot — O(appended bytes). Tied/key-locked hashes fall back to FETCH/compute/STORE inside the runtime so handlers and lock checks still fire. Array element compound-assign (`gen_array_compound_assign`) still uses the get/set pair with the int-preserving tagged check
- **Int parameter skip**: `int` params skip incref/decref/cleanup entirely (tagged ints are immortal)
- **Inline constructors**: `Pkg::new(...)` compiles to direct hash construction, including inherited classes
- **Range map/grep → native C loops**: `map {...} (A..B)` / `grep {...} (A..B)` with int-typed bounds iterate natively — no input-array materialization (`grep {...} (1..1e6)` no longer builds a million-element array). `$_` is a tagged int per iteration. Mirrors the foreach range path
- **Range foreach → native C loop**: `foreach my $i (START..END)` with int-typed bounds (per `expr_is_int_typed`) compiles to `for (int64_t ...)` — no `strada_range` array materialization, no per-iteration `array_get`. The loop variable is rebuilt per iteration with `strada_new_int` (tagged for the practical range) and registered int-typed for the body. Bounds evaluate once; `5..1` iterates zero times (matches `strada_range`). Non-int ranges and non-range lists use the array path
- **Method dispatch cache**: `strada_method_call` resolves via a 64-entry direct-mapped inline cache keyed by (blessed-pkg pointer, method-name hash), invalidated by a generation counter bumped on method/inherit/modifier registration. Literal method names compile to `strada_method_call_ph(obj, "name", args, HASHu)` with a compile-time djb2 hash (ASCII names only), skipping the per-call strlen+hash. Each entry also caches whether the method has any `before`/`after`/`around` modifier in its MRO, so programs that use hooks somewhere don't pay an MRO walk on every unrelated method call
- **Per-call-site monomorphic dispatch cache**: each literal-name method call site additionally gets a function-scope `static StradaCallSite` and calls `strada_method_call_cs(obj, "name", args, HASHu, &site)`. When the receiver's blessed class matches the site's last dispatch (and the method has no modifiers), dispatch is two compares + an indirect call — no global cache probe, no name strcmp. Same generation-counter invalidation as the global cache; polymorphic sites just refill. `isa`/`can` are excluded (intercepted as UNIVERSAL methods before lookup); dynamic `$obj->$name()` keeps using `strada_method_call`
- **Per-package method index + cached flattened MRO**: each `OopPackage` keeps an open-addressed hash over its methods (rebuilt on registration) and a lazily-built flattened MRO validated by the same generation counter, so cache-miss resolution, `can()`, AUTOLOAD probing, and operator-overload lookup walk the flat MRO with one hash probe per package instead of recursive O(methods × depth) strcmp scans. Resolution order (depth-first left-to-right, deduped) is unchanged. Works across `import_lib` boundaries: shared libraries don't bundle the runtime, so there is one registry and one generation counter — a lazily-loaded .so registering methods or modifiers invalidates the host's warmed caches (covered by `t/test_import_lib_hooks.strada`)
- **Concat ASCII-flag propagation**: `strada_concat_sv`/`strada_concat_cstr_sv` compute the result's ASCII flag (bit 63) from the operands' existing flags instead of rescanning the combined buffer; only overload-stringified operands are scanned (their own bytes only)
- **Zero-copy `keys()`/`each()`**: key result SVs share the hash key's `StradaString` (`strada_new_str_share_ss` — ss_incref, no byte copy) instead of strdup'ing every key. **COW rule for runtime hackers**: any code that mutates string bytes through an existing `StradaString` (rather than swapping in a fresh one) MUST first check `SS_FROM_PV(pv)->refcount == 1` and clone when shared — the three in-place writers (`strada_concat_inplace`, `strada_concat_inplace_cstr`, `strada_vec_set`) all do this
- **`join()` via `strada_join_sv`**: codegen passes the separator SV directly (no stringify) and the runtime borrows plain-STR elements (no per-element copy) and builds straight into the result `StradaString` (no assemble-then-recopy). ASCII/UTF-8 flags propagate from the parts
- **Decorated string sort**: the default (string) `sort` pre-stringifies non-STR elements once into a shadow array (decorate-sort-undecorate) instead of converting inside the comparator (O(n log n) conversions); all-STR arrays skip decoration. `sort %h` flattens by walking hash entries directly (zero-copy keys, no re-probe)
- **Reusable pcre2 match data**: a one-slot, thread-local cache (`strada_md_acquire`/`strada_md_release`) holding the largest ovector seen replaces per-match `pcre2_match_data` create/free; nested matches (a regex inside an `s///e` callback) fall back to a fresh allocation via the busy flag
- **Condition-level hash-fetch CSE**: `if ($h{"k"} > 0 && $h{"k"} < 100)` compiles to ONE `strada_hv_fetch_owned_ph` in a temp (`emit_condition_cse`). Applies to statement conditions (if/elsif/while/until/do-while/for) when the condition tree is pure (no calls/assignments/increments/regex) and the program never uses `tie` (Semantic sets `uses_tie` on the program node — a tied FETCH is observable per-mention, so any tie disables this program-wide). The hoisted fetch runs even when `&&` short-circuits — safe for untied hashes (reads have no side effects and don't autovivify)
- **Multi-part concat flattening**: `.` chains of ≥3 leaf parts (string interpolation desugars to these) compile to one `strada_concat_multi(n, kind, payload, ...)` call — sizing pass + single exactly-sized StradaString instead of a concat call per part. Part stringification mirrors `strada_concat_sv` exactly (keep them in sync); overloaded-`.`/`""` programs fall back to the pairwise dispatching path for possibly-blessed parts; owned parts use cleanup-push capture (throw-safe). Codegen: `gen_concat_multi` in CodeGenExpr.strada
- **`ord("literal")` constant-folds**: a single ASCII string-literal argument rewrites the call node to an int literal in the semantic pass (Semantic.strada, NODE_CALL branch) — so character-code comparisons can be written readably as `$code == ord("#")` and still compile to plain integer compares with all int-literal optimizations. Multi-byte (UTF-8) literals and non-literal args keep the runtime `ord()`. The lexer's hot loops are written in this style (numeric codes remain only for the EOF sentinel `0` and the `128` ASCII boundary)
- **Direct closure calls**: `$f->(...)` with up to 4 plain arguments calls `strada_closure_call0..4`, which jumps straight to the closure's C function when its parameter count matches (fallback: the general argv path). The callee is not copied when it is a plain local no argument assigns, and in programs without `try` owned argument temporaries are released directly instead of through a mortal scope
- **Leaf methods skip parameter refcounting**: a body made only of arithmetic, comparisons, literals, untied element reads and `$self` accessor calls (`node_is_leaf_safe`) takes its parameters without incref/decref. A `return` with no scope cleanup emits no `strada_inflight_push`/`pop`
- **num arithmetic in doubles (2026-11-23/24)**: where a double is wanted (`emit_num_operand`: a `num` variable's initializer, an operand of num arithmetic, a comparison), `/` is `strada_num_div` (header inline, same zero check as `strada_safe_div`) and `**` is `pow()`: no boxed intermediate. `expr_is_num_typed` says an expression is statically a double (num literal/variable, num accessor, `+ - * /` over those and int-typed operands)
- **num attributes (same date)**: a zero-argument call to an inlinable `has num` accessor (`is_inline_num_accessor_call`) reads the slot as a double; `+ - *` over such reads is one double expression with one boxed result; an inlined setter whose argument is num-typed writes the double into the slot's existing value when nothing else refers to it (refcount 1, no meta, and no weak reference exists anywhere in the program: `weak_registry_has_entries`, since a weakened reference to the old number must go undef), else stores a new value (`strada_hv_store_num_ph_len`)
- **`foreach my int $v (@a)` with a C integer loop variable (same date)**: when the body never assigns `$v` and `pf_walk_node` finds nothing that needs a boxed value (closure capture, `\$v`, `__C__` block, mutating builtin) and the function has no `try`/`goto` (`foreach_int_var_unboxable`), `$v` is an `int64_t` read with `strada_array_int_at` (tagged ints untag inline; anything else goes through `strada_to_int`). Applies to any array, not only `array<int>`
- **Attribute slot cache (same date)**: every inlined accessor read and setter store has a function-scope `static StradaAttrSite` (interned key string, entry index, back-off counter). `strada_attr_entry` hits when `entries[idx].key` is the interned key string (pointer compare; `idx < next_slot`, hash not tied or key-locked): that position then holds the attribute in whatever hash it is, so there is no probe and no key compare, and nothing needs invalidating. A miss takes the ordinary path and may update the index (`strada_attr_site_learn`); a read never changes the object, and a site that keeps missing backs off (1, 3, 7 ... 255 misses between attempts, `fails`). A setter that finds the attribute absent from a plain hash inserts it under the interned key (`strada_attr_store_miss`). Keys are interned by the inline constructors (as before) and, for every other way of building an object, by `strada_bless`: classes register their `has` attributes at init (`strada_class_attr_register`), and bless swaps the object's matching keys for the interned strings (own and inherited attributes; skipped while no class has registered any). Objects stay ordinary hashes: `$obj->{k}`, `keys`, `clone`, hand-written constructors and the VM are unaffected. Stores of a reference, array or hash take the ordinary store (cycle bookkeeping). `strada_hv_unwrap_meta_sv` has a no-loop path for a hash or one reference to it. Tests: `t/bugfix_tests/num_div_unboxed.strada`, `num_attr_typed.strada`, `foreach_int_unboxed.strada`, `attr_slot_cache.strada`, `attr_slot_cache_threads.strada`. Against the commit before the cache (interleaved, best of 5): 22 benchmarks within 0.02 s either way (binary_trees and closures identical in instructions), the object benchmark 0.52 s to 0.42 s, a bless-then-fill class (keys not interned at bless) 0.11 s to 0.09 s
- **Compiled performance round (2026-12-10)**: callgrind instruction counts at `-O2` against the commit before: binary_trees -36%, exceptions -27%, sprintf -22%, oop_so -17%, closures -11%. Details in CLAUDE_DEEP_DIVE.md "Compiled performance round (2026-12-10)". In short:
  - `throw` no longer stringifies its value: `strada_exception_msg` is NULL while `strada_exception_value` is set (every reader already preferred the value); only an uncaught exception builds the text.
  - Typed `catch (T $e)` uses a per-site isa cache (`StradaIsaSite`, `strada_isa_cs`), keyed by blessed package pointer and validated by `strada_mc_cache_gen` (inherit / method registration bump it); not used while threading is active.
  - `strada_bless` remembers the last package name it interned (single-threaded only; cleared in `strada_oop_cleanup`).
  - Parameters are released with `strada_param_release` (header inline): a plain decrement when the refcount stays above 0, so passing a value down a call no longer buffers it as a cycle-collector root on every return (the closure pin's rule).
  - `strada_deref_array`, `strada_closure_call0/1/2` are function-like macros over header inlines for the common case; the exported runtime symbols keep their names (definitions written `(name)(...)`).
  - Arrays of capacity 1..8 freed in a single-threaded program go to per-capacity free lists (`array_compact_free`, at most 16384 each) that `strada_array_new_cap` reuses.
  - A `return` whose scope cleanup only releases `int` variables emits no inflight push; other returns use `strada_inflight_push_rv`/`pop_rv`, which skip tagged ints.
  - `sprintf` with a literal format caches its parsed plan per call site (`StradaSprintfSite`, `strada_sprintf_site`, installed by CAS); literal string arguments are per-site immortal values (`STRADA_STR_LIT_SITE`, allocated outside any open request arena). Owned arguments go on the cleanup stack only when a later argument can throw or the program uses overloads/tie.
  - `$i += EXPR` / `-=` / `*=` on an unboxed `int` variable with an untyped RHS is `strada_int_arith_sv` (tagged int: wrapping integer op, as the VM; anything else through double and `strada_num_to_i64_sat`, as before) instead of always going through double.
  - `+ - *` generic paths push the left operand on the cleanup stack only when the right side can throw (or overloads/tie are in the program).
  - `int`/`num` type facts are inherited by anonymous functions (`copy_type_map`), with a closure's own parameters cleared first.
  - Considered and not done: changing bench_binary_trees itself.
  - **Shared undef in containers (same day, the user's decision)**: an `undef` literal stored straight into a container (`[undef, undef]`, `(undef, ...)` list items, `{k => undef}`, `$a[i] = undef`, `$h{k} = undef`) compiles to `strada_undef_static()` instead of `strada_new_undef()` (the parser marks the node `in_container`: `ast_mark_container_undef` in `ast_add_array_elem`, `ast_add_hash_pair(_expr)` and element `=`). bench_binary_trees -15.4%. Every in-place change of an element (`.=`, `+=` and the other compound operators, `++`/`--`, `chomp`/`chop`, `s///`, `tr///`, lvalue and 4-argument `substr`, autovivification through the element, foreach aliasing, `\$a[i]`) already copied a shared value first, since out-of-range reads have always stored the shared undef (`$a[0] = $b[99]`); `t/bugfix_tests/shared_undef_in_containers.strada` checks each one. New code that changes a value in place must check `STRADA_SV_IS_NONRC` / refcount first. Found on the way: `my @a = (undef)` / `@a = undef` made `@a` a plain undef on both backends (a later `push` was lost); `undef` now counts as one value (`is_scalar_expr`; VM `compile_array_init_expr`).
  - **Follow-up the same day (the user's requests):**
    - **Element references alias the element** (both backends; Perl). `\$a[i]`, `\$r->[i]`, `\$h{k}`, `\$r->{k}` compile to `strada_elem_ref_av` / `strada_elem_ref_hv` (`gen_elem_ref` in CodeGenExpr; programs that use tie keep the old code): the slot first gets a value of its own when it holds a tagged int, nothing, or an immortal (a tagged int had no heap object, so the reference pointed at a detached copy and `${\$a[0]} = 10` changed nothing; a missing element was a reference to the shared immortal undef); a missing element is created, a negative index past the start dies "Modification of non-creatable array value attempted, subscript N", and the container autovivifies as for a store. VM: `BUILTIN_ELEM_SREF` makes a scalar reference in element mode (`VMScalarRef.elem_mode`/`elem_cont`/`elem_idx`/`elem_key`); every store through a reference's cell calls `vm_sref_elem_writeback`. Known gap on both backends: assigning to the element after taking the reference (`$a[0] = 99`) replaces the slot's value, so `$$r` keeps the old one (Perl: 99); two references to one element share a value compiled but not in the VM.
    - **`\` takes the whole postfix chain** (Parser `parse_primary` BACKSLASH branch: `parse_postfix(parse_primary)`): `\$h{a}{b}` is `\($h{a}{b})`; it parsed as `(\$h{a})->{b}`.
    - **`$x = $x OP E;` is `$x OP= E;`** for OP `+ - *` (and `E + $x`, `E * $x`) as a statement on an unboxed `int` variable when E is pure (`self_arith_to_compound`, `hca_rhs_pure`; no tie or overloads in the program). The compound path does integer arithmetic for an untyped E: 54.5M -> 15.2M instructions on a 3M-iteration loop; results, overflow included, are the same. Untyped and `num` targets already compiled to identical code. VM not changed (3-7% there).
    - **Method calls skip the list check when the name cannot return a list**: `cg_ucall_kind` returns 0 for a method call when every function of that method name in the program (`method_single`, built next to `all_func_names`; any package, main included) is declared int/num/str/void or is scalar with `ret_never_list`. Off (`method_single_off`) in library builds, with imported objects/libraries, or with an `AUTOLOAD` anywhere; a method with modifiers keeps the check. Generated constructors are `ret_never_list` (their callers no longer wrap the result).
    - Tests: `t/bugfix_tests/elem_ref_aliases_element.strada`, `method_single_value_no_check.strada`.
  - **Class-instance pool (same day)**: bench_oop -12.9% instructions. The pool and no-DESTROY lookups remember their last hit, pooled constructors skip releasing the shared undef the pool leaves in each slot, and the pool's own checks run once (`strada_instance_pool_ok` / `strada_instance_pool_store`). Splitting `strada_free_value` into a small front and a slow part made every other free 1-4% slower; keep the pool path inside it. Details in CLAUDE_DEEP_DIVE.md "Class-instance pool, cheaper free and reuse". Test: `t/bugfix_tests/instance_pool_children_released.strada`.
  - **Literal-key slot cache (same day)**: every ASCII literal-key read or store of a hash (`$h{"k"}`, `$r->{"k"}`) uses the `has` accessors' slot cache (`strada_attr_fetch_owned` / `strada_attr_store`; site emitted inline by `emit_hv_site_key` in CodeGen.strada). Stores that insert a key insert the interned key string, so Perl-style objects built with `$self{"k"} = ...` hit on later reads; hashes built elsewhere (parsers, literals) back off and take the ordinary path. bench_oop_so -8.5% (round5 -3.2%, json -1.2%, nothing increased). `hash_get_slot` and `arena_release_backbone` are `always_inline` (gcc stopped inlining them: bench_gc +2.4%). Details in CLAUDE_DEEP_DIVE.md "Slot cache for literal-key hash access". Test: `t/bugfix_tests/literal_key_slot_cache.strada`.
  - **Shared-library OOP round (2026-12-19)**: bench_oop_so -10.8% instructions, bench_oop -1.2%, bench_round5 -0.7%, bench_hotpaths and bench_gc -0.1%; bench_json +0.13% and bench_data +0.14% (compiled, against d535bfb; array_hash unchanged; the VM is not affected). Three changes and one tweak. (1) A literal-key or computed-key hash store keeps its owned value on the cleanup stack through `strada_cleanup_push_v` / `strada_cleanup_pop_v` (header inlines that do nothing for a tagged integer, which is never freed; both must get the same value). (2) `$v->{k} = x` / `$v->[i] = x` on a plain scalar calls `strada_autoviv_slot_ref_il`, which decides "already holds a value" inline and calls the runtime only for undef. (3) `strada_attr_fetch_owned` / `strada_attr_store` read the site's back-off counter only after a miss: a slot-cache hit is right whatever the counter says, so a hit pays no test of it; a site that is backing off pays the entry checks before its ordinary lookup (that is the bench_json cost). The tweak: `has_no_destroy_cached` lost one compare. With the three changes alone gcc compiled that untouched function one instruction longer (bench_oop +0.25%, bench_json +0.04%, bench_data 0); the -1.2% on bench_oop and the +0.14% on bench_data come from the tweak. These matter most for programs linked against the runtime's native code (`import_lib` hosts), where `strada_cleanup_push` and friends are real calls. Test: `t/bugfix_tests/store_int_no_cleanup_slot.strada`.
  - **Bootstrap trap found on the way**: the frozen bootstrap ignores `index`'s third argument, so a compiler-source scan loop using `index($s, $t, $pos)` hangs stage 1. Use `index(substr($s, $pos, $n - $pos), $t)`.
  - Tests: `t/bugfix_tests/throw_stringify_lazy.strada`, `closure_captured_int_typed.strada`, `int_compound_untyped_rhs.strada`, `sprintf_site_literals.strada`, `bless_class_name_cache.strada`, `binary_tree_nodes_reuse.strada`.
- **LTO at -O2+**: `-flto` at `-O2`+, `-march=native` at `-O3`/`-Ofast`

### Compiler Flags

```bash
./strada -w input.strada        # Enable warnings (unused variables)
./strada --strict-types input.strada  # Stage-0 type warnings (see below)
./stradac -t input.strada out.c # Show compilation phase timing
./strada -p input.strada        # Function-level profiling (timing to stderr)
./strada --full-profile input.strada  # Line-level profiling (writes strada-prof.out)
./strada -O2 input.strada       # Optimization with LTO (-flto)
./strada -O3 input.strada       # LTO + -march=native
./strada -Ofast input.strada    # Aggressive optimization + LTO + -march=native
```

### Diagnostics Format (2026-08)

All compiler diagnostics carry a source location:

- **Lexer errors**: `file:line: msg` (`lex_error` in Lexer.strada), with
  `file:line:col` where a column is known (unexpected character; token-start
  column). Unterminated string/comment errors point at the opening line, not
  EOF. `lex_tokenize_file(source, filename)` is the filename-carrying entry
  point; bare `lex_tokenize` (synthetic sources, e.g. `s///e` replacement
  re-lexing) falls back to `line N: msg`.
- **Parse errors**: `file:line: msg` (`parser_error`). Module sub-parsers get
  their filename set in `load_module`, so errors in `use`'d modules name the
  module's own path.
- **Semantic errors/warnings**: `file:line: error|warning: msg`. Function AST
  nodes are stamped with a `file` at module-merge time (module path) and at
  the end of `parse_program` (main file / synthesized functions);
  `semantic_error`/`semantic_warn` take `$ctx` and read `$ctx->{"cur_file"}`,
  set per-function in both semantic passes. Nodes without a file fall back to
  the old `error: msg at line N` format.

**Preprocessor (2026-11)**: the lexer handles every directive itself,
with or without `-D`, in every file it reads: `#if/#ifdef/#ifndef/#elif/#else/
#endif/#define/#undef`, plus `#include "file"` / `#include <file>`, `#error`
and `#warning`. An included file is tokenized as its own source and its tokens
are spliced in (`lex_pp_include`), so its diagnostics name it and keep its line
numbers; tokens carry `file` and `parse_function` stamps it on functions;
`#define`s made in it stay in effect after it. `"file"` is looked up next to
the including file, then in `STRADA_INCLUDE_PATH` (the driver sets it from
`-I`). With `-D` the driver still runs `stradapp`, now with `--defer-include`
so it leaves `#include/#error/#warning` lines for the lexer (no line shift).
`#else`/`#elif` after `#else` is an error in both, and `#define NAME=VALUE`
means NAME is VALUE in both. Interpolated `${...}` expressions are located on
their own line, also inside heredocs.

**Multi-error reporting (2026-08)**: one compile reports every error, not
just the first.

- **Semantic**: `semantic_error` accumulates into `$ctx->{"errors"}` and
  RETURNS — analysis continues, all errors print at the end (capped at 25
  shown), then one `die("compilation failed: N semantic errors")`. Every
  error site must therefore be fall-through-safe: an error may suppress
  behavior but must never leave state that crashes later analysis.
- **Parse recovery (function boundary)**: `parse_program`'s function branch
  calls `parse_function_guarded`, which invokes `parse_function` through
  **`strada_call_named_guarded(name, arg)`** — a runtime builtin that dlsyms
  the process's own symbol (stradac's functions are non-static globals in a
  `-rdynamic` binary) and calls it under a hand-rolled try frame, returning
  `[1, result]` / `[0, errmsg]` / `[-1]` (symbol unavailable → caller falls
  back to a direct fatal call). On error: recorded, `parser_resync_toplevel`
  skips to the next top-level keyword at brace depth 0, counted from the start
  of the broken function (or to a named function or `package` line at any depth,
  for a missing `}`), parsing continues (capped at 20). All recovered errors print at end of
  `parse_program`, then one die — semantic analysis never runs on a partial
  AST. Config-level items (`use`/`import_*`) stay fatal-on-first by design.
  This runtime-assisted shape exists because the frozen bootstrap compiles
  NONE of: `try/catch`, `__C__` blocks, `extern func` declarations, `\&func`,
  or `undef`-initializers — a bare unknown builtin call (emitted by the
  bootstrap as a direct C call) is the one mechanism that works everywhere.
  Like all new compiler-callable runtime builtins (see
  `strada_read_meta_section`), it is wired in Semantic (`$b{...}`),
  CodeGenBuiltins (both dispatch sites), CodeGen `owned_set`, both runtime
  headers — and requires a full `make`, never `make quick`.
- **`--check`** (stradac + driver): syntax/semantic validation only — stops
  after `semantic_analyze`, writes no C, runs no cc. `<output.c>` optional.
  Exit 0 clean / non-zero with located errors. The editor-integration hook.

**Columns + caret snippets (2026-08)**: errors render gcc-style — location,
the offending source line, and a caret:

```
app.strada:2:19: Unexpected character: `
    my int $a = 3 ` 4;
                  ^
```

- **Token columns are stamped centrally**: `lex_next_token` records the
  token-start column on the lexer (`tok_col`, captured after whitespace
  skip), and `lex_tokenize_file`'s loop stamps `$token->{"column"}` — one
  site, not ~55 creation sites. In-token readers (string/regex/qw/__C__)
  pass `$lexer->{"tok_col"}` to `lex_error` for the opener's column.
- **Snippet helpers live in Lexer.strada** (`diag_snippet`,
  `diag_snippet_from_file`, `diag_line_from_source`, `diag_caret_pad`) —
  char_at byte-walk, error-path only, tab-preserving caret pad. The lexer
  renders from its in-memory source; parser and semantic re-slurp by
  filename (skipped for synthetic/unreadable sources). Semantic errors show
  the line without a caret (AST nodes carry line, not column); warnings
  stay single-line by design (`-w` output stays compact).
- `parser_error` emits `file:line:col:` via `parser_current_col` (current
  token's stamped column).

Anything matching diagnostics must accept the `file:line[:col]:` prefix (a
`^warning:` anchor broke when this landed — see `t/t_core.sh`'s strict-types
count). Regression tests: `t/diagnostics_test/run.sh` (19 cases: located
lexer/parser/semantic errors incl. exact columns and caret alignment,
module-file attribution, multi-error, parse recovery, --check).

**Editor support** (`editors/`, 2026-08): Vim runtime tree
(`editors/vim/{syntax,ftdetect,ftplugin,indent}/strada.vim` — highlighting
incl. embedded C in `__C__` blocks, `:make` = `strada --check %` with an
errorformat that parses the located diagnostics and drops snippet lines)
and Emacs `editors/emacs/strada-mode.el` (`strada-mode`, `C-c C-c` =
`strada --check` in compilation-mode — the gcc-style errors match its
built-in GNU pattern). Install instructions in `editors/README.md`. When
diagnostic FORMATS change, update the vim `errorformat` and both READMEs.

**Tree-sitter grammar** (`editors/tree-sitter-strada/`, 2026-08): full
grammar + external scanner (`src/scanner.c`: heredoc bodies via a FIFO
tag queue with serialized state, raw `__C__`/`extern "C"` bodies with
C-string/comment-aware brace counting, column-0 POD) + highlight/injection
queries. Parses the ENTIRE repo corpus with zero error nodes (245
examples, 66 lib modules, compiler sources) — keep it that way: after
language syntax changes, re-run the corpus sweep (`npx tree-sitter-cli
parse --quiet` over examples/ + lib/). `src/parser.c` is generated
(`tree-sitter generate --js-runtime native`, version 0.27.2, no Node needed, from grammar.js) but committed. Scanner
gotchas learned the hard way: external scanners run BEFORE internal
whitespace skipping (skip leading ws yourself, with skip=true); error
recovery marks ALL external tokens valid (bail or c_block_body eats the
file); string internals must be token.immediate AND higher lexical prec
than comment tokens (or a literal "/*" in a string loses the lexing race
and the comment swallows the closing quote).

### Full Profiling (Line-Level)

```bash
./strada --full-profile myprogram.strada && ./myprogram   # Writes strada-prof.out
strada-proftext strada-prof.out                            # Text report
strada-profhtml strada-prof.out profhtml/                  # HTML report
```

Programmatic API: `core::full_profile_start("file.prof")` / `core::full_profile_stop()`. The `-p` flag is simpler function-level timing to stderr.

### JIT Library

```strada
use lib "lib";  use Strada::JIT;
Strada::JIT::init();
my scalar $r = Strada::JIT::eval("1 + 2");  # Runtime eval, returns 3
```

**Strada::JIT notes (Audit 20 V5)**: with tcc the generated
`__strada_init_globals` is made non-static and called after dlopen (tcc drops
`__attribute__((constructor))`, so methods/inheritance were never registered).
Top-level `our` declarations are recorded (`register_our_decls`) and
re-declared at package level in every later snippet. Named funcs after other
statements are hoisted (`jit_hoist_named_funcs`); function/brace extraction
runs on `strip_strings_and_comments()` output (heredoc bodies, strings,
regexes blanked). A redeclared tracked `my` of the same type is restored
first, so `my $n = $n * 2` sees the old `$n`. `reset()` no longer
dlcloses: closures from earlier evals stay callable. `is_balanced()` is 0
for input ending in a binary operator. `my` and `our` variables of one name and different sigils are separate
variables (2026-12-19, see "Sixth pass").

**lib/Eval (Strada::Interpreter) notes (Audit 20 V5)**: every eval runs in a
fresh VM seeded from / exported to the session store `%g_eval_vm_globals`.
`vm_to_sv`/`sv_to_vm` (interpreter/vm.c) memoize by identity
(`vm_conv_begin/end` widen one memo over all globals + the result), so
aliases, cycles and shared DAGs survive (no depth cap; linear time); nested
containers convert to REFs and results/exceptions to scalars
(`vm_value_to_sv_scalar`). A blessed ref whose class the VM program defines
converts back to a VM object. Closures/methods of an earlier eval's VM run
through `vm_foreign_call`, with `vm_foreign_vm_call_hook` syncing that VM
with the store (generation `eval_sync_gen`, epoch bumped by `reset()`).
Eval-defined classes get host `strada_inherit` + an `AUTOLOAD` trampoline
into the latest eval VM (typed catch, `$obj->method()` from the host; `can()`
does not see them). Tokens are renumbered to the user's lines
(`eval_sb_*`), and VM compile errors (stderr) are captured into the
exception. The session mutex is taken with `strada_gc_mutex_lock` (runtime:
GC-safe while waiting; a waiter used to stall every stop-the-world
collection). A redeclaration with an initializer is seeded (old value
visible in the initializer); one without starts undef. Tests:
`t/audit_r20/eval_v5.strada`, `t/audit_r20/jit_v5.strada`,
`t/leak_tests/test_audit_r20_eval_jit_leaks.strada`.

### Heredocs

```strada
my str $text = <<EOT;
This is a multi-line
string literal.
EOT

my str $raw = <<'EOT';
No escape sequences: \n stays literal.
EOT

my str $interp = <<"EOT";
Same as bare <<EOT (double-quoted).
EOT
```

Semicolon goes on the `<<EOT;` line. Heredocs follow Perl exactly (2026-11):
- **Every body line keeps its newline**, the last one too: `<<EOT` with the
  single line `hi` is `"hi\n"`. Before, the final newline was dropped.
- **Forms**:
  - `<<EOT` and `<<"EOT"` process escapes and `${name}` interpolation.
  - `<<'EOT'` and `<<\EOT` are literal.
  - `<< "EOT"` may have spaces before a quoted delimiter, and a quoted
    delimiter may contain any characters (`<<"END OF TEXT"`). `<<""` ends at
    the first empty line.
  - `<<~EOT` (and `<<~"EOT"` / `<<~'EOT'`) is indented: the terminator may be
    indented, and its indentation is removed from every body line. A
    non-blank line without that indentation is a compile error ("Indentation
    on line N of here-doc doesn't match delimiter").
- The lexer (`compiler/Lexer.strada`, the `<<` branch of `lex_next_token`),
  its preprocessor skip scanner, the REPL's `is_balanced`
  (`interpreter/Main.strada`) and Strada::JIT's `strip_strings_and_comments`
  all recognize these forms.

### Perl Compatibility

- **`$_` default**: `chomp()`, `uc()`, `lc()`, `length()`, `ucfirst()`, `lcfirst()`, `trim()`, `defined()`, `ref()`, `chr()`, `ord()`, `say()`, `print()`, `chop()` all default to `$_` with no args
- **Bare `shift`/`pop`**: Default to `@_` — `func process { my $first = shift; }`
- **`chomp($s)`**: Strips trailing `\n`/`\r\n` in-place
- **Autovivification**: `$h{"a"}{"b"}{"c"} = 42;` auto-creates intermediates
- **`splice`**, **`each`**, **`select`**, **`reverse`**, **`isa`/`can`**, **`core::signal`**, **`goto`** — all supported
