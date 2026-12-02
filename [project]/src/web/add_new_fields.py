"""Adds the maps of a newer client's Field folder (KPT 3.39) that this game was missing,
and writes their server spawn data. See fields.md at the site root.

  python web\\add_new_fields.py <new client folder> <data folder> <server folder> [--report <json>]

* Every file of the new client's Field folder that the data folder lacks is copied
  there (stages, textures, minimap and title images, props).
* The server folder gets the new stage files (Field\\<folder>\\<name>.smd).
* Oblivion's stage overlaps Lost Temple and Ruin 3, so it is moved by OBLIVION_OFFSET
  (a multiple of 16384: the collision grid wraps there, see port_old_maps.py) in both.
* Per map, GameServer\\Field\\<name>.ase.spp gets spawn points spread over the walkable
  ground (an existing .spp is left alone: GMs may have edited it in game).
* The monster model folders of the new monsters are copied to data and server char\\monster.
The arrival point and the spawn points are printed / written to the report.
"""
import json, os, shutil, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from port_old_maps import (Finder, I, ST_NV, ST_NF, ST_NT, ST_NL, ST_MATGRP, MATGRP_SIZE, MAT_SIZE,
                           ST_RECT, port_stage, busy_point, floor_point, StageGround, valid_name)

OBLIVION_OFFSET = (0, 8 * 16384)        # x, z world units

# folder, stage, server spawn base name, offset
MAPS = [
    ('HeartOfFire', 'HeartOfFire', 'HeartOfFire', (0, 0)),
    ('CrystalNest', 'CrystalNest', 'CrystalNest', (0, 0)),
    ('LandofNurwn', 'LandofNurwn', 'LandofNurwn', (0, 0)),
    ('Oblivion', 'Oblivion', 'Oblivion', OBLIVION_OFFSET),
    ('SeaA', 'Stemple', 'Stemple', (0, 0)),
    ('endless', 'endless_4', 'endless_4', (0, 0)),
    ('R_Ground', 'R_Ground', 'R_Ground', (0, 0)),
]
NO_SPAWNS = {'R_Ground'}                # the rival (PvP) ground: no monsters

MONSTERS = ['Amesyst', 'Amonk', 'Aragonian', 'Bydream', 'CrystalWrath', 'Deius', 'Domina', 'FlameMaiden',
            'Flamo', 'Gem', 'Grangium', 'Igniculus', 'Insec', 'Korpion', 'LavaArcher', 'LavaArmor', 'LavaGiant',
            'LavaGolem', 'Marterum', 'Mell', 'Moros', 'Oblanko', 'Perma', 'QuartzBat', 'QuartzSaurus', 'Raeda',
            'Roblanko', 'Samsara', 'Sylers', 'Tees', 'Toos', 'UndeadSlave', 'Virdom', 'BS_Midranda', 'R_Ground']


class Same:
    def resolve(self, name):
        return name


def stage_textures(b):
    names = []
    nmat = I(b, ST_MATGRP + 8)
    off = ST_MATGRP + MATGRP_SIZE
    for _ in range(nmat):
        inuse = I(b, off)
        off += MAT_SIZE
        if inuse:
            size = I(b, off)
            for s in b[off + 4:off + 4 + size].split(b'\0'):
                if valid_name(s):
                    names.append(s.decode('latin-1'))
            off += 4 + size
    return names


def voffset(b):
    nmat = I(b, ST_MATGRP + 8)
    off = ST_MATGRP + MATGRP_SIZE
    for _ in range(nmat):
        inuse = I(b, off)
        off += MAT_SIZE
        if inuse:
            off += 4 + I(b, off)
    return off


def spawn_points(g, b, vo, centre, want=60, spacing=650, keep_clear=700):
    """Points on walkable ground, spread over the map, densest ground first."""
    nv, nf = I(b, ST_NV), I(b, ST_NF)
    foff = vo + nv * 28
    cnt = {}
    for k in range(nf):
        v0, v1, v2, m = struct.unpack_from('<4H', b, foff + k * 28 + 8)
        ny = struct.unpack_from('<h', b, foff + k * 28 + 22)[0]
        if m >= len(g.walk) or not g.walk[m] or max(v0, v1, v2) >= nv or abs(ny) < 20000:
            continue
        ps = [struct.unpack_from('<3i', b, vo + v * 28 + 8) for v in (v0, v1, v2)]
        x, z = sum(p[0] for p in ps) / 768, sum(p[2] for p in ps) / 768
        key = (int(x // 400), int(z // 400))
        cnt[key] = cnt.get(key, 0) + 1
    out = []
    for key in sorted(cnt, key=cnt.get, reverse=True):
        if cnt[key] < 3:
            break
        x, z = key[0] * 400 + 200, key[1] * 400 + 200
        p = g.near(x, z, radius=200, step=24)
        if not p:
            continue
        if (p[0] - centre[0]) ** 2 + (p[1] - centre[1]) ** 2 < keep_clear ** 2:
            continue
        if any((p[0] - a) ** 2 + (p[1] - c) ** 2 < spacing ** 2 for a, c in out):
            continue
        out.append((int(p[0]), int(p[1])))
        if len(out) >= want:
            break
    return out


def main():
    args = sys.argv[1:]
    report = None
    if '--report' in args:
        k = args.index('--report')
        report = args[k + 1]
        del args[k:k + 2]
    new_root, data, server = args
    newf = os.path.join(new_root, 'Field')
    dataf = Finder(data)
    rep = {'copied': [], 'maps': [], 'monsters': []}

    moved = {os.path.normcase(os.path.join(newf, f, s + '.smd')) for f, s, _, off in MAPS if off != (0, 0)}

    # 1. every Field file the data folder lacks
    for root, _, files in os.walk(newf):
        for f in files:
            src = os.path.join(root, f)
            rel = os.path.relpath(src, new_root)
            if dataf.find(rel) or os.path.normcase(src) in moved:
                continue
            dst = os.path.join(data, rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
            rep['copied'].append(rel)
    print('copied %d Field files to data' % len(rep['copied']))

    # 2. stages: server copy, moved ones, spawn points
    newfind = Finder(new_root)
    for folder, stage, base, (ox, oz) in MAPS:
        src = newfind.find('Field\\%s\\%s.smd' % (folder, stage))
        rel = os.path.relpath(src, new_root)
        if (ox, oz) != (0, 0):
            b, info, _ = port_stage(src, ox, oz, Same())
            for out in (data, server):
                dst = os.path.join(out, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                open(dst, 'wb').write(b)
        else:
            b = open(src, 'rb').read()
            dst = os.path.join(server, rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
        missing = sorted({t for t in stage_textures(b) if not dataf.find(t)})
        vo = voffset(b)
        nv, nf = I(b, ST_NV), I(b, ST_NF)
        l, t, r, btm = [v / 256 for v in struct.unpack_from('<4i', b, ST_RECT)]
        bx, bz = busy_point(b, vo, nv, nf, (l + r) / 2, (t + btm) / 2)
        g = StageGround(b, vo, nv, nf)
        c = g.near(bx, bz, radius=1500, step=24)
        centre = (int(c[0]), int(c[1]), int(c[2])) if c else (int(bx), int(bz), 0)
        pts = [] if base in NO_SPAWNS else spawn_points(g, b, vo, centre)
        spp = os.path.join(server, 'GameServer', 'Field', base + '.ase.spp')
        wrote = False
        if pts and not os.path.exists(spp):
            sb = bytearray(200 * 12)
            for k, (x, z) in enumerate(pts[:200]):
                struct.pack_into('<3i', sb, k * 12, 1, x, z)
            open(spp, 'wb').write(sb)
            wrote = True
        m = dict(folder=folder, stage=stage, offset=[ox, oz], rect=[int(l), int(t), int(r), int(btm)],
                 centre=centre, spawn_points=len(pts), spp_written=wrote, missing_textures=missing)
        rep['maps'].append(m)
        print('%-12s rect %-34s centre %-22s spawns %3d %s missing tex %d %s' % (
            stage, m['rect'], centre, len(pts), 'written' if wrote else 'kept', len(missing), missing[:5]))

    # 3. monster models
    for mon in MONSTERS:
        src = os.path.join(new_root, 'char', 'monster', mon)
        if not os.path.isdir(src):
            print('no model folder', mon)
            continue
        for out in (data, server):
            dst = os.path.join(out, 'char', 'monster', mon)
            os.makedirs(dst, exist_ok=True)
            for f in os.listdir(src):
                if not os.path.exists(os.path.join(dst, f)):
                    shutil.copyfile(os.path.join(src, f), os.path.join(dst, f))
        rep['monsters'].append(mon)
    print('monster folders:', len(rep['monsters']))
    if report:
        json.dump(rep, open(report, 'w'), indent=1)


if __name__ == '__main__':
    main()
