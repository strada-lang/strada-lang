#!/bin/bash
# t_nesso_mysql.sh - Nesso against a live MySQL server.
#
# Makes a temporary database for each program and a temporary user that may
# touch only those, on the server the `mysql` client reaches by default, and
# removes them. Skipped when there is none. (The programs drop every table
# they find, so they are never pointed at an existing database.)

if ! command -v mysql_config >/dev/null 2>&1 || ! command -v mysql >/dev/null 2>&1 \
        || ! mysql -h 127.0.0.1 -P 3306 -N -B -e "SELECT 1" >/dev/null 2>&1; then
    test_skip "Nesso MySQL" "no local MySQL access"
else
    _nm_db="nesso_test_$$"
    _nm_user="nesso_t_$$"
    _nm_pw=$(od -An -tx1 -N12 /dev/urandom | tr -d ' \n')
    _nm_cleanup() {
        mysql -h 127.0.0.1 -P 3306 -e \
            "DROP DATABASE IF EXISTS \`${_nm_db}_v3\`; DROP DATABASE IF EXISTS \`${_nm_db}_mysql\`; DROP USER IF EXISTS '$_nm_user'@'127.0.0.1'; DROP USER IF EXISTS '$_nm_user'@'localhost';" \
            >/dev/null 2>&1 || true
    }
    trap _nm_cleanup EXIT INT TERM
    if ! mysql -h 127.0.0.1 -P 3306 >/dev/null 2>&1 <<SQL
CREATE DATABASE \`${_nm_db}_v3\` CHARACTER SET utf8mb4;
CREATE DATABASE \`${_nm_db}_mysql\` CHARACTER SET utf8mb4;
CREATE USER '$_nm_user'@'127.0.0.1' IDENTIFIED BY '$_nm_pw';
CREATE USER '$_nm_user'@'localhost' IDENTIFIED BY '$_nm_pw';
GRANT ALL PRIVILEGES ON \`${_nm_db}_v3\`.* TO '$_nm_user'@'127.0.0.1', '$_nm_user'@'localhost';
GRANT ALL PRIVILEGES ON \`${_nm_db}_mysql\`.* TO '$_nm_user'@'127.0.0.1', '$_nm_user'@'localhost';
SQL
    then
        test_skip "Nesso MySQL" "this MySQL login may not create databases and users"
    else
        for _nm_t in v3 mysql; do
            TOTAL=$((TOTAL + 1))
            _nm_exe="$BUILD_DIR/test_nesso_live_$_nm_t"
            _nm_log="$_nm_exe.log"
            if "$PROJECT_DIR/strada" --no-use-artifacts -DHAVE_MYSQL -DHAVE_SQLITE3 $(mysql_config --cflags) \
                    "$PROJECT_DIR/lib/Nesso/test_nesso_$_nm_t.strada" $(mysql_config --libs) -o "$_nm_exe" > "$_nm_log" 2>&1 \
                && NESSO_TEST_DSN="dbi:mysql:database=${_nm_db}_$_nm_t;host=127.0.0.1;port=3306" \
                    NESSO_TEST_USER="$_nm_user" NESSO_TEST_PASSWORD="$_nm_pw" timeout 120 "$_nm_exe" >> "$_nm_log" 2>&1 \
                && grep -q "^PASS: All Nesso" "$_nm_log"; then
                PASSED=$((PASSED + 1))
                log_pass "Nesso on MySQL ($_nm_t)"
            else
                FAILED=$((FAILED + 1))
                log_fail "Nesso on MySQL ($_nm_t)" "$(tail -5 "$_nm_log" 2>/dev/null)"
            fi
        done
    fi
    _nm_cleanup
    trap - EXIT INT TERM
fi
