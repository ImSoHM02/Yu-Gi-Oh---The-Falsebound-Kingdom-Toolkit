#!/usr/bin/env python3
"""Test of the route editor (README "Scripts tab", SCRIPTS.md "Enemy routes").

    python tools/routes_test.py <folder with fk_toolkit> <iso>

In a temporary folder (deleted afterwards):
  1. a stage 27 with a wall (the Stages tab), a new mission on it with an enemy unit 1: routes made with the editor's actions (clicks,
     an insertion on a line, a drag into a base and out of it, a deleted point, a second route, weight, after and start, Undo and Redo);
     the live checks (a wall point refused, a line through the wall, a line passing a base, the base rules); a mission without a key has
     no routes until it gets one; the story's ending has none; a route on a retail mission (y04); the .fkp and the patched image refuse
     the routes; the mod folder gets data/routes.toml;
  2. the folder read back (the mission and its routes) and written again: the same routes.toml;
  3. the real mouse on the map: clicks, a click on a line, a drag into a base and out of it, the Delete key;
  4. a hand-written routes file with refused entries: each one refused with its reason, the good ones read, an entry for a mission that
     is not open kept and written back as read.
Exits non-zero when a check fails.
"""
import filecmp
import os
import shutil
import subprocess
import sys
import tempfile

failed = 0


def check(ok, what):
    global failed
    print('%s: %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    failed += 0 if ok else 1


def toolkit(exe, iso, tmp, actions, picks):
    f = os.path.join(tmp, 'actions.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.update(picks)
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2900,500'), '--window', '1400x860', '--user-dir',
                        os.path.join(tmp, 'ud'), '--test-ui-file', f], capture_output=True, text=True, env=env)
    out = r.stdout + r.stderr
    if r.returncode != 0 or '0 failures' not in out:
        print('\n'.join(l for l in out.splitlines() if 'FAIL' in l or 'error' in l.lower())[:3000])
    return r.returncode, out


def read(p):
    return open(p, encoding='utf-8').read() if os.path.exists(p) else ''


BAD_ROUTES = '''# hand-written, with mistakes
[enemy_route.y04.1]
route.0.points = [[400, -300], "base:3"]
route.0.weight = 2

[enemy_route.y30.0]
route.0.points = [[100, 100], [200, 200]]

[enemy_route.y04.9]
route.0.points = [[1, 2]]

[enemy_route.y04.2]
route.0.points = [[1500, 0]]

[enemy_route.y04.3]
route.0.points = [[0, 0]]
route.0.weight = 0

[enemy_route.y04.4]
route.0.points = [[0, 0]]
route.0.after = "wander"

[enemy_route.y04.5]
route.0.points = [[[0, 0]]]

[enemy_route.y04.6]
route.0.points = [[0, 0]]
route.0.speed = 3

[enemy_route.y04.0.route.1]
points = [
  [-100, -100],   # a comment inside the array
  "base:2",
]
start = "mission"
'''


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    tk = os.path.join(bindir, 'fk_toolkit.exe' if os.name == 'nt' else 'fk_toolkit')
    tmp = tempfile.mkdtemp(prefix='fk_routes_')
    try:
        mod1, mod2, mod3, mod4 = (os.path.join(tmp, n) for n in ('mod1', 'mod2', 'mod3', 'mod4'))
        rc, out = toolkit(tk, iso, tmp, [
            'tab:patch', 'patch.name:RouteTest',
            # stage 27: the enemy's base 0 in the north-east, the player's base 1 in the south-west, base 2 in the middle; a wall in column 35 (x -320 to -288), rows 7 to 38 (z -1216 to -192)
            'tab:stages', 'stages.new:blank', 'stages.id:27', 'stages.base:0:900,-900', 'stages.base:1:-900,900', 'stages.base:2:0,0,10,3,0',
            'stages.mode:paint', 'stages.kind:99', 'stages.rect:35,7,35,38',
            'stages.expectcell:35,26,99', 'stages.addpatch',
            'tab:scripts', 'scripts.newmission:yugi', 'scripts.nmset:stage=27', 'scripts.nmset:enemy.1.marshal=20',
            'scripts.nmset:enemy.1.marshal_level=10', 'scripts.nmset:enemy.1.monster.0.id=27', 'scripts.mapnode:2,owner,255',
            'scripts.view:map', 'scripts.mapmode:routes', 'scripts.rtexpectsection:RouteTest-y23',
            'scripts.rtunit:1',
            # clicks add points; a line through the wall is the game's warning
            'scripts.rtclick:600,-600', 'scripts.rtclick:-600,-600', 'scripts.rtexpect:crosses a wall cell', 'scripts.rtexpectcount:0,1,0',
            # a point on the wall is refused, and the routes cannot be added
            'scripts.rtpoint:-300,-700', 'scripts.rtexpect:is on a wall cell', 'scripts.rtaddpatchbad', 'scripts.rtdelpoint',
            'scripts.rtexpectnot:is on a wall cell',
            # a click on the line inserts a point there
            'scripts.rtclick:0,-600', 'scripts.rtexpectroute:0:[600, -600], [0, -600], [-600, -600]',
            # dragged into base 2 it snaps to it; the base is neutral: entered
            'scripts.rtmove:1:12,-8', 'scripts.rtexpectroute:0:[600, -600], "base:2", [-600, -600]', 'scripts.rtexpectmark:0,1,enter',
            'scripts.rtmove:1:40,-500', 'scripts.rtexpectroute:0:[600, -600], [40, -500], [-600, -600]',
            'scripts.rtsnap:0', 'scripts.rtmove:1:5,5', 'scripts.rtexpectroute:0:[600, -600], [5, 5], [-600, -600]', 'scripts.rtsnap:1',
            'scripts.rtundo', 'scripts.rtexpectroute:0:[600, -600], [40, -500], [-600, -600]', 'scripts.rtredo',
            'scripts.rtexpectroute:0:[600, -600], [5, 5], [-600, -600]', 'scripts.rtundo',
            # a second route through the own base 0: the last point garrisons, a loop walks through; a line passing base 2 takes the team in
            'scripts.rtaddroute', 'scripts.rtpoint:500,0', 'scripts.rtpoint:-500,0', 'scripts.rtexpect:passes 0 from base 2',
            'scripts.rtexpectmark:1,1,taken', 'scripts.rtdelpoint', 'scripts.rtexpectnot:passes 0 from base 2',
            'scripts.rtpoint:base:0', 'scripts.rtexpectmark:1,1,garrison', 'scripts.rtset:after=loop', 'scripts.rtexpectmark:1,1,pass',
            'scripts.rtset:weight=3', 'scripts.rtset:start=mission', 'scripts.rtset:weight=1001', 'scripts.rtexpect:weight 1001',
            'scripts.rtset:weight=3', 'scripts.rtexpectroutes:2', 'scripts.rtdelroute', 'scripts.rtexpectroutes:1', 'scripts.rtundo',
            'scripts.rtexpectroutes:2',
            # a new mission without a key has no routes until it gets one
            'scripts.nmset:key=', 'scripts.rtexpectsection:none', 'scripts.rtaddpatchbad', 'scripts.rtsetkey', 'scripts.rtexpectsection:RouteTest-y23',
            'scripts.addpatch',
            # the story's ending is not a mission; a retail mission is named by its script
            'scripts.select:y23', 'scripts.rtexpectsection:none', 'scripts.select:y04', 'scripts.view:map', 'scripts.rtexpectsection:y04',
            'scripts.rtunit:1', 'scripts.rtpoint:400,-300', 'scripts.rtpoint:-300,-300', 'scripts.rtpoint:base:3', 'scripts.rtset:start=mission',
            'scripts.rtexpectcount:0,0,0', 'scripts.rtaddpatch', 'expect:added to the patch',
            'tab:patch', 'patch.writemod', 'expect:wrote the mod folder'], {'TK_TEST_PICK_PATCH_MOD_DIR': mod1})
        check(rc == 0 and '0 failures' in out, 'toolkit: routes made and checked live, written as a mod folder')
        rt = read(os.path.join(mod1, 'data', 'routes.toml'))
        check('[enemy_route.y04.1]\nroute.0.points = [[400, -300], [-300, -300], "base:3"]\nroute.0.weight = 1\nroute.0.start = "mission"\n' in rt,
              'routes.toml: the retail mission y04 by its name, its route as written')
        check('[enemy_route.RouteTest-y23.1]\nroute.0.points = [[600, -600], [40, -500], [-600, -600]]\nroute.0.weight = 1\n'
              'route.1.points = [[500, 0], "base:0"]\nroute.1.weight = 3\nroute.1.after = "loop"\nroute.1.start = "mission"\n' in rt,
              'routes.toml: the new mission by its key, two routes with weight, after and start')
        check(rt.find('[enemy_route.y04') < rt.find('[enemy_route.RouteTest'), 'routes.toml: retail missions first, then keys')

        # 2. read back and written again
        rc, out = toolkit(tk, iso, tmp, ['tab:patch', 'patch.name:RouteTest', 'tab:scripts', 'scripts.openmission:' + mod1, 'expect:2 enemy route entries read',
                                          'scripts.select:newmission/y23', 'scripts.view:map', 'scripts.mapmode:routes', 'scripts.rtunit:1',
                                          'scripts.rtexpectroute:1:[500, 0], "base:0"', 'scripts.rtaddpatch', 'tab:patch', 'patch.writemod',
                                          'expect:wrote the mod folder'], {'TK_TEST_PICK_PATCH_MOD_DIR': mod2})
        check(rc == 0 and os.path.exists(os.path.join(mod2, 'data', 'routes.toml')) and
              filecmp.cmp(os.path.join(mod1, 'data', 'routes.toml'), os.path.join(mod2, 'data', 'routes.toml'), shallow=False),
              'read back from the folder (the new mission matched by its key) and written again: the same routes.toml')

        # 3. the real mouse on the map (events through the window's input queue): clicks, a click on a line, a drag into a base and out
        # of it, the Delete key; positions come back through the screen, so they are checked within a few units
        rc, out = toolkit(tk, iso, tmp, [
            'tab:scripts', 'scripts.select:y04', 'scripts.view:map', 'scripts.mapmode:routes', 'wait:3', 'scripts.rtunit:2',
            'scripts.mapzoom:0.6,-450,350', 'wait:3',
            'scripts.rtmapclick:-200,200', 'scripts.rtmapclick:-600,400', 'scripts.rtexpectpoint:0:0:-200,200,3',
            'scripts.rtexpectpoint:0:1:-600,400,3',
            'scripts.rtmapclick:-400,300', 'scripts.rtexpectpoint:0:1:-400,300,3', 'scripts.rtexpectpoints:0:3',
            'scripts.rtmapdrag:-600,400,-660,505', 'scripts.rtexpectpoint:0:2:base:5',
            'scripts.rtmapdrag:-672,512,-500,600', 'scripts.rtexpectpoint:0:2:-500,600,4',
            'scripts.key:delete', 'scripts.rtexpectpoints:0:2', 'scripts.rtexpectpoint:0:1:-400,300,3'], {})
        check(rc == 0 and '0 failures' in out, 'the real mouse: clicks add, a click on a line inserts, a drop in a base snaps, a drag out of it, '
                                               'the Delete key')

        # 4. a hand-written file with mistakes
        os.makedirs(os.path.join(mod3, 'data'))
        with open(os.path.join(mod3, 'data', 'routes.toml'), 'w', encoding='utf-8') as o:
            o.write(BAD_ROUTES)
        rc, out = toolkit(tk, iso, tmp, ['tab:scripts', 'scripts.openmission:' + mod3, 'expect:no mission y30 is open here',
                                          'scripts.select:y04', 'scripts.view:map', 'scripts.mapmode:routes', 'scripts.rtunit:1',
                                          'scripts.rtexpectroute:0:[400, -300], "base:3"', 'scripts.rtunit:0',
                                          'scripts.rtexpectroute:0:[-100, -100], "base:2"', 'scripts.rtaddpatch', 'tab:patch',
                                          'patch.writefkp', 'expect:the game on a disc has no enemy routes', 'patch.writeiso',
                                          'expect:the game on a disc has no enemy routes', 'patch.writemod', 'expect:wrote the mod folder'],
                         {'TK_TEST_PICK_PATCH_MOD_DIR': mod4, 'TK_TEST_PICK_PATCH_FKP_SAVE': os.path.join(tmp, 'x.fkp'),
                          'TK_TEST_PICK_PATCH_OUT_ISO': os.path.join(tmp, 'x.iso')})
        check(rc == 0 and '0 failures' in out, 'a hand-written file: the good entries read (a route section with a multi-line array and comments); '
                                               'the .fkp and the patched image refuse the routes')
        check(not os.path.exists(os.path.join(tmp, 'x.fkp')) and not os.path.exists(os.path.join(tmp, 'x.iso')), 'no .fkp and no image written')
        for what, text in (('a unit outside 0-7', 'unit 9 is not an enemy unit'), ('a point past the border', 'outside -1408 to 1408'),
                           ('a weight of 0', 'a weight is an integer from 1 to 1000'), ('a bad after word', 'it is "ai", "stay" or "loop"'),
                           ('arrays nested twice', 'arrays nested more than one level'), ('an unknown member', 'route.0.speed is not a member')):
            check(text in out, 'refused: ' + what)
        rt4 = read(os.path.join(mod4, 'data', 'routes.toml'))
        check('[enemy_route.y30.0]\nroute.0.points = [[100, 100], [200, 200]]' in rt4 and '[enemy_route.y04.0]' in rt4 and 'y04.9' not in rt4,
              'written back: the entry for a mission not open as read, the refused ones left out')
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failure(s)' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
