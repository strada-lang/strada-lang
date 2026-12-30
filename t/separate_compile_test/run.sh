#!/bin/bash
#
# Tests for separate compilation: -M flag, --object/--object-full, and
# `use Foo;` auto-detection of pre-compiled .o/.so artifacts.
#
# Usage: ./run.sh [-v]
#
# Exits non-zero on any failure. Each test prints PASS/FAIL.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
STRADAC="$REPO_DIR/stradac"

# This whole suite exercises `use Foo;` auto-detecting a precompiled sibling
# .o/.so, which is now opt-in (--use-artifacts / STRADA_USE_ARTIFACTS) since it
# runs the artifact's code at compile time. Opt in for the test.
export STRADA_USE_ARTIFACTS=1

if [ ! -x "$STRADA" ] || [ ! -x "$STRADAC" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi

VERBOSE=0
if [ "${1:-}" = "-v" ]; then VERBOSE=1; fi

PASS=0
FAIL=0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# Pretty colours when on a tty
if [ -t 1 ]; then RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'; else RED=''; GREEN=''; NC=''; fi

pass() { PASS=$((PASS + 1)); printf "${GREEN}PASS${NC} %s\n" "$1"; }
fail() { FAIL=$((FAIL + 1)); printf "${RED}FAIL${NC} %s\n  %s\n" "$1" "${2:-}"; }

# --- Test fixtures ---------------------------------------------------------
mkdir -p "$WORK/proj"
cat > "$WORK/proj/Util.strada" <<'EOF'
package Util;
func doubled(int $x) int { return $x * 2; }
func tripled(int $x) int { return $x * 3; }
EOF

cat > "$WORK/proj/Big.strada" <<'EOF'
use lib ".";
use Util;
package Big;
func compute(int $x) int { return Util::doubled($x) + Util::tripled($x); }
EOF

cat > "$WORK/proj/app.strada" <<'EOF'
use lib ".";
use Big;
use Util;
func main() int {
    my int $r = Big::compute(5);
    if ($r != 25) { say("got " . $r); return 1; }
    say("OK");
    return 0;
}
EOF

cd "$WORK/proj"

# --- Test 1: -M FILE produces a sibling .o --------------------------------
rm -f Util.o
if "$STRADA" -M Util.strada >"$WORK/t1.log" 2>&1 && [ -f Util.o ]; then
    pass "-M FILE produces sibling .o"
else
    fail "-M FILE produces sibling .o" "$(cat "$WORK/t1.log")"
fi

# --- Test 2: -M produces module-only contents (no deps inlined) -----------
rm -f Big.o
if "$STRADA" -M Big.strada >"$WORK/t2.log" 2>&1 && [ -f Big.o ]; then
    # Big depends on Util but Util.o is fresh, so use auto-detects it.
    # Big.o should NOT contain a Util_doubled body (only references).
    if nm Big.o 2>/dev/null | grep -qE '^[0-9a-f]+ T Util_doubled$'; then
        fail "-M produces module-only contents" "Big.o has Util_doubled definition"
    else
        pass "-M produces module-only contents"
    fi
else
    fail "-M produces module-only contents" "$(cat "$WORK/t2.log")"
fi

# --- Test 3: --object-full bundles deps -----------------------------------
# Remove Util.o so use falls back to source inlining, then compare sizes.
rm -f Util.o Big.o Big_full.o
"$STRADA" --object -o Big_only.o Big.strada >"$WORK/t3a.log" 2>&1
"$STRADA" --object-full -o Big_full.o Big.strada >"$WORK/t3b.log" 2>&1
if [ -f Big_only.o ] && [ -f Big_full.o ]; then
    if nm Big_full.o 2>/dev/null | grep -qE '^[0-9a-f]+ T Util_doubled$' && \
       ! nm Big_only.o 2>/dev/null | grep -qE '^[0-9a-f]+ T Util_doubled$'; then
        pass "--object-full bundles deps; --object does not"
    else
        fail "--object-full bundles deps; --object does not" "symbol presence mismatch"
    fi
else
    fail "--object-full bundles deps; --object does not" "compilation failed"
fi

# --- Test 4: end-to-end: compile + run with auto-detect ------------------
rm -f Util.o Big.o app
"$STRADA" -M Util.strada >"$WORK/t4a.log" 2>&1
"$STRADA" -M Big.strada >"$WORK/t4b.log" 2>&1
if "$STRADA" -o app app.strada >"$WORK/t4c.log" 2>&1 && [ -x app ]; then
    out="$(./app)"
    if [ "$out" = "OK" ]; then
        pass "end-to-end separate compilation + auto-detect"
    else
        fail "end-to-end separate compilation + auto-detect" "output was: $out"
    fi
else
    fail "end-to-end separate compilation + auto-detect" "$(cat "$WORK/t4c.log")"
fi

# --- Test 5: stale .o is ignored -----------------------------------------
# Touch Util.strada so its mtime > Util.o, then a fresh app build should
# fall back to source inlining (no "import_object files: Util.o" line).
sleep 1
touch Util.strada
verbose_out="$("$STRADA" -v -o app app.strada 2>&1)"
if echo "$verbose_out" | grep -q 'import_object files:.*Util.o'; then
    fail "stale .o is ignored" "Util.o was used despite stale source"
else
    pass "stale .o is ignored (source re-inlined)"
fi

# --- Test 6: -M DIR recursive walk ---------------------------------------
mkdir -p "$WORK/tree/sub"
cat > "$WORK/tree/A.strada" <<'EOF'
package A; func a() str { return "a"; }
EOF
cat > "$WORK/tree/sub/B.strada" <<'EOF'
package B; func b() str { return "b"; }
EOF
if "$STRADA" -M "$WORK/tree" >"$WORK/t6.log" 2>&1 && \
   [ -f "$WORK/tree/A.o" ] && [ -f "$WORK/tree/sub/B.o" ]; then
    pass "-M DIR recurses"
else
    fail "-M DIR recurses" "$(cat "$WORK/t6.log")"
fi

# --- Test 7: reserved type name produces targeted error ------------------
echo 'func double(int $x) int { return $x; }' > "$WORK/bad.strada"
err="$("$STRADAC" "$WORK/bad.strada" "$WORK/bad.c" 2>&1 || true)"
if echo "$err" | grep -q "reserved type name"; then
    pass "reserved-type identifier produces targeted error"
else
    fail "reserved-type identifier produces targeted error" "got: $err"
fi

# --- Test 8: -M auto-deduces lib root from package + filename ------------
# A sub-module compiled via `strada -M` whose own `use` statements need to
# resolve to sibling .strada files in a nested namespace. Without auto-
# deduction, `use Other::Mod;` from `Test/Chain.strada` can't find
# Other/Mod.strada (lib_paths is empty by default), so stradac emits the
# qualified call site with no extern decl. C falls back to implicit
# `int Other_Mod_sum_array()` -- ABI mismatch with the real signature
# (StradaValue *func(StradaValue *)) -- and the call segfaults at runtime
# whenever the function returns or accepts a non-int value.
#
# The fix: in -M mode, compile() reads the source's `package X::Y;`
# directive and the input file path, strips the package's relative
# subpath from the file path, and adds the resulting lib root to
# lib_paths automatically. Then `use Other::Mod;` resolves and the
# extern is emitted with the right signature.
mkdir -p "$WORK/xmod/Other" "$WORK/xmod/Test"
cat > "$WORK/xmod/Other/Source.strada" <<'EOF'
package Other::Source;
func make_array(int $n) array {
    my array @a = ();
    my int $i = 0;
    while ($i < $n) { push(@a, $i * 10); $i = $i + 1; }
    return @a;
}
EOF
cat > "$WORK/xmod/Other/Mod.strada" <<'EOF'
package Other::Mod;
func sum_array(array @arr) int {
    my int $sum = 0;
    my int $i = 0;
    while ($i < scalar(@arr)) { $sum = $sum + $arr[$i]; $i = $i + 1; }
    return $sum;
}
EOF
cat > "$WORK/xmod/Test/Chain.strada" <<'EOF'
package Test::Chain;
use Other::Source;
use Other::Mod;
# Chained cross-module call: receive an array from one module, pass it to
# another. Triggers the StradaValue *-vs-int implicit-decl ABI mismatch
# if the auto-deduce is broken.
func test_chain(int $n) int {
    my array @items = Other::Source::make_array($n);
    return Other::Mod::sum_array(@items);
}
EOF
cat > "$WORK/xmod/main.strada" <<'EOF'
use lib ".";
use Test::Chain;
func main() int {
    my int $r = Test::Chain::test_chain(4);
    if ($r != 60) { say("got " . $r); return 1; }
    say("OK");
    return 0;
}
EOF
cd "$WORK/xmod"
# Build each .o via -M, then link main without explicit -L.
"$STRADA" -M Other/Source.strada >"$WORK/t8a.log" 2>&1
"$STRADA" -M Other/Mod.strada    >"$WORK/t8b.log" 2>&1
"$STRADA" -M Test/Chain.strada   >"$WORK/t8c.log" 2>&1
# main has `use lib ".";` so it can auto-detect Test/Chain.o; Chain.o
# in turn needs Other/Source.o and Other/Mod.o resolved at link, which
# main2's own use chain pulls in only if `use lib` reaches them. To keep
# the test focused on the auto-deduce fix (not on transitive .o linking)
# we pass the helper .o's explicitly.
if "$STRADA" -o app main.strada Other/Source.o Other/Mod.o >"$WORK/t8d.log" 2>&1 && [ -x app ]; then
    out="$(./app)"
    if [ "$out" = "OK" ]; then
        pass "-M auto-deduces lib root for cross-module use"
    else
        fail "-M auto-deduces lib root for cross-module use" "output was: $out (expected OK from 0+10+20+30=60)"
    fi
else
    fail "-M auto-deduces lib root for cross-module use" "build failed: $(cat "$WORK/t8d.log")"
fi
cd "$WORK/proj"

# --- Test 9: -M embeds export metadata in the .strada_meta section -------
# The .o is self-describing: its interface lives in a .strada_meta section
# (read in-process by the consumer). No separate .smeta sidecar is written.
rm -f Util.o Big.o app9
"$STRADA" -M Util.strada >"$WORK/t9a.log" 2>&1
if [ ! -f Util.o.smeta ] \
   && objcopy -O binary --only-section=.strada_meta Util.o /dev/stdout 2>/dev/null | grep -q '^func:Util_doubled:'; then
    pass "-M embeds export metadata in the .strada_meta section (no sidecar)"
else
    fail "-M embeds export metadata in the .strada_meta section (no sidecar)" "no func:Util_doubled in Util.o .strada_meta (or a .smeta was written)"
fi
cat > app9.strada <<'EOF'
use lib ".";
use Util;
func main() int {
    if (Util::doubled(4) != 8) { return 1; }
    say("OK");
    return 0;
}
EOF
if "$STRADA" -o app9 app9.strada >"$WORK/t9b.log" 2>&1 && [ "$(./app9)" = "OK" ]; then
    pass "use reads the interface from the .strada_meta section"
else
    fail "use reads the interface from the .strada_meta section" "$(cat "$WORK/t9b.log")"
fi

# --- Test 10: transitive use: deps from artifact metadata ----------------
# main uses ONLY Big; Big's artifact metadata records `use:Util`, so Util
# must be resolved (and its artifact linked) without main ever naming it.
# Before use:-metadata this failed at link with undefined Util_* symbols.
rm -f Util.o Big.o app10
"$STRADA" -M Util.strada >"$WORK/t10a.log" 2>&1
"$STRADA" -M Big.strada  >"$WORK/t10b.log" 2>&1
if ! objcopy -O binary --only-section=.strada_meta Big.o /dev/stdout 2>/dev/null | grep -q '^use:Util$'; then
    fail "artifact metadata records use: deps" "no use:Util line in Big.o .strada_meta"
else
    pass "artifact metadata records use: deps"
fi
cat > app10.strada <<'EOF'
use lib ".";
use Big;
func main() int {
    if (Big::compute(5) != 25) { return 1; }
    say("OK");
    return 0;
}
EOF
if "$STRADA" -o app10 app10.strada >"$WORK/t10c.log" 2>&1 && [ "$(./app10)" = "OK" ]; then
    pass "transitive artifact dep resolved via use: metadata"
else
    fail "transitive artifact dep resolved via use: metadata" "$(cat "$WORK/t10c.log")"
fi

# --- Test 11: module cache directory (no sibling artifacts) --------------
# Artifacts live ONLY under STRADA_MODULE_CACHE_DIR, mirrored by absolute
# source path -- the layout used for read-only lib dirs.
rm -f Util.o Util.o.smeta Big.o Big.o.smeta app11
MC_DIR="$WORK/mcache11"
rm -rf "$MC_DIR"
cache_util="$MC_DIR$(realpath Util.strada).o"
cache_big="$MC_DIR$(realpath Big.strada).o"
mkdir -p "$(dirname "$cache_util")"
"$STRADA" -M --object -o "$cache_util" Util.strada >"$WORK/t11a.log" 2>&1
"$STRADA" -M --object -o "$cache_big"  Big.strada  >"$WORK/t11b.log" 2>&1
v_out="$(STRADA_MODULE_CACHE_DIR="$MC_DIR" "$STRADA" -v -o app11 app10.strada 2>&1)"
if [ -x app11 ] && [ "$(./app11)" = "OK" ] && echo "$v_out" | grep -q "import_object files:.*$MC_DIR"; then
    pass "module cache directory resolves artifacts (no siblings)"
else
    fail "module cache directory resolves artifacts (no siblings)" "$v_out"
fi

# --- Test 12: --module-cache cold warm-up + warm reuse -------------------
rm -f Util.o Util.o.smeta Big.o Big.o.smeta app12
MC2_DIR="$WORK/mcache12"
rm -rf "$MC2_DIR"
cold_out="$(STRADA_MODULE_CACHE_DIR="$MC2_DIR" "$STRADA" --module-cache -o app12 app10.strada 2>&1)"
if [ -x app12 ] && [ "$(./app12)" = "OK" ] && echo "$cold_out" | grep -q "module cache: warmed"; then
    pass "--module-cache cold build warms the cache"
else
    fail "--module-cache cold build warms the cache" "$cold_out"
fi
rm -f app12
warm_out="$(STRADA_MODULE_CACHE_DIR="$MC2_DIR" "$STRADA" --module-cache -v -o app12 app10.strada 2>&1)"
if [ -x app12 ] && [ "$(./app12)" = "OK" ] \
    && echo "$warm_out" | grep -q "import_object files:.*$MC2_DIR" \
    && ! echo "$warm_out" | grep -q "module cache: warmed"; then
    pass "--module-cache warm build reuses cached artifacts"
else
    fail "--module-cache warm build reuses cached artifacts" "$warm_out"
fi

# --- Test 13: module cache is keyed by -D defines -------------------------
# A module whose __C__ code depends on a define must produce DIFFERENT
# cached artifacts per define set (regression: a DBI.o cached without
# -DHAVE_MYSQL poisoned MySQL builds with "unsupported driver").
mkdir -p "$WORK/defproj"
cat > "$WORK/defproj/Feat.strada" <<'EOF'
package Feat;
func enabled() int {
    my int $r = 0;
    __C__ {
#ifdef HAVE_FEAT
        strada_decref(r);
        r = strada_new_int(1);
#endif
    }
    return $r;
}
EOF
cat > "$WORK/defproj/dapp.strada" <<'EOF'
use lib ".";
use Feat;
func main() int {
    say("feat=" . Feat::enabled());
    return 0;
}
EOF
cd "$WORK/defproj"
MC3_DIR="$WORK/mcache13"
rm -rf "$MC3_DIR"
STRADA_MODULE_CACHE_DIR="$MC3_DIR" "$STRADA" --module-cache -o dapp_off dapp.strada >"$WORK/t13a.log" 2>&1
STRADA_MODULE_CACHE_DIR="$MC3_DIR" "$STRADA" --module-cache -D HAVE_FEAT -o dapp_on dapp.strada >"$WORK/t13b.log" 2>&1
# Re-run both warm to ensure cached artifacts are used and still correct.
STRADA_MODULE_CACHE_DIR="$MC3_DIR" "$STRADA" --module-cache -o dapp_off2 dapp.strada >"$WORK/t13c.log" 2>&1
STRADA_MODULE_CACHE_DIR="$MC3_DIR" "$STRADA" --module-cache -D HAVE_FEAT -o dapp_on2 dapp.strada >"$WORK/t13d.log" 2>&1
out_off="$(./dapp_off)"
out_on="$(./dapp_on)"
out_off2="$(./dapp_off2)"
out_on2="$(./dapp_on2)"
if [ "$out_off" = "feat=0" ] && [ "$out_on" = "feat=1" ] \
    && [ "$out_off2" = "feat=0" ] && [ "$out_on2" = "feat=1" ]; then
    pass "module cache keyed by -D defines"
else
    fail "module cache keyed by -D defines" "off=$out_off on=$out_on off2=$out_off2 on2=$out_on2"
fi
cd "$WORK/proj"

# --- 17. import_object .o consumed via its .strada_meta section ----------
# A .o referenced by import_object (in a simulated read-only lib tree) is
# self-describing: the compiler reads its .strada_meta section in-process,
# with no .smeta sidecar and no compile-and-run probe. (The probe + its
# result-cache remain only as a fallback for non-ELF artifacts, which can't
# easily be produced on Linux to exercise here.)
mkdir -p "$WORK/probeproj/lib"
cd "$WORK/probeproj"
cat > lib/PCMod.strada <<'EOF'
package PCMod;
func quad(int $x) int { return $x * 4; }
EOF
cat > pchost.strada <<'EOF'
use lib "lib";
import_object "PCMod.o";
func main() int { say("q=" . PCMod::quad(5)); return 0; }
EOF
"$STRADA" -M --object -o lib/PCMod.o lib/PCMod.strada >"$WORK/t17a.log" 2>&1
"$STRADA" pchost.strada -o pchost lib/PCMod.o >"$WORK/t17b.log" 2>&1
out17="$(./pchost)"
"$STRADA" pchost.strada -o pchost2 lib/PCMod.o >"$WORK/t17c.log" 2>&1
out17b="$(./pchost2)"
if [ "$out17" = "q=20" ] && [ "$out17b" = "q=20" ] && [ ! -f lib/PCMod.o.smeta ]; then
    pass "import_object .o consumed via .strada_meta section (no sidecar/probe)"
else
    fail "import_object .o consumed via .strada_meta section (no sidecar/probe)" "out1=$out17 out2=$out17b"
fi

# --- 18. shebanged module survives -D (stradapp passthrough) + warming ----
# #!/usr/bin/env strada on line 1 is valid Strada; stradapp used to die
# on it as an unknown directive, which silently broke module-cache
# warming for any shebanged helper module in a -D build.
mkdir -p "$WORK/sheproj/lib"
cd "$WORK/sheproj"
printf '#!/usr/bin/env strada\npackage SheMod;\nfunc five() int { return 5; }\n' > lib/SheMod.strada
cat > shehost.strada <<'EOF'
use lib "lib";
use SheMod;
func main() int { say("f=" . SheMod::five()); return 0; }
EOF
SHE_DIR="$WORK/shecache"
rm -rf "$SHE_DIR"
STRADA_MODULE_CACHE_DIR="$SHE_DIR" "$STRADA" --module-cache -D SOME_FLAG shehost.strada -o shehost >"$WORK/t18a.log" 2>&1
out18="$(./shehost 2>/dev/null)"
# The warmer must have produced an artifact for the shebanged module.
she_warmed="$(find "$SHE_DIR" -name 'SheMod.strada.o' 2>/dev/null | wc -l)"
if [ "$out18" = "f=5" ] && [ "$she_warmed" -ge 1 ]; then
    pass "shebang module: stradapp passthrough + cache warming"
else
    fail "shebang module: stradapp passthrough + cache warming" "out=$out18 warmed=$she_warmed (see t18a.log)"
fi
cd "$WORK/proj"

# --- Test 19: -M auto-extern for an undeclared cross-module call ----------
# Regression: a module compiled with -M that calls a function it neither
# defines nor `use`s (resolved only at the final link) must emit
# `extern StradaValue* name();`. Without it, C defaults the call to `int
# name()` and TRUNCATES the returned 64-bit StradaValue* pointer to 32 bits.
# A heap return (a string) then becomes a garbage pointer -> segfault. (An
# int return like 25 would survive truncation as a tagged int, which is why
# the earlier end-to-end test couldn't catch this.) Relay deliberately omits
# `use StrLib`, so StrLib::banner is unknown to Relay's translation unit.
mkdir -p "$WORK/ax"
cat > "$WORK/ax/StrLib.strada" <<'EOF'
package StrLib;
func banner(int $n) {                 # no return type -> heap string
    my str $s = "[";
    my int $i = 0;
    while ($i < $n) { $s = $s . "="; $i = $i + 1; }
    return $s . "]";
}
EOF
cat > "$WORK/ax/Relay.strada" <<'EOF'
package Relay;                        # NOTE: no `use StrLib;`
func get_banner() { return StrLib::banner(20); }
EOF
cat > "$WORK/ax/app.strada" <<'EOF'
use lib ".";
use Relay;
use StrLib;
func main() int {
    my str $b = Relay::get_banner();
    if (length($b) == 22) { say("OK"); return 0; }
    say("CORRUPT len=" . length($b)); return 1;
}
EOF
cd "$WORK/ax"
ax_ok=0
out19=""; rc19=""
if "$STRADA" -M StrLib.strada >"$WORK/t19a.log" 2>&1 \
   && "$STRADA" -M Relay.strada >"$WORK/t19b.log" 2>&1 \
   && "$STRADA" -o app app.strada >"$WORK/t19c.log" 2>&1 && [ -x app ]; then
    out19="$(./app 2>/dev/null)"; rc19=$?
    if [ "$out19" = "OK" ] && [ "$rc19" -eq 0 ]; then ax_ok=1; fi
fi
if [ "$ax_ok" -eq 1 ]; then
    pass "-M emits extern for undeclared cross-module call (no pointer truncation)"
else
    fail "-M emits extern for undeclared cross-module call (no pointer truncation)" \
         "app output='${out19}' rc='${rc19}' (segfault/CORRUPT => returned StradaValue* truncated to int)"
fi
cd "$WORK/proj"

# --- Test 20: passing a Strada-module .so on the command line -------------
# A .so can be supplied as a positional arg or via --import-lib; both are
# treated as an implicit `import_lib` (dlopen'd at runtime), so the app can
# call into it WITHOUT a source-level `import_lib` directive. (.o/.a are
# linked statically; a .so is loaded at runtime — see do_import_lib_at.)
mkdir -p "$WORK/so"
cat > "$WORK/so/MyLib.strada" <<'EOF'
package MyLib;
func greet(str $name) { return "Hello, " . $name . "!"; }
func add(int $a, int $b) int { return $a + $b; }
EOF
cat > "$WORK/so/app.strada" <<'EOF'
func main() int {              # NOTE: no `import_lib` directive
    say(MyLib::greet("world"));
    say("add=" . MyLib::add(40, 2));
    return 0;
}
EOF
cd "$WORK/so"
so_ok=0
out20a=""; out20b=""
if "$STRADA" --shared MyLib.strada -o MyLib.so >"$WORK/t20build.log" 2>&1 && [ -f MyLib.so ]; then
    # form 1: positional .so
    if "$STRADA" -o app1 app.strada "$WORK/so/MyLib.so" >"$WORK/t20a.log" 2>&1 && [ -x app1 ]; then
        out20a="$(./app1 2>/dev/null)"
    fi
    # form 2: --import-lib flag
    if "$STRADA" --import-lib "$WORK/so/MyLib.so" -o app2 app.strada >"$WORK/t20b.log" 2>&1 && [ -x app2 ]; then
        out20b="$(./app2 2>/dev/null)"
    fi
fi
expected=$'Hello, world!\nadd=42'
if [ "$out20a" = "$expected" ] && [ "$out20b" = "$expected" ]; then
    so_ok=1
fi
if [ "$so_ok" -eq 1 ]; then
    pass "CLI .so (positional + --import-lib) imported as runtime import_lib"
else
    fail "CLI .so (positional + --import-lib) imported as runtime import_lib" \
         "positional='${out20a}' --import-lib='${out20b}' (want 'Hello, world!' / 'add=42')"
fi
cd "$WORK/proj"

# --- Test 21: in-process .strada_meta read across a heap-returning call ---
# End-to-end exercise of the in-process section reader: a consumer resolves
# a .o's interface purely from its .strada_meta section (no sidecar, no
# probe) and correctly calls a function returning a heap string (a pointer
# the metadata path must convey accurately). Util::banner has no declared
# return type, so it returns a heap string across the artifact boundary.
mkdir -p "$WORK/sec"
cat > "$WORK/sec/Util.strada" <<'EOF'
package Util;
func banner(int $n) { my str $s = "["; my int $i = 0; while ($i < $n) { $s = $s . "="; $i = $i + 1; } return $s . "]"; }
EOF
cat > "$WORK/sec/app.strada" <<'EOF'
use lib ".";
use Util;
func main() int {
    my str $b = Util::banner(20);
    if (length($b) == 22) { say("OK"); return 0; }
    say("BAD len=" . length($b)); return 1;
}
EOF
cd "$WORK/sec"
sec_ok=0; sec_out=""
if "$STRADA" -M Util.strada >"$WORK/t21a.log" 2>&1 && [ ! -f Util.o.smeta ] \
   && "$STRADA" -o app app.strada >"$WORK/t21b.log" 2>&1 && [ -x app ]; then
    sec_out="$(./app 2>/dev/null)"
    [ "$sec_out" = "OK" ] && sec_ok=1
fi
if [ "$sec_ok" -eq 1 ]; then
    pass "in-process .strada_meta read resolves a heap-returning cross-artifact call"
else
    fail "in-process .strada_meta read resolves a heap-returning cross-artifact call" "out='${sec_out}'"
fi
cd "$WORK/proj"

# --- Test 22: --static-lib .a is fat-LTO with a readable .strada_meta ------
# --static-lib members are built -ffat-lto-objects: they keep LTO bitcode (so
# a consumer can still cross-inline across the library) AND carry a real
# .strada_meta section, so the interface is read in-process (no probe). A
# non-`use`d qualified call resolves purely from the archive member metadata.
mkdir -p "$WORK/arc"
cat > "$WORK/arc/A.strada" <<'EOF'
package A;
func tag(str $s) { return "<" . $s . ">"; }
EOF
cat > "$WORK/arc/app.strada" <<'EOF'
func main() int { say(A::tag("hi")); return 0; }   # no import_archive; .a on CLI
EOF
cd "$WORK/arc"
arc_ok=0; arc_out=""; arc_sec=0
if "$STRADA" --static-lib A.strada -o libA.a >"$WORK/t22a.log" 2>&1; then
    # some member carries a REAL .strada_meta section (fat-LTO, not just bitcode)
    rm -rf members; mkdir members; ( cd members && ar x ../libA.a 2>/dev/null )
    for o in members/*.o; do
        readelf -S "$o" 2>/dev/null | grep -q '\.strada_meta' && arc_sec=1
    done
    if [ "$arc_sec" -eq 1 ] \
       && "$STRADA" -o app app.strada "$WORK/arc/libA.a" >"$WORK/t22b.log" 2>&1 && [ -x app ]; then
        arc_out="$(./app 2>/dev/null)"
        [ "$arc_out" = "<hi>" ] && arc_ok=1
    fi
fi
if [ "$arc_ok" -eq 1 ]; then
    pass "--static-lib .a is fat-LTO with a readable .strada_meta section"
else
    fail "--static-lib .a is fat-LTO with a readable .strada_meta section" "sec=$arc_sec out='${arc_out}'"
fi
cd "$WORK/proj"

# --- Test 23: artifact + source dependency, same-second edits, odd paths ----
# (audit c20 M2j) A precompiled Foo.o that calls a source-only Bar links (no
# `static inline` when artifacts are linked); an edit to Foo in the same
# second as Foo.o is not hidden by the artifact; a sibling artifact under a
# directory containing spaces and "*" links; --static-lib replaces the archive.
D23="$WORK/m2j dir/c*"
mkdir -p "$D23"
cd "$D23"
printf 'package Bar;\nfunc greet(str $a) str { return "hi " . $a; }\n' > Bar.strada
printf 'package Foo;\nuse Bar;\nfunc hello() str { return Bar::greet("foo"); }\n' > Foo.strada
printf 'use lib ".";\nuse Foo;\nfunc main() int { say(Foo::hello()); return 0; }\n' > main.strada
t23_1=""
if "$STRADA" -O0 -M Foo.strada >"$WORK/t23a.log" 2>&1 && "$STRADA" -O0 main.strada -o m >>"$WORK/t23a.log" 2>&1; then
    t23_1="$(./m 2>/dev/null)"
fi
[ "$t23_1" = "hi foo" ] && pass "artifact + source-only dependency link (odd path)" || fail "artifact + source-only dependency link (odd path)" "out='${t23_1}'"
"$STRADA" -O0 -M Foo.strada >/dev/null 2>&1; sed -i 's/Bar::greet("foo")/Bar::greet("v2")/' Foo.strada
t23_2=""
"$STRADA" -O0 main.strada -o m >"$WORK/t23b.log" 2>&1 && t23_2="$(./m 2>/dev/null)"
[ "$t23_2" = "hi v2" ] && pass "same-second source edit beats the artifact" || fail "same-second source edit beats the artifact" "out='${t23_2}'"
printf 'package L;\nfunc f() int { return 1; }\n' > L.strada
"$STRADA" --static-lib L.strada -o libL.a >/dev/null 2>&1
ar q libL.a Bar.strada 2>/dev/null
"$STRADA" --static-lib L.strada -o libL.a >/dev/null 2>&1
if ar t libL.a 2>/dev/null | grep -q Bar.strada; then
    fail "--static-lib replaces an existing archive" "stale member kept"
else
    pass "--static-lib replaces an existing archive"
fi
# --- extern func declarations survive a module artifact --------------------
# `use Decls;` where Decls declares `extern func Provider::make(...) hash;`:
# read from Decls.o the declaration was dropped, so the consumer compiled the
# call as undeclared (untyped prototype, and an extra strada_incref on the
# owned hash result: a leak per call). The artifact now carries it (xdecl:).
D24="$WORK/xdecl"
mkdir -p "$D24"
cd "$D24"
printf 'package Decls;\nextern func Provider::make(str $s) hash;\n' > Decls.strada
printf 'package Provider;\nfunc make(str $s) hash {\n    my hash %%h = { "name" => $s, "n" => 1 };\n    return %%h;\n}\n' > Provider.strada
printf 'package Consumer;\nuse Decls;\nfunc count(str $s) int {\n    my hash %%h = Provider::make($s);\n    return scalar(keys(%%h));\n}\n' > Consumer.strada
printf 'use lib ".";\nuse Consumer;\nuse Provider;\nfunc main() int { say(Consumer::count("x")); return 0; }\n' > main.strada
"$STRADA" -O0 -M -c Consumer.strada >"$WORK/t24.log" 2>&1
t24_src="$(grep 'h = .*Provider_make' Consumer.o.c)"
rm -f Consumer.o Consumer.o.c
"$STRADA" -O0 -M Decls.strada >>"$WORK/t24.log" 2>&1
"$STRADA" -O0 -M -c Consumer.strada >>"$WORK/t24.log" 2>&1
t24_art="$(grep 'h = .*Provider_make' Consumer.o.c)"
if [ -n "$t24_src" ] && [ "$t24_src" = "$t24_art" ] && grep -q 'extern StradaValue\* Provider_make(StradaValue\*' Consumer.o.c; then
    pass "extern func declaration read from a module artifact (same call site as from source)"
else
    fail "extern func declaration read from a module artifact (same call site as from source)" "source='${t24_src}' artifact='${t24_art}'"
fi
t24_out=""
"$STRADA" -O0 -M Provider.strada >>"$WORK/t24.log" 2>&1 && "$STRADA" -O0 main.strada -o m >>"$WORK/t24.log" 2>&1 && t24_out="$(./m 2>/dev/null)"
[ "$t24_out" = "2" ] && pass "extern-declared function links and runs across module artifacts" || fail "extern-declared function links and runs across module artifacts" "out='${t24_out}'"
# --- a use cycle back to the file being compiled ---------------------------
# A has a `has` attribute and uses B; B uses A. Compiling A resolved B's
# `use A;` by loading A a second time as a module, which defined A's
# generated accessor twice ("function 'A_name' already defined").
D25="$WORK/cycle"
mkdir -p "$D25"
cd "$D25"
printf 'package A;\nuse B;\nhas ro str $name (required);\nfunc label(scalar $self) str { return B::wrap($self->name()); }\n' > A.strada
printf 'package B;\nuse A;\nfunc wrap(str $s) str { return "[" . $s . "]"; }\nfunc make(str $s) scalar { return A::new("name", $s); }\n' > B.strada
printf 'use lib ".";\nuse A;\nuse B;\nfunc main() int { say(B::make("x")->label()); return 0; }\n' > main.strada
if "$STRADA" -O0 -M A.strada >"$WORK/t25.log" 2>&1 && "$STRADA" -O0 -M B.strada >>"$WORK/t25.log" 2>&1; then
    pass "-M of a module with has attributes inside a use cycle"
else
    fail "-M of a module with has attributes inside a use cycle" "$(head -3 "$WORK/t25.log")"
fi
t25_out=""
"$STRADA" -O0 main.strada -o m >>"$WORK/t25.log" 2>&1 && t25_out="$(./m 2>/dev/null)"
[ "$t25_out" = "[x]" ] && pass "use-cycle modules link and run from their artifacts" || fail "use-cycle modules link and run from their artifacts" "out='${t25_out}'"
# --- file-level `my` variables stay inside their module object -------------
# P and Q each declare `my int $LIMIT`. Their objects exported a C global
# named LIMIT, so linking both was "duplicate symbol: LIMIT".
D26="$WORK/filemy"
mkdir -p "$D26"
cd "$D26"
printf 'package P;\nmy int $LIMIT = 60;\nfunc limit() int { return $LIMIT; }\n' > P.strada
printf 'package Q;\nmy int $LIMIT = 30;\nfunc limit() int { return $LIMIT; }\n' > Q.strada
printf 'use lib ".";\nuse P;\nuse Q;\nfunc main() int { say(P::limit() . " " . Q::limit()); return 0; }\n' > main.strada
t26_out=""
"$STRADA" -O0 -M P.strada >"$WORK/t26.log" 2>&1 && "$STRADA" -O0 -M Q.strada >>"$WORK/t26.log" 2>&1 \
    && "$STRADA" -O0 main.strada -o m >>"$WORK/t26.log" 2>&1 && t26_out="$(./m 2>/dev/null)"
[ "$t26_out" = "60 30" ] && pass "same-named file-level my in two module objects" || fail "same-named file-level my in two module objects" "out='${t26_out}' $(grep -m1 -i 'duplicate' "$WORK/t26.log")"

# --- T27: -M does not probe link_lib libraries (an object links nothing);
# the program that links the object still does (it warns for a missing one).
D27="$WORK/t27"
mkdir -p "$D27"
cd "$D27"
printf 'package LL;\nlink_lib "strada_no_such_lib_t27";\nfunc v() int { return 7; }\n' > LL.strada
printf 'use lib ".";\nuse LL;\nfunc main() int { say(LL::v()); return 0; }\n' > main.strada
t27_out=""
"$STRADA" -O0 -M LL.strada >"$WORK/t27m.log" 2>&1
t27_mrc=$?
"$STRADA" -O0 main.strada -o m >"$WORK/t27p.log" 2>&1 && t27_out="$(./m 2>/dev/null)"
if [ $t27_mrc -eq 0 ] && [ -f LL.o ] && ! grep -q 'skipping -lstrada_no_such_lib_t27' "$WORK/t27m.log" \
   && grep -q 'skipping -lstrada_no_such_lib_t27' "$WORK/t27p.log" && [ "$t27_out" = "7" ]; then
    pass "-M skips link_lib probes; the linking build still probes"
else
    fail "-M skips link_lib probes; the linking build still probes" "rc=$t27_mrc out='$t27_out' M: $(cat "$WORK/t27m.log" | head -2) P: $(head -2 "$WORK/t27p.log")"
fi
cd "$WORK/proj"

# --- T28: classes in a `use` cycle get complete generated constructors.
# B is parsed while A (which holds the base class) is half read; the
# constructors used to be made then, without the base's attributes.
D28="$WORK/t28"
mkdir -p "$D28"
cd "$D28"
printf 'use lib ".";\nuse B;\npackage A::Base;\nhas ro int $level = 7;\nfunc describe(scalar $self) str { return "level " . $self->level(); }\n' > A.strada
printf 'use lib ".";\nuse A;\npackage B::Kid;\nextends A::Base;\nfunc hello(scalar $self) str { return "kid " . $self->describe(); }\npackage B::Own;\nextends A::Base;\nhas ro str $n = "x";\nfunc hello(scalar $self) str { return "own " . $self->n() . " " . $self->describe(); }\n' > B.strada
printf 'use lib ".";\nuse A;\nuse B;\npackage C;\nfunc run() str {\n    my scalar $k = B::Kid::new();\n    my scalar $o = B::Own::new();\n    return $k->hello() . "; " . $o->hello();\n}\n' > C.strada
printf 'use lib ".";\nuse C;\nfunc main() int { say(C::run()); return 0; }\n' > main.strada
t28_want="kid level 7; own x level 7"
t28_src=""
STRADA_USE_ARTIFACTS=0 "$STRADA" -O0 main.strada -o m_src >"$WORK/t28.log" 2>&1 && t28_src="$(./m_src 2>/dev/null)"
[ "$t28_src" = "$t28_want" ] && pass "use cycle: generated constructors set base-class attributes (from source)" || fail "use cycle: generated constructors set base-class attributes (from source)" "out='${t28_src}' $(head -2 "$WORK/t28.log")"
if [ -x "$REPO_DIR/interpreter/strada-interp" ]; then
    t28_vm="$("$REPO_DIR/interpreter/strada-interp" main.strada 2>&1)"
    [ "$t28_vm" = "$t28_want" ] && pass "use cycle: generated constructors set base-class attributes (VM)" || fail "use cycle: generated constructors set base-class attributes (VM)" "out='${t28_vm}'"
fi

# --- T29: module interfaces. A -M compile that reads a module from source
# (no usable object) leaves its interface in the cache; the next -M compile
# reads that, not the source; the interface is dropped when a source it was
# made from changes; objects built that way link and run.
export STRADA_MODULE_CACHE_DIR="$WORK/t29cache"
t29_ok=1
t29_why=""
STRADA_DIR="$REPO_DIR" "$STRADAC" -LL "$REPO_DIR/lib" -M C.strada "$WORK/t29_c1.c" >"$WORK/t29.log" 2>&1 || { t29_ok=0; t29_why="first compile failed"; }
ls "$WORK/t29cache/iface/"*_B_strada.smeta >/dev/null 2>&1 || { t29_ok=0; t29_why="$t29_why; no interface file for B"; }
grep -q 'Functions from B.o' "$WORK/t29_c1.c" 2>/dev/null && { t29_ok=0; t29_why="$t29_why; first compile did not read B from source"; }
STRADA_DIR="$REPO_DIR" "$STRADAC" -LL "$REPO_DIR/lib" -M C.strada "$WORK/t29_c2.c" >>"$WORK/t29.log" 2>&1 || { t29_ok=0; t29_why="$t29_why; second compile failed"; }
grep -q 'Functions from B.o' "$WORK/t29_c2.c" 2>/dev/null || { t29_ok=0; t29_why="$t29_why; second compile did not use B's interface"; }
grep -q 'B_Kid_new' "$WORK/t29_c2.c" 2>/dev/null || { t29_ok=0; t29_why="$t29_why; interface lacks B::Kid::new"; }
# a source the interface was made from changes: it must not be used
sleep 1
printf '\n# changed\n' >> A.strada
STRADA_DIR="$REPO_DIR" "$STRADAC" -LL "$REPO_DIR/lib" -M C.strada "$WORK/t29_c3.c" >>"$WORK/t29.log" 2>&1 || { t29_ok=0; t29_why="$t29_why; third compile failed"; }
grep -q 'Functions from B.o' "$WORK/t29_c3.c" 2>/dev/null && { t29_ok=0; t29_why="$t29_why; a stale interface was used"; }
# the real build: every object made with -M (no object exists at first), then linked
rm -rf "$WORK/t29cache"
t29_out=""
"$STRADA" -O0 -M A.strada >>"$WORK/t29.log" 2>&1 && "$STRADA" -O0 -M B.strada >>"$WORK/t29.log" 2>&1 \
    && "$STRADA" -O0 -M C.strada >>"$WORK/t29.log" 2>&1 \
    && "$STRADA" -O0 main.strada -o m_obj >>"$WORK/t29.log" 2>&1 && t29_out="$(./m_obj 2>/dev/null)"
[ "$t29_out" = "$t28_want" ] || { t29_ok=0; t29_why="$t29_why; linked program printed '${t29_out}'"; }
# a program build never uses interfaces: with the objects gone it reads sources
rm -f A.o B.o C.o
t29_prog=""
"$STRADA" -O0 main.strada -o m_prog >>"$WORK/t29.log" 2>&1 && t29_prog="$(./m_prog 2>/dev/null)"
[ "$t29_prog" = "$t28_want" ] || { t29_ok=0; t29_why="$t29_why; program without objects printed '${t29_prog}'"; }
unset STRADA_MODULE_CACHE_DIR
[ $t29_ok -eq 1 ] && pass "module interfaces stand in for sources in -M compiles" || fail "module interfaces stand in for sources in -M compiles" "$t29_why $(grep -m2 -i 'error' "$WORK/t29.log")"
cd "$WORK/proj"

# --- T30: compiler identity. Objects and interfaces are checked against
# <home>/stradac.id (a hash, rewritten only when the compiler's output can
# change), not against the stradac binary: a relinked compiler keeps them,
# a changed identity drops them, and a home directory without a stradac
# binary (the installed layout: stradac is in <prefix>/bin) works too.
cd "$D28"
H30="$WORK/t30home"
mkdir -p "$H30"
export STRADA_MODULE_CACHE_DIR="$WORK/t30cache"
t30_ok=1
t30_why=""
t30c() { STRADA_DIR="$H30" "$STRADAC" -LL "$REPO_DIR/lib" -M C.strada "$1" >>"$WORK/t30.log" 2>&1; }
echo "ident-one" > "$H30/stradac.id"
touch -t 202001010000 "$H30/stradac.id"
# installed layout (no stradac in the home directory): interface written, then used
t30c "$WORK/t30_1.c" || { t30_ok=0; t30_why="first compile failed"; }
ls "$WORK/t30cache/iface/"*_B_strada.smeta >/dev/null 2>&1 || { t30_ok=0; t30_why="$t30_why; no interface written without a stradac in the home directory"; }
t30c "$WORK/t30_2.c"
grep -q 'Functions from B.o' "$WORK/t30_2.c" 2>/dev/null || { t30_ok=0; t30_why="$t30_why; interface not used"; }
# a compiler binary newer than everything, same identity: the interface stays
echo x > "$H30/stradac"
t30c "$WORK/t30_3.c"
grep -q 'Functions from B.o' "$WORK/t30_3.c" 2>/dev/null || { t30_ok=0; t30_why="$t30_why; a relinked compiler dropped the interface"; }
# another identity: the interface is not used
echo "ident-two" > "$H30/stradac.id"
touch -t 202001010000 "$H30/stradac.id"
rm -f "$WORK/t30_4.c"
t30c "$WORK/t30_4.c"
grep -q 'Functions from B.o' "$WORK/t30_4.c" 2>/dev/null && { t30_ok=0; t30_why="$t30_why; an interface of another compiler identity was used"; }
# objects: B.o is used while it is not older than the identity file, whatever the binary's time
rm -rf "$WORK/t30cache"
"$STRADA" -O0 -M A.strada >>"$WORK/t30.log" 2>&1 && "$STRADA" -O0 -M B.strada >>"$WORK/t30.log" 2>&1 || { t30_ok=0; t30_why="$t30_why; could not build objects"; }
sleep 1
touch "$H30/stradac"
rm -rf "$WORK/t30cache"
t30c "$WORK/t30_5.c"
grep -q 'Functions from B.o' "$WORK/t30_5.c" 2>/dev/null || { t30_ok=0; t30_why="$t30_why; a relinked compiler dropped the object"; }
[ -e "$WORK/t30cache/iface" ] && ls "$WORK/t30cache/iface/"*_B_strada.smeta >/dev/null 2>&1 && { t30_ok=0; t30_why="$t30_why; B was read from source although its object is usable"; }
# the identity file is rewritten (the compiler changed): the object is stale
echo "ident-three" > "$H30/stradac.id"
rm -rf "$WORK/t30cache"
t30c "$WORK/t30_6.c"
ls "$WORK/t30cache/iface/"*_B_strada.smeta >/dev/null 2>&1 || { t30_ok=0; t30_why="$t30_why; an object older than the identity file was used"; }
rm -f A.o B.o
unset STRADA_MODULE_CACHE_DIR
[ $t30_ok -eq 1 ] && pass "objects and interfaces follow the compiler identity file" || fail "objects and interfaces follow the compiler identity file" "$t30_why $(grep -m2 -i 'error' "$WORK/t30.log")"
cd "$WORK/proj"

# --- T31: a unit without main() reopens a package another unit defines
# (adds a method and a hook). Its additions used to be lost (its
# __PKG_oop_init lost to the defining unit's at link time), and for a class
# with attributes the link failed on a second generated constructor. Both
# build orders, the interface path, a program with main() doing the same,
# and the hook's C name (the same in the object and in the interface
# another compile writes for the module).
D31="$WORK/t31"
mkdir -p "$D31"
cd "$D31"
printf 'package P;\nhas ro str $name = "p";\nfunc hello(scalar $self) str { return "hello " . $self->name(); }\n' > P.strada
printf 'use lib ".";\nuse P;\npackage P;\nfunc extra(scalar $self) str { return "extra " . $self->name(); }\nbefore "hello" func(scalar $self) void { say("[before hello]"); }\npackage M;\nfunc run() str {\n    my scalar $o = P::new();\n    my str $m = "extra";\n    return $o->hello() . "; " . $o->$m();\n}\n' > M.strada
printf 'use lib ".";\nuse M;\npackage N;\nfunc go() str { return M::run(); }\n' > N.strada
printf 'use lib ".";\nuse M;\nfunc main() int { say(M::run()); return 0; }\n' > main.strada
printf 'use lib ".";\nuse P;\npackage P;\nfunc extra(scalar $self) str { return "extra " . $self->name(); }\nbefore "hello" func(scalar $self) void { say("[before hello]"); }\npackage main;\nfunc main() int { my scalar $o = P::new(); my str $m = "extra"; say($o->hello() . "; " . $o->$m()); return 0; }\n' > main2.strada
t31_want="[before hello]
hello p; extra p"
export STRADA_MODULE_CACHE_DIR="$WORK/t31cache"
t31_ok=1
t31_why=""
t31_build() {
    rm -f ./*.o m_obj; rm -rf "$WORK/t31cache"
    for t31_m in "$@"; do "$STRADA" -O0 -M "$t31_m.strada" >>"$WORK/t31.log" 2>&1 || return 1; done
    "$STRADA" -O0 main.strada -o m_obj >>"$WORK/t31.log" 2>&1 || return 1
    [ "$(./m_obj 2>&1)" = "$t31_want" ]
}
t31_build P M || { t31_ok=0; t31_why="objects built P then M"; }
t31_build M P || { t31_ok=0; t31_why="$t31_why; objects built M then P"; }
# the hook's C name: in M's object, and in the interface N's compile writes for M
rm -f ./*.o; rm -rf "$WORK/t31cache"
"$STRADA" -O0 -M N.strada >>"$WORK/t31.log" 2>&1 || { t31_ok=0; t31_why="$t31_why; N did not compile"; }
"$STRADA" -O0 -M M.strada >>"$WORK/t31.log" 2>&1
grep -q 'P___before_hello_0_M' M.o 2>/dev/null || { t31_ok=0; t31_why="$t31_why; hook name in M.o"; }
grep -q '^func:P___before_hello_0_M:' "$WORK/t31cache/iface/"*_M_strada.smeta 2>/dev/null || { t31_ok=0; t31_why="$t31_why; hook name in M's interface"; }
grep -q '^oinit:__0own_M_P_oop_init$' "$WORK/t31cache/iface/"*_M_strada.smeta 2>/dev/null || { t31_ok=0; t31_why="$t31_why; no oinit line in M's interface"; }
grep -q '^oinit:' "$WORK/t31cache/iface/"*_P_strada.smeta 2>/dev/null && { t31_ok=0; t31_why="$t31_why; P's interface has an oinit line"; }
# M rebuilt through P's interface, then linked
"$STRADA" -O0 -M P.strada >>"$WORK/t31.log" 2>&1; rm -f M.o
"$STRADA" -O0 -M M.strada >>"$WORK/t31.log" 2>&1 && "$STRADA" -O0 main.strada -o m_if >>"$WORK/t31.log" 2>&1
[ "$(./m_if 2>&1)" = "$t31_want" ] || { t31_ok=0; t31_why="$t31_why; M built after P"; }
# a program with main() that reopens the class: against P.o, and from source
"$STRADA" -O0 main2.strada -o m2_obj >>"$WORK/t31.log" 2>&1
[ "$(./m2_obj 2>&1)" = "$t31_want" ] || { t31_ok=0; t31_why="$t31_why; program reopening an object's class"; }
rm -f ./*.o
"$STRADA" -O0 main2.strada -o m2_src >>"$WORK/t31.log" 2>&1
[ "$(./m2_src 2>&1)" = "$t31_want" ] || { t31_ok=0; t31_why="$t31_why; program reopening a class from source"; }
STRADA_USE_ARTIFACTS=0 "$STRADA" -O0 main.strada -o m_src >>"$WORK/t31.log" 2>&1
[ "$(./m_src 2>&1)" = "$t31_want" ] || { t31_ok=0; t31_why="$t31_why; all from source"; }
if [ -x "$REPO_DIR/interpreter/strada-interp" ]; then
    [ "$("$REPO_DIR/interpreter/strada-interp" main.strada 2>&1)" = "$t31_want" ] || { t31_ok=0; t31_why="$t31_why; VM"; }
fi
unset STRADA_MODULE_CACHE_DIR
[ $t31_ok -eq 1 ] && pass "a unit without main() that reopens another unit's package keeps its additions" || fail "a unit without main() that reopens another unit's package keeps its additions" "$t31_why $(grep -m2 -i 'error' "$WORK/t31.log")"
cd "$WORK/proj"

# --- T32: metadata with long lines read whole; module objects built in parallel
# The metadata readers look for line and field ends a window (256 characters)
# at a time: a line longer than that, and a "#dep" path longer than that,
# must come through whole. A module object is written under another name and
# renamed, so compiles running at the same time never read half of one.
t32_deep="$WORK/t32/$(printf 'd%.0s' $(seq 1 120))/$(printf 'e%.0s' $(seq 1 120))/$(printf 'f%.0s' $(seq 1 120))"
mkdir -p "$t32_deep" && cd "$t32_deep"
export STRADA_MODULE_CACHE_DIR="$WORK/t32cache"
t32_params=""; t32_sum="0"; t32_args=""
for t32_i in $(seq 1 60); do
    t32_params="$t32_params${t32_params:+, }int \$parameter_number_$t32_i"
    t32_sum="$t32_sum + \$parameter_number_$t32_i"
    t32_args="$t32_args${t32_args:+, }$t32_i"
done
{
    echo 'package Wide;'
    echo "func wide($t32_params) int { return $t32_sum; }"
    for t32_i in $(seq 1 40); do echo "func small_$t32_i(int \$v) int { return \$v + $t32_i; }"; done
} > Wide.strada
cat > User.strada <<EOF
package User;
use lib ".";
use Wide;
func total() int { return Wide::wide($t32_args) + Wide::small_40(2); }
EOF
cat > main.strada <<'EOF'
use lib ".";
use User;
func main() int { say(User::total()); return 0; }
EOF
t32_want="1872"
t32_ok=1; t32_why=""
t32_run() { "$STRADA" -O0 main.strada -o "$1" >>"$WORK/t32.log" 2>&1; [ "$(./"$1" 2>&1)" = "$t32_want" ]; }
# against Wide's object
"$STRADA" -O0 -M Wide.strada >>"$WORK/t32.log" 2>&1 && "$STRADA" -O0 -M User.strada >>"$WORK/t32.log" 2>&1 || { t32_ok=0; t32_why="objects did not build"; }
t32_run m_obj || { t32_ok=0; t32_why="$t32_why; against the object"; }
# against Wide's interface (User's compile writes it, the next one reads it)
rm -f ./*.o
"$STRADA" -O0 -M User.strada >>"$WORK/t32.log" 2>&1; rm -f User.o
ls "$WORK/t32cache/iface/"*_Wide_strada.smeta >/dev/null 2>&1 || { t32_ok=0; t32_why="$t32_why; no interface written"; }
"$STRADA" -O0 -M User.strada >>"$WORK/t32.log" 2>&1 && "$STRADA" -O0 -M Wide.strada >>"$WORK/t32.log" 2>&1
t32_run m_if || { t32_ok=0; t32_why="$t32_why; against the interface"; }
# a changed source drops the interface although its "#dep" path is long
sleep 1; sed -i 's/return \$v + 40;/return $v + 41;/' Wide.strada; rm -f ./*.o
"$STRADA" -O0 -M User.strada >>"$WORK/t32.log" 2>&1 && "$STRADA" -O0 -M Wide.strada >>"$WORK/t32.log" 2>&1
t32_want="1873"
t32_run m_chg || { t32_ok=0; t32_why="$t32_why; after a source change"; }
[ $t32_ok -eq 1 ] && pass "metadata lines and dependency paths longer than the read window" || fail "metadata lines and dependency paths longer than the read window" "$t32_why $(grep -m2 -i 'error' "$WORK/t32.log")"

mkdir -p "$WORK/t32p" && cd "$WORK/t32p"
t32_n=10
for t32_i in $(seq 1 $t32_n); do
    {
        echo "package Par$t32_i;"
        echo 'use lib ".";'
        for t32_j in $(seq 1 $t32_n); do [ "$t32_j" -ne "$t32_i" ] && echo "use Par$t32_j;"; done
        echo "func value() int { return $t32_i; }"
        t32_next=$(( t32_i % t32_n + 1 ))
        echo "func next_value() int { return Par$t32_next::value(); }"
    } > "Par$t32_i.strada"
done
{
    echo 'use lib ".";'
    for t32_i in $(seq 1 $t32_n); do echo "use Par$t32_i;"; done
    echo 'func main() int {'
    echo '    my int $t = 0;'
    for t32_i in $(seq 1 $t32_n); do echo "    \$t = \$t + Par$t32_i::value() * 100 + Par$t32_i::next_value();"; done
    echo '    say($t); return 0; }'
} > main.strada
t32_ok=1; t32_why=""
for t32_round in 1 2 3; do
    rm -f ./*.o
    [ "$t32_round" -eq 1 ] && rm -rf "$WORK/t32cache"
    t32_pids=""
    for t32_i in $(seq 1 $t32_n); do
        "$STRADA" -O0 -M "Par$t32_i.strada" >>"$WORK/t32p.$t32_i.log" 2>&1 &
        t32_pids="$t32_pids $!"
    done
    for t32_p in $t32_pids; do wait "$t32_p" || { t32_ok=0; t32_why="round $t32_round: a compile failed"; }; done
    [ "$(ls ./*.o 2>/dev/null | wc -l)" -eq "$t32_n" ] || { t32_ok=0; t32_why="$t32_why; round $t32_round: objects missing"; }
    [ -z "$(ls ./*.tmp 2>/dev/null)" ] || { t32_ok=0; t32_why="$t32_why; round $t32_round: temporary files left"; }
    "$STRADA" -O0 main.strada -o "m_par$t32_round" >>"$WORK/t32p.main.log" 2>&1
    [ "$(./m_par$t32_round 2>&1)" = "5555" ] || { t32_ok=0; t32_why="$t32_why; round $t32_round: program output"; }
done
unset STRADA_MODULE_CACHE_DIR
[ $t32_ok -eq 1 ] && pass "module objects built at the same time (cyclic uses, three rounds)" || fail "module objects built at the same time (cyclic uses, three rounds)" "$t32_why $(cat "$WORK"/t32p.*.log 2>/dev/null | grep -m3 -i 'error')"
cd "$WORK/proj"

# --- T33: a module compile stopped by a signal leaves no temporary object
# The driver writes NAME.o.<pid>.tmp and renames it. A C compiler that has
# created its output and then hangs stands for one that is interrupted
# half-way: after SIGTERM / SIGINT to the driver the temporary file must be
# gone and no object must exist.
mkdir -p "$WORK/t33" && cd "$WORK/t33"
printf 'package Slow;\nfunc v() int { return 1; }\n' > Slow.strada
cat > fakecc <<'FAKECC_EOF'
#!/bin/sh
# answers the driver's probes like the real compiler; a compile creates its
# output file and never finishes
out=""
prev=""
compile=0
for a in "$@"; do
    [ "$prev" = "-o" ] && out="$a"
    [ "$a" = "-c" ] && compile=1
    prev="$a"
done
if [ $compile -eq 1 ] && [ -n "$out" ] && [ "${out%.gch}" = "$out" ]; then
    : > "$out"
    echo $$ > "$(dirname "$0")/fakecc.pid"
    exec sleep 60
fi
exec cc "$@"
FAKECC_EOF
chmod +x fakecc
t33_ok=1; t33_why=""
for t33_sig in TERM INT; do
    rm -f fakecc.pid ./*.tmp Slow.o
    CC="$WORK/t33/fakecc" CCACHE_DISABLE=1 STRADA_PCH=0 "$STRADA" -O0 -M Slow.strada >"$WORK/t33.$t33_sig.log" 2>&1 &
    t33_pid=$!
    t33_i=0
    while [ ! -f fakecc.pid ] && [ $t33_i -lt 100 ]; do perl -e 'select(undef, undef, undef, 0.1)'; t33_i=$((t33_i + 1)); done
    if [ ! -f fakecc.pid ]; then t33_ok=0; t33_why="$t33_why; $t33_sig: the compile never started"; kill "$t33_pid" 2>/dev/null; continue; fi
    [ -n "$(ls ./*.tmp 2>/dev/null)" ] || { t33_ok=0; t33_why="$t33_why; $t33_sig: no temporary object while compiling"; }
    # ^C on a terminal reaches the compiler too (the driver waits for it);
    # `kill` reaches the driver alone, which must not wait
    kill -"$t33_sig" "$t33_pid" 2>/dev/null
    [ "$t33_sig" = INT ] && kill -INT "$(cat fakecc.pid)" 2>/dev/null
    t33_t=$SECONDS
    wait "$t33_pid" 2>/dev/null
    [ $((SECONDS - t33_t)) -lt 30 ] || { t33_ok=0; t33_why="$t33_why; $t33_sig: the driver waited for the compiler"; }
    kill "$(cat fakecc.pid)" 2>/dev/null
    [ -z "$(ls ./*.tmp 2>/dev/null)" ] || { t33_ok=0; t33_why="$t33_why; $t33_sig: temporary object left: $(ls ./*.tmp)"; }
    [ ! -e Slow.o ] || { t33_ok=0; t33_why="$t33_why; $t33_sig: an object appeared"; }
done
[ $t33_ok -eq 1 ] && pass "a module compile stopped by a signal leaves no temporary object" || fail "a module compile stopped by a signal leaves no temporary object" "$t33_why"
cd "$WORK/proj"

# --- T34: --deps writes a make dependency file with every module source the
# compile resolved: the ones the file names with `use` and the ones those
# use in turn, whether read from source, from an object or from a cached
# interface. make then rebuilds an object when a module two steps away
# changes.
mkdir -p "$WORK/t34/sub dir" && cd "$WORK/t34"
export STRADA_MODULE_CACHE_DIR="$WORK/t34cache"
printf 'package Leaf;\nfunc v() int { return 1; }\n' > "sub dir/Leaf.strada"
printf 'package Mid;\nuse lib "sub dir";\nuse Leaf;\nfunc v() int { return Leaf::v() + 10; }\n' > Mid.strada
printf 'package Top;\nuse lib ".";\nuse lib "sub dir";\nuse Mid;\nfunc v() int { return Mid::v() + 100; }\n' > Top.strada
printf 'use lib ".";\nuse lib "sub dir";\nuse Top;\nfunc main() int { say(Top::v()); return 0; }\n' > main.strada
t34_ok=1; t34_why=""
t34_has() { grep -qF -- "$2" "$1" || { t34_ok=0; t34_why="$t34_why; $3"; }; }
# from source (no objects yet), default file name
"$STRADA" -O0 -M --deps Top.strada >"$WORK/t34.log" 2>&1 || { t34_ok=0; t34_why="$t34_why; compile failed"; }
[ -f Top.d ] || { t34_ok=0; t34_why="$t34_why; no Top.d"; }
t34_has Top.d 'Top.o: Top.strada' "rule line"
t34_has Top.d 'Mid.strada' "direct module (source)"
t34_has Top.d 'sub\ dir/Leaf.strada' "module two steps away, path with a space escaped"
t34_has Top.d 'Leaf.strada:' "empty rule for a module source"
# against objects, into a named file
(cd "sub dir" && "$STRADA" -O0 -M Leaf.strada) >>"$WORK/t34.log" 2>&1
"$STRADA" -O0 -M Mid.strada >>"$WORK/t34.log" 2>&1
rm -f Top.o Top.d
"$STRADA" -O0 -M --deps=deps/top.mk Top.strada >>"$WORK/t34.log" 2>&1
[ -f deps/top.mk ] || { t34_ok=0; t34_why="$t34_why; no named file (its directory is made when missing)"; }
[ ! -e Top.d ] || { t34_ok=0; t34_why="$t34_why; default file written beside a named one"; }
t34_has deps/top.mk 'Mid.strada' "direct module (object)"
t34_has deps/top.mk 'Leaf.strada' "module two steps away (object)"
# a program, and make driven by the file
"$STRADA" -O0 --deps main.strada -o prog >>"$WORK/t34.log" 2>&1
t34_has prog.d 'prog: main.strada' "program rule"
t34_has prog.d 'Leaf.strada' "program: module two steps away"
[ "$(./prog 2>&1)" = "111" ] || { t34_ok=0; t34_why="$t34_why; program output"; }
cat > Makefile <<T34_MK
Top.o: Top.strada
	"$STRADA" -O0 -M --deps Top.strada
-include Top.d
T34_MK
"$STRADA" -O0 -M --deps Top.strada >>"$WORK/t34.log" 2>&1
make -q Top.o 2>/dev/null || { t34_ok=0; t34_why="$t34_why; not up to date after a build"; }
sleep 1; touch "sub dir/Leaf.strada"
make -q Top.o 2>/dev/null && { t34_ok=0; t34_why="$t34_why; a change two modules away did not make the object stale"; }
rm -f "sub dir/Leaf.strada"
make -n Top.o >/dev/null 2>&1 || { t34_ok=0; t34_why="$t34_why; make stops when a module source is removed"; }
unset STRADA_MODULE_CACHE_DIR
[ $t34_ok -eq 1 ] && pass "--deps lists every module source the compile resolved" || fail "--deps lists every module source the compile resolved" "$t34_why $(grep -m2 -i 'error' "$WORK/t34.log")"
cd "$WORK/proj"

# --- T35: function records of a module object are built on demand. Calls
# that need the record (variadic packing, a default parameter, a declared
# return type) must compile the same against the object as from source,
# also when the name reaches the compile through a file a module includes.
mkdir -p "$WORK/t35" && cd "$WORK/t35"
export STRADA_MODULE_CACHE_DIR="$WORK/t35cache"
cat > Lz.strada <<'T35_EOF'
package Lz;
func total(int ...@n) int { my int $s = 0; foreach my $v (@n) { $s = $s + $v; } return $s; }
func greet(str $who, str $how = "hello") str { return $how . " " . $who; }
func pair() array { my array @p = ("x", "y"); return @p; }
func count_of(int $n) int { return $n * 2; }
func via_include(int $a, int $b = 5) int { return $a + $b; }
func unused_one() int { return 1; }
T35_EOF
printf 'func inc_call() int { return Lz::via_include(1); }\n' > part.inc
cat > Mid2.strada <<'T35_EOF'
package Mid2;
use lib ".";
use Lz;
#include "part.inc"
func all() str {
    my array @two = (4, 5);
    my array @p = Lz::pair();
    my scalar $n = Lz::pair();
    return Lz::total(1, 2, 3) . " " . Lz::total(@two, 6) . " " . Lz::greet("a") . " " . Lz::greet("b", "hi")
        . " " . scalar(@p) . " " . $n . " " . Lz::count_of(4) . " " . ::inc_call();
}
T35_EOF
printf 'use lib ".";\nuse Mid2;\nuse Lz;\nfunc main() int { say(Mid2::all()); say(Lz::total(7, 8) . " " . Lz::greet("p")); return 0; }\n' > main.strada
t35_want="6 15 hello a hi b 2 2 8 6
15 hello p"
t35_ok=1; t35_why=""
# all from source
"$STRADA" -O0 main.strada -o p_src >"$WORK/t35.log" 2>&1
[ "$(./p_src 2>&1)" = "$t35_want" ] || { t35_ok=0; t35_why="from source: $(./p_src 2>&1 | head -2)"; }
# Lz as an object, Mid2 compiled against it
"$STRADA" -O0 -M Lz.strada >>"$WORK/t35.log" 2>&1
"$STRADA" -O0 -M -c Mid2.strada >>"$WORK/t35.log" 2>&1 || { t35_ok=0; t35_why="$t35_why; Mid2 did not compile against the object"; }
"$STRADA" -O0 main.strada -o p_obj >>"$WORK/t35.log" 2>&1
[ "$(./p_obj 2>&1)" = "$t35_want" ] || { t35_ok=0; t35_why="$t35_why; against objects: $(./p_obj 2>&1 | head -2)"; }
# a module read from source that uses the object (the object's records are
# then asked for from inside a sub-program)
rm -f Mid2.o
"$STRADA" -O0 main.strada -o p_mix >>"$WORK/t35.log" 2>&1
[ "$(./p_mix 2>&1)" = "$t35_want" ] || { t35_ok=0; t35_why="$t35_why; source module over an object: $(./p_mix 2>&1 | head -2)"; }
# the record of a function nothing names is not built, the others are
t35_c=$(ls Mid2*.c 2>/dev/null | head -1)
if [ -n "$t35_c" ]; then
    grep -q 'Lz_unused_one' "$t35_c" && { t35_ok=0; t35_why="$t35_why; a declaration for a function nothing names"; }
    grep -q 'Lz_via_include' "$t35_c" || { t35_ok=0; t35_why="$t35_why; no record for the function named in an included file"; }
else
    t35_ok=0; t35_why="$t35_why; no generated C kept"
fi
unset STRADA_MODULE_CACHE_DIR
[ $t35_ok -eq 1 ] && pass "imported function records built on demand" || fail "imported function records built on demand" "$t35_why $(grep -m2 -i 'error' "$WORK/t35.log")"

# --- T36: --deps lists files brought in with #include: by the file itself,
# by a file it includes, by a module read from source, and by the source of
# a module linked as an object (through the object's metadata).
mkdir -p "$WORK/t36/lib" "$WORK/t36/sub" && cd "$WORK/t36"
export STRADA_MODULE_CACHE_DIR="$WORK/t36cache"
printf 'func from_common() int { return 7; }\n#include "sub/deep.inc"\n' > common.inc
printf 'func from_deep() int { return 1; }\n' > sub/deep.inc
printf 'package Mod;\n#include "mod_part.inc"\nfunc val() int { return Mod::part() + 1; }\n' > lib/Mod.strada
printf 'func part() int { return 40; }\n' > lib/mod_part.inc
printf 'use lib "lib";\nuse Mod;\n#include "common.inc"\nfunc main() int { say(Mod::val() + from_common() + from_deep()); return 0; }\n' > main.strada
t36_ok=1; t36_why=""
"$STRADA" -O0 --deps main.strada -o m_src >>"$WORK/t36.log" 2>&1 || { t36_ok=0; t36_why="build from source"; }
[ "$(./m_src 2>&1)" = "49" ] || { t36_ok=0; t36_why="$t36_why; output"; }
for t36_f in common.inc sub/deep.inc lib/mod_part.inc; do
    grep -q "/$t36_f" m_src.d || { t36_ok=0; t36_why="$t36_why; $t36_f missing (source)"; }
done
"$STRADA" -O0 -M --deps lib/Mod.strada >>"$WORK/t36.log" 2>&1
grep -q '/lib/mod_part.inc' lib/Mod.d || { t36_ok=0; t36_why="$t36_why; the module's own .d"; }
"$STRADA" -O0 --deps=obj.d main.strada -o m_obj >>"$WORK/t36.log" 2>&1
[ "$(./m_obj 2>&1)" = "49" ] || { t36_ok=0; t36_why="$t36_why; output against the object"; }
grep -q '/lib/mod_part.inc' obj.d || { t36_ok=0; t36_why="$t36_why; mod_part.inc missing (object)"; }
# an included file that is gone (a library built elsewhere) is left out
mkdir -p gone && cp lib/Mod.strada gone/Gone.strada && sed -i 's/package Mod;/package Gone;/; s/Mod::part/Gone::part/' gone/Gone.strada && cp lib/mod_part.inc gone/
"$STRADA" -O0 -M gone/Gone.strada >>"$WORK/t36.log" 2>&1
rm -f gone/mod_part.inc
printf 'use lib "gone";\nuse Gone;\nfunc main() int { say(Gone::val()); return 0; }\n' > g.strada
"$STRADA" -O0 --deps g.strada -o g >>"$WORK/t36.log" 2>&1
[ "$(./g 2>&1)" = "41" ] && ! grep -q 'mod_part.inc' g.d || { t36_ok=0; t36_why="$t36_why; a missing include is listed"; }
unset STRADA_MODULE_CACHE_DIR
[ $t36_ok -eq 1 ] && pass "--deps lists #include'd files (own, nested, a source module's, an object's)" || fail "--deps lists #include'd files" "$t36_why $(grep -m2 -i 'error' "$WORK/t36.log")"

# --- T37: --deps-interfaces. A module the compile knew through its object
# is listed by the object's interface stamp, which changes only when the
# module's interface does: under make, a change inside a function body
# rebuilds that module alone, an interface change rebuilds its users (also
# the ones that reach it through another module).
if command -v make >/dev/null 2>&1; then
    mkdir -p "$WORK/t37" && cd "$WORK/t37"
    export STRADA_MODULE_CACHE_DIR="$WORK/t37cache"
    printf 'package A;\n#include "a_part.inc"\nfunc one() int { return 1; }\nfunc two() int { return A::one() + A::part(); }\n' > A.strada
    printf 'func part() int { return 1; }\n' > a_part.inc
    printf 'package B;\nuse lib ".";\nuse A;\nfunc three() int { return A::two() + 1; }\n' > B.strada
    printf 'package C;\nuse lib ".";\nuse B;\nfunc four() int { return B::three() + 1; }\n' > C.strada
    printf 'package D;\nfunc lonely() int { return 9; }\n' > D.strada
    printf 'use lib ".";\nuse C;\nuse D;\nfunc main() int { say(C::four() + D::lonely()); return 0; }\n' > main.strada
    printf 'package X;\nuse lib ".";\nuse Y;\nfunc x1() int { return 1; }\nfunc x2() int { return Y::y1() + 1; }\n' > X.strada
    printf 'package Y;\nuse lib ".";\nuse X;\nfunc y1() int { return X::x1() + 1; }\n' > Y.strada
    {
        # modules may use each other (X and Y do), so the objects are made
        # in passes until one rebuilds nothing
        printf 'MODS = A B C D X Y\nOBJS = $(MODS:%%=%%.o)\n'
        printf 'prog: main.strada objects\n\t%s -O0 main.strada -o prog\n' "$STRADA"
        printf '.PHONY: objects\nobjects:\n\t@n=0; while [ $$n -lt 8 ]; do : > rebuilt.flag; $(MAKE) -s $(OBJS) || exit 1; [ -s rebuilt.flag ] || break; n=$$((n+1)); done\n'
        printf '%%.o: %%.strada\n\t@echo "$@" >> build.log; echo x >> rebuilt.flag\n\t%s -O0 -M --deps-interfaces $<\n-include $(MODS:%%=%%.d)\n' "$STRADA"
    } > Makefile
    t37_ok=1; t37_why=""
    # $1 what, $2 the objects that must be rebuilt, $3 the program's output
    t37_step() {
        : > build.log
        make -s >>"$WORK/t37.log" 2>&1 || { t37_ok=0; t37_why="$t37_why; make failed ($1)"; }
        grep -q 'Circular' "$WORK/t37.log" && { t37_ok=0; t37_why="$t37_why; make reports a circular dependency ($1)"; }
        t37_got="$(sort -u build.log | tr '\n' ' ' | sed 's/ $//')"
        [ "$t37_got" = "$2" ] || { t37_ok=0; t37_why="$t37_why; $1: rebuilt [$t37_got], wanted [$2]"; }
        [ "$(./prog 2>&1)" = "$3" ] || { t37_ok=0; t37_why="$t37_why; $1: output $(./prog 2>&1)"; }
    }
    t37_step "first build" "A.o B.o C.o D.o X.o Y.o" "13"
    t37_step "nothing changed" "" "13"
    [ -f A.o.ifstamp ] && grep -q 'A.o.ifstamp' B.d && ! grep -q 'a_part.inc' B.d || { t37_ok=0; t37_why="$t37_why; B.d does not use A's stamp"; }
    sleep 1; sed -i 's/func one() int { return 1; }/func one() int { return 1 + 0; }/' A.strada
    t37_step "a body changed" "A.o" "13"
    sleep 1; sed -i 's/return 1; }/return 2; }/' a_part.inc
    t37_step "a body in an included file changed" "A.o" "14"
    sleep 1; echo 'func extra(int $n) int { return $n; }' >> A.strada
    t37_step "a function added" "A.o B.o C.o" "14"
    sleep 1; sed -i 's/A::two() + 1/A::two() + 2/' B.strada
    t37_step "a body of the middle module changed" "B.o" "15"
    sleep 1; sed -i 's/func three() int/func three(int ...@x) int/' B.strada
    t37_step "a signature changed" "B.o C.o" "15"
    sleep 1; touch D.strada
    t37_step "an unrelated module touched" "D.o" "15"
    t37_step "nothing changed" "" "15"
    # two modules that use each other
    sleep 1; sed -i 's/func x1() int { return 1; }/func x1() int { return 1 + 0; }/' X.strada
    t37_step "a body in a use cycle changed" "X.o" "15"
    sleep 1; echo 'func x3(str $s) str { return $s; }' >> X.strada
    t37_step "an interface in a use cycle changed" "X.o Y.o" "15"
    t37_step "nothing changed" "" "15"
    # a module compile that knows one module by its object and reads
    # another from source (it writes that one's interface): the object's
    # stamp for the first, the source for the second
    printf 'package F;\nfunc f() int { return 5; }\n' > F.strada
    printf 'package E;\nuse lib ".";\nuse A;\nuse F;\nfunc e() int { return A::one() + F::f(); }\n' > E.strada
    timeout 120 "$STRADA" -O0 -M --deps-interfaces E.strada >>"$WORK/t37.log" 2>&1 || { t37_ok=0; t37_why="$t37_why; a compile mixing an object and a source module failed or hung"; }
    grep -q 'A.o.ifstamp' E.d && grep -q 'F.strada' E.d || { t37_ok=0; t37_why="$t37_why; E.d: $(tr '\n' ' ' < E.d 2>/dev/null)"; }
    # a module known through an object that has no stamp (built without
    # the option) is listed by its source
    printf 'package G;\nfunc g() int { return 6; }\n' > G.strada
    "$STRADA" -O0 -M G.strada >>"$WORK/t37.log" 2>&1
    printf 'package H;\nuse lib ".";\nuse G;\nfunc h() int { return G::g(); }\n' > H.strada
    "$STRADA" -O0 -M --deps-interfaces H.strada >>"$WORK/t37.log" 2>&1
    grep -q 'G.strada' H.d && ! grep -q 'G.o.ifstamp' H.d || { t37_ok=0; t37_why="$t37_why; H.d names a stamp that does not exist: $(tr '\n' ' ' < H.d 2>/dev/null)"; }
    # plain --deps still lists sources
    "$STRADA" -O0 -M --deps=plain.d B.strada >>"$WORK/t37.log" 2>&1
    grep -q 'A.strada' plain.d && ! grep -q 'ifstamp' plain.d || { t37_ok=0; t37_why="$t37_why; plain --deps changed"; }
    unset STRADA_MODULE_CACHE_DIR
    [ $t37_ok -eq 1 ] && pass "--deps-interfaces: body changes rebuild one object, interface changes the users" || fail "--deps-interfaces" "$t37_why"
else
    echo "skip - make is not installed (T37)"
fi
cd "$WORK/proj"

# --- T38: a static library built over module objects keeps them. The
# archive bundles the objects as members, and the linker takes a member
# only when something refers to a symbol of it: a module the library
# reaches through `use` alone (a plugin that registers itself in a BEGIN
# block, a class reached by method dispatch) was left out of the program.
# The library's own unit is built with --archive-unit and refers to one
# function of each object.
mkdir -p "$WORK/t38" && cd "$WORK/t38"
printf 'package Reg;\nour hash %%names;\nfunc add(str $n) void { $names{$n} = 1; }\nfunc list() str { return join(",", sort(keys(%%names))); }\n' > Reg.strada
printf 'package Plug;\nuse lib ".";\nuse Reg;\nBEGIN { Reg::add("plug"); }\nfunc unused() int { return 1; }\n' > Plug.strada
printf 'use lib ".";\nuse Reg;\nuse Plug;\npackage Bundle;\nfunc names() str { return Reg::list(); }\n' > Bundle.strada
printf 'use lib ".";\nimport_archive "Bundle.a";\nfunc main() int { say("[" . Bundle::names() . "]"); return 0; }\n' > t38main.strada
t38_ok=1; t38_why=""
"$STRADA" -O0 -M Reg.strada >"$WORK/t38.log" 2>&1 && "$STRADA" -O0 -M Plug.strada >>"$WORK/t38.log" 2>&1 || { t38_ok=0; t38_why="module objects"; }
"$STRADA" -O0 --static-lib Bundle.strada -o Bundle.a >>"$WORK/t38.log" 2>&1 || { t38_ok=0; t38_why="$t38_why; archive"; }
mkdir -p "$WORK/t38/host" && cp Bundle.a t38main.strada "$WORK/t38/host/" && cd "$WORK/t38/host"
got=$("$STRADA" -O0 -o t38main t38main.strada >>"$WORK/t38.log" 2>&1 && ./t38main 2>&1)
[ "$got" = "[plug]" ] || { t38_ok=0; t38_why="$t38_why; over objects got '$got'"; }
cd "$WORK/t38"
got=$("$STRADA" -O0 --no-use-artifacts --static-lib Bundle.strada -o "$WORK/t38/host/Bundle.a" >>"$WORK/t38.log" 2>&1 && cd "$WORK/t38/host" && "$STRADA" -O0 -o t38src t38main.strada >>"$WORK/t38.log" 2>&1 && ./t38src 2>&1)
[ "$got" = "[plug]" ] || { t38_ok=0; t38_why="$t38_why; from source got '$got'"; }
[ $t38_ok -eq 1 ] && pass "a static library over module objects keeps every module" || fail "static library over module objects" "$t38_why: $(tail -3 "$WORK/t38.log")"
cd "$WORK/proj"

# --- T39: a module object that calls a function of a module it does not
# name gets a warning. Such a call is compiled as a call to a function the
# program will supply, with the arguments as written: the pairs meant for a
# `hash %p` parameter are not packed. It worked when the program was
# compiled as a whole and went wrong, silently, as an object.
mkdir -p "$WORK/t39" && cd "$WORK/t39"
printf 'package Opt;\nfunc pick(scalar $r, hash %%p) str { return "class=" . ($p{"class"} // "none"); }\n' > Opt.strada
printf 'package Caller;\nfunc go() str {\n    my str $a = Opt::pick(undef, "class" => "X");\n    return Opt::pick(undef, "class" => "Y");\n}\n' > Caller.strada
printf 'use lib ".";\nuse Opt;\nuse Caller;\nfunc main() int { say(Caller::go()); return 0; }\n' > t39main.strada
t39_ok=1; t39_why=""
"$STRADA" -O0 -M Opt.strada >"$WORK/t39.log" 2>&1 || { t39_ok=0; t39_why="Opt object"; }
out=$("$STRADA" -O0 -M -L . Caller.strada 2>&1)
n=$(printf '%s\n' "$out" | grep -c "Caller.strada:3: warning: call to 'Opt::pick', which this file does not declare: add .use Opt;.")
[ "$n" = "1" ] || { t39_ok=0; t39_why="$t39_why; warning at the first call: $n ($out)"; }
n=$(printf '%s\n' "$out" | grep -c "warning: call to")
[ "$n" = "1" ] || { t39_ok=0; t39_why="$t39_why; one warning per function, got $n"; }
# with the use line: no warning, and the object build gives the right answer
printf 'package Caller;\nuse lib ".";\nuse Opt;\nfunc go() str {\n    my str $a = Opt::pick(undef, "class" => "X");\n    return Opt::pick(undef, "class" => "Y");\n}\n' > Caller.strada
out=$("$STRADA" -O0 -M Caller.strada 2>&1)
[ -z "$out" ] || { t39_ok=0; t39_why="$t39_why; output with the use line: $out"; }
got=$("$STRADA" -O0 -o t39main t39main.strada >>"$WORK/t39.log" 2>&1 && ./t39main 2>&1)
[ "$got" = "class=Y" ] || { t39_ok=0; t39_why="$t39_why; got '$got'"; }
# an extern declaration also silences it
printf 'package Caller;\nextern func Opt::pick(scalar $r, hash %%p) str;\nfunc go() str {\n    return Opt::pick(undef, "class" => "Y");\n}\n' > Caller.strada
out=$("$STRADA" -O0 -M Caller.strada 2>&1)
[ -z "$out" ] || { t39_ok=0; t39_why="$t39_why; output with the extern declaration: $out"; }
# ... and the declaration's `hash %p` takes the rest of the arguments
got=$("$STRADA" -O0 -o t39ext t39main.strada >>"$WORK/t39.log" 2>&1 && ./t39ext 2>&1)
[ "$got" = "class=Y" ] || { t39_ok=0; t39_why="$t39_why; through the extern declaration got '$got'"; }
# a program compiled as a whole says nothing new
printf 'package Caller;\nfunc go() str {\n    return Opt::pick(undef, "class" => "Y");\n}\n' > Caller.strada
rm -f "$WORK/t39/Caller.o" "$WORK/t39/Opt.o"
out=$("$STRADA" -O0 -o t39whole t39main.strada 2>&1; ./t39whole 2>&1)
[ "$out" = "class=Y" ] || { t39_ok=0; t39_why="$t39_why; whole program: $out"; }
[ $t39_ok -eq 1 ] && pass "a module object warns about a call to a module it does not name" || fail "undeclared call warning" "$t39_why"
cd "$WORK/proj"

# --- T40: a module object of a package with functions `port` and `_port`:
# the qualified alias of `port` (Pkg__port) had the C name of `_port`
# ("redefinition of 'UnderName__port'" from gcc).
mkdir -p "$WORK/t40" && cd "$WORK/t40"
printf 'package UnderName;\nfunc port(scalar $self, scalar ...@v) scalar { return UnderName::_port($self, @v); }\nfunc _port(scalar $self, scalar ...@v) scalar { return 7; }\n' > UnderName.strada
printf 'use lib ".";\nuse UnderName;\nfunc main() int { say(UnderName::port(1) . UnderName::_port(1)); return 0; }\n' > t40main.strada
t40_ok=1; t40_why=""
"$STRADA" -O0 -M UnderName.strada > "$WORK/t40.log" 2>&1 || { t40_ok=0; t40_why="module object did not build: $(head -2 "$WORK/t40.log")"; }
got=$("$STRADA" -O0 -o t40main t40main.strada >>"$WORK/t40.log" 2>&1 && ./t40main 2>&1)
[ "$got" = "77" ] || { t40_ok=0; t40_why="$t40_why; got '$got'"; }
[ $t40_ok -eq 1 ] && pass "a module with functions port and _port builds as an object" || fail "port/_port module object" "$t40_why"
cd "$WORK/proj"

# --- T41: names inside packages. `func main` in a package is PKG::main when
# the program has its own; a function declared by its C name (P_M_cname in
# package P::M) is P::M::cname in a `use`d module too; a bare call, \&f and
# an imported name inside a package are that package's, not package main's.
# From source, through objects, and in the VM.
mkdir -p "$WORK/t41" && cp -r "$SCRIPT_DIR/t41/." "$WORK/t41/" && cd "$WORK/t41"
cat > want <<'EOT'
m1:2,3 m4: m5:6 module module module module hid 8 2 3
m1:2,3
m8:9
8 4 99
meth 1
module MAIN MAIN loc
loc-main a loc loc; loc-main again loc loc
EOT
t41_ok=1; t41_why=""
"$STRADA" -O0 -L . -o t41src main.strada > "$WORK/t41.log" 2>&1 && ./t41src > got 2>&1
diff want got > d.txt 2>&1 || { t41_ok=0; t41_why="from source: $(head -4 d.txt)"; }
if [ -x "$REPO_DIR/interpreter/strada-interp" ]; then
    "$REPO_DIR/interpreter/strada-interp" -L . main.strada > gotvm 2>&1
    diff want gotvm > d.txt 2>&1 || { t41_ok=0; t41_why="$t41_why; VM: $(head -4 d.txt)"; }
fi
{ "$STRADA" -O0 -M -L . P/M.strada && "$STRADA" -O0 -M -L . Imp.strada; } >> "$WORK/t41.log" 2>&1 && [ -f P/M.o ] || { t41_ok=0; t41_why="$t41_why; objects did not build"; }
"$STRADA" -O0 -L . -o t41obj main.strada >> "$WORK/t41.log" 2>&1 && ./t41obj > gotobj 2>&1
diff want gotobj > d.txt 2>&1 || { t41_ok=0; t41_why="$t41_why; through objects: $(head -4 d.txt)"; }
[ $t41_ok -eq 1 ] && pass "main, C-named and bare names inside packages" || fail "names inside packages" "$t41_why: $(tail -3 "$WORK/t41.log")"
cd "$WORK/proj"

# --- T42: constants and enums of a `use`d module by their qualified names,
# a file-level name of the module that is a function of the program, and
# wantarray in a function of a module object / archive / shared library
# (it always said scalar). From source, through each artifact, and in the VM.
mkdir -p "$WORK/t42" && cd "$WORK/t42"
cat > Cc.strada <<'EOT'
package Cc;
const int LIMIT = 42;
const str NAME = "n";
enum Color { RED = 3, GREEN }
my $hidden = 6;
func ctx() { return wantarray() ? "list" : "scalar"; }
func hid() { return $hidden; }
EOT
cat > t42main.strada <<'EOT'
use lib ".";
use Cc;
enum Color { RED = 8 }
func hidden() { return 7; }
func n { return $_[0]; }
func main() int {
    my @c = Cc::ctx(); my $s = Cc::ctx(); my $t = "";
    foreach my $e (Cc::ctx()) { $t = $e; }
    say(join(" ", Cc::LIMIT, Cc::NAME, Cc::Color::GREEN, Color::RED, $c[0], $s, $t, [Cc::ctx()]->[0], n(Cc::ctx()), hidden(), Cc::hid()));
    return 0;
}
EOT
t42_ok=1; t42_why=""; want="42 n 4 8 list scalar list list list 7 6"
t42_try() { [ "$2" = "$want" ] || { t42_ok=0; t42_why="$t42_why; $1: '$(echo "$2" | head -2)'"; }; }
t42_try "from source" "$("$STRADA" -O0 -o t42a t42main.strada 2>&1 && ./t42a 2>&1)"
[ -x "$REPO_DIR/interpreter/strada-interp" ] && t42_try "VM" "$("$REPO_DIR/interpreter/strada-interp" t42main.strada 2>&1)"
"$STRADA" -O0 -M Cc.strada > "$WORK/t42.log" 2>&1
t42_try "object" "$("$STRADA" -O0 -o t42b t42main.strada 2>&1 && ./t42b 2>&1)"
sed 's/^use Cc;/import_object "Cc.o";/' t42main.strada > t42o.strada
t42_try "import_object" "$("$STRADA" -O0 -o t42c t42o.strada 2>&1 && ./t42c 2>&1)"
rm -f Cc.o
"$STRADA" -O0 --static-lib -o Cc.a Cc.strada >> "$WORK/t42.log" 2>&1
sed 's/^use Cc;/import_archive "Cc.a";/' t42main.strada > t42r.strada
t42_try "import_archive" "$("$STRADA" -O0 -o t42d t42r.strada 2>&1 && ./t42d 2>&1)"
"$STRADA" -O0 --shared -o Cc.so Cc.strada >> "$WORK/t42.log" 2>&1
sed 's/^use Cc;/import_lib "Cc.so";/' t42main.strada > t42l.strada
t42_try "import_lib" "$("$STRADA" -O0 -o t42e t42l.strada 2>&1 && ./t42e 2>&1)"
[ $t42_ok -eq 1 ] && pass "qualified constants of a module, wantarray in prebuilt units" || fail "module constants / wantarray" "$t42_why"

# --- T43: closures of a `use`d module outside its functions (BEGIN, END, a
# file-level initializer) see the module's file-level `my` variables. It was
# "undefined variable" when compiled from source.
mkdir -p "$WORK/t43" && cd "$WORK/t43"
cat > Clo.strada <<'EOT'
package Clo;
my $spec = 5;
my $tab;
my $init = func { return $spec . "i"; };
BEGIN { $tab = { "f" => func { return $spec . "b"; } }; }
END { my $e = func { say("end " . $spec); }; $e->(); }
func get() { $spec = 6; return $tab->{"f"}->() . $init->(); }
EOT
cat > t43main.strada <<'EOT'
use lib ".";
use Clo;
my $spec = "main's";
func main() int { say(Clo::get() . " " . $spec); return 0; }
EOT
t43_ok=1; t43_why=""; want="$(printf "6b6i main's\nend 6")"
t43_try() { [ "$2" = "$want" ] || { t43_ok=0; t43_why="$t43_why; $1: '$(echo "$2" | head -2)'"; }; }
t43_try "from source" "$("$STRADA" -O0 -o t43a t43main.strada 2>&1 && ./t43a 2>&1)"
[ -x "$REPO_DIR/interpreter/strada-interp" ] && t43_try "VM" "$("$REPO_DIR/interpreter/strada-interp" t43main.strada 2>&1)"
"$STRADA" -O0 -M Clo.strada > "$WORK/t43.log" 2>&1
t43_try "object" "$("$STRADA" -O0 -o t43b t43main.strada 2>&1 && ./t43b 2>&1)"
[ $t43_ok -eq 1 ] && pass "closures in a module's BEGIN / END / initializers see its variables" || fail "closures outside a module's functions" "$t43_why"
cd "$WORK/proj"

# --- T44: a module under `use lib` wins over the standard library's module of
# the same name, on both backends (the VM took the standard one).
mkdir -p "$WORK/t44/mine/Text" && cd "$WORK/t44"
printf 'package Text::Abbrev;\nfunc who() str { return "mine"; }\n' > mine/Text/Abbrev.strada
printf 'use lib "%s";\nuse Text::Abbrev;\nuse Text::Tabs qw(expand);\nfunc main() int { say(Text::Abbrev::who() . length(expand("\\t"))); return 0; }\n' "$WORK/t44/mine" > t44main.strada
t44c="$("$STRADA" -O0 -o t44a t44main.strada 2>&1 && ./t44a 2>&1)"; t44v=mine8
[ -x "$REPO_DIR/interpreter/strada-interp" ] && t44v="$("$REPO_DIR/interpreter/strada-interp" t44main.strada 2>&1)"
[ "$t44c" = mine8 ] && [ "$t44v" = mine8 ] && pass "\`use lib\` comes before the standard library" || fail "use lib order" "compiled: $t44c, VM: $t44v"
cd "$WORK/proj"

# --- T45: __FILE__ in a module is the module's file, from source, through its
# object and in the VM (from source it was the program's).
mkdir -p "$WORK/t45/lib/A" && cd "$WORK/t45"
printf 'package A::B;\nour $here = __FILE__;\nfunc f() str { return __FILE__ . "+" . $here; }\n' > lib/A/B.strada
printf 'use lib "lib";\nuse A::B;\nfunc main() int { say(A::B::f() . "+" . __FILE__); return 0; }\n' > t45main.strada
t45w="lib/A/B.strada+lib/A/B.strada+t45main.strada"; t45v="$t45w"
t45s="$("$STRADA" -O0 -o t45a t45main.strada 2>&1 && ./t45a 2>&1)"
[ -x "$REPO_DIR/interpreter/strada-interp" ] && t45v="$("$REPO_DIR/interpreter/strada-interp" t45main.strada 2>&1)"
"$STRADA" -O0 -M lib/A/B.strada > "$WORK/t45.log" 2>&1
t45o="$("$STRADA" -O0 -o t45b t45main.strada 2>&1 && ./t45b 2>&1)"
[ "$t45s" = "$t45w" ] && [ "$t45v" = "$t45w" ] && [ "$t45o" = "$t45w" ] && pass "__FILE__ names the file it is written in" || fail "__FILE__ in a module" "source: $t45s, object: $t45o, VM: $t45v"
cd "$WORK/proj"

# --- T46: a file-level `my` of a module calls the module's own function
# ("undefined function" when compiled; with a function of that name in the
# program, that one was called).
mkdir -p "$WORK/t46/lib" && cd "$WORK/t46"
printf 'package Dur;\nfunc hour { return 3600; }\nprivate func two() int { return 2; }\nmy $day = 24 * hour();\nmy @l = (hour(), two());\nmy $f = func () { return hour() + two(); };\nfunc show() { return join(",", $day, @l, $f->()); }\n' > lib/Dur.strada
printf 'use lib "lib";\nuse Dur;\nfunc hour { return 1; }\nfunc main() int { say(Dur::show()); return 0; }\n' > t46main.strada
t46w="86400,3600,2,3602"; t46v="$t46w"
t46s="$("$STRADA" -O0 -o t46a t46main.strada 2>&1 && ./t46a 2>&1)"
[ -x "$REPO_DIR/interpreter/strada-interp" ] && t46v="$("$REPO_DIR/interpreter/strada-interp" t46main.strada 2>&1)"
"$STRADA" -O0 -M lib/Dur.strada > "$WORK/t46.log" 2>&1
t46o="$("$STRADA" -O0 -o t46b t46main.strada 2>&1 && ./t46b 2>&1)"
[ "$t46s" = "$t46w" ] && [ "$t46v" = "$t46w" ] && [ "$t46o" = "$t46w" ] && pass "a module's file-level initializer calls the module's functions" || fail "functions in a module's file-level initializer" "source: $t46s, object: $t46o, VM: $t46v"
cd "$WORK/proj"

# --- T47: two modules with file-level variables of the same name: a BEGIN or
# END block, or an initializer, sees those of its own file (the VM took the
# other module's).
mkdir -p "$WORK/t47/lib" && cd "$WORK/t47"
printf 'package Aa;\nmy %%c;\nmy @l;\nmy $n = 1;\nmy $m = $n + 1;\nfunc put($k) { $c{$k} = 1; push(@l, $k); $n++; return; }\nfunc show() { return join(",", sort(keys(%%c))) . "|" . join(",", @l) . "|$n|" . $m; }\nuse Bb ();\n' | sed 's/|$n|" . $m/|" . $n . "|" . $m/' > lib/Aa.strada
printf 'package Bb;\nmy %%c;\nmy @l = (7);\nmy $n = 5;\nmy $m = $n + 1;\nuse Aa;\nfunc show() { return join(",", sort(keys(%%c))) . "|" . join(",", @l) . "|" . $n . "|" . $m; }\nBEGIN { Aa::put("x"); $c{"b"} = 1; %%c = (); $c{"d"} = 1; push(@l, 8); $n += 2; my $f = func { push(@l, 9); $n++; }; $f->(); Aa::put("y"); }\nEND { $n = 0; @l = (); say(Aa::show(), " ", Bb::show()); }\n' > lib/Bb.strada
printf 'use lib "lib";\nuse Aa;\nuse Bb;\nfunc main() int { say(Aa::show(), " ", Bb::show()); return 0; }\n' > t47main.strada
t47w="x,y|x,y|3|2 d|7,8,9|8|6
x,y|x,y|3|2 d||0|6"; t47v="$t47w"
t47s="$("$STRADA" -O0 -o t47a t47main.strada 2>&1 && ./t47a 2>&1)"
[ -x "$REPO_DIR/interpreter/strada-interp" ] && t47v="$("$REPO_DIR/interpreter/strada-interp" t47main.strada 2>&1)"
[ "$t47s" = "$t47w" ] && [ "$t47v" = "$t47w" ] && pass "BEGIN and END blocks see their own file's variables" || fail "file-level names in BEGIN / END blocks" "compiled: $t47s, VM: $t47v"
cd "$WORK/proj"

# --- Summary --------------------------------------------------------------
echo
echo "===== $((PASS + FAIL)) tests, $PASS passed, $FAIL failed ====="
[ "$FAIL" -eq 0 ]
