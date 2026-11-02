#!/usr/bin/env python3
"""Test of the Stages tab's curves, round brushes and smooth map (STAGES.md "Curves", "The tab", "Test hooks"), and of fk_stage's curves.

    python tools/paint_test.py <folder with fk_toolkit and fk_stage> <iso> [<folder for pictures>]

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it):
  1. curves on the map through real clicks, drags and keys: a river drawn point by point (Enter finishes), a road drawn freehand across it
     (simplified to a few points; the road's cells over the river's at the crossing), a lake drawn by clicks and closed on its first point,
     a curve picked by a click on its line, a point dragged (the cells follow; one undo step), a point added by a double click on the line
     and removed with Delete, Escape deselecting; a wall painted under the road staying a wall, forest painted under the river kept and
     shown once the river is deleted; the outliner's curve rows; Fill stopping at a curve;
  2. round brushes: Ctrl + the wheel sizes the brush on the map and in 3D; a rough edge paints a wandering outline (cells outside the
     circle and gaps inside it), the plain brush a circle;
  3. the map: the Ground view by default, the grid as an overlay; the river lines and the shore field the view draws;
  4. the 3D view: a river drawn freehand and a road by clicks on the ground;
  5. the project saved and read back (the curves and the painted cells under them), a project without curves saved again unchanged;
  6. fk_stage: the same files as the tab for the same project; check covering curves off the map, past the margin, crossing themselves,
     rivers crossing without a fork, a river turning tighter than its width; the river strip along the drawn line (sections square to it,
     about a cell apart, the water's width), the shoreline on the drawn coast, a river ending on another making a fork.
  7. a very long winding coast (more line than the views' sample buffers hold at the fine step) drawn whole on the map and in 3D,
     with no line across the map.
Exits non-zero when a check fails.
"""
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vground_test import read_meshes  # noqa: E402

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


def fails(out):
    return [l for l in out.splitlines() if 'FAIL' in l]


def block_ok(out, start, end):
    """no FAIL between two 'action' markers"""
    a = out.find('[test-ui] action ' + start)
    b = out.find('[test-ui] action ' + end, a + 1) if a >= 0 else -1
    if a < 0:
        return False
    seg = out[a:b if b > 0 else len(out)]
    return 'FAIL' not in seg


# ---- the line through the control points (the toolkit's spline: centripetal Catmull-Rom) ----------------------------------------------

def cr(q, t):
    k = [0.0]
    for i in range(1, 4):
        d = math.hypot(q[i][0] - q[i - 1][0], q[i][1] - q[i - 1][1])
        k.append(k[-1] + math.sqrt(max(d, 1e-4)))
    tt = k[1] + (k[2] - k[1]) * t

    def lerp(a, b, ka, kb):
        return tuple((kb - tt) / (kb - ka) * a[d] + (tt - ka) / (kb - ka) * b[d] for d in range(2))
    a1, a2, a3 = lerp(q[0], q[1], k[0], k[1]), lerp(q[1], q[2], k[1], k[2]), lerp(q[2], q[3], k[2], k[3])
    b1, b2 = lerp(a1, a2, k[0], k[2]), lerp(a2, a3, k[1], k[3])
    return lerp(b1, b2, k[1], k[2])


def spline(p, closed, step=0.05):
    n = len(p)
    segs = n if closed else n - 1
    out = []
    for i in range(segs):
        q = []
        for k in range(4):
            j = i - 1 + k
            if closed:
                q.append(p[j % n])
            elif j < 0:
                q.append((2 * p[0][0] - p[1][0], 2 * p[0][1] - p[1][1]))
            elif j >= n:
                q.append((2 * p[-1][0] - p[-2][0], 2 * p[-1][1] - p[-2][1]))
            else:
                q.append(p[j])
        m = max(2, int(math.hypot(q[2][0] - q[1][0], q[2][1] - q[1][1]) / step))
        out += [cr(q, s / m) for s in range(m)]
    if not closed:
        out.append(p[-1])
    return out


def dist_to(line, x, z, closed=False):
    best, tan = 1e9, (1, 0)
    n = len(line)
    for i in range(n if closed else n - 1):
        a, b = line[i], line[(i + 1) % n]
        dx, dz = b[0] - a[0], b[1] - a[1]
        l2 = dx * dx + dz * dz
        t = 0 if l2 < 1e-12 else max(0, min(1, ((x - a[0]) * dx + (z - a[1]) * dz) / l2))
        d = math.hypot(a[0] + dx * t - x, a[1] + dz * t - z)
        if d < best:
            best, tan = d, (dx, dz)
    return best, tan


def curves_of(text):
    """the curves of a .fkstage: [(kind, width, land, [(x, z)...])]"""
    out = []
    for blk in re.split(r'\n\[curve\.\d+\]\n', text)[1:]:
        kind = re.search(r'kind = (\w+)', blk).group(1)
        w = re.search(r'width = ([\d.]+)', blk)
        land = re.search(r'land = (\d)', blk)
        pts = [tuple(float(v) for v in p.split(',')) for p in re.search(r'points =([^\n]*)', blk).group(1).split()]
        out.append((kind, float(w.group(1)) if w else 0.0, land and land.group(1) == '1', pts))
    return out


def ids_of(text):
    rows = re.findall(r'^ids = ([0-9a-f]{180})$', text, re.M)
    return [[int(r[2 * c:2 * c + 2], 16) for c in range(90)] for r in rows]


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    bdir, iso = sys.argv[1], sys.argv[2]
    shots = sys.argv[3] if len(sys.argv) > 3 else None
    exe = os.path.join(bdir, 'fk_toolkit.exe' if os.name == 'nt' else 'fk_toolkit')
    fst = os.path.join(bdir, 'fk_stage.exe' if os.name == 'nt' else 'fk_stage')
    tmp = tempfile.mkdtemp(prefix='tk_paint_')
    if shots:
        os.makedirs(shots, exist_ok=True)
    sh = lambda name: ['shot:%s/%s' % (shots.replace('\\', '/'), name)] if shots else []
    t = tmp.replace('\\', '/')
    proj, proj2, plain, plain2 = t + '/painted.fkstage', t + '/painted_again.fkstage', t + '/plain.fkstage', t + '/plain_again.fkstage'
    try:
        code, o = run([fst, 'new', plain, '--tiles', '3'])
        check(code == 0, 'fk_stage new: a blank project without curves', o)

        # ---- 1-5 in the tab ---------------------------------------------------------------------------------------------------------
        acts = ['tab:stages', 'stages.new:blank', 'stages.id:27', 'stages.name:Paint', 'stages.mission:y01', 'stages.tiles:3', 'stages.donor:3',
                'stages.view:map', 'stages.fit', 'wait:5', 'stages.page:tool',
                # 3: the Ground view by default, no grid
                'stages.expectmapshow:ground', 'stages.expectgrid:0',
                # 1: a river point by point
                'stages.mode:curves', 'stages.ckind:river', 'stages.cwidth:3',
                'stages.curveclick:0.5,30', 'wait:8', 'stages.curveclick:20,36', 'wait:8', 'stages.curveclick:45,25', 'wait:8',
                'stages.curveclick:70,40', 'wait:8', 'stages.curveclick:89.5,46', 'wait:8', 'stages.expectdrawing:5',
                'stages.curvekey:enter', 'wait:3', 'stages.expectcurves:1', 'stages.expectcurve:0,river,5,3', 'stages.expectpick:curve:0',
                'stages.expectpage:selected', 'stages.page:tool',
                'stages.expectcell:45,25,17', 'stages.expecthand:45,25,16', 'stages.expectcovered:45,25,1', 'stages.expectcell:45,30,16',
                # a road freehand across it
                'stages.ckind:road', 'stages.cwidth:3',
                'stages.curvedrag:40,0.5 41,8 41.5,15 43,30 47,45 50,60 49,75 49,89.5', 'wait:5', 'stages.expectcurves:2',
                'stages.expectcurvepoints:1,2,12', 'stages.expectcell:42,27,0', 'stages.expectcovered:42,27,2', 'stages.logcurves',
                # a lake by clicks, closed on its first point
                'stages.ckind:coast', 'stages.curveclick:62,62', 'wait:8', 'stages.curveclick:80,60', 'wait:8', 'stages.curveclick:84,78', 'wait:8',
                'stages.curveclick:66,82', 'wait:8', 'stages.curveclick:62,62', 'wait:8', 'stages.expectcurves:3', 'stages.expectcurve:2,coast,4',
                'stages.expectcell:72,70,2', 'stages.expectcell:60,50,16', 'stages.expectdrawing:0',
                # picked by a click on its line, a point dragged (one undo step), a point added and removed, Escape
                'stages.curvekey:escape', 'stages.expectsel:-1', 'stages.curveclick:45,25', 'wait:8', 'stages.expectsel:0,-1',
                'stages.curvedrag:45,25 45,22 45,18', 'wait:5', 'stages.expectsel:0,2', 'stages.expectcell:45,18,17', 'stages.expectcell:45,26,16',
                'stages.undo', 'stages.expectcell:45,25,17', 'stages.expectcell:45,18,16', 'stages.redo', 'stages.expectcell:45,18,17',
                'stages.curvedblclick:9.5,33.2', 'wait:12', 'stages.expectcurve:0,river,6', 'stages.curvekey:delete', 'wait:3',
                'stages.expectcurve:0,river,5', 'stages.undo', 'stages.expectcurve:0,river,6', 'stages.undo', 'stages.expectcurve:0,river,5',
                'stages.curvekey:escape', 'wait:2', 'stages.expectsel:-1', 'stages.expectpick:none',
                # the outliner lists them
                'stages.outlfilter:Curve 0', 'wait:2', 'stages.expectoutl:5',  # headings: placements, bases, curves (curve 0), bridges
                'stages.outlfilter:', 'wait:2',
                # painted cells under curves: a wall stays a wall, forest kept under the river and shown when it goes
                'stages.mode:paint', 'stages.shape:brush', 'stages.brush:0.5', 'stages.kind:1', 'stages.paint:20,36', 'stages.expectcell:20,36,17', 'stages.expecthand:20,36,1',
                'stages.kind:99', 'stages.paint:48,55', 'stages.expectcell:48,55,99', 'stages.expecthand:48,55,99',
                'stages.shape:fill', 'stages.kind:4', 'stages.fill:10,10', 'stages.expectcell:10,10,4', 'stages.expectcell:10,60,16',
                'stages.expectcell:20,36,17', 'stages.undo', 'stages.expectcell:10,10,16', 'stages.shape:brush',
                # 2: round brushes
                'stages.brush:3', 'stages.brushwheel:2', 'wait:8', 'stages.expectbrush:3.6,3.9', 'stages.brushwheel:-2', 'wait:8',
                'stages.expectbrush:2.9,3.1', 'stages.brush:4', 'stages.kind:4', 'stages.rough:0', 'stages.paintrough:15,75',
                'stages.rough:1', 'stages.paintrough:15,55',
                # 3: the grid overlay; the views of the water
                'stages.mode:curves', 'stages.selectcurve:0', 'wait:3'] + sh('paint_map_ground_editing.png') + [
                'stages.grid:1', 'stages.expectgrid:1', 'wait:3'] + sh('paint_map_grid.png') + [
                'stages.grid:0', 'stages.mapshow:kinds', 'wait:3'] + sh('paint_map_kinds.png') + ['stages.mapshow:ground',
                'stages.expectriverlines:1,1', 'stages.logwater', 'stages.expectshore:72,70,1.5,30', 'stages.expectshore:50,50,-99,-1',
                # 4: in 3D
                'stages.view:3d', 'wait:10', 'stages.cam:0,85,3200', 'stages.camtarget:0,0,0', 'wait:10', 'stages.mode:curves',
                'stages.ckind:river', 'stages.cwidth:2', 'stages.curvedrag:30,80 25,70 22,60 23,50 25,45', 'wait:30', 'stages.expectcurves:4',
                'stages.expectcurve:3,river,0,2', 'stages.ckind:road', 'stages.curveclick:35,12', 'wait:12', 'stages.curveclick:45,18', 'wait:12',
                'stages.curveclick:55,12', 'wait:12', 'stages.curvekey:enter', 'wait:5', 'stages.expectcurves:5', 'stages.expectcurve:4,road,3',
                'stages.brush:3', 'stages.mode:paint', 'stages.brushwheel:2', 'wait:10', 'stages.expectbrush:3.6,3.9', 'stages.mode:curves',
                'stages.selectcurve:3', 'stages.cam:20,55,2600', 'stages.camtarget:0,0,0', 'wait:40'] + sh('paint_3d.png') + [
                'stages.view:map', 'wait:3', 'stages.logcurves', 'stages.logmod',
                # 5: saved and read back; a project without curves saved again unchanged
                'stages.save:%s' % proj, 'stages.new:blank', 'stages.expectcurves:0', 'stages.open:%s' % proj, 'stages.expectcurves:5',
                'stages.expectcell:42,27,0', 'stages.expecthand:20,36,1', 'stages.expectcell:48,55,99', 'stages.save:%s' % proj2,
                'stages.open:%s' % plain, 'stages.save:%s' % plain2]
        code, o = toolkit(exe, iso, tmp, acts)
        f = fails(o)
        check(not f, 'the tab: curves, brushes, map, 3D, save (%d actions)' % len(acts), o)
        for line in f[:12]:
            print('    ' + line)
        a, b = open(proj, encoding='utf-8').read(), open(proj2, encoding='utf-8').read()
        check(a == b, 'the project opened and saved again is the same file')
        cv = curves_of(a)
        check([c[0] for c in cv] == ['river', 'road', 'coast', 'river', 'road'], 'the project keeps the five curves: %s' % [c[0] for c in cv])
        check(len(cv) > 1 and 2 <= len(cv[1][3]) <= 12, 'the freehand road simplified to %d points' % (len(cv[1][3]) if len(cv) > 1 else -1))
        ids = ids_of(a)
        check(len(ids) == 90 and ids[36][20] == 1 and ids[25][45] == 16, 'the project writes the painted cells (forest kept under the river)')
        pa, pb = open(plain, encoding='utf-8').read(), open(t + '/plain_again.fkstage', encoding='utf-8').read()
        strip = lambda s: '\n'.join(l for l in s.splitlines() if not l.startswith('#'))
        check(strip(pa) == strip(pb) and '[curve.' not in pb, 'a project without curves is saved again unchanged')
        # the brushes, from the painted cells: the plain dab a circle of radius 4, the rough one wandering
        circ = {(c, r) for r in range(90) for c in range(90) if (c + 0.5 - 15) ** 2 + (r + 0.5 - 75) ** 2 <= 16}
        got = {(c, r) for r in range(65, 86) for c in range(5, 26) if ids[r][c] == 4}
        check(got == circ, 'the plain brush paints the cells whose middle lies in its circle (%d cells)' % len(got))
        circ2 = {(c, r) for r in range(90) for c in range(90) if (c + 0.5 - 15) ** 2 + (r + 0.5 - 55) ** 2 <= 16}
        got2 = {(c, r) for r in range(45, 66) for c in range(3, 28) if ids[r][c] == 4}
        check(len(got2 - circ2) >= 2 and len(circ2 - got2) >= 2, 'the rough edge wanders: %d cells outside the circle, %d gaps inside' %
              (len(got2 - circ2), len(circ2 - got2)))
        m = re.search(r'water: (\d+) river lines', o)
        check(m is not None and m.group(1) == '1', 'the Ground view draws one river line along the drawn river')

        # ---- 6: fk_stage --------------------------------------------------------------------------------------------------------
        od = t + '/mod'
        code, o2 = run([fst, 'mod', proj, '--mod-dir', od, '--iso', iso])
        check(code == 0, 'fk_stage mod of the painted project', o2)
        blocks = o.split('[test-ui] action stages.logmod')
        tabf = {mm[0]: int(mm[1]) for mm in re.findall(r'\[test-ui\] file (\S+) \((\d+) bytes\)', blocks[1].split('[test-ui] action ')[0])} \
            if len(blocks) > 1 else {}
        disk = {}
        for root, _, files in os.walk(od):
            for fn in files:
                rel = os.path.relpath(os.path.join(root, fn), od).replace('\\', '/')
                if rel != 'mod.ini':
                    disk[rel] = os.path.getsize(os.path.join(root, fn))
        check(tabf and tabf == disk, 'fk_stage writes the same files as the tab (%d files)' % len(disk),
              'tab: %s\nfk_stage: %s' % (sorted(tabf.items()), sorted(disk.items())))
        code, o3 = run([fst, 'check', proj])
        check('curves: 5 (2 road, 2 river, 1 coast)' in o3, 'fk_stage check counts the curves', o3)
        # the river strip along the drawn line
        body = [q for mm in read_meshes(os.path.join(od, 'stage27', 'river_body.dat')) for q in mm]
        cell = lambda v: ((v[9][0] + 720) / 16, (v[9][2] + 720) / 16)
        line = spline(cv[0][3], False)
        secs = []
        for q in body:
            if len(q) != 4:
                continue
            for k in range(4):
                a1, b1 = q[k], q[(k + 1) % 4]
                if abs(a1[15][1] - b1[15][1]) > 0.3:  # across the strip: the bank mask's v from bank to bank
                    secs.append((cell(a1), cell(b1)))
        near = []
        for (p0, p1) in secs:
            mx, mz = (p0[0] + p1[0]) / 2, (p0[1] + p1[1]) / 2
            d, tan = dist_to(line, mx, mz)
            if d > 2.0:
                continue  # another river
            sx, sz = p1[0] - p0[0], p1[1] - p0[1]
            ang = math.degrees(math.acos(min(1, abs(sx * tan[0] + sz * tan[1]) / (math.hypot(sx, sz) * math.hypot(*tan) + 1e-9))))
            near.append((d, ang, math.hypot(sx, sz)))
        ok = len(near) > 40 and max(n[0] for n in near) < 0.35 and min(n[1] for n in near) > 70
        check(ok, 'the river strip follows the drawn line: %d sections, centre within %.2f cells, %.0f to 90 degrees to it' %
              (len(near), max(n[0] for n in near) if near else -1, min(n[1] for n in near) if near else -1))
        widths = sorted(n[2] for n in near)
        wm = widths[len(widths) // 2] if widths else 0
        check(2.6 <= wm <= 3.4, 'the strip is the drawn water width: %.2f cells (width 3)' % wm)
        # the shoreline on the drawn coast: the surf's inner edge
        surf = [q for mm in read_meshes(os.path.join(od, 'stage27', 'surf.dat')) for q in mm]
        coast = spline(cv[2][3], True)
        inner = [cell(v) for q in surf for v in q if abs(v[13][0] - 1.0) < 1e-3]
        dd = sorted(dist_to(coast, x, z, True)[0] for x, z in inner)
        check(len(dd) > 20 and dd[int(len(dd) * 0.9)] < 0.15, 'the shoreline lies on the drawn coast: %d points, 90%% within %.3f cells' %
              (len(dd), dd[int(len(dd) * 0.9)] if dd else -1))
        # check: odd curves
        bad = t + '/bad.fkstage'
        txt = open(plain, encoding='utf-8').read()
        txt += ('\n[curve.0]\nkind = road\nwidth = 2.5\npoints = -7.5,-7.5 -6,-3\n'
                '\n[curve.1]\nkind = river\nwidth = 2\npoints = 10,20 50,20\n'
                '\n[curve.2]\nkind = river\nwidth = 2\npoints = 30,5 30,40\n'
                '\n[curve.3]\nkind = coast\nland = 0\npoints = 60,60 80,80 80,60 60,80\n'
                '\n[curve.4]\nkind = road\nwidth = 2.5\npoints = -20,50 10,50\n'
                '\n[curve.5]\nkind = river\nwidth = 6\npoints = 40,60 50,62 40,63\n'
                '\n[curve.6]\nkind = road\nwidth = 2.5\npoints = 20,89 20,70\n')
        open(bad, 'w', encoding='utf-8').write(txt)
        code, o4 = run([fst, 'check', bad])
        for want, what in (('lies wholly outside the map', 'a curve off the map'), ('more than 8 cells past', 'a point past the margin'),
                           ('cross at cell', 'rivers crossing without a fork'), ('coast of curve 3 crosses itself', 'a coast crossing itself'),
                           ('turns tighter than its width', 'a river turning tighter than its width'),
                           ('ends 1.0 cells short of the map', 'a road ending just short of the edge')):
            check(want in o4, 'fk_stage check: %s' % what, o4)
        check(code == 1, 'fk_stage check fails on a point past the margin (an error)', o4)
        # a fork: a river ending on another
        fork = t + '/fork.fkstage'
        open(fork, 'w', encoding='utf-8').write(open(plain, encoding='utf-8').read() +
                                                 '\n[curve.0]\nkind = river\nwidth = 3\npoints = 0,45 30,40 60,48 90,45\n'
                                                 '\n[curve.1]\nkind = river\nwidth = 2\npoints = 45,89.9 48,70 44,44.5\n')
        fd = t + '/fork_out'
        code, o5 = run([fst, 'export', fork, '--out', fd, '--iso', iso])
        check(code == 0, 'fk_stage export of a fork', o5)
        if code == 0:
            body = read_meshes(os.path.join(fd, 'stage27', 'river_body.dat'))
            tris = sum(1 for mm in body for q in mm if len(q) == 3)
            check(len(body) == 1 and tris >= 3, 'a river ending on another is one mesh with a fan at the fork (%d triangles)' % tris)
        # with the automatic beach and bridges (a new project has both on): a road curve across a river curve gets a bridge, the river's
        # water runs on under it, and the sand follows a drawn coast
        brf = t + '/bridge.fkstage'
        open(brf, 'w', encoding='utf-8').write(open(plain, encoding='utf-8').read() +
                                                '\n[curve.0]\nkind = river\nwidth = 3\npoints = 0,40 30,44 60,40 90,44\n'
                                                '\n[curve.1]\nkind = road\nwidth = 3\npoints = 45,0 46,30 44,60 45,70\n'
                                                '\n[curve.2]\nkind = coast\nland = 0\npoints = 20,80 50,74 80,80 98,98 2,98\n')
        if '[coast]' in open(plain, encoding='utf-8').read():
            code, o6 = run([fst, 'check', brf, '--iso', iso])
            mm = re.search(r'coast: (\d+) beach cell\(s\), (\d+) crossing cell\(s\), (\d+) bridge\(s\)', o6)
            check(mm is not None and int(mm.group(3)) == 1 and int(mm.group(2)) > 0, 'a road curve across a river curve gets a bridge', o6)
            check(mm is not None and int(mm.group(1)) > 20, 'the sand beach follows the drawn coast (%s cells)' % (mm.group(1) if mm else '-'))
            bd = t + '/bridge_out'
            code, o7 = run([fst, 'export', brf, '--out', bd, '--iso', iso])
            body = [q for mm2 in read_meshes(os.path.join(bd, 'stage27', 'river_body.dat')) for q in mm2] if code == 0 else []
            under = [q for q in body if all(abs((v[9][0] + 720) / 16 - 45) < 2.0 for v in q)]
            check(len(under) > 0, 'the drawn river runs on under the bridge (%d quads at the crossing)' % len(under), o7)
        # a very long winding coast (about 4,400 cells of line, past the 4,096 points the views sample at the fine step): drawn whole on
        # the map and in 3D, with no line across the map from a cut-off end back to the start
        down = ['%g,%g' % (42 if (k + 1) // 2 % 2 else 5, 3 + k // 2 * 2.8) for k in range(60)]
        up = ['%g,%g' % (88 if (k + 1) // 2 % 2 else 50, 87 - k // 2 * 2.8) for k in range(60)]
        acts = ['tab:stages', 'stages.new:blank', 'stages.tiles:3', 'stages.view:map', 'stages.fit', 'wait:5', 'stages.mode:curves',
                'stages.curve:coast:' + ' '.join(down + up), 'wait:3', 'stages.expectcurves:1', 'stages.expectcurve:0,coast,120',
                'stages.selectcurve:0', 'wait:10', 'stages.expectcurvedrawn:0'] + sh('paint_long_coast_map.png') + [
                'stages.view:3d', 'wait:10', 'stages.cam:0,85,3200', 'stages.camtarget:0,0,0', 'stages.mode:curves', 'wait:20'] + sh(
                'paint_long_coast_3d.png') + ['stages.view:map', 'stages.logcurves']
        code, o = toolkit(exe, iso, tmp, acts, 'longcoast')
        check(code == 0 and not fails(o), 'a very long winding coast is drawn whole, with no line across the map', o)
        for line in o.splitlines():
            if 'drawn at step' in line:
                print('    ' + line.strip())
    finally:
        if not os.environ.get('TK_KEEP'):
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print('kept', tmp)
    print('%s: %d failed' % ('OK' if failed == 0 else 'FAILED', failed))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
