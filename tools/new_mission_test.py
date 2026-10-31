#!/usr/bin/env python3
"""Test of new missions (README "Scripts tab", SCRIPTS.md "New missions") and the structure checks.

    python tools/new_mission_test.py <folder with fk_toolkit and fk_script> <iso>

In a temporary folder (deleted afterwards):
  1. the toolkit writes a new mission of Yugi's story from its blank skeleton (test hooks, no window input), sets its table entry,
     a key, an own hub icon and a line, places two units on the map, adds it to the patch and writes a mod folder; the .fkp and
     the patched image refuse it; the folder has missions/y23.lsc, data/mission.toml with [mission.yugi.22] and data/text.toml;
  2. the toolkit reads that folder back and writes it again: the same files;
  3. fk_script check --text on the skeleton's text: 0 errors, 0 warnings; without --text: an error for each own message id;
  4. broken copies of it: no fade in the hub part, a hub dialogue without its portrait, a load_picture with no wait before its
     dialogue, a block without its return, a loop with nothing that waits, a message id without a line: one warning each;
  5. the 56 scripts of the disc: still one warning (S07 command 43), roundtrip 56/56.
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
    return r.returncode, r.stdout + r.stderr


def fks(exe, *args):
    r = subprocess.run([exe] + list(args), capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def warnings_of(out):
    return [l for l in out.splitlines() if ': warning: ' in l]


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    tk = os.path.join(bindir, 'fk_toolkit.exe' if os.name == 'nt' else 'fk_toolkit')
    fs = os.path.join(bindir, 'fk_script.exe' if os.name == 'nt' else 'fk_script')
    tmp = tempfile.mkdtemp(prefix='fk_newmission_')
    try:
        mod1, mod2, txt = os.path.join(tmp, 'mod1'), os.path.join(tmp, 'mod2'), os.path.join(tmp, 'y23.txt')
        rc, out = toolkit(tk, iso, tmp, [
            'tab:scripts', 'scripts.newmission:yugi', 'scripts.savetxt',
            'scripts.nmset:title=A Test Mission', 'scripts.nmset:key=TestMod-one', 'scripts.nmset:enemy.0.marshal=20',
            'scripts.nmset:enemy.0.marshal_level=30', 'scripts.nmset:enemy.0.monster.0.id=27', 'scripts.nmset:enemy.0.monster.0.level=30',
            'scripts.nmset:enemy.0.monster.1.id=5000', 'scripts.nmsetbad:enemy.0.monster.2.id=439', 'scripts.nmsetbad:enemy.0.monster.2.id=10000',
            'scripts.nmset:icon.20.x=300', 'scripts.nmset:icon.20.y=200', 'scripts.nmset:icon.20.image=5',
            'scripts.nmline:0x4004=A line of our own.', 'scripts.mapdrop:1,-300,260', 'scripts.expectplace:1,map:-300:260',
            'scripts.mapdrop:2,40,790', 'scripts.expectplace:2,base:2', 'scripts.expecterrors:0', 'scripts.expectwarnings:0',
            'scripts.addpatch', 'tab:patch', 'patch.name:TestMod', 'patch.writefkp', 'expect:no room for more missions', 'patch.writeiso',
            'expect:no room for more missions', 'patch.writemod', 'expect:wrote the mod folder'],
            {'TK_TEST_PICK_PATCH_MOD_DIR': mod1, 'TK_TEST_PICK_SCRIPTS_SAVE_TXT': txt})
        check(rc == 0 and '0 failures' in out, 'toolkit: a new mission written, checked, refused by .fkp and image, written as a mod folder')
        mt = open(os.path.join(mod1, 'data', 'mission.toml'), encoding='utf-8').read() if os.path.exists(os.path.join(mod1, 'data', 'mission.toml')) else ''
        check('[mission.yugi.22]' in mt and 'script = "missions/y23.lsc"' in mt and 'key = "TestMod-one"' in mt and 'icon.20.image = 5' in mt
              and 'enemy.0.marshal = 20' in mt and 'enemy.0.monster.1.id = 5000' in mt, 'mod folder: data/mission.toml has the entry, key, icon and army (a new monster 5000)')
        check(os.path.getsize(os.path.join(mod1, 'missions', 'y23.lsc')) == 16688 if os.path.exists(os.path.join(mod1, 'missions', 'y23.lsc')) else False,
              'mod folder: missions/y23.lsc, 16,688 bytes')
        tt = open(os.path.join(mod1, 'data', 'text.toml'), encoding='utf-8').read() if os.path.exists(os.path.join(mod1, 'data', 'text.toml')) else ''
        check('0x4004 = "A line of our own."' in tt, 'mod folder: data/text.toml has the line')
        rc, out = toolkit(tk, iso, tmp, ['tab:scripts', 'scripts.openmission:' + mod1, 'scripts.select:newmission/y23', 'scripts.expecterrors:0',
                                          'scripts.expectplace:1,map:-300:260', 'scripts.addpatch', 'tab:patch', 'patch.name:TestMod',
                                          'patch.writemod', 'expect:wrote the mod folder'], {'TK_TEST_PICK_PATCH_MOD_DIR': mod2})
        same = rc == 0 and all(filecmp.cmp(os.path.join(mod1, p), os.path.join(mod2, p), shallow=False)
                               for p in ('mod.ini', 'data/mission.toml', 'data/text.toml', 'missions/y23.lsc') if os.path.exists(os.path.join(mod2, p)))
        check(same and os.path.exists(os.path.join(mod2, 'missions', 'y23.lsc')), 'read back from the folder and written again: the same files')

        # the Map view on a new stage (the Stages tab's, then a mod folder's), the save key from the mod's name, base defaults and gold
        mod3, txt3 = os.path.join(tmp, 'Riverlands'), os.path.join(tmp, 'y23b.txt')
        rc, out = toolkit(tk, iso, tmp, [
            'tab:patch', 'patch.name:Riverlands',
            'tab:stages', 'stages.new:blank', 'stages.id:27', 'stages.base:0:900,-900', 'stages.base:1:-900,900', 'stages.base:2:-500,-400,10,3,0',
            'stages.addpatch',
            'tab:scripts', 'scripts.newmission:yugi', 'scripts.nmset:stage=27', 'scripts.mapbases', 'expect:stage 27 base 2 at x -500, z -400, type 3',
            'scripts.mapnode:2,owner,2', 'scripts.mapnode:2,value,700', 'scripts.savetxt', 'scripts.addpatch',
            'tab:patch', 'patch.writemod', 'expect:wrote the mod folder', 'wait:3', 'close', 'expectnot:lost when the disc closed'],
            {'TK_TEST_PICK_PATCH_MOD_DIR': mod3, 'TK_TEST_PICK_SCRIPTS_SAVE_TXT': txt3})
        t3 = open(txt3, encoding='utf-8').read() if os.path.exists(txt3) else ''
        mt3 = open(os.path.join(mod3, 'data', 'mission.toml'), encoding='utf-8').read() if os.path.exists(os.path.join(mod3, 'data', 'mission.toml')) else ''
        node2 = next((l for l in t3.split('\n') if l.startswith('.node 2 ')), '')
        check(rc == 0 and '0 failures' in out and 'owner=other' in node2 and 'attitude=2' in node2 and 'kind=0' in node2 and 'value=700' in node2
              and 'key = "Riverlands-y23"' in mt3,
              'Map view: the Stages tab\'s stage 27 with its bases; a base given an owner gets attitude 2 and kind 0, its gold set; the key '
              'pre-filled from the mod name; no "lost" warning at close for a script saved and written')
        rc, out = toolkit(tk, iso, tmp, ['tab:scripts', 'scripts.openmission:' + mod3, 'scripts.select:newmission/y23', 'scripts.mapbases',
                                          'expect:stage 27 base 2 at x -500, z -400, type 3'], {})
        check(rc == 0 and '0 failures' in out, 'Map view: the stage of the mod folder the mission was read from, with its bases')

        # the skeleton's text and broken copies of it
        text = os.path.join(mod1, 'data', 'text.toml')
        src = open(txt, encoding='utf-8').read().split('\n') if os.path.exists(txt) else []
        check(len(src) > 40, 'the skeleton text was saved')
        rc, out = fks(fs, 'check', txt, '--text', text)
        check(rc == 0 and not warnings_of(out), 'skeleton with --text: 0 errors, 0 warnings')
        rc, out = fks(fs, 'check', txt)
        check(rc != 0 and 'a new mission\'s own lines' in out, 'skeleton without --new-mission: its own ids are errors')

        def find(prefix, nth=0):
            want = prefix.split()
            k = [i for i, l in enumerate(src) if l.split(';')[0].split()[:len(want)] == want]
            return k[nth]

        def mutant(name, edit, want):
            lines = list(src)
            edit(lines)
            p = os.path.join(tmp, name + '.txt')
            open(p, 'w', encoding='utf-8').write('\n'.join(lines))
            rc, out = fks(fs, 'check', p, '--text', text)
            w = warnings_of(out)
            check(rc == 0 and len(w) >= 1 and all(any(x in l for l in w) for x in want), '%s: %s' % (name, ' / '.join(want)))

        def no_hub_fade(l):
            del l[find('fade_black', 0)]

        def no_portrait(l):
            del l[find('load_picture', 0)]

        def no_wait(l):  # the hub's wait and fade go: its load_picture is followed by the dialogue
            for k in sorted((find('wait', 0), find('fade_black', 0)), reverse=True):
                del l[k]

        def no_return(l):  # the win block loses its end and runs on into the loss block
            del l[find('end_mission', 0)]

        def busy_loop(l):
            k = find('marker mode=6')
            l.insert(k, 'spin:\n    if_flag flag=1 value=1 taken=return not_taken=next\n    goto target=spin')

        def stray_id(l):
            k = find('dialogue msg=0x4004')
            l[k] = l[k].replace('0x4004', '0x4050')

        mutant('nofade', no_hub_fade, ['never fades in'])
        mutant('noportrait', no_portrait, ['no load_picture id='])
        mutant('nowait', no_wait, ['right after load_picture'])
        mutant('noreturn', no_return, ['runs on into the next one'])
        mutant('busyloop', busy_loop, ['a loop without a command that waits'])
        mutant('strayid', stray_id, ['has no line in this mission'])

        # the disc's scripts
        d = os.path.join(tmp, 'dump')
        fks(fs, 'dump', iso, '--script', 'all', '-o', d)
        warns = []
        for f in sorted(os.listdir(d)):
            rc, out = fks(fs, 'check', os.path.join(d, f), '--iso', iso)
            warns += warnings_of(out)
        check(len(warns) == 1 and 'S07' in warns[0].upper(), 'the 56 scripts: one warning, S07 (%d)' % len(warns))
        rc, out = fks(fs, 'roundtrip', iso)
        check('56/56 byte-identical' in out, 'roundtrip 56/56')
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
