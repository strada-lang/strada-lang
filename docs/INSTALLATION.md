# Strada Installation Guide

This guide covers building Strada from source on Unix-like systems (Linux, macOS).

## Prerequisites

### Required

- **GCC** (GNU Compiler Collection) version 7.0 or later (clang also works; it is the default `cc` on macOS)
- **GNU Make** version 3.81 or later
- **Standard C library** with POSIX support

### Optional (for specific features)

- **pthreads** - For multithreading (usually included with glibc)
- **libdl** - For dynamic loading/FFI (usually included)
- **libm** - Math library (usually included)
- **OpenSSL** - For SSL/TLS support in networking
- **PCRE2** - Regex engine (a bundled copy in `vendor/pcre2/` is used by default; POSIX regex is the fallback)
- **libffi** headers - For `c::callback` trampolines
- **tcc** - Optional: speeds up the compiler's own build and enables `strada --tcc`
- **Perl 5** development headers - For Perl integration (`libperl-dev`)

### Checking Prerequisites

```bash
# Check GCC
gcc --version

# Check Make
make --version

# Check for required libraries
ldconfig -p | grep -E "(libdl|libm|libpthread)"
```

## Quick Install

```bash
# Clone the repository
git clone https://github.com/strada-lang/strada-lang.git
cd strada-lang

# Detect system dependencies (MySQL, PostgreSQL, OpenSSL, etc.)
./configure

# Build the compiler, the strada driver, tools and libraries
make

# (Re)build just the libraries (DBI, crypt, ssl, readline, Eval)
make libs

# Verify it works
./strada -r examples/test_simple.strada
```

## Detailed Build Process

### Step 1: Configure (Recommended)

Run the configure script to detect available libraries:

```bash
./configure
```

This detects:
- **Database drivers**: MySQL, SQLite, PostgreSQL
- **Cryptography**: libcrypt, OpenSSL
- **Other**: PCRE2, libffi, readline, zlib, libusb, epoll, ccache

Output:
```
Configuring Strada...

Checking for dependencies...

  Checking for MySQL... yes (mysql_config)
  Checking for SQLite... yes
  Checking for PostgreSQL... no
  Checking for libcrypt... yes
  Checking for readline... yes
  Checking for OpenSSL... yes
  Checking for zlib... yes
  Checking for libusb... yes

Configuration complete!
```

Configure options:
```bash
./configure --help              # Show all options
./configure --with-mysql        # Require MySQL (fail if not found)
./configure --without-postgres  # Skip PostgreSQL detection
./configure --prefix=/opt/strada # Set installation prefix
./configure --without-pcre2     # Use the POSIX regex fallback
./configure --without-cycle-gc  # Compile out the cycle collector (default on)
./configure --without-arena     # Compile out the request arena (default on)
./configure --without-libffi    # Disable c::callback trampolines
./configure --without-epoll     # Use the poll(2) event-loop backend
```

### Step 2: Build the Self-Hosting Compiler

The Makefile handles the full bootstrap process:

```bash
make
```

This does the following:
1. Compiles the bootstrap compiler (C code in `bootstrap/`)
2. Uses bootstrap to compile the self-hosting compiler (`compiler/*.strada`) into a throwaway stage-1 compiler
3. Uses the stage-1 compiler to recompile the compiler sources, producing `./stradac` - the Strada compiler
4. Builds `strada-driver` (the program behind the `./strada` command), the tools in `tools/`, and the libraries (`make libs`)

### Step 3: Build Libraries (Optional)

`make` already builds these (except with `DEV=1`); to build the standard libraries with detected dependencies on their own:

```bash
make libs
```

This builds:
- `lib/DBI.o` - Database interface (MySQL/SQLite/PostgreSQL based on configure)
- `lib/crypt.o` - Password hashing
- `lib/ssl.o` - SSL/TLS support
- `lib/readline/readline.o` - Line editing for REPL
- `lib/Eval.o` - Runtime string eval (`Strada::Interpreter::eval`)

Individual library targets:
```bash
make lib-dbi       # Build DBI only
make lib-crypt     # Build crypt only
make lib-ssl       # Build ssl only
make lib-readline  # Build readline only
```

### Step 4: Verify the Build

```bash
# Run the runtime tests
make test

# Run the full test suite
make test-suite

# Verify self-hosting (compiler compiles itself)
make test-selfhost

# Build all examples
make examples
```

### Step 5: Install (Optional)

For system-wide installation:

```bash
# Install to /usr/local
sudo make install

# Or to another prefix
PREFIX=$HOME/.local make install
```

This installs `stradac`, `strada` (plus its `strada-driver` binary) and the tools to `<prefix>/bin`, the runtime and library modules to `<prefix>/lib/strada`, documentation to `<prefix>/share/doc/strada`, and man pages to `<prefix>/share/man/man1`. Make sure `<prefix>/bin` is in your `PATH`. Do not copy the `strada` script by hand: it needs `strada-driver`, `config.sh` and the runtime at the installed locations.

## Build Targets

| Target | Description |
|--------|-------------|
| `./configure` | Detect system dependencies |
| `make` | Build the self-hosting compiler, the `strada` driver, tools and libraries. **Does not** build `strada-interp` (bytecode VM interpreter) — run `make interpreter` explicitly if you need it. |
| `make quick` | Fast rebuild of `./stradac` from the existing `./stradac` (skips the bootstrap chain; for compiler development) |
| `make libs` | Build all standard libraries as **module-only `.o`** files (DBI, crypt, ssl, readline, Eval). Programs that `use Foo;` auto-detect the sibling `.o`. No `.so` is built by default. |
| `make lib-dbi` | Build DBI as `.o` with detected database drivers (`link_lib` propagates `-lmysqlclient`/`-lsqlite3`/`-lpq` to the final link). |
| `make lib-crypt` | Build crypt library as `.o`. |
| `make lib-ssl` | Build SSL library as `.o`. |
| `make lib-readline` | Build readline library as `.o`. |
| `make interpreter` | Build the bytecode VM interpreter (`strada-interp`). Opt-in — `strada --repl` and `strada --script` go through `strada-jit` instead by default. |
| `make tools` | Build tools (stradadoc, strada-soinfo, strada-proftext, strada-profhtml, strada-jit, strada-fmt, strada-lint, strada-lsp, strada-forma, pacco, etc.) |
| `make run PROG=name` | Compile and run `examples/name.strada` |
| `make test` | Run runtime tests |
| `make test-selfhost` | Verify compiler can compile itself |
| `make test-suite` | Run comprehensive test suite (`QUICK=1 make test-suite` for a faster, less thorough run) |
| `make examples` | Build all example programs |
| `make uninstall` | Remove an installed copy |
| `make install` | Install to system (default: /usr/local). Builds libs first so the precompiled `.o`s ship with the install. |
| `make clean` | Remove all build artifacts |
| `make help` | Show all available targets |

## Compilation Options

### Using the Wrapper Script

The `./strada` wrapper script provides a convenient interface:

```bash
# Compile to executable (default)
./strada program.strada          # Creates ./program

# Compile and run immediately
./strada -r program.strada

# Keep the generated C code
./strada -c program.strada       # Creates program.c and ./program

# Include debug symbols
./strada -g program.strada       # Adds -g to gcc

# Specify output name
./strada -o myapp program.strada
```

### Using stradac Directly

For more control:

```bash
# Compile Strada to C
./stradac program.strada program.c

# Compile C to executable
gcc -o program program.c runtime/strada_runtime.c -Iruntime -ldl -lm

# With threading support
gcc -o program program.c runtime/strada_runtime.c -Iruntime -ldl -lm -lpthread

# With debug symbols
gcc -g -o program program.c runtime/strada_runtime.c -Iruntime -ldl -lm

# For FFI with rdynamic
gcc -rdynamic -o program program.c runtime/strada_runtime.c -Iruntime -ldl -lm
```

## Directory Structure

After building:

```
strada/
├── stradac              # Self-hosting compiler executable
├── strada               # Wrapper script for easy compilation (thin shim)
├── strada-driver        # Compiled driver the shim execs (built from tools/strada-driver.strada)
├── runtime/
│   ├── strada_runtime.c # Runtime library (link with programs)
│   └── strada_runtime.h # Runtime header
├── compiler/
│   ├── AST.strada       # Compiler source (AST definitions)
│   ├── Lexer.strada     # Compiler source (tokenizer)
│   ├── Parser.strada    # Compiler source (parser)
│   ├── Semantic.strada  # Compiler source (semantic analysis)
│   ├── CodeGen*.strada  # Compiler source (code generator: CodeGen, CodeGenExpr, CodeGenStmt, CodeGenBuiltins)
│   └── Main.strada      # Compiler source (entry point)
├── interpreter/
│   ├── Main.strada      # Interpreter driver (REPL + file execution)
│   ├── vm_compiler.c    # AST to bytecode compiler
│   ├── vm.c         # Bytecode VM dispatch loop
│   └── Combined.strada  # Combined source (generated)
├── bootstrap/
│   └── stradac          # Bootstrap compiler (frozen)
├── examples/            # Example programs
├── lib/                 # Standard library modules
│   └── Strada/
│       ├── Interpreter.strada  # Interpreter / Eval library (bytecode VM session)
│       └── JIT.strada          # JIT eval library
└── docs/                # Documentation
```

## Platform-Specific Notes

### Linux

Standard build should work. Ensure development packages are installed:

```bash
# Debian/Ubuntu
sudo apt-get install build-essential

# Fedora/RHEL
sudo dnf install gcc make

# Arch
sudo pacman -S base-devel
```

For Perl integration:
```bash
# Debian/Ubuntu
sudo apt-get install libperl-dev

# Fedora/RHEL
sudo dnf install perl-devel
```

### macOS

Install Xcode Command Line Tools:

```bash
xcode-select --install
```

Note: Use `libSystem` instead of explicit `-ldl` (it's included automatically).

### WSL (Windows Subsystem for Linux)

Follow Linux instructions. WSL2 recommended for best performance.

## Troubleshooting

### "gcc: command not found"

Install GCC:
```bash
# Ubuntu/Debian
sudo apt-get install gcc

# macOS
xcode-select --install
```

### "cannot find -ldl"

On some systems, libdl is part of libc:
```bash
# Try without -ldl
gcc -o program program.c runtime/strada_runtime.c -Iruntime -lm
```

### "strada_runtime.h: No such file"

Ensure you're including the runtime directory:
```bash
gcc -o program program.c runtime/strada_runtime.c -Iruntime -ldl -lm
```

### Bootstrap compiler fails

Try rebuilding from scratch:
```bash
make clean
cd bootstrap && make clean && make
cd .. && make
```

### Self-hosting verification fails

This may indicate a bug. Try:
```bash
# Use bootstrap compiler directly
./bootstrap/stradac program.strada output.c
gcc -o program output.c runtime/strada_runtime.c -Iruntime -ldl -lm
```

## Building Optional Components

The `./configure` script detects available libraries automatically. After running configure, use `make libs` to build all detected libraries.

### Database Support (DBI)

```bash
# Install database development files
sudo apt-get install libmysqlclient-dev  # MySQL
sudo apt-get install libsqlite3-dev      # SQLite (usually pre-installed)
sudo apt-get install libpq-dev           # PostgreSQL

# Run configure to detect databases
./configure

# Build the DBI library with detected drivers
make lib-dbi

# Check which drivers were enabled
# (shown during make lib-dbi output)
```

### Perl 5 Integration

```bash
# Install Perl development files
sudo apt-get install libperl-dev  # Debian/Ubuntu

# Build the Perl FFI library
cd lib/perl5
make

# Test
cd ../..
./strada -r examples/test_perl5.strada
```

### SSL/TLS Support

```bash
# Install OpenSSL development files
sudo apt-get install libssl-dev  # Debian/Ubuntu

# Run configure (detects OpenSSL)
./configure

# Build the SSL library
make lib-ssl

# Test
./strada -r examples/test_ssl.strada
```

### Password Hashing (crypt)

```bash
# Usually available by default on Linux
# Build the crypt library
make lib-crypt
```

### Readline (for REPL)

```bash
# Install readline development files
sudo apt-get install libreadline-dev  # Debian/Ubuntu

# Run configure and build
./configure
make lib-readline
```

## Verifying Installation

Run the test suite to verify everything works:

```bash
# Quick smoke test
./strada -r examples/test_simple.strada

# Full test suite
./t/run_tests.sh

# Expected output: All tests should pass
```

Create a test program:

```bash
cat > hello.strada << 'EOF'
func main() int {
    say("Strada is installed correctly!");
    return 0;
}
EOF

./strada -r hello.strada
rm hello.strada hello
```

## Updating

To update to the latest version:

```bash
git pull
make clean
make
make test
```

## Uninstalling

If you installed system-wide:

```bash
sudo make uninstall
```

For local installation, simply delete the repository:

```bash
rm -rf strada/
```
