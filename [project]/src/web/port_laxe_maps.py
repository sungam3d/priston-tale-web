"""Converts Laxe Lore (Gamebryo) maps into whole Priston Tale stage files (fields.md).

Each Laxe Lore map (resource\\Object\\map\\<id>) becomes ONE stage .smd, written in the
stage format Ver 0.80 (DWORD face vertex indices, smSTAGE3D::LoadFile), so a map is
no longer limited to 65535 vertices and does not have to be split into pieces.

What goes into a map:
  * bottom.nif          the terrain (textured, walkable)
  * map.QMO objects     the placed props: model <id>.nif, 3x3 (rotation*scale) + position
  * TerrainObject.nif   the baked decoration (grass, flowers, small plants); thinned to
                        stay inside the face budget, never walkable
  * a water plane       at effect.ini [HEIGHT], with effect.ini [WATER]'s texture
Gamebryo is Z-up like 3ds Max, so a point maps the way the game's own ASE reader maps
Max data: world x = x, world y (height) = z, world z = y; 1 Laxe Lore unit = 1 world unit
(the characters are the same size). Every map gets its own place in the world (OFFSETS).

Collision: terrain and opaque props are walkable/solid (SMMAT_STAT_CHECK_FACE); cut-out
and see-through faces (leaves, grass, water) are not.

Outputs per map <name>:
  data:   Field\\LL\\<name>\\<name>.smd, Field\\LL\\<name>\\*.tga, Field\\map\\LL_<name>.tga
  server: Field\\LL\\<name>\\<name>.smd with only the solid terrain faces (no textures)
and a JSON report (fields: centre point, rect, counts) for field.cpp / fields.md.

Usage: python web\\port_laxe_maps.py <LaxeLore root> <data dir> <server dir> <report.json> [map ids...]
"""
import array, hashlib, json, math, os, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import llnif   # noqa: E402
import lltex   # noqa: E402

# map id, output name, shown name, kind
MAPS = [
    ('10001', 'SpritsIsland', 'Spirits Island', 'forest'),
    ('20001', 'SpritsIsland2', 'Spirits Island (2nd version)', 'forest'),
    ('10002', 'WindForest', 'Wind Forest', 'forest'),
    ('20002', 'WindForest2', 'Wind Forest (2nd version)', 'forest'),
    ('10003', 'SpritsValley', 'Spirits Valley', 'forest'),
    ('10006', 'WindVillage', 'Wind Forest Village', 'forest'),
    ('10004', 'LLDungeon1', 'Laxe Dungeon 1', 'dungeon'),
    ('10005', 'LLDungeon2', 'Laxe Dungeon 2', 'dungeon'),
    ('10009', 'LLCave1', 'Laxe Cave 1', 'dungeon'),
    ('10011', 'LLCave2', 'Laxe Cave 2', 'dungeon'),
]
# world offset of map k: x = OX, z = OZ0 + k*OZSTEP (no Laxe Lore map is over 26000 long)
OX, OZ0, OZSTEP = 196608, -163840, 32768

FACE_BUDGET = 700000            # faces per map for the browser (props + terrain + decoration)
MAX_TEX = 1024                  # bigger textures are halved
SUN = (0.45, 0.80, 0.40)        # light direction (world, towards the sun) for the baked shade
FONE = 256
HDR = b'SMD Stage data Ver 0.80'
TEMPLATE_STAGE = os.path.join('Field', 'HeartOfFire', 'HeartOfFire.smd')

SMMAT_CHECK = 1
NOTVIEW = 0x400


def norm(v):
    d = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    return (v[0] / d, v[1] / d, v[2] / d) if d > 1e-9 else (0.0, 1.0, 0.0)


def safe(name):
    base = os.path.splitext(os.path.basename(name.replace('\\', '/')))[0]
    s = ''.join(c if (c.isascii() and (c.isalnum() or c in '-_')) else '_' for c in base)
    return s.strip('_') or 'tex'


class Index:
    """Lower-case basename -> paths, for everything under resource\\Object."""
    def __init__(self, root):
        self.files = {}
        for dp, _, fs in os.walk(root):
            for f in fs:
                self.files.setdefault(f.lower(), []).append(os.path.join(dp, f))

    def find(self, name, prefer=None):
        c = self.files.get(os.path.basename(name.replace('\\', '/')).lower())
        if not c:
            return None
        if prefer:
            for p in c:
                if os.path.dirname(p).lower() == prefer.lower():
                    return p
        return c[0]


class Textures:
    def __init__(self, index, out_dirs, rel_dir, mapdir):
        self.index, self.outs, self.rel, self.mapdir = index, out_dirs, rel_dir, mapdir
        self.by_key = {}
        self.by_hash = {}
        self.names = set()
        self.samples = {}          # out name -> (16x16 rgba)
        self.missing = set()
        self.nifs = {}

    def _store(self, want, w, h, rgba):
        hsh = hashlib.blake2b(rgba, digest_size=8).hexdigest()
        if hsh in self.by_hash:
            return self.by_hash[hsh]
        while w > MAX_TEX or h > MAX_TEX:
            w, h, rgba = lltex.half(w, h, rgba)
        kind = lltex.alpha_kind(rgba)
        name = safe(want)
        n, k = name, 2
        while n.lower() in self.names:
            n = '%s_%d' % (name, k); k += 1
        self.names.add(n.lower())
        rel = '%s\\%s.tga' % (self.rel, n)
        for o in self.outs:
            p = os.path.join(o, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            lltex.write_tga(p, w, h, rgba, kind != 0)
        sw, sh, s = w, h, rgba
        while sw > 16 or sh > 16:
            sw, sh, s = lltex.half(sw, sh, s)
        self.samples[rel] = (sw, sh, s)
        res = (rel, kind)
        self.by_hash[hsh] = res
        return res

    def _load_file(self, name):
        p = self.index.find(name, self.mapdir)
        if not p:
            stem = os.path.splitext(os.path.basename(name.replace('\\', '/')))[0]
            for ext in ('.nif', '.dds', '.tga', '.bmp'):
                p = self.index.find(stem + ext, self.mapdir)
                if p:
                    break
        if not p:
            return None
        b = open(p, 'rb').read()
        ext = os.path.splitext(p)[1].lower()
        if ext == '.nif':
            try:
                n = llnif.Nif(data=b)
            except Exception:
                return None
            for blk in n.blocks:
                if blk['type'] == 'NiPixelData':
                    return lltex.from_pixel_data(n, blk)
            return None
        if ext == '.dds':
            return lltex.from_dds(b)
        if ext == '.tga':
            return lltex.from_tga(b)
        if ext == '.bmp':
            return lltex.from_bmp(b)
        return None

    def get(self, nif, src_idx, nifpath):
        """(rel name, alpha kind) for a NiSourceTexture block, or None."""
        src = nif.get(src_idx)
        if not src or src['type'] != 'NiSourceTexture':
            return None
        if src.get('pixels') is not None and src.get('pixels', -1) >= 0:
            key = (nifpath, src_idx)
        else:
            key = ('file', (src.get('file') or '').lower())
        if key in self.by_key:
            return self.by_key[key]
        res = None
        try:
            if key[0] == 'file':
                img = self._load_file(src.get('file') or '')
            else:
                pd = nif.get(src['pixels'])
                img = lltex.from_pixel_data(nif, pd) if pd and pd['type'] == 'NiPixelData' else None
        except Exception:
            img = None
        if img:
            want = src.get('file') or os.path.basename(nifpath)
            res = self._store(want, *img)
        else:
            self.missing.add(src.get('file') or '%s#%d' % (os.path.basename(nifpath), src_idx))
        self.by_key[key] = res
        return res


class Builder:
    def __init__(self, ox, oz):
        self.ox, self.oz = ox, oz
        self.vx = array.array('f'); self.vy = array.array('f'); self.vz = array.array('f')
        self.vc = array.array('h')                  # r,g,b per vertex
        self.fv = array.array('I')                  # a,b,c,mat per face
        self.uv = array.array('f')                  # 6 per face
        self.mats = {}                              # key -> index
        self.mat_list = []

    def mat(self, tex, alpha, twoside, solid, transp=0.0, invisible=False):
        key = (tex, alpha, twoside, solid, transp, invisible)
        if key not in self.mats:
            self.mats[key] = len(self.mat_list)
            self.mat_list.append(key)
        return self.mats[key]

    @property
    def nfaces(self):
        return len(self.fv) // 4

    def add(self, pts, cols, uvs, tris, matidx, flip=False):
        """pts: world (x, y-height, z) floats (before offset); cols: (r,g,b) 0..1 or None;
        uvs: (u, v) or None; tris: flat index list."""
        # A few LL models carry NaN/inf in their data (Spirits Valley): drop a shape with
        # bad positions, and zero bad UVs and colours.
        fin = math.isfinite
        if not all(fin(x) and fin(y) and fin(z) for x, y, z in pts):
            return
        if uvs:
            uvs = [(u if fin(u) else 0.0, v if fin(v) else 0.0) for u, v in uvs]
        if cols:
            cols = [c if all(fin(e) for e in c) else (1.0, 1.0, 1.0) for c in cols]
        base = len(self.vx)
        for k, (x, y, z) in enumerate(pts):
            self.vx.append(x + self.ox); self.vy.append(y); self.vz.append(z + self.oz)
        shade = self._shade(pts, tris)
        for k in range(len(pts)):
            c = cols[k] if cols else (1.0, 1.0, 1.0)
            s = shade[k] * 255
            self.vc.extend((min(400, int(c[0] * s)), min(400, int(c[1] * s)), min(400, int(c[2] * s))))
        for t in range(0, len(tris) - 2, 3):
            a, b, c = tris[t], tris[t + 1], tris[t + 2]
            if flip:
                b, c = c, b
            self.fv.extend((base + a, base + b, base + c, matidx))
            if uvs:
                self.uv.extend((uvs[a][0], uvs[a][1], uvs[b][0], uvs[b][1], uvs[c][0], uvs[c][1]))
            else:
                self.uv.extend((0, 0, 0, 0, 0, 0))

    @staticmethod
    def _shade(pts, tris):
        n = [[0.0, 0.0, 0.0] for _ in pts]
        for t in range(0, len(tris) - 2, 3):
            a, b, c = tris[t], tris[t + 1], tris[t + 2]
            p, q, r = pts[a], pts[b], pts[c]
            ux, uy, uz = q[0] - p[0], q[1] - p[1], q[2] - p[2]
            vx, vy, vz = r[0] - p[0], r[1] - p[1], r[2] - p[2]
            nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
            for i in (a, b, c):
                n[i][0] += nx; n[i][1] += ny; n[i][2] += nz
        out = []
        for v in n:
            d = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
            if d < 1e-9:
                out.append(1.0)
                continue
            # faces can face either way in the source: light both sides alike
            dot = abs(v[0] * SUN[0] + v[1] * SUN[1] + v[2] * SUN[2]) / d
            up = abs(v[1]) / d
            out.append(0.62 + 0.38 * dot + 0.08 * up)
        return out


def nif_shapes(nif, root_R=(1, 0, 0, 0, 1, 0, 0, 0, 1), root_T=(0, 0, 0), root_S=1.0, keep=None):
    """Yields (shape, data, R, T, S, props, billboard) for every visible triangle shape."""
    out = []

    def rec(i, R, T, S, props, bb, path):
        b = nif.get(i)
        if b is None or b.get('r') is None:
            return
        if b['flags'] & 1:
            return
        lr, lt, ls = b['r'], b['t'], b['s']
        nt = tuple(T[j] + S * sum(lt[k] * R[k * 3 + j] for k in range(3)) for j in range(3))
        nr = llnif.mat_mul(lr, R)
        ns = S * ls
        pr = dict(props)
        for p in b.get('props') or ():
            pb = nif.get(p)
            if pb:
                pr[pb['type']] = pb
        if b['type'] in ('NiTriShape', 'NiTriStrips'):
            d = nif.get(b['data'])
            if d and d.get('verts') and d.get('tris') and b.get('skin', -1) < 0:
                if keep is None or keep(i):
                    out.append((b, d, nr, nt, ns, pr, bb))
            return
        kids = b.get('children') or ()
        if b['type'] == 'NiLODNode' and kids:
            kids = kids[:1]
        if b['type'] == 'NiSwitchNode' and kids:
            kids = kids[b.get('index', 0):b.get('index', 0) + 1]
        isbb = bb or b['type'] == 'NiBillboardNode'
        for c in kids:
            rec(c, nr, nt, ns, pr, isbb, path)
    rec(0, root_R, root_T, root_S, {}, False, '')
    return out


def shape_triangles(nif, sh):
    b, d, R, T, S, props, bb = sh
    return len(d['tris']) // 3


def add_shape(bld, tex, nif, nifpath, sh, role):
    """role: 'terrain', 'prop', 'deco'."""
    b, d, R, T, S, props, bb = sh
    v = d['verts']
    nv = d['nv']
    pts = []
    for k in range(nv):
        x, y, z = v[3 * k], v[3 * k + 1], v[3 * k + 2]
        wx = T[0] + S * (x * R[0] + y * R[3] + z * R[6])
        wy = T[1] + S * (x * R[1] + y * R[4] + z * R[7])
        wz = T[2] + S * (x * R[2] + y * R[5] + z * R[8])
        pts.append((wx, wz, wy))          # Max/Gamebryo z-up -> world y-up
    # colours
    cols = None
    vcp = props.get('NiVertexColorProperty')
    if d.get('colors') and (vcp is None or vcp.get('vmode', 2) != 0):
        c = d['colors']
        cols = [(c[4 * k], c[4 * k + 1], c[4 * k + 2]) for k in range(nv)]
        # very dark baked colours would make the map black under our own lighting
        avg = sum(sum(q) for q in cols) / (3 * nv)
        if avg < 0.25:
            cols = None
    # texture
    tp = props.get('NiTexturingProperty')
    texres = None
    uvs = None
    if tp and tp.get('base'):
        texres = tex.get(nif, tp['base']['source'], nifpath)
        us = tp['base'].get('uvset', 0)
        if d['uvs']:
            uvl = d['uvs'][us if us < len(d['uvs']) else 0]
            uvs = [(uvl[2 * k], uvl[2 * k + 1]) for k in range(nv)]
            tr = tp['base'].get('transform')
            if tr:
                tu, tv, su, sv = tr[0], tr[1], tr[2] or 1.0, tr[3] or 1.0
                uvs = [(u * su + tu, w * sv + tv) for u, w in uvs]
    ap = props.get('NiAlphaProperty')
    blend = bool(ap and ap['flags'] & 1)
    test = bool(ap and ap['flags'] & 0x200)
    st = props.get('NiStencilProperty')
    twoside = bool(st and st.get('draw') == 3)
    mp = props.get('NiMaterialProperty')
    transp = 0.0
    if mp and mp['alpha'] < 0.95:
        transp = round(1.0 - max(0.0, mp['alpha']), 2)
    alpha = 0
    if texres and texres[1] and (blend or test):
        alpha = texres[1]
    if alpha:
        twoside = True
    texname = texres[0] if texres else None
    solid = role != 'deco' and not alpha and transp == 0.0 and not bb
    if role == 'terrain' and not alpha:
        solid = True
    m = bld.mat(texname, 1 if alpha else 0, twoside, solid, transp)
    tris = d['tris']
    if uvs is None and texname:
        uvs = [(0.0, 0.0)] * nv
    bld.add(pts, cols, uvs, tris, m)
    if bb:
        # a billboard turns to the camera in Laxe Lore; here add a copy turned 90 degrees
        # about its own vertical axis (a cross) so it is not paper-thin from the side
        cx = sum(p[0] for p in pts) / nv
        cz = sum(p[2] for p in pts) / nv
        pts2 = [(cx + (p[2] - cz), p[1], cz - (p[0] - cx)) for p in pts]
        bld.add(pts2, cols, uvs, tris, bld.mat(texname, 1 if alpha else 0, True, False, transp))
    return len(tris) // 3


def read_qmo(path):
    b = open(path, 'rb').read()
    w, h = struct.unpack_from('<HH', b, 0)
    offs = struct.unpack_from('<%dI' % (w * h), b, 4)
    objs = []
    for o in offs:
        if o <= 0 or o + 4 > len(b):
            continue
        n = struct.unpack_from('<I', b, o)[0]
        p = o + 4
        for _ in range(n):
            if p + 68 > len(b):
                break
            mid = struct.unpack_from('<I', b, p)[0]
            m = struct.unpack_from('<9f', b, p + 4)
            px, ph, py = struct.unpack_from('<3f', b, p + 40)     # QMO stores x, height, y
            objs.append((mid, m, (px, py, ph)))
            p += 68
    return objs


def read_pmo(path):
    lines = [l.strip() for l in open(path, 'r', encoding='latin-1').read().splitlines()]
    n = int(lines[0])
    objs, k = [], 2
    for _ in range(n):
        if k + 5 >= len(lines):
            break
        mid = int(lines[k])
        m = [float(x) for x in (lines[k + 1] + ' ' + lines[k + 2] + ' ' + lines[k + 3]).split()]
        pos = tuple(float(x) for x in lines[k + 4].split())
        objs.append((mid, tuple(m), pos))
        k += 6
    return objs


def read_ini(path):
    out, sec = {}, None
    if not os.path.exists(path):
        return out
    for l in open(path, 'r', encoding='latin-1').read().splitlines():
        l = l.strip()
        if l.startswith('['):
            sec = l.strip('[]').upper()
            out.setdefault(sec, [])
        elif l and sec:
            out[sec].append(l)
    return out


def area_lists(vx, vz, fv, faces):
    cells = {}
    for f in faces:
        a, b, c = fv[4 * f], fv[4 * f + 1], fv[4 * f + 2]
        xs = (int(vx[a]) >> 6, int(vx[b]) >> 6, int(vx[c]) >> 6)
        zs = (int(vz[a]) >> 6, int(vz[b]) >> 6, int(vz[c]) >> 6)
        x0, x1 = min(xs), max(xs) + 1
        z0, z1 = min(zs), max(zs) + 1
        if x1 - x0 > 256:
            x0, x1 = 0, 256
        if z1 - z0 > 256:
            z0, z1 = 0, 256
        seen = set()
        for cx in range(x0, x1):
            for cz in range(z0, z1):
                key = ((cx & 255), (cz & 255))
                if key in seen:
                    continue
                seen.add(key)
                cells.setdefault(key, []).append(f)
    return cells


def write_stage(path, template, bld, faces, mats, server):
    """faces: list of face indices of bld to write; mats: material keys (index = face mat)."""
    tb = open(template, 'rb').read()
    # vertices used by these faces
    remap = {}
    order = []
    for f in faces:
        for j in range(3):
            v = bld.fv[4 * f + j]
            if v not in remap:
                remap[v] = len(order)
                order.append(v)
    nv, nf = len(order), len(faces)
    if server:
        mat_of = lambda f: 0
        mats = [(None, 0, False, True, 0.0, False)]
    else:
        mat_of = lambda f: bld.fv[4 * f + 3]
    textured = [m[0] is not None for m in mats]
    ntl = sum(1 for f in faces if textured[mat_of(f)])

    # area grid
    vx = [bld.vx[v] for v in order]
    vz = [bld.vz[v] for v in order]
    fv = array.array('I')
    for f in faces:
        fv.extend((remap[bld.fv[4 * f]], remap[bld.fv[4 * f + 1]], remap[bld.fv[4 * f + 2]], mat_of(f)))
    cells = area_lists(vx, vz, fv, range(nf))
    warea = sum(len(l) + 1 for l in cells.values())

    xs = [int(x * FONE) for x in vx]
    zs = [int(z * FONE) for z in vz]
    rect = (min(xs), min(zs), max(xs), max(zs))

    head = bytearray(tb[:0x22C])
    head[0:24] = HDR + b'\0' * (24 - len(HDR))
    struct.pack_into('<ii', head, 24, 0, len(mats))       # ObjCounter, MatCounter
    cls = bytearray(tb[0x22C:0x402A0])
    struct.pack_into('<I', cls, 0, 0)                       # Head
    cls[4:4 + 0x40000] = bytes(0x40000)
    for (cx, cz) in cells:
        struct.pack_into('<I', cls, 4 + (cx * 256 + cz) * 4, 1)
    TL = 0x10000000
    base = 0x40230 - 0x22C
    vals = dict(AreaList=0, AreaListCnt=0, MemMode=0, SumCount=0, CalcSumCount=0, Vertex=0x20000000,
                Face=0x30000000, TexLink=TL, smLight=0, MatGrp=0x40000000, StageObject=0, smMaterial=0x50000000,
                nVertex=nv, nFace=nf, nTexLink=ntl, nLight=0, nVertColor=0)
    for k, n in enumerate(['AreaList', 'AreaListCnt', 'MemMode', 'SumCount', 'CalcSumCount', 'Vertex', 'Face',
                           'TexLink', 'smLight', 'MatGrp', 'StageObject', 'smMaterial', 'nVertex', 'nFace',
                           'nTexLink', 'nLight', 'nVertColor']):
        struct.pack_into('<I', cls, base + 4 * k, vals[n] & 0xFFFFFFFF)
    # Contrast, Bright, VectLight kept from the template
    struct.pack_into('<II', cls, 0x40288 - 0x22C, 0x60000000, warea)
    struct.pack_into('<4i', cls, 0x40290 - 0x22C, *rect)

    out = bytearray()
    out += head + cls
    # materials
    grp = bytearray(88)
    struct.pack_into('<IIIiii', grp, 0, 0, 0x50000000, len(mats), 0, len(mats), 0)
    out += grp
    for (tname, alpha, twoside, solid, transp, invisible) in mats:
        m = bytearray(320)
        struct.pack_into('<II', m, 0, 1, 1 if tname else 0)
        if tname:
            struct.pack_into('<I', m, 8, 0x70000000)
        struct.pack_into('<I', m, 27 * 4, 1 if alpha else 0)     # MapOpacity
        struct.pack_into('<I', m, 29 * 4, 1)                     # BlendType ALPHA
        struct.pack_into('<I', m, 30 * 4, 1)                     # Shade
        struct.pack_into('<I', m, 31 * 4, 1 if twoside else 0)   # TwoSide
        struct.pack_into('<3f', m, 33 * 4, 0.588, 0.588, 0.588)  # Diffuse
        struct.pack_into('<f', m, 36 * 4, transp)                # Transparency
        struct.pack_into('<I', m, 41 * 4, NOTVIEW if invisible else 0)
        struct.pack_into('<I', m, 42 * 4, SMMAT_CHECK if solid else 0)
        out += m
        blob = b''
        if tname:
            n = tname.encode('latin-1')
            blob = n + b'\0' + (n if alpha else b'') + b'\0'
        out += struct.pack('<i', len(blob)) + blob
    # vertices
    va = bytearray(28 * nv)
    for k, v in enumerate(order):
        r, g, b = bld.vc[3 * v], bld.vc[3 * v + 1], bld.vc[3 * v + 2]
        struct.pack_into('<IIiii4h', va, 28 * k, 0, 0, xs[k], int(bld.vy[v] * FONE), zs[k], r, g, b, 255)
    out += va
    # faces
    fa = bytearray(36 * nf)
    ys = [int(bld.vy[v]) for v in order]
    tl_i = 0
    for k, f in enumerate(faces):
        a, b, c, m = fv[4 * k], fv[4 * k + 1], fv[4 * k + 2], fv[4 * k + 3]
        p1 = (xs[a] >> 8, ys[a], zs[a] >> 8)
        p2 = (xs[b] >> 8, ys[b], zs[b] >> 8)
        p3 = (xs[c] >> 8, ys[c], zs[c] >> 8)
        i_ = (p2[1] - p1[1]) * (p3[2] - p1[2]) - (p2[2] - p1[2]) * (p3[1] - p1[1])
        j_ = (p2[2] - p1[2]) * (p3[0] - p1[0]) - (p2[0] - p1[0]) * (p3[2] - p1[2])
        k_ = (p2[0] - p1[0]) * (p3[1] - p1[1]) - (p2[1] - p1[1]) * (p3[0] - p1[0])
        d = math.sqrt(i_ * i_ + j_ * j_ + k_ * k_)
        nn = (int(i_ / d * 32767), int(j_ / d * 32767), int(k_ / d * 32767)) if d > 0 else (0, 0, 0)
        tl = 0
        if textured[m]:
            tl = TL + 32 * tl_i
            tl_i += 1
        struct.pack_into('<II4II4h', fa, 36 * k, 0, 0, a, b, c, m, tl, nn[0], nn[1], nn[2], 0)
    out += fa
    # texture links
    ta = bytearray(32 * ntl)
    t = 0
    for k, f in enumerate(faces):
        if textured[fv[4 * k + 3]]:
            u = bld.uv[6 * f:6 * f + 6]
            struct.pack_into('<6fII', ta, 32 * t, u[0], u[2], u[4], u[1], u[3], u[5], 0, 0)
            t += 1
    out += ta
    # area lists: z outer, x inner (as SaveFile)
    al = array.array('I')
    for cz in range(256):
        for cx in range(256):
            l = cells.get((cx, cz))
            if l:
                al.append(len(l) + 1)
                al.append(len(l))
                al.extend(l)
    out += al.tobytes()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as fp:
        fp.write(out)
    return dict(vertices=nv, faces=nf, texlinks=ntl, materials=len(mats), cells=len(cells),
                rect=[v / FONE for v in rect], bytes=len(out))


def render_minimap(bld, tex, size=512, water=None):
    """Top-down picture of the map (for Field\\map) + a height grid of the solid ground."""
    x0, x1 = min(bld.vx), max(bld.vx)
    z0, z1 = min(bld.vz), max(bld.vz)
    sx, sz = (size - 1) / max(1.0, x1 - x0), (size - 1) / max(1.0, z1 - z0)
    img = bytearray(size * size * 3)
    zb = [-1e30] * (size * size)
    ground = [-1e30] * (size * size)
    for k in range(size * size):
        img[3 * k:3 * k + 3] = b'\x20\x30\x50'
    nf = bld.nfaces
    for f in range(nf):
        a, b, c, m = bld.fv[4 * f], bld.fv[4 * f + 1], bld.fv[4 * f + 2], bld.fv[4 * f + 3]
        key = bld.mat_list[m]
        tname, alpha, _, solid, transp, invis = key
        if invis:
            continue
        col = (150, 150, 150)
        if tname and tname in tex.samples:
            sw, sh, s = tex.samples[tname]
            u = (bld.uv[6 * f] + bld.uv[6 * f + 2] + bld.uv[6 * f + 4]) / 3
            v = (bld.uv[6 * f + 1] + bld.uv[6 * f + 3] + bld.uv[6 * f + 5]) / 3
            px = int((u % 1.0) * sw) % sw
            py = int((v % 1.0) * sh) % sh
            q = (py * sw + px) * 4
            if alpha and s[q + 3] < 128:
                continue
            col = (s[q], s[q + 1], s[q + 2])
        vc = [(bld.vc[3 * i] + bld.vc[3 * i + 1] + bld.vc[3 * i + 2]) / 3 for i in (a, b, c)]
        sh_ = sum(vc) / 3 / 255
        col = tuple(min(255, int(cc * sh_)) for cc in col)
        # the game's minimap has the largest z at the top (playsub.cpp: StageRect.bottom - pZ)
        pts = [((bld.vx[i] - x0) * sx, (z1 - bld.vz[i]) * sz, bld.vy[i]) for i in (a, b, c)]
        mnx, mxx = int(min(p[0] for p in pts)), int(max(p[0] for p in pts)) + 1
        mnz, mxz = int(min(p[1] for p in pts)), int(max(p[1] for p in pts)) + 1
        (ax, az, ay), (bx, bz, by), (cx, cz, cy) = pts
        den = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz)
        if mxx - mnx <= 1 and mxz - mnz <= 1 or abs(den) < 1e-9:
            cells = [(int((ax + bx + cx) / 3), int((az + bz + cz) / 3), (ay + by + cy) / 3)]
        else:
            cells = []
            for pz in range(max(0, mnz), min(size, mxz + 1)):
                for px in range(max(0, mnx), min(size, mxx + 1)):
                    w0 = ((bz - cz) * (px - cx) + (cx - bx) * (pz - cz)) / den
                    w1 = ((cz - az) * (px - cx) + (ax - cx) * (pz - cz)) / den
                    w2 = 1 - w0 - w1
                    if w0 >= -0.02 and w1 >= -0.02 and w2 >= -0.02:
                        cells.append((px, pz, w0 * ay + w1 * by + w2 * cy))
        for px, pz, h in cells:
            if 0 <= px < size and 0 <= pz < size:
                k = pz * size + px
                if transp > 0:
                    if h > zb[k]:
                        for i in range(3):
                            img[3 * k + i] = int(img[3 * k + i] * transp + col[i] * (1 - transp))
                    continue
                if h > zb[k]:
                    zb[k] = h
                    img[3 * k:3 * k + 3] = bytes(col)
                if solid and h > ground[k]:
                    ground[k] = h
    return img, ground, (x0, z0, x1, z1)


def write_minimap(path, img, size):
    # world z grows down the picture in the game's minimap (top = StageMapRect.top = smallest z)
    hdr = struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, size, size, 24, 0x20)
    px = bytearray(size * size * 3)
    px[0::3] = img[2::3]; px[1::3] = img[1::3]; px[2::3] = img[0::3]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as fp:
        fp.write(hdr + bytes(px))


def pick_centre(ground, rect, size, water_y):
    x0, z0, x1, z1 = rect
    best, bd = None, None
    for pz in range(2, size - 2):
        for px in range(2, size - 2):
            h = ground[pz * size + px]
            if h < -1e29 or (water_y is not None and h < water_y + 30):
                continue
            ok = True
            for dz in (-2, 0, 2):
                for dx in (-2, 0, 2):
                    h2 = ground[(pz + dz) * size + px + dx]
                    if h2 < -1e29 or abs(h2 - h) > 40:
                        ok = False
            if not ok:
                continue
            d = (px - size / 2) ** 2 + (pz - size / 2) ** 2
            if bd is None or d < bd:
                best, bd = (px, pz, h), d
    if not best:
        return (x0 + x1) / 2, (z0 + z1) / 2, None
    px, pz, h = best
    return x0 + (px + 0.5) * (x1 - x0) / size, z1 - (pz + 0.5) * (z1 - z0) / size, h


def convert(root, mid, name, k, data_dir, server_dir, index, template):
    mapdir = os.path.join(root, 'resource', 'Object', 'map', mid)
    files = {f.lower(): os.path.join(mapdir, f) for f in os.listdir(mapdir)}
    ox, oz = OX, OZ0 + k * OZSTEP
    bld = Builder(ox, oz)
    rel = 'Field\\LL\\%s' % name
    tex = Textures(index, [data_dir], rel, mapdir)
    nifs = {}
    report = dict(id=mid, name=name, offset=[ox, oz], parts={}, skipped=[])

    def load(p):
        if p not in nifs:
            try:
                n = llnif.Nif(p)
                nifs[p] = n
            except Exception as e:      # noqa
                nifs[p] = None
                report['skipped'].append('%s: %s' % (os.path.basename(p), e))
        return nifs[p]

    # terrain
    tris = 0
    for fn in ('bottom.nif',):
        p = files.get(fn)
        if p and load(p):
            n = nifs[p]
            for sh in nif_shapes(n):
                tris += add_shape(bld, tex, n, p, sh, 'terrain')
    report['parts']['terrain'] = tris
    terrain_faces = bld.nfaces

    # props
    objs = []
    if 'map.qmo' in files:
        objs = read_qmo(files['map.qmo'])
    elif 'map.pmo' in files:
        objs = read_pmo(files['map.pmo'])
    tris = 0
    missing = set()
    foliage = []                        # (instance number, nif, path, shapes) of all-see-through props
    for k_, (mid_, m, pos) in enumerate(objs):
        p = files.get('%d.nif' % mid_) or index.find('%d.nif' % mid_, mapdir)
        if not p:
            missing.add(mid_)
            continue
        n = load(p)
        if not n:
            continue
        # placement matrix (rotation * scale) in the same row-vector form as the .nif files
        shapes = nif_shapes(n, tuple(m), pos, 1.0)
        if shapes and all(s[5].get('NiAlphaProperty') and s[5]['NiAlphaProperty']['flags'] & 0x201 for s in shapes):
            foliage.append((k_, n, p, shapes))
            continue
        for sh in shapes:
            tris += add_shape(bld, tex, n, p, sh, 'prop')
    report['parts']['props'] = tris
    report['parts']['prop_objects'] = len(objs)
    report['missing_models'] = sorted(missing)

    # decoration (baked TerrainObject + see-through props such as grass clumps), thinned
    # evenly to the budget
    deco = [(k_, n, p, s) for k_, n, p, shapes in foliage for s in shapes]
    p = files.get('terrainobject.nif')
    if p and load(p):
        n = nifs[p]
        deco += [(1000000 + s[0]['index'], n, p, s) for s in nif_shapes(n)]
    total = sum(shape_triangles(n, s) for _, n, _, s in deco)
    room = max(0, FACE_BUDGET - bld.nfaces)
    frac = 1.0 if total <= room else room / total
    tris = 0
    for key, n, p, s in deco:
        h = zlib.crc32(struct.pack('<i', key)) / 0xFFFFFFFF
        if h <= frac:
            tris += add_shape(bld, tex, n, p, s, 'deco')
    report['parts']['decoration'] = tris
    report['parts']['decoration_source'] = total
    report['parts']['decoration_kept'] = round(frac, 3)

    # water
    ini = read_ini(files.get('effect.ini', ''))
    water_y = None
    if ini.get('HEIGHT'):
        try:
            water_y = float(ini['HEIGHT'][0])
        except ValueError:
            water_y = None
    if water_y is not None and bld.nfaces:
        wt = None
        for wn in ini.get('WATER', []):
            wp = index.find(wn, mapdir)
            if wp:
                wn_ = load(wp)
                if wn_:
                    for blk in wn_.blocks:
                        if blk['type'] == 'NiSourceTexture':
                            wt = tex.get(wn_, blk['index'], wp)
                            if wt:
                                break
            if wt:
                break
        x0, x1 = min(bld.vx) - ox, max(bld.vx) - ox
        z0, z1 = min(bld.vz) - oz, max(bld.vz) - oz
        step = 1024
        m = bld.mat(wt[0] if wt else None, 0, True, False, 0.35)
        nx, nz = int((x1 - x0) // step) + 1, int((z1 - z0) // step) + 1
        for i in range(nx):
            for j in range(nz):
                ax, az = x0 + i * step, z0 + j * step
                pts = [(ax, water_y, az), (ax + step, water_y, az), (ax + step, water_y, az + step), (ax, water_y, az + step)]
                uvs = [(i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1)]
                bld.add(pts, None, uvs, [0, 2, 1, 0, 3, 2], m)
        report['water'] = water_y

    report['textures'] = len(tex.by_hash)
    report['textures_missing'] = sorted(tex.missing)[:50]
    report['textures_missing_count'] = len(tex.missing)

    # minimap + centre
    size = 512
    img, ground, rect = render_minimap(bld, tex, size, water_y)
    write_minimap(os.path.join(data_dir, 'Field', 'map', 'LL_%s.tga' % name), img, size)
    cx, cz, cy = pick_centre(ground, rect, size, water_y)
    report['centre'] = [int(cx), int(cz)]
    report['centre_height'] = cy

    allf = list(range(bld.nfaces))
    report['client'] = write_stage(os.path.join(data_dir, rel, name + '.smd'), template, bld, allf, bld.mat_list, False)
    # the server gets the solid terrain only (monster heights and spawns): it is a 32-bit
    # process close to its address space limit, and players' own collision is client side
    solid = [f for f in range(terrain_faces) if bld.mat_list[bld.fv[4 * f + 3]][3]] or \
        [f for f in allf if bld.mat_list[bld.fv[4 * f + 3]][3]]
    report['server'] = write_stage(os.path.join(server_dir, rel, name + '.smd'), template, bld, solid, bld.mat_list, True)
    return report


def main():
    root, data_dir, server_dir, rep = sys.argv[1:5]
    only = set(sys.argv[5:])
    index = Index(os.path.join(root, 'resource', 'Object'))
    template = os.path.join(data_dir, TEMPLATE_STAGE)
    reports = []
    if os.path.exists(rep):
        reports = json.load(open(rep, encoding='utf-8'))
    done = {r['id']: r for r in reports}
    for k, (mid, name, shown, kind) in enumerate(MAPS):
        if only and mid not in only:
            continue
        print('==', mid, name, flush=True)
        r = convert(root, mid, name, k, data_dir, server_dir, index, template)
        r.update(shown=shown, kind=kind, order=k)
        done[mid] = r
        print(json.dumps({x: r[x] for x in ('parts', 'centre', 'textures', 'textures_missing_count', 'client', 'server')}), flush=True)
        json.dump(sorted(done.values(), key=lambda q: q['order']), open(rep, 'w', encoding='utf-8'), indent=1)


if __name__ == '__main__':
    main()
