#!/bin/bash
# t_jit_ops.sh - the instruction layer of the VM's JIT (interpreter/
# vm_jit_x64.inc or vm_jit_arm64.inc, whichever this machine uses): every
# operation is run on edge values and compared with the same operation in C
# (interpreter/test/jit_ops_test.c). Skips without a built interpreter.
TOTAL=$((TOTAL + 1))
jo_dir="$PROJECT_DIR/interpreter"
if [ ! -f "$jo_dir/interp_runtime.o" ] || [ ! -f "$jo_dir/interp_vm_compiler.o" ]; then
    SKIPPED=$((SKIPPED + 1)); log_skip "jit-ops" "no built interpreter (make interpreter)"
else
    jo_out=$(make -s --no-print-directory -C "$jo_dir" jit-ops-test JIT_OPS_OUT="$BUILD_DIR/jit_ops_test" 2>&1 && "$BUILD_DIR/jit_ops_test" 2>&1)
    case "$jo_out" in
        *" checks, 0 wrong"|"no JIT on this machine") PASSED=$((PASSED + 1)); log_pass "jit-ops ($jo_out)" ;;
        *) FAILED=$((FAILED + 1)); log_fail "jit-ops" "$(printf '%s' "$jo_out" | head -c 600)" ;;
    esac
fi
