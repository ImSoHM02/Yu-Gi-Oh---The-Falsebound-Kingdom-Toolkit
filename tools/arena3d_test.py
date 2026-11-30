#!/usr/bin/env python3
"""Test of the shared 3D editor and the New arenas tab in 3D (MANUAL "New arenas tab", "The 3D editor", "Test hooks").

    python tools/arena3d_test.py <folder with fk_toolkit and fk_stage> <iso>

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it):
  1. arena 20 from arena 1 edited in the view: placement 3 moved with the move handle and turned with the turn ring (whole units, whole
     degrees, 15-degree steps), placement 4 moved and turned as the fields do, both moved together, undo and redo, a light's marker
     dragged and recoloured, the day's fog, the battle camera's masks; a placement duplicated, removed and restored by undo; pieces
     placed from the asset browser (a click, a drop on the ground) and refused (a single mesh, a monster); a scenery file of the mod's
     own placed from the Mod group; the game's arena 6 shown read only; the mesh count of a piece from its triangles and its drawn tree;
     where the monsters stand; the battle camera's eye (the direction of a grid position, 160 units from the centre); a picture through
     it; the scenery meter; the thumbnails of the arena pieces rendered and cached;
  2. the mod folder written and read back into the tab: the same members, the thumbnails from the cache.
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


def toolkit(exe, iso, tmp, actions, picks=None, tag='run'):
    f = os.path.join(tmp, tag + '.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.update(picks or {})
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_SHOWN', '0')
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_RAISED', '0')
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2900,500'), '--window', '1600x1000', '--no-reopen',
                        '--user-dir', os.path.join(tmp, 'ud'), '--test-ui-file', f], capture_output=True, text=True, env=env)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, tag + '_out.txt'), 'w', encoding='utf-8') as o:
        o.write(out)
    return r.returncode, out


def member(out, key):
    """The last logged value of a member (arenas.logmember)."""
    m = re.findall(r'New arenas: %s = ([^\s]+?)\.?$' % re.escape(key), out, re.M)
    return m[-1] if m else None


def num(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return None


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    ext = '.exe' if os.name == 'nt' else ''
    tk, fst = (os.path.join(bindir, n + ext) for n in ('fk_toolkit', 'fk_stage'))
    tmp = tempfile.mkdtemp(prefix='fk_arena3d_')
    try:
        mod = os.path.join(tmp, 'mods', 'Arena3D')
        # a scenery piece of one's own: a generated piece of a stage (an HSD scene archive)
        stage = os.path.join(tmp, 's.fkstage')
        subprocess.run([fst, 'new', stage, '--id', '27', '--sample'], capture_output=True)
        subprocess.run([fst, 'export', stage, '--out', os.path.join(tmp, 'exp'), '--iso', iso], capture_output=True)
        dats = [os.path.join(r, f) for r, _, fl in os.walk(os.path.join(tmp, 'exp')) for f in fl if f.endswith('.dat') and 'map' not in f]
        piece = os.path.join(tmp, 'piece.dat')
        if dats:
            shutil.copy(sorted(dats, key=os.path.getsize)[0], piece)
        look = os.path.join(tmp, 'look.png').replace('\\', '/')
        acts = [
            'tab:arenas',
            'arenas.new:20,1',
            'arenas.3d.time:1',
            'arenas.3d.expectobjects:20',
            'arenas.3d.expectreadonly:0',
            # the meshes of a piece, counted from its triangles and from the tree the game's library draws
            'arenas.3d.browse:arena',
            'arenas.3d.browsesel:battle:6:2',
            'arenas.3d.expectparts:25',
            'arenas.3d.browsepart:3',
            'arenas.3d.placebad',
            'arenas.3d.browse:monsters',
            'arenas.3d.browsesel:24',
            'arenas.3d.placebad',
            # thumbnails of every arena piece, rendered once
            'arenas.3d.browse:arena',
            'arenas.3d.thumbsall',
            'arenas.3d.waitthumbs',
            'arenas.3d.expectgroupthumbs:130',
            'arenas.3d.browse:buildings',
            'arenas.3d.expectitems:9',
            # the view, with the overlays out of the way of the clicks
            'arenas.overlay:camera=0',
            'arenas.overlay:monsters=0',
            'arenas.3d.cam:30,35,700',
            'arenas.3d.target:0,20,0',
            'wait:5',
            # placement 3: the move handle along X, the turn ring about Y
            'arenas.3d.select:3',
            'arenas.3d.tool:move',
            'arenas.3d.handledrag:0,90,0',
            'arenas.logmember:place.3.pos.0',
            'arenas.3d.tool:turn',
            'arenas.3d.handledrag:1,70,0',
            'arenas.logmember:place.3.rot_deg.1',
            # placement 4 as the fields move it; then both together; undo and redo
            'arenas.3d.select:4',
            'arenas.3d.move:-60,0,40',
            'arenas.3d.turn:1,45',
            'arenas.expectvalue:place.4.pos.0=-60',
            'arenas.expectvalue:place.4.pos.2=40',
            'arenas.expectvalue:place.4.rot_deg.1=45',
            'arenas.3d.select:3,4',
            'arenas.3d.move:10,0,0',
            'arenas.expectvalue:place.4.pos.0=-50',
            'arenas.3d.undo',
            'arenas.expectvalue:place.4.pos.0=-60',
            'arenas.3d.redo',
            'arenas.expectvalue:place.4.pos.0=-50',
            'arenas.3d.undo',
            # light 2 of the day: its marker dragged on the ground plane, then recoloured; the day's fog
            'arenas.3d.selectmarker:1,2',
            'arenas.3d.tool:move',
            'arenas.3d.handledrag:3,-120,60',
            'arenas.logmember:env.1.light.2.pos.0',
            'arenas.set:env.1.light.2.color=#3070FFFF',
            'arenas.expectlight:2=3,#3070FFFF',
            'arenas.set:env.1.fog_color=#5080C0FF',
            'arenas.set:env.1.fog_start=150',
            'arenas.set:env.1.fog_end=1200',
            'arenas.expectfog:1,#5080C0FF,150,1200',
            # the battle camera on grid position 3, 1 only
            'arenas.set:cursor_mask.0=0x0000',
            'arenas.set:cursor_mask.1=0x0008',
            'arenas.set:cursor_mask.2=0x0000',
            'arenas.expecterrors:0',
            # duplicate, remove, undo
            # (arena 1 shows placements 0 to 3 by day; placement 4 only at other times)
            'arenas.3d.expectshown:4',
            'arenas.3d.select:3',
            'arenas.3d.duplicate',
            'arenas.3d.expectsel:5',
            'arenas.3d.expectshown:5',
            'arenas.logmember:place.5.pos.0',
            'arenas.3d.delete',
            'arenas.3d.expectshown:4',
            'arenas.3d.undo',
            'arenas.3d.expectshown:5',
            'arenas.3d.select:5',
            'arenas.3d.delete',
            'arenas.3d.expectshown:4',
            # pieces from the browser: a click (the first empty placement), a drop on the ground
            'arenas.3d.select:none',
            'arenas.3d.browse:buildings',
            'arenas.3d.browsesel:local:0:10',
            'arenas.3d.place:30,0,-30',
            'arenas.3d.expectsel:5',
            'arenas.expectvalue:place.5.pos.0=30',
            'arenas.3d.expectshown:5',
            # ground snapping: lifted 300 units, it lands on the forest floor again
            'arenas.3d.snap:ground=1',
            'arenas.3d.setpos:30,300,-30',
            'arenas.logmember:place.5.pos.1',
            'arenas.3d.snap:ground=0',
            # the fly camera: W held for 20 frames moves the camera forward
            'arenas.3d.cammode:fly',
            'arenas.3d.camlog',
            'arenas.3d.fly:w,20',
            'arenas.3d.camlog',
            'arenas.3d.cammode:orbit',
            'arenas.3d.cam:30,35,700',
            'arenas.3d.target:0,20,0',
            'wait:3',
            'arenas.3d.dropasset:0.5,0.75',
            'arenas.3d.expectsel:6',
            'arenas.3d.expectshown:6',
            # a scenery file of the mod's own, then the Mod group places it again
            'arenas.piecefile:7=' + piece.replace('\\', '/'),
            'arenas.3d.browse:mod',
            'arenas.3d.expectitems:1',
            'arenas.3d.browsesel:0',
            'arenas.3d.select:none',
            'arenas.3d.place',
            'arenas.3d.expectsel:8',
            'arenas.3d.expectshown:8',
            # the game's arena 6: its own pieces locked (props may be placed on it, tools/props_test.py)
            'arenas.ref:6',
            'arenas.3d.expectlocked:2=1',
            'arenas.3d.expectobjects:20',
            'arenas.ref:none',
            'arenas.3d.expectreadonly:0',
            # where the monsters stand (empty slots: the average size)
            'arenas.expectmonsterpos:0,0=0,0,50',
            'arenas.expectmonsterpos:0,1=20,0,50',
            'arenas.expectmonsterpos:1,2=20,0,-50',
            'arenas.monster:0,0=0',
            'arenas.overlay:monsters=1',
            'arenas.3d.expectdecor:1',
            # through the battle camera: grid position 3, 1 of arena 1, 160 from the centre (0, 15, 0)
            'arenas.camcell:a,3,1',
            'arenas.look:1',
            'arenas.3d.expectlook:1',
            'arenas.3d.expecteye:52.7,38.9,149.2',
            'wait:30',
            'arenas.3d.capture:' + look,
            'arenas.3d.expectcapture:ok',
            'arenas.look:0',
            # the mod folder
            'arenas.addpatch',
            'tab:patch',
            'patch.name:Arena3D',
            'patch.writemod',
            'patch.expectok:1',
        ]
        rc, out = toolkit(tk, iso, tmp, acts, {'TK_TEST_PICK_PATCH_MOD_DIR': mod}, 'edit')
        check(rc == 0, 'the 3D edits, overlays and the browser (%d actions)' % len(acts), out)
        p3 = num(member(out, 'place.3.pos.0'))
        r3 = num(member(out, 'place.3.rot_deg.1'))
        check(p3 is not None and p3 != 0 and p3 % 10 == 0, 'the move handle moved placement 3 along X on the 10-unit grid (%s)' % p3)
        check(r3 is not None and r3 != 0 and r3 % 15 == 0, 'the turn ring turned placement 3 in 15-degree steps (%s degrees)' % r3)
        p5 = num(member(out, 'place.5.pos.0'))
        check(p3 is not None and p5 == p3 + 40, 'the duplicate stands 40 units beside the original (%s, %s)' % (p3, p5))
        y5 = num(member(out, 'place.5.pos.1'))
        check(y5 is not None and abs(y5) < 20, 'ground snapping put the lifted building back on the floor (y %s)' % y5)
        cams = re.findall(r'camera eye ([-0-9.]+) ([-0-9.]+) ([-0-9.]+), target', out)
        check(len(cams) >= 2 and cams[-2] != cams[-1], 'W in the fly camera moved the eye (%s)' % (cams[-2:],))
        l2 = num(member(out, 'env.1.light.2.pos.0'))
        check(l2 is not None, 'the light marker drag wrote the light\'s position (x %s)' % l2)
        check(os.path.exists(look) and os.path.getsize(look) > 20000, 'the picture through the battle camera was written (%s bytes)'
              % (os.path.getsize(look) if os.path.exists(look) else 0))
        toml = ''
        tp = os.path.join(mod, 'data', 'arena.toml')
        if os.path.exists(tp):
            toml = open(tp, encoding='utf-8').read()
        for k in ('place.4.pos.0 = -60', 'place.4.pos.2 = 40', 'place.4.rot_deg.1 = 45', 'env.1.light.2.color = [48, 112, 255, 255]',
                  'env.1.fog_color = [80, 128, 192, 255]', 'cursor_mask.1 = 0x0008', 'scenery.5 = "local:0:10"', 'scenery.7 = "arena/20/piece7.dat"',
                  'scenery.8 = "arena/20/piece8.dat"'):
            check(k in toml, 'arena.toml has %s' % k)
        if p3:
            check('place.3.pos.0 = %d' % p3 in toml, 'arena.toml has the dragged placement (place.3.pos.0 = %d)' % p3)
        check(os.path.exists(os.path.join(mod, 'arena', '20', 'piece8.dat')), 'the mod file placed again is written as arena/20/piece8.dat')

        # read back: the same members, thumbnails from the cache
        acts2 = [
            'tab:arenas',
            'arenas.openmod:' + mod.replace('\\', '/'),
            'arenas.select:20',
            'arenas.expectvalue:place.4.pos.0=-60',
            'arenas.expectvalue:place.4.rot_deg.1=45',
            'arenas.expectvalue:env.1.light.2.color=#3070FFFF',
            'arenas.expectvalue:place.5.pos.0=30',
            'arenas.3d.expectshown:8',
            'arenas.3d.browse:arena',
            'arenas.3d.thumbsall',
            'arenas.3d.waitthumbs',
            'arenas.3d.expectgroupthumbs:130',
            'arenas.3d.expectthumbsnew:0',
        ]
        if p3:
            acts2.append('arenas.expectvalue:place.3.pos.0=%d' % p3)
        rc, out = toolkit(tk, iso, tmp, acts2, None, 'readback')
        check(rc == 0, 'the mod folder read back into the tab, the thumbnails from the cache', out)
    finally:
        if os.environ.get('TK_KEEP'):
            print('kept ' + tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
