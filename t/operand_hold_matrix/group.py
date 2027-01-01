#!/usr/bin/env python3
"""Joins the generated C of several cases into one C file, so that they are
compiled and linked once; the program runs the case its first argument names.

usage: group.py OUT.c CASE.c...      (then: OUT N [ARGS], N from 0)

Every case defines the same names (main, two, K_new, ...). Each name a case
defines at file level is given a prefix with #define around the text of that
case. A name this misses is an error of the C compiler (defined twice), never
a case that silently runs another one's code; run.sh then compiles the cases
of the group one by one."""
import re, sys

RUNTIME = '#include "strada_runtime.h"\n'
# what the generated C includes: before the first #define
HEADERS = ('string', 'stdint', 'stdbool', 'math', 'dlfcn', 'stdlib')
DEFINED = re.compile(r'^(?!(?:typedef|extern|return|if|for|while)\b)[A-Za-z_][\w ]*?[\s*]+(\w+)\s*[(=;\[]', re.M)
ATTRIBUTE = re.compile(r'__attribute__\(\(.*?\)\) *')

out = [RUNTIME] + ['#include <%s.h>\n' % h for h in HEADERS]
files = sys.argv[2:]
for i, name in enumerate(files):
    with open(name) as f:
        text = f.read()
    if text.count(RUNTIME) != 1:
        sys.exit('%s: no runtime header' % name)
    text = text.replace(RUNTIME, '\n')
    names = sorted(set(DEFINED.findall(ATTRIBUTE.sub('', text))))
    if 'main' not in names:
        sys.exit('%s: no main()' % name)
    out += ['#define %s c%d_%s\n' % (n, i, n) for n in names]
    out += ['#line 1 "%s"\n' % name, text, '\n']
    out += ['#undef %s\n' % n for n in names]
out.append('int main(int argc, char **argv) {\n    int n = argc > 1 ? atoi(argv[1]) : -1;\n'
           '    if (argc > 1) { argv[1] = argv[0]; argc--; argv++; }\n    switch (n) {\n')
out += ['    case %d: return c%d_main(argc, argv);\n' % (i, i) for i in range(len(files))]
out.append('    }\n    return 99;\n}\n')
with open(sys.argv[1], 'w') as f:
    f.write(''.join(out))
