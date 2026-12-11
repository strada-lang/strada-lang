#!/bin/bash
#
# A program that loads libraries links with -rdynamic. At -O2 it links the
# runtime's native code (runtime/strada_runtime_native.o, strada_runtime.o
# without its LTO bitcode), so the LTO link does not recompile the whole
# exported runtime (2026-12-11). Checks:
#   - an import_lib host at -O2 links strada_runtime_native.o and runs;
#   - the same host at -O0 and an ordinary program at -O2 link
#     strada_runtime.o.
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
fail() { echo "FAIL: $*"; exit 1; }
cd "$WORK"

cat > NLib.strada <<'S'
package NLib;
func twice(int $x) int { return $x * 2; }
S
cat > host.strada <<S
use lib "$WORK";
import_lib "NLib.so";
func main() int {
    say("twice " . NLib::twice(21));
    return 0;
}
S
cat > plain.strada <<'S'
func main() int { say("plain"); return 0; }
S

"$STRADA" --shared NLib.strada -o NLib.so > lib.log 2>&1 || fail "library build: $(cat lib.log)"

# link_line LOG: the final link command of a -v build
link_line() { grep -E '^\$ (ccache )?[^ ]*cc .* -o ' "$1" | grep -v ' -c ' | tail -1; }

"$STRADA" -O2 -v -o host host.strada > h2.log 2>&1 || fail "host -O2 build: $(cat h2.log)"
l=$(link_line h2.log)
echo "$l" | grep -q -- '-rdynamic' || fail "host -O2 not linked -rdynamic: $l"
echo "$l" | grep -q 'strada_runtime_native\.o' || fail "host -O2 did not link the native runtime: $l"
[ "$(./host)" = "twice 42" ] || fail "host -O2 output: $(./host 2>&1)"
echo "PASS import_lib host at -O2 links strada_runtime_native.o"

"$STRADA" -O0 -v -o host0 host.strada > h0.log 2>&1 || fail "host -O0 build: $(cat h0.log)"
l=$(link_line h0.log)
echo "$l" | grep -q 'strada_runtime\.o' || fail "host -O0 link: $l"
[ "$(./host0)" = "twice 42" ] || fail "host -O0 output"
echo "PASS import_lib host at -O0 links strada_runtime.o"

"$STRADA" -O2 -v -o plain plain.strada > p2.log 2>&1 || fail "plain -O2 build: $(cat p2.log)"
l=$(link_line p2.log)
echo "$l" | grep -q 'strada_runtime\.o' || fail "plain -O2 link: $l"
echo "$l" | grep -q 'strada_runtime_native' && fail "plain -O2 linked the native runtime: $l"
[ "$(./plain)" = "plain" ] || fail "plain output"
echo "PASS ordinary program at -O2 links strada_runtime.o (LTO)"
echo "ALL PASS"
