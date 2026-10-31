#!/usr/bin/env python3
"""Test of the New monsters and Effect skins tabs (README "New monsters tab", "Effect skins tab", "Making a mod").

    python tools/new_monster_test.py <folder with fk_toolkit and fk_script> <iso>

In a temporary folder (deleted afterwards):
  1. the toolkit makes two new monsters (one with a fixed id, its own stats, texts, model and picture; one with an automatic id), an
     effect skin with a picture of its own given to a retail monster and to the first new monster, and a card picture from a PNG; refused
     values are refused; the .fkp output refuses the list; the mod folder has data/new_monsters.toml, data/effect_skins.toml, the
     monsters' and the skin's files and the picture record;
  2. the toolkit reads that folder back into both tabs and writes it again: the same files;
  3. two monsters with one fixed id, or one key, are errors;
  4. fk_script check of a script that gives monster 0xC0: a warning without --new-monster, none with it.
Exits non-zero when a check fails.
"""
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

failed = 0


def check(ok, what, out=''):
    global failed
    print('%s: %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    failed += 0 if ok else 1
    if not ok and out:
        for line in out.splitlines():
            if 'fail' in line.lower() or 'error' in line.lower() or 'warning' in line.lower():
                print('    ' + line)


def png(path, w, h, f):
    raw = b''.join(b'\x00' + bytes(sum((f(x, y) for x in range(w)), ())) for y in range(h))

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    with open(path, 'wb') as o:
        o.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw)) +
                chunk(b'IEND', b''))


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


def read(path, mode='r'):
    if not os.path.exists(path):
        return '' if mode == 'r' else b''
    with open(path, mode, **({'encoding': 'utf-8'} if mode == 'r' else {})) as f:
        return f.read()


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    tk = os.path.join(bindir, 'fk_toolkit.exe' if os.name == 'nt' else 'fk_toolkit')
    fs = os.path.join(bindir, 'fk_script.exe' if os.name == 'nt' else 'fk_script')
    tmp = tempfile.mkdtemp(prefix='fk_newmonster_')
    try:
        pic, tex, model = os.path.join(tmp, 'drake.png'), os.path.join(tmp, 'glow.png'), os.path.join(tmp, 'monster004.dat')
        png(pic, 128, 128, lambda x, y: ((x * 2) & 255, 40, (y * 2) & 255, 255) if (x // 16 + y // 16) % 2 else (250, 200, 30, 255))
        png(tex, 64, 64, lambda x, y: (40, 230, 90, int(255 * max(0.0, 1 - math.hypot(x - 31.5, y - 31.5) / 32))))
        bad = os.path.join(tmp, 'bad.png')
        png(bad, 48, 32, lambda x, y: (0, 0, 0, 255))
        mod1, mod2 = os.path.join(tmp, 'mod1'), os.path.join(tmp, 'mod2')
        rc, out = toolkit(tk, iso, tmp, [
            'tab:patch', 'patch.extract:Model/MONSTER.MRG:4',
            'tab:monsters', 'monsters.new:6', 'monsters.set:key=test_fire_drake', 'monsters.set:id=0xC0', 'monsters.set:name=Fire Drake',
            'monsters.set:base_hp=4321', 'monsters.set:base_atk=3210', 'monsters.set:special1_desc=Burns one enemy.\\nTwo turns.',
            'monsters.set:trait.0.name=Drake Scale', 'monsters.setbad:fx_module=5', 'monsters.setbad:id=0x10', 'monsters.setbad:base_hp=70000',
            'monsters.setbad:name=Café', 'monsters.picture:' + pic, 'monsters.model:' + model, 'monsters.set:basic_effect=172',
            'monsters.set:effect_skin=test_green', 'monsters.new:54', 'monsters.set:key=test_guard', 'monsters.set:name=Iron Guard',
            'monsters.expecterrors:0', 'monsters.expectvalue:id=0xBB', 'monsters.addpatch',
            'tab:skins', 'skins.new:test_green', 'skins.texture:45=' + tex, 'skins.tint:90,255,140', 'skins.flag:tint_models=0',
            'skins.monster:54=172|test_green', 'skins.expecterrors:0', 'skins.addpatch',
            'tab:patch', 'patch.addrecord:Texture/PICTURE.MRG:54', 'patch.name:TestMod', 'patch.writefkp', 'expect:can only go into a mod folder',
            'patch.writemod', 'expect:wrote the mod folder'],
            {'TK_TEST_PICK_PATCH_EXTRACT': model, 'TK_TEST_PICK_PATCH_MOD_DIR': mod1, 'TK_TEST_PICK_PATCH_REPL_FILE': pic,
             'TK_TEST_PICK_PATCH_FKP_SAVE': os.path.join(tmp, 'x.fkp')})
        check(rc == 0 and '0 failures' in out, 'toolkit: two new monsters, a skin and a picture from a PNG; refused values refused; .fkp refused; mod folder written', out)
        nm = read(os.path.join(mod1, 'data', 'new_monsters.toml'))
        check('[new_monster.test_fire_drake]' in nm and 'donor = 6' in nm and 'id = 0xC0' in nm and 'base_hp = 4321' in nm and 'name = "Fire Drake"' in nm
              and 'special1_desc = "Burns one enemy.\\nTwo turns."' in nm and 'model = "monsters/test_fire_drake/model.dat"' in nm
              and 'basic_effect = 172' in nm and 'effect_skin = "test_green"' in nm and '[new_monster.test_guard]' in nm and 'fx_module' not in nm,
              'data/new_monsters.toml: both monsters with what differs from their donors', nm)
        md = read(os.path.join(mod1, 'monsters', 'test_fire_drake', 'model.dat'), 'rb')
        check(len(md) > 0x20 and struct.unpack('>I', md[:4])[0] == len(md), 'the model is the archive alone (%d bytes)' % len(md))
        pt = read(os.path.join(mod1, 'monsters', 'test_fire_drake', 'picture.tpl'), 'rb')
        check(len(pt) == 0x1240 and pt[:4] == b'\x00\x20\xaf\x30', 'the picture is a 4,672-byte TPL')
        sk = read(os.path.join(mod1, 'data', 'effect_skins.toml'))
        check('[effect_skin.test_green]' in sk and 'texture.45 = "skins/test_green/texture45.png"' in sk and 'tint = [90, 255, 140]' in sk
              and 'tint_models = false' in sk and '[monster.54]' in sk and 'basic_effect = 172' in sk, 'data/effect_skins.toml: the skin and monster 54')
        check(os.path.exists(os.path.join(mod1, 'skins', 'test_green', 'texture45.png')), 'the skin picture is in the folder')
        recs = [r for r in os.listdir(os.path.join(mod1, 'files', 'texture', 'PICTURE.MRG'))] if os.path.isdir(os.path.join(mod1, 'files', 'texture', 'PICTURE.MRG')) else []
        check(recs == ['054.tpl'], 'the card picture from the PNG is record 54 (%s)' % recs)

        rc, out = toolkit(tk, iso, tmp, ['tab:monsters', 'monsters.openmod:' + mod1, 'monsters.expectcount:2', 'monsters.select:test_fire_drake',
                                          'monsters.expectvalue:base_hp=4321', 'monsters.expectvalue:id=0xC0', 'monsters.expecterrors:0', 'monsters.addpatch',
                                          'tab:skins', 'skins.openmod:' + mod1, 'skins.expectcount:1', 'skins.expecterrors:0', 'skins.addpatch',
                                          'tab:patch', 'patch.name:TestMod', 'patch.writemod', 'expect:wrote the mod folder'], {'TK_TEST_PICK_PATCH_MOD_DIR': mod2})
        check(rc == 0 and '0 failures' in out, 'toolkit: the folder read back into both tabs and written again')
        same = all(read(os.path.join(mod1, p), 'rb') == read(os.path.join(mod2, p), 'rb') for p in [
            'data/new_monsters.toml', 'data/effect_skins.toml', 'monsters/test_fire_drake/model.dat', 'monsters/test_fire_drake/picture.tpl',
            'skins/test_green/texture45.png'])
        check(same, 'read back and written again: the same files')

        rc, out = toolkit(tk, iso, tmp, ['tab:monsters', 'monsters.new:6', 'monsters.set:id=0xC0', 'monsters.set:name=A', 'monsters.new:7',
                                          'monsters.set:id=0xC0', 'monsters.set:name=B', 'monsters.expecterrors:1', 'monsters.set:id=auto',
                                          'monsters.set:key=my_monster_1', 'monsters.expecterrors:1', 'tab:skins', 'skins.new:x', 'skins.texturebad:3=' + bad], {})
        check(rc == 0 and '0 failures' in out, 'a fixed id twice and a key twice are errors; a picture whose sides are not powers of two is refused')

        txt = os.path.join(tmp, 'y01.txt')
        fks(fs, 'dump', iso, '--script', 'y01', '-o', txt)
        lines = read(txt).split('\n')
        i = next((k for k, l in enumerate(lines) if l.strip().startswith('remove') and 'id=54' in l), -1)
        if i >= 0:
            lines[i] = '    give mode=monster id=0xC0 level=1 popup=0'
        with open(txt, 'w', encoding='utf-8') as o:
            o.write('\n'.join(lines))
        lsc = os.path.join(tmp, 'y01.lsc')
        fks(fs, 'build', txt, '-o', lsc, '--iso', iso, '--no-check')
        rc1, o1 = fks(fs, 'check', lsc, '--iso', iso)
        rc2, o2 = fks(fs, 'check', lsc, '--iso', iso, '--new-monster', '0xC0=Fire Drake')
        rc3, o3 = fks(fs, 'dump', lsc, '--iso', iso, '--new-monster', '0xC0=Fire Drake')
        check(i >= 0 and 'no roster entry' in o1 and 'no roster entry' not in o2 and '0 warning(s)' in o2 and 'Fire Drake' in o3,
              'fk_script: monster 0xC0 warned about without --new-monster; with it no warning, and the listing names it', o1 + o2)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failure(s)' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
