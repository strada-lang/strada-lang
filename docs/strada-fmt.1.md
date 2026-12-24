# strada-fmt(1)

## NAME

strada-fmt - format Strada source files

## SYNOPSIS

**strada-fmt** [*options*] *FILE*...

**strada-fmt** [*options*] **-**

## DESCRIPTION

Reformats Strada source. It changes white space only: every token, string,
comment, heredoc body, POD block and `__C__` block is kept byte for byte,
and the result is checked against the input before anything is written. If
the check fails the file is left alone and the exit status is 2.

Without **-w** the formatted text goes to standard output. **-** reads
standard input.

What it does: indents by nesting (one level per line that leaves a bracket
open, one more for the later lines of a statement that runs over several
lines); removes trailing white space; keeps at most two blank lines in a
row; ends the file with one newline; puts one space in `) {`, `} else {`,
`if (` and after a comma. It does not join or split lines and leaves the
spacing inside a line otherwise as it is.

## OPTIONS

- **-w**, **--write**
  Rewrite the files in place.

- **-c**, **--check**
  Change nothing; print the names of the files that would change.

- **-d**, **--diff**
  Show what would change (uses the `diff` command).

- **-i** *N*, **--indent** *N*
  Spaces per level (default 4).

- **-h**, **--help**
  Show usage.

## EXIT STATUS

0 done; 1 **--check** found files that would change; 2 a file could not be
read or written, or the safety check failed.

## SEE ALSO

**strada**(1), **strada-lint**(1), **strada-lsp**(1)

## AUTHOR

Michael J. Flickinger
