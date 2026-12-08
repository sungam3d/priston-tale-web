"""Producers: `X.LParam = (DWORD)str;` -> `X.LParam = PT_STR32(str);` on the given lines.
Consumer: inside RecordHackLogFile, wrap lpTransCommand->(L|S|E|Lx|Sx|Ex)Param in wsprintf args with HLP()."""
import re, sys
src = r'C:\SunnyZ\PristonBuild\src'

def rw(path, fn):
    raw = open(path, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    t = raw.decode('utf-8-sig')
    t2 = fn(t)
    open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + t2.encode('utf-8'))

producers = {
    r'SrcServer\OnSever.cpp': [11537, 11538, 12789, 12834, 13621, 13743, 13771, 13913, 14007, 14077, 14155, 14166, 14218,
        14638, 14662, 14795, 14820, 14978, 15058, 16513, 21912, 22314, 22315, 22323, 22324, 22354, 22355, 22364, 22365,
        22745, 22746, 22747, 22934, 22935, 22956, 22957, 23075, 23076, 23139, 23217, 23218, 23310, 23311, 23369, 23370,
        23397, 23398, 24010, 25240, 25257, 25276, 25602, 27026, 27027, 27172, 27173, 37323, 37324],
    'record.cpp': [2597, 3232, 3265, 3366, 3378, 3994],
    r'SrcServer\PartySever.cpp': [966, 997, 1027],
}
pat = re.compile(r'=\s*\(\s*(DWORD|int)\s*\)\s*(.+?)\s*;')
for f, lines in producers.items():
    def fix(t, lines=lines, f=f):
        nl = '\r\n' if '\r\n' in t else '\n'
        L = t.split(nl)
        for n in lines:
            s = L[n - 1]
            m = pat.search(s)
            if not m:
                sys.exit('no match %s:%d: %s' % (f, n, s))
            L[n - 1] = s[:m.start()] + '= PT_STR32( ' + m.group(2) + ' );' + s[m.end():]
        return nl.join(L)
    rw(src + '\\' + f, fix)
    print(f, len(lines), 'producers')

def fix_consumer(t):
    a = t.index('int RecordHackLogFile( rsPLAYINFO *lpPlayInfo , void *lpBuff )\r\n{') if '\r\n' in t else t.index('int RecordHackLogFile( rsPLAYINFO *lpPlayInfo , void *lpBuff )\n{')
    b = re.compile(r'^\}', re.M).search(t, a).end()
    body = t[a:b]
    n = [0]
    def wrap_call(m):
        call = m.group(0)
        def w(mm):
            n[0] += 1
            return 'HLP(' + mm.group(0) + ')'
        call = re.sub(r'(?<!HLP\()\(char \*\)lpTransCommand->LParam', lambda mm: '(char *)HLP(lpTransCommand->LParam)', call)
        call = re.sub(r'(?<![\w(])lpTransCommand->(LParam|SParam|EParam|LxParam|SxParam|ExParam)\b', w, call)
        call = call.replace('(char *)HLP(HLP(lpTransCommand->LParam))', '(char *)HLP(lpTransCommand->LParam)')
        return call
    body2 = re.sub(r'wsprintf\s*\((?:[^;"]|"(?:[^"\\]|\\.)*")*?\)\s*;', wrap_call, body, flags=re.S)
    body2 = body2.replace('strstr( (char *)lpTransCommand->LParam', 'strstr( (char *)HLP(lpTransCommand->LParam)')
    print('consumer: wrapped', n[0], 'params')
    return t[:a] + body2 + t[b:]

rw(src + r'\SrcServer\OnSever.cpp', fix_consumer)
