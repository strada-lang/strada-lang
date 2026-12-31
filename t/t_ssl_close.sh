#!/bin/bash
# t_ssl_close.sh - ssl::close of a client that wrote and read no answer must
# not lose what it wrote, and must not wait when the answer was read. Needs the
# ssl library and openssl.
if [ -f "$PROJECT_DIR/lib/ssl.o" ] && command -v openssl >/dev/null 2>&1; then
    sc_dir="$BUILD_DIR/ssl_close"; mkdir -p "$sc_dir"
    TOTAL=$((TOTAL + 1))
    openssl req -x509 -newkey rsa:2048 -nodes -keyout "$sc_dir/key.pem" -out "$sc_dir/cert.pem" \
        -days 1 -subj "/CN=localhost" >/dev/null 2>&1
    sc_out=""
    if "$PROJECT_DIR/strada" -L "$PROJECT_DIR/lib" "$PROJECT_DIR/t/ssl_close_test/write_then_close.strada" \
           -lssl -lcrypto -o "$sc_dir/write_then_close" > "$sc_dir/build.log" 2>&1; then
        sc_out=$(timeout 40 "$sc_dir/write_then_close" "$(( 30000 + RANDOM % 2700 ))" "$sc_dir/cert.pem" "$sc_dir/key.pem" 2>&1)
    fi
    if [ "$sc_out" = "lost 0, answer, no wait" ]; then
        PASSED=$((PASSED + 1)); log_pass "ssl: close after a write loses nothing"
    else
        FAILED=$((FAILED + 1)); log_fail "ssl: close after a write" "got: $sc_out $(head -c 300 "$sc_dir/build.log" 2>/dev/null)"
    fi
else
    test_skip "ssl: close after a write" "ssl library or openssl not available"
fi
