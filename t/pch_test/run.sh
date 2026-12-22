#!/bin/bash
#
# Precompiled runtime header (2026-12-22). The driver keeps a precompiled
# strada_runtime.h per compiler and flag set and uses it for compiles of
# generated C without debug information and without LTO. Checks:
#   - a module object, a program and a --shared library at -O0 are built
#     with it (gcc reports the .gch as read), run, and the object is
#     byte-identical to one built with --no-pch;
#   - not used with -g, with LTO (-O2 program), with a feature define in
#     front of the include (-D_NAME), with --no-pch or STRADA_PCH=0;
#   - a stamp that does not match (the header changed) makes a new one;
#   - a damaged precompiled file does not break the build;
#   - -M objects at -O1, -O2, -O3 use it and are byte-identical;
#   - several compiles starting with an empty cache at the same time;
#   - the same through clang (-include-pch, retry without it), when
#     clang is installed.
#
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
export TMPDIR="$WORK"
export STRADA_PCH_CACHE_DIR="$WORK/pch"
export STRADA_MODULE_CACHE_DIR="$WORK/mc"
export CCACHE_DISABLE=1
unset STRADA_PCH
PASS=0; FAILED=0
pass() { PASS=$((PASS + 1)); echo "ok - $1"; }
fail() { FAILED=$((FAILED + 1)); echo "FAIL - $1 ${2:-}"; }
plain() { sed 's/\x1b\[[0-9;]*m//g'; }
cd "$WORK"

cat > Mod.strada <<'S'
package Mod;
func twice(int $x) int { return $x * 2; }
func label(str $s) str { return "[" . $s . "]"; }
S
cat > prog.strada <<'S'
func main() int { my hash %h = (a => 1, b => 2); say(join(",", sort(keys(%h))) . " " . (20 + 22)); return 0; }
S
cat > lib.strada <<'S'
package PLib;
func triple(int $x) int { return $x * 3; }
S
cat > host.strada <<S
use lib "$WORK";
import_lib "lib.so";
func main() int { say(PLib::triple(14)); return 0; }
S

# the compile line of a -v build ("$ cc ... -c ...")
cc_line() { plain < "$1" | grep -a '^\$ .* -c ' | grep -av 'c-header' | head -1 | sed 's/^\$ //'; }
made() { plain < "$1" | grep -ac 'Precompiling the runtime header'; }
uses() { cc_line "$1" | grep -c -- "$2"; }

run_set() {   # $1 = label, $2 = marker of a compile that uses the header
    local L="$1" MARK="$2"
    rm -rf "$WORK/pch" ./*.o ./*.so
    "$STRADA" -v -M -O0 Mod.strada > v1.log 2>&1 || { fail "$L: module object builds" "$(tail -3 v1.log)"; return; }
    [ "$(made v1.log)" = "1" ] && [ "$(uses v1.log "$MARK")" = "1" ] && pass "$L: first module compile makes and uses the header" || fail "$L: first module compile makes and uses the header" "$(cc_line v1.log | cut -c1-200)"
    cp Mod.o with.o
    "$STRADA" -v -M -O0 Mod.strada > v2.log 2>&1
    [ "$(made v2.log)" = "0" ] && [ "$(uses v2.log "$MARK")" = "1" ] && pass "$L: second compile reuses it" || fail "$L: second compile reuses it"
    "$STRADA" -v --no-pch -M -O0 Mod.strada > v3.log 2>&1
    [ "$(uses v3.log "$MARK")" = "0" ] && cmp -s Mod.o with.o && pass "$L: --no-pch object is byte-identical" || fail "$L: --no-pch object is byte-identical"
    STRADA_PCH=0 "$STRADA" -v -M -O0 Mod.strada > v4.log 2>&1
    [ "$(uses v4.log "$MARK")" = "0" ] && pass "$L: STRADA_PCH=0" || fail "$L: STRADA_PCH=0"
    rm -f Mod.o
    "$STRADA" -v -O0 prog.strada -o prog > v5.log 2>&1
    [ "$(uses v5.log "$MARK")" = "1" ] && [ "$(./prog 2>&1)" = "a,b 42" ] && pass "$L: -O0 program" || fail "$L: -O0 program" "$(tail -2 v5.log)"
    "$STRADA" -v -O0 --shared lib.strada -o lib.so > v6.log 2>&1 && "$STRADA" -O0 host.strada -o host > v6b.log 2>&1
    [ "$(uses v6.log "$MARK")" = "1" ] && [ "$(./host 2>&1)" = "42" ] && pass "$L: -O0 shared library" || fail "$L: -O0 shared library" "$(tail -2 v6.log)"
    "$STRADA" -v -g -O0 prog.strada -o progg > v7.log 2>&1
    [ "$(uses v7.log "$MARK")" = "0" ] && [ "$(./progg 2>&1)" = "a,b 42" ] && pass "$L: not with -g" || fail "$L: not with -g"
    "$STRADA" -v -D_PCH_TEST_FEATURE -M -O0 Mod.strada > v8.log 2>&1
    [ "$(uses v8.log "$MARK")" = "0" ] && [ -f Mod.o ] && pass "$L: not with a feature define in front of the include" || fail "$L: not with a feature define in front of the include" "$(tail -2 v8.log)"
    # optimized module objects (no LTO in a -M object; clang never gets LTO)
    local lv
    for lv in 1 2 3; do
        rm -f Mod.o
        "$STRADA" -v -M -O$lv Mod.strada > vo.log 2>&1; cp Mod.o with$lv.o 2>/dev/null
        "$STRADA" --no-pch -M -O$lv Mod.strada > vo2.log 2>&1
        [ "$(uses vo.log "$MARK")" = "1" ] && cmp -s Mod.o with$lv.o && pass "$L: -M -O$lv object uses it and is byte-identical" || fail "$L: -M -O$lv object uses it and is byte-identical" "$(tail -2 vo.log)"
    done
    # the header changed: the stamp no longer matches
    for st in "$WORK"/pch/*/stamp; do echo changed >> "$st"; done
    "$STRADA" -v -M -O0 Mod.strada > v9.log 2>&1
    [ "$(made v9.log)" = "1" ] && cmp -s Mod.o with.o && pass "$L: a stamp that does not match makes a new header" || fail "$L: a stamp that does not match makes a new header"
    # a damaged precompiled file
    for f in "$WORK"/pch/*/strada_runtime.h.gch "$WORK"/pch/*/strada_runtime.pch; do [ -f "$f" ] && echo garbage > "$f"; done
    rm -f Mod.o
    "$STRADA" -M -O0 Mod.strada > v10.log 2>&1
    [ -f Mod.o ] && cmp -s Mod.o with.o && pass "$L: a damaged precompiled file does not break the build" || fail "$L: a damaged precompiled file does not break the build" "$(tail -2 v10.log)"
    # an empty cache and six compiles at once
    rm -rf "$WORK/pch" ./P*.o
    local pids="" ok=1 i
    for i in 1 2 3 4 5 6; do
        printf 'package P%s;\nfunc v() int { return %s; }\n' "$i" "$i" > "P$i.strada"
        "$STRADA" -M -O0 "P$i.strada" > "par$i.log" 2>&1 &
        pids="$pids $!"
    done
    for i in $pids; do wait "$i" || ok=0; done
    [ "$(ls ./P*.o 2>/dev/null | wc -l)" = "6" ] || ok=0
    [ -z "$(find "$WORK/pch" -name 'tmp.*' 2>/dev/null)" ] || ok=0
    [ $ok -eq 1 ] && pass "$L: six compiles with an empty cache at the same time" || fail "$L: six compiles with an empty cache at the same time" "$(cat par*.log | tail -3)"
}

if cc --version 2>&1 | grep -q clang; then
    run_set "cc (clang)" "-include-pch"
else
    run_set "cc" "-I$WORK/pch/"
    # gcc itself says whether it read the precompiled file
    # (-c keeps the generated C, so the compile line can be run again)
    "$STRADA" -v -c -M -O0 Mod.strada > h.log 2>&1
    line="$(cc_line h.log)"
    if [ -n "$line" ] && $line -H 2>&1 | grep -q '^! .*strada_runtime.h.gch'; then pass "cc: gcc reads the precompiled file"; else fail "cc: gcc reads the precompiled file"; fi
    "$STRADA" -v -O2 prog.strada -o prog2 > l.log 2>&1
    [ "$(uses l.log "-I$WORK/pch/")" = "0" ] && [ "$(./prog2 2>&1)" = "a,b 42" ] && pass "cc: not with LTO (-O2 program)" || fail "cc: not with LTO (-O2 program)"
    if command -v clang >/dev/null 2>&1; then
        CC=clang run_set "clang" "-include-pch" 2>/dev/null
        # clang links without LTO at every level: the default build uses it
        for lv in 2 3; do
            CC=clang "$STRADA" -v -O$lv prog.strada -o progc$lv > c$lv.log 2>&1
            [ "$(uses c$lv.log "-include-pch")" = "1" ] && [ "$(./progc$lv 2>&1)" = "a,b 42" ] && pass "clang: -O$lv program" || fail "clang: -O$lv program" "$(tail -2 c$lv.log)"
        done
        # a C error with clang: reported, and the precompiled file is kept
        printf 'package Bad;\nfunc f() int { my int $r = 0; __C__ { this is not C; } return $r; }\n' > Bad.strada
        CC=clang "$STRADA" -M -O0 Mod.strada > /dev/null 2>&1
        before="$(ls "$WORK"/pch/*/strada_runtime.pch 2>/dev/null | wc -l)"
        if CC=clang "$STRADA" -M -O0 Bad.strada > bad.log 2>&1; then fail "clang: a C error fails the build"; else
            [ "$(ls "$WORK"/pch/*/strada_runtime.pch 2>/dev/null | wc -l)" = "$before" ] && [ "$before" -ge 1 ] && pass "clang: a C error fails the build and keeps the precompiled file" || fail "clang: a C error fails the build and keeps the precompiled file"
        fi
    else
        echo "skip - clang is not installed"
    fi
fi

echo "pch_test: $PASS passed, $FAILED failed"
[ $FAILED -eq 0 ]
