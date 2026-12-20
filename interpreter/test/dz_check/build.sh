#!/bin/sh
# Build a checking strada-interp for "DESTROY at the last reference" (vm_dz_* in
# interpreter/vm.c; see CLAUDE_DEEP_DIVE.md "VM: DESTROY at the last reference").
#   build.sh OUT [extra -D flags]
# -DVM_DZ_VERIFY is always on: every direct death is confirmed by a full mark pass and
# every heap count is compared with the heap (the binary aborts with a VM_DZ_VERIFY line).
# Add -DVM_DZ_FORCE to turn the mode on for every program and follow every blessed
# object, so that programs without a DESTROY exercise the counts and the scans too.
# Needs a built interpreter (make interpreter): the other objects are reused.
set -e
out=$1; shift
cd "$(dirname "$0")/../.."
root=$(cd .. && pwd)
gcc -O1 -g -I../runtime -DHAVE_PCRE2 -DPCRE2_STATIC -I"$root/vendor/pcre2/src" -DHAVE_READLINE \
    -D_DEFAULT_SOURCE -D_XOPEN_SOURCE=600 -DHAVE_LIBFFI -DSTRADA_CYCLE_GC -DSTRADA_ARENA -DSTRADA_HAVE_EPOLL \
    -I. -DVM_DZ_VERIFY "$@" -c vm.c -o "$out.vm.o"
gcc -o "$out" interp_Combined-O1.o "$out.vm.o" interp_vm_compiler.o interp_runtime.o -rdynamic -ldl -lm -lpthread \
    "$root/vendor/pcre2/libpcre2-8.a" -lreadline
