#!/bin/bash
#
# Regression test: `strada --tcc --shared` libraries must initialize at
# dlopen. tcc SILENTLY DROPS __attribute__((constructor)), so without the
# wrapper's $CC-compiled constructor shim the .so's __strada_init_globals
# (our-globals, OOP registration, BEGIN blocks) never runs — globals read
# as undef and method dispatch fails at runtime, even though the build
# succeeds. (Found via sysync-web misbehaving under --tcc.)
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
if ! command -v tcc >/dev/null 2>&1; then
    echo "SKIP: tcc not installed"
    exit 0
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

cat > "$WORK/TLib.strada" <<'EOF'
package TLib;

our int $counter = 41;

func bump() int {
    $counter = $counter + 1;
    return $counter;
}

func make_greeter(str $name) scalar {
    my hash %obj = ();
    $obj{"name"} = $name;
    return bless(\%obj, "TLib");
}

func greet(scalar $self) str {
    return "hello " . $self->{"name"};
}
EOF

cat > "$WORK/host.strada" <<EOF
use lib "$WORK";
import_lib "TLib.so";

func main() int {
    # bump() reads the our-global set by __strada_init_globals: without
    # the dlopen constructor it sees undef (0) and returns 1, not 42.
    my int \$v = TLib::bump();
    if (\$v != 42) { say("FAIL global: " . \$v); return 1; }
    # Method dispatch needs the constructor's OOP registration.
    my scalar \$g = TLib::make_greeter("web");
    my str \$s = \$g->greet();
    if (\$s ne "hello web") { say("FAIL method: " . \$s); return 1; }
    say("OK");
    return 0;
}
EOF

cd "$WORK"
if ! "$STRADA" --tcc --shared TLib.strada -o TLib.so > "$WORK/lib.log" 2>&1; then
    echo "FAIL: --tcc --shared library build failed"; cat "$WORK/lib.log"; exit 1
fi
if ! "$STRADA" -o host host.strada > "$WORK/host.log" 2>&1; then
    echo "FAIL: host build failed"; cat "$WORK/host.log"; exit 1
fi
out="$(./host)"
if [ "$out" != "OK" ]; then
    echo "FAIL: tcc-shared library not initialized at dlopen (got: $out)"
    exit 1
fi
echo "PASS --tcc --shared constructor shim (globals + OOP init at dlopen)"

# strada_runtime.h must compile under tcc with HAVE_PCRE2 (PCRE2_SIZE is a
# pcre2.h macro, and that header is not included in tcc mode), with and
# without a caller-supplied -DPCRE2_SIZE.
printf '#include "strada_runtime.h"\nint x;\n' > "$WORK/hdr.c"
for extra in "" "-DPCRE2_SIZE=size_t"; do
    if ! tcc -w -c "$WORK/hdr.c" -o "$WORK/hdr.o" -I"$REPO_DIR/runtime" -DSTRADA_NO_TLS -DHAVE_PCRE2 $extra > "$WORK/hdr.log" 2>&1; then
        echo "FAIL: strada_runtime.h does not compile under tcc with -DHAVE_PCRE2 $extra"; cat "$WORK/hdr.log"; exit 1
    fi
done
echo "PASS strada_runtime.h under tcc with HAVE_PCRE2"

# Exact arithmetic inside a comparison (`$x + 1 == $y`, StradaXN in the
# header) uses overflow builtins that tcc does not have: the header has a
# builtin-free form for tcc. Such a program used to be impossible to build
# with tcc ("implicit declaration of function '__builtin_add_overflow'").
cat > "$WORK/xn.strada" <<'XEOF'
func u($v) { return $v; }
func main() int {
    my scalar $x = u(9223372036854775806);
    my scalar $y = u(9223372036854775807);
    my scalar $out = (($x + 1 == $y) ? "eq" : "ne") . " " . (($x + 2 > $y) ? "gt" : "le") . " "
        . ((u(3) * u(4) - 2 == u(10)) ? "eq" : "ne") . " " . ((u(2.5) + u(1) < u(4)) ? "lt" : "ge");
    say($out);
    return 0;
}
XEOF
if ! "$REPO_DIR/stradac" "$WORK/xn.strada" "$WORK/xn.c" > "$WORK/xn.log" 2>&1; then
    echo "FAIL: xn.strada does not compile"; cat "$WORK/xn.log"; exit 1
fi
sed 's/^#include "strada_runtime\.h"/#include "strada_runtime_tcc.h"/' "$WORK/xn.c" > "$WORK/xn_tcc.c"
if ! tcc -c "$WORK/xn_tcc.c" -I"$REPO_DIR/runtime" -o "$WORK/xn_tcc.o" 2> "$WORK/xn_tcc.log" || grep -q 'implicit declaration' "$WORK/xn_tcc.log"; then
    echo "FAIL: exact-arithmetic comparison does not build with tcc"; head -5 "$WORK/xn_tcc.log"; exit 1
fi
if ! "$STRADA" --tcc -o "$WORK/xn_bin" "$WORK/xn.strada" > "$WORK/xn_bin.log" 2>&1; then
    echo "FAIL: strada --tcc xn.strada"; cat "$WORK/xn_bin.log"; exit 1
fi
xn_out="$("$WORK/xn_bin")"
if [ "$xn_out" != "eq gt eq lt" ]; then
    echo "FAIL: exact arithmetic under tcc gave: $xn_out"; exit 1
fi
echo "PASS exact arithmetic comparisons build and run under tcc"

# --- `strada --tcc -M`: a module object compiled by tcc carries what gcc's
# does: the .strada_meta section a consumer reads, weak optional symbols,
# and the constructor that registers its classes. glibc's headers define
# __attribute__ away for tcc; the driver switches it back on for these.
MD="$WORK/tccmod"
mkdir -p "$MD"
cat > "$MD/Shape.strada" <<'XEOF'
package Shape;
our int $made = 0;
has ro str $name = "sq";
has rw int $side = 3;
func area(scalar $self) int { return $self->side() * $self->side(); }
func describe(scalar $self) str {
    my int $i = 0;
    my str $out = "";
    while ($i < 2) { $i = $i + 1; $out = $out . $self->name(); }
    return $out . " " . $self->area();
}
package Shape::Big;
extends Shape;
func area(scalar $self) int { return 100; }
XEOF
cat > "$MD/Uses.strada" <<'XEOF'
use lib ".";
use Shape;
package Uses;
func run() str {
    my scalar $s = Shape::new("side", 4);
    my scalar $b = Shape::Big::new();
    return $s->describe() . "; " . $b->describe();
}
XEOF
printf 'use lib ".";\nuse Uses;\nfunc main() int { say(Uses::run()); return 0; }\n' > "$MD/main.strada"
(
    cd "$MD" || exit 1
    export STRADA_MODULE_CACHE_DIR="$WORK/tccmod_cache"
    "$STRADA" --tcc -O0 -M Shape.strada > m1.log 2>&1 || { echo "FAIL: strada --tcc -M Shape.strada"; cat m1.log; exit 1; }
    "$STRADA" --tcc -O0 -M Uses.strada > m2.log 2>&1 || { echo "FAIL: strada --tcc -M Uses.strada"; cat m2.log; exit 1; }
    if grep -q 'compiling it with the C compiler' m1.log m2.log; then echo "FAIL: --tcc -M fell back to the C compiler"; cat m1.log m2.log; exit 1; fi
    if command -v objcopy >/dev/null 2>&1; then
        objcopy -O binary --only-section=.strada_meta Shape.o meta.bin 2>/dev/null
        grep -q 'func:Shape_area' meta.bin 2>/dev/null || { echo "FAIL: tcc module object has no .strada_meta interface"; exit 1; }
    fi
    if command -v nm >/dev/null 2>&1; then
        nm Shape.o | grep -q ' W __strada_export_info' || { echo "FAIL: __strada_export_info is not weak in the tcc module object"; nm Shape.o | grep export_info; exit 1; }
    fi
    "$STRADA" -O0 main.strada -o m > p.log 2>&1 || { echo "FAIL: program linking tcc module objects"; cat p.log; exit 1; }
    out="$(./m)"
    [ "$out" = "sqsq 16; sqsq 100" ] || { echo "FAIL: program with tcc module objects printed: $out"; exit 1; }
) || exit 1
echo "PASS strada --tcc -M: module objects compiled by tcc link and run"

# a module tcc warns about (an undeclared C function) is compiled by the C compiler
cat > "$MD/Cb.strada" <<'XEOF'
package Cb;
func fmt(int $n) str {
    my str $r = "";
    __C__ {
        char buf[32];
        snprintf(buf, sizeof buf, "<%d>", (int)strada_to_int(n));
        strada_decref(r);
        r = strada_new_str(buf);
    }
    return $r;
}
XEOF
printf 'use lib ".";\nuse Cb;\nfunc main() int { say(Cb::fmt(7)); return 0; }\n' > "$MD/mainc.strada"
(
    cd "$MD" || exit 1
    export STRADA_MODULE_CACHE_DIR="$WORK/tccmod_cache"
    "$STRADA" --tcc -O0 -M Cb.strada > c1.log 2>&1 || { echo "FAIL: strada --tcc -M Cb.strada"; cat c1.log; exit 1; }
    grep -q 'compiling it with the C compiler' c1.log || { echo "FAIL: no fallback for a module tcc warns about"; cat c1.log; exit 1; }
    "$STRADA" -O0 mainc.strada -o mc > pc.log 2>&1 || { echo "FAIL: program linking the fallback object"; cat pc.log; exit 1; }
    [ "$(./mc)" = "<7>" ] || { echo "FAIL: fallback object printed: $(./mc)"; exit 1; }
) || exit 1
echo "PASS strada --tcc -M falls back to the C compiler when tcc warns"

# the --tcc link steps use the runtime's native code: without -fno-lto the
# linker compiled the runtime's LTO bitcode again on every build
mkdir -p "$MD/ccw"
cat > "$MD/ccw/cclog" <<'XEOF'
#!/bin/sh
echo "$*" >> "$CCLOG_FILE"
exec cc "$@"
XEOF
chmod +x "$MD/ccw/cclog"
printf 'package Lt; func f() int { return 5; }\n' > "$MD/Lt.strada"
printf 'func main() int { say("lt"); return 0; }\n' > "$MD/ltmain.strada"
(
    cd "$MD" || exit 1
    export CCLOG_FILE="$MD/ccw/log" CC="$MD/ccw/cclog"
    for what in "ltmain.strada -o ltm" "--shared Lt.strada -o Lt.so"; do
        : > "$CCLOG_FILE"
        # shellcheck disable=SC2086
        "$STRADA" --tcc $what > lt.log 2>&1 || { echo "FAIL: strada --tcc $what"; cat lt.log; exit 1; }
        out="${what##* }"
        link="$(grep -- "-o [^ ]*$out" "$CCLOG_FILE" | grep -v -- ' -c ' | tail -1)"
        [ -n "$link" ] || { echo "FAIL: no link command logged for --tcc $what"; cat "$CCLOG_FILE"; exit 1; }
        case " $link " in *" -fno-lto "*) ;; *) echo "FAIL: --tcc link without -fno-lto: $link"; exit 1;; esac
    done
    [ "$(./ltm)" = "lt" ] || { echo "FAIL: --tcc program printed: $(./ltm)"; exit 1; }
) || exit 1
echo "PASS strada --tcc links the runtime's native code"
