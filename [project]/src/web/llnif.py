"""Reader for Laxe Lore's Gamebryo .nif files (20.0.0.4 layout; Laxe Lore writes the
version as 90.0.0.4 = 0x5A000004 but the layout is the same).

Only what a map converter needs: scene graph, transforms, triangle geometry,
UVs, vertex colours, materials, textures (external names or embedded NiPixelData),
LOD/billboard nodes. Blocks have no stored sizes in this version, so an unknown
block type stops the parse (everything before it is kept)."""
import struct

V = 0x14000004


class R:
    def __init__(self, b, o=0):
        self.b, self.o = b, o

    def u8(self):
        v = self.b[self.o]; self.o += 1; return v

    def u16(self):
        v = struct.unpack_from('<H', self.b, self.o)[0]; self.o += 2; return v

    def i16(self):
        v = struct.unpack_from('<h', self.b, self.o)[0]; self.o += 2; return v

    def u32(self):
        v = struct.unpack_from('<I', self.b, self.o)[0]; self.o += 4; return v

    def i32(self):
        v = struct.unpack_from('<i', self.b, self.o)[0]; self.o += 4; return v

    def f32(self):
        v = struct.unpack_from('<f', self.b, self.o)[0]; self.o += 4; return v

    def fs(self, n):
        v = struct.unpack_from('<%df' % n, self.b, self.o); self.o += 4 * n; return v

    def hs(self, n):
        v = struct.unpack_from('<%dH' % n, self.b, self.o); self.o += 2 * n; return v

    def ints(self, n):
        v = struct.unpack_from('<%di' % n, self.b, self.o); self.o += 4 * n; return v

    def raw(self, n):
        v = self.b[self.o:self.o + n]; self.o += n; return v

    def s(self):
        n = self.u32()
        if n > 100000:
            raise ValueError('bad string length %d at %x' % (n, self.o))
        return self.raw(n).decode('cp949', 'replace')

    def refs(self):
        n = self.u32()
        if n > 1000000:
            raise ValueError('bad count %d at %x' % (n, self.o))
        return list(self.ints(n))


class Block(dict):
    __getattr__ = dict.get


def obj_net(r, d):
    d['name'] = r.s()
    d['extra'] = r.refs()
    d['controller'] = r.i32()


def av_object(r, d):
    obj_net(r, d)
    d['flags'] = r.u16()
    d['t'] = r.fs(3)
    d['r'] = r.fs(9)          # row-major 3x3
    d['s'] = r.f32()
    d['props'] = r.refs()
    d['collision'] = r.i32()


def node(r, d):
    av_object(r, d)
    d['children'] = r.refs()
    d['effects'] = r.refs()


def geometry(r, d):
    av_object(r, d)
    d['data'] = r.i32()
    d['skin'] = r.i32()
    if r.u8():
        d['shader'] = r.s()
        r.i32()


def geom_data(r, d):
    r.i32()                   # group id
    nv = r.u16()
    r.u8(); r.u8()            # keep / compress flags
    d['nv'] = nv
    d['verts'] = r.fs(3 * nv) if r.u8() else None
    vflags = r.u16()
    if r.u8():
        d['normals'] = r.fs(3 * nv)
        if vflags & 4096:
            r.fs(6 * nv)
    d['center'] = r.fs(3)
    d['radius'] = r.f32()
    d['colors'] = r.fs(4 * nv) if r.u8() else None
    d['uvs'] = [r.fs(2 * nv) for _ in range(vflags & 63)]
    r.u16()                   # consistency
    r.i32()                   # additional data


def tri_shape_data(r, d):
    geom_data(r, d)
    ntri = r.u16()
    r.u32()
    d['tris'] = r.hs(3 * ntri) if r.u8() else ()
    for _ in range(r.u16()):
        r.hs(r.u16())


def tri_strips_data(r, d):
    geom_data(r, d)
    r.u16()                   # num triangles
    ns = r.u16()
    lens = r.hs(ns)
    strips = [r.hs(n) for n in lens] if r.u8() else []
    tris = []
    for s in strips:
        for k in range(len(s) - 2):
            a, b, c = s[k], s[k + 1], s[k + 2]
            if a == b or b == c or a == c:
                continue
            tris += (a, b, c) if k % 2 == 0 else (a, c, b)
    d['tris'] = tuple(tris)


def tex_desc(r):
    t = {'source': r.i32()}
    t['clamp'] = r.u32()
    t['filter'] = r.u32()
    t['uvset'] = r.u32()
    if r.u8():
        t['transform'] = r.fs(5)
        r.u32()
        r.fs(2)
    return t


def texturing(r, d):
    obj_net(r, d)
    d['apply'] = r.u32()
    cnt = r.u32()
    d['count'] = cnt
    slots = ['base', 'dark', 'detail', 'gloss', 'glow', 'bump']
    for name in slots:
        if r.u8():
            d[name] = tex_desc(r)
            if name == 'bump':
                r.fs(6)
    for k in range(4):
        if cnt > 6 + k and r.u8():
            d['decal%d' % k] = tex_desc(r)
    d['shader_tex'] = []
    for _ in range(r.u32()):
        if r.u8():
            d['shader_tex'].append(tex_desc(r))
            r.u32()


def source_texture(r, d):
    obj_net(r, d)
    if r.u8():
        d['file'] = r.s()
        r.i32()
    else:
        d['file'] = r.s()      # original file name
        d['pixels'] = r.i32()
    d['layout'] = r.u32()
    d['mipmaps'] = r.u32()
    d['alpha'] = r.u32()
    r.u8()
    r.u8()


def pixel_data(r, d):
    d['format'] = r.u32()
    d['bpp'] = r.u8()
    r.u32(); r.u32(); r.u8(); r.u32()
    ch = []
    for _ in range(4):
        ch.append((r.u32(), r.u32(), r.u8(), r.u8()))
    d['channels'] = ch
    d['palette'] = r.i32()
    nm = r.u32()
    d['bytes_pp'] = r.u32()
    d['mips'] = [r.ints(3) for _ in range(nm)]
    npix = r.u32()
    nfaces = r.u32()
    d['data_off'] = r.o
    d['data_len'] = npix * nfaces
    r.o += npix * nfaces


def material(r, d):
    obj_net(r, d)
    d['ambient'] = r.fs(3)
    d['diffuse'] = r.fs(3)
    d['specular'] = r.fs(3)
    d['emissive'] = r.fs(3)
    d['gloss'] = r.f32()
    d['alpha'] = r.f32()


def alpha_prop(r, d):
    obj_net(r, d)
    d['flags'] = r.u16()
    d['threshold'] = r.u8()


def zbuf(r, d):
    obj_net(r, d)
    d['flags'] = r.u16()
    d['func'] = r.u32()


def vcol(r, d):
    obj_net(r, d)
    d['flags'] = r.u16()
    d['vmode'] = r.u32()
    d['lmode'] = r.u32()


def stencil(r, d):
    obj_net(r, d)
    r.u8()
    r.ints(6)
    d['draw'] = r.u32()        # 0 ccw-or-both? 3 = both


def flags_prop(r, d):
    obj_net(r, d)
    d['flags'] = r.u16()


def extra_string(r, d):
    d['name'] = r.s()
    d['value'] = r.s()


def time_ctrl(r, d):
    d['next'] = r.i32()
    d['flags'] = r.u16()
    r.fs(4)
    d['target'] = r.i32()


def single_interp_ctrl(r, d):
    time_ctrl(r, d)
    d['interp'] = r.i32()


def transform_interp(r, d):
    d['t'] = r.fs(3)
    d['q'] = r.fs(4)
    d['s'] = r.f32()
    d['data'] = r.i32()


def key_group(r, size):
    n = r.u32()
    if not n:
        return []
    kind = r.u32()
    keys = []
    for _ in range(n):
        t = r.f32()
        v = r.fs(size)
        if kind == 2:
            r.fs(2 * size)
        elif kind == 3:
            r.fs(3)
        keys.append((t, v))
    return keys


def keyframe_data(r, d):
    n = r.u32()
    if n:
        kind = r.u32()
        if kind != 4:
            keys = []
            for _ in range(n):
                t = r.f32()
                q = r.fs(4)
                if kind == 3:
                    r.fs(3)
                keys.append((t, q))
            d['rot'] = keys
        else:
            d['xyz'] = [key_group(r, 1) for _ in range(3)]
    d['pos'] = key_group(r, 3)
    d['scale'] = key_group(r, 1)


def range_lod(r, d):
    d['center'] = r.fs(3)
    d['levels'] = [r.fs(2) for _ in range(r.u32())]


def lod_node(r, d):
    node(r, d)
    r.u16()
    d['index'] = r.u32()
    d['lod'] = r.i32()


def billboard(r, d):
    node(r, d)
    d['mode'] = r.u16()


def float_interp(r, d):
    d['value'] = r.f32()
    d['data'] = r.i32()


def float_data(r, d):
    d['keys'] = key_group(r, 1)


def tex_transform_ctrl(r, d):
    single_interp_ctrl(r, d)
    r.u8()
    d['slot'] = r.u32()
    d['op'] = r.u32()


def dynamic_effect(r, d):
    av_object(r, d)
    r.u8()                     # switch state (since 10.1.0.106)
    d['affected'] = r.refs()


def light(r, d):
    dynamic_effect(r, d)
    d['dimmer'] = r.f32()
    d['ambient'] = r.fs(3)
    d['diffuse'] = r.fs(3)
    d['specular'] = r.fs(3)


def point_light(r, d):
    light(r, d)
    d['atten'] = r.fs(3)


def texture_effect(r, d):
    dynamic_effect(r, d)
    r.fs(9); r.fs(3)
    r.u32(); r.u32(); r.u32(); r.u32()
    d['image'] = r.i32()
    r.u8(); r.fs(4)


def room_group(r, d):
    node(r, d)
    r.i32()
    r.ints(r.u32())


def room(r, d):
    node(r, d)
    r.fs(4 * r.u32())
    r.ints(r.u32())
    r.ints(r.u32())
    r.ints(r.u32())


def portal(r, d):
    av_object(r, d)
    r.u16(); r.u16()
    r.fs(3 * r.u16())
    r.i32()


def geom_morpher(r, d):
    time_ctrl(r, d)
    r.u16()
    r.i32()
    r.u8()
    r.ints(r.u32())


def morph_data(r, d):
    n = r.u32()
    nv = r.u32()
    r.u8()
    for _ in range(n):
        r.s()
        r.f32()
        r.fs(3 * nv)


def camera(r, d):
    av_object(r, d)
    r.u16()
    r.fs(6)
    r.u8()
    r.fs(5)
    r.i32()
    r.u32()
    r.u32()


READERS = {
    'NiNode': node, 'NiRoomGroup': room_group, 'NiRoom': room, 'NiPortal': portal,
    'NiCamera': camera, 'NiGeomMorpherController': geom_morpher, 'NiMorphData': morph_data,
    'NiTriShape': geometry, 'NiTriStrips': geometry,
    'NiTriShapeData': tri_shape_data, 'NiTriStripsData': tri_strips_data,
    'NiTexturingProperty': texturing, 'NiSourceTexture': source_texture, 'NiPixelData': pixel_data,
    'NiMaterialProperty': material, 'NiAlphaProperty': alpha_prop, 'NiZBufferProperty': zbuf,
    'NiVertexColorProperty': vcol, 'NiStencilProperty': stencil, 'NiSpecularProperty': flags_prop,
    'NiDitherProperty': flags_prop,
    'NiStringExtraData': extra_string,
    'NiTransformController': single_interp_ctrl, 'NiTransformInterpolator': transform_interp,
    'NiTransformData': keyframe_data, 'NiKeyframeData': keyframe_data,
    'NiRangeLODData': range_lod, 'NiLODNode': lod_node, 'NiBillboardNode': billboard,
    'NiFloatInterpolator': float_interp, 'NiFloatData': float_data,
    'NiTextureTransformController': tex_transform_ctrl,
    'NiTextureEffect': texture_effect,
    'NiPointLight': point_light, 'NiDirectionalLight': light, 'NiAmbientLight': light,
}


class Nif:
    def __init__(self, path=None, data=None):
        b = data if data is not None else open(path, 'rb').read()
        self.raw = b
        nl = b.find(b'\n')
        self.header = b[:nl].decode('latin-1')
        r = R(b, nl + 1)
        self.version = r.u32()
        r.u8()
        r.u32()
        nblk = r.u32()
        ntypes = r.u16()
        names = [r.raw(r.u32()).decode('latin-1') for _ in range(ntypes)]
        idx = r.hs(nblk)
        r.u32()                         # groups
        self.blocks = []
        self.error = None
        for k in range(nblk):
            t = names[idx[k]]
            fn = READERS.get(t)
            if fn is None:
                self.error = 'block %d: no reader for %s' % (k, t)
                break
            d = Block(type=t, index=k)
            try:
                fn(r, d)
            except Exception as e:      # noqa
                self.error = 'block %d (%s) at %x: %s' % (k, t, r.o, e)
                break
            self.blocks.append(d)
        self.complete = self.error is None and r.o == len(b) - 8 or self.error is None
        self.tail = len(b) - r.o

    def get(self, i):
        return self.blocks[i] if 0 <= i < len(self.blocks) else None


def mat_mul(a, b):
    return tuple(sum(a[i * 3 + k] * b[k * 3 + j] for k in range(3)) for i in range(3) for j in range(3))


def walk(nif, visit, root=0, lod='near'):
    """Calls visit(shape_block, rot9, trans3, scale, props) for every triangle shape,
    with the world transform (Gamebryo: world = parent * local; v' = R*v*s + t, and
    the 3x3 is stored so that v' = v * R in row-vector form)."""
    def rec(i, R, T, S, props):
        b = nif.get(i)
        if b is None:
            return
        lr, lt, ls = b.get('r'), b.get('t'), b.get('s')
        if lr is None:
            return
        # child world: R' = lr * R (row vectors), T' = T + (lt * R) * S, S' = S*ls
        nt = tuple(T[j] + S * sum(lt[k] * R[k * 3 + j] for k in range(3)) for j in range(3))
        nr = mat_mul(lr, R)
        ns = S * ls
        pr = dict(props)
        for p in b.get('props') or ():
            pb = nif.get(p)
            if pb:
                pr[pb['type']] = pb
        if b['type'] in ('NiTriShape', 'NiTriStrips'):
            if not (b['flags'] & 1):        # hidden
                visit(b, nr, nt, ns, pr)
            return
        kids = b.get('children') or ()
        if b['type'] == 'NiLODNode' and kids:
            kids = kids[:1] if lod == 'near' else kids
        for c in kids:
            rec(c, nr, nt, ns, pr)
    rec(root, (1, 0, 0, 0, 1, 0, 0, 0, 1), (0, 0, 0), 1.0, {})

