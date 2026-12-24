#!/bin/bash
#
# strada-fmt, strada-lint and strada-lsp (2026-12-24).
#   fmt:  the sample is reformatted as fmt.expected says; a second pass
#         changes nothing; --check / -w / standard input; the formatted
#         sample and several library files compile to the same C as before
#   lint: the sample's findings are lint.expected (one of each rule, the
#         compiler's diagnostics, the ignore comments); options; exit status
#   lsp:  a session driven by lsp_client.pl (needs perl): capabilities,
#         diagnostics on open and on edit, symbols, definitions (file,
#         module, nested package), hover, completion, formatting, shutdown
#
# The tools are built here (at -O0), so this does not need `make tools`.
# Usage: run.sh [--update]   (rewrites the .expected files)
# Exits non-zero on any failure.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
UPDATE=0
[ "${1:-}" = "--update" ] && UPDATE=1
if [ ! -x "$STRADA" ]; then
    echo "Build strada first (run 'make' in $REPO_DIR)" >&2
    exit 2
fi
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
PASS=0; FAILED=0
pass() { PASS=$((PASS + 1)); echo "ok - $1"; }
fail() { FAILED=$((FAILED + 1)); echo "FAIL - $1 ${2:-}"; }
# compare $2 (a file) with the expected file $1
expect() {
    if [ $UPDATE -eq 1 ]; then cp "$2" "$SCRIPT_DIR/$1"; fi
    if diff -u "$SCRIPT_DIR/$1" "$2" > "$WORK/diff.txt" 2>&1; then pass "$3"; else fail "$3" "$(head -20 "$WORK/diff.txt")"; fi
}

cd "$REPO_DIR"
for tool in strada-fmt strada-lint strada-lsp; do
    if ! "$STRADA" -O0 "tools/$tool.strada" -o "$WORK/$tool" > "$WORK/build.log" 2>&1; then
        fail "build $tool" "$(tail -5 "$WORK/build.log")"
    fi
done
if [ $FAILED -gt 0 ]; then echo "tools_test: $PASS passed, $FAILED failed"; exit 1; fi
FMT="$WORK/strada-fmt"; LINT="$WORK/strada-lint"; LSP="$WORK/strada-lsp"

# ---------------------------------------------------------------- formatter
"$FMT" "$SCRIPT_DIR/fmt_input.strada" > "$WORK/fmt.out" 2> "$WORK/fmt.err"
expect fmt.expected "$WORK/fmt.out" "fmt: the sample"
"$FMT" "$WORK/fmt.out" > "$WORK/fmt2.out" 2>/dev/null
cmp -s "$WORK/fmt.out" "$WORK/fmt2.out" && pass "fmt: a second pass changes nothing" || fail "fmt: a second pass changes nothing"
"$FMT" - < "$SCRIPT_DIR/fmt_input.strada" > "$WORK/fmt3.out" 2>/dev/null
cmp -s "$WORK/fmt.out" "$WORK/fmt3.out" && pass "fmt: standard input" || fail "fmt: standard input"
cp "$SCRIPT_DIR/fmt_input.strada" "$WORK/a.strada"; cp "$WORK/fmt.out" "$WORK/b.strada"
"$FMT" --check "$WORK/a.strada" "$WORK/b.strada" > "$WORK/check.out" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(cat "$WORK/check.out")" = "$WORK/a.strada" ] && pass "fmt: --check lists what would change, exit 1" || fail "fmt: --check" "rc=$rc $(cat "$WORK/check.out")"
"$FMT" --check "$WORK/b.strada" > /dev/null 2>&1; rc=$?
[ $rc -eq 0 ] && pass "fmt: --check exit 0 when nothing would change" || fail "fmt: --check clean" "rc=$rc"
"$FMT" -w "$WORK/a.strada" && cmp -s "$WORK/a.strada" "$WORK/fmt.out" && [ -z "$(ls "$WORK"/*.tmp 2>/dev/null)" ] && pass "fmt: -w rewrites in place" || fail "fmt: -w"
"$FMT" -i 2 "$SCRIPT_DIR/fmt_input.strada" | grep -q '^  if (\$self' && pass "fmt: --indent" || fail "fmt: --indent"
"$FMT" "$WORK/missing.strada" > /dev/null 2>&1; [ $? -eq 2 ] && pass "fmt: unreadable file is exit 2" || fail "fmt: unreadable file"
# formatting changes no token: same generated C (line numbers aside)
fmt_same=1; fmt_n=0
for f in "$SCRIPT_DIR/ws/app.strada" lib/JSON/PS.strada lib/Getopt/Long.strada lib/XML.strada examples/test_switch.strada examples/array_ops.strada tools/stradadoc.strada; do
    "$FMT" "$f" > "$WORK/sem.strada" 2>/dev/null || { fmt_same=0; echo "format failed: $f"; continue; }
    ./stradac "$f" "$WORK/sa.c" > /dev/null 2>&1; ra=$?
    ./stradac "$WORK/sem.strada" "$WORK/sb.c" > /dev/null 2>&1; rb=$?
    [ $ra -eq $rb ] || { fmt_same=0; echo "compile status differs: $f"; continue; }
    [ $ra -eq 0 ] || continue
    fmt_n=$((fmt_n + 1))
    cmp -s <(sed 's/[0-9]\+/N/g; s|[A-Za-z0-9_./-]*\.strada|F|g' "$WORK/sa.c") <(sed 's/[0-9]\+/N/g; s|[A-Za-z0-9_./-]*\.strada|F|g' "$WORK/sb.c") || { fmt_same=0; echo "C differs: $f"; }
done
[ $fmt_same -eq 1 ] && [ $fmt_n -ge 5 ] && pass "fmt: formatted files compile to the same C ($fmt_n files)" || fail "fmt: same C" "compared $fmt_n"

# ------------------------------------------------------------------- linter
cp "$SCRIPT_DIR/lint_input.strada" "$WORK/lint_input.strada"
( cd "$WORK" && "$LINT" --strada "$STRADA" lint_input.strada > lint.out 2>&1; echo "exit $?" >> lint.out )
expect lint.expected "$WORK/lint.out" "lint: the sample, with the compiler's diagnostics"
( cd "$WORK" && "$LINT" --no-compiler --disable empty-catch,self-assignment lint_input.strada > lint2.out 2>&1 )
! grep -q 'empty-catch\|self-assignment\|\[compiler\]' "$WORK/lint2.out" && grep -q 'bare-interpolation' "$WORK/lint2.out" && pass "lint: --disable and --no-compiler" || fail "lint: --disable"
printf 'func main() int {  \n\tmy int $n = 1;\n    sys::exit($n);\n    return 0;\n}\n' > "$WORK/style.strada"
( cd "$WORK" && "$LINT" --no-compiler style.strada > style1.out 2>&1; echo "exit $?" >> style1.out; "$LINT" --no-compiler --style --max-line 10 style.strada > style2.out 2>&1 )
[ "$(cat "$WORK/style1.out")" = "exit 0" ] && [ "$(grep -c 'style:' "$WORK/style2.out")" -eq 7 ] && pass "lint: style rules only with --style" || fail "lint: --style" "$(cat "$WORK/style1.out" "$WORK/style2.out")"
"$LINT" --list-rules | grep -q '^bare-interpolation' && pass "lint: --list-rules" || fail "lint: --list-rules"
"$LINT" -q --no-compiler "$WORK/lint_input.strada" > "$WORK/q.out" 2>&1; rc=$?
[ $rc -eq 1 ] && [ ! -s "$WORK/q.out" ] && pass "lint: --quiet prints nothing, exit 1" || fail "lint: --quiet" "rc=$rc"
"$LINT" --no-compiler lib/XML.strada lib/HTML.strada lib/HTTP/Server.strada lib/WebSocket.strada lib/IO/Select.strada lib/Strada/Source.strada lib/Strada/Format.strada lib/Strada/Lint.strada tools/strada-fmt.strada tools/strada-lint.strada tools/strada-lsp.strada > "$WORK/own.out" 2>&1; rc=$?
[ $rc -eq 0 ] && pass "lint: the tools' own sources are clean" || fail "lint: own sources" "$(head -5 "$WORK/own.out")"

# ---------------------------------------------------------- language server
if command -v perl > /dev/null 2>&1 && perl -MJSON::PP -MIPC::Open2 -e 1 2>/dev/null; then
    cp -r "$SCRIPT_DIR/ws" "$WORK/ws"
    printf '#!/bin/sh\nexec "%s" --strada "%s" --builtins "%s"\n' "$LSP" "$STRADA" "$REPO_DIR/docs/BUILTIN_FUNCTIONS.md" > "$WORK/lsp.sh"
    chmod +x "$WORK/lsp.sh"
    timeout 120 perl "$SCRIPT_DIR/lsp_client.pl" "$WORK/lsp.sh" "$WORK/ws" > "$WORK/lsp.out" 2>&1
    expect lsp.expected "$WORK/lsp.out" "lsp: a session (diagnostics, symbols, definition, hover, completion, formatting)"
    "$LSP" --help | grep -q 'Language Server Protocol' && pass "lsp: --help" || fail "lsp: --help"
    printf 'Content-Length: 5\r\n\r\nnot j' | timeout 10 "$LSP" > "$WORK/bad.out" 2>&1; rc=$?
    [ $rc -eq 0 ] && pass "lsp: a message that is not JSON is skipped" || fail "lsp: bad message" "rc=$rc"
else
    echo "skip - perl with JSON::PP is needed to drive the language server"
fi

echo "tools_test: $PASS passed, $FAILED failed"
[ $FAILED -eq 0 ]
