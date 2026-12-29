#!/usr/bin/env python3
"""Does the port's C do what the original's code does, function by function?

Screenshots compare what is drawn; this compares the code. It takes a dump of
the original's memory in the middle of a test, runs the game's own frame
function on it in a small N64 processor (shadow.c), and at every call of a
function that the port has in C also runs that C, compiled for the same
processor with the port's options (TARGET_WII, zeroed variables and so on),
from the same state. Then it compares the value returned and every word of
memory the two left. It finds what a decomp's matching build hides: C that
only did the right thing with the N64's compiler, stand-ins for assembly
that are not quite the same, changes under TARGET_WII that do more than
meant, and variables read before they are set.

    source toolchain/env.sh
    wii/tools/shadow/shadow_check.py <game> <dump> [dump ...] [--frames n] [--times n] [--only f,g] [--fuzz n]

--fuzz n: after the frames, made-up calls. Every function whose place in the
original is known is called n times, original and C, with arguments seen in
real calls or made up to fit its types, over memory in which a few of the
words it reads are changed. One line for each function that differed:
    name (file): how often of how many, the first difference | the arguments
    and the memory changed (address:size=value) [the dump]
Values the game never has give differences that mean nothing: begin with the
functions that differ in most calls (PORTING.md, step 3).

A dump: a test script with the line "dump <frame>" run by
wii/reference/run-reference.sh with N64RT_DUMP_DIR=<folder>.
wii/<game>/shadow.conf names the frame function:
    frame=<function> [arguments: hex, &<variable>, or "=", what the function
                                before returned]
                                several: called in turn; <table>[<variable>]:
                                the function at that (16-bit) place of a table
    message=<hex>, &<hex>      what a wait on an empty queue gets: the value,
                                or a pointer to that 16-bit one (a scheduler's
                                messages: 1, a retrace)
    names=<file> ...            of the decomp, with its names and addresses
                                (a decomp that builds no ELF); or a header that
                                renames functions (#define os_send_message osSendMesg):
                                the new name gets the old one's address
    with=<object> ...           the port's own files among the runtime's (build/rt*)
                                to link and compare too: C for the original's assembly
    loop=<function> [<called>]  or: a pass of the endless loop in it (of several,
                                the innermost with a call of the other function)
    poke=<variable> <hex> [n]   change n words of memory first (before each frame)
    mapped=yes                 the game runs files through the TLB (osMapTLB): their
                                functions are looked for in the dump
    tlb=<i> <mask> <virtual> <even> <odd>   an entry it always has (osMapTLB's arguments)
    fr1=yes                    its float registers are 32 of 64 bits (sdc1 $f21)
    load=<address> ...         sections at such addresses to take from the ROM, not the dump
    hook=<function> <value>     not run; returns the value (waits, checks of the hardware);
                                or recv, send, pidma, epidma, count, time: does what
                                that libultra call does
    var=<name> <address>        where the original keeps a file's own variable, or
                                has a function (when nothing in the decomp says so
                                and the name does not end in the address)
    sed=<sed -E command>        on the preprocessed C, where GCC 12 refuses
                                what the Wii's newer GCC takes
    skip=<function> ...         not compared (why: a comment above it)

Output: DIFF <function> <file> | <what differs first>, STOP when the C reads
or writes where nothing is. "use or leave
something the original never set": what the original did there hung on what
was in the stack or a register before, the C on the zero the port starts such
variables with. Mostly unused bytes; look whether zero is a value the code
acts on. "own": the file keeps variables whose addresses
in the original are not known, so differences there may be only that.
Differences meant (the port's own display code) go under skip=.
"""
import collections
import concurrent.futures
import json
import os
import re
import shutil
import struct
import subprocess
import sys

from mdebug import of_objects, statics

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '../../..'))
MIPS = 'mips-linux-gnu-'
OWN_MATH = [f'-fno-builtin-{n}{f}' for n in 'sin cos tan asin acos atan atan2 sincos exp log pow'.split() for f in ('', 'f')]
HOOKS = {'osRecvMesg': 'recv', 'osSendMesg': 'send', 'osJamMesg': 'send', 'osPiStartDma': 'pidma', 'osEPiStartDma': 'epidma',
         'osGetCount': 'count', 'osGetTime': 'time', 'osMapTLB': 'map', 'osUnmapTLBAll': 'unmap'}
QUIET = '''osSetIntMask __osDisableInt __osRestoreInt osYieldThread osStartThread osStopThread osCreateThread osDestroyThread
osSetThreadPri osGetThreadPri osWritebackDCache osWritebackDCacheAll osInvalDCache osInvalICache osContStartReadData
osContGetReadData osContStartQuery osContGetQuery osContReset osContInit osContSetCh osSpTaskLoad osSpTaskStartGo osSpTaskYield
osSpTaskYielded osAfterPreNMI osViSwapBuffer osViBlack osViSetMode osViSetSpecialFeatures osViSetEvent osViSetYScale osViSetXScale
osViRepeatLine osViFade osDpSetStatus osDpSetNextBuffer osAiSetNextBuffer osAiGetLength osAiGetStatus osAiSetFrequency osSetTimer
osStopTimer osEepromProbe osEepromRead osEepromWrite osEepromLongRead osEepromLongWrite osPfsInit osPfsInitPak osPfsIsPlug
osPfsFindFile osPfsReadWriteFile osPfsFileState osPfsFreeBlocks osPfsAllocateFile osPfsDeleteFile osPfsNumFiles osMotorInit
osMotorStart osMotorStop __osMotorAccess osUnmapTLB osMapTLBRdb osSyncPrintf rmonPrintf osWritebackDCache
osPiRawStartDma osEPiRawStartDma osSetEventMesg osCreateMesgQueue_ __osSpSetStatus __osSpRawStartDma'''.split()
STDLIB = """
typedef unsigned long long u64; typedef long long s64;
void *memset(void *d, int c, unsigned n) { volatile char *p = d; while (n--) *p++ = c; return d; }
void *memcpy(void *d, const void *s, unsigned n) { volatile char *p = d; const char *q = s; while (n--) *p++ = *q++; return d; }
void *memmove(void *d, const void *s, unsigned n) { volatile char *p = d; const char *q = s; if (p < q) while (n--) *p++ = *q++; else while (n--) p[n] = q[n]; return d; }
int memcmp(const void *a, const void *b, unsigned n) { const unsigned char *p = a, *q = b; for (; n--; p++, q++) if (*p != *q) return *p - *q; return 0; }
void bcopy(const void *s, void *d, unsigned n) { memmove(d, s, n); }
void bzero(void *d, unsigned n) { memset(d, 0, n); }
unsigned strlen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
char *strcpy(char *d, const char *s) { char *p = d; while ((*p++ = *s++)) ; return d; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *(unsigned char *) a - *(unsigned char *) b; }
int abs(int x) { return x < 0 ? -x : x; }
static u64 divide(u64 a, u64 b, u64 *rest) {
    u64 q = 0, r = 0; int i;
    for (i = 63; i >= 0; i--) { r = r << 1 | (a >> i & 1); if (r >= b) { r -= b; q |= 1ULL << i; } }
    *rest = r; return q;
}
u64 __udivdi3(u64 a, u64 b) { u64 r; return divide(a, b, &r); }
u64 __umoddi3(u64 a, u64 b) { u64 r; divide(a, b, &r); return r; }
s64 __divdi3(s64 a, s64 b) { u64 r, q = divide(a < 0 ? -a : a, b < 0 ? -b : b, &r); return (a < 0) != (b < 0) ? -q : q; }
s64 __moddi3(s64 a, s64 b) { u64 r; divide(a < 0 ? -a : a, b < 0 ? -b : b, &r); return a < 0 ? -r : r; }
u64 __ashldi3(u64 a, int n) { unsigned h = a >> 32, l = a; if (n & 32) { h = l << (n & 31); l = 0; } else if (n) { h = h << n | l >> (32 - n); l <<= n; } return (u64) h << 32 | l; }
u64 __lshrdi3(u64 a, int n) { unsigned h = a >> 32, l = a; if (n & 32) { l = h >> (n & 31); h = 0; } else if (n) { l = l >> n | h << (32 - n); h >>= n; } return (u64) h << 32 | l; }
s64 __ashrdi3(s64 a, int n) { int h = a >> 32; unsigned l = a; if (n & 32) { l = h >> (n & 31); h >>= 31; } else if (n) { l = l >> n | (unsigned) h << (32 - n); h >>= n; } return (s64) ((u64) (unsigned) h << 32 | l); }
float sqrtf(float x) { float r; __asm__("sqrt.s %0,%1" : "=f"(r) : "f"(x)); return r; }
double sqrt(double x) { double r; __asm__("sqrt.d %0,%1" : "=f"(r) : "f"(x)); return r; }
long lrint(double x) { union { double d; int w[2]; } u; u.d = x + 6755399441055744.0; return u.w[1]; }
long lrintf(float x) { return lrint(x); }
double __floatdidf(s64 a) { return (double) (int) (a >> 32) * 4294967296.0 + (double) (unsigned) a; }
float __floatdisf(s64 a) { return (float) __floatdidf(a); }
double __floatundidf(u64 a) { return (double) (unsigned) (a >> 32) * 4294967296.0 + (double) (unsigned) a; }
float __floatundisf(u64 a) { return (float) __floatundidf(a); }
u64 __fixunsdfdi(double x) { unsigned h = (unsigned) (x / 4294967296.0); return (u64) h << 32 | (unsigned) (x - h * 4294967296.0); }
s64 __fixdfdi(double x) { return x < 0 ? -(s64) __fixunsdfdi(-x) : (s64) __fixunsdfdi(x); }
s64 __fixsfdi(float x) { return __fixdfdi(x); }
u64 __fixunssfdi(float x) { return __fixunsdfdi(x); }
"""


def sh(*a, **k):
    return subprocess.run(a, capture_output=True, text=True, **k)


def conf(path, key=None):
    vals = collections.defaultdict(list)
    if os.path.exists(path):
        for line in open(path):
            if '=' in line and not line.startswith('#'):
                k, v = line.strip().split('=', 1)
                vals[k].append(v)
    return vals


def in_name(name):
    """The address a name ends in (func_80012345, D_80112233, D_01001234 or D_1001234 in a segment)."""
    m = re.search(r'(?:_|[a-z])([08B][0-9A-Fa-f]{7})$', name) or re.match(r'D_([1-9A-F][0-9A-F]{6})$', name)
    return int(m[1], 16) if m else None


class Original:
    """Symbols (and the sections) of the original."""
    def __init__(self, game, gc, names=()):
        self.glob, self.local, self.byname = {}, {}, collections.defaultdict(list)
        self.sections, self.path, self.inside, self.funcs = [], None, {}, set()
        elf = gc['n64_elf'] and f"{ROOT}/{gc['decomp'][0]}/{gc['n64_elf'][0]}"
        layout = gc['n64_layout'] and f"{ROOT}/{gc['decomp'][0]}/{gc['n64_layout'][0]}"
        if layout:
            self.path = next(f'{os.path.dirname(layout)}/../{f}' for f in sorted(os.listdir(os.path.dirname(layout) + '/..')) if f.endswith('.z64'))
            self.data = open(self.path, 'rb').read()
            self.read_layout(json.load(open(layout)))
        elif elf and os.path.exists(elf):
            self.path = elf
            self.read(open(elf, 'rb').read())
            own = statics(self.data)
            link = next((m for m in (re.sub(r'elf$', 'map', elf), f'{os.path.dirname(elf)}/pd.map') if os.path.exists(m)), None)
            if not own and link:
                own = of_objects(link, f"{ROOT}/{gc['decomp'][0]}")
            for file, own in own.items():
                for name, v in own.items():
                    self.local.setdefault((re.sub(r'\..*', '', os.path.basename(file)), name), v)
        else:
            # no ELF: the decomp's lists of names, run-tests.sh's, and names that end in their address
            files = [f"{ROOT}/{gc['decomp'][0]}/{n}" for n in ' '.join(names).split()] + [f'{ROOT}/wii/out/{game}/symbols-ref.txt']
            for path in files:
                for line in open(path, errors='replace') if os.path.exists(path) else ():
                    m = (re.search(r'([A-Za-z_]\w*)\s*=\s*(?:0x)?([0-9A-Fa-f]{7,8})\b', line)
                         or re.search(r'([A-Za-z_]\w*)[\t ,]+(?:0x)?(8[0-9A-Fa-f]{7})\b', line))
                    n = (re.search(r'^(?:0x)?(8[0-9A-Fa-f]{7})[\t, ]+(?:rt )?(?:(?:0x)?[0-9A-Fa-f]*[\t, ]+)?([A-Za-z_]\w*)', line)
                         # the port's stand-in, "func_80012345(...) { return osSendMesg(...)"
                         or re.search(r'func_(8[0-9A-F]{7})\(.*\)\s*\{\s*(?:return\s+)?(os\w+)\(', line))
                    if not n and re.match(r'[A-Za-z_]\w*\s+[a-z]\w*\s+0x8[0-9A-F]{7}\s', line):
                        m = re.match(r'(\w+)\s+\w+\s+(0x8[0-9A-F]{7})', line)  # name, segment, address
                    if m or n:
                        name, at = (n[2], n[1]) if n else (m[1], m[2])
                        if name not in self.glob:
                            self.glob[name] = int(at, 16)
                            self.byname[name].append(int(at, 16))
        for n in ' '.join(names).split():
            path = f"{ROOT}/{gc['decomp'][0]}/{n}"
            for old, new in re.findall(r'^#\s*define\s+([A-Za-z_]\w*)\s+([A-Za-z_]\w*)\s*(?:/[*/].*)?$', open(path, errors='replace').read(), re.M) if n.endswith('.h') and os.path.exists(path) else ():
                if old in self.glob and new not in self.glob:
                    self.glob[new] = self.glob[old]
                    self.byname[new].append(self.glob[old])

    def read_layout(self, j):
        """A list of the sections and symbols the decomp keeps instead of an ELF (Turok 2);
        the contents are the ROM's."""
        secs = [(s['addr'], s.get('rom', 0), s['size']) for s in j['sections']]
        self.sections = [s for s, i in zip(secs, j['sections']) if 'rom' in i and s[2] and s[0]]
        for name, v, size, shn, kind in j['symbols']:
            if name and kind != 'STT_FILE' and v and (shn == 'SHN_ABS' or isinstance(shn, int)):
                self.glob.setdefault(name, v)
                self.byname[name].append(v)
                if kind == 'STT_FUNC': self.funcs.add(v)
                if shn != 'SHN_ABS' and secs[shn][1]: self.inside[name, v] = secs[shn]

    def read(self, b):
        shoff, = struct.unpack('>I', b[0x20:0x24])
        shent, shnum = struct.unpack('>HH', b[0x2E:0x32])
        secs = [struct.unpack('>10I', b[shoff + i * shent:shoff + i * shent + 40]) for i in range(shnum)]
        self.sections = [(s[3], s[4], s[5]) for s in secs if s[2] & 2 and s[5] and s[1] != 8]
        self.data = b
        for s in secs:
            if s[1] != 2:
                continue
            stro, cur = secs[s[6]][4], ''
            for i in range(s[5] // 16):
                n, v, size, info, oth, shn = struct.unpack('>IIIBBH', b[s[4] + 16 * i:s[4] + 16 * i + 16])
                name = b[stro + n:b.index(b'\0', stro + n)].decode('latin-1')
                if info & 15 == 4:
                    cur = re.sub(r'\..*', '', os.path.basename(name))
                elif name and shn and info & 15 != 3:
                    if info >> 4:
                        self.glob[name] = v
                    else:
                        self.local.setdefault((cur, name), v)
                    self.byname[name].append(v)
                    if info & 15 == 2: self.funcs.add(v)
                    if shn < shnum:
                        self.inside[name, v] = (secs[shn][3], secs[shn][4], secs[shn][5])

    def find(self, name, file, local):
        if not local and name in self.glob:
            return self.glob[name]
        if (file, name) in self.local:
            return self.local[file, name]
        if name in self.glob:
            return self.glob[name]
        v = set(self.byname.get(name, ()))
        if len(v) == 1:
            return v.pop()
        return in_name(name)

    def bytes(self, a, n, name=None):
        """The code or data at an address: overlays share theirs, so of the section the name is in."""
        for s in ([self.inside[name, a]] if (name, a) in self.inside else self.sections):
            if s[0] <= a and a + n <= s[0] + s[2]:
                return self.data[s[1] + a - s[0]:s[1] + a - s[0] + n]


def find_mapped(org, ram):
    """Where the sections with addresses below 0x80000000 (files run through
    the TLB) are in a dump: {section: [distance of each copy]}. By the code of
    their first functions; pages are 8 KB."""
    fns, res = collections.defaultdict(list), {}
    for (name, at), sec in org.inside.items():
        if 0x1000 <= at < 0x80000000 and at in org.funcs:
            fns[sec].append(at)
    for sec, ats in fns.items():
        for at in sorted(ats)[:3]:
            want = org.data[sec[1] + at - sec[0]:][:min(256, sec[0] + sec[2] - at)]
            k, found = ram.find(want), []
            while k >= 0 and len(found) < 4:
                if (k - at) & 0x1FFF == 0: found.append(0x80000000 + k - at)
                k = ram.find(want, k + 4)
            if found:
                res[sec] = found
                break
    return res


WRAPPER = """#!/usr/bin/env python3
# Stands in for the Wii's compiler: the same step of the build for the N64's processor.
import os, re, subprocess, sys
a, out, k, keep = sys.argv[1:], None, 0, []
drop = re.compile(r'-m(?!arch)|-g$|-O|-MM?D|-MP|-ffunction-sections|-fno-common|-W')
while k < len(a):
    if a[k] == '-o': k += 1; out = a[k]
    elif a[k] in ('-MF', '-MT'): k += 1
    elif not drop.match(a[k]): keep.append(a[k])
    k += 1
inc = {inc!r}
base = ['mips-linux-gnu-gcc-12', '-EB', '-mabi=32', '-march=mips2', '-mfp32', '-mno-abicalls', '-fno-pic', '-G0', '-mlong-calls', '-O2',
        '-ffp-contract=off', '-fno-ipa-ra', '-fno-ipa-sra', '-fno-ipa-cp', '-fno-ipa-icf', '-fno-partial-inlining', '-fno-ipa-reference-addressable', '-fno-store-merging', '-fno-stack-protector', '-fno-common', '-fdata-sections', '-w', '-fpermissive', '-nostdinc', '-UMIPS', '-U_ABIO32']
base += [x for i in inc for x in ('-isystem', i)]
if '-E' in a:
    sys.exit(subprocess.run(base + ['-D__MIPSEB__'] + keep + (['-o', out] if out else [])).returncode)
if '-c' not in a:
    sys.exit(1)
text = None
if os.environ.get('SHADOW_SED') and keep[-1] == '-':
    text = subprocess.run(['sed', '-E', os.environ['SHADOW_SED']], stdin=sys.stdin, stdout=subprocess.PIPE).stdout
r = subprocess.run(base + keep + ['-aux-info', out + '.txt', '-o', out], stderr=subprocess.PIPE, input=text)
r.stderr = r.stderr.decode(errors='replace')
if r.returncode:
    open(os.environ['SHADOW_FAILED'], 'a').write(out + ': ' + ([l for l in r.stderr.split('\\n') if 'rror' in l] or [r.stderr or '?'])[0][:300] + '\\n')
sys.exit(r.returncode)
"""


def build(game, out, jobs, sed, own=()):
    """The port's own build of the game's C, with the N64's processor as the target: [(object, source)]."""
    cc = f'{out}/cc'
    dk = sh('which', 'powerpc-eabi-gcc').stdout.strip()
    inc = [os.path.dirname(sh('powerpc-eabi-gcc', '-print-file-name=include/stddef.h').stdout.strip()), os.path.normpath(os.path.dirname(dk) + '/../powerpc-eabi/include')]
    text = WRAPPER.replace('{inc!r}', repr(inc)) + ''.join(f'# {x}\n' for x in sed)
    changed = not os.path.exists(cc) or open(cc).read() != text
    with open(cc, 'w') as f:
        f.write(text)
    os.chmod(cc, 0o755)
    failed = f'{out}/failed.txt'
    # the Makefiles don't follow headers: a changed one means a new build
    built = os.path.getmtime(f'{out}/make.log') if os.path.exists(f'{out}/make.log') else 0
    gc = conf(f'{ROOT}/wii/{game}/game.conf')
    base = f"{ROOT}/{gc['decomp'][0]}/{(gc['sources'] or [''])[0]}" # sources=: the folder that holds src/ and include/
    tops = [f'{base}/{d}' for d in ('src', 'include')] + [f'{ROOT}/wii/{game}']
    if changed or any(n.endswith(('.h', 'Makefile', '.py')) and '/build' not in d and os.path.getmtime(f'{d}/{n}') > built
           for t in tops for d, _, files in os.walk(t) for n in files if os.path.exists(f'{d}/{n}')):
        shutil.rmtree(f'{out}/build', ignore_errors=True)
    open(failed, 'w').close()
    r = sh('nice', 'make', '-k', '-j', jobs, '-C', f'{ROOT}/wii/{game}', 'SHOTS=1', f'BUILD=../out/shadow/{game}/build', f'TARGET=../out/shadow/{game}/none', f'CC={cc}',
           env=dict(os.environ, SHADOW_FAILED=failed, SHADOW_SED='; '.join(sed)))
    with open(f'{out}/make.log', 'w') as f:
        f.write(r.stdout + r.stderr)
    objs = []
    for d, _, files in os.walk(f'{out}/build'):
        for n in sorted(files):
            # not the runtime, nor C++ (the Makefile's other compiler)
            if n.endswith('.o') and ('/rt' not in d[len(out):] or n[:-2] in ' '.join(own).split()) and open(f'{d}/{n}', 'rb').read(20)[18:] == b'\0\x08':
                objs.append((f'{d}/{n}', f'{os.path.relpath(d, out + "/build")}/{n[:-2]}.c'))
    return sorted(objs, key=lambda o: o[1])


def symbols(path):
    """An object file's: [(value, size, type (negative: weak), name, section)]."""
    b = open(path, 'rb').read()
    shoff, = struct.unpack('>I', b[0x20:0x24])
    shent, shnum, shstr = struct.unpack('>HHH', b[0x2E:0x34])
    secs = [struct.unpack('>10I', b[shoff + i * shent:shoff + i * shent + 40]) for i in range(shnum)]
    text = lambda off: b[off:b.index(b'\0', off)].decode('latin-1')
    res = []
    for s in secs:
        if s[1] == 2:
            for i in range(s[5] // 16):
                n, v, size, info, _, shn = struct.unpack('>IIIBBH', b[s[4] + 16 * i:s[4] + 16 * i + 16])
                if 0 < shn < shnum:
                    res.append((v, size, info & 15 if info >> 4 < 2 else -(info & 15), text(secs[s[6]][4] + n), text(secs[shstr][4] + secs[shn][0])))
    return res


def kind(t):
    t = re.sub(r'\b(extern|static|const|volatile|inline|register|struct|union|enum)\b', '', t).strip()
    if '*' in t: return 'i'
    return {'void': 'v', 'f32': 'f', 'float': 'f', 'f64': 'd', 'double': 'd', 'u8': 'B', 'unsigned char': 'B', 's8': 'b', 'char': 'B',
            'signed char': 'b', 'u16': 'H', 'unsigned short': 'H', 'short unsigned int': 'H', 's16': 'h', 'short': 'h', 'short int': 'h',
            'u64': 'l', 's64': 'l', 'long long int': 'l', 'long long unsigned int': 'l', 'OSTime': 'l'}.get(t, 'i')


TYPES = {}


def signature(params):
    """For shadow.c's made-up calls: the kind of each argument, pointers with a number for their type."""
    params = params.strip()
    if params == 'void': return ''
    if not params or params.startswith('/*'): return '?'
    out, depth, one = [], 0, ''
    for ch in params + ',':
        depth += (ch in '([') - (ch in ')]')
        if ch == ',' and not depth:
            one = re.sub(r'\b(const|volatile|register|restrict)\b', '', one).strip()
            if one == '...': break
            if '*' in one or '[' in one: out.append(f'p{TYPES.setdefault(re.sub(chr(92) + "s+", " ", one), len(TYPES) + 1)}')
            elif re.match(r'(struct|union)\b', one): return None
            else:
                k = kind(one)
                if k == 'i' and ' ' in one: k = kind(one.rsplit(' ', 1)[0]) # a definition's have names
                out.append(k)
            one = ''
        else: one += ch
    return ','.join(out) or '-'


def loop_head(name, at, org, ram, inside=None):
    """Where the function's endless loop starts: the target of its longest jump
    back, or of the shortest one round a call of the function `inside`."""
    code = org.bytes(at, 4) and at >> 28 < 8  # not in the dump: mapped by the TLB
    word = lambda a: struct.unpack('>I', org.bytes(a, 4) if code else ram[a - 0x80000000:a - 0x80000000 + 4])[0]
    sec = org.inside.get((name, at))
    ends = [v for v in ([v for (_, v), s in org.inside.items() if s == sec] if sec else [*org.glob.values(), *org.local.values()]) if v > at]
    jumps, calls = [], []
    for a in range(at, min(ends + [at + 0x4000]), 4):
        w = word(a)
        op, to = w >> 26, None
        if op in (1, 4, 5, 6, 7, 17, 20, 21, 22, 23) and w & 0x8000: to = a + 4 + ((w & 0xFFFF) - 0x10000) * 4
        elif op == 2: to = (a & 0xF0000000) | (w & 0x3FFFFFF) << 2
        elif op == 3: calls.append((a, (a & 0xF0000000) | (w & 0x3FFFFFF) << 2))
        if to is not None and at <= to < a: jumps.append((a - to, to))
    if inside:
        jumps = [(-n, to) for n, to in jumps if any(to <= a < to + n and t == inside for a, t in calls)]
    if not jumps:
        raise SystemExit(f'no such loop in the function at {at:x}')
    return max(jumps)[1]


def main():
    a = sys.argv[1:]
    opt = {'--frames': '3', '--times': '40', '--only': '', '--jobs': '2', '--fuzz': '0'}
    for k in list(opt):
        if k in a:
            i = a.index(k)
            opt[k] = a[i + 1]
            del a[i:i + 2]
    game, dumps = a[0], a[1:]
    gc, sc = conf(f'{ROOT}/wii/{game}/game.conf'), conf(f'{ROOT}/wii/{game}/shadow.conf')
    org = Original(game, gc, sc['names'])
    out = f'{ROOT}/wii/out/shadow/{game}'
    os.makedirs(out, exist_ok=True)
    objs = build(game, out, opt['--jobs'], sc['sed'], sc['with'])
    print(f'{game}: {len(objs)} files compiled for the N64, {len(open(out + "/failed.txt").readlines())} not (wii/out/shadow/{game}/failed.txt)')
    # one link: the original's address for every name it has, so each function
    # calls the original's others and shares its variables
    with open(f'{out}/std.c', 'w') as f:
        f.write(STDLIB)
    subprocess.run([MIPS + 'gcc-12', '-EB', '-mabi=32', '-march=mips2', '-mfp32', '-mno-abicalls', '-fno-pic', '-G0', '-mlong-calls', '-O2',
                    '-fno-builtin', '-fno-tree-loop-distribute-patterns', '-w', '-c', f'{out}/std.c', '-o', f'{out}/std.o'], check=True)
    std = {n for _, _, t, n, _ in symbols(f'{out}/std.o') if t == 2}
    mine = {n: int(v, 16) for n, v in (w.split()[:2] for w in sc['var'])}
    skip = {n for v in sc['skip'] for n in v.split()}
    only = set(filter(None, opt['--only'].split(',')))
    mapped = 'mapped' in sc  # code run through the TLB
    rams = [open(d, 'rb').read() for d in dumps]
    loaded = {int(a, 16) for v in sc['load'] for a in v.split()}
    placed, own, table = [], collections.defaultdict(list), {}
    for o, src in objs:
        file = re.sub(r'\..*', '', os.path.basename(src))
        table[o] = symbols(o)
        for v, size, t, name, sec in table[o]:
            if abs(t) == 1 and size and re.match(r'\.(data|bss|rodata)\.', sec) and v == 0:
                plain = re.sub(r'\.\d+$', '', name)
                at = mine.get(plain) or org.find(plain, file, True)
                if at is not None and (at >> 28 >= 8 or mapped and at >= 0x1000) and not sec.startswith('.rodata'):
                    placed.append(f'  .v{len(placed)} 0x{at:x} (NOLOAD) : SUBALIGN(1) {{ "{o}"("{sec}") }}')
                elif not sec.startswith('.rodata'):
                    own[src].append(plain)
    options = set()  # the runtime's settings, all off here
    for line in sh(MIPS + 'nm', '-g', *[o for o, _ in objs]).stdout.split('\n'):
        n = line.split(' ')[-1]
        if n.startswith('n64rt_opt_'):
            options.add(n)
        if n not in org.glob and in_name(n):
            org.glob[n] = in_name(n)
        elif n.endswith('__n64') and n[:-5] in org.glob:  # a level's function, by its N64 address
            org.glob[n] = org.glob[n[:-5]]
    for n, v in mine.items():  # a name only the original's linker script gives
        org.glob.setdefault(n, v)
    with open(f'{out}/link.ld', 'w') as f:
        for n, v in org.glob.items():
            if re.fullmatch(r'[A-Za-z_]\w*', n) and n not in std and not (v >> 28 == 0 and v < 0x1000 and n.startswith('_')):
                f.write(f'"{n}" = 0x{v:x};\n')
        for (file, n), v in org.local.items():
            if n not in org.glob and n not in std and len(set(org.byname[n])) == 1 and re.fullmatch(r'[A-Za-z_]\w*', n):
                f.write(f'PROVIDE("{n}" = 0x{v:x});\n')
        f.write(''.join(f'PROVIDE("{n}" = n64rt_off);\n' for n in sorted(options)))
        f.write('SECTIONS {\n' + '\n'.join(placed) + """
  .text 0x9F000000 : { *(.text .text.*) }
  .rodata : { *(.rodata .rodata.*) }
  .data : { *(.data .data.* .sdata .sdata.*) }
  .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) . = ALIGN(16); n64rt_off = .; . += 16; }
  /DISCARD/ : { *(*) }
}
""")
    link = sh(MIPS + 'ld', '-EB', '-m', 'elf32btsmip', '-T', f'{out}/link.ld', '-e', '0', '--allow-multiple-definition', '--no-check-sections',
              '--no-warn-mismatch', '--unresolved-symbols=ignore-all', '-Map', f'{out}/c.map', *[o for o, _ in objs], f'{out}/std.o', '-o', f'{out}/c.elf')
    if link.returncode:
        print(link.stderr[:2000])
        return 2
    have = {l.split(' ')[-1] for l in sh(MIPS + 'nm', f'{out}/c.elf').stdout.split('\n') if ' U ' not in l and ' w ' not in l}
    none = {l.split(' ')[-1] for l in sh(MIPS + 'nm', '-u', *[o for o, _ in objs]).stdout.split('\n') if ' U ' in l} - have
    none = sorted(n for n in none if not re.match(r'plat_|n64rt_|rsp|gsp|__(?:start|stop)', n) and not re.match(game + '_', n))
    if none:
        print(f"  no address in the original for: {' '.join(none)[:600]}")
    base = {}
    for line in open(f'{out}/c.map', errors='replace'):
        m = re.match(r'^ \.text\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+\.o)$', line.rstrip())
        if m and int(m[2], 16):
            base[m[3]] = int(m[1], 16)
    plan, count = [], 0  # ('obj', line) or (address, bytes there, section, the rest of its line)
    strong = {n for o, _ in objs for _, _, t, n, _ in table[o] if t == 2}
    for o, src in objs:
        file = re.sub(r'\..*', '', os.path.basename(src))
        types = {}
        if os.path.exists(o + '.txt'):
            for line in open(o + '.txt', errors='replace'):
                m = re.match(r'/\* .*:[NO][FC] \*/ (.*?)(\w+) \((.*)\);', line)
                if m and (':NF' in line or ':OF' in line or m[2] not in types):
                    # room its arguments take on the stack: its own to write to
                    types[m[2]] = kind(m[1]), 8 * (m[3].count(',') + 1) + 64 * m[3].count('struct '), signature(m[3])
        # Named otherwise in the C than in the program: void draw(int x) __asm__("func_80082AA8");
        text = os.path.join(ROOT, game + '-decomp', re.sub(r'^game/', '', src))
        text = open(text, errors='replace').read() if os.path.isfile(text) else ''
        for m in re.finditer(r'([^;{}]*)__asm__\s*\(\s*"(\w+)"\s*\)\s*;', text if '__asm__' in text else ''):
            name = re.search(r'(\w+)\s*\(', m[1])
            if name and name[1] in types:
                types.setdefault(m[2], types[name[1]])
        plan.append((None, f'obj {src}'))
        for v, size, t, name, sec in table[o]:
            if abs(t) != 2 or (t < 0 and name in strong) or not size or o not in base:
                continue
            at = org.find(name, file, name not in org.glob)
            if at is None or name in skip or (only and name not in only):
                continue
            # an overlay's function: only while that overlay is loaded
            was = org.bytes(at, min(size, 48) & ~3, name) if org.sections else None
            plan.append((at, was, org.inside.get((name, at)), f'{base[o] + v:x} {types.get(name, "i0")[0]} {name} {types.get(name, "i0")[1]}', types.get(name, (0, 0, '?'))[2]))
            count += 1

    def planned(ram):
        where = find_mapped(org, ram) if mapped else {}
        for at, *r in plan:
            if at is None:
                yield r[0]
                continue
            was, sec, rest, sig = r
            for a in [at + d for d in where.get(sec, ())] if mapped and at >> 28 < 8 and sec and sec[0] not in loaded else [at]:
                if not was or a >> 28 != 8 or ram[a - 0x80000000:a - 0x80000000 + len(was)] == was:
                    yield f'fn {a:x} {rest}' + (f' {sig or "-"} {at:x}' if sig is not None else '')
    lines = []
    b = open(f'{out}/c.elf', 'rb').read()
    shoff, = struct.unpack('>I', b[0x20:0x24])
    shent, shnum = struct.unpack('>HH', b[0x2E:0x32])
    for i in range(shnum):
        s = struct.unpack('>10I', b[shoff + i * shent:shoff + i * shent + 40])
        if s[2] & 2 and s[5] and s[3] >> 24 == 0x9F:
            lines.append(f'zero {s[3]:x} {s[5]:x}' if s[1] == 8 else f'load {s[3]:x} {out}/c.elf {s[4]:x} {s[5]:x}')
    for ad, off, size in org.sections:
        if ad >> 28 < 8 and ad and (not mapped or ad in loaded):
            lines.append(f'load {ad:x} {org.path} {off:x} {size:x}')
    lines += [f'tlb {t}' for t in sc['tlb']] + ['fr1'] * bool(sc['fr1'])
    for n, k in HOOKS.items():
        if n in org.glob: lines.append(f'hook {org.glob[n]:x} {k}')
    for n in QUIET:
        if n in org.glob: lines.append(f'hook {org.glob[n]:x} ret 0')
    if sc['message']:
        lines.append(f"message {sc['message'][0]}")
    for h in sc['hook']:
        n, v = (h.split() + ['0'])[:2]
        at = org.find(n, '', False) or int(n, 16)
        lines.append(f'hook {at:x} {v}' if v in HOOKS.values() else f'hook {at:x} ret {v}')
    pokes = []
    for h in sc['poke']:
        n, v, times = (h.split() + ['1'])[:3]
        at = org.find(n, '', False) or int(n, 16)
        pokes += [f'poke {at + 4 * i:x} {v}' for i in range(int(times))]
    calls = [*pokes]
    for fr in sc['frame']:
        n, *args = fr.split()
        args = [f'{org.find(x[1:], "", False):x}' if x[0] == '&' else x for x in args]
        m = re.fullmatch(r'(\w+)\[(\w+)\]', n)
        at = f'*{org.find(m[1], "", False):x}[{org.find(m[2], "", False):x}]' if m else f'{org.find(n, "", False):x}'
        calls.append(f'call {at} 1 ' + ' '.join(args))
    calls *= int(opt['--frames'])
    for n in sc['loop']:
        n, *inside = n.split()
        at = org.find(n, '', False) or int(n, 16)
        head = loop_head(n, at, org, rams[0], org.find(inside[0], '', False) if inside else None)
        print(f'  the loop of {n} starts at {head:x}')
        calls.append(f"loop {at:x} {head:x} {opt['--frames']}")
    exe = f'{ROOT}/wii/out/shadow/shadow'
    if not os.path.exists(exe) or os.path.getmtime(exe) < os.path.getmtime(f'{HERE}/shadow.c'):
        subprocess.run(["gcc", "-O2", "-frounding-math", "-o", exe + ".new", f'{HERE}/shadow.c', '-lm'], check=True)
        os.rename(exe + ".new", exe)
    rom = (sc['rom'] or [None])[0] or next((f'{ROOT}/wii/dolphin-user/Load/WiiSDSync/n64wii/{game}/{f}' for f in
          sorted(os.listdir(f'{ROOT}/wii/dolphin-user/Load/WiiSDSync/n64wii/{game}')) if f.endswith(('.z64', '.n64'))), None)
    fuzzed, tried, cover = collections.OrderedDict(), set(), 0
    diffs, seen, left, notes, ends = collections.OrderedDict(), set(), {}, collections.Counter(), collections.Counter()
    for d, ram in zip(dumps, rams):
        with open(f'{out}/run.txt', 'w') as f:
            f.write('\n'.join([f'ram {os.path.abspath(d)}'] + ([f'rom {rom}'] if rom else []) + [f"times {opt['--times']}"] + lines + list(planned(ram)) + calls + [f"fuzz {opt['--fuzz']}"] * (opt['--fuzz'] != '0')) + '\n')
        r = subprocess.run(['nice', exe, f'{out}/run.txt'], capture_output=True, text=True, errors='replace')
        for line in r.stdout.split('\n'):
            w = line.split(' ')
            if w[0] in ('DIFF', 'STOP'):
                diffs.setdefault(w[1], (w[2], line.split(' | ', 1)[1], os.path.basename(d)))
            elif w[0] == 'COUNT':
                notes[w[1]] = max(notes[w[1]], int(w[2]))
            elif w[0] == 'SEEN':
                seen.add(w[1])
            elif w[0] == 'LEFT':
                left.setdefault(w[1], f"{w[1]} ({'returns' if w[2] == '00000000' else w[2]}: {w[3]}, C {w[4]})")
            elif w[0] == 'TRIED':
                tried.add(w[1])
            elif w[0] == 'FUZZ':
                n, m = int(w[3]), int(w[5])
                fuzzed.setdefault(w[1], (w[2], n, m, line.split(' | ', 1)[1], os.path.basename(d)))
            elif w[0] == 'COVERED':
                cover = max(cover, 100 * int(w[1]) // max(1, int(w[3])))
            elif w[0] in ('END', 'RAN', 'TOTAL'):
                if w[0] == 'END': ends[line.split(': ', 1)[-1][:150]] += 1
        if r.returncode:
            print(f'  {os.path.basename(d)}: shadow ended with {r.returncode}: {r.stderr[-300:]}')
    for e, n in ends.most_common(8):
        print(f'  the original stops, {n} times: {e}')
    print(f'{game}: {len(seen)} of {count} functions compared, {len(diffs)} differ')
    if set(left) - set(diffs):
        print('  use or leave something the original never set: ' + ', '.join(left[n] for n in sorted(set(left) - set(diffs))))
    for n, (src, what, d) in diffs.items():
        print(f'{n} ({src}{"; own: " + ",".join(own[src])[:120] if own.get(src) else ""}): {what} [{notes[n]} times, {d}]')
    if tried:
        print(f'made-up calls: {len(tried)} functions got through some ({cover}% of the code there), {len(fuzzed)} differ in some')
        for n, (src, bad, ran, what, d) in sorted(fuzzed.items(), key=lambda x: -x[1][1] / x[1][2]):
            print(f'{n} ({src}): {bad} of {ran}, {what} [{d}]')
    return bool(diffs)


if __name__ == '__main__':
    sys.exit(main())
