#!/bin/sh
# The version of this source tree as `strada --version` shows it, without the
# name: 0.9.0 (14f7d22, 2027-01-01). The number is the file VERSION; commit and
# date come from Git, when this is a checkout ("+ changes": tracked files
# differ from that commit).
cd "$(dirname "$0")/.." || exit 1
v=$(head -1 VERSION) || exit 1
if [ -e .git ]; then
    # make install runs this as root: leave the index alone
    export GIT_OPTIONAL_LOCKS=0
    c=$(git log -1 --abbrev=7 --format='%h' 2>/dev/null)
    if [ -n "$c" ]; then
        d=$(git log -1 --format=%cd --date=short 2>/dev/null)
        git diff --quiet HEAD 2>/dev/null || c="$c + changes"
        v="$v ($c, $d)"
    fi
fi
echo "$v"
