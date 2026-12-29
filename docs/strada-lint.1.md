# strada-lint(1)

## NAME

strada-lint - find likely mistakes in Strada source files

## SYNOPSIS

**strada-lint** [*options*] *FILE*...

## DESCRIPTION

Prints one line per finding:

    FILE:LINE:COL: SEVERITY: MESSAGE [RULE]

The findings are the compiler's errors and warnings (`strada --check -w`,
rule `compiler`) and the linter's own rules, which need no compile:

- **bare-interpolation**: `"$name"` in a double-quoted string is literal
  text in Strada; write `"${name}"`.
- **single-element-slice**: `@a[0]` or `@h{"k"}` with one subscript.
- **numeric-compare-string**: `==` or `!=` against a string literal.
- **assign-in-condition**: `if ($x = 5)`.
- **empty-catch**: `catch (...) { }` with nothing inside, not even a comment.
- **unreachable-code**: a statement after `return` or `throw` in the same block.
- **bare-strict**: `use strict;` does nothing (`use strict "types";` checks types).
- **duplicate-hash-key**: the same literal key twice in one list.
- **self-assignment**: `$x = $x;`.
- **lost-loop-write**: `foreach my $x (@a) { shift(@a); $x = 1; }`. A change
  to the loop variable is stored in the array, but not when `shift`,
  `unshift` or `splice` moved the array's elements earlier in the same round.
  Change the variable first. (Not seen: a change of the array made by a
  function the loop calls.)

With **--style**: **trailing-whitespace**, **tab-indent**, **line-length**,
**legacy-sys-namespace** (`sys::` is the old spelling of `core::`).

A finding is dropped by a comment at the end of its line: `# lint: ignore`
(any rule) or `# lint: ignore RULE[, RULE]`.

## OPTIONS

- **--style**
  Also report the style rules.

- **--max-line** *N*
  Line length limit for **--style** (default 120).

- **--disable** *RULE*[,*RULE*...]
  Turn rules off (`compiler` turns the compiler's diagnostics off).

- **--no-compiler**
  Do not run the compiler.

- **--strada** *PATH*
  The `strada` command to use (default: next to this program, then `PATH`).

- **--list-rules**
  List the rules and exit.

- **-q**, **--quiet**
  Print nothing.

## EXIT STATUS

0 nothing found; 1 findings; 2 a file could not be read or an option was wrong.

## SEE ALSO

**strada**(1), **strada-fmt**(1), **strada-lsp**(1)

## AUTHOR

Michael J. Flickinger
