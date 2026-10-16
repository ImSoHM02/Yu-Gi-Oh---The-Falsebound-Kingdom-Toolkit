#!/usr/bin/env python3
"""Test of fk_script's script-mode checks (SCRIPTS.md, "How a script runs": markers, the main loop's skip).

    python tools/script_mode_test.py <fk_script.exe> <iso>

Works on y01 of the user's disc, in a temporary folder (the dumps are game content and are deleted afterwards):
  1. a new block with no marker, called from the set-up part in the middle of the file: 0 errors, 0 warnings;
  2. the same block headed by `marker mode=40`: the warning about the marker (the mode becomes 40 in the set-up part) and the one about
     the main loop's skip that then runs on into the next block;
  3. a goto to its own slot (the map scene runs commands until one waits, so the game freezes): an error, nothing written;
  4. the 56 original scripts still give exactly one warning (S07 command 43), and `roundtrip` stays 56/56.
Exits non-zero when a check fails.
"""
import glob
import os
import shutil
import subprocess
import sys
import tempfile

CALL = '    if_monster_owned   monster=0x00 taken=next not_taken=MOD_BLOCK\n'
BLOCK = ('MOD_BLOCK:\n%s'
         '    dialogue           msg=0x0B21 slot=0 kind=marshal face=55\n'
         '    dialogue           msg=keep slot=clear kind=marshal face=255\n'
         '    give               mode=monster id=0 level=5 popup=1\n'
         '    return\n')


def run(exe, *args):
    r = subprocess.run([exe] + list(args), capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def variant(src, marker):
    out = []
    for line in src.splitlines(keepends=True):
        if '; 0079' in line and line.strip().startswith('dialogue'):
            out.append(CALL)
        if line.startswith('L0114:'):
            out.append(BLOCK % marker)
        out.append(line)
    return ''.join(out)


def main():
    exe, iso = sys.argv[1], sys.argv[2]
    tmp = tempfile.mkdtemp(prefix='fks_mode_')
    failed = 0

    def check(ok, what):
        nonlocal failed
        print('%s: %s' % ('PASS' if ok else 'FAIL', what))
        failed += 0 if ok else 1

    try:
        y01 = os.path.join(tmp, 'y01.txt')
        rc, out = run(exe, 'dump', iso, '--script', 'y01', '--no-raw', '-o', y01)
        check(rc == 0, 'dump y01')
        src = open(y01, encoding='utf-8').read()
        for name, marker, want in (('plain', '', ()), ('mode40', '    marker             mode=40\n', ('marker mode=40 is reached', 'this skip is reached in script mode 5'))):
            p = os.path.join(tmp, name + '.txt')
            open(p, 'w', encoding='utf-8', newline='\n').write(variant(src, marker))
            rc, out = run(exe, 'build', p, '-o', os.path.join(tmp, name + '.lsc'))
            warnings = [l for l in out.splitlines() if 'warning:' in l]
            check(rc == 0, '%s: builds' % name)
            if want:
                for w in want:
                    check(any(w in l for l in warnings), '%s: warns "%s"' % (name, w))
            else:
                check(not warnings, '%s: no warnings (%s)' % (name, '; '.join(warnings) or 'none'))
        lines = src.splitlines(keepends=True)
        k = next(i for i, l in enumerate(lines) if l.strip().startswith('goto'))
        lines[k] = 'SELF:\n    goto               target=SELF\n'
        p = os.path.join(tmp, 'selfgoto.txt')
        open(p, 'w', encoding='utf-8', newline='\n').write(''.join(lines))
        rc, out = run(exe, 'build', p, '-o', os.path.join(tmp, 'selfgoto.lsc'))
        check(rc != 0 and 'points at its own slot' in out and not os.path.exists(os.path.join(tmp, 'selfgoto.lsc')),
              'selfgoto: refused as an error')
        rc, out = run(exe, 'dump', iso, '--script', 'all', '-o', os.path.join(tmp, 'all'))
        total = set()
        for f in sorted(glob.glob(os.path.join(tmp, 'all', '*.txt'))):
            rc, out = run(exe, 'check', f)
            for l in out.splitlines():
                if 'warning:' in l or 'error:' in l:
                    total.add((os.path.basename(f), l.split(': ', 2)[-1]))
        check(len(total) == 1 and next(iter(total))[0].upper() == 'S07.TXT', 'originals: one warning, S07 (%d)' % len(total))
        rc, out = run(exe, 'roundtrip', iso)
        check(rc == 0 and '56/56 byte-identical' in out, 'roundtrip 56/56')
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('%d failed' % failed)
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
