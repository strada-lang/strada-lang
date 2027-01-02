# Makefile for Strada Language
#
# Build order:
#   1. Run ./configure to detect dependencies (optional but recommended)
#   2. Bootstrap compiler (C) - builds bootstrap/stradac
#   3. Stage 1: Bootstrap compiles self-hosting compiler -> stradac_stage1
#   4. Stage 2: stradac_stage1 recompiles itself -> ./stradac (with proper cleanup)
#   5. Examples use self-hosting compiler (./stradac)
#

# Include generated config if it exists (run ./configure to generate)
-include config.mk

# Default values if config.mk doesn't exist
CC ?= gcc
# Use ccache for the toolchain build when it's installed — the bootstrap
# recompiles the ~60k-line Combined.c twice through gcc, so cached unchanged
# rebuilds (runtime/test-only edits, no-op re-makes) go from minutes to
# seconds. Mirrors the `strada` wrapper, which already ccache-wraps user
# compiles.
#
# USE_CCACHE (set by ./configure, or override on the command line):
#   auto (default) = use ccache iff it's on PATH
#   1              = use it (still gracefully skips if not installed)
#   0              = never (./configure --without-ccache sets this)
# `make NO_CCACHE=1` is a one-off opt-out; an explicit `make CC=...` is
# respected as-is (command-line vars win, so it's never wrapped).
USE_CCACHE ?= auto
ifndef NO_CCACHE
ifneq ($(USE_CCACHE),0)
ifeq ($(findstring ccache,$(CC)),)
ifneq ($(shell command -v ccache 2>/dev/null),)
CC := ccache $(CC)
endif
endif
endif
endif

# Parallel by default: plain `make` runs one job per core. `make -jN` on the
# command line wins (-j1 is a serial build), and so does BUILD_JOBS=N. Not in a
# make started by another make: that one's job slots are used.
BUILD_JOBS ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)
ifeq ($(MAKELEVEL),0)
MAKEFLAGS += -j$(BUILD_JOBS)
endif
# `make clean all`: the goals must run in the order they were written.
ifneq ($(filter clean uninstall,$(MAKECMDGOALS)),)
ifneq ($(words $(MAKECMDGOALS)),1)
.NOTPARALLEL:
endif
endif

PREFIX ?= /usr/local
HAVE_MYSQL ?= 0
# Without ./configure, use SQLite only if its headers are actually installed.
HAVE_SQLITE ?= $(shell printf '\043include <sqlite3.h>\n' | $(CC) -E -x c - >/dev/null 2>&1 && echo 1 || echo 0)
HAVE_POSTGRES ?= 0
HAVE_CRYPT ?= 0
HAVE_CRYPT_R ?= 0
HAVE_READLINE ?= 0
HAVE_SSL ?= 0
ifeq ($(HAVE_SQLITE),1)
DBI_DEFINES ?= -DHAVE_SQLITE3
DBI_LIBS ?= -lsqlite3
else
DBI_DEFINES ?=
DBI_LIBS ?=
endif
CRYPT_LIBS ?= -lcrypt
READLINE_CFLAGS ?=
READLINE_LIBS ?= -lreadline
SSL_CFLAGS ?=
SSL_LIBS ?= -lssl -lcrypto
SQLITE_CFLAGS ?=
POSTGRES_CFLAGS ?=
MYSQL_CFLAGS ?=
FFI_CFLAGS ?=
HAVE_LIBFFI ?= 0
BUNDLED_PCRE2 ?= $(shell if [ -f vendor/pcre2/Makefile ] && [ ! -f config.mk ]; then echo 1; else echo 0; fi)
ifeq ($(BUNDLED_PCRE2),1)
HAVE_PCRE2 ?= 1
PCRE2_CFLAGS ?= -DPCRE2_STATIC -I$(CURDIR)/vendor/pcre2/src
PCRE2_LIBS ?=
STATIC_PCRE2 ?= 1
PCRE2_STATIC_LIB ?= $(CURDIR)/vendor/pcre2/libpcre2-8.a
else
HAVE_PCRE2 ?= $(shell if printf '\043define PCRE2_CODE_UNIT_WIDTH 8\n\043include <pcre2.h>\n' | $(CC) -E -x c - >/dev/null 2>&1; then echo 1; else echo 0; fi)
PCRE2_CFLAGS ?=
PCRE2_LIBS ?= -lpcre2-8
STATIC_PCRE2 ?= 0
PCRE2_STATIC_LIB ?=
endif
ifneq ($(HAVE_PCRE2),1)
$(error PCRE2 is required and was not found (HAVE_PCRE2 is not 1). Run ./configure; it uses the copy in vendor/pcre2)
endif
# Runtime memory-management features (compile-time, default ON). Set to 0 via
# ./configure --without-cycle-gc / --without-arena, or `make HAVE_CYCLE_GC=0`.
HAVE_CYCLE_GC ?= 1
HAVE_ARENA ?= 1
# Combined define list folded into the runtime compile (and only the runtime —
# the StradaValue ABI is unchanged, so user programs need no define).
MM_DEFINES = $(if $(filter 1,$(HAVE_CYCLE_GC)),-DSTRADA_CYCLE_GC) $(if $(filter 1,$(HAVE_ARENA)),-DSTRADA_ARENA) $(if $(filter 1,$(HAVE_EPOLL)),-DSTRADA_HAVE_EPOLL) $(if $(filter 0,$(HAVE_EPOLL)),-DSTRADA_NO_EPOLL)
# DEV=1 builds the compiler and runtime at -O0 with no LTO. Trades a slower
# stradac binary for dramatically faster gcc compile times on the generated
# Combined.c (~4MB / 60k lines). Default off — production builds at -O2+LTO.
# Usage:  make DEV=1
DEV ?= 0
# Detect platform (Darwin/Linux/etc.) for platform-specific flags
UNAME_S := $(shell uname -s)
# Detect clang: -flto=auto and -ffat-lto-objects are GCC-only spellings; clang
# (the default cc/gcc on macOS) rejects both (`unsupported option
# '-ffat-lto-objects'`). On clang we build the runtime native-only (no LTO):
# clang has no fat-LTO-object equivalent, so a single .o can't carry both
# native code and bitcode — native-only links correctly at every opt level,
# at the cost of no runtime cross-inlining on clang/macOS.
CC_IS_CLANG := $(shell $(CC) --version 2>&1 | grep -qi clang && echo 1)

# The compiler for a few very large C files that would keep one gcc busy for
# minutes: tools/parallel-cc.sh optimizes such a file on all cores (same -O
# level, one ordinary object). clang: the plain compiler.
ifeq ($(CC_IS_CLANG),1)
PAR_CC = $(CC)
PAR_CC_ENV =
else
PAR_CC = $(filter ccache %/ccache,$(CC)) $(CURDIR)/tools/parallel-cc.sh
PAR_CC_ENV = PARALLEL_CC="$(filter-out ccache %/ccache,$(CC))" PARALLEL_CC_JOBS=$(BUILD_JOBS) CCACHE_COMPILERTYPE=gcc CCACHE_COMPILERCHECK='%compiler% --parallel-cc-id'
endif

# Optimization flags. DEV=1 switches to -O0 and disables LTO on the runtime.
ifeq ($(DEV),1)
OPT_FLAGS = -O0
RUNTIME_LTO_FLAGS =
$(info === DEV=1: building at -O0, no LTO (fast compile, slower binaries) ===)
else
OPT_FLAGS = -O2
ifeq ($(CC_IS_CLANG),1)
RUNTIME_LTO_FLAGS =
else
RUNTIME_LTO_FLAGS = -flto=auto -ffat-lto-objects
endif
endif

# In-tree make builds (libs, examples, `make run`, the test suite) trust their
# own precompiled sibling .o/.so, so opt in to `use Foo;` auto-detecting them.
# End users invoking `strada` directly get the secure default (off) — see
# --use-artifacts. (The bootstrap compiles single-file Combined.strada, so this
# has no effect there.)
export STRADA_USE_ARTIFACTS = 1

# Base warning flags (portable)
CFLAGS_BASE = -Wall -Wextra -Wno-unused-variable -Wno-return-type -Wno-unused-result -Wno-comment $(OPT_FLAGS) -std=c99
# Section-splitting flags: used with linker's garbage collection to drop unused code.
# Supported by both gcc (ELF) and clang (ELF + Mach-O).
CFLAGS_SECTIONS = -ffunction-sections -fdata-sections
CFLAGS_BASE += $(CFLAGS_SECTIONS)
# macOS clang flags thousands of statement-expression trailing values emitted by
# the Strada code generator as [-Wunused-value]. Silence on Darwin.
ifeq ($(UNAME_S),Darwin)
CFLAGS_BASE += -Wno-unused-value
endif
# GCC-specific flags (not available on clang/macOS)
CFLAGS_GCC = -Wno-unused-but-set-variable
# Detect compiler and set appropriate flags
# clang: the generated C writes conditions as ((a == b)), which clang reports
# as -Wparentheses-equality.
ifeq ($(CC_IS_CLANG),1)
CFLAGS = $(CFLAGS_BASE) -Wno-parentheses-equality
else
CFLAGS = $(CFLAGS_BASE) $(CFLAGS_GCC)
endif

# Optimization override for throwaway / iteration builds. The stage-1 compiler
# (stradac_stage1) is disposable — its only job is to regenerate Combined.c — so
# it never needs optimization. The `quick` target uses this too. Forcing -O0 here
# turns the ~3.5min -O2 gcc pass on the 60k-line monolith into ~35s, regardless of
# whether DEV=1 is set. Strips any -O level already in CFLAGS, then appends -O0.
# The compiler looks at tree nodes of any kind: $n->{"type"} of a value that is
# no node reads as undef there (user programs: an error).
LENIENT = -DSTRADA_LENIENT_READS
FAST_CFLAGS = $(filter-out -O0 -O1 -O2 -O3 -Ofast,$(CFLAGS)) -O0 $(LENIENT)

# Optimization level for the FINAL self-hosting compiler (stage 2 / ./stradac).
# Default -O0 (2026-12-11). The compiler is now built from shards (see the
# stage-2 rule below): -O1 peaks at ~0.53 GB per gcc and takes ~5.5 min on 2
# cores. History: the generated Combined.c had single functions of
# 0.5-0.75 MB of C (gen_expression, gen_statement, gen_assign_node); gcc -O1 on
# it took 7.4 min and peaked at 4.4 GB (2.5 GB with GCC_LOWMEM below), enough
# for Claude Code's low-memory reaper to kill builds. -O0 takes ~15 s and
# 0.6 GB; the resulting stradac is ~35% slower on its own 60k-line source
# (4.8 s -> 6.5 s) and no slower in practice on small programs, where gcc on
# the generated C dominates. Generated C is byte-identical either way.
# Default since 2026-12-22: -O1 (the faster compiler). For development
# (compiler edit/test loops, gates): make STRADAC_OPT=-O0. `make quick`
# always builds at -O0.
# Only the compiler binary is affected: the runtime (strada_runtime.o) and all
# user programs still build at $(CFLAGS)/-O2.
STRADAC_OPT ?= -O1
# gcc collects its own garbage more often (same output, same time): -O1 on
# Combined.c peaked at 4.4 GB without these, 2.5 GB with them. GCC-only.
GCC_LOWMEM = $(if $(CC_IS_CLANG),,--param ggc-min-expand=20 --param ggc-min-heapsize=32768)
STRADAC_CFLAGS = $(filter-out -O0 -O1 -O2 -O3 -Ofast,$(CFLAGS)) $(if $(filter -O0,$(OPT_FLAGS)),-O0,$(STRADAC_OPT)) $(GCC_LOWMEM) $(LENIENT)

# Compiler identity (stradac.id): a hash of what decides the compiler's
# output (its source, the runtime header, the configure result). Module
# objects and cached module interfaces are checked against THIS file, not
# against the stradac binary: relinking the compiler, or building it at
# another STRADAC_OPT, leaves a project's objects valid. Rewritten only when
# the hash changes; every rule that makes ./stradac runs it. Installed to
# $(INSTALL_LIB) (the driver's STRADA_HOME; the dev tree's is the repo root).
define WRITE_STRADAC_ID
	@id=$$(cat $(COMPILER_DIR)/Combined.strada $(RUNTIME_DIR)/strada_runtime.h config.sh 2>/dev/null | (sha256sum 2>/dev/null || shasum -a 256 2>/dev/null || cksum) | tr -d ' \n-'); \
	[ "$$(cat stradac.id 2>/dev/null)" = "$$id" ] || printf '%s\n' "$$id" > stradac.id
endef

# Throwaway compiler builds via tcc.
#
# tcc compiles the ~72k-line generated Combined.c in ~0.2s where gcc -O0 takes
# ~20s. tcc can't parse the full runtime header, so the #include is swapped for
# strada_runtime_tcc.h (as `strada --tcc` does); the object still links against
# the normal gcc-built runtime with $(CC). Only the #include line is rewritten
# (anchored), never a string literal: the compiler's own source mentions the
# header name.
#
# Used for both THROWAWAY compilers whenever tcc is on PATH (gcc -O0 otherwise):
# the stage-1 compiler of a full `make`, and `make quick`. The final ./stradac
# is always gcc at $(STRADAC_CFLAGS).
HAVE_TCC := $(if $(shell command -v tcc 2>/dev/null),1,)

# $(call TCC_COMPILER,<generated.c>,<output exe>,<runtime object>)
# A runtime function missing from strada_runtime_tcc.h is only a tcc WARNING
# (implicit int declaration => truncated pointer => a compiler that crashes at
# run time), so that warning is treated as a failure. Any tcc or link failure
# falls back to $(CC) -O0: the build still succeeds, just slower, and the tcc
# output above it names the prototype to add.
define TCC_COMPILER
@sed 's/^#include "strada_runtime\.h"/#include "strada_runtime_tcc.h"/' $(1) > $(1).tcc.c
@if tcc $(LENIENT) -c $(1).tcc.c -I$(RUNTIME_DIR) -o $(1).tcc.o 2> $(1).tcc.log && \
    ! grep 'implicit declaration' $(1).tcc.log && \
    $(CC) -fno-lto -rdynamic -Wl,-z,noexecstack -o $(2) $(1).tcc.o $(3) $(LDFLAGS); then \
    rc=0; \
else \
    grep -v 'implicit declaration' $(1).tcc.log | head -20; \
    echo "tcc build failed -- falling back to $(CC) -O0"; \
    $(CC) $(FAST_CFLAGS) -Wno-unused-function -rdynamic -o $(2) $(1) $(3) -I$(RUNTIME_DIR) $(LDFLAGS); rc=$$?; \
fi; rm -f $(1).tcc.c $(1).tcc.o $(1).tcc.log; exit $$rc
endef

# Platform-specific LDFLAGS:
#   Linux: -ldl for dlopen, --gc-sections to strip unused fns
#   macOS: dlopen is in libc (no -ldl), linker uses -dead_strip instead of --gc-sections
ifeq ($(UNAME_S),Darwin)
LDFLAGS = -lm -lpthread -Wl,-dead_strip
else
LDFLAGS = -ldl -lm -lpthread -Wl,--gc-sections
endif
ifeq ($(HAVE_PCRE2),1)
ifeq ($(STATIC_PCRE2),1)
LDFLAGS += $(PCRE2_STATIC_LIB)
else
LDFLAGS += $(PCRE2_LIBS)
endif
endif
RUNTIME_DIR = runtime
BOOTSTRAP_DIR = bootstrap
COMPILER_DIR = compiler
EXAMPLES_DIR = examples

# Bootstrap compiler (C version)
BOOTSTRAP_STRADAC = $(BOOTSTRAP_DIR)/stradac

# Self-hosting compiler (Strada version) - this is the primary compiler
STRADAC = ./stradac

RUNTIME_SRC = $(RUNTIME_DIR)/strada_runtime.c
RUNTIME_HDR = $(RUNTIME_DIR)/strada_runtime.h
RUNTIME_OBJ = $(RUNTIME_DIR)/strada_runtime.o
RUNTIME_NATIVE_OBJ = $(RUNTIME_DIR)/strada_runtime_native.o
RUNTIME_TCC_OBJ = $(RUNTIME_DIR)/strada_runtime_tcc.o
VM_RT_OBJ = $(RUNTIME_DIR)/vm.o
VM_COMP_RT_OBJ = $(RUNTIME_DIR)/vm_compiler.o

.PHONY: claude-skill all clean test test-all test-examples test-selfhost test-suite runtime bootstrap compiler examples run run-bootstrap help info selfhost install uninstall tools libs lib-dbi lib-crypt lib-ssl lib-readline configure-check stage1 quick interpreter test-interp update-bootstrap

# Default: build the self-hosting compiler, tools, and libraries. The
# bytecode VM interpreter binary (`make interpreter`) is still opt-in;
# `libs` + VM runtime objects are included so `use Eval;` and Nesso ORM
# work out of the box.
ifeq ($(DEV),1)
all: stradac $(RUNTIME_OBJ) $(VM_RT_OBJ) $(VM_COMP_RT_OBJ) strada-driver tools lib/strada_config.inc
else
all: stradac $(RUNTIME_OBJ) $(VM_RT_OBJ) $(VM_COMP_RT_OBJ) strada-driver tools lib/strada_config.inc libs
endif
	@echo ""
	@echo "✓ Build complete!"
	@echo "  Compiler: ./stradac"
	@echo "  Tools:    tools/stradadoc, tools/strada-soinfo, tools/strada-md2man, tools/strada-md2html, tools/strada-jit"
	@echo ""
	@echo "Usage: ./strada -r hello.strada"
	@echo "   or: make run PROG=test_simple"
	@echo "   or: tools/strada-jit"
	@echo ""
	@echo "Run 'make install' to install to /usr/local (or PREFIX=/path make install)"

# Bundled PCRE2 static library
VENDOR_PCRE2_DIR = vendor/pcre2
VENDOR_PCRE2_LIB = $(VENDOR_PCRE2_DIR)/libpcre2-8.a

# Rebuilt when a source, its Makefile, or the compiler/flags change. A plain
# dependency on the .c files kept objects from an older build after a pull
# (built without -fPIC, they broke the stage-1 link). The stamp file is
# rewritten only when the recorded CC/CFLAGS differ, so an unchanged tree
# rebuilds nothing; the sub-make keeps its own stamp for its objects.
VENDOR_PCRE2_STAMP = $(VENDOR_PCRE2_DIR)/.build-cc
VENDOR_PCRE2_KEY := $(CC) | $(shell printf '%s' "$$CFLAGS")
$(VENDOR_PCRE2_STAMP): pcre2-force
	@if [ "$$(cat $@ 2>/dev/null)" != '$(VENDOR_PCRE2_KEY)' ]; then printf '%s\n' '$(VENDOR_PCRE2_KEY)' > $@; fi
pcre2-force:
.PHONY: pcre2-force

$(VENDOR_PCRE2_LIB): $(wildcard $(VENDOR_PCRE2_DIR)/src/*.c) $(VENDOR_PCRE2_DIR)/Makefile $(VENDOR_PCRE2_STAMP)
	@echo "=== Building bundled PCRE2 ==="
	$(MAKE) -C $(VENDOR_PCRE2_DIR) CC="$(CC)"

# Pre-compiled runtime object (for faster program compilation)
# Built with -ffunction-sections so -Wl,--gc-sections can strip unused functions.
# Built with -flto=auto + -ffat-lto-objects: the .o contains BOTH regular
# code AND LTO bytecode. Plain links (test runner, ad-hoc gcc) consume the
# regular code; LTO-enabled user links (./strada -O2) consume the bytecode
# and can inline hot runtime helpers (hash get/set, refcount, tagged-int
# conversion) into the user's hot loops.
$(RUNTIME_OBJ): $(RUNTIME_SRC) $(RUNTIME_HDR) $(if $(filter 1,$(BUNDLED_PCRE2)),$(VENDOR_PCRE2_LIB))
	@echo "=== Building pre-compiled runtime ==="
	$(CC) $(CFLAGS) $(RUNTIME_LTO_FLAGS) $(MM_DEFINES) $(if $(filter 1,$(HAVE_PCRE2)),-DHAVE_PCRE2 $(PCRE2_CFLAGS)) $(if $(filter 1,$(HAVE_LIBFFI)),-DHAVE_LIBFFI $(FFI_CFLAGS)) -c $(RUNTIME_SRC) -I$(RUNTIME_DIR) -o $(RUNTIME_OBJ)
	@# Native code only (no LTO bitcode), for programs linked with -rdynamic:
	@# see runtime_native_obj in tools/strada-driver.strada.
	@rm -f $(RUNTIME_NATIVE_OBJ)
	-$(if $(RUNTIME_LTO_FLAGS),objcopy --wildcard -R '.gnu.lto_*' $(RUNTIME_OBJ) $(RUNTIME_NATIVE_OBJ))

$(VM_RT_OBJ): interpreter/vm.c interpreter/vm.h interpreter/vm_generic_builtins.inc interpreter/vm_jit_x64.inc interpreter/vm_jit_arm64.inc $(RUNTIME_HDR) $(if $(filter 1,$(BUNDLED_PCRE2)),$(VENDOR_PCRE2_LIB))
	@echo "=== Building pre-compiled VM runtime ==="
	$(CC) $(CFLAGS) -fPIC -Wno-unused-function $(MM_DEFINES) $(if $(filter 1,$(HAVE_PCRE2)),-DHAVE_PCRE2 $(PCRE2_CFLAGS)) -I$(RUNTIME_DIR) -Iinterpreter -c interpreter/vm.c -o $(VM_RT_OBJ)

$(VM_COMP_RT_OBJ): interpreter/vm_compiler.c interpreter/vm_compiler.h interpreter/vm.h $(RUNTIME_HDR)
	@echo "=== Building pre-compiled VM compiler ==="
	$(CC) $(CFLAGS) -fPIC $(MM_DEFINES) -I$(RUNTIME_DIR) -Iinterpreter -c interpreter/vm_compiler.c -o $(VM_COMP_RT_OBJ)

# TCC-compatible runtime object (for REPL with TCC backend; stage 1 links it
# too, because it is ready long before $(RUNTIME_OBJ), whose LTO bitcode rules
# out the parallel compile).
# -Wa,-mrelax-relocations=no avoids R_X86_64_REX_GOTPCRELX relocations that TCC can't handle.
# Some assemblers don't know this flag. Ask first: gcc finds out only after it
# has compiled the whole file, which then had to be compiled a second time.
TCC_RT_CFLAGS = $(CFLAGS) -fPIC -DSTRADA_NO_TLS $(MM_DEFINES) $(if $(filter 1,$(HAVE_PCRE2)),-DHAVE_PCRE2 $(PCRE2_CFLAGS)) $(if $(filter 1,$(HAVE_LIBFFI)),-DHAVE_LIBFFI $(FFI_CFLAGS))
$(RUNTIME_TCC_OBJ): $(RUNTIME_SRC) $(RUNTIME_HDR) $(RUNTIME_DIR)/strada_runtime_tcc.h $(if $(filter 1,$(BUNDLED_PCRE2)),$(VENDOR_PCRE2_LIB))
	@echo "=== Building TCC runtime ==="
	@as=; if echo 'int x;' | $(CC) -Wa,-mrelax-relocations=no -x c -c - -o $@.probe 2>/dev/null; then as=-Wa,-mrelax-relocations=no; fi; rm -f $@.probe; \
	set -x; $(PAR_CC_ENV) $(PAR_CC) $(TCC_RT_CFLAGS) $$as -c $(RUNTIME_SRC) -I$(RUNTIME_DIR) -o $@

# Build the runtime test
runtime: $(RUNTIME_DIR)/test_runtime

$(RUNTIME_DIR)/test_runtime: $(RUNTIME_DIR)/test_runtime.c $(RUNTIME_SRC) $(RUNTIME_HDR) $(if $(filter 1,$(BUNDLED_PCRE2)),$(VENDOR_PCRE2_LIB))
	$(CC) $(CFLAGS) $(MM_DEFINES) -DHAVE_PCRE2 $(PCRE2_CFLAGS) -o $@ $(RUNTIME_DIR)/test_runtime.c $(RUNTIME_SRC) $(LDFLAGS)

# Test the runtime
test: runtime
	@echo "=== Testing Strada Runtime ==="
	./$(RUNTIME_DIR)/test_runtime
	@echo ""
	@echo "✓ Runtime tests passed"

# Build bootstrap compiler (C version)
bootstrap:
	$(MAKE) -C $(BOOTSTRAP_DIR)

# Create combined source for self-hosting compiler
$(COMPILER_DIR)/Combined.strada: $(COMPILER_DIR)/AST.strada $(COMPILER_DIR)/Lexer.strada $(COMPILER_DIR)/Parser.strada $(COMPILER_DIR)/Semantic.strada $(COMPILER_DIR)/CodeGen.strada $(COMPILER_DIR)/CodeGenBuiltins.strada $(COMPILER_DIR)/CodeGenExpr.strada $(COMPILER_DIR)/CodeGenStmt.strada $(COMPILER_DIR)/Main.strada
	@echo "=== Creating combined compiler source ==="
	cat $(COMPILER_DIR)/AST.strada $(COMPILER_DIR)/Lexer.strada $(COMPILER_DIR)/Parser.strada $(COMPILER_DIR)/Semantic.strada $(COMPILER_DIR)/CodeGen.strada $(COMPILER_DIR)/CodeGenBuiltins.strada $(COMPILER_DIR)/CodeGenExpr.strada $(COMPILER_DIR)/CodeGenStmt.strada $(COMPILER_DIR)/Main.strada > $(COMPILER_DIR)/Combined.strada

# Stage 1: Compile combined source to C using bootstrap compiler
$(COMPILER_DIR)/Combined_stage1.c: $(COMPILER_DIR)/Combined.strada $(BOOTSTRAP_STRADAC)
	@echo "=== Stage 1: Compiling self-hosting compiler (bootstrap -> C) ==="
	$(BOOTSTRAP_STRADAC) $(COMPILER_DIR)/Combined.strada $(COMPILER_DIR)/Combined_stage1.c

# Build bootstrap compiler if it doesn't exist or its sources changed
$(BOOTSTRAP_STRADAC): $(BOOTSTRAP_DIR)/main.c $(BOOTSTRAP_DIR)/lexer.c $(BOOTSTRAP_DIR)/lexer.h $(BOOTSTRAP_DIR)/parser.c $(BOOTSTRAP_DIR)/parser.h $(BOOTSTRAP_DIR)/ast.c $(BOOTSTRAP_DIR)/ast.h $(BOOTSTRAP_DIR)/codegen.c $(BOOTSTRAP_DIR)/codegen.h
	$(MAKE) -C $(BOOTSTRAP_DIR)

# Build the stage 1 compiler executable
# Note: -rdynamic exports symbols so that shared libraries loaded at compile time
# (via import_lib) can access runtime functions
stradac_stage1: $(COMPILER_DIR)/Combined_stage1.c $(RUNTIME_TCC_OBJ)
	@echo "=== Building stage 1 compiler ($(if $(HAVE_TCC),tcc,-O0): throwaway, only regenerates Combined.c) ==="
ifneq ($(HAVE_TCC),)
	$(call TCC_COMPILER,$(COMPILER_DIR)/Combined_stage1.c,stradac_stage1,$(RUNTIME_TCC_OBJ))
else
	$(CC) $(FAST_CFLAGS) -rdynamic -o stradac_stage1 $(COMPILER_DIR)/Combined_stage1.c $(RUNTIME_TCC_OBJ) -I$(RUNTIME_DIR) $(LDFLAGS)
endif

stage1: stradac_stage1

# Stage 2: Self-hosting compiler recompiles itself, as up to 25 C files
# (2026-12-11). `--split-dir DIR --split-main` writes shard_00.c (main(),
# globals, init) and shard_01..24.c, bucketing functions by a hash of their
# name; a shard file is rewritten only when its content changes, so after a
# compiler edit only the shards holding changed functions recompile. One gcc
# pass on the whole 10 MB Combined.c peaked at 4.1 GB at -O1; a shard peaks
# around 0.55 GB. shards.txt lists the shard files of this build.
STRADAC_SHARD_DIR = $(COMPILER_DIR)/shards
STRADAC_LEVEL = $(if $(filter -O0,$(OPT_FLAGS)),-O0,$(STRADAC_OPT))
# Objects live in a directory named by the opt level, so switching
# STRADAC_OPT never reuses objects built at another level.
STRADAC_OBJ_DIR = $(STRADAC_SHARD_DIR)/obj$(STRADAC_LEVEL)
STRADAC_JOBS ?= $(BUILD_JOBS)

$(STRADAC_SHARD_DIR)/shards.txt: $(COMPILER_DIR)/Combined.strada stradac_stage1
	@echo "=== Stage 2: Self-hosting compiler recompiles itself (sharded C) ==="
	@mkdir -p $(STRADAC_SHARD_DIR)
	./stradac_stage1 --no-gc --split-dir $(STRADAC_SHARD_DIR) --split-main $(COMPILER_DIR)/Combined.strada $(STRADAC_SHARD_DIR)/stub.c

# Single-file C of the compiler (update-bootstrap needs it).
$(COMPILER_DIR)/Combined.c: $(COMPILER_DIR)/Combined.strada stradac
	./stradac --no-gc $(COMPILER_DIR)/Combined.strada $(COMPILER_DIR)/Combined.c

# Build the final self-hosting compiler executable: compile the shards in
# parallel (a sub-make, since the shard list is known only after stage 2),
# then link. Compile and link are separate commands so ccache can cache the
# compiles.
# The level the existing ./stradac was built at is recorded next to the
# shards; asking for another one (STRADAC_OPT, DEV=1) rebuilds it. Without
# this, make saw an up-to-date ./stradac and kept the old level.
STRADAC_LEVEL_FILE = $(STRADAC_SHARD_DIR)/built-level
ifneq ($(shell cat $(STRADAC_LEVEL_FILE) 2>/dev/null),$(STRADAC_LEVEL))
.PHONY: stradac-level-changed
stradac: stradac-level-changed
endif
stradac: $(STRADAC_SHARD_DIR)/shards.txt $(RUNTIME_OBJ)
	@echo "=== Building self-hosting compiler executable ($(STRADAC_LEVEL), $(STRADAC_JOBS) jobs) ==="
	@$(MAKE) --no-print-directory $(if $(findstring jobserver,$(MAKEFLAGS)),,-j$(STRADAC_JOBS)) stradac-shard-objs
	$(CC) $(STRADAC_CFLAGS) -rdynamic -o stradac $$(sed 's|.*/\(shard_[0-9]*\)\.c$$|$(STRADAC_OBJ_DIR)/\1.o|' $(STRADAC_SHARD_DIR)/shards.txt) $(RUNTIME_OBJ) $(LDFLAGS)
	$(WRITE_STRADAC_ID)
	@printf '%s\n' '$(STRADAC_LEVEL)' > $(STRADAC_LEVEL_FILE)
	@echo "✓ Self-hosting compiler built: ./stradac (stage 2, $(STRADAC_LEVEL))"

STRADAC_SHARD_OBJS = $(patsubst $(STRADAC_SHARD_DIR)/%.c,$(STRADAC_OBJ_DIR)/%.o,$(shell cat $(STRADAC_SHARD_DIR)/shards.txt 2>/dev/null))
stradac-shard-objs: $(STRADAC_SHARD_OBJS)
$(STRADAC_OBJ_DIR)/%.o: $(STRADAC_SHARD_DIR)/%.c $(RUNTIME_DIR)/strada_runtime.h
	@mkdir -p $(STRADAC_OBJ_DIR)
	$(CC) $(STRADAC_CFLAGS) -Wno-unused-function -c $< -o $@ -I$(RUNTIME_DIR)

# The `strada` driver is itself a Strada program (tools/strada-driver.strada),
# behind the thin `strada` bash shim. Built directly with the freshly-built
# stradac + $(CC) — NOT via the `strada` shim, which would be circular (the
# shim execs this very binary). The driver has no `use`/`-D`, so a plain
# emit-C-then-link is enough.
strada-driver: stradac $(RUNTIME_OBJ) tools/strada-driver.strada
	@echo "=== Building strada-driver (compiled wrapper behind the shim) ==="
	@STRADA_DIR=$(CURDIR) ./stradac tools/strada-driver.strada strada-driver.tmp.c
	$(PAR_CC_ENV) $(PAR_CC) $(CFLAGS) -Wno-unused-function -c strada-driver.tmp.c -o strada-driver.tmp.o -I$(RUNTIME_DIR)
	$(CC) $(CFLAGS) -fno-lto -o strada-driver strada-driver.tmp.o $(RUNTIME_OBJ) $(LDFLAGS)
	@rm -f strada-driver.tmp.c strada-driver.tmp.o
	@echo "OK strada-driver built (the bash strada is now a thin shim)"

# Fast iteration target: use the EXISTING ./stradac to recompile the compiler in
# place, skipping the bootstrap -> stage1 path entirely (one gcc pass at -O0
# instead of two at -O2). Requires a working ./stradac already on disk.
#
# This is the day-to-day edit/test loop while hacking on compiler/*.strada.
# It does NOT exercise the frozen bootstrap chain or verify the self-host
# fixpoint -- run `make` (clean bootstrap build) and `make test-selfhost`
# before committing.
quick: $(COMPILER_DIR)/Combined.strada $(RUNTIME_OBJ)
	@if [ ! -x ./stradac ]; then \
	    echo "No ./stradac yet -- run 'make' once to bootstrap, then use 'make quick'."; \
	    exit 1; \
	fi
	@echo "=== quick: regenerating Combined.c with existing ./stradac ==="
	./stradac --no-gc $(COMPILER_DIR)/Combined.strada $(COMPILER_DIR)/Combined.c
ifneq ($(HAVE_TCC),)
	@echo "=== quick: building ./stradac with tcc ==="
	$(call TCC_COMPILER,$(COMPILER_DIR)/Combined.c,stradac.quick.tmp,$(RUNTIME_OBJ))
	@mv -f stradac.quick.tmp stradac
	$(WRITE_STRADAC_ID)
	@echo "✓ quick rebuild done (./stradac, tcc; not bootstrap-verified)"
else
	@echo "=== quick: linking ./stradac at -O0 ==="
	$(CC) $(FAST_CFLAGS) -Wno-unused-function -rdynamic -o stradac $(COMPILER_DIR)/Combined.c $(RUNTIME_OBJ) -I$(RUNTIME_DIR) $(LDFLAGS)
	$(WRITE_STRADAC_ID)
	@echo "✓ quick rebuild done (./stradac, -O0; not bootstrap-verified)"
endif

# Aliases
compiler: stradac
selfhost: stradac

# Update the bootstrap with the current self-hosting compiler output
# Run this after making changes to the compiler and verifying they work
update-bootstrap: stradac $(COMPILER_DIR)/Combined.c
	@echo "=== Updating bootstrap with current stage 2 output ==="
	cp $(COMPILER_DIR)/Combined.c $(BOOTSTRAP_DIR)/Combined.c
	@cd $(BOOTSTRAP_DIR) && bash ../scripts/split-bootstrap.sh
	@echo "✓ Bootstrap updated"

# Compile and run an example using SELF-HOSTING compiler
# Usage: make run PROG=test_simple
run: stradac $(RUNTIME_OBJ)
	@if [ -z "$(PROG)" ]; then echo "Usage: make run PROG=example_name"; exit 1; fi
	@echo "=== Compiling $(PROG) with self-hosting compiler ==="
	$(STRADAC) $(EXAMPLES_DIR)/$(PROG).strada $(EXAMPLES_DIR)/$(PROG).c
	$(CC) $(CFLAGS) -o $(EXAMPLES_DIR)/$(PROG) $(EXAMPLES_DIR)/$(PROG).c $(RUNTIME_OBJ) -I$(RUNTIME_DIR) $(LDFLAGS)
	@echo ""
	@echo "=== Running $(PROG) ==="
	./$(EXAMPLES_DIR)/$(PROG)

# Compile and run using BOOTSTRAP compiler (for comparison)
# Usage: make run-bootstrap PROG=test_simple
run-bootstrap: bootstrap $(RUNTIME_OBJ)
	@if [ -z "$(PROG)" ]; then echo "Usage: make run-bootstrap PROG=example_name"; exit 1; fi
	@echo "=== Compiling $(PROG) with bootstrap compiler ==="
	$(BOOTSTRAP_STRADAC) $(EXAMPLES_DIR)/$(PROG).strada $(EXAMPLES_DIR)/$(PROG).c
	$(CC) $(CFLAGS) -o $(EXAMPLES_DIR)/$(PROG) $(EXAMPLES_DIR)/$(PROG).c $(RUNTIME_OBJ) -I$(RUNTIME_DIR) $(LDFLAGS)
	@echo ""
	@echo "=== Running $(PROG) ==="
	./$(EXAMPLES_DIR)/$(PROG)

# Build all example programs using self-hosting compiler
examples: stradac $(RUNTIME_OBJ)
	@echo "=== Building example programs with self-hosting compiler ==="
	@ls $(EXAMPLES_DIR)/*.strada | xargs -n 1 -P $(BUILD_JOBS) sh -c '\
	    name=$$(basename $$0 .strada); \
	    if $(STRADAC) $$0 $(EXAMPLES_DIR)/$$name.c >/dev/null 2>&1 && \
	        $(CC) $(CFLAGS) -o $(EXAMPLES_DIR)/$$name $(EXAMPLES_DIR)/$$name.c $(RUNTIME_OBJ) -I$(RUNTIME_DIR) $(LDFLAGS) 2>/dev/null; \
	    then echo "Compiled $$name"; else echo "$$name: skipped (compile error)"; fi'
	@echo "✓ Examples built"

# Test that self-hosting compiler can compile itself (stage 2)
test-selfhost: stradac
	@echo "=== Testing self-hosting compiler (stage 2) ==="
	@echo "Compiling Lexer.strada with self-hosting compiler..."
	@tmpdir=$$(mktemp -d); trap 'rm -rf "$$tmpdir"' EXIT; \
	$(STRADAC) $(COMPILER_DIR)/Lexer.strada "$$tmpdir/Lexer_stage2.c"
	@echo "✓ Self-hosting compiler can compile its own modules"

# Test all examples compile and link successfully
# Use GNU timeout (gtimeout on macOS via coreutils); fall back to no timeout if absent.
test-examples: stradac $(RUNTIME_OBJ)
	@echo "=== Testing all examples ==="
	@tmpdir=$$(mktemp -d); trap 'rm -rf "$$tmpdir"' EXIT; \
	TIMEOUT_CMD=""; \
	if command -v timeout >/dev/null 2>&1; then TIMEOUT_CMD="timeout 5"; \
	elif command -v gtimeout >/dev/null 2>&1; then TIMEOUT_CMD="gtimeout 5"; \
	fi; \
	export tmpdir TIMEOUT_CMD; \
	ls $(EXAMPLES_DIR)/*.strada | xargs -n 1 -P $(BUILD_JOBS) sh -c '\
	    name=$$(basename $$0 .strada); \
	    if ! $$TIMEOUT_CMD $(STRADAC) $$0 "$$tmpdir/$$name.c" >/dev/null 2>&1; then res="STRADA FAIL"; \
	    elif $(CC) -o "$$tmpdir/$$name" "$$tmpdir/$$name.c" $(RUNTIME_OBJ) -I$(RUNTIME_DIR) $(LDFLAGS) 2>/dev/null; then res=OK; \
	    else res="COMPILE FAIL"; fi; \
	    rm -f "$$tmpdir/$$name" "$$tmpdir/$$name.c"; \
	    echo "Testing $$name... $$res"' | tee "$$tmpdir/results"; \
	passed=$$(grep -c "\.\.\. OK$$" "$$tmpdir/results"); \
	failed=$$(grep -c "FAIL$$" "$$tmpdir/results"); \
	echo ""; \
	echo "Results: $$passed passed, $$failed failed"; \
	if [ $$failed -eq 0 ]; then \
	    echo "✓ All examples passed"; \
	else \
	    echo "✗ Some examples failed"; \
	    exit 1; \
	fi

# Full test suite: runtime + self-hosting + all examples
test-all: test test-selfhost test-examples
	@echo ""
	@echo "════════════════════════════════════"
	@echo "✓ All tests passed!"
	@echo "════════════════════════════════════"

# Build the bytecode VM interpreter
# Parallel by default (its four objects are independent); an outer `make -jN`
# jobserver is inherited instead.
interpreter: stradac
	@cd interpreter && $(MAKE) $(if $(findstring jobserver,$(MAKEFLAGS)),,-j$(BUILD_JOBS))

# Run interpreter compatibility tests against compiler test suite
test-interp: interpreter
	@cd interpreter && $(MAKE) test-compiler-compat

# Comprehensive test suite with output verification
# Usage: make test-suite          - Run all tests
#        make test-suite V=1      - Verbose output
#        make test-suite TAP=1    - TAP format for CI/CD
#        make test-suite FILTER=x - Run only tests matching pattern
test-suite: stradac $(RUNTIME_OBJ)
	@echo "=== Running Strada Test Suite ==="
	@OPTS=""; \
	if [ "$(V)" = "1" ]; then OPTS="$$OPTS -v"; fi; \
	if [ "$(TAP)" = "1" ]; then OPTS="$$OPTS -t"; fi; \
	if [ -n "$(FILTER)" ]; then OPTS="$$OPTS $(FILTER)"; fi; \
	unset MAKEFLAGS MFLAGS MAKELEVEL; ./t/run_tests.sh $$OPTS

# Build tools (stradadoc, strada-soinfo, strada-md2man, strada-md2html, strada-jit, stradapp).
# DEV=1 skips the profile-report tools (strada-proftext, strada-profhtml) since
# they're slow to build and rarely needed during iterative development.
ifeq ($(DEV),1)
TOOL_BINS = tools/stradadoc tools/strada-soinfo tools/strada-md2man tools/strada-md2html tools/strada-jit tools/stradapp tools/strada-fmt tools/strada-lint tools/strada-lsp tools/strada-forma tools/pacco
else
TOOL_BINS = tools/stradadoc tools/strada-soinfo tools/strada-md2man tools/strada-md2html tools/strada-jit tools/stradapp tools/strada-proftext tools/strada-profhtml tools/strada-fmt tools/strada-lint tools/strada-lsp tools/strada-forma tools/pacco
endif

tools: $(TOOL_BINS)
	@echo ""
	@echo "✓ Tools built in tools/"

# Package the Claude skill (claude/skills/strada) as a folder, zip, tarball and
# Claude Code plugin in build/claude-skill. SITE=<website checkout> also installs it there.
claude-skill:
	tools/build-claude-skill.sh $(if $(SITE),--site $(SITE))

# Every tool is built by its recipe via `./strada` (the shim), which execs
# the compiled strada-driver — so the tools need it present, not just stradac.
# Declaring it as a prerequisite guarantees the driver is built first
# (including under `make -j`); without it a tool build could run `./strada`
# before the driver exists and fail (e.g. a missing stradapp then breaks every
# -D build). Prerequisite-only rule: merges into each tool's existing deps.
$(TOOL_BINS): strada-driver $(RUNTIME_OBJ)

tools/stradadoc: tools/stradadoc.strada stradac
	@echo "Building stradadoc..."
	@./strada tools/stradadoc.strada -o tools/stradadoc

tools/strada-soinfo: tools/strada-soinfo.strada stradac
	@echo "Building strada-soinfo..."
	@./strada tools/strada-soinfo.strada -o tools/strada-soinfo

tools/strada-md2man: tools/strada-md2man.strada stradac
	@echo "Building strada-md2man..."
	@./strada tools/strada-md2man.strada -o tools/strada-md2man

tools/strada-md2html: tools/strada-md2html.strada stradac
	@echo "Building strada-md2html..."
	@./strada tools/strada-md2html.strada -o tools/strada-md2html

ifeq ($(HAVE_READLINE),1)
tools/strada-jit: tools/strada-jit.strada stradac $(RUNTIME_TCC_OBJ) tools/stradapp lib/readline/readline.o
	@echo "Building strada-jit..."
	@./strada -DHAVE_READLINE $(READLINE_CFLAGS) tools/strada-jit.strada -o tools/strada-jit $(READLINE_LIBS)
else
tools/strada-jit: tools/strada-jit.strada stradac $(RUNTIME_TCC_OBJ)
	@echo "Building strada-jit (without readline)..."
	@./strada tools/strada-jit.strada -o tools/strada-jit
endif

tools/stradapp: tools/stradapp.strada stradac
	@echo "Building stradapp (preprocessor)..."
	@./strada tools/stradapp.strada -o tools/stradapp

# The formatter, linter and language server share lib/Strada/{Source,Format,Lint}.strada
TOOL_SRC_LIBS = lib/Strada/Source.strada lib/Strada/Format.strada lib/Strada/Lint.strada

tools/strada-fmt: tools/strada-fmt.strada $(TOOL_SRC_LIBS) stradac
	@echo "Building strada-fmt..."
	@./strada tools/strada-fmt.strada -o tools/strada-fmt

tools/strada-lint: tools/strada-lint.strada $(TOOL_SRC_LIBS) stradac
	@echo "Building strada-lint..."
	@./strada tools/strada-lint.strada -o tools/strada-lint

tools/strada-lsp: tools/strada-lsp.strada $(TOOL_SRC_LIBS) lib/JSON/PS.strada stradac
	@echo "Building strada-lsp..."
	@./strada tools/strada-lsp.strada -o tools/strada-lsp

tools/strada-forma: tools/strada-forma.strada lib/Forma.strada stradac
	@echo "Building strada-forma..."
	@./strada tools/strada-forma.strada -o tools/strada-forma

tools/pacco: tools/pacco.strada lib/TOML.strada lib/Strada/Source.strada stradac
	@echo "Building pacco..."
	@./strada tools/pacco.strada -o tools/pacco

tools/strada-proftext: tools/strada-proftext.strada stradac
	@echo "Building strada-proftext (profile text report)..."
	@./strada tools/strada-proftext.strada -o tools/strada-proftext

tools/strada-profhtml: tools/strada-profhtml.strada stradac
	@echo "Building strada-profhtml (profile HTML report)..."
	@./strada tools/strada-profhtml.strada -o tools/strada-profhtml

# =============================================================================
# Library Targets
# =============================================================================
# Build shared libraries with detected dependencies from ./configure
# Run ./configure first to generate config.mk with proper flags

# Check if configure has been run
configure-check:
	@if [ ! -f config.mk ]; then \
	    echo ""; \
	    echo "Warning: config.mk not found. Run ./configure first for optimal builds."; \
	    echo "Using default settings (SQLite only for DBI)."; \
	    echo ""; \
	fi

# Build all libraries.
# Libraries are now compiled as module-only object files (.o) via `strada -M`
# rather than shared libraries (.so). Programs that `use` one of these libs
# auto-detect the sibling .o and statically link it. Note: extern-C link
# dependencies (e.g. -lmysqlclient for DBI, -lreadline for readline) are
# NOT recorded in the .o — the using program must pass them via -l at its
# own final link.
libs: configure-check lib-dbi lib-crypt lib-ssl lib-readline lib-eval
	@echo ""
	@echo "✓ Libraries built in lib/ (as .o; programs that say 'use Foo;' auto-detect the sibling .o)"

# Libraries are compiled with `./strada -M`, which execs strada-driver — so,
# like the tools, they need it built first (not just stradac). Prerequisite-
# only rule, merged into each lib's existing deps.
lib/DBI.o lib/crypt.o lib/Eval.o lib/ssl.o lib/readline/readline.o: strada-driver $(RUNTIME_OBJ)

# Configured library features, as Strada #defines. Modules whose code depends
# on ./configure (lib/DBI.strada's database drivers) #include this, so they
# get the same configuration when compiled from source (`use DBI;` with a
# missing or stale lib/DBI.o) as when `make libs` builds them with -D flags.
lib/strada_config.inc: $(wildcard config.mk) Makefile
	@{ echo "# Generated by make from config.mk -- do not edit."; \
	   for d in $(DBI_DEFINES); do echo "#define $${d#-D}"; done; } > $@

# DBI library (database interface)
lib/DBI.o: lib/DBI.strada lib/strada_config.inc stradac tools/stradapp | configure-check
	@echo "Building DBI library..."
	@if [ "$(HAVE_MYSQL)" != "1" ] && [ "$(HAVE_POSTGRES)" != "1" ] && [ "$(HAVE_SQLITE)" != "1" ]; then \
	    echo "  No database drivers detected: building DBI without drivers"; \
	    echo "  (DBI::connect will fail; install libsqlite3-dev / libmysqlclient-dev / libpq-dev and re-run ./configure)."; \
	fi
	@./strada -M $(DBI_DEFINES) $(MYSQL_CFLAGS) $(SQLITE_CFLAGS) $(POSTGRES_CFLAGS) lib/DBI.strada
	@echo "  DBI drivers: MySQL=$(HAVE_MYSQL) SQLite=$(HAVE_SQLITE) PostgreSQL=$(HAVE_POSTGRES)"

lib-dbi: lib/DBI.o

# Crypt library (password hashing)
CRYPT_DEFINES =
ifeq ($(HAVE_CRYPT_R),1)
CRYPT_DEFINES = -DHAVE_CRYPT_R
endif

lib/crypt.o: lib/crypt.strada stradac tools/stradapp
	@echo "Building crypt library..."
	./strada -M $(CRYPT_DEFINES) lib/crypt.strada

lib-crypt: lib/crypt.o

# Eval library (string eval via bytecode VM)
lib/Eval.strada: compiler/AST.strada compiler/Lexer.strada interpreter/Stubs.strada compiler/Parser.strada lib/Strada/Interpreter.strada lib/Strada/Eval.strada
	@echo "Generating Eval module (use Eval)..."
	@{ printf 'package Strada::Interpreter;\n'; cat compiler/AST.strada compiler/Lexer.strada interpreter/Stubs.strada compiler/Parser.strada lib/Strada/Interpreter.strada lib/Strada/Eval.strada | sed '/^=head/,/^=cut/d'; } > lib/Eval.strada

lib/Eval.o: lib/Eval.strada stradac $(VM_RT_OBJ) $(VM_COMP_RT_OBJ)
	@echo "Building Eval library (string eval)..."
	$(PAR_CC_ENV) CC="$(strip $(PAR_CC)) $(LENIENT)" ./strada -M lib/Eval.strada

lib-eval: lib/Eval.o $(VM_RT_OBJ) $(VM_COMP_RT_OBJ)

# SSL library — only built when OpenSSL was detected by ./configure. lib/ssl.strada
# #include <openssl/ssl.h> in a __C__ block, so without OpenSSL headers the
# compile fails; SSL is optional (TLS sockets), so skip it cleanly instead.
# Run ./configure --with-ssl (and install OpenSSL) to enable.
ifeq ($(HAVE_SSL),1)
lib/ssl.o: lib/ssl.strada stradac tools/stradapp
	@echo "Building SSL library..."
	./strada -M $(SSL_CFLAGS) lib/ssl.strada

lib-ssl: lib/ssl.o
else
lib-ssl:
	@echo "Skipping SSL library (OpenSSL not detected — ./configure --with-ssl to enable)"
endif

# Readline library
ifeq ($(HAVE_READLINE),1)
lib/readline/readline.o: lib/readline/readline.strada stradac tools/stradapp
	@echo "Building readline library..."
	./strada -M $(READLINE_CFLAGS) lib/readline/readline.strada

lib-readline: lib/readline/readline.o
else
lib-readline:
	@echo "Skipping readline library (libreadline not detected — install libreadline-dev and re-run ./configure)"
endif

# =============================================================================
# Installation
# =============================================================================

# Install to a directory (default: /usr/local)
# Usage: make install PREFIX=/path/to/install
# Expand ~ to $(HOME) so paths work in installed scripts
PREFIX_ABS = $(subst ~,$(HOME),$(PREFIX))
INSTALL_BIN = $(PREFIX_ABS)/bin
INSTALL_LIB = $(PREFIX_ABS)/lib/strada
INSTALL_DOC = $(PREFIX_ABS)/share/doc/strada
INSTALL_MAN = $(PREFIX_ABS)/share/man/man1

install: stradac $(RUNTIME_OBJ) $(VM_RT_OBJ) $(VM_COMP_RT_OBJ) libs tools
	@echo "=== Installing Strada to $(PREFIX) ==="
	@mkdir -p $(INSTALL_BIN)
	@mkdir -p $(INSTALL_LIB)/runtime
	@mkdir -p $(INSTALL_LIB)/lib
	@mkdir -p $(INSTALL_DOC)
	@mkdir -p $(INSTALL_MAN)
	@# Install the compiler
	install -m 755 stradac $(INSTALL_BIN)/stradac
	@# compiler identity (objects are compared with its time): written only
	@# when it differs from the installed one, and with the time of this
	@# install, so objects the previous installed compiler built are stale
	@if [ -f stradac.id ] && ! cmp -s stradac.id $(INSTALL_LIB)/stradac.id; then cp stradac.id $(INSTALL_LIB)/stradac.id; fi
	@# the line `strada --version` shows
	@sh tools/version-line.sh > $(INSTALL_LIB)/VERSION
	@chmod 644 $(INSTALL_LIB)/VERSION
	@# Install the compiled driver and the thin shim. The shim's
	@# STRADA_HOME / STRADA_BIN defaults are patched to the install layout
	@# (HOME = lib dir for runtime/lib/config, BIN = bin dir for binaries).
	install -m 755 strada-driver $(INSTALL_BIN)/strada-driver
	@sed -e 's|STRADA_HOME="$${STRADA_HOME:-$$SCRIPT_DIR}"|STRADA_HOME="$${STRADA_HOME:-$(INSTALL_LIB)}"|' \
	     -e 's|STRADA_BIN="$${STRADA_BIN:-$$SCRIPT_DIR}"|STRADA_BIN="$${STRADA_BIN:-$(INSTALL_BIN)}"|' \
	     strada > $(INSTALL_BIN)/strada
	@chmod 755 $(INSTALL_BIN)/strada
	@# Install config.sh (generated by ./configure, needed for PCRE2 and other library flags)
	@if [ -f config.sh ]; then \
	    install -m 644 config.sh $(INSTALL_LIB)/config.sh; \
	fi
	@# Install runtime files
	install -m 644 runtime/strada_runtime.c $(INSTALL_LIB)/runtime/
	install -m 644 runtime/strada_runtime.h $(INSTALL_LIB)/runtime/
	install -m 644 runtime/strada_runtime.o $(INSTALL_LIB)/runtime/
	@if [ -f runtime/strada_runtime_native.o ]; then install -m 644 runtime/strada_runtime_native.o $(INSTALL_LIB)/runtime/; fi
	install -m 644 runtime/vm.o $(INSTALL_LIB)/runtime/
	install -m 644 runtime/vm_compiler.o $(INSTALL_LIB)/runtime/
	mkdir -p $(INSTALL_LIB)/interpreter
	install -m 644 interpreter/vm.h $(INSTALL_LIB)/interpreter/
	install -m 644 interpreter/vm_compiler.h $(INSTALL_LIB)/interpreter/
	install -m 644 interpreter/vm.c $(INSTALL_LIB)/interpreter/
	install -m 644 interpreter/vm_compiler.c $(INSTALL_LIB)/interpreter/
	install -m 644 interpreter/vm_generic_builtins.inc interpreter/vm_builtin_min_args.inc interpreter/vm_const_builtins.inc interpreter/vm_unknown_builtins.inc interpreter/vm_jit_x64.inc interpreter/vm_jit_arm64.inc $(INSTALL_LIB)/interpreter/
	@# Auxiliary headers #include'd by strada_runtime.c — required to compile
	@# strada_runtime.c from the install (e.g. by perla's runtime archive / TCC path).
	@for h in runtime/*.h; do install -m 644 "$$h" $(INSTALL_LIB)/runtime/; done
	@# Install bundled PCRE2 (static library + header for runtime compilation)
	@if [ -f vendor/pcre2/libpcre2-8.a ]; then \
	    echo "Installing bundled PCRE2..."; \
	    mkdir -p $(INSTALL_LIB)/vendor/pcre2/src; \
	    install -m 644 vendor/pcre2/libpcre2-8.a $(INSTALL_LIB)/vendor/pcre2/; \
	    install -m 644 vendor/pcre2/src/pcre2.h $(INSTALL_LIB)/vendor/pcre2/src/; \
	fi
	@# Install standard library (Strada modules and shared libraries)
	@echo "Installing standard library..."
	@if [ -d lib ]; then \
	    for ext in strada so o a c h inc; do \
	        find lib -name "*.$$ext" | while read f; do \
	            dir=$$(dirname "$$f" | sed 's|^lib|$(INSTALL_LIB)/lib|'); \
	            mkdir -p "$$dir"; \
	            if [ "$$ext" = "so" ]; then \
	                install -m 755 "$$f" "$$dir/"; \
	            else \
	                install -m 644 "$$f" "$$dir/"; \
	            fi; \
	        done; \
	    done; \
	    find lib -name "Makefile" | while read f; do \
	        dir=$$(dirname "$$f" | sed 's|^lib|$(INSTALL_LIB)/lib|'); \
	        mkdir -p "$$dir"; \
	        install -m 644 "$$f" "$$dir/"; \
	    done; \
	fi
	@# Install documentation
	@echo "Installing documentation..."
	@if [ -d docs ]; then \
	    find docs -name "*.md" | while read f; do \
	        dir=$$(dirname "$$f" | sed 's|^docs|$(INSTALL_DOC)|'); \
	        mkdir -p "$$dir"; \
	        install -m 644 "$$f" "$$dir/"; \
	    done; \
	fi
	@# Install tools (already built via 'tools' prerequisite; converters excluded)
	@echo "Installing tools..."
	@for tool in $(patsubst tools/%,%,$(TOOL_BINS)); do \
	    install -m 755 tools/$$tool $(INSTALL_BIN)/$$tool; \
	done
	@# Also install stradapp to lib dir (strada wrapper looks for it there)
	@if [ -x tools/stradapp ]; then \
	    install -m 755 tools/stradapp $(INSTALL_LIB)/stradapp; \
	fi
	@# Install the interpreter only if it's already built (no longer built
	@# by default — run `make interpreter` to opt in). strada --repl and
	@# strada --script now go through strada-jit.
	@if [ -x interpreter/strada-interp ]; then \
	    echo "Installing interpreter (strada-interp)..."; \
	    install -m 755 interpreter/strada-interp $(INSTALL_BIN)/strada-interp; \
	fi
	@# Install TCC runtime for REPL
	@if [ -f $(RUNTIME_TCC_OBJ) ]; then \
	    install -m 644 $(RUNTIME_TCC_OBJ) $(INSTALL_LIB)/runtime/; \
	fi
	@if [ -f $(RUNTIME_DIR)/strada_runtime_tcc.h ]; then \
	    install -m 644 $(RUNTIME_DIR)/strada_runtime_tcc.h $(INSTALL_LIB)/runtime/; \
	fi
	@# Build and install man pages
	@echo "Installing man pages..."
	@if [ -x tools/strada-md2man ]; then \
	    for manmd in docs/stradac.1.md docs/strada.1.md docs/strada-fmt.1.md docs/strada-lint.1.md docs/strada-lsp.1.md docs/strada-forma.1.md docs/pacco.1.md; do \
	        if [ -f "$$manmd" ]; then \
	            name=$$(basename "$$manmd" .1.md); \
	            echo "  Generating $$name.1..."; \
	            ./tools/strada-md2man --name "$$name" --section 1 --center "Strada Programming Language" "$$manmd" $(INSTALL_MAN)/$$name.1; \
	        fi; \
	    done; \
	else \
	    echo "  Warning: strada-md2man not available, skipping man pages"; \
	fi
	@echo ""
	@echo "✓ Strada $$(cat $(INSTALL_LIB)/VERSION) installed to $(PREFIX)"
	@echo "  Compiler: $(INSTALL_BIN)/stradac"
	@echo "  Wrapper:  $(INSTALL_BIN)/strada"
	@if [ -x interpreter/strada-interp ]; then \
	    echo "  Interp:   $(INSTALL_BIN)/strada-interp (built explicitly via 'make interpreter')"; \
	fi
	@echo "  Tools:    $(INSTALL_BIN)/stradadoc, strada-soinfo, strada-md2man, strada-md2html, strada-jit"
	@echo "  Runtime:  $(INSTALL_LIB)/runtime/"
	@echo "  Library:  $(INSTALL_LIB)/lib/"
	@echo "  Docs:     $(INSTALL_DOC)/"
	@echo "  Man:      $(INSTALL_MAN)/"
	@echo ""
	@echo "Make sure $(INSTALL_BIN) is in your PATH"

uninstall:
	@echo "=== Uninstalling Strada from $(PREFIX) ==="
	rm -f $(INSTALL_BIN)/stradac
	rm -f $(INSTALL_LIB)/stradac.id
	rm -f $(INSTALL_BIN)/strada
	rm -f $(INSTALL_BIN)/strada-driver
	rm -f $(INSTALL_BIN)/stradadoc
	rm -f $(INSTALL_BIN)/strada-soinfo
	rm -f $(INSTALL_BIN)/strada-md2man
	rm -f $(INSTALL_BIN)/strada-md2html
	rm -f $(INSTALL_BIN)/strada-jit
	rm -f $(INSTALL_BIN)/stradapp
	rm -f $(INSTALL_BIN)/strada-proftext
	rm -f $(INSTALL_BIN)/strada-profhtml
	rm -f $(INSTALL_BIN)/strada-interp
	rm -f $(INSTALL_BIN)/strada-fmt $(INSTALL_BIN)/strada-lint $(INSTALL_BIN)/strada-lsp $(INSTALL_BIN)/strada-forma $(INSTALL_BIN)/pacco
	@# site/ holds the packages of `pacco add --system`: they are the user's
	@for f in $(INSTALL_LIB)/*; do case "$$f" in */site) ;; *) echo "rm -rf $$f"; rm -rf "$$f";; esac; done
	@if [ -d $(INSTALL_LIB)/site ]; then echo "Kept: $(INSTALL_LIB)/site (the packages installed for the whole system)"; \
	elif [ -d $(INSTALL_LIB) ]; then rmdir $(INSTALL_LIB); fi
	rm -rf $(INSTALL_DOC)
	rm -f $(INSTALL_MAN)/stradac.1
	rm -f $(INSTALL_MAN)/strada.1
	rm -f $(INSTALL_MAN)/strada-fmt.1 $(INSTALL_MAN)/strada-lint.1 $(INSTALL_MAN)/strada-lsp.1 $(INSTALL_MAN)/strada-forma.1 $(INSTALL_MAN)/pacco.1
	@echo "✓ Strada uninstalled"

# Clean build artifacts
clean:
	rm -f $(RUNTIME_DIR)/test_runtime
	rm -f $(RUNTIME_OBJ) $(RUNTIME_NATIVE_OBJ)
	rm -f $(VM_RT_OBJ) $(VM_COMP_RT_OBJ)
	rm -f $(RUNTIME_DIR)/_rt_base.o
	rm -f $(RUNTIME_TCC_OBJ)
	rm -f $(BOOTSTRAP_DIR)/*.o $(BOOTSTRAP_DIR)/stradac
	rm -f $(COMPILER_DIR)/Combined.strada $(COMPILER_DIR)/Combined.c $(COMPILER_DIR)/Combined_stage1.c $(COMPILER_DIR)/Combined.o
	rm -rf compiler/shards
	rm -f $(COMPILER_DIR)/*.o
	rm -f stradac_stage1
	rm -f $(EXAMPLES_DIR)/*.c $(EXAMPLES_DIR)/*.o
	rm -f $(EXAMPLES_DIR)/test_simple $(EXAMPLES_DIR)/test_*[!.strada]
	find $(EXAMPLES_DIR) -maxdepth 1 -type f -perm -u+x -delete
	rm -rf build/*
	rm -f stradac stradac.id
	rm -f strada-driver strada-driver.tmp.c strada-driver.tmp.o
	rm -f $(TOOL_BINS)
	rm -f lib/readline.so lib/readline/readline.o
	rm -f lib/DBI.o lib/DBI.so lib/crypt.o lib/crypt.so
	rm -f lib/ssl.o lib/ssl.so
	rm -f lib/Eval.o lib/Eval.so lib/Eval.strada lib/Eval.so.strada
	@if [ -f vendor/pcre2/Makefile ]; then $(MAKE) -C vendor/pcre2 clean; fi
	@echo "✓ Cleaned"

# Help target
help:
	@echo "Strada Language Build System"
	@echo ""
	@echo "Quick Start:"
	@echo "  ./configure   - Detect dependencies (MySQL, PostgreSQL, SSL, etc.)"
	@echo "  make          - Build compiler and tools"
	@echo "  make libs     - Build shared libraries (DBI, crypt, ssl, readline)"
	@echo "  make install  - Install to system"
	@echo ""
	@echo "Primary Targets:"
	@echo "  all           - Build self-hosting compiler (default)"
	@echo "  tools         - Build tools (stradadoc, strada-soinfo, etc.)"
	@echo "  claude-skill  - Package the Strada skill for Claude (SITE=dir installs it)"
	@echo "  libs          - Build all shared libraries"
	@echo "  install       - Install to system (default: /usr/local)"
	@echo "  uninstall     - Remove installed files"
	@echo "  run PROG=x    - Compile and run example with self-hosting compiler"
	@echo "  examples      - Build all examples with self-hosting compiler"
	@echo "  test          - Test the runtime system"
	@echo "  test-all      - Run full test suite (runtime + selfhost + examples)"
	@echo "  clean         - Remove all build artifacts"
	@echo ""
	@echo "Library Targets (run ./configure first):"
	@echo "  libs          - Build all libraries"
	@echo "  lib-dbi       - Build DBI library (MySQL/SQLite/PostgreSQL)"
	@echo "  lib-crypt     - Build crypt library (password hashing)"
	@echo "  lib-ssl       - Build SSL library (TLS support)"
	@echo "  lib-readline  - Build readline library (line editing)"
	@echo ""
	@echo "Installation:"
	@echo "  make install                    # Install to /usr/local"
	@echo "  make install PREFIX=/opt/strada # Install to custom directory"
	@echo "  make install PREFIX=~/.local    # Install to home directory"
	@echo "  sudo make uninstall             # Remove installation"
	@echo ""
	@echo "Testing Targets:"
	@echo "  test          - Test the runtime system"
	@echo "  test-selfhost - Test self-compilation (stage 2)"
	@echo "  test-examples - Test all examples compile and link"
	@echo "  test-all      - Run all tests (runtime + selfhost + examples)"
	@echo "  test-suite    - Run comprehensive test suite (82+ tests)"
	@echo "                  Options: V=1 (verbose), TAP=1 (TAP format), FILTER=pattern"
	@echo "  test-interp   - Run interpreter compatibility tests against compiler test suite"
	@echo ""
	@echo "Interpreter:"
	@echo "  interpreter   - Build the bytecode VM interpreter (interpreter/strada-interp)"
	@echo ""
	@echo "Development Targets:"
	@echo "  bootstrap     - Build C bootstrap compiler"
	@echo "  run-bootstrap - Compile example with bootstrap compiler"
	@echo "  compiler      - Build self-hosting compiler"
	@echo "  make DEV=1    - Fast-compile build at -O0, no LTO (slower binaries)"
	@echo ""
	@echo "Quick Start:"
	@echo "  make                       # Build everything"
	@echo "  ./strada -r hello.strada   # Compile and run a program"
	@echo "  make run PROG=test_simple  # Compile and run an example"
	@echo ""
	@echo "Tools (after 'make tools'):"
	@echo "  ./strada               - One-step compiler (strada -> executable)"
	@echo "  ./stradac              - Strada to C compiler"
	@echo "  tools/stradadoc        - View Strada documentation"
	@echo "  tools/strada-fmt       - Format Strada source (white space only)"
	@echo "  tools/strada-lint      - Find likely mistakes in Strada source"
	@echo "  tools/strada-lsp       - Language server (diagnostics, definitions, hover, completion)"
	@echo "  tools/strada-forma     - Put a directory of Forma templates into a program"
	@echo "  tools/pacco            - Package manager"
	@echo "  tools/strada-soinfo    - Inspect Strada shared libraries"
	@echo "  tools/strada-md2man    - Convert Markdown to man pages"
	@echo "  tools/strada-md2html   - Convert Markdown to HTML"
	@echo "  tools/strada-jit      - Interactive REPL (Read-Eval-Print Loop)"

# Additional info
info:
	@echo "Strada Language - A Strongly-Typed, Self-Hosting Language"
	@echo ""
	@echo "Architecture:"
	@echo "  1. Bootstrap Compiler (C)         -> bootstrap/stradac"
	@echo "  2. Self-Hosting Compiler (Strada) -> ./stradac"
	@echo ""
	@echo "The self-hosting compiler is the PRIMARY compiler."
	@echo "The bootstrap compiler is frozen and only used to build the self-hosting compiler."
	@echo ""
	@echo "Self-Hosting Compiler Source:"
	@echo "  compiler/AST.strada     - AST node definitions"
	@echo "  compiler/Lexer.strada   - Tokenizer"
	@echo "  compiler/Parser.strada  - Parser"
	@echo "  compiler/CodeGen.strada - C code generator"
	@echo "  compiler/Main.strada    - Entry point"
	@echo ""
	@echo "Documentation:"
	@echo "  docs/LANGUAGE_GUIDE.md        - Complete language tutorial"
	@echo "  docs/QUICK_REFERENCE.md       - Syntax cheat sheet"
	@echo "  docs/COMPILER_ARCHITECTURE.md - How the compiler works"
	@echo "  docs/RUNTIME_API.md           - Runtime library reference"
