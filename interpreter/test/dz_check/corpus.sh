#!/bin/sh
# Run programs under a checking interpreter (build.sh) and report VM_DZ_VERIFY aborts
# and crashes. Output is not compared: the ordinary suites do that.
#   corpus.sh BINARY "FLAGS" file.strada...
# Typical use, from the repository root, once per binary with FLAGS "" and "--no-jit":
#   interpreter/test/dz_check/corpus.sh BIN "" interpreter/test/*.strada examples/*.strada t/bugfix_tests/*.strada
# One program ends in a crash on purpose (with the JIT) and is not a finding:
# t/bugfix_tests/stack_overflow.strada (it turns the recursion limit off and
# recurses for ever; the compiled program dies the same way).
bin=$1; flags=$2; shift 2
n=0; bad=0
for f in "$@"; do
  n=$((n+1))
  out=$(timeout 20 $bin $flags "$f" </dev/null 2>&1); rc=$?
  v=$(printf '%s' "$out" | grep -a -m1 -A1 "VM_DZ_VERIFY")
  if [ -n "$v" ]; then bad=$((bad+1)); echo "FAIL $f: $v"; fi
  case $rc in 134|139|136|135) echo "CRASH($rc) $f";; esac
done
echo "ran $n, verify failures $bad"
