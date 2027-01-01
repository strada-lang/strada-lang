#!/bin/bash
# Run all leak tests with valgrind
# Usage: ./run_leak_tests.sh [options] [filter]
#   --default, --default-opt   Use compiler default optimization params (instead of -O0)
#   -O LEVEL                   Use -OLEVEL (e.g. -O0, -O2)
#   -j N, --jobs N             Parallel build+valgrind jobs (default: nproc)
#   -v, --verbose              Show full per-test output even on pass
#   --cached                   Do not run unchanged programs that passed before
#   -h, --help                 Show this help

set +e  # Errors handled per-test below

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
STRADA_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
cd "$STRADA_DIR"
# Strada::JIT and some scripts run the first stradac / strada on PATH: this
# tree's, not an installed one
export PATH="$STRADA_DIR:$PATH"

DEFAULT_OPT=0
OPT_LEVEL="0"
JOBS="${STRADA_LEAK_JOBS:-$(nproc 2>/dev/null || echo 4)}"
VERBOSE=0
FILTER=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --default|--default-opt)
            DEFAULT_OPT=1
            shift
            ;;
        -O)
            if [[ $# -lt 2 ]]; then echo "Option -O requires an argument" >&2; exit 2; fi
            OPT_LEVEL="$2"
            DEFAULT_OPT=0
            shift 2
            ;;
        -O*)
            OPT_LEVEL="${1#-O}"
            DEFAULT_OPT=0
            shift
            ;;
        -j|--jobs)
            if [[ $# -lt 2 ]]; then echo "Option $1 requires an argument" >&2; exit 2; fi
            JOBS="$2"
            shift 2
            ;;
        -j*)
            JOBS="${1#-j}"
            shift
            ;;
        -v|--verbose)
            VERBOSE=1
            shift
            ;;
        --cached)
            export STRADA_TEST_CACHED=1
            shift
            ;;
        -h|--help)
            head -10 "$0" | tail -9
            exit 0
            ;;
        *)
            FILTER="$1"
            shift
            ;;
    esac
done

if [[ -n "${STRADA_LEAK_DEFAULT_OPT:-}" && "${STRADA_LEAK_DEFAULT_OPT}" != "0" ]]; then
    DEFAULT_OPT=1
fi

if [[ "$DEFAULT_OPT" -eq 1 ]]; then
    LEAK_OPT_FLAG=""
else
    LEAK_OPT_FLAG="-O${OPT_LEVEL}"
fi

# Tests that currently pass without memory leaks
TESTS=(
    "test_digest_sha"
    "test_list_match_pattern_value"
    "test_map_block_values"
    "test_function_captures"
    "test_containers_as_lists"
    "test_regex_step_limit"
    "test_regex_machine_code"
    "test_tied_scalar_reference"
    "test_reused_blocks"
    "test_weak_element_refs"
    "test_digest_md5"
    "test_crypt"
    "test_random"
    "test_combined"
    "test_strings"
    "test_utf8_index_substr"
    "test_math"
    "test_oop"
    "test_arrays"
    "test_setproctitle_leak"
    "test_hashes"
    "test_closures"
    "test_exceptions"
    "test_regex"
    "test_fileio"
    "test_weakrefs"
    "test_refs"
    "test_functional"
    "test_splice"
    "test_dispatch"
    "test_overload"
    "test_pack"
    "test_destructure"
    "test_stringbuilder"
    "test_globals"
    "test_our_container_assign"
    "test_time"
    "test_filesystem"
    "test_process"
    "test_misc"
    "test_math_advanced"
    "test_utf8"
    "test_utf8_ops"
    "test_vec_ops"
    "test_local_hash_slice"
    "test_string_ops"
    "test_range"
    "test_closures_advanced"
    "test_oop_advanced"
    "test_regex_advanced"
    "test_scope_cleanup"
    "test_ref_to_temp_and_deref_assign"
    "test_hash_literal_keys"
    "test_borrowed_in_nested_literals"
    "test_lexical_globals"
    "test_deref_temp_and_hash_copy"
    "test_foreach_early_exit_cleanup"
    "test_builtin_temp_args"
    "test_str_builtin_temp_keys"
    "test_method_throw_temp_args"
    "test_throw_after_reassign"
    "test_main_params"
    "test_foreach_var_write"
    "test_socket_owned_args"
    "test_slices"
    "test_operators"
    "test_error_handling"
    "test_tie"
    "test_clone"
    "test_hash_each"
    "test_base64_hex"
    "test_local_dynamic"
    "test_sprintf_format"
    "test_signals"
    "test_hash_access_cleanup"
    "test_hash_arg_patterns"
    "test_builtin_hash_args"
    "test_sys_hash_args"
    "test_sys_info_additions"
    "test_hash_list_init"
    "test_hash_pool"
    "test_small_int_pool"
    "test_regex_cache"
    "test_method_cache"
    "test_str_buf"
    "test_intern_strings"
    "test_array_shift_opt"
    "test_metadata_pool"
    "test_weak_registry_opt"
    "test_str_buf_syscalls"
    "test_str_eq_shortcircuit"
    "test_concat_inplace_growth"
    "test_split_single_alloc"
    "test_intern_resize"
    "test_sv_pool_large"
    "test_default_capacities"
    "test_meta_pool_bless"
    "test_perf_opts_round2"
    "test_oop_fast_ctor"
    "test_hash_expr_keys"
    "test_literal_subst"
    "test_oop_fast_accessor"
    "test_compound_assign"
    "test_concat_hash_keys"
    "test_in_memory_io"
    "test_byte_and_pwgr_hash_args"
    "test_switch_inner_scope"
    "test_delete_returns_value"
    "test_dyn_method_call_hash_recv"
    "test_inline_ctor_var_args"
    "test_concat_self_alias"
    "test_async_basic_leak"
    "test_opendir_no_explicit_close"
    "test_nested_hash_subscript_leaks"
    "test_sort_hash_leak"
    "test_regex_g_named_captures"
    "test_regex_capture_leaks"
    "test_hash_store_owned_values"
    "test_subscript_owned_source"
    "test_method_spread_leak"
    "test_assign_goto_redo_leaks"
    "test_exists_delete_compound_leaks"
    "test_method_throw_leak"
    "test_throw_paths_round10"
    "test_throw_paths_round11"
    "test_round12_hashinc_overload_hooks"
    "test_round13_sprintf_anon_mod"
    "test_round14_closures_async"
    "test_round15_grep_async_mutex"
    "test_round16_local_method_hash"
    "test_round17_local_loop_profile"
    "test_socket_close_inline"
    "test_socket_lifecycle"
    "test_round18_runtime_internals"
    "test_round19_architectural"
    "test_cycle_collector"
    "test_threads_cycles"
    "test_threads_gc_race"
    "test_arena"
    "test_arena_closures"
    "test_gc_arena_api"
    "test_bless_idioms"
    "test_pkg_unqualified_call"
    "test_strada_extern_decl"
    "test_hash_set_value_leak"
    "test_async_ergonomics"
    "test_topic_alias_leaks"
    "test_index_overload_throw"
    "test_import_lib_devirt"
    "test_import_object_devirt"
    "test_arena_hardened"
    "test_encoding"
    "test_audit_2026_11_leaks"
    "test_fast_codegen_leaks"
    "test_closure_cycles_and_tls"
    "test_phase3_codegen_leaks"
    "test_phase4_stdlib_leaks"
    "test_nesso_orm"
    "test_forma_engine"
    "test_typed_globals_local"
    "test_typed_globals_local2"
    "test_phase5_eval_jit_leaks"
    "test_audit_r2_leaks"
    "test_audit_r3_leaks"
    "test_audit_r4_leaks"
    "test_audit_r5_leaks"
    "test_audit_r5_eval_jit_leaks"
    "test_audit_r5_stdlib_leaks"
    "test_audit_r6_leaks"
    "test_audit_r6_eval_jit_leaks"
    "test_audit_r7_leaks"
    "test_audit_r7_eval_jit_leaks"
    "test_audit_r8_leaks"
    "test_audit_r8_eval_jit_leaks"
    "test_audit_r9_leaks"
    "test_audit_r9_eval_jit_leaks"
    "test_audit_r10_leaks"
    "test_audit_r10_eval_jit_leaks"
    "test_audit_r11_leaks"
    "test_audit_r11_eval_jit_leaks"
    "test_audit_r12_leaks"
    "test_audit_r12_eval_jit_leaks"
    "test_audit_r13_leaks"
    "test_audit_r13_eval_jit_leaks"
    "test_audit_r14_leaks"
    "test_audit_r14_eval_jit_leaks"
    "test_audit_r15_leaks"
    "test_audit_r15_eval_jit_leaks"
    "test_audit_r16_leaks"
    "test_audit_r16_eval_jit_leaks"
    "test_audit_r17_leaks"
    "test_audit_r17_eval_jit_leaks"
    "test_audit_r18_leaks"
    "test_audit_r18_eval_jit_leaks"
    "test_audit_r19_leaks"
    "test_audit_r20_leaks"
    "test_audit_r19_eval_jit_leaks"
    "test_audit_r20_eval_jit_leaks"
    "test_eval_host_vars"
    "test_logic_list"
    "test_bug_hunt_1228"
    "test_bug_hunt_1228b"
    "test_bug_hunt_1229"
    "test_bug_hunt_1230"
    "test_parallel_fork_encoding"
    "test_callee_assigns_topic"
    "test_container_replaced_in_statement"
    "test_perl2strada_finds"
    "test_local_elements"
    "test_return_reverse"
    "test_statement_temporaries"
    "test_perl_staple_modules"
    "test_yaml_v2"
    "test_test_module"
    "test_totp"
    "test_cli"
    "test_term_ui"
    "test_validate"
    "test_metrics"
    "test_file_watch"
    "test_net_ftp"
    "test_data_modules"
    "test_sftp"
    "test_archive_zip"
    "test_text_diff"
    "test_xlsx"
    "test_pdf"
    "test_regex_objects"
    "test_net_markup_modules"
    "test_append_and_hash_returns"
    "test_deref_operand_and_detached_refs"
    "test_perl_forms"
    "test_removed_element_object_and_ref"
    "test_http_server_cannoli"
    "test_function_attributes"
    "test_operand_hold_throw"
    "test_random_program_finds"
    "test_hash_copy_substr_temp_extra_args"
    "test_mem_simplify"
    "test_ternary_call_branches"
    "test_throwing_conversion"
    "test_unwind_and_pack_leaks"
)

# c::callback needs libffi at build time — include only when configured in
# (the exit-time trampoline registry sweep is what keeps this leak-free).
if grep -q "^export STRADA_HAVE_LIBFFI=1" "$STRADA_DIR/config.sh" 2>/dev/null; then
    TESTS+=("test_c_callback")
fi

# these bind OpenSSL
if grep -q "^export STRADA_HAVE_SSL=1" "$STRADA_DIR/config.sh" 2>/dev/null; then
    TESTS+=("test_crypto" "test_oauth2" "test_network_clients")
fi

if [ -f "$STRADA_DIR/config.sh" ]; then
    . "$STRADA_DIR/config.sh"
fi

PASSED=0
FAILED=0

TMP_LOG_DIR=$(mktemp -d)
cleanup_leak_runner() {
    rm -rf "$TMP_LOG_DIR"
    for t in "${TESTS[@]}"; do
        rm -f "t/leak_tests/${t}"
    done
    rm -f "t/leak_tests/test_import_lib_devirt_lib.so"
    rm -f "t/leak_tests/test_import_object_devirt_obj.o"
}
trap cleanup_leak_runner EXIT

SELECTED=()
for test in "${TESTS[@]}"; do
    if [[ -n "$FILTER" ]] && [[ "$test" != *"$FILTER"* ]]; then
        continue
    fi
    SELECTED+=("$test")
done

TOTAL_SEL=${#SELECTED[@]}
. t/pass_cache.sh
# (a leak test may use files of its own: the program decides what it leaks.
# Threads, processes, sockets, the clock and random numbers still mean: always run)
PC_WORDS='time|clock|rand|sock|fork|exec|system|qx|popen|thread|async|coro|poll|sleep|kill|signal|uuid|future|mutex|chan|epoll|usb|serial|crypt|perl|pool|actor|scope'
PC_HITS="$TMP_LOG_DIR/cache_hits"
pc_init "leak|$(valgrind --version)|$LEAK_OPT_FLAG|${STRADA_LEAK_FLAGS:-}"
echo "========================================"
echo "Running Leak Tests ($TOTAL_SEL tests, opt=${LEAK_OPT_FLAG:-default}, jobs=$JOBS)"
echo "========================================"
echo ""

run_one_leak() {
    local test="$1"
    local out_file="$TMP_LOG_DIR/${test}.log"
    local rc_file="$TMP_LOG_DIR/${test}.rc"

    local EXTRA_FLAGS=""
    case "$test" in
        test_crypt|test_combined)
            EXTRA_FLAGS="-lcrypt"
            ;;
        test_audit_r3_leaks)
            EXTRA_FLAGS="-lcrypt -lsqlite3"
            ;;
        test_audit_r5_stdlib_leaks)
            EXTRA_FLAGS="-lsqlite3"
            ;;
        test_topic_alias_leaks)
            EXTRA_FLAGS="-L lib -lpthread"
            ;;
        test_audit_r7_leaks|test_audit_r8_leaks|test_audit_r9_leaks|test_audit_r11_leaks|test_audit_r12_leaks|test_audit_r20_leaks)
            EXTRA_FLAGS="-lpthread"
            ;;
        test_audit_r13_leaks|test_audit_r14_leaks|test_audit_r15_leaks|test_audit_r16_leaks|test_audit_r17_leaks|test_audit_r18_leaks|test_audit_r19_leaks)
            if [ -f "$STRADA_DIR/config.sh" ]; then
                EXTRA_FLAGS="-L lib ${STRADA_ZLIB_LIBS:--lz} ${STRADA_DBI_LIBS:-} -lpthread"
            else
                EXTRA_FLAGS="-L lib -lz -lsqlite3 -lpthread"
            fi
            ;;
        test_audit_r5_eval_jit_leaks|test_audit_r6_eval_jit_leaks|test_audit_r7_eval_jit_leaks|test_audit_r8_eval_jit_leaks|test_audit_r9_eval_jit_leaks|test_audit_r10_eval_jit_leaks|test_audit_r11_eval_jit_leaks|test_audit_r12_eval_jit_leaks|test_audit_r13_eval_jit_leaks|test_audit_r14_eval_jit_leaks|test_audit_r15_eval_jit_leaks|test_audit_r16_eval_jit_leaks|test_audit_r17_eval_jit_leaks|test_audit_r18_eval_jit_leaks|test_audit_r19_eval_jit_leaks|test_audit_r20_eval_jit_leaks|test_eval_host_vars)
            EXTRA_FLAGS="--no-use-artifacts -L lib"
            ;;
        test_import_lib_devirt)
            if ! ./strada $LEAK_OPT_FLAG ${STRADA_LEAK_FLAGS:-} --shared "t/leak_tests/test_import_lib_devirt_lib.strada" \
                    -o "t/leak_tests/test_import_lib_devirt_lib.so" > "$out_file" 2>&1; then
                {
                    echo "----------------------------------------"
                    echo "FAIL: $test (companion .so build failed)"
                    cat "$out_file"
                } > "${out_file}.print"
                mv "${out_file}.print" "$out_file"
                echo 1 > "$rc_file"
                return
            fi
            ;;
        test_import_object_devirt)
            if ! ./strada $LEAK_OPT_FLAG ${STRADA_LEAK_FLAGS:-} --object "t/leak_tests/test_import_object_devirt_obj.strada" \
                    -o "t/leak_tests/test_import_object_devirt_obj.o" > "$out_file" 2>&1; then
                {
                    echo "----------------------------------------"
                    echo "FAIL: $test (companion .o build failed)"
                    cat "$out_file"
                } > "${out_file}.print"
                mv "${out_file}.print" "$out_file"
                echo 1 > "$rc_file"
                return
            fi
            ;;
    esac

    local build_out
    if ! build_out=$(./strada $LEAK_OPT_FLAG ${STRADA_LEAK_FLAGS:-} "t/leak_tests/${test}.strada" -o "t/leak_tests/${test}" $EXTRA_FLAGS 2>&1); then
        {
            echo "----------------------------------------"
            echo "FAIL: $test (compilation failed)"
            echo "$build_out"
        } > "$out_file"
        echo 1 > "$rc_file"
        return
    fi

    # The built program decides the result: an unchanged one that passed is not
    # run again with --cached (t/pass_cache.sh)
    PC_KEY=""
    if pc_pure_src "t/leak_tests/${test}.strada"; then
        local pc_with=""
        for pc_f in t/leak_tests/${test}_lib.so t/leak_tests/${test}_obj.o; do [ -f "$pc_f" ] && pc_with="$pc_with $pc_f"; done
        pc_key "leak|$test" "t/leak_tests/${test}" $pc_with
    fi
    if pc_hit; then
        echo "PASS: $test (unchanged)" > "$out_file"
        echo 0 > "$rc_file"
        return
    fi

    local VALGRIND_OUT VALGRIND_EXIT DEFINITELY_LOST INDIRECTLY_LOST
    VALGRIND_OUT=$(valgrind --suppressions=t/leak_tests/pcre2_jit.supp --leak-check=full --errors-for-leak-kinds=definite,indirect --error-exitcode=99 "t/leak_tests/${test}" 2>&1)
    VALGRIND_EXIT=$?
    # (a test that forks has a summary for each process: added up)
    DEFINITELY_LOST=$(echo "$VALGRIND_OUT" | grep "definitely lost:" | awk '{gsub(",", "", $4); n += $4; seen = 1} END {if (seen) print n}')
    INDIRECTLY_LOST=$(echo "$VALGRIND_OUT" | grep "indirectly lost:" | awk '{gsub(",", "", $4); n += $4; seen = 1} END {if (seen) print n}')

    if [[ "$VALGRIND_EXIT" -eq 0 ]] && [[ "$DEFINITELY_LOST" == "0" ]] && [[ "$INDIRECTLY_LOST" == "0" ]]; then
        pc_store
        if [[ "$VERBOSE" -eq 1 ]]; then
            {
                echo "----------------------------------------"
                echo "Building: $test"
                echo "----------------------------------------"
                [ -n "$build_out" ] && echo "$build_out"
                echo ""
                echo "Running with valgrind..."
                echo "$VALGRIND_OUT" | grep -v "^==" || true
                echo "LEAK CHECK: PASS (no leaks detected)"
                echo ""
            } > "$out_file"
        else
            echo "PASS: $test" > "$out_file"
        fi
        echo 0 > "$rc_file"
    else
        {
            echo "----------------------------------------"
            echo "LEAK CHECK: FAIL: $test (exit=$VALGRIND_EXIT)"
            echo "  Definitely lost: $DEFINITELY_LOST bytes"
            echo "  Indirectly lost: $INDIRECTLY_LOST bytes"
            [ -n "$build_out" ] && echo "$build_out"
            echo "$VALGRIND_OUT" | grep -v "^==" || true
            echo "Valgrind summary:"
            echo "$VALGRIND_OUT" | grep -A5 "LEAK SUMMARY"
            echo ""
        } > "$out_file"
        echo 1 > "$rc_file"
    fi
}

# The next test starts as soon as any one ends; the results are printed in order
running=0
for test in "${SELECTED[@]}"; do
    run_one_leak "$test" &
    running=$((running + 1))
    if [[ "$running" -ge "${JOBS:-1}" ]]; then wait -n; running=$((running - 1)); fi
done
wait
for test in "${SELECTED[@]}"; do
    cat "$TMP_LOG_DIR/${test}.log"
    if [[ "$(cat "$TMP_LOG_DIR/${test}.rc" 2>/dev/null)" == 0 ]]; then
        PASSED=$((PASSED + 1))
    else
        FAILED=$((FAILED + 1))
    fi
done

echo ""
echo "========================================"
echo "Summary: $PASSED passed, $FAILED failed"
if [[ "$PC_ON" == 1 ]]; then echo "$(cat "$PC_HITS" 2>/dev/null | wc -l) not run under valgrind: unchanged since they passed"; fi
echo "========================================"

if [[ $FAILED -gt 0 ]]; then
    exit 1
fi
exit 0
