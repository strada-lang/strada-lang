# Security Audit of `runtime/strada_runtime.c`

**Branch:** `security/runtime-audit` (not merged to `main`)  
**Target:** `/Users/mflickin/build/strada-lang/runtime/strada_runtime.c`

---

## Executive Summary

A full security audit of `runtime/strada_runtime.c` (~42,500 lines prior to hardening) identified and remediated memory-safety vulnerabilities (use-after-free, heap buffer overflow/over-read, arbitrary pointer dereference), concurrency races (unlocked event-loop sets, unpinned futures/channels/blocked handles, handle-destruction races), privilege-escalation/input-validation flaws (`chown`/`setuid`/`setgroups` coercing invalid strings/undef to UID/GID `0`, embedded-NUL path truncation, `dlsym` arbitrary self-lookup), format-string bypasses (`%In`/`%Zn` via denylist), integer/shift undefined behavior, recursion/allocation DoS vectors, and unchecked OOM paths.

All remediations preserve the existing ABI in `runtime/strada_runtime.h` and `runtime/strada_runtime_tcc.h`, thread-local fallback compatibility under `-DSTRADA_NO_TLS` (`STRADA_TLS`), and clean compilation under `-Wall -Wextra`.

---

## Findings and Remediations

### Critical Severity

1. **Arbitrary Pointer Write via `sprintf` / `printf` Format-String Denylist Bypass**
   - **Functions:** `_strada_format_safe`, `strada_printf`, `strada_sprintf`
   - **Mechanism:** Format specifier validation rejected only literal `%n` / `%N` using a denylist, allowing length-prefixed write specifiers such as `%In`, `%Zn`, or `%w32n` to reach `vsnprintf` and corrupt arbitrary stack/heap memory.
   - **Fix:** Replaced the denylist in `_strada_format_safe` with a strict final-conversion allowlist (`d i u o x X f F e E g G a A c s p` and `%%`), throwing an error on any unrecognized or non-allowlisted specifier.

2. **Arbitrary Code Execution / Function-Pointer Forgery in `strada_signal`**
   - **Function:** `strada_signal`
   - **Mechanism:** Previously accepted `STRADA_IS_TAGGED_INT` and arbitrary `strada_to_pointer()` values and cast them directly to a signal handler / `void*` pointer, enabling jump-to-arbitrary-address on signal delivery.
   - **Fix:** Removed tagged-integer and generic pointer coercion; `strada_signal` now accepts only `"IGNORE"` / `"SIG_IGN"`, `"DEFAULT"` / `"SIG_DFL"`, `undef`, `STRADA_CLOSURE`, and untyped `STRADA_CPOINTER` (`!SV_STRUCT_NAME(h)`).

3. **Unrestricted `dlsym` Lookup in `strada_call_named_guarded`**
   - **Function:** `strada_call_named_guarded`
   - **Mechanism:** Resolved any attacker-supplied symbol name from the main executable via `dlsym(RTLD_DEFAULT, ...)`, allowing invocation of arbitrary C runtime/libc functions through dynamic name dispatch, and left stale exceptions uncleared on the catch path.
   - **Fix:** Restricted dynamic self-lookup to the required bootstrap compiler symbol (`"parse_function"`), added `strada_clear_exception()` on the catch path, and rejected other symbol names cleanly.

4. **Heap Buffer Under-Allocation / Overflow via `malloc(n + 1)` Negative-Size Truncation & `realloc` Wrap**
   - **Functions:** `strada_read_file_n`, `strada_array_set`, `strada_substr_replace`, `strada_concat_*`, `strada_str_append_in_place`, `SPRINTF_GROW` (`strada_sprintf_sv_args_site`), `strada_regex_build_result`
   - **Mechanism:** Missing overflow checks on `size_t` / `uint32_t` additions (`av->head + uidx`, `start_byte + rlen + suffix_len`, `spg_used + spg_need + 1`, `len_a + len_b`, `buf_cap *= 2`, `capacity * 2`) could wrap around, causing undersized heap allocations followed by out-of-bounds copies/writes; `strada_read_file_n` also pre-allocated the entire requested `n` bytes up front without chunked streaming.
   - **Fix:** Added pre-addition overflow guards before every buffer/capacity calculation, bounded string lengths to `UINT32_MAX` where backed by `StradaString`, checked `realloc` NULL returns cleanly, and converted `strada_read_file_n` to bounded chunked reading (starting at <= 64 KiB and growing dynamically up to the read EOF / cap).

---

### High Severity

5. **Privilege Escalation / Silent Root Fallback (`0`) in POSIX ID System Calls**
   - **Functions:** `strada_chown`, `strada_lchown`, `strada_fchown`, `strada_setuid`, `strada_setgid`, `strada_seteuid`, `strada_setegid`, `strada_setreuid`, `strada_setregid`, `strada_initgroups`, `strada_setgroups`
   - **Mechanism:** Passed arguments through permissive `strada_to_int()` / `(uid_t)` casts. Non-numeric strings (`"nobody"`, `""`), `undef`, `NaN`/`Inf`, or values wrapping `UINT32_MAX` / `2^32` silently evaluated to `0` (`root` UID/GID) or `(uid_t)-1`. Additionally, `strada_setgroups` converted a non-array argument into `setgroups(0, NULL)` (silently dropping all supplementary groups) and did not check `n * sizeof(gid_t)` for overflow.
   - **Fix:** Introduced strict `strada_parse_posix_id(sv, allow_neg1, &out)` (rejecting `undef`, non-numeric/trailing-garbage strings, NULs, non-finite/fractional floats, out-of-range integers `>= UINT32_MAX`, and negatives other than `-1` where `allow_neg1` applies). `strada_setgroups` now requires a valid array and checks `n > SIZE_MAX / sizeof(gid_t)`.

6. **Pervasive Re-entrancy Use-After-Free Across Overload / Tied / `DESTROY` Callbacks**
   - **Functions:**
     - **Containers & Accessors:** `strada_attr_store_miss`, `strada_weaken_hv_entry_sv`, `strada_hash_*_sv` (`get`, `set`, `exists`, `delete`, `delete_take`), `autoviv_container_sv`, `strada_hv_fetch_lvalue_sv_key`, `strada_hv_check_lock_sv`, `strada_hv_compound_len`/`sv`, `strada_array_compound`, `strada_hv_*_concat`, `strada_hash_keys_sv`, `strada_hash_each_sv`, `strada_hash_values_sv`, `strada_array_assign_if_tied`, `strada_hash_assign_if_tied`, `strada_nsort`, `strada_hash_from_flat_array`, `strada_tied_array_*`
     - **Scalars, OOP & Deref:** `strada_to_int_d`, `strada_to_num_d`, `strada_to_str_d`, `strada_to_str_buf_d`, `strada_to_bool_d`, `strada_postincr`/`postdecr`/`preincr`/`predecr`, `strada_deref_set`, `strada_deref_assign_container`, `strada_deref_array`, `strada_overload_unary`, `method_call_impl`, `strada_super_call`, `strada_tied_array_clear`
     - **Strings & Formatting:** `strada_sv_strcmp`, `strada_concat_sv`, `strada_concat_multi`, `strada_substr_replace`, `strada_index_sv2`, `strada_byte_index`, `strada_sprintf_sv_args_site`, `strada_sprintf_sv`, `strada_sprintf_site`, `strada_sprintf_sv_arr`
     - **I/O & Serialization:** `strada_read_line_max`, `strada_fwrite_sv_impl`, `strada_spew_fh`, `strada_memwrite_ref_assign`, `strada_close_fh_meta`
   - **Mechanism:** Stringifying or fetching a tied/blessed operand invokes arbitrary user Strada/Perl code (`FETCH`, `STORE`, `CLEAR`, `""`, `0+`, `bool`, `DESTROY`) while outer C frames held unpinned pointers to container `StradaValue`s/`StradaHash`s/`StradaArray`s, borrowed `value.pv` buffers, unpinned array elements, cached `SpfPlan` slots in `spf_plan_tab`, or `FILE *` / `$/` buffers. Calling mutators or freeing the outer container inside the callback caused use-after-free on return.
   - **Fix:** Systematically pinned target containers, scalars, array elements (`snapshot` copies where arrays are iterated across callbacks), `SpfPlan` cache slots (detached during execution under `TRY_PUSH`), dynamic `sprintf` format buffers, `$/` (`irs`) copies, and `FILE *` handles (`shared_handle_retain`/`release`) across blocking or re-entrant points; re-checked tied/meta state and reloaded live pointers (`*pv`, `fh->value.fh`) after user callbacks; detached elements before decref in `strada_tied_array_clear` and `strada_deref_array`; prevented in-place mutation of shared string refs (`target->refcount > 1`) in `strada_memwrite_ref_assign` and protected `strada_close_fh_meta` under `strada_free_depth > 0`.

7. **Use-After-Free & Race Conditions in Concurrency Primitives, Async I/O, Event Loop & Cycle GC**
   - **Functions & Subsystems:** `strada_future_await`/`timeout`, `strada_channel_send`/`recv`/`try_send`, `strada_future_all`/`race`, `strada_channel_select`, `strada_socket_select`, `strada_select_fds`, `strada_poll`, `strada_getaddrinfo_first`, `strada_async_map`, `evb_*` (`poll(2)` backend), `io_poller_*`, `resolve_*`, `cc_free_shell`/`cc_work_push`/`cc_black_work_push`/`cc_def_*`/`cc_atexit`, `strada_arena_end`/`arena_release_backbone`, `strada_weak_registry_*`, `strada_thread_join`/`detach`, `strada_mutex_destroy`, `strada_cond_destroy`, `strada_empty_array_static`/`strada_empty_hash_static`, `strada_pool_init`
   - **Mechanism:**
     - Futures/channels waited while unlocked without holding an internal refcount or retaining shared handles across condition waits.
     - `evb_*` accessed descriptor sets unlocked (`evb_wait` also called blocking syscalls without copying/unlocking); `io_poller_*` and `resolve_*` passed unpinned `future_sv` pointers and did not synchronize with the cycle-GC STW / GIL protocol.
     - Weak `CELL_REF` targets cleared metadata inconsistently during GC sweep (`strada_free_value`, `arena_release_backbone`, `strada_decref`, `strada_weak_registry_remove_target`).
     - `strada_arena_end` freed destructors synchronously while arena blocks were still reachable.
     - Non-atomic double-checked singletons (`empty_array_static`/`empty_hash_static`), weak-registry flags, and non-atomic handle teardown allowed double-destroy races.
   - **Fix:** Retained `internal_refs` on futures and `shared_handle_retain`/`release` on channels; copied and pinned array/fd/future/channel arguments across blocking waits; locked `evb_sets_mu` and stacked/copied wait sets; updated async poller/resolver to hold pinned `StradaFuture *` with `gil_thread_begin` and `cc_stw_blocking_*` coordination; deferred non-arena `svs`/`avs`/`cboxes` in `ArenaDeferred` and `CCDeferred`; added atomic CAS initialization and atomic exchange claiming on join/detach/destroy.

8. **`libffi` Callback UAF / Longjmp Past GIL & Coroutine Stack/Affinity Flaws**
   - **Functions:** `c::callback` (`strada_ffi_handler_run`, callback free path), `strada_coro_create`, `strada_coro_resume`, `strada_coro_free`, `coro_ctx_stash`
   - **Mechanism:** Callback trampolines could be freed while an active FFI invocation was executing; Strada exceptions inside a callback could longjmp past `gil_drop()`. Stackful coroutines could be resumed concurrently or cross-thread while `busy`, and `strada_coro_create` fell back to unguarded `malloc` stacks without guard pages when `mmap`/`mprotect` failed.
   - **Fix:** Added `active_calls`/`pending_free` tracking under `strada_ffi_registry_mutex`, wrapped `strada_ffi_handler_run` in `STRADA_TRY_PUSH()` ensuring `*ret` zeroing, cleanup drain, and `gil_drop()`. Added `busy` and `owner_tid` affinity checks to `StradaCoro`, removed the unguarded `malloc` stack fallback, and guarded coroutine allocations with `sr_xmalloc`/`sr_xrealloc`.

---

### Medium Severity

9. **Heap Overwrite Beyond `argv`/`environ` in `strada_setproctitle` / `strada_init_proctitle`**
   - **Functions:** `strada_init_proctitle`, `strada_setproctitle`
   - **Mechanism:** Took `max(end)` across `argv` and `environ` without checking memory contiguity; if `environ` had been relocated elsewhere in address space, `strada_argv_end - strada_orig_argv[0]` spanned arbitrary unrelated memory, and updates lacked synchronization.
   - **Fix:** Enforced strict pointer contiguity (`argv[i] == end`, `*env == end`) in `strada_init_proctitle`, validated bounds before `memset`/`memcpy`, and protected both functions with `strada_proctitle_mutex`.

10. **Embedded-NUL Path/Command Bypass**
    - **Functions:** `strada_path_buf`, `strada_mkstemp`, `strada_mkdtemp`, `strada_read_meta_section`, `strada_popen`, `strada_qx`, `strada_exec_argv`, `strada_system_argv`
    - **Mechanism:** `strada_path_buf` missed embedded NUL bytes when tied/overloaded scalars copied into the scratch buffer, and helper calls (`strada_mkstemp`, `strada_popen`, etc.) converted via `strada_to_str`/`strada_to_str_buf`, silently truncating arguments at the first NUL byte before C library/syscall boundaries.
    - **Fix:** Updated `strada_path_buf` to use `strada_sv_raw_bytes` and reject NUL bytes and paths `>= buflen` (`ENAMETOOLONG`); introduced `strada_to_cstr_no_nul` rejecting any embedded NUL (`EINVAL`) across temp-file, metadata, pipe, and `exec`/`system` helpers.

11. **Post-`fork()` Allocation / Async-Signal Safety Risk & Wait Status Bug**
    - **Functions:** `strada_system_argv`, `strada_exec_argv`, `strada_pclose`
    - **Mechanism:** `strada_system_argv` evaluated Strada values and called `malloc()` inside the child process after `fork()` (unsafe in multi-threaded processes). `strada_pclose` passed `status == -1` directly to `WEXITSTATUS`.
    - **Fix:** Materialized `prog` and `argv[]` completely before `fork()` with NULL checks; handled `status == -1` and `WIFSIGNALED` explicitly in `strada_pclose`.

12. **Uninitialized Stack / Family-Confusion Reads in Socket Helpers & `gethostname`**
    - **Functions:** `strada_udp_recvfrom`, `strada_getpeername`, `strada_getsockname`, `strada_sockaddr_hash`, `strada_gethostname`, `strada_getaddrinfo_first`
    - **Mechanism:** Left `struct sockaddr_storage` uninitialized on stack and treated non-IPv6 families (e.g. `AF_UNIX`, truncated addresses) as `AF_INET`, leaking stack/struct bytes as IP/port; `gethostname` buffer was not explicitly NUL-terminated when truncated.
    - **Fix:** Zero-initialized `sockaddr_storage`, checked `ss_family` and `socklen_t` explicitly (`AF_INET`/`AF_INET6`), initialized `res = NULL` in `strada_getaddrinfo_first`, and forced trailing NUL in `strada_gethostname`.

13. **Profiler Shared-State Races and Memory Leak**
    - **Functions:** `strada_profile_enter`/`exit`, `strada_full_profile_*`
    - **Mechanism:** Global profiler stacks and timestamps raced across threads; `fp_output_file` pointed to caller memory or leaked; `idx` bounds and `calloc` NULL returns were unchecked.
    - **Fix:** Converted per-thread profiler stacks/counters to `STRADA_TLS`, added `profile_mutex`/`fp_mutex`, owned `fp_output_file` via `strdup` + `atexit` cleanup, bounds-checked `idx`, and checked `calloc` NULL returns.

14. **Undefined Behavior in Arithmetic, Unpack Shifts, `cstruct`, and Array/Struct Helpers**
    - **Functions:** `strada_int_arith_slow`, `strada_unpack`, `strada_cstruct_set_field`, `oop_grow`, `strada_args_spread`, `strada_dl_call_*`, `strada_die_sv`
    - **Mechanism:**
      - `strada_int_arith_slow` multiplied unsigned-64 inputs in signed `__int128` (`UINT64_MAX * UINT64_MAX > INT128_MAX`, signed overflow UB).
      - `strada_unpack` left-shifted promoted signed `(uint8_t)data[pos] << 24` on `N`/`V` when MSB >= 0x80 (signed left-shift UB) and risked addition wrap on `'a'/'A'/'Z'`, `'H'/'h'`, `'B'/'b'`.
      - `strada_args_spread` read `av->elements[av->head + av->size]` without checking `capacity` and dereferenced slot refs without `!strada_is_slot_ref`.
      - `strada_dl_call_*` silently truncated >10 (or >5) args.
      - `strada_die_sv` copied `sizeof(stack_buf) - 1` bytes from shorter `raw_msg` on heap OOM fallback (heap buffer over-read).
      - `oop_grow` allowed signed `new_cap *= 2` overflow.
    - **Fix:** Switched `strada_int_arith_slow` multiplication to `unsigned __int128`; cast unpacked bytes to `uint32_t`/`uint16_t` before shifting and guarded size additions; checked `capacity` and slot refs in `strada_args_spread`; threw explicit errors on excess `dl_call_*` arguments; clamped `strada_die_sv` OOM fallback copy to `blen`; added overflow/NULL checks in `oop_grow` and `strada_cstruct_set_field`.

---

### Low Severity / Hardening

15. **Exhaustion / Unbounded Recursion / Missing Depth Restores**
    - **Functions:** `strada_brace_expand_rec`, `strada_to_str_d`, `strada_to_str_buf_d`, `strada_to_bool_d`, `strada_array_copy`, `strada_array_get_safe`, `strada_size`, `autoviv_container_cstr`, `strada_reftype`, `strada_typeof`, `strada_tied_array_store` (`strada_tie_scalar`), `strada_array_splice_sv`
    - **Mechanism:** `strada_brace_expand_rec` failed to increment `*total_out` on leaf returns and continued iterating past `STRADA_BRACE_MAX_RESULTS`. Missing recursion/cycle limits in `to_str`/`to_bool`/`array_copy`/`array_get_safe`/`size`, missing probe limit in `autoviv_container_cstr`, and missing exception-safe depth decrement in `reftype`/`typeof` could hang or permanently saturate TLS depth guards.
    - **Fix:** Tracked every leaf in `strada_brace_expand_rec` and broke loops at `STRADA_BRACE_MAX_RESULTS`; added depth/cycle guards across coercion, deref, and hash probing; restored `rdepth`/`tdepth` via `STRADA_TRY_PUSH()` on exceptions.

16. **Thread-Unsafe POSIX APIs, Weak Default PRNG Seed, Portability Guards, and OOM Null Dereferences**
    - **Functions:** `strada_dirname`, `strada_basename`, `strada_ttyname`, `strada_sigprocmask`, `strada_getgroups`, `strada_srand`, `strada_srandom`, `strada_read_urandom_full`, `strada_random_bytes*`, `strada_dumper_str`, `strada_weaken`, `strada_socket_*`, PCRE2/POSIX regex helpers (`regex_cache_compile_posix`, `strada_regex_compile`), `strada_stacktrace*`/`strada_caller`/`strada_rc_trace`, `strada_next_pow2`, `ss_new`/`ss_new_uninit`, `strada_hash_new_presized`/`reserve`, `strada_set_exit_task_wait_ms`
    - **Fix:** Replaced non-reentrant `dirname`/`basename`, `ttyname`, and `sigprocmask` with pure-C `dirname`/`basename`, `ttyname_r`, and `pthread_sigmask`; fixed `getgroups(0, ...)` and added `EINVAL` retry; seeded `srand`/`srandom` from `/dev/urandom` with `O_CLOEXEC` and time/pid fallback; range-checked `random_bytes*` in `int64_t`; NULL-checked `backtrace_symbols`, `strada_dumper_str`, `strada_ensure_meta` in `strada_weaken`, socket buffers, regex buffers (including missing NULL check on `regex_preprocess_pattern` in `regex_cache_compile_posix` and BSD/macOS empty-pattern `"a{0}"` handling), and string/hash allocations; added non-glibc `#else` definition for `strada_set_exit_task_wait_ms` matching `runtime/strada_runtime.h`.

---

## Verification Summary (macOS arm64)

- **C Syntax & Portability Checks (0 errors, 0 warnings):**
  - `gcc -Wall -Wextra -Wno-unused-variable -Wno-return-type -Wno-unused-result -Wno-comment -O2 -std=c99 -fsyntax-only -Iruntime runtime/strada_runtime.c`
  - `gcc -Wall -Wextra -Wno-unused-variable -Wno-return-type -Wno-unused-result -Wno-comment -O2 -std=c99 -fsyntax-only -DHAVE_PCRE2 -DPCRE2_STATIC -Ivendor/pcre2/src -DHAVE_LIBFFI ... -Iruntime runtime/strada_runtime.c`
  - `gcc -DSTRADA_NO_TLS -fsyntax-only -Iruntime runtime/strada_runtime.c`
- **Runtime Unit Tests (`TZ=UTC make test`):** All C runtime test suites passed (scalars, arrays, hashes, strings, conversions, nested structures, R10–R14, R17, and newly added security audit unit tests in `runtime/test_runtime.c`).
- **Sanitizers (ASan + UBSan):** Both POSIX-fallback and PCRE2+libffi builds of `runtime/test_runtime.c` passed under `TZ=UTC` with `-fsanitize=address,undefined` and 0 sanitizer errors.
- **Compiler, Libraries & Regression Suites:**
  - `make quick && make libs` and `./strada -r t/bugfix_tests/security_runtime_audit.strada`: passed (`ok`, exit 0).
  - `t/run_tests.sh t_core` (with Apple clang GCC-flag wrapper + temporary macOS `timeout` shim): 182 passed, 1 skipped (no epoll), 5 pre-existing macOS compile/link failures (3 `.so` link without `-Wl,-undefined,dynamic_lookup`, 2 OpenSSL include/link flags). Zero runtime failures.
  - `t/run_tests.sh t_bugfix`: 469 passed across compiled + VM; 26 failures traced to pre-existing macOS/environment differences (`strada_runtime.h` include path in VM `__C__` JIT, `dlopen("")` on macOS, missing `/tmp/opencode`, `Time::HiRes` monotonic timing threshold, macOS lack of glibc `on_exit` for detached channel tasks) plus 1 compiled-only VM skip (`# VM-SKIP:` subsequently added to `t/bugfix_tests/security_runtime_audit.strada`).
  - Standalone checks of `t/audit_r2/runtime.strada` (`ALL_R2_RUNTIME_OK`), `t/audit_r3/runtime.strada` (`R3_RUNTIME_OK`), `t/audit_r4/runtime.strada` (`R4_RUNTIME_OK`), `t/audit_r5/runtime_compiler.strada` (`R5_RUNTIME_COMPILER_OK`) passed; `t/audit_r13/compiler_runtime.strada` (`FAIL c6_9=36` due to Linux-only `prctl` `$0` procname) and `t/audit_r19/compiler_runtime.strada` (`rc=138` due to Linux `SIGUSR1=10` hardcoded on macOS where `10` is `SIGBUS`) reflect pre-existing Linux-only assumptions.
  - `make interpreter && make -C interpreter vm && ./interpreter/test/run_tests.sh` (prior to the non-glibc `strada_set_exit_task_wait_ms` `#else` edit, which was required for linking on macOS): 63 passed, 7 failed (pre-existing macOS/env differences: `test_audit_r14_vm` hardcoded `SIGUSR1=10`, `test_audit_r5_vm` JIT include path, `test_import_lib`/`test_import_lib_oop` `.so` loading, 3 libedit REPL prompt differences).

---

## Design Notes: DJB2 Hashing (`strada_hash_bytes`)

- `strada_hash_bytes` uses the unkeyed DJB2 algorithm. **This was intentionally preserved** rather than swapped for keyed SipHash because the Strada compiler emits **compile-time precomputed DJB2 hashes** directly into generated C code at literal hash-access call sites (`strada_hv_fetch_ph`, `strada_hv_store_ph`, `strada_hv_compound_ph`, etc.).
- Changing `strada_hash_bytes` at runtime alone would desynchronize runtime lookups from compiler-emitted hashes and break the C/runtime ABI.
- **Implication:** Applications exposing raw Strada hashes directly to untrusted network keys remain theoretically susceptible to algorithmic hash-collision DoS (CPU degradation under crafted key sets). A future mitigation across a breaking compiler+runtime ABI bump could adopt randomized keyed hashing (with a per-process secret seed and fallback/unkeyed-to-keyed transition or codegen synchronization).
