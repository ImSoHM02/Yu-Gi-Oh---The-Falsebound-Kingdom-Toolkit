#!/usr/bin/env python3
"""Test of the Stages tab in 3D (MANUAL "Stages tab", STAGES.md "The 3D view", "Test hooks").

    python tools/stage3d_test.py <folder with fk_toolkit and fk_stage> <iso> [<mod folder to keep>]

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it):
  1. a blank stage edited in the 3D view, through the view's own input (a stand-in mouse on the picture): hills raised on the surface
     with the height brush, a river painted with the brush and with the line tool, one undo step per stroke, the generated ground
     rebuilt as the strokes paint; the 2D map still paints the same stage; bases dragged on the ground with the move handle and turned
     with the turn ring (only the vertical ring is offered), and the same with the fields; two scenery placements put in from the
     asset browser, moved and turned with the handles and the fields (whole units and degrees); the ground and the sky cannot be
     selected; many objects at once become props (refused past the monster limit); a footprint written as wall cells; the map camera's eye
     against map.c's formula, its warning inside a hill and the cells where it ends up in the ground; pictures through it by day and by
     night; saved, and the mod folder written;
  2. the project read back in a new run: the same bases, headings and placements; the mod folder's stage entry carries
     place.<n>.pos.<k> and place.<n>.rot_deg.<k> and the bases; fk_stage checks the project and writes the same entry.
Exits non-zero when a check fails.
"""
import math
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


def toolkit(exe, iso, tmp, actions, picks=None, tag='run'):
    f = os.path.join(tmp, tag + '.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.update(picks or {})
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_SHOWN', '0')
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_RAISED', '0')
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2900,500'), '--window', '1600x1000', '--no-reopen',
                        '--user-dir', os.environ.get('TK_USER_DIR', os.path.join(tmp, 'ud')), '--test-ui-file', f], capture_output=True, text=True,
                       env=env)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, tag + '_out.txt'), 'w', encoding='utf-8') as o:
        o.write(out)
    return r.returncode, out


def bases(out):
    return {int(m[0]): (float(m[1]), float(m[2]), int(m[3])) for m in re.findall(r'\[test-ui\] base (\d+): (-?[\d.]+) (-?[\d.]+) heading (-?\d+)', out)}


def places(out):
    return {int(m[0]): tuple(int(v) for v in m[1:]) for m in
            re.findall(r'\[test-ui\] placement (\d+): (-?\d+) (-?\d+) (-?\d+) turn (-?\d+) (-?\d+) (-?\d+)', out)}


def map_eye(x, z, h, yaw=3.1415927, pitch=-1.05, dist=500.0):
    """map.c map_cam_update: (0, dist, 0) turned by math_mtx_euler(pitch, yaw, 0), added to the point; flat ground."""
    sp, cp, sy, cy = math.sin(pitch), math.cos(pitch), math.sin(yaw), math.cos(yaw)
    return (x + dist * sp * sy, h + dist * cp, z + dist * sp * cy)


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    keep_mod = sys.argv[3] if len(sys.argv) > 3 else None
    ext = '.exe' if os.name == 'nt' else ''
    tk, fst = (os.path.join(bindir, n + ext) for n in ('fk_toolkit', 'fk_stage'))
    tmp = tempfile.mkdtemp(prefix='fk_stage3d_')
    shots = os.environ.get('TK_SHOTS', tmp)
    try:
        mod = keep_mod or os.path.join(tmp, 'mods', 'Stage3D')
        proj = os.path.join(tmp, 'edited.fkstage')
        eye = map_eye(900, -900, 0)
        acts = [
            'tab:stages', 'stages.new:blank', 'stages.id:27', 'stages.donor:0', 'stages.name:Stage3D', 'stages.mission:y01',
            'stages.piece:1:none', 'stages.piece:2:none',  # placements 1 and 2 free for the scenery below (two undo steps)
            'stages.base:2:-500,-400,10,3,0', 'stages.base:3:600,500,9,6,0',
            'stages.view:3d', 'wait:10', 'stages.expectpreview:6',
            # the map camera on flat ground at base 0, the game's start values
            'stages.mapcambase:0', 'stages.mapcamstart', 'stages.expectmapcam:%.2f,%.2f,%.2f' % eye, 'stages.expectcamnote:0',
            'stages.mapcamscan:1', 'stages.expectcamscan:0,0',
            # hills raised on the surface (the height brush dragged across the ground)
            'stages.cam:0,55,2600', 'stages.camtarget:0,0,0', 'wait:3',
            'stages.mode:height', 'stages.htool:raise', 'stages.brush:5', 'stages.expectgroundbuilds:1,1',
            'stages.paint3d:-700,-300,-200,-300', 'wait:40', 'stages.paint3d:-700,-200,-200,-200', 'wait:40',
            'stages.paint3d:-450,-500,-450,0', 'wait:40',
            'stages.expectstrokes3d:3', 'stages.expectundo:7', 'stages.expectgroundbuilds:3', 'stages.expectheight:30,38,5,800',
            'stages.htool:smooth', 'stages.paint3d:-450,-250', 'wait:10', 'stages.expectundo:8',
            # a river: the brush dragged, then the line tool
            'stages.mode:paint', 'stages.kind:2', 'stages.shape:brush', 'stages.brush:1.5',
            'stages.paint3d:300,-1200,350,-200', 'wait:40', 'stages.expectcell:54,22,2',
            'stages.shape:line', 'stages.paint3d:350,-200,200,600', 'wait:40', 'stages.expectcell:54,45,2',
            'stages.expectundo:10', 'stages.undo', 'stages.expectcell:54,45,16', 'stages.redo', 'stages.expectcell:54,45,2',
            'shot:%s/a_terrain3d.png' % shots,
            # the 2D map paints the same stage
            'stages.view:map', 'wait:3', 'stages.fit', 'stages.kind:1', 'stages.shape:brush', 'stages.mapdrag:700,300,800,300', 'wait:30',
            'stages.expectcell:67,54,1', 'stages.view:3d', 'wait:5',
            # bases: the fields, then the handles (on the ground; only the vertical turn ring)
            'stages.mode:bases', 'stages.cam:15,50,800', 'stages.camtarget:900,0,-900', 'wait:3',
            'stages.3d.select:10', 'stages.3d.setpos:860,0,-860', 'stages.expectbase:0:860,-860', 'stages.3d.turn:1,135',
            'stages.expectheading:0:135', 'stages.3d.turn:1,90', 'stages.expectheading:0:-135',
            'stages.3d.tool:move', 'stages.3d.handledrag:3,70,30', 'wait:20', 'stages.3d.handledrag:0,60,0', 'wait:20',
            'stages.3d.tool:turn', 'stages.3d.handledrag:1,50,50', 'wait:20',
            'stages.logbases', 'shot:%s/b_bases3d.png' % shots,
            # the ground and the sky stay put
            'stages.mode:scenery', 'stages.3d.select:0', 'stages.3d.expectsel:none',
            # two scenery placements from the browser (base buildings of the disc), moved and turned
            'stages.3d.snap:ground=0', 'stages.3d.browse:buildings', 'stages.3d.browsesel:0', 'stages.3d.place:300,0,200',
            'stages.expectplace:1:300,0,200,0,0,0', 'stages.3d.browsesel:3', 'stages.3d.place:-200,0,100', 'stages.expectplace:2:-200,0,100,0,0,0',
            'stages.3d.select:1', 'stages.3d.move:40,10,-20', 'stages.3d.turn:1,30', 'stages.expectplace:1:340,10,180,0,30,0',
            'stages.3d.snap:ground=1', 'stages.camtarget:-200,0,100', 'stages.cam:50,40,700', 'wait:3', 'stages.3d.select:2', 'stages.3d.tool:move',
            'stages.3d.handledrag:0,60,0', 'wait:20', 'stages.3d.tool:turn', 'stages.3d.handledrag:1,40,30', 'wait:20', 'stages.logbases',
            'shot:%s/c_scenery3d.png' % shots,
            # many objects at once (the scatter hook): props (all or none: 17 monsters pass the limit of 16)
            'stages.3d.scatterbad:monster:24,0,600,200,17,7', 'stages.3d.scatter:local:0:10,0,600,200,2,7', 'stages.3d.expectsel:20,21',
            'stages.props.expectcount:2', 'stages.props.expectprop:0=local:0:10',
            'stages.3d.delete', 'stages.props.expectcount:0', 'stages.expectplace:3:unset',
            # a footprint as wall cells
            'stages.footprint:-1000,1100,40,20,0', 'stages.expectcell:13,79,99', 'stages.undo', 'stages.expectcell:13,79,16',
            # the map camera inside a hill: the warning and the cells
            'stages.mode:height', 'stages.htool:raise', 'stages.brush:3', 'stages.height:30,44,300', 'stages.mapcam:-470,-460', 'stages.expectcamnote:1', 'stages.expectcamscan:1', 'stages.mapcambase:2', 'stages.mapcamstart',
            'stages.look:1', 'stages.tod:0', 'wait:5', 'stages.3d.capture:%s/d_mapcam_day.png' % shots, 'wait:5',
            'stages.tod:2', 'wait:5', 'stages.3d.capture:%s/d_mapcam_night.png' % shots, 'wait:5', 'stages.tod:0', 'stages.look:0',
            'stages.save:%s' % proj, 'stages.expecterrors:0',
            'stages.addpatch', 'tab:patch', 'patch.name:Stage3D', 'patch.writemod', 'expect:wrote the mod folder',
        ]
        rc, out = toolkit(tk, iso, tmp, acts, {'TK_TEST_PICK_PATCH_MOD_DIR': mod}, 'edit')
        check(rc == 0 and '0 failures' in out, 'the 3D edits through the view (%d actions)' % len(acts), out)
        b = bases(out)
        logs = [bases(x) for x in out.split('[test-ui] action stages.logbases')[1:]]
        b1 = logs[0] if logs else {}
        check(0 in b1 and (b1[0][0], b1[0][1]) != (860.0, -860.0) and b1[0][2] != -135,
              'base 0 dragged on the ground and turned with the handles: %s' % (b1.get(0),))
        p = places(out)
        check(2 in p and p[2][0] != -200 and p[2][3] == 0 and p[2][5] == 0 and p[2][4] != 0,
              'placement 2 moved with the handle and turned about the vertical: %s' % (p.get(2),))
        check(p.get(1) == (340, 10, 180, 0, 30, 0), 'placement 1 moved and turned with the fields: %s' % (p.get(1),))
        for n in ('a_terrain3d.png', 'b_bases3d.png', 'c_scenery3d.png', 'd_mapcam_day.png', 'd_mapcam_night.png'):
            check(os.path.isfile(os.path.join(shots, n)) and os.path.getsize(os.path.join(shots, n)) > 10000, 'picture ' + n)
        toml = ''
        tp = os.path.join(mod, 'data', 'stage27.toml')
        if os.path.isfile(tp):
            toml = open(tp, encoding='utf-8').read()
        check('place.1.pos.0 = 340' in toml and 'place.1.rot_deg.1 = 30' in toml and 'place.2.pos.0 = ' in toml,
              'the stage entry carries the placements (place.<n>.pos.<k>, rot_deg)', toml)
        hd = b1.get(0, (0, 0, 0))[2]
        check(('base.0.heading = %d' % hd) in toml and 'scenery.1 = "local:' in toml, 'the stage entry carries base 0\'s heading and the pieces', toml)
        # 2: read back
        acts2 = ['tab:stages', 'stages.open:%s' % proj, 'stages.view:3d', 'wait:5', 'stages.expectplace:1:340,10,180,0,30,0',
                 'stages.expectheading:0:%d' % hd, 'stages.expectcell:54,45,2', 'stages.logbases', 'stages.expectpreview:11']  # with the sea (lower layer), the surf and the forest the strokes painted
        rc, out2 = toolkit(tk, iso, tmp, acts2, None, 'reopen')
        check(rc == 0 and '0 failures' in out2, 'the project read back: placements, headings, terrain', out2)
        check(places(out2) == p, 'the same placements after reading back')
        r = subprocess.run([fst, 'check', proj, '--iso', iso], capture_output=True, text=True)
        check(r.returncode == 0, 'fk_stage check of the project', r.stdout + r.stderr)
        out_dir = os.path.join(tmp, 'fkst_mod')
        r = subprocess.run([fst, 'export', proj, '--out', out_dir, '--iso', iso], capture_output=True, text=True)
        t2 = os.path.join(out_dir, 'data', 'stage27.toml')
        same = os.path.isfile(t2) and open(t2, encoding='utf-8').read() == toml
        check(r.returncode == 0 and same, 'fk_stage writes the same stage entry', r.stdout + r.stderr)
    finally:
        if os.environ.get('TK_KEEP'):
            print('kept', tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
