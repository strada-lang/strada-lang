#!/bin/bash
# t_pass_cache.sh — t/pass_cache.sh never hides a change or a failure
# (its own store in the build directory; the runner's settings are kept)

TOTAL=$((TOTAL + 1))
pct_out=$(
    STRADA_TEST_CACHE_DIR="$BUILD_DIR/pass_cache" STRADA_TEST_CACHED=1
    PC_HITS=""
    . "$SCRIPT_DIR/pass_cache.sh"
    cd "$BUILD_DIR" || exit 1
    bad() { echo "$1"; }
    printf 'x' > dep; pc_init "tool" dep
    printf 'int a;' > p.c
    pc_key "want 1" p.c; pc_hit && bad "hit before any pass"
    pc_key "want 1" p.c; k1=$PC_KEY; pc_store
    pc_key "want 1" p.c; pc_hit || bad "no hit for the same test"
    PC_ON=0; pc_hit && bad "hit without --cached"; PC_ON=1
    pc_key "want 2" p.c; pc_hit && bad "hit with another expected result"
    printf 'int b;' > p.c; pc_key "want 1" p.c; pc_hit && bad "hit with another program"
    printf 'int a;' > p.c; printf 'y' > dep; pc_init "tool" dep; pc_key "want 1" p.c; pc_hit && bad "hit with another runtime"
    printf 'x' > dep; pc_init "tool 2" dep; pc_key "want 1" p.c; pc_hit && bad "hit with other flags"
    pc_init "tool" dep; pc_key "want 1" missing.c; pc_store; pc_key "want 1" missing.c; pc_hit && bad "hit for an unreadable file"
    # what touches the outside has no fingerprint
    for s in 'my $x = core::time();' 'my $r = rand();' 'my $t = core::slurp("a");' 'my $l = <$fh>;' 'my $l = <STDIN>;' \
        'thread::create($f);' 'use Async::Loop;' 'use IO::Socket;' 'my $o = `ls`;' '__C__ { x(); }' 'my $p = core::fork();' 'my $e = core::getenv("A");'; do
        printf '%s\n' "$s" > s.strada; pc_pure_src s.strada && bad "taken for pure: $s"
    done
    printf '# reads the time with core::time()\nmy $x = length("a") + $h{"static"};\n' > s.strada
    pc_pure_src s.strada || bad "a plain program was not taken for pure"
    for s in 'use lib "t/x";' 'import_lib "a.so";' '#include "a.strada"' 'use lib "lib/../t";'; do
        printf '%s\n' "$s" > s.strada; pc_own_text s.strada && bad "other files not noticed: $s"
    done
    printf 'use lib "lib";\nuse JSON;\n' > s.strada; pc_own_text s.strada || bad "lib was not accepted"
    mkdir -p l; echo a > l/M.strada; i1=$(pc_lib_id l); echo b > l/M.strada; [ "$i1" = "$(pc_lib_id l)" ] && bad "a changed module was not noticed"
    echo done
)
if [ "$pct_out" = done ]; then
    PASSED=$((PASSED + 1)); log_pass "pass cache: only the same test, program, tools and result count as passed"
else
    FAILED=$((FAILED + 1)); log_fail "pass cache" "$(echo "$pct_out" | head -5 | tr '\n' ';')"
fi
