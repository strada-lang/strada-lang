#!/bin/bash
#
# Regression test: devirtualization of method calls on classes that come
# from statically linked units: import_object (.o), import_archive (.a)
# and `use Mod;` resolved to a prebuilt Mod.o.
#
# A call on a receiver whose class is known from its constructor is a
# direct C call when the unit's metadata carries modifier info and the
# method has no before/after/around hook, in the unit or in the host.
#
# Scenarios:
#   1. .o: results; plain methods are direct calls; a method hooked in
#      the unit, a method hooked by the host, a variadic method and a
#      call that leaves a defaulted parameter out stay dispatched;
#      an inherited method resolves to the parent's function and an
#      override to the child's.
#   2. The .o rebuilt with a hook on a method, host rebuilt: the hook
#      fires (the method is no longer a direct call).
#   3. .a: same program, same results, direct calls.
#   The host also reopens the imported class (a hook and a method of
#   its own): both must be registered. They were silently dropped: the
#   host's and the object's init function for the package had one name
#   and the object's won at link time.
#   4. `use Mod;` with a prebuilt Mod.o gives the same output as the
#      build from source, with direct accessor and method calls.
#   5. A module built on its own that calls into another prebuilt
#      module stays dispatched: a hook the program adds still fires.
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
cd "$WORK"

fail() { echo "FAIL: $*" >&2; exit 1; }
dispatched() { grep -Eq "strada_method_call[a-z0-9_]*\\([^)]*\"$2\"" "$1"; }

write_unit() {   # $1 = extra text placed before bump()
cat > DvObj.strada <<UNIT
package DvCounter;

our int \$hooks = 0;

func new(int \$start) scalar {
    my hash %self = ();
    \$self{"n"} = \$start;
    return bless(\\%self, "DvCounter");
}
$1
func bump(scalar \$self) int {
    \$self->{"n"} = \$self->{"n"} + 1;
    return \$self->{"n"};
}

func value(scalar \$self) int {
    return \$self->{"n"};
}

func add(scalar \$self, int \$k, int \$times = 1) int {
    \$self->{"n"} = \$self->{"n"} + \$k * \$times;
    return \$self->{"n"};
}

before "logged_add" func(scalar \$self) void {
    \$hooks = \$hooks + 1;
}

func logged_add(scalar \$self, int \$k) int {
    \$self->{"n"} = \$self->{"n"} + \$k;
    return \$self->{"n"};
}

func host_hooked(scalar \$self) int {
    return 7;
}

func total(scalar \$self, int ...@n) int {
    my int \$s = 0;
    foreach my \$v (@n) { \$s += \$v; }
    return \$s;
}

func names(scalar \$self) array {
    return ("a", "b");
}

func hook_count() int {
    return \$hooks;
}

package DvKid;
extends DvCounter;

func new(int \$start) scalar {
    my hash %self = ();
    \$self{"n"} = \$start;
    return bless(\\%self, "DvKid");
}

func value(scalar \$self) int {
    return \$self->{"n"} * 100;
}
UNIT
}

write_host() {   # $1 = import line
cat > host.strada <<HOST
use lib ".";
$1

package DvCounter;
before "host_hooked" func(scalar \$self) void {
    say("host hook");
}
func host_extra(scalar \$self) str {
    return "extra " . \$self->{"n"};
}

package main;

func main() int {
    my scalar \$c = DvCounter::new(10);
    \$c->bump();
    \$c->bump();
    say("n=" . \$c->value());
    say("add=" . \$c->add(3));
    say("add2=" . \$c->add(1, 2));
    say("logged=" . \$c->logged_add(5));
    say("hooks=" . DvCounter::hook_count());
    say("hh=" . \$c->host_hooked());
    say("total=" . \$c->total(1, 2, 3));
    my array @n = \$c->names();
    say("names=" . join(",", @n));
    say(\$c->host_extra());
    my scalar \$k = DvKid::new(2);
    say("kid=" . \$k->bump() . "/" . \$k->value());
    return 0;
}
HOST
}

check_out() {   # $1 = label, $2 = output, $3 = expected hooks
    local want="n=12
add=15
add2=17
logged=22
hooks=$3
host hook
hh=7
total=6
names=a,b
extra 22
kid=3/300"
    [ "$2" = "$want" ] || fail "$1: output differs:
$2"
}

check_shape() {  # $1 = label, $2 = C file
    dispatched "$2" bump        && fail "$1: bump was not devirtualized"
    dispatched "$2" value       && fail "$1: value was not devirtualized"
    dispatched "$2" names       && fail "$1: names was not devirtualized"
    grep -q 'DvCounter_bump(k)' "$2" || fail "$1: inherited bump is not a direct call to the parent's function"
    grep -q 'DvKid_value(k)' "$2"    || fail "$1: overridden value is not a direct call to the child's function"
    grep -q 'DvCounter_add(c, .*STRADA_MAKE_TAGGED_INT(2)' "$2" || fail "$1: add with every argument is not a direct call"
    dispatched "$2" logged_add  || fail "$1: logged_add (hooked in the unit) was devirtualized"
    dispatched "$2" host_hooked || fail "$1: host_hooked (hooked by the host) was devirtualized"
    dispatched "$2" total       || fail "$1: total (variadic) was devirtualized"
    dispatched "$2" add         || fail "$1: add without its defaulted argument was devirtualized"
    return 0
}

# ---------- 1. import_object ----------
write_unit ""
"$STRADA" --object DvObj.strada -o DvObj.o || fail "object build"
write_host 'import_object "DvObj.o";'
"$STRADA" -c host.strada -o host || fail "host build (.o)"
OUT="$(./host)" || fail "host run (.o) crashed"
check_out ".o" "$OUT" 1
check_shape ".o" host.c

# ---------- 2. the object rebuilt with a hook, host rebuilt ----------
write_unit 'before "bump" func(scalar $self) void { $hooks = $hooks + 1; }'
"$STRADA" --object DvObj.strada -o DvObj.o || fail "object rebuild"
"$STRADA" -c host.strada -o host || fail "host rebuild"
OUT="$(./host)" || fail "host run (rebuilt .o) crashed"
# two bumps on $c, one on the kid, one logged_add
check_out "rebuilt .o" "$OUT" 3
dispatched host.c bump || fail "rebuilt .o: bump is hooked now and must be dispatched"

# ---------- 3. import_archive ----------
rm -f DvObj.o
write_unit ""
"$STRADA" --static-lib DvObj.strada -o DvObj.a || fail "archive build"
write_host 'import_archive "DvObj.a";'
"$STRADA" -c host.strada -o hosta || fail "host build (.a)"
OUT="$(./hosta)" || fail "host run (.a) crashed"
check_out ".a" "$OUT" 1
check_shape ".a" hosta.c

# ---------- 4. `use Mod;` with a prebuilt Mod.o ----------
cat > Shape.strada <<'MOD'
package Shape;
has ro str $name (required);
has rw num $w = 1.5;
func area(scalar $self) num { return $self->w() * 2; }
func tag(scalar $self, str $pre, array @rest) str { return $pre . $self->name() . ":" . join("|", @rest); }
func opts(scalar $self, hash %o) int { return scalar(keys(%o)); }
func describe(scalar $self) str { return $self->name() . "/" . $self->area(); }
func parts(scalar $self) array { return ($self->name(), "p2", "p3"); }
func pair(scalar $self) scalar { return ($self->name(), "last"); }
func ctx(scalar $self) dynamic { if (core::wantarray()) { return ("l1", "l2"); } return "one"; }
func note(scalar $self) void { $self->set_w($self->w() + 1); }
func href(scalar $self) scalar { return { "k" => $self->name() }; }
func maybe(scalar $self, int $n) scalar { if ($n > 0) { return [1, 2]; } return; }
MOD
cat > shost.strada <<'SHOST'
use lib ".";
use Shape;
func main() int {
    my scalar $s = Shape::new(name => "sq");
    say($s->area());
    $s->set_w(4);
    say($s->area());
    say($s->w());
    say($s->name());
    say($s->tag("<", "a", "b"));
    my array @l = ("x", "y", "z");
    say($s->tag("<", @l));
    say($s->opts(a => 1, b => 2));
    say($s->describe());
    my str $m = "area";
    say($s->$m());
    my array @p = $s->parts();
    my int $pn = $s->parts();
    say(join(",", @p) . " " . $pn . " " . scalar($s->parts()));
    my $last = $s->pair();
    my ($first) = $s->pair();
    say($last . " " . $first . " " . join("+", 0, $s->pair(), 9));
    my $one = $s->ctx();
    my array @two = $s->ctx();
    say($one . " " . join(",", @two) . " " . join(",", "x", $s->ctx()));
    $s->note();
    say($s->w());
    my %hc = %{$s->href()};
    say($hc{"k"} . " " . $s->href()->{"k"});
    my array @e = ($s->maybe(0), $s->maybe(1));
    say(scalar(@e) . " " . (defined($s->maybe(0)) ? "def" : "undef"));
    foreach my $x ($s->parts()) { print($x . ";"); }
    say("");
    return 0;
}
SHOST
rm -f Shape.o
"$STRADA" shost.strada -o shost_src || fail "use build from source"
./shost_src > src.out || fail "use run (source) crashed"
"$STRADA" -M Shape.strada || fail "module object build"
[ -f Shape.o ] || fail "Shape.o was not written"
"$STRADA" -c shost.strada -o shost_obj || fail "use build against Shape.o"
grep -q 'extern .*Shape_area' shost_obj.c || fail "the host did not use the prebuilt Shape.o"
./shost_obj > obj.out || fail "use run (object) crashed"
cmp -s src.out obj.out || fail "use: object build prints
$(cat obj.out)
source build prints
$(cat src.out)"
for m in area describe name w; do
    grep -q "Shape_$m(s)" shost_obj.c || fail "use: $m is not a direct call"
done
dispatched shost_obj.c tag  || fail "use: tag (slurpy parameter) was devirtualized"
dispatched shost_obj.c opts || fail "use: opts (slurpy parameter) was devirtualized"

# ---------- 5. a module that calls into another prebuilt module ----------
# A module built on its own cannot see a hook the program adds, so its
# calls stay dispatched: the output must match the build from source.
cat > MB.strada <<'MB'
package MB;
func new() scalar { my hash %self = (); $self{"n"} = 0; return bless(\%self, "MB"); }
func m(scalar $self) int { $self->{"n"} = $self->{"n"} + 1; return $self->{"n"}; }
MB
cat > MA.strada <<'MA'
package MA;
use MB;
func run() int { my scalar $b = MB::new(); $b->m(); return $b->m(); }
MA
cat > mhost.strada <<'MHOST'
use lib ".";
use MA;
use MB;
package MB;
before "m" func(scalar $self) void { say("hook m"); }
package main;
func main() int {
    say(MA::run());
    my scalar $b = MB::new();
    say($b->m());
    return 0;
}
MHOST
rm -f MA.o MB.o
"$STRADA" mhost.strada -o mhost_src || fail "module pair: build from source"
./mhost_src > msrc.out || fail "module pair: run (source) crashed"
"$STRADA" -M MB.strada || fail "module pair: MB.o"
"$STRADA" -M MA.strada || fail "module pair: MA.o"
"$STRADA" mhost.strada -o mhost_obj || fail "module pair: build against objects"
./mhost_obj > mobj.out || fail "module pair: run (objects) crashed"
cmp -s msrc.out mobj.out || fail "module pair: object build prints
$(cat mobj.out)
source build prints
$(cat msrc.out)"
[ "$(grep -c '^hook m$' mobj.out)" = "3" ] || fail "module pair: the program's hook must fire for all three calls:
$(cat mobj.out)"

echo "PASS: devirtualization for import_object, import_archive and use with a prebuilt object"
exit 0
