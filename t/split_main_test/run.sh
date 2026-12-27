#!/bin/bash
#
# `strada --split-main` (2026-12-11): the program is written as up to 25 C
# files (stradac --split-dir DIR --split-main; package main's functions are
# bucketed by name) and the shards are compiled in parallel. Checks:
#   - stradac --split-main without --split-dir is an error;
#   - an executable and a --shared library built this way behave like the
#     one-file build, at -O0 and at -O2 (LTO);
#   - the functions really are spread over several shards;
#   - a rebuild with no change compiles no shard, and a one-function edit
#     recompiles only some of them;
#   - options it cannot be combined with are errors.
#
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
STRADAC="$REPO_DIR/stradac"

if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
# The driver keeps shards in $TMPDIR/strada-scratch-UID: keep them in $WORK.
export TMPDIR="$WORK"
fail() { echo "FAIL: $*"; exit 1; }

# --- stradac: --split-main needs --split-dir
echo 'func main() int { return 0; }' > "$WORK/tiny.strada"
if "$STRADAC" --split-main "$WORK/tiny.strada" "$WORK/tiny.c" > "$WORK/e.log" 2>&1; then
    fail "stradac accepted --split-main without --split-dir"
fi
grep -q -- "--split-main needs --split-dir" "$WORK/e.log" || fail "no error text: $(cat "$WORK/e.log")"
echo "PASS stradac --split-main without --split-dir is an error"

# --- $_ outside shard_00 ("undefined symbol: _" at the link)
cat > "$WORK/topic.strada" <<'EOF'
func show(array @l) int { my int $n = 0; foreach (@l) { $n = $n + length($_); } return $n; }
func up(array @l) str { return join(",", map { uc($_); } @l); }
func main() int { say(show("a", "bc") . up("x", "y")); return 0; }
EOF
"$STRADA" -O0 --split-main -o "$WORK/topic" "$WORK/topic.strada" > "$WORK/e.log" 2>&1 || fail "\$_ in a shard: $(tail -3 "$WORK/e.log")"
[ "$("$WORK/topic")" = "3X,Y" ] || fail "\$_ in a shard: wrong output"
echo "PASS \$_ in a function outside shard_00"

# --- a program with classes, globals, closures, exceptions and many functions
gen_prog() {  # $1 = value returned by f7 (edited between builds)
    cat <<'EOF'
package Counter;
has rw int $n = 0;
func bump(scalar $self) void { $self->set_n($self->n() + 1); }

package main;
my $total = 10;
our $label = "sum";
const int LIMIT = 5;

func add(int $a, int $b) int { return $a + $b; }
func twice(str $s) str { return $s . $s; }
func lst() array { my @r = (1, 2, 3); return @r; }
EOF
    for i in $(seq 1 40); do
        if [ $i -eq 7 ]; then
            echo "func f$i(int \$x) int { return \$x + $1; }"
        else
            echo "func f$i(int \$x) int { return \$x * $i + add(\$x, $i); }"
        fi
    done
    echo 'func fsum() int { my int $s = 0;'
    for i in $(seq 1 40); do echo "    \$s = \$s + f$i($i);"; done
    echo '    return $s; }'
    cat <<'EOF'
func main() int {
    my $c = Counter::new();
    foreach my $i (1..LIMIT) { $c->bump(); }
    my $f = fn ($x) { return $x * $total; };
    say($label . " " . add(2, 3) . " " . twice("ab") . " " . $c->n() . " " . $f->(4));
    say(join(",", lst()));
    say(fsum());
    try { throw "boom"; } catch ($e) { say("caught " . $e); }
    return 0;
}
EOF
}
gen_prog 1000 > "$WORK/prog.strada"

cd "$WORK"
for opt in -O0 -O2; do
    "$STRADA" $opt -o plain prog.strada > plain.log 2>&1 || fail "plain build $opt: $(cat plain.log)"
    "$STRADA" $opt --split-main -o split prog.strada > split.log 2>&1 || fail "split build $opt: $(cat split.log)"
    ./plain > plain.out 2>&1; prc=$?
    ./split > split.out 2>&1; src=$?
    [ $prc -eq 0 ] || fail "plain program exited $prc"
    [ $src -eq $prc ] || fail "split program exited $src"
    cmp -s plain.out split.out || fail "output differs at $opt: $(diff plain.out split.out)"
    echo "PASS executable $opt matches the one-file build"
done

# The shards: more than three, and main()'s helpers are not all in shard_00.
SDIR=$(ls -d "$WORK"/strada-scratch-*/prog-*.shards | head -1)
[ -d "$SDIR" ] || fail "no shard directory"
nsh=$(grep -c . "$SDIR/shards.txt")
[ "$nsh" -gt 3 ] || fail "only $nsh shards"
grep -q "f1(" "$SDIR"/shard_0[1-9].c "$SDIR"/shard_[12]*.c 2>/dev/null || fail "f1 stayed in shard_00"
echo "PASS functions spread over $nsh shards"

# No change: nothing recompiled. One function edited: only some shards.
"$STRADA" -O2 -v --split-main -o split prog.strada > v1.log 2>&1 || fail "rebuild failed"
grep -q "All $nsh C shards up to date" v1.log || fail "unchanged rebuild recompiled: $(grep 'C shards' v1.log)"
gen_prog 2000 > prog.strada
"$STRADA" -O2 -v --split-main -o split prog.strada > v2.log 2>&1 || fail "edited rebuild failed"
line=$(grep -o "Compiling [0-9]*/[0-9]* C shards" v2.log)
k=$(echo "$line" | sed 's/Compiling \([0-9]*\)\/.*/\1/')
[ -n "$k" ] && [ "$k" -lt "$nsh" ] || fail "one-function edit recompiled: $line"
./split | grep -q "^caught boom" || fail "edited program output"
echo "PASS rebuilds recompile only changed shards ($line)"

# --- --shared with --split-main, loaded through import_lib
cat > "$WORK/SLib.strada" <<'EOF'
package SLib;
our int $counter = 41;
func bump() int { $counter = $counter + 1; return $counter; }
func dbl(int $x) int { return $x * 2; }
func tri(int $x) int { return $x * 3; }
func both(int $x) int { return dbl($x) + tri($x); }
EOF
cat > "$WORK/host.strada" <<EOF
use lib "$WORK";
import_lib "SLib.so";
func main() int {
    say(SLib::bump() . " " . SLib::both(5));
    return 0;
}
EOF
"$STRADA" --shared --split-main SLib.strada -o SLib.so > lib.log 2>&1 || fail "shared build: $(cat lib.log)"
"$STRADA" -o host host.strada > host.log 2>&1 || fail "host build: $(cat host.log)"
out="$(./host)"
[ "$out" = "42 25" ] || fail "shared library: got '$out'"
echo "PASS --shared --split-main"

# --- options it cannot be combined with
for o in --tcc -c --object --static-lib --static; do
    if "$STRADA" --split-main $o -o z prog.strada > c.log 2>&1; then
        fail "--split-main $o was accepted"
    fi
    grep -q -- "--split-main cannot be used with $o" c.log || fail "no error for $o: $(cat c.log)"
done
echo "PASS conflicting options are errors"
echo "ALL PASS"
