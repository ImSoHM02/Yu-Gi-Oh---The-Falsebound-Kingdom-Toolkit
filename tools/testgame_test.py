#!/usr/bin/env python3
"""Test of "Test in game…" in the Stages and New arenas tabs (README "Test in game").

    python tools/testgame_test.py <folder with fk_toolkit and tk_argrec> <iso> [--game <game program> --shots <folder>]

Without --game, against the stand-in program tk_argrec (it appends its arguments, working folder and window variables to a file):
  1. refusals: a stage without a Try it with mission, an arena with an error in Checks (no program asked for, nothing started);
  2. the first test asks for the program (the dialog answered with tk_argrec) and starts it on stage 27 through y01: the arguments
     (--disc, --mods-dir <user dir>/test/mods, --start-mission y01,map=1, --card-dir <user dir>/test/card, the test hook's extra ones),
     the mod folder in the test folder (data/stage27.toml with [mission.0.0] stage = 27), a leftover folder there removed;
  3. an arena 20 at night: --start-battle 20,time=night, the remembered program (no second dialog);
  4. a program that is missing (the settings file changed): refused, nothing started; "Test with my own saves" on: no --card-dir.
With --game, the real game program instead (one run per place, each waiting for the game to end by itself), with the window position,
a scratch settings file, cache and no sound from the environment and TK_TEST_GAME_ARGS; the game's own screenshots go to --shots.
Exits non-zero when a check fails.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

failed = 0


def check(ok, what, out=''):
    global failed
    print('%s: %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    failed += 0 if ok else 1
    if not ok and out:
        lines = out.splitlines()
        bad = [l for l in lines if 'FAIL' in l or 'error' in l.lower() or 'Test in game' in l]
        for line in (bad if bad else lines[-25:]):
            print('    ' + line)


def toolkit(exe, iso, ud, tmp, actions, env_add):
    f = os.path.join(tmp, 'actions.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.update(env_add)
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_SHOWN', '0')
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_RAISED', '0')
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2500,300'), '--window', '1400x900', '--user-dir',
                        ud, '--test-ui-file', f], capture_output=True, text=True, env=env)
    return r.returncode, r.stdout + r.stderr


def read(path):
    if not os.path.exists(path):
        return ''
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read()


def runs(rec):
    """The stand-in's runs: a list of (args, cwd, env dict)."""
    out = []
    for block in read(rec).split('run\n')[1:]:
        args, cwd, env = [], '', {}
        for line in block.splitlines():
            if line.startswith('arg '):
                args.append(line[4:])
            elif line.startswith('cwd '):
                cwd = line[4:]
            elif line.startswith('env '):
                k, _, v = line[4:].partition('=')
                env[k] = v
        out.append((args, cwd, env))
    return out


def wait_for(cond, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if cond():
            return True
        time.sleep(0.25)
    return cond()


def opt(args, name):
    return args[args.index(name) + 1] if name in args and args.index(name) + 1 < len(args) else None


def set_setting(ud, key, value):
    p = os.path.join(ud, 'fk_toolkit.ini')
    lines = [l for l in read(p).splitlines() if not l.startswith(key + '=')]
    lines.append('%s=%s' % (key, value))
    with open(p, 'w', encoding='utf-8') as o:
        o.write('\n'.join(lines) + '\n')


STAGE = ['tab:stages', 'stages.new:sample', 'stages.id:27', 'stages.name:TestStage', 'stages.expecterrors:0']
ARENA = ['tab:arenas', 'arenas.new:20,1', 'arenas.set:env.2.fog_color=[200, 40, 40, 255]', 'arenas.expecterrors:0']


def stand_in(bindir, iso, tmp):
    ext = '.exe' if os.name == 'nt' else ''
    tk, rec_exe = os.path.join(bindir, 'fk_toolkit' + ext), os.path.join(bindir, 'tk_argrec' + ext)
    ud = os.path.join(tmp, 'ud')
    rec = os.path.join(tmp, 'args.txt')
    mods = os.path.join(ud, 'test', 'mods')
    os.makedirs(os.path.join(mods, 'Leftover'))
    env = {'TK_ARGREC_OUT': rec, 'TK_TEST_GAME_ARGS': '--windowed|--mute', 'PORT_WINDOW_POS': '2500,300',
           'TK_TEST_PICK_TEST_GAME_PROGRAM': rec_exe}
    rc, out = toolkit(tk, iso, ud, tmp, STAGE + [
        'patch.name:TkTest',
        'stages.mission:none', 'mark', 'stages.testgame', 'expect:stage 27 has no Try it with mission', 'expectnot:Choose the game program',
        'stages.mission:y01', 'mark', 'stages.testgame', 'expect:the game program is', 'expect:command line:',
        'expect:the game program starts on stage 27'] + ARENA + [
        'arenas.3d.time:2', 'mark', 'arenas.testgame', 'expect:the game program starts on arena 20',
        'arenas.set:like=14', 'arenas.set:cursor_mask.0=4', 'arenas.set:cursor_mask.1=4', 'arenas.set:cursor_mask.2=0', 'arenas.set:like=donor',
        'arenas.expecterrors:1', 'mark', 'arenas.testgame', 'expect:arena 20 has 1 error in Checks', 'expectnot:starts on'], env)
    check(rc == 0 and '0 failures' in out and out.count('Test in game: the game program is ') == 1,
          'toolkit: two refusals, the program asked for once, stage 27 and arena 20 started', out)
    check(wait_for(lambda: len(runs(rec)) >= 2, 10), 'the stand-in ran twice (%d)' % len(runs(rec)), read(rec))
    r = runs(rec)
    if len(r) >= 2:
        (a1, cwd1, env1), (a2, _, _) = r[0], r[1]
        card = os.path.join(ud, 'test', 'card')
        same = lambda a, b: os.path.normcase(os.path.abspath(a or '')) == os.path.normcase(os.path.abspath(b))
        check(same(opt(a1, '--mods-dir'), mods) and opt(a1, '--start-mission') == 'y01,map=1' and same(opt(a1, '--card-dir'), card) and
              same(opt(a1, '--disc'), iso) and os.path.isdir(card),
              'stage 27: --disc, --mods-dir <user dir>/test/mods, --start-mission y01,map=1, --card-dir <user dir>/test/card', ' '.join(a1))
        check(a1[-2:] == ['--windowed', '--mute'] and env1.get('PORT_WINDOW_POS') == '2500,300' and
              os.path.normcase(os.path.abspath(cwd1)) == os.path.normcase(os.path.abspath(bindir)),
              'the test hook\'s arguments last, the environment passed on, the program\'s folder as its working folder', '%s | %s | %s' % (a1, cwd1, env1))
        check(opt(a2, '--start-battle') == '20,time=night' and '--start-mission' not in a2, 'arena 20: --start-battle 20,time=night', ' '.join(a2))
    st = read(os.path.join(mods, 'TkTest', 'data', 'stage27.toml'))
    check('[new_stage.27]' in st and '[mission.0.0]' in st and 'stage = 27' in st, 'the test folder: TkTest/data/stage27.toml with the mission', st[:400])
    check(os.path.exists(os.path.join(mods, 'TkTest', 'data', 'arena.toml')) and not os.path.exists(os.path.join(mods, 'Leftover')),
          'the test folder: arena.toml after the arena test, the leftover folder removed', '\n'.join(os.listdir(mods)))

    # a missing program: refused; then the program back with own saves on: no --card-dir
    set_setting(ud, 'test_game_program', os.path.join(tmp, 'missing.exe'))
    n = len(runs(rec))
    rc, out = toolkit(tk, iso, ud, tmp, ARENA + ['mark', 'arenas.testgame', 'expect:the game program is missing', 'expectnot:starts on'], env)
    check(rc == 0 and '0 failures' in out and len(runs(rec)) == n, 'a missing program: refused, nothing started', out)
    set_setting(ud, 'test_game_program', rec_exe)
    set_setting(ud, 'test_game_own_saves', '1')
    rc, out = toolkit(tk, iso, ud, tmp, ARENA + ['arenas.testgame', 'expect:the game program starts on arena 20'], env)
    ok = wait_for(lambda: len(runs(rec)) == n + 1, 10)
    check(rc == 0 and '0 failures' in out and ok and '--card-dir' not in runs(rec)[-1][0], 'own saves: no --card-dir', out + read(rec))


def real_game(bindir, iso, tmp, game, shots):
    ext = '.exe' if os.name == 'nt' else ''
    tk = os.path.join(bindir, 'fk_toolkit' + ext)
    ud = os.path.join(tmp, 'ud')
    os.makedirs(shots, exist_ok=True)
    for name, acts, frames, shot in (
            ('stage27', STAGE + ['patch.name:TkTestStage', 'stages.mission:y01', 'stages.testgame', 'expect:starts on stage 27'], 1650, '600,1500,1640'),
            ('arena20', ARENA + ['patch.name:TkTestArena', 'arenas.3d.time:2', 'arenas.testgame', 'expect:starts on arena 20'], 950, '200,600,940')):
        sd = os.path.join(tmp, 'shots_' + name)
        os.makedirs(sd, exist_ok=True)
        gs = os.path.join(tmp, 'game_' + name)
        os.makedirs(gs, exist_ok=True)
        env = {'TK_TEST_PICK_TEST_GAME_PROGRAM': game, 'PORT_CACHE_DIR': os.path.join(gs, 'cache'), 'PORT_NO_DIALOG': '1',
               'TK_TEST_GAME_ARGS': '|'.join(['--settings', os.path.join(gs, 'yugioh_fk.ini'), '--windowed', '--mute', '--frames', str(frames),
                                              '--shot-dir', sd, '--shot', shot])}
        env.setdefault('PORT_WINDOW_POS', os.environ.get('PORT_WINDOW_POS', '2500,300'))
        rc, out = toolkit(tk, iso, ud, tmp, acts, env)
        check(rc == 0 and '0 failures' in out, 'toolkit: %s started in the game program' % name, out)
        last = shot.split(',')[-1]
        got = wait_for(lambda: os.path.exists(os.path.join(sd, 'frame_%05d.png' % int(last))), 240)
        check(got, '%s: the game\'s own screenshots up to frame %s' % (name, last), '\n'.join(os.listdir(sd)))
        time.sleep(3)  # the game ends by itself after --frames
        for f in sorted(os.listdir(sd)):
            shutil.copy(os.path.join(sd, f), os.path.join(shots, '%s_%s' % (name, f)))


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    game = sys.argv[sys.argv.index('--game') + 1] if '--game' in sys.argv else None
    shots = sys.argv[sys.argv.index('--shots') + 1] if '--shots' in sys.argv else None
    tmp = tempfile.mkdtemp(prefix='fk_testgame_')
    try:
        if game:
            real_game(bindir, iso, tmp, game, shots or os.path.join(tmp, 'kept'))
        else:
            stand_in(bindir, iso, tmp)
    finally:
        if failed == 0:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print('kept: ' + tmp)
    print('%d failed' % failed)
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
