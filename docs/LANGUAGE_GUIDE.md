# Strada Language Guide

## Table of Contents

1. [Introduction](#introduction)
2. [Getting Started](#getting-started)
3. [Basic Syntax](#basic-syntax)
4. [Data Types](#data-types)
5. [Variables](#variables)
6. [Operators](#operators)
7. [Control Flow](#control-flow)
8. [Exception Handling](#exception-handling)
9. [Functions](#functions)
    - [Anonymous Functions (Closures)](#anonymous-functions-closures)
10. [Arrays](#arrays)
11. [Hashes](#hashes)
12. [References](#references)
13. [Strings](#strings)
14. [File I/O](#file-io)
15. [Regular Expressions](#regular-expressions)
16. [Process Control](#process-control)
17. [Inter-Process Communication](#inter-process-communication)
18. [Multithreading](#multithreading)
19. [Async/Await](#asyncawait)
20. [Packages and Modules](#packages-and-modules)
    - [Object-Oriented Programming](#object-oriented-programming)
    - [Moose-Style Declarative OOP](#moose-style-declarative-oop)
    - [Operator Overloading](#operator-overloading)
21. [The `core::` Namespace](#the-core-namespace)
22. [C Interoperability](#c-interoperability)
23. [Perl Integration](#perl-integration)
24. [Built-in Functions](#built-in-functions)
25. [Best Practices](#best-practices)

---

## Introduction

Strada is a strongly-typed, compiled programming language that combines Perl's expressive syntax with static typing and C-level performance. It compiles to C code, which is then compiled to native executables.

### Key Features

- **Perl-like syntax**: Familiar sigils ($, @, %), expressive operators
- **Typed**: Variables have types (explicit or inferred from sigil)
- **Compiles to C**: Native performance, easy C interop
- **Self-hosting**: The compiler is written in Strada itself
- **Reference counting**: Automatic memory management
- **Rich standard library**: Strings, arrays, hashes, regex, I/O
- **Magic namespaces**: `core::` (preferred; `sys::` is a legacy alias) for libc functions, `math::` for math functions

### Philosophy

Strada aims to be:
- **Readable**: Clear, expressive syntax
- **Safe**: Strong typing catches errors at compile time
- **Fast**: Compiles to efficient C code
- **Practical**: Rich built-in functions for real-world tasks

---

## Getting Started

### Installation

```bash
# From the top of the source tree, build the compiler
make

# Verify it works
./stradac --help
make test
```

### Hello World

Create `hello.strada`:

```strada
func main() int {
    say("Hello, World!");
    return 0;
}
```

Compile and run:

```bash
# One-step compilation (recommended)
./strada hello.strada           # Creates ./hello
./strada -r hello.strada        # Compile and run immediately

# Or use make (for files in `examples/`)
make run PROG=test_simple

# Two-step compilation (manual)
./stradac hello.strada hello.c
gcc -o hello hello.c runtime/strada_runtime.c -Iruntime -ldl -lm
./hello
```

### Program Structure

Every Strada program needs a `main` function:

```strada
func main() int {
    # Your code here
    return 0;
}
```

### Compiler Options

```bash
./stradac input.strada output.c    # Compile Strada to C
./stradac --help                   # Show help
```

(`./stradac --help` prints the version banner; there is no separate `--version` flag.)

---

## Basic Syntax

### Comments

```strada
# This is a single-line comment

# Multi-line comments use multiple # symbols
# Like this
# And this
```

### Statements

Statements end with semicolons (the last one in a block may leave it out: `if ($ok) { say("yes") }`):

```strada
my int $x = 10;
say($x);
$x = $x + 1;
```

### Blocks

Blocks are enclosed in curly braces:

```strada
if ($condition) {
    # statements
}

while ($running) {
    # statements
}
```

---

## Data Types

### Primitive Types

| Type | Description | Example |
|------|-------------|---------|
| `int` | 64-bit integer | `42`, `-17`, `0` |
| `num` | 64-bit floating point | `3.14`, `-0.5`, `1e10` |
| `str` | String | `"hello"`, `'world'` |
| `void` | No value (for functions) | - |

### Compound Types

| Type | Description | Sigil |
|------|-------------|-------|
| `array` | Ordered list of values | `@` |
| `hash` | Key-value pairs | `%` |
| `scalar` | Single value or reference | `$` |

### Extended C Types (for C interop via `__C__` blocks)

| Type | C Equivalent |
|------|--------------|
| `char` | `char` |
| `float` | `float` |
| `double` | `double` |
| `bool` | `bool` |
| `int8`, `int16`, `int32`, `int64` | `int8_t`, etc. |
| `uint8` (or `byte`), `uint16`, `uint32`, `uint64` | `uint8_t`, etc. |
| `size_t` | `size_t` |

**Note:** Use `int` to store C pointers (64-bit), not a special pointer type.

---

### Checked Types (`use strict "types";`)

By default a type annotation converts: `my int $n = "12abc";` makes `$n` the
integer 12. A file that starts with `use strict "types";` turns type
mismatches into compile errors instead, from that line to the end of the file:

```strada
use strict "types";

func total(array<int> @prices, num $tax) num {
    my int $sum = 0;
    foreach my int $p (@prices) { $sum += $p; }
    return $sum * (1 + $tax);
}

func main() int {
    my array<int> @list = (10, 20, 30);
    my hash<str, int> %age = ();      # hash<int> means the same
    my str $in = "0.5";

    push(@list, "forty");             # error: storing a str value in '@list' (declared array<int>)
    $age{"bob"} = "old";              # error
    my int $half = $list[0] / 2;      # error: `/` gives a num; write int($list[0] / 2)
    say(total(@list, $in));           # error: argument 2 expected num, got str
    say(total(@list, $in + 0));       # fine: explicit conversion
    return 0;
}
```

- **What is checked:** `my` and `our` initializers, `=` assignments to
  declared scalars, call arguments, `return` values, and values put into a
  variable, parameter or function result declared with an element type (`array<T>`,
  `hash<T>`, `hash<str, T>`): literal initializer and assignment lists
  (`(1, 2)`, `(a => 1)`), `$a[i] = v`, `$h{k} = v`, `push`, `unshift`, a
  `foreach` variable's declared type, and array arguments. A hash list that
  contains something other than plain scalar expressions (`(%base, k => 1)`,
  a call) is not checked.
- **Element types** are `int`, `num`, `str`, `scalar` or a class name. An
  element read (`$list[0]`, `$age{"k"}`, `shift(@list)`) has that type.
- **Conversions:** `int` to `num` is implicit. `num` to `int` needs the
  cast `int(...)`: `/` always gives a `num`, so integer division is written
  `my int $days = int($diff / 86400);` (it truncates toward zero, as the
  implicit conversion did). `%` is integer modulo and needs no cast. Text to
  a number needs arithmetic (`$s + 0`) or `int($s)`, and a number to text
  needs `"" . $n`. A one-character single-quoted literal fits both `int`
  (its character code) and `str`: `my int $c = '/';`.
- **Gradual:** `scalar`, unannotated variables and plain `array`/`hash` are
  not checked in either direction, so untyped code and typed code mix freely.
- **Everything in the file:** functions, methods, method modifiers,
  closures, BEGIN/END blocks and file-level `my`/`our` initializers.
- **Per file:** a strict module does not make its users strict, and a strict
  program does not check the modules it uses.
- `strada-interp FILE` reports the same type errors and does not run the
  program. It enforces the type checks only: other things only the compiler
  rejects still run in the VM as before. `-e` code and the REPL are not
  checked. Without the pragma nothing
  changes; `--strict-types` reports the same mismatches as warnings (except
  `num` to `int`, which stays silent there).
- **Objects:** where the compiler knows an object's class it checks method
  arguments against the method's parameters, gives the call the method's
  declared return type, and checks `Pkg::new(name => value)` against the
  attribute types (generated constructors; inherited attributes too). The
  class is known for `$self` in a class's own functions, a variable declared
  `my $v = Pkg::new(...)` that the function never assigns again, a typed
  `catch (Pkg $e)` variable, a class name (`Pkg->m(...)`) and
  `SUPER::m(...)`.
- **`our`, file-level and returned containers:** an `our` or file-level
  `my` container with an element type is checked like a local one, wherever
  it is used (each use follows the declaration it refers to, so `@log` may
  be `array<str>` in one package and `array<int>` in another). A function
  declared `array<T>` / `hash<T>` has its `return` values checked, and its
  result counts as a typed container where it is stored, pushed, passed or
  looped over: `my array<int> @a = names();` is an error when `names()`
  returns `array<str>`. A function-level `our @x;` without an element type
  is unchecked even when another declaration of `@x` has one.
- **Class element types:** `array<Dog>`, `hash<str, Dog>` and
  `hash<Dog>` hold objects of that class or a subclass (a role counts).
  Storing an object the compiler knows to be of an unrelated class, or an
  `int`/`num`/`str` value, is an error; so is putting an `array<Cat>` into
  an `array<Dog>`. What is read back out (`$dogs[0]`, `shift`/`pop`, a
  `foreach` variable, `my $d = $dogs[0]`) is known to be a `Dog`, so its
  method calls are checked. An `array<Animal>` may go into an `array<Dog>`
  (it may hold Dogs, and there is no cast). Objects of unknown class are
  accepted, a class no package of the program declares is not checked,
  and a program that calls `inherit()` at run time gets no class
  comparisons. An object stored in an `array<int>` is not flagged.
- **Not checked yet:** method calls on any other object (a parameter, a
  function's result, an element of a container without a class element
  type, a file-level variable), on a
  method with an `around` modifier, and through `$self` on a method a
  subclass overrides; nested element types are a
  syntax error.
- **Bare `use strict;`** is accepted and does nothing (Strada already
  requires declared variables); it does not turn type checking on.
- Element types are checked at compile time only. Storage is unchanged, so a
  value that reaches the container through untyped code is not converted.

### What typing buys in speed

The pragma itself only adds compile-time checks. The speed comes from the
types, with or without it:

| What you type | What the compiler does |
|---|---|
| `my int $i`, `my num $x` locals | plain C `int64_t` / `double`, no allocation |
| `int` parameters | no reference counting on entry or exit |
| `has rw num $x`, `has rw int $n`, used in the class's own methods | arithmetic in C numbers, written back into the attribute's slot; the call site remembers where the attribute lives |
| `foreach my int $v (@a)` with a body that only reads `$v` | the loop variable is a C integer |
| `/` and `**` assigned to a `num` | plain C arithmetic, no temporary value |

No speed difference yet: element types (`array<int>`, `hash<str, num>` are
checked, storage is unchanged), `str`, and method calls on an object whose
class the compiler cannot see (one taken out of an array, a `scalar`
parameter).

## Variables

### Declaration

Variables are declared with `my`, an optional type, a sigil, and a name:

```strada
# With explicit types
my int $count = 0;           # Scalar integer
my str $name = "Alice";      # Scalar string
my num $pi = 3.14159;        # Scalar number
my array @items = ();        # Empty array
my hash %data = ();          # Empty hash

# Without type annotations (type inferred from sigil)
my $count = 0;               # Defaults to scalar
my @items = ();              # Defaults to array
my %data = ();               # Defaults to hash
```

### Constants

Use `const` to declare compile-time constants:

```strada
const int MAX_SIZE = 100;    # Global const -> C #define
const str VERSION = "1.0.0"; # No runtime overhead
const num PI = 3.14159;      # Sigil is optional for const

func example() void {
    const int LOCAL_LIMIT = 50;  # Local const
    # ...
}
```

A constant cannot be assigned (`MAX_SIZE = 5`, `MAX_SIZE++` are compile
errors), and its value is converted to the declared type (`const int A = "12abc"`
is 12). `Pkg::NAME` names another package's constant.

An enum belongs to the package it is declared in. `Status::DONE` means the
current package's enum `Status`, else the only other one of that name; when
several packages have one, write `Pkg::Status::DONE`. An unknown member and a
member named twice are compile errors. Native structs belong to their package
in the same way.

Global constants with literal values compile to C `#define` macros with zero runtime overhead. Local constants are regular variables that get initialized once.

### Sigils

Sigils indicate variable type and context:

| Sigil | Meaning | Example |
|-------|---------|---------|
| `$` | Scalar (single value) | `$name`, `$count` |
| `@` | Array | `@items`, `@numbers` |
| `%` | Hash | `%config`, `%user` |

### Naming Rules

- Start with a letter or underscore
- Contain letters, numbers, underscores
- Case-sensitive (`$Name` ≠ `$name`)

```strada
my int $valid_name = 1;
my int $_also_valid = 2;
my int $CamelCase = 3;
my int $with123numbers = 4;
```

### Our Variables (Package-Scoped Globals)

Use `our` to declare package-scoped globals backed by the runtime global registry. Type annotations are optional:

```strada
our int $count = 0;
our str $name = "hello";
our $bar = "untyped";        # Defaults to scalar

package Config;
our str $host = "localhost";
our int $port = 8080;

package main;

func show() void {
    say($count);           # Reads from global registry
    $count = $count + 1;   # Writes to global registry
}

func main() int {
    show();                # 0
    show();                # 1
    $count += 10;          # Compound assignment works
    $name .= " world";    # String concat works
    return 0;
}
```

Unlike `my` globals (compiled to C global variables), `our` globals use `strada_global_set/get`, making them accessible across dynamically loaded modules (`import_lib`).

### Local Variables (Dynamic Scoping)

Use `local` to temporarily override an `our` variable. The original value is automatically restored when the enclosing scope exits, providing dynamic (not lexical) scoping -- just like Perl's `local`:

```strada
our str $greeting = "Hello";

func inner() void {
    say($greeting);  # Sees the dynamically-scoped value
}

func outer() void {
    local $greeting = "Bonjour";
    inner();         # Prints "Bonjour"
}

func main() int {
    inner();         # Prints "Hello"
    outer();         # inner() sees "Bonjour"
    inner();         # Prints "Hello" again (restored)
    return 0;
}
```

Key points about `local`:
- Only works with `our` variables (not `my` variables), and on elements
- An element of an array or hash can be localized wherever the container lives,
  also a `my` one or one reached through a reference: `local $h{"k"} = 1;`,
  `local $a[2] = 1;`, `local $self->{"opts"}{"debug"} = 1;`. The rest of the
  container is untouched, and an element that was not there is gone again
  afterwards
- The original value is restored on scope exit, even if the scope exits via exception (`throw`/`die`)
- Works correctly with `try`/`catch` blocks
- Useful for temporarily changing global configuration (e.g., debug flags, output settings)

### Scope

Variables are lexically scoped to their enclosing block:

```strada
func example() void {
    my int $outer = 1;
    
    if ($outer == 1) {
        my int $inner = 2;  # Only visible in this block
        say($outer);        # OK - outer is visible
    }
    
    # $inner is not visible here
}
```

---

## Operators

### Arithmetic

| Operator | Description | Example |
|----------|-------------|---------|
| `+` | Addition | `$a + $b` |
| `-` | Subtraction | `$a - $b` |
| `*` | Multiplication | `$a * $b` |
| `/` | Division | `$a / $b` |
| `%` | Modulo | `$a % $b` |

### String

| Operator | Description | Example |
|----------|-------------|---------|
| `.` | Concatenation | `$str1 . $str2` |
| `.=` | Append | `$str .= "more"` |
| `x` | Repetition | `$str x 3` |

The `x` operator repeats a string a given number of times, just like in Perl:

```strada
my str $line = "-" x 40;       # "----------------------------------------"
my str $abc = "ab" x 3;        # "ababab"

my int $n = 5;
my str $stars = "*" x $n;      # "*****"

# Same precedence as *, /, %
my str $border = "=-" x 20 . "=";
```

### Comparison (Numeric)

| Operator | Description | Example |
|----------|-------------|---------|
| `==` | Equal | `$a == $b` |
| `!=` | Not equal | `$a != $b` |
| `<` | Less than | `$a < $b` |
| `>` | Greater than | `$a > $b` |
| `<=` | Less or equal | `$a <= $b` |
| `>=` | Greater or equal | `$a >= $b` |
| `<=>` | Spaceship (returns -1, 0, 1) | `$a <=> $b` |

### Comparison (String)

| Operator | Description | Example |
|----------|-------------|---------|
| `eq` | Equal | `$s1 eq $s2` |
| `ne` | Not equal | `$s1 ne $s2` |
| `lt` | Less than | `$s1 lt $s2` |
| `gt` | Greater than | `$s1 gt $s2` |
| `le` | Less or equal | `$s1 le $s2` |
| `ge` | Greater or equal | `$s1 ge $s2` |

### Logical

| Operator | Description | Example |
|----------|-------------|---------|
| `&&` | Logical AND | `$a && $b` |
| `\|\|` | Logical OR | `$a \|\| $b` |
| `!` | Logical NOT | `!$a` |

### Assignment

| Operator | Description | Example |
|----------|-------------|---------|
| `=` | Assign | `$x = 10` |
| `+=` | Add and assign | `$x += 5` |
| `-=` | Subtract and assign | `$x -= 3` |
| `.=` | Concatenate and assign | `$s .= "!"` |

### How an expression is evaluated

These follow Perl, and are the same compiled and under `strada-interp`.

- **Operands run left to right**: `f() + g()`, `(a(), b(), c())`,
  `[a(), b()]`, `{k => a(), j => b()}` and builtin arguments call in the
  order written.
- **A variable or element operand is read when its operator runs**, after
  the other operands of that operator. So it sees what a later operand
  assigned:

  ```strada
  my int $x = 1;
  func bump() int { $x = 10; return 5; }
  say($x + bump());        # 15: $x is read after bump() ran
  say(($x + 0) + bump());  # computed operands are taken where written
  ```

  The same holds for `$a[0] . f()`, `($h{"k"}, f())`, `g($x, f())` and a
  method call's receiver (`$o->m(f())` uses what `f` left in `$o`).
  Subscripts still run where they are written.
- **Compound assignment reads its target after the right side**:
  `$x += f()` adds to what `f` left in `$x`; `$h{"n"} .= f()` appends to
  what `f` left in the element. If `f` removed the element or shifted or
  refilled the container, the update is dropped.
- **Element assignment** `CONT[SUB] = VALUE` evaluates VALUE, then the
  expression naming the container, then the subscript:
  `$b[$n++] = substr($s, $n, 1)` reads the old `$n` in `substr`.
- **`@a = LIST` and `%h = LIST` refill the variable's own container**, so
  a reference taken earlier sees the new contents:

  ```strada
  my array @row = (1, 2);
  my scalar $r = \@row;
  @row = (9);
  say(scalar(@{$r}));      # 1
  push(@rows, [@row]);     # [@row] is the way to keep a snapshot
  ```
- **`my %h = $ref` copies** the hash the reference points to (so does
  `%h = $ref`, `my %h = $obj->config()`, `my %h = $r // {}`). Changing
  `%h` does not change the caller's hash; write `$ref->{"k"} = ...` for
  that.
- **`$_` in a loop is the element**, also for the functions the loop calls:
  `foreach (@a) { trim_it(); }` changes `@a` when `trim_it` assigns `$_`. A
  function that uses `$_` for itself (`while (<$fh>)`, `$_ = ...`) must say
  `local $_;` first, or it overwrites its caller's element.
- **`\$a[0]` and `\$h{"k"}` alias the element**: assigning to the element
  afterwards is visible through the reference, and a store through the
  reference changes the element. After `shift` / `splice` the reference
  stays with its element; a reference to a removed element keeps the value
  it had.

### Integers and floating point

- Integer arithmetic that overflows 64 bits promotes, as in Perl: signed
  to unsigned to floating point. An `int`-declared variable holds 64 bits:
  arithmetic on `int`-typed operands wraps, an unsigned value stored in an
  `int` keeps its bits, and a floating-point value saturates (NaN is 0).
- `/` and `**` give an integer when the result is exact and too large for
  a double to hold exactly; otherwise a floating-point number.
  `num(EXPR)` forces floating point, `int(EXPR)` truncates.
- Bit operators (`& | ^ ~ << >>`) work on 64 unsigned bits, as in Perl:
  `~0` is 18446744073709551615 and `-1 >> 60` is 15. When every operand is
  declared `int` the result is signed and `>>` keeps the sign: `my int $i =
  -8; $i >> 1` is -4. Storing an unsigned result in an `int` keeps its bits
  (`my int $m = ~0;` is -1). `%` takes unsigned operands too, and an
  operand of 2**64 or more is taken as a floating-point number (`1e20 % 7`
  is 2, `5 % "inf"` is 5). A shift by 64 or more leaves 0 (or the sign);
  a negative count shifts the other way.
- A scalar variable, parameter, result or attribute declared `int8` to
  `int64`, `uint8` (`byte`) to `uint64` or `size_t` keeps its range: what is
  stored is converted as in C, by keeping the low bits. `my uint8 $b = 300;`
  is 44, and 255 plus one is 0. Elements of arrays and hashes are not
  converted, and neither is what `foreach` puts in its variable or what
  is written through a reference. `float` does not round to 32 bits.
- Comparisons (`== != < <= > >= <=>`) are exact for integers of any size
  (`9007199254740993 == 9007199254740992` is false). An integer against a
  floating-point number compares as two floating-point numbers.
- A floating-point number prints with 15 significant digits (`%.15g`):
  `2 ** 53` is one and prints `9.00719925474099e+15`; the integer
  `9007199254740992` prints in full.
- `++` on a string of letters and digits, or of digits with a leading
  zero, counts in the string: `"az"` becomes `"ba"`, `"007"` becomes
  `"008"`. A range between two strings does the same, so `"01" .. "10"`
  keeps its zeros; `"1" .. "10"` counts numbers.
- A range may end at the largest integer; `foreach my $i (A .. B)` stops
  there.

---

## Control Flow

### If/Elsif/Else

Both `elsif` and `else if` are supported — they are interchangeable:

```strada
if ($score >= 90) {
    say("A");
} elsif ($score >= 80) {
    say("B");
} else if ($score >= 70) {
    say("C");
} else {
    say("F");
}
```

### While Loop

```strada
my int $i = 0;
while ($i < 10) {
    say($i);
    $i = $i + 1;
}
```

### For Loop

C-style for loop:

```strada
for (my int $i = 0; $i < 10; $i = $i + 1) {
    say($i);
}
```

### Foreach Loop

Iterate over array elements directly:

```strada
# With inline variable declaration
my array @colors = ();
push(@colors, "red");
push(@colors, "green");
push(@colors, "blue");

foreach my str $color (@colors) {
    say($color);
}

# With existing variable: it has its old value again after the loop
my scalar $item;
foreach $item (@colors) {
    say("Color: " . $item);
}

# With implicit $_ (no variable specified)
foreach (@colors) {
    say($_);
}

# With a list
foreach my str $fruit ("apple", "banana", "cherry") {
    say($fruit);
}
```

### Unless and Until

`unless` is the opposite of `if` — it executes when the condition is **false**:

```strada
unless ($logged_in) {
    say("Please log in");
}

# With elsif and else
unless ($valid) {
    say("Invalid input");
} elsif ($partial) {
    say("Partially valid");
} else {
    say("Processing...");
}
```

`until` is the opposite of `while` — it loops while the condition is **false**:

```strada
my int $count = 0;
until ($count >= 10) {
    say($count);
    $count = $count + 1;
}
```

### Loop Control

```strada
while (1) {
    my str $input = readline();

    if ($input eq "quit") {
        last;   # Break out of loop
    }

    if ($input eq "") {
        next;   # Skip to next iteration
    }

    say("You entered: " . $input);
}
```

### Redo

`redo` restarts the current loop iteration **without** re-checking the condition or advancing the iterator:

```strada
my int $attempts = 0;
while ($attempts < 3) {
    $attempts = $attempts + 1;
    my str $input = readline();
    if ($input eq "") {
        say("Input required, try again");
        redo;  # Restart this iteration (don't increment $attempts again)
    }
    say("Got: " . $input);
}
```

### Statement Modifiers

Perl-style postfix modifiers let you write concise one-liners:

```strada
# Postfix if/unless
say("verbose output") if $verbose;
say("warning: not ready") unless $ready;

# Postfix while/until
$i = $i + 1 while $i < 10;
$count = $count + 1 until $count >= 5;

# Postfix for/foreach: $_ is each element
say($_) for @names;
$total += $_ foreach (1..10);

# Works with return, last, next, redo
return 0 if $error;
return $value unless $invalid;
last if $done;
next unless $valid;
```

### Declaring Variables in Conditions

A condition of `if`, `unless`, `elsif`, `while` or `until` may declare a
variable with `my` anywhere inside it. The variable is scoped to that
statement:

```strada
while (defined(my str $line = <$fh>)) {
    say("got: " . $line);
}
if ((my int $n = scalar(@items)) > 10) {
    say("too many: " . $n);
}
```

### Labeled Loops

Labels allow you to break out of or continue outer loops from within nested loops:

```strada
OUTER: for (my int $i = 0; $i < 10; $i = $i + 1) {
    INNER: for (my int $j = 0; $j < 10; $j = $j + 1) {
        if ($i * $j > 50) {
            last OUTER;   # Break out of outer loop
        }
        if ($j == 5) {
            next OUTER;   # Skip to next iteration of outer loop
        }
        say($i . " x " . $j . " = " . ($i * $j));
    }
}
```

Label names are typically uppercase by convention. You can use labels with `for`, `foreach`, `while`, and `until` loops. All three loop control statements (`last`, `next`, `redo`) support labels:

```strada
SEARCH: while (1) {
    my str $line = readline($fh);
    if (!defined($line)) {
        last SEARCH;
    }

    for (my int $i = 0; $i < size(@patterns); $i = $i + 1) {
        if ($line =~ /$patterns[$i]/) {
            say("Found match!");
            last SEARCH;   # Exit the outer while loop
        }
    }
}
```

### Goto and Labels

For advanced control flow, Strada supports `goto` with standalone labels:

```strada
func process() void {
    my int $retries = 0;

    RETRY:
    $retries = $retries + 1;

    my int $success = try_operation();
    if (!$success && $retries < 3) {
        say("Retrying...");
        goto RETRY;
    }

    if ($success) {
        say("Success!");
    } else {
        say("Failed after " . $retries . " attempts");
    }
}
```

**Note**: Use `goto` sparingly. In most cases, loops and functions provide cleaner control flow.

---

## Exception Handling

Strada provides try/catch/throw for structured exception handling.

### Basic Try/Catch

```strada
try {
    my int $result = risky_operation();
    say("Result: " . $result);
} catch ($error) {
    say("Error occurred: " . $error);
}
```

### Throwing Exceptions

Use `throw` to raise an exception:

```strada
func divide(num $a, num $b) num {
    if ($b == 0) {
        throw "Division by zero";
    }
    return $a / $b;
}

func main() int {
    try {
        my num $result = divide(10, 0);
        say("Result: " . $result);
    } catch ($e) {
        say("Caught: " . $e);  # "Caught: Division by zero"
    }
    return 0;
}
```

### Nested Exception Handling

Exceptions propagate through the call stack until caught:

```strada
func level3() void {
    throw "Error from level 3";
}

func level2() void {
    level3();
}

func level1() void {
    level2();
}

func main() int {
    try {
        level1();  # Exception propagates up
    } catch ($e) {
        say("Caught at main: " . $e);
    }
    return 0;
}
```

### Nested Try/Catch Blocks

```strada
try {
    try {
        throw "Inner error";
    } catch ($inner) {
        say("Inner catch: " . $inner);
        throw "Rethrown error";
    }
} catch ($outer) {
    say("Outer catch: " . $outer);
}
```

### Exception Handling Best Practices

1. **Use specific error messages**: Include context in your throw statements
2. **Catch at appropriate levels**: Don't catch exceptions too early
3. **Clean up resources**: Ensure files and handles are closed even on errors
4. **Don't use for control flow**: Exceptions are for exceptional conditions

```strada
# Good: Specific error message, thrown where the problem is detected
func process_file(str $path) void {
    my scalar $fh = core::open($path, "r");
    if (!defined($fh)) {
        throw "File not found: " . $path;
    }

    # Process file...
    core::close($fh);
}

func main() int {
    try {
        process_file("config.txt");
    } catch ($e) {
        say("Error: " . $e);
        return 1;
    }
    return 0;
}
```

---

## Functions

### Declaration

`fn` is shorthand for `func` and can be used interchangeably everywhere.

```strada
func function_name(type $param1, type $param2) return_type {
    # function body
    return value;
}

# Types are optional (params and return type default to scalar):
func function_name($param1, $param2) {
    return value;
}

# fn is shorthand for func:
fn add($a, $b) { return $a + $b; }
```

### Examples

```strada
# Simple function
func greet(str $name) void {
    say("Hello, " . $name . "!");
}

# Function with return value
func add(int $a, int $b) int {
    return $a + $b;
}

# Function with multiple parameters
func format_name(str $first, str $last, str $title) str {
    return $title . " " . $first . " " . $last;
}

# Context-sensitive function (like Perl's wantarray)
func flexible() dynamic {
    if (core::wantarray()) {
        my array @r = (1, 2, 3);
        return @r;
    }
    return 42;
}

my array @list = flexible();  # Array context → (1, 2, 3)
my int $val = flexible();     # Scalar context → 42
```

### Calling Functions

```strada
greet("World");
my int $sum = add(10, 20);
my str $name = format_name("John", "Doe", "Dr.");
```

### Optional Parameters

```strada
func greet(str $name, str $greeting = "Hello") void {
    say($greeting . ", " . $name . "!");
}

greet("Alice");           # "Hello, Alice!"
greet("Bob", "Hi");       # "Hi, Bob!"
```

### No-Parens Functions (Implicit `@_`)

You can omit the parameter list entirely. All arguments are available in `@_`, with individual args accessed via `$_[0]`, `$_[1]`, etc. The return type defaults to `scalar`:

```strada
func greet {
    say("Hello, " . $_[0] . "!");
}

func sum_all {
    my $total = 0;
    my $i = 0;
    while ($i < size(@_)) {
        $total = $total + $_[$i];
        $i = $i + 1;
    }
    return $total;
}

greet("World");           # Hello, World!
say(sum_all(1, 2, 3));    # 6

# Use shift/pop (bare forms default to @_)
func process {
    my $action = shift;    # Same as shift(@_)
    my $target = shift;    # Same as shift(@_)
    say($action . " -> " . $target);
}
```

### Variadic Functions

Variadic functions accept a variable number of arguments. The variadic parameter must be the last parameter and uses array sigil `@` with ellipsis prefix `...`:

```strada
# Basic variadic function
func sum(int ...@nums) int {
    my int $total = 0;
    foreach my int $n (@nums) {
        $total = $total + $n;
    }
    return $total;
}

# Call with any number of arguments
say(sum(1, 2, 3));           # 6
say(sum(10, 20, 30, 40));    # 100
say(sum());                  # 0 (empty is valid)
```

#### Fixed Parameters Before Variadic

You can have fixed parameters before the variadic one:

```strada
func format_nums(str $prefix, str $sep, int ...@nums) str {
    my str $result = $prefix;
    my int $first = 1;
    foreach my int $n (@nums) {
        if ($first == 0) { $result = $result . $sep; }
        $result = $result . $n;
        $first = 0;
    }
    return $result;
}

say(format_nums("Values: ", ", ", 1, 2, 3));  # "Values: 1, 2, 3"
```

#### Spread Operator

Use the spread operator `...@array` to unpack an array into individual arguments:

```strada
my array @values = (10, 20, 30);
say(sum(...@values));                    # 60

# Mix individual args and spread
say(sum(1, ...@values, 99));             # 160 (1 + 10 + 20 + 30 + 99)

# Multiple spreads
my array @more = (100, 200);
say(sum(...@values, ...@more));          # 360
```

### Function attributes

```strada
package Web::Attrs;
our hash %flags;

func MODIFY_CODE_ATTRIBUTES(scalar $pack, str $name, scalar $ref, ...@attrs) array {
    my array @unknown = ();
    foreach my $a (@attrs) {
        if ($a eq "Index" || $a =~ /^Path\(/) { $flags{$pack . "::" . $name} = $a; }
        else { push(@unknown, $a); }
    }
    return @unknown;              # anything returned is an error
}

package Shop;
extends Web::Attrs;

func home(scalar $self) str :Index { return "home"; }
func item(scalar $self) :Path('item/(\d+)') :Index { return "item"; }
func legacy :Index { my $self = shift; return "legacy"; }
```

An attribute is `:Name` or `:Name(ARGUMENT)`, written after the parameter
list and return type and before the body (after the name, for a function
without a parameter list). Several may follow each other. They mean
nothing to the language: before `main` runs, in the order the functions
are written, each attributed function's package is asked through

```strada
PKG->MODIFY_CODE_ATTRIBUTES($name, \&PKG::name, "Name", "Name(ARGUMENT)", ...)
```

which is an ordinary method, so a base class can supply it. The handler
receives the package, the function's name, a reference to it, and each
attribute as the text that was written; whatever it returns is the list of
attributes it does not know. Rules:

- An attribute that is handed back, and an attribute in a package with no
  `MODIFY_CODE_ATTRIBUTES` of its own or inherited, end the program before
  `main` with "Invalid CODE attribute: ..." naming the function. A
  misspelt attribute is never ignored.
- ARGUMENT is raw text: it is not evaluated, quotes included. It must
  touch the name (`:Path('x')`, not `:Path ('x')`), stay on one line, and
  be followed by `{` or another attribute. Parentheses inside it must
  balance, except inside quotes.
- The class must have its parent when the attributed function is reached:
  use `extends`, or `use` a module whose `import` function calls
  `inherit($pkg, ...)` (see the `import` hook), or an `inherit()` call in
  a `BEGIN` block written above the function.
- In package main the handler is the function `MODIFY_CODE_ATTRIBUTES`
  itself (package main has no methods); a program without one does not
  compile (under strada-interp it fails at start-up).
- Differences from Perl: the handler gets the name as well as the
  reference; attributes go after the signature; there are no built-in
  attributes (`:lvalue`, `:method`) and none on variables or anonymous
  functions.
- When they are applied: in a program or library built from source, where
  a `BEGIN` block written after the function would run. In a module
  object (`strada -M`), and in a library that links module objects, once
  everything is loaded: at the start of `main`, or when the shared
  library has been loaded (`import_lib`, `core::dl_open`), so after every
  `BEGIN` block of those units. Such a library needs a host built with
  this runtime (it calls `strada_attr_defer`); a C program that loads one
  with its own `dlopen` calls `strada_attr_run_pending()` afterwards.
- A program without attributes compiles to exactly the C it did before.

### The `import` hook

`use Mod LIST;` calls `Mod::import(PACKAGE, LIST)` when the module defines
`import`. PACKAGE is the package the `use` line is in, so a module can act
on whoever uses it:

```strada
package Framework;
func import(str $pkg, hash %options) void {
    inherit($pkg, "Framework::Base");      # every user becomes a subclass
}

package Page;
use Framework (redirect => 1, mapping => { admin => "Admin::Page" });
```

- The call is made where the `use` line is written, in order with the
  `BEGIN` blocks and function attributes of the file, once for every `use`
  (two packages that use the module get two calls). It runs in programs,
  shared libraries and module objects, compiled and in strada-interp.
- `use Mod (LIST);` passes any expressions. `use Mod qw(a b);` passes the
  words and also imports those functions by name. `use Mod;` passes the
  package only. `use Mod ();` loads the module and calls nothing.
- An `import` that declares only the package parameter gets no list.
- `import_lib`, `import_object` and `import_archive` lines call it too,
  with the package and no list.
- Until 2026-12-24 `import` was called once per module, with the module's
  own name, when `main` started, and never in a library.

### Recursion

```strada
func factorial(int $n) int {
    if ($n <= 1) {
        return 1;
    }
    return $n * factorial($n - 1);
}

say(factorial(5));  # 120
```

### Anonymous Functions (Closures)

Strada supports anonymous functions (closures) using the `func` (or `fn`) keyword without a name.
Closures can capture variables from their enclosing scope.

#### Basic Syntax

```strada
# Anonymous function assigned to a scalar
my scalar $add = func (int $a, int $b) { return $a + $b; };

# Call using arrow syntax
my int $result = $add->(3, 4);  # 7
```

#### No Parameters

```strada
my scalar $get_pi = func () { return 3.14159; };
my num $pi = $get_pi->();
```

#### Capturing Variables

Closures capture variables from their enclosing scope. A captured scalar is
copied into the closure when the closure is created:

```strada
my int $multiplier = 10;
my scalar $scale = func (int $n) { return $n * $multiplier; };

say($scale->(5));   # 50
say($scale->(3));   # 30
```

#### Mutation Through Captures

Closures share the lexical binding of captured variables (scalars, arrays, and
hashes). Assignments made inside the closure update the variable in the
enclosing scope (and later changes to the outer variable are seen by sibling
closures and the closure itself):

```strada
my int $count = 0;
my scalar $increment = func () {
    $count = $count + 1;
    return $count;
};

say($increment->());  # 1
say($increment->());  # 2
say($increment->());  # 3
say($count);          # 3
```

To share mutable state with the enclosing scope, capture an array, a hash or a
reference -- the container itself is shared, so changes to its contents are
visible on both sides:

```strada
my hash %state = ("count" => 0);
my scalar $bump = func () {
    $state{"count"} = $state{"count"} + 1;
    return $state{"count"};
};

$bump->();
$bump->();
say($state{"count"});   # 2
```

#### Multiple Captures

Closures can capture multiple variables:

```strada
my int $a = 2;
my int $b = 3;
my int $c = 5;

my scalar $compute = func (int $x) { return $x * $a + $b * $c; };
say($compute->(10));  # 10 * 2 + 3 * 5 = 35
```

#### Passing Closures to Functions

Closures can be passed as arguments for higher-order programming:

```strada
func apply(scalar $f, int $x) int {
    return $f->($x);
}

my scalar $double = func (int $n) { return $n * 2; };
my scalar $triple = func (int $n) { return $n * 3; };

say(apply($double, 5));  # 10
say(apply($triple, 5));  # 15
```

#### Closures with String Return

```strada
my scalar $greet = func (str $name) { return "Hello, " . $name . "!"; };
say($greet->("World"));  # "Hello, World!"
```

---

## Arrays

### Creating Arrays

```strada
my array @empty = ();
my array @numbers = ();
push(@numbers, 1);
push(@numbers, 2);
push(@numbers, 3);
```

### Scalar Context (Array Count)

Assigning an array to a scalar gives its element count:

```strada
my array @items = (10, 20, 30);
my int $n = @items;    # 3 (same as size(@items))
```

### List Flattening

Arrays flatten into a surrounding list, exactly like Perl. Anything that
*is* an array value splices its elements in; references stay single scalars:

```strada
my array @middle = (2, 3, 4);
my array @all = (1, @middle, 5);              # (1, 2, 3, 4, 5)  — array variable
my array @lit = (1, (2, 3), 4);               # (1, 2, 3, 4)     — parenthesized list
my array @fr  = (1, two(), 5);                # flattens the list two() returns (`return @t;`)
my array @sp  = ("a", split(",", "b,c"));     # ("a", "b", "c")  — array builtins flatten
```

Flattens in list context: `@array` variables, parenthesized lists `(…)`,
`map`/`grep`/`sort`, calls that return a list (see "What a call returns"
below), and array-returning
builtins (`split`, `keys`, `values`, `reverse`, …).

Does **not** flatten (they are scalar references, as in Perl): an array ref
`[…]`, a reference `\@a`, or a scalar holding a ref. Use a ref when you want
to nest one array as a single element:

```strada
my array @nested = (1, [2, 3], 4);            # 3 elements: 1, an arrayref, 4
say(size(@nested));                            # 3
say(ref($nested[1]));                          # ARRAY  (it's a reference)
```

A `?:` in a list contributes the chosen branch's elements, and `X // ()` /
`X || ()` contribute X or nothing (as in Perl):

```strada
my array @opt = (0, $verbose ? @extra : (), 9);   # @extra's elements, or nothing
my array @pick = $ok ? @good : ();                # each branch is its own list
my array @some = ($maybe // (), "x");             # skips an undef $maybe
my scalar $cfg = { %defaults, $debug ? (level => 9) : () };   # lists inside { }
```

Where one value is wanted, a list expression follows Perl's scalar rules:

```strada
my $nk = %h;                  # key count
my $last = (7, 8, 9);         # 9: the comma operator yields its last item
my $c = $ok ? @good : 0;      # element count of @good, or 0
my array @one = $aref;        # ONE element (the reference); copy with @{$aref}
```

### What a call returns

What a call yields follows Perl: it depends on the form of the `return` that
ran and on where the call is used, for functions, methods, closures and code
references alike, whatever the declared return type.

```strada
func three()   { my array @t = (7, 8, 9); return @t; }   # a list
func trio()    { return (7, 8, 9); }                      # a comma list
func ref3()    { return [7, 8, 9]; }                      # ONE value: a reference
func nothing() { return; }                                # the empty list
func undef1()  { return undef; }                          # one value: undef

my array @all  = (0, three(), 9);   # 5 elements: a returned list flattens
my array @one  = (0, ref3(), 9);    # 3 elements: a reference is one item
my array @copy = three();           # 3 elements
my array @r    = ref3();            # 1 element (the reference); @{ref3()} copies
my $n     = three();                # 3: a list in scalar context is its count
my $last  = trio();                 # 9: a comma list gives its last item
my scalar $keep = [three()];        # keep the list in a scalar
my array @e = nothing();            # empty
my array @u = undef1();             # 1 element (undef)
my ($first, $second) = (three())[0, 1];   # a list slice
my array @none = (nothing())[0];    # empty: a slice of an empty list is empty
```

`return %h;` gives the pairs to a list or a hash (`my %c = f();`) and the
number of keys where one value is wanted. A function declared `hash` gives
the hash itself there: `func f() hash { ... return %h; }` with
`my $r = f(); $r->{"k"}`. In any other function return `\%h`.

A call is in list context as an item of a list, in `push`/`join`/`sprintf`/
`say`, inside `[...]` and `{ ... }`, when assigned to an array or hash, in
`foreach`, as the input of `map`/`grep`/`sort`, and as an argument of a
function, method or closure. Anywhere else it is in scalar context.

Methods are no different:

```strada
func items($self)     { return @{$self->{"items"}}; }   # a list
func items_ref($self) { return $self->{"items"}; }      # one value

my array @it = $o->items();        # the elements (a copy)
my $cnt = $o->items();             # their count
my array @ir = $o->items_ref();    # one element: the reference
say(join("/", $o->items()));       # 1/2/3
```

To return a list, write `return @list;` or `return (a, b);`. To return one
value that holds an array, return a reference (`\@list`, `[...]`, `$ref`).
Declaring the return type `array` documents that a function returns a list
and lets `use strict "types"` check its elements; it is not what makes the
result flatten.

One thing differs from Perl: a function declared `array` that returns a
reference still returns that array's elements.

### Arguments are one flat list (Perl)

The arguments of every call (function, method, closure) are flattened into
one list before the parameters receive them. An array or hash argument
contributes its elements or key/value pairs, and so does a list literal, a
range, a slice, `map`/`grep`/`sort`, `keys`/`values`/`split`, and a call that
returned a list. A scalar is one item, and a reference is a scalar.

```strada
func two($a, $b)            { ... }   # exactly two items
func named($a, $b = "dflt") { ... }   # one or two
func rest($first, array @more) { ... }  # one, then everything else (a copy)
func opts($name, hash %o)      { ... }  # one, then key/value pairs (a copy)

my array @p = (1, 2);
two(@p);              # $a = 1, $b = 2
two(@p, 3);           # dies: Too many arguments for subroutine 'two' (got 3; expected 2)
two(\@p, 3);          # $a = the array reference, $b = 3
rest(@p);             # $first = 1, @more = (2)
rest("x", [1, 2]);    # @more holds ONE item, the reference
opts("n", %h);        # %o is a copy of %h
opts("n", depth => 2, wide => 1);
opts("n", $href);     # dies: Odd name/value argument for subroutine 'opts'
```

- An `array @p` or `hash %p` parameter takes all the remaining arguments,
  so it must be the last parameter and there can be only one. Anything else
  is a compile error. It is the same as `...@p`.
- The parameter is a **copy**: `push(@p, ...)` or `$o{"k"} = ...` in the
  callee does not change the caller's array or hash. To let a function
  change the caller's data, or to pass two arrays, or to pass a large one
  without copying it, take a reference:
  `func add_header(scalar $res, str $name) { $res->{"h"}->{$name} = 1; }`,
  called `add_header(\%res, "X")`.
- A list that does not fit the scalar parameters is an error, at run time
  when the argument is a list and at compile time when every argument is a
  single value: `Too many arguments ...`, `Too few arguments ...`.
- A builtin called with more arguments than it takes is a compile error,
  compiled and under `strada-interp`: `uc($s, 1)` is
  `too many arguments to 'uc': expected at most 1, got 2`. Builtins that take
  a list (`print`, `push`, `join`, `sprintf`, ...) accept any number.
- `f(...@a)` (an explicit spread) is the same as `f(@a)`.
- `main(int $argc, array @argv)` is the exception: it receives the argument
  array itself.
- The result of a runtime builtin (`core::readdir(...)`, `core::stat(...)`)
  is one argument. Assign it to an array first to pass its elements.
- A method or closure called with single-value arguments and too few of
  them leaves the missing parameters undef (no error); too few after a list
  was flattened is an error.

```strada
func add { my $self = shift; return scalar(@_); }        # @_ form
func one(scalar $self, array @items) int { return scalar(@items); }

$log->add(@m, "z");   # 3 arguments when @m has 2 elements
$log->one(@m);        # @items is a copy of @m
$log->one(\@m);       # @items has one item: the reference
$log->add($o->items());   # spreads the list items() returned

my scalar $f = func ($a, $b) { return $a . $b; };
$f->(@m);             # $a and $b are @m's two elements
```

Flattening copies the elements on every call. Compiled code skips the copy
for a direct call to a function that only reads its `array @p` / `hash %p`
parameter when you pass it one whole array or hash (`total(@nums)`,
`lookup("k", %opts)`). In every other case (methods, closures, a function
that changes the parameter, several list arguments) the copy is made: in a
hot loop, or for a large array, pass a reference (`$log->add(\@m)`) and
take a `scalar` parameter.


### Anonymous Arrays

```strada
my scalar $nums = [1, 2, 3, 4, 5];
my scalar $mixed = ["hello", 42, 3.14];
```

### Accessing Elements

```strada
my scalar $arr = [10, 20, 30, 40, 50];
say($arr->[0]);    # 10 (first element)
say($arr->[2]);    # 30 (third element)
say($arr->[4]);    # 50 (last element)
```

### Array Functions

```strada
my array @items = ();

# Add elements
push(@items, "first");      # Add to end
unshift(@items, "before");  # Add to beginning

# Remove elements
my scalar $last = pop(@items);     # Remove from end
my scalar $first = shift(@items);  # Remove from beginning

# Get size
my int $len = size(@items);

# Iterate
for (my int $i = 0; $i < size(@items); $i = $i + 1) {
    say($items[$i]);
}
```

### Splice

`splice()` removes and/or replaces elements in an array, returning the removed elements. It works like Perl's `splice`:

```strada
my array @arr = (10, 20, 30, 40, 50);

# Remove 2 elements starting at index 1
my array @removed = splice(@arr, 1, 2);
# @removed is (20, 30), @arr is now (10, 40, 50)

# Remove 1 element at index 0 and insert replacements
my array @old = splice(@arr, 0, 1, 100, 200);
# @old is (10), @arr is now (100, 200, 40, 50)

# Insert without removing (length = 0)
splice(@arr, 2, 0, 35);
# @arr is now (100, 200, 35, 40, 50)

# Negative offset counts from the end
splice(@arr, -1, 1);
# Removes the last element; @arr is now (100, 200, 35, 40)
```

### Map, Grep, and Sort

Strada supports Perl-style `map`, `grep`, and `sort` blocks for powerful array transformations.

#### Map

Transform each element of an array using `$_` as the current element:

```strada
my array @nums = (1, 2, 3, 4, 5);

# Double each element
my array @doubled = map { $_ * 2 } @nums;
# Result: (2, 4, 6, 8, 10)

# Transform to strings
my array @strings = map { "Value: " . $_ } @nums;
```

**Note:** The semicolon after the expression in a map block is optional.

#### Map with Fat Arrow (Creating Hashes)

The fat arrow (`=>`) operator in a map block creates key-value pairs. This is the classic Perl idiom for building lookup hashes:

```strada
my array @fruits = ("apple", "banana", "cherry");

# Create a lookup hash - the Perl way!
my hash %lookup = map { $_ => 1 } @fruits;
# %lookup is now {"apple" => 1, "banana" => 1, "cherry" => 1}

# Fast membership testing
if (exists($lookup{"apple"})) {
    say("Found apple!");
}

# Count occurrences
my array @words = ("the", "cat", "sat", "on", "the", "mat");
my hash %seen = ();
foreach my str $w (@words) {
    if (exists($seen{$w})) {
        $seen{$w} = $seen{$w} + 1;
    } else {
        $seen{$w} = 1;
    }
}
```

**How it works:**

1. The fat arrow `$_ => value` creates a 2-element array `[$_, value]` (a "pair")
2. Map flattens these pairs into a single flat array: `("apple", 1, "banana", 1, "cherry", 1)`
3. When assigned to a hash variable, alternating elements become key-value pairs

You can also store the flat array and process it manually:

```strada
my array @pairs = map { $_ => 1 } @fruits;
# @pairs is ("apple", 1, "banana", 1, "cherry", 1)

# Build hash manually
my hash %h = ();
my int $i = 0;
while ($i < scalar(@pairs)) {
    $h{$pairs[$i]} = $pairs[$i + 1];
    $i = $i + 2;
}
```

#### Grep

Filter array elements, keeping only those where the block returns true:

```strada
my array @nums = (1, 2, 3, 4, 5, 6);

# Keep only even numbers
my array @evens = grep { $_ % 2 == 0 } @nums;
# Result: (2, 4, 6)

# Keep values greater than 3
my array @big = grep { $_ > 3 } @nums;
# Result: (4, 5, 6)

# Combine with map
my array @doubled_evens = map { $_ * 2 } grep { $_ % 2 == 0 } @nums;
# Result: (4, 8, 12)
```

#### Sort

Sort arrays with custom comparison using `$a` and `$b`, and the spaceship operator `<=>`:

```strada
my array @nums = (5, 2, 8, 1, 9);

# Sort ascending (numeric)
my array @asc = sort { $a <=> $b } @nums;
# Result: (1, 2, 5, 8, 9)

# Sort descending
my array @desc = sort { $b <=> $a } @nums;
# Result: (9, 8, 5, 2, 1)

# Default sort (no block) - alphabetical
my array @alpha = sort @names;
```

The `<=>` operator returns -1 if left < right, 0 if equal, and 1 if left > right.

#### Chaining Map, Grep, and Sort

These operations can be chained for powerful data transformations:

```strada
my array @data = (5, 2, 8, 1, 9, 3, 7);

# Filter, transform, and sort in one pipeline
my array @result = sort { $a <=> $b } map { $_ * 10 } grep { $_ > 3 } @data;
# Result: (50, 70, 80, 90)
```

---

## Hashes

### Creating Hashes

```strada
my hash %empty = ();
my hash %user = ();
$user{"name"} = "Alice";
$user{"age"} = 30;
$user{"city"} = "NYC";
```

**Note:** Use `$hash{key}` (scalar sigil) when accessing individual elements, and `%hash` when referring to the whole hash (e.g., in `keys(%hash)`).

### Anonymous Hashes

```strada
my scalar $person = {
    name => "Bob",
    age => 25,
    email => "bob@example.com"
};
```

**A list as a value spreads**, as in Perl: its first item goes with the key and
the others are more keys and values. Write `\@list` or `[@list]` to store a
reference, `scalar(@list)` to store the count.

```strada
my @a = (1, 2, 3);
my $r = { k => @a };        # { k => 1, 2 => 3 }
my $s = { k => \@a };       # { k => [1, 2, 3] }
my $t = { k => f() };       # f returns (1, 2, 3): { k => 1, 2 => 3 }, as in Perl
my $u = { k => scalar(f()) };   # one value; [f()] keeps the whole list
```

### Accessing Values

```strada
say($person->{"name"});   # Bob
say($person->{"age"});    # 25

# Setting values
$person->{"age"} = 26;
```

### Hash Functions

```strada
my hash %data = ();
$data{"a"} = 1;
$data{"b"} = 2;
$data{"c"} = 3;

# Get all keys
my array @k = keys(%data);

# Get all values
my array @v = values(%data);

# Check if key exists
if (exists($data{"a"})) {
    say("Key 'a' exists");
}

# Delete a key
delete($data{"b"});
```

### Autovivification

Assigning to nested hash keys auto-creates intermediate hashes:

```strada
my hash %config = ();
$config{"db"}{"host"} = "localhost";
$config{"db"}{"port"} = 5432;
say($config{"db"}{"host"});  # "localhost"
```

Only `undef` becomes a container. Using a string, a number or a reference of
another kind as one is an error, for reading and for storing, as under Perl's
`use strict`:

```strada
my $s = "abc";
$s->{"k"} = 1;        # throws: Can't use string ("abc") as a HASH ref
my $v = $s->[0];      # throws: Can't use string ("abc") as an ARRAY ref
my $r = [1, 2];
my $w = $r->{"k"};    # throws: Not a HASH reference
my $u;
my $x = $u->{"k"};    # undef, and $u stays undef; @{$u} is an empty list
```

### Iterating with `each()`

`each()` returns the next key-value pair from a hash as a two-element array `[key, value]`. When all pairs have been returned, it returns an empty array. The iterator resets automatically after exhaustion:

```strada
my hash %colors = ();
$colors{"red"} = "#FF0000";
$colors{"green"} = "#00FF00";
$colors{"blue"} = "#0000FF";

my array @pair = each(%colors);
while (size(@pair) > 0) {
    say($pair[0] . " => " . $pair[1]);
    @pair = each(%colors);
}
# Prints each key-value pair (order may vary)
```

Where one value is wanted, `each()` gives the key, and undef at the end:

```strada
while (my $name = each(%colors)) {     # also goes on at the key "0"
    say($name);
}
```

### Tied Hashes

Use `tie` to bind a hash to a class that implements the TIEHASH interface. This allows you to intercept all hash operations (read, write, delete, iteration) with custom behavior:

```strada
package UpperHash;

func TIEHASH(str $class) scalar {
    my hash %self = ();
    $self{"_data"} = {};
    return bless(\%self, $class);
}

func STORE(scalar $self, str $key, scalar $val) void {
    $self->{"_data"}->{uc($key)} = $val;
}

func FETCH(scalar $self, str $key) scalar {
    return $self->{"_data"}->{uc($key)};
}

func EXISTS(scalar $self, str $key) int {
    return exists($self->{"_data"}->{uc($key)});
}

func DELETE(scalar $self, str $key) void {
    delete($self->{"_data"}->{uc($key)});
}

func FIRSTKEY(scalar $self) scalar {
    my array @k = keys(%{$self->{"_data"}});
    return size(@k) > 0 ? $k[0] : undef;
}

func NEXTKEY(scalar $self, str $lastkey) scalar {
    # Return next key after $lastkey, or undef when done
    my array @k = keys(%{$self->{"_data"}});
    my int $i = 0;
    while ($i < size(@k)) {
        if ($k[$i] eq $lastkey && ($i + 1) < size(@k)) {
            return $k[$i + 1];
        }
        $i++;
    }
    return undef;
}

func CLEAR(scalar $self) void {
    $self->{"_data"} = {};
}

package main;

func main() int {
    my hash %h = ();
    tie(%h, "UpperHash");

    $h{"name"} = "alice";      # STORE called with key uppercased
    say($h{"name"});           # FETCH called -> "alice"
    say(exists($h{"NAME"}));   # EXISTS -> 1

    untie(%h);                 # Remove the tie binding
    return 0;
}
```

The TIEHASH interface methods:

| Method | Called when |
|--------|------------|
| `TIEHASH($class)` | `tie(%hash, "Class")` -- construct the tied object |
| `FETCH($self, $key)` | `$hash{$key}` -- read a value |
| `STORE($self, $key, $val)` | `$hash{$key} = $val` -- write a value |
| `EXISTS($self, $key)` | `exists($hash{$key})` -- check key existence |
| `DELETE($self, $key)` | `delete($hash{$key})` -- remove a key |
| `FIRSTKEY($self)` | `keys(%hash)` / `each(%hash)` -- start iteration |
| `NEXTKEY($self, $lastkey)` | Continue iteration after `$lastkey` |
| `CLEAR($self)` | `%hash = ()` -- clear all entries |

Use `tied(%hash)` to get the underlying tied object, or check if a hash is tied. Use `untie(%hash)` to remove the tie binding.

Zero overhead: untied hashes have no extra dispatch cost thanks to `__builtin_expect` optimization.

---

## References

References allow you to create pointers to values, enabling complex data structures.

### Creating References

```strada
# Reference to scalar
my int $num = 42;
my scalar $ref = \$num;

# Reference to array
my array @arr = ();
push(@arr, 1);
push(@arr, 2);
my scalar $arr_ref = \@arr;

# Reference to hash
my hash %h = ();
$h{"key"} = "value";
my scalar $hash_ref = \%h;
```

### Anonymous References

```strada
# Anonymous hash reference
my scalar $person = {
    name => "Alice",
    age => 30
};

# Anonymous array reference
my scalar $numbers = [1, 2, 3, 4, 5];
```

### Dereferencing

```strada
# Scalar dereference (read)
my int $value = $$ref;

# Array element via reference
my scalar $elem = $arr_ref->[0];

# Hash element via reference
my scalar $val = $hash_ref->{"key"};
```

### Modifying Through References

You can modify the original variable through a reference using `$$ref = value`:

```strada
my scalar $original = "hello";
my scalar $ref = \$original;

$$ref = "modified";
say($original);  # prints "modified"
```

This is especially useful for passing variables by reference to functions:

```strada
func increment(scalar $ref) void {
    $$ref = $$ref + 1;
}

my int $counter = 10;
increment(\$counter);
say($counter);  # prints 11
```

You can also use `deref_set($ref, $value)` as an alternative to `$$ref = value`:

```strada
deref_set($ref, "new value");  # equivalent to: $$ref = "new value"
```

### Nested Structures

```strada
my scalar $data = {
    user => {
        name => "Alice",
        contacts => ["email", "phone", "fax"]
    },
    settings => {
        theme => "dark",
        notifications => 1
    }
};

# Access nested data
say($data->{"user"}->{"name"});              # Alice
say($data->{"user"}->{"contacts"}->[0]);     # email
say($data->{"settings"}->{"theme"});         # dark
```

### Reference Functions

```strada
my scalar $ref = \$value;

# Check if reference
if (is_ref($ref)) {
    say("It's a reference");
}

# Get reference type
my str $type = reftype($ref);  # "SCALAR", "ARRAY", or "HASH"
```

### Weak References

Strada uses reference counting for memory management. Circular references (A references B, B references A) create a cycle where neither object can be freed. Weak references solve this by allowing a reference that does not keep its target alive.

```strada
# Create a circular reference
my scalar $parent = { "name" => "parent" };
my scalar $child = { "name" => "child" };
$parent->{"child"} = $child;
$child->{"parent"} = $parent;     # Circular! Memory leak!

# Break the cycle with a weak reference
core::weaken($child->{"parent"}); # Now parent can be freed normally
```

When the target of a weak reference is freed, the weak reference becomes `undef`:

```strada
my scalar $weak;
{
    my scalar $obj = { "data" => "hello" };
    $weak = $obj;
    core::weaken($weak);
    say($weak->{"data"});          # "hello" (still accessible)
}
# $obj freed at scope exit; $weak is now undef
```

| Function | Description |
|----------|-------------|
| `core::weaken($ref)` | Make `$ref` a weak reference (does not hold target alive) |
| `core::isweak($ref)` | Returns 1 if `$ref` is weak, 0 otherwise |

- `core::weaken()` also works on hash entry values: `core::weaken($hash->{"key"})`
- Calling `core::weaken()` on an already-weak reference is a safe no-op
- Multiple weak references to the same target are supported

---

## Strings

### String Literals

```strada
my str $single = 'Hello';           # Single quotes
my str $double = "World";           # Double quotes
my str $escaped = "Line1\nLine2";   # Escape sequences
```

### Escape Sequences

| Sequence | Meaning |
|----------|---------|
| `\n` | Newline |
| `\t` | Tab |
| `\r` | Carriage return |
| `\\` | Backslash |
| `\"` | Double quote |
| `\'` | Single quote |
| `\xE9`, `\x{263A}` | Character by its hexadecimal number (`_` may separate digits) |
| `\o{101}`, `\101` | Character by its octal number |
| `\cA` | Control character |

### String Operations

```strada
my str $s = "Hello, World!";

# Length
my int $len = length($s);           # 13

# Substring
my str $sub = substr($s, 0, 5);     # "Hello"
my str $sub2 = substr($s, 7, 5);    # "World"

# Concatenation
my str $full = $s . " How are you?";

# Case conversion
my str $upper = uc($s);             # "HELLO, WORLD!"
my str $lower = lc($s);             # "hello, world!"
my str $ucf = ucfirst($lower);      # "Hello, world!"

# Trimming
my str $trimmed = trim("  spaces  ");  # "spaces"
my str $ltrimmed = ltrim("  left");    # "left"
my str $rtrimmed = rtrim("right  ");   # "right"

# Finding
my int $pos = index($s, "World");   # 7
my int $rpos = rindex($s, "o");     # 8

# Character operations
my str $char = chr(65);             # "A"
my int $code = ord("A");            # 65
```

### Heredocs

Multi-line string literals using heredoc syntax:

```strada
my str $text = <<EOT;
This is a multi-line
string literal.
EOT

my str $raw = <<'EOT';
No escape sequences: \n stays literal.
EOT

my str $interp = <<"EOT";
Same as bare <<EOT (double-quoted).
EOT
```

The semicolon goes on the `<<EOT;` line. The terminator must appear on its own line.
Heredocs work exactly as in Perl:

- **The newline at the end of every body line is kept**, the last one too:
  `$text` above is `"This is a multi-line\nstring literal.\n"`. Use
  `chomp()` if you don't want the final one.
- **Literal forms**: `<<\EOT` is literal like `<<'EOT'`.
- **Delimiters**: a quoted delimiter may contain spaces (`<<"END OF TEXT"`).
- **Indented heredocs**: `<<~EOT` lets you indent the body and the
  terminator. The terminator's indentation is removed from each line:

```strada
func usage() str {
    return <<~EOT;
        usage: tool [options]
          -v  verbose
        EOT
}
# "usage: tool [options]\n  -v  verbose\n"
```

### chomp

`chomp($s)` strips trailing `\n` (or `\r\n`) from the variable in-place and returns the modified string:

```strada
my str $line = "hello\n";
chomp($line);          # $line is now "hello"

# Also handles \r\n
my str $crlf = "data\r\n";
chomp($crlf);          # $crlf is now "data"
```

### `$_` as Default Argument

Many built-in functions default to `$_` when called with no arguments: `chomp()`, `uc()`, `lc()`, `length()`, `ucfirst()`, `lcfirst()`, `trim()`, `defined()`, `ref()`, `chr()`, `ord()`, `say()`, `print()`, `chop()`.

```strada
foreach (@lines) {
    chomp();           # Same as chomp($_)
    say(uc());         # Same as say(uc($_))
}
```

### String Formatting

```strada
# Printf-style formatting
printf("Name: %s, Age: %d\n", $name, $age);

# Sprintf returns formatted string
my str $formatted = sprintf("%s is %d years old", $name, $age);
```

### Binary/Byte Operations

For working with binary data (protocols, file formats, etc.), use the `core::` byte functions:

```strada
# Get bytes from strings (binary-safe, not UTF-8 aware)
my int $byte = core::ord_byte($str);        # First byte (0-255)
my int $b = core::get_byte($str, 5);        # Byte at position
my int $len = core::byte_length($str);      # Byte count
my str $sub = core::byte_substr($str, 0, 4); # Substring by bytes

# Set a byte (returns new string)
my str $modified = core::set_byte($str, 0, 0xFF);
```

#### Pack and Unpack

Use `core::pack()` and `core::unpack()` for binary protocol construction and parsing:

```strada
# Pack values into binary string
my str $header = core::pack("NnC", 0x12345678, 80, 255);
# N = 4-byte big-endian int, n = 2-byte big-endian short, C = 1-byte unsigned

# Unpack binary data to array
my array @values = core::unpack("NnC", $header);
my int $magic = $values[0];   # 0x12345678
my int $port = $values[1];    # 80
my int $flags = $values[2];   # 255
```

**Pack Format Characters:**

| Char | Description | Size |
|------|-------------|------|
| `c/C` | Signed/unsigned char | 1 byte |
| `s/S` | Signed/unsigned short (native endian) | 2 bytes |
| `n/v` | Unsigned short (big/little endian) | 2 bytes |
| `l/L` | Signed/unsigned long (native endian) | 4 bytes |
| `N/V` | Unsigned long (big/little endian) | 4 bytes |
| `q/Q` | Signed/unsigned quad (native endian) | 8 bytes |
| `a/A` | ASCII string (null/space padded) | variable |
| `H` | Hex string (high nybble first) | variable |
| `x/X` | Null byte / backup one byte | 1 byte |

**Example: DNS Query Header**

```strada
func build_dns_header(int $id, int $flags) str {
    # DNS header: ID(2), Flags(2), QD(2), AN(2), NS(2), AR(2)
    return core::pack("nnnnnn", $id, $flags, 1, 0, 0, 0);
}

func parse_dns_header(str $data) hash {
    my array @fields = core::unpack("nnnnnn", $data);
    my hash %header = ();
    $header{"id"} = $fields[0];
    $header{"flags"} = $fields[1];
    $header{"questions"} = $fields[2];
    $header{"answers"} = $fields[3];
    return %header;
}
```

---

## File I/O

**Note:** File I/O functions use the `core::` namespace.

### Reading Files

```strada
# Read entire file
my str $content = core::slurp("file.txt");

# Read line by line
my scalar $fh = core::open("file.txt", "r");
while (1) {
    my str $line = core::readline($fh);
    if (!defined($line)) {
        last;
    }
    say($line);
}
core::close($fh);
```

### Writing Files

```strada
# Write entire file
core::spew("output.txt", "Hello, World!\n");

# Write with file handle
my scalar $fh = core::open("output.txt", "w");
core::fwrite($fh, "Line 1\n");
core::fwrite($fh, "Line 2\n");
core::close($fh);
```

### In-Memory I/O

Read from and write to strings using standard file handle operations:

```strada
# Read from a string
my scalar $fh = core::open_str("line1\nline2\n", "r");
my str $line = <$fh>;
while (defined($line)) {
    say($line);  # prints "line1" then "line2"
    $line = <$fh>;
}
core::close($fh);

# Write to a string buffer
my scalar $wfh = core::open_str("", "w");
say($wfh, "hello");
my str $result = core::str_from_fh($wfh);  # "hello\n"
core::close($wfh);

# Reference-style (variable updated on close, like Perl)
my str $output = "";
my scalar $wfh2 = core::open(\$output, "w");
say($wfh2, "data");
core::close($wfh2);
# $output now contains "data\n"
```

### Default Filehandle with `select()`

`select()` sets the default filehandle used by `print` and `say` when no filehandle argument is provided. It returns the previous default filehandle:

```strada
my scalar $logfile = core::open("app.log", "w");
my scalar $old_fh = select($logfile);

say("This goes to app.log");     # Writes to $logfile
print("So does this");           # Writes to $logfile

select($old_fh);                 # Restore stdout as default
say("Back to stdout");
```

Zero overhead when unused -- if `select()` is never called, print/say output to stdout with no extra dispatch.

### File Modes

| Mode | Description |
|------|-------------|
| `"r"` or `"<"` | Read |
| `"w"` or `">"` | Write (truncate) |
| `"a"` or `">>"` | Append |
| `"r+"` | Read and write |

Both C-style (`"r"`, `"w"`, `"a"`) and Perl-style (`"<"`, `">"`, `">>"`) modes are accepted by `core::open()`.

### STDIN, STDOUT, STDERR

Standard I/O filehandles are available as bareword variables:

```strada
say(STDOUT, "normal output");
say(STDERR, "error output");
my str $line = <STDIN>;          # Read a line from stdin
print(STDERR, "debug: x=" . $x);
```

Unlike Perl, `<$fh>` removes the newline (also in `my @lines = <$fh>`): no
`chomp` is needed, and a line is written back with `say`, not `print`. Use
`core::slurp` when the exact text matters, or `P5::line($fh)` and
`P5::lines($fh)` (`use P5;`), which keep the line ends as Perl does.

### File Test Operators

Perl-style file test operators check file properties:

```strada
if (-e $path) { say("exists"); }          # File or directory exists
if (-f $path) { say("is a file"); }       # Is a regular file
if (-d $path) { say("is a directory"); }  # Is a directory
```

---

## Regular Expressions

Strada supports both Perl-style inline regex operators and function-based regex operations.

### Inline Regex Operators (Perl-style)

The `=~` and `!~` operators provide a familiar Perl-like syntax for regex operations:

```strada
my str $text = "Hello, World!";

# Match operator
if ($text =~ /World/) {
    say("Found 'World'");
}

# Negated match
if ($text !~ /Goodbye/) {
    say("'Goodbye' not found");
}

# Anchors
if ($text =~ /^Hello/) {
    say("Starts with 'Hello'");
}
if ($text =~ /!$/) {
    say("Ends with '!'");
}
```

### Regex objects (`qr//`)

`qr/PATTERN/FLAGS` makes a regex object: a value to store, pass and reuse.
The pattern is compiled when `qr` runs, and one that does not compile
throws there ("Invalid regular expression in qr//: ..."). Matching against the
object (`$s =~ $re`) uses its compiled pattern directly and, in compiled programs,
costs about what a literal `/PATTERN/` does (in strada-interp the pattern is
still found by its text).

```strada
my $word = qr/\b\w+\b/;
my $num  = qr/\d+/i;                    # flags: i m s x xx n
my $both = qr/^${word}\s+${num}$/;      # objects go inside other patterns;
                                       # each keeps its own flags
if ($line =~ $both) { ... }            # the whole pattern
my @fields = split(qr/\s*,\s*/, $csv);
$text =~ s/$num/#/g;
my array @rules = ([qr/^\d+$/, "number"], [qr/^\w+$/, "word"]);
func find(scalar $re, array @items) scalar { ... }      # pass it like any value
my $dyn = qr/^$prefix\d+/;             # variables are read when qr runs
```

`ref($re)` is `"Regexp"`, and as a string it is Perl's `(?^FLAGS:PATTERN)`,
which is why it can be compared, printed or used wherever a pattern string
is. Delimiters: `qr/.../`, `qr{...}`, `qr(...)`, `qr[...]`, `qr<...>`
(brackets nest), `qr!...!`, `qr|...|`, `qr#...#`. There is no space between
`qr` and the delimiter, and `qr` is not available as a function name.
Changing a variable that holds one (`.=`, `x=`, a `s///` that matches, a
`tr///` that writes, `chop`, `substr`) leaves a plain string; a `chomp`
that removes nothing, a `s///` that does not match and the counting form
`tr/a//` leave it a regex object (as Perl).

### Substitution Operator

The `s///` operator replaces matched patterns in-place:

```strada
my str $greeting = "Hello World";

# Replace first occurrence
$greeting =~ s/World/Strada/;
say($greeting);  # "Hello Strada"

# Global replacement with 'g' flag
my str $repeat = "foo bar foo baz foo";
$repeat =~ s/foo/XXX/g;
say($repeat);  # "XXX bar XXX baz XXX"
```

### Patterns that take too many steps

A repeat inside a repeat, such as `(a+)+` or `(?:[-a-z.]+|%a)+`, can take
exponential time on text that does not match. The regex engine (PCRE2) stops
after 10 million steps, some tenths of a second. That is an error you can
catch, in every form that matches (`=~`, `s///`, `split`, `re::match` ...):

```
Regular expression gave up: too much backtracking (often a repeat inside a
repeat, like (a+)+) in /^(?:a+)+[bc]$/
```

Write such a pattern without the inner repeat (`(?:[-a-z.]|%a)+`), or with a
possessive one that never gives characters back (`(?:a++)+`).

### Escaping Special Characters

Use backslash to escape special regex characters and delimiters:

```strada
# Match literal forward slash
if ($path =~ /\/usr\/bin/) {
    say("Unix path");
}

# Match special characters
if ($text =~ /\d+/) {      # Digits
    say("Contains numbers");
}
```

### Function-Based Matching

For simple cases or dynamic patterns, use the function-based API:

```strada
my str $text = "Hello, World!";

# Simple match
if (match($text, "World")) {
    say("Found it!");
}

# Match with variable pattern
my str $pattern = "World";
if (match($text, $pattern)) {
    say("Found using variable");
}

# Case-insensitive (use (?i) flag)
if (match($text, "(?i)world")) {
    say("Found (case-insensitive)");
}
```

### Replacing

```strada
# Replace first occurrence
my str $result = replace($text, "World", "Strada");

# Replace all occurrences
my str $result2 = replace_all($text, "l", "L");
```

### Splitting

```strada
my str $csv = "apple,banana,cherry";
my array @parts = split(",", $csv);
# @parts = ["apple", "banana", "cherry"]
```

### Capture Groups

After a successful regex match, capture groups are accessible via `$1` through `$9` or the `captures()` function:

```strada
if ("hello world" =~ /(\w+)\s+(\w+)/) {
    say($1);  # "hello"
    say($2);  # "world"
}

# Using captures() for the full match and programmatic access
if ("2024-01-15" =~ /(\d{4})-(\d{2})-(\d{2})/) {
    my array @parts = captures();
    say("Full match: " . $parts[0]);   # "2024-01-15"
    say("Year: " . $1);               # "2024"
    say("Month: " . $2);              # "01"
    say("Day: " . $3);                # "15"
}
```

`$1`, `$2`, ... are syntactic sugar for `captures()[N]`. They return `undef` if the group does not exist. `$&` is the whole match (`captures()[0]`). Use `captures()` for programmatic index access.

A function's matches are its own, as in Perl: when it returns, or an exception
leaves it, its caller has the captures it had before the call. Return what the
caller needs (`return $1;`).

```strada
func has_digit(str $s) int { return $s =~ /(\d)/ ? 1 : 0; }

if ("name=bob" =~ /=(\w+)/) {
    has_digit("x4");
    say($1);                      # "bob"
}
```

### The `/e` Modifier (Evaluate Replacement)

The `/e` modifier treats the replacement part of `s///` as an expression to evaluate, rather than a literal string. This is powerful for computed replacements:

```strada
my str $text = "width=100 height=200";

# Double all numbers
$text =~ s/(\d+)/$1 * 2/eg;
say($text);  # "width=200 height=400"

# Use $1 in the expression
my str $csv = "Alice,30,NYC";
$csv =~ s/([^,]+)/uc($1)/eg;
say($csv);  # "ALICE,30,NYC"
```

The `/e` modifier works with `/g` for global replacement. Both `$1`, `$2`, ... and the `captures()` function are available within the replacement expression.

### Transliteration (`tr///` / `y///`)

The `tr///` operator (and its synonym `y///`) performs character-by-character transliteration. Unlike `s///`, it does not use regex -- it translates individual characters:

```strada
my str $text = "Hello, World!";

# Translate lowercase to uppercase
$text =~ tr/a-z/A-Z/;
say($text);  # "HELLO, WORLD!"

# ROT13 encoding
my str $msg = "Hello";
$msg =~ tr/A-Za-z/N-ZA-Mn-za-m/;
say($msg);  # "Uryyb"

# Count characters (tr returns the count of transliterations;
# an empty replacement list counts without changing the string)
my str $str = "Hello World";
my int $vowels = ($str =~ tr/aeiouAEIOU//);
say("Vowels: " . $vowels);  # 3
```

**Flags:**

| Flag | Description |
|------|-------------|
| `c` | Complement the search list (translate characters NOT in the list) |
| `d` | Delete characters found in search list that have no replacement |
| `s` | Squeeze duplicate replaced characters into a single character |
| `r` | Return a modified copy instead of modifying in place |

```strada
# Delete digits (d flag)
my str $clean = "abc123def456";
$clean =~ tr/0-9//d;
say($clean);  # "abcdef"

# Squeeze repeated spaces (s flag)
my str $spaced = "too    many    spaces";
$spaced =~ tr/ / /s;
say($spaced);  # "too many spaces"

# Complement: delete everything that's NOT a letter (cd flags)
my str $letters = "H3ll0 W0rld!";
$letters =~ tr/a-zA-Z//cd;
say($letters);  # "HllWrld"

# Return copy without modifying original (r flag)
my str $original = "hello";
my str $upper = ($original =~ tr/a-z/A-Z/r);
say($original);  # "hello" (unchanged)
say($upper);     # "HELLO"
```

### Capturing

```strada
my str $date = "2024-01-15";
my array @matches = capture($date, '(\d+)-(\d+)-(\d+)');
# @matches = ("2024-01-15", "2024", "01", "15")  -- full match first, then the groups
```

Write regex patterns passed as strings in single quotes (or double the
backslashes): in a double-quoted string `"\d"` is just `d`.

---

## Process Control

Strada provides functions for process management, similar to Perl and POSIX systems.

**Note:** Process control functions use the `core::` namespace.

### Sleeping

```strada
# Sleep for 2 seconds
core::sleep(2);

# Sleep for 500 milliseconds (500,000 microseconds)
core::usleep(500000);
```

### Forking Processes

```strada
my int $pid = core::fork();

if ($pid == 0) {
    # Child process
    say("I am the child, PID: " . core::getpid());
    core::exit(0);
} elsif ($pid > 0) {
    # Parent process
    say("I am the parent, child PID: " . $pid);
    core::wait();  # Wait for child to finish
    say("Child finished");
} else {
    # Fork failed
    die("Fork failed");
}
```

### Process Information

```strada
# Get current process ID
my int $pid = core::getpid();

# Get parent process ID
my int $ppid = core::getppid();
```

### Waiting for Child Processes

```strada
# Wait for any child; returns the pid that exited (-1 if there are none)
my int $done = core::wait();

# Wait for a specific child (blocking); returns its raw exit status
my int $status = core::waitpid($child_pid, 0);
my int $code = ($status >> 8) & 255;

# Non-blocking check (WNOHANG = 1): 0 while the child is still running,
# otherwise its exit status (and the child is reaped)
my int $st = core::waitpid($child_pid, 1);
```

`core::waitpid` returns the child's exit *status*, not its pid (unlike
waitpid(2)). When you need to know *which* child exited, for example in a
preforking server's respawn loop, use `core::wait()`.

### Executing Commands

```strada
# Run command via shell (like Perl's system()); returns the raw wait status,
# so the command's exit code is $status >> 8
my int $status = core::system("ls -la");
say("Exit code: " . ($status >> 8));

# Run command with shell interpretation
core::system("echo 'Hello' && echo 'World'");

# Replace current process with new command (does not return on success)
core::exec("top");
say("This is never reached if exec succeeds");
```

### Process Name and Title

You can change how your process appears in `ps` output:

```strada
# Get/set process name (comm column in ps, max 15 chars)
my str $name = core::getprocname();
core::setprocname("myworker");

# Get/set process title (args column in ps)
my str $title = core::getproctitle();
core::setproctitle("myapp: processing job 42");
```

Example showing the difference:

```strada
func main() int {
    say("Original name: " . core::getprocname());
    say("Original title: " . core::getproctitle());

    core::setprocname("worker");
    core::setproctitle("worker: idle");

    # Now 'ps' shows:
    # COMM           ARGS
    # worker         worker: idle

    return 0;
}
```

### Signal Handling

Strada supports POSIX signal handling with custom handlers, ignore, and default actions.

```strada
# Define a signal handler function
func sigint_handler(int $sig) void {
    say("Caught SIGINT (signal " . $sig . "), cleaning up...");
    core::exit(0);
}

func main() int {
    # Register handler for SIGINT (Ctrl+C)
    core::signal("INT", \&sigint_handler);

    # Ignore SIGPIPE (useful for network code)
    core::signal("PIPE", "IGNORE");

    # Restore default behavior for a signal
    core::signal("TERM", "DEFAULT");

    say("Waiting for signals...");
    while (1) {
        core::sleep(1);
    }

    return 0;
}
```

#### Supported Signals

| Name | Description |
|------|-------------|
| `INT` | Interrupt (Ctrl+C) |
| `TERM` | Termination |
| `HUP` | Hangup |
| `QUIT` | Quit |
| `USR1` | User-defined 1 |
| `USR2` | User-defined 2 |
| `ALRM` | Alarm timer |
| `PIPE` | Broken pipe |
| `CHLD` | Child status changed |
| `CONT` | Continue |
| `STOP` | Stop |
| `TSTP` | Terminal stop (Ctrl+Z) |

#### Handler Actions

- **Function reference** (`\&handler`): Call the function when signal arrives
- **`"IGNORE"`**: Silently ignore the signal
- **`"DEFAULT"`**: Restore the default signal behavior

---

## Inter-Process Communication

Strada provides low-level IPC primitives for communicating between processes.

**Note:** IPC functions use the `core::` namespace.

### Creating Pipes

```strada
# Create a pipe - returns array with [read_fd, write_fd]
my scalar $pipe = core::pipe();

if (!defined($pipe)) {
    die("Failed to create pipe");
}

my int $read_fd = $pipe->[0];
my int $write_fd = $pipe->[1];
```

### Pipe Communication Example

```strada
my scalar $pipe = core::pipe();
my int $pid = core::fork();

if ($pid == 0) {
    # Child: close read end, write to pipe
    core::close_fd($pipe->[0]);
    core::write_fd($pipe->[1], "Hello from child!\n");
    core::close_fd($pipe->[1]);
    core::exit(0);
} else {
    # Parent: close write end, read from pipe
    core::close_fd($pipe->[1]);
    my str $message = core::read_all_fd($pipe->[0]);
    core::close_fd($pipe->[0]);
    core::wait();
    say("Received: " . $message);
}
```

### File Descriptor Operations

```strada
# Read up to N bytes from file descriptor
my str $data = core::read_fd($fd, 1024);

# Read all available data until EOF
my str $all = core::read_all_fd($fd);

# Write data to file descriptor
my int $bytes = core::write_fd($fd, "Hello\n");

# Close file descriptor
core::close_fd($fd);

# Duplicate file descriptor (like dup2)
core::dup2($old_fd, $new_fd);
```

### Redirecting I/O with dup2

```strada
# Redirect stdout to a pipe
my scalar $pipe = core::pipe();
my int $saved_stdout = 1;  # Save for later if needed

# In child process:
core::close_fd($pipe->[0]);  # Close read end
core::dup2($pipe->[1], 1);   # Redirect stdout to pipe write end
core::close_fd($pipe->[1]);  # Close original write fd

# Now any output goes to the pipe
say("This goes to the pipe!");
```

### IPC::Open3 Module

For more convenient subprocess I/O, use the `IPC::Open3` module in `lib/`:

```strada
# lib/IPC/Open3.strada provides:
# - open3($cmd) - Run command with separate stdin/stdout/stderr
# - open2($cmd) - Run command with combined stdout/stderr
# - cmd_output($cmd) - Capture command output (like backticks)

func open3(str $cmd) hash {
    # Returns hash with: pid, stdin, stdout, stderr
}

func cmd_output(str $cmd) str {
    # Runs command and returns stdout
}
```

Example usage:

```strada
use lib "lib";
use IPC::Open3;

# Capture command output
my str $hostname = IPC::Open3::cmd_output("hostname");
say("Host: " . $hostname);

# Full I/O control
my hash %proc = IPC::Open3::open3("cat -n");
core::write_fd($proc{"stdin"}, "Line 1\nLine 2\n");
core::close_fd($proc{"stdin"});
my str $output = core::read_all_fd($proc{"stdout"});
core::close_fd($proc{"stdout"});
core::close_fd($proc{"stderr"});
core::wait();
say($output);
```

---

## Multithreading

Strada provides POSIX thread support through the `thread::` namespace, enabling concurrent execution with proper synchronization primitives.

### Creating Threads

Use `thread::create()` with a closure to spawn a new thread:

```strada
my scalar $thread = thread::create(func () {
    say("Hello from thread!");
});

# Wait for thread to complete
thread::join($thread);
```

### Thread Functions

| Function | Description |
|----------|-------------|
| `thread::create($closure)` | Create and start a new thread running the closure |
| `thread::join($thread)` | Wait for thread to complete, returns thread's result |
| `thread::detach($thread)` | Detach thread (runs independently) |
| `thread::self()` | Get current thread ID |

### Mutexes

Mutexes prevent race conditions when multiple threads access shared data.
Variables captured by thread closures share their lexical binding; for structured
or dynamic multi-field state, place it in a hash or array guarded by a mutex:

```strada
my hash %shared = ("counter" => 0);
my scalar $state = \%shared;
my scalar $mutex = thread::mutex_new();

my scalar $t1 = thread::create(func () {
    my int $i = 0;
    while ($i < 1000) {
        thread::mutex_lock($mutex);
        $state->{"counter"} = $state->{"counter"} + 1;
        thread::mutex_unlock($mutex);
        $i = $i + 1;
    }
});

my scalar $t2 = thread::create(func () {
    my int $i = 0;
    while ($i < 1000) {
        thread::mutex_lock($mutex);
        $state->{"counter"} = $state->{"counter"} + 1;
        thread::mutex_unlock($mutex);
        $i = $i + 1;
    }
});

thread::join($t1);
thread::join($t2);
thread::mutex_destroy($mutex);

say("Counter: " . $state->{"counter"});  # Always 2000
```

| Function | Description |
|----------|-------------|
| `thread::mutex_new()` | Create a new mutex |
| `thread::mutex_lock($mutex)` | Lock mutex (blocks if already locked) |
| `thread::mutex_trylock($mutex)` | Try to lock (returns 0 if success, non-zero if busy) |
| `thread::mutex_unlock($mutex)` | Unlock mutex |
| `thread::mutex_destroy($mutex)` | Destroy mutex |

### Condition Variables

Condition variables allow threads to wait for specific conditions:

```strada
my hash %shared = ("ready" => 0);
my scalar $state = \%shared;
my scalar $mutex = thread::mutex_new();
my scalar $cond = thread::cond_new();

# Consumer thread - waits for data
my scalar $consumer = thread::create(func () {
    thread::mutex_lock($mutex);
    while ($state->{"ready"} == 0) {
        thread::cond_wait($cond, $mutex);
    }
    thread::mutex_unlock($mutex);
    say("Got signal, ready = " . $state->{"ready"});
});

# Producer - signals when ready
core::usleep(10000);  # Simulate work
thread::mutex_lock($mutex);
$state->{"ready"} = 1;
thread::cond_signal($cond);
thread::mutex_unlock($mutex);

thread::join($consumer);
thread::cond_destroy($cond);
thread::mutex_destroy($mutex);
```

| Function | Description |
|----------|-------------|
| `thread::cond_new()` | Create a condition variable |
| `thread::cond_wait($cond, $mutex)` | Wait for signal (releases mutex while waiting) |
| `thread::cond_signal($cond)` | Wake one waiting thread |
| `thread::cond_broadcast($cond)` | Wake all waiting threads |
| `thread::cond_destroy($cond)` | Destroy condition variable |

### Thread Safety Notes

- **Threads share data; nothing is copied.** A variable a thread closure
  captures is the same variable in every thread (a thread's `$x = 1` is
  visible to the others), and so are arrays, hashes and everything reachable
  from them.
- **One thread runs Strada code at a time.** When a program starts its first
  thread, pool task or `async::map`, the runtime turns on a global interpreter
  lock. Only the thread holding it runs Strada code, so an unlocked write to
  shared data (`push`, `$h{k}++`, `$shared = "..."`) cannot corrupt memory.
  Without the lock such writes crashed the process.
- **The lock changes hands** whenever a thread waits (`sleep`, `thread::join`,
  `await`, channel `recv`/`send`, mutex and condition waits, socket `accept`,
  `connect`, `recv` and `send`, `core::write_fd`, TLS
  (`ssl::`, `IO::Socket::SSL`), database queries, reading from and printing to
  sockets, pipes and terminals, files of 64 KB or more read or written at once, `system`, `qx`,
  `waitpid`, `flock`, `poll`/`select`/`epoll_wait`, DNS lookups) and, for a
  busy thread, inside its loops once another thread has waited about 5 ms.
- **What it costs.** CPU-bound threads take turns instead of running in
  parallel: `async::map` over pure computation is no faster than a plain loop.
  Threads that mostly wait (I/O, sleeps, channels) are unaffected. A program
  that starts no thread pays nothing.
- **Mutexes still matter for correctness.** A simple statement such as
  `$n++` or `push(@a, $v)` completes before the lock can change hands (a
  statement that calls a function which loops or waits may not), and a
  sequence of statements never does: `if (!exists($h{$k})) { $h{$k} = make(); }` can
  interleave with another thread. Hold a `thread::mutex_lock` (or
  `async::lock`) around read-modify-write sequences, or use `async::atomic`.
- **Limits.** A tight arithmetic loop that calls nothing, and recursion with
  no loop, keep the lock until they finish. So does a single long operation
  (`join`, `split` or `s///g` over many megabytes) and a C library call; C code
  can bracket long work with
  `strada_gil_release()` / `strada_gil_acquire()`. A library compiled on its
  own gets loop handover checks only when built with `strada --gil-polls`.
- **Several threads, one handle.** A message (one `send`, `ssl::write`, or
  `say` of one value) goes out whole, whoever else writes. `core::close` of a
  file or pipe waits for a write in progress. Closing a socket or TLS
  connection ends the wait of a thread that is blocked writing to it, or
  reading from a TLS one.
- **Turning it off.** Build the program with `strada --no-gil` to let
  threads run in parallel. Then *every* read and write of data another
  thread may write needs a mutex: an unlocked concurrent write corrupts
  memory. Read-only sharing needs no lock either way.
- **The setting is part of the built program.** `--no-gil` and
  `--gil-interval-us N` (handover interval for a busy thread, default 5000)
  are compiler options, recorded in the program that contains `main`; no
  environment variable changes how a built program behaves. `strada-interp`
  takes the same two options on its command line. `core::gil_info()` returns
  `{ enabled, active, interval_us }`. A C program that hosts Strada code
  calls `strada_gil_configure(enabled, interval_us)` before it starts a
  thread.
- **Other build-time settings.** The same rule holds for every runtime
  switch: `--no-gc` (start with the cycle collector off),
  `--no-regex-jit` (regular expressions without machine code),
  `--exit-task-wait-ms N` (how long exit waits for running pool tasks,
  default 1000), and the debugging aids `--no-pool`, `--debug-bless` and
  `--check-cleanup=warn`. None of them can be set from the environment of a
  built program.
- `each()` keeps one iterator per hash, and `keys()`/`values()` reset it:
  don't walk a hash with `each()` while another thread uses `each()`,
  `keys()` or `values()` on the same hash.
- Programs using threads must link with `-lpthread` (the `strada` driver adds it automatically)

### Using Several CPU Cores

Threads take turns, so they do not make a computation faster. `Parallel::Fork`
does: it runs functions in child processes, one per core.

```strada
use Parallel::Fork;

func count_primes(int $from, int $to) int {
    my int $n = 0;
    for (my int $i = $from; $i < $to; $i++) {
        my int $prime = $i > 1;
        for (my int $d = 2; $d * $d <= $i; $d++) {
            if ($i % $d == 0) { $prime = 0; last; }
        }
        $n += $prime;
    }
    return $n;
}

func main() int {
    # The same function for every item, on all cores; results in input order.
    my @starts = map { $_ * 100000; } (0 .. 7);
    my @found = Parallel::Fork::map(func ($s) { return count_primes($s, $s + 100000); }, \@starts);
    say(join(" ", @found));

    # A worker that stays and is sent its work.
    my $job = Parallel::Fork::start(func () {
        my int $done = 0;
        while (my $m = Parallel::Fork::recv()) {          # undef: no more work
            Parallel::Fork::send({ id => $m->{"id"}, primes => count_primes(0, $m->{"to"}) });
            $done++;
        }
        return "${done} answers";
    });
    $job->send({ id => 1, to => 100 });
    $job->send({ id => 2, to => 1000 });
    for (1 .. 2) {
        my $r = $job->recv();
        say($r->{"id"} . ": " . $r->{"primes"});
    }
    say($job->result());                                  # ends the worker's loop
    return 0;
}
```

- **The child is a copy of the parent**: it sees every variable the parent had when it started, and its own changes stay in it. Results and messages are copies too.
- **What can be sent**: numbers, strings, arrays, hashes and objects, nested; not functions, file handles or database connections (open those inside the job). `undef` can be returned but not sent as a message.
- **Messages**: only jobs made by `start` have them. `recv()` waits, and gives `undef` once the other side has ended; `recv($ms)` waits at most that many milliseconds, which is how one parent serves several workers.
- **Errors**: an exception in the job is thrown by `result()`, `run` or `map` in the parent, with its class. If the child was killed, `result()` says so.
- **When it pays off**: each item must take longer than starting a process and copying its data. Start jobs before the program starts threads.
- **Many small items**: give `map` blocks of records (a start and an end, as above), not single records. Each item costs a call and a packed result.

`stradadoc Parallel::Fork` shows the whole reference.

---

## Async/Await

Strada provides first-class async/await support with a thread pool backend, offering a higher-level abstraction than raw threads.

### Defining Async Functions

Use `async func` to define functions that run asynchronously:

```strada
async func fetch_data(str $url) str {
    # This runs in the thread pool
    my str $response = http_get($url);
    return $response;
}
```

When called, async functions immediately return a Future while the work executes on a background thread.

### Awaiting Futures

Use `await` to block until a Future completes:

```strada
my scalar $future = fetch_data("http://example.com");
say("Request started...");
my str $result = await $future;  # Blocks until complete
say("Got: " . $result);
```

### Parallel Execution

Launch multiple async operations concurrently:

```strada
async func compute(int $n) int {
    core::usleep(50000);  # 50ms work
    return $n * 2;
}

func main() int {
    # Start three operations in parallel
    my scalar $a = compute(10);
    my scalar $b = compute(20);
    my scalar $c = compute(30);

    # Wait for all results (total time ~50ms, not 150ms)
    my int $r1 = await $a;  # 20
    my int $r2 = await $b;  # 40
    my int $r3 = await $c;  # 60

    return 0;
}
```

### async:: Namespace Functions

| Function | Description |
|----------|-------------|
| `async::all(\@futures)` | Wait for all futures, return array of results |
| `async::race(\@futures)` | Wait for first to complete, cancel others |
| `async::timeout($future, $ms)` | Await with timeout (throws on timeout) |
| `async::cancel($future)` | Request cancellation |
| `async::is_done($future)` | Non-blocking completion check |
| `async::is_cancelled($future)` | Check if cancelled |
| `async::pool_init($workers)` | Initialize thread pool with N workers |
| `async::pool_shutdown()` | Shutdown thread pool |

### Wait for All (async::all)

```strada
my array @futures = (compute(1), compute(2), compute(3));
my array @results = async::all(\@futures);  # [2, 4, 6]
```

### Race (async::race)

Wait for the first future to complete:

```strada
async func slow_task(int $id, int $delay_ms) str {
    core::usleep($delay_ms * 1000);
    return "task " . $id;
}

my array @futures = (
    slow_task(1, 100),   # 100ms
    slow_task(2, 50),    # 50ms - wins
    slow_task(3, 150)    # 150ms
);
my str $winner = async::race(\@futures);  # "task 2"
```

### Timeout

```strada
my scalar $slow = slow_task(99, 500);  # 500ms
try {
    my str $r = async::timeout($slow, 100);  # 100ms timeout
    say("Got: " . $r);
} catch ($e) {
    say("Timed out: " . $e);
}
```

### Cancellation

```strada
my scalar $future = slow_task(1, 1000);
async::cancel($future);

if (async::is_cancelled($future)) {
    say("Cancelled!");
}

try {
    await $future;  # Throws "Future was cancelled"
} catch ($e) {
    say("Caught: " . $e);
}
```

### Error Propagation

Exceptions in async functions propagate through await:

```strada
async func fail_async() int {
    throw "async error";
}

try {
    my int $x = await fail_async();
} catch ($e) {
    say("Caught: " . $e);  # "Caught: async error"
}
```

### Thread Pool Configuration

The thread pool auto-initializes with 4 workers on first async call. For custom configuration:

```strada
func main() int {
    async::pool_init(8);  # 8 worker threads

    # ... async operations ...

    async::pool_shutdown();  # Optional cleanup
    return 0;
}
```

---

## Packages and Modules

### Application modules

Each file under `lib/` starts with its reference; `stradadoc Jobs` shows it.

| Module | For |
|---|---|
| `HTTP::Tiny` | HTTP requests (the client for new programs); proxies, IPv6, TLS with `use IO::Socket::SSL;` |
| `CLI`, `Term::UI` | command-line programs with subcommands, help and shell completion; progress bars, questions and menus on a terminal |
| `Validate` | checking forms, JSON and settings against a schema, with all errors |
| `Metrics` | counters, gauges and histograms for Prometheus, also from several processes |
| `File::Watch` | telling which files were created, changed or removed |
| `Net::FTP` | files on FTP servers, with TLS |
| `MIME::Lite`, `IMAP` | sending mail (TLS, STARTTLS), reading mail |
| `S3`, `SFTP` | files on S3-compatible storage, and over ssh |
| `Crypto`, `JWT`, `TOTP`, `OAuth2` | encryption and signatures, signed tokens, one-time codes, login through a provider |
| `DBI::Pool`, `Redis`, `Cache` | shared database connections, a Redis client, caching in memory or on Redis |
| `Cron`, `Jobs` | schedules, background jobs kept in a database |
| `XLSX`, `PDF`, `Archive::Zip` | spreadsheets, PDF files, zip archives (zip64) |
| `YAML`, `TOML`, `Text::Diff` | configuration files, patches |
| `Test`, `Test::Mock` | tests in TAP format, stand-in objects |

```strada
use DBI;
use Jobs;
my scalar $jobs = Jobs->new(dsn => "dbi:SQLite:app.db");
$jobs->install();                                  # makes the tables
$jobs->enqueue("mail", { "to" => "ann\@example.org" });
$jobs->on("mail", func (scalar $job) { say("mail to " . $job->args()->{"to"}); });
$jobs->work(concurrency => 4, drain => 1);         # without drain: until SIGTERM
```

### Network and markup modules

These are written in Strada and need no build step. Each file's header
comment is its full reference.

```strada
use IO::Socket::INET;                     # TCP, and UDP with Proto => "udp"
my $u = IO::Socket::INET->new(Proto => "udp", LocalPort => 5353);
my ($data, $host, $port) = $u->recv_from(1500);
$u->send("reply");                        # to the sender of that datagram
$u->send_to("hello", "127.0.0.1", 9000);

use IO::Select;                           # wait on several handles
my $sel = IO::Select->new($server, $client);
foreach my $h ($sel->can_read(2.5)) { ... }

use HTTP::Server;                         # a small single-process HTTP/1.1 server
my $srv = HTTP::Server->new(Port => 8080);
$srv->get("/user/:id", func ($req, $res) { $res->text("id " . $req->param("id")); });
$srv->post("/echo", func ($req, $res) { $res->status(201)->body($req->body()); });
$srv->static("/files", "./public");
$srv->websocket("/chat", { message => func ($ws, $data, $binary) { $ws->send("echo: " . $data); } });
$srv->run();

use WebSocket;                            # a WebSocket client (ws:// only)
my $ws = WebSocket::Client::connect("ws://127.0.0.1:8080/chat");
$ws->send("hello");
my $msg = $ws->recv(5);                   # { type => "text", data => "..." } or undef

use XML;                                  # dies with line and column on malformed XML
my $doc = XML::parse($text);
foreach my $book ($doc->find("book")) { say($book->attr("id") . " " . $book->first("title")->text()); }
my @titles = $doc->select("book[lang=en] > title");
say($doc->to_string("  "));

use HTML;                                 # never fails; the same node methods
my $page = HTML::parse($html);
foreach my $a ($page->select("a[href]")) { say($a->attr("href")); }
```

`HTTP::Server` runs one handler at a time. The same routes also run two
other ways:

```strada
use HTTP::Server::TLS;                    # HTTPS and wss:// (needs OpenSSL)
my $tls = HTTP::Server::TLS->new(Port => 8443, Cert => "server.crt", Key => "server.key");
$tls->get("/", func ($req, $res) { $res->text($req->scheme()); });   # "https"
$tls->run();

# Under Cannoli (a handler library; Cannoli does HTTP, HTTPS and the load):
my $app = HTTP::Server->new(Listen => 0);           # routes only, no socket
$app->get("/user/:id", func ($req, $res) { $res->text("id " . $req->param("id")); });
func cannoli_dispatch(scalar $c) str { return $app->cannoli_dispatch($c); }
```

`cannoli_dispatch` returns `""` when no route matches, so Cannoli goes on
to its next handler; `$req->cannoli()` is Cannoli's own request object. A
TLS client is `IO::Socket::SSL->new(PeerAddr => $host, PeerPort => 443)`
(certificate and host name are checked unless `SSL_verify_mode => 0`), and
`WebSocket::Client::connect_over($sock, $host, "/path")` runs a WebSocket
over it. `XML::parse` expands no entity it did not define
itself, so untrusted documents cannot make it read files or grow without
bound.

### Formatter, linter, language server

`make tools` builds three programs next to `stradadoc`:

```bash
strada-fmt -w src/*.strada        # reformat in place (white space only)
strada-fmt --check src/*.strada   # list files that would change; exit 1 if any
strada-lint src/app.strada        # FILE:LINE:COL: SEVERITY: MESSAGE [RULE]; exit 1 on findings
strada-lint --list-rules
strada-lsp                        # a language server on stdin/stdout, started by the editor
```

`strada-lint` reports the compiler's errors and warnings together with its
own rules: `"$name"` in a string (literal text in Strada; write
`"${name}"`), `@a[0]`, `==` against a string, `if ($x = 5)`, an empty
`catch`, code after `return`, `-f $dir . "/x"` (tests `$dir` only). A
finding is dropped with `# lint: ignore` at the end of its line. Editor
setup for `strada-lsp` is in `editors/README.md`.

### File Names

| File | What it is |
|------|------------|
| `name.sa` | a program |
| `Name.sm` | a module |
| `name.strada` | either one |

The compiler treats all three the same; the short names only say what a file
is for. `strada hello.sa` builds `hello`. `use Math::Utils;` looks for
`Math/Utils.strada` and `Math/Utils.sm`, never for a `.sa` file. Both in one
directory is an error; in different directories the first directory on the
search path wins.

### Declaring a Package

```strada
# File: lib/Math/Utils.strada (or lib/Math/Utils.sm)
package Math::Utils;

func add(int $a, int $b) int {
    return $a + $b;
}

func multiply(int $a, int $b) int {
    return $a * $b;
}
```

### Using Modules

```strada
# Load the module, then call its functions by qualified name
use lib "lib";
use Math::Utils;

my int $sum = Math::Utils::add(10, 20);
my int $prod = Math::Utils::multiply(5, 6);
```

### Library Paths

```strada
use lib "/path/to/modules";
use MyModule;
```

### Module File Structure

```
project/
├── main.strada
└── lib/
    └── Math/
        └── Utils.strada
```

### Separate Compilation

`use Foo;` is more than a source-level inclusion — it auto-detects a sibling
`Foo.o` (or `Foo.so`) next to `Foo.strada` and skips re-parsing the source when
the artifact is fresh (mtime ≥ source). This is the foundation for `make`-style
incremental builds.

```bash
# Precompile a module to a sibling .o
strada -M lib/Math/Utils.strada
# -> lib/Math/Utils.o

# Recursively precompile a tree
strada -M lib/

# main.strada uses `use Math::Utils;` — it picks up Utils.o automatically;
# the source is not re-inlined, saving compile time for large projects.
strada -r main.strada
```

`-M` produces a *module-only* `.o`: it contains only that file's own
functions/globals/blocks. Anything brought in by `use` lives in *that*
module's `.o`. The flip side: every transitively-used module must also
have a `.o` (or be re-inlined from source).

A file that is compiled on its own must name every module it calls: `use
Other;` (or `use Other ();`, which names the module without running its
`import`), also when a module it uses already uses `Other`. For a function
that only the program loading the unit defines, write a forward
declaration: `extern func Other::f(scalar $r, hash %opts) str;`. Without
either, the compiler does not know the function's parameters, passes the
arguments as written (no packing of a list or of `name => value` pairs, no
default values) and warns: "call to 'Other::f', which this file does not
declare". Compiled together with the rest of the program the same call
works, so the warning is the only sign.

For a self-contained `.o` that embeds every `use`d module's code (the
legacy bundle behavior), pass `--object-full` instead. `--shared` keeps
the same legacy semantics for `.so` outputs.

### Declaring Extern-C Link Dependencies

Modules that wrap C libraries advertise their `-l<name>` deps with
`link_lib` so consumers of the precompiled `.o` get them at link time:

```strada
package DBI;

#ifdef HAVE_SQLITE3
link_lib "sqlite3";
#endif
#ifdef HAVE_MYSQL
link_lib "mysqlclient";
#endif

# ... rest of DBI ...
```

The `link_lib` strings flow through `__strada_export_info` into the `.o`'s
metadata. When another program says `use DBI;` (and `DBI.o` is auto-detected),
the strada driver emits `-lsqlite3 -lmysqlclient` to the final gcc link.
You can declare as many `link_lib` lines as needed; they accumulate and
dedupe automatically.

### Object-Oriented Programming

Strada supports Perl-style OOP using blessed references. This allows you to associate
a hash reference with a package (class) and build inheritance hierarchies.

#### Blessed References

Use `bless()` to associate a hash reference with a package:

```strada
package Animal;

func new(str $name) scalar {
    my hash %self = ();
    $self{"name"} = $name;
    return bless(\%self, __PACKAGE__);  # Returns the blessed reference
}

func speak(scalar $self) void {
    say($self->{"name"} . " makes a sound");
}

# No-parens style — shift extracts $self from @_
func describe {
    my $self = shift;
    say("I am " . $self->{"name"});
}

func main() int {
    my scalar $animal = new("Buddy");
    say(blessed($animal));  # "Animal"
    speak($animal);
    return 0;
}
```

#### The `__PACKAGE__` Keyword

`__PACKAGE__` is the name, as a string, of the package the code is written in:

```strada
package My::App;

func main() int {
    say(__PACKAGE__);  # "My::App"
    return 0;
}
```

#### Calling Functions in the Current Package

Use `::func()` to call a function in the current package without repeating the package name.
This is resolved at **compile time**, not runtime:

```strada
package Calculator;

func add(int $a, int $b) int {
    return $a + $b;
}

func multiply(int $a, int $b) int {
    return $a * $b;
}

func compute(int $x, int $y) int {
    # These call Calculator::add and Calculator::multiply
    my int $sum = ::add($x, $y);           # Preferred shorthand
    my int $prod = ::multiply($x, $y);
    return $sum + $prod;
}
```

Three equivalent syntaxes are supported:
- `::func()` — Preferred shorthand
- `.::func()` — Alternate shorthand
- `__PACKAGE__::func()` — Explicit form

All three resolve to `PackageName::func()` at compile time.

**Note:** `__PACKAGE__` alone (without `::`) evaluates to the package name as a string,
while `::func()` and `__PACKAGE__::func()` are compile-time function resolution.

#### Inheritance

Use `inherit` to set up inheritance relationships. This can be done at file level
or within functions:

```strada
# File-level inheritance (preferred)
package Dog;
inherit Animal;

# Or within a function (call it as Dog::init() before creating objects)
func init() void {
    set_package("Dog");
    inherit("Animal");
}
```

With two arguments, you can specify both child and parent:

```strada
inherit("Dog", "Animal");  # Dog inherits from Animal
```

#### Multi-Level Inheritance

Build class hierarchies with multiple levels:

```strada
# Animal.strada
package Animal;

func new(str $name) scalar {
    my hash %self = ();
    $self{"name"} = $name;
    return bless(\%self, "Animal");
}
```

```strada
# Dog.strada
package Dog;
inherit Animal;

func new(str $name) scalar {
    my hash %self = ();
    $self{"name"} = $name;
    return bless(\%self, "Dog");
}
```

```strada
# GermanShepherd.strada
package GermanShepherd;
inherit Dog;

func new(str $name) scalar {
    my hash %self = ();
    $self{"name"} = $name;
    $self{"breed"} = "German Shepherd";
    return bless(\%self, "GermanShepherd");
}
```

#### Multiple Inheritance

A class can inherit from multiple parent classes. Use comma-separated parents
with the `inherit` statement, or call `inherit()` multiple times:

```strada
# Comma-separated syntax
package Duck;
inherit Animal, Flyable, Swimmable;

# Or use explicit inherit() calls (run Duck::init() before creating objects)
package Duck;

func init() void {
    inherit("Duck", "Animal");
    inherit("Duck", "Flyable");
    inherit("Duck", "Swimmable");
}
```

When using multiple inheritance, method resolution follows depth-first search
through the inheritance hierarchy (left-to-right through parents).

```strada
package Animal;
func new(str $name) scalar {
    my hash %self = ();
    $self{"name"} = $name;
    return bless(\%self, "Animal");
}

package Flyable;
func fly(scalar $self) str {
    return "Flying!";
}

package Swimmable;
func swim(scalar $self) str {
    return "Swimming!";
}

package Duck;
inherit Animal, Flyable, Swimmable;

func new(str $name) scalar {
    my hash %self = ();
    $self{"name"} = $name;
    return bless(\%self, "Duck");
}

package main;

func main() int {
    my scalar $duck = Duck::new("Donald");

    # Duck inherits from all three parents
    say(isa($duck, "Animal"));    # 1
    say(isa($duck, "Flyable"));   # 1
    say(isa($duck, "Swimmable")); # 1

    # Can call methods from any parent
    say($duck->fly());            # "Flying!"
    say($duck->swim());           # "Swimming!"
    return 0;
}
```

**Note:** The `inherit Parent;` statement applies to the package it appears in,
so it also works when one file defines several packages. The
`inherit("Child", "Parent")` function form takes effect only when it runs.

#### SUPER:: Calls

Call a parent class method using `SUPER::method()`:

```strada
package Animal;
func speak(scalar $self) str {
    return "Animal speaks";
}

package Dog;
inherit Animal;

func new(str $name) scalar {
    my hash %self = ();
    $self{"name"} = $name;
    return bless(\%self, "Dog");
}

func speak(scalar $self) str {
    # Call parent's speak method
    my str $parent_msg = SUPER::speak($self);
    return $parent_msg . " - Dog says Woof!";
}

package main;

func main() int {
    my scalar $dog = Dog::new("Buddy");
    say($dog->speak());  # "Animal speaks - Dog says Woof!"
    return 0;
}
```

The first argument to `SUPER::method()` must be the object (`$self`).

#### DESTROY Destructors

Define a `DESTROY` method to run cleanup code when an object is freed:

```strada
package FileHandler;

func new(str $filename) scalar {
    my hash %self = ();
    $self{"filename"} = $filename;
    $self{"handle"} = core::open($filename, "r");
    say("Opened " . $filename);
    return bless(\%self, "FileHandler");
}

func DESTROY(scalar $self) void {
    say("Closing " . $self->{"filename"});
    core::close($self->{"handle"});
}
```

DESTROY is automatically called when the object's reference count reaches zero.

An object that only an expression uses (`Lock::new()->name() . work()`) lives
until its statement ends, as in Perl; one made in the condition of an `if`
until the whole `if` is over, in the condition of a loop until the next pass
begins. What a function's `return` expression used is destroyed when the
function returns.

To chain destructors in an inheritance hierarchy, call `SUPER::DESTROY($self)`:

```strada
package Child;
inherit Parent;

func DESTROY(scalar $self) void {
    say("Child cleanup");
    SUPER::DESTROY($self);  # Call parent's DESTROY
}
```

#### No-Parens Methods

Methods can be defined without parameter lists. The object is automatically prepended
to `@_`, so `$_[0]` is `$self`:

```strada
package Dog;
inherit Animal;

func bark { my scalar $self = $_[0]; say($self->{"name"} . " barks!"); }

func main() int {
    my scalar $dog = Dog::new("Rex");
    $dog->bark();  # $_[0] is the Dog object
    return 0;
}
```

This works the same as declaring `func bark(scalar $self) void { ... }` but uses
implicit `@_` access instead of named parameters.

#### Type Checking with `isa()`

Check if an object is of a type (follows inheritance chain):

```strada
my scalar $dog = GermanShepherd::new("Max");

if (isa($dog, "GermanShepherd")) {
    say("Is a GermanShepherd");  # YES
}
if (isa($dog, "Dog")) {
    say("Is a Dog");  # YES (inherited)
}
if (isa($dog, "Animal")) {
    say("Is an Animal");  # YES (inherited from Dog)
}
if (!isa($dog, "Cat")) {
    say("Is not a Cat");  # Correct
}
```

#### UNIVERSAL Methods

Strada provides UNIVERSAL methods that can be called on any blessed object using method syntax:

```strada
my scalar $dog = Dog::new("Buddy");

# Method-style type checking
if ($dog->isa("Animal")) {
    say("Dog is an Animal");
}

# Check if object can perform a method
if ($dog->can("speak")) {
    say("Dog can speak");
}
```

These UNIVERSAL methods work on any blessed reference:

```strada
# Create different objects
my scalar $cat = Cat::new("Whiskers");
my scalar $dog = Dog::new("Rex");

# Both can use UNIVERSAL methods
say($cat->isa("Animal"));  # 1 (true)
say($dog->isa("Animal"));  # 1 (true)
say($cat->isa("Dog"));     # 0 (false)

# Check capabilities
if ($dog->can("fetch")) {
    $dog->fetch();
}
```

The `can()` method returns true if the object's class (or any parent class) defines the specified method.

#### OOP Functions Reference

| Function | Description |
|----------|-------------|
| `bless($ref, "Package")` | Bless reference into package, returns ref |
| `blessed($ref)` | Get package name or undef if not blessed |
| `set_package("Name")` | Set current package context |
| `inherit("Parent")` | Inherit from Parent (uses current package) |
| `inherit("Child", "Parent")` | Set up inheritance explicitly |
| `inherit Parent;` | Statement form (applies to the current package) |
| `inherit A, B, C;` | Multiple inheritance statement form |
| `isa($obj, "Package")` | Check if object is of type (follows inheritance) |
| `$obj->isa("Package")` | Method-style type check (UNIVERSAL) |
| `can($obj, "method")` | Check if object can do a method |
| `$obj->can("method")` | Method-style capability check (UNIVERSAL) |
| `SUPER::method($self, ...)` | Call parent class method |
| `func DESTROY($self)` | Destructor defined in the package (called when object freed) |
| `func AUTOLOAD($self, $method, ...@args)` | Fallback (defined in the package) for undefined method calls |
| `$obj->$method()` | Dynamic method dispatch (method name from variable) |
| `__PACKAGE__` | Returns current package name as string |

#### Complete OOP Example

See `examples/test_oop_better.strada` and `examples/test_multi_inherit.strada` for complete examples demonstrating:
- Base classes and constructors
- Single and multi-level inheritance
- Multiple inheritance (mixin pattern)
- Type checking with `isa()` and `can()`
- SUPER:: calls to parent methods
- Package management

### Moose-Style Declarative OOP

In addition to the manual bless-based OOP described above, Strada supports a declarative OOP system inspired by Perl's Moose. This provides a higher-level syntax for defining classes with attributes, inheritance, roles, and method modifiers.

#### Attribute Declarations with `has`

Use `has` to declare attributes on a class. This automatically generates accessor methods and an auto-generated constructor.

```strada
package Person;

has ro str $name (required);       # Read-only, must be provided in new()
has rw int $age = 0;               # Read/write, defaults to 0
has rw str $email;                  # Read/write, no default (undef)
```

**Access modifiers:**
- `ro` (read-only, the default) -- generates a getter: `$obj->name()`
- `rw` (read/write) -- generates a getter and a setter: `$obj->age()`, `$obj->set_age(25)`

**Options (in parentheses after the declaration):**
- `required` -- the attribute must be provided when calling the constructor
- `lazy` -- the default value is not computed until the first access
- `builder => "method_name"` -- calls a named method to compute the default (used with `lazy`)

```strada
package Config;

has ro str $db_url (lazy, builder => "_build_db_url");

func _build_db_url(scalar $self) str {
    return "postgres://localhost/mydb";
}
```

The builder runs the first time the accessor is read while the attribute is
unset, and its result is stored, so it is called at most once per object. A
value passed to the constructor takes precedence.

#### Auto-Generated Constructor

When a package uses `has`, a constructor `Package::new(...)` is automatically generated (unless you define your own `new`). It takes named arguments as alternating key-value pairs:

```strada
package main;

my scalar $p = Person::new("name", "Alice", "age", 30);
say($p->name());      # "Alice"
say($p->age());       # 30
$p->set_age(31);      # Uses rw setter
say($p->age());       # 31
```

If an attribute has a default value and is not provided in the constructor, the default is used. If an attribute is `required` and not provided, the constructor throws `Missing required attribute 'name' for Person::new`.

#### Inheritance with `extends`

Use `extends` (an alias for `inherit`) to set up class inheritance. Child classes inherit all attributes from their parents, and the auto-generated constructor includes parent attributes:

```strada
package Animal;
has ro str $species (required);
has rw int $energy = 100;

func speak(scalar $self) void {
    say($self->species() . " (energy: " . $self->energy() . ")");
}

package Dog;
extends Animal;

has ro str $name (required);
has rw int $age = 0;

func bark(scalar $self) void {
    say($self->name() . " barks!");
}

package main;

func main() int {
    # Constructor includes both Dog and Animal attrs
    my scalar $d = Dog::new("name", "Rex", "species", "dog", "age", 3);
    say($d->name());        # "Rex"
    say($d->species());     # "dog" (inherited from Animal)
    $d->speak();            # "dog (energy: 100)"
    $d->bark();             # "Rex barks!"
    say($d->isa("Dog"));    # 1
    say($d->isa("Animal")); # 1
    return 0;
}
```

#### Role Composition with `with`

Use `with` to compose roles into a class. In Strada, `with` is an alias for `inherit`, so roles work the same as parent classes:

```strada
package Auditable;
has rw str $audit_log;

func log_action(scalar $self, str $action) void {
    $self->set_audit_log($self->audit_log() . $action . "\n");
}

package Account;
extends Person;
with Auditable;           # Compose the Auditable role

has rw int $balance = 0;
```

#### Method Modifiers: `before`, `after`, `around`

Method modifiers let you add behavior around existing methods without modifying them directly. This is especially useful for cross-cutting concerns like logging, validation, or auditing.

**`before` -- runs before the named method:**

```strada
package Dog;
extends Animal;

before "bark" func(scalar $self) void {
    say("[preparing to bark]");
}

func bark(scalar $self) void {
    say($self->name() . " barks!");
}
```

When `$dog->bark()` is called, the output is:
```
[preparing to bark]
Rex barks!
```

**`after` -- runs after the named method:**

```strada
after "bark" func(scalar $self) void {
    say("[done barking]");
}
```

Now `$dog->bark()` produces:
```
[preparing to bark]
Rex barks!
[done barking]
```

**`around` -- wraps the method, receives the original as a callable:**

```strada
around "validate" func(scalar $orig, scalar $self, scalar ...@args) scalar {
    say("pre-validation");
    my scalar $result = $orig->($self, ...@args);   # Call the original method
    say("post-validation");
    return $result;
}
```

The hook receives `($orig, $self, @args)`: the first parameter, `$orig`, is a reference to the original method. You must call it explicitly to execute the wrapped method. This gives you full control over whether and how the original method is invoked.

#### Complete Moose-Style Example

```strada
package Animal;
has ro str $species (required);
has rw int $energy = 100;

func speak(scalar $self) void {
    say($self->species() . " (energy: " . $self->energy() . ")");
}

package Dog;
extends Animal;

has ro str $name (required);
has rw int $age = 0;
has rw str $nickname;

before "bark" func(scalar $self) void {
    say("[preparing to bark]");
}

func bark(scalar $self) void {
    say($self->name() . " barks!");
}

after "bark" func(scalar $self) void {
    say("[done barking]");
}

package main;

func main() int {
    my scalar $d = Dog::new("name", "Rex", "species", "dog", "age", 3);
    say($d->name());        # Rex
    say($d->age());         # 3
    $d->set_age(4);
    say($d->age());         # 4
    say($d->energy());      # 100
    $d->set_energy(80);
    say($d->energy());      # 80
    $d->speak();            # dog (energy: 80)
    $d->bark();             # [preparing to bark] / Rex barks! / [done barking]
    say($d->isa("Dog"));    # 1
    say($d->isa("Animal")); # 1
    return 0;
}
```

See `examples/test_moose.strada` for this complete working example.

### Operator Overloading

Strada supports Perl-style operator overloading via `use overload`. This allows classes to define custom behavior for built-in operators like `+`, `-`, `*`, `""`, `==`, etc.

#### Basic Usage

Declare overloads inside your package with `use overload`, mapping operator strings to method names:

```strada
package Vector;

func new(num $x, num $y) scalar {
    my hash %self = ();
    $self{"x"} = $x;
    $self{"y"} = $y;
    return bless(\%self, "Vector");
}

func add(scalar $self, scalar $other, int $reversed) scalar {
    return Vector::new($self->{"x"} + $other->{"x"},
                       $self->{"y"} + $other->{"y"});
}

func to_str(scalar $self) str {
    return "(" . $self->{"x"} . ", " . $self->{"y"} . ")";
}

use overload
    "+" => "add",
    '""' => "to_str";

package main;

func main() int {
    my scalar $a = Vector::new(1.0, 2.0);
    my scalar $b = Vector::new(3.0, 4.0);

    my scalar $c = $a + $b;        # Calls Vector::add
    say("Result: " . $c);          # Calls Vector::to_str via "" overload

    return 0;
}
```

#### Supported Operators

| Category | Operators |
|----------|-----------|
| Arithmetic | `+`, `-`, `*`, `/`, `%`, `**` |
| String | `.` (concatenation) |
| Stringify | `""` (automatic string conversion) |
| Unary | `neg` (unary minus), `!`, `bool` |
| Numeric comparison | `==`, `!=`, `<`, `>`, `<=`, `>=`, `<=>` |
| String comparison | `eq`, `ne`, `lt`, `gt`, `le`, `ge`, `cmp` |

#### Handler Signatures

**Binary operators** (`+`, `-`, `*`, `/`, `==`, etc.) take three parameters:

```strada
func add(scalar $self, scalar $other, int $reversed) scalar {
    # $self     — the blessed object (always the one with the overload)
    # $other    — the other operand
    # $reversed — 1 if $self was the RIGHT operand
    if ($reversed == 1) {
        return Vector::new($other->{"x"} + $self->{"x"},
                           $other->{"y"} + $self->{"y"});
    }
    return Vector::new($self->{"x"} + $other->{"x"},
                       $self->{"y"} + $other->{"y"});
}
```

**Unary operators** (`neg`, `!`) take only `$self`:

```strada
func negate(scalar $self) scalar {
    return Vector::new(-$self->{"x"}, -$self->{"y"});
}

use overload "neg" => "negate";

# Usage: my scalar $neg = -$v;
```

**Stringify** (`""`) is called automatically when the object is used in string context:

```strada
func to_str(scalar $self) str {
    return "(" . $self->{"x"} . ", " . $self->{"y"} . ")";
}

use overload '""' => "to_str";

# Usage: say("Vector: " . $v);  # Automatically calls to_str
```

#### Dispatch Rules

1. The **left** operand is checked first — if it's blessed and its package has the operator overloaded, that handler is called with `$reversed = 0`
2. If the left operand isn't overloaded, the **right** operand is checked — if blessed with the operator overloaded, that handler is called with `$reversed = 1`

For an assignment operator (`$x += 1`, `$x .= "a"`, also `$x++`) the third argument is undef, as in Perl: 0 for a parameter declared `int`, but `defined($reversed)` is false for an undeclared one. The result is stored in `$x`.
3. If neither operand has the operator: when the object's class defines `""`, `0+` or `bool`, the operator works on that value. A class with none of these throws `Operation "*": no method found, ...` (as in Perl), unless it says `"fallback" => 1`; then the operator works on the object's address or text
4. `""`, `0+` and `bool` stand in for each other, as in Perl: an object with only `0+` has that number as its text, and one without `bool` is true or false by its `0+` or `""` value. An object whose class has none of the three is always true

`$x += y` uses `"+"`. An operator name that cannot be overloaded, such as `"+="`, is a compile error.

#### Zero Overhead

Operator overloading has **zero overhead** when not used:

- If no `use overload` appears anywhere in the program, the generated C code is identical to code without overloading support
- When overloads exist but operands are typed (`int`, `num`, `str`), inline C is generated directly — no dispatch checks
- Runtime dispatch only occurs when the operator IS overloaded AND at least one operand is a `scalar` (which could be a blessed object)

---

## The `core::` Namespace

The `core::` namespace is preferred for system/libc functions. `sys::` is a legacy alias — both generate identical code:

```strada
# These are equivalent:
my str $home = core::getenv("HOME");    # Preferred
my str $home = sys::getenv("HOME");     # Also works (legacy alias; compiler prints a deprecation warning)

my int $pid = core::getpid();
my str $cwd = core::getcwd();
core::exit(0);
```

At compile time, `core::` is normalized to `sys::` with zero runtime overhead. The `sys::` prefix continues to work for backwards compatibility.

---

## C Interoperability

### `__C__` Blocks

Use `__C__` blocks to embed raw C code directly in Strada programs:

**Top-level blocks** (at file scope) for includes and globals:

```strada
__C__ {
    #include <math.h>
    #include <openssl/ssl.h>
    static SSL_CTX *g_ctx = NULL;
}
```

**Statement-level blocks** (inside functions) for inline C:

```strada
func my_sqrt(num $x) num {
    __C__ {
        double val = strada_to_num(x);
        return strada_new_num(sqrt(val));
    }
}

func main() int {
    my num $result = my_sqrt(16.0);
    say($result);  # 4
    return 0;
}
```

### Opaque Handle Pattern

Store C pointers as `int` (64-bit) values:

```strada
# In C code: convert pointer to int
__C__ {
    SSL *conn = SSL_new(ctx);
    return strada_new_int((int64_t)(intptr_t)conn);
}

# Later: retrieve pointer from int
__C__ {
    SSL *conn = (SSL*)(intptr_t)strada_to_int(handle);
    // use conn...
}
```

### Raw C Code Blocks

For maximum control, embed raw C code directly using `__C__ { }`:

```strada
func main() int {
    my int $x = 10;

    __C__ {
        // Access Strada variables (they're StradaValue* pointers)
        long long val = strada_to_int(x);
        printf("C sees x as: %lld\n", val);

        // Modify Strada variables
        strada_decref(x);
        x = strada_new_int(val * 2);

        // Use any C features
        for (int i = 0; i < 3; i++) {
            printf("Loop %d\n", i);
        }
    }

    say("x is now " . $x);  # 20
    return 0;
}
```

Key points:
- Strada variables are `StradaValue*` pointers
- **Tagged integers**: Integer values may be tagged pointers (low bit set) rather than heap-allocated structs. Always use `strada_to_int()` to extract values -- it handles both tagged and heap integers transparently. Never dereference a `StradaValue*` directly to read its integer field.
- Use `strada_to_int()`, `strada_to_str()`, etc. to extract values
- Use `strada_new_int()`, `strada_new_str()`, etc. to create values
- Remember to `strada_decref()` before replacing a variable (safe to call on tagged integers -- it's a no-op)
- All `strada_runtime.h` functions are available

---

## Perl Integration

Strada provides bidirectional integration with Perl 5, allowing you to:
- Call Perl code from Strada (embed a Perl interpreter)
- Call Strada from Perl (via XS module)

### Calling Perl from Strada

The `perl5` module embeds a Perl interpreter in your Strada program:

```strada
use lib "lib";
use perl5;

func main() int {
    perl5::init();

    # Evaluate Perl expressions
    my str $result = perl5::eval("2 ** 10");
    say("2^10 = " . $result);  # 1024

    # Use CPAN modules
    if (perl5::use_module("JSON") == 1) {
        my str $json = perl5::eval('encode_json({foo => "bar"})');
        say($json);
    }

    # Call Perl subroutines
    perl5::run("sub greet { return 'Hello, ' . shift; }");
    my str $greeting = perl5::call("greet", "World");  # one string argument
    say($greeting);

    perl5::shutdown();
    return 0;
}
```

Build the Perl library first:
```bash
cd lib/perl5 && make
```

### Calling Strada from Perl

The `Strada` Perl module allows Perl programs to load Strada shared libraries:

```perl
use Strada;

my $lib = Strada::Library->new('./libmylib.so');
my $result = $lib->call('mypackage::add', 10, 20);
print "Result: $result\n";
$lib->unload();
```

To create a Strada shared library:
```bash
./stradac mylib.strada mylib.c
gcc -shared -fPIC -rdynamic -o libmylib.so mylib.c \
    runtime/strada_runtime.c -Iruntime -ldl -lm
```

Build the Perl module:
```bash
cd perl/Strada
perl Makefile.PL && make && make test
```

### More Information

See `docs/PERL_INTEGRATION.md` for comprehensive documentation on:
- Full API reference for both directions
- Type conversion tables
- XS module support
- Complete working examples

---

## Built-in Functions

### Output

| Function | Description |
|----------|-------------|
| `say($val)` | Print with newline |
| `print($val)` | Print without newline |
| `printf($fmt, ...)` | Formatted print |
| `warn($msg)` | Print to stderr |
| `die($msg)` | Print error and exit |

### Type Conversion

| Function | Description |
|----------|-------------|
| `cast_int($val)` | Convert to integer |
| `cast_num($val)` | Convert to number |
| `cast_str($val)` | Convert to string |
| `core::atoi($str)` | String to integer (returns 0 for non-numeric) |
| `core::atof($str)` | String to float |

### Type Checking

| Function | Description |
|----------|-------------|
| `defined($val)` | Check if defined |
| `typeof($val)` | Get type name |
| `is_ref($val)` | Check if reference |
| `reftype($val)` | Get reference type |

### Array Functions

| Function | Description |
|----------|-------------|
| `push(@arr, $val)` | Add to end |
| `pop(@arr)` | Remove from end |
| `shift(@arr)` | Remove from beginning |
| `unshift(@arr, $val)` | Add to beginning |
| `size(@arr)` | Get length |
| `splice(@arr, $off, $len, ...)` | Remove/replace elements |
| `map { $_ } @arr` | Transform elements |
| `grep { $_ } @arr` | Filter elements |
| `sort { $a <=> $b } @arr` | Sort with comparator |

### Hash Functions

| Function | Description |
|----------|-------------|
| `keys(%hash)` | Get all keys |
| `values(%hash)` | Get all values |
| `exists($hash{$key})` | Check key exists |
| `delete($hash{$key})` | Remove key |
| `each(%hash)` | Next key-value pair |
| `tie(%hash, "Class")` | Bind hash to class |
| `untie(%hash)` | Remove tie binding |
| `tied(%hash)` | Get tied object |

### String Functions

| Function | Description |
|----------|-------------|
| `length($str)` | String length |
| `substr($str, $pos, $len)` | Substring |
| `index($str, $sub)` | Find substring |
| `rindex($str, $sub)` | Find from end |
| `uc($str)` | Uppercase |
| `lc($str)` | Lowercase |
| `ucfirst($str)` | Uppercase first |
| `lcfirst($str)` | Lowercase first |
| `trim($str)` | Remove whitespace |
| `ltrim($str)` | Remove left whitespace |
| `rtrim($str)` | Remove right whitespace |
| `reverse($str)` | Reverse string (scalar context, e.g. `my $r = reverse($s)`; in list context a single string is returned as is) |
| `repeat($str, $n)` | Repeat string |
| `chr($code)` | Code to character |
| `ord($char)` | Character to code |
| `chomp($str)` | Strip trailing `\n` or `\r\n` in-place, returns modified string |
| `chop($str)` | Remove last character |
| `join($sep, @arr)` | Join array to string |

### File Functions (core:: namespace)

| Function | Description |
|----------|-------------|
| `core::open($path, $mode)` | Open file |
| `core::close($fh)` | Close file |
| `core::readline($fh [, $max])` | Read line (optionally at most `$max` bytes; rest on next call) |
| `core::slurp($path)` | Read entire file |
| `core::spew($path, $data)` | Write entire file |
| `select($fh)` | Set default filehandle |

### Directory Functions (core:: namespace)

| Function | Description |
|----------|-------------|
| `core::opendir($path)` | Open directory for iteration (returns handle, undef on failure) |
| `core::readdir_next($dh)` | Next entry (skips `.`/`..`), undef at end |
| `core::closedir($dh)` | Close directory handle |
| `core::readdir($path)` | Batch: array of all filenames |
| `core::is_dir($path)` | Returns 1 if directory, 0 otherwise |

### Terminal Functions (core:: namespace)

| Function | Description |
|----------|-------------|
| `core::term_enable_raw()` | Enable raw mode (saves original termios) |
| `core::term_disable_raw()` | Restore original terminal mode |
| `core::term_rows()` | Terminal height (default 24) |
| `core::term_cols()` | Terminal width (default 80) |
| `core::read_byte($fd)` | Read one byte (0-255, -1 on EOF) |

### Regex Functions

| Function | Description |
|----------|-------------|
| `match($str, $pattern)` | Test match |
| `replace($str, $pat, $rep)` | Replace first |
| `replace_all($str, $pat, $rep)` | Replace all |
| `split($pat, $str [, $limit])` | Split string (regex; trailing empty fields dropped, `" "` = whitespace) |
| `capture($str, $pat)` | Extract captures |
| `captures()` | Get captures from last `=~` match |
| `$1`, `$2`, ... | Capture group variables (sugar for `captures()[N]`) |

### Utility Functions

| Function | Description |
|----------|-------------|
| `core::dumper($val)` | Debug dump value (bare `dumper` is a legacy alias) |
| `clone($val)` | Deep copy |
| `exit($code)` | Exit program |

### Introspection (core:: namespace)

| Function | Description |
|----------|-------------|
| `core::caller()` | Returns hash with `function`, `package`, `file`, `line` of calling frame |
| `core::caller($level)` | Same, but $level frames up (0 = immediate caller) |
| `core::stack_trace()` | Returns full call stack as string |

```strada
func log_msg(str $msg) void {
    my scalar $info = core::caller();
    say($info->{"function"} . ":" . $info->{"line"} . " - " . $msg);
}
```

### Process Control (core:: namespace)

| Function | Description |
|----------|-------------|
| `core::sleep($seconds)` | Sleep for seconds |
| `core::usleep($microseconds)` | Sleep for microseconds |
| `core::fork()` | Fork process |
| `core::wait()` | Wait for any child; returns its pid |
| `core::waitpid($pid, $opts)` | Wait for specific child; returns its exit status (0 under WNOHANG while running) |
| `core::getpid()` | Get process ID |
| `core::getppid()` | Get parent process ID |
| `core::system($cmd)` | Run shell command |
| `core::exec($cmd)` | Replace process with command |
| `core::setprocname($name)` | Set process name |
| `core::getprocname()` | Get process name |
| `core::setproctitle($title)` | Set process title |
| `core::getproctitle()` | Get process title |
| `core::signal($name, $handler)` | Set signal handler |

### Inter-Process Communication (core:: namespace)

| Function | Description |
|----------|-------------|
| `core::pipe()` | Create pipe, returns [read, write] |
| `core::dup2($old, $new)` | Duplicate file descriptor |
| `core::close_fd($fd)` | Close file descriptor |
| `core::read_fd($fd, $size)` | Read from file descriptor |
| `core::write_fd($fd, $data)` | Write to file descriptor |
| `core::read_all_fd($fd)` | Read all until EOF |

---

## Best Practices

### Naming Conventions

```strada
# Variables: lowercase with underscores
my int $user_count = 0;
my str $file_name = "data.txt";

# Functions: lowercase with underscores
func calculate_total(int $a, int $b) int { ... }
func get_user_by_id(int $id) scalar { ... }

# Constants: uppercase (by convention)
my int $MAX_SIZE = 1000;
my str $DEFAULT_NAME = "Unknown";
```

### Error Handling

```strada
func safe_divide(num $a, num $b) num {
    if ($b == 0) {
        die("Division by zero");
    }
    return $a / $b;
}

# Check for errors
my scalar $result = core::open("file.txt", "r");
if (!defined($result)) {
    die("Could not open file");
}
```

### Code Organization

```strada
# Group related functions together
# Use comments to document sections

# ============================================================
# User Management Functions
# ============================================================

func create_user(str $name, str $email) scalar { ... }
func delete_user(int $id) void { ... }
func get_user(int $id) scalar { ... }

# ============================================================
# Data Processing Functions
# ============================================================

func process_data(scalar $data) scalar { ... }
func validate_data(scalar $data) int { ... }
```

### Memory Management

Strada uses reference counting, but you can help:

```strada
# Free large structures when done
my scalar $big_data = load_big_file();
process($big_data);
$big_data = undef;  # Release memory
```

### Performance Tips

1. **Use `int` where possible**: Integers use tagged pointers (zero heap allocation), making them significantly faster than `num` or `str` for arithmetic and loop counters. Additionally, `int`-typed arithmetic (`+`, `-`, `*`) compiles to direct tagged integer operations with no heap allocation at all -- not even for intermediates
2. **Avoid unnecessary string concatenation** in loops
3. **Pre-allocate arrays** when size is known
4. **Use `extern` functions** for performance-critical code
5. **Leverage tagged integers**: Integer-heavy code (loops, counters, array indexing) benefits from zero-allocation tagged integer optimization -- Strada is 3.4x faster than Python and 3.5x faster than Perl on array/hash benchmarks
6. **Profile your code**: Use `-p` for a quick function-level overview, or `--full-profile` for line-level profiling with `strada-proftext` / `strada-profhtml` report tools

---

## Appendix: Complete Example

```strada
# A complete Strada program demonstrating various features

use lib "lib";

func main() int {
    say("=== Strada Demo ===\n");
    
    # Variables and types
    my str $name = "Alice";
    my int $age = 30;
    my num $balance = 1234.56;
    
    # String formatting
    printf("Name: %s, Age: %d, Balance: $%.2f\n", $name, $age, $balance);
    
    # Arrays
    my array @colors = ();
    push(@colors, "red");
    push(@colors, "green");
    push(@colors, "blue");
    
    say("\nColors:");
    for (my int $i = 0; $i < size(@colors); $i = $i + 1) {
        say("  - " . $colors[$i]);
    }
    
    # Hashes
    my scalar $person = {
        name => "Bob",
        age => 25,
        city => "NYC"
    };
    
    say("\nPerson:");
    say("  Name: " . $person->{"name"});
    say("  Age: " . $person->{"age"});
    say("  City: " . $person->{"city"});
    
    # Functions
    my int $sum = add(10, 20);
    say("\n10 + 20 = " . $sum);
    
    my int $fact = factorial(5);
    say("5! = " . $fact);
    
    # String operations
    my str $text = "  Hello, World!  ";
    say("\nString operations:");
    say("  Original: '" . $text . "'");
    say("  Trimmed: '" . trim($text) . "'");
    say("  Upper: '" . uc(trim($text)) . "'");
    say("  Length: " . length(trim($text)));
    
    say("\n=== Demo Complete ===");
    return 0;
}

func add(int $a, int $b) int {
    return $a + $b;
}

func factorial(int $n) int {
    if ($n <= 1) {
        return 1;
    }
    return $n * factorial($n - 1);
}
```

---

## Foreign Function Interface (FFI)

Strada provides direct access to C shared libraries through dynamic loading.

**Note:** FFI functions use the `core::` namespace.

### Loading Libraries

```strada
# Load a shared library
my int $lib = core::dl_open("libm.so.6");
if ($lib == 0) {
    say("Error: " . core::dl_error());
    exit(1);
}

# Get a function pointer
my int $sqrt_fn = core::dl_sym($lib, "sqrt");

# Close when done
core::dl_close($lib);
```

### Calling Foreign Functions

There are two sets of FFI call functions:

**Basic FFI** - Arguments are converted to C primitive types (int64_t, double):

```strada
# Call function returning int (up to 5 args)
my int $result = core::dl_call_int($fn, [arg1, arg2, ...]);

# Call function returning double (up to 2 args)
my num $result = core::dl_call_num($fn, [arg1, arg2]);

# Call function returning string
my str $result = core::dl_call_str($fn, $arg);

# Call void function
core::dl_call_void($fn, [arg1, arg2, ...]);
```

**Enhanced FFI (_sv variants)** - Arguments are passed as `StradaValue*` pointers, allowing C code to extract values with full type information:

```strada
# Call function that takes StradaValue* args and returns int
my int $result = core::dl_call_int_sv($fn, [arg1, arg2, ...]);

# Call function that takes StradaValue* args and returns string
my str $result = core::dl_call_str_sv($fn, [arg1, arg2, ...]);

# Call void function that takes StradaValue* args
core::dl_call_void_sv($fn, [arg1, arg2, ...]);
```

Use the `_sv` variants when:
- Your C function needs to handle multiple types (strings, ints, etc.)
- You're writing a Strada-specific C library wrapper
- The basic FFI misinterprets your argument types (e.g., strings as integers)

### Complete FFI Example

```strada
func main() int {
    # Load math library
    my int $libm = core::dl_open("libm.so.6");

    # Get sqrt function
    my int $sqrt = core::dl_sym($libm, "sqrt");
    my int $pow = core::dl_sym($libm, "pow");

    # Call sqrt(16.0)
    my num $result = core::dl_call_num($sqrt, [16.0]);
    say("sqrt(16) = " . $result);  # 4

    # Call pow(2.0, 10.0)
    $result = core::dl_call_num($pow, [2.0, 10.0]);
    say("pow(2, 10) = " . $result);  # 1024

    core::dl_close($libm);
    return 0;
}
```

### Passing Pointers (By Reference)

For C functions that modify their arguments via pointers:

```strada
# Get pointer to a variable
my int $x = 10;
my int $ptr = core::int_ptr(\$x);

# Call C function that takes int*
core::dl_call_void($increment_fn, [$ptr]);
# $x is now modified

# For floating point
my num $n = 3.14;
my int $nptr = core::num_ptr(\$n);
core::dl_call_void($double_it_fn, [$nptr]);

# Read/write via pointer directly
my int $val = core::ptr_deref_int($ptr);
core::ptr_set_int($ptr, 42);
```

### Pointer Functions (core:: namespace)

| Function | Description |
|----------|-------------|
| `core::int_ptr(\$var)` | Get pointer to int variable |
| `core::num_ptr(\$var)` | Get pointer to num variable |
| `core::str_ptr(\$var)` | Get pointer to string data |
| `core::ptr_deref_int($ptr)` | Read int from pointer |
| `core::ptr_deref_num($ptr)` | Read num from pointer |
| `core::ptr_deref_str($ptr)` | Read string from pointer |
| `core::ptr_set_int($ptr, $val)` | Write int to pointer |
| `core::ptr_set_num($ptr, $val)` | Write num to pointer |

### Writing C Libraries for Enhanced FFI

When using the `_sv` FFI functions, your C library receives `StradaValue*` pointers and can use runtime functions to extract values:

```c
// mylib.c - C library using enhanced FFI
#include "strada_runtime.h"

// Function receives StradaValue* arguments
int64_t my_string_length(StradaValue *str_sv) {
    const char *str = strada_to_str(str_sv);
    return strlen(str);
}

// Function with multiple argument types
int64_t my_connect(StradaValue *host_sv, StradaValue *port_sv) {
    const char *host = strada_to_str(host_sv);
    int port = (int)strada_to_int(port_sv);
    // ... connect logic ...
    return 0;
}
```

**Available runtime functions for extracting values:**

| Function | Description |
|----------|-------------|
| `strada_to_str(sv)` | Extract string (const char*) |
| `strada_to_int(sv)` | Extract integer (int64_t) |
| `strada_to_num(sv)` | Extract float (double) |

**Building shared libraries:**

```bash
# Compile with -rdynamic to export runtime symbols
gcc -shared -fPIC -o libmylib.so mylib.c -I/path/to/strada/runtime
```

**Important:** Programs using enhanced FFI must be compiled with `-rdynamic` so that dynamically loaded libraries can access the runtime functions. The `strada` wrapper script does this automatically.

**Using from Strada:**

```strada
my int $lib = core::dl_open("./libmylib.so");
my int $fn = core::dl_sym($lib, "my_connect");

# Use _sv variant for StradaValue* functions
my int $result = core::dl_call_int_sv($fn, ["example.com", 443]);

core::dl_close($lib);
```

---

## Calling Strada from C

You can compile Strada code to a library and call it from C.

### Step 1: Create Strada Library

```strada
# mylib.strada - Note: no main() function for libraries
func add(int $a, int $b) int {
    return $a + $b;
}

func greet(str $name) str {
    return "Hello, " . $name . "!";
}
```

### Step 2: Compile to C

```bash
./stradac mylib.strada mylib.c
```

### Step 3: Create C Program

```c
#include "strada_runtime.h"
#include <stdio.h>

// Required globals
StradaValue *ARGV = NULL;
StradaValue *ARGC = NULL;

// Declare Strada functions
StradaValue* add(StradaValue* a, StradaValue* b);
StradaValue* greet(StradaValue* name);

int main(int argc, char **argv) {
    // Initialize runtime
    ARGV = strada_new_array();
    ARGC = strada_new_int(argc);

    // Call Strada functions
    StradaValue *sum = add(strada_new_int(5), strada_new_int(3));
    printf("5 + 3 = %ld\n", strada_to_int(sum));

    StradaValue *msg = greet(strada_new_str("World"));
    printf("%s\n", strada_to_str(msg));

    return 0;
}
```

### Step 4: Compile and Link

```bash
gcc -o myprogram main.c mylib.c runtime/strada_runtime.c \
    -Iruntime -ldl -lm
./myprogram
```

See `examples/c_integration/` for a complete working example.

---

## Time Functions

**Note:** Time functions use the `core::` namespace.

### Basic Time

```strada
my int $now = core::time();           # Current Unix timestamp
core::sleep(2);                       # Sleep 2 seconds
core::usleep(500000);                 # Sleep 500ms (microseconds)
```

### Time Conversion

```strada
my int $ts = core::time();

# Convert to local time hash
my scalar $lt = core::localtime($ts);
say("Hour: " . $lt->{"hour"});
say("Day: " . $lt->{"mday"});

# Format as string
my str $formatted = core::strftime("%Y-%m-%d %H:%M:%S", $lt);
say($formatted);

# Human-readable string
say(core::ctime($ts));

# Convert back to timestamp
my int $new_ts = core::mktime($lt);
```

### Time Hash Fields

| Field | Description |
|-------|-------------|
| `sec` | Seconds (0-59) |
| `min` | Minutes (0-59) |
| `hour` | Hours (0-23) |
| `mday` | Day of month (1-31) |
| `mon` | Month (0-11) |
| `year` | Years since 1900 |
| `wday` | Day of week (0=Sunday) |
| `yday` | Day of year (0-365) |
| `isdst` | Daylight saving flag |

### High-Resolution Time

```strada
# Get time as float with microseconds
my num $t = core::hires_time();

# Measure elapsed time
my scalar $start = core::gettimeofday();
# ... do work ...
my scalar $end = core::gettimeofday();
my num $elapsed = core::tv_interval($start, $end);
say("Elapsed: " . $elapsed . " seconds");

# Nanosecond sleep
core::nanosleep(1000000);  # 1ms

# Monotonic clock (for timing)
my scalar $mono = core::clock_gettime(1);  # CLOCK_MONOTONIC
```

---

## Getting Help

- **Documentation**: See `docs/` directory
- **Examples**: See `examples/` directory
- **Source Code**: The compiler source in `compiler/` is written in Strada itself

### Build Commands

```bash
make                        # Build self-hosting compiler
make run PROG=name          # Compile and run an example
make run-bootstrap PROG=name # Use bootstrap compiler instead
make test                   # Run runtime tests
make test-selfhost          # Test self-compilation
make clean                  # Clean build artifacts
make help                   # Show all targets
```

---

*Strada - Where Perl meets C*
