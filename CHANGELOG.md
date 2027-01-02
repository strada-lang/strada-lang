# Changelog

## Unreleased

- **`Parallel::Fork` packs results and messages in the runtime**: large results
  and messages are several times faster. Ordinary data only; tied values and the
  like take the way they took before. The number `-0.0` arrives as `-0.0`. A
  text of 22 MB takes about 70 ms from a job to its parent where it took 130.
- **Strings**: the test whether a new text has non-ASCII characters looks at 8
  bytes at a time (programs that handle much text: 3 to 7% fewer instructions),
  and `"x" x 22000000` takes 7 ms where it took 76.
- **`strada-interp`**: a hash handed to a builtin function or got from one keeps
  its keys' kind (characters or bytes); a key with non-ASCII characters arrived
  as bytes.
- **`sprintf` of `%e`, `%g` and `%f` on 64-bit ARM** no longer computes with
  128-bit numbers in software: `%.2e` takes 141 ns where it took 2,104, `%g` 168
  (333), `%.2f` 117 (190). The text is the same.
- **`core::base64_decode`** reads its input once: about a fifth of the
  instructions.
- **Numbers with a fraction become text four to five times faster on 64-bit ARM**
  (`"$x"`, `say`, `join`, JSON), and with a "." also in a program that has set a
  locale with a decimal comma.
- **`runtime/strada_runtime.c` compiled by hand needs `-DHAVE_PCRE2`**: without
  it, regexes gave wrong results silently; now it does not compile and says what
  to do. Link the built runtime: `gcc prog.c -Iruntime $(strada --embed-ldflags)`.
  The Perl module `Strada` (`perl/Strada`) builds its runtime with PCRE2.

## 0.9.1 (2027-01-01)

- **Threads: printing to a pipe or terminal, and reading or writing long files,
  let other threads run** while they wait (`print`, `say`, `printf`,
  `core::fwrite`, `fputs`, `flush`, `close`, `slurp`, `spew`, `fread`). One slow
  reader stopped the whole program.
- **`strada-interp`**: a handle closed with `core::pclose` while another thread
  printed to it could crash the program.
- **`Parallel::Fork`: a job and its parent can talk while it runs**:
  `$job->send($value)` / `$job->recv()`, and `Parallel::Fork::send` / `recv` in
  the child, for workers that stay and are given their work piece by piece.
- `core::signal` returns "IGNORE" when the signal was being ignored (it was
  undef, so the earlier state could not be put back).
- **Threads: writing to a socket or `core::write_fd`, and every `ssl::` call,
  let other threads run while they wait.** One client that did not read, or a
  slow TLS server, stopped the whole program. Messages of several threads to
  one connection stay whole. `ssl::try_read` / `try_write` no longer wait on a
  connection made by `ssl::connect` or `ssl::accept`.
- **`core::regex_jit_after(N)`**: a pattern gets machine code at its `N`th use
  in a thread; 1 means at the first. The default is 16, now counted exactly
  (it was the 17th use).

## 0.9.0 (2027-01-01)

The first release with a number; it holds everything below.

- **`strada --version`** prints `strada 0.9.0 (COMMIT, DATE)`. Before 1.0, a
  change that can alter or break an existing program raises the second number
  (0.10.0); fixes and speed raise the third (0.9.1).
- **`strada = "0.9"`** in a package's `pacco.toml` says which Strada it needs;
  `pacco` takes the newest version of a package that fits the Strada here.
  A `pacco` older than this release cannot read a registry with such entries.
- **`bless`** of a standard handle or of a missing element gives the value back
  unchanged; compiled programs crashed.
- **`strada-interp`**: reading a weak reference beside busy threads no longer
  says that a freed object is still there.

### December 2026: Perl's evaluation rules, exact integers, safer system calls

Changes you may notice (details in docs/LANGUAGE_GUIDE.md, "How an
expression is evaluated" and "Integers and floating point"):

- **`strada-interp`: a thread's garbage is freed while the thread runs**
  (2026-12-31), and `core::gc_collect()` works in threads. It was kept until the
  thread ended, so a server of long-lived threads grew without end.
- **`strada-interp`: values handed between threads are shared** (2026-12-31), as in
  compiled programs: channels, futures, `thread::join`, `async::map`,
  `thread::tls_set`. The receiver got a copy, and `DESTROY` ran for both.
- **`($a[0], shift(@a))`** gives the removed element twice, as in Perl
  (2026-12-31); it gave the next element first. The same for `delete`, `pop`,
  `splice` and `unshift` beside an element of the container.
- **A weakened reference to an element** (`core::weaken($r = \$a[0])`) follows
  assignments to the element and no longer keeps the array or hash alive
  (2026-12-31).
- **`core::fileno`** answers for sockets too (2026-12-31); it gave -1.
- **Compiled programs are faster** (2026-12-31): closures 23%, `$h{"name" . $i}`
  10 to 15%, JSON 12%, text handling 5 to 6%, exceptions 5% fewer instructions.
- **Profile-guided builds** (2026-12-31): `strada --pgo-record DIR`, run the
  program, `strada --pgo-use DIR`. 1 to 14% faster; needs gcc.
- **Regular expressions run as machine code** (2026-12-31) once a pattern has
  been used 16 times, or at once on a long text: 3 to 7 times faster matching.
  `--no-regex-jit` builds a program without it.
- **A builtin called with too many arguments is a compile error**
  (2026-12-21), compiled and under `strada-interp`:
  `too many arguments to 'uc': expected at most 1, got 2`. The extra
  argument used to be ignored. Builtins that take a list (`print`, `push`,
  `join`, `sprintf`, ...) are unaffected.
- **`core::open_fd(path, mode, perm)`** (2026-12-21): the optional third
  argument is the permission bits of a file the call creates, less the
  umask, e.g. `core::open_fd($p, "wx", 0600)`.
- **`core::path_join` takes its parts as a list** on both backends
  (2026-12-21): `core::path_join($dir, "sub", $file)`. One array or array
  reference still works. Compiled code used to read the first argument
  only.
- **Operands** (2026-12-20/21): they run left to right, and a variable or
  element operand is read when its operator runs, so `$x + f()` sees what
  `f` assigned to `$x`. `$x += f()` adds to what `f` left in `$x`.
- **`@a = LIST` / `%h = LIST` refill the same container** (2026-12-20): a
  reference taken before the assignment sees the new contents. Write
  `[@row]` to keep a snapshot.
- **`my %h = $ref` is a copy** (2026-12-21); compiled code used to alias
  the caller's hash.
- **Element assignment order** (2026-12-20): in `$a[SUB] = VALUE` the value
  is evaluated before the subscript.
- **Numbers** (2026-12-19/20): integers of any size compare exactly; `/`
  and `**` keep an exact integer result that a double could not hold;
  `num(EXPR)` forces floating point; a floating-point number prints with
  15 significant digits (a large whole-number double used to print as an
  integer).
- **References to elements** (`\$a[0]`, `\$h{"k"}`) follow later
  assignments to the element, and stay with the element across `shift` /
  `splice` (2026-12-19/20).
- **strada-interp runs `DESTROY` when the last reference goes**
  (2026-12-20), as compiled code does, for a program run from a file.
- **Request arena** (2026-12-19/20): objects allocated in an arena run
  `DESTROY` at `core::arena_end()`.
- **Arguments are one flat list** (2026-12-12): an array or hash argument
  contributes its elements; a final `array @p` / `hash %p` parameter takes
  the rest as a copy; a list that does not fit is an error.
- **System calls check their arguments** (2026-12-18): a user or group id
  that is not a whole number, or a path or command with a NUL byte, fails
  with EINVAL where it used to be read as 0 or cut short; descriptors the
  runtime opens are close-on-exec; hashes resist collision flooding.
- **Linked units**: method calls into `import_object`, `import_archive`
  and prebuilt `use` modules are direct calls where that is safe
  (2026-12-21).

### What a call returns now follows Perl (2026-11-26)
This replaces the two entries below about methods declared `array`.
- What a call yields depends on the form of the `return` and on the caller's
  context, for functions, methods, closures and code references, whatever
  the declared return type:
  - `return @list;` (also `map`, `sort`, ranges, ...) gives its elements to
    a list and its count to a scalar.
  - `return (a, b, c);` gives its elements to a list and its last item to a
    scalar.
  - `return [..];`, `return \@x;`, `return $ref;` are one value everywhere.
  - `return;` is the empty list (undef to a scalar); `return undef;` is one
    item.
- Changes you may notice:
  - `my @a = f()` where f returns an array REFERENCE is one element (it
    used to take the referenced elements). Write `@{f()}` to copy them.
  - `my @a = f()` where f does `return undef;` is one element (it was
    empty). A bare `return;` still gives an empty array.
  - An untyped function that does `return @list;` now flattens in a list
    and counts in a scalar (`my $n = f()`); it used to hand back the array.
    Write `[f()]` or return `\@list` to keep one value.
  - `my $n = f()` for `return (7, 8, 9)` is 9 (it was 3 for functions
    declared `array`).
  - `foreach (f())` over a function that returns an array reference runs
    once.
- Also new: `$f->(@a)` spreads the array into a closure that takes a list
  (`func { ... }` with `@_`, or a variadic one); a function declared `hash`
  gives its pairs in a list; `wantarray` works in methods in compiled code;
  list slices `(LIST)[i, j]`.
- Still not Perl: a fixed parameter (`scalar $x`, `array @a`) receives a
  list argument whole; a function declared `array` that returns a reference
  still returns that array's elements.
- Libraries built with an older compiler must be rebuilt.
- Speed: as first pushed, a call returning a reference into a list (`[ build(), build() ]`) made a temporary array per call: such code ran up to 2.3x slower compiled and 4x slower in the VM. Fixed the same day (`fcca36e`); compiled benchmarks are within 0.3% of before, except closures (+2.6%) and OOP (+1.5%).
- Test: `t/return_rules_test/run.sh` (778 cases checked against Perl 5.38).

### Methods declared `array`: scalar context and arguments (2026-11-26)
- `my $n = $obj->parts()` (also `$h{k} = ...`, `$a[i] = ...`) is the count
  when the method is declared `array`, as for a function declared `array`.
  It stored the array. Use `[$obj->parts()]` to keep the list.
- `$log->add($obj->parts())` spreads the list into a method that takes a
  list (`@_` form or variadic). It arrived as one argument.
- Only method names that some `array` method declares are affected.
- Test: `t/bugfix_tests/method_call_scalar_and_args.strada`.

### Fixes (2026-11-26)
- `my @a = $obj->items()` and `@a = f()` copy a list that something else
  still holds. In compiled code `push(@a, ...)` used to grow the object's
  own array. Test: `list_result_is_copied`.
- A C `return` inside a `__C__` block no longer leaves stale entries on the
  cleanup stack (a later exception could crash). Test:
  `cblock_return_restores_cleanup`.
- `strada --check-cleanup` no longer reports false imbalances in programs
  that use coroutines (Async::Loop, green tasks). The whole suite now passes
  under `STRADA_CHECK_CLEANUP=1`. Test: `cleanup_check_across_coroutines`.

### A method call in a list flattens (2026-11-26)
- `(0, $obj->parts(), 9)`, `push(@a, $obj->parts())`,
  `join("/", File::Spec->splitdir($d))`, `[...]`, `{ ... }` and variadic
  function arguments take the elements a method declared `array` returns, as
  Perl does and as a call to an `array` function already did. Before, the
  result was one item (`join` printed `ARRAY(0x...)`). Also `$obj->$name()`,
  `Pkg->m()`, `SUPER::m($self)`, methods with modifiers and AUTOLOAD.
- A method not declared `array` is still one item, also when it returns an
  array reference or does an untyped `return @list`.
- Only method names that some `array` function could answer to take the new
  path; every other method call compiles to the same code as before.
- Test: `t/bugfix_tests/method_call_in_list_flattens.strada`.

### Smaller fixes (2026-11-26)
- `return ("a");` or `return "a";` from a function declared `array` returns
  a one-item list. It returned the bare value, so `my $n = f()` counted 0
  and `use strict "types"` rejected it. Note: `if (f())` for such a function
  that returns `0` is now true (a one-item list).
- `extern func NAME` is a compile error when the C library or the Strada
  runtime already declares NAME (`strlen`, `getenv`, `sqrt`, ...). It used
  to fail in gcc with "conflicting types". A declaration whose prototype
  happened to match exactly (`extern func getpid() int;`) compiled before
  and is an error now: use a `__C__` block or the `core::` builtin.
- `@{core::argv()} = LIST` replaces `@ARGV` in compiled code (it changed
  nothing), and `@ARGV = LIST` works in the VM (it was "undeclared
  variable").
- Tests: `array_func_returns_one_value`, `extern_reserved_name`,
  `argv_replace_in_place`, and two that pin behaviour an old note had wrong:
  `spread_into_fixed_params`, `labeled_exit_runs_finally`.

### `?:` as the value of an array (2026-11-26)
- `my @a = COND ? LIST : LIST;` (also `our`, `@a = ...` and `@{$r} = ...`)
  gave a one-element array in compiled code whichever branch ran, including
  `$t ? @x : @y` and `$t ? (1, 2) : ()`. Each branch is now a list of its
  own, as in the VM and in Perl. A `?:` inside a longer list or as a `push`
  argument is still one value. Test:
  `t/bugfix_tests/array_ternary_list_branches.strada`.

### Method calls spread list arguments (2026-11-26)
- `$obj->m(@a)` spreads `@a` into a method that is variadic or written in
  the `@_` form, as a function call already did and as Perl does. Before,
  the array arrived as one argument (`scalar(@_)` was 1). Also hashes, list
  literals, ranges, `map`/`grep`/`sort`, `SUPER::m($self, @a)`, `Pkg->m(@a)`
  and `$obj->$name(@a)`.
- A method with an `array @items` or a scalar parameter still receives the
  array whole.
- No cost on other calls: only a call that passes a list argument takes
  the new dispatch entry; every other call runs the same code as before
  (measured: identical instruction count on a loop of `@_`-method calls).
- Test: `t/bugfix_tests/method_args_flatten.strada`.

### An `array` function in scalar context is its count (2026-11-26)
- `my $n = f();`, `$v = f();` and `$h{k} = f();` give the element count
  when `f` is declared to return `array` (Perl's scalar context). They
  stored the array. To keep the list use `my @a = f();` or `[f()]`.
  Functions without a declared `array` return type are unchanged.
- Test: `t/bugfix_tests/array_call_in_scalar_is_count.strada`.

### Perl's list and scalar rules (2026-11-26)
Both backends; each item was different from Perl before.
- `my $n = $t ? @a : @b;` is a count (it was the array); the same for a
  `?:` used as an operand or a condition. A `()` branch is undef.
- `my $n = %h;` is the key count (it kept the hash).
- `my $n = (7, 8, 9);` is 9: every item is evaluated, the last is the value.
- `my @a = $x // ();` and `$x || ()` give an empty array when the left side
  fails, and work as list items (`(1, $x // (), 2)`).
- `my @a = $ref;`, `$r->[0]`, `$r->{k}` is one element. The VM copied a
  referenced array's elements; compiled code took `$r->[0]` for the array.
  Write `@{$ref}` to copy.
- `foreach my $v ($t ? @a : @b) { $v = ... }` changes the chosen array.
- `{ %base, k => 1 }`, `{ $t ? (k => 1) : (), z => 2 }`, `{ f() }` and
  `{ map { $_ => 1 } @a }` build a hash (they were parse errors).
- After a successful `s///` whose pattern has no groups, `$1..` are undef
  (they kept the previous match's groups).
- Tests: `ternary_scalar_context`, `hash_literal_list_items`,
  `or_empty_list`, `array_init_from_scalar_is_one_element`,
  `subst_without_groups_clears_captures` in `t/bugfix_tests/`.

### `?:` in a list flattens (2026-11-26)
- A `?:` with a list branch, used as an item of a list, contributes the
  chosen branch's elements, as in Perl: `(0, $t ? @a : @b)`,
  `push(@x, $t ? @a : ())`, `join`, `sprintf`, `say`/`print`, `[...]`,
  map/grep/sort input, slices, `reverse`, variadic calls and `foreach`. It
  used to be one value (a nested array) in compiled code and the VM. A
  scalar branch is one item. Code that relied on the nested array should
  write `[@a]` in the branch.
- VM: `say`/`print` with several arguments print the elements of an array
  argument (`say("n: ", @a)` printed `ARRAY(0x..)`).
- Test: `t/bugfix_tests/ternary_in_list_flattens.strada`.

### VM: one empty-hash element (2026-11-25)
- `my @a = (Pkg::new())` kept nothing in the VM when the object had no
  attributes yet, and `my @a = ($ref)` dropped a reference to an empty hash:
  a single empty hash was taken for the empty list. Compiled code was
  right. `return ()` from an `array` function is now an empty array in the
  VM. Test: `t/bugfix_tests/vm_one_empty_hash_element.strada`.

### Checked types and typed fast paths (2026-11-23/24)
- **`use strict "types";`** — in a file that says it, type mismatches are
  compile errors: `my`/`our` initializers, assignments, call arguments,
  `return` values, and values put into typed containers. `num` to `int`
  needs `int(...)`; `int` to `num` stays implicit. `scalar` and unannotated
  code are never checked, and the pragma covers one file, so code can be
  tightened a file at a time. `strada-interp FILE` enforces the type
  checks too (and only those).
- **Method calls are checked (2026-11-25)** where the compiler knows the
  object's class: `$self` in a class's own functions, a variable declared
  `my $v = Pkg::new(...)` that the function never assigns again, a typed
  catch variable, `Pkg->m(...)` and `SUPER::m(...)`. Arguments are checked
  against the method's parameters, the call has the method's declared
  return type, and `Pkg::new(name => value)` is checked against the
  attribute types. Other objects (parameters, function results, container
  elements) are unchecked. Compile-time only: generated C is unchanged.
  Also fixed: `(%$base, k => v)` in a typed hash initializer was a false
  error.
- **Class element types are checked (2026-11-25)**: `array<Dog>` /
  `hash<str, Dog>` take objects of that class or a subclass; an object of
  an unrelated class, an `int`/`num`/`str` value or an unrelated typed
  container is an error. Elements read back (`$dogs[0]`, `shift`/`pop`,
  foreach variables, `my $d = $dogs[0]`) have that class, so their method
  calls are checked, and `my $b = $a` carries a known class over.
  `Pkg::new(...)` is also a known-class receiver and a checked value in a
  typed hash list. Also fixed: in a program with `use overload`, an
  operator applied to a value that may be an object no longer has a fixed
  type (`my int $n = $vec . "x"` was a false error). Compile-time only:
  generated C is unchanged.
- **`our`, file-level and returned containers are checked (2026-11-25)**:
  `our array<int> @g` / `our hash<str> %h` (file level, in a function, and
  `local`), file-level `my` containers, `return` values of a function
  declared `array<T>` / `hash<T>`, and such a function's result where it
  is stored, pushed, passed or looped over. A call's declared return type
  is now known however the call is written (unqualified inside a package,
  `Pkg::f()`, `::f()`); before, only a call spelled like the function's
  internal name was typed, so `my int $n = Pkg::ratio();` passed. A file
  with the pragma that relied on that needs `int(...)`. Also fixed:
  `our $x` next to `our @x` was checked against the array's type.
  Compile-time only: generated C is unchanged.
- **Bare `use strict;`** is accepted and does nothing (it was a "cannot
  find module strict" error). Example: `examples/checked_types.strada`.
- **Element types** — `array<T>`, `hash<T>`, `hash<str, T>` with T = `int`,
  `num`, `str`, `scalar` or a class name. Element reads have that type;
  initializer lists, element stores, `push`/`unshift`, `foreach` variables
  and array arguments are checked.
- **Existing programs keep their meaning**: nothing is checked without the
  pragma, and the fast paths below change speed only.
- Timings below are one interleaved best-of-five run on a quiet machine.
- **`num` arithmetic in C doubles** — `/` and `**` where a number is wanted
  no longer allocate an intermediate value (a 2000x2000 Mandelbrot loop:
  0.09 s to 0.02 s, the time of the C version).
- **`num` attributes** — inside a class's methods, arithmetic over `has num`
  accessors is computed in doubles, and a setter writes the result into the
  attribute's existing slot (1000 objects x 20,000 calls of a method that
  updates a `num` attribute: 1.92 s to 0.50 s).
- **Attribute slot cache** — accessor and setter calls on `$self` (and
  accessor reads on a variable whose class is known) remember where the
  attribute lives in the object and skip the hash lookup on later calls
  (same benchmark: 0.50 s to 0.40 s). Objects remain ordinary hashes;
  hand-written `bless` constructors, `$obj->{...}`, `keys` and `clone` are
  unchanged. Calls on a variable of unknown class are ordinary method calls.
- **`foreach my int $v (@a)`** — the loop variable is a plain C integer when
  the body never assigns it and nothing needs a boxed value (sum of a
  2M-element array, 50 passes: 0.12 s to 0.10 s).
- **Runtime settings are build options** — `--no-gil`, `--gil-interval-us`,
  `--no-gc`, `--exit-task-wait-ms`, `--no-pool`, `--debug-bless`,
  `--check-cleanup=warn`; `strada-interp --no-jit`. No `STRADA_*`
  environment variable changes how a built program runs.
- **Strada::JIT** uses the runtime headers that belong to the compiler it
  found on PATH (it could pair a new compiler with an older installation's
  headers).

### Language, runtime & DBI fixes (2026-11-07)
- **`sort { $a <=> $b } @list`** — the documented form (no trailing `;`)
  was a parse error, and `sort { return $a cmp $b; }` generated invalid C.
  Both work; a block that is not a single comparison is a clear compile
  error instead of silently dropping statements.
- **Keyword/type words as parameter names** — `func f(str $default,
  scalar $hash)` was rejected (and `default` leaked into C unescaped in
  anonymous functions). Parameters now follow the same naming rules as
  `my` variables.
- **`%h = ...` after a `}`** — a statement starting with `%name` right after
  a block was lexed as modulo (`unexpected '%'`). Fixed.
- **Empty statements** — a stray `;` (`;;`, `if (...) { ... };`, after a
  top-level `func`) is a no-op, as in Perl/C.
- **`%{$ref} = LIST` / `%{$ref} = %h` / `@{$ref} = LIST`** — replaced the
  container's contents in place. Previously a list RHS turned the hash into
  an array (keys vanished) and a hash RHS shared the StradaHash without a
  refcount (double free / segfault).
- **Anonymous-hash keys may be any expression** — `{"plan_" . $p => 1,
  lc($k) => 2}`, and any bareword (keywords too) before `=>`. The old
  computed-key path also stole references from borrowed values (`{$k => $v}`
  corrupted `$v`) and produced a bare hash instead of a hashref (lost keys
  in lists and nested literals).
- **`\"literal"` / `\f()` leak** — references to temporaries now take
  ownership (was 32 bytes per evaluation).
- **`split` follows Perl** — trailing empty fields dropped (empty input →
  empty list), `" "` awk mode, negative LIMIT keeps trailing empties.
  `split("\n", $text)` no longer counts a phantom last line.
- **`core::waitpid(pid, WNOHANG)`** returned uninitialized memory while the
  child was running; it now returns 0. (It returns the exit status; use
  `core::wait()` for the pid.)
- **DBI (MySQL): transactions** — `begin_work`/`commit`/`rollback` always
  failed ("not supported in the prepared statement protocol"); they are now
  sent as text queries. **Empty strings** were bound as NULL; they are now
  stored as empty strings.
- Regression tests: `test_parser_fixes_2026_11`, `test_split_perl_semantics`,
  `test_hash_literal_keys`, `test_waitpid_wnohang`, plus leak tests
  `test_ref_to_temp_and_deref_assign` and `test_hash_literal_keys`.

### File I/O (2026-08-03)
- **`core::fsync(fd)` / `core::fdatasync(fd)`** — new builtins wrapping
  fsync(2)/fdatasync(2); return 0 on success, -1 on failure (fchmod-style
  passthrough). fdatasync falls back to fsync on macOS.
- **`core::fdopen_read` / `core::fdopen_write` fixed** — codegen only
  matched the bare names, but `core::X` is rewritten to `sys::X` before
  codegen, so calls passed semantic analysis and then failed at link time
  with `undefined reference to 'sys_fdopen_write'`. Both spellings now
  work and the sys:: forms are registered as builtins.
- **Binary-safe slurps** — `slurp`, `core::slurp_fd`, and
  `core::read_all_fd` built their results with strlen-based
  `strada_new_str`, truncating at the first embedded NUL byte
  (`strada_slurp_fh` had already been fixed). All now use
  `strada_new_str_len`; `slurp` also opens `"rb"` and returns undef on a
  stream error instead of silently returning a partial read.

### Language & stdlib (2026-06-10)
- **Lazy ranges in map/grep** — `map {...} (1..1e6)` / `grep {...}`
  over int-typed ranges iterate a native C loop (no input array;
  mirrors the foreach range fast path). Fixed in passing: a missing
  tagged-int guard in `strada_hash_from_flat_array` crashed
  `my hash %h = map { $_ => 1 } <ints>` whenever the keys were tagged
  integers (pre-existing; range keys made it common). Suite 178 → 179.
- **Value-producing `do {}`** — `my $x = do { ...; expr; };`: the last
  EXPRESSION statement is the value (undef for non-expression tails);
  block-locals clean up before the value is yielded. Documented edges:
  ternary for conditional tails, parenthesize in statement-head position
  (bare `do {` is do/while), no control-flow exits inside (GNU C
  statement-expression limit). Suite 177 → 178.
- **`finally`** — full semantics: runs on normal completion, after catch,
  before unmatched/re-thrown exceptions propagate (guard-frame around the
  catch dispatch, so a THROWING catch body runs it too), and before
  `return`/`next`/`last` leave the construct (return value captured
  first). `try {} finally {}` without catch supported. Contextual
  keyword — `finally` remains a valid identifier elsewhere. Known
  limitation: labeled next/last crossing try/finally skip it (mirrors
  their pre-existing try-frame gap).
- **`lib/Test.strada`** — TAP test framework (ok/is/isnt/is_num/like/
  unlike/pass/fail/skip/diag/plan/done_testing); failure sets the exit
  code; runs under `prove`.
- **`lib/List.strada`** — reduce/any/all/none/first/sum/product/min/max/
  minstr/maxstr/uniq/zip/pairs.
- **Error chaining** — `core::exception_trace()` returns the call stack
  captured at the most recent throw (plain values included);
  `lib/Exception.strada` adds structured exceptions with `wrap`-style
  cause chains and `describe()` rendering.
- Fixed in passing: closure capture analysis (catch/foreach vars in anon
  fns — see thread round) had already landed; the test-suite fallback
  runner now skips intentionally-failing fixtures. Suite 172 → 177.

### Concurrency ergonomics (2026-06-10)
Closes the ROADMAP Tier-2 list:

- **`async::select(\@channels [, $timeout_ms])`** — block on multiple
  channels, atomically dequeue the first value; `[index, value]` result
  (−1 timeout, −2 all-closed). One global wake condvar; senders signal it
  only when selects are waiting.
- **`async::spawn($fn)`** — closure → pool future (the function form of
  `async func`; future_new's ownership transfer handled per arg kind).
- **Cancellation-aware `async::sleep($ms)`** + **`async::cancelled()`** —
  the pool worker publishes the current future in TLS; cancel broadcasts
  the future's cond, so a sleeping task wakes immediately (returns 0).
- **`async::map($fn, \@items [, $workers])`** — data-parallel map:
  atomic-index work sharing, results in input order, first exception
  cancels remaining work and rethrows in the caller.
- **`thread::tls_set/get/exists/delete`** — per-thread named values
  (per-thread hash, freed on thread exit).
- **`Async::Scope`** (lib) — nursery-style structured concurrency: all
  results in spawn order; a failure cancels remaining siblings, drains
  them, rethrows the first error. **`Async::Actor`** (lib) — strict-order
  message actors over a channel inbox (tell/ask/stop, poison-message
  stop).
- **Found & fixed along the way**: the try/catch stack and exception
  slots were GLOBAL — concurrent throwers (pool tasks, map workers)
  corrupted each other's frames and could longjmp across threads; now
  thread-local, with tcc-compiled code routed through exported
  `strada_try_push_slot/pop_slot` helpers. Worker threads free their
  exception TLS on exit. Plus a closure-capture codegen bug: `catch ($e)`
  variables and `foreach my $x` loop variables declared INSIDE an
  anonymous function were misclassified as outer-scope captures
  (C-compile errors for any try/catch or foreach in a closure).
- New `test_async_ergonomics` (also in the leak suite): all six features
  plus scope-failure sibling cancellation and actor ordering;
  valgrind-clean. Suite 171 → 172.

### Thread safety (round 2, 2026-06-10)
The `7b8c8f0`/`0da0455` hardening made the object graph thread-safe
(atomic SV refcounts, locked registry, stop-the-world collector) but
stopped at the string layer, scratch state, and diagnostics. This round
closes the holes found while reading those paths during the perf work:

- **StradaString refcounts are atomic under threading** — strings cross
  threads directly and via zero-copy shares (`keys()`/`each()`,
  `strada_to_str_ss` borrows); the plain `++`/`--` raced (double-free or
  leak of the string backbone). Same threading-active gate as SV
  refcounts; the runtime now also EXPORTS `ss_incref`/`ss_decref` (real
  symbols for tcc-compiled code and .so ABI; gcc TUs keep the inline).
- **`strada_to_str` integer scratch is per-call** — it was a shared
  `static char[128]`: two threads stringifying integers concurrently
  silently garbled each other's digits before the strdup.
- **Regex state is thread-local** — `$1`/`captures()`/`$&`/prematch/
  postmatch, the lazy-`$&` machinery, the reusable match data, and both
  compiled-pattern caches (a shared cache raced on eviction: one thread
  frees a pcre2_code mid-match in another). Worker threads free their
  regex TLS on exit (`strada_thread_wrapper` / pool workers) so
  create/join loops don't leak per thread.
- **The call stack is thread-local** — traces and `core::caller()` are
  per-thread (a shared stack interleaved frames across threads and had a
  racy bounds check). tcc-compiled code maps the `_il` fast-path names to
  the exported functions (tcc TLS support varies); gcc keeps the inlines.
- **The FFI callback registry is mutex-guarded** (`c::callback` from
  multiple threads raced the list).
- New `test_thread_state` regression: 4 concurrent contexts hammer
  per-thread regex captures, integer stringification, zero-copy keys()
  of a shared hash, and caller() coherence; valgrind-clean including
  thread exits. Suite 170 → 171.

### Performance (round 5, 2026-06-10)
- **`keys()`/`each()` zero-copy (~3x on keys-iteration)**: key result SVs
  share the hash key's `StradaString` instead of copying every key's bytes.
  The three in-place string mutators gained copy-on-write guards
  (`SS_FROM_PV(pv)->refcount == 1`) so mutating a `keys()` result can never
  corrupt a live hash key. Also fixes binary keys: shared keys carry their
  byte-accurate length instead of strlen-truncating at the first NUL.
- **`join()` ~6x on string arrays**: codegen now calls `strada_join_sv`
  directly — separator passed as an SV (no stringify/copy), plain-STR
  elements borrowed (no per-element malloc+copy), result built directly
  into the final `StradaString` (the old path assembled in a scratch
  buffer, then copied the whole result again). ASCII/UTF-8 flags propagate
  from the parts instead of rescanning.
- **Mixed-type default sort ~2.7x**: decorate-sort-undecorate — non-STR
  elements stringify once (O(n)) instead of inside the qsort comparator
  (O(n log n)); all-STR arrays skip decoration. `sort %h` walks hash
  entries directly (old path: materialize keys array, then re-stringify
  and re-probe the hash per key).
- **Regex match-data reuse (~1.2x on `/g` loops)**: one-slot thread-local
  `pcre2_match_data` cache sized to the largest ovector seen, replacing
  per-match create/free at all 26 call sites; nested matches (regex inside
  an `s///e` callback) fall back to fresh allocation via a busy flag.
- **Condition-level hash-fetch CSE (~1.2x on fetch-heavy conditions)**:
  `if ($h{"k"} > 0 && $h{"k"} < 100)` emits one probe, not two. Gated on:
  pure condition trees (no calls/assignments/increments/regex), and the
  program never calling `tie` (tied FETCH is observable per-mention;
  Semantic publishes `uses_tie` on the program node).
- **`sprintf` ~1.2x** and no longer silently truncates: output builds in a
  4KB stack buffer that switches to a growable heap buffer on demand
  (`%99999d`, 70k-wide `%s`/`%b`, >64KB results all format exactly now —
  the old fixed 64KB stack buffer truncated silently). The heap buffer is
  registered on the cleanup stack so a throwing `""` overload mid-format
  doesn't leak it.
- Test suite 165 → 166 (`test_perf_round5` covers all six changes incl.
  the keys-COW and wide-sprintf edges).
- **Cycle collector: adaptive trigger + buffered-flag bit (−16.2%
  whole-program instructions on cycle-free workloads)**: (1) a collection
  that frees nothing doubles the candidate threshold (cap ~1M); one that
  frees cycles resets it to the base (default 10000, settable via
  `core::gc_threshold`). (2) the per-decref "already buffered?" check is
  a bit test on the value (`STRADA_CC_BUFFERED`, struct_size bit 60 —
  unused on containers) instead of a side-table hash probe; type-morphing
  sites (overwrite_in_place, vec_set conversion) retire candidates first.
  Profiling stradac compiling Lexer.strada: ~18% of all instructions were
  collector bookkeeping that never freed a cycle; after both changes
  total Ir went 1,101.6M → 923.6M and cc_tab_slot 142.7M → 31.6M. Cycle
  reclamation is unchanged for programs that do create cycles.

### Performance (round 7, 2026-06-10)
- **String interpolation / concat chains ~1.5x**: `.` chains of >= 3 leaf
  parts (interpolation desugars to these) compile to one
  `strada_concat_multi` call — sizing pass + single exactly-sized
  allocation — instead of a concat call per part with growth reallocs.
  Owned parts keep the pairwise emitter's cleanup-push discipline
  (throwing part evaluation leaks nothing); `.`/`""` overload programs
  fall back to the dispatching path for possibly-blessed parts; part
  stringification mirrors `strada_concat_sv` exactly (tied FETCH, UV ints,
  array counts, ref/coderef formats, ASCII/UTF-8 flag propagation).
  Whole-benchmark instructions −23% (callgrind); suite 166 → 167
  (`test_concat_multi`).

### Performance (round 8, 2026-06-10)
- **Stack-trace frame tracking inlined (−3% whole-program instructions)**:
  the per-function-entry/exit push/pop and per-call-site line store were
  out-of-line runtime calls (~4.5% of a call-heavy profile). Now
  `static inline` fast paths in both runtime headers
  (`strada_stack_push_il`/`_pop_il`/`_line_il`), with the call stack
  re-indexed to keep a sentinel frame at slot 0 (live frames at
  1..depth) so the line store is a single unconditional write. The old
  extern symbols remain as the compat ABI (bootstrap-generated C,
  previously compiled .so modules) and as the push slow path (recursion
  limit / overflow). Traces, `core::caller()`, and the recursion-limit
  error are unchanged. stradac self-compile: 923.6M → 895.5M instructions
  (−18.7% cumulative across rounds 6–8).

### Performance (rounds 1–4, 2026-06-09/10)
- **Method dispatch ~2x** (type-opaque call sites): compile-time method-name
  hashing, a 64-entry generation-invalidated global cache with cached
  modifier-presence verdicts, and per-call-site monomorphic inline caches
  (`strada_method_call_cs`). Programs using `before`/`after`/`around`
  anywhere no longer pay an MRO walk on every unrelated call.
- **Method resolution misses 3x** (`can()`, AUTOLOAD probing, overload
  lookup): per-package open-addressed method index + lazily cached
  flattened MRO, replacing recursive strcmp walks.
- **Range loops ~8x**: `foreach my $i (A..B)` with int bounds compiles to a
  native C for loop — no array materialization.
- **Hash element updates 1.8x**: `$h{$k} op= v` is a single-probe in-place
  slot update (`strada_hv_compound*`); fresh keys' first `+=` stays a
  tagged int; `.=` appends in place. Computed string keys get compile-time
  hashes; integer keys no longer strdup per access (1.5x on int-key loops).
- **Array element updates 2.7x**: `$a[$i] op= v` via `strada_array_compound`
  (one deref + bounds check, in-place slot update).
- **Large-string concat 2.1x**: result ASCII flag propagated from operands
  instead of rescanning the combined buffer.
- **Float accumulators 6.5x**: `$numvar = <numeric>` / `op=` writes the
  double into the existing solely-owned heap NUM (`strada_num_set_inplace`)
  instead of boxing fresh per iteration.
- Reference numbers and methodology: `benchmarks/BASELINE.md`. Two
  investigated-and-closed items are documented there with evidence
  (refcount elision for accumulators; full tagged/NaN-boxed doubles).

### Language
- **`c::callback` — closure→C-callback trampolines (libffi)**: a Strada
  closure becomes a real C function pointer, so qsort comparators and
  libcurl/GTK-style callbacks can be written in Strada.
  `c::callback($fn, "int", "ptr,ptr")` returns the pointer as an int
  address; marshals int/int32/num/ptr/str args and int/int32/num/ptr
  returns (max 8 args); captures and `our` globals work inside the
  callback. `c::callback_free($cb)` releases early; an exit-time registry
  sweep frees survivors (valgrind-clean). `./configure` auto-detects
  libffi; built without it, `c::callback` dies with a clear message.
  Closes the ROADMAP FFI-trampoline gap. Also fixed in passing: the
  statement-form `c::write_*`/`c::free` builtins leaked one heap undef SV
  per call (now return the immortal undef singleton); auto-collected
  `link_lib` deps from used modules are availability-probed at link time
  (a module declaring all DB backends no longer breaks linking on boxes
  missing one — `-lpq`); dlopen hosts (`import_lib` users) no longer
  strip runtime sections (`--gc-sections` off when `-rdynamic` — a .so
  built by a newer compiler can need runtime symbols the host's own code
  never referenced, e.g. `strada_cleanup_push`).
- **`--strict-types` — stage-0 gradual type checking (warning-only)**:
  declared types are now compared against a best-effort static expression
  type at var-decl initializers, plain assignments, call arguments, and
  returns. `scalar`/`dynamic`/unannotated are bivariant (untyped code
  never warns); int/num interconvert silently. `my int $n = "hi"` finally
  says something. Dogfood result: zero warnings across the 30k-line
  self-hosting compiler and the examples+stdlib sweep, except one
  deliberate mismatch in the int-coercion test — high signal, no noise.
  This is Stage 0 of the ROADMAP type-system plan (Semantic.strada only;
  no runtime/ABI/codegen changes).
- `*=`, `/=`, `%=`, `**=`, `//=`, and `x=` compound assignment operators —
  previously documented but unimplemented (didn't lex/parse). Work on all
  target shapes including hash/array elements.
- `int`- and `num`-declared storage now holds canonical values: assigning
  or returning a value the compiler can't prove correctly-typed coerces it
  (`my int $x = "12abc"` → 12). Previously the foreign pointer was aliased
  in, confusing the typed fast paths. Parameters are exempt (documented).

### Bug fixes (silent data loss)
- Nested autovivification in compound assigns (`$deep{"a"}{"b"} += 2`) and
  ref-rooted chains (`$r->{"x"}{"y"} = 3`) no longer lose the store.
- Array autovivification now exists at all: `$h{"a"}[0] = 7`,
  `$aoa[1][2] = 9`, `$a[2]{"k"} = 5`, `$r->{"list"}[0] = 3` were silent
  no-ops. Dynamic-key nested stores autovivify too (was literal-keys-only).
- `around` method modifiers: `$orig`/`$self` were swapped in the hook,
  so `$self->accessor()` read empty attributes and `$orig->(...)` wasn't
  callable. Hooks now receive `($orig, $self, @args)` per the documented
  Moose convention.
- `needs_temp_cleanup` was missing `math::rand` (owned-context uses leaked).
- The dispatch caches are correct across lazily-loaded `.so` modules: a lib
  registering methods or modifiers mid-run (against host classes too)
  invalidates all warmed caches via the shared generation counter.

### Infrastructure
- `benchmarks/bench_hotpaths.{strada,js}`: microbenchmark for the optimized
  paths (the general suite is blind to them); wired into the runner.
- `run_benchmarks.sh` defaults to Strada/Node/PHP (`-a` for all languages,
  `--langs` for a custom set).
- Repo-root `.gitignore` whitelist: `git status` went from 416 untracked
  files to 0.
- Test suite grown 148 → 162 (regression tests for every fix above);
  leak-suite `test_arrays` reverse check repaired (was silently
  early-returning for its entire history).
- Now tracked: `CLAUDE_DEEP_DIVE.md`, `ROADMAP.md`,
  `SECURITY_AUDIT_MEMORY.md`, `tools/pacco/` (package manager),
  `tools/perl2strada/` + its test suite, interpreter benchmarks, and
  assorted test/tool sources that were sitting untracked.
