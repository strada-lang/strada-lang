#!/bin/bash
# t_version.sh -- `strada --version`: the number in VERSION, the commit in a
# checkout, and the line `make install` writes.

ver_dir="$BUILD_DIR/version_test"
mkdir -p "$ver_dir/src/tools" "$ver_dir/home"
ver_err=""
ver_is() { [ "$2" = "$3" ] || ver_err="$ver_err$1: got '$2', wanted '$3'; "; }

ver_n=$(cat "$PROJECT_DIR/VERSION")
[[ $ver_n =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || ver_err="VERSION is not N.N.N; "
ver_is "the tree's own" "$("$PROJECT_DIR/strada" --version | sed 's/ (.*//')" "strada $ver_n"

echo 3.4.5 > "$ver_dir/src/VERSION"
cp "$PROJECT_DIR/tools/version-line.sh" "$ver_dir/src/tools/"
ver_line() { STRADA_HOME="$ver_dir/src" "$PROJECT_DIR/strada" --version; }
ver_is "no checkout" "$(ver_line)" "strada 3.4.5"
if command -v git > /dev/null; then
    (cd "$ver_dir/src" && export GIT_COMMITTER_DATE="2026-05-06T12:00:00Z" && git init -q . && git add -A &&
     git -c user.name=t -c user.email=t@example.invalid commit -qm x)
    ver_c=$(git -C "$ver_dir/src" log -1 --abbrev=7 --format=%h)
    ver_is "a checkout" "$(ver_line)" "strada 3.4.5 ($ver_c, 2026-05-06)"
    echo 3.4.6 > "$ver_dir/src/VERSION"
    ver_is "with changes" "$(ver_line)" "strada 3.4.6 ($ver_c + changes, 2026-05-06)"
fi
echo "1.2.3 (abc1234, 2026-01-02)" > "$ver_dir/home/VERSION"
ver_is "installed" "$(STRADA_HOME="$ver_dir/home" "$PROJECT_DIR/strada" --version)" "strada 1.2.3 (abc1234, 2026-01-02)"

TOTAL=$((TOTAL + 1))
if [ -z "$ver_err" ]; then
    PASSED=$((PASSED + 1)); log_pass "strada --version"
else
    FAILED=$((FAILED + 1)); log_fail "strada --version" "$ver_err"
fi
