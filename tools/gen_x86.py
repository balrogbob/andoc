#!/usr/bin/env python3
"""Writes the headers for x86 instructions in include/ from those in tools/x86/.

    tools/gen_x86.py [--check]

The files in tools/x86/ are ordinary headers, to be read and changed, and
tests/simd/run.sh --shim tests them with gcc. A program uses few of their 1400
functions, so in include/ the functions and macros are in tables, of which the
preprocessor reads only what is used (#pragma andoc table,
docs/components/preprocessor.md). The headers keep the types, enums and
#include lines. --check only says whether include/ is up to date.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = os.path.join(ROOT, 'tools', 'x86')
PLAIN = ('andoc_x86.h', 'mm_malloc.h')      # as they are


def split(text):
    """The items of a header: comments, preprocessor lines, declarations and
    functions, each with its text on one line where that is allowed."""
    at = 0
    while at < len(text):
        rest = text[at:]
        if rest[0] == '\n':
            at += 1
            continue
        if rest.startswith('/*'):
            end = rest.index('*/') + 2
            yield 'comment', rest[:end]
        elif rest[0] == '#':
            end = re.match(r'(?:[^\n]*\\\n)*[^\n]*', rest).end()
            yield 'line', ' '.join(rest[:end].replace('\\\n', ' ').split())
        else:
            # Up to the ; or } outside of braces. No string here has a brace.
            depth, end = 0, 0
            while True:
                c = rest[end]
                depth += {'{': 1, '}': -1}.get(c, 0)
                end += 1
                if depth == 0 and c in ';}' and not (c == '}' and rest[end] == ';'):
                    break
            item = re.sub(r'/\*.*?\*/', ' ', rest[:end], flags=re.S)
            yield ('function' if c == '}' else 'declaration'), ' '.join(item.split())
        at += end


def convert(name, text):
    """The header and the table for a source."""
    items = list(split(text))
    guard = items[1][1].split()[1]
    head = [items[0][1], items[1][1], items[2][1]]
    table = []
    for kind, item in items[3:-1]:
        if kind == 'function':
            table.append('%s %s' % (re.match(r'__(?:x86|avx|avx2|fma|f16c)_fn [^(]*?(\w+)\(', item).group(1), item))
        elif kind == 'line' and item.startswith('#define '):
            table.append('#' + item[len('#define '):])
        elif kind == 'line':
            assert item.startswith('#include '), (name, item)
            head.append(item)
        elif kind == 'declaration':
            head.append(item)
    assert items[1][1] == '#ifndef ' + guard and items[-1][1] == '#endif', name
    if table:
        head.append('#pragma andoc table "%s"' % name.replace('.h', '.tab'))
    head.append('#endif')
    first = head[0].rstrip('*/ ') + '\n   Written by tools/gen_x86.py from tools/x86/%s: change that, not this file. */' % name
    return '\n'.join([first] + head[1:]) + '\n', '\n'.join(table) + '\n' if table else None


def main():
    stale = []
    for name in sorted(os.listdir(SOURCE)):
        with open(os.path.join(SOURCE, name)) as f:
            text = f.read()
        out = {name: text}
        if name not in PLAIN:
            out[name], tab = convert(name, text)
            if tab:
                out[name.replace('.h', '.tab')] = tab
        for n, t in out.items():
            path = os.path.join(ROOT, 'include', n)
            old = open(path).read() if os.path.exists(path) else None
            if old != t:
                stale.append(n)
                if '--check' not in sys.argv:
                    with open(path, 'w') as f:
                        f.write(t)
    if '--check' in sys.argv and stale:
        print('not up to date, run tools/gen_x86.py: ' + ' '.join(stale))
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
