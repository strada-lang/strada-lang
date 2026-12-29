# pass_cache.sh — remembers which tests passed (sourced by the test runners).
#
# A pass is stored under a fingerprint of everything that decides the result:
# the generated C or the built program, the runtime, the tools and flags, the
# expected output. With --cached (STRADA_TEST_CACHED=1) a test whose
# fingerprint is stored counts as passed without running; without it every
# test runs, and passes are still stored. A failure is never stored.
#
# A test that touches anything outside itself (files, the clock, random
# numbers, processes, threads, the network) has no fingerprint: it always runs.
#
# Store: $STRADA_TEST_CACHE_DIR, default ~/.cache/strada/test-pass (one empty
# file per pass; safe to delete). Entries unused for 30 days are removed.

PC_DIR="${STRADA_TEST_CACHE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/strada/test-pass}"
PC_ON="${STRADA_TEST_CACHED:-0}"
PC_BASE=""

# pc_init TEXT FILE...: what all tests of this runner depend on
pc_init() {   # (pc_lib_id adds every module a test could load)
    local text="$1"; shift
    if ! command -v sha256sum > /dev/null 2>&1 || ! mkdir -p "$PC_DIR" 2>/dev/null; then PC_BASE=""; return; fi
    # (< /dev/null: cat without a file name would wait for standard input)
    find "$PC_DIR" -type f -mtime +30 -delete 2>/dev/null
    PC_BASE=$( { printf '%s\n' "v1 $text" "$(uname -srm)"; cat "$@" 2>/dev/null < /dev/null; } | sha256sum | cut -c1-40)
}

# Words in the name of a called function that mean the outside world
PC_WORDS='time|clock|rand|open|slurp|spew|sock|fork|exec|system|qx|pipe|thread|async|coro|poll|sleep|env|stat|file|dir|glob|tmp|pid|kill|signal|dl_|dlsym|host|uname|cwd|link|uuid|read|write|future|tty|user|uid|gid|mutex|chan|mmap|usb|serial|ioctl|addr|nproc|rlimit|priority|syslog|crypt|perl'
PC_HARMLESS='filehandles|static|state|tmps?_(mark|free|keep)|global|spread|gil_(configure|poll)|slurpy|address|operand|direct'

# pc_pure FILE: 0 when the generated C calls nothing of the kind
pc_pure() {
    ! grep -oE '[A-Za-z_0-9]+ *\(' "$1" | sed -E "s/$PC_HARMLESS//g" | grep -qE "$PC_WORDS"
}

# pc_pure_src FILE: the same for Strada source: also by package and module name
pc_pure_src() {
    ! sed -E 's/^[[:space:]]*#.*//' "$1" | grep -oE '[A-Za-z_0-9:]+ *\(|\b(use|import_[a-z]+) +[^;]+;|<(\$[A-Za-z_]+|STDIN)>|`|__C__' |
        sed -E "s/$PC_HARMLESS//g" | grep -qiE "$PC_WORDS|<|\`|__C__|http|redis|dbi|net::|cron|jobs|watch"
}

# pc_own_text FILE: 0 when the program is this file and modules of lib/ only
# (pc_lib_id covers those); others are not in a fingerprint made from source
pc_own_text() {
    ! grep -E '^[[:space:]]*(#include|import_[a-z]+[[:space:]]|use lib )' "$1" | grep -qvE '^[[:space:]]*use lib "(\.\./|\./)*lib";'
}

# pc_key TEXT FILE...: sets PC_KEY ("" when there is no fingerprint)
pc_key() {
    local text="$1"; shift
    PC_KEY=""
    [ -n "$PC_BASE" ] || return 0
    PC_KEY=$( { printf '%s\n' "$PC_BASE" "$text" "$#"; cat "$@" < /dev/null || echo "unreadable $RANDOM$RANDOM"; } 2>/dev/null | sha256sum | cut -c1-40)
}

# pc_hit: this fingerprint passed before, and stored passes are to be used
pc_hit() {
    [ "$PC_ON" = 1 ] && [ -n "$PC_KEY" ] && [ -f "$PC_DIR/$PC_KEY" ] || return 1
    : > "$PC_DIR/$PC_KEY"
    [ -n "${PC_HITS:-}" ] && echo x >> "$PC_HITS"
    return 0
}

# pc_lib_id DIR: all library modules (source and built), as one hash
pc_lib_id() {
    find "$1" \( -name '*.strada' -o -name '*.sm' -o -name '*.inc' -o -name '*.o' -o -name '*.so' -o -name '*.a' \) -print0 | LC_ALL=C sort -z | xargs -0 cat 2>/dev/null | sha256sum | cut -c1-40
}

pc_store() {
    [ -n "$PC_KEY" ] && : > "$PC_DIR/$PC_KEY"
    [ -n "${PC_KEY2:-}" ] && : > "$PC_DIR/$PC_KEY2"
    return 0
}
