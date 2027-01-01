# Strada for Claude

A self-contained reference for writing Strada code. No links to other docs — everything you need is here.

---

## What Strada is

Strada is a strongly-typed, Perl-inspired language that **compiles to C, then to native executables via gcc**. Type annotations are optional; the sigil determines the default. The runtime uses a `StradaValue*` representation with **tagged-integer optimization** (small ints encoded directly in pointer bits, no heap allocation) and reference counting for everything else.

**File extensions:** `.strada` for any source file; also `.sa` for a program and `.sm` for a module. `use Foo;` finds `Foo.strada` or `Foo.sm` (both in one directory is an error), never `Foo.sa`. Follow the project's own choice.

**Compile + run:**

```bash
./strada hello.strada       # compile to ./hello executable
./strada -r hello.strada    # compile and run
./strada -c hello.strada    # also keep the generated .c
./strada -O2 hello.strada   # optimize (the default; LTO enabled at -O2+)
./strada -O3 hello.strada   # LTO + -march=native
./strada -g hello.strada    # debug symbols
./strada --check hello.strada  # syntax/semantic check only (no output), reports all errors
./strada --shared lib.strada     # build .so shared library
./strada --static-lib lib.strada # build .a static library
```

**Hello world:**

```strada
func main() int {
    say("Hello, world!");
    return 0;
}
```

A program needs a `func main() int { ... return 0; }` entry point. The return type is `int`, and `0` means success (standard exit code convention). **There is no top-level script code:** only declarations (`func`, `package`, `has`, `our`, `const`, `enum`, `use`, ...) may appear outside a function — every executable statement must be inside a function. (Snippets below that show bare statements are fragments meant to sit inside a function body.)

---

## Variables and sigils

Three sigils, each defaulting to a type:

| Sigil | Used for | Default type |
|---|---|---|
| `$` | scalars, plus element access: `$arr[0]` and `$hash{"key"}` | `scalar` |
| `@` | whole-array operations | `array` |
| `%` | whole-hash operations | `hash` |

Element access always uses `$` regardless of the container's sigil:

```strada
my array @arr = (1, 2, 3);
my hash %h = ("a" => 1, "b" => 2);
say($arr[0]);          # 1
say($h{"a"});          # 1
$arr[0] = 99;          # mutate
$h{"c"} = 3;           # add
```

### Declarations

`my` — local (lexical) scope. `our` — package-scoped (global). Type annotations are optional:

```strada
my $x = 42;            # type inferred from sigil → scalar
my int $count = 0;
my num $pi = 3.14159;
my str $name = "Strada";
my array @items = (1, 2, 3);
my hash %config = ("port" => 8080, "host" => "localhost");

our int $GLOBAL_COUNTER = 0;
```

`local $var = expr;` does dynamic scoping on an `our` variable — the old value is restored at the end of the enclosing block (function body, bare `{ }`, `if`/`elsif`/`else` or loop block; `try` block). An element can be localized too, of any array or hash, also through a reference: `local $h{"k"} = v;`, `local $a[1] = v;`, `local $r->{"a"}{"b"} = v;`. `local @list = LIST;` and `local %opts = LIST;` work the same way (a new container; empty without `= LIST`), and `EXPR` may use the old value (`local $path = $path . "/x";`).

### Primitive types

| Type | Description |
|---|---|
| `int` | 64-bit integer (tagged-int optimized) |
| `num` | Double-precision float |
| `str` | UTF-8 string |
| `scalar` | Any value (dynamic) |
| `void` | No return value (functions only) |
| `dynamic` | Context-sensitive return (see below) |

Composite: `array`, `hash`. C-interop: `int8`, `int16`, `uint8`/`byte`, `uint16`, `uint32`, `uint64`, `size_t`, `char`, `float`, `double`. A scalar declared with a sized integer type wraps like C (`my uint8 $b = 300;` is 44); array and hash elements do not.

The `dynamic` return type lets a function react to whether its result is being assigned to a scalar, array, or hash — call `core::wantarray()`, `core::wantscalar()`, or `core::wanthash()` from inside.

### Conversion

Implicit coercions follow Perl's rules. `int(...)` and `num(...)` are the conversion *functions*; `str(...)` does **not** exist (`str` is a type keyword, so calling it is a parse error). Convert with those, concatenation, or a typed declaration:

```strada
my int $i = int($str);     # parse string → int ("42abc" → 42)
my num $n = num($str);     # parse string → floating-point number (also: $str + 0)
my num $q = num($a) / $b;  # force floating-point division (see below)
my str $s = "" . $i;       # number → string
say(typeof($val));         # returns "int", "num", "str", "array", "hash", "ref", "undef", ... (any reference/object is "ref"; use ref() for ARRAY/HASH/class)
```

### Scalar context and list flattening

Assigning an array to a scalar yields its length:

```strada
my array @arr = (1, 2, 3);
my int $n = @arr;          # n = 3
my $sn = scalar(@arr);     # same — scalar() forces scalar context
```

Arrays in list literals flatten by default:

```strada
my array @a = (10, 20);
my array @flat = (1, @a, 99);   # (1, 10, 20, 99)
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

---

## Checked Types (`use strict "types";`)

By default a type annotation converts: `my int $n = "12abc";` makes `$n` the
integer 12. A file that starts with `use strict "types";` turns type
mismatches into compile errors instead, from that line to the end of the file:

```strada
use strict "types";

func total(num $tax, array<int> @prices) num {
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
    say(total($in, @list));           # error: argument 1 expected num, got str
    say(total($in + 0, @list));       # fine: explicit conversion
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
  cast `int(...)`: `/` gives a `num` unless the quotient of two integers is
  exact and large (as in Perl, `18014398509481986 / 2` stays an integer),
  so integer division is written `my int $days = int($diff / 86400);` (it
  truncates toward zero, as the implicit conversion did). `num(...)` asks
  for a floating-point value: `num($a) / $b`. Likewise `**` of two integers
  is an exact integer when it fits (`15 ** 16`). `%` is integer modulo and needs no cast. Text to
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

## What typing buys in speed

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

## Operators

### Arithmetic

`+`, `-`, `*`, `/`, `%`, `**` (exponentiation). Postfix `$i++` / prefix `++$i`, same for `--`.

### Numeric comparison

`==`, `!=`, `<`, `>`, `<=`, `>=`, `<=>` (spaceship: returns -1, 0, or 1).

### String comparison

`eq`, `ne`, `lt`, `gt`, `le`, `ge`, `cmp` (string spaceship).

**Sort comparators:** `<=>` for numeric, `cmp` for string:

```strada
my array @sorted = sort { $a <=> $b; } @nums;
my array @byname = sort { $a cmp $b; } @strings;
```

### Logical

`&&`, `||`, `//` (defined-or), `!`. Perl's low-precedence `and`, `or`, `xor`, `not` also exist; they bind looser than assignment, so `open(...) or die(...)` works, but prefer `&&`/`||`/`!` inside expressions.

`||` returns the actual value, not a boolean (Perl-style):

```strada
my str $name = $h{"name"} || "default";
```

`//` only treats `undef` as falsy:

```strada
my int $port = $cfg{"port"} // 8080;   # 0 stays as 0; only undef → default
```

### String

- `.` — concatenation: `"hello " . $name`
- `x` — repetition: `"-" x 40` produces 40 dashes
- Interpolation in double-quoted strings — **only the braced `${name}` form** (see Strings section).

### Assignment

`=`, `+=`, `-=`, `*=`, `/=`, `%=`, `**=`, `.=`, `//=`. Compound assignments work with `int`-typed variables and stay on the tagged-int fast path.

### Bitwise

`&`, `|`, `^`, `~`, `<<`, `>>`, and `&=`, `|=`, `^=`, `<<=`, `>>=`.

Without a declared type a value has 64 *unsigned* bits here, as in Perl:
`~0` is 18446744073709551615, `-1 >> 60` is 15, and a negative number is
its two's complement. When every operand is declared `int` (a variable, a
function's result, arithmetic on those) the result is a signed 64-bit
integer and `>>` keeps the sign: `my int $i = -8; $i >> 1` is -4. Storing
an unsigned result in an `int` keeps its bits (`my int $m = ~0;` is -1). A
shift by 64 or more gives 0.
Mask to the width you want: `~$x & 0xFFFFFFFF`.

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
- Comparisons (`== != < <= > >= <=>`) are exact for integers of any size
  (`9007199254740993 == 9007199254740992` is false). An integer against a
  floating-point number compares as two floating-point numbers.
- A floating-point number prints with 15 significant digits (`%.15g`):
  `2 ** 53` is one and prints `9.00719925474099e+15`; the integer
  `9007199254740992` prints in full.
- A range may end at the largest integer; `foreach my $i (A .. B)` stops
  there.

---

## Control flow

```strada
if ($x > 0) { ... } elsif ($x < 0) { ... } else { ... }
unless ($cond) { ... }
while ($cond) { ... }
until ($cond) { ... }
for (my int $i = 0; $i < 10; $i = $i + 1) { ... }
foreach my scalar $item (@arr) { ... }
foreach (@arr) { say($_); }       # $_ is the implicit element; for (@arr) is the same
do { ... } while ($cond);
do { ... } if $cond;            # also unless, for LIST, or ...
```

`elsif` and `else if` are interchangeable.

### Labels for loop control

```strada
OUTER: for (my int $i = 0; $i < 10; $i = $i + 1) {
    INNER: foreach my scalar $x (@arr) {
        last OUTER if $x == 0;
        next INNER if $x < 0;
        redo INNER;
    }
}
```

Bare `last`, `next`, `redo` apply to the innermost loop.

### Statement modifiers

```strada
say("verbose mode") if $verbose;
return 0 unless $ok;
$i = $i + 1 while $i < 10;
print($_) for @arr;              # $_ is each element; foreach works too
```

The modifiers are `if`, `unless`, `while`, `until`, `for`, `foreach`. `throw EXPR if COND;` and `die(...) unless COND;` both work.

A condition of `if`/`unless`/`elsif`/`while`/`until` may declare a variable with `my` anywhere inside it, scoped to that statement: `while (defined(my str $line = <$fh>)) { ... }`, `if ((my $n = f()) > 0) { ... }`. `my @a` and `my %h` work there too: `while (my @row = next_row()) { ... }` runs while the list is non-empty, and `if (my ($k, $v) = $s =~ /(\w+)=(\w+)/) { ... }` declares several (also `for (my ($i, $j) = (0, 9); $i < $j; $i++, $j--)`). Such a variable is a new one for each round of a loop, so `push(@rows, \@row)` and closures keep their own. A loop condition that only reads a line (`while ($line = <$fh>)`, with or without `my`) tests `defined`, so an empty line or `0` does not end the loop. A `my` inside any other statement's expression declares the variable in the enclosing block.

---

## Functions

The keyword `func` declares a function. `fn` is an alias and works anywhere `func` does.

### Basic forms

```strada
func add(int $a, int $b) int { return $a + $b; }
func greet(str $name) void { say("Hello, " . $name); }
func default_ret($x) { return $x + 1; }    # params and return default to scalar
```

### Anonymous functions / closures

```strada
my scalar $double = func(int $n) int { return $n * 2; };
my int $r = $double->(21);     # 42

# Call a closure with ->( ); `$double(21)` is a parse error.

# Captured scalars share a lexical binding with the enclosing scope
# (and sibling closures): mutations are visible on both sides.
my int $count = 0;
my scalar $tick = func() int { $count = $count + 1; return $count; };
$tick->(); say($tick->());      # 2
say($count);                    # 2

# Arrays and hashes ARE shared with the enclosing scope:
my array @seen = ();
my scalar $note = func(int $v) void { push(@seen, $v); };
$note->(1); $note->(2); say(scalar(@seen));   # 2

# To share a scalar, capture a reference to it:
my int $n = 0;
my scalar $nref = \$n;
my scalar $bump = func() void { $$nref = $$nref + 1; };
$bump->(); $bump->(); say($n);  # 2
```

### Variadic and spread

```strada
func sum(int ...@nums) int {
    my int $s = 0;
    foreach my int $n (@nums) { $s = $s + $n; }
    return $s;
}
sum(1, 2, 3);

my array @vals = (10, 20);
sum(1, ...@vals, 99);    # spread an array into call args
```

### No-parens form (implicit `@_`)

```strada
func process { say($_[0] . " — " . $_[1]); }
func total { my int $s = 0; foreach my int $v (@_) { $s = $s + $v; } return $s; }

process("status", "ok");
total(1, 2, 3, 4);
```

`shift` / `pop` with no args default to `@_` inside the function:

```strada
func first { my $x = shift; return $x; }
```

### Private functions

```strada
private func helper(int $x) int { return $x * 2; }
# as a method: callable by a name in a variable ($o->$name()) only from its own
# package or one related by inheritance; $o->can("helper") is 0 elsewhere
```

Private functions are `static` in C and not exported from a module.

### Async functions

```strada
async func fetch(str $url) str { return "body of " . $url; }

my scalar $f = fetch("http://example.com");   # returns a future immediately
my str $content = await $f;
```

### Function references / first-class

`\&name` takes a reference to a named function; call it with `->( )`:

```strada
my scalar $fn = \&add;
my int $r = $fn->(2, 3);       # 5
```

A call through the reference with fewer arguments uses the function's
default parameter values, as a direct call does; extra arguments are
dropped.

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

---

## Strings

### Quoting

```strada
"double quoted"          # interpolates ${var} and \n, \t, etc.
'single quoted'          # raw, no interpolation
q(text)                  # like single quotes
qq(text ${var})          # like double quotes
qw(one two three)        # word list — same as ("one","two","three")
```

### Interpolation

**Only the braced form `${name}` of a plain scalar variable interpolates** (in `"..."`, `qq(...)`, and `<<EOT` / `<<"EOT"` heredocs). A bare `$name` inside a string is literal text — it compiles fine and prints `$name`.

```strada
my str $name = "World";
my int $count = 3;
say("Hello, ${name}!");                     # Hello, World!
say("Total: ${count}");                     # Total: 3
say("Hello, $name!");                       # prints: Hello, $name!   (NOT interpolated)
say("Cost: \$5");                           # \$ is a literal dollar sign

# Elements, method calls and expressions do not interpolate
# ("$arr[0]", "$hash{name}", "${\ ($a + $b) }" do not work) — concatenate or use sprintf:
say("Item: " . $arr[0]);
say("Key: " . $hash{"name"});
say(sprintf("Sum: %d", $a + $b));
```

### Heredocs

```strada
my str $body = <<EOT;
Multi-line
text here.
EOT

my str $raw = <<'EOT';
No interpolation, \n stays literal.
EOT

my str $explicit = <<"EOT";
Same as bare <<EOT.
EOT
```

The semicolon goes on the `<<EOT;` line. Bare and double-quoted heredocs interpolate `${name}` like double-quoted strings. As in Perl, the value keeps the newline of every line, the last one too (`$body` above is `"Multi-line\ntext here.\n"`). `<<~EOT` allows an indented body and terminator, and `<<\EOT` is literal like `<<'EOT'`.

### Common string operations

```strada
length($s)
substr($s, $start, $len)
index($s, $needle)              # -1 if not found
rindex($s, $needle)             # last occurrence
uc($s)        lc($s)            # case
ucfirst($s)   lcfirst($s)
trim($s)
chr(65)                         # "A"
ord("A")                        # 65
"a-b-c" =~ /-/                  # regex match (true/false)
split(/,/, $csv)                # → array
join(",", @arr)                 # → string
reverse($s)                     # reversed string (reversed copy of the array if @-sigil arg)
sprintf("%d/%d", $a, $b)
```

Many string built-ins default to `$_` when called with no arg (`uc()`, `chomp()`; for `chomp`, `chop`, `uc`, `lc`, `ucfirst`, `lcfirst`, `trim`, `length`, `ord`, `chr` the parens may be dropped when the statement ends right there: `chomp;`, `$u = uc;`): `chomp`, `uc`, `lc`, `length`, `ucfirst`, `lcfirst`, `trim`, `defined`, `chr`, `ord`, `say`, `print`, `chop`.

### `.=`, `x`

```strada
my str $buf = "";
$buf .= "line\n";
my str $sep = "=" x 60;
```

---

## Arrays

```strada
my array @arr = (10, 20, 30);

# Element access (always with $)
$arr[0];                        # 10
$arr[-1];                       # 30 — negative indexing
$arr[5] = 99;                   # auto-extends with undef in gaps

# Whole-array operations
push(@arr, 40, 50);             # append
my $last = pop(@arr);
unshift(@arr, 0);               # prepend
my $first = shift(@arr);
scalar(@arr);                   # length
my array @rev = reverse(@arr);  # returns a reversed copy (@arr is unchanged)
my array @srt = sort(@arr);     # default string sort — returns a sorted copy
my array @num = sort { $a <=> $b; } @arr;   # numeric sort
splice(@arr, 1, 2);             # remove 2 elements starting at index 1
splice(@arr, 1, 0, 88, 99);     # insert 88, 99 at index 1
```

### Slices

```strada
my array @subset = @data[0, 2, 4];          # explicit indices
my array @range = @data[0..5];              # range
```

### Map / grep

```strada
my array @doubled = map { $_ * 2; } @nums;
my array @evens = grep { $_ % 2 == 0; } @nums;

# map with arrow (pair form) — useful for hash conversion
my hash %lookup = map { $_ => 1; } @keys;
```

### Destructuring

```strada
my ($a, $b, $c) = @arr;
my (int $x, str $y) = @mixed;
my ($r, $s) = @{$aref};         # a reference is one value: unpack it with @{...}
```

### Pre-allocation (perf)

```strada
my array @data[1000];           # capacity hint
reserve(@arr, 1000);
```

### Ranges

```strada
my array @r = (1..10);          # (1,2,3,4,5,6,7,8,9,10)
foreach my int $i (1..100) { ... }
```

---

## Hashes

```strada
my hash %h = ("alice" => 30, "bob" => 25);

# Access
$h{"alice"};                    # 30
$h{"new_key"} = 99;             # add or update

# Iteration
foreach my str $k (keys(%h)) { say($k . " = " . $h{$k}); }
foreach my int $v (values(%h)) { ... }

# each() returns a (key, value) pair, or an empty list when done; iterator state lives in the hash
my array @pair = each(%h);
while (scalar(@pair) > 0) {
    say($pair[0] . " => " . $pair[1]);
    @pair = each(%h);
}

# Existence and deletion
if (exists($h{"alice"})) { ... }
delete($h{"bob"});
```

### Slices

```strada
my array @vals = @h{"a", "b", "c"};         # values for those keys
my ($name, $city) = @user{"name", "city"};  # destructure
```

### Pre-allocation

```strada
my hash %cache[500];
core::hash_default_capacity(1000);
```

### Autovivification

```strada
my hash %h = ();
$h{"a"}{"b"}{"c"} = 42;         # auto-creates intermediate hashrefs
```

---

## References and dereferencing

Strada uses Perl-style references. `\` takes a reference; `$$`, `@$`, `%$` (or `${...}`, `@{...}`, `%{...}`) dereference.

```strada
my int $x = 10;
my array @arr = (1, 2, 3);
my hash %h = ("k" => 1);

my scalar $sref = \$x;
my scalar $aref = \@arr;
my scalar $href = \%h;

# Anonymous constructors
my scalar $anon_arr  = [10, 20, 30];        # arrayref
my scalar $anon_hash = {name => "Alice"};   # hashref
my scalar $with_list = {k => \@arr};         # {k => @arr} spreads: k => 1, 2 => 3 (Perl)

# Dereferencing
$$sref;                          # 10
@$aref;                          # (1, 2, 3) — flattens
$aref->[0];                      # 1 (arrow is preferred for refs)
$href->{"k"};                    # 1

${$sref};                        # braced forms
@{$aref};
%{$href};
```

A reference in numeric context is its address, so `==` compares identity:
`$a == $b` is true only when both refer to the same thing, whatever they
refer to (two different objects with equal contents are not `==`), and
`int($ref)` is the address. Use `scalar(@{$r})` for a count; `@a` or `@{$r}`
written as an operand of arithmetic or a comparison is its count.

`foreach my $r ([1, 2]) { ... }` runs once with the reference (a single
`[...]`, `{...}` or `\X` is one item). Write `foreach my $x (@{$r})` or
`foreach my $x (1, 2)` to visit the elements.

`JSON::encode` (and `JSON::PS`) throws on an object ("encountered object
'Class', but neither allow_blessed, convert_blessed ...") unless the class
overloads `""`, in which case the object is written as that string.
`JSON::encode_opts($v, { "allow_blessed" => 1 })` writes null for objects;
`{ "convert_blessed" => 1 }` writes what the object's `TO_JSON` method
returns.

### Weak references

Break circular cycles with `core::weaken($ref)`. A weak reference doesn't keep its target alive. Check with `core::isweak($ref)`. After the target is freed, dereferencing returns undef.

```strada
my hash %parent = ();
my hash %child = ();
$child{"parent"} = \%parent;
$parent{"child"} = \%child;
core::weaken($parent{"child"});       # break the cycle (pass the ref itself, not \$...)
```

---

## Regular expressions

Strada uses **PCRE2**.

### Match and capture

```strada
if ($text =~ /(\w+)\s+(\d+)/) {
    say($1);                    # first capture group
    say($&);                    # the whole match
    say($2);                    # second capture group
    my array @caps = captures();
    my hash %nc = named_captures();
}
```

A function's matches are its own, as in Perl: when it returns, or an exception
leaves it, its caller has the captures it had before the call. Return what the
caller needs (`return $1;`).

Match modifiers:
- `i` — case insensitive
- `g` — global (all matches)
- `s` — dot matches newline (PCRE2)
- `m` — multiline (`^`/`$` match at line breaks)
- `x` — extended (whitespace/comments allowed in pattern)

### Substitution

```strada
$str =~ s/old/new/;                  # first match
$str =~ s/old/new/g;                 # all matches
$str =~ s/(\d+)/uc($1)/eg;           # /e: replacement is Strada code
$path =~ s|/usr/|/opt/|;             # other delimiters after =~: | , ! # and brackets
$str =~ tr{a-z}{A-Z};                # tr and y take them too
my @f = split(m{/}, $path);          # m{...} and m!...! start a pattern anywhere
(my $copy = $str) =~ s/a/b/;         # changes $copy, leaves $str
$str =~ s{old}{new}g;                # s{..}{..}, s(..)(..); also m|..|, m{..}, m,..,
```

### Transliteration

```strada
$str =~ tr/a-z/A-Z/;                 # uppercase
$str =~ y/abc/xyz/;                  # y/// is the same as tr///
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

A match that needs more than 10 million backtracking steps (a repeat inside a
repeat, `(a+)+`) throws "Regular expression gave up: ..."; write the pattern
without the inner repeat.

### Perl forms (2026-12)

```strada
push @list, $x;                          # list operators without parentheses:
say "total: ", $n;                       # print say printf sprintf join push
my str $csv = join ",", @fields;         # unshift splice die warn split reverse
die "cannot continue\n" unless $ok;
say $fh "to a handle";  print STDERR join(", ", @fields), "\n";
print $fh <<EOT;                         # a heredoc to a handle
text
EOT

open(my $fh, "<", $path) or die "cannot open\n";   # Perl's open: sets $fh,
my str $line = <$fh>;                               # true when it opened
close($fh);

my array @all = (0, ...@first, ...$ref, 9);         # spread in a list literal

$Text::Wrap::columns = 60;               # another package's `our` variable
push(@Mod::list, $Mod::count);

use strict "types";                      # nested element types are checked
my array<array<int>> @grid = ([1, 2], [3]);
my hash<str, array<str>> %groups = (a => ["x"]);
```

`my $x`, `my @a` or `my %h` inside an expression declares the variable in
the enclosing block (in an `if`/`while` condition: for that statement):
`chomp(my @lines = <$fh>);`, `while (my @row = next_row()) { ... }`. An
array or hash assignment used as a value is the element count where one
value is wanted and the elements in a list, as in Perl.
`core::open($path, $mode)` (returns the handle) remains the Strada form.

### Default-target matching

A bare `/PATTERN/` (or `m/PATTERN/`) used as a condition matches against `$_`, also after `!`, `&&`, `||`, `and`, `or`, `not` and a statement modifier. A constant pattern that does not compile (`/(a/`) is a compile error:

```strada
foreach (@lines) {
    if (/error/i) { ... }            # same as: if ($_ =~ /error/i)
}
```

Variables interpolate in patterns, including `s///` patterns, as `$name` or `${name}` (the replacement side interpolates variables the same way, plus `$1`-style backreferences).

### PCRE2 features available

`*?`, `+?` (non-greedy), `\b` (word boundary), `(?:...)` (non-capturing), `(?=...)` (lookahead), `(?!...)` (negative lookahead), `(?<=...)` (lookbehind), `(?P<name>...)` (named captures), backreferences `$1`, `$2`, ... in replacement strings.

---

## OOP

Strada has two complementary OOP styles:

1. **Bless-style** (Perl-classic): `bless` a hashref into a package; methods are package functions taking `$self` as first arg.
2. **Moose-style** (declarative): `has`/`extends`/`with` and method modifiers — the compiler generates boilerplate.

You can mix them freely.

### Moose-style (preferred for most code)

```strada
package Animal;
has ro str $species (required);     # read-only, must be passed to new()
has rw int $energy = 100;           # read-write with default

func speak(scalar $self) void {
    say($self->species() . " (energy: " . $self->energy() . ")");
}

package Dog;
extends Animal;                     # inheritance
has ro str $name (required);

before "bark" func(scalar $self) void { say("[preparing]"); }
func bark(scalar $self) void { say($self->name() . " barks!"); }
after "bark" func(scalar $self) void { say("[done]"); }

package main;

func main() int {
    my scalar $d = Dog::new("name", "Rex", "species", "dog");
    $d->speak();           # inherited
    $d->bark();            # before/bark/after fire in order
    say($d->isa("Animal"));  # 1
    say($d->isa("Dog"));     # 1
    say($d->can("bark"));    # 1
    return 0;
}
```

### `has` syntax

```
has [ro|rw] TYPE $NAME [= DEFAULT] [(OPTIONS)];
```

| Element | Meaning |
|---|---|
| `ro` | Generate getter only (default if omitted) |
| `rw` | Generate getter + `set_NAME(val)` setter |
| `= DEFAULT` | Default value if not passed to constructor |
| `(required)` | The generated constructor throws `Missing required attribute 'NAME' for Pkg::new` when it is omitted. |
| `(lazy, builder => "method_name")`, `(builder => "method_name")` | The builder method runs on the first read while the attribute is unset; its result is stored. |

### Auto-generated constructor

When a package has `has` attributes and no explicit `func new(...)`, the compiler generates a variadic constructor accepting key-value pairs:

```strada
my scalar $p = Person::new("name", "Alice", "age", 30);
```

Keys and values alternate. The fat comma also works (`Person::new(name => "Alice", age => 30)`): in a call argument list `=>` is a plain comma.

If you write your own `new`, the auto-generated one is suppressed.

### Method modifiers

```strada
before "method" func(scalar $self, ...) { ... }   # or: before "method" func { my $self = shift; ... }
after  "method" func(scalar $self, ...) { ... }
around "method" func(scalar $orig, scalar $self, ...) { ... }
```

`around` wraps the original. Its first parameter is the original method (`$orig`), then `$self`, then the method's own arguments — call `$orig->($self, $arg1, ...)` to invoke it. Modifiers must be declared inside a package (not `main`).

### Multiple inheritance

```strada
package Duck;
extends Swimmer, Flyer;     # comma-separated parents
```

### Roles (`with`)

```strada
package Loggable;
func log(scalar $self, str $msg) void { say($self->name() . ": " . $msg); }

package Service;
with Loggable;              # mixes in methods from Loggable
has ro str $name (required);
```

### Bless-style (when you need full control)

```strada
package Counter;

func new(int $start) scalar {
    my hash %self = ();
    $self{"value"} = $start;
    return bless(\%self, "Counter");
}

func increment(scalar $self) void {
    $self->{"value"} = $self->{"value"} + 1;
}

func value(scalar $self) int {
    return $self->{"value"};
}

package main;

func main() int {
    my scalar $c = Counter::new(10);
    $c->increment();
    say($c->value());       # 11
    return 0;
}
```

### Dynamic method dispatch

```strada
my str $method = "bark";
$obj->$method();            # calls method whose name is in $method
$obj->$method($arg);
$obj->$method;              # without parens (accessor style)
```

### Operator overloading

```strada
package Vector;
has rw num $x = 0;
has rw num $y = 0;

func add(scalar $self, scalar $other, int $reversed) scalar {
    my scalar $v = Vector::new();
    $v->set_x($self->x() + $other->x());
    $v->set_y($self->y() + $other->y());
    return $v;
}

func to_str(scalar $self) str {
    return "(" . $self->x() . ", " . $self->y() . ")";
}

use overload
    "+"  => "add",
    '""' => "to_str",
    "fallback" => 1;
```

Supported operators: `+`, `-`, `*`, `/`, `%`, `**`, `.`, `""`, `==`, `!=`, `<`, `>`, `<=`, `>=`, `<=>`, `eq`, `ne`, `cmp`, `neg`, `!`, `~`, `bool`. Zero overhead when not used. `""`, `0+` and `bool` stand in for each other (Perl): with only `0+`, that number is the object's text; without `bool`, the object is true or false by its `0+` or `""`.

### `AUTOLOAD`

```strada
package Proxy;
func AUTOLOAD(scalar $self, str $method, scalar ...@args) scalar {
    # $method is the called name; @args are the call's arguments
    return "called: " . $method;
}
```

### `isa`, `can`, `DESTROY`

```strada
$obj->isa("ClassName");                # is $obj this class or a subclass?
$obj->can("method_name");              # does it have this method?

func DESTROY(scalar $self) void { ... }   # called when refcount hits 0; a temporary's at the end of its statement
```

---

## Exception handling

```strada
try {
    risky();
    throw "string error";
    throw MyError::new("details");
} catch (FileNotFound $e) {            # typed catch (uses isa())
    say($e->{"path"});
} catch (IOException $e) {
    say($e->{"message"});
} catch ($e) {                         # catch-all (must be last)
    say("Unknown: " . $e);
} finally {
    cleanup();
}
```

Exceptions are scalar values. Throwing a blessed object lets typed catches match by class. Strada also accepts plain string throws.

Uncaught exceptions print a stack trace and exit (disable trace tracking with the `--no-stack-trace` compile flag). `throw X if COND;` works like any statement modifier. Introspection:

```strada
my scalar $info = core::caller();        # immediate caller
say($info->{"function"});
say($info->{"package"});             # the package it is written in
say($info->{"file"});
say($info->{"line"});
my scalar $up = core::caller(1);          # caller's caller
core::set_recursion_limit(5000);
my str $trace = core::stack_trace();
```

---

## File I/O

File handles are reference-counted scalars; auto-closed on scope exit. Modes: `"r"`, `"w"`, `"a"`, `"rb"`, `"wb"`, or `<`, `>`, `>>`.

```strada
my scalar $fh = core::open("file.txt", "r");
while (defined(my $line = <$fh>)) {      # removes the newline (Perl keeps it); undef at EOF
    say($line);
}
core::close($fh);    # explicit close optional — also auto on scope exit
# Perl's line reads, newline kept: use P5; P5::line($fh), P5::lines($fh)

# Create a file with chosen permissions: a raw descriptor, mode "w", "a",
# "rw" or "wx" ("wx" fails if the path exists). Without the third argument
# "w"/"a"/"rw" create 0644 and "wx" 0600.
my int $fd = core::open_fd("secret.key", "wx", 0600);
core::write_fd($fd, $data);
core::close_fd($fd);

# Whole-file shortcuts
my str $data = core::slurp("file.txt");
core::spew("file.txt", $data);

# Capture command output
my str $out = core::qx("ls -la");

# Standard handles available as barewords
say(STDOUT, "to stdout");
say(STDERR, "error message");
print(STDERR, "debug\n");
my str $input = <STDIN>;
```

### File tests

```strada
if (-e $path) { say("exists"); }
if (-f $path) { say("is a file"); }
if (-d $path) { say("is a directory"); }
if (-r $path) { say("readable"); }
if (-w $path) { say("writable"); }
if (-x $path) { say("executable"); }
```

### Seek / tell / eof / flush

```strada
core::seek($fh, $offset, 0);     # 0=SEEK_SET, 1=SEEK_CUR, 2=SEEK_END
my int $pos = core::tell($fh);
if (core::eof($fh)) { ... }
core::flush($fh);
```

### Pipe and process I/O

Use `core::popen` / `core::pclose` (`core::open` does not understand `"cmd|"` / `"|cmd"`):

```strada
my scalar $pipe = core::popen("gzip > file.gz", "w");
print($pipe, $data);
core::pclose($pipe);

my scalar $rd = core::popen("ls -la", "r");
my str $line = <$rd>;
while (defined($line)) { say($line); $line = <$rd>; }
core::pclose($rd);
```

### Directory operations

```strada
my array @entries = core::readdir($path);  # excludes . and ..
core::mkdir($path);
core::rmdir($path);
core::chdir($path);
my str $cwd = core::getcwd();
```

---

## Async, threading, and concurrency

```strada
async func fetch(str $url) str { return "body of " . $url; }

# Single
my scalar $f = fetch("http://example.com");
my str $r = await $f;

# Combinators — these block and return the result(s) directly, so no `await` is needed
# (`await` on a non-future value just passes it through)
my array @futures = (fetch($u1), fetch($u2), fetch($u3));
my array @results = async::all(@futures);
my scalar $first = async::race(@futures);
my scalar $r2 = async::timeout($f, 5000);   # ms; throws "Future timed out" on timeout
async::cancel($f);
```

### Channels (CSP-style)

```strada
my scalar $ch = async::channel();           # unbounded
my scalar $bch = async::channel(100);       # bounded buffer
async::send($ch, "msg");
my str $m = async::recv($ch);
async::close($ch);
```

### Mutex, atomic

```strada
my scalar $m = async::mutex();
async::lock($m);
... critical section ...
async::unlock($m);

my scalar $counter = async::atomic(0);
async::atomic_add($counter, 1);
my int $v = async::atomic_load($counter);
async::atomic_cas($counter, $expected, $new);
```

The default thread pool has 4 workers; call `async::pool_init($n)` before the first async call to choose a different size.

**Shared data and locking.** Threads, pool tasks (`async func`, `async::spawn`,
`async::map`) and closures share variables and containers; nothing is copied.
Once a program starts a thread, a global interpreter lock lets only one
thread run Strada code at a time, so unlocked writes to shared data cannot
corrupt memory. The lock changes hands when a thread waits (sleep, join,
await, channels, sockets, pipes, `system`/`qx`) and inside loops. Consequences:
CPU-bound threads take turns rather than run in parallel (use threads for
waiting, not for computing); a single statement like `$n++` is safe, but a
read-modify-write over several statements still needs `async::lock` or
`thread::mutex_lock`. Building with `strada --no-gil` leaves the lock out for
parallel execution; then every access to data another thread may write needs
a mutex. The setting is fixed at build time (no environment variable changes
a built program); `core::gil_info()` reports it.
Prefer channels to pass results, and `async::atomic` for counters.

---

## Modules

### Source-level inclusion

```strada
use lib "lib";          # add to module search path
use MyModule;           # compile-time inclusion of MyModule.strada or MyModule.sm
```

### Runtime dynamic loading

```strada
import_lib "MyLib.so";          # dlopen, reads metadata from __strada_export_info()
import_object "MyLib.o";        # static .o linking
import_archive "MyLib.a";       # static .a linking

MyLib::function(args);
```

### Modules compiled on their own (`strada -M Mod.strada`)

`-M` writes `Mod.o` beside the source; a later `use Mod;` reads the object
instead of the source, which is what makes incremental builds possible. A
file compiled this way must **name every module it calls**: `use Other;`
(or `use Other ();` to skip its `import`), also when a module it uses
already uses `Other`. For a function only the loading program defines,
declare it: `extern func Other::f(scalar $r, hash %opts) str;`. A call to
an undeclared `Other::f` still compiles, with a warning, and passes its
arguments as written: `name => value` pairs and lists are not packed and
defaults are not filled in. The same code works when the whole program is
compiled together, so always put the `use` line in.

### Module versioning

```strada
version "1.0.0";        # at module top — used by use/import_lib
```

### `import` hook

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

### `BEGIN` / `END` blocks

```strada
BEGIN { say("runs before main"); }
END   { say("runs after main, LIFO order"); }
```

### Perl-compatible modules

These library modules follow their Perl namesakes. `use Mod qw(f g);`
makes `f()` and `g()` callable without the package prefix; without a list,
call them qualified (`File::Basename::dirname($p)`). There are no default
exports.

```strada
use Getopt::Long qw(GetOptions Configure);
use File::Basename qw(basename dirname fileparse);
use File::Temp qw(tempfile tempdir);
use File::Spec;                 # File::Spec->catfile(...), class-method style
use File::Spec::Functions qw(catfile catdir rel2abs abs2rel);
use File::Path qw(make_path remove_tree);
use File::Copy qw(copy move cp);
use Cwd qw(getcwd abs_path);
use Carp qw(croak carp confess cluck);
use Scalar::Util qw(blessed reftype looks_like_number refaddr);

func main() int {
    my int $verbose = 0;
    my str $out = "a.out";
    my array @inc = ();
    Configure("bundling");
    GetOptions("verbose|v+" => \$verbose, "output|o=s" => \$out, "I=s" => \@inc)
        or die("usage: prog [-v] [-o FILE] [-I DIR] FILE...\n");
    # @ARGV now holds only the non-option arguments

    my ($fh, $tmpname) = tempfile("buildXXXXXX", TMPDIR => 1, UNLINK => 1);
    my str $dir = tempdir(CLEANUP => 1);
    make_path(catdir($dir, "a", "b"));
    copy($tmpname, catfile($dir, "a", basename($tmpname))) or croak("copy failed");
    return 0;
}
```

- **Getopt::Long**: specs `name|alias`, `!`, `+`, `=s =i =f =o`, `:s :i
  :N :+`, `@`/`%` suffixes, `"<>"`; destinations `\$x`, `\@a`, `\%h`, a code
  ref, or hash storage `GetOptions(\%opts, "spec", ...)`.
  `GetOptionsFromArray(\@args, ...)`. Errors print Perl's messages to STDERR
  and GetOptions returns 0. `Configure` takes bundling, no_ignore_case,
  pass_through, require_order, gnu_getopt and Perl's other settings.
- **File::Basename**: fileparse's suffixes are regexes, as strings or
  `qr//` objects; basename's are literal.
- **File::Temp**: `tempfile` returns `(fh, name)`, opened read/write, mode
  0600. Use the list form `my ($fh, $name) = tempfile(...)`: there is no
  scalar-context form. There are also `tempdir`, `mktemp`, and the objects
  `File::Temp::new(...)` / `File::Temp::newdir(...)`, removed when the
  object is destroyed.
- **File::Spec** methods return lists (`splitpath`, `splitdir`): assign them
  to an array before using them, since `join("/", File::Spec->splitdir($d))`
  sees an array ref.
- **Scalar::Util**: use `core::weaken` / `core::isweak` directly; do not list
  `weaken` in the import list.
- **Carp**: `croak` and `carp` report the caller's file and line.

More Perl-compatible modules (2026-12-23). Their output and error texts
were checked against Perl 5.38; each module's header comment lists where
it differs.

```strada
use Data::Dumper qw(Dumper);
use Storable qw(store retrieve freeze thaw dclone);
use Encode qw(encode decode encode_utf8 decode_utf8);
use MIME::Base64 qw(encode_base64 decode_base64);
use Time::Local qw(timegm timelocal);
use Time::Piece qw(localtime gmtime);     # objects; also Time::Seconds
use Text::Wrap qw(wrap fill);
use Term::ANSIColor qw(color colored colorstrip);
use IO::Socket::INET;                     # and IO::Socket::UNIX
use Logger;                               # a Strada module, not a Perl one
```

- **Settings are Perl's package variables**: `$Data::Dumper::Indent = 1;`,
  `$Text::Wrap::columns = 60;`, `$Term::ANSIColor::EACHLINE = "\n";`.
  (`Data::Dumper->Indent(1)` and `Text::Wrap::set_columns(60)` set the same
  variables.)
- **Data::Dumper**: `Dumper(LIST)` and the object form
  `Data::Dumper->new([values], [names])->Indent(1)->Sortkeys(1)->Dump()`,
  with Indent, Terse, Sortkeys, Useqq, Quotekeys, Pad, Varname, Pair and
  Trailingcomma. Output is Perl's text. Without Sortkeys, keys come in
  insertion order.
- **Storable**: reads and writes Perl's own format, so files and frozen
  strings can be exchanged with Perl programs. `store` / `nstore` /
  `freeze` / `nfreeze` take a reference; shared and cyclic structures and
  objects survive. STORABLE_freeze hooks are not called.
- **Encode**: `encode(NAME, $chars)` gives bytes, `decode(NAME, $bytes)`
  gives a character string. UTF-8, iso-8859-1, ascii, cp1252, UTF-16/32
  (BE, LE). The third argument is `Encode::FB_CROAK()` to throw on bad
  input; without it bad input becomes U+FFFD or `?`.
- **MIME::Base64**: `encode_base64` breaks lines at 76 characters and ends
  them with "\n" (pass "" as the second argument for one line).
  `core::base64_encode` is the plain conversion.
- **Time::Local**: `timegm` / `timelocal` (`_modern`, `_posix`, `_nocheck`
  forms too) with Perl's year rules and range errors.
- **Time::Piece**: `localtime()` / `gmtime()` / `Time::Piece->strptime(TEXT,
  FORMAT)` objects with Perl's accessors (`ymd`, `hms`, `datetime`,
  `strftime`, `epoch`, `add_months`, ...); `$t + 60`, `$t2 - $t1` (a
  Time::Seconds), comparisons and `"$t"` work through operator overloading,
  which turns on the overload checks for the whole program.
- **Text::Wrap**: `wrap(FIRST_INDENT, REST_INDENT, TEXT...)` and `fill`.
- **Term::ANSIColor**: `color`, `colored`, `uncolor`, `colorstrip`,
  `colorvalid`; honours `ANSI_COLORS_DISABLED` and `NO_COLOR`. No constants
  (`RED`, `RESET`).
- **IO::Socket::INET / IO::Socket::UNIX**: TCP and Unix-domain stream
  sockets. `new(PeerAddr => H, PeerPort => P)` or `new(LocalPort => P,
  Listen => N)`; `accept`, `print`, `printf`, `say`, `send`, `getline`
  (keeps the newline), `getlines`, `close`, `shutdown`, `peerhost`,
  `sockport`, `timeout`. A method cannot store into the caller's variable,
  so `read` / `sysread` / `recv` take the buffer as a reference:
  `$sock->read(\$buf, LEN [, OFFSET])` (exactly LEN bytes; returns the
  count, 0 at end of input, undef on a timeout), `sysread` (what is there,
  at most LEN), `recv(\$buf, LEN)`; passing `$buf` itself throws.
  `read_bytes(N)` and `read_some(N)` return the data instead. `new` returns undef on failure;
  `IO::Socket::errstr()` has the reason.
- **IO::Socket::INET with `Proto => "udp"`**: `new(Proto => "udp",
  LocalPort => P)` binds, `new(Proto => "udp", PeerAddr => H, PeerPort =>
  P)` has a default destination. `send(DATA)`, `send_to(DATA, HOST, PORT)`,
  `my ($data, $host, $port) = $sock->recv_from(MAXLEN);` (an empty list on
  a timeout). After `recv_from`, `send` answers that sender.
- **IO::Select**: `IO::Select->new(@handles)`, `add`, `remove`, `exists`,
  `handles`, `count`, `can_read(SECONDS)`, `can_write`, `has_exception`,
  `IO::Select::select($r, $w, $e, SECONDS)`. Handles: IO::Socket objects,
  runtime sockets, filehandles, descriptor numbers.
- **HTTP::Server**: a small single-process HTTP/1.1 server.
  `my $srv = HTTP::Server->new(Port => 8080);` then
  `$srv->get("/user/:id", func ($req, $res) { $res->text("id " . $req->param("id")); });`
  (`post`, `put`, `patch`, `del`, `any`, `static(PREFIX, DIR)`,
  `websocket(PATH, { message => func ($ws, $data, $binary) {...} })`), and
  `$srv->run();`. Request: `method`, `path`, `query("n")`, `form("n")`,
  `header("N")`, `body`, `param("n")`. Response (chainable): `status(N)`,
  `header(N, V)`, `text` / `html` / `json` / `body`, `redirect(URL)`,
  `file(PATH)`. `handle_once(SECONDS)` runs one round of the loop.
  `$req->scheme()` / `is_secure()`. HTTPS: `use HTTP::Server::TLS;`
  `HTTP::Server::TLS->new(Port => 8443, Cert => FILE, Key => FILE)` returns
  the same kind of server (needs OpenSSL). Under Cannoli: build the routes
  on `HTTP::Server->new(Listen => 0)` and write
  `func cannoli_dispatch(scalar $c) str { return $app->cannoli_dispatch($c); }`
  (returns `""` when no route matches; `$req->cannoli()` is `$c`).
- **IO::Socket::SSL** (client only): `IO::Socket::SSL->new(PeerAddr => H,
  PeerPort => 443)` (undef on failure, `IO::Socket::SSL::errstr()`; the
  certificate and host name are checked unless `SSL_verify_mode => 0`),
  then `print`, `getline`, `read_bytes(N)`, `read_some(N)`,
  `read(\$buf, LEN)`, `close`.
- **WebSocket**: `WebSocket::Client::connect("ws://host:port/path")`, then
  `$ws->send(TEXT)`, `send_binary`, `my $m = $ws->recv(SECONDS);`
  (`$m->{"type"}` text / binary / close, `$m->{"data"}`), `close`. Server
  side through `HTTP::Server`'s `websocket` routes. For wss:// connect
  with IO::Socket::SSL and call
  `WebSocket::Client::connect_over($sock, HOST, PATH)`.
- **XML**: `my $doc = XML::parse($text);` (dies with line and column on
  malformed XML). Nodes: `name`, `attr("n")`, `children`, `text`,
  `find("child")`, `first("child")`, `find_all("anywhere")`,
  `at("a/b")`, `select("book[lang=en] > title")`, `to_string("  ")`;
  build with `XML::element("name", { attr => "v" }, "text", $child)`,
  `set_attr`, `add`, `remove`, `set_text`. No DTD entities are expanded.
- **HTML**: `my $doc = HTML::parse($page);` never fails (unclosed tags,
  unquoted attributes, named entities); the nodes are XML's, so
  `$doc->select("a[href]")`, `->attr("href")`, `->text()` work;
  `HTML::to_html($node)`, `HTML::trim_text($s)`, `HTML::unescape($s)`.
- **HTTP::Tiny** is the HTTP client for new programs: `HTTP::Tiny->new(timeout
  => 20)->get($url)` gives `{ success, status, reason, content, headers }`.
  https needs `use IO::Socket::SSL;`; proxies are options (`proxy`,
  `http_proxy`, `https_proxy`, `no_proxy`), never the environment.
- **MIME::Lite** sends mail (`send("smtp", HOST, SSL => 1)` or `SSL =>
  "starttls"`, with `AuthUser` / `AuthPass`); **IMAP** reads it: `my $m =
  $imap->message($uid)`, then `subject`, `text`, `attachments`.
- **S3**: `S3->new(AccessKey, SecretKey, Region [, Endpoint])`, `put(BUCKET,
  KEY, DATA)`, `get(...)->{"content"}`, `put_file`, `get_file`, `list`,
  `presign`. **SFTP**: `SFTP->new(Host, User)`, `put`, `get`, `ls` (runs
  `ssh`: keys or an agent, no passwords).
- **Crypto** (OpenSSL 3): `Crypto::new_key()`, `encrypt($key, $text)`,
  `decrypt($key, $box)`, `random_token()`, `equal($a, $b)`, `sign` /
  `verify`. **JWT**: `JWT::encode(\%claims, alg => "HS256", secret => $s,
  expires_in => 3600)`, `JWT::decode($token, alg => "HS256", secret => $s)`
  (throws). **TOTP**: `TOTP::secret()`, `TOTP::uri(...)`, `TOTP::verify($secret,
  $typed, after => $last)`. **OAuth2**: login with an OpenID Connect provider.
- **Redis** (`Redis->new(server => "HOST:PORT")`, one method per command),
  **DBI::Pool** (`$pool->with(func ($db) {...})`), **Cache**
  (`get_or_set(KEY, TTL, FUNC)`; `Cache::Redis` has the same calls),
  **Cron** (`Cron->new("*/15 * * * *")->next(core::time())`), **Jobs**
  (background jobs in a database: `enqueue`, `on`, `schedule`, `work`).
- **CLI**: `CLI->new(name, version, about, options => [{ name, short, type,
  default, help }], args, commands => [{ name, run => func ($r) {
  $r->get("NAME") } }])->run()` gives parsing, `--help`, completion and the
  exit status. **Term::UI**: `Term::UI->new()`, then `ask`, `confirm`,
  `password`, `choose`, `progress(total => N)` (`add`, `finish`).
- **Validate**: `Validate->new(SCHEMA)->check(DATA)` for JSON,
  `Validate->form(FIELDS)->check(\%params)` for forms (converts text); then
  `ok`, `value`, `errors` (path, code, message). **Metrics**: `counter`,
  `gauge`, `histogram` with `labels`, `$m->handler()` for `/metrics`.
- **File::Watch** reports created, changed and removed files; **Net::FTP** is
  Perl's.
- **XLSX** writes and reads spreadsheets, **PDF** writes PDF files,
  **Text::Diff** makes and applies patches, **YAML** and **TOML** read and
  write configuration (`YAML::LoadFile`, `YAML::Load`, `YAML::Dump`).
- **Test** prints TAP (`ok`, `is`, `is_deeply`, `throws`, `subtest`,
  `done_testing`); **Test::Mock** makes stand-in objects that record calls.
  The comment block at the top of each file is the full reference; `stradadoc
  Module` shows it.
- **Logger**: `Logger->new(name => "app", level => "info", file => PATH)`,
  then `$log->info("x=%d", $x)`, `debug`, `warn`, `error`, `fatal`,
  `is_debug()`; destinations `file`, `to => "stderr"|"stdout"`, `handle`,
  `sink => fn (str $line, str $level, str $message) {...}`; `json => 1`.

**Tools.** `strada-fmt -w FILE...` reformats source (white space only;
`--check` exits 1 when a file would change). `strada-lint FILE...` prints
`FILE:LINE:COL: SEVERITY: MESSAGE [RULE]` for the compiler's diagnostics and
its own rules, and exits 1 when it found something; run it on code you
wrote before calling it done. Its most useful rule for code translated
from Perl: `"$name"` in a string is literal text (write `"${name}"`).
`# lint: ignore RULE` at the end of a line drops a finding. `strada-lsp`
is a language server for editors. All three come from `make tools`.

**Parallel::Fork** runs functions in child processes, which is how to use
several CPU cores (threads take turns under a global lock):

```strada
use Parallel::Fork;

my $obj = Parallel::Fork::run(func () { return Report::new(total => crunch()); });
my $job = Parallel::Fork::start(func ($n) { return fib($n); }, 30);   # returns at once
my $v = $job->result();                                               # waits
my @out = Parallel::Fork::map(func ($x) { return work($x); }, \@items);   # input order
```

- The child is a copy of the parent: it sees the parent's variables, and its
  changes stay in the child. Only the returned value comes back.
- Returnable: undef, numbers, strings (any bytes), array/hash references,
  references to scalars, and objects (they arrive as objects of the same
  class), nested. Returning a closure or a filehandle throws in the caller.
- The function is called in scalar context: return `\@list`, not `@list`.
- A `throw` in the job is thrown by `result()` / `run` / `map` in the parent;
  an exception object keeps its class, so `catch (MyError $e)` matches.
- `map` takes an optional worker count (default `core::nproc()`).
- Open database connections inside the job, not before it.
- `Parallel::Fork::freeze($v)` / `thaw($bytes)` are the encoding on its own.
- Messages while a `start` job runs: `$job->send($v)` / `$job->recv()` in the
  parent, `Parallel::Fork::send($v)` / `Parallel::Fork::recv()` in the child.
  `recv` waits and gives undef when the other side has ended; `recv($ms)` waits
  at most that long. `$job->result()` ends the child's `recv` loop.

---

## Magic namespaces

Built-in namespaces that don't need importing:

| Namespace | Scope |
|---|---|
| `core::` | System, libc, I/O, profiling, introspection |
| `sys::` | Legacy alias for `core::` (still works, but the compiler prints a deprecation warning — write `core::`) |
| `math::` | `sin`, `cos`, `sqrt`, `pow`, `floor`, `log`, `rand`, etc. |
| `async::` | `all`, `race`, `timeout`, `channel`, `mutex`, `atomic`, ... |
| `c::` | Low-level: `c::alloc`, `c::free`, `c::is_null`, ... |
| `utf8::` | `utf8::is_utf8`, `utf8::valid`, `utf8::downgrade`, ... |
| `usb::` | USB device access (libusb required) |
| `ssl::` | TLS/SSL sockets: `ssl::connect`, `ssl::read`, `ssl::write`; `ssl::set_timeout` / `ssl::set_default_timeout` bound waits on non-blocking connections (default 5000 ms). Servers: `ssl::server($port, $cert, $key[, $backlog])` (IPv4 wildcard) and `ssl::server_host($host, $port, $cert, $key[, $backlog])` (host-aware: `""`/`"*"`/`"::"` dual-stack, same rules as `core::socket_server_host`); backlog 0 = SOMAXCONN. Non-blocking serving: `ssl::try_accept_fd` + `ssl::attach_server_fd`, `ssl::handshake_step`, `ssl::try_read`/`ssl::try_write`, `ssl::want`, `ssl::fd` |

`core::` examples:

```strada
core::open(...), core::close(...), core::slurp(...), core::spew(...), core::qx(...)
core::fork(), core::exec(...), core::wait(), core::pipe()
core::getenv("HOME"), core::setenv("X", "1")
core::environ()                  # hash of every variable
core::uname()->{"sysname"}, core::nproc(), core::uuid(), core::crc32($data)
core::socketpair()               # [fd0, fd1], two-way; core::mkfifo($path, 0600)
core::caller(), core::stack_trace()
core::pack("NnC", $a, $b, $c)
core::unpack("NnC", $packed)
core::base64_encode($bytes), core::base64_decode($s)
core::time(), core::sleep($s)
core::weaken($ref), core::isweak($ref)
core::full_profile_start("file.prof"), core::full_profile_stop()
core::global_set/get/exists/delete/keys()       # 'our' var registry
```

`math::` examples:

```strada
math::abs($n), math::sqrt($n), math::pow($base, $exp)
math::sin($n), math::cos($n), math::tan($n)
math::asin, math::acos, math::atan, math::atan2($y, $x)
math::sinh, math::cosh, math::tanh
math::exp($n), math::log($n), math::log10($n)
math::floor($n), math::ceil($n), math::round($n)
math::rand()              # 0.0 ≤ x < 1.0
```

---

## Built-in functions (no-namespace core)

### I/O

| Function | Notes |
|---|---|
| `say($msg)` | Print with newline |
| `print($msg)` | Print without newline |
| `warn($msg)` | To stderr |
| `die($msg)` | Throw — caught like an exception |
| `select($fh)` | Set default output filehandle, returns previous |

### Type / introspection

| Function | Notes |
|---|---|
| `typeof($v)` | Returns `"int"`, `"num"`, `"str"`, `"array"`, `"hash"`, `"ref"` (any reference or object), `"undef"`, etc. |
| `defined($v)` | True unless undef |
| `ref($v)` | `"ARRAY"`, `"HASH"`, `"SCALAR"`, `"CODE"`, or the class name for a blessed object; `""` for non-refs |
| `int($v)` | Convert to integer (there is no `num()` / `str()` — use `$v + 0` / `"" . $v`) |
| `chr($n)`, `ord($c)` | Numeric ↔ character |

### Container ops

| Function | Notes |
|---|---|
| `push(@a, ...)`, `pop(@a)`, `shift(@a)`, `unshift(@a, ...)` | Array endpoint ops |
| `scalar(@a)` | Length |
| `splice(@a, $offset, $len?, @repl?)` | Remove/replace; returns removed |
| `reverse(@a)` | Returns a reversed copy |
| `sort(@a)` or `sort { ... } @a` | Returns a sorted copy; optional comparator block |
| `map { EXPR } @a` | Transform |
| `grep { EXPR } @a` | Filter |
| `keys(%h)`, `values(%h)`, `each(%h)` | Hash iteration |
| `exists($h{$k})`, `delete($h{$k})` | Hash key tests |

### Strings

| Function | Notes |
|---|---|
| `length($s)`, `substr($s, $off, $len?)` | |
| `index($s, $needle)`, `rindex($s, $needle)` | -1 if not found |
| `uc`, `lc`, `ucfirst`, `lcfirst`, `trim`, `chomp`, `chop` | |
| `split(/regex/, $s, $limit?)` | Returns array |
| `join($delim, @a)` | Returns string |
| `sprintf($fmt, ...)` | printf-style |

### Binary data

```strada
my str $packed = core::pack("NnC", 0x12345678, 80, 255);   # network byte order
my array @parts = core::unpack("NnC", $packed);
my int $b = core::ord_byte($s);
my int $c = core::get_byte($s, $pos);
my int $len = core::byte_length($s);
my str $b64 = core::base64_encode($data);
my str $raw = core::base64_decode($b64);
```

---

## `__C__` blocks (C interop)

Embed C inline. Variables visible inside are `StradaValue*` pointers.

```strada
package mylib;

__C__ {
#include <mylib.h>
static int global_state = 0;
}

func process(str $data) int {
    my int $result = 0;
    __C__ {
        char *str = strada_to_str(data);     /* allocates — must free */
        int ret = my_c_function(str);
        strada_decref(result);
        result = strada_new_int(ret);
        free((char*)str);
    }
    return $result;
}
```

### Key runtime APIs inside `__C__`

| Function | Notes |
|---|---|
| `strada_to_int(sv)` | Returns `int64_t`. Handles tagged ints. No free needed. |
| `strada_to_num(sv)` | Returns `double`. No free needed. |
| `strada_to_str(sv)` | Returns allocated `char*`. **Must `free()`** the result. |
| `strada_new_int(i)` | Returns tagged-int `StradaValue*` (no heap if in range). |
| `strada_new_num(n)` | Heap-allocates a STRADA_NUM. |
| `strada_new_str(s)` | Heap-allocates a STRADA_STR (copies the string up to its NUL). |
| `strada_new_str_len(s, n)` | Binary-safe: copies exactly `n` bytes. |
| `strada_str_len(sv)` | Length in bytes, binary-safe (`strada_to_str` copies every byte, but `strlen` stops at a NUL). |
| `strada_incref(sv)`, `strada_decref(sv)` | Refcount management. Decref before reassigning. |
| `STRADA_IS_TAGGED_INT(sv)` | Macro: 1 if `sv` is a tagged int. |
| `STRADA_TAGGED_INT_VAL(sv)` | Macro: extract the int from a tagged int. |
| `STRADA_MAKE_TAGGED_INT(val)` | Macro: build a tagged int. |

### Critical rules in `__C__`

- **Tagged ints are immortal** — `strada_incref`/`strada_decref` are no-ops on them. Treat as plain values.
- Before accessing `sv->type`, `sv->value`, `sv->meta`, or `sv->refcount`, **always check `STRADA_IS_TAGGED_INT(sv)` first** — tagged ints are not valid heap pointers. Or use `strada_to_int/str/num()` which handle this transparently.
- `strada_to_str()` returns a freshly-allocated `char*`. **Always `free()` after use.**
- When reassigning a `StradaValue*` field, decref the old value first:
  ```c
  strada_decref(p->some_field);
  p->some_field = strada_new_int(42);
  ```

### Linking C libraries

Name the library in the source with `link_lib "z";` (top level, like `use`), and the
driver adds `-lz` when it links. Or pass link flags after `--`:
`strada prog.strada -- -lz -L/opt/lib`. Headers go in a top-level `__C__` block
(`#include <zlib.h>`).

### Calling Strada from C: `extern func`

`extern func NAME(int $a, str $s) str { ... }` exports NAME with a plain C
signature: `int` is `int64_t`, `num` is `double`, `str` is `char*` (a returned
string is a malloc'd copy the C caller frees, NULL for undef), `scalar`/`array`/
`hash` are `StradaValue*`. The body is ordinary Strada (`our`, hashes, other
functions). Build with `strada --shared lib.strada`; the C program links the
runtime: `cc host.c $(strada --embed-ldflags)`. Strada code calls it like any
function: `NAME(...)` inside its package, `Pkg::NAME(...)` from elsewhere,
including through `import_lib` of the compiled library.

---

## Constants and enums

```strada
const int MAX_ITEMS = 100;       # global → C #define
const str VERSION = "1.0.0";

enum Status { PENDING = 0, ACTIVE = 10, DONE = 20 }
my int $s = Status::ACTIVE;
```

A constant cannot be assigned (`MAX_SIZE = 5`, `MAX_SIZE++` are compile
errors), and its value is converted to the declared type (`const int A = "12abc"`
is 12). `Pkg::NAME` names another package's constant.

An enum belongs to the package it is declared in. `Status::DONE` means the
current package's enum `Status`, else the only other one of that name; when
several packages have one, write `Pkg::Status::DONE`. An unknown member and a
member named twice are compile errors. Native structs belong to their package
in the same way.

---

## `tie` / `untie` / `tied`

Custom variable backends. Define a class with `FETCH`/`STORE`/`EXISTS`/`DELETE`/`FIRSTKEY`/`NEXTKEY`/`CLEAR` methods, then `tie` a variable to it. Untied variables pay no overhead.

```strada
my hash %config;
tie(%config, "ConfigFile", "/etc/app.conf");
say($config{"port"});           # FETCH dispatches to ConfigFile->FETCH(...)
$config{"port"} = 8080;         # STORE
untie(%config);
```

`keys`/`values`/`each` on a tied hash go through `FIRSTKEY`/`NEXTKEY` (+ `FETCH`), and `%config = ()` calls `CLEAR`. A scalar can be tied too: `tie($x, "Class")` calls `TIESCALAR`, reads call `FETCH($self)`, and an assignment statement `$x = value;` calls `STORE($self, $value)`.

---

## Common idioms

### Default value with `//`

```strada
my int $n = $args{"count"} // 100;
```

### Conditional assignment

```strada
$cache{$key} //= compute_expensive($key);
```

### Sort numerically

```strada
my array @sorted = sort { $a <=> $b; } @nums;
```

### Build a string

```strada
my str $out = "";
foreach my str $line (@lines) { $out .= $line . "\n"; }
```

### Accumulator from a hash

```strada
my int $total = 0;
foreach my int $v (values(%counts)) { $total = $total + $v; }
```

### Count occurrences

```strada
my hash %counts = ();
foreach my str $word (@words) { $counts{$word} = ($counts{$word} // 0) + 1; }
```

### Build a hash from pairs

```strada
my hash %map = map { $_ => 1; } @keys;
```

### Method chain

```strada
$obj->set_x(1)->set_y(2)->save();   # if setters return $self
```

For Moose-style `rw` setters to support chaining you'd write a custom setter that `return $self;`. By default they return void.

---

## Common gotchas

- **Sigil for element access is `$`, not the container's sigil.** `@arr[0]` is a *slice* (one-element list); `$arr[0]` is the scalar element. Most of the time you want `$arr[0]` and `$h{"k"}`.
- **`||` vs `//`.** `||` treats `0`, `""`, and `undef` as false; `//` only treats `undef` as false. Use `//` for "default if not set" — otherwise `0` and `""` get clobbered.
- **`my $foo = 3` is a `scalar` slot, not an `int` slot.** The literal `3` is stored as a tagged int, but the variable's declared type is `scalar` because of the bare `$`. The compile-time int-arithmetic optimizations only fire when you write `my int $foo = 3`.
- **Hash keys with no quotes are barewords.** `$h{name}` works (treats `name` as `"name"`), but `$h{$name}` is variable interpolation. When in doubt, quote: `$h{"name"}`.
- **`return` is required if a function isn't `void`.** Falling off the end of a non-void function returns undef.
- **`bless` returns the same ref.** `return bless(\%self, "Pkg");` is the idiom — don't try to use the return value as a different reference.
- **Strings are not arrays.** Use `substr`, `length`, `index` rather than indexing characters with `$s[0]`. `$s[0]` would treat `$s` as an array.
- **`scalar(keys(%h))` for size.** Just `keys %h` in scalar context gives the count, but the explicit form is clearer and the compiler optimizes it to a single hash-size call.
- **`{ k => f() }` takes the whole list `f` returns.** `f` returning `(1, 2, 3)` gives `{ k => 1, 2 => 3 }`, and a bare `return;` shifts the pairs after it. Write `scalar(f())` or `[f()]`, or return a reference.
- **Reading `$s->{k}` or `$s->[i]` from a string or a number throws** (`Can't use string ("abc") as a HASH ref`); from undef it is undef.
- **`foreach $x (...)` over an existing `$x` restores it.** After the loop `$x` has its old value (Perl). Copy the element into another variable to keep the last one.
- **`push` and `unshift` return the new length**, so `my $n = push(@a, 1);` is a count.
- **Empty `@{$ref}` is `undef`-able.** If `$ref` is undef, `@{$ref}` is an empty list (autoviv'd in lvalue context, empty otherwise).
- **`split` regex:** the first arg is a regex pattern; metacharacters need escaping. `split(/,/, $csv)` — yes; `split(/./, $s)` matches *any* character — usually you want `split(/\./, $s)`. Perl rules apply: trailing empty fields are dropped (`split(",", "a,b,,")` → 2 fields; empty input → empty list), `" "` is awk mode, and a negative limit keeps trailing empties.
- **`"\xc3"` is a character, not a byte.** In a string literal `\xHH` is the code point U+00HH (two bytes of UTF-8 for 0x80-0xFF). Build binary data (protocol frames, sockets, files) with `core::byte(n)` / `core::pack`, not `"\x.."` or `chr()`.
- **`split` takes a regex even when you pass a string.** `split(".", "1.2.3.4")` splits on every character and returns nothing (all fields empty); write `split("\\.", ...)` or `split(/\./, ...)`.
- **`index`/`substr`/`length` count characters for UTF-8 text but bytes for byte strings** (socket input, `core::byte` data). Use `core::byte_length` / `core::byte_substr` when you mean bytes.
- **`print` goes to stdout, which is block-buffered when redirected.** Log lines can sit unflushed until exit; log errors with `print(STDERR, ...)` / `warn`, or call `core::autoflush(STDOUT, 1)`.
- **`core::waitpid` returns the raw wait status, not the pid** (a child that exits with code 3 gives 768; the exit code is `$status >> 8`). Under WNOHANG it returns undef (0 in a number) while the child runs, so `defined()` tells "still running" from a clean exit; a respawn loop that must not block asks each tracked pid in turn. To find out which child exited (respawn loops), use `core::wait()`, which returns the pid.

---

## Performance tips

The compiler already does these automatically — these notes help you write code that hits the fast paths:

- **Type your hot variables as `int`.** Tagged-int arithmetic is zero-allocation: no heap, no refcount. `my int $i = 0;` in a loop counter is materially faster than `my $i = 0`.
- **Use `int` parameter types.** Int params skip incref/decref entirely (tagged ints are immortal).
- **`has rw int $x` accessors are inlined** to direct hash fetches — zero method-dispatch overhead. Same for setters.
- **`Pkg::new("name", val, ...)` constructors are inlined** to direct hash construction with precomputed key hashes — no method call to a `new()` function.
- **`$obj->isa("Pkg")` is folded at compile time** when `$obj`'s class is statically known (e.g. just assigned from `Pkg::new(...)`).
- **Type numeric attributes (`has rw num $x`, `has rw int $n`) and do the arithmetic in a method of the class.** `$self->set_x($self->x() + $self->v() * 0.01)` compiles to double arithmetic written into the attribute's existing slot, and accessor/setter calls on `$self` remember the attribute's slot instead of looking it up. A call on a variable of unknown class (an object out of an array) is an ordinary method call.
- **`foreach my int $v (@a)` with a body that only reads `$v`** keeps `$v` as a C integer. Assigning `$v`, capturing it in a closure, taking `\$v`, or a `try`/`__C__` block in the function turns that off.
- **`/` and `**` in `num` context** (`my num $r = $a / $b;`) are plain C arithmetic with no temporary value.
- **CSE for repeated accessor reads.** `$self->x() * $self->x()` fetches `x` once and reuses.
- **Pre-allocate containers** when you know the size: `my array @data[1000];`, `my hash %cache[500];`. Avoids resizes during fill.
- **Build with `-O2` or `-O3`.** `-O2` adds LTO automatically (cross-function inlining); `-O3` adds `-march=native`. The default is already `-O2`.
- **Profile before optimizing.** `./strada --full-profile prog.strada && ./prog` writes `strada-prof.out`; render with `tools/strada-proftext` (text) or `tools/strada-profhtml` (HTML).
- **`-p` for function-level timing.** Quicker than full profile; writes a summary to stderr.

---

## Stack traces and introspection

Uncaught exceptions print a stack trace by default. Programmatic access:

```strada
core::stack_trace();                # current stack as string
my scalar $info = core::caller();    # immediate caller
$info->{"function"}; $info->{"file"}; $info->{"line"};
my scalar $up = core::caller(1);     # one level up
core::set_recursion_limit(5000);
```

Disable trace globally with the `--no-stack-trace` compile flag.

---

## Compile-time flags

```bash
./strada -w prog.strada              # warn on unused vars
./stradac -t prog.strada out.c       # show compile phase timing
./strada -p prog.strada              # function-level profiling
./strada --full-profile prog.strada  # line-level profiling → strada-prof.out
./strada -O0 prog.strada             # no optimization, fast compile
./strada -O2 prog.strada             # default — LTO enabled
./strada -O3 prog.strada             # LTO + -march=native
./strada -Ofast prog.strada          # aggressive optimization
./strada --no-stack-trace prog.strada
./strada --no-gil prog.strada        # no thread lock (program locks shared data itself)
./strada --no-gc prog.strada         # start with the cycle collector off
./strada --exit-task-wait-ms 0 prog.strada   # do not wait for pool tasks at exit (default 1000)
```

Runtime behaviour is fixed when a program is built: a built program reads no
`STRADA_*` environment variable.

---

## Testing your code

```bash
make test-suite                  # full test suite
./t/run_tests.sh -v string       # verbose, only tests matching "string"
./t/run_tests.sh -t              # TAP format for CI
./t/leak_tests/run_leak_tests.sh # valgrind leak tests
make test-selfhost               # the compiler can recompile itself (stage-2)
```

For ad-hoc testing of a single file:

```bash
./strada -r /tmp/mytest.strada
```

---

## Extended examples

### Simple OOP class with methods

```strada
package BankAccount;

has ro str $owner (required);
has rw num $balance = 0.0;

func deposit(scalar $self, num $amount) void {
    if ($amount <= 0) { throw "invalid amount"; }
    $self->set_balance($self->balance() + $amount);
}

func withdraw(scalar $self, num $amount) void {
    if ($amount > $self->balance()) { throw "insufficient funds"; }
    $self->set_balance($self->balance() - $amount);
}

func summary(scalar $self) str {
    return sprintf("%s: $%.2f", $self->owner(), $self->balance());
}

package main;

func main() int {
    my scalar $a = BankAccount::new("owner", "Alice", "balance", 100.0);
    $a->deposit(50.0);
    try { $a->withdraw(1000.0); }
    catch ($e) { say("error: " . $e); }
    say($a->summary());                  # Alice: $150.00
    return 0;
}
```

### Word frequency

```strada
func main() int {
    my str $text = core::slurp("input.txt");
    my array @words = split(/\s+/, lc($text));
    my hash %counts = ();
    foreach my str $w (@words) {
        next if length($w) == 0;
        $counts{$w} = ($counts{$w} // 0) + 1;
    }
    my array @sorted = sort { $counts{$b} <=> $counts{$a}; } keys(%counts);
    my int $i = 0;
    foreach my str $w (@sorted) {
        last if $i >= 20;
        say(sprintf("%6d  %s", $counts{$w}, $w));
        $i = $i + 1;
    }
    return 0;
}
```

### Recursive descent

```strada
func factorial(int $n) int {
    if ($n <= 1) { return 1; }
    return $n * factorial($n - 1);
}

func fib(int $n) int {
    if ($n < 2) { return $n; }
    return fib($n - 1) + fib($n - 2);
}

func main() int {
    say(factorial(10));     # 3628800
    say(fib(20));           # 6765
    return 0;
}
```

### Fork + pipe

```strada
func main() int {
    my array @pipe = core::pipe();
    my int $rd = $pipe[0];
    my int $wr = $pipe[1];

    my int $pid = core::fork();
    if ($pid == 0) {
        # child
        core::close_fd($rd);
        core::write_fd($wr, "hello from child");
        core::close_fd($wr);
        core::exit(0);
    } else {
        # parent
        core::close_fd($wr);
        my str $msg = core::read_all_fd($rd);
        core::close_fd($rd);
        say("parent got: " . $msg);
        core::wait();
    }
    return 0;
}
```

### Async fan-out

```strada
async func work(int $id) int {
    core::sleep(1);
    return $id * 10;
}

func main() int {
    my array @futs = (work(1), work(2), work(3));
    my array @results = async::all(@futs);
    foreach my int $r (@results) { say($r); }
    return 0;
}
```

---

## Quick checklist for AI-assisted Strada coding

When generating Strada code:

1. **Sigil discipline.** `$x` for scalars and elements, `@arr` only for whole-array ops, `%hash` only for whole-hash ops. Element access is always `$arr[i]` / `$hash{key}`.
2. **Type hints help.** Write `my int $x = 0;` instead of `my $x = 0;` in hot loops — the compiler emits tagged-int arithmetic.
3. **Prefer Moose-style OOP** (`has rw int $x`) over hand-written bless boilerplate. The compiler generates faster code for it (inline accessors, inline constructor).
4. **Use `//` for defaults**, not `||`, unless you specifically want `0`/`""` to fall through.
5. **`func main() int { return 0; }`** is the entry point of a complete program. No statements outside functions.
6. **`core::` for system calls**, `math::` for math, `async::` for concurrency. No `use` needed for these.
7. **Don't over-engineer.** Strada is Perl-flavored — small scripts and clean OOP both work without ceremony.
8. **Interpolate with `"${name}"` only** — bare `"$name"` prints literally; use `.` or `sprintf` for elements and expressions. No `num()`/`str()`.
9. **Test locally:** `./strada --check yourfile.strada` for a fast syntax/semantic check, `./strada -O0 -r yourfile.strada` to compile and run quickly.
