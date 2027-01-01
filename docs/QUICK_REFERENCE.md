# Strada Quick Reference

## Compilation

```bash
# Build compiler
make

# One-step compile (recommended)
./strada program.strada          # Creates ./program
./strada -r program.strada       # Compile and run
./strada -c program.strada       # Keep .c file
./strada -g program.strada       # Debug symbols
./strada -w program.strada       # Enable warnings (unused vars)
./strada --check program.strada  # Syntax/semantic check only (no output; reports all errors)
./strada -O0 program.strada      # Fast unoptimized build (default is -O2 + LTO)
./strada -p program.strada       # Function profiling (report on exit)
./strada --full-profile program.strada  # Line-level profiling (writes strada-prof.out)

# Using make
make run PROG=myprogram

# Manual two-step:
./stradac program.strada program.c        # Compile to C
./stradac -g program.strada program.c     # With debug line info
./stradac -t program.strada program.c     # Show timing stats
gcc -o program program.c runtime/strada_runtime.c -Iruntime -ldl -lm -lpthread
./program
```

## Magic Namespaces

Built-in functions are organized into namespaces:

| Namespace | Purpose | Example |
|-----------|---------|---------|
| `core::` | System/libc (preferred) | `core::getenv()`, `core::getpid()` |
| `sys::` | System/libc (legacy alias for `core::`) | `sys::open()`, `sys::fork()` |
| `math::` | Math functions | `math::sin()`, `math::sqrt()` |
| `thread::` | Multithreading | `thread::create()`, `thread::mutex_new()` |
| `async::` | Async, channels, mutex, atomics | `async::all()`, `async::channel()`, `async::mutex()` |
| `c::` | Low-level memory & C callbacks | `c::alloc()`, `c::read_int64()`, `c::callback()` |
| *(none)* | Core language | `say()`, `push()`, `keys()` |

**Note:** `core::` is the preferred way to call system functions. `sys::` is a legacy alias for `core::` — both are normalized at compile time with zero runtime overhead. `core::getpid()` and `sys::getpid()` generate identical code, but the compiler prints `Warning: sys:: is deprecated, use core::getpid instead` for the `sys::` spelling.

## Basic Structure

```strada
func main() int {
    say("Hello, World!");
    return 0;
}
```

## Variables

```strada
my int $count = 0;          # Integer
my num $price = 19.99;      # Float
my str $name = "Alice";     # String
my array @items = ();       # Array
my array @large[1000];      # Array with pre-allocated capacity
my hash %data = ();         # Hash
my hash %cache[500];        # Hash with pre-allocated capacity
my scalar $ref = \$count;   # Reference

# Optional type annotations (type inferred from sigil)
my $foo = 42;               # Same as: my scalar $foo = 42
my @list = (1, 2, 3);       # Same as: my array @list = (1, 2, 3)
my %map = ();               # Same as: my hash %map = ()

# Constants (compile-time)
const int MAX_SIZE = 100;   # Compiles to #define
const str VERSION = "1.0";  # Global const
const num PI = 3.14159;     # No $ sigil required

# Package-scoped globals (our)
our int $count = 0;         # Backed by global registry
our str $name = "hello";    # Key: "main::count", "main::name"
our $bar = "untyped";       # Type optional (defaults to scalar)

package Config;
our str $host = "localhost"; # Key: "Config::host"
our int $port = 8080;        # Key: "Config::port"

# Dynamic scoping (local) - temporarily override our vars
our str $mode = "normal";
func risky() void {
    local $mode = "safe";    # Temporarily "safe", restored on scope exit
    local $cfg->{"db"}{"debug"} = 1;   # an element, also through a reference
}
```

## Data Types

| Type | Description | Example |
|------|-------------|---------|
| `int` | Integer | `42` |
| `num` | Float | `3.14` |
| `str` | String | `"hello"` |
| `array` | List | `@items` |
| `hash` | Key-value | `%data` |
| `scalar` | Any/ref | `$ref` |
| `void` | None | - |

### Checked types

```strada
use strict "types";                    # this file: type mismatches are compile errors

my array<int> @ids = (1, 2, 3);        # element types: int, num, str, scalar, a class
my hash<str, num> %price = ();         # hash<num> means the same
my int $half = int($ids[0] / 2);       # `/` gives a num: cast with int(); int -> num is implicit
my int $rem = $ids[0] % 2;             # % is integer modulo: no cast
my num $n = $text + 0;                 # text -> number needs arithmetic or int()
push(@ids, "x");                       # error: storing a str value in '@ids' (declared array<int>)
my scalar $acct = Account::new(owner => "Ann");
$acct->deposit("fifty");               # error: argument 1 to 'Account::deposit': expected num, got str
```

Method calls are checked where the object's class is known (`$self`, a
variable declared with `Pkg::new(...)` and never assigned again).
`scalar` and unannotated variables are never checked. The pragma covers its
own file only. Without it, `--strict-types` gives the same reports as warnings.

## File Test Operators

```strada
if (-e $path) { ... }   # Exists (file or directory)
if (-f $path) { ... }   # Is a regular file
if (-d $path) { ... }   # Is a directory
```

## Operators

```strada
# Arithmetic
$a + $b    $a - $b    $a * $b    $a / $b    $a % $b    $a ** $b

# Increment/Decrement
$i++    # postfix: return old, then increment
++$i    # prefix: increment, then return new
$i--    --$i    # same for decrement

# String
$s1 . $s2              # Concatenation
$s x 3                 # Repetition: "ab" x 3 → "ababab"

# Comparison (numeric)
$a == $b   $a != $b   $a < $b   $a > $b   $a <= $b   $a >= $b

# Comparison (string)
$s1 eq $s2   $s1 ne $s2   $s1 lt $s2   $s1 gt $s2

# Logical
$a && $b   $a || $b   !$a   $a // $b
# low precedence (below assignment, as in Perl)
$a and $b   $a or $b   not $a   $a xor $b
my $fh = core::open($p, "r") or die("cannot open $p");

# Assignment
$x = 1   $x += 1   $x -= 1   $s .= "!"
```

## Control Flow

```strada
# If/elsif/else (elsif and else if are interchangeable)
if ($x > 0) {
    say("positive");
} elsif ($x < 0) {
    say("negative");
} else {
    say("zero");
}

# While
while ($i < 10) {
    $i = $i + 1;
}

# For
for (my int $i = 0; $i < 10; $i = $i + 1) {
    say($i);
}

# Foreach (iterate over arrays) - "for" and "foreach" are interchangeable
foreach my str $item (@array) {
    say($item);
}

for my str $item (@array) {  # Same as foreach
    say($item);
}

# Foreach with implicit $_
foreach (@array) {          # or: for (@array)
    say($_);
}

# Foreach with existing variable: $x has its old value again after the loop
my scalar $x;
foreach $x (@array) {
    say($x);
}

# Leave or skip from an expression
foreach my $line (@lines) { length($line) or next; say($line); }

# Unless (negated if) — supports elsif/else
unless ($done) { say("still working"); }
unless ($x) {
    say("not x");
} elsif ($y) {
    say("y");
} else {
    say("neither");
}

# Until (negated while)
until ($done) { do_work(); }

# Loop control
last;   # break
next;   # continue
redo;   # restart current iteration (no condition recheck)

# Statement modifiers (postfix form)
say("hello") if $verbose;
say("warning") unless $quiet;
$i = $i + 1 while $i < 10;
$i = $i + 1 until $i >= 10;
return 0 if $error;
last if $done;
next unless $valid;

# Labeled loops (break/continue outer loops)
OUTER: foreach my int $i (@nums) {
    INNER: foreach my int $j (@nums) {
        if ($i * $j > 10) {
            last OUTER;   # break out of outer loop
        }
        if ($j == 2) {
            next OUTER;   # continue outer loop
        }
    }
}

# Goto and labels
RETRY:
$count = $count + 1;
if (!$success && $count < 3) {
    goto RETRY;
}
```

## Exception Handling

```strada
# Try/catch
try {
    my int $result = risky_operation();
} catch ($error) {
    say("Error: " . $error);
}

# Throw exception
if ($bad_input) {
    throw "Invalid input: " . $input;
}

# Nested try/catch
try {
    try {
        throw "inner";
    } catch ($e) {
        throw "rethrown";
    }
} catch ($e) {
    say($e);  # "rethrown"
}

# Stack traces (uncaught exceptions print automatically)
# Manual stack trace:
my str $trace = core::stack_trace();
say($trace);
```

## Functions

`fn` is shorthand for `func` and can be used anywhere `func` is used (function definitions, closures, `extern`, `async`, `private`, `before`/`after` hooks, etc.).

```strada
fn add(int $a, int $b) int {
    return $a + $b;
}

func greet(str $name, str $greeting = "Hello") void {
    say($greeting . ", " . $name);
}

# No-parens function — all args in @_, return type defaults to scalar
func greet { say("Hello, " . $_[0]); }
func sum_all {
    my $total = 0;
    my $i = 0;
    while ($i < size(@_)) { $total = $total + $_[$i]; $i = $i + 1; }
    return $total;
}

# Variadic function - collects extra args into array
func sum(int ...@nums) int {
    my int $total = 0;
    foreach my int $n (@nums) { $total = $total + $n; }
    return $total;
}
sum(1, 2, 3, 4, 5);              # 15

# Fixed params + variadic
func format(str $prefix, int ...@nums) str { ... }

# Spread operator - unpack array into args
my array @vals = (10, 20, 30);
sum(...@vals);                   # 60
sum(1, ...@vals, 99);            # Mixed: 160

# Lists: a function may end in `return $a, $b;` (parentheses optional)
# my (...) and our (...) = LIST also work at file level
# &$f(ARGS) is $f->(ARGS); &$f alone passes the caller's @_
# Dynamic return type - context-sensitive (like Perl's wantarray)
func flexible() dynamic {
    if (core::wantarray()) { my array @r = (1, 2, 3); return @r; }
    return 42;
}
my array @a = flexible();        # Array context → (1, 2, 3)
my int $v = flexible();          # Scalar context → 42
```

## Function Attributes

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

## The `import` Hook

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

## Anonymous Functions (Closures)

```strada
# Create closure - func without a name
my scalar $add = func (int $a, int $b) { return $a + $b; };
my scalar $greet = func (str $name) { return "Hello, " . $name; };
my scalar $get_pi = func () { return 3.14159; };

# Call with arrow syntax
my int $sum = $add->(3, 4);        # 7
my str $msg = $greet->("World");   # "Hello, World"
my num $pi = $get_pi->();          # 3.14159

# Capture variables from enclosing scope.
# Scalars, arrays, and hashes share their lexical bindings across closures.
my int $multiplier = 10;
my scalar $scale = func (int $n) { return $n * $multiplier; };
say($scale->(5));                  # 50

# Mutations inside a closure update the shared binding across closures and outer scope
my int $count = 0;
my scalar $inc = func () { $count = $count + 1; return $count; };
$inc->();                          # returns 1
$inc->();                          # returns 2
say($count);                       # 2

# Arrays and hashes ARE shared; use one (or a reference, \$x + $$ref) for shared state
my hash %state = ("count" => 0);
my scalar $bump = func () { $state{"count"} = $state{"count"} + 1; };
$bump->(); $bump->();
say($state{"count"});              # 2

# Pass closures to functions
func apply(scalar $f, int $x) int {
    return $f->($x);
}
my scalar $double = func (int $n) { return $n * 2; };
say(apply($double, 5));            # 10
```

## Multithreading

```strada
# Create and join thread
my scalar $t = thread::create(func () {
    say("Hello from thread!");
});
thread::join($t);

# Mutex for shared data (closures copy scalars, so share state through a hash)
my hash %shared = ("counter" => 0);
my scalar $mutex = thread::mutex_new();

my scalar $worker = thread::create(func () {
    thread::mutex_lock($mutex);
    $shared{"counter"} = $shared{"counter"} + 1;
    thread::mutex_unlock($mutex);
});
thread::join($worker);
thread::mutex_destroy($mutex);
say($shared{"counter"});           # 1

# Condition variables
my hash %state = ("ready" => 0);
my scalar $m = thread::mutex_new();
my scalar $cv = thread::cond_new();

my scalar $waiter = thread::create(func () {
    thread::mutex_lock($m);
    while ($state{"ready"} == 0) {
        thread::cond_wait($cv, $m);
    }
    thread::mutex_unlock($m);
});

thread::mutex_lock($m);
$state{"ready"} = 1;
thread::cond_signal($cv);
thread::mutex_unlock($m);
thread::join($waiter);
```

**Thread functions:** `thread::create`, `thread::join`, `thread::detach`, `thread::self`

**Mutex functions:** `thread::mutex_new`, `thread::mutex_lock`, `thread::mutex_trylock`, `thread::mutex_unlock`, `thread::mutex_destroy`

**Condition vars:** `thread::cond_new`, `thread::cond_wait`, `thread::cond_signal`, `thread::cond_broadcast`, `thread::cond_destroy`

## Async/Await

```strada
# Define async function
async func compute(int $n) int {
    core::usleep(50000);
    return $n * 2;
}

# Call returns a Future
my scalar $future = compute(21);

# Await blocks until complete
my int $result = await $future;  # 42

# Parallel execution
my scalar $a = compute(10);
my scalar $b = compute(20);
my int $r1 = await $a;  # 20
my int $r2 = await $b;  # 40

# Wait for all (all/race/timeout block and return the result directly — await is optional)
my array @futures = (compute(1), compute(2), compute(3));
my array @results = async::all(\@futures);  # (2, 4, 6)

# Race - first to complete
my scalar $winner = async::race(\@futures);

# Timeout
try {
    my scalar $r = async::timeout($future, 100);  # 100ms; throws on timeout
} catch ($e) {
    say("Timed out");
}

# Cancellation
async::cancel($future);
if (async::is_cancelled($future)) { ... }
```

**Futures:** `async::all`, `async::race`, `async::timeout`, `async::cancel`, `async::is_done`, `async::is_cancelled`, `async::pool_init`, `async::pool_shutdown`

## Channels

```strada
my scalar $ch = async::channel();      # Unbounded
my scalar $ch = async::channel(10);    # Bounded (capacity 10)

async::send($ch, $value);              # Send (blocks if full)
my scalar $v = async::recv($ch);       # Receive (blocks if empty)

# Non-blocking variants
if (async::try_send($ch, $value)) { }  # Returns 0/1
my scalar $v = async::try_recv($ch);   # Returns undef if empty

async::close($ch);                     # Close channel
async::is_closed($ch);                 # Check if closed
async::len($ch);                       # Items in queue
```

## Mutexes

```strada
my scalar $m = async::mutex();
async::lock($m);                       # Acquire (blocking)
async::unlock($m);                     # Release
async::try_lock($m);                   # Non-blocking (0=success, non-zero if already locked)
async::mutex_destroy($m);              # Clean up
```

## Atomics

```strada
my scalar $a = async::atomic(0);       # Create with initial value
async::atomic_load($a);                # Read
async::atomic_store($a, 100);          # Write
async::atomic_add($a, 10);             # Add, returns OLD value
async::atomic_sub($a, 5);              # Subtract, returns OLD value
async::atomic_inc($a);                 # Increment, returns NEW value
async::atomic_dec($a);                 # Decrement, returns NEW value
async::atomic_cas($a, $exp, $new);     # Compare-and-swap (returns 1 if swapped)
```

## Arrays

```strada
my array @arr = ();
my array @big[1000];          # Pre-allocate for 1000 elements
push(@arr, "item");           # Add to end; returns the new length
my scalar $last = pop(@arr);  # Remove from end (bare pop defaults to @_)
my scalar $first = shift;     # Bare shift defaults to @_ (useful in no-parens funcs)
my int $len = size(@arr);     # Length
my int $n = @arr;             # Scalar context: array count (same as size)
my scalar $el = $arr[0];      # Access element
my array @rev = reverse(@arr);  # Returns a reversed copy (@arr unchanged)
splice(@arr, 2, 1);          # Remove 1 element at index 2, returns removed
splice(@arr, 1, 2, @repl);   # Replace 2 elements at index 1 with @repl

# Anonymous array
my scalar $nums = [1, 2, 3];
say($nums->[0]);              # Access via reference

# List flattening (Perl-style): array values splice in; refs stay single
my array @a = (1, 2);
my array @b = (0, @a, 3);          # (0, 1, 2, 3)  — @array
my array @c = (0, (1, 2), 3);      # (0, 1, 2, 3)  — parenthesized list
my array @d = (0, split(",","1,2"));  # (0, 1, 2)  — array builtins / func array-returns
my array @e = (0, [1, 2], 3);      # 3 elements: 0, an arrayref, 3 (refs DON'T flatten)
# (Use ...@array to spread elements as separate FUNCTION ARGUMENTS.)
my array @f = (0, $t ? @a : (), 3);  # ?: in a list: the chosen branch's elements
my array @g = ($u // (), "x");     # X // () and X || (): X, or nothing
my scalar $h2 = { %base, $t ? (k => 1) : () };  # lists inside { }
# One value wanted (Perl's scalar rules):
my $nk = %base;                    # key count
my $lastv = (7, 8, 9);             # 9 (comma operator: last item)
# What a call returns depends on the form of its `return` and on the context (Perl):
#   return @list;      elements in a list, count in a scalar
#   return (a, b, c);  elements in a list, the last item in a scalar
#   return %h;         pairs in a list, the number of keys in a scalar (declared `hash`: the hash)
#   return [..]; return \@x; return $ref;   ONE value everywhere
#   return;            the empty list (undef in a scalar);  return undef; is one item
my $np = pair();                   # count (or last item); [pair()] keeps the list
my array @r = get_ref();           # ONE element when get_ref() returns a reference; @{get_ref()} copies
my ($p, $q) = (pair())[0, 1];      # list slice
my array @one = $aref;             # ONE element; copy with @{$aref}
# Arguments are one flat list (Perl): f(@a), $obj->m(@a), $f->(@a) hand @a's elements to the parameters.
# `array @p` / `hash %p` (last parameter only) takes the rest, as a copy; f(\@a) passes the array as ONE argument.
# A list that does not fit dies: "Too many arguments ..." / "Too few arguments ..."

# Array capacity (performance optimization)
reserve(@arr, 1000);  # pre-allocate capacity
```

## Map, Grep, Sort

```strada
# Map - transform elements using $_
my array @doubled = map { $_ * 2 } @nums;

# Map with fat arrow - create lookup hash (Perl idiom!)
my hash %lookup = map { $_ => 1 } @fruits;
if (exists($lookup{"apple"})) { say("found!"); }

# Grep - filter elements using $_
my array @evens = grep { $_ % 2 == 0 } @nums;

# Sort - custom comparison using $a, $b, and <=>
my array @asc = sort { $a <=> $b } @nums;    # ascending
my array @desc = sort { $b <=> $a } @nums;   # descending
my array @alpha = sort @names;                # default sort

# Chain operations
my array @result = sort { $a <=> $b } map { $_ * 2 } grep { $_ > 3 } @data;
```

## Hashes

```strada
my hash %h = ();
$h{"key"} = "value";          # Set (use $ for element access)
my scalar $v = $h{"key"};     # Get
delete($h{"key"});            # Delete
my array @k = keys(%h);       # All keys (use % for whole hash)
my array @v = values(%h);     # All values

# Iterate key-value pairs
my array @pair = each(%h);    # Returns (key, value), empty array when done

# Anonymous hash
my scalar $person = {
    name => "Alice",
    age => 30
};
say($person->{"name"});

# Autovivification - intermediate hashes auto-created
my hash %deep = ();
$deep{"a"}{"b"}{"c"} = 42;
# Only undef becomes a container: $s->{"k"} on a string or a number throws

# A list as a value spreads (Perl): { k => \@list } or { k => [f()] } stores one reference
my scalar $opts = { list => [1, 2], count => scalar(@arr) };

# Tied hashes - bind a hash to a class with TIEHASH methods
tie(%h, "MyTiedHash");        # Bind %h to class (calls TIEHASH)
$h{"key"} = "val";           # Calls STORE on the class
my scalar $v = $h{"key"};    # Calls FETCH on the class
untie(%h);                    # Unbind (calls UNTIE if defined)
my scalar $obj = tied(%h);   # Get underlying tied object (or undef)
```

## References

```strada
# Create
my scalar $ref = \$var;       # Reference to scalar
my scalar $aref = \@arr;      # Reference to array
my scalar $href = \%hash;     # Reference to hash
my @refs = \@hash{"a", "b"};   # References to elements (also \@arr[0, 1], \(@arr))
my @both = \($x, @arr);        # (\$x, \@arr)

# Dereference (read)
my scalar $val = $$ref;       # Scalar
my scalar $el = $aref->[0];   # Array element
my scalar $v = $href->{"k"};  # Hash element

# Modify through reference
$$ref = "new value";          # Modify original variable
$aref->[0] = 99;              # Modify array element
$href->{"k"} = "v";           # Modify hash element
deref_set($ref, "value");     # Alternative to $$ref = ...

# Anonymous
my scalar $h = { a => 1 };    # Hash ref
my scalar $a = [1, 2, 3];     # Array ref
```

## Weak References

```strada
core::weaken($ref);              # Make $ref weak (doesn't hold target alive)
core::isweak($ref);              # Returns 1 if weak, 0 otherwise
core::weaken($hash->{"key"});    # Weaken a hash entry value
```

Break circular references:
```strada
$child->{"parent"} = $parent;
core::weaken($child->{"parent"});   # Parent can be freed normally
```

## Strings

```strada
length($s)              # Length (see UTF-8 note below; core::byte_length for raw bytes)
substr($s, 0, 5)        # Substring
index($s, "sub")        # Find (-1 if absent)
uc($s)  lc($s)          # Case (handles Latin-1 range)
trim($s)                # Whitespace
chomp($s)               # Strip trailing \n or \r\n in-place, returns modified string
join(",", @arr)         # Join array
chr(65)  ord("A")       # Char conversion (chr is codepoint-oriented: chr(233) is "é",
                        #   2 bytes of UTF-8; use core::byte(n) for a single raw byte)
my $r = reverse("café") # éfac (scalar context: joins, then reverses the string; codepoint-aware)
my @l = reverse(@arr)    # list context: the list reversed (a single string is returned as is)

# UTF-8 note: length/substr/index count characters only for strings built from
# code points (chr): length("caf" . chr(233)) is 4. For a non-ASCII string
# LITERAL or data read from a file they currently count bytes: length("café") is 5.

# Interpolation: only "${name}" (braced plain scalar) interpolates.
# "$name", "$arr[0]", "$h{k}" stay literal text — use . or sprintf.

# Heredocs
my str $text = <<EOT;
multi-line string
EOT
my str $raw = <<'EOT';
no escape sequences
EOT
# the body keeps every line's newline: $text is "multi-line string\n"
my str $ind = <<~EOT;
    indented body; the terminator's indentation is removed
    EOT
```

## Binary Data

```strada
# Byte-level operations (binary-safe, not UTF-8)
my int $byte = core::ord_byte($str);           # First byte (0-255)
my int $b = core::get_byte($str, 5);           # Byte at position
my str $new = core::set_byte($str, 0, 0xFF);   # Set byte, returns new string
my int $len = core::byte_length($str);         # Byte count (not chars)
my str $sub = core::byte_substr($str, 0, 4);   # Substring by bytes

# Pack - create binary data from values
my str $bin = core::pack("NnC", 0x12345678, 80, 255);
# N = 32-bit big-endian, n = 16-bit big-endian, C = unsigned byte

# Unpack - parse binary data to array
my array @vals = core::unpack("NnC", $bin);
my int $magic = $vals[0];   # 0x12345678
my int $port = $vals[1];    # 80
my int $flags = $vals[2];   # 255

# Pack format characters:
# c/C = signed/unsigned char (1 byte)
# s/S = signed/unsigned short (2 bytes, native endian)
# l/L = signed/unsigned long (4 bytes, native endian)
# q/Q = signed/unsigned quad (8 bytes, native endian)
# n   = unsigned short, big-endian (network order)
# v   = unsigned short, little-endian
# N   = unsigned long, big-endian (network order)
# V   = unsigned long, little-endian
# a   = ASCII string (null-padded)
# A   = ASCII string (space-padded)
# H   = hex string (high nybble first)
# x   = null byte (pack only)
# X   = backup one byte (pack only)
```

## I/O

```strada
say("with newline");
print("no newline");
printf("%s: %d", $name, $val);

my str $line = <STDIN>;                        # Read a line from stdin
my str $content = core::slurp("file.txt");     # Read entire file
core::spew("file.txt", $data);                 # Write entire file
my int $m = core::file_mtime("file.txt");      # mtime in epoch seconds, -1 if stat fails

# File handle operations
my scalar $fh = core::open("file.txt", "r");
my str $line = core::readline($fh);
my str $part = core::readline($fh, 4096);      # at most 4096 bytes; rest on next call
core::close($fh);

# Perl-style open modes (also accepts C-style "r", "w", "a")
my scalar $fh = core::open("file.txt", "<");     # Read
my scalar $fh = core::open("file.txt", ">");     # Write (truncate)
my scalar $fh = core::open("file.txt", ">>");    # Append

# Create a file with chosen permissions (raw descriptor; "wx" = must not exist)
my int $fd = core::open_fd("secret.key", "wx", 0600);
core::write_fd($fd, $data);
core::close_fd($fd);

# STDIN, STDOUT, STDERR barewords
say(STDOUT, "to stdout");
say(STDERR, "error output");
my str $input = <STDIN>;                         # Read from stdin

# Diamond operator <$fh> - read line from filehandle
# (unlike Perl the newline is removed: no chomp needed, write back with say)
my scalar $fh = core::open("file.txt", "r");
my str $line = <$fh>;                         # Read one line
while (defined($line)) {
    say($line);
    $line = <$fh>;
}
core::close($fh);

# Print/say to filehandle
my scalar $out = core::open("output.txt", "w");
say($out, "Line with newline");               # say($fh, $text)
print($out, "No newline");                    # print($fh, $text)
core::close($out);

# In-memory I/O
my scalar $mfh = core::open_str("data\n", "r");  # Read from string
my scalar $mwfh = core::open_str("", "w");        # Write to string
say($mwfh, "out");
my str $res = core::str_from_fh($mwfh);           # Extract output

my str $buf = "";
my scalar $rfh = core::open(\$buf, "w");           # Ref-style (writeback on close)
say($rfh, "text");
core::close($rfh);  # $buf = "text\n"

# Select default filehandle for print/say
my scalar $prev = select($out);  # Set default, returns previous
say("goes to the selected handle"); # No filehandle arg needed
select($prev);                   # Restore previous default

# Works with sockets too!
my scalar $sock = core::socket_client("localhost", 80);
say($sock, "GET / HTTP/1.0");
my str $resp = <$sock>;                       # Read response
core::socket_close($sock);
```

## Regex

```strada
# Inline operators (Perl-style)
if ($str =~ /pattern/) { ... }       # Match
if ($str !~ /pattern/) { ... }       # Negated match
$str =~ s/old/new/;                  # Substitute first
$str =~ s/old/new/g;                 # Substitute all
$path =~ s|/usr/|/opt/|;             # other delimiters after =~: | , ! # and brackets
$str =~ tr{a-z}{A-Z};                # tr and y take them too
my @f = split(m{/}, $path);          # m{...} and m!...! start a pattern anywhere
(my $copy = $str) =~ s/a/b/;         # changes $copy, leaves $str
$str =~ s{old}{new}g;                # s{..}{..}, s(..)(..); also m|..|, m{..}, m,..,

# With anchors and special patterns
if ($str =~ /^start/) { ... }        # Start anchor
if ($str =~ /end$/) { ... }          # End anchor
if ($str =~ /\d+/) { ... }           # Digits

# Capture groups: $1, $2, ... or captures(); $& is the whole match
if ($str =~ /(\w+)\s+(\w+)/) {
    say($1);                         # First capture group
    say($2);                         # Second capture group
    my array @all = captures();      # Full match at [0], groups at [1]+
}

# Evaluate replacement as expression (/e modifier)
$str =~ s/(\d+)/$1 * 2/e;       # Double each number in-place
$str =~ s/(\d+)/$1 * 2/eg;      # With /g: all occurrences
# $1, $2, ... and captures() available inside /e replacement expression

# Character transliteration (tr/// or y///)
my int $count = ($str =~ tr/a-z/A-Z/);  # Uppercase, returns count changed
$str =~ tr/0-9//d;              # Delete digits (d flag)
$str =~ tr/ / /s;               # Squeeze repeated spaces (s flag)
my str $up = ($str =~ tr/a-z/A-Z/r);  # Return copy, don't modify original (r flag)
$str =~ y/abc/xyz/;             # y/// is alias for tr///

# Function-based alternatives (re:: = regex, str:: = literal string)
if (re::match($str, "pattern")) { ... }
my array @caps = re::captures();                       # last match's groups
my str $new = re::replace($str, "\\d+", "N");          # regex, first match
my str $new = re::replace_all($str, "\\d+", "N");      # regex, all matches
my str $new = str::replace($str, "old", "new");        # literal, all occurrences
my str $new = str::replace_first($str, "old", "new");  # literal, first only
my array @parts = split(",", $csv);
# Legacy bare spellings (match, replace, replace_all, str_replace,
# regex_replace, ...) still work as aliases.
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

### Perl forms (2026-12)

```strada
push @list, $x;                          # list operators without parentheses:
say "total: ", $n;                       # print say printf sprintf join push
my str $csv = join ",", @fields;         # unshift splice die warn split reverse
die "cannot continue\n" unless $ok;
say $fh "to a handle";  print STDERR "to stderr\n";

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

## Several CPU Cores (Parallel::Fork)

Threads take turns under a lock; child processes compute at the same time.

```strada
use Parallel::Fork;
my @out = Parallel::Fork::map(func ($x) { return work($x); }, \@items);  # input order
my $job = Parallel::Fork::start(func () {
    while (my $m = Parallel::Fork::recv()) { Parallel::Fork::send(work($m)); }
    return "done";
});
$job->send($item);  my $r = $job->recv();  # messages while it runs
say($job->result());                       # ends the worker's loop, waits
```

## Event Loop and Green Tasks (Async::Loop)

```strada
use lib "lib";
use Async::Loop;
use Async::Task;

my scalar $loop = Async::Loop::new();      # epoll (Linux) / poll (elsewhere)
$loop->spawn(fn () {                        # green task: blocking-looking code
    my scalar $conn = Async::Task::accept($listener);
    my str $line = Async::Task::readline($conn, 5000);   # 5s timeout
    my str $cmd  = Async::Task::readline($conn, 5000, 1024); # + at most 1024 bytes
    Async::Task::send($conn, "ok\n");
    core::socket_close($conn);
});
$loop->watch($fd, "r", fn (int $fd, str $mask) { ... }); # callback style
$loop->timer_after(250, fn () { ... });
$loop->run();

# TLS over tasks; try/catch works inside tasks (incl. across suspensions)
use Async::TaskSSL;
my scalar $h = Async::TaskSSL::connect("example.com", 443);
```

See `docs/EVENT_LOOP.md` for the full API, task rules, and caveats.

## Formatter, linter, language server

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

## Modules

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

### Using modules

```strada
# Using modules (compile-time source inclusion)
use lib "lib";                # so Math/Utils.strada (or Math/Utils.sm) is found
use Math::Utils;              # then call Math::Utils::add(1, 2)
use Math::Utils qw(add multiply);  # import list accepted; calls stay qualified

# In lib/Math/Utils.strada
package Math::Utils;
version "1.0.0";              # Optional version declaration

func add(int $a, int $b) int {
    return $a + $b;
}

# Library Import Options
use lib "lib";

# Plain `use` (most common): finds Foo.strada in lib paths. If a fresh
# sibling Foo.o or Foo.so exists (mtime ≥ source), uses that as an
# implicit import_object / import_lib — no source re-inlining. Stale
# artifacts fall back to source compilation automatically.
use JSON;

# Explicit forms (still supported; useful when no .strada is shipped):
import_lib "JSON.so";              # Loads lib/JSON.so at runtime via dlopen
import_object "MathLib.o";         # Statically links lib/MathLib.o
import_archive "FullLib.a";        # Statically links lib/FullLib.a (bundled runtime)

# Implicit imports from the strada CLI: pass .o or .a directly. The
# driver runs nm to tell Strada modules apart from plain extern-C blobs
# and forwards Strada modules to stradac as implicit import_object/archive.
#   strada main.strada MathLib.o sqlite_helper.o
```

**Library Import Comparison:**

| Statement | File | Linking | Use Case |
|-----------|------|---------|----------|
| `use Foo` | auto | Compile time (.o/.so detected) or source inlining | Default for Strada modules — fast `make`-style separate compilation |
| `import_lib "X.so"` | .so | Runtime (dlopen) | Plugins, optional features |
| `import_object "X.o"` | .o | Compile time | Single-file static linking |
| `import_archive "X.a"` | .a | Compile time | Multi-file archives with bundled runtime |

**Producing reusable artifacts:**

```bash
# Module-only .o (recommended for libraries; just this file's symbols).
# Programs that `use Foo;` auto-detect Foo.o sitting next to Foo.strada.
strada -M lib/Foo.strada           # -> lib/Foo.o

# Recursive: precompile every .strada under a tree.
strada -M src/

# Bundled .o that also embeds all transitively `use`d module code (legacy).
strada --object-full lib/Foo.strada -o Foo.o

# Shared library (runtime dlopen target). The .so embeds its extern-C deps.
strada --shared lib/Foo.strada -o Foo.so
```

A file compiled with `-M` must name every module it calls: `use Other;`
(or `use Other ();`, which skips its `import`), also when a module it uses
already uses `Other`. For a function that only the loading program
defines, declare it: `extern func Other::f(scalar $r, hash %opts) str;`.
A call to an undeclared `Other::f` compiles with a warning and passes its
arguments as written (no packing of lists or `name => value` pairs, no
default values). The same call works when the program is compiled as a
whole, so the warning is the only sign.

**Declaring extern-C link dependencies:**

A module that calls into C libraries (e.g. `libmysqlclient`) advertises them with
`link_lib` so consumers of the precompiled `.o` get the right `-l<name>` automatically:

```strada
package DBI;

#ifdef HAVE_SQLITE3
link_lib "sqlite3";
#endif
#ifdef HAVE_MYSQL
link_lib "mysqlclient";
#endif

# ... rest of the module
```

`link_lib` declarations are embedded in `__strada_export_info`, so when another
program says `use DBI;` and the compiler auto-detects `DBI.o`, the linker
arguments propagate to the final binary without the user passing `-l` flags.

## Object-Oriented Programming

```strada
# Package declaration - functions are auto-prefixed with PackageName_
package Dog;
inherit Animal;

# This becomes Dog_new automatically
func new(str $name) scalar {
    my hash %self = ();
    $self{"name"} = $name;
    return bless(\%self, "Dog");
}

# This becomes Dog_speak automatically - also auto-registered for OOP dispatch
func speak(scalar $self) void {
    say($self->{"name"} . " says: Woof!");
}

# Usage
my scalar $dog = Dog::new("Rex");  # Calls Dog_new
$dog->speak();                      # Calls Dog_speak via method dispatch

# Multiple inheritance
package Duck;
inherit Animal, Flyable, Swimmable;

# Manual naming also works
func Dog_bark(scalar $self) scalar {
    say("Bark!");
}

# Method (takes $self as first param)
func Dog_speak(scalar $self) void {
    say($self->{"name"} . " says: Woof!");
}

# No-parens style — shift extracts $self from @_
func Dog_describe {
    my $self = shift;
    say("I am " . $self->{"name"});
}

# SUPER:: call to parent method
func Dog_greet(scalar $self) str {
    my str $base = SUPER::greet($self);  # Call Animal's greet
    return $base . " - Woof!";
}

# DESTROY destructor (called when object freed)
func Dog_DESTROY(scalar $self) void {
    say("Dog destroyed");
    SUPER::DESTROY($self);  # Chain to parent destructor
}

# Usage
my scalar $dog = Dog_new("Rex");
Dog_speak($dog);

# Check type (function style)
if (isa($dog, "Dog")) { ... }
if (isa($dog, "Animal")) { ... }  # Follows inheritance

# UNIVERSAL methods (method style)
if ($dog->isa("Animal")) { ... }  # Same as isa($dog, "Animal")
if ($dog->can("speak")) { ... }   # Check if method exists

# Get blessed package
my str $pkg = core::blessed($dog);  # "Dog" (bare blessed() is a legacy alias)

# Current package
say(__PACKAGE__);                 # Name of the package this code is written in

# Call function in current package (compile-time resolution)
::helper("arg");                  # Preferred shorthand
.::helper("arg");                 # Alternate shorthand
__PACKAGE__::helper("arg");       # Explicit form
# All three resolve to PackageName_helper("arg") at compile time

# Runtime package control (for multi-package files)
core::inherit("Dog", "Animal");   # Explicit child and parent
core::inherit("Duck", "Flyable"); # Multiple inheritance

# Operator overloading
package Vector;
use overload
    "+" => "add",           # $a + $b calls Vector::add($self, $other, $reversed)
    "-" => "sub",
    '""' => "to_str",       # String interpolation calls Vector::to_str($self)
    "==" => "num_eq",
    "<=>" => "compare",
    "neg" => "negate";      # Unary minus: -$v calls Vector::negate($self)

# Binary handler: func add(scalar $self, scalar $other, int $reversed) scalar
# Unary handler:  func negate(scalar $self) scalar
# Stringify:      func to_str(scalar $self) str
```

**OOP Functions:**

| Function | Description |
|----------|-------------|
| `bless(\%h, "Pkg")` | Associate hash ref with package |
| `core::blessed($obj)` | Get package name (or empty) |
| `isa($obj, "Pkg")` | Check type (follows inheritance) |
| `$obj->isa("Pkg")` | Method-style type check (UNIVERSAL) |
| `can($obj, "method")` | Check if method exists |
| `$obj->can("method")` | Method-style capability check (UNIVERSAL) |
| `inherit Parent;` | Single inheritance (statement) |
| `inherit A, B, C;` | Multiple inheritance (statement) |
| `inherit("Child", "Parent")` | Explicit inheritance (function) |
| `SUPER::method($self, ...)` | Call parent method |
| `Pkg_DESTROY($self)` | Destructor (auto-called on free) |
| `Pkg_AUTOLOAD($self, $method, ...@args)` | Fallback for undefined method calls |
| `$obj->$method()` | Dynamic method dispatch (name from variable) |
| `use overload "+" => "add", ...;` | Operator overloading for a package |
| `set_package("Pkg")` | Set current package |
| `__PACKAGE__` | Name of the package the code is written in |
| `::func()` | Call func in current package (compile-time) |
| `.::func()` | Alternate syntax for above |
| `__PACKAGE__::func()` | Explicit form of above |

## Moose-Style Declarative OOP

Strada supports Moose-inspired declarative OOP with `has`, `extends`, `with`, and method modifiers.

```strada
# Attribute declarations
package Person;
has ro str $name (required);          # Read-only, required in constructor
has rw int $age = 0;                  # Read/write, default value
has rw str $nickname;                 # Read/write, no default (undef)
has ro str $id (lazy, builder => "_build_id");  # Computed by $self->_build_id() on first read

# Inheritance
package Employee;
extends Person;                       # Inherits all Person attrs + methods
has ro str $company (required);

# Role composition (same as extends)
package Auditable;
has rw str $audit_log;

package Account;
extends Person;
with Auditable;                       # Compose role (alias for inherit)

# Method modifiers
before "save" func(scalar $self) void {
    say("about to save");             # Runs before save()
}

after "save" func(scalar $self) void {
    say("saved successfully");        # Runs after save()
}

around "validate" func(scalar $orig, scalar $self, scalar ...@args) scalar {
    say("pre-check");
    my scalar $result = $orig->($self, ...@args);  # Call original
    say("post-check");
    return $result;
}
```

**`has` options:**

| Syntax | Description |
|--------|-------------|
| `has ro type $name;` | Read-only attribute (getter only) |
| `has rw type $name;` | Read/write attribute (getter + `set_NAME()` setter) |
| `has ro type $name = VALUE;` | Default value |
| `has ro type $name (required);` | Required: the constructor throws `Missing required attribute 'name' for Pkg::new` if it is omitted |
| `has ro type $name (lazy, builder => "method");` | The builder method is called on first read while the attribute is unset; the result is stored |

**Auto-generated constructor:** `Package::new("name", "value", "age", 42)` or `Package::new(name => "value", age => 42)`

Named arguments: keys and values alternate in the argument list (in a call, `=>` is a plain comma). Child constructors include parent attributes from the `extends` chain.

**Generated accessor methods:**

| Declaration | Generated |
|-------------|-----------|
| `has ro str $name;` | `$obj->name()` getter |
| `has rw int $age;` | `$obj->age()` getter, `$obj->set_age($val)` setter |

## Common Functions

| Function | Description |
|----------|-------------|
| `say($x)` | Print with newline |
| `print($x)` | Print without newline |
| `defined($x)` | Check if defined |
| `typeof($x)` | Get type name |
| `core::dumper($x)` | Debug dump (bare `dumper` is a legacy alias) |
| `die($msg)` | Exit with error |
| `exit($code)` | Exit program |

## Built-in Functions by Category

### Core Functions (no namespace)

**Output:** `say`, `print`, `printf`, `warn`, `die`, `select`

**Arrays:** `push`, `pop`, `shift`, `unshift`, `size`, `splice`, `map`, `grep`, `sort`

**Hashes:** `keys`, `values`, `exists`, `delete`, `each`, `tie`, `untie`, `tied`

**Strings:** `length`, `substr`, `index`, `rindex`, `uc`, `lc`, `trim`, `chomp`, `chop`, `join`, `split`, `chr`, `ord`

**`$_` default:** `chomp`, `uc`, `lc`, `length`, `ucfirst`, `lcfirst`, `trim`, `defined`, `ref`, `chr`, `ord`, `say`, `print`, `chop` all default to `$_` when called with no arguments.

**Regex:** `re::match`, `re::replace`, `re::replace_all`, `re::capture`, `re::captures`, `re::named_captures` (bare `match`/`replace`/... still work as legacy aliases)

**Literal string replace:** `str::replace` (all occurrences), `str::replace_first`

**StringBuilder:** `sb::new`, `sb::append`, `sb::to_string`, `sb::length`, `sb::clear`, `sb::free`

**Refs:** `reftype`, `core::is_ref`, `core::refto`, `core::deref`, `core::refcount` (bare spellings are legacy aliases)

**OOP:** `bless`, `isa`, `can`, `core::blessed`, `core::inherit`, `core::set_package`

**Types:** `defined`, `typeof`, `cast_int`, `cast_num`, `cast_str`

**Exceptions:** `try`/`catch`, `throw`

**Scoping:** `local`

**Control Flow:** `goto`, `last`, `next`, `redo`, `last LABEL`, `next LABEL`, `redo LABEL`, `unless`, `until`, statement modifiers (`if`/`unless`/`while`/`until`), `exit`

### core:: / sys:: Namespace Functions

All `sys::` functions can also be called via the `core::` prefix (preferred). For example, `sys::open()` and `core::open()` are identical.

**Files:** `core::open`, `core::open_str`, `core::str_from_fh`, `core::close`, `core::readline`, `core::slurp`, `core::spew`, `core::seek`, `core::tell`, `core::flush`, `core::autoflush`, `core::file_exists`, `core::file_mtime`, `core::stat`

**Process:** `core::sleep`, `core::usleep`, `core::fork`, `core::wait`, `core::waitpid`, `core::getpid`, `core::getppid`, `core::system`, `core::exec`, `core::signal`, `core::exit`

**Process Name:** `core::setprocname`, `core::getprocname`, `core::setproctitle`, `core::getproctitle`

**IPC:** `core::pipe`, `core::dup2`, `core::close_fd`, `core::read_fd`, `core::write_fd`, `core::read_all_fd`

**Time:** `core::time`, `core::localtime`, `core::strftime`, `core::gettimeofday`, `core::hires_time`

**Environment:** `core::getenv`, `core::setenv`, `core::unsetenv`, `core::environ` (hash of all)

**System:** `core::uname` (hash), `core::nproc`, `core::gethostname`, `core::uuid`, `core::crc32`

**Sockets:** `core::socket_server`, `core::socket_client`, `core::socket_accept`, `core::socket_send`, `core::socket_recv`, `core::socket_close`

**FFI:** `core::dl_open`, `core::dl_sym`, `core::dl_close`, `core::dl_call_int`, `core::dl_call_num`, `core::dl_call_str`, `core::dl_call_void`, `core::dl_call_int_sv`, `core::dl_call_str_sv`, `core::dl_call_void_sv`, `core::dl_error`

**Directory:** `core::readdir`, `core::readdir_full`, `core::opendir`, `core::readdir_next`, `core::closedir`, `core::is_dir`, `core::is_file`

**Terminal:** `core::term_enable_raw`, `core::term_disable_raw`, `core::term_rows`, `core::term_cols`, `core::read_byte`

**Conversion:** `core::atoi`, `core::atof`

**Binary/Bytes:** `core::byte` (single raw byte — byte-oriented `chr`), `core::ord_byte`, `core::get_byte`, `core::set_byte`, `core::byte_length`, `core::byte_substr`, `core::pack`, `core::unpack`

**Introspection:** `core::caller`, `core::stack_trace`

### math:: Namespace Functions

**Math:** `math::sin`, `math::cos`, `math::tan`, `math::sqrt`, `math::pow`, `math::abs`, `math::floor`, `math::ceil`, `math::log`, `math::exp`, `math::rand`

## Process Control

```strada
# Sleep
core::sleep(2);                    # 2 seconds
core::usleep(500000);              # 500ms

# Fork
my int $pid = core::fork();
if ($pid == 0) {
    # child
    core::exit(0);
} else {
    core::wait();
}

# Process info
my int $pid = core::getpid();
my int $ppid = core::getppid();

# Run commands
my int $status = core::system("ls -la");
core::exec("new_program");         # Replace process

# Process name/title
core::setprocname("myworker");
core::setproctitle("myapp: working");
my str $name = core::getprocname();
my str $title = core::getproctitle();
```

## Signal Handling

```strada
# Set signal handler
func my_handler(int $sig) void {
    say("Caught signal: " . $sig);
}
core::signal("INT", \&my_handler);    # Ctrl+C
core::signal("USR1", \&my_handler);   # User signal 1

# Special actions
core::signal("PIPE", "IGNORE");       # Ignore signal
core::signal("INT", "DEFAULT");       # Restore default behavior

# Supported signals: INT, TERM, HUP, QUIT, USR1, USR2,
#                    ALRM, PIPE, CHLD, CONT, STOP, TSTP
```

## Inter-Process Communication

```strada
# Create pipe
my scalar $pipe = core::pipe();
my int $read_fd = $pipe->[0];
my int $write_fd = $pipe->[1];

# Read/write
core::write_fd($write_fd, "data\n");
my str $data = core::read_fd($read_fd, 1024);
my str $all = core::read_all_fd($read_fd);

# Close and redirect
core::close_fd($fd);
core::dup2($old_fd, $new_fd);

# Fork + pipe pattern
my scalar $pipe = core::pipe();
my int $pid = core::fork();
if ($pid == 0) {
    core::close_fd($pipe->[0]);
    core::write_fd($pipe->[1], "Hello");
    core::exit(0);
} else {
    core::close_fd($pipe->[1]);
    my str $msg = core::read_all_fd($pipe->[0]);
    core::wait();
}
```

## Time Functions

```strada
# Basic time
my int $now = core::time();
core::sleep(2);                    # seconds
core::usleep(500000);              # microseconds

# Convert to local time hash
my scalar $t = core::localtime($now);
say($t->{"hour"} . ":" . $t->{"min"});

# Format time
my str $fmt = core::strftime("%Y-%m-%d %H:%M:%S", $t);
say(core::ctime($now));            # Human readable

# High-resolution time
my num $hires = core::hires_time();
my scalar $tv = core::gettimeofday();  # {sec, usec}
core::nanosleep(1000000);              # nanoseconds

# Measure elapsed time
my scalar $start = core::gettimeofday();
# ... work ...
my scalar $end = core::gettimeofday();
my num $elapsed = core::tv_interval($start, $end);
```

## Foreign Function Interface (FFI)

```strada
# Load shared library
my int $lib = core::dl_open("libm.so.6");
my int $fn = core::dl_sym($lib, "sqrt");

# Basic FFI - args converted to C types (int64_t, double)
my num $result = core::dl_call_num($fn, [16.0]);  # sqrt(16) = 4
my int $ival = core::dl_call_int($fn, [a, b]);    # up to 5 args
core::dl_call_void($fn, [args]);                   # no return

# Enhanced FFI (_sv) - args passed as StradaValue*
# Use for C libs that accept StradaValue* and extract values
my int $result = core::dl_call_int_sv($fn, [$str, $int]);
my str $sval = core::dl_call_str_sv($fn, [args]);
core::dl_call_void_sv($fn, [args]);

# Pass pointers (for output params)
my int $x = 10;
my int $ptr = core::int_ptr(\$x);
core::dl_call_void($inc_fn, [$ptr]);  # modifies $x

# Pointer functions
my int $ptr = core::int_ptr(\$x);     # pointer to int
my int $ptr = core::num_ptr(\$n);     # pointer to num
my int $val = core::ptr_deref_int($ptr);
core::ptr_set_int($ptr, 42);

# Error handling
my str $err = core::dl_error();

# Close library
core::dl_close($lib);
```

**Writing C libs for _sv FFI:**
```c
#include "strada_runtime.h"
int64_t my_func(StradaValue *str_sv, StradaValue *int_sv) {
    const char *s = strada_to_str(str_sv);
    int64_t n = strada_to_int(int_sv);
    // ...
}
```
Build with: `gcc -shared -fPIC -o lib.so mylib.c -Iruntime`

## Raw C Code Blocks

```strada
# Embed raw C code directly
__C__ {
    printf("Hello from C!\n");
    int x = 42;
    printf("x = %d\n", x);
}

# Access Strada variables (they're StradaValue*)
my int $val = 10;
__C__ {
    long long v = strada_to_int(val);  // handles tagged integers transparently
    printf("val = %lld\n", v);
    strada_decref(val);                // safe on tagged ints (no-op)
    val = strada_new_int(v * 2);       // returns tagged pointer (no heap alloc)
}
say($val);  # 20
```

Key functions: `strada_to_int()`, `strada_to_str()`, `strada_new_int()`, `strada_new_str()`, `strada_decref()`, `strada_incref()`

**Tagged integers**: Integer values are encoded directly in pointers (low bit set) with zero heap allocation. Always use `strada_to_int()` to extract -- never dereference the pointer directly to read integer fields.

## Calling Strada from C

```bash
# 1. Compile Strada to C (no main function)
./stradac mylib.strada mylib.c

# 2. Link with C program
gcc -o prog main.c mylib.c runtime/strada_runtime.c \
    -Iruntime -ldl -lm
```

```c
// In C: call Strada functions
#include "strada_runtime.h"

StradaValue *ARGV = NULL, *ARGC = NULL;
StradaValue* add(StradaValue*, StradaValue*);

int main(int argc, char **argv) {
    StradaValue *r = add(strada_new_int(5), strada_new_int(3));
    printf("%ld\n", strada_to_int(r));
}
```

## Perl Integration

### Calling Perl from Strada

```strada
use lib "lib";
use perl5;

perl5::init();                                  # Initialize Perl
my str $r = perl5::eval("2 + 2");               # Evaluate expression
perl5::run("sub greet { return 'Hi ' . shift }"); # Define sub
my str $g = perl5::call("greet", "World");       # Call sub (single string arg)
perl5::use_module("JSON");                      # Load CPAN module
perl5::set_var("$x", "value");                  # Set variable
my str $v = perl5::get_var("$x");               # Get variable
my str $e = perl5::get_error();                 # Get $@ error
perl5::shutdown();                              # Cleanup
```

Build first: `cd lib/perl5 && make`

### Calling Strada from Perl

```perl
use Strada;

# Load compiled Strada shared library
my $lib = Strada::Library->new('./libmylib.so');

# Call functions (package__function naming)
my $sum = $lib->call('mylib__add', 10, 20);
my $arr = $lib->call('mylib__get_data');  # Returns arrayref
my $hash = $lib->call('mylib__get_info'); # Returns hashref

$lib->unload();
```

Create shared library:
```bash
./stradac mylib.strada mylib.c
gcc -shared -fPIC -rdynamic -o libmylib.so mylib.c \
    runtime/strada_runtime.c -Iruntime -ldl -lm
```

Build Perl module: `cd perl/Strada && perl Makefile.PL && make`

See `docs/PERL_INTEGRATION.md` for full documentation.
