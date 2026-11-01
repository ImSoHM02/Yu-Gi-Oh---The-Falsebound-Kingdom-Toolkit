#!/usr/bin/env python3
"""Test of the editor layout of the New arenas and Stages tabs (README "The 3D editor", "Editor layout"; tk_docks.h).

    python tools/layout_test.py <folder with fk_toolkit> <iso> [<folder for pictures>]

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it):
  1. both tabs at 1600 x 900: the three docks open at first (Stages: the Assets tray folded); each folds and opens with its test hook and
     with its key through ImGui's input queue ([ ] \\); the Inspector's pages; a real click on an object in the view switches the
     Inspector to Selected; the Checks summary counts the problems, its popup opens, and Go to selects the problem's place (a props
     group on placement 19: its prop selected; an empty arena: the Arena page; a base on a wall in Stages: that base on Selected); the
     Stages outliner with 400 props stays quick and its filter narrows it;
  2. a second run with the same user folder: the sizes and folded states come back;
  3. a 1280 x 720 window: the docks folded themselves (the view keeps at least 560 x 360 px, or every dock is folded), and a dock the
     user opens stays open;
  4. text size 150 %: the layout still holds (the view bar keeps the Checks summary).
With a picture folder, the toolkit's own captures of each state go there. Exits non-zero when a check fails.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

failed = 0
ROCK = os.environ.get('TK_ROCK', 'battle:4:2')  # a rock of arena 4 (a few meshes)


def check(ok, what, out=''):
    global failed
    print('%s: %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    failed += 0 if ok else 1
    if not ok and out:
        lines = out.splitlines()
        bad = [l for l in lines if 'FAIL' in l or 'error' in l.lower()]
        for line in (bad if bad else lines[-25:]):
            print('    ' + line)


def toolkit(exe, iso, tmp, actions, ud, window='1600x900', tag='run'):
    f = os.path.join(tmp, tag + '.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_SHOWN', '0')
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_RAISED', '0')
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2900,500'), '--window', window, '--no-reopen',
                        '--user-dir', ud, '--test-ui-file', f], capture_output=True, text=True, env=env)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, tag + '_out.txt'), 'w', encoding='utf-8') as o:
        o.write(out)
    return r.returncode, out


def docks(out, tab):
    """the docklog lines of a tab: [(left open, left px, right open, right px, tray open, tray px, view w, view h, page, errors, warnings)]"""
    pat = r'docks %s: left (open|folded) (\d+), right (open|folded) (\d+), tray (open|folded) (\d+), view (\d+)x(\d+), page (\w+), (\d+) errors, (\d+) warnings' % tab
    return [(m[0] == 'open', int(m[1]), m[2] == 'open', int(m[3]), m[4] == 'open', int(m[5]), int(m[6]), int(m[7]), m[8], int(m[9]), int(m[10]))
            for m in re.findall(pat, out)]


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    shots = sys.argv[3] if len(sys.argv) > 3 else None
    tk = os.path.join(bindir, 'fk_toolkit' + ('.exe' if os.name == 'nt' else ''))
    tmp = tempfile.mkdtemp(prefix='fk_layout_')
    ud = os.environ.get('TK_USER_DIR', os.path.join(tmp, 'ud'))
    if shots:
        os.makedirs(shots, exist_ok=True)

    def shot(name):
        return ['wait:4', 'shot:%s' % os.path.join(shots, name).replace('\\', '/')] if shots else []

    try:
        # 1. both tabs at 1600 x 900
        acts = ['tab:arenas', 'arenas.docklog',
                'arenas.expectdock:left=1', 'arenas.expectdock:right=1', 'arenas.expectdock:tray=1',
                'arenas.dock:left=0', 'arenas.expectdock:left=0', 'arenas.dock:left=1',
                'arenas.dockkey:[', 'wait:5', 'arenas.expectdock:left=0', 'arenas.dockkey:[', 'wait:5', 'arenas.expectdock:left=1',
                'arenas.dockkey:]', 'wait:5', 'arenas.expectdock:right=0', 'arenas.dockkey:]', 'wait:5', 'arenas.expectdock:right=1',
                'arenas.dockkey:\\', 'wait:5', 'arenas.expectdock:tray=0', 'arenas.dockkey:\\', 'wait:5', 'arenas.expectdock:tray=1',
                'arenas.new:20,6', 'wait:20', 'arenas.3d.waitthumbs', 'arenas.page:tool', 'arenas.expectpage:tool']
        acts += shot('arenas_open_tool.png')
        acts += ['arenas.3d.pickobj:3', 'wait:5', 'arenas.expectpage:selected', 'arenas.3d.expectsel:3']
        acts += shot('arenas_selected.png')
        acts += ['arenas.page:arena', 'arenas.expectpage:arena']
        acts += shot('arenas_page_arena.png')
        acts += ['arenas.expectchecks:0,0', 'arenas.propmode:prop', 'arenas.props.place:%s=0,0,0' % ROCK, 'arenas.props.group:0,place=19', 'wait:5',
                 'arenas.docklog', 'arenas.checks:1', 'wait:3', 'arenas.expectpopup:1']
        acts += shot('arenas_checks_popup.png')
        acts += ['arenas.gototext:placement 19', 'wait:5', 'arenas.expectpopup:0', 'arenas.expectpage:selected', 'arenas.3d.expectsel:20',
                 'arenas.props.group:0,place=-1', 'arenas.new:21,-1', 'wait:10', 'arenas.docklog', 'arenas.gototext:arena 21', 'wait:5',
                 'arenas.expectpage:arena', 'arenas.select:20', 'wait:5']
        acts += ['arenas.dock:all=0', 'wait:3', 'arenas.docklog']
        acts += shot('arenas_folded.png')
        acts += ['arenas.dock:all=1', 'arenas.docksize:left=260', 'arenas.dock:tray=0', 'wait:3', 'arenas.docklog',
                 'tab:stages', 'stages.docklog', 'stages.expectdock:tray=0', 'stages.new:blank', 'stages.base:0:-400,-400', 'stages.kind:99',
                 'stages.rect:30,30,35,35', 'wait:3', 'stages.docklog', 'stages.gototext:stands on a wall', 'wait:5', 'stages.expectpage:selected',
                 'stages.expectpick:base:0', 'stages.undo', 'stages.dock:tray=1', 'stages.page:stage']
        acts += shot('stages_map_stage.png')
        acts += ['stages.dock:all=0', 'wait:3']
        acts += shot('stages_map_folded.png')
        acts += ['stages.dock:all=1', 'stages.view:3d', 'wait:20', 'stages.mode:props', 'stages.page:tool', 'stages.3d.waitthumbs']
        acts += shot('stages_3d_tool.png')
        acts += ['stages.3d.scatter:%s,0,0,1300,400,7' % ROCK, 'wait:10', 'stages.outllog', 'stages.expectoutl:431',
                 'stages.outlfilter:Prop 39', 'wait:3', 'stages.outllog', 'stages.outlfilter:', 'wait:3', 'stages.3d.pickobj:20', 'wait:5',
                 'stages.expectpage:selected', 'stages.expectpick:prop']
        acts += shot('stages_3d_selected.png')
        acts += ['stages.dock:tray=0', 'stages.docksize:right=360', 'wait:3', 'stages.docklog', 'exit']
        rc, out = toolkit(tk, iso, tmp, acts, ud, tag='a')
        check(rc == 0 and '0 failures' in out, 'docks fold and open by hook and key, pages, a view click shows Selected, Checks and Go to', out)
        d = docks(out, 'arenas')
        check(len(d) >= 5 and d[0][0] and d[0][2] and d[0][4] and d[0][6] >= 560 and d[0][7] >= 360, 'New arenas opens with three docks open and room for the view',
              str(d[:1]))
        check(len(d) >= 5 and d[1][10] + d[1][9] >= 1 and d[2][9] >= 1, 'the Checks summary counts the props group and the empty arena', str(d))
        check(len(d) >= 5 and not d[3][0] and not d[3][2] and not d[3][4] and d[3][1] <= 30 and d[3][3] <= 30, 'every dock folds to a thin rail',
              str(d[3:4]))
        s = docks(out, 'stages')
        check(len(s) >= 3 and not s[0][4] and s[1][9] >= 1, 'Stages opens with the Assets tray folded; a base on a wall is an error', str(s))
        m = re.findall(r'outliner rows (\d+), drawn in (\d+) us', out)
        check(len(m) >= 2 and int(m[0][0]) == 431 and int(m[1][0]) < 60, 'the outliner lists 400 props and its filter narrows them', str(m))
        check(len(m) >= 1 and int(m[0][1]) < 8000, 'the outliner draws 431 rows in under 8 ms (only the rows in sight)', str(m))

        # 2. remembered: the sizes and folded states come back in a new run
        rc, out = toolkit(tk, iso, tmp, ['tab:arenas', 'arenas.docklog', 'tab:stages', 'stages.docklog', 'exit'], ud, tag='b')
        d, s = docks(out, 'arenas'), docks(out, 'stages')
        check(rc == 0 and d and d[0][1] == 260 and not d[0][4] and s and s[0][3] == 360 and not s[0][4],
              'the docks\' sizes and folded states are remembered per tab', str(d) + str(s))

        # 3. a 1280 x 720 window: the narrow-window rule
        ud2 = os.path.join(tmp, 'ud2')
        acts = ['tab:arenas', 'arenas.new:20,6', 'wait:20', 'arenas.docklog']
        acts += shot('arenas_1280x720.png')
        acts += ['arenas.dock:tray=1', 'wait:5', 'arenas.expectdock:tray=1', 'arenas.docklog', 'tab:stages', 'stages.vanilla:5', 'stages.view:3d',
                 'wait:20', 'stages.docklog']
        acts += shot('stages_1280x720.png')
        acts += ['exit']
        rc, out = toolkit(tk, iso, tmp, acts, ud2, window='1280x720', tag='c')
        d = docks(out, 'arenas')
        ok = rc == 0 and '0 failures' in out and len(d) >= 2
        roomy = ok and (d[0][6] >= 560 and d[0][7] >= 360 or not (d[0][0] or d[0][2] or d[0][4]))
        check(roomy and not d[0][4], 'at 1280 x 720 the docks fold themselves (the tray first for the height)', out if not ok else str(d))
        check(ok and d[1][4], 'a dock opened by the user stays open at that size', str(d))

        # 4. text size 150 %
        ud3 = os.path.join(tmp, 'ud3')
        acts = ['textsize:150', 'tab:arenas', 'arenas.new:20,6', 'wait:20', 'arenas.page:arena', 'arenas.docklog']
        acts += shot('arenas_text150.png')
        acts += ['tab:stages', 'stages.new:blank', 'stages.dock:tray=1', 'stages.docklog']
        acts += shot('stages_text150.png')
        acts += ['textsize:100', 'exit']
        rc, out = toolkit(tk, iso, tmp, acts, ud3, tag='d')
        d = docks(out, 'arenas')
        check(rc == 0 and '0 failures' in out and d and d[0][6] > 0, 'text size 150 %: the layout holds', out)
    finally:
        if os.environ.get('TK_KEEP'):
            print('kept: ' + tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
