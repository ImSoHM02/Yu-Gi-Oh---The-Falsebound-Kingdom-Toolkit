#!/usr/bin/env python3
"""Test of props on map stages in the Stages tab (MANUAL "Stages tab", STAGES.md "Props", "Test hooks").

    python tools/stageprops_test.py <folder with fk_toolkit> <iso> [<mod folder to keep>]

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it):
  1. the place tabs open on Day (New arenas and Stages);
  2. a new stage 27 in 3D, the Props tool: a base building dropped on the ground (its foot on the surface), blocking units by default;
     its footprint as wall cells under it, which follow it when it moves, turns and grows, go with it when it is removed or set not to
     block, and come back with undo; a monster blocks nothing; a village of buildings on the straight line between two bases, which
     the walk check reports; the scatter brush: a stroke of trees in a group of their own (one undo step, the meters live), the eraser
     (one undo step), a stroke of monsters that stops at the limit of 16 with the reason;
  3. the game's stage 3 shown read only: its pieces locked, its free placements, two props on it;
  4. the mod folder: data/props.toml with [props.stage.27] and [props.stage.3] and the toolkit's blocks lines, the terrain file with
     the footprints as wall cells (and the painted ground without them); the stage project saved and read back with its props.
Exits non-zero when a check fails.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

failed = 0
TREE = os.environ.get('TK_TREE', 'battle:1:3')     # a copse of arena 1 (the forest arena)
ROCK = os.environ.get('TK_ROCK', 'battle:4:2')     # and a rock
HOUSE = 'local:0:10'                                 # a base building (stage 0's piece 10)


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
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2900,500'), '--window',
                        os.environ.get('TK_WINDOW', '1600x1000'), '--no-reopen', '--user-dir', os.environ.get('TK_USER_DIR', os.path.join(tmp, 'ud')),
                        '--test-ui-file', f], capture_output=True, text=True, env=env)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, tag + '_out.txt'), 'w', encoding='utf-8') as o:
        o.write(out)
    return r.returncode, out


def feet(out):
    """every 'footprints: N props, M cells' line, in order"""
    return [(int(a), int(b)) for a, b in re.findall(r'\[test-ui\] footprints: (\d+) props, (\d+) cells', out)]


def cell(x, z):
    return int((x + 1440) // 32), int((z + 1440) // 32)


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    keep_mod = sys.argv[3] if len(sys.argv) > 3 else None
    ext = '.exe' if os.name == 'nt' else ''
    tk = os.path.join(bindir, 'fk_toolkit' + ext)
    tmp = tempfile.mkdtemp(prefix='fk_stageprops_')
    shots = os.environ.get('TK_SHOTS', tmp)
    try:
        mod = keep_mod or os.path.join(tmp, 'mods', 'StageProps')
        proj = os.path.join(tmp, 'props.fkstage')
        hx, hz = cell(300, 600)
        mx, mz = cell(620, 600)
        acts = [
            # 1: Day first
            'tab:arenas', 'arenas.3d.expecttime:0', 'tab:stages', 'stages.view:3d', 'wait:3', 'stages.3d.expecttime:0',
            # 2: a new stage with two bases on a line
            'stages.new:blank', 'stages.id:27', 'stages.donor:0', 'stages.name:StageProps', 'stages.mission:y01',
            'stages.base:0:-700,0,10,3,0', 'stages.base:1:700,0,10,6,0', 'wait:5',
            'stages.cam:0,60,2400', 'stages.camtarget:0,0,0', 'wait:3',
            'stages.mode:props', 'stages.3d.snap:grid=0',
            # a base building: dropped on the ground, blocking by default, its footprint under it
            'stages.props.place:%s=300,0,600' % HOUSE, 'stages.props.expectcount:1', 'stages.props.expectfoot:0=300,0,600',
            'stages.props.expectblocks:0=1', 'stages.logfeet', 'stages.expectwall:%d,%d,1' % (hx, hz),
            # it moves: the cells follow
            'stages.props.selectprop:0', 'stages.3d.move:320,0,0', 'stages.logfeet', 'stages.expectwall:%d,%d,0' % (hx, hz),
            'stages.expectwall:%d,%d,1' % (mx, mz),
            # it turns and grows
            'stages.3d.turn:1,45', 'stages.logfeet', 'stages.3d.scale:4', 'stages.logfeet',  # the map's 2 times the prop's 2
            # undo brings the smaller footprint back, redo the larger
            'stages.undo', 'stages.logfeet', 'stages.redo', 'stages.logfeet',
            # set not to block, and back by its size
            'stages.props.blocks:0=0', 'stages.expectfeet:0', 'stages.props.blocks:0=auto', 'stages.props.expectblocks:0=1',
            # removed, and back with undo
            'stages.props.selectprop:0', 'stages.3d.delete', 'stages.props.expectcount:0', 'stages.expectfeet:0', 'stages.undo',
            'stages.props.expectcount:1', 'stages.logfeet',
            # a monster blocks nothing
            'stages.props.place:monster:24=-300,0,-600', 'stages.props.expectblocks:1=0', 'stages.props.blocks:1=0',
            # a village on the line between the bases: the walk check names it
            'stages.props.newgroup:Village',
            'stages.props.place:%s=0,0,0' % HOUSE, 'stages.props.place:%s=-90,0,40' % HOUSE, 'stages.props.place:%s=90,0,-40' % HOUSE,
            'stages.props.place:%s=0,0,120' % HOUSE, 'stages.props.place:%s=0,0,-120' % HOUSE,
            'stages.logfeet', 'stages.expectwall:%d,%d,1' % cell(0, 0),
            'stages.expectissue:the straight line between them crosses a wall',
            'stages.props.log', 'shot:%s/sp_village.png' % shots,
            # the scatter brush: a forest in its own group, one undo step per stroke
            'stages.props.newgroup:Forest', 'stages.ptool:scatter', 'stages.props.brushasset:%s' % TREE, 'stages.props.brushasset:%s' % ROCK,
            'stages.props.brush:radius=160', 'stages.props.brush:density=0.3', 'stages.props.brush:size=0.04,0.06', 'stages.props.brush:turn=1',
            'stages.expectundo:17',
            'stages.scatter3d:-900,700,-300,700', 'wait:30', 'stages.props.expectstroke:4,200', 'stages.props.expectstopped:none', 'stages.expectundo:18',
            'stages.props.log', 'shot:%s/sp_forest.png' % shots,
            # the eraser: one more undo step
            'stages.props.brush:mode=erase', 'stages.scatter3d:-900,700', 'wait:10', 'stages.props.expectstroke:1,200', 'stages.expectundo:19',
            'stages.props.brush:mode=paint',
            # past the monster limit the stroke stops with the reason
            'stages.props.newgroup:Monsters', 'stages.props.brushasset:none', 'stages.props.brushasset:monster:24',
            'stages.props.brush:density=20', 'stages.props.brush:radius=300', 'stages.scatter3d:600,-900,900,-900', 'wait:30',
            'stages.props.expectstopped:16 monster props', 'stages.props.log', 'stages.ptool:place',
            'stages.save:%s' % proj, 'stages.expecterrors:0',
            # 3: the game's stage 3, read only, with two props
            'stages.ref:3', 'wait:10', 'stages.3d.expectlocked:0=1', 'stages.props.expectfree:2, 4, 8, 18',
            'stages.props.place:%s=0,0,0' % HOUSE, 'stages.props.place:battle:6:2,12=200,0,100', 'stages.props.expectcount:2',
            'stages.props.log', 'shot:%s/sp_retail3.png' % shots,
            # 4: the mod folder (the retail stage's slot adds the props, the stage's adds the stage and the props)
            'stages.addpatch', 'stages.ref:none', 'wait:5', 'stages.addpatch',
            'tab:patch', 'patch.name:StageProps', 'patch.writemod', 'expect:wrote the mod folder',
        ]
        rc, out = toolkit(tk, iso, tmp, acts, {'TK_TEST_PICK_PATCH_MOD_DIR': mod}, 'edit')
        check(rc == 0 and '0 failures' in out, 'the stage props through the tab (%d actions)' % len(acts), out)
        f = feet(out)
        print('footprints:', f)
        check(len(f) >= 8, 'footprint logs: %d' % len(f))
        if len(f) >= 8:
            check(f[0][0] == 1 and f[0][1] > 0, 'the building blocks %d cells' % f[0][1])
            check(f[1][1] > 0, 'the cells follow the move')
            check(f[3][1] > f[2][1], 'scaled 2: more cells (%d after %d)' % (f[3][1], f[2][1]))
            check(f[4] == f[2] and f[5] == f[3], 'undo and redo bring the cells back (%s, %s)' % (f[4], f[5]))
            check(f[6][1] > 0, 'undo of the removal brings its cells back')
            check(f[7][0] >= 6, 'the village blocks: %s' % (f[7],))
        stroke = re.findall(r'the stroke scattered (\d+) props', out)
        check(len(stroke) >= 1 and int(stroke[0]) >= 4, 'the forest stroke: %s' % stroke)
        check('the stroke erased' in out, 'the eraser stroke')
        check(re.search(r'the stroke scattered \d+ props?; it stopped: .*16 monster props', out) is not None, 'the monster stroke stopped at the limit')
        for n in ('sp_village.png', 'sp_forest.png', 'sp_retail3.png'):
            p = os.path.join(shots, n)
            check(os.path.isfile(p) and os.path.getsize(p) > 10000, 'picture ' + n)
        # the mod folder
        toml = ''
        tp = os.path.join(mod, 'data', 'props.toml')
        if os.path.isfile(tp):
            toml = open(tp, encoding='utf-8').read()
        check('[props.stage.27]' in toml and '[props.stage.3]' in toml, 'data/props.toml has both stages', toml[:2000])
        check('# group.1 = "Village"' in toml and '# group.2 = "Forest"' in toml, 'the group names', toml[:2000])
        check('# prop.1.blocks = false' in toml, "the toolkit keeps a prop's own blocks setting as a comment", toml[:2000])
        check('asset = "battle:6:2"' in toml and 'part = 12' in toml, "the retail stage's props", toml[-1500:])
        tf = os.path.join(mod, 'files', 'map027_map_027.dat')
        if not os.path.isfile(tf):
            cands = [os.path.join(dp, n) for dp, _, fs in os.walk(os.path.join(mod, 'files')) for n in fs if n.startswith('map027_map')]
            tf = cands[0] if cands else tf
        ids = b''
        if os.path.isfile(tf):
            b = open(tf, 'rb').read()
            ids = b[91 * 91 * 4:91 * 91 * 4 + 8100]
        cx, cz = cell(0, 0)
        check(len(ids) == 8100 and ids[cz * 90 + cx] == 0x63, 'the terrain file has the village as wall cells')
        walls = sum(1 for v in ids if v == 0x63)
        check(walls >= (f[7][1] if len(f) > 7 else 1), 'the terrain file has %d wall cells' % walls)
        # the project read back with its props
        acts2 = ['tab:stages', 'stages.open:%s' % proj, 'stages.view:3d', 'stages.mode:props', 'wait:5', 'stages.props.log', 'stages.logfeet',
                 'stages.expectissue:the straight line between them crosses a wall']
        rc, out2 = toolkit(tk, iso, tmp, acts2, None, 'reopen')
        check(rc == 0 and '0 failures' in out2, 'the project read back with its props', out2)
        n1 = re.findall(r'Props: props\.stage\.27: (\d+) props', out)
        n2 = re.findall(r'Props: props\.stage\.27: (\d+) props', out2)
        check(bool(n1) and bool(n2) and n2[-1] == n1[-1], 'the same props after reading back: %s / %s' % (n1, n2))
    finally:
        if os.environ.get('TK_KEEP'):
            print('kept', tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
