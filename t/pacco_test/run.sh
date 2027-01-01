#!/bin/bash
#
# pacco, the package manager, from end to end: a registry in a directory and
# Git repositories in a scratch directory stand in for GitHub. Offline.
#
# Usage: run.sh        Exits non-zero on any failure; skips without git.

set -u
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
STRADA="$REPO_DIR/strada"
command -v git > /dev/null || { echo "skip: no git"; exit 0; }

W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
export GIT_CONFIG_GLOBAL="$W/gitconfig" GIT_CONFIG_NOSYSTEM=1
git config --global user.name tester
git config --global user.email tester@example.invalid
git config --global init.defaultBranch main

PACCO="$REPO_DIR/tools/pacco"
if [ ! -x "$PACCO" ] || [ "$REPO_DIR/tools/pacco.strada" -nt "$PACCO" ]; then
    # built where the tool finds strada and the library: beside the other tools
    (cd "$REPO_DIR" && "$STRADA" -O0 tools/pacco.strada -o tools/pacco) > "$W/build.log" 2>&1 || { cat "$W/build.log"; exit 1; }
fi
REG="$W/registry"
P() { "$PACCO" --registry "$REG" --cache "$W/cache" "$@"; }

ok=0; bad=0
# want NAME STATUS PATTERN COMMAND...: exit status and a line of the output
want() {
    local name="$1" st="$2" pat="$3"; shift 3
    local out rc
    out="$("$@" 2>&1 < /dev/null)"; rc=$?
    if [ $rc -eq "$st" ] && grep -qE -- "$pat" <<< "$out"; then
        ok=$((ok + 1))
    else
        bad=$((bad + 1))
        echo "not ok - $name (status $rc, wanted $st and /$pat/)"
        sed 's/^/    /' <<< "$out" | head -20
    fi
}
is() { # NAME GOT WANTED
    if [ "$2" == "$3" ]; then ok=$((ok + 1)); else bad=$((bad + 1)); echo "not ok - $1: got '$2', wanted '$3'"; fi
}

mkdir -p "$REG/packages" "$W/up"
(cd "$REG" && git init -q && echo "# test" > README.md && git add . && git commit -qm first)

# pkg NAME VERSION MODULE BODY [DEPENDENCY LINES]: write a package's sources
pkg() {
    local d="$W/src/$1"
    if [ ! -d "$d/.git" ]; then
        git init -q --bare "$W/up/$1.git"
        mkdir -p "$d/lib" "$d/t" && (cd "$d" && git init -q && git remote add origin "file://$W/up/$1.git")
    fi
    printf '[package]\nname = "%s"\nversion = "%s"\ndescription = "The %s thing"\nlicense = "MIT"\nkeywords = ["test", "%s"]\n\n[dependencies]\n%s' \
        "$1" "$2" "$1" "$1" "${5:-}" > "$d/pacco.toml"
    echo "MIT" > "$d/LICENSE"; echo "# $1" > "$d/README.md"
    printf 'package %s;\n\n%s\n' "$3" "$4" > "$d/lib/$3.strada"
    printf 'use lib "lib";\nuse %s;\nfunc main() int { say(%s::name()); return 0; }\n' "$3" "$3" > "$d/t/basic.strada"
    (cd "$d" && git add -A && git commit -qm "$2" && git push -q origin HEAD:main) 2>&1
}
# Take the entry out of the address `pacco publish` prints and accept it, as
# a pull request would
accept() { # NAME
    local url
    url="$(cd "$W/src/$1" && P publish --yes 2> "$W/pub.err" < /dev/null | grep '^https://')"
    [ -n "$url" ] || { cat "$W/pub.err"; return 1; }
    python3 - "$url" "$REG" << 'PY'
import sys, urllib.parse, os
q = urllib.parse.parse_qs(urllib.parse.urlsplit(sys.argv[1]).query)
f = os.path.join(sys.argv[2], q["filename"][0])
os.makedirs(os.path.dirname(f), exist_ok=True)
open(f, "w").write(q["value"][0])
PY
    (cd "$REG" && git add -A && git commit -qm "$1")
}
check_last() { (cd "$REG" && "$PACCO" --cache "$W/cache2" registry-check HEAD~1 "$@"); }

# ---- publishing
pkg base 1.0.0 BaseThing 'func name() str { return "base 1.0"; }'
want "publish asks first" 1 "Say so with --yes" bash -c "cd '$W/src/base' && '$PACCO' --registry '$REG' --cache '$W/cache' publish"
want "publish" 0 "" accept base
want "registry-check accepts it" 0 "^OK base 1.0.0" check_last
want "a new package is for review" 0 "^REVIEW base 1.0.0: a new package" check_last
want "publish again" 1 "is in the registry already" bash -c "cd '$W/src/base' && '$PACCO' --registry '$REG' --cache '$W/cache' publish -y"

pkg user 1.0.0 UserThing 'use BaseThing; func name() str { return "user on " . BaseThing::name(); }' 'base = "1.0"
'
rm -f "$W/src/user/.gitignore"; printf 'pacco_modules\npacco.lock\n' > "$W/src/user/.gitignore"
(cd "$W/src/user" && git add -A && git commit -qm ignore && git push -q origin HEAD:main)
want "publish with a dependency" 0 "" accept user
want "registry-check with a dependency" 0 "^OK user 1.0.0" check_last

# ---- using
mkdir "$W/app"; cd "$W/app" || exit 1
printf 'use UserThing;\nfunc main() int { say(UserThing::name()); return 0; }\n' > app.strada
want "search" 0 "^user +1.0.0 +The user thing" P search thing user
want "search, nothing" 1 "Nothing found" P search zebra
want "info" 0 "Needs: +base 1.0" P info user
want "add" 0 "Installed 2 packages" P add user
is "pacco.toml" "$(cat pacco.toml)" $'[dependencies]\nuser = "1.0"'
want "it compiles" 0 "" "$STRADA" -O0 -L pacco_modules app.strada -o app
is "it runs" "$(./app)" "user on base 1.0"
want "list" 0 "^base +1.0.0" P list
want "verify" 0 "as installed" P verify
want "install again" 0 "Up to date: 2" P install
cp pacco.lock lock1

# ---- a newer version, and the lock
pkg base 1.1.0 BaseThing 'func name() str { return "base 1.1"; }'
want "publish 1.1.0" 0 "" accept base
want "registry-check of an update" 0 "^OK base 1.1.0" check_last
is "an update needs no review" "$(check_last 2>&1 | grep -c REVIEW)" 0
rm -rf pacco_modules
want "install keeps the locked version" 0 "base 1.0.0" P install
is "lock unchanged" "$(cmp pacco.lock lock1 && echo same)" same
want "update" 0 "base 1.1.0" P update
want "update of something unknown" 1 "nope is not installed" P update nope
pkg base 2.0.0 BaseThing 'func name() str { return "base 2"; }'
want "publish 2.0.0" 0 "" accept base
want "update stays below 2" 0 "Up to date" P update
want "add a version that does not fit" 1 "no version of base suits everyone" P add base@2
is "a failed add changes nothing" "$(cat pacco.toml)" $'[dependencies]\nuser = "1.0"'
want "add a version that is not there" 1 "there is no such version" P add base@3.1
want "add an unknown name" 1 "no package 'nope' in the registry" P add nope
want "add a bad name" 1 "neither a package name nor a repository" P add No_Pe

# ---- changed files are not lost
echo "# mine" >> pacco_modules/BaseThing.strada
want "verify sees a change" 1 "changed: BaseThing.strada" P verify
rm pacco.lock
want "install refuses to lose it" 1 "Installing would lose that" P install
want "install --force" 0 "Installed 2 packages" P install --force
want "verify after --force" 0 "as installed" P verify
mkdir other && cd other && mkdir pacco_modules && echo x > pacco_modules/mine && cp ../pacco.toml .
want "a directory of someone else" 1 "was not made by pacco" P install --force
is "and it is still there" "$(cat pacco_modules/mine)" x
cd ..

# ---- comments in pacco.toml survive
printf '# my app\n[dependencies]\nuser = "1.0"   # needed\n\n# end\n[dev-dependencies]\n' > pacco.toml
want "add to an existing file" 0 "Installed 2|Up to date: 2" P add base@1
is "comments survive" "$(cat pacco.toml)" $'# my app\n[dependencies]\nuser = "1.0"   # needed\nbase = "1"\n\n# end\n[dev-dependencies]'
want "remove" 0 "Installed 1 package|Up to date" P remove user
want "remove what is not there" 1 "is not in pacco.toml" P remove user

# ---- straight from a repository
pkg loose 0.3.0 LooseThing 'func name() str { return "loose"; }'
(cd "$W/src/loose" && git tag v0.3.0 && git push -q origin v0.3.0)
want "add from a repository" 0 "was not looked at by anyone" P add "file://$W/up/loose.git"
want "list says so" 0 "loose +0.3.0 .*not in the registry" P list
want "a tag that is not there" 1 "has no tag, branch or commit 'v9'" P add "file://$W/up/loose.git@v9"
# a repository without pacco.toml
mkdir -p "$W/src/plain/lib" && git init -q --bare "$W/up/plain.git"
(cd "$W/src/plain" && git init -q && echo 'package PlainThing; func name() str { return "p"; }' > lib/PlainThing.strada && git add . && git commit -qm x && git push -q "file://$W/up/plain.git" HEAD:main)
git -C "$W/up/plain.git" symbolic-ref HEAD refs/heads/main
want "a repository without pacco.toml" 0 "plain 0.0.0" P add "file://$W/up/plain.git"

# ---- what someone changed behind our back
rm -rf pacco_modules "$W/cache"
(cd "$W/src/loose" && echo '# evil' >> lib/LooseThing.strada && git commit -qam evil && git tag -f v0.3.0 && git push -qf origin v0.3.0 main) 2> /dev/null
P install > "$W/o" 2>&1
is "a moved tag does not change a locked package" "$(grep -c evil pacco_modules/LooseThing.strada)" 0
sed -i 's/^checksum = "sha256:..../checksum = "sha256:0000/' pacco.lock
want "a wrong checksum" 1 "the checksum differs" P install --force

# ---- registry-check refuses
cd "$REG" || exit 1
propose() { # NAME PATTERN: the change in the working tree must be refused with PATTERN
    git add -A; git commit -qm bad
    want "$1" 1 "$2" check_last --no-tests
    git reset -q --hard HEAD~1
}
F=packages/base/2.0.0.toml
sed -i 's/^description = .*/description = "Better"/' $F; propose "changing a published version" "a published version never changes"
git rm -q $F; propose "removing a version" "cannot be removed"
sed 's/^version = .*/version = "1.5.0"/' $F > packages/base/1.5.0.toml; propose "a version without a tag" "has no tag v1.5.0"
rm -rf packages/base2; mkdir packages/base2; sed 's/^name = .*/name = "base2"/' $F > packages/base2/2.0.0.toml; propose "a wrong name" "not what .pacco publish. writes"
mkdir packages/x1; cp $F packages/x1/2.0.0.toml; propose "file and name differ" "does not fit its content"
mkdir -p packages/base/more; echo x > packages/base/more/evil.toml; propose "other files" "package files are packages/NAME/VERSION.toml"
printf 'yanked = "wrong results"\n' > "$W/y"; awk -v y="$(cat "$W/y")" '/^\[dependencies\]/ && !d {print y; d=1} {print} END {if (!d) print y}' $F > "$W/f" && cp "$W/f" $F
git add -A; git commit -qm yank
want "withdrawing a version" 0 "^REVIEW base 2.0.0: withdrawn: wrong results" check_last
cd "$W/app" || exit 1
rm -rf pacco_modules pacco.lock; printf '[dependencies]\nbase = "2"\n' > pacco.toml
want "a withdrawn version is not chosen" 1 "there is no such version" P install

# another package with the same module
pkg copycat 1.0.0 BaseThing 'func name() str { return "mine"; }'
want "a module of another package" 1 "the module BaseThing belongs to the package base" accept copycat
pkg ba-se 1.0.0 Nearly 'func name() str { return "n"; }'
want "a name that is too close" 1 "too close to the package base" accept ba-se
pkg shadow 1.0.0 URI 'func name() str { return "u"; }'
want "a module of the standard library" 1 "the name of a module of Strada itself" accept shadow

# ---- check refuses
cd "$W/src/loose" || exit 1
want "check" 0 "loose 0.3.0 is a good package: LooseThing" P check
echo 'func main() int { return 3; }' > t/fails.strada
want "a failing test" 1 "t/fails.strada failed" P check
want "check --no-tests" 0 "is a good package" P check --no-tests
rm t/fails.strada; echo 'func broken( {' >> lib/LooseThing.strada
want "a module that does not compile" 1 "does not compile" P check
git checkout -q lib; rm LICENSE
want "no license file" 1 "no LICENSE file" P check
git checkout -q LICENSE; sed -i 's/^license.*/licence = "MIT"/' pacco.toml
want "a misspelt entry" 1 "unknown entry 'licence'" P check
git checkout -q pacco.toml
# files that must not be in a package
ln -s /etc/passwd lib/link.txt; git add -A; git commit -qm l; git tag v0.3.1; git push -q origin main v0.3.1
want "a link" 1 "a link or a submodule" bash -c "cd '$W/app' && '$PACCO' --registry '$REG' --cache '$W/cache' add 'file://$W/up/loose.git@v0.3.1'"
git rm -q lib/link.txt; echo x > lib/LooseThing.o; git add -f lib/LooseThing.o; git commit -qm o; git tag v0.3.2; git push -q origin main v0.3.2
want "a compiled file" 1 "compiled files are not allowed" bash -c "cd '$W/app' && '$PACCO' --registry '$REG' --cache '$W/cache' add 'file://$W/up/loose.git@v0.3.2'"

# ---- packages for every program: --user and --system
export HOME="$W/home" XDG_DATA_HOME=""; mkdir -p "$HOME" "$W/any"; cd "$W/any" || exit 1
printf 'use BaseThing;\nfunc main() int { say(BaseThing::name()); return 0; }\n' > g.strada
INTERP="$REPO_DIR/interpreter/strada-interp"
want "nothing for the user yet" 0 "No packages in $HOME/.local/share/strada/site" P list --user
want "not found before" 1 "cannot find module BaseThing" "$STRADA" --check g.strada
want "add --user" 0 "Installed 1 package in $HOME/.local/share/strada/site/pacco_modules" P add base --user
is "the project is untouched" "$(ls)" "g.strada"
want "a program finds it" 0 "" "$STRADA" -O0 -o g g.strada
want "and runs" 0 "" ./g
[ -x "$INTERP" ] && want "strada-interp finds it" 0 "^$(./g)$" "$INTERP" g.strada
[ -x "$INTERP" ] && want "strada-interp --no-site" 1 "cannot find module" "$INTERP" --no-site g.strada
want "strada --no-site" 1 "cannot find module BaseThing" "$STRADA" --no-site --check g.strada
want "list --user" 0 "^base " P list --user
want "verify --user" 0 "All files are as installed" P verify --user
mkdir lib; printf 'package BaseThing;\nfunc name() str { return "of the project"; }\n' > lib/BaseThing.strada
want "the project's module comes first" 0 "" "$STRADA" -O0 -L lib -o g g.strada
is "the project's module" "$(./g)" "of the project"
echo 'package TOML; func parse { return 1; }' > "$HOME/.local/share/strada/site/pacco_modules/TOML.strada"
printf 'use TOML;\nfunc main() int { my $t = TOML::from_toml("a = 1"); say($t->{"a"}); return 0; }\n' > s.strada
"$STRADA" -O0 -o s s.strada > /dev/null 2>&1; is "Strada's library comes first" "$(./s)" "1"
want "a changed file" 1 "added: +TOML.strada" P verify --user
rm "$HOME/.local/share/strada/site/pacco_modules/TOML.strada"
want "remove --user" 0 "." P remove base --user
want "gone" 1 "cannot find module BaseThing" "$STRADA" --check g.strada
want "init --user" 1 "init does not take --user" P init --user
want "both" 2 "not both" P add base --user --system
# --system: a copy of the tool in a prefix of its own
mkdir -p "$W/pre/bin" "$W/pre/lib/strada/lib"; cp "$PACCO" "$W/pre/bin/pacco"
for f in runtime vendor config.sh stradac.id; do [ -e "$REPO_DIR/$f" ] && ln -s "$REPO_DIR/$f" "$W/pre/lib/strada/$f"; done
SP() { "$W/pre/bin/pacco" --registry "$REG" "$@"; }
want "add --system" 0 "Installed 1 package in $W/pre/lib/strada/site/pacco_modules" SP add base --system
want "a program finds the system's" 0 "" env STRADA_HOME="$W/pre/lib/strada" "$STRADA" -O0 -o g2 g.strada
is "the system's mode" "$(stat -c %a "$W/pre/lib/strada/site/pacco_modules/BaseThing.strada")" "644"
if [ -x "$INTERP" ]; then
    # an installed interpreter finds Strada's library and C headers too
    cp "$INTERP" "$W/pre/bin/"; cp "$REPO_DIR"/lib/JSON.strada "$W/pre/lib/strada/lib/"
    printf 'use JSON;\nuse BaseThing;\nfunc main() int { BaseThing::name(); say(JSON::encode([1, "a"])); return 0; }\n' > j.strada
    want "an installed strada-interp" 0 '^\[1,"a"\]$' "$W/pre/bin/strada-interp" j.strada
fi
if [ "$(id -u)" != 0 ]; then
    chmod a-w "$W/pre/lib/strada/site"
    want "no permission" 1 "sudo pacco remove" SP remove base --system
    want "reading needs none" 0 "^base " SP list --system
    chmod u+w "$W/pre/lib/strada/site"
fi

# ---- the Strada a package needs. A tool without strada beside it asks the
# one on the PATH: a stand-in that says what the test wants.
mkdir -p "$W/alone" "$W/fake" "$W/ver"; cp "$PACCO" "$W/alone/pacco"
printf '#!/bin/sh\n[ "$1" = --version ] || exit 1\n[ -n "$SAYS" ] || { echo "error: Unknown option: --version"; exit 1; }\necho "strada $SAYS"\n' > "$W/fake/strada"
chmod +x "$W/fake/strada"
VP() { local v="$1"; shift; SAYS="$v" PATH="$W/fake:$PATH" "$W/alone/pacco" --registry "$REG" --cache "$W/cache3" "$@"; }
HAVE="$("$STRADA" --version | sed -n 's/^strada \([0-9]*\.[0-9]*\)\..*/\1/p')"
need() { # VERSION STRADA: release "picky" that needs that Strada
    pkg picky "$1" PickyThing "func name() str { return \"picky $1\"; }"
    sed -i "s/^license.*/&\nstrada = \"$2\"/" "$W/src/picky/pacco.toml"
    (cd "$W/src/picky" && git add -A && git commit -qm strada && git push -q origin HEAD:main)
}
need 1.0.0 "$HAVE"
want "publish with strada" 0 "" accept picky
want "registry-check with strada" 0 "^OK picky 1.0.0" check_last
is "the entry says it" "$(grep -c "^strada = \"$HAVE\"$" "$REG/packages/picky/1.0.0.toml")" 1
is "an entry without it has no such line" "$(grep -c '^strada' "$REG/packages/base/1.0.0.toml")" 0
need 1.1.0 77.1
want "check for another Strada" 1 "picky needs Strada 77.1; this is $HAVE" bash -c "cd '$W/src/picky' && '$PACCO' --registry '$REG' --cache '$W/cache' check"
sed -e 's/^version.*/version = "1.1.0"/' -e 's/^strada.*/strada = "77.1"/' "$REG/packages/picky/1.0.0.toml" > "$REG/packages/picky/1.1.0.toml"
sed -i "s/^commit.*/commit = \"$(git -C "$W/src/picky" rev-parse HEAD)\"/" "$REG/packages/picky/1.1.0.toml"
(cd "$REG" && git add -A && git commit -qm "picky 1.1.0")
cd "$W/ver" || exit 1
want "info names it" 0 "Strada: +77.1 .this is $HAVE" P info picky
want "add takes the newest for this Strada" 0 "picky 1.0.0" VP "$HAVE.0 (abc1234, 2027-01-01)" add picky
is "the lock says it" "$(grep '^strada' pacco.lock)" "strada = \"$HAVE\""
want "the locked one, a later fix release" 0 "Up to date" VP "$HAVE.7" install
want "the locked one does not fit a new Strada" 1 "needs picky 1.0, which needs Strada 77.1; this is 78.0.0" VP 78.0.0 install
want "a Strada without a version" 1 "this is an older one, without a version number" VP "" install
printf '[package]\nname = "my-app"\nversion = "1.0.0"\nstrada = "78"\n' > pacco.toml; rm pacco.lock
want "the project itself" 1 "my-app needs Strada 78; this is 77.9.9" VP 77.9.9 install
want "the project itself, fits" 0 "." VP 78.3.0 install --force
printf '[package]\nname = "my-app"\nversion = "1.0.0"\nstrada = "new"\n' > pacco.toml
want "not a version" 1 "strada: 'new' is not a version" VP 78.0.0 install

# ---- the rest
mkdir "$W/My New_Thing" && cd "$W/My New_Thing" || exit 1
want "init" 0 "Wrote pacco.toml" P init
is "init's name" "$(grep '^name' pacco.toml)" 'name = "my-new-thing"'
want "init twice" 1 "there is a pacco.toml already" P init
want "check of an empty package" 1 "description is empty" P check
want "unknown command" 2 "unknown command 'fly'" P fly
want "unknown option" 2 "unknown option --fly" P --fly
want "too many arguments" 1 "too many arguments" P install x
want "not an address" 1 "is not the address of a repository" P add 'github.com/a/b/c'
want "an address that is an option" 1 "is not the address|neither" P add 'ext::sh -c touch/x'

echo "pacco: $ok passed, $bad failed"
[ $bad -eq 0 ]
