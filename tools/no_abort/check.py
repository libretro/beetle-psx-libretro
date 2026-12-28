#!/usr/bin/env python3
"""The core never ends the frontend's process, nor writes to its stdio:
no abort() or exit() calls, printf()/puts() or
stdout/stderr in the core's own sources (comments aside, and what only a
build that checks the core has). A failure goes
to log_cb and the core carries on. Libraries kept as they come (deps/,
libretro-common/) and test tools are not the core's.

usage: python3 tools/no_abort/check.py   (from the repository root)"""
import os, re, sys

ROOTS = ['libretro.c', 'input.c', 'mc_async.c', 'mednafen', 'rhi', 'pgxp']
SKIP = ('mednafen/psx/notes/', 'rhi/shaders_gl/gl_shader_check.c')
CALL = re.compile(r'\b(abort|exit|_exit|printf|vprintf|puts|putchar)\s*\(|\b(stdout|stderr)\b')

def strip_comments(text):
    """Comments and string contents out, line breaks kept."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r'[^\n]', ' ', text[i:j])); i = j
        elif text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            out.append(' ' * (j - i)); i = j
        elif c in '"\'':
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == '\\' else 1
            out.append(c + ' ' * (min(j, n) - i - 1) + c); i = j + 1
        else:
            out.append(c); i += 1
    return ''.join(out)

# What only a build made to check the core with defines, never one of the core
CHECK_BUILDS = ('GL_KEPT_CHECK',)

def strip_check_builds(text):
    """What is between #ifdef CHECK and its #else or #endif out, line breaks kept."""
    out, depth = [], 0
    for line in text.split('\n'):
        m = re.match(r'\s*#\s*(if|ifdef|ifndef|else|elif|endif)\b\s*(\w*)', line)
        if depth:
            if m and m.group(1).startswith('if'):
                depth += 1
            elif m and (m.group(1) == 'endif' or depth == 1):
                depth -= 1
            out.append('')
            continue
        if m and m.group(1) == 'ifdef' and m.group(2) in CHECK_BUILDS:
            depth = 1
        out.append(line)
    return '\n'.join(out)

def sources():
    for root in ROOTS:
        if os.path.isfile(root):
            yield root
            continue
        for d, _, files in os.walk(root):
            for f in files:
                if f.endswith(('.c', '.h', '.cpp')):
                    p = os.path.join(d, f).replace(os.sep, '/')
                    if not p.startswith(SKIP):
                        yield p

bad = 0
for path in sorted(sources()):
    text = strip_check_builds(strip_comments(
        open(path, encoding='utf-8', errors='replace').read()))
    for no, line in enumerate(text.split('\n'), 1):
        m = CALL.search(line)
        if m:
            print('%s:%d: %s' % (path, no, line.strip()))
            bad += 1
if bad:
    print('no_abort: %d call(s) that end the process or write to stdio' % bad)
    sys.exit(1)
print('no_abort: ok')
