#!/bin/bash
#
# Function attributes across files (2026-12-24). The single-file cases are
# in t/bugfix_tests/function_attribute*.strada. Checks:
#   - a handler inherited from a class in another module, with attributed
#     functions in a `use`d module and in the program: compiled, VM, VM
#     without JIT print the same;
#   - the same modules inside a --shared library loaded with import_lib;
#   - the same modules as module objects (-M): linked into a program in
#     either order and at -O2, inside a shared library loaded with
#     import_lib and with core::dl_open, in a static library, through
#     import_object, behind another module's object, compiled by tcc, and
#     made by the module cache. A module object leaves its attributes to
#     the runtime (strada_attr_defer), which applies them once everything
#     is loaded; objects without attributes carry no such code;
#   - an unknown attribute in a module object stops the program;
#   - a static library built over module objects keeps them in the link;
#   - pages that only `use` a framework module whose import function
#     makes them a subclass (options on the use line included): compiled,
#     VM, shared library, module objects in either order.
#
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
INTERP="$REPO_DIR/interpreter/strada-interp"
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
PASS=0
FAIL=0
ok()  { PASS=$((PASS + 1)); echo "ok   - $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL - $1"; }

mkdir -p "$WORK/lib/Web"
cat > "$WORK/lib/Web/Attrs.strada" <<'SRC'
package Web::Attrs;
our hash %flags = ();

func MODIFY_CODE_ATTRIBUTES(scalar $pack, str $name, scalar $ref, ...@attrs) array {
    my array @unknown = ();
    foreach my $a (@attrs) {
        if ($a eq "Index" || $a eq "Action" || $a =~ /^Path\(/) {
            $flags{$pack . "::" . $name} = $a;
        } else {
            push(@unknown, $a);
        }
    }
    return @unknown;
}

func report() str {
    my array @out = ();
    foreach my $k (sort(keys(%flags))) { push(@out, $k . "=" . $flags{$k}); }
    return join(" ", @out);
}
SRC
cat > "$WORK/lib/Web/Base.strada" <<'SRC'
package Web::Base;
use Web::Attrs;
extends Web::Attrs;
func helper(scalar $self) int { return 1; }
SRC
cat > "$WORK/lib/Shop.strada" <<'SRC'
package Shop;
use Web::Base;
extends Web::Base;
func home(scalar $self) str :Index { return "home"; }
func cart(scalar $self) str :Action { return "cart"; }
func item(scalar $self) str :Path('item/(\d+)') { return "item"; }
func internal(scalar $self) str { return "internal"; }
SRC
cat > "$WORK/main.strada" <<'SRC'
use lib "lib";
use Shop;
package Admin;
extends Shop;
func panel(scalar $self) str :Action { return "panel"; }
package main;
func main() int {
    say(Web::Attrs::report());
    return 0;
}
SRC
WANT='Admin::panel=Action Shop::cart=Action Shop::home=Index Shop::item=Path('"'"'item/(\d+)'"'"')'

cd "$WORK" || exit 2

got=$("$STRADA" --no-use-artifacts -o "$WORK/prog" main.strada 2>&1 && "$WORK/prog" 2>&1)
if [ "$got" = "$WANT" ]; then ok "compiled: inherited handler across modules"; else bad "compiled: got [$got]"; fi

if [ -x "$INTERP" ]; then
    got=$("$INTERP" main.strada 2>&1)
    if [ "$got" = "$WANT" ]; then ok "VM"; else bad "VM: got [$got]"; fi
    got=$("$INTERP" --no-jit main.strada 2>&1)
    if [ "$got" = "$WANT" ]; then ok "VM without JIT"; else bad "VM without JIT: got [$got]"; fi
fi

cat > "$WORK/ShopLib.strada" <<'SRC'
use lib "lib";
use Shop;
package ShopLib;
func report() str { return Web::Attrs::report(); }
SRC
cat > "$WORK/host.strada" <<'SRC'
use lib ".";
import_lib "ShopLib.so";
func main() int { say(ShopLib::report()); return 0; }
SRC
WANT_LIB='Shop::cart=Action Shop::home=Index Shop::item=Path('"'"'item/(\d+)'"'"')'
got=$("$STRADA" --no-use-artifacts --shared -o "$WORK/ShopLib.so" ShopLib.strada 2>&1 && "$STRADA" -o "$WORK/host" host.strada 2>&1 && "$WORK/host" 2>&1)
if [ "$got" = "$WANT_LIB" ]; then ok "shared library loaded with import_lib"; else bad "shared library: got [$got]"; fi

# ---- module objects ---------------------------------------------------
# Web::Attrs has `our hash %flags = ();`: its object sets that up in its
# own constructor, which may run after the object of the module that has
# the attributes. The attributes must still arrive.
build_objs() {   # $1: extra flags for the module builds
    /bin/rm -f "$WORK/lib/Shop.o" "$WORK/lib/Web/Attrs.o" "$WORK/lib/Web/Base.o"
    (cd "$WORK/lib/Web" && "$STRADA" $1 -L "$WORK/lib" -M Attrs.strada && "$STRADA" $1 -L "$WORK/lib" -M Base.strada) >"$WORK/objs.log" 2>&1 \
        && (cd "$WORK/lib" && "$STRADA" $1 -L "$WORK/lib" -M Shop.strada) >>"$WORK/objs.log" 2>&1
}

if build_objs "" && [ -e "$WORK/lib/Shop.o" ]; then ok "a module with attributes builds as a module object"; else bad "module objects: [$(cat "$WORK/objs.log")]"; fi

if strings "$WORK/lib/Shop.o" | grep -q '^attrd:1$' && ! strings "$WORK/lib/Web/Base.o" | grep -q 'attrd:1'; then
    ok "only the object with attributes says so in its metadata"
else
    bad "attrd:1 metadata line"
fi
if ! grep -q 'strada_attr' <(nm "$WORK/lib/Web/Base.o" "$WORK/lib/Web/Attrs.o" 2>/dev/null); then
    ok "objects without attributes have no attribute code"
else
    bad "an object without attributes refers to strada_attr_*"
fi

got=$("$STRADA" -o "$WORK/prog2" main.strada 2>&1 && "$WORK/prog2" 2>&1)
if [ "$got" = "$WANT" ]; then ok "program against module objects"; else bad "against objects: got [$got]"; fi

# the object with the attributes in front of the handler's object, and the
# other way round
got=$("$STRADA" -o "$WORK/prog3" main.strada lib/Shop.o lib/Web/Base.o lib/Web/Attrs.o 2>&1 && "$WORK/prog3" 2>&1)
if [ "$got" = "$WANT" ]; then ok "objects linked attributes-first"; else bad "attributes-first: got [$got]"; fi
got=$("$STRADA" -o "$WORK/prog4" main.strada lib/Web/Attrs.o lib/Web/Base.o lib/Shop.o 2>&1 && "$WORK/prog4" 2>&1)
if [ "$got" = "$WANT" ]; then ok "objects linked handler-first"; else bad "handler-first: got [$got]"; fi

got=$("$STRADA" -O2 -o "$WORK/prog5" main.strada 2>&1 && "$WORK/prog5" 2>&1)
if [ "$got" = "$WANT" ]; then ok "program against module objects at -O2"; else bad "-O2 against objects: got [$got]"; fi

# a shared library made of the objects, loaded with import_lib and with
# core::dl_open (the way a server loads handler libraries)
got=$("$STRADA" --shared -o "$WORK/ShopLib.so" ShopLib.strada 2>&1 && "$STRADA" -o "$WORK/host2" host.strada 2>&1 && "$WORK/host2" 2>&1)
if [ "$got" = "$WANT_LIB" ]; then ok "shared library made of objects, import_lib"; else bad "shared library of objects: got [$got]"; fi

cat > "$WORK/dlhost.strada" <<'SRC'
func main() int {
    my scalar $lib = core::dl_open("./ShopLib.so");
    if (!defined($lib)) { say("cannot load"); return 1; }
    my scalar $fn = core::dl_sym($lib, "ShopLib_report");
    say(core::dl_call_sv($fn, []));
    return 0;
}
SRC
got=$("$STRADA" -o "$WORK/dlhost" dlhost.strada 2>&1 && "$WORK/dlhost" 2>&1)
if [ "$got" = "$WANT_LIB" ]; then ok "shared library made of objects, core::dl_open"; else bad "dl_open: got [$got]"; fi

# a static library: built over the module objects, and built from source.
# Over objects, the archive bundles them as members and its own unit
# refers to one function of each (--archive-unit), or the linker would
# leave a module out that nothing names.
sed -e 's/ShopLib/ShopArch/g' "$WORK/ShopLib.strada" > "$WORK/ShopArch.strada"
cat > "$WORK/arch.strada" <<'SRC'
use lib ".";
import_archive "ShopArch.a";
func main() int { say(ShopArch::report()); return 0; }
SRC
got=$("$STRADA" --static-lib ShopArch.strada -o "$WORK/ShopArch.a" >"$WORK/arch.log" 2>&1 && "$STRADA" -o "$WORK/arch" arch.strada >>"$WORK/arch.log" 2>&1 && "$WORK/arch" 2>&1)
if [ "$got" = "$WANT_LIB" ]; then ok "static library over module objects (import_archive)"; else bad "import_archive over objects: got [$got] [$(tail -5 "$WORK/arch.log")]"; fi
got=$("$STRADA" -O2 --static-lib ShopArch.strada -o "$WORK/ShopArch.a" >"$WORK/arch.log" 2>&1 && "$STRADA" -O2 -o "$WORK/arch" arch.strada >>"$WORK/arch.log" 2>&1 && "$WORK/arch" 2>&1)
if [ "$got" = "$WANT_LIB" ]; then ok "static library over module objects at -O2"; else bad "import_archive over objects -O2: got [$got] [$(tail -5 "$WORK/arch.log")]"; fi
got=$("$STRADA" --no-use-artifacts --static-lib ShopArch.strada -o "$WORK/ShopArch.a" >"$WORK/arch.log" 2>&1 && "$STRADA" -o "$WORK/arch2" arch.strada >>"$WORK/arch.log" 2>&1 && "$WORK/arch2" 2>&1)
if [ "$got" = "$WANT_LIB" ]; then ok "static library from source (import_archive)"; else bad "import_archive from source: got [$got] [$(tail -5 "$WORK/arch.log")]"; fi

cat > "$WORK/impo.strada" <<'SRC'
use lib "lib";
import_object "Shop.o";
func main() int { say(Web::Attrs::report()); return 0; }
SRC
got=$("$STRADA" -o "$WORK/impo" impo.strada 2>&1 && "$WORK/impo" 2>&1)
if [ "$got" = "$WANT_LIB" ]; then ok "import_object"; else bad "import_object: got [$got]"; fi

# an attribute nobody knows, in a module object: the program stops before
# main, as it does when built from source
cat > "$WORK/lib/Bad.strada" <<'SRC'
package Bad;
use Web::Base;
extends Web::Base;
func oops(scalar $self) :Acton { return 1; }
SRC
cat > "$WORK/bad.strada" <<'SRC'
use lib "lib";
use Bad;
func main() int { say("ran"); return 0; }
SRC
(cd "$WORK/lib" && "$STRADA" -L "$WORK/lib" -M Bad.strada) >"$WORK/bad.log" 2>&1
out=$("$STRADA" -o "$WORK/badprog" bad.strada 2>&1 && "$WORK/badprog" 2>&1)
rc=$?
if [ $rc -ne 0 ] && echo "$out" | grep -q "Invalid CODE attribute: Acton (Bad::oops" && ! echo "$out" | grep -q '^ran$'; then
    ok "unknown attribute in a module object stops the program"
else
    bad "unknown attribute in an object: rc=$rc [$out] [$(cat "$WORK/bad.log")]"
fi
/bin/rm -f "$WORK/lib/Bad.o" "$WORK/lib/Bad.strada"

# a module that only uses the attributed module, built through that
# module's interface (no object yet)
/bin/rm -f "$WORK/lib/Shop.o"
cat > "$WORK/lib/Front.strada" <<'SRC'
package Front;
use Shop;
func count() int { return 4; }
SRC
if (cd "$WORK/lib" && "$STRADA" -L "$WORK/lib" -M Front.strada >"$WORK/front.log" 2>&1 && "$STRADA" -L "$WORK/lib" -M Shop.strada >>"$WORK/front.log" 2>&1); then
    cat > "$WORK/front.strada" <<'SRC'
use lib "lib";
use Front;
func main() int { say(Front::count() . " " . Web::Attrs::report()); return 0; }
SRC
    got=$("$STRADA" -o "$WORK/frontprog" front.strada 2>&1 && "$WORK/frontprog" 2>&1)
    if [ "$got" = "4 $WANT_LIB" ]; then ok "reached through another module's object"; else bad "through another object: got [$got]"; fi
else
    bad "Front.o: [$(cat "$WORK/front.log")]"
fi
/bin/rm -f "$WORK/lib/Front.o" "$WORK/lib/Front.strada"

# module objects compiled by tcc
if command -v tcc >/dev/null 2>&1; then
    if build_objs "--tcc"; then
        got=$("$STRADA" -o "$WORK/prog6" main.strada >/dev/null 2>&1 && "$WORK/prog6" 2>&1)
        if [ "$got" = "$WANT" ]; then ok "module objects compiled by tcc"; else bad "tcc objects: got [$got]"; fi
    else
        bad "tcc module objects: [$(cat "$WORK/objs.log")]"
    fi
fi
/bin/rm -f "$WORK/lib/Shop.o" "$WORK/lib/Web/Attrs.o" "$WORK/lib/Web/Base.o"

# the module cache: objects made by the cache warmer
MC="$WORK/mcache"
got=$(STRADA_MODULE_CACHE_DIR="$MC" "$STRADA" --module-cache -o "$WORK/mc1" main.strada >/dev/null 2>&1; STRADA_MODULE_CACHE_DIR="$MC" "$STRADA" --module-cache -o "$WORK/mc2" main.strada >/dev/null 2>&1 && "$WORK/mc2" 2>&1)
if [ "$got" = "$WANT" ] && ls "$MC" 2>/dev/null | grep -q .; then ok "module cache"; else bad "module cache: got [$got]"; fi

# ---- the handler arrives through `use` alone ------------------------------
# A framework module whose import function makes the package that uses it
# a subclass: pages only say `use Fw;`. import is called for every page,
# with the page's package, before the page's attributes are applied.
IMP="$WORK/imp"
mkdir -p "$IMP/lib/Fw"
cp "$WORK/lib/Web/Attrs.strada" "$IMP/lib/Fw/Attrs.strada"
sed -i 's/Web::Attrs/Fw::Attrs/g' "$IMP/lib/Fw/Attrs.strada"
cat > "$IMP/lib/Fw.strada" <<'SRC'
package Fw;
use Fw::Attrs;
our hash %opts;
func import(str $pkg, hash %params) void {
    inherit($pkg, "Fw::Attrs");
    foreach my $k (sort(keys(%params))) { $opts{$pkg . "." . $k} = $params{$k}; }
}
func options() str {
    my array @out = ();
    foreach my $k (sort(keys(%opts))) { push(@out, $k . "=" . (ref($opts{$k}) eq "HASH" ? join("+", sort(keys(%{$opts{$k}}))) : $opts{$k})); }
    return join(" ", @out);
}
SRC
cat > "$IMP/lib/Page.strada" <<'SRC'
package Page;
use Fw;
func home(scalar $self) :Index { return "home"; }
func save(scalar $self) :Action { return "save"; }
SRC
cat > "$IMP/lib/Page2.strada" <<'SRC'
package Page2;
use Fw (redirect => 1, mapping => { a => "X", b => "Y" });
func list(scalar $self) :Action { return "list"; }
SRC
cat > "$IMP/main.strada" <<'SRC'
use lib "lib";
use Page;
use Page2;
func main() int { say(Fw::Attrs::report() . " | " . Fw::options()); return 0; }
SRC
WANT_IMP='Page2::list=Action Page::home=Index Page::save=Action | Page2.mapping=a+b Page2.redirect=1'
cd "$IMP" || exit 2
got=$("$STRADA" --no-use-artifacts -o "$IMP/prog" main.strada 2>&1 && "$IMP/prog" 2>&1)
if [ "$got" = "$WANT_IMP" ]; then ok "use alone: compiled"; else bad "use alone compiled: got [$got]"; fi
if [ -x "$INTERP" ]; then
    got=$("$INTERP" main.strada 2>&1)
    if [ "$got" = "$WANT_IMP" ]; then ok "use alone: VM"; else bad "use alone VM: got [$got]"; fi
    got=$("$INTERP" --no-jit main.strada 2>&1)
    if [ "$got" = "$WANT_IMP" ]; then ok "use alone: VM without JIT"; else bad "use alone VM without JIT: got [$got]"; fi
fi
cat > "$IMP/App.strada" <<'SRC'
use lib "lib";
use Page;
use Page2;
package App;
func report() str { return Fw::Attrs::report() . " | " . Fw::options(); }
SRC
cat > "$IMP/host.strada" <<'SRC'
use lib ".";
import_lib "App.so";
func main() int { say(App::report()); return 0; }
SRC
got=$("$STRADA" --no-use-artifacts --shared -o "$IMP/App.so" App.strada >/dev/null 2>&1 && "$STRADA" -o "$IMP/host" host.strada >/dev/null 2>&1 && "$IMP/host" 2>&1)
if [ "$got" = "$WANT_IMP" ]; then ok "use alone: shared library from source"; else bad "use alone shared library: got [$got]"; fi
if (cd "$IMP/lib/Fw" && "$STRADA" -L "$IMP/lib" -M Attrs.strada) >"$IMP/objs.log" 2>&1 \
   && (cd "$IMP/lib" && "$STRADA" -L "$IMP/lib" -M Fw.strada && "$STRADA" -L "$IMP/lib" -M Page.strada && "$STRADA" -L "$IMP/lib" -M Page2.strada) >>"$IMP/objs.log" 2>&1; then
    got=$("$STRADA" -o "$IMP/prog2" main.strada >/dev/null 2>&1 && "$IMP/prog2" 2>&1)
    if [ "$got" = "$WANT_IMP" ]; then ok "use alone: module objects"; else bad "use alone module objects: got [$got]"; fi
    got=$("$STRADA" -o "$IMP/prog3" main.strada lib/Page2.o lib/Page.o lib/Fw.o lib/Fw/Attrs.o >/dev/null 2>&1 && "$IMP/prog3" 2>&1)
    if [ "$got" = "$WANT_IMP" ]; then ok "use alone: module objects, pages linked first"; else bad "use alone pages first: got [$got]"; fi
    got=$("$STRADA" --shared -o "$IMP/App.so" App.strada >/dev/null 2>&1 && "$STRADA" -o "$IMP/host2" host.strada >/dev/null 2>&1 && "$IMP/host2" 2>&1)
    if [ "$got" = "$WANT_IMP" ]; then ok "use alone: shared library over module objects"; else bad "use alone shared over objects: got [$got]"; fi
else
    bad "use alone: module objects do not build [$(cat "$IMP/objs.log")]"
fi

echo
echo "$PASS passed, $FAIL failed"
[ $FAIL -eq 0 ]
