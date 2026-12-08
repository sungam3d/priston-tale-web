"""For each named class, show the members whose offset first diverges between x86 and x64."""
import glob, os, re, sys
base = os.path.dirname(os.path.abspath(__file__))

def layouts(arch):
    d = {}
    for f in glob.glob(os.path.join(base, arch, '*.txt')):
        t = open(f, encoding='mbcs', errors='replace').read()
        for m in re.finditer(r'^(?:class|struct|union)\s+(\S+)\s+size\((\d+)\):\n(.*?)(?=\n\s*\n)', t, re.M | re.S):
            if m.group(1) in d:
                continue
            mem = re.findall(r'^\s*(\d+)\s*\|\s*(.*)$', m.group(3), re.M)
            d[m.group(1)] = (int(m.group(2)), [(int(o), n.strip()) for o, n in mem])
    return d

a, b = layouts('x86'), layouts('x64')
for name in sys.argv[1:]:
    if name not in a or name not in b:
        print(name, 'missing'); continue
    print('==', name, a[name][0], '->', b[name][0])
    ma = dict((n, o) for o, n in a[name][1])
    shown = 0
    prev_delta = 0
    for o, n in b[name][1]:
        if n in ma:
            delta = o - ma[n]
            if delta != prev_delta:
                print('   +%d at %-40s (x86 %d, x64 %d)' % (delta - prev_delta, n, ma[n], o))
                prev_delta = delta
                shown += 1
                if shown > 12: break
