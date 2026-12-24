# strada-lsp(1)

## NAME

strada-lsp - language server for Strada

## SYNOPSIS

**strada-lsp** [**--log** *FILE*] [**--strada** *PATH*] [**--builtins** *FILE*]

## DESCRIPTION

A Language Server Protocol server that speaks on standard input and
output. An editor starts it for files of type `strada`; setup for Neovim,
Helix and Emacs is in `editors/README.md` of the source tree.

It provides:

- **diagnostics**: the linter's findings on every change, and the
  compiler's errors and warnings (`strada --check -w`, run from the
  workspace root) when a file is opened or saved;
- **document symbols**: packages, functions, attributes, constants, enums;
- **go to definition**: functions in the file, in other open files, and in
  modules found through `use lib` and the workspace;
- **hover**: a function's signature and the comment above it, or the
  description of a `core::` / `math::` / ... builtin;
- **completion**: keywords, the file's functions and variables, builtins;
- **formatting**: the whole document, as **strada-fmt**(1) does.

Not provided: rename, find references, signature help.

## OPTIONS

- **--log** *FILE*
  Append a line per message received to *FILE*.

- **--strada** *PATH*
  The `strada` command for compiler diagnostics (default: next to this
  program, then `PATH`).

- **--builtins** *FILE*
  The `BUILTIN_FUNCTIONS.md` to read builtin descriptions from (default:
  the installed documentation).

## SEE ALSO

**strada**(1), **strada-fmt**(1), **strada-lint**(1)

## AUTHOR

Michael J. Flickinger
