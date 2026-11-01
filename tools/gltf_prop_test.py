#!/usr/bin/env python3
"""Test of props from glTF (README "Props from glTF", "Test hooks").

    python tools/gltf_prop_test.py <folder with fk_toolkit> <iso> [<folder for screenshots>]

In a temporary folder (deleted afterwards; TK_KEEP=1 keeps it), with the test models of tools/gltf_test_models.py:
  1. the converter from the command line (fk_toolkit --gltf-prop): each model's report (textures and their formats, the left-out
     animation and camera, the polygon objects of the big grid and its display-list warning), the refusals (lines only, a JSON that
     ends early), and each written archive read back: one public scene_data, no external symbols, every relocation inside the data,
     the joints, meshes and polygon objects the report counts, the draw passes (opaque, cut-out, translucent) and the culling;
  2. the New arenas tab: arena 20 with the models added by Add glTF (each a model file of the mod in props/, placed as a prop, with its
     source remembered and a report), a refused file, another scale for a second copy (props/hierarchy_2.dat), the display-list meter
     counting them and leaving the big grid out, the Mod group's entry, a Re-import with another scale, the mod folder written
     (props/*.dat byte for byte what the command line makes; data/props.toml with the options as comments, no path);
  3. the mod folder opened again after the cube's glTF was edited: its source remembered (the user folder's record), Re-import picks up the
     edit; and with a fresh user folder (another computer) Re-import asks for the glTF; no file of a written mod folder holds a path;
  4. the Stages tab: stage 27 with a glTF prop, saved as a project (the source kept) and opened again (the model made again);
  5. screenshots of the views by day and by night when a folder is given (the toolkit's own captures).
Exits non-zero when a check fails.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gltf_test_models as gm  # noqa: E402

failed = 0


def check(ok, what, out=''):
    global failed
    print('%s: %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    failed += 0 if ok else 1
    if not ok and out:
        lines = out.splitlines()
        bad = [l for l in lines if 'FAIL' in l or 'error' in l.lower() or 'refused' in l]
        for line in (bad if bad else lines[-25:]):
            print('    ' + line)


def toolkit(exe, iso, tmp, actions, picks=None, tag='run', ud=None):
    f = os.path.join(tmp, tag + '.txt')
    with open(f, 'w', encoding='utf-8') as o:
        o.write('\n'.join(actions) + '\n')
    env = dict(os.environ)
    env.update(picks or {})
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_SHOWN', '0')
    env.setdefault('SDL_WINDOW_ACTIVATE_WHEN_RAISED', '0')
    r = subprocess.run([exe, '--disc', iso, '--window-pos', os.environ.get('TK_WINDOW_POS', '2080,100'), '--window',
                        os.environ.get('TK_WINDOW', '1600x1000'), '--no-reopen', '--user-dir', ud or os.environ.get('TK_USER_DIR', os.path.join(tmp, 'ud')),
                        '--test-ui-file', f], capture_output=True, text=True, env=env)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, tag + '_out.txt'), 'w', encoding='utf-8') as o:
        o.write(out)
    return r.returncode, out


def convert(exe, src, dst, extra=()):
    r = subprocess.run([exe, '--gltf-prop', src, '--prop-out', dst] + list(extra), capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


# ---- the archive read back --------------------------------------------------------------------------------------------------------

class Arc:
    def __init__(self, b):
        self.b = b
        fsz, dsz, nrel, npub, next_ = struct.unpack('>5I', b[:20])
        self.ok = fsz == len(b) and dsz + 0x20 <= fsz
        self.d = b[0x20:0x20 + dsz]
        self.rel = set(struct.unpack('>%dI' % nrel, b[0x20 + dsz:0x20 + dsz + nrel * 4]))
        self.rel_inside = all(r + 4 <= dsz and r % 4 == 0 for r in self.rel)
        self.next = next_
        tab = 0x20 + dsz + nrel * 4
        strs = tab + (npub + next_) * 8
        self.pub = {}
        for i in range(npub):
            o, n = struct.unpack('>II', b[tab + i * 8:tab + i * 8 + 8])
            self.pub[b[strs + n:b.index(b'\0', strs + n)].decode()] = o
        self.ptr_ok = all(self.u32(r) < dsz for r in self.rel)

    def u32(self, o):
        return struct.unpack('>I', self.d[o:o + 4])[0]

    def p(self, o):
        return self.u32(o) if o in self.rel else None

    def walk(self):
        """joints, meshes (DObjs), polygon objects; per mesh (render mode, PObj flags list); joint flags"""
        sd = self.pub['scene_data']
        sets = []
        lst = self.p(sd)
        k = 0
        while lst is not None and (lst + 4 * k) in self.rel:
            sets.append(self.u32(lst + 4 * k))
            k += 1
        joints, meshes, jflags = 0, [], []

        def joint(j, depth):
            nonlocal joints
            if j is None or depth > 64:
                return
            joints += 1
            jflags.append(self.u32(j + 4))
            dob = self.p(j + 0x10)
            while dob is not None:
                mo = self.p(dob + 8)
                rm = self.u32(mo + 4) if mo is not None else None
                fl = []
                po = self.p(dob + 0xC)
                while po is not None:
                    fl.append(struct.unpack('>H', self.d[po + 0xC:po + 0xE])[0])
                    po = self.p(po + 4)
                meshes.append((rm, fl, self.p(mo + 8) is not None if mo is not None else False, self.p(mo + 0x14) is not None if mo is not None else False))
                dob = self.p(dob + 4)
            joint(self.p(j + 8), depth + 1)
            joint(self.p(j + 0xC), depth)

        for s in sets:
            joint(self.p(s), 0)
        return len(sets), joints, meshes, jflags


def read_arc(path):
    with open(path, 'rb') as f:
        return Arc(f.read())


def main():
    bindir, iso = sys.argv[1], sys.argv[2]
    shots = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else None
    ext = '.exe' if os.name == 'nt' else ''
    tk = os.path.join(bindir, 'fk_toolkit' + ext)
    tmp = tempfile.mkdtemp(prefix='fk_gltfprop_')
    P = lambda s: s.replace('\\', '/')
    try:
        models = os.path.join(tmp, 'models')
        gm.make_all(models, big=os.environ.get('TK_NO_BIG') != '1')
        M = lambda n: P(os.path.join(models, n))
        cli = os.path.join(tmp, 'cli')
        os.makedirs(cli)

        # ---- 1. the converter from the command line ----
        rc, out = convert(tk, M('cube.glb'), os.path.join(cli, 'cube.dat'))
        check(rc == 0 and "texture 'checker': 64x64 CMPR, 4 levels" in out and '12 triangles' in out and '10.0 x 10.0 x 10.0 units' in out,
              'the cube: a CMPR texture with mip levels, 12 triangles, 10 units a side at the default scale', out)
        rc, out = convert(tk, M('plane.gltf'), os.path.join(cli, 'plane.dat'))
        check(rc == 0 and "texture 'leaf': 128x128 RGB5A3" in out and '2 materials' in out, 'the plane: an alpha texture as RGB5A3, two materials', out)
        rc, out = convert(tk, M('hierarchy.gltf'), os.path.join(cli, 'hierarchy.dat'))
        check(rc == 0 and 'dropped: 1 animation' in out and 'dropped: cameras' in out and '3 joints' in out and 'x 23.0 x' in out,
              'the hierarchy: the animation and the camera left out, a root and two joints, 2.3 m tall', out)
        rc, out = convert(tk, M('hierarchy.gltf'), os.path.join(cli, 'hierarchy4.dat'), ['--prop-scale', '4', '--tex-format', 'rgba8'])
        check(rc == 0 and 'x 9.2 x' in out, 'a scale option (4 units per metre)', out)
        rc, out = convert(tk, M('cube.glb'), os.path.join(cli, 'cube_rgba8.dat'), ['--tex-format', 'rgba8', '--no-mipmaps'])
        check(rc == 0 and '64x64 RGBA8, 1 level,' in out, 'a texture format override and no mip levels', out)
        if os.path.exists(os.path.join(models, 'cube_jpeg.gltf')):
            rc, out = convert(tk, M('cube_jpeg.gltf'), os.path.join(cli, 'cube_jpeg.dat'))
            check(rc == 0 and "texture 'crate' is 96x80: resized to 128x64" in out and '128x64 CMPR' in out, 'a JPEG texture beside the glTF, resized', out)
        rc, out = convert(tk, M('lines.gltf'), os.path.join(cli, 'lines.dat'))
        check(rc == 1 and 'dropped: points and lines' in out and 'refused: ' in out and not os.path.exists(os.path.join(cli, 'lines.dat')),
              'lines only: refused (nothing to draw), with the dropped line', out)
        rc, out = convert(tk, M('broken.gltf'), os.path.join(cli, 'broken.dat'))
        check(rc == 1 and 'refused: ' in out, 'a JSON that ends early: refused', out)
        if os.path.exists(os.path.join(models, 'bigmesh.glb')):
            rc, out = convert(tk, M('bigmesh.glb'), os.path.join(cli, 'bigmesh.dat'))
            m = re.search(r'warning: (\d+) bytes of display lists', out)
            check(rc == 0 and m is not None and int(m.group(1)) > 8388608 and re.search(r'note: \d+ polygon objects for 1 mesh', out) is not None,
                  'the big grid: split into polygon objects of at most 65,535 vertices, past the 8 MB display-list budget (a warning)', out)
            if rc == 0:
                a = read_arc(os.path.join(cli, 'bigmesh.dat'))
                _, _, meshes, _ = a.walk()
                check(len(meshes) == 1 and len(meshes[0][1]) >= 9, 'the grid read back: one mesh of %d polygon objects' % (len(meshes[0][1]) if meshes else 0))
        # the archives read back
        for name, sets_, joints_, n_mesh in (('cube', 1, 2, 1), ('plane', 1, 2, 2), ('hierarchy', 1, 3, 2)):
            a = read_arc(os.path.join(cli, name + '.dat'))
            ok = a.ok and a.rel_inside and a.ptr_ok and a.next == 0 and list(a.pub) == ['scene_data']
            s, j, meshes, jflags = a.walk() if ok else (0, 0, [], [])
            check(ok and s == sets_ and j == joints_ and len(meshes) == n_mesh,
                  '%s.dat read back: one public scene_data, no external symbols, %d model set, %d joints, %d meshes (%d, %d, %d)' % (name, sets_, joints_, n_mesh, s, j, len(meshes)))
            if name == 'cube' and meshes:
                rm, fl, tex, pe = meshes[0]
                check(rm == 0x14 and fl == [0x8000] and tex and not pe and jflags[0] & 0x10000000 and jflags[1] & 0x40080 == 0x40080,
                      'the cube is lit and textured like the scenery (render mode 0x14), culls its back faces, draws in the opaque pass')
            if name == 'plane' and len(meshes) == 2:
                (rm0, fl0, tex0, pe0), (rm1, fl1, tex1, pe1) = meshes
                check(rm0 & 0x60000000 == 0x40000000 and pe0 and tex0 and fl0 == [0], 'the cut-out plane: the texture-edge pass with an alpha test, double-sided')
                check(rm1 & 0x60000000 == 0x60000000 and not tex1 and fl1 == [0], 'the glass: the translucent pass, untextured, double-sided')
            if name == 'hierarchy' and len(meshes) == 2:
                check(meshes[1][0] == 0x6, 'the pyramid takes its colours from its vertices (render mode 0x6)')

        # ---- 2. the New arenas tab ----
        mod = os.path.join(tmp, 'mods', 'GltfProps')
        big = os.path.exists(os.path.join(models, 'bigmesh.glb'))
        acts = [
            'tab:arenas', 'arenas.new:20,1', 'arenas.3d.time:0', 'arenas.propmode:prop',
            'arenas.overlay:camera=0', 'arenas.overlay:monsters=0', 'arenas.overlay:lights=0',
            'arenas.3d.cam:20,22,190', 'arenas.3d.target:0,12,0',
            'arenas.props.gltfoptions:scale=10,texture=auto,mipmaps=1',
            'arenas.props.addgltf:' + M('cube.glb'),
            'arenas.props.expectfile:props/cube.dat', 'arenas.props.expectprop:0=props/cube.dat', 'arenas.props.expectgltf:props/cube.dat=cube.glb',
            'arenas.props.expectreport:props/cube.dat=64x64 CMPR',
            'arenas.props.addgltf:' + M('plane.gltf'), 'arenas.props.expectreport:props/plane.dat=128x128 RGB5A3',
            'arenas.props.addgltf:' + M('hierarchy.gltf'), 'arenas.props.expectreport:props/hierarchy.dat=dropped: 1 animation',
            'arenas.props.addgltfbad:' + M('lines.gltf'), 'arenas.props.addgltfbad:' + M('broken.gltf'),
            'arenas.props.gltfoptions:scale=4', 'arenas.props.addgltf:' + M('hierarchy.gltf'),
            'arenas.props.expectfile:props/hierarchy_2.dat', 'arenas.props.expectreport:props/hierarchy_2.dat=4.5 x 9.2 x 4.5 units',
            'arenas.props.gltfoptions:scale=10',
            'arenas.props.expectcount:4',
            'arenas.props.place:props/cube.dat=-45,0,25', 'arenas.props.place:props/cube.dat=50,0,30',
            'arenas.props.place:props/plane.dat=0,0,-45', 'arenas.props.place:props/hierarchy.dat=-30,0,-70',
            'arenas.props.place:props/hierarchy_2.dat=40,0,-40',
            'arenas.props.selectprop:5', 'arenas.3d.scale:2,2,2', 'arenas.props.selectprop:3', 'arenas.3d.scale:2,2,2',
            'arenas.props.log',
            # the display-list meter: 3 cubes of 192 bytes, 2 planes of 64, 4 hierarchies of 256
            'arenas.props.expectdl:1728,0', 'arenas.props.expecterrors:0',
        ]
        if big:
            acts += ['arenas.props.addgltf:' + M('bigmesh.glb'), 'arenas.props.expectcount:10', 'arenas.props.expectdl:1728,1', 'arenas.props.expectdlfirst:9',
                     'arenas.props.expectline:display lists']
            if shots:
                acts += ['arenas.3d.browse:mod', 'arenas.3d.browsesel:props/bigmesh.dat', 'wait:30', 'shot:%s/tk_arena20_meter_bigmesh.png' % P(shots)]
            acts += ['arenas.props.selectprop:9', 'arenas.3d.delete', 'arenas.props.expectcount:9', 'arenas.props.expectdl:1728,0']
        acts += ['arenas.3d.browse:mod', 'arenas.3d.browsesel:props/cube.dat', 'arenas.props.gltfreport:props/cube.dat']
        if shots:
            acts += ['arenas.docksize:tray=420', 'arenas.3d.browsesel:props/plane.dat', 'wait:30', 'shot:%s/tk_arena20_mod_tab.png' % P(shots),
                     'arenas.docksize:tray=240', 'arenas.3d.browsesel:props/cube.dat']
        if shots:
            acts += ['wait:40', 'shot:%s/tk_arena20_day.png' % P(shots), 'arenas.3d.time:2', 'wait:30', 'shot:%s/tk_arena20_night.png' % P(shots),
                     'arenas.3d.time:0']
        acts += [
            'arenas.props.setgltf:props/cube.dat=scale,20', 'arenas.props.reimport:props/cube.dat',
            'arenas.props.expectreport:props/cube.dat=20.0 x 20.0 x 20.0 units',
            'arenas.props.setgltf:props/cube.dat=scale,10', 'arenas.props.reimport:props/cube.dat',
            'arenas.props.expectreport:props/cube.dat=10.0 x 10.0 x 10.0 units',
            'arenas.addpatch', 'tab:patch', 'patch.name:GltfProps', 'patch.writemod', 'patch.expectok:1',
        ]
        rc, out = toolkit(tk, iso, tmp, acts, {'TK_TEST_PICK_PATCH_MOD_DIR': mod}, 'edit')
        check(rc == 0 and '0 failures' in out, 'Add glTF in the New arenas tab, the report, the meter, Re-import, the mod folder (%d actions)' % len(acts), out)
        check('Props: cube.glb converted as props/cube.dat' in out and 'Props: refused as expected' in out, 'the log names each conversion and the refusals', out)
        tp = os.path.join(mod, 'data', 'props.toml')
        toml = open(tp, encoding='utf-8').read() if os.path.exists(tp) else ''
        for f in ('cube', 'plane', 'hierarchy', 'hierarchy_2'):
            ln = [l for l in toml.splitlines() if l.startswith('# gltf "props/%s.dat" ' % f)]
            check(len(ln) == 1 and ' = ' not in ln[0] and 'texture=auto mipmaps=1' in ln[0],
                  'data/props.toml keeps the options of props/%s.dat, not its path (%s)' % (f, ln[0] if ln else 'none'))
        check('"props/hierarchy_2.dat" scale=4 ' in toml, 'and scale=4 for the second copy')
        ud = os.environ.get('TK_USER_DIR', os.path.join(tmp, 'ud'))

        def no_paths(folder, what):
            """no file of the written mod folder holds the glTF's folder, the user folder or the temporary folder"""
            needles = set()
            for p in (models, ud, tmp):
                for v in (p, P(p), p.replace('/', '\\')):
                    needles.add(v.encode('utf-8'))
                    needles.add(v.lower().encode('utf-8'))
            bad = []
            for r, _, fl in os.walk(folder):
                for n in fl:
                    b = open(os.path.join(r, n), 'rb').read()
                    if any(x in b or x in b.lower() for x in needles):
                        bad.append(os.path.relpath(os.path.join(r, n), folder))
            check(os.path.isdir(folder) and not bad, '%s holds no path of this computer (%s)' % (what, ', '.join(bad) if bad else 'none found'))

        no_paths(mod, 'the arena mod folder')
        rec = os.path.join(ud, 'gltf_sources.txt')
        check(os.path.exists(rec) and 'cube.glb' in open(rec, encoding='utf-8').read(), 'the user folder records where each file came from')
        check('props/bigmesh.dat' not in toml and not os.path.exists(os.path.join(mod, 'props', 'bigmesh.dat')), 'a file no prop uses is not written')
        for f in ('cube', 'plane', 'hierarchy'):
            a, b = os.path.join(mod, 'props', f + '.dat'), os.path.join(cli, f + '.dat')
            check(os.path.exists(a) and open(a, 'rb').read() == open(b, 'rb').read(), 'props/%s.dat is what the command line makes, byte for byte' % f)
        a, b = os.path.join(mod, 'props', 'hierarchy_2.dat'), os.path.join(cli, 'hierarchy4.dat')
        check(os.path.exists(a) and read_arc(a).walk()[1] == 3, 'props/hierarchy_2.dat (scale 4) is written')

        # ---- 3. the mod folder again, after the glTF was edited ----
        before = open(os.path.join(mod, 'props', 'cube.dat'), 'rb').read() if os.path.exists(os.path.join(mod, 'props', 'cube.dat')) else b''
        gm.make_cube(os.path.join(models, 'cube.glb'), size=128)
        acts2 = ['tab:arenas', 'arenas.openmod:' + P(mod), 'arenas.select:20', 'arenas.propmode:prop', 'arenas.props.expectcount:9',
                 'arenas.props.expectgltf:props/cube.dat=cube.glb', 'arenas.props.reimport:props/cube.dat',
                 'arenas.props.expectreport:props/cube.dat=128x128 CMPR', 'arenas.addpatch', 'tab:patch', 'patch.name:GltfProps', 'patch.writemod',
                 'patch.expectok:1']
        rc, out2 = toolkit(tk, iso, tmp, acts2, {'TK_TEST_PICK_PATCH_MOD_DIR': mod}, 'reopen')
        check(rc == 0 and '0 failures' in out2, 'the mod folder read back: the source remembered, Re-import takes the edited glTF', out2)
        after = open(os.path.join(mod, 'props', 'cube.dat'), 'rb').read() if os.path.exists(os.path.join(mod, 'props', 'cube.dat')) else b''
        check(after != before and len(after) > len(before) and Arc(after).walk()[1] == 2, 'props/cube.dat written again with the bigger texture')
        no_paths(mod, 'the mod folder written again')

        # ---- 3b. the same mod folder on "another computer" (a fresh user folder): Re-import asks for the glTF ----
        acts2b = ['tab:arenas', 'arenas.openmod:' + P(mod), 'arenas.select:20', 'arenas.propmode:prop', 'arenas.props.expectcount:9',
                  'arenas.props.expectgltfunknown:props/plane.dat', 'arenas.props.reimport:props/plane.dat', 'wait:40',
                  'arenas.props.expectgltf:props/plane.dat=plane.gltf', 'arenas.props.expectreport:props/plane.dat=128x128 RGB5A3']
        rc, out2b = toolkit(tk, iso, tmp, acts2b, {'TK_TEST_PICK_PROPS_GLTF_SOURCE': M('plane.gltf')}, 'elsewhere', ud=os.path.join(tmp, 'ud_other'))
        check(rc == 0 and '0 failures' in out2b and 'dialog props_gltf_source answered' in out2b,
              'without a record (a fresh user folder) Re-import asks for the glTF and converts it', out2b)

        # ---- 4. the Stages tab ----
        mod3 = os.path.join(tmp, 'mods', 'GltfStage')
        proj = os.path.join(tmp, 'gltfstage.fkstage')
        acts3 = ['tab:stages', 'stages.view:3d', 'wait:3', 'stages.new:blank', 'stages.id:27', 'stages.donor:0', 'stages.name:GltfStage',
                 'stages.mission:y01', 'stages.mode:props', 'stages.3d.snap:grid=0', 'stages.3d.time:0',
                 'stages.props.addgltf:' + M('hierarchy.gltf'), 'stages.props.expectfile:props/hierarchy.dat',
                 'stages.props.addgltf:' + M('cube.glb'), 'stages.props.expectreport:props/cube.dat=128x128',
                 'stages.props.place:props/cube.dat=120,0,40', 'stages.props.place:props/hierarchy.dat=-80,0,-60',
                 'stages.props.selectprop:0', 'stages.3d.scale:3,3,3', 'stages.props.selectprop:1', 'stages.3d.scale:3,3,3',
                 'stages.props.expectcount:4', 'stages.props.log',
                 'stages.3d.cam:30,30,420', 'stages.3d.target:0,20,0']
        if shots:
            acts3 += ['wait:40', 'shot:%s/tk_stage27_day.png' % P(shots), 'stages.3d.time:2', 'wait:30', 'shot:%s/tk_stage27_night.png' % P(shots),
                      'stages.3d.time:0']
        acts3 += ['stages.save:' + P(proj), 'stages.addpatch', 'tab:patch', 'patch.name:GltfStage', 'patch.writemod', 'patch.expectok:1']
        rc, out3 = toolkit(tk, iso, tmp, acts3, {'TK_TEST_PICK_PATCH_MOD_DIR': mod3}, 'stage')
        check(rc == 0 and '0 failures' in out3, 'Add glTF in the Stages tab, the project saved, the mod folder written', out3)
        ptext = open(proj, encoding='utf-8').read() if os.path.exists(proj) else ''
        check('#@ # gltf "props/cube.dat" = ' in ptext and '#@file props/cube.dat' not in ptext, 'the project keeps the glTF sources (no copy of the bytes)')
        t3 = os.path.join(mod3, 'data', 'props.toml')
        check(os.path.exists(t3) and '[props.stage.27]' in open(t3, encoding='utf-8').read() and os.path.exists(os.path.join(mod3, 'props', 'cube.dat')),
              'the stage mod folder has [props.stage.27] and props/cube.dat')
        no_paths(mod3, 'the stage mod folder')
        acts4 = ['tab:stages', 'stages.open:' + P(proj), 'stages.view:3d', 'stages.mode:props', 'wait:5', 'stages.props.expectcount:4',
                 'stages.props.expectfile:props/cube.dat', 'stages.props.expectgltf:props/hierarchy.dat=hierarchy.gltf',
                 'stages.props.expectreport:props/cube.dat=128x128', 'stages.props.expecterrors:0']
        rc, out4 = toolkit(tk, iso, tmp, acts4, None, 'stagereopen')
        check(rc == 0 and '0 failures' in out4, 'the project read back: its models made again from their glTF files', out4)
    finally:
        if os.environ.get('TK_KEEP') == '1':
            print('kept ' + tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failure%s' % (failed, '' if failed == 1 else 's'))
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
