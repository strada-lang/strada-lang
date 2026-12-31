# Random programs

`gen.py` writes the same random program twice, in Strada and in Perl: functions
of six statements each over a fixed set of variables (scalars, arrays, hashes,
references, package variables, an object), with the state of all of them printed
after every statement. `run.py` runs it compiled, in the VM with and without the
JIT, and in Perl, and prints the first statement of a function where they
differ.

    T=$PWD MODES=x,tx,nbx python3 t/random_programs_test/run.py 5001 5030 20 > out.txt
    python3 t/random_programs_test/show.py out.txt VM,COMP,JIT,ALL
    T=$PWD python3 t/random_programs_test/reduce.py SEED FUNC 20 MODE

Kinds: `VM` the VM is alone against compiled code and Perl, `COMP` compiled code
is, `JIT` the VM differs from itself, `PERL` Strada agrees with itself but not
with Perl, `ALL` everything else. With typed variables (`t` and `x` together)
Perl is left out: its variables do not convert. A fix goes into `cases/` as a
reduced program with its output.

After a change to code generation, the VM compiler or operand order, run a few
hundred functions of a seed range nobody used yet. A run under valgrind
(`strada --no-pool`) finds lifetime mistakes.

`gate.sh` is the full gate's step: a fixed range of seeds, which fails on any
difference that `known.txt` does not list. Look at a new one before adding it
there.

## Differences from Perl that are kept

These show up as `PERL` and are not bugs:

- The value of an assignment, `++` or `?:` used as an operand is the value, not
  the variable (Perl: an alias that later operands can change).
- `(@a, f())` and `(%h, f())` with `f` changing the container: the elements are
  those it had where it is written.
- `one($r->[9])`, `foreach ($h{x})`, `(LIST)[i]`: a missing element is not
  created by passing it on or by looping over it. A nested read
  (`$q->{a}{b}`) does not create `$q->{a}`.
- A closure made in a `foreach` body has the loop variable, not the element.
- `$a[i] ||= X` stores after X has run, at the position the element then has.
- `(1, (($a, $b) x 3))` read as one value is the last element.
- `sort` read as one value is the count (undefined in Perl).
- Numbers and texts made of addresses differ in every run.
