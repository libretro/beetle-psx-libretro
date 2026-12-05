#!/usr/bin/env python3
"""Lists the name of every savestate field (SFVAR, SFARRAY* and their N
forms, see mednafen/state_helpers.h) per source file. A field is found by
its name when a state loads, and SFVAR(x) names it after the tokens of x,
so changing how a field is reached (cpu_CP0.Regs to cpu_CP0p->Regs)
renames it and old states silently stop restoring it.

usage: field_names.py            print the list
       field_names.py --check    compare with field_names.txt beside it
"""
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))
LIST = os.path.join(os.path.dirname(__file__), 'field_names.txt')
SOURCES = ('mednafen', 'libretro.c', 'rhi', 'beetle_psx_globals.c')
CALL = re.compile(r'\bSF(VAR|ARRAY(?:B|16|32|64|D)?)(N(?:_BOOL)?)?\s*\(')


def args_of(text, start):
    """The top-level arguments of the call whose '(' is at start."""
    depth, args, cur, i = 0, [], [], start
    while i < len(text):
        c = text[i]
        if c == '"':
            j = i + 1
            while text[j] != '"':
                j += 2 if text[j] == '\\' else 1
            cur.append(text[i:j + 1])
            i = j + 1
            continue
        if c == '(':
            depth += 1
            if depth == 1:
                i += 1
                continue
        elif c == ')':
            depth -= 1
            if depth == 0:
                args.append(''.join(cur))
                return args
        elif c == ',' and depth == 1:
            args.append(''.join(cur))
            cur = []
            i += 1
            continue
        cur.append(c)
        i += 1
    return None


def names(path):
    text = open(path, errors='replace').read()
    text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
    text = re.sub(r'//[^\n]*', ' ', text)
    out = []
    for m in CALL.finditer(text):
        line = text[:m.start()].rstrip()
        if line.endswith('#define') or re.search(r'#\s*define\s+\w*$', line):
            continue
        a = args_of(text, m.end() - 1)
        if not a:
            continue
        if m.group(2):
            n = a[-1].strip()
            if not (n.startswith('"') and n.endswith('"')):
                continue
            out.append(n[1:-1])
        else:
            out.append(' '.join(a[0].split()))
    return out


def collect():
    rows = []
    for top in SOURCES:
        p = os.path.join(ROOT, top)
        files = [p] if os.path.isfile(p) else sorted(
            os.path.join(d, f) for d, _, fs in os.walk(p) for f in fs
            if f.endswith('.c'))
        for f in files:
            rel = os.path.relpath(f, ROOT).replace(os.sep, '/')
            for n in names(f):
                rows.append('%s: %s' % (rel, n))
    return sorted(rows)


rows = collect()
if len(sys.argv) > 1 and sys.argv[1] == '--check':
    want = [l.rstrip('\n') for l in open(LIST) if l.strip()]
    gone = sorted(set(want) - set(rows))
    new = sorted(set(rows) - set(want))
    for r in gone:
        print('renamed or removed: ' + r)
    for r in new:
        print('new: ' + r)
    if gone or new:
        print('Savestate field names changed. A rename breaks old states: keep the '
              'old name with an N form (SFVARN(x, "old")); a deliberate change '
              'goes into tools/savestate/field_names.txt '
              '(python3 tools/savestate/field_names.py > tools/savestate/field_names.txt).')
        sys.exit(1)
    print('savestate field names: %d, unchanged' % len(rows))
else:
    sys.stdout.write(''.join(r + '\n' for r in rows))
