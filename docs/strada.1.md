# strada

Compile and run Strada programs

## SYNOPSIS

**strada** [*options*] *input.strada* [*extra.c* ...] [*extra.o* ...] [*extra.a* ...]

**strada** **--shared** *library.strada*

**strada** **--static** *program.strada*

**strada** **-M** *file_or_dir*

**strada** **--repl**

**strada** **--script** *file.st*

**strada** **--check** *input.strada*

## DESCRIPTION

**strada** is the main driver script for compiling Strada programs. It wraps the **stradac** compiler and **gcc** to provide a streamlined compilation experience, similar to how `go build` or `rustc` work.

Strada is a strongly-typed programming language inspired by Perl. It features Perl-like syntax with sigils ($, @, %), strong static typing, and compiles to efficient native executables via C.

Source files are *NAME*.strada, or *NAME*.sa for a program and *NAME*.sm for a module. `use Foo;` finds `Foo.strada` or `Foo.sm`; both in one directory is an error.

## OPTIONS

- **-c**
  Keep the generated C file after compilation. Useful for debugging or inspecting the generated code.

- **-r**, **--run**
  Run the program immediately after successful compilation.

- **-o** *file*
  Specify the output file name. By default, the output is named after the input file without its extension (.strada, .sa or .sm).

- **-O** *level*
  Set gcc optimization level (0, 1, 2, 3, s, fast). Default is 2 (or the level named by **STRADA_DEFAULT_OPT**). At -O2 and above, -flto (link-time optimization) is automatically enabled for cross-function inlining. At -O3 and -Ofast, -march=native is also added.

- **-fno-lto**, **--no-lto**
  Skip link-time optimization. Useful for test/dev builds — gcc finishes in a fraction of the time, at the cost of some cross-module inlining in the final binary. The pre-built runtime is compiled with `-ffat-lto-objects`, so this flag lets you link against it without paying for an LTO pass.

- **--deps**[=*FILE*]
  Write a make dependency file: the output depends on the input and on the
  source of every module the compile resolved, also the ones reached only
  through another module. Without *FILE*, the output's name with its
  extension replaced by `.d`. Include it from a Makefile (`-include
  Foo.d`) to rebuild an object when any module it was compiled against
  changes. Files brought in with `#include` are listed too.

- **--deps-interfaces**
  As **--deps**, for projects built from module objects (`strada -M`). A
  module the compile knew only through its object is listed by that
  object's interface stamp, *OBJECT*`.ifstamp`, in place of the module's
  source. A `-M` build with this option writes the stamp next to its
  object and rewrites it only when the module's interface changes
  (functions, signatures, classes, attributes), so under make a change
  inside a function body rebuilds that module alone, and an interface
  change rebuilds the modules that use it. A module the compile read from
  source is still listed by its source. Use it on every `-M` build of the
  project and include the `.d` files.

  A stamp is rewritten by its module's build, and modules may use each
  other, so no make rule ties a stamp to its object (that would be a
  circular dependency). Run make over the objects until a pass rebuilds
  nothing; each pass is a new make, which looks at the stamps again:

  ```make
  objects:
  	@n=0; while [ $$n -lt 8 ]; do : > rebuilt.flag; \
  	  $(MAKE) -s $(OBJECTS) || exit 1; [ -s rebuilt.flag ] || break; n=$$((n+1)); done
  %.o: %.strada
  	@echo x >> rebuilt.flag
  	strada -M --deps-interfaces $<
  -include $(OBJECTS:.o=.d)
  ```

  One pass is enough when nothing changed or only function bodies did; an
  interface change takes a second pass for the modules that use it.

- **--no-pch**
  Do not use a precompiled runtime header. Without debug information and without LTO (-O0, -O1, -Os, and -M objects), the compile of the generated C uses a precompiled copy of `strada_runtime.h`, kept per compiler and flag set in **STRADA_PCH_CACHE_DIR** (default `~/.cache/strada/pch`). The output is the same either way. **STRADA_PCH=0** in the environment does the same.

- **--no-site**
  Do not look for modules in the packages installed with **pacco --user** or **pacco --system**.

- **-L** *path*
  Add a library search path with high priority. These paths are searched first when resolving `use`, `import_lib`, `import_object`, and `import_archive` statements.

- **-LL** *path*
  Add a library search path with low priority.

- **-l** *lib*
  Link with the specified library. For example, `-l ssl -l crypto` to link with OpenSSL.

- **-I** *path*
  Add an include path for C headers. Useful when using `__C__` blocks or extern functions.

- **-g**
  Enable source-level debugging. Emits `#line` directives so gdb shows Strada source lines, plus DWARF debug symbols.

- **--c-debug**
  Enable C-level debugging only. Includes DWARF symbols but no `#line` directives, so gdb shows the generated C code.

- **-p**, **--profile**
  Enable function profiling. The compiled program tracks timing and call counts, printing a report at exit.

- **--full-profile**
  Enable line-level profiling instrumentation (similar to Perl's Devel::NYTProf). Implies `-g` (debug/line info). The compiled program writes a `strada-prof.out` binary file on exit. Use `strada-proftext` or `strada-profhtml` to generate reports from the profile data.

- **--shared**
  Compile as a shared library (.so). The library can be loaded at runtime with `import_lib` or via `core::dl_open()`.

- **--static**
  Compile as a fully static binary with no dynamic library dependencies. Produces portable executables.

- **--static-lib**
  Compile as a static library archive (.a) that includes the Strada runtime. Use `import_archive` to link against it. Prebuilt module objects the library links are bundled, and all of them are kept in a program that links the archive, also the ones reached only through `use` (a plugin that registers itself, a class with attributed functions).

- **--tcc**
  Compile the generated program with **tcc** (the Tiny C Compiler) instead of gcc and link the object with the C compiler. Much faster compilation (especially on large programs), at the cost of unoptimized output — good for fast edit/run iteration. Full runtime features are preserved. Requires `tcc` in `PATH`.

- **--split-main**
  Write the generated C as up to 25 files (`shard_00.c` with `main()`, the globals and start-up code; the other functions bucketed by a hash of their name) and compile them in parallel, one C compiler per CPU. Each C compiler process needs a fraction of the memory one large file needs, and a rebuild recompiles only the files whose functions changed. Works for executables and `--shared` libraries, at any optimization level; the shards are kept in a private scratch directory. A function with a `__C__` block stays in `shard_00.c`. A program that uses `import_lib` is built as one file (with a warning). Cannot be combined with `--tcc`, `-c`, `--object`, `--static-lib`, `--static` or `-M`.

- **-D***NAME*[**=***value*]
  Define a preprocessor macro (e.g. `-DHAVE_MYSQL`): it is visible to `#ifdef`/`#ifndef` conditionals in Strada source and is passed through to the C compiler. Repeatable.

- **--object**
  Compile to an object file (.o). By default the .o contains only the input file's own symbols — anything brought in by `use` lives in *that* module's `.o`, not yours. Combine with `--object-full` to bundle every transitively-used module's compiled code into one self-contained `.o`.

- **--object-full**
  Compile to a `.o` that bundles all `use`d module code as well (the legacy pre-separate-compilation behaviour). Use this when you want a single drop-in `.o` for distribution.

- **-M** *file_or_dir*
  Precompile module(s). With a file, produces a sibling `.o` containing only that file's own symbols. With a directory, walks recursively and produces a sibling `.o` for each `.strada` and `.sm` file underneath. The resulting `.o`s are picked up automatically by `use Foo;` when sitting next to `Foo.strada` or `Foo.sm` (mtime-fresh). A file compiled this way must name every module it calls with `use` (or declare the function with `extern func Pkg::name(...) TYPE;`); a call to a function it does not declare gets a warning, because its arguments are then passed without list or hash packing.

- **--use-artifacts**
  Prefer a fresh precompiled sibling `Foo.o`/`Foo.so` over re-parsing `Foo.strada` when resolving `use Foo;`. **This is the default.** A module's interface is read in-process from its `.strada_meta` section (no subprocess, no `dlopen`, no module code executed at compile time). Two freshness gates apply: the artifact must be at least as new as its source *and* as new as `stradac`; otherwise the source is recompiled. Note that the chosen `.o` is linked into your binary, so `--use-artifacts` trusts the sibling artifact in your tree over the source you can see.

- **--no-use-artifacts**
  Disable the above: always recompile `use`d modules from their `.strada` source, ignoring any sibling `.o`/`.so`. Use this when you want "compile exactly the source in front of me" (untrusted trees, or to rule out a stale artifact). The explicit **import_object** / **import_lib** / **import_archive** forms are unaffected and always honored. Equivalent to `STRADA_USE_ARTIFACTS=0`.

- **--import-lib** *path*
  Load a Strada-module shared library (`.so`) at runtime, exactly as if the source contained `import_lib "path";`. A Strada-module `.so` passed as a bare positional argument is treated the same way. (Plain C `.so`s are linked, not import_lib'd.)

- **--module-cache**
  Use and warm the precompiled module cache (separate compilation, keyed by source path and `-D` define set). Implies **--use-artifacts**. Speeds up rebuilds of multi-module projects.

- **--clear-module-cache**
  Wipe the module cache directory and exit. Always safe; the next `--module-cache` build regenerates it.

- **--embed-ldflags**
  Print the link flags a C program needs to load Strada **--shared** libraries (the runtime object, the libraries it uses, and `-rdynamic`), then exit: `cc -o host host.c $(strada --embed-ldflags)`. A `--shared` library does not contain the runtime. See `extern func` in the FFI guide.

- **--strict-types**
  Enable stage-0 gradual type checking: compares declared types against a best-effort static expression type and emits warnings (never errors) on likely mismatches. `scalar`/`dynamic`/unannotated values never warn.

  A source file that says `use strict "types";` gets the same checks as
  errors for that file, with or without this flag, plus element types
  (`array<int>`, `hash<str, num>`).
- **--no-stack-trace**
  Omit stack-trace frame tracking from the compiled program. Slightly faster; uncaught exceptions no longer print a Strada call stack.

- **--no-gil**
  Build the program without the thread lock: threads run in parallel, and the program must lock all shared data itself. Recorded in the program that contains `main`.

- **--gil-interval-us** *N*
  How long a busy thread keeps the thread lock before handing it over, in microseconds (1 to 1000000, default 5000).

- **--gil-polls**
  Emit the loop handover checks in a library built on its own (a program that starts threads gets them automatically).

- **--hold-operands**
  Keep every value read from a shared variable, an array element or a
  dereference alive until its statement ends. Automatic in a program
  with `use overload` or tie; use it for a library whose callers pass
  it overloaded or tied values.

- **--no-gc**
  The program starts with the cycle collector off. `core::gc_enable()` turns it on.

- **--exit-task-wait-ms** *N*
  How long the program waits at exit for thread-pool tasks that are still running (0 to 3600000, default 1000).

- **--pgo-record** *DIR*, **--pgo-use** *DIR*
  Build a program by a profile of itself, in three steps:

      strada -O2 --pgo-record prof app.strada     # a slower program that records
      ./app ...                                   # run it as it is really used
      strada -O2 --pgo-use prof app.strada        # the fast one

  gcc then arranges the program and the runtime for the paths that were taken. How much that gives depends on the program: 1 to 14% less time in our measurements. The profile is written when the program ends, or is stopped with SIGTERM, SIGINT or SIGHUP. Record again after larger changes: a function that changed since is built as usual. Both steps compile the runtime too, so they take longer than an ordinary build. Programs only (no libraries), and gcc only.

- **--no-regex-jit**
  Match regular expressions without machine code. Without this option a pattern that is used 16 times, or on a text of 8 KB or more, is compiled to machine code, which matches several times faster. Use it on a system that does not let programs make code at run time, or to compare. `core::regex_jit_after(1)` in a program makes that code at a pattern's first use.

- **--no-pool**
  Debugging: turn off the runtime's free-list pools, so valgrind and AddressSanitizer report each block at the call that allocated it. Slower.

- **--debug-bless**
  Debugging: trace `bless` and method dispatch to standard error.

These settings are fixed when the program is built. A built program reads none of them from the environment.

- **--check-cleanup**, **--check-cleanup=warn**
  Debugging: abort when a function returns with an unbalanced cleanup stack; with `=warn`, report and continue.

- **--check**
  Syntax/semantic check only: runs the parser, semantic analysis and the code generator (so unknown `core::`-style builtin names are caught), but writes no C and runs no C compiler. Reports every error found (with `file:line:col` locations and source snippets). Exit status 0 if clean, non-zero otherwise. Intended for editor integration.

- **-w**, **--warnings**
  Show compiler warnings (unused variables, etc.).

- **-v**, **--verbose**
  Verbose output. Shows the commands being executed.

- **-h**, **--help**
  Display help message and exit.

- **--version**
  Print the version, such as `strada 0.9.0 (14f7d22, 2027-01-01)`: the number, and the commit it was installed from with that commit's date. Please give the whole line in a bug report. Before 1.0, a change that can alter or break an existing program raises the second number; the third is for fixes and speed.

- **--repl**
  Start the interactive REPL (Read-Eval-Print Loop), routed through **strada-jit**. The JIT compiles each balanced chunk to a `.so` and dlopens it, so the REPL supports the full Strada language (closures, try/catch, OOP, etc.). Compiler backend is auto-detected: **tcc** when installed (snappier per-line latency), **gcc** otherwise. Override with `--compiler=tcc` or `--compiler=gcc`.

- **--doc** [*topic*]
  Open documentation for *topic* via **stradadoc**.

- **--script** *file*
  Compile and run a Strada script via **strada-jit** in whole-file mode: the entire file is handed to `stradac` once and the resulting binary is exec'd. Defaults to `gcc` (the latency cost is amortised over the whole script and gcc enables `try/catch`, `const`, `enum`). Pass `--compiler=tcc` for fast TCC compilation, or `--chunked` to fall back to per-statement REPL semantics.

## EXTRA FILES

You can include additional C source files (.c), object files (.o), and static archives (.a) after the Strada source file.

C source files are compiled and linked into the final executable — useful for C interop via `extern` functions.

`.o` and `.a` files are detected automatically:

- **Strada module objects** (recognised by an `__strada_export_info` symbol via `nm`) behave like an implicit `import_object` / `import_archive`. The compiler picks up the package metadata; you can call its functions by their namespace without declaring `import_object` in source.
- **Plain extern-C objects/archives** are simply linked in.

Extern-C link dependencies declared in source via `link_lib "name";` (e.g. DBI declaring `"mysqlclient"`) propagate through the precompiled `.o` and are added to the final gcc link automatically as `-l<name>`.

## EXAMPLES

Compile a simple program:

```
strada hello.strada
./hello
```

Compile and run in one step:

```
strada -r hello.strada
```

Create a shared library:

```
strada --shared mylib.strada
```

Create a static archive (includes runtime):

```
strada --static-lib mylib.strada
```

Create a module-only object file (Foo.o contains only Foo's own symbols):

```
strada --object MyLib.strada
```

Precompile a single module to a sibling `.o`:

```
strada -M lib/MyLib.strada
# -> lib/MyLib.o
```

Precompile every `.strada` in a tree:

```
strada -M src/
# -> sibling .o next to each .strada under src/
```

Use a precompiled module via `use Foo;` (auto-detect):

```
# Given lib/MyLib.strada + lib/MyLib.o (mtime-fresh):
strada main.strada                 # use MyLib; picks up MyLib.o; no re-inlining
```

Bundle all transitively-used modules into one `.o` (legacy):

```
strada --object-full mylib.strada
```

Compile with SSL support:

```
strada app.strada -l ssl -l crypto
```

Create a debug build:

```
strada -O0 -g test.strada
gdb ./test
```

Create a portable static binary:

```
strada --static myapp.strada
```

Start the interactive REPL:

```
strada --repl
```

Run a script file:

```
strada --script myscript.st
```

Profile a program with line-level detail:

```
strada --full-profile myapp.strada
./myapp                                    # writes strada-prof.out
strada-proftext strada-prof.out            # text report to stdout
strada-profhtml strada-prof.out profhtml/  # HTML report
```

## DOCUMENTATION

To view Strada documentation, use the **stradadoc** command:

```
stradadoc                  # List available topics
stradadoc LANGUAGE         # Language guide
stradadoc QUICK            # Quick reference
stradadoc core             # core:: namespace functions
stradadoc math             # math:: namespace functions
stradadoc OOP              # Object-oriented programming
```

You can also view man pages:

```
man strada
man stradac
```

## ENVIRONMENT

- **STRADA_DEFAULT_OPT**
  Optimization level used when no **-O** flag is given (`0`, `1`, `2`, `3`, `s` or `fast`; a leading `-O` is accepted). An explicit **-O** on the command line wins.

- **STRADA_USE_ARTIFACTS**
  Controls whether `use Foo;` prefers a fresh sibling `Foo.o`/`Foo.so` over the source. Enabled by default; set to `0` to disable (equivalent to **--no-use-artifacts**). Any other value (or unset) leaves it enabled.

- **STRADA_MODULE_CACHE_DIR**
  Directory for the `--module-cache` artifacts (default `~/.cache/strada/modules`).

- **STRADA_LTO_CACHE**, **STRADA_LTO_CACHE_DIR**
  With GCC 15 or newer, **-O2** and higher builds cache the link-time optimization step (`-flto-incremental`), so a rebuild only redoes the parts whose input changed. The cache lives in **STRADA_LTO_CACHE_DIR** (default `~/.cache/strada/lto`, under `$XDG_CACHE_HOME` when set). `STRADA_LTO_CACHE=0` turns it off. Older GCC and clang are unaffected.

- **CC**
  C compiler used for the final compile/link (default `gcc`; on macOS this is clang).

## FILES

- *~/.cache/strada/modules* - Module cache (`--module-cache`)
- *~/.cache/strada/lto* - Link-time optimization cache (GCC 15+)
- */usr/local/lib/strada/lib* - System library directory
- */usr/local/share/doc/strada* - Documentation files

## EXIT STATUS

- **0** - Success
- **1** - Compilation or execution failed

## SEE ALSO

**stradac**(1), **strada-jit**(1), **strada-fmt**(1), **strada-lint**(1), **strada-lsp**(1), **strada-forma**(1), **pacco**(1), **strada-proftext**(1), **strada-profhtml**(1), **stradadoc**(1), **gcc**(1), **gdb**(1)

## AUTHOR

Michael J. Flickinger

## COPYRIGHT

Copyright (c) 2026 Michael J. Flickinger. Licensed under the GNU General Public License v2.
