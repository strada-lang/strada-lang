#!/bin/bash
# Random programs (gen.py) that move objects with a DESTROY between variables,
# parameters, results, containers, closures, globals and exceptions, run under a
# checking interpreter (build.sh, without -DVM_DZ_FORCE) with the JIT on and off.
#   fuzz.sh BINARY FROM TO [WORKDIR]      (from the repository root)
# Reports: a VM_DZ_VERIFY abort (an object destroyed while still reachable, or a heap
# count below the heap's), any other failure, and a program that ends with fewer objects
# destroyed than made in the VM but not when compiled (a DESTROY that is late).
bin=$1; from=$2; to=$3; work=${4:-/tmp/dz_fuzz_$$}
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$work"
bad=0; late=0; n=0
for seed in $(seq $from $to); do
  f=$work/p.strada
  python3 "$here/gen.py" $seed > $f
  n=$((n+1))
  ref=""
  for m in "" "--no-jit"; do
    out=$(timeout 60 $bin $m $f 2>&1); rc=$?
    last=$(printf '%s\n' "$out" | tail -1)
    if printf '%s' "$out" | grep -q "VM_DZ_VERIFY"; then bad=$((bad+1)); echo "VERIFY seed $seed [$m]: $(printf '%s' "$out" | grep -m1 VM_DZ_VERIFY)"; cp $f $work/fail_$seed.strada; continue; fi
    if [ $rc -ne 0 ]; then
      # an uncaught exception is a legitimate end (the generator throws objects)
      case "$out" in *"Uncaught exception"*) ;; *) bad=$((bad+1)); echo "RC=$rc seed $seed [$m]: $last"; cp $f $work/fail_$seed.strada;; esac
      continue
    fi
    made=$(printf '%s' "$last" | sed -n 's/^made \([0-9]*\) destroyed \([0-9]*\)$/\1/p'); des=$(printf '%s' "$last" | sed -n 's/^made \([0-9]*\) destroyed \([0-9]*\)$/\2/p')
    if [ -z "$made" ]; then bad=$((bad+1)); echo "ODD seed $seed [$m]: $last"; continue; fi
    if [ "$made" != "$des" ]; then
      if [ -z "$ref" ]; then ./strada -O0 -o $work/p_c $f >/dev/null 2>&1; ref=$(timeout 60 $work/p_c 2>&1 | tail -1); fi
      if [ "$ref" != "$last" ]; then late=$((late+1)); echo "LATE seed $seed [$m]: vm '$last' compiled '$ref'"; cp $f $work/late_$seed.strada; fi
    fi
  done
done
echo "seeds $from..$to: $n programs, $bad failures, $late differ from compiled"
