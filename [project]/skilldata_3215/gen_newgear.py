"""Higher-level gear for the web Priston Tale (levels 106-145).

Two sources:
  1. gear our server already has (GameServer/OpenItem/*.txt) that the item table
     (src/sinbaram/sinItem.cpp) never listed, so neither the client nor /DeckMeOut! knew it;
  2. gear in the user's SQL dump ('pt items.sql', parsed to items_sql.json) that we do not
     have at all: an OpenItem file is written for it, from the nearest item of its family.
Art (inventory .bmp, ground/hand .smd and its textures) comes from our data, else the
KPT 3.39.1 test client.

Writes:
  src/sinbaram/sinItem_NewGear.h        item table rows (#included before Gold in sinItem.cpp)
  src/sinbaram/sinItem_NewGearCodes.h   the codes, so /DeckMeOut! takes them past its "30" limit
  dist/server/GameServer/OpenItem/<code>.txt   for the SQL items
  data/image/Sinimage/Items/...         art copied from KPT
Run:  python gen_newgear.py <items_sql.json> [--write]   (dry run without --write)

WARNING (2026-12-03): code bytes are handed out afresh on every run, so running it again can
change the codes of items players already own. DB148 Titoum Boots (sinDB1|0x3000) was added to
both headers by hand; keep it.
"""
import os, re, sys, json, shutil, struct, collections

ROOT = r'C:\SunnyZ\Websites\online.priston.world'
SRC = ROOT + r'\[project]\src\sinbaram'
OI = ROOT + r'\[project]\dist\server\GameServer\OpenItem'
DATA = ROOT + r'\data\image\Sinimage\Items'
KPT = r'C:\Users\SunnyZ_Server\Downloads\KPT-PristonTale(Test)-v3.39.1-2026-10-31\PristonTale(Test)\image\Sinimage\Items'
WRITE = '--write' in sys.argv
sys.stdout.reconfigure(encoding='utf-8')
sql = json.load(open(sys.argv[1], encoding='utf-8'))

# the user: the two level-200 swords are a typo; the rest of their tier's weapons are 132
LEVEL_FIX = {'WS240': 132, 'WS241': 132}
SKIP = {'WA126'}			# Minotaur Axe: we have it as WA120
ART_BORROW = {'DS131': 'DS130'}		# Amentia Shield: no art anywhere, use Lunatic Shield's

# ---------------------------------------------------------------- item table
tab_txt = open(SRC + r'\sinItem.cpp', encoding='latin-1').read()
ROW = re.compile(r'\{(sin[A-Z]{2}\d)\|(sin\d\d|0x[0-9A-Fa-f]+)\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*([^,]+),\s*([^,]+),\s*"([^"]*)"\s*,\s*([^,]+),\s*"([^"]*)"\s*,\s*([^,]+),\s*([^,}]+)(?:,\s*([^,}]+))?\s*\}')
sinval = {m.group(1): int(m.group(2), 16) for m in re.finditer(r'#define\s+(sin\d\d)\s+0x([0-9A-Fa-f]+)', open(SRC + r'\sinItem.h', encoding='latin-1').read())}
rows, used = [], collections.defaultdict(set)
for m in ROW.finditer(tab_txt):
    fam, nn = m.group(1), m.group(2)
    b = (sinval.get(nn, 0) if nn.startswith('sin') else int(nn, 16)) >> 8
    r = dict(fam=fam, byte=b, name=m.group(3), key=m.group(4).upper(), w=m.group(5).strip(), h=m.group(6).strip(),
             folder=m.group(7), cls=m.group(8).strip(), model=m.group(9), pos=m.group(10).strip(), snd=m.group(11).strip(),
             wcls=(m.group(12) or '').strip())
    rows.append(r); used[fam].add(b)
in_table = {r['key'] for r in rows}
print('item table rows:', len(rows))

# ---------------------------------------------------------------- server item files
def read_oi(path):
    t = open(path, 'rb').read().decode('cp949', 'replace')
    g = lambda k: (re.search(r'^\*' + k + r'\s+"?([^"\r\n]*)"?', t, re.M) or [None, None])[1]
    lv = re.search(r'^\*\uB808\uBCA8\s+(\d+)', t, re.M)
    return dict(text=t, code=(g('\uCF54\uB4DC') or '').strip().upper(), name=(g('Name') or '').strip(),
                level=int(lv.group(1)) if lv else 0)
ours = {}
for f in os.listdir(OI):
    if f.lower().endswith('.txt'):
        d = read_oi(os.path.join(OI, f)); d['file'] = f
        if d['code']: ours.setdefault(d['code'], d)

GEAR_FAMS = ['WA1', 'WC1', 'WH1', 'WP1', 'WS1', 'WS2', 'WT1', 'WM1', 'WD1', 'WN1', 'WV1',
             'DA1', 'DA2', 'DS1', 'OM1', 'DB1', 'DG1', 'OA2', 'OA1', 'OR1', 'OS1']
FOLDER = {'W': 'Weapon', 'D': 'Defense', 'O': 'Accessory'}

# ---------------------------------------------------------------- art
def art_index(root):
    d = collections.defaultdict(dict)
    for sub in os.listdir(root):
        p = os.path.join(root, sub)
        if os.path.isdir(p):
            for f in os.listdir(p):
                n, e = os.path.splitext(f)
                if n.lower().startswith('it'): d[n[2:].upper()][(sub.lower(), e.lower())] = os.path.join(p, f)
    return d
OUR_ART, KPT_ART = art_index(DATA), art_index(KPT)

def art_for(code):
    """(inventory bmp, drop smd, source) from our data, else KPT"""
    for src, idx in (('ours', OUR_ART), ('kpt', KPT_ART)):
        a = idx.get(code, {})
        inv = next((p for (s, e), p in a.items() if s != 'dropitem' and e == '.bmp'), None)
        mdl = a.get(('dropitem', '.smd'))
        if inv and mdl: return inv, mdl, src
    return None, None, None

def bmp_size(p):
    h = open(p, 'rb').read(26)
    if h[:2] not in (b'BM', b'A8'): return None		# A8: the game's scrambled header (bytes 2..13 only)
    w, hh = struct.unpack('<ii', h[18:26])
    return w, abs(hh)

def smd_textures(p):
    b = open(p, 'rb').read()
    return sorted({m.group(0).decode('latin-1') for m in re.finditer(rb'[\w\-\. ]{1,60}\.(?:bmp|tga|BMP|TGA)', b)})

# the families of the new armour/robe numbers (DA3xx = armour, DA4xx = robe, as in KPT)
def table_family(code):
    f = code[:3]
    return {'DA3': 'DA1', 'DA4': 'DA2'}.get(f, f)

# ---------------------------------------------------------------- what to add
todo = []		# dict(code, name, level, fam, src: 'oi'|'sql', sqlrow)
sql_types = {}
for t, data in sql.items():
    for r in data['rows']:
        sql_types[r['code'].upper()] = (t, r)
for code, d in ours.items():
    fam = code[:3]
    if table_family(code) not in GEAR_FAMS or code in in_table or d['level'] < 100: continue
    if '(' in d['name']: continue			# (5H) etc.: timed or event copies
    name = d['name'] or (sql_types.get(code, (0, {}))[1].get('name_en') or '').strip()	# a few robes have no English name
    todo.append(dict(code=code, name=' '.join(name.split()), level=d['level'], fam=fam, src='oi'))
for code, (t, r) in sql_types.items():
    fam = code[:3]
    if table_family(code) not in GEAR_FAMS + ['OR2'] or code in ours or code in SKIP: continue
    lv = LEVEL_FIX.get(code, r.get('req_level') or 0)
    todo.append(dict(code=code, name=r['name_en'].strip(), level=lv, fam=fam, src='sql', row=r, table=t))


# ---------------------------------------------------------------- templates
def template_row(fam, w, h):
    same = [r for r in rows if r['fam'] == 'sin' + fam and r['byte'] <= 30 and r['cls'] != '0']
    sized = [r for r in same if r['w'] == w and r['h'] == h]
    pool = sized or same
    return max(pool, key=lambda r: r['byte']) if pool else None

def template_oi(fam, level):
    """the closest-level regular item of the family (not event/timed: no '(' and numbered below 50)"""
    cands = [d for c, d in ours.items() if table_family(c) == fam and '(' not in d['name'] and d['level']
             and c[3:].isdigit() and int(c[3:]) < 50]
    below = [d for d in cands if d['level'] <= level]
    pool = below or cands
    return max(pool, key=lambda d: d['level']) if below else (min(pool, key=lambda d: d['level']) if pool else None)

def free_byte(fam, want):
    taken = used['sin' + fam]
    for b in ([want] if want else []) + list(range(0x73, 0xFF)):
        if 0 < b < 0xFF and b not in taken:
            taken.add(b); return b
    raise SystemExit('no free code byte in ' + fam)

# ---------------------------------------------------------------- OpenItem text from SQL
def fmt(v):
    if v is None: return ''
    if isinstance(v, float): return ('%.3f' % v).rstrip('0').rstrip('.')
    return str(v)
def pair(r, a, b): return ('%s\t%s' % (fmt(r.get(a)), fmt(r.get(b)))).strip() if r.get(a) is not None or r.get(b) is not None else ''

def korean(s, fallback):
    """the dump's Korean names are UTF-8 read as cp1252 and saved again: undo that"""
    if not s: return fallback
    for enc in ('cp1252', 'latin-1'):
        try:
            k = s.encode(enc).decode('utf-8')
            k.encode('cp949')
            return k
        except (UnicodeEncodeError, UnicodeDecodeError):
            pass
    try:
        s.encode('cp949'); return s
    except UnicodeEncodeError:
        return fallback

MAIN = {			# key (without *) -> value from the SQL row
 '\uB0B4\uAD6C\uB825': lambda r: pair(r, 'durability_min', 'durability_max'),		# 내구력
 '\uBB34\uAC8C': lambda r: fmt(r.get('weight')),						# 무게
 '\uAC00\uACA9': lambda r: fmt(r.get('price')),						# 가격
 '\uC0DD\uCCB4': lambda r: pair(r, 'elem_organic_min', 'elem_organic_max'),		# 생체
 '\uB300\uC790\uC5F0': lambda r: pair(r, 'elem_nature_min', 'elem_nature_max'),	# 대자연
 '\uBD88': lambda r: pair(r, 'elem_fire_min', 'elem_fire_max'),				# 불
 '\uB0C9\uAE30': lambda r: pair(r, 'elem_frost_min', 'elem_frost_max'),			# 냉기
 '\uBC88\uAC1C': lambda r: pair(r, 'elem_lightning_min', 'elem_lightning_max'),	# 번개
 '\uB3C5': lambda r: pair(r, 'elem_poison_min', 'elem_poison_max'),			# 독
 '\uBB3C': lambda r: pair(r, 'elem_water_min', 'elem_water_max'),			# 물
 '\uBC14\uB78C': lambda r: pair(r, 'elem_wind_min', 'elem_wind_max'),			# 바람
 '\uACF5\uACA9\uB825': lambda r: ('%s %s\t%s %s' % tuple(fmt(r.get(k)) for k in ('atk_pow_min1', 'atk_pow_min2', 'atk_pow_max1', 'atk_pow_max2'))).strip() if r.get('atk_pow_min1') else '',	# 공격력
 '\uC0AC\uC815\uAC70\uB9AC': lambda r: fmt(r.get('range_val')),				# 사정거리
 '\uACF5\uACA9\uC18D\uB3C4': lambda r: fmt(r.get('atk_speed')),				# 공격속도
 '\uBA85\uC911\uB825': lambda r: pair(r, 'atk_rating_min', 'atk_rating_max'),		# 명중력
 '\uD06C\uB9AC\uD2F0\uCEEC': lambda r: fmt(r.get('critical')),				# 크리티컬
 '\uD761\uC218\uB825': lambda r: pair(r, 'absorb_min', 'absorb_max'),			# 흡수력
 '\uBC29\uC5B4\uB825': lambda r: pair(r, 'defence_min', 'defence_max'),			# 방어력
 '\uBE14\uB7ED\uC728': lambda r: pair(r, 'block_min', 'block_max'),			# 블럭율
 '\uC774\uB3D9\uC18D\uB3C4': lambda r: pair(r, 'move_speed_min', 'move_speed_max'),	# 이동속도
 '\uBCF4\uC720\uACF5\uAC04': lambda r: fmt(r.get('potion_storage')),			# 보유공간
 '\uC0DD\uBA85\uB825\uC7AC\uC0DD': lambda r: pair(r, 'regen_hp_min', 'regen_hp_max'),	# 생명력재생
 '\uAE30\uB825\uC7AC\uC0DD': lambda r: pair(r, 'regen_mp_min', 'regen_mp_max'),		# 기력재생
 '\uADFC\uB825\uC7AC\uC0DD': lambda r: pair(r, 'regen_stm_min', 'regen_stm_max'),	# 근력재생
 '\uC0DD\uBA85\uB825\uCD94\uAC00': lambda r: pair(r, 'add_hp_min', 'add_hp_max'),	# 생명력추가
 '\uAE30\uB825\uCD94\uAC00': lambda r: pair(r, 'add_mp_min', 'add_mp_max'),		# 기력추가
 '\uADFC\uB825\uCD94\uAC00': lambda r: pair(r, 'add_stm_min', 'add_stm_max'),		# 근력추가
 '\uB9C8\uBC95\uAE30\uC220\uC219\uB828\uB3C4': lambda r: fmt(r.get('magic_apt')),	# 마법기술숙련도
 '\uB808\uBCA8': lambda r: fmt(r.get('_level')),						# 레벨
 '\uD798': lambda r: fmt(r.get('req_strength')),						# 힘
 '\uC815\uC2E0\uB825': lambda r: fmt(r.get('req_spirit')),					# 정신력
 '\uC7AC\uB2A5': lambda r: fmt(r.get('req_talent')),						# 재능
 '\uBBFC\uCCA9\uC131': lambda r: fmt(r.get('req_agility')),					# 민첩성
 '\uAC74\uAC15': lambda r: fmt(r.get('req_health')),						# 건강
 '\uC0DD\uBA85\uB825\uC0C1\uC2B9': lambda r: pair(r, 'restore_hp_min', 'restore_hp_max'),	# 생명력상승
 '\uAE30\uB825\uC0C1\uC2B9': lambda r: pair(r, 'restore_mp_min', 'restore_mp_max'),	# 기력상승
 '\uADFC\uB825\uC0C1\uC2B9': lambda r: pair(r, 'restore_stm_min', 'restore_stm_max'),	# 근력상승
}
SPEC = [			# ** key, SQL value
 ('\uACF5\uACA9\uB825', lambda r: pair(r, 'spec_atk_pow_min', 'spec_atk_pow_max')),		# 공격력
 ('\uACF5\uACA9\uC18D\uB3C4', lambda r: fmt(r.get('spec_atk_speed'))),			# 공격속도
 ('\uBA85\uC911\uB825', lambda r: pair(r, 'spec_atk_rating_min', 'spec_atk_rating_max')),	# 명중력
 ('\uD06C\uB9AC\uD2F0\uCEEC', lambda r: fmt(r.get('spec_critical'))),				# 크리티컬
 ('\uC0AC\uC815\uAC70\uB9AC', lambda r: fmt(r.get('spec_range'))),				# 사정거리
 ('\uD761\uC218\uB825', lambda r: pair(r, 'spec_absorb_min', 'spec_absorb_max')),		# 흡수력
 ('\uBC29\uC5B4\uB825', lambda r: pair(r, 'spec_defence_min', 'spec_defence_max')),		# 방어력
 ('\uBE14\uB7ED\uC728', lambda r: pair(r, 'spec_block_min', 'spec_block_max')),			# 블럭율
 ('\uC774\uB3D9\uC18D\uB3C4', lambda r: pair(r, 'spec_move_speed_min', 'spec_move_speed_max')),	# 이동속도
 ('\uB9C8\uBC95\uC219\uB828\uB3C4', lambda r: fmt(r.get('spec_magic_apt'))),			# 마법숙련도
 ('\uC0DD\uBA85\uB825\uC7AC\uC0DD', lambda r: pair(r, 'spec_regen_hp_min', 'spec_regen_hp_max')),	# 생명력재생
 ('\uAE30\uB825\uC7AC\uC0DD', lambda r: pair(r, 'spec_regen_mp_min', 'spec_regen_mp_max')),	# 기력재생
]

def fill_missing(code, r):
    """values the SQL left empty that every wearable item has: from the family's previous item"""
    r = dict(r)
    if not r.get('weight') or not r.get('durability_min'):
        fam = code[:3]
        prev = sorted([(x.get('req_level') or 0, x) for c, (t, x) in sql_types.items()
                       if c[:3] == fam and x.get('weight') and (x.get('req_level') or 0) <= (r.get('req_level') or 999)], key=lambda p: p[0])
        if prev:
            p = prev[-1][1]
            for k in ('weight', 'durability_min', 'durability_max'):
                if not r.get(k): r[k] = p.get(k)
    return r

def make_oi(item, tmpl_text):
    r = fill_missing(item['code'], item['row'])
    r['_level'] = item['level']
    out = []
    lines = tmpl_text.splitlines()
    i = 0
    while i < len(lines):
        l = lines[i]
        s = l.strip()
        m = re.match(r'^\*([^\s*]+)(\s*)(.*)$', s)
        if s.startswith('*\uC774\uB984'): out.append('*\uC774\uB984\t\t"%s"' % korean(r.get('name_kr'), item['name'])); i += 1; continue	# 이름
        if s.startswith('*Name'): out.append('*Name\t\t"%s"' % item['name']); i += 1; continue
        if s.startswith('*\uCF54\uB4DC'): out.append('*\uCF54\uB4DC\t\t"%s"' % item['code']); i += 1; continue		# 코드
        if s.startswith('*\uC720\uB2C8\uD06C'):						# 유니크
            if r.get('unique_grade'): out.append('*\uC720\uB2C8\uD06C\t\t%s' % r['unique_grade'])
            i += 1; continue
        if s.startswith('*\uC5F0\uACB0\uD30C\uC77C'): out.append('*\uC5F0\uACB0\uD30C\uC77C\t"name\\%s.zhoon"' % item['code']); i += 1; continue	# 연결파일
        if s.startswith('//') and '\uCE90\uB9AD\uD130\uD2B9\uC131' in s:		# 캐릭터특성: rebuild the section
            out.append(l); out.append('// \uCE90\uB9AD\uD130\uBCC4 \uD2B9\uD654\uC131\uB2A5'); out.append('')
            if r.get('spec_primary'): out.append('**\uD2B9\uD654 ' + ' '.join(str(r['spec_primary']).split()))
            if r.get('spec_secondary'): out.append('**\uD2B9\uD654\uB79C\uB364 ' + ' '.join(str(r['spec_secondary']).split()))
            out.append('')
            for k, f in SPEC:
                v = f(r)
                if v: out.append('**%s\t%s' % (k, v))
            out.append('')
            i += 1
            while i < len(lines) and not lines[i].strip().startswith('*\uC5F0\uACB0\uD30C\uC77C'): i += 1
            continue
        if m and m.group(1) in MAIN and not s.startswith('**'):
            v = MAIN[m.group(1)](r)
            out.append('*%s\t\t%s' % (m.group(1), v) if v else '*%s\t\t' % m.group(1))
            i += 1; continue
        out.append(l); i += 1
    return '\r\n'.join(out) + '\r\n'

# ---------------------------------------------------------------- plan
plan, problems = [], []
for it in sorted(todo, key=lambda x: (x['fam'], x['level'], x['code'])):
    code = it['code']
    acode = ART_BORROW.get(code, code)
    inv, mdl, asrc = art_for(acode)
    if not inv:
        problems.append('%s %s: no art' % (code, it['name'])); continue
    sz = bmp_size(inv)
    if not sz:
        problems.append('%s: inventory image is not a plain BMP (%s)' % (code, inv)); continue
    w, h = 'ITEMSIZE*%d' % max(1, round(sz[0] / 22)), 'ITEMSIZE*%d' % max(1, round(sz[1] / 22))
    tfam = table_family(code)
    tr = template_row(tfam, w, h)
    if not tr:
        problems.append('%s: no table row of family %s to copy' % (code, tfam)); continue
    num = int(code[3:]) if code[3:].isdigit() else 0
    want = num if (code[:3] == tfam and num > 0 and num <= 0x72 and code[:3] not in ('DA3', 'DA4')) else 0
    it.update(art_code=acode, inv=inv, mdl=mdl, asrc=asrc, w=w, h=h, tmpl=tr, tfam=tfam, want=want)
    if it['src'] == 'sql':
        to = template_oi(tfam, it['level'])
        if not to: problems.append('%s: no item file of family %s to copy' % (code, tfam)); continue
        it['oi_tmpl'] = to
    plan.append(it)

print('to add: %d  (%d already on the server, %d from the SQL)' % (len(plan), sum(1 for p in plan if p['src'] == 'oi'), sum(1 for p in plan if p['src'] == 'sql')))
for p in plan:
    print('  %-6s %-24s lv%-4s %-4s art:%-4s %s %s  like %s%s' % (p['code'], p['name'][:24], p['level'], p['src'], p['asrc'], p['w'][9:], p['h'][9:], p['tmpl']['key'],
          ('  file like ' + p['oi_tmpl']['code']) if p['src'] == 'sql' else ''))
if problems: print('problems:\n  ' + '\n  '.join(problems))

if '--test' in sys.argv:		# rebuild an item we have from its SQL row and compare with ours
    import difflib
    code = sys.argv[sys.argv.index('--test') + 1].upper()
    row = sql_types[code][1]
    mine = make_oi(dict(code=code, name=row['name_en'].strip(), level=row['req_level'], row=row), ours[code]['text'])
    for l in difflib.unified_diff(ours[code]['text'].replace('\r', '').splitlines(), mine.replace('\r', '').splitlines(), 'ours', 'from SQL', lineterm='', n=0):
        print(l)
    sys.exit()
if not WRITE:
    print('(dry run: add --write)'); sys.exit()

# ---------------------------------------------------------------- write
H = ['// Generated by [project]/skilldata_3215/gen_newgear.py: gear of levels 106-145 (our item files the',
     '// table never listed, and the user\'s SQL items with KPT 3.39.1 art). Do not edit: run it again.', '']
C = list(H) + ['// codes /DeckMeOut! may use past its "30 and below" rule (sinItem_NewGear.h)', 'static const DWORD DeckNewGearCodes[] = {']
copied = 0
for p in plan:
    b = free_byte(p['tfam'], p['want'])
    t = p['tmpl']
    code_expr = 'sin%s|0x%04X' % (p['tfam'], b << 8)
    model = 'it' + p['art_code'] if False else p['art_code']
    wc = (',' + t['wcls']) if t['wcls'] else ''
    H.append('\t\t{%s ,"%s"\t,"%s",  %s, %s,"%s",%s,"%s" ,%s,%s%s},' % (
        code_expr, p['name'].replace('"', ''), p['code'], p['w'], p['h'], t['folder'], t['cls'], p['art_code'].lower() if t['model'].islower() else p['art_code'],
        t['pos'], t['snd'], wc))
    C.append('\t%s,\t// %s %s' % (code_expr, p['code'], p['name']))
    # art from KPT
    if p['asrc'] == 'kpt':
        for src_p, sub in ((p['inv'], t['folder']), (p['mdl'], 'DropItem')):
            dst = os.path.join(DATA, sub, os.path.basename(src_p))
            if not os.path.exists(dst): shutil.copy2(src_p, dst); copied += 1
        for tex in smd_textures(p['mdl']):
            for sub in ('DropItem', t['folder']):
                s = os.path.join(os.path.dirname(KPT), 'Items', sub, tex)
                s = s if os.path.exists(s) else os.path.join(os.path.dirname(p['mdl']), tex)
                if os.path.exists(s):
                    dst = os.path.join(DATA, 'DropItem', tex)
                    if not os.path.exists(dst): shutil.copy2(s, dst); copied += 1
                    break
    # the server's item file
    if p['src'] == 'sql':
        dst = os.path.join(OI, p['code'] + '.txt')
        open(dst, 'wb').write(make_oi(p, p['oi_tmpl']['text']).encode('cp949', 'replace'))
        # its name file: the game shows *E_NAME (a copy of the template's showed the template's name)
        zdst = os.path.join(OI, 'name', p['code'] + '.zhoon')
        open(zdst, 'wb').write(('//%s.txt\r\n\r\n*E_NAME\t\t\t"%s"\r\n' % (p['code'], p['name'].replace('"', ''))).encode('cp949', 'replace'))
C += ['\t0', '};', '']
open(SRC + r'\sinItem_NewGear.h', 'w', encoding='latin-1', newline='\r\n').write('\n'.join(H) + '\n')
open(SRC + r'\sinItem_NewGearCodes.h', 'w', encoding='latin-1', newline='\r\n').write('\n'.join(C) + '\n')
print('written: %d rows, %d art files copied' % (len(plan), copied))
