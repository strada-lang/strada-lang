#!/bin/bash
# t_bugfixes.sh — one small program per fixed bug, in t/bugfix_tests/.
#
# Each file states what it expects in its first comment line:
#   # EXPECT: text            stdout must equal text exactly
#   # EXPECT-STDERR: text     the program must fail and its output contain text
#   # FLAGS: options          (line 2-5) compiler options, also given to strada-interp
#   # COMPILE-ERROR: text     `stradac --check` must fail with a message containing text
#                             (optional `# VM-COMPILE-ERROR: text`: strada-interp must fail too)
# The comment below that line says what used to go wrong.
#
# EXPECT tests also run through the bytecode VM (interpreter/strada-interp)
# and must print the same line, unless the file has a `# VM-SKIP: reason`
# line among its first comment lines.

# The tests are dealt out to BF_PARTS suite files that can run at the same time
# (this one is part 0; t_bugfixes_1.sh ... set BF_PART). A test's compiled and
# VM runs stay in one part: some use fixed paths in /tmp.
BF_PARTS=4
BF_FILES=()
bf_i=0
for bf_src in "$SCRIPT_DIR"/bugfix_tests/*.strada; do
    if [ -f "$bf_src" ] && [ $((bf_i % BF_PARTS)) -eq "${BF_PART:-0}" ]; then BF_FILES+=("$bf_src"); fi
    bf_i=$((bf_i + 1))
done

BF_OUTSIDE=""
for bf_src in "${BF_FILES[@]}"; do
    [ -f "$bf_src" ] || continue
    bf_name="bugfix_$(basename "$bf_src" .strada)"
    bf_desc="bugfix: $(basename "$bf_src" .strada)"
    bf_head=$(head -1 "$bf_src")
    TOTAL=$((TOTAL + 1))

    case "$bf_head" in
        "# COMPILE-ERROR: "*)
            bf_want="${bf_head#\# COMPILE-ERROR: }"
            bf_out=$("$STRADAC" --check "$bf_src" 2>&1)
            if [ $? -ne 0 ] && echo "$bf_out" | grep -qF "$bf_want"; then
                PASSED=$((PASSED + 1)); log_pass "$bf_desc"
            else
                FAILED=$((FAILED + 1)); log_fail "$bf_desc" "expected a compile error containing: $bf_want"
            fi
            continue
            ;;
    esac

    # Optional `# FLAGS: ...` in the first five lines: compiler options for
    # this test (strada-interp gets the same ones below).
    STRADAC_TEST_FLAGS=$(head -5 "$bf_src" | sed -n 's/^# FLAGS: //p' | head -1)
    PC_WHAT="bugfix|$bf_head|$STRADAC_TEST_FLAGS"
    compile_strada "$bf_src" "$bf_name"
    bf_crc=$?
    PC_WHAT=""
    # (no fingerprint: it touches the outside, so its VM run is not cached either)
    if [ -z "$PC_KEY" ]; then BF_OUTSIDE="$BF_OUTSIDE $bf_name "; fi
    if [ $bf_crc -eq 0 ] && [ "$PC_SKIP" = 1 ]; then
        PASSED=$((PASSED + 1)); log_pass "$bf_desc"
        continue
    fi
    bf_failed0=$FAILED
    if [ $bf_crc -ne 0 ]; then
        FAILED=$((FAILED + 1))
        log_fail "$bf_desc" "Compile failed: $(head -1 "$BUILD_DIR/${bf_name}_strada.log" 2>/dev/null) $(grep -m1 'error' "$BUILD_DIR/${bf_name}_gcc.log" 2>/dev/null)"
        continue
    fi
    run_program "$bf_name" 10
    bf_rc=$?
    bf_got=$(cat "$BUILD_DIR/${bf_name}.out" 2>/dev/null)

    case "$bf_head" in
        "# EXPECT-STDERR: "*)
            bf_want="${bf_head#\# EXPECT-STDERR: }"
            if [ $bf_rc -ne 0 ] && [ $bf_rc -ne 124 ] && echo "$bf_got" | grep -qF "$bf_want"; then
                PASSED=$((PASSED + 1)); log_pass "$bf_desc"
            else
                FAILED=$((FAILED + 1)); log_fail "$bf_desc" "exit $bf_rc; expected a failure mentioning: $bf_want"
            fi
            ;;
        "# EXPECT: "*|"# EXPECT:")
            bf_want="${bf_head#\# EXPECT: }"
            if [ $bf_rc -eq 0 ] && [ "$bf_got" == "$bf_want" ]; then
                PASSED=$((PASSED + 1)); log_pass "$bf_desc"
            else
                FAILED=$((FAILED + 1)); log_fail "$bf_desc" "exit $bf_rc; got: $(echo "$bf_got" | head -2 | tr '\n' '|')"
            fi
            ;;
        *)
            FAILED=$((FAILED + 1)); log_fail "$bf_desc" "no EXPECT line at the top of $bf_src"
            ;;
    esac
    if [ $FAILED -eq $bf_failed0 ]; then pc_store; fi
done
STRADAC_TEST_FLAGS=""

# Same EXPECT tests through the bytecode VM
BF_INTERP="$PROJECT_DIR/interpreter/strada-interp"
if [ -x "$BF_INTERP" ]; then
    # the interpreter and every module a test could load
    bf_vm_id="$(sha256sum < "$BF_INTERP") $(pc_lib_id "$PROJECT_DIR/lib")"
    for bf_src in "${BF_FILES[@]}"; do
        [ -f "$bf_src" ] || continue
        bf_head=$(head -1 "$bf_src")
        # `# VM-COMPILE-ERROR: text` (in the first 5 lines of a COMPILE-ERROR
        # test): the VM must also reject the program, saying text
        bf_vmce=$(head -5 "$bf_src" | grep -m1 "^# VM-COMPILE-ERROR: " | sed 's/^# VM-COMPILE-ERROR: //')
        if [ -n "$bf_vmce" ]; then
            bf_desc="bugfix-vm: $(basename "$bf_src" .strada)"
            TOTAL=$((TOTAL + 1))
            bf_got=$(cd "$PROJECT_DIR" && timeout 30 "$BF_INTERP" "$bf_src" 2>&1)
            bf_rc=$?
            if [ $bf_rc -ne 0 ] && echo "$bf_got" | grep -qF -- "$bf_vmce"; then
                PASSED=$((PASSED + 1)); log_pass "$bf_desc"
            else
                FAILED=$((FAILED + 1)); log_fail "$bf_desc" "exit $bf_rc; wanted a failure with: $bf_vmce; got: $(echo "$bf_got" | head -2 | tr '\n' '|')"
            fi
            continue
        fi
        case "$bf_head" in "# EXPECT: "*|"# EXPECT:") ;; *) continue ;; esac
        if head -5 "$bf_src" | grep -q "^# VM-SKIP:"; then continue; fi
        bf_desc="bugfix-vm: $(basename "$bf_src" .strada)"
        bf_want="${bf_head#\# EXPECT: }"
        TOTAL=$((TOTAL + 1))
        bf_flags=$(head -5 "$bf_src" | sed -n 's/^# FLAGS: //p' | head -1)
        PC_KEY=""
        PC_KEY2=""
        case "$BF_OUTSIDE" in
            *" bugfix_$(basename "$bf_src" .strada) "*) ;;
            *) if pc_own_text "$bf_src"; then pc_key "bugfix-vm|$bf_vm_id" "$bf_src"; fi ;;
        esac
        if pc_hit; then PASSED=$((PASSED + 1)); log_pass "$bf_desc"; continue; fi
        bf_got=$(cd "$PROJECT_DIR" && timeout 30 "$BF_INTERP" $bf_flags "$bf_src" 2>&1)
        bf_rc=$?
        if [ $bf_rc -eq 0 ] && [ "$bf_got" == "$bf_want" ]; then
            pc_store
            PASSED=$((PASSED + 1)); log_pass "$bf_desc"
        else
            FAILED=$((FAILED + 1)); log_fail "$bf_desc" "exit $bf_rc; got: $(echo "$bf_got" | head -2 | tr '\n' '|')"
        fi
    done
fi
