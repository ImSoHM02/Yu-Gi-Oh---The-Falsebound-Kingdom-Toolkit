#!/usr/bin/env python3
"""Test models for the glTF prop converter, written without Blender (MANUAL "Props from glTF").

    python tools/gltf_test_models.py <folder>

Writes into <folder>:
  cube.glb          a 1 m textured cube (a 64x64 checker PNG inside the GLB), one material, normals and texture coordinates
  plane.gltf        a 2 m double-sided plane with an alpha texture (leaf.png beside it, cut out with alphaMode MASK) and a second
                    plane above it, translucent (alphaMode BLEND, base colour alpha 0.5), with its buffer in a data: URI
  hierarchy.gltf    two nodes: a red box (base colour factor, no texture) and, as its child 1.5 m up and turned 45 degrees about Y,
                    a pyramid with vertex colours and no normals (flat normals made by the converter); also an animation and a
                    camera, which the converter drops with a line each
  bigmesh.glb       a 740 x 740 grid (547,600 vertices, 1,092,242 triangles) with normals, texture coordinates and vertex colours: split into
                    polygon objects of at most 65,535 vertices, and past the 8 MB display-list budget of a place (a warning)
  cube_jpeg.gltf    the cube with a JPEG texture (crate.jpg; only when Pillow is installed)
  lines.gltf        lines only, which the converter refuses (nothing to draw); broken.gltf, a JSON that ends early
Nothing here comes from the game.
"""
import base64
import json
import math
import os
import struct
import sys
import zlib
from array import array


def png_bytes(w, h, rgba):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgba[y * w * 4:(y + 1) * w * 4]

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xFFFFFFFF)

    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + \
        chunk(b'IEND', b'')


def checker(w, h, a=(230, 200, 60), b=(60, 90, 200), cells=8):
    px = bytearray()
    for y in range(h):
        for x in range(w):
            c = a if ((x * cells // w) + (y * cells // h)) % 2 == 0 else b
            px += bytes((c[0], c[1], c[2], 255))
    return px


def leaf(w, h):
    """a green disc with a hard edge (alpha 0 outside) and a soft rim: a cut-out texture"""
    px = bytearray()
    for y in range(h):
        for x in range(w):
            dx, dy = (x + 0.5) / w - 0.5, (y + 0.5) / h - 0.5
            r = math.hypot(dx, dy)
            a = 255 if r < 0.42 else (int(255 * (0.48 - r) / 0.06) if r < 0.48 else 0)
            px += bytes((40 + int(120 * (0.5 - r)), 170, 50, max(0, min(255, a))))
    return px


class Builder:
    def __init__(self):
        self.bin = bytearray()
        self.g = {'asset': {'version': '2.0', 'generator': 'fk toolkit test models'}, 'buffers': [], 'bufferViews': [], 'accessors': [],
                  'meshes': [], 'nodes': [], 'scenes': [{'nodes': []}], 'scene': 0}

    def view(self, data, target=None):
        while len(self.bin) % 4:
            self.bin.append(0)
        v = {'buffer': 0, 'byteOffset': len(self.bin), 'byteLength': len(data)}
        if target:
            v['target'] = target
        self.bin += data
        self.g['bufferViews'].append(v)
        return len(self.g['bufferViews']) - 1

    def acc(self, values, ctype, typ, n, normalized=False, minmax=False, target=34962):
        if ctype == 5126:
            data = array('f', values).tobytes()
        elif ctype == 5125:
            data = array('I', values).tobytes()
        elif ctype == 5123:
            data = array('H', values).tobytes()
        else:
            data = bytes(values)
        a = {'bufferView': self.view(data, target), 'componentType': ctype, 'count': n, 'type': typ}
        if normalized:
            a['normalized'] = True
        if minmax:
            k = {'VEC3': 3, 'VEC2': 2}[typ]
            a['min'] = [min(values[i::k]) for i in range(k)]
            a['max'] = [max(values[i::k]) for i in range(k)]
        self.g['accessors'].append(a)
        return len(self.g['accessors']) - 1

    def mesh(self, prims, name):
        self.g['meshes'].append({'name': name, 'primitives': prims})
        return len(self.g['meshes']) - 1

    def node(self, **kw):
        self.g['nodes'].append(kw)
        return len(self.g['nodes']) - 1

    def image_png(self, png, name, uri=None):
        self.g.setdefault('images', [])
        self.g.setdefault('textures', [])
        self.g.setdefault('samplers', [{'magFilter': 9729, 'minFilter': 9987, 'wrapS': 10497, 'wrapT': 10497}])
        if uri:
            self.g['images'].append({'uri': uri, 'name': name})
        else:
            self.g['images'].append({'bufferView': self.view(png), 'mimeType': 'image/png', 'name': name})
        self.g['textures'].append({'source': len(self.g['images']) - 1, 'sampler': 0})
        return len(self.g['textures']) - 1

    def write_glb(self, path):
        self.g['buffers'] = [{'byteLength': len(self.bin)}]
        js = json.dumps(self.g, separators=(',', ':')).encode()
        while len(js) % 4:
            js += b' '
        while len(self.bin) % 4:
            self.bin.append(0)
        total = 12 + 8 + len(js) + 8 + len(self.bin)
        with open(path, 'wb') as f:
            f.write(b'glTF' + struct.pack('<II', 2, total))
            f.write(struct.pack('<I', len(js)) + b'JSON' + js)
            f.write(struct.pack('<I', len(self.bin)) + b'BIN\x00' + bytes(self.bin))

    def write_gltf(self, path, bin_name=None):
        if bin_name:
            with open(os.path.join(os.path.dirname(path), bin_name), 'wb') as f:
                f.write(self.bin)
            self.g['buffers'] = [{'byteLength': len(self.bin), 'uri': bin_name}]
        else:
            self.g['buffers'] = [{'byteLength': len(self.bin), 'uri': 'data:application/octet-stream;base64,' + base64.b64encode(bytes(self.bin)).decode()}]
        with open(path, 'w', encoding='utf-8') as f:
            json.dump(self.g, f, indent=1)


def box(sx, sy, sz, y0=0.0):
    """24 vertices (4 per face, normals per face), 36 indices; the box stands on y0, centred on X and Z"""
    faces = [((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)), ((0, 1, 0), (1, 0, 0), (0, 0, -1)),
             ((0, -1, 0), (1, 0, 0), (0, 0, 1)), ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0))]
    pos, nrm, uv, idx = [], [], [], []
    for n, u, v in faces:
        base = len(pos) // 3
        for (a, b), (tu, tv) in zip(((-1, -1), (1, -1), (1, 1), (-1, 1)), ((0, 1), (1, 1), (1, 0), (0, 0))):
            p = [n[k] + a * u[k] + b * v[k] for k in range(3)]
            pos += [p[0] * sx / 2, y0 + (p[1] + 1) * sy / 2, p[2] * sz / 2]
            nrm += list(n)
            uv += [tu, tv]
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    return pos, nrm, uv, idx


def make_cube(path, jpeg=None, size=64):
    b = Builder()
    pos, nrm, uv, idx = box(1, 1, 1)
    if jpeg is not None:
        b.g.setdefault('images', []).append({'uri': os.path.basename(jpeg), 'name': 'crate'})
        b.g.setdefault('samplers', [{'magFilter': 9729, 'wrapS': 10497, 'wrapT': 10497}])
        b.g.setdefault('textures', []).append({'source': 0, 'sampler': 0})
        tex = 0
    else:
        tex = b.image_png(png_bytes(size, size, checker(size, size)), 'checker')
    b.g['materials'] = [{'name': 'crate', 'pbrMetallicRoughness': {'baseColorTexture': {'index': tex}, 'metallicFactor': 0}}]
    m = b.mesh([{'attributes': {'POSITION': b.acc(pos, 5126, 'VEC3', 24, minmax=True), 'NORMAL': b.acc(nrm, 5126, 'VEC3', 24),
                                'TEXCOORD_0': b.acc(uv, 5126, 'VEC2', 24)},
                 'indices': b.acc(idx, 5123, 'SCALAR', 36, target=34963), 'material': 0}], 'cube')
    b.g['scenes'][0]['nodes'].append(b.node(name='Cube', mesh=m))
    if path.endswith('.glb'):
        b.write_glb(path)
    else:
        b.write_gltf(path, os.path.splitext(os.path.basename(path))[0] + '.bin')


def make_plane(path):
    b = Builder()
    folder = os.path.dirname(path)
    with open(os.path.join(folder, 'leaf.png'), 'wb') as f:
        f.write(png_bytes(128, 128, leaf(128, 128)))
    tex = b.image_png(None, 'leaf', uri='leaf.png')
    pos = [-1, 0, -1, 1, 0, -1, 1, 0, 1, -1, 0, 1]
    pos_up = [-1, 2, 0, 1, 2, 0, 1, 0.5, 0, -1, 0.5, 0]
    nrm = [0, 1, 0] * 4
    nrm_up = [0, 0, 1] * 4
    uv = [0, 0, 1, 0, 1, 1, 0, 1]
    idx = [0, 2, 1, 0, 3, 2]
    b.g['materials'] = [{'name': 'leaf_cutout', 'alphaMode': 'MASK', 'alphaCutoff': 0.5, 'doubleSided': True,
                         'pbrMetallicRoughness': {'baseColorTexture': {'index': tex}}},
                        {'name': 'glass', 'alphaMode': 'BLEND', 'doubleSided': True, 'pbrMetallicRoughness': {'baseColorFactor': [0.2, 0.6, 1.0, 0.5]}}]
    m = b.mesh([{'attributes': {'POSITION': b.acc(pos, 5126, 'VEC3', 4, minmax=True), 'NORMAL': b.acc(nrm, 5126, 'VEC3', 4),
                                'TEXCOORD_0': b.acc(uv, 5126, 'VEC2', 4)}, 'indices': b.acc(idx, 5123, 'SCALAR', 6, target=34963), 'material': 0},
                {'attributes': {'POSITION': b.acc(pos_up, 5126, 'VEC3', 4, minmax=True), 'NORMAL': b.acc(nrm_up, 5126, 'VEC3', 4)},
                 'indices': b.acc(idx, 5123, 'SCALAR', 6, target=34963), 'material': 1}], 'plane')
    b.g['scenes'][0]['nodes'].append(b.node(name='Plane', mesh=m))
    b.write_gltf(path)


def make_hierarchy(path):
    b = Builder()
    pos, nrm, uv, idx = box(1.0, 1.0, 1.0)
    b.g['materials'] = [{'name': 'red', 'pbrMetallicRoughness': {'baseColorFactor': [0.8, 0.05, 0.05, 1.0]}},
                        {'name': 'painted', 'pbrMetallicRoughness': {'baseColorFactor': [1, 1, 1, 1]}}]
    mbox = b.mesh([{'attributes': {'POSITION': b.acc(pos, 5126, 'VEC3', 24, minmax=True), 'NORMAL': b.acc(nrm, 5126, 'VEC3', 24)},
                    'indices': b.acc(idx, 5123, 'SCALAR', 36, target=34963), 'material': 0}], 'box')
    # a pyramid without normals, one vertex colour per corner (unindexed triangles)
    apex, base = (0, 0.8, 0), [(-0.4, 0, -0.4), (0.4, 0, -0.4), (0.4, 0, 0.4), (-0.4, 0, 0.4)]
    cols = [(1, 0, 0, 1), (0, 1, 0, 1), (0, 0, 1, 1), (1, 1, 0, 1)]
    ppos, pcol = [], []
    for i in range(4):
        a, c = base[i], base[(i + 1) % 4]
        for p, k in ((a, i), (apex, 4), (c, (i + 1) % 4)):
            ppos += list(p)
            pcol += list(cols[k]) if k < 4 else [1, 1, 1, 1]
    ppos += list(base[0]) + list(base[1]) + list(base[2]) + list(base[0]) + list(base[2]) + list(base[3])
    pcol += [0.5, 0.5, 0.5, 1] * 6
    n = len(ppos) // 3
    mpyr = b.mesh([{'attributes': {'POSITION': b.acc(ppos, 5126, 'VEC3', n, minmax=True),
                                   'COLOR_0': b.acc([int(v * 255) for v in pcol], 5121, 'VEC4', n, normalized=True)}, 'material': 1}], 'pyramid')
    q = [0, math.sin(math.radians(22.5)), 0, math.cos(math.radians(22.5))]
    child = b.node(name='Pyramid', mesh=mpyr, translation=[0, 1.5, 0], rotation=q)
    root = b.node(name='Box', mesh=mbox, children=[child], translation=[0.5, 0, 0])
    cam = b.node(name='Camera', camera=0, translation=[0, 2, 6])
    b.g['scenes'][0]['nodes'] += [root, cam]
    b.g['cameras'] = [{'type': 'perspective', 'perspective': {'yfov': 0.8, 'znear': 0.1}}]
    t = b.acc([0.0, 1.0], 5126, 'SCALAR', 2, target=None)
    b.g['accessors'][t]['min'], b.g['accessors'][t]['max'] = [0.0], [1.0]
    r = b.acc([0, 0, 0, 1, 0, 0.7071, 0, 0.7071], 5126, 'VEC4', 2, target=None)
    b.g['animations'] = [{'name': 'spin', 'samplers': [{'input': t, 'output': r, 'interpolation': 'LINEAR'}],
                          'channels': [{'sampler': 0, 'target': {'node': child, 'path': 'rotation'}}]}]
    b.write_gltf(path)


def make_bigmesh(path, n=740):
    b = Builder()
    pos, nrm, uv, col, idx = array('f'), array('f'), array('f'), bytearray(), array('I')
    for z in range(n):
        for x in range(n):
            u, v = x / (n - 1), z / (n - 1)
            pos += array('f', [(u - 0.5) * 20, 0.3 * math.sin(u * 12) * math.cos(v * 9), (v - 0.5) * 20])
            dx, dz = 0.3 * 12 / 20 * math.cos(u * 12) * math.cos(v * 9), -0.3 * 9 / 20 * math.sin(u * 12) * math.sin(v * 9)
            ln = math.sqrt(dx * dx + 1 + dz * dz)
            nrm += array('f', [-dx / ln, 1 / ln, -dz / ln])
            uv += array('f', [u * 8, v * 8])
            col += bytes((int(255 * u), int(255 * v), 128, 255))
    for z in range(n - 1):
        for x in range(n - 1):
            i = z * n + x
            idx += array('I', [i, i + n, i + 1, i + 1, i + n, i + n + 1])
    nv = n * n
    tex = b.image_png(png_bytes(64, 64, checker(64, 64, (90, 160, 70), (120, 190, 90))), 'grass')
    b.g['materials'] = [{'name': 'ground', 'pbrMetallicRoughness': {'baseColorTexture': {'index': tex}}}]
    pa = b.acc(list(pos), 5126, 'VEC3', nv, minmax=True)
    m = b.mesh([{'attributes': {'POSITION': pa, 'NORMAL': b.acc(list(nrm), 5126, 'VEC3', nv), 'TEXCOORD_0': b.acc(list(uv), 5126, 'VEC2', nv),
                                'COLOR_0': b.acc(col, 5121, 'VEC4', nv, normalized=True)},
                 'indices': b.acc(list(idx), 5125, 'SCALAR', len(idx), target=34963), 'material': 0}], 'grid')
    b.g['scenes'][0]['nodes'].append(b.node(name='Grid', mesh=m))
    b.write_glb(path)


def make_lines(path):
    """lines only (mode 1): nothing a prop can draw, so the converter refuses the file"""
    b = Builder()
    pos = [0, 0, 0, 1, 0, 0, 1, 1, 0]
    m = b.mesh([{'attributes': {'POSITION': b.acc(pos, 5126, 'VEC3', 3, minmax=True)}, 'mode': 1}], 'lines')
    b.g['scenes'][0]['nodes'].append(b.node(name='Lines', mesh=m))
    b.write_gltf(path)


def make_all(folder, big=True):
    os.makedirs(folder, exist_ok=True)
    make_lines(os.path.join(folder, 'lines.gltf'))
    with open(os.path.join(folder, 'broken.gltf'), 'w', encoding='utf-8') as f:
        f.write('{"asset": {"version": "2.0"}, "nodes": [')
    make_cube(os.path.join(folder, 'cube.glb'))
    make_plane(os.path.join(folder, 'plane.gltf'))
    make_hierarchy(os.path.join(folder, 'hierarchy.gltf'))
    if big:
        make_bigmesh(os.path.join(folder, 'bigmesh.glb'))
    try:
        from PIL import Image
        im = Image.new('RGB', (96, 80))
        im.putdata([(150 + (x * 7 % 60), 100 + (y * 5 % 50), 50) for y in range(80) for x in range(96)])
        jp = os.path.join(folder, 'crate.jpg')
        im.save(jp, quality=90)
        make_cube(os.path.join(folder, 'cube_jpeg.gltf'), jpeg=jp)
    except ImportError:
        pass


if __name__ == '__main__':
    make_all(sys.argv[1] if len(sys.argv) > 1 else 'gltf_test_models')
