#!/usr/bin/env python3
"""Test of the display-list budget of props (MANUAL "Props", "The 3D editor", "Test hooks").

    python tools/dlmeter_test.py <folder with fk_toolkit> <iso> [<folder for pictures>]

The game draws every mesh of every prop every frame and caps a place's props at 8 MB of display lists (each polygon object's display
list is n_display blocks of 32 bytes; a whole asset counts every mesh of its draw tree, a single-mesh prop that mesh's own). It counts
them as it lays the place out, group by group and prop by prop, and leaves out each prop that would pass the budget (a smaller one
after it may still fit). In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it):
  1. arena 20 from arena 1: a single mesh of arena 6's castle (battle:6:2 part 12) and tree rings (battle:1:3, 174,816 bytes each) in
     two groups; the meter's bytes after each step; past the budget the warning names how many props the game leaves out and which,
     Go to selects the first one left out, and a single mesh (160 bytes) placed after them still fits;
  2. the game's arena 6 with a tree ring, the castle's mesh and the whole castle (147,744 bytes), well under the budget;
  3. the mod folder written (for a check against the game's own log of the same mod);
  4. pictures of the meter and the warning (only with a picture folder);
  5. the same meter in the Stages tab (a new stage with a tree ring and the castle).
Exits non-zero when a check fails.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

failed = 0
RING = 174816          # battle:1:3, the game's asset line: "(174816 display-list bytes)"
CASTLE = 147744        # battle:6:2 whole: "(147744 display-list bytes)"
BUDGET = 8 << 20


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


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    shots = sys.argv[3] if len(sys.argv) > 3 else ''
    ext = '.exe' if os.name == 'nt' else ''
    tk = os.path.join(bindir, 'fk_toolkit' + ext)
    tmp = tempfile.mkdtemp(prefix='fk_dlmeter_')
    if shots:
        os.makedirs(shots, exist_ok=True)
    P = lambda s: s.replace('\\', '/')
    shot = lambda name: (['wait:5', 'shot:' + P(os.path.join(shots, name))] if shots else [])
    try:
        mod = os.path.join(tmp, 'mods', 'HeavyProps')
        acts = [
            'tab:arenas',
            'arenas.new:20,1',
            'arenas.3d.time:1',
            'arenas.overlay:camera=0',
            'arenas.overlay:monsters=0',
            'arenas.overlay:lights=0',
            'arenas.3d.cam:0,900,1400',
            'arenas.3d.target:0,0,0',
            'arenas.propmode:prop',
            'arenas.props.expectdl:0,0',
            # prop 0: one mesh of the castle (its own polygon objects only)
            'arenas.props.place:battle:6:2,12=0,0,0',
            'arenas.props.log',
            # a second group of tree rings: props 1 to 49
            'arenas.props.newgroup:Rings',
            'arenas.props.place:battle:1:3=0,0,0',
            'arenas.props.log',
        ]
        for i in range(48):
            acts.append('arenas.props.place:battle:1:3=%d,0,%d' % ((i % 8) * 60 - 210, (i // 8) * 60 - 150))
        acts += [
            'arenas.props.log',
            # prop 50: one more single mesh, which still fits after the rings left out
            'arenas.props.place:battle:6:2,12=0,0,200',
            'arenas.props.log',
            'arenas.props.expectline:the game leaves 2 props out: prop.48, prop.49',
            'arenas.props.expectdlfirst:48',
            'arenas.props.expectwarnings:1',
            'arenas.props.expecterrors:0',
            'wait:5',
        ]
        acts += shot('meter_arena20.png')
        acts += ['arenas.docklog', 'arenas.checks:1', 'wait:3', 'arenas.expectpopup:1']
        acts += shot('checks_popup.png')
        acts += ['arenas.gototext:8 MB of display lists', 'wait:5', 'arenas.expectpopup:0', 'arenas.expectpage:selected',
                 'arenas.3d.expectsel:68']
        acts += shot('goto_left_out.png')
        acts += [
            # 2. the game's arena 6 under the budget
            'arenas.ref:6',
            'arenas.props.place:battle:1:3=0,0,-150',
            'arenas.props.place:battle:6:2,12=0,0,150',
            'arenas.props.place:battle:6:2=0,0,0',
            'arenas.props.log',
            'arenas.props.expectwarnings:0',
        ]
        acts += shot('meter_arena6.png')
        acts += [
            # 3. the mod folder (the game's log of it is the check of the count)
            'arenas.ref:none',
            'arenas.select:20',
            'arenas.addpatch',
            'tab:patch',
            'patch.name:HeavyProps',
            'patch.writemod',
            'patch.expectok:1',
        ]
        rc, out = toolkit(tk, iso, tmp, acts, {'TK_TEST_PICK_PATCH_MOD_DIR': mod}, 'heavy')
        check(rc == 0, 'the budget edits and checks (%d actions)' % len(acts), out)
        logs = re.findall(r'Props: (\S+): (\d+) props, \d+ monsters, (\d+) meshes, \d+ joints, (\d+) display-list bytes', out)
        part = int(logs[0][3]) if logs else -1
        check(len(logs) >= 5 and 0 < part < RING, 'one mesh of the castle counts its own display lists (%d bytes)' % part)
        check(len(logs) >= 5 and int(logs[1][3]) == part + RING, 'a whole tree ring adds its asset\'s %d bytes' % RING)
        kept = (BUDGET - part) // RING
        check(len(logs) >= 5 and int(logs[2][3]) == part + kept * RING and int(logs[2][1]) == 1 + kept,
              'past 8 MB the game keeps %d rings (%s bytes kept, %d props)' % (kept, logs[2][3] if len(logs) > 2 else '?', int(logs[2][1]) if len(logs) > 2 else -1))
        check(len(logs) >= 5 and int(logs[3][3]) == 2 * part + kept * RING and int(logs[3][1]) == 2 + kept,
              'a single mesh after the rings left out still fits (%s bytes, %s props)' % (logs[3][3] if len(logs) > 3 else '?', logs[3][1] if len(logs) > 3 else '?'))
        check(len(logs) >= 5 and logs[4][0] == 'props.arena.6' and int(logs[4][3]) == part + RING + CASTLE,
              'arena 6 counts its own props (%s bytes)' % (logs[4][3] if len(logs) > 4 else '?'))
        tp = os.path.join(mod, 'data', 'props.toml')
        check(os.path.exists(tp) and 'prop.49.asset = "battle:1:3"' in open(tp, encoding='utf-8').read() and
              '[props.arena.6]' in open(tp, encoding='utf-8').read(),
              'the mod folder keeps every prop (the game leaves them out, not the toolkit)')
        if os.environ.get('TK_COPY_MOD'):
            dst = os.environ['TK_COPY_MOD']
            shutil.rmtree(dst, ignore_errors=True)
            shutil.copytree(mod, dst)
            print('mod copied to ' + dst)
        # 5. the Stages tab shows the same meter: a new stage with a tree ring and the castle
        acts2 = ['tab:stages', 'stages.view:3d', 'wait:3', 'stages.new:blank', 'stages.id:27', 'stages.donor:0', 'stages.name:DlMeter',
                 'stages.mission:y01', 'wait:5', 'stages.cam:0,900,1800', 'stages.camtarget:0,0,0', 'wait:3', 'stages.mode:props',
                 'stages.props.place:battle:1:3=0,0,0', 'stages.props.place:battle:6:2=400,0,0', 'stages.props.log',
                 'stages.props.expectdl:%d,0' % (RING + CASTLE)]
        acts2 += shot('meter_stage27.png')
        rc, out2 = toolkit(tk, iso, tmp, acts2, None, 'stage')
        check(rc == 0, 'the Stages tab counts the same display lists (%d bytes)' % (RING + CASTLE), out2)
        for l in logs:
            print('  %s: %s props, %s meshes, %s display-list bytes' % l)
    finally:
        if os.environ.get('TK_KEEP'):
            print('kept ' + tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
