# pacco(1)

## NAME

pacco - the package manager of Strada

## SYNOPSIS

**pacco** *COMMAND* [*arguments*] [*options*]

## DESCRIPTION

Installs Strada modules from their authors' Git repositories. A package is a
repository with its modules in `lib/`. The registry,
`https://github.com/strada-lang/pacco-registry`, lists packages by name, with
the commit and a checksum of every version.

Installed modules go to the directory `pacco_modules` of the project:

```strada
use lib "pacco_modules";
use Some::Module;
```

With **--user** or **--system** a package is installed for every program
instead (see PACKAGES FOR EVERY PROGRAM).

Installing copies files and runs none of them. That a package is listed does
not mean that it is safe: read what you depend on.

**pacco** needs **git**, which does all network access.

## USING PACKAGES

- **search** [*WORD*...]
  Packages whose name, description, keywords or modules contain every word.
- **info** *NAME*
  What the registry says about a package.
- **add** *PACKAGE*...
  Add to `pacco.toml` and install. *PACKAGE* is `NAME`, `NAME@1.2`, or a
  repository that is not listed: `github.com/OWNER/REPO`, with `@TAG`,
  `@BRANCH` or `@COMMIT`.
- **remove** *NAME*...
  Take out again.
- **install**
  Install what `pacco.lock` says, or choose versions and write it.
- **update** [*NAME*...]
  Newer versions that `pacco.toml` allows, of the named packages or of all.
- **list**
  What `pacco.lock` holds.
- **verify**
  Are the installed files unchanged? Exit status 1 if not.

## PACKAGES FOR EVERY PROGRAM

**add**, **remove**, **install**, **update**, **list** and **verify** take one of:

- **--user**
  Your packages, in `~/.local/share/strada/site` (`$XDG_DATA_HOME/strada/site`).
- **--system**
  Everybody's, in `site` beside Strada's own library
  (`/usr/local/lib/strada/site`). Writing there usually needs **sudo**.

```
pacco add number-format --user
sudo pacco add number-format --system
```

Programs then need only `use Number::Format;`, no `use lib`. The directory is
a project of its own, with its `pacco.toml` and `pacco.lock`.

Modules are looked for in the project first, then in Strada's library, then in
the user's packages, then in the system's. So such a package never replaces a
module of a project or of Strada.

Nothing in a project's files says that it uses such a package: somebody else
who compiles it gets "cannot find module". Use `pacco.toml` for whatever you
share. **pacco check** and **strada --no-site** leave these packages out.
**make uninstall** keeps them.

## MAKING PACKAGES

- **init** [*NAME*]
  Write a `pacco.toml` to fill in.
- **check**
  Is this directory a good package? Compiles every module and runs the
  programs `t/*.strada` and `t/*.sa`, which must exit with 0. This runs the package's code.
- **publish**
  Check, tag the commit `vVERSION`, push the tag, and print (and open) the
  page on GitHub that proposes the version to the registry.

## THE REGISTRY'S CHECK

- **registry-check** *BASE*
  In a checkout of the registry: verify the package files added since the
  commit *BASE* against their repositories.

## OPTIONS

- **--registry** *WHERE*
  Another registry: an https address or a directory.
- **--cache** *DIR*
  Where downloads are kept.
- **--fork** *LOGIN*
  **publish**: push the change to *LOGIN*'s fork of the registry.
- **--no-tests**
  **check**, **publish**, **registry-check**: compile only.
- **--force**
  Replace installed files that were changed.
- **-y**, **--yes**
  Do not ask.
- **-q**, **--quiet**
  Only errors and results.
- **-h**, **--help**
  Show the options.

## PACCO.TOML

```toml
[package]
name = "redis-tools"
version = "1.4.0"
description = "Locks and queues on Redis"
license = "MIT"
keywords = ["redis", "queue"]
owners = ["ann", "bob"]
strada = "0.9"

[dependencies]
other-package = "1.2"
exact-one = "=2.0.1"
not-listed = { github = "ann/not-listed", rev = "v0.3.0" }

[dev-dependencies]
only-for-tests = "1.0"
```

A project that only uses packages needs no `[package]`. `"1.2"` allows 1.2.0
and later versions below 2.0.0; `"=1.2.3"` only that one; `"*"` any. `owners`
are the GitHub logins that may publish; the default is the repository's owner.
A project has one version of each package.

`strada` is the Strada the package needs, written like the version of a
dependency: `"0.9"` is 0.9.0 and later versions below 0.10.0 (`strada --version`
shows yours). **pacco** then takes the newest version of a package that fits the
Strada here. Without the line, any Strada will do.

Keep `pacco.toml` and `pacco.lock` with the sources. `pacco_modules` can be
made again from them.

## FILES

- `pacco.toml`
  What the project needs, and what the package is.
- `pacco.lock`
  The exact commit and checksum of every package. Written by **pacco**.
- `pacco_modules/`
  The installed modules.
- `~/.local/share/strada/site/`, `/usr/local/lib/strada/site/`
  Packages for every program.
- `~/.cache/pacco/`
  Copies of repositories; can be removed at any time.

## EXIT STATUS

0 on success, 1 on failure or when **search** finds nothing or **verify** finds
a change, 2 for a wrong command line.

## SEE ALSO

**strada**(1), **git**(1)
