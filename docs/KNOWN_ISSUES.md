# Known Issues

Intentional behavioural differences from Perl and unsupported syntax, as of
2026-11-19.

For bugs that were fixed, read the regression tests in `t/bugfix_tests/` (run
by `t/t_bugfixes.sh` / `./t/run_tests.sh bugfix`): each file's header comment
describes what used to go wrong.

## Intentional Design Differences

### String character vs byte semantics

Valid non-ASCII UTF-8 string literals (for example `"café"` or `"\x{E9}"`) and
strings produced by `chr()` are flagged as character strings, so `length()`,
`substr()` and `index()` count Unicode code points (`length("café")` is `4`;
`core::byte_length("café")` is `5`). Raw byte reads from files and sockets
(`core::slurp`, `core::fread`, `<$fh>`), `utf8::encode($s)`, and invalid-UTF-8
byte escapes (`"\xFF"`) remain byte-oriented until validated in place with
`utf8::decode($s)`.

### `<$fh>` removes the newline

Perl keeps the `"\n"` at the end of each line that `<$fh>` reads; Strada
removes it, for one line and for `my @lines = <$fh>`.

| | Perl | Strada |
|---|---|---|
| `my $l = <$fh>;` on `"one\n"` | `"one\n"` | `"one"` |
| on `"two\r\n"` (from a file) | `"two\r\n"` | `"two\r"` |
| an empty line | `"\n"` (true) | `""` (false) |

- `chomp` is not needed, and does no harm.
- Write a line back with `say($line)`; Perl's `print $line` would join the lines.
- `while (my $l = <$fh>)` and `while (<$fh>)` do not stop at an empty line
  (they test `defined`, as in Perl). `if ($l)` is false for one.
- Whether the last line ended with a newline is not known. Use
  `core::slurp($path)` when the exact text matters.
- `use P5;` has Perl's way: `P5::line($fh)` and `P5::lines($fh)` keep the line
  ends.

### `$1` after a block

A function's matches are gone when it returns, as in Perl. Those of a block
inside the function are not: Perl brings the earlier captures back at the end of
an `if` body, a loop body or a `try`; Strada keeps the last match's.

### A pattern with a repeat inside a repeat can give up

`"pop3.abigail.freedom.nl" =~ /^(?:(?:[-a-z0-9.]+|%a)+@)?.*$/` matches in Perl,
which remembers the places where a part of the pattern has failed. PCRE2 does
not: it tries every way of dividing the text and stops after 10 million steps.
Strada throws "Regular expression gave up: ..." then. Remove the inner repeat:
`(?:[-a-z0-9.]|%a)+`.

### Leaving a `do { }` value in the middle of an expression

`push(@a, do { f($x) or next; })` works, but in a compiled program the `next`
(also `last` and `return`) leaks what the expression around the block already
holds, a few bytes each time. In a long loop take the value first:

```strada
my $v = do { f($x) or next; };
push(@a, $v);
```

## Syntax Perl Has and Strada Does Not

Not bugs, but a common source of parse errors when writing from Perl habit:

- `state` variables (use an `our` variable in the package)
- `__DATA__` / `__END__` sections and the `DATA` handle
- postfix dereference (`$r->@*`, `$r->%*`); write `@{$r}`, `%{$r}`
- `given`/`when`
- `str(...)` as a conversion function (`"" . $x`)
- `"$name"` interpolation: Strada interpolates only `"${name}"`
