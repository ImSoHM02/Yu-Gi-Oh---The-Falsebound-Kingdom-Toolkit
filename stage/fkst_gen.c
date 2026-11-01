/*
 * fkst: generated scenery and minimap (fkst.h), and the sample landscape. Everything is made from the stage alone:
 *
 *   - model archives in the layout of the disc's scene archives: scene_data -> model set -> one joint -> one DObj -> a lit MObj whose
 *     diffuse colour comes from the vertices -> PObjs with indexed f32 positions and normals and RGBA8 colours, display lists of quads or
 *     triangles; then the relocation table in ascending order and the public symbol scene_data;
 *   - the ground: one quad per cell over the 91 x 91 heights, split along the diagonal the map interpolates over (so the ground is where
 *     the units walk), coloured by terrain id; walls as blocks; trees as pyramids on forest cells;
 *   - a sky dome round the map (lit with a white ambient and inward normals, so the stage's lights colour it by the time of day);
 *   - forts for the bases (a curtain wall with corner towers and a keep with a roof);
 *   - the minimap: a TPL with one 90 x 90 CMPR image, one pixel per cell (0x1240 bytes).
 * The map draws the scenery slots at scale 2 (one model unit is two world units).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fkst.h"
#include "fkst_vg.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static float hash01(int a, int b, int seed)
{
    uint64_t h = ((uint64_t)(uint32_t)a * 73856093u) ^ ((uint64_t)(uint32_t)b * 19349663u) ^ ((uint64_t)(uint32_t)seed * 83492791u);

    h = ((h ^ (h >> 13)) * 1274126177u) & 0xFFFFFFFFu;
    return (float)(h & 0xFFFF) / 65535.0f;
}

static float smoothstep01(float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return t * t * (3 - 2 * t);
}

/* ---- colours ---------------------------------------------------------------------------------------------------------------- */

void fkst_cell_colour(const FkstStage* s, int cx, int cz, uint8_t rgb[3])
{
    int t = s->ids[cz][cx], i;
    const FkstKind* k = fkst_kind(t);
    float hc = (s->h[cz][cx] + s->h[cz][cx + 1] + s->h[cz + 1][cx] + s->h[cz + 1][cx + 1]) / 4.0f;
    float m = 0.92f + 0.12f * hash01(cx, cz, s->seed);
    int c[3] = { k->rgb[0], k->rgb[1], k->rgb[2] };

    if (t == FKST_MOUNTAIN || t == FKST_WASTE) {
        m *= 0.9f + (hc < 240.0f ? hc : 240.0f) / 800.0f;
    }
    if (t == FKST_MOUNTAIN && hc > 190.0f) {
        c[0] = 228; /* snow on the peaks */
        c[1] = 228;
        c[2] = 232;
    }
    for (i = 0; i < 3; i++) {
        int v = (int)((float)c[i] * m);

        rgb[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}

/* ---- the minimap ------------------------------------------------------------------------------------------------------------ */

static uint16_t rgb565(const uint8_t* c)
{
    return (uint16_t)(((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3));
}

static void from565(uint16_t v, int out[3])
{
    out[0] = ((v >> 11) & 31) * 255 / 31;
    out[1] = ((v >> 5) & 63) * 255 / 63;
    out[2] = (v & 31) * 255 / 31;
}

static void put16(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* One 4 x 4 DXT1 block in the GameCube's order (big-endian colours, two bits a pixel from the high bits). */
static void cmpr_block(const uint8_t px[16][3], uint8_t out[8])
{
    int i, lo = 0, hi = 0, r;
    float lmin = 1e9f, lmax = -1e9f;
    uint16_t c0, c1;
    int pal[4][3];

    for (i = 0; i < 16; i++) {
        float l = 0.3f * px[i][0] + 0.59f * px[i][1] + 0.11f * px[i][2];

        if (l > lmax) {
            lmax = l;
            hi = i;
        }
        if (l < lmin) {
            lmin = l;
            lo = i;
        }
    }
    c0 = rgb565(px[hi]);
    c1 = rgb565(px[lo]);
    if (c0 < c1) {
        uint16_t t = c0;

        c0 = c1;
        c1 = t;
    }
    put16(out, c0);
    put16(out + 2, c1);
    if (c0 == c1) {
        memset(out + 4, 0, 4); /* one colour: index 0 everywhere */
        return;
    }
    from565(c0, pal[0]);
    from565(c1, pal[1]);
    for (i = 0; i < 3; i++) {
        pal[2][i] = (2 * pal[0][i] + pal[1][i]) / 3;
        pal[3][i] = (pal[0][i] + 2 * pal[1][i]) / 3;
    }
    for (r = 0; r < 4; r++) {
        int byte = 0, c;

        for (c = 0; c < 4; c++) {
            const uint8_t* p = px[r * 4 + c];
            int best = 0, bd = 1 << 30, k;

            for (k = 0; k < 4; k++) {
                int d = (p[0] - pal[k][0]) * (p[0] - pal[k][0]) + (p[1] - pal[k][1]) * (p[1] - pal[k][1]) + (p[2] - pal[k][2]) * (p[2] - pal[k][2]);

                if (d < bd) {
                    bd = d;
                    best = k;
                }
            }
            byte |= best << (6 - 2 * c);
        }
        out[4 + r] = (uint8_t)byte;
    }
}

void fkst_cmpr_image(const uint8_t* rgb, int w, int h, uint8_t* out)
{
    int bx, by, sb;

    for (by = 0; by < h; by += 8) {
        for (bx = 0; bx < w; bx += 8) {
            for (sb = 0; sb < 4; sb++) {
                uint8_t px[16][3];
                int sx = bx + (sb & 1) * 4, sy = by + (sb >> 1) * 4, r, c;

                for (r = 0; r < 4; r++) {
                    for (c = 0; c < 4; c++) {
                        int x = sx + c < w ? sx + c : w - 1, y = sy + r < h ? sy + r : h - 1;

                        memcpy(px[r * 4 + c], rgb + ((size_t)y * (size_t)w + (size_t)x) * 3, 3);
                    }
                }
                cmpr_block(px, out);
                out += 8;
            }
        }
    }
}

void fkst_minimap(const FkstStage* s, uint8_t out[FKST_MINIMAP_SIZE])
{
    static uint8_t img[96][96][3];
    int x, z;

    memset(img, 0, sizeof(img));
    for (z = 0; z < FKST_CELLS; z++) {
        for (x = 0; x < FKST_CELLS; x++) {
            fkst_cell_colour(s, x, z, img[z][x]); /* pixel row = the cell row in z, column = x (as the disc's minimaps) */
        }
    }
    fkst_minimap_from(&img[0][0][0], out);
}

void fkst_minimap_from(const uint8_t* rgb96, uint8_t out[FKST_MINIMAP_SIZE])
{
    uint8_t* d = out + 0x40;
    int bx, by, sb;
    union {
        float f;
        uint32_t u;
    } zero = { 0.0f };
    const uint8_t(*img)[96][3] = (const uint8_t(*)[96][3])rgb96;

    memset(out, 0, FKST_MINIMAP_SIZE);
    put32(out, 0x0020AF30);
    put32(out + 4, 1);
    put32(out + 8, 0xC);
    put32(out + 0xC, 0x14);
    put32(out + 0x10, 0);
    put16(out + 0x14, FKST_CELLS);
    put16(out + 0x16, FKST_CELLS);
    put32(out + 0x18, 14); /* GX_TF_CMPR */
    put32(out + 0x1C, 0x40);
    put32(out + 0x20, 0);
    put32(out + 0x24, 0);
    put32(out + 0x28, 1);
    put32(out + 0x2C, 1);
    put32(out + 0x30, zero.u);
    for (by = 0; by < 96; by += 8) {
        for (bx = 0; bx < 96; bx += 8) {
            for (sb = 0; sb < 4; sb++) {
                uint8_t px[16][3];
                int sx = bx + (sb & 1) * 4, sy = by + (sb >> 1) * 4, r, c;

                for (r = 0; r < 4; r++) {
                    for (c = 0; c < 4; c++) {
                        memcpy(px[r * 4 + c], img[sy + r][sx + c], 3);
                    }
                }
                cmpr_block(px, d);
                d += 8;
            }
        }
    }
}

/* ---- the archive writer ----------------------------------------------------------------------------------------------------- */

typedef struct Hsd {
    FkstBuf d;
    uint32_t* rel;
    int nrel, caprel;
} Hsd;

static void hsd_reserve(Hsd* w, size_t n)
{
    if (w->d.n + n > w->d.cap) {
        size_t c = w->d.cap ? w->d.cap : 65536;

        while (c < w->d.n + n) {
            c *= 2;
        }
        w->d.p = (uint8_t*)realloc(w->d.p, c);
        if (w->d.p == NULL) {
            abort();
        }
        w->d.cap = c;
    }
}

static void hsd_align(Hsd* w, size_t a)
{
    while (w->d.n % a) {
        hsd_reserve(w, 1);
        w->d.p[w->d.n++] = 0;
    }
}

/* n zero bytes at an aligned offset; returns the offset */
static uint32_t hsd_alloc(Hsd* w, size_t n, size_t align)
{
    uint32_t o;

    hsd_align(w, align);
    hsd_reserve(w, n);
    o = (uint32_t)w->d.n;
    memset(w->d.p + o, 0, n);
    w->d.n += n;
    return o;
}

static void hsd_u32(Hsd* w, uint32_t at, uint32_t v)
{
    put32(w->d.p + at, v);
}

static void hsd_f32(Hsd* w, uint32_t at, float f)
{
    uint32_t u;

    memcpy(&u, &f, 4);
    put32(w->d.p + at, u);
}

/* a pointer field: its value (a data offset; 0xFFFFFFFF = NULL, not relocated) */
static void hsd_ptr(Hsd* w, uint32_t at, uint32_t target)
{
    if (target == 0xFFFFFFFFu) {
        return;
    }
    put32(w->d.p + at, target);
    if (w->nrel == w->caprel) {
        w->caprel = w->caprel ? w->caprel * 2 : 64;
        w->rel = (uint32_t*)realloc(w->rel, sizeof(uint32_t) * (size_t)w->caprel);
        if (w->rel == NULL) {
            abort();
        }
    }
    w->rel[w->nrel++] = at;
}

static int cmp_u32(const void* a, const void* b)
{
    uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;

    return x < y ? -1 : x > y;
}

static void hsd_finish(Hsd* w, uint32_t scene_data, FkstBuf* out)
{
    static const char strings[] = "scene_data";
    int i, n = 0;
    uint32_t data_n, size;
    uint8_t* p;

    hsd_align(w, 4);
    data_n = (uint32_t)w->d.n;
    qsort(w->rel, (size_t)w->nrel, sizeof(uint32_t), cmp_u32);
    for (i = 0; i < w->nrel; i++) { /* unique */
        if (i == 0 || w->rel[i] != w->rel[i - 1]) {
            w->rel[n++] = w->rel[i];
        }
    }
    size = 0x20 + data_n + 4u * (uint32_t)n + 8 + (uint32_t)sizeof(strings);
    out->p = (uint8_t*)calloc(1, size);
    out->n = out->cap = size;
    p = out->p;
    put32(p, size);
    put32(p + 4, data_n);
    put32(p + 8, (uint32_t)n);
    put32(p + 12, 1);
    put32(p + 16, 0);
    memcpy(p + 0x20, w->d.p, data_n);
    p += 0x20 + data_n;
    for (i = 0; i < n; i++) {
        put32(p, w->rel[i]);
        p += 4;
    }
    put32(p, scene_data);
    put32(p + 4, 0);
    memcpy(p + 8, strings, sizeof(strings));
    free(w->d.p);
    free(w->rel);
    memset(w, 0, sizeof(*w));
}

/* ---- geometry --------------------------------------------------------------------------------------------------------------- */

enum { GX_VA_POS = 9, GX_VA_NRM = 10, GX_VA_CLR0 = 11, GX_INDEX16 = 3, GX_F32 = 4, GX_RGBA8 = 5, GX_QUADS = 0x80, GX_TRIANGLES = 0x90 };

typedef struct Mesh {
    float* pos;  /* xyz */
    int npos, cappos;
    float* nrm;
    int nnrm, capnrm;
    uint8_t* col; /* rgba */
    int ncol, capcol;
    uint16_t* idx; /* (pos, nrm, col) per vertex */
    int nidx, capidx;
    int prim;
} Mesh;

static void* grow(void* p, int* cap, int need, size_t elem)
{
    if (need > *cap) {
        int c = *cap ? *cap : 256;

        while (c < need) {
            c *= 2;
        }
        p = realloc(p, (size_t)c * elem);
        if (p == NULL) {
            abort();
        }
        *cap = c;
    }
    return p;
}

static int mesh_pos(Mesh* m, float x, float y, float z)
{
    m->pos = (float*)grow(m->pos, &m->cappos, (m->npos + 1) * 3, sizeof(float));
    m->pos[m->npos * 3] = x;
    m->pos[m->npos * 3 + 1] = y;
    m->pos[m->npos * 3 + 2] = z;
    return m->npos++;
}

static int mesh_nrm(Mesh* m, float x, float y, float z)
{
    float l = sqrtf(x * x + y * y + z * z);

    if (l == 0) {
        l = 1;
    }
    m->nrm = (float*)grow(m->nrm, &m->capnrm, (m->nnrm + 1) * 3, sizeof(float));
    m->nrm[m->nnrm * 3] = x / l;
    m->nrm[m->nnrm * 3 + 1] = y / l;
    m->nrm[m->nnrm * 3 + 2] = z / l;
    return m->nnrm++;
}

static int mesh_col(Mesh* m, int r, int g, int b)
{
    m->col = (uint8_t*)grow(m->col, &m->capcol, (m->ncol + 1) * 4, 1);
    m->col[m->ncol * 4] = (uint8_t)r;
    m->col[m->ncol * 4 + 1] = (uint8_t)g;
    m->col[m->ncol * 4 + 2] = (uint8_t)b;
    m->col[m->ncol * 4 + 3] = 255;
    return m->ncol++;
}

static void mesh_vert(Mesh* m, int p, int n, int c)
{
    m->idx = (uint16_t*)grow(m->idx, &m->capidx, (m->nidx + 1) * 3, sizeof(uint16_t));
    m->idx[m->nidx * 3] = (uint16_t)p;
    m->idx[m->nidx * 3 + 1] = (uint16_t)n;
    m->idx[m->nidx * 3 + 2] = (uint16_t)c;
    m->nidx++;
}

static void mesh_free(Mesh* m)
{
    free(m->pos);
    free(m->nrm);
    free(m->col);
    free(m->idx);
    memset(m, 0, sizeof(*m));
}

/* Writes a PObj (and its arrays, display list and vertex descriptors); returns its offset. */
static uint32_t write_pobj(Hsd* w, const Mesh* m, uint32_t next)
{
    uint32_t pos, nrm, clr, disp, vd, po;
    int i, per = m->prim == GX_QUADS ? 4 : 3, chunk = 0xFFF0 - (0xFFF0 % per), k;
    size_t dl_n = 0, at;
    static const int attr[3] = { GX_VA_POS, GX_VA_NRM, GX_VA_CLR0 }, cnt[3] = { 1, 0, 1 }, comp[3] = { GX_F32, GX_F32, GX_RGBA8 },
                     stride[3] = { 12, 12, 4 };
    uint32_t arr[3];

    pos = hsd_alloc(w, (size_t)m->npos * 12, 32);
    for (i = 0; i < m->npos * 3; i++) {
        hsd_f32(w, pos + 4u * (uint32_t)i, m->pos[i]);
    }
    nrm = hsd_alloc(w, (size_t)m->nnrm * 12, 32);
    for (i = 0; i < m->nnrm * 3; i++) {
        hsd_f32(w, nrm + 4u * (uint32_t)i, m->nrm[i]);
    }
    clr = hsd_alloc(w, (size_t)m->ncol * 4, 32);
    memcpy(w->d.p + clr, m->col, (size_t)m->ncol * 4);
    for (k = 0; k < m->nidx; k += chunk) {
        dl_n += 3 + 6 * (size_t)(m->nidx - k < chunk ? m->nidx - k : chunk);
    }
    dl_n = (dl_n + 31) & ~(size_t)31;
    disp = hsd_alloc(w, dl_n, 32);
    at = disp;
    for (k = 0; k < m->nidx; k += chunk) {
        int c = m->nidx - k < chunk ? m->nidx - k : chunk, v;

        w->d.p[at] = (uint8_t)m->prim;
        put16(w->d.p + at + 1, (uint32_t)c);
        at += 3;
        for (v = 0; v < c; v++) {
            put16(w->d.p + at, m->idx[(k + v) * 3]);
            put16(w->d.p + at + 2, m->idx[(k + v) * 3 + 1]);
            put16(w->d.p + at + 4, m->idx[(k + v) * 3 + 2]);
            at += 6;
        }
    }
    arr[0] = pos;
    arr[1] = nrm;
    arr[2] = clr;
    vd = hsd_alloc(w, 4 * 0x18, 4);
    for (i = 0; i < 3; i++) {
        uint32_t o = vd + 0x18u * (uint32_t)i;

        hsd_u32(w, o, (uint32_t)attr[i]);
        hsd_u32(w, o + 4, GX_INDEX16);
        hsd_u32(w, o + 8, (uint32_t)cnt[i]);
        hsd_u32(w, o + 12, (uint32_t)comp[i]);
        put16(w->d.p + o + 0x12, (uint32_t)stride[i]);
        hsd_ptr(w, o + 0x14, arr[i]);
    }
    hsd_u32(w, vd + 0x18 * 3, 0xFF); /* GX_VA_NULL */
    po = hsd_alloc(w, 0x18, 4);
    hsd_ptr(w, po + 4, next);
    hsd_ptr(w, po + 8, vd);
    put16(w->d.p + po + 0x0E, (uint32_t)(dl_n / 32));
    hsd_ptr(w, po + 0x10, disp);
    return po;
}

enum { JOBJ_LIGHTING = 0x80, JOBJ_OPA = 0x40000, JOBJ_ROOT_OPA = 0x10000000 };
enum { RENDER_DIFFUSE = 0x4, RENDER_VERTEX = 0x2, RENDER_ALPHA_MAT = 0x2000 };

/* One joint with one DObj over the meshes (a lit material whose diffuse colour comes from the vertices; `ambient` its ambient grey). */
static void write_archive(Mesh* meshes, int n, int ambient, FkstBuf* out)
{
    Hsd w;
    uint32_t next = 0xFFFFFFFFu, mat, mobj, dobj, joint, mset, models, sd;
    int i;

    memset(&w, 0, sizeof(w));
    for (i = n - 1; i >= 0; i--) {
        if (meshes[i].nidx > 0) {
            next = write_pobj(&w, &meshes[i], next);
        }
    }
    mat = hsd_alloc(&w, 0x14, 4);
    put32(w.d.p + mat, (uint32_t)ambient << 24 | (uint32_t)ambient << 16 | (uint32_t)ambient << 8 | 0xFF);
    put32(w.d.p + mat + 4, 0xFFFFFFFFu);
    put32(w.d.p + mat + 8, 0xFFFFFFFFu);
    hsd_f32(&w, mat + 12, 1.0f);
    hsd_f32(&w, mat + 16, 50.0f);
    mobj = hsd_alloc(&w, 0x18, 4);
    hsd_u32(&w, mobj + 4, RENDER_DIFFUSE | RENDER_VERTEX | RENDER_ALPHA_MAT);
    hsd_ptr(&w, mobj + 0x0C, mat);
    dobj = hsd_alloc(&w, 0x10, 4);
    hsd_ptr(&w, dobj + 8, mobj);
    hsd_ptr(&w, dobj + 0x0C, next);
    joint = hsd_alloc(&w, 0x40, 4);
    hsd_u32(&w, joint + 4, JOBJ_ROOT_OPA | JOBJ_OPA | JOBJ_LIGHTING);
    hsd_ptr(&w, joint + 0x10, dobj);
    hsd_f32(&w, joint + 0x20, 1.0f);
    hsd_f32(&w, joint + 0x24, 1.0f);
    hsd_f32(&w, joint + 0x28, 1.0f);
    mset = hsd_alloc(&w, 0x10, 4);
    hsd_ptr(&w, mset, joint);
    models = hsd_alloc(&w, 8, 4);
    hsd_ptr(&w, models, mset);
    sd = hsd_alloc(&w, 0x10, 4);
    hsd_ptr(&w, sd, models);
    hsd_finish(&w, sd, out);
}

/* the five visible faces of a box (top and four sides) as quads: corners top 0-1-5-4 at y1, bottom 3-2-6-7 at y0 */
static const float k_face_n[5][3] = { { 0, 1, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 0, 1 }, { -1, 0, 0 } };
static const int k_face_q[5][4] = { { 0, 4, 5, 1 }, { 0, 1, 2, 3 }, { 1, 5, 6, 2 }, { 5, 4, 7, 6 }, { 4, 0, 3, 7 } };

static void add_box(Mesh* m, float x0, float x1, float y0, float y1, float z0, float z1, int top, int side)
{
    int b = m->npos, f, k;

    mesh_pos(m, x0, y1, z0);
    mesh_pos(m, x1, y1, z0);
    mesh_pos(m, x1, y0, z0);
    mesh_pos(m, x0, y0, z0);
    mesh_pos(m, x0, y1, z1);
    mesh_pos(m, x1, y1, z1);
    mesh_pos(m, x1, y0, z1);
    mesh_pos(m, x0, y0, z1);
    for (f = 0; f < 5; f++) {
        for (k = 0; k < 4; k++) {
            mesh_vert(m, b + k_face_q[f][k], f, f == 0 ? top : side);
        }
    }
}

static void box_mesh_init(Mesh* m, const uint8_t top[3], const uint8_t side[3])
{
    int f;

    memset(m, 0, sizeof(*m));
    m->prim = GX_QUADS;
    for (f = 0; f < 5; f++) {
        mesh_nrm(m, k_face_n[f][0], k_face_n[f][1], k_face_n[f][2]);
    }
    mesh_col(m, top[0], top[1], top[2]);
    mesh_col(m, side[0], side[1], side[2]);
}

/* a four-sided pyramid (a tree, a roof): colour index ci at the base, ci + 1 at the tip */
static void add_pyramid(Mesh* m, float cx, float cz, float half, float y0, float y1, int ci)
{
    int b = m->npos, k;
    static const int e[4][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 } };

    mesh_pos(m, cx - half, y0, cz - half);
    mesh_pos(m, cx + half, y0, cz - half);
    mesh_pos(m, cx + half, y0, cz + half);
    mesh_pos(m, cx - half, y0, cz + half);
    mesh_pos(m, cx, y1, cz);
    for (k = 0; k < 4; k++) {
        const float* pa = &m->pos[(b + e[k][0]) * 3];
        const float* pc = &m->pos[(b + e[k][1]) * 3];
        const float* pt = &m->pos[(b + 4) * 3];
        float u[3] = { pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2] }, v[3] = { pt[0] - pa[0], pt[1] - pa[1], pt[2] - pa[2] };
        float n[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
        int ni;

        if (n[1] < 0) {
            n[0] = -n[0];
            n[1] = -n[1];
            n[2] = -n[2];
        }
        ni = mesh_nrm(m, n[0], n[1], n[2]);
        mesh_vert(m, b + e[k][0], ni, ci);
        mesh_vert(m, b + e[k][1], ni, ci);
        mesh_vert(m, b + 4, ni, ci + 1);
    }
}

static void gen_ground(const FkstStage* s, FkstBuf* out)
{
    Mesh m[3];
    int gx, gz, cx, cz;
    static const uint8_t wall_top[3] = { 150, 144, 134 }, wall_side[3] = { 108, 102, 96 };

    memset(m, 0, sizeof(m));
    /* the height field: positions and normals per vertex, a colour per cell (model units: the map scales the slot by 2) */
    m[0].prim = GX_QUADS;
    for (gz = 0; gz < FKST_VERTS; gz++) {
        for (gx = 0; gx < FKST_VERTS; gx++) {
            int xa = gx > 0 ? gx - 1 : 0, xb = gx < 90 ? gx + 1 : 90, za = gz > 0 ? gz - 1 : 0, zb = gz < 90 ? gz + 1 : 90;
            float sx = (s->h[gz][xb] - s->h[gz][xa]) / (FKST_CELL * (float)(xb - xa));
            float sz = (s->h[zb][gx] - s->h[za][gx]) / (FKST_CELL * (float)(zb - za));

            mesh_pos(&m[0], fkst_world(gx) / 2.0f, s->h[gz][gx] / 2.0f, fkst_world(gz) / 2.0f);
            mesh_nrm(&m[0], -sx, 1.0f, -sz);
        }
    }
    for (cz = 0; cz < FKST_CELLS; cz++) {
        for (cx = 0; cx < FKST_CELLS; cx++) {
            uint8_t c[3];
            int ci, k;
            static const int q[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };

            fkst_cell_colour(s, cx, cz, c);
            ci = mesh_col(&m[0], c[0], c[1], c[2]);
            /* (gx, gz) first and (gx+1, gz+1) third: the quad's diagonal is the one the game interpolates its heights over */
            for (k = 0; k < 4; k++) {
                int v = (cz + q[k][1]) * FKST_VERTS + cx + q[k][0];

                mesh_vert(&m[0], v, v, ci);
            }
        }
    }
    box_mesh_init(&m[1], wall_top, wall_side);
    memset(&m[2], 0, sizeof(m[2]));
    m[2].prim = GX_TRIANGLES;
    mesh_col(&m[2], 30, 74, 30);
    mesh_col(&m[2], 70, 128, 56);
    for (cz = 0; cz < FKST_CELLS; cz++) {
        for (cx = 0; cx < FKST_CELLS; cx++) {
            float x0 = fkst_world(cx) / 2.0f, z0 = fkst_world(cz) / 2.0f;
            float a = s->h[cz][cx], b = s->h[cz][cx + 1], c = s->h[cz + 1][cx], d = s->h[cz + 1][cx + 1];
            float top = fmaxf(fmaxf(a, b), fmaxf(c, d)) / 2.0f, low = fminf(fminf(a, b), fminf(c, d)) / 2.0f;

            if (s->ids[cz][cx] == FKST_WALL) {
                add_box(&m[1], x0, x0 + 16.0f, low - 2.0f, top + 22.0f, z0, z0 + 16.0f, 0, 1);
            } else if (s->trees && s->ids[cz][cx] == FKST_FOREST && hash01(cx, cz, s->seed + 7) < 0.8f) {
                float jx = (hash01(cx, cz, s->seed + 1) - 0.5f) * 6.0f, jz = (hash01(cx, cz, s->seed + 2) - 0.5f) * 6.0f;
                float tall = 14.0f + 8.0f * hash01(cx, cz, s->seed + 3);

                add_pyramid(&m[2], x0 + 8.0f + jx, z0 + 8.0f + jz, 5.0f, low, low + tall, 0);
            }
        }
    }
    write_archive(m, 3, 0x80, out);
    mesh_free(&m[0]);
    mesh_free(&m[1]);
    mesh_free(&m[2]);
}

static void gen_fort(float size, FkstBuf* out)
{
    Mesh m[2];
    static const uint8_t top[3] = { 196, 186, 164 }, side[3] = { 150, 140, 122 };
    float s = size, t = 0.12f * s, hgt = 0.35f * s, k = 0.38f * s;
    int sx, sz;

    box_mesh_init(&m[0], top, side);
    add_box(&m[0], -s, s, -2.0f, hgt, -s, -s + t, 0, 1);
    add_box(&m[0], -s, s, -2.0f, hgt, s - t, s, 0, 1);
    add_box(&m[0], -s, -s + t, -2.0f, hgt, -s, s, 0, 1);
    add_box(&m[0], s - t, s, -2.0f, hgt, -s, s, 0, 1);
    for (sx = -1; sx <= 1; sx += 2) {
        for (sz = -1; sz <= 1; sz += 2) {
            float c = 0.18f * s;

            add_box(&m[0], sx * s - c, sx * s + c, -2.0f, hgt * 1.6f, sz * s - c, sz * s + c, 0, 1);
        }
    }
    add_box(&m[0], -k, k, -2.0f, hgt * 2.2f, -k, k, 0, 1);
    memset(&m[1], 0, sizeof(m[1]));
    m[1].prim = GX_TRIANGLES;
    mesh_col(&m[1], 140, 52, 36);
    mesh_col(&m[1], 186, 82, 54);
    add_pyramid(&m[1], 0.0f, 0.0f, k * 1.15f, hgt * 2.2f, hgt * 3.4f, 0);
    for (sx = -1; sx <= 1; sx += 2) {
        for (sz = -1; sz <= 1; sz += 2) {
            add_pyramid(&m[1], sx * s, sz * s, 0.24f * s, hgt * 1.6f, hgt * 2.3f, 0);
        }
    }
    write_archive(m, 2, 0x80, out);
    mesh_free(&m[0]);
    mesh_free(&m[1]);
}

static void gen_sky(FkstBuf* out)
{
    Mesh m;
    int rings = 10, segs = 24, r, sg;

    memset(&m, 0, sizeof(m));
    m.prim = GX_QUADS;
    for (r = 0; r <= rings; r++) {
        double a = -0.7 + (double)r / rings * (M_PI / 2 + 0.7); /* from below the horizon (the view past the map's edge looks down) to the zenith */
        float y = (float)(-300.0 + 1700.0 * sin(a)), rad = (float)(3600.0 * cos(a) + 1.0);
        double t = (a > 0 ? a : 0) / (M_PI / 2);

        for (sg = 0; sg < segs; sg++) {
            double b = (double)sg / segs * 2 * M_PI;

            mesh_pos(&m, rad * (float)cos(b), y, rad * (float)sin(b));
            mesh_nrm(&m, (float)(-cos(b) * cos(a)), (float)-sin(a), (float)(-sin(b) * cos(a)));
        }
        mesh_col(&m, (int)(236 - 116 * t), (int)(242 - 72 * t), (int)(252 - 16 * t));
    }
    for (r = 0; r < rings; r++) {
        for (sg = 0; sg < segs; sg++) {
            int a0 = r * segs + sg, a1 = r * segs + (sg + 1) % segs, b0 = a0 + segs, b1 = a1 + segs;

            mesh_vert(&m, a0, a0, r);
            mesh_vert(&m, b0, b0, r + 1);
            mesh_vert(&m, b1, b1, r + 1);
            mesh_vert(&m, a1, a1, r);
        }
    }
    write_archive(&m, 1, 0xFF, out);
    mesh_free(&m);
}

int fkst_gen_archive(const FkstStage* s, int gen, FkstBuf* out)
{
    memset(out, 0, sizeof(*out));
    switch (gen) {
    case FKST_GEN_GROUND:
        gen_ground(s, out);
        break;
    case FKST_GEN_SKY:
        gen_sky(out);
        break;
    case FKST_GEN_FORT_LARGE:
        gen_fort(44.0f, out);
        break;
    case FKST_GEN_FORT_SMALL:
    case FKST_GEN_FORT_AUTO:
        gen_fort(28.0f, out);
        break;
    default:
        return 0;
    }
    return out->p != NULL;
}

/* ---- the sample landscape ---------------------------------------------------------------------------------------------------- */

static float dist_seg(float px, float pz, const float* a, const float* b)
{
    float dx = b[0] - a[0], dz = b[1] - a[1];
    float t = ((px - a[0]) * dx + (pz - a[1]) * dz) / (dx * dx + dz * dz);

    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - (a[0] + t * dx), pz - (a[1] + t * dz));
}

static float river_x(float z)
{
    return 40.0f + 110.0f * sinf(z / 330.0f) - 0.06f * z;
}

static const float k_road[6][2] = { { -900, 900 }, { -420, 520 }, { 60, 180 }, { 470, -160 }, { 670, -500 }, { 900, -900 } };
static const float k_branch1[3][2] = { { -420, 520 }, { -640, -60 }, { -780, -620 } };
static const float k_branch2[3][2] = { { 60, 180 }, { 420, 520 }, { 720, 760 } };
static const float k_bases[4][4] = { { 900, -900, 13, 5 }, { -900, 900, 13, 5 }, { -780, -620, 8, 3 }, { 720, 760, 8, 6 } };

static float road_dist(float x, float z)
{
    float d = 1e9f;
    int i;

    for (i = 0; i < 5; i++) {
        d = fminf(d, dist_seg(x, z, k_road[i], k_road[i + 1]));
    }
    for (i = 0; i < 2; i++) {
        d = fminf(d, dist_seg(x, z, k_branch1[i], k_branch1[i + 1]));
        d = fminf(d, dist_seg(x, z, k_branch2[i], k_branch2[i + 1]));
    }
    return d;
}

void fkst_init_sample(FkstStage* st, int id, int seed)
{
    float sd = (float)seed * 0.37f;
    int gx, gz, cx, cz, i;

    fkst_init_blank(st, id);
    st->seed = seed;
    for (gz = 0; gz < FKST_VERTS; gz++) {
        for (gx = 0; gx < FKST_VERTS; gx++) {
            float x = fkst_world(gx), z = fkst_world(gz), d;
            float v = 16.0f * sinf(x / 170.0f + sd) * cosf(z / 210.0f - sd) + 9.0f * sinf((x + z) / 260.0f + 2 * sd);

            v += 230.0f * expf(-((x + 320) * (x + 320) + (z + 920) * (z + 920)) / (2 * 250.0f * 250.0f));
            v += 150.0f * expf(-((x + 860) * (x + 860) + (z + 1180) * (z + 1180)) / (2 * 200.0f * 200.0f));
            v += 80.0f * expf(-((x - 260) * (x - 260) + (z - 1080) * (z - 1080)) / (2 * 240.0f * 240.0f));
            d = fabsf(x - river_x(z)); /* the river valley */
            if (d < 160.0f) {
                v = -4.0f + (v + 4.0f) * smoothstep01((d - 40.0f) / 120.0f);
            }
            st->h[gz][gx] = v;
        }
    }
    for (i = 0; i < 4; i++) { /* flat ground at the bases */
        float bx = k_bases[i][0], bz = k_bases[i][1];
        int bcx = (int)((bx - FKST_ORIGIN) / FKST_CELL), bcz = (int)((bz - FKST_ORIGIN) / FKST_CELL);
        float h0 = fmaxf(st->h[bcz][bcx], 2.0f);

        for (gz = 0; gz < FKST_VERTS; gz++) {
            for (gx = 0; gx < FKST_VERTS; gx++) {
                float d = hypotf(fkst_world(gx) - bx, fkst_world(gz) - bz);

                if (d < 260.0f) {
                    st->h[gz][gx] = h0 + (st->h[gz][gx] - h0) * smoothstep01((d - 150.0f) / 110.0f);
                }
            }
        }
    }
    for (gz = 0; gz < FKST_VERTS; gz++) { /* the roads, with a bridge over the river */
        for (gx = 0; gx < FKST_VERTS; gx++) {
            float x = fkst_world(gx), z = fkst_world(gz), d = road_dist(x, z), h = st->h[gz][gx];

            if (d < 90.0f) {
                int river = fabsf(x - river_x(z)) < 60.0f;
                float flat = river ? fmaxf(h, 3.0f) : fminf(h, 40.0f);

                st->h[gz][gx] = flat + (h - flat) * smoothstep01((d - 30.0f) / 60.0f);
            }
        }
    }
    for (cz = 0; cz < FKST_CELLS; cz++) {
        for (cx = 0; cx < FKST_CELLS; cx++) {
            float x = fkst_world(cx) + 16.0f, z = fkst_world(cz) + 16.0f;
            float hc = (st->h[cz][cx] + st->h[cz][cx + 1] + st->h[cz + 1][cx] + st->h[cz + 1][cx + 1]) / 4.0f;
            int t = FKST_FIELD, near_base = 0;

            for (i = 0; i < 4; i++) {
                near_base |= hypotf(x - k_bases[i][0], z - k_bases[i][1]) < 150.0f;
            }
            if (hc > 120.0f) {
                t = FKST_MOUNTAIN;
            } else if (hc > 64.0f) {
                t = FKST_FIELD; /* stage 3's tiles join the mountain to field only */
            } else {
                float f = sinf(x / 95.0f + 1.3f + sd) * cosf(z / 115.0f - 0.7f) + 0.55f * sinf(x / 47.0f - sd) * sinf(z / 53.0f + sd);

                if (f > 0.62f || hypotf(x - 560.0f, z - 260.0f) < 170.0f || hypotf(x + 300.0f, z - 1100.0f) < 140.0f) {
                    t = FKST_FOREST;
                }
            }
            if (fabsf(x - river_x(z)) < 48.0f) {
                t = FKST_RIVER;
            }
            if (road_dist(x, z) < 26.0f) {
                t = FKST_ROAD;
            }
            if (near_base) {
                t = FKST_FIELD;
            }
            /* the walled compound round the enemy headquarters: a south wall with a gate and a west wall */
            if ((fabsf(z + 500.0f) <= 16.0f && x >= 284.0f && !(x >= 608.0f && x <= 736.0f)) || (fabsf(x - 300.0f) <= 16.0f && z <= -484.0f)) {
                t = FKST_WALL;
            }
            st->ids[cz][cx] = (uint8_t)t;
        }
    }
    for (i = 0; i < FKST_BASES; i++) {
        memset(&st->base[i], 0, sizeof(st->base[i]));
        st->base[i].radius = 8;
        st->base[i].type = 3;
    }
    for (i = 0; i < 4; i++) {
        st->base[i].used = 1;
        st->base[i].x = k_bases[i][0];
        st->base[i].z = k_bases[i][1];
        st->base[i].radius = (int)k_bases[i][2];
        st->base[i].type = (int)k_bases[i][3];
    }
    fkst_carve_rivers(st); /* the river in a bed below its banks, as the game's rivers lie */
}
