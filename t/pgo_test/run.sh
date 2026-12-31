#!/usr/bin/env bash
# strada --pgo-record DIR / --pgo-use DIR: the recording program writes a
# profile (at its end, and when a signal stops it), the program built from it
# gives the same output, and wrong uses are errors.
cd "$(dirname "$0")/../.." || exit 1
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
fail=0
ok() { echo "ok - $1"; }
bad() { echo "not ok - $1"; fail=1; }
if ${CC:-gcc} --version 2>/dev/null | grep -qi clang; then echo "skip: needs gcc"; exit 0; fi

cat > "$W/p.strada" <<'P'
func work(int $n) str {
    my %h = (); my str $s = "";
    for (my int $i = 0; $i < $n; $i++) { $h{"k" . ($i % 50)} += $i; $s .= "ab" if $i % 3 == 0; }
    return length($s) . " " . $h{"k7"} . " " . join(",", map { $_ * 2; } (1, 2, 3));
}
func main(int $argc, array @argv) int {
    say(work(20000));
    if ($argc > 1) { core::flush(STDOUT); while (1) { core::usleep(20000); } }
    return 0;
}
P

./strada -O0 -o "$W/plain" "$W/p.strada" > "$W/log" 2>&1; want=$("$W/plain"); [ -n "$want" ] || { bad "the ordinary build"; exit 1; }

./strada --pgo-use "$W/none" -o "$W/x" "$W/p.strada" > "$W/log" 2>&1 && bad "a missing profile is an error" || { grep -q 'no profile in' "$W/log" && ok "a missing profile is an error" || bad "the message about a missing profile"; }
./strada --pgo-record "$W/prof" --shared -o "$W/x.so" "$W/p.strada" > "$W/log" 2>&1 && bad "libraries are refused" || { grep -q 'is for programs' "$W/log" && ok "libraries are refused" || bad "the message about libraries"; }

./strada -O0 --pgo-record "$W/prof" -o "$W/rec" "$W/p.strada" > "$W/log" 2>&1 || { cat "$W/log"; bad "the recording build"; exit 1; }
[ "$("$W/rec")" = "$want" ] && ok "the recording program runs" || bad "the recording program's output"
[ "$(ls "$W/prof" | grep -c gcda)" -eq 2 ] && ok "a profile for the program and the runtime" || bad "profile files: $(ls "$W/prof")"

rm -f "$W"/prof/*.gcda
"$W/rec" serve > "$W/out" & pid=$!
for i in $(seq 100); do [ -s "$W/out" ] && break; sleep 0.05; done
kill -TERM $pid; wait $pid; rc=$?
[ $rc -eq 143 ] && [ "$(ls "$W/prof" | grep -c gcda)" -eq 2 ] && ok "stopped by a signal it still writes the profile" || bad "stopped by a signal: status $rc, $(ls "$W/prof")"

./strada -O0 --pgo-use "$W/prof" -o "$W/fast" "$W/p.strada" > "$W/log" 2>&1 || { cat "$W/log"; bad "the build by the profile"; exit 1; }
[ "$("$W/fast")" = "$want" ] && ok "the program built by the profile gives the same" || bad "output: $("$W/fast")"
grep -qi 'warning' "$W/log" && { cat "$W/log"; bad "warnings"; } || ok "no warnings"
strings -a "$W/fast" 2>/dev/null | grep -q '__gcov_dump' && bad "the fast program still records" || ok "the fast program does not record"
exit $fail
