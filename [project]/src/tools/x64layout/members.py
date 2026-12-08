"""List direct members of x86/x64-differing own structs that are themselves the cause
(a member whose size differs: pointer, time_t, size_t, intptr, or a nested struct)."""
import glob, os, re, sys
base = os.path.dirname(os.path.abspath(__file__))

def layouts(arch):
    d = {}
    for f in glob.glob(os.path.join(base, arch, '*.txt')):
        t = open(f, encoding='mbcs', errors='replace').read()
        for m in re.finditer(r'^(?:class|struct|union)\s+(\S+)\s+size\((\d+)\):\n(.*?)(?=\n\s*\n)', t, re.M | re.S):
            if m.group(1) in d:
                continue
            body = m.group(3)
            # top-level members only: lines "   off | type name" with exactly one '|' before the text
            mem = []
            for line in body.splitlines():
                mm = re.match(r'^\s*(\d+)\s*\|\s(\S.*)$', line)
                if mm and not mm.group(2).startswith('|') and not mm.group(2).startswith('+---') and not mm.group(2).startswith('<'):
                    mem.append((int(mm.group(1)), mm.group(2).strip()))
            d[m.group(1)] = (int(m.group(2)), mem)
    return d

a, b = layouts('x86'), layouts('x64')
names = [l.split()[0] for l in open(os.path.join(base, 'diff.txt')).read().splitlines()[1:]]
want = set(sys.argv[1:]) or set(names)
for n in names:
    if n not in want or n not in a or n not in b: continue
    sa, ma = a[n]; sb, mb = b[n]
    # member sizes from offsets
    def msz(mem, total):
        out = {}
        for i, (o, nm) in enumerate(mem):
            nxt = mem[i + 1][0] if i + 1 < len(mem) else total
            out[nm] = (o, nxt - o)
        return out
    xa, xb = msz(ma, sa), msz(mb, sb)
    causes = [nm for nm in xa if nm in xb and xa[nm][1] != xb[nm][1]]
    print('%s %d->%d: %s' % (n, sa, sb, '; '.join(causes[:12]) + (' ...' if len(causes) > 12 else '')))

