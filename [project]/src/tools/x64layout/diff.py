import glob, os, re, sys
base = os.path.dirname(os.path.abspath(__file__))
src = r'C:\SunnyZ\PristonBuild\src'
pat = re.compile(r'^(?:class|struct|union)\s+(\S+)\s+size\((\d+)\):', re.M)

def sizes(arch):
    d = {}
    for f in glob.glob(os.path.join(base, arch, '*.txt')):
        for m in pat.finditer(open(f, encoding='mbcs', errors='replace').read()):
            d[m.group(1)] = int(m.group(2))
    return d

# names defined in the project's own sources (not thirdparty / SDK)
own = set()
dre = re.compile(r'^\s*(?:typedef\s+)?(?:struct|class|union)\s+(\w+)', re.M)
tre = re.compile(r'}\s*(\w+)\s*;')
for d, dirs, files in os.walk(src):
    if 'thirdparty' in d or '\\web\\' in d + '\\' or '\\build' in d or '\\bin' in d:
        continue
    for f in files:
        if f.lower().endswith(('.h', '.hpp', '.cpp')):
            t = open(os.path.join(d, f), encoding='utf-8', errors='replace').read()
            own.update(dre.findall(t))
            own.update(tre.findall(t))

a, b = sizes('x86'), sizes('x64')
rows = [(n, a[n], b[n]) for n in a if n in b and a[n] != b[n] and n.split('::')[0] in own]
rows.sort(key=lambda r: -r[2])
print(len(a), 'x86 classes;', len(rows), 'own classes change size')
for n, x, y in rows:
    print('%-50s %10d %10d' % (n, x, y))
