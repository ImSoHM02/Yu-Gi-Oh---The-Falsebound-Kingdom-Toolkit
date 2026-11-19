#!/usr/bin/env python3
"""Test of the areas (README "The window"; tk_areas.h): which tabs and Text & Data groups each area shows, the switcher, the start screen's
question and --area.

    python tools/areas_test.py <folder with fk_toolkit> <iso> [<folder for pictures>] [--case <name>[,<name>...]]

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it), one toolkit run per case:
  defaults_to_all        a test run without --area starts in All tools with every tab
  cli_area_maps          --area maps starts in Battles & maps
  bad_area_falls_back    --area nope: All tools and one log line
  tabs_per_area          each area shows its tabs, in order, Patch last
  switch_keeps_edits     an edited script line and a Text & Data value survive two area switches; no "edits were not kept" warning
  disc_opened_in_area    a disc opened in Explore the game shows only Model Viewer, Scene and Patch
  patch_across_areas     an entry added in Monsters stays pending in Explore the game; Update rebuilds it from the hidden tab
  cards_pick_before_disc a start-screen card picked before the disc opens applies when it opens, and is saved
  data_cats_per_area     Text & Data's groups follow the area
  link_switches_area     Text & Data's Open model in Monsters switches to Explore the game, with a status note
With a picture folder, the toolkit's own captures of the start screen (dark and light, 100 % and 150 %) go there. Exits non-zero when a
check fails.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

failed = 0
ALL_TABS = 'viewer,scene,import,scripts,events,arenas,stages,monsters,skins,data,patch'
AREA_TABS = {
    'monsters': 'import,monsters,skins,data,patch',
    'maps': 'arenas,stages,data,patch',
    'story': 'scripts,events,data,patch',
    'explore': 'viewer,scene,patch',
    'all': ALL_TABS,
}
AREA_CATS = {
    'monsters': 'Monsters and marshals',
    'maps': 'Arenas|Stages',
    'story': 'Text|Missions',
    'explore': '',
    'all': 'Text|Monsters and marshals|Arenas|Stages|Missions',
}


def check(ok, what, out=''):
    global failed
    print('%s: %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    failed += 0 if ok else 1
    if not ok and out:
        lines = out.splitlines()
        bad = [l for l in lines if 'FAIL' in l or 'error' in l.lower()]
        for line in (bad if bad else lines[-25:]):
            print('    ' + line)


def toolkit(exe, tmp, actions, ud, tag, args=(), offscreen=False):
    f = os.path.join(tmp, tag + '.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_SHOWN', '0')
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_RAISED', '0')
    env['PORT_WINDOW_MINIMIZED'] = 'offscreen' if offscreen else env.get('PORT_WINDOW_MINIMIZED', '1')
    env.setdefault('PORT_CACHE_DIR', os.path.join(tmp, 'cache'))
    cmd = [exe, '--window-pos', os.environ.get('TK_WINDOW_POS', '2080,100'), '--window', '1280x800', '--no-reopen', '--user-dir', ud,
           '--test-ui-file', f] + list(args)
    r = subprocess.run(cmd, capture_output=True, text=True, env=env)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, tag + '_out.txt'), 'w', encoding='utf-8') as o:
        o.write(out)
    return r.returncode, out


def ok_run(rc, out):
    return rc == 0 and '0 failures' in out


def main():
    argv = sys.argv[1:]
    cases = None
    if '--case' in argv:
        i = argv.index('--case')
        cases = set(argv[i + 1].split(','))
        del argv[i:i + 2]
    bindir, iso = argv[0], argv[1]
    shots = argv[2] if len(argv) > 2 else None
    exe = os.path.join(bindir, 'fk_toolkit' + ('.exe' if os.name == 'nt' else ''))
    tmp = tempfile.mkdtemp(prefix='fk_areas_')
    isop = iso.replace('\\', '/')

    def want(name):
        return cases is None or name in cases

    def run(name, actions, args=(), offscreen=False):
        ud = os.path.join(tmp, 'ud_' + name)
        rc, out = toolkit(exe, tmp, actions, ud, name, args, offscreen)
        return rc, out, ud

    try:
        if want('defaults_to_all'):
            rc, out, _ = run('defaults_to_all', ['expectarea:all', 'expecttabs:' + ALL_TABS], ['--disc', iso])
            check(ok_run(rc, out), 'defaults_to_all: a test run starts in All tools with every tab', out)

        if want('cli_area_maps'):
            rc, out, _ = run('cli_area_maps', ['expectarea:maps', 'expecttabs:' + AREA_TABS['maps']], ['--disc', iso, '--area', 'maps'])
            check(ok_run(rc, out), 'cli_area_maps: --area maps starts in Battles & maps', out)

        if want('bad_area_falls_back'):
            rc, out, _ = run('bad_area_falls_back', ['expectarea:all', 'expect:area: unknown "nope"', 'expecttabs:' + ALL_TABS],
                             ['--disc', iso, '--area', 'nope'])
            check(ok_run(rc, out), 'bad_area_falls_back: --area nope is All tools, with one log line', out)

        if want('tabs_per_area'):
            acts = []
            for a in ('monsters', 'maps', 'story', 'explore', 'all', 'story'):
                acts += ['area:' + a, 'expectarea:' + a, 'expecttabs:' + AREA_TABS[a]]
            rc, out, _ = run('tabs_per_area', acts, ['--disc', iso])
            check(ok_run(rc, out), 'tabs_per_area: each area shows its tabs, Patch last', out)

        if want('switch_keeps_edits'):
            line = '    give mode=monster id="Silver Fang" level=7 popup=1'
            acts = ['area:story', 'tab:scripts', 'scripts.select:y01', 'scripts.insert:146:' + line, 'scripts.expectmodified:1',
                    'tab:data', 'data.set:monster.0:base_atk=3500', 'tab:scripts',
                    'area:maps', 'expecttabs:' + AREA_TABS['maps'], 'area:story', 'expecttabs:' + AREA_TABS['story'],
                    'scripts.expecttext:level=7 popup=1', 'scripts.expectmodified:1',
                    'data.expectvalue:monster.0:base_atk=3500', 'expectnot:not kept']
            rc, out, _ = run('switch_keeps_edits', acts, ['--disc', iso])
            check(ok_run(rc, out), 'switch_keeps_edits: the script edit survives two switches, no lost-edits warning', out)

        if want('disc_opened_in_area'):
            acts = ['expectarea:explore', 'open:' + isop, 'expecttabs:' + AREA_TABS['explore']]
            rc, out, _ = run('disc_opened_in_area', acts, ['--area', 'explore'])
            check(ok_run(rc, out), 'disc_opened_in_area: the disc opens into Explore the game', out)

        if want('patch_across_areas'):
            acts = ['area:monsters', 'tab:monsters', 'monsters.new:6', 'monsters.set:key=area_test', 'monsters.set:name=Area Test',
                    'monsters.addpatch', 'expectpatchsummary:1 pending', 'area:explore', 'expecttabs:' + AREA_TABS['explore'],
                    'expectpatchsummary:1 pending', 'patch.expectpending:1', 'monsters.set:name=Area Test Two', 'wait:3', 'patch.expectstale:1',
                    'patch.updateall', 'patch.expectstale:0', 'patch.expectpending:1', 'expectarea:explore']
            rc, out, _ = run('patch_across_areas', acts, ['--disc', iso])
            check(ok_run(rc, out), 'patch_across_areas: the entry stays in every area; Update rebuilds it from the hidden tab', out)

        if want('cards_pick_before_disc'):
            acts = ['startcard:story', 'expectarea:story', 'open:' + isop, 'expecttabs:' + AREA_TABS['story'], 'expectarea:story']
            rc, out, ud = run('cards_pick_before_disc', acts)
            ini = ''
            p = os.path.join(ud, 'fk_toolkit.ini')
            if os.path.exists(p):
                with open(p, encoding='utf-8', errors='replace') as f:
                    ini = f.read()
            check(ok_run(rc, out) and re.search(r'^ui_area\s*=\s*story\s*$', ini, re.M) is not None,
                  'cards_pick_before_disc: a card picked before the disc applies when it opens, and is saved', out + '\n' + ini)

        if want('data_cats_per_area'):
            acts = ['tab:data']
            for a in ('monsters', 'maps', 'story', 'all'):
                acts += ['area:' + a, 'expectcats:' + AREA_CATS[a]]
            rc, out, _ = run('data_cats_per_area', acts, ['--disc', iso])
            check(ok_run(rc, out), 'data_cats_per_area: Text & Data shows the area\'s groups', out)

        if want('link_switches_area'):
            acts = ['area:monsters', 'tab:data', 'data.view:monster', 'data.openmodel:6', 'expectarea:explore',
                    'expecttabs:' + AREA_TABS['explore'], 'expectnotice:Switched to Explore the game']
            rc, out, _ = run('link_switches_area', acts, ['--disc', iso])
            check(ok_run(rc, out), 'link_switches_area: Open model switches to Explore the game, with a note', out)

        if want('start_shots') and shots:
            os.makedirs(shots, exist_ok=True)
            acts = []
            for theme in ('dark', 'light'):
                for size in (100, 150):
                    acts += ['theme:' + theme, 'textsize:%d' % size, 'startcards:1', 'wait:6',
                             'shot:' + os.path.join(shots, 'start_%s_%d.png' % (theme, size)).replace('\\', '/')]
            acts += ['textsize:100', 'theme:dark']
            rc, out, _ = run('start_shots', acts, offscreen=True)
            check(ok_run(rc, out), 'start_shots: the start screen with the cards, dark and light, 100 and 150 %', out)
    finally:
        if os.environ.get('TK_KEEP') == '1':
            print('kept ' + tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
