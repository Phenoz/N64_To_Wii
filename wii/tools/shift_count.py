#!/usr/bin/env python3
"""Shift counts as the N64's CPU reads them.

MIPS uses the low five bits of a 32-bit shift's count (1 << 34 is 1 << 2);
the PowerPC uses six, so a count of 32 to 63 gives 0 (or the sign). C leaves
it undefined, and decomps have code that counts on the MIPS answer (flags
set with 1 << (level * 3 + i + 0x1D), level from 1: bit 0 up). This wraps
every count that is not a constant:

  a << n   ->   a << ((n) & (sizeof((a) + 0) * 8 - 1))

A 64-bit value's count keeps six bits; the compiler, which knows the type,
decides (the sizeof is a constant and evaluates nothing). Line numbers stay.
Shifts inside a #define are left alone.

  shift_count.py <in.c> <out.c>     (the same file is fine; - for a pipe)
  shift_count.py --list <in.c>      the counts it would wrap
"""
import re
import sys

TOKEN = re.compile(r'''
    (?P<skip>\s+|\\\r?\n|/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')
  | (?P<pre>\#(?:\\\r?\n|[^\n])*)
  | (?P<word>[A-Za-z_]\w*|\d[\w.]*)
  | (?P<op><<=|>>=|<<|>>|->|\+\+|--|&&|\|\||[-+*/%&|^=!<>]=|.)
''', re.X | re.S | re.M)
# What ends a shift's right side (an additive expression) and an
# assignment's (<<=, >>=), outside brackets.
END_SHIFT = {'<<', '>>', '<', '>', '<=', '>=', '==', '!=', '&', '^', '|', '&&', '||', '?', ':', ',', ';', ')', ']', '}',
             '=', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '<<=', '>>='}
END_ASSIGN = {',', ';', ')', ']', '}', ':'}


def tokens(s):
    out, i = [], 0
    while i < len(s):
        m = TOKEN.match(s, i)
        out.append((m.lastgroup, m.group(), i))
        i = m.end()
    return out


def left_side(code, k):
    """Index of the first token of the value the shift at k shifts."""
    depth, j = 0, k
    while j > 0:
        kind, t, _ = code[j - 1]
        if kind == 'op':
            if t in ')]':
                depth += 1
            elif t in '([':
                if depth == 0:
                    break
                depth -= 1
            elif depth == 0 and (t in ';{}' or t in END_SHIFT - {'<<', '>>'}):
                # (a << b >> n: the first value's type is the result's.)
                # & before a name after an operator is its address: harmless
                break
        elif depth == 0 and t in ('return', 'case', 'else', 'do'):
            break
        j -= 1
    # "if (c) x <<= n": the condition is not part of the value.
    while j < k and code[j][1] in ('if', 'while', 'for', 'switch'):
        depth, j = 0, j + 1
        while j < k:
            depth += (code[j][1] == '(') - (code[j][1] == ')')
            j += 1
            if depth == 0:
                break
    return j


def wrap(s, report=None):
    toks = tokens(s)
    code = [t for t in toks if t[0] in ('word', 'op')]
    ins = []
    start = 0
    for k, (kind, text, pos) in enumerate(code):
        if kind == 'op' and text in ';{}':
            start = pos + 1
        if kind != 'op' or text not in ('<<', '>>', '<<=', '>>='):
            continue
        ends = END_ASSIGN if text.endswith('=') else END_SHIFT
        depth, j = 0, k + 1
        unary = True  # a sign or & * before a value is not the end
        while j < len(code):
            t = code[j][1]
            if code[j][0] == 'op':
                if depth == 0 and t in ends and not (unary and t == '&'):
                    break
                if t in '([':
                    depth += 1
                elif t in ')]':
                    depth -= 1
                unary = t not in (')', ']')
            else:
                unary = False
            j += 1
        words = [w for w in code[k + 1:j] if w[0] == 'word']
        if all(w[1][0].isdigit() for w in words):
            continue
        a, b = code[k + 1][2], code[j - 1][2] + len(code[j - 1][1])
        left = left_side(code, k)
        value = ' '.join(t[1] for t in code[left:k])
        ins += [(a, 1, '(('), (b, 0, ') & (sizeof((%s) + 0) * 8 - 1))' % value)]
        if report is not None:
            report.append((s.count('\n', 0, pos) + 1, ' '.join(s[start:b].split())[-110:]))
    # Inner operands (a count with a shift in it) nest: closings first at one place.
    for at, _, text in sorted(ins, key=lambda x: (x[0], x[1]), reverse=True):
        s = s[:at] + text + s[at:]
    return s


def main():
    if sys.argv[1] == '--list':
        rep = []
        wrap(open(sys.argv[2], encoding='latin-1').read(), rep)
        for line, text in rep:
            print('%s:%d: %s' % (sys.argv[2], line, text))
        return
    src, dst = ('/dev/std' + d if a == '-' else a for a, d in zip(sys.argv[1:3], ('in', 'out')))
    with open(src, encoding='latin-1', newline='') as f:
        s = f.read()
    with open(dst, 'w', encoding='latin-1', newline='') as f:
        f.write(wrap(s))


if __name__ == '__main__':
    main()
