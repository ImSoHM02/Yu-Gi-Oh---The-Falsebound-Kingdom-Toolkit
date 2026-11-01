#!/usr/bin/env python3
"""Test of the New arenas tab and the arena view (README "New arenas tab", STAGES.md "Terrain ids", SCRIPTS.md "battle_point").

    python tools/new_arena_test.py <folder with fk_toolkit, fk_stage, fk_script> <iso>

In a temporary folder (deleted afterwards), a "mods" folder with three mods:
  1. ArenaPack (the toolkit): arena 20 from arena 1 with a red night fog and a scenery piece of its own, arena 21 empty then given a
     donor; the cursor mask rule for like 14 (column 2) and 1 (column 3); a bad reference, a bad id refused; the .fkp refuses the list;
     the mod folder has data/arena.toml and arena/20/piece5.dat;
  2. MissionPack (the toolkit): it requires ArenaPack, so arenas 20 and 21 are usable; a debug duel in arena 20 goes into
     data/mod_units.toml, one in arena 22 is refused; mod.ini says requires = ArenaPack;
  3. ArenaPack read back into the tab and written again: the same files;
  4. fk_stage check of a stage whose cells hold 20: an error alone, none with --arenas ArenaPack or MissionPack, and with --arenas of a
     mod beside them that does not require ArenaPack an error with the hint to add requires;
  5. fk_script check of a battle_point in arena 20: an error alone, none with --arenas MissionPack.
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
        bad = [l for l in lines if 'FAIL' in l or 'error' in l.lower() or 'warning' in l.lower()]
        for line in (bad if bad else lines[-25:]):
            print('    ' + line)


def toolkit(exe, iso, tmp, actions, picks):
    f = os.path.join(tmp, 'actions.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.update(picks)
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_SHOWN', '0')
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_RAISED', '0')
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2900,500'), '--window', '1400x900', '--user-dir',
                        os.path.join(tmp, 'ud'), '--test-ui-file', f], capture_output=True, text=True, env=env)
    return r.returncode, r.stdout + r.stderr


def run(exe, *args):
    r = subprocess.run([exe] + list(args), capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def read(path, mode='r'):
    if not os.path.exists(path):
        return '' if mode == 'r' else b''
    with open(path, mode, **({'encoding': 'utf-8'} if mode == 'r' else {})) as f:
        return f.read()


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    ext = '.exe' if os.name == 'nt' else ''
    tk, fst, fs = (os.path.join(bindir, n + ext) for n in ('fk_toolkit', 'fk_stage', 'fk_script'))
    tmp = tempfile.mkdtemp(prefix='fk_newarena_')
    try:
        mods = os.path.join(tmp, 'mods')
        pack, mission, pack2, other = (os.path.join(mods, n) for n in ('ArenaPack', 'MissionPack', 'ArenaPack2', 'Other'))
        # a scenery piece of one's own: a generated piece of a stage (an HSD scene archive)
        stage = os.path.join(tmp, 's.fkstage')
        run(fst, 'new', stage, '--id', '27', '--sample')
        run(fst, 'export', stage, '--out', os.path.join(tmp, 'exp'), '--iso', iso)
        dats = [os.path.join(r, f) for r, _, fl in os.walk(os.path.join(tmp, 'exp')) for f in fl if f.endswith('.dat') and 'map' not in f]
        piece = os.path.join(tmp, 'piece.dat')
        if dats:
            shutil.copy(sorted(dats, key=os.path.getsize)[0], piece)
        rc, out = toolkit(tk, iso, tmp, [
            'tab:arenas', 'arenas.new:20,1', 'arenas.expecterrors:0', 'arenas.expectusable:20=1', 'arenas.expectusable:21=0',
            'arenas.set:env.2.fog_color=[200, 40, 40, 255]', 'arenas.expectvalue:env.2.fog_color=#C82828FF',
            'arenas.set:like=14', 'arenas.set:cursor_mask.0=4', 'arenas.set:cursor_mask.1=4', 'arenas.set:cursor_mask.2=0', 'arenas.expecterrors:0', 'arenas.expectusable:20=1',
            'arenas.set:like=donor', 'arenas.expecterrors:1', 'arenas.expectusable:20=0', 'arenas.set:cursor_mask.0=revert',
            'arenas.set:cursor_mask.1=revert', 'arenas.set:cursor_mask.2=revert', 'arenas.expecterrors:0',
            'arenas.piecefile:5=' + piece, 'arenas.set:scenery.6=local:5:3', 'arenas.setbad:scenery.7=battle:19:0', 'arenas.setbad:id=50',
            'arenas.new:21,-1', 'arenas.expecterrors:1', 'arenas.set:donor=3', 'arenas.expecterrors:0', 'arenas.expectusable:21=1',
            'arenas.addpatch', 'arenas.page:arena', 'wait:1', 'scroll:##arenas_insp,end',
            'tab:patch', 'patch.name:ArenaPack', 'patch.writefkp', 'expect:can only go into a mod folder', 'patch.writemod',
            'expect:wrote the mod folder'],
            {'TK_TEST_PICK_PATCH_EXTRACT': piece, 'TK_TEST_PICK_PATCH_MOD_DIR': pack, 'TK_TEST_PICK_PATCH_FKP_SAVE': os.path.join(tmp, 'x.fkp')})
        check(rc == 0 and '0 failures' in out, 'toolkit: arenas 20 and 21, the mask rule by like, refusals, .fkp refused, mod folder written', out)
        at = read(os.path.join(pack, 'data', 'arena.toml'))
        check('[new_arena.20]' in at and 'donor = 1' in at and 'env.2.fog_color = [200, 40, 40, 255]' in at and
              'scenery.5 = "arena/20/piece5.dat"' in at and 'scenery.6 = "local:5:3"' in at and '[new_arena.21]' in at and 'donor = 3' in at and
              'like' not in at and 'cursor_mask' not in at, 'data/arena.toml: both arenas with what differs from their donors', at)
        pd = read(os.path.join(pack, 'arena', '20', 'piece5.dat'), 'rb')
        check(len(pd) > 0x20 and pd == read(piece, 'rb'), 'arena/20/piece5.dat is the piece (%d bytes)' % len(pd))

        rc, out = toolkit(tk, iso, tmp, [
            'tab:arenas', 'arenas.expectusable:20=0', 'arenas.require:' + pack, 'arenas.expectusable:20=1', 'arenas.expectusable:21=1',
            'arenas.expectusable:22=0', 'tab:data', 'data.set:debug_duel.0.0:scene_arg=20', 'data.expectvalue:debug_duel.0.0:scene_arg=20',
            'data.set:debug_duel.0.1:scene_arg=22', 'data.addpatch', 'expect:added as a mod-folder entry',
            'tab:patch', 'patch.name:MissionPack', 'patch.writemod', 'expect:wrote the mod folder'], {'TK_TEST_PICK_PATCH_MOD_DIR': mission})
        ini = read(os.path.join(mission, 'mod.ini'))
        un = read(os.path.join(mission, 'data', 'mod_units.toml'))
        check(rc == 0 and '0 failures' in out and 'requires = ArenaPack' in ini and '[debug_duel.0.0]' in un and 'scene_arg = 20' in un and
              'scene_arg = 22' not in un, 'MissionPack requires ArenaPack: its arenas are usable, a duel in arena 20 written, 22 refused', out + ini + un)

        rc, out = toolkit(tk, iso, tmp, ['tab:arenas', 'arenas.openmod:' + pack, 'arenas.expectcount:2', 'arenas.select:20',
                                          'arenas.expectvalue:env.2.fog_color=#C82828FF', 'arenas.expecterrors:0', 'arenas.addpatch', 'tab:patch',
                                          'patch.name:ArenaPack', 'patch.writemod', 'expect:wrote the mod folder'], {'TK_TEST_PICK_PATCH_MOD_DIR': pack2})
        same = all(read(os.path.join(pack, p), 'rb') == read(os.path.join(pack2, p), 'rb') for p in ('data/arena.toml', 'arena/20/piece5.dat'))
        check(rc == 0 and '0 failures' in out and same, 'ArenaPack read back and written again: the same files', out)
        shutil.rmtree(pack2, ignore_errors=True)

        os.makedirs(other)
        with open(os.path.join(other, 'mod.ini'), 'w', encoding='utf-8') as o:
            o.write('name = Other\n')
        lines = read(stage).split('\n')
        rows = [i for i, l in enumerate(lines) if l.startswith('ids = ')]
        for r, c in ((40, 40), (40, 41), (41, 40)):
            i = rows[r]
            lines[i] = lines[i][:6 + 2 * c] + '14' + lines[i][8 + 2 * c:]
        with open(stage, 'w', encoding='utf-8') as o:
            o.write('\n'.join(lines))
        rc0, o0 = run(fst, 'check', stage)
        rc1, o1 = run(fst, 'check', stage, '--arenas', pack, '--iso', iso)
        rc2, o2 = run(fst, 'check', stage, '--arenas', mission, '--iso', iso)
        rc3, o3 = run(fst, 'check', stage, '--arenas', other, '--iso', iso)
        check(rc0 != 0 and '3 cells of id 20' in o0 and rc1 == 0 and rc2 == 0 and rc3 != 0 and 'add requires = ArenaPack' in o3,
              'fk_stage: cells of arena 20 are an error alone and in a mod without requires (with the hint), none in ArenaPack or MissionPack',
              o0 + o1 + o2 + o3)

        txt = os.path.join(tmp, 'y01.txt')
        run(fs, 'dump', iso, '--script', 'y01', '-o', txt)
        y01 = read(txt)
        src = os.path.join(tmp, 'b.txt')
        with open(src, 'w', encoding='utf-8') as o:
            o.write(y01.replace('\nL0114:', '\n    battle_point       x=0 z=0 radius=40 enemy=0 arena=20 win=next lose=next\nL0114:', 1))
        rc4, o4 = run(fs, 'check', src, '--iso', iso)
        rc5, o5 = run(fs, 'check', src, '--iso', iso, '--arenas', mission)
        check(rc4 != 0 and 'arena 20' in o4 and rc5 == 0 and not re.search(r'arena 20', o5), 'fk_script: battle_point in arena 20 needs a mod that '
              'defines or requires it', o4 + o5)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failure(s)' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
