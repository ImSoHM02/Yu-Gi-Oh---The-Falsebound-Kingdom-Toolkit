#!/usr/bin/env python3
"""Test of the mod-folder output (fk_isotool mod, the Patch tab's "Mod folder..."; README "Patch tab", IMPORT.md).

    python tools/mod_folder_test.py <folder with fk_isotool, fk_script, fk_data, fk_event> <iso>

Works on the user's disc in a temporary folder (deleted afterwards: the files are game content). Each pending kind maps to its place:
  1. a script (whole file) and an archive record go to files/<disc path> and files/<archive>/<index>.<ext>, byte for byte;
  2. main.dol with a table value and a message: data/toolkit_edits.toml, which applied back to the disc's main.dol gives the same edits;
  3. main.dol with a cut-scene change: data/events.bin in the 104-byte offset table + commands layout, equal to `fk_event block`;
  4. a cut-scene block with a new script (the code patch "More cut-scene numbers"): data/events.bin is the FKEV area;
  5. refused, nothing written: a main.dol byte outside the tables, text and cut-scenes; a code module; a mission script of the wrong
     size; a cut-scene jump that goes backwards;
  6. a second write into the same folder keeps mod.ini and warns about a data file this write does not produce.
Exits non-zero when a check fails.
"""
import os
import shutil
import subprocess
import sys
import tempfile

DOL = '&&systemdata/main.dol'


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    tool = lambda n: os.path.join(bindir, n + ('.exe' if os.name == 'nt' else ''))
    tmp = tempfile.mkdtemp(prefix='fk_mod_')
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

    def read(p):
        with open(p, 'rb') as f:
            return f.read()

    def mod(dirname, *entries):
        args = ['mod', '--disc', iso, '--mod-dir', path(dirname), '--name', 'test']
        for e in entries:
            args += ['--record' if ':' in e.split('=')[0] and not e.startswith('&&') else '--file', e]
        return run('fk_isotool', *args)

    try:
        # 1. files and records
        rc, out = run('fk_script', 'dump', iso, '--script', 'y01', '-o', path('y01.txt'))
        src = open(path('y01.txt'), encoding='utf-8').read()
        src = src.replace('dialogue           msg=0x0A47 slot=2', 'dialogue           msg=0x0B20 slot=2', 1)
        open(path('y01e.txt'), 'w', encoding='utf-8', newline='\n').write(src)
        rc, out = run('fk_script', 'build', path('y01e.txt'), '-o', path('y01.lsc'))
        check(rc == 0, 'y01 builds', out)
        rec = bytes(range(256)) * 18 + bytes(0x1240 - 256 * 18)
        open(path('pic.tpl'), 'wb').write(rec)
        rc, out = mod('m1', 'y01.lsc=' + path('y01.lsc'), 'Texture/PICTURE.MRG:5=' + path('pic.tpl'))
        check(rc == 0, 'files and records: written', out)
        check(read(path('m1', 'files', 'y01.lsc')) == read(path('y01.lsc')), 'files/y01.lsc is the built script')
        check(read(path('m1', 'files', 'Texture', 'PICTURE.MRG', '005.tpl')) == rec, 'files/Texture/PICTURE.MRG/005.tpl is the record')
        check(os.path.exists(path('m1', 'mod.ini')) and 'name = test' in open(path('m1', 'mod.ini')).read(), 'mod.ini with the name')
        check(not os.path.exists(path('m1', 'data')), 'no data/ without a main.dol entry')

        # 2. tables and text
        open(path('edits.toml'), 'w', newline='\n').write('[start_unit.0.0]\nmonster.0.id = 0\n\n[skill.1]\nprice = 450\n\n[text]\n'
                                                          '2848 = "Mod folder test.\\nSecond line [x]."\n')
        rc, out = run('fk_data', 'apply', iso, path('edits.toml'), '--out-dol', path('data.dol'))
        check(rc == 0, 'table and text edits applied', out)
        rc, out = mod('m2', 'y01.lsc=' + path('y01.lsc'), DOL + '=' + path('data.dol'))
        check(rc == 0 and 'data/toolkit_edits.toml' in out and '2 table value(s), 1 message(s)' in out, 'main.dol: tables and text go to data/', out)
        toml = open(path('m2', 'data', 'toolkit_edits.toml'), encoding='utf-8').read()
        check('[start_unit.0.0]' in toml and 'monster.0.id = 0' in toml and 'price = 450' in toml and '2848 = [' in toml,
              'toolkit_edits.toml names the members and gives the message as glyph codes', toml)
        check(not os.path.exists(path('m2', 'data', 'events.bin')), 'no events.bin without a cut-scene change')
        check(not os.path.exists(path('m2', 'files', 'main.dol')) and not os.path.exists(path('m2', 'files', '&&systemdata')),
              'main.dol itself is not in files/')
        rc, out = run('fk_data', 'apply', iso, path('m2', 'data', 'toolkit_edits.toml'), '--out-dol', path('back.dol'))
        rc2, d1 = run('fk_data', 'diff', iso, path('data.dol'))
        rc3, d2 = run('fk_data', 'diff', iso, path('back.dol'))
        strip = lambda t: [l.split('#')[0].strip() for l in t.splitlines() if l.strip() and not l.startswith('#') and not l.startswith('wrote')]
        check(rc == 0 and strip(d1) == strip(d2) and strip(d1), 'the data file applied to the disc gives the same edits', d1 + '\n---\n' + d2)

        # 3. a cut-scene change in the retail room
        rc, out = run('fk_event', 'dump', iso, '-o', path('ev.txt'))
        ev = open(path('ev.txt'), encoding='utf-8').read()
        ev1 = ev.replace('    sound          id=0x9014', '    sound          id=0x9015', 1)
        open(path('ev1.txt'), 'w', encoding='utf-8', newline='\n').write(ev1)
        rc, out = run('fk_event', 'build', path('ev1.txt'), '-o', path('ev1.dol'), '--iso', iso)
        check(rc == 0, 'cut-scene edit builds', out)
        rc, out = run('fk_event', 'block', path('ev1.dol'), '-o', path('ev1.bin'))
        rc, out = mod('m3', DOL + '=' + path('ev1.dol'))
        check(rc == 0 and 'data/events.bin' in out, 'main.dol: a cut-scene change goes to data/events.bin', out)
        eb = read(path('m3', 'data', 'events.bin')) if os.path.exists(path('m3', 'data', 'events.bin')) else b''
        check(len(eb) == 104 + 0x60D0 and eb[:4] != b'FKEV' and eb == read(path('ev1.bin')), 'events.bin: offset table + commands, as fk_event block')
        check(not os.path.exists(path('m3', 'data', 'toolkit_edits.toml')), 'no toolkit_edits.toml without table or text edits')

        # 4. a new cut-scene number (the code patch)
        ev2 = ev.rstrip('\n') + '\n\n.script 51 group=7777 number=1\n    end\n'
        open(path('ev2.txt'), 'w', encoding='utf-8', newline='\n').write(ev2)
        rc, out = run('fk_event', 'build', path('ev2.txt'), '-o', path('ev2.dol'), '--iso', iso, '--extend')
        check(rc == 0, 'a new cut-scene builds with --extend', out)
        rc, out = mod('m4', DOL + '=' + path('ev2.dol'))
        eb = read(path('m4', 'data', 'events.bin')) if os.path.exists(path('m4', 'data', 'events.bin')) else b''
        check(rc == 0 and eb[:4] == b'FKEV' and eb[6:8] == b'\x00\x34', 'events.bin is the FKEV area with 52 scripts', out)
        check(not os.path.exists(path('m4', 'data', 'toolkit_edits.toml')), 'the text repacked by the code patch is not an edit')

        # 5. refused
        dol = bytearray(read(path('data.dol')))
        dol[0x100 + 0x40] ^= 0xFF  # inside the first text section (code)
        open(path('code.dol'), 'wb').write(dol)
        rc, out = mod('r1', 'y01.lsc=' + path('y01.lsc'), DOL + '=' + path('code.dol'))
        check(rc != 0 and 'outside the game\'s tables' in out and not os.path.exists(path('r1')), 'a code byte: refused, nothing written', out)
        rc, out = run('fk_isotool', 'mod', '--disc', iso, '--mod-dir', path('r2'), '--file', 'effect/Z_MODULE.MRG=' + path('pic.tpl'))
        check(rc != 0 and 'program code' in out and not os.path.exists(path('r2')), 'an effect module: refused', out)
        open(path('short.lsc'), 'wb').write(read(path('y01.lsc'))[:0x4000])
        rc, out = mod('r3', 'y01.lsc=' + path('short.lsc'))
        check(rc != 0 and 'exactly 16688 bytes' in out and not os.path.exists(path('r3')), 'a mission script of the wrong size: refused', out)
        lines = ev.splitlines()
        k = next(i for i in range(len(lines)) if lines[i].startswith('.script 1 ')) - 1
        while not lines[k].strip().startswith('end'):
            k -= 1
        lines[k] = '    jump           target=L0037'
        open(path('ev3.txt'), 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
        rc, out = run('fk_event', 'build', path('ev3.txt'), '-o', path('ev3.dol'), '--iso', iso)
        check(rc == 0, 'a backward cut-scene jump builds for the console', out)
        rc, out = mod('r4', DOL + '=' + path('ev3.dol'))
        check(rc != 0 and 'may only go forward' in out and not os.path.exists(path('r4')), 'a backward cut-scene jump: refused', out)

        # 6. writing again
        open(path('m3', 'mod.ini'), 'w').write('name = kept\n')
        rc, out = mod('m3', 'y01.lsc=' + path('y01.lsc'))
        check(rc == 0 and 'data/events.bin is from an earlier write' in out and open(path('m3', 'mod.ini')).read() == 'name = kept\n',
              'a second write keeps mod.ini and names the old events.bin', out)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
