# stradac

Strada compiler - compile Strada source code to C

## SYNOPSIS

**stradac** [*options*] *input.strada* *output.c*

**stradac** **--check** [*options*] *input.strada*

## DESCRIPTION

**stradac** is the Strada compiler. It compiles Strada source code (.strada, .sa and .sm files) into C code, which can then be compiled with gcc to produce native executables.

Strada is a strongly-typed programming language inspired by Perl. It features Perl-like syntax with sigils ($, @, %), strong static typing, and compiles to efficient C code.

The compiler is self-hosting - it is written in Strada itself.

## OPTIONS

- **-L** *path*
  Add a library search path with high priority. These paths are searched first when resolving `use` statements.

- **-LL** *path*
  Add a library search path with low priority. These paths are searched last.

- **-D** *NAME*[**=***value*]
  Define a name for `#ifdef`/`#ifndef` conditionals in the source (applies to all files, including `use`d modules). Repeatable.

- **--import-object** *path*
  Treat *path* as an implicit `import_object` — extract its `__strada_export_info` metadata so calls to that module's namespace resolve, and emit it into `__STRADA_OBJECT_FILES__` so the linker picks it up. Used by the **strada** driver to forward CLI-passed Strada module objects.

- **--import-archive** *path*
  Same as `--import-object` but for static archives (`.a`).

- **--import-lib** *path*
  Treat *path* as an implicit `import_lib` (a Strada-module `.so`, dlopen'd at runtime).

- **-M** [*target*]
  Module-only codegen. Only the input file's own functions, globals, BEGIN/END blocks, and top-level `__C__` blocks produce bodies in the output; anything brought in by `use` gets a forward declaration but no body. *target* is normally derived from the input filename (`Foo.strada` → target `Foo`) and is used purely for naming. The actual filter looks at each AST item's `from_use` tag (set by `load_module`), so files declaring multiple packages — e.g. `Eval.strada` which declares `package Strada::Interpreter` and `package Strada::Eval` — still emit their own content correctly.

- **-g**, **--debug**
  Emit `#line` directives in the generated C code. This enables source-level debugging where the debugger shows Strada source lines instead of generated C code.

- **-p**, **--profile**
  Enable function profiling. When enabled, the compiled program will track timing and call counts for each function. At program exit, a profile report is printed to stderr.

- **--full-profile**
  Enable line-level profiling instrumentation (similar to Perl's Devel::NYTProf). Implies `-g` (debug/line info). The compiled program writes a `strada-prof.out` binary file on exit. Use `strada-proftext` or `strada-profhtml` to generate reports from the profile data.

- **-t**, **--timing**
  Show compilation phase timing. Displays how long each phase of compilation (lexing, parsing, code generation) takes.

- **-w**, **--warnings**
  Show compiler warnings such as unused variables.

- **--strict-types**
  Stage-0 gradual type checking: warn (never error) where a declared type and the static type of an expression are likely to mismatch.

  A source file that says `use strict "types";` gets the same checks as
  errors for that file, with or without this flag, plus element types
  (`array<int>`, `hash<str, num>`).
- **--check**
  Syntax/semantic check only: no C output is written and *output.c* may be omitted. All errors found are reported. Exit status 0 if clean.

- **--archive-unit**
  The unit will be the main member of a static archive: it refers to one function of every module object it links, so the linker keeps those archive members. The driver passes it for `--static-lib`.

- **--split-dir** *DIR*
  Write the C as `DIR/shard_00.c` .. `DIR/shard_24.c` (empty shards are not written; `DIR/shards.txt` lists the files) instead of one file; the output file gets only the link markers. Functions of packages other than main are bucketed by package. Ignored for programs that `import_lib` a library and for `-M`. The driver uses it for `--shared` libraries of 128 KB or more and for `--split-main`.

- **--split-main**
  With `--split-dir`: also spread package main's functions over the shards, bucketed by a hash of the function name. `main()`, functions with a `__C__` block and functions from `use`d modules stay in `shard_00.c`. An error without `--split-dir`.

- **--stack-trace**, **--no-stack-trace**
  Force stack-trace support on or off in the generated code. The default is auto-detected from the program's use of `try`/`throw`/`caller`.

- **--no-gil**
  Generate a program without the thread lock: threads run in parallel, and the program must lock all shared data itself. Recorded in the program that contains `main`.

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

- **--no-regex-jit**
  Match regular expressions without machine code. Without this option a pattern that is used 16 times, or on a text of 8 KB or more, is compiled to machine code, which matches several times faster. Use it on a system that does not let programs make code at run time, or to compare.

- **--no-pool**
  Debugging: turn off the runtime's free-list pools, so valgrind and AddressSanitizer report each block at the call that allocated it. Slower.

- **--debug-bless**
  Debugging: trace `bless` and method dispatch to standard error.

These settings are fixed when the program is built. A built program reads none of them from the environment.

- **-v**, **--verbose**
  Show compilation progress.

- **-h**, **--help**
  Display help message and exit.

## EXIT STATUS

- **0** - Compilation successful
- **1** - Compilation failed (syntax error, type error, etc.)

## EXAMPLES

Compile a Strada program to C:

```
stradac hello.strada hello.c
```

Compile with debug information:

```
stradac -g hello.strada hello.c
```

Compile with custom library paths:

```
stradac -L ./mylibs -L /opt/strada/lib app.strada app.c
```

Module-only compile (produces a `.c` whose `.o` only carries this file's own symbols — anything from `use` is left to the consumer to link):

```
stradac -M Foo.strada Foo.c
```

Forward a CLI-passed Strada module as an implicit import:

```
stradac --import-object /path/to/MyLib.o app.strada app.c
```

## FILES

- */usr/local/lib/strada/lib* - System library directory (when installed); add others with **-L**
- */usr/local/lib/strada/runtime* - Installed runtime (`strada_runtime.c`/`.h`, `strada_runtime.o`)

## SEE ALSO

**strada**(1), **strada-proftext**(1), **strada-profhtml**(1), **stradadoc**(1)

## AUTHOR

Michael J. Flickinger

## COPYRIGHT

Copyright (c) 2026 Michael J. Flickinger. Licensed under the GNU General Public License v2.
