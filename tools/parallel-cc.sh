#!/bin/sh
# parallel-cc.sh CC-ARGS... : compile one large C file on all cores (gcc only).
#
# gcc optimizes one file in one process: lib/Eval.o (7 MB of generated C) took
# over 5 minutes that way, longer than the rest of the build together. This
# compiles the file to LTO bitcode, lets gcc's LTO step split it into
# partitions and optimize those in parallel, and links them back into ONE
# ordinary object (no bitcode) at the same -O level: 1 minute on 16 cores.
#
# It stands in for the compiler: the real one is $PARALLEL_CC (default gcc).
# Anything it has no use for (another compiler, -O0, no -c, a small file, an
# object that must carry LTO bitcode, one core) and anything that fails goes
# to the real compiler with the arguments as they came.
#
# PARALLEL_CC_JOBS=N   processes for the LTO step (default: the cores; 1 = off)
# PARALLEL_CC_MIN=N    smallest source file in bytes (default 500000)
#
# With ccache:  CCACHE_COMPILERTYPE=gcc
#               CCACHE_COMPILERCHECK='%compiler% --parallel-cc-id'
#               ccache tools/parallel-cc.sh ...
# so that a cached object is found without running either step.

cc=${PARALLEL_CC:-gcc}

if [ "$1" = --parallel-cc-id ]; then
    $cc --version | head -1
    cksum < "$0"
    exit 0
fi

plain() { exec $cc "$@"; }

jobs=${PARALLEL_CC_JOBS:-$(nproc 2>/dev/null || echo 1)}
[ "$jobs" -gt 1 ] 2>/dev/null || plain "$@"

# gcc would take job slots from the pipe a parent make names in MAKEFLAGS
# (descriptor 3). make does not hand that pipe to an ordinary recipe, and ccache
# opens a file of its own as descriptor 3: gcc 13 then stops with "internal
# compiler error: in get_token".
unset MAKEFLAGS MFLAGS

compile=0 out= src= opt=0 fat=0 many=0 want=
for a in "$@"; do
    if [ -n "$want" ]; then
        [ "$want" = o ] && out=$a
        want=
        continue
    fi
    case $a in
        -c) compile=1 ;;
        -o) want=o ;;
        -I|-D|-U|-include|-include-pch|-isystem|-idirafter|-iquote|-MF|-MT|-MQ|-x|-Xlinker|-Xassembler|--param) want=skip ;;
        -E|-S|-fsyntax-only|-M|-MM|-g*|-x*) plain "$@" ;;
        -ffat-lto-objects) fat=1 ;;
        -O0) opt=0 ;;
        -O*) opt=1 ;;
        -*) ;;
        *.c) [ -n "$src" ] && many=1; src=$a ;;
        *) many=1 ;;
    esac
done
if [ $compile = 0 ] || [ -z "$out" ] || [ -z "$src" ] || [ $opt = 0 ] || [ $fat = 1 ] || [ $many = 1 ]; then plain "$@"; fi
size=$(wc -c < "$src" 2>/dev/null) || plain "$@"
[ "$size" -ge "${PARALLEL_CC_MIN:-500000}" ] || plain "$@"
case $($cc --version 2>/dev/null) in *clang*) plain "$@" ;; esac
command -v objcopy >/dev/null 2>&1 || plain "$@"

tmp=$(mktemp -d "${TMPDIR:-/tmp}/parallel-cc.XXXXXX") || plain "$@"
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

# The flags after the caller's win: -flto over its -fno-lto, the last -o over
# its own. The second step gets the caller's -O, -f, -m and --param flags.
# What was static in the file and is used by several partitions (NAME.lto_priv.0,
# NAME.constprop.0, ...: no C identifier has a dot) comes out of the link as a
# global; two such objects in one program would clash.
steps() {
    $cc "$@" -flto -fno-fat-lto-objects -o "$tmp/a.o" || return 1
    n=$#
    keep=0
    while [ "$n" -gt 0 ]; do
        a=$1
        shift
        n=$((n - 1))
        if [ $keep = 1 ]; then keep=0; set -- "$@" "$a"; continue; fi
        case $a in
            -flto*|-fno-lto|-fdiagnostics*) ;;
            --param) keep=1; set -- "$@" "$a" ;;
            --param=*|-O*|-f*|-m*|-std=*) set -- "$@" "$a" ;;
        esac
    done
    $cc "$@" -flto="$jobs" -r -nostdlib -flinker-output=nolto-rel "$tmp/a.o" -o "$tmp/b.o" 2>"$tmp/log" || return 1
    objcopy --wildcard --localize-symbol='*.*' "$tmp/b.o" || return 1
    cp "$tmp/b.o" "$out.pcc$$" && mv -f "$out.pcc$$" "$out"
}

# The first step prints the file's warnings. When it fails on an error in the
# source, the plain compile repeats the message and gives the exit status.
if steps "$@"; then
    [ -s "$tmp/log" ] && grep -E 'warning:|error:' "$tmp/log" >&2
    exit 0
fi
rm -f "$out.pcc$$"
if [ -s "$tmp/log" ]; then
    echo "parallel-cc: the parallel step failed for $src; compiling it with one process:" >&2
    head -5 "$tmp/log" >&2
fi
$cc "$@"
