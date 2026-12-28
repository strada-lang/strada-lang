#!/bin/bash
# Source file extensions: NAME.strada (either), NAME.sa (a program), NAME.sm (a module)
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
S="$ROOT/strada"; VM="$ROOT/interpreter/strada-interp"
W="$(mktemp -d "${TMPDIR:-/tmp}/strada_ext.XXXXXX")"
trap 'rm -rf "$W"' EXIT
cd "$W" || exit 1
unset STRADA_USE_ARTIFACTS
bad=0
ok() { if [ "$2" = "$3" ]; then echo "ok: $1"; else echo "FAIL: $1: got '$2', expected '$3'"; bad=1; fi; }
has() { case "$2" in *"$3"*) echo "ok: $1" ;; *) echo "FAIL: $1: no '$3' in: $(echo "$2" | head -4)"; bad=1 ;; esac; }

mkdir -p lib/Deep lib2 dup prog mods
printf 'package Greet;\nfunc hi(str $n) str { return "hi " . $n; }\n' > lib/Greet.sm
printf 'package Deep::Leaf;\nuse Greet;\nfunc v() str { return Greet::hi("leaf"); }\n' > lib/Deep/Leaf.sm
printf 'package Old;\nfunc v() str { return "old"; }\n' > lib/Old.strada
printf 'package Old;\nfunc v() str { return "wrong one"; }\n' > lib2/Old.sm
printf 'use lib "lib";\nuse lib "lib2";\nuse Greet;\nuse Deep::Leaf;\nuse Old;\nfunc main() int { say(Greet::hi("a") . "," . Deep::Leaf::v() . "," . Old::v()); return 0; }\n' > app.sa
WANT="hi a,hi leaf,old"

out=$("$S" -O0 app.sa 2>&1); ok "a program NAME.sa compiles without a message" "$out" ""
ok "it is built as NAME" "$(./app 2>&1)" "$WANT"
ok "strada -r" "$("$S" -O0 -r app.sa 2>&1 | tail -1)" "$WANT"
ok "strada --check" "$("$S" --check app.sa 2>&1; echo $?)" "0"
[ -x "$VM" ] && ok "in the interpreter" "$("$VM" app.sa 2>&1)" "$WANT"

"$S" -M -O0 lib/Greet.sm > m.log 2>&1; ok "strada -M NAME.sm makes NAME.o" "$(ls lib/Greet.o 2>&1)" "lib/Greet.o"
"$S" -M -O0 lib > m.log 2>&1; ok "strada -M DIR compiles .sm and .strada" "$(ls lib/*.o lib/Deep/*.o | tr '\n' ' ')" "lib/Deep/Leaf.o lib/Greet.o lib/Old.o "
rm -f app; "$S" -O0 app.sa; ok "a program linked with those objects" "$(./app 2>&1)" "$WANT"
"$S" -O0 -c -o app2 app.sa > /dev/null 2>&1
has "the object of a .sm module is used" "$(cat app2.c 2>/dev/null)" "Greet.o"
python3 -c "import time; time.sleep(1.1)" 2>/dev/null || sleep 2
printf 'package Greet;\nfunc hi(str $n) str { return "new " . $n; }\n' > lib/Greet.sm
"$S" -O0 app.sa; has "a changed .sm is read again" "$(./app 2>&1)" "new a,"
"$S" --shared -O0 lib/Greet.sm > /dev/null 2>&1; ok "strada --shared NAME.sm makes NAME.so" "$(ls Greet.so 2>&1)" "Greet.so"

# NAME.sa and NAME.sm side by side, both with a hook on the same method
printf 'package K;\nfunc new() scalar { my hash %%h = (); return bless(\\%%h, "K"); }\nfunc m(scalar $s) void { say("m"); }\nbefore "m" func (scalar $s) void { say("module"); }\n' > prog/tool.sm
printf 'use lib "prog";\nuse tool;\npackage K;\nbefore "m" func (scalar $s) void { say("program"); }\npackage main;\nfunc main() int { my scalar $k = K::new(); $k->m(); return 0; }\n' > prog/tool.sa
has "NAME.sa uses NAME.sm" "$("$S" -O0 -r prog/tool.sa 2>&1 | sort | tr '\n' ' ')" "m module program"

# the tools (built by `make tools`)
if [ -x "$ROOT/tools/stradadoc" ]; then
    printf '=head1 NAME\n\nShort::Doc - kept in a .sm file\n\n=cut\npackage Short::Doc;\n' > d.sm
    mkdir -p lib/Short; mv d.sm lib/Short/Doc.sm
    has "stradadoc finds NAME.sm" "$(STRADA_LIB="$W/lib" "$ROOT/tools/stradadoc" Short::Doc 2>&1)" "kept in a .sm file"
fi
if [ -x "$ROOT/tools/pacco" ] && command -v git > /dev/null; then
    mkdir -p pk/lib pk/t
    printf 'package Pk;\nfunc v() int { return 7; }\n' > pk/lib/Pk.sm
    printf 'use Pk;\nfunc main() int { return Pk::v() - 7; }\n' > pk/t/basic.sa
    printf '[package]\nname = "pk"\nversion = "0.1.0"\ndescription = "x"\nlicense = "MIT"\n' > pk/pacco.toml
    echo x > pk/LICENSE; echo x > pk/README.md
    out=$(cd pk && PATH="$ROOT:$PATH" "$ROOT/tools/pacco" check 2>&1)
    has "pacco runs t/NAME.sa" "$out" "test    t/basic.sa"
    has "pacco takes lib/NAME.sm" "$out" "is a good package: Pk"
fi

# mistakes
printf 'package D;\nfunc v() int { return 1; }\n' > dup/D.sm; cp dup/D.sm dup/D.strada
printf 'use lib "dup";\nuse D;\nfunc main() int { return D::v(); }\n' > twice.sa
has "the same module twice in one directory" "$("$S" -O0 twice.sa 2>&1)" "module D is there twice: dup/D.strada and dup/D.sm"
[ -x "$VM" ] && has "the same in the interpreter" "$("$VM" twice.sa 2>&1)" "module D is there twice"
has "the same with -M DIR" "$("$S" -M dup 2>&1)" "are the same module"
printf 'package P;\nfunc v() int { return 1; }\n' > mods/P.sa
printf 'use lib "mods";\nuse P;\nfunc main() int { return P::v(); }\n' > usesa.sa
has "use does not take a .sa file" "$("$S" -O0 usesa.sa 2>&1)" "cannot find module P (looked for P.strada and P.sm"
has "two programs on one command line" "$("$S" -O0 app.sa twice.sa 2>&1)" "only one Strada input file"
cp app.sa app.txt; has "another extension" "$("$S" -O0 -o x app.txt 2>&1)" "does not end in .strada, .sa or .sm"
exit $bad
