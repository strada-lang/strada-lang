# Makefile for the Strada bytecode VM interpreter
# Reuses the compiler's Lexer and Parser, with vm.c / vm_compiler.c bytecode VM

# Include project config if it exists (run ../configure to generate)
-include ../config.mk

STRADAC = ../stradac
BOOTSTRAP_STRADAC = ../bootstrap/stradac
RUNTIME_DIR = ../runtime
COMPILER_DIR = ../compiler
LIB_DIR = ../lib
CC ?= gcc
# ccache-wrap like the top-level Makefile (the parent's `CC := ccache gcc` is
# not exported to this sub-make). Separate -c compiles below make it effective.
USE_CCACHE ?= auto
ifneq ($(USE_CCACHE),0)
ifeq ($(findstring ccache,$(CC)),)
ifneq ($(shell command -v ccache 2>/dev/null),)
CC := ccache $(CC)
endif
endif
endif
# One job per core, like the top-level Makefile (`-jN` on the command line
# wins). Not when that make started this one: its job slots are used.
BUILD_JOBS ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)
ifeq ($(MAKELEVEL),0)
MAKEFLAGS += -j$(BUILD_JOBS)
endif
ifneq ($(filter clean,$(MAKECMDGOALS)),)
ifneq ($(words $(MAKECMDGOALS)),1)
.NOTPARALLEL:
endif
endif
UNAME_S := $(shell uname -s)
# The VM and the runtime. `make INTERP_VM_OPT=-O0` is for a quick development
# build only: the objects keep their names, so run `make clean` before going
# back to an optimized one.
INTERP_VM_OPT ?= -O2
CFLAGS = $(INTERP_VM_OPT) -I$(RUNTIME_DIR)
# macOS clang emits -Wunused-value noise on generated statement expressions.
ifeq ($(UNAME_S),Darwin)
CFLAGS += -Wno-unused-value -Wno-parentheses-equality
endif
LDFLAGS = -rdynamic -ldl -lm -lpthread

ifeq ($(HAVE_PCRE2),1)
CFLAGS += -DHAVE_PCRE2 $(PCRE2_CFLAGS)
ifeq ($(STATIC_PCRE2),1)
LDFLAGS += $(PCRE2_STATIC_LIB)
else
LDFLAGS += $(PCRE2_LIBS)
endif
endif

ifeq ($(HAVE_READLINE),1)
CFLAGS += -DHAVE_READLINE $(READLINE_CFLAGS)
LDFLAGS += $(READLINE_LIBS)
endif

# c::callback trampolines (libffi is dlopen'd at the first call; no link dependency)
ifeq ($(HAVE_LIBFFI),1)
CFLAGS += -DHAVE_LIBFFI $(FFI_CFLAGS)
endif
ifeq ($(HAVE_CYCLE_GC),1)
CFLAGS += -DSTRADA_CYCLE_GC
endif
ifeq ($(HAVE_ARENA),1)
CFLAGS += -DSTRADA_ARENA
endif
ifeq ($(HAVE_EPOLL),1)
CFLAGS += -DSTRADA_HAVE_EPOLL
endif
ifeq ($(HAVE_EPOLL),0)
CFLAGS += -DSTRADA_NO_EPOLL
endif

# Source files (order matters - concatenated)
# Stubs.strada provides sanitize_name() needed by Parser before Strada::Interpreter is loaded
# Strada::Interpreter is pulled in via "use" from lib/Strada/Interpreter.strada
COMPILER_SRCS = $(COMPILER_DIR)/AST.strada $(COMPILER_DIR)/Lexer.strada Stubs.strada $(COMPILER_DIR)/Parser.strada $(COMPILER_DIR)/Semantic.strada
INTERP_SRCS = Main.strada

.PHONY: jit-ops-test all clean test test-compiler-compat vm

all: strada-interp

# Concatenate compiler front-end + interpreter entry point
Combined.strada: $(COMPILER_SRCS) $(INTERP_SRCS) $(LIB_DIR)/Strada/Interpreter.strada
	cat $(COMPILER_SRCS) $(INTERP_SRCS) > Combined.strada

# Compile to C using the self-hosting compiler
Combined.c: Combined.strada $(STRADAC)
	$(STRADAC) Combined.strada Combined.c

# Opt level for the generated front end (Combined.c = lexer/parser/driver).
# It is compiled on all cores (../tools/parallel-cc.sh; not with clang or at
# -O0): one gcc needs over two minutes for it at -O1.
# Same trade the top-level makes for ./stradac (STRADAC_CFLAGS): the front end
# is allocation-bound, so -O1 costs little. The VM (vm.c, vm_compiler.c) and the
# runtime stay at -O2 — bytecode execution speed is unchanged.
# DEV=1 or QUICK=1 => -O0. Override: make INTERP_FRONT_OPT=-O2
ifneq ($(filter 1,$(DEV) $(QUICK)),)
INTERP_FRONT_OPT ?= -O0
else
INTERP_FRONT_OPT ?= -O1
endif
# gcc collects its own garbage more often (same output, ~same time): the -O1
# front end peaked at 0.92 GB without these, 0.59 GB with them. GCC-only.
INTERP_CC_IS_CLANG := $(shell $(CC) --version 2>&1 | grep -qi clang && echo 1)
INTERP_LOWMEM = $(if $(INTERP_CC_IS_CLANG),,--param ggc-min-expand=20 --param ggc-min-heapsize=32768)
ifeq ($(INTERP_CC_IS_CLANG),1)
PAR_CC = $(CC)
PAR_CC_ENV =
else
PAR_CC = $(filter ccache %/ccache,$(CC)) $(abspath ../tools/parallel-cc.sh)
PAR_CC_ENV = PARALLEL_CC="$(filter-out ccache %/ccache,$(CC))" PARALLEL_CC_JOBS=$(BUILD_JOBS) CCACHE_COMPILERTYPE=gcc CCACHE_COMPILERCHECK='%compiler% --parallel-cc-id'
endif
INTERP_CFLAGS = $(filter-out -O0 -O1 -O2 -O3 -Ofast,$(CFLAGS)) $(INTERP_FRONT_OPT) $(INTERP_LOWMEM) -DSTRADA_LENIENT_READS

# Build the interpreter executable (bytecode VM). Each source is compiled to
# its own object (interp_*.o) so `make -j` compiles them in parallel and ccache
# can cache each one — an edit to compiler/*.strada only recompiles Combined.c.
# The front-end object name carries its opt level so switching QUICK/DEV/
# INTERP_FRONT_OPT never silently reuses an object built at another level.
INTERP_FRONT_OBJ = interp_Combined$(INTERP_FRONT_OPT).o
INTERP_OBJS = $(INTERP_FRONT_OBJ) interp_vm.o interp_vm_compiler.o interp_runtime.o

# Combined.c's __C__ blocks (Main.strada) include vm.h / vm_compiler.h, so a
# VM struct change must rebuild this object too (layout mismatch otherwise).
$(INTERP_FRONT_OBJ): Combined.c $(RUNTIME_DIR)/strada_runtime.h vm.h vm_compiler.h
	$(PAR_CC_ENV) $(PAR_CC) $(INTERP_CFLAGS) -I. -c Combined.c -o $@

interp_vm.o: vm.c vm.h vm_generic_builtins.inc vm_jit_x64.inc vm_jit_arm64.inc $(RUNTIME_DIR)/strada_runtime.h
	$(CC) $(CFLAGS) -I. -c vm.c -o $@

interp_vm_compiler.o: vm_compiler.c vm_builtin_min_args.inc vm_const_builtins.inc vm_unknown_builtins.inc vm_compiler.h vm.h $(RUNTIME_DIR)/strada_runtime.h
	$(CC) $(CFLAGS) -I. -c vm_compiler.c -o $@

interp_runtime.o: $(RUNTIME_DIR)/strada_runtime.c $(RUNTIME_DIR)/strada_runtime.h $(wildcard ../config.mk)
	$(CC) $(CFLAGS) -I. -c $(RUNTIME_DIR)/strada_runtime.c -o $@

strada-interp: $(INTERP_OBJS)
	$(CC) -o strada-interp $(INTERP_OBJS) $(LDFLAGS)

# The JIT's instruction layer against C (t/t_jit_ops.sh). It includes vm.c and
# uses the other objects as they are.
JIT_OPS_OUT ?= /tmp/strada_jit_ops_test
jit-ops-test:
	$(CC) $(filter-out -O%,$(CFLAGS)) -O0 -w -I. -c test/jit_ops_test.c -o $(JIT_OPS_OUT).o
	$(CC) -o $(JIT_OPS_OUT) $(JIT_OPS_OUT).o interp_vm_compiler.o interp_runtime.o $(LDFLAGS)

# Bytecode VM runner — compiles .strada source to bytecode and executes
# Uses -O0 for Combined.c (35k lines) to avoid excessive memory during compilation
# VM components are compiled separately with -O2 for performance
vm: vm_run

Combined.o: Combined.c
	$(CC) -O0 -I$(RUNTIME_DIR) -c Combined.c -o Combined.o -Dmain=interpreter_main

vm.o: vm.c vm.h vm_generic_builtins.inc vm_jit_x64.inc vm_jit_arm64.inc
	$(CC) $(CFLAGS) -c vm.c -o vm.o

vm_compiler.o: vm_compiler.c vm_builtin_min_args.inc vm_const_builtins.inc vm_unknown_builtins.inc vm_compiler.h vm.h
	$(CC) $(CFLAGS) -c vm_compiler.c -o vm_compiler.o

vm_run.o: vm_run.c vm.h vm_compiler.h
	$(CC) $(CFLAGS) -DRUNTIME_DIR='"$(realpath $(RUNTIME_DIR))"' -c vm_run.c -o vm_run.o

strada_runtime.o: $(RUNTIME_DIR)/strada_runtime.c
	$(CC) $(CFLAGS) -c $(RUNTIME_DIR)/strada_runtime.c -o strada_runtime.o

vm_run: vm_run.o vm_compiler.o vm.o Combined.o strada_runtime.o
	$(CC) -o vm_run vm_run.o vm_compiler.o vm.o Combined.o strada_runtime.o $(LDFLAGS)

vm_test: vm_test.c vm.c vm.h
	$(CC) $(CFLAGS) -o vm_test vm_test.c vm.c $(LDFLAGS)

# Fallback: use bootstrap compiler if self-hosting isn't built yet
bootstrap: Combined.strada $(BOOTSTRAP_STRADAC)
	$(BOOTSTRAP_STRADAC) Combined.strada Combined.c
	$(CC) $(CFLAGS) -I. -o strada-interp Combined.c vm.c vm_compiler.c $(RUNTIME_DIR)/strada_runtime.c $(LDFLAGS)

# Run interpreter's own test suite
test: strada-interp
	bash test/run_tests.sh

# Run compiler test suite through interpreter to find language gaps
test-compiler-compat: strada-interp
	bash test/run_compiler_tests.sh

clean:
	rm -f Combined.strada Combined.c strada-interp
	rm -f vm_run vm_test *.o
