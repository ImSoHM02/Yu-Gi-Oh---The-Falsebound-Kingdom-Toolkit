#!/usr/bin/env python3
"""Test of the checks that keep a battle from hanging or crashing at its start (STAGES.md "Terrain kinds", DATA.md "Battle camera
masks", SCRIPTS.md "battle_point").

    python tools/arena_check_test.py <folder with fk_stage, fk_data, fk_script> <iso>

Works in a temporary folder (deleted afterwards). Checks:
  1. fk_stage: a stage whose terrain has cells of id 19 or 40 has errors (one per id) and `fk_stage mod` writes nothing; the same stage
     with only arena ids and walls has none;
  2. fk_data: an edits file that leaves an arena's camera masks hanging (an empty row 1, [0, 4, 0] outside arenas 14, 17 and 18, an empty
     mask B) is refused with the arena named, one that sets them in an order whose steps pass through such a state but ends usable is
     accepted, and the disc's own masks (arena 19's zeros) read back; a duel in arena 19 is refused;
  3. fk_script: a script whose battle_point names arena 19 or 25 has an error, the terrain's arena and arena 14 pass.
Exits non-zero when a check fails.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    tool = lambda n: os.path.join(bindir, n + ('.exe' if os.name == 'nt' else ''))
    tmp = tempfile.mkdtemp(prefix='fk_arena_')
    failed = 0

    def run(name, *args):
        r = subprocess.run([tool(name)] + list(args), capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    def check(ok, what, detail=''):
        nonlocal failed
        print('%s: %s%s' % ('PASS' if ok else 'FAIL', what, '' if ok or not detail else '\n    ' + detail.strip().replace('\n', '\n    ')))
        failed += 0 if ok else 1

    def path(*p):
        return os.path.join(tmp, *p)

    def write(name, text):
        with open(path(name), 'w', encoding='utf-8') as f:
            f.write(text)
        return path(name)

    try:
        # 1. the terrain painter's checks
        rc, out = run('fk_stage', 'new', path('s.fkstage'), '--id', '27', '--sample')
        with open(path('s.fkstage'), encoding='utf-8') as f:
            lines = f.read().split('\n')
        rows = [i for i, l in enumerate(lines) if l.startswith('ids = ')]
        def put(row, col, ident):
            i = rows[row]
            hexrow = lines[i][6:]
            lines[i] = 'ids = ' + hexrow[:2 * col] + '%02x' % ident + hexrow[2 * col + 2:]
        put(40, 40, 0x13)
        put(41, 40, 0x13)
        put(42, 42, 0x28)
        with open(path('bad.fkstage'), 'w', encoding='utf-8') as f:
            f.write('\n'.join(lines))
        rc, out = run('fk_stage', 'check', path('bad.fkstage'))
        check('2 cells of id 19: a battle there would hang' in out and '1 cell of id 40: a battle there would crash' in out and
              re.search(r'stage 27: 2 error', out) is not None, 'stage: cells of ids 19 and 40 are two errors', out)
        rc, out = run('fk_stage', 'mod', path('bad.fkstage'), '--mod-dir', path('mod'))
        check(rc != 0 and not os.path.exists(path('mod', 'files')), 'stage: a stage with those errors writes no mod folder', out)
        put(40, 40, 0x10)
        put(41, 40, 0x11)
        put(42, 42, 0x63)
        with open(path('good.fkstage'), 'w', encoding='utf-8') as f:
            f.write('\n'.join(lines))
        rc, out = run('fk_stage', 'check', path('good.fkstage'))
        check(re.search(r'stage 27: 0 error', out) is not None, 'stage: ids 16, 17 and the wall are no error', out)

        # 1b. the walk check (warnings): the sample's walled compound and its mountain
        rc, out = run('fk_stage', 'check', path('s.fkstage'))
        rc2, out2 = run('fk_stage', 'check', path('s.fkstage'), '--console')
        check(rc == 0 and 'the straight line between them crosses a wall' in out and 'higher than 150' in out and 'original game crashes' not in out
              and 'original game crashes' in out2, 'stage: the walk check warns about walls between bases and tall hills; --console adds thin walls',
              out + out2)

        # 2. the arena table and the duels
        bad = write('bad.toml', '[arena.5]\ncursor_mask = [1023, 0, 1023]\n[arena.6]\ncursor_mask = [0, 4, 0]\n'
                                '[arena.7]\ncursor_mask_b = 0\n')
        rc, out = run('fk_data', 'check', iso, bad)
        check(rc != 0 and 'arena 5: Mask row 1 allows no position 0 to 9' in out and 'arena 6: no mask row allows position 3' in out and
              'arena 7: Mask B allows no position 0 to 4' in out, 'data: masks that would hang arenas 5, 6 and 7 are refused', out)
        good = write('good.toml', '[arena.14]\ncursor_mask = [0, 1, 4]\n[arena.8]\ncursor_mask = [0, 1023, 0]\n')
        rc, out = run('fk_data', 'check', iso, good)
        check(rc == 0, 'data: [0, 1, 4] in arena 14 (set through [0, 1, 0]) and [0, 1023, 0] in arena 8 are accepted', out)
        rc, dump = run('fk_data', 'dump', iso, '-o', path('dump.toml'), '--table', 'arena_camera', '--no-text')
        rc, out = run('fk_data', 'check', iso, path('dump.toml'))
        check(rc == 0 and os.path.exists(path('dump.toml')), "data: the disc's own battle camera table (arena 19's masks all 0) reads back", out + dump)
        duel = write('duel.toml', '[debug_duel.0.3]\nscene_arg = 19\n')
        rc, out = run('fk_data', 'check', iso, duel)
        check(rc != 0 and 'scene_arg' in out, 'data: a duel in arena 19 is refused', out)

        # 3. the script checker: y01 with one more battle_point in front of its label L0114
        rc, out = run('fk_script', 'dump', iso, '--script', 'y01', '--no-raw', '-o', path('y01.txt'))
        with open(path('y01.txt'), encoding='utf-8') as f:
            y01 = f.read()
        check(rc == 0 and '\nL0114:' in y01, 'script: dump y01', out)
        for arena, ok in (('terrain', True), ('14', True), ('19', False), ('25', False)):
            line = '    battle_point       x=0 z=0 radius=40 enemy=0 arena=%s win=next lose=next\n' % arena
            src = write('s_%s.txt' % arena, y01.replace('\nL0114:', '\n' + line + 'L0114:', 1))
            rc, out = run('fk_script', 'check', src, '--iso', iso)
            has = re.search(r'arena (19|25)', out) is not None and ('hang' in out or 'crash' in out)
            check(has != ok, 'script: battle_point with arena %s %s' % (arena, 'passes' if ok else 'is an error'), out)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failure(s)' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
