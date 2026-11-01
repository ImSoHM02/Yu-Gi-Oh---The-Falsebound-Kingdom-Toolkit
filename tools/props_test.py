#!/usr/bin/env python3
"""Test of props in the New arenas tab (README "Props", "The 3D editor", "Test hooks").

    python tools/props_test.py <folder with fk_toolkit and fk_stage> <iso>

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it):
  1. the meshes of every asset numbered alike by the archive walk (the numbering of a prop's part) and by the drawn tree; meshes that
     cannot stand alone (a monster's skinned meshes) refused, and so are a mesh an asset lacks and an arena past 18; in Placements mode
     a monster is still refused;
  2. arena 20 from arena 1 with props: a building dropped from the browser and placed at a point (the bottom middle of its box on that
     point), duplicated twice (40 units apart), moved with the move handle, turned with the ring round its middle (15-degree steps),
     scaled with the scale handle round its middle and by the fields (a scaled piece); a single mesh of arena 6's castle
     (battle:6:2 part 12), a monster, a cut-scene model and a model file of the mod's own; a group shown only at night (two torches of
     arena 6), a group renamed and props moved into it; the free placements each group fills; placement 19, an occupied placement
     without and with replace; seventeen monsters (the seventeenth left out) and undo of them; a removal undone and redone;
  3. the game's arena 6: its own pieces locked, its free placements 5-18, three props in two groups;
  4. the mod folder written (data/props.toml with stable prop numbers, the group names, props/<file>) and read back into the tab, with
     a mod folder beside it whose group takes the same placement of arena 20 (a warning naming it);
  5. a mod folder with props on the game's arena 6 only (no new arena): data/props.toml without data/arena.toml.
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
                        '--user-dir', os.environ.get('TK_USER_DIR', os.path.join(tmp, 'ud')), '--test-ui-file', f], capture_output=True, text=True,
                       env=env)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, tag + '_out.txt'), 'w', encoding='utf-8') as o:
        o.write(out)
    return r.returncode, out


def prop_line(out, n, which=-1):
    """A logged state of a prop (props.log; the last by default): (asset, group, pos, rot, scale, middle)."""
    m = re.findall(r'Props: prop %d (\S+)(?: part \d+)? group (\d+) pos ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) rot ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) '
                   r'scale ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) middle ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)\.' % n, out)
    if not m:
        return None
    v = m[which]
    return v[0], int(v[1]), [float(x) for x in v[2:5]], [float(x) for x in v[5:8]], [float(x) for x in v[8:11]], [float(x) for x in v[11:14]]


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    ext = '.exe' if os.name == 'nt' else ''
    tk, fst = (os.path.join(bindir, n + ext) for n in ('fk_toolkit', 'fk_stage'))
    tmp = tempfile.mkdtemp(prefix='fk_props_')
    try:
        mod = os.path.join(tmp, 'mods', 'Props')
        mod2 = os.path.join(tmp, 'mods', 'Props6')
        # a model of one's own: a generated piece of a stage (an HSD scene archive)
        stage = os.path.join(tmp, 's.fkstage')
        subprocess.run([fst, 'new', stage, '--id', '27', '--sample'], capture_output=True)
        subprocess.run([fst, 'export', stage, '--out', os.path.join(tmp, 'exp'), '--iso', iso], capture_output=True)
        dats = [os.path.join(r, f) for r, _, fl in os.walk(os.path.join(tmp, 'exp')) for f in fl if f.endswith('.dat') and 'map' not in f]
        piece = os.path.join(tmp, 'rock.dat')
        if dats:
            shutil.copy(sorted(dats, key=os.path.getsize)[0], piece)
        P = lambda s: s.replace('\\', '/')
        acts = [
            'tab:arenas',
            'arenas.new:20,1',
            'arenas.3d.time:1',
            # 1. the numbering of a prop's part, and the meshes that cannot stand alone
            'arenas.3d.checkpartsall:arena',
            'arenas.3d.checkpartsall:stage',
            'arenas.3d.checkpartsall:buildings',
            'arenas.3d.checkpartsall:scene',
            'arenas.3d.checkpartsall:monsters',
            'arenas.3d.checkparts:battle:6:2',
            'arenas.3d.expectpartok:battle:6:2,12=1',
            'arenas.3d.expectpartok:monster:24,0=0',
            'arenas.3d.expectpartok:scene:3,0=0',
            'arenas.3d.browse:monsters',
            'arenas.3d.browsesel:24',
            'arenas.3d.placebad',
            'arenas.propmode:prop',
            'arenas.props.placebad:monster:24,0',
            'arenas.props.placebad:battle:6:2,99',
            'arenas.props.placebad:battle:30:1',
            # 2. arena 20 with props, in a view the clicks can reach
            'arenas.overlay:camera=0',
            'arenas.overlay:monsters=0',
            'arenas.overlay:lights=0',
            'arenas.3d.cam:30,35,700',
            'arenas.3d.target:0,20,0',
            'wait:5',
            'arenas.3d.browse:buildings',
            'arenas.3d.browsesel:local:0:10',
            'arenas.3d.dropasset:0.5,0.62',
            'arenas.props.expectcount:1',
            'arenas.props.expectprop:0=local:0:10',
            'arenas.props.place:local:0:10=-120,0,-40',
            'arenas.props.expectfoot:1=-120,0,-40',
            'arenas.props.selectprop:1',
            'arenas.3d.duplicate',
            'arenas.props.expectfoot:2=-80,0,-40',
            'arenas.3d.duplicate',
            'arenas.props.expectfoot:3=-40,0,-40',
            'arenas.props.expectcount:4',
            # the handles: move on the grid, turn round the middle, scale round the middle
            'arenas.props.selectprop:3',
            'arenas.props.log',
            'arenas.3d.tool:move',
            'arenas.3d.handledrag:0,120,0',
            'wait:20',
            'arenas.props.log',
            'arenas.3d.tool:turn',
            'arenas.props.markmiddle:3',
            'arenas.3d.handledrag:1,60,40',
            'wait:20',
            'arenas.props.expectsamemiddle:3',
            'arenas.props.selectprop:1',
            'arenas.3d.tool:scale',
            'arenas.props.markmiddle:1',
            'arenas.3d.handledrag:3,60,-60',
            'wait:20',
            'arenas.props.expectsamemiddle:1',
            'arenas.props.log',
            # a scaled piece by the fields
            'arenas.props.selectprop:2',
            'arenas.props.markmiddle:2',
            'arenas.3d.scale:1.5,2,1.5',
            'arenas.props.expectscale:2=1.5,2,1.5',
            'arenas.props.expectsamemiddle:2',
            'arenas.3d.tool:move',
            # a single mesh from the browser, a monster, a cut-scene model, a file of the mod's own
            'arenas.3d.browse:arena',
            'arenas.3d.browsesel:battle:6:2',
            'arenas.3d.browsepart:12',
            'arenas.3d.place',
            'arenas.props.expectprop:4=battle:6:2,12',
            'arenas.props.place:monster:24=70,0,-20',
            'arenas.props.place:scene:3=-70,0,60',
            'arenas.props.addfile:' + P(piece),
            'arenas.props.expectfile:props/rock.dat',
            'arenas.props.expectprop:7=props/rock.dat',
            # groups: one shown only at night (two torches), one renamed with props moved into it
            'arenas.props.newgroup:Night torches',
            'arenas.props.group:1,show=0,0,1',
            'arenas.props.place:battle:6:0=0,0,90',
            'arenas.props.place:battle:6:0=30,0,90',
            'arenas.props.expectprop:8=battle:6:0,g1',
            'arenas.3d.time:1',
            'arenas.props.expectshown:8=0',
            'arenas.3d.time:2',
            'arenas.props.expectshown:8=1',
            'arenas.3d.time:1',
            'arenas.props.newgroup:Spare',
            'arenas.props.group:2,name=Village',
            'arenas.props.selectprop:1,2,3',
            'arenas.props.togroup:2',
            'arenas.props.expectprop:2=local:0:10,g2',
            'arenas.props.selectgroup:2',
            'arenas.3d.expectsel:21,22,23',
            'arenas.props.expectgroups:3',
            'arenas.props.expectplacement:0=5',
            'arenas.props.expectplacement:1=6',
            'arenas.props.expectplacement:2=7',
            'arenas.props.expecterrors:0',
            # the placement checks
            'arenas.props.group:2,place=19',
            'arenas.props.expectline:never draws placement 19',
            'arenas.props.group:2,place=0',
            'arenas.props.expectline:holds a piece',
            'arenas.props.group:2,replace=1',
            'arenas.props.expecterrors:0',
            'arenas.props.expectplacement:2=0',
            'arenas.props.group:2,replace=0',
            'arenas.props.group:2,place=-1',
            'arenas.props.expecterrors:0',
            'arenas.props.log',
        ]
        # seventeen monsters: the seventeenth is left out; then undone
        for i in range(16):
            acts.append('arenas.props.place:monster:24=%d,0,-150' % (i * 30 - 240))
        acts += [
            'arenas.props.expectline:16 monster props',
            'arenas.props.expecterrors:1',
        ]
        acts += ['arenas.3d.undo'] * 16
        acts += [
            'arenas.props.expecterrors:0',
            'arenas.props.expectcount:10',
            # a removal undone and redone
            'arenas.props.selectprop:4',
            'arenas.3d.delete',
            'arenas.props.expectcount:9',
            'arenas.3d.undo',
            'arenas.props.expectcount:10',
            'arenas.props.expectprop:4=battle:6:2,12',
            'arenas.3d.redo',
            'arenas.props.expectcount:9',
            'arenas.3d.undo',
            'arenas.props.expectcount:10',
            # 3. the game's arena 6: its own pieces locked, props in its free placements
            'arenas.ref:6',
            'arenas.3d.expectreadonly:0',
            'arenas.3d.expectlocked:2=1',
            'arenas.props.expectfree:5-18',
            'arenas.props.place:local:0:10=0,0,-150',
            'arenas.props.place:monster:24=0,0,150',
            'arenas.props.newgroup:Night',
            'arenas.props.group:1,show=0,0,1',
            'arenas.props.place:battle:6:0=40,0,0',
            'arenas.props.expectcount:3',
            'arenas.props.expectplacement:0=5',
            'arenas.props.expectplacement:1=6',
            'arenas.props.log',
            'arenas.ref:none',
            'arenas.select:20',
            'arenas.props.log',
            # 4. the mod folder
            'arenas.addpatch',
            'tab:patch',
            'patch.name:Props',
            'patch.writemod',
            'patch.expectok:1',
        ]
        rc, out = toolkit(tk, iso, tmp, acts, {'TK_TEST_PICK_PATCH_MOD_DIR': mod}, 'edit')
        check(rc == 0, 'the props edits, checks and groups (%d actions)' % len(acts), out)
        sums = re.findall(r'(\d+) assets?, (\d+) meshes numbered alike', out)
        check(len(sums) >= 5 and sum(int(m) for _, m in sums[:5]) > 3000,
              'the archive walk and the drawn tree number every mesh alike (%s meshes in %s assets)' %
              (sum(int(m) for _, m in sums[:5]), sum(int(a) for a, _ in sums[:5])))
        before, moved = prop_line(out, 3, 0), prop_line(out, 3, 1)
        check(before is not None and moved is not None and moved[5][0] != before[5][0] and abs(moved[5][0] / 10 - round(moved[5][0] / 10)) < 1e-3,
              'the move handle moved prop 3 along X, its middle on the 10-unit grid (%s to %s)' % (before and before[5][0], moved and moved[5][0]))
        m = re.findall(r'Props: prop 3 \S+ group \d+ pos [-0-9.]+ [-0-9.]+ [-0-9.]+ rot ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)', out)
        if m:
            ry = float(m[-1][1])
            check(ry != 0 and abs(ry / 15 - round(ry / 15)) < 1e-3, 'the turn ring turned prop 3 in 15-degree steps (%.1f degrees)' % ry)
        s1 = prop_line(out, 1)
        check(s1 is not None and s1[4][0] != 1 and s1[4][0] == s1[4][1] == s1[4][2], 'the scale handle scaled prop 1 evenly (%s)' % (s1[4] if s1 else None))

        toml = ''
        tp = os.path.join(mod, 'data', 'props.toml')
        if os.path.exists(tp):
            toml = open(tp, encoding='utf-8').read()
        for k in ('[props.arena.20]', '[props.arena.6]', 'prop.4.asset = "battle:6:2"', 'prop.4.part = 12', 'prop.5.asset = "monster:24"',
                  'prop.6.asset = "scene:3"', 'prop.7.asset = "props/rock.dat"', 'group.1.show = [false, false, true]', '# group.1 = "Night torches"',
                  '# group.2 = "Village"', 'prop.2.scale = [1.5, 2, 1.5]', 'prop.8.group = 1', 'prop.1.group = 2'):
            check(k in toml, 'props.toml has %s' % k)
        check('prop.9.' in toml and 'prop.10.' not in toml, 'the prop numbers stay as they were made (0 to 9; the undone monsters are gone)')
        check(os.path.exists(os.path.join(mod, 'props', 'rock.dat')) and dats and
              open(os.path.join(mod, 'props', 'rock.dat'), 'rb').read() == open(piece, 'rb').read(), 'the own model file is written as props/rock.dat')
        check(os.path.exists(os.path.join(mod, 'data', 'arena.toml')), 'the new arena is written beside them (data/arena.toml)')

        # read back: the same props and groups; a mod folder beside it with a group on the same placement of arena 20 (a warning)
        other = os.path.join(tmp, 'mods', 'Other')
        os.makedirs(os.path.join(other, 'data'), exist_ok=True)
        with open(os.path.join(other, 'mod.ini'), 'w', encoding='utf-8') as f:
            f.write('name = Other\n')
        with open(os.path.join(other, 'data', 'props.toml'), 'w', encoding='utf-8') as f:
            f.write('[props.arena.20]\nprop.0.asset = "local:0:10"\nprop.0.pos = [0, 0, 200]\n')
        acts2 = [
            'tab:arenas',
            'arenas.openmod:' + P(mod),
            'arenas.expectissue:group 0 and group 0 of "Other" both fill placement 5',
            'arenas.expectissue:takes the next free placement, with a conflict line in the Mods tab',
            'arenas.select:20',
            'arenas.props.expectcount:10',
            'arenas.props.expectgroups:3',
            'arenas.props.expectprop:4=battle:6:2,12',
            'arenas.props.expectprop:7=props/rock.dat',
            'arenas.props.expectprop:2=local:0:10,g2',
            'arenas.props.expectscale:2=1.5,2,1.5',
            'arenas.props.expectplacement:1=6',
            'arenas.props.expecterrors:0',
            'arenas.props.log',
            'arenas.ref:6',
            'arenas.props.expectcount:3',
            'arenas.props.expectplacement:1=6',
            'arenas.ref:none',
            'arenas.expecterrors:0',
        ]
        rc, out2 = toolkit(tk, iso, tmp, acts2, None, 'readback')
        check(rc == 0, 'the mod folder read back into the tab (the same props, groups and names)', out2)
        a, b = prop_line(out, 2), prop_line(out2, 2)
        check(a is not None and b is not None and all(abs(x - y) < 1e-3 for x, y in zip(a[2] + a[3] + a[4], b[2] + b[3] + b[4])),
              'prop 2 reads back with the same position, turn and scale')

        # 5. props on the game's arena 6 only
        acts3 = [
            'tab:arenas',
            'arenas.ref:6',
            'arenas.props.place:local:0:10=0,0,-150',
            'arenas.addpatch',
            'tab:patch',
            'patch.name:Props6',
            'patch.writemod',
            'patch.expectok:1',
        ]
        rc, out3 = toolkit(tk, iso, tmp, acts3, {'TK_TEST_PICK_PATCH_MOD_DIR': mod2}, 'retail')
        check(rc == 0, 'a mod folder with props on the game\'s arena 6 only', out3)
        t6 = os.path.join(mod2, 'data', 'props.toml')
        check(os.path.exists(t6) and '[props.arena.6]' in open(t6, encoding='utf-8').read() and
              not os.path.exists(os.path.join(mod2, 'data', 'arena.toml')), 'it holds data/props.toml and no data/arena.toml')
    finally:
        if os.environ.get('TK_KEEP'):
            print('kept ' + tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
