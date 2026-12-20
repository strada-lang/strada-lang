#!/bin/bash
#
# Operand holding across compile units (2026-12-19).
#
# A program with overloads or tie holds borrowed operands for the statement.
# A module object built on its own has no overloads of its own, so it held
# only by the call rule: `$hh{"" . $m} = $ar->[0]` in the module, with an
# overloaded $m whose handler empties the array, stored a freed string.
# A unit without main() (module object, library) is now built with holding
# unless --no-hold-operands is given (`hold:1` in its metadata).
# Checks:
#   - a `use`d module whose sibling object was built with --no-hold-operands
#     is compiled from source by a program that has overloads (the
#     compiler's second pass), and a default-built object is used;
#   - an explicit import_object of an object built without holding is a
#     compile error in such a program; a default-built one is accepted;
#   - a module object that defines overloads (`ovl:1`) makes the program
#     that links it hold;
#   - a unit without main() assumes a DESTROY exists somewhere: an
#     assignment inside an expression is held against;
#   - --module-cache warms such modules with holding under KEY + "ho".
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
export TMPDIR="$WORK"
export STRADA_MODULE_CACHE_DIR="$WORK/cache"
fail() { echo "FAIL: $*"; exit 1; }
cd "$WORK"

cat > Hm.strada <<'S'
package Hm;
func hstore(scalar $ar, scalar $m) str { my hash %hh = (); $hh{"" . $m} = $ar->[0]; my array @ks = keys(%hh); return $ks[0] . "=" . scalar(keys(%hh)); }
func setslot(scalar $ar, scalar $slot) str { return ($ar->[0] eq ($slot->{"o"} = "zz")) ? "y" : "n"; }
S
cat > main.strada <<S
use lib "$WORK";
use Hm;
package MutStr;
func new(\$val, \$cb) { my %h = ("val" => \$val, "cb" => \$cb); return bless(\\%h, "MutStr"); }
func as_str(\$self) { my \$fn = \$self->{"cb"}; if (defined(\$fn)) { \$fn->(); } return \$self->{"val"}; }
use overload '""' => "as_str";
package main;
func main() int {
    my array @va = ("abc" . "abc", "q" . "q");
    my scalar \$vref = \\@va;
    my scalar \$m = MutStr::new("2", func () { @{\$vref} = (); });
    say(Hm::hstore(\\@va, \$m));
    return 0;
}
S

# defines_hstore FILE.c: 1 when the generated C holds the module's code
defines_hstore() { grep -c 'Hm_hstore(StradaValue\* ar, StradaValue\* m) {' "$1"; }
meta_has() { strings -a "$1" | grep -c "^$2\$"; }

# 1. sibling object without holding: the program compiles the module itself
"$STRADA" -M --no-hold-operands Hm.strada > m1.log 2>&1 || fail "module build: $(cat m1.log)"
[ -f Hm.o ] || fail "no Hm.o"
[ "$(meta_has Hm.o hold:1)" = "0" ] || fail "module object built with --no-hold-operands says hold:1"
"$STRADAC" main.strada main1.c > c1.log 2>&1 || fail "main (1): $(cat c1.log)"
[ "$(defines_hstore main1.c)" = "1" ] || fail "program with overloads linked a module object built without holding"
"$STRADA" -o main1 main.strada > b1.log 2>&1 || fail "main build (1): $(cat b1.log)"
[ "$(./main1)" = "2=1" ] || fail "main output (1): $(./main1 2>&1)"
echo "PASS module object without holding is not used by a program with overloads"

# 2. the same module built the default way (holding) is used
"$STRADA" -M Hm.strada > m2.log 2>&1 || fail "module build (hold): $(cat m2.log)"
[ "$(meta_has Hm.o hold:1)" = "1" ] || fail "default-built module object lacks hold:1"
"$STRADAC" main.strada main2.c > c2.log 2>&1 || fail "main (2): $(cat c2.log)"
[ "$(defines_hstore main2.c)" = "0" ] || fail "hold-built module object was not used"
"$STRADA" -o main2 main.strada > b2.log 2>&1 || fail "main build (2): $(cat b2.log)"
[ "$(./main2)" = "2=1" ] || fail "main output (2): $(./main2 2>&1)"
echo "PASS module object built the default way holds and is used"

# 3. explicit import_object: warning without holding, none with it
mkdir -p ex && cp Hm.strada ex/Hx.strada && sed -i 's/package Hm;/package Hx;/' ex/Hx.strada
sed -e 's/^use Hm;$/import_object "Hx.o";/' -e "s|use lib \"$WORK\";|use lib \"$WORK/ex\";|" -e 's/Hm::hstore/Hx::hstore/' main.strada > mainx.strada
( cd ex && "$STRADA" -M --no-hold-operands Hx.strada > ../m3.log 2>&1 ) || fail "Hx build: $(cat m3.log)"
"$STRADAC" mainx.strada mainx.c > c3.log 2>&1 && fail "a program with overloads linked an import_object built without holding"
grep -q "Hx.o was built without operand holding" c3.log || fail "no error for an import_object built without holding: $(cat c3.log)"
( cd ex && "$STRADA" -M Hx.strada > ../m3b.log 2>&1 ) || fail "Hx build (hold): $(cat m3b.log)"
"$STRADAC" mainx.strada mainx.c > c3b.log 2>&1 || fail "mainx (hold): $(cat c3b.log)"
grep -q "hold-operands" c3b.log && fail "warning for a hold-built import_object: $(cat c3b.log)"
echo "PASS import_object without holding is refused"

# 4. a module object with overloads makes its consumer hold
mkdir -p ov
cat > ov/Ov.strada <<'S'
package Ov;
func new($v) { my %h = ("v" => $v); return bless(\%h, "Ov"); }
func as_str($self) { return "O" . $self->{"v"}; }
use overload '""' => "as_str";
S
cat > mainov.strada <<S
use lib "$WORK/ov";
use Ov;
func main() int {
    my array @va = ("a" . "b", "c" . "d");
    my scalar \$o = Ov::new(1);
    say(\$va[0] . "-" . \$o . \$va[1]);
    return 0;
}
S
( cd ov && "$STRADA" -M Ov.strada > ../m4.log 2>&1 ) || fail "Ov build: $(cat m4.log)"
[ "$(meta_has ov/Ov.o ovl:1)" = "1" ] || fail "module with overloads lacks ovl:1"
[ "$(meta_has ov/Ov.o hold:1)" = "1" ] || fail "module with overloads lacks hold:1"
"$STRADAC" mainov.strada mainov.c > c4.log 2>&1 || fail "mainov: $(cat c4.log)"
grep -q 'Ov_new(StradaValue\* v) {' mainov.c && fail "Ov.o was not used"
grep -q 'strada_hold_il' mainov.c || fail "consumer of an object with overloads does not hold"
"$STRADA" -o mainov mainov.strada > b4.log 2>&1 || fail "mainov build: $(cat b4.log)"
[ "$(./mainov)" = "ab-O1cd" ] || fail "mainov output: $(./mainov 2>&1)"
echo "PASS an object with overloads makes its consumer hold"

# 4b. nested: a module that uses another module, both objects without holding
mkdir -p ne
cat > ne/Inner.strada <<'S'
package Inner;
func keep(scalar $ar, scalar $m) str { my hash %hh = (); $hh{"" . $m} = $ar->[0]; return "" . scalar(keys(%hh)); }
S
cat > ne/Outer.strada <<S
use lib "$WORK/ne";
use Inner;
package Outer;
func run(scalar \$ar, scalar \$m) str { return "o" . Inner::keep(\$ar, \$m); }
S
( cd ne && "$STRADA" -M --no-hold-operands Inner.strada > ../m4b.log 2>&1 && "$STRADA" -M --no-hold-operands Outer.strada >> ../m4b.log 2>&1 ) || fail "nested module build: $(cat m4b.log)"
sed -e "s|use lib \"$WORK\";|use lib \"$WORK/ne\";|" -e 's/^use Hm;$/use Outer;/' -e 's/Hm::hstore/Outer::run/' main.strada > mainne.strada
"$STRADAC" mainne.strada mainne.c > c4b.log 2>&1 || fail "mainne: $(cat c4b.log)"
grep -q 'Inner_keep(StradaValue\* ar, StradaValue\* m) {' mainne.c || fail "nested module object without holding was linked"
grep -q 'Outer_run(StradaValue\* ar, StradaValue\* m) {' mainne.c || fail "outer module object without holding was linked"
grep -q "note: compiled from source.* Outer" c4b.log || fail "no note about modules compiled from source: $(cat c4b.log)"
"$STRADA" -o mainne mainne.strada > b4b.log 2>&1 || fail "mainne build: $(cat b4b.log)"
[ "$(./mainne)" = "o1" ] || fail "mainne output: $(./mainne 2>&1)"
echo "PASS nested module objects without holding are compiled from source"

# 5. a unit without main() holds against a DESTROY it cannot see
"$STRADAC" -M Hm.strada hm_only.c > c5.log 2>&1 || fail "Hm -M: $(cat c5.log)"
grep -q 'strada_hold_il' hm_only.c || fail "module unit does not hold across an assignment inside an expression"
echo "PASS a module unit assumes a DESTROY exists"

# 6. --module-cache: modules of a program with overloads are warmed with holding
rm -f Hm.o
"$STRADA" --module-cache -o mainc main.strada > b6.log 2>&1 || fail "cache build: $(cat b6.log)"
[ "$(./mainc)" = "2=1" ] || fail "cache build output"
co=$(find "$WORK/cache" -name 'Hm.strada.o' | head -1)
[ -n "$co" ] || fail "no cached module object: $(cat b6.log)"
[ "$(meta_has "$co" hold:1)" = "1" ] || fail "cached module object built without holding ($co)"
"$STRADA" --module-cache -c -o mainc2 main.strada > b6b.log 2>&1 || fail "second cache build: $(cat b6b.log)"
[ "$(./mainc2)" = "2=1" ] || fail "second cache build output"
grep -q "precompiling" b6b.log && fail "module warmed again on the second build: $(cat b6b.log)"
echo "PASS --module-cache warms modules with holding"
echo "ALL PASS"
