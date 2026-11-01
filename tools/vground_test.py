#!/usr/bin/env python3
"""Test of the Stages tab's game-tile grounds and stages started from a game stage (STAGES.md "The ground: the game's tiles", "A stage
started from a game stage", "Test hooks"), and of fk_stage's same fields.

    python tools/vground_test.py <folder with fk_toolkit and fk_stage> <iso>

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it; TK_SHOTS=<folder> keeps the pictures):
  1. the palette: stage 3's tiles offer field, road, wasteland, mountain, barren earth, forest, river, water and the wall layer; a desert
     set (stage 6) only mountain and barren earth with the water kinds; the castle is offered by no set;
  2. a painted stage: the plain squares of field, road and forest; a hand-picked tile and Automatic again; a chessboard of road and field
     warned about and drawn with a plain square; a wall cell showing its neighbours' ground; a battle id with a ground look of its own;
     a river warned about until its bed is carved; water giving the sea and the surf; the game's sky, pointer and buildings, a base's
     building following its type; the mod folder's entry and files (no generated looks); the 3D view drawing every piece; the project
     saved and opened again with its tiles;
  3. a stage started from stage 5: nothing written but the entry while nothing changes; changed cells as a patch with the ground made again
     and a minimap of its own (the game's minimap kept on request, with a warning); a moved base; a prop that blocks units in the patch;
     the project saved with only the changes and read back;
  4. fk_stage: a sample with stage 3's tiles checked and written, the same files as the tab for the same project; a stage started from
     stage 5; a project of an earlier version opening with its generated pieces replaced by the game's, with a note.
Exits non-zero when a check fails.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

failed = 0


def check(ok, what, out=''):
    global failed
    print('%s: %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    failed += 0 if ok else 1
    if not ok and out:
        lines = out.splitlines()
        bad = [l for l in lines if 'FAIL' in l or 'error' in l.lower()]
        for line in (bad if bad else lines[-25:]):
            print('    ' + line)


def toolkit(exe, iso, tmp, actions, tag='run'):
    f = os.path.join(tmp, tag + '.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_SHOWN', '0')
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_RAISED', '0')
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2900,500'), '--window', '1600x1000', '--no-reopen',
                        '--user-dir', os.environ.get('TK_USER_DIR', os.path.join(tmp, 'ud')), '--test-ui-file', f], capture_output=True, text=True,
                       env=env)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, tag + '_out.txt'), 'w', encoding='utf-8') as o:
        o.write(out)
    return r.returncode, out


def run(args):
    r = subprocess.run(args, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def tab_files(out, n):
    """the files of the n-th stages.logmod (0 the first)"""
    blocks = out.split('[test-ui] action stages.logmod')
    if len(blocks) <= n + 1:
        return {}
    block = blocks[n + 1].split('[test-ui] action ')[0]
    return {m[0]: int(m[1]) for m in re.findall(r'\[test-ui\] file (\S+) \((\d+) bytes\)', block)}


def stage_files(out):
    return {m[0]: int(m[1]) for m in re.findall(r'^  (\S+) \((\d+) bytes\)', out, re.M)}


def read_meshes(path):
    """The meshes of a scene archive the toolkit wrote: per mesh a list of polygons, each a list of {attribute: values} (positions 9,
    texture coordinates 13 to 16), read the way the game reads them (big-endian, indexed attributes)."""
    import struct
    b = open(path, 'rb').read()
    _, dsize, nrel, nroot, _ = struct.unpack('>IIIII', b[:20])
    d = b[0x20:0x20 + dsize]
    u32 = lambda o: struct.unpack('>I', d[o:o + 4])[0]
    u16 = lambda o: struct.unpack('>H', d[o:o + 2])[0]
    roots = 0x20 + dsize + 4 * nrel
    scene = struct.unpack('>I', b[roots:roots + 4])[0]
    out = []

    def joints(j):
        while j:
            yield j
            if not (u32(j + 4) & 0x1000):
                yield from joints(u32(j + 8))
            j = u32(j + 0xC)
    models = u32(scene)
    i = 0
    while models and u32(models + 4 * i):
        for j in joints(u32(u32(models + 4 * i))):
            dobj = u32(j + 0x10)
            while dobj:
                polys = []
                pobj = u32(dobj + 0xC)
                while pobj:
                    descs, o = [], u32(pobj + 8)
                    while u32(o) != 0xFF:
                        descs.append((u32(o), u32(o + 4), u32(o + 8), u32(o + 0xC), d[o + 0x10], u16(o + 0x12), u32(o + 0x14)))
                        o += 0x18
                    o, end = u32(pobj + 0x10), u32(pobj + 0x10) + u16(pobj + 0xE) * 32
                    while o < end and d[o]:
                        prim, cnt = d[o] & 0xF8, u16(o + 1)
                        o += 3
                        vs = []
                        for _ in range(cnt):
                            v = {}
                            for attr, typ, comp, ct, frac, stride, ptr in descs:
                                ix = d[o] if typ == 2 else u16(o)
                                o += 1 if typ == 2 else 2
                                if attr in (9, 13, 14, 15, 16) and ct == 4:
                                    n = 3 if attr == 9 else 2
                                    v[attr] = struct.unpack('>%df' % n, d[ptr + ix * stride:ptr + ix * stride + 4 * n])
                            vs.append(v)
                        if prim == 0x80:
                            polys += [vs[k:k + 4] for k in range(0, len(vs) - 3, 4)]
                        elif prim == 0x90:
                            polys += [vs[k:k + 3] for k in range(0, len(vs) - 2, 3)]
                    pobj = u32(pobj + 4)
                out.append(polys)
                dobj = u32(dobj + 4)
        i += 1
    return out


def shapes_check(fst, iso, tmp):
    """5: the smooth shapes: a diagonal river with a fork, a coast drawn as a stair of cells, written by fk_stage and measured."""
    import math
    p = os.path.join(tmp, 'shapes.fkstage')
    code, o = run([fst, 'new', p, '--tiles', '3'])
    if code != 0:
        check(False, 'fk_stage new --tiles 3 for the shapes', o)
        return
    ids = [[16] * 90 for _ in range(90)]
    for r in range(90):
        for c in range(90):
            if r <= 40 and abs(r - c) <= 1:
                ids[r][c] = 17  # a river at 45 degrees ...
            if 40 <= r <= 70 and 39 <= c <= 41:
                ids[r][c] = 17  # ... forking at (40, 40) to the south ...
            if 39 <= r <= 41 and 40 <= c <= 75:
                ids[r][c] = 17  # ... and to the east
            if r + c > 150:
                ids[r][c] = 2   # a sea whose coast is a stair of single cells
    t = open(p, encoding='utf-8').read()
    head = t[:t.index('[terrain]')]
    rows = ''.join('ids = ' + ''.join('%02x' % v for v in ids[r]) + '\n' for r in range(90))
    hts = ''.join('heights = ' + ' '.join('0' for _ in range(91)) + '\n' for _ in range(91))
    with open(p, 'w', encoding='utf-8') as f:
        f.write(head + '[terrain]\n' + rows + hts)
    od = os.path.join(tmp, 'shapes')
    code, o = run([fst, 'export', p, '--out', od, '--iso', iso])
    if code != 0:
        check(False, 'fk_stage export of the shapes stage', o)
        return
    cell = lambda v: ((v[9][0] + 720) / 16, (v[9][2] + 720) / 16)
    body = [q for m in read_meshes(os.path.join(od, 'stage27', 'river_body.dat')) for q in m]
    secs = []
    for q in body:
        if len(q) != 4:
            continue
        ends = [(q[k], q[(k + 1) % 4]) for k in range(4) if abs(q[k][15][1] - q[(k + 1) % 4][15][1]) > 0.3]
        if len(ends) == 2:
            mids = [((cell(a)[0] + cell(b)[0]) / 2, (cell(a)[1] + cell(b)[1]) / 2) for a, b in ends]
            a, b = ends[0]
            sx, sz = cell(b)[0] - cell(a)[0], cell(b)[1] - cell(a)[1]
            dx, dz = mids[1][0] - mids[0][0], mids[1][1] - mids[0][1]
            ang = math.degrees(math.acos(min(1, abs(sx * dx + sz * dz) / (math.hypot(sx, sz) * math.hypot(dx, dz) + 1e-9))))
            secs.append((mids[0], math.hypot(sx, sz) * 16, ang, math.degrees(math.atan2(sz, sx)) % 90))
    diag = [s for s in secs if 10 < s[0][1] < 32]
    square = sum(1 for s in secs if s[2] > 75) / max(1, len(secs))
    turned = sorted(abs(s[3] - 45) for s in diag)
    check(len(diag) > 10 and square > 0.9 and turned[len(turned) // 2] < 15,
          'a river at 45 degrees: its sections lie across the strip (%.0f%% within 15 degrees of square) and turned with it (median %.1f degrees '
          'off 45, %d sections), not along the grid' % (100 * square, turned[len(turned) // 2] if turned else -1, len(diag)))
    south = [s[1] for s in secs if 50 < s[0][1] < 65 and 38 < s[0][0] < 43]
    w = sum(south) / max(1, len(south))
    check(south and 28 < w < 48, 'the strip is narrower than its 3 cells, as the game\'s (mean %.1f units over 48)' % w)
    ripples = [q for m in read_meshes(os.path.join(od, 'stage27', 'river.dat')) for q in m]
    parent = {}

    def find(k):
        while parent.setdefault(k, k) != k:
            k = parent[k]
        return k
    for q in ripples:
        ks = [(round(v[9][0], 2), round(v[9][2], 2)) for v in q]
        for k in ks[1:]:
            parent[find(k)] = find(ks[0])
    comps = len(set(find(k) for k in list(parent)))
    tris = sum(1 for q in ripples if len(q) == 3)
    check(tris >= 6 and comps == 1, 'the fork is one mesh with a fan where the arms meet (%d triangles, %d piece(s))' % (tris, comps))
    surf = [q for m in read_meshes(os.path.join(od, 'stage27', 'surf.dat')) for q in m]
    us = sorted(set(round(v[13][0], 2) for q in surf for v in q))
    check(us == [0.0, 0.33, 0.67, 1.0], 'the surf is three quads across, the shoreline to three cells out (TEX0 u %s)' % us)
    edges = {}
    for q in surf:
        l0 = [cell(v) for v in q if v[13][0] > 0.99]
        if len(l0) == 2:
            a, b = (round(l0[0][0], 3), round(l0[0][1], 3)), (round(l0[1][0], 3), round(l0[1][1], 3))
            edges.setdefault(a, []).append(b)
            edges.setdefault(b, []).append(a)
    turns = []
    for p0, nb in edges.items():
        if len(nb) == 2:
            a = math.atan2(p0[1] - nb[0][1], p0[0] - nb[0][0])
            b = math.atan2(nb[1][1] - p0[1], nb[1][0] - p0[0])
            turns.append(abs(math.degrees((b - a + math.pi) % (2 * math.pi) - math.pi)))
    turns.sort()
    on_grid = sum(1 for p0 in edges if abs(p0[0] - round(p0[0])) < 0.02 and abs(p0[1] - round(p0[1])) < 0.02) / max(1, len(edges))
    check(turns and turns[int(len(turns) * 0.95)] < 25 and on_grid < 0.2,
          'the shoreline over a stair of cells is smooth (95%% of its turns under %.1f degrees; %.0f%% of its points on grid points)' % (
              turns[int(len(turns) * 0.95)] if turns else -1, 100 * on_grid))
    ground = [q for m in read_meshes(os.path.join(od, 'stage27', 'ground.dat')) for q in m]
    rim = [v for q in ground for v in q if abs(v[9][1] + 0.1) < 0.01 and min(abs(cell(v)[0] - round(cell(v)[0])), abs(cell(v)[1] - round(cell(v)[1]))) > 0.02]
    sea = [q for m in read_meshes(os.path.join(od, 'stage27', 'sea_lower.dat')) for q in m]
    cut = [v for q in sea if len(q) == 3 for v in q]
    check(len(rim) > 20 and len(cut) > 20, 'the ground runs out to the smooth line a cell off the shoreline, sunk to -0.1, and the sea begins there '
          '(%d rim points, %d points of the sea\'s cut cells)' % (len(rim), len(cut)))


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    ext = '.exe' if os.name == 'nt' else ''
    tk, fst = (os.path.join(bindir, n + ext) for n in ('fk_toolkit', 'fk_stage'))
    tmp = tempfile.mkdtemp(prefix='fk_vground_')
    shots = os.environ.get('TK_SHOTS', tmp)
    try:
        proj = os.path.join(tmp, 'painted.fkstage').replace('\\', '/')
        vproj = os.path.join(tmp, 'from5.fkstage').replace('\\', '/')
        acts = [
            'tab:stages', 'stages.new:blank', 'stages.id:27', 'stages.name:VGround', 'stages.mission:y01',
            # 1: the palette follows the tile set
            'stages.expectpalette:16,0,4,5,15,1,17,2,99',
            'stages.tiles:6', 'stages.expectpalette:5,15,17,2,99', 'stages.expectpiece:9:local:6:9',
            'stages.tiles:3', 'stages.expectpiece:9:local:3:9', 'stages.expectpiece:19:local:3:19',
            # 2: plain squares
            'stages.expecttile:20,20,9',
            'stages.kind:0', 'stages.rect:30,30,38,38', 'stages.expecttile:34,34,8',
            'stages.kind:1', 'stages.rect:50,50,58,58', 'stages.expecttile:54,54,31',
            # a road against the forest's corner: the forest cell takes the road's transition (a single road corner), no hard edge
            'stages.expecttile:58,58,31', 'stages.kind:0', 'stages.rect:59,58,59,59', 'stages.rect:58,59,58,59', 'stages.expecttile:58,58,2',
            'stages.expecttile:57,57,31',
            # a hand-picked tile, then the rule's again
            'stages.tile:20,20,25,1', 'stages.expecttile:20,20,25,1', 'stages.tile:20,20,auto', 'stages.expecttile:20,20,9',
            'stages.mode:tiles', 'stages.tilebrush:27,2', 'stages.brush:0.5', 'stages.view:map', 'stages.fit', 'wait:3',
            'stages.mapclick:-752,-752', 'wait:5', 'stages.expecttile:21,21,27,2', 'stages.undo', 'stages.expecttile:21,21,9',
            'stages.mode:paint',
            # a chessboard of mountain and field (a diagonal of mountain cells: mountain wins the ties): a plain square and a warning
            'stages.kind:5', 'stages.rect:70,10,70,10', 'stages.rect:71,11,71,11', 'stages.rect:72,12,72,12', 'stages.expectissue:meet corner to corner',
            'stages.expectfallback:1,8',
            'stages.kind:16', 'stages.rect:70,10,72,12', 'stages.expectnoissue:meet corner to corner',
            # a wall shows its neighbours' ground; a battle id with a look of its own
            'stages.kind:99', 'stages.rect:10,60,12,60', 'stages.expectcell:11,60,99', 'stages.expecttile:11,60,9',
            'stages.kind:7', 'stages.rect:60,10,64,14', 'stages.expectissue:Cells of id 7 look like field', 'stages.expecttile:62,12,9',
            'stages.groundlook:7,0', 'stages.expecttile:62,12,8', 'stages.expectcell:62,12,7',
            # a river: warned until its bed is carved; its two layers
            'stages.kind:17', 'stages.brush:1.5', 'stages.line:80,5,80,85', 'stages.expectissue:River cells lie as high',
            'stages.expectpiece:2:The game\'s river: ripples (local:7:2)', 'stages.carve', 'stages.expectnoissue:River cells lie as high',
            # water: the sea and the surf
            'stages.expectpiece:1:nothing to cover', 'stages.kind:2', 'stages.rect:0,80,20,89', 'stages.expectpiece:1:The game\'s sea (local:3:1)',
            'stages.expectpiece:0:The game\'s surf',
            # the game's buildings: base 0 of type 5, then type 3
            'stages.expectpiece:10:The game\'s building: local:', 'stages.base:0:900,-900,13,3,0', 'stages.selectbase:0',
            # the mod folder
            'stages.expectmod:stage27/ground.dat', 'stages.expectmod:stage27/forest.dat', 'stages.expectmod:stage27/river.dat',
            'stages.expectmod:stage27/river_body.dat', 'stages.expectmod:stage27/sea.dat', 'stages.expectmod:stage27/sea_lower.dat',
            'stages.expectmod:stage27/surf.dat', 'stages.expectmod:files/map027_map_027.dat', 'stages.expectmod:files/Texture/MINIMAP.MRG/027.tpl',
            'stages.expectmod:scenery.5 = "stage27/ground.dat"', 'stages.expectmod:scenery.9 = "local:3:9"', 'stages.expectmod:place.5.flags_e = 43',
            'stages.expectmod:scenery.10 = "local:', 'stages.expectnomod:ground_coloured', 'stages.expectnomod:fort',
            'stages.expectnomod:sky_generated', 'stages.logmod',
            # the 3D view: every piece drawn (surf, sea x2, river x2, ground, forest, sky, two buildings)
            'stages.view:3d', 'wait:20', 'stages.expectpreview:10', 'stages.cam:30,55,2600', 'stages.camtarget:0,0,0', 'wait:20',
            'shot:%s/vg_3d.png' % shots, 'stages.view:map', 'stages.mapshow:ground', 'stages.fit', 'wait:5', 'shot:%s/vg_map.png' % shots,
            'stages.tile:20,20,25,1', 'stages.save:%s' % proj, 'stages.logmod',
            'stages.new:blank', 'stages.expecttile:20,20,9', 'stages.open:%s' % proj, 'stages.expecttile:20,20,25,1', 'stages.expecttile:54,54,31',
            'stages.expectcell:62,12,7', 'stages.expecttile:62,12,8',
            # 3: a stage started from stage 5
            'stages.vanilla:5', 'stages.expectvanilla:5', 'stages.expectmod:vanilla = 5', 'stages.expectnomod:terrain.cells',
            'stages.expectnomod:files/map027_map_027.dat', 'stages.expectnomod:files/Texture/MINIMAP.MRG/027.tpl', 'stages.expectnomod:scenery.5',
            'stages.expectpiece:5:Stage 5\'s own', 'stages.expectnomod:base.0.x',
            'stages.kind:4', 'stages.rect:40,40,42,41', 'stages.expectcell:41,40,4', 'stages.expectmod:terrain.cells = [[40, 40, 41, 42, 4]',
            'stages.expectpiece:5:where you changed it', 'stages.expectmod:scenery.5 = "stage27/ground.dat"',
            'stages.expectmod:files/Texture/MINIMAP.MRG/027.tpl',
            'stages.minimap:game', 'stages.expectissue:does not show the changed cells', 'stages.expectnomod:files/Texture/MINIMAP.MRG/027.tpl',
            'stages.minimap:auto', 'stages.expectnoissue:does not show the changed cells',
            'stages.base:1:-200,-900,7,6,0', 'stages.expectmod:base.1.x = -100.00', 'stages.expectnomod:base.0.x', 'stages.expectnomod:base.2.x',
            'stages.view:3d', 'wait:10', 'stages.mode:props', 'stages.3d.snap:grid=0',
            'stages.props.place:local:0:10=300,0,600', 'stages.props.expectcount:1', 'wait:5', 'stages.expectwall:54,63,1',
            'stages.expectmod:, 99]', 'stages.mode:paint', 'stages.logmod',
            'stages.cam:30,55,2600', 'stages.camtarget:0,0,0', 'wait:20', 'shot:%s/vg_from5_3d.png' % shots,
            'stages.save:%s' % vproj, 'stages.new:blank', 'stages.open:%s' % vproj, 'stages.expectvanilla:5', 'stages.expectcell:41,40,4',
            'stages.expectbase:1:-200,-900', 'stages.expectmod:terrain.cells = [[40, 40, 41, 42, 4]',
        ]
        code, out = toolkit(tk, iso, tmp, acts, 'tab')
        fails = [l for l in out.splitlines() if 'FAIL' in l]
        check(code == 0 and not fails, 'the Stages tab: palette, tiles, walls, looks, river, sea, buildings, mod folder, 3D, vanilla start (%d actions)' % len(acts),
              out)
        files_tab = tab_files(out, 1)
        with open(proj, encoding='utf-8') as f:
            text = f.read()
        check('tiles = 3' in text and '[tiles]' in text and 'cell = 20 20 25 1' in text and '[look]' in text and '7 = 0' in text,
              'the project keeps the tile set, the hand-picked tile and the look')
        with open(vproj, encoding='utf-8') as f:
            vt = f.read()
        check('vanilla = 5' in vt and 'cell = 40 40 4' in vt and 'heights =' not in vt and len(vt) < 20000,
              'the vanilla project keeps only its changes (%d bytes)' % len(vt))

        # 4: fk_stage
        code, o1 = run([fst, 'mod', proj, '--mod-dir', os.path.join(tmp, 'm1'), '--iso', iso])
        files_st = stage_files(o1)
        check(code == 0 and files_st and files_st == files_tab, 'fk_stage mod writes the same files as the tab (%s)' % sorted(files_st), o1)
        code, o2 = run([fst, 'check', proj, '--iso', iso])
        check(code == 0 and 'stage 27: 0 error(s)' in o2, 'fk_stage check with the tile set', o2)
        code, o3 = run([fst, 'mod', proj, '--mod-dir', os.path.join(tmp, 'm2')])
        check(code != 0 and '--iso' in o3, 'fk_stage mod without the disc refuses the game\'s pieces', o3)
        sp = os.path.join(tmp, 'sample.fkstage')
        code, o4 = run([fst, 'new', sp, '--sample', '--seed', '3'])
        code2, o5 = run([fst, 'mod', sp, '--mod-dir', os.path.join(tmp, 'm3'), '--iso', iso])
        toml = open(os.path.join(tmp, 'm3', 'data', 'stage27.toml'), encoding='utf-8').read() if code2 == 0 else ''
        check(code == 0 and code2 == 0 and 'stage27/ground.dat' in toml and 'stage27/forest.dat' in toml and 'stage27/river.dat' in toml and
              'local:3:9' in toml and 'fort' not in toml, 'fk_stage new --sample makes a stage of the game\'s tiles and pieces', o4 + o5)
        vp = os.path.join(tmp, 'v5.fkstage')
        code, o6 = run([fst, 'new', vp, '--vanilla', '5', '--iso', iso])
        code2, o7 = run([fst, 'mod', vp, '--mod-dir', os.path.join(tmp, 'm4'), '--iso', iso])
        toml = open(os.path.join(tmp, 'm4', 'data', 'stage27.toml'), encoding='utf-8').read() if code2 == 0 else ''
        check(code == 0 and code2 == 0 and 'vanilla = 5' in toml and not os.path.exists(os.path.join(tmp, 'm4', 'files')),
              'fk_stage new --vanilla 5: only the entry', o6 + o7)
        old = os.path.join(tmp, 'old.fkstage')
        with open(sp, encoding='utf-8') as f:
            t = f.read()
        t = re.sub(r'\n\[piece\.\d+\]\nkind = \w+\n(gen|ref|path) = [^\n]*\n', '\n', t)
        t = t.replace('tiles = 3\n', '') + '\n[piece.0]\nkind = generated\ngen = ground\n\n[piece.9]\nkind = generated\ngen = sky\n\n[piece.10]\nkind = generated\ngen = fort\n'
        with open(old, 'w', encoding='utf-8') as f:
            f.write(t)
        code, o8 = run([fst, 'check', old, '--iso', iso])
        check('earlier version became the game\'s own' in o8, 'a project of an earlier version opens with the game\'s pieces and a note', o8)
        code, o9 = run([fst, 'mod', old, '--mod-dir', os.path.join(tmp, 'm5'), '--iso', iso])
        toml = open(os.path.join(tmp, 'm5', 'data', 'stage27.toml'), encoding='utf-8').read() if code == 0 else ''
        check(code == 0 and 'stage27/ground.dat' in toml and 'local:3:9' in toml and 'ground_coloured' not in toml, 'and writes them', o9)
        shapes_check(fst, iso, tmp)
    finally:
        if os.environ.get('TK_KEEP'):
            print('kept', tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('vground_test: %s' % ('all passed' if failed == 0 else '%d failed' % failed))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
