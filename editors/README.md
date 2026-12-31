# Editor Support for Strada

Syntax highlighting, indentation, and compiler integration for Vim and
Emacs. Both wire the compiler's `--check` mode (validation only — no C
generated, no cc run) into the editor's error-jumping workflow, using the
compiler's gcc-style `file:line:col:` diagnostics.

## Vim

The `vim/` directory is a standard runtime tree (`syntax/`, `ftdetect/`,
`ftplugin/`, `indent/`).

**Native packages (Vim 8+):**

```sh
mkdir -p ~/.vim/pack/strada/start
ln -s /path/to/strada-lang/editors/vim ~/.vim/pack/strada/start/strada
```

**Or add to runtimepath** in `~/.vimrc`:

```vim
set runtimepath^=/path/to/strada-lang/editors/vim
```

**Or vim-plug:**

```vim
Plug 'strada-lang/strada-lang', { 'rtp': 'editors/vim' }
```

What you get:

- Highlighting: keywords, types, sigil variables, interpolation, heredocs,
  `q//qq//qw()`, regex (`m//`, `s///`, `tr///`), POD, labels, namespaced
  builtins (`core::`, `re::`, ...), and `__C__ { ... }` blocks highlighted
  as embedded C.
- `:make` runs `strada --check %` — errors (including multiple errors per
  run) land in the quickfix list; `:cn`/`:cp` jump by file:line:col. The
  source-line/caret snippet lines are filtered out automatically.
- Brace-based indentation.

## Emacs

```elisp
(add-to-list 'load-path "/path/to/strada-lang/editors/emacs")
(require 'strada-mode)
```

Or with `use-package`:

```elisp
(use-package strada-mode
  :load-path "/path/to/strada-lang/editors/emacs"
  :mode "\\.\\(strada\\|sa\\|sm\\)\\'")
```

What you get:

- `strada-mode` on `.strada`, `.sa` and `.sm` files: font-lock (keywords, types, builtins,
  variables, namespaced calls), `#` and `/* */` comments, brace-based
  indentation (`strada-indent-offset`, default 4).
- `C-c C-c` — `strada-check`: run `strada --check` on the current file in
  a compilation buffer. The compiler's `file:line:col:` errors match
  compilation-mode's built-in GNU pattern, so `M-g n` / `M-g p`
  (next-error/previous-error) jump straight to each error.
- `C-c C-r` — `strada-run`: compile and run (`strada -r`).
- `strada-program` customizes the compiler command (default `strada` from
  `PATH`).

## Language server, formatter, linter

`make tools` builds three programs in `tools/` (`make install` installs
them):

- **`strada-lsp`**: a Language Server Protocol server over standard input
  and output. Diagnostics (the linter as you type, the compiler's errors and
  warnings on open and save), document symbols, go to definition (the file,
  other open files, modules found through `use lib`), hover (a function's
  signature and the comment above it, or a builtin's description),
  completion and whole-document formatting.
- **`strada-fmt`**: `strada-fmt -w FILE...` reformats in place; `--check`
  lists the files that would change (exit 1), `--diff` shows the change. It
  changes white space only and checks that every token survived.
- **`strada-lint`**: `strada-lint FILE...` prints
  `FILE:LINE:COL: SEVERITY: MESSAGE [RULE]` for the compiler's diagnostics
  and its own rules (`--list-rules`); exit 1 when it found something.

Neovim (0.11 or later), in `init.lua`:

```lua
vim.filetype.add({ extension = { strada = "strada", sa = "strada", sm = "strada" } })
vim.lsp.config("strada", {
  cmd = { "strada-lsp" },
  filetypes = { "strada" },
  root_markers = { "Makefile", ".git" },
})
vim.lsp.enable("strada")
```

Helix, in `languages.toml`:

```toml
[language-server.strada-lsp]
command = "strada-lsp"

[[language]]
name = "strada"
scope = "source.strada"
file-types = ["strada", "sa", "sm"]
language-servers = ["strada-lsp"]
formatter = { command = "strada-fmt", args = ["-"] }
```

Emacs (eglot):

```elisp
(with-eval-after-load 'eglot
  (add-to-list 'eglot-server-programs '(strada-mode . ("strada-lsp"))))
```

Any other editor with an LSP client: start `strada-lsp` with no arguments
for files of type `strada`. `strada-lsp --log FILE` records the messages it
receives; `--strada PATH` names the compiler to use for diagnostics.

## Tree-sitter

`tree-sitter-strada/` is a full tree-sitter grammar (Neovim, Helix, Zed,
and anything else tree-sitter-based): zero parse errors across the entire
repository corpus (245 examples + 66 stdlib modules + the compiler's own
sources), with heredocs, POD, and `__C__` blocks handled by an external
scanner, and C injection inside `__C__` bodies. See
`tree-sitter-strada/README.md` for editor setup.

## Notes

- Heredoc and `s///e` interior highlighting is approximate in both editors
  (full fidelity needs the real lexer; this is a v1).
- The Emacs mode does not yet fontify regex literals or POD blocks.
