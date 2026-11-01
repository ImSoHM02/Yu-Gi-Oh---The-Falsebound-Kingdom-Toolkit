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
    finally:
        if os.environ.get('TK_KEEP'):
            print('kept', tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('vground_test: %s' % ('all passed' if failed == 0 else '%d failed' % failed))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
