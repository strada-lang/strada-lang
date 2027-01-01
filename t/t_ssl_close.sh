#!/bin/bash
# t_ssl_close.sh - ssl::close of a client that wrote and read no answer must
# not lose what it wrote, and must not wait when the answer was read. Needs the
# ssl library and openssl. Also: ssl:: calls of several threads that wait.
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
    sc_want="connected, hello, 20000000 20000000 0, whole 180, closed 0, no stall"
    sc_src="$PROJECT_DIR/t/ssl_close_test/threads_wait.strada"
    TOTAL=$((TOTAL + 1))
    sc_out=""
    if "$PROJECT_DIR/strada" -L "$PROJECT_DIR/lib" "$sc_src" -lssl -lcrypto -o "$sc_dir/threads_wait" > "$sc_dir/build2.log" 2>&1; then
        sc_out=$(timeout 60 "$sc_dir/threads_wait" "$(( 27000 + RANDOM % 1400 ))" "$sc_dir/cert.pem" "$sc_dir/key.pem" 2>&1)
    fi
    sc_vm=$sc_want
    if [ -x "$PROJECT_DIR/interpreter/strada-interp" ]; then
        sc_vm=$(timeout 60 "$PROJECT_DIR/interpreter/strada-interp" -L "$PROJECT_DIR/lib" "$sc_src" "$(( 28500 + RANDOM % 1400 ))" "$sc_dir/cert.pem" "$sc_dir/key.pem" 2>&1)
    fi
    if [ "$sc_out" = "$sc_want" ] && [ "$sc_vm" = "$sc_want" ]; then
        PASSED=$((PASSED + 1)); log_pass "ssl: a thread that waits lets the others run"
    else
        FAILED=$((FAILED + 1)); log_fail "ssl: threads that wait" "got: $sc_out / VM: $sc_vm"
    fi
else
    test_skip "ssl: close after a write" "ssl library or openssl not available"
fi
