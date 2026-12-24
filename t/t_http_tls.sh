#!/bin/bash
# t_http_tls.sh — HTTP::Server::TLS and IO::Socket::SSL
#
# Delegates to t/http_tls_test/run.sh: HTTPS and a websocket over TLS
# against a forked client and against curl. The runner skips (and passes)
# without OpenSSL.
#
# Counts the runner as a single test that either passes or fails.

TOTAL=$((TOTAL + 1))
ht_script="$SCRIPT_DIR/http_tls_test/run.sh"
if [ ! -x "$ht_script" ]; then
    FAILED=$((FAILED + 1))
    log_fail "http tls" "runner not executable: $ht_script"
else
    ht_log="$BUILD_DIR/http_tls_test.log"
    if "$ht_script" > "$ht_log" 2>&1; then
        PASSED=$((PASSED + 1))
        log_pass "http tls (HTTP::Server::TLS, IO::Socket::SSL)"
    else
        FAILED=$((FAILED + 1))
        log_fail "http tls" "see $ht_log"
        if [ $VERBOSE -eq 1 ]; then
            cat "$ht_log"
        fi
    fi
fi
