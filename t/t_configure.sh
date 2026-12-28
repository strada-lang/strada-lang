#!/bin/bash
# t_configure.sh — PCRE2 is required: ./configure and make refuse to go without

TOTAL=$((TOTAL + 1))
cfg_root="$(cd "$SCRIPT_DIR/.." && pwd)"
# (stops while reading its options: no file is written)
cfg_out="$("$cfg_root/configure" --without-pcre2 2>&1)"
cfg_rc=$?
cfg_make="$(make -n -C "$cfg_root" clean HAVE_PCRE2=0 2>&1)"
cfg_mrc=$?
if [ $cfg_rc -ne 0 ] && echo "$cfg_out" | grep -q "no longer supported" &&
   [ $cfg_mrc -ne 0 ] && echo "$cfg_make" | grep -q "PCRE2 is required"; then
    PASSED=$((PASSED + 1))
    log_pass "configure: --without-pcre2 and a build without PCRE2 are errors"
else
    FAILED=$((FAILED + 1))
    log_fail "configure: PCRE2 is required" "configure rc=$cfg_rc, make rc=$cfg_mrc: $cfg_out"
fi
