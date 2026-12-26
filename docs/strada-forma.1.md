# strada-forma(1)

## NAME

strada-forma - put a directory of Forma templates into a program

## SYNOPSIS

**strada-forma** [*options*] *DIR* **-o** *FILE.strada*

**strada-forma** [*options*] **--check** *DIR*

## DESCRIPTION

Checks the Forma templates in *DIR* and the directories below it, and writes
them into a Strada module. A program that uses the module renders them
without the directory. Templates that are not in the program are still read
from the directory.

A mistake in the structure of a template, or a partial that is not in *DIR*,
is reported with its template and line; nothing is written then. Helpers are
not checked, because a program can register its own.

Hidden files and editor backups (`.name`, `name~`) are left out.

## OPTIONS

- **-o** *FILE*
  The module to write.

- **--package** *NAME*
  Its package. Default: the name of *FILE*. A module in a subdirectory of the
  library needs it: `-o lib/My/Pages.strada --package My::Pages`.

- **--ext** *A,B*
  Take only files with these extensions. Default: every file.

- **--check**
  Check the templates and write nothing.

- **-q**, **--quiet**
  Print only errors.

- **-h**, **--help**
  Show the options.

## EXAMPLES

Read the directory while developing, and build the templates in for release:

```
#ifdef BUILTIN_PAGES
use Pages;
#endif
```

```
strada-forma templates -o lib/Pages.strada
strada -DBUILTIN_PAGES app.strada
```

## EXIT STATUS

0 done, 1 a template has a mistake, 2 a wrong option or file.

## SEE ALSO

**strada**(1), **strada-fmt**(1), docs/FORMA.md
