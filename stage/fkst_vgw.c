/*
 * fkst_vg: the forest, river, sea and surf pieces of a vanilla-style ground (fkst_vg.h). Each is made the way the game's own pieces of
 * that role are (vanilla-ground.md, "The forest piece" and "Water"): its mesh from the stage's terrain, its game piece's textures by
 * reference, that piece's materials and texture settings, and its material animations decoded from the disc and written again.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fkst_vg_priv.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void say(char* why, size_t n, const char* fmt, ...)
{
    va_list ap;

    if (why == NULL || n == 0) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(why, n, fmt, ap);
    va_end(ap);
}

typedef struct FBuf {
    float* v;
    size_t n, cap;
} FBuf;

static void fb_put(FBuf* b, float x)
{
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 4096;
        b->v = (float*)realloc(b->v, sizeof(float) * b->cap);
        if (b->v == NULL) {
            abort();
        }
    }
    b->v[b->n++] = x;
}

typedef struct IBuf {
    uint16_t* v;
    size_t n, cap;
} IBuf;

static void ib_put(IBuf* b, int x)
{
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 4096;
        b->v = (uint16_t*)realloc(b->v, sizeof(uint16_t) * b->cap);
        if (b->v == NULL) {
            abort();
        }
    }
    b->v[b->n++] = (uint16_t)x;
}

static void finish(FkstHsdW* w, uint32_t sd, FkstBuf* out)
{
    uint8_t* b;
    size_t n;

    hw_finish(w, sd, &b, &n);
    out->p = b, out->n = n, out->cap = n;
    hw_free(w);
}

/* the texture animations of a source mesh, renumbered as mesh `as` */
static int source_anims(const VgPiece* p, int mesh, int as, FkstTexAnim* out, int max)
{
    FkstTexAnim all[16];
    int n = fkst_arc_texanims(&p->a, all, 16), i, k = 0;

    for (i = 0; i < n && k < max; i++) {
        if (all[i].mesh == mesh) {
            out[k] = all[i];
            out[k].mesh = as;
            k++;
        }
    }
    return k;
}

/* a quad's corners in the order whose faces look up (the game's ground: SE, SW, NW, NE) */
static void put_quad(IBuf* q, const float* pos, const int v[4], int stride_attrs, const int extra[4][4], int n_extra)
{
    const float* a = pos + 3 * v[0];
    const float* b = pos + 3 * v[1];
    const float* c = pos + 3 * v[2];
    float ux = b[0] - a[0], uz = b[2] - a[2], vx = c[0] - b[0], vz = c[2] - b[2];
    int order[4] = { 0, 1, 2, 3 }, k, e;

    if (uz * vx - ux * vz > 0.0f) {
        order[1] = 3, order[3] = 1;
    }
    for (k = 0; k < 4; k++) {
        int i = order[k];

        ib_put(q, v[i]);
        ib_put(q, 0); /* the one normal */
        for (e = 0; e < n_extra; e++) {
            ib_put(q, extra[i][e]);
        }
    }
    (void)stride_attrs;
}

#define FOREST_LEVEL 0.57f

/* ---- the forest -------------------------------------------------------------------------------------------------------------- */

typedef struct ForestCtx {
    const FkstStage* s;
    float f[FKST_VERTS][FKST_VERTS];
    int cix[FKST_VERTS * FKST_VERTS];
    int hix[FKST_VERTS * FKST_VERTS], vix[FKST_VERTS * FKST_VERTS];
    FBuf pos;
} ForestCtx;

static int f_corner(ForestCtx* fx, int r, int c)
{
    int k = r * FKST_VERTS + c;

    if (fx->cix[k] < 0) {
        float g = (fx->f[r][c] - FOREST_LEVEL) * 4.0f;

        g = g < 0 ? 0 : g > 1 ? 1 : g;
        fx->cix[k] = (int)(fx->pos.n / 3);
        fb_put(&fx->pos, -720.0f + 16.0f * (float)c);
        fb_put(&fx->pos, fx->s->h[r][c] / 2.0f + 2.0f + 6.0f * g);
        fb_put(&fx->pos, -720.0f + 16.0f * (float)r);
    }
    return fx->cix[k];
}

static int f_cross(ForestCtx* fx, int r1, int c1, int r2, int c2)
{
    int* slot;
    float t, r, c, hh;

    if (r1 > r2 || (r1 == r2 && c1 > c2)) {
        int tr = r1, tc = c1;

        r1 = r2, c1 = c2, r2 = tr, c2 = tc;
    }
    slot = r1 == r2 ? &fx->hix[r1 * FKST_VERTS + c1] : &fx->vix[r1 * FKST_VERTS + c1];
    if (*slot < 0) {
        t = (FOREST_LEVEL - fx->f[r1][c1]) / (fx->f[r2][c2] - fx->f[r1][c1]);
        r = (float)r1 + (float)(r2 - r1) * t;
        c = (float)c1 + (float)(c2 - c1) * t;
        hh = fx->s->h[r1][c1] + (fx->s->h[r2][c2] - fx->s->h[r1][c1]) * t;
        *slot = (int)(fx->pos.n / 3);
        fb_put(&fx->pos, -720.0f + 16.0f * c);
        fb_put(&fx->pos, hh / 2.0f + 2.0f);
        fb_put(&fx->pos, -720.0f + 16.0f * r);
    }
    return *slot;
}

int vg_forest(FkstVg* vg, const FkstStage* s, FkstBuf* out, char* why, size_t why_size)
{
    static const int fallback[] = { 3, 0 };
    ForestCtx* fx;
    int r, c, j, any = 0, st, nt = 0;
    IBuf tris = { 0 }, skq = { 0 };
    FBuf uv = { 0 }, sp = { 0 }, su = { 0 };
    int* outline = NULL;
    size_t no = 0, co = 0;
    VgPiece* p;
    FkstHsdW w;
    uint32_t ap, an, au, po, mo, mo2, po2, d2, d1;
    FkstVAttr at[4];
    static const float up[3] = { 0, 1, 0 };

    for (r = 0; r < FKST_CELLS && !any; r++) {
        for (c = 0; c < FKST_CELLS && !any; c++) {
            any = s->ids[r][c] == FKST_FOREST;
        }
    }
    if (!any) {
        return 1; /* nothing to make */
    }
    st = vg_source_stage(vg, s->tiles, 6, fallback, 2);
    p = st >= 0 ? vg_piece(vg, st, 6) : NULL;
    if (p == NULL || p->nmesh < 2) {
        say(why, why_size, "no game stage's forest piece can be read from the disc");
        return 0;
    }
    fx = (ForestCtx*)calloc(1, sizeof(ForestCtx));
    fx->s = s;
    memset(fx->cix, -1, sizeof(fx->cix));
    memset(fx->hix, -1, sizeof(fx->hix));
    memset(fx->vix, -1, sizeof(fx->vix));
    /* the canopy's outline: the forest cells blurred by a cell, cut at FOREST_LEVEL (the game's outlines lie there, slightly inside the
     * cells); a grid point among four forest cells is always inside, so a small forest keeps its trees */
    vg_forest_field(s, fx->f);
    for (r = 1; r < FKST_CELLS; r++) {
        for (c = 1; c < FKST_CELLS; c++) {
            if (s->ids[r - 1][c - 1] == FKST_FOREST && s->ids[r - 1][c] == FKST_FOREST && s->ids[r][c - 1] == FKST_FOREST && s->ids[r][c] == FKST_FOREST &&
                fx->f[r][c] < FOREST_LEVEL + 0.05f) {
                fx->f[r][c] = FOREST_LEVEL + 0.05f;
            }
        }
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int pts[4][2] = { { r, c }, { r, c + 1 }, { r + 1, c + 1 }, { r + 1, c } };
            int ins[4], poly[8], kinds[8], np = 0, k;

            for (k = 0; k < 4; k++) {
                ins[k] = fx->f[pts[k][0]][pts[k][1]] >= FOREST_LEVEL;
            }
            if (!ins[0] && !ins[1] && !ins[2] && !ins[3]) {
                continue;
            }
            for (k = 0; k < 4; k++) {
                int k2 = (k + 1) & 3;

                if (ins[k]) {
                    poly[np] = f_corner(fx, pts[k][0], pts[k][1]);
                    kinds[np++] = 0;
                }
                if (ins[k] != ins[k2]) {
                    poly[np] = f_cross(fx, pts[k][0], pts[k][1], pts[k2][0], pts[k2][1]);
                    kinds[np++] = 1;
                }
            }
            for (j = 1; j + 1 < np; j++) {
                ib_put(&tris, poly[0]);
                ib_put(&tris, poly[j + 1]);
                ib_put(&tris, poly[j]);
                nt++;
            }
            for (j = 0; j < np; j++) {
                if (kinds[j] == 1 && kinds[(j + 1) % np] == 1) {
                    if (no + 2 > co) {
                        co = co ? co * 2 : 1024;
                        outline = (int*)realloc(outline, sizeof(int) * co);
                    }
                    outline[no++] = poly[j];
                    outline[no++] = poly[(j + 1) % np];
                }
            }
        }
    }
    for (j = 0; j < (int)(fx->pos.n / 3); j++) {
        fb_put(&uv, (fx->pos.v[3 * j] + 720.0f) / 1440.0f);
        fb_put(&uv, (720.0f - fx->pos.v[3 * j + 2]) / 1440.0f);
    }
    hw_init(&w);
    ap = hw_f32s(&w, fx->pos.v, fx->pos.n);
    an = hw_f32s(&w, up, 3);
    au = hw_f32s(&w, uv.v, uv.n);
    {
        IBuf t4 = { 0 };
        size_t i;

        for (i = 0; i < tris.n; i++) {
            ib_put(&t4, tris.v[i]);
            ib_put(&t4, 0);
            ib_put(&t4, tris.v[i]);
            ib_put(&t4, tris.v[i]);
        }
        at[0] = (FkstVAttr){ 9, 1, 12, ap };
        at[1] = (FkstVAttr){ 10, 0, 12, an };
        at[2] = (FkstVAttr){ 13, 1, 8, au };
        at[3] = (FkstVAttr){ 14, 1, 8, au };
        po = hw_pobj(&w, at, 4, NULL, 0, t4.v, nt, FKST_NONE);
        free(t4.v);
    }
    mo = vg_clone_material(&w, p, 0);
    /* the trunk skirt: 2-unit vertical quads along the canopy's outline */
    {
        size_t i;
        int nq = 0;

        for (i = 0; i + 1 < no; i += 2) {
            int a = outline[i], b = outline[i + 1], base = (int)(sp.n / 3), k;
            static const int vt[4][3] = { { 0, 0, 0 }, { 1, 0, 1 }, { 1, 1, 1 }, { 0, 1, 0 } }; /* (vertex b?, bottom?, u) */

            for (k = 0; k < 4; k++) {
                const float* q = fx->pos.v + 3 * (vt[k][0] ? b : a);

                fb_put(&sp, q[0]);
                fb_put(&sp, q[1] - (vt[k][1] ? 2.0f : 0.0f));
                fb_put(&sp, q[2]);
                fb_put(&su, (float)vt[k][2]);
                fb_put(&su, vt[k][1] ? 1.0f : 0.0f);
            }
            {
                static const int ord[4] = { 0, 3, 2, 1 };

                for (k = 0; k < 4; k++) {
                    ib_put(&skq, base + ord[k]);
                    ib_put(&skq, 0);
                    ib_put(&skq, base + ord[k]);
                }
            }
            nq++;
        }
        at[0] = (FkstVAttr){ 9, 1, 12, hw_f32s(&w, sp.v, sp.n) };
        at[1] = (FkstVAttr){ 10, 0, 12, hw_f32s(&w, up, 3) };
        at[2] = (FkstVAttr){ 13, 1, 8, hw_f32s(&w, su.v, su.n) };
        po2 = hw_pobj(&w, at, 3, skq.v, nq, NULL, 0, FKST_NONE);
    }
    mo2 = vg_clone_material(&w, p, 1);
    d2 = hw_dobj(&w, mo2, po2, FKST_NONE);
    d1 = hw_dobj(&w, mo, po, d2);
    finish(&w, hw_scene(&w, d1, 0x10040080u, NULL, FKST_NONE), out);
    free(fx->pos.v);
    free(fx);
    free(tris.v);
    free(skq.v);
    free(uv.v);
    free(sp.v);
    free(su.v);
    free(outline);
    return 1;
}

/* ---- rivers ------------------------------------------------------------------------------------------------------------------ */

/* a triangle's corners in the order whose face looks up */
static void put_tri(IBuf* q, const float* pos, const int v[3], int n_extra)
{
    const float* a = pos + 3 * v[0];
    const float* b = pos + 3 * v[1];
    const float* c = pos + 3 * v[2];
    float ux = b[0] - a[0], uz = b[2] - a[2], vx = c[0] - b[0], vz = c[2] - b[2];
    int order[3] = { 0, 1, 2 }, k, e;

    if (uz * vx - ux * vz > 0.0f) {
        order[1] = 2, order[2] = 1;
    }
    for (k = 0; k < 3; k++) {
        ib_put(q, v[order[k]]);
        ib_put(q, 0);
        for (e = 0; e < n_extra; e++) {
            ib_put(q, v[order[k]]);
        }
    }
}

static int is_river_cell(const FkstStage* s, int r, int c)
{
    return r >= 0 && r < FKST_CELLS && c >= 0 && c < FKST_CELLS && vg_is_river(s->ids[r][c]);
}

/* the terrain's height (world units) at a point in cells, bilinear */
static float terrain_at(const FkstStage* s, float x, float z)
{
    int c0, r0;
    float tx, tz;

    x = x < 0 ? 0 : x > FKST_CELLS - 0.001f ? FKST_CELLS - 0.001f : x;
    z = z < 0 ? 0 : z > FKST_CELLS - 0.001f ? FKST_CELLS - 0.001f : z;
    c0 = (int)x, r0 = (int)z, tx = x - (float)c0, tz = z - (float)r0;
    return (s->h[r0][c0] * (1 - tx) + s->h[r0][c0 + 1] * tx) * (1 - tz) + (s->h[r0 + 1][c0] * (1 - tx) + s->h[r0 + 1][c0 + 1] * tx) * tz;
}

/* a cross-section of a river strip: its middle and its unit normal (cells; the normal to the left of the line's direction), the
 * half-width, the distance along the line from its first point (cells) and the water's height (model units) */
typedef struct Sec {
    float c[2], n[2], hw, s, y;
} Sec;

/* the water's height at a section: 3 model units over the lowest ground across it (the game's rivers: a bed 8 world units below the
 * banks, the water at -1 model unit) */
static float sec_y(const FkstStage* s, const Sec* q)
{
    float m = 1e9f;
    int k;

    for (k = -2; k <= 2; k++) {
        float f = (float)k / 2.0f, h = terrain_at(s, q->c[0] + q->n[0] * q->hw * f, q->c[1] + q->n[1] * q->hw * f);

        m = h < m ? h : m;
    }
    return m / 2.0f + 3.0f;
}

static Sec sec_lerp(const Sec* a, const Sec* b, float t)
{
    Sec r;
    float l;

    r.c[0] = a->c[0] + (b->c[0] - a->c[0]) * t, r.c[1] = a->c[1] + (b->c[1] - a->c[1]) * t;
    r.n[0] = a->n[0] + (b->n[0] - a->n[0]) * t, r.n[1] = a->n[1] + (b->n[1] - a->n[1]) * t;
    l = hypotf(r.n[0], r.n[1]);
    if (l > 1e-6f) {
        r.n[0] /= l, r.n[1] /= l;
    }
    r.hw = a->hw + (b->hw - a->hw) * t;
    r.s = a->s + (b->s - a->s) * t;
    r.y = a->y + (b->y - a->y) * t;
    return r;
}

/* a line's sections, with its two ends' cut lengths (cells from the end) applied */
static int line_secs(const FkstStage* s, const VgRLine* L, const float cut[2], Sec* out)
{
    static Sec all[2048];
    int n = L->n < 2048 ? L->n : 2048, k, m = 0;
    float total;

    for (k = 0; k < n; k++) {
        int a = k > 0 ? k - 1 : (L->closed ? n - 1 : 0), b = k + 1 < n ? k + 1 : (L->closed ? 0 : n - 1);
        float tx = L->p[2 * b] - L->p[2 * a], tz = L->p[2 * b + 1] - L->p[2 * a + 1], l = hypotf(tx, tz);

        if (l < 1e-6f) {
            tx = 1, tz = 0, l = 1;
        }
        all[k].c[0] = L->p[2 * k], all[k].c[1] = L->p[2 * k + 1];
        all[k].n[0] = tz / l, all[k].n[1] = -tx / l;
        all[k].hw = L->hw[k];
        all[k].s = k == 0 ? 0 : all[k - 1].s + hypotf(L->p[2 * k] - L->p[2 * k - 2], L->p[2 * k + 1] - L->p[2 * k - 1]);
        all[k].y = sec_y(s, &all[k]);
    }
    if (L->closed) {
        memcpy(out, all, sizeof(Sec) * (size_t)n);
        return n;
    }
    total = all[n - 1].s;
    if (cut[0] + cut[1] >= total - 0.25f) {
        return 0; /* nothing left between two forks */
    }
    for (k = 0; k < n; k++) {
        if (all[k].s < cut[0]) {
            if (k + 1 < n && all[k + 1].s > cut[0]) {
                out[m++] = sec_lerp(&all[k], &all[k + 1], (cut[0] - all[k].s) / (all[k + 1].s - all[k].s));
            }
            continue;
        }
        if (all[k].s > total - cut[1]) {
            if (k > 0 && all[k - 1].s < total - cut[1]) {
                out[m++] = sec_lerp(&all[k - 1], &all[k], (total - cut[1] - all[k - 1].s) / (all[k].s - all[k - 1].s));
            }
            break;
        }
        if (m > 0 && all[k].s - out[m - 1].s < 0.3f) {
            continue; /* too close to the cut */
        }
        out[m++] = all[k];
    }
    return m;
}

typedef struct Arm {
    int line, end; /* end 0: the line's first point is at the fork */
    float ang, o[2], hw, cut;
} Arm;

static int cmp_arm(const void* a, const void* b)
{
    float x = ((const Arm*)a)->ang, y = ((const Arm*)b)->ang;

    return x < y ? -1 : x > y;
}

typedef struct RiverOut {
    FBuf pos, u0, u1, u2;
    IBuf q, t;
    int nq, nt, layer, cols;
    float xmin, xmax; /* the river's x extent (model units), for the body's planar UVs */
} RiverOut;

static int river_vertex(RiverOut* o, float x, float y, float z, float f, float v_along, int parity, int col)
{
    static const float mask2[5] = { 0.734f, 0.266f, 0.016f, 0.266f, 0.734f };
    int idx = (int)(o->pos.n / 3);

    fb_put(&o->pos, x), fb_put(&o->pos, y), fb_put(&o->pos, z);
    if (o->layer == 0) {
        fb_put(&o->u0, f), fb_put(&o->u0, v_along);
        fb_put(&o->u1, f), fb_put(&o->u1, v_along);
        fb_put(&o->u2, 0.125f), fb_put(&o->u2, col < 0 ? mask2[2] : mask2[col]);
    } else {
        float u = o->xmax > o->xmin ? (o->xmax - x) / (o->xmax - o->xmin) : 0.5f, v = (z + 720.0f) / 1440.0f;

        fb_put(&o->u0, u), fb_put(&o->u0, v);
        fb_put(&o->u1, 1.0f - u), fb_put(&o->u1, 1.0f - v);
        if (col < 0) {
            fb_put(&o->u2, 0.875f), fb_put(&o->u2, 0.75f);
        } else {
            fb_put(&o->u2, parity ? 0.756f : 0.994f), fb_put(&o->u2, 0.997f - 0.493f * f);
        }
    }
    return idx;
}

/* a section's point in model units, f from -1 (the right bank) to 1 (the left) */
static void sec_point(const Sec* q, float f, float* x, float* z)
{
    *x = -720.0f + 16.0f * (q->c[0] + q->n[0] * q->hw * f);
    *z = -720.0f + 16.0f * (q->c[1] + q->n[1] * q->hw * f);
}

int vg_river(FkstVg* vg, const FkstStage* s, int layer, FkstBuf* out, char* why, size_t why_size)
{
    static const int fallback[] = { 7, 8, 11, 13, 14 };
    static VgRiverNet net;
    static Sec secs[VG_RIVER_LINES][2048];
    static int nsec[VG_RIVER_LINES];
    float cut[VG_RIVER_LINES][2];
    int piece = layer == 0 ? 2 : 4, st, i, j, k, nanim;
    VgPiece* p;
    RiverOut o;
    FkstHsdW w;
    FkstVAttr at[6];
    FkstTexAnim ta[8];
    uint32_t mo, po, ma;
    static const float up[3] = { 0, 1, 0 };

    if (vg_river_net(s, &net) == 0) {
        return 1;
    }
    st = vg_source_stage(vg, s->tiles, piece, fallback, 5);
    p = st >= 0 ? vg_piece(vg, st, piece) : NULL;
    if (p == NULL) {
        vg_river_net_free(&net);
        say(why, why_size, "no game stage's river piece %d can be read from the disc", piece);
        return 0;
    }
    memset(&o, 0, sizeof(o));
    o.layer = layer;
    o.cols = layer == 0 ? 5 : 2;
    memset(cut, 0, sizeof(cut));
    /* forks: each arm cut back from the fork's middle so that its banks clear its neighbours' (two strips of half-width w meeting at
     * an angle a overlap out to w / tan(a / 2) from the fork) */
    for (j = 0; j < net.nn; j++) {
        Arm arm[16];
        int na = 0;

        if (net.node[j].deg < 3) {
            continue;
        }
        for (i = 0; i < net.nl && na < 16; i++) {
            const VgRLine* L = &net.l[i];
            int e;

            for (e = 0; e < 2 && na < 16; e++) {
                int k0, k2;
                float dx, dz, l, wmax = 0;

                if (L->closed || L->node[e] != j) {
                    continue;
                }
                k0 = e == 0 ? 0 : L->n - 1;
                k2 = e == 0 ? (L->n > 2 ? 2 : L->n - 1) : (L->n > 2 ? L->n - 3 : 0);
                dx = L->p[2 * k2] - L->p[2 * k0], dz = L->p[2 * k2 + 1] - L->p[2 * k0 + 1], l = hypotf(dx, dz);
                if (l < 1e-6f) {
                    continue;
                }
                for (k = 0; k < 4 && k < L->n; k++) {
                    float hw = L->hw[e == 0 ? k : L->n - 1 - k];

                    wmax = hw > wmax ? hw : wmax;
                }
                arm[na].line = i, arm[na].end = e;
                arm[na].o[0] = dx / l, arm[na].o[1] = dz / l;
                arm[na].ang = atan2f(dz, dx);
                arm[na].hw = wmax;
                na++;
            }
        }
        qsort(arm, (size_t)na, sizeof(Arm), cmp_arm);
        for (i = 0; i < na; i++) {
            const Arm* a = &arm[(i + na - 1) % na];
            const Arm* b = &arm[(i + 1) % na];
            float g1 = arm[i].ang - a->ang, g2 = b->ang - arm[i].ang, d1, d2, d;

            g1 = g1 <= 0 ? g1 + 6.2831853f : g1;
            g2 = g2 <= 0 ? g2 + 6.2831853f : g2;
            d1 = fmaxf(arm[i].hw, a->hw) / tanf(fminf(g1, 3.0f) / 2.0f);
            d2 = fmaxf(arm[i].hw, b->hw) / tanf(fminf(g2, 3.0f) / 2.0f);
            d = fmaxf(d1, d2) + 0.3f;
            d = d < arm[i].hw ? arm[i].hw : d > 4.0f * arm[i].hw ? 4.0f * arm[i].hw : d;
            arm[i].cut = d;
            cut[arm[i].line][arm[i].end] = d;
        }
    }
    for (i = 0; i < net.nl; i++) {
        int e;

        nsec[i] = line_secs(s, &net.l[i], cut[i], secs[i]);
        /* a river that ends on the map (cut by a road painted across it, or a spring) narrows over its last two sections instead of
         * ending square (the game's rivers all run off the map) */
        for (e = 0; e < 2 && nsec[i] >= 4 && !net.l[i].closed; e++) {
            int nd = net.l[i].node[e];
            Sec* q0 = e == 0 ? &secs[i][0] : &secs[i][nsec[i] - 1];
            Sec* q1 = e == 0 ? &secs[i][1] : &secs[i][nsec[i] - 2];

            if (nd >= 0 && net.node[nd].deg >= 3) {
                continue;
            }
            if (q0->c[0] < 0.5f || q0->c[1] < 0.5f || q0->c[0] > FKST_CELLS - 0.5f || q0->c[1] > FKST_CELLS - 0.5f) {
                continue;
            }
            if (net.l[i].curve && s->ids[(int)q0->c[1]][(int)q0->c[0]] == FKST_WATER) {
                continue; /* a drawn river's mouth in the sea */
            }
            q0->hw *= 0.55f;
            q1->hw *= 0.85f;
        }
    }
    o.xmin = 1e9f, o.xmax = -1e9f;
    for (i = 0; i < net.nl; i++) {
        for (k = 0; k < nsec[i]; k++) {
            float x0, z0, x1, z1;

            sec_point(&secs[i][k], -1.0f, &x0, &z0);
            sec_point(&secs[i][k], 1.0f, &x1, &z1);
            o.xmin = fminf(o.xmin, fminf(x0, x1)), o.xmax = fmaxf(o.xmax, fmaxf(x0, x1));
        }
    }
    /* the strips: a row of quads between each two sections, `cols` points across */
    for (i = 0; i < net.nl; i++) {
        const VgRLine* L = &net.l[i];
        int n = nsec[i], base = (int)(o.pos.n / 3), m = L->closed ? n : n - 1;

        if (n < 2) {
            continue;
        }
        for (j = 0; j < n; j++) {
            for (k = 0; k < o.cols; k++) {
                float f = (float)k / (float)(o.cols - 1), x, z;

                sec_point(&secs[i][j], 2.0f * f - 1.0f, &x, &z);
                river_vertex(&o, x, secs[i][j].y, z, f, 1.0f - secs[i][j].s * 16.0f / 64.0f, j & 1, k);
            }
        }
        for (j = 0; j < m; j++) {
            int j2 = (j + 1) % n;

            for (k = 0; k + 1 < o.cols; k++) {
                int v[4] = { base + j2 * o.cols + k + 1, base + j2 * o.cols + k, base + j * o.cols + k, base + j * o.cols + k + 1 };
                int ex[4][4], e;

                for (e = 0; e < 4; e++) {
                    ex[e][0] = ex[e][1] = ex[e][2] = v[e];
                }
                put_quad(&o.q, o.pos.v, v, 0, (const int(*)[4])ex, 3);
                o.nq++;
            }
        }
    }
    /* the forks: a fan from the fork's middle round the arms' end sections */
    for (j = 0; j < net.nn; j++) {
        Arm arm[16];
        int na = 0, ring[16 * 5], nr = 0, centre;
        float vsum = 0, ymin = 1e9f;

        if (net.node[j].deg < 3) {
            continue;
        }
        for (i = 0; i < net.nl && na < 16; i++) {
            int e;

            for (e = 0; e < 2 && na < 16; e++) {
                const Sec* q;
                float dx, dz, l;

                if (net.l[i].closed || net.l[i].node[e] != j || nsec[i] < 2) {
                    continue;
                }
                q = e == 0 ? &secs[i][0] : &secs[i][nsec[i] - 1];
                dx = q->c[0] - net.node[j].x, dz = q->c[1] - net.node[j].z, l = hypotf(dx, dz);
                if (l < 1e-6f) {
                    continue;
                }
                arm[na].line = i, arm[na].end = e;
                arm[na].o[0] = dx / l, arm[na].o[1] = dz / l;
                arm[na].ang = atan2f(dz, dx);
                na++;
            }
        }
        if (na < 2) {
            continue;
        }
        qsort(arm, (size_t)na, sizeof(Arm), cmp_arm);
        for (i = 0; i < na; i++) {
            const Sec* q = arm[i].end == 0 ? &secs[arm[i].line][0] : &secs[arm[i].line][nsec[arm[i].line] - 1];
            /* from the side at the lower angle (the outward direction turned back a quarter) to the other */
            int flip = (q->n[0] * -arm[i].o[1] + q->n[1] * arm[i].o[0]) > 0 ? 0 : 1, kk;

            for (kk = 0; kk < o.cols; kk++) {
                int col = flip ? o.cols - 1 - kk : kk;
                float f = (float)col / (float)(o.cols - 1), x, z;
                int par = arm[i].end == 0 ? 0 : (nsec[arm[i].line] - 1) & 1;

                /* g = -1 first: the point at f where n . (-o turned) ... */
                sec_point(q, 2.0f * f - 1.0f, &x, &z);
                ring[nr++] = river_vertex(&o, x, q->y, z, f, 1.0f - q->s * 16.0f / 64.0f, par, col);
            }
            vsum += 1.0f - q->s * 16.0f / 64.0f;
            ymin = fminf(ymin, q->y);
        }
        centre = river_vertex(&o, -720.0f + 16.0f * net.node[j].x, ymin, -720.0f + 16.0f * net.node[j].z, 0.5f, vsum / (float)na, 0, -1);
        for (i = 0; i < nr; i++) {
            int v[3] = { centre, ring[i], ring[(i + 1) % nr] };

            put_tri(&o.t, o.pos.v, v, 3);
            o.nt++;
        }
    }
    vg_river_net_free(&net);
    if (o.nq + o.nt == 0) {
        free(o.pos.v), free(o.u0.v), free(o.u1.v), free(o.u2.v), free(o.q.v), free(o.t.v);
        return 1;
    }
    if (o.pos.n / 3 > 65535) {
        say(why, why_size, "the rivers are too long for one mesh");
        free(o.pos.v), free(o.u0.v), free(o.u1.v), free(o.u2.v), free(o.q.v), free(o.t.v);
        return 0;
    }
    hw_init(&w);
    at[0] = (FkstVAttr){ 9, 1, 12, hw_f32s(&w, o.pos.v, o.pos.n) };
    at[1] = (FkstVAttr){ 10, 0, 12, hw_f32s(&w, up, 3) };
    at[2] = (FkstVAttr){ 13, 1, 8, hw_f32s(&w, o.u0.v, o.u0.n) };
    at[3] = (FkstVAttr){ 14, 1, 8, hw_f32s(&w, o.u1.v, o.u1.n) };
    at[4] = (FkstVAttr){ 15, 1, 8, hw_f32s(&w, o.u2.v, o.u2.n) };
    po = hw_pobj(&w, at, 5, o.q.v, o.nq, o.t.v, o.nt, FKST_NONE);
    mo = vg_clone_material(&w, p, 0);
    nanim = source_anims(p, 0, 0, ta, 8);
    ma = nanim > 0 ? hw_matanim(&w, ta, nanim, 1) : FKST_NONE;
    finish(&w, hw_scene(&w, hw_dobj(&w, mo, po, FKST_NONE), p->mesh[0].jflags, NULL, ma), out);
    free(o.pos.v), free(o.u0.v), free(o.u1.v), free(o.u2.v), free(o.q.v), free(o.t.v);
    return 1;
}

static int touches_river(const FkstStage* s, int vr, int vc)
{
    return is_river_cell(s, vr - 1, vc - 1) || is_river_cell(s, vr - 1, vc) || is_river_cell(s, vr, vc - 1) || is_river_cell(s, vr, vc);
}

static int cmp_float(const void* a, const void* b)
{
    float x = *(const float*)a, y = *(const float*)b;

    return x < y ? -1 : x > y;
}

/* the banks' level near a grid point: the middle height of the points within 3 cells that touch no river cell (a road across a carved
 * bed or a low spot does not drag it down) */
static float bank_at(const FkstStage* s, int r, int c)
{
    float v[49];
    int dr, dc, n = 0;

    for (dr = -3; dr <= 3; dr++) {
        for (dc = -3; dc <= 3; dc++) {
            int vr = r + dr, vc = c + dc;

            if (vr < 0 || vc < 0 || vr > FKST_CELLS || vc > FKST_CELLS || touches_river(s, vr, vc)) {
                continue;
            }
            v[n++] = s->h[vr][vc];
        }
    }
    if (n == 0) {
        return s->h[r][c];
    }
    qsort(v, (size_t)n, sizeof(float), cmp_float);
    return v[n / 2];
}

int vg_river_unlowered(const FkstStage* s, int* cx, int* cz)
{
    static VgRiverNet net;
    int i, k, found = 0;

    if (vg_river_net(s, &net) == 0) {
        return 0;
    }
    /* a point of a river's middle line as high as the banks near it (Carve river beds puts the middle 8 units below them) */
    for (i = 0; i < net.nl && !found; i++) {
        for (k = 0; k < net.l[i].n && !found; k++) {
            float x = net.l[i].p[2 * k], z = net.l[i].p[2 * k + 1];
            int r = (int)floorf(z + 0.5f), c = (int)floorf(x + 0.5f);

            r = r < 0 ? 0 : r > FKST_CELLS ? FKST_CELLS : r;
            c = c < 0 ? 0 : c > FKST_CELLS ? FKST_CELLS : c;
            if (terrain_at(s, x, z) > bank_at(s, r, c) - 1.5f) {
                *cx = (int)x < FKST_CELLS ? (int)x : FKST_CELLS - 1;
                *cz = (int)z < FKST_CELLS ? (int)z : FKST_CELLS - 1;
                found = 1;
            }
        }
    }
    vg_river_net_free(&net);
    return found;
}

int fkst_carve_rivers(FkstStage* s)
{
    static float nh[FKST_VERTS][FKST_VERTS];
    static VgRiverNet net;
    int r, c, n = 0;

    if (vg_river_net(s, &net) == 0) {
        return 0;
    }
    memcpy(nh, s->h, sizeof(nh));
    /* the bed follows the river's smooth middle line: 8 units below the banks over the strip, rising to the banks just past its edge */
    for (r = 0; r <= FKST_CELLS; r++) {
        for (c = 0; c <= FKST_CELLS; c++) {
            float hw, d = vg_river_dist(&net, (float)c, (float)r, &hw), wgt, bank;

            if (d > hw + 1.8f) {
                continue;
            }
            wgt = (hw + 0.6f - d) / 1.2f;
            wgt = wgt < 0 ? 0 : wgt > 1 ? 1 : wgt;
            if (wgt <= 0) {
                continue;
            }
            bank = bank_at(s, r, c);
            if (bank - 8.0f * wgt < nh[r][c] - 0.001f) {
                nh[r][c] = bank - 8.0f * wgt;
                n++;
            }
        }
    }
    vg_river_net_free(&net);
    memcpy(s->h, nh, sizeof(nh));
    return n;
}
/* ---- the sea and the surf ---------------------------------------------------------------------------------------------------- */

/* a UV set of a source piece: planar (an affine function of x and z) or per quad corner (NW NE SE SW of the 16-unit cells) */
typedef struct UvRule {
    int planar;
    double cu[3], cv[3];
    float corner[4][2];
} UvRule;

typedef struct UvFit {
    const VgPiece* p;
    int attr;
    double ata[3][3], atu[3], atv[3];
    int n;
    float samp[4096][4];
    int ns;
    float cu[4][16][2];
    int cn[4][16], cnum[4];
} UvFit;

static void uv_poly(void* u, int n, const int (*idx)[24], const FkstAttr* attrs, int na)
{
    UvFit* f = (UvFit*)u;
    const FkstAttr* pa = NULL;
    const FkstAttr* ta = NULL;
    float P[4][3], T[4][2], minx = 1e9f, minz = 1e9f, maxx = -1e9f, maxz = -1e9f;
    int k, i;

    for (i = 0; i < na; i++) {
        if (attrs[i].attr == 9) {
            pa = &attrs[i];
        } else if ((int)attrs[i].attr == f->attr) {
            ta = &attrs[i];
        }
    }
    if (pa == NULL || ta == NULL) {
        return;
    }
    for (k = 0; k < n; k++) {
        double x, z;

        if (fkst_attr_read(&f->p->a, pa, idx[k][9], P[k]) < 3 || fkst_attr_read(&f->p->a, ta, idx[k][f->attr], T[k]) < 2) {
            return;
        }
        x = P[k][0], z = P[k][2];
        {
            double row[3] = { x, z, 1.0 };
            int a, b;

            for (a = 0; a < 3; a++) {
                for (b = 0; b < 3; b++) {
                    f->ata[a][b] += row[a] * row[b];
                }
                f->atu[a] += row[a] * T[k][0];
                f->atv[a] += row[a] * T[k][1];
            }
        }
        if (f->ns < 4096) {
            f->samp[f->ns][0] = P[k][0], f->samp[f->ns][1] = P[k][2], f->samp[f->ns][2] = T[k][0], f->samp[f->ns][3] = T[k][1];
            f->ns++;
        }
        minx = fminf(minx, P[k][0]), maxx = fmaxf(maxx, P[k][0]), minz = fminf(minz, P[k][2]), maxz = fmaxf(maxz, P[k][2]);
    }
    f->n += n;
    if (n == 4 && fabsf(maxx - minx - 16.0f) < 0.1f && fabsf(maxz - minz - 16.0f) < 0.1f) {
        for (k = 0; k < 4; k++) {
            int g = (P[k][0] > minx + 8.0f ? 1 : 0) + (P[k][2] > minz + 8.0f ? 2 : 0);
            int geo = g == 0 ? 0 : g == 1 ? 1 : g == 3 ? 2 : 3, j;

            for (j = 0; j < f->cnum[geo]; j++) {
                if (fabsf(f->cu[geo][j][0] - T[k][0]) < 1e-3f && fabsf(f->cu[geo][j][1] - T[k][1]) < 1e-3f) {
                    break;
                }
            }
            if (j == f->cnum[geo] && j < 16) {
                f->cu[geo][j][0] = T[k][0], f->cu[geo][j][1] = T[k][1];
                f->cnum[geo]++;
            }
            if (j < 16) {
                f->cn[geo][j]++;
            }
        }
    }
}

static int solve3(double a[3][3], const double b[3], double x[3])
{
    double m[3][4];
    int i, j, k;

    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            m[i][j] = a[i][j];
        }
        m[i][3] = b[i];
    }
    for (i = 0; i < 3; i++) {
        int piv = i;

        for (k = i + 1; k < 3; k++) {
            if (fabs(m[k][i]) > fabs(m[piv][i])) {
                piv = k;
            }
        }
        if (fabs(m[piv][i]) < 1e-9) {
            return 0;
        }
        for (k = 0; k < 4; k++) {
            double t = m[i][k];

            m[i][k] = m[piv][k];
            m[piv][k] = t;
        }
        for (k = 0; k < 3; k++) {
            if (k != i) {
                double f = m[k][i] / m[i][i];

                for (j = i; j < 4; j++) {
                    m[k][j] -= f * m[i][j];
                }
            }
        }
    }
    for (i = 0; i < 3; i++) {
        x[i] = m[i][3] / m[i][i];
    }
    return 1;
}

static void uv_rule(const VgPiece* p, int mesh, int attr, UvRule* out)
{
    UvFit* f = (UvFit*)calloc(1, sizeof(UvFit));
    int k, g;
    double err = 0;

    memset(out, 0, sizeof(*out));
    f->p = p;
    f->attr = attr;
    fkst_arc_polys(&p->a, p->mesh[mesh].dobj, uv_poly, f);
    if (f->n > 0 && solve3(f->ata, f->atu, out->cu) && solve3(f->ata, f->atv, out->cv)) {
        for (k = 0; k < f->ns; k++) {
            double eu = out->cu[0] * f->samp[k][0] + out->cu[1] * f->samp[k][1] + out->cu[2] - f->samp[k][2];
            double ev = out->cv[0] * f->samp[k][0] + out->cv[1] * f->samp[k][1] + out->cv[2] - f->samp[k][3];

            err = fmax(err, fmax(fabs(eu), fabs(ev)));
        }
        out->planar = err < 0.01;
    }
    for (g = 0; g < 4; g++) {
        int best = 0;

        for (k = 1; k < f->cnum[g]; k++) {
            if (f->cn[g][k] > f->cn[g][best]) {
                best = k;
            }
        }
        if (f->cnum[g] > 0) {
            out->corner[g][0] = f->cu[g][best][0];
            out->corner[g][1] = f->cu[g][best][1];
        }
    }
    if (f->n == 0) {
        out->planar = 1;
        out->cu[0] = 1.0 / 1440.0, out->cu[2] = 0.5, out->cv[1] = -1.0 / 1440.0, out->cv[2] = 0.5;
    }
    free(f);
}

static float median_y(const VgPiece* p, int mesh);

typedef struct YCtx {
    const VgPiece* p;
    float y[2048];
    int n;
} YCtx;

static void y_poly(void* u, int n, const int (*idx)[24], const FkstAttr* attrs, int na)
{
    YCtx* c = (YCtx*)u;
    int i, k;

    for (i = 0; i < na; i++) {
        if (attrs[i].attr == 9) {
            for (k = 0; k < n && c->n < 2048; k++) {
                float P[3];

                if (fkst_attr_read(&c->p->a, &attrs[i], idx[k][9], P) == 3) {
                    c->y[c->n++] = P[1];
                }
            }
        }
    }
}

static int cmpf(const void* a, const void* b)
{
    float x = *(const float*)a, y = *(const float*)b;

    return x < y ? -1 : x > y;
}

static float median_y(const VgPiece* p, int mesh)
{
    YCtx* c = (YCtx*)calloc(1, sizeof(YCtx));
    float y = 0;

    c->p = p;
    fkst_arc_polys(&p->a, p->mesh[mesh].dobj, y_poly, c);
    if (c->n) {
        qsort(c->y, (size_t)c->n, sizeof(float), cmpf);
        y = c->y[c->n / 2];
    }
    free(c);
    return y;
}

/* the shore field's value at a point in cells (bilinear over the grid) */
static float shore_at(float S[FKST_VERTS][FKST_VERTS], float x, float z)
{
    int c0, r0;
    float tx, tz;

    x = x < 0 ? 0 : x > FKST_CELLS - 0.001f ? FKST_CELLS - 0.001f : x;
    z = z < 0 ? 0 : z > FKST_CELLS - 0.001f ? FKST_CELLS - 0.001f : z;
    c0 = (int)x, r0 = (int)z, tx = x - (float)c0, tz = z - (float)r0;
    return (S[r0][c0] * (1 - tx) + S[r0][c0 + 1] * tx) * (1 - tz) + (S[r0 + 1][c0] * (1 - tx) + S[r0 + 1][c0 + 1] * tx) * tz;
}

int vg_sea(FkstVg* vg, const FkstStage* s, int layer, FkstBuf* out, char* why, size_t why_size)
{
    static const int fallback[] = { 0, 3, 4, 10, 15 };
    static float S[FKST_VERTS][FKST_VERTS];
    static const int geo_dr[4] = { 0, 0, 1, 1 }, geo_dc[4] = { 0, 1, 1, 0 }; /* NW NE SE SW */
    static const int tri_k[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
    int piece = layer == 0 ? 1 : 3, st, r, c, any = 0, nq = 0, nt = 0, na = 0, k, nanim, a;
    VgPiece* p;
    FkstHsdW w;
    FkstVAttr at[8];
    UvRule ur[4];
    int uv_attr[4], nuv = 0;
    IBuf q = { 0 }, tq = { 0 };
    FBuf pos = { 0 }, extra[4] = { { 0 } };
    float y;
    uint32_t mo, ma, po;
    FkstTexAnim ta[8];
    static const float up[3] = { 0, 1, 0 };

    for (r = 0; r < FKST_CELLS && !any; r++) {
        for (c = 0; c < FKST_CELLS && !any; c++) {
            any = s->ids[r][c] == FKST_WATER;
        }
    }
    if (!any || !vg_shore(s, S)) {
        return 1;
    }
    st = vg_source_stage(vg, s->tiles, piece, fallback, 5);
    p = st >= 0 ? vg_piece(vg, st, piece) : NULL;
    if (p == NULL) {
        say(why, why_size, "no game stage's sea piece %d can be read from the disc", piece);
        return 0;
    }
    y = median_y(p, 0);
    {
        /* the source's texture coordinate sets */
        uint32_t vd = FKST_NONE, po0 = fa_ptr(&p->a, p->mesh[0].dobj + 0xC);

        if (po0 != FKST_NONE) {
            vd = fa_ptr(&p->a, po0 + 8);
        }
        while (vd != FKST_NONE && nuv < 4) {
            uint32_t attr = fa_u32(&p->a, vd);

            if (attr == 0xFF) {
                break;
            }
            if (attr >= 13 && attr <= 16) {
                uv_attr[nuv] = (int)attr;
                uv_rule(p, 0, (int)attr, &ur[nuv]);
                nuv++;
            }
            vd += 0x18;
        }
    }
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            fb_put(&pos, -720.0f + 16.0f * (float)c);
            fb_put(&pos, y);
            fb_put(&pos, -720.0f + 16.0f * (float)r);
        }
    }
    for (a = 0; a < nuv; a++) {
        if (!ur[a].planar) {
            for (k = 0; k < 4; k++) {
                fb_put(&extra[a], ur[a].corner[k][0]);
                fb_put(&extra[a], ur[a].corner[k][1]);
            }
        }
    }
    /* the sea from the line a cell off the shoreline out (the game's sea and the sunk ground meet there): whole water cells past it as
     * quads, the cells it crosses as their two triangles cut along it */
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            static const int corner_order[4][3] = { { 1, 1, 2 }, { 1, 0, 3 }, { 0, 0, 0 }, { 0, 1, 1 } }; /* SE, SW, NW, NE */
            float smin = 1e9f, smax = -1e9f;
            int tri;

            if (s->ids[r][c] != FKST_WATER) {
                continue;
            }
            for (k = 0; k < 4; k++) {
                float v = S[r + geo_dr[k]][c + geo_dc[k]];

                smin = fminf(smin, v), smax = fmaxf(smax, v);
            }
            if (smax <= 1.0f) {
                continue; /* the sunk ground's */
            }
            if (smin >= 1.0f) {
                for (k = 0; k < 4; k++) {
                    int g = (r + corner_order[k][0]) * FKST_VERTS + c + corner_order[k][1];

                    ib_put(&q, g);
                    ib_put(&q, 0);
                    for (a = 0; a < nuv; a++) {
                        ib_put(&q, ur[a].planar ? g : corner_order[k][2]);
                    }
                }
                nq++;
                continue;
            }
            for (tri = 0; tri < 2; tri++) {
                float px[4], pz[4];
                int pg[4], np = 0, e;

                for (e = 0; e < 3; e++) {
                    int ka = tri_k[tri][e], kb = tri_k[tri][(e + 1) % 3];
                    float sa = S[r + geo_dr[ka]][c + geo_dc[ka]], sb = S[r + geo_dr[kb]][c + geo_dc[kb]];

                    if (sa >= 1.0f) {
                        px[np] = (float)geo_dc[ka], pz[np] = (float)geo_dr[ka], pg[np] = (r + geo_dr[ka]) * FKST_VERTS + c + geo_dc[ka], np++;
                    }
                    if ((sa >= 1.0f) != (sb >= 1.0f)) {
                        float u = (1.0f - sa) / (sb - sa);

                        px[np] = (float)geo_dc[ka] + (float)(geo_dc[kb] - geo_dc[ka]) * u;
                        pz[np] = (float)geo_dr[ka] + (float)(geo_dr[kb] - geo_dr[ka]) * u;
                        pg[np] = -1, np++;
                    }
                }
                for (e = 1; e + 1 < np; e++) {
                    int vv[3] = { 0, e, e + 1 }, idx[3][5], b;

                    for (b = 0; b < 3; b++) {
                        int qq = vv[b], pidx = pg[qq];

                        if (pidx < 0) {
                            pidx = (int)(pos.n / 3);
                            fb_put(&pos, -720.0f + 16.0f * ((float)c + px[qq]));
                            fb_put(&pos, y);
                            fb_put(&pos, -720.0f + 16.0f * ((float)r + pz[qq]));
                        }
                        idx[b][0] = pidx;
                        for (a = 0; a < nuv; a++) {
                            if (ur[a].planar) {
                                idx[b][1 + a] = pidx;
                            } else {
                                float fx = px[qq], fz = pz[qq];
                                const float(*cu)[2] = (const float(*)[2])ur[a].corner;

                                idx[b][1 + a] = (int)(extra[a].n / 2);
                                fb_put(&extra[a], (cu[0][0] * (1 - fx) + cu[1][0] * fx) * (1 - fz) + (cu[3][0] * (1 - fx) + cu[2][0] * fx) * fz);
                                fb_put(&extra[a], (cu[0][1] * (1 - fx) + cu[1][1] * fx) * (1 - fz) + (cu[3][1] * (1 - fx) + cu[2][1] * fx) * fz);
                            }
                        }
                    }
                    {
                        /* faces up, as the quads (SE SW NW: clockwise seen from above) */
                        const float* A = pos.v + 3 * idx[0][0];
                        const float* B = pos.v + 3 * idx[1][0];
                        const float* C = pos.v + 3 * idx[2][0];
                        int order[3] = { 0, 1, 2 };

                        if ((B[0] - A[0]) * (C[2] - A[2]) - (B[2] - A[2]) * (C[0] - A[0]) < 0.0f) {
                            order[1] = 2, order[2] = 1;
                        }
                        for (b = 0; b < 3; b++) {
                            ib_put(&tq, idx[order[b]][0]);
                            ib_put(&tq, 0);
                            for (a = 0; a < nuv; a++) {
                                ib_put(&tq, idx[order[b]][1 + a]);
                            }
                        }
                    }
                    nt++;
                }
            }
        }
    }
    if (pos.n / 3 > 65535) {
        say(why, why_size, "the sea's coasts are too long for one mesh");
        free(pos.v), free(q.v), free(tq.v);
        for (a = 0; a < 4; a++) {
            free(extra[a].v);
        }
        return 0;
    }
    hw_init(&w);
    at[na++] = (FkstVAttr){ 9, 1, 12, hw_f32s(&w, pos.v, pos.n) };
    at[na++] = (FkstVAttr){ 10, 0, 12, hw_f32s(&w, up, 3) };
    for (a = 0; a < nuv; a++) {
        if (ur[a].planar) {
            size_t nv = pos.n / 3;
            float* uv = (float*)malloc(sizeof(float) * 2 * nv);

            for (k = 0; k < (int)nv; k++) {
                uv[2 * k] = (float)(ur[a].cu[0] * pos.v[3 * k] + ur[a].cu[1] * pos.v[3 * k + 2] + ur[a].cu[2]);
                uv[2 * k + 1] = (float)(ur[a].cv[0] * pos.v[3 * k] + ur[a].cv[1] * pos.v[3 * k + 2] + ur[a].cv[2]);
            }
            at[na++] = (FkstVAttr){ (uint32_t)uv_attr[a], 1, 8, hw_f32s(&w, uv, 2 * nv) };
            free(uv);
        } else {
            at[na++] = (FkstVAttr){ (uint32_t)uv_attr[a], 1, 8, hw_f32s(&w, extra[a].v, extra[a].n) };
        }
    }
    po = hw_pobj(&w, at, na, q.v, nq, tq.v, nt, FKST_NONE);
    mo = vg_clone_material(&w, p, 0);
    nanim = source_anims(p, 0, 0, ta, 8);
    ma = nanim > 0 ? hw_matanim(&w, ta, nanim, 1) : FKST_NONE;
    finish(&w, hw_scene(&w, hw_dobj(&w, mo, po, FKST_NONE), p->mesh[0].jflags, NULL, ma), out);
    free(pos.v), free(q.v), free(tq.v);
    for (a = 0; a < 4; a++) {
        free(extra[a].v);
    }
    return 1;
}

/* the surf: a band of quads along every coast (water on the right of each coast edge), each quad a third of the foam textures */
typedef struct SurfMask {
    float uv[4][2][2]; /* [line from the shore][along parity] */
    int ok[4][2];
} SurfMask;

typedef struct SurfCtx {
    const VgPiece* p;
    int cnt[4][2][8];
    float val[4][2][8][2];
    int nv[4][2];
} SurfCtx;

static void surf_poly(void* u, int n, const int (*idx)[24], const FkstAttr* attrs, int na)
{
    SurfCtx* sc = (SurfCtx*)u;
    const FkstAttr* t0 = NULL;
    const FkstAttr* t3 = NULL;
    int i, k;

    for (i = 0; i < na; i++) {
        if (attrs[i].attr == 13) {
            t0 = &attrs[i];
        } else if (attrs[i].attr == 16) {
            t3 = &attrs[i];
        }
    }
    if (t0 == NULL || t3 == NULL) {
        return;
    }
    float a4[4][3], m4[4][3];
    int al[4], amin = 99;

    if (n != 4) {
        return;
    }
    for (k = 0; k < 4; k++) {
        if (fkst_attr_read(&sc->p->a, t0, idx[k][13], a4[k]) < 2 || fkst_attr_read(&sc->p->a, t3, idx[k][16], m4[k]) < 2) {
            return;
        }
        al[k] = (int)floorf(a4[k][1] * 3.0f + 0.5f);
        amin = al[k] < amin ? al[k] : amin;
    }
    for (k = 0; k < n; k++) {
        float* m = m4[k];
        int line, par, j;

        line = (int)floorf((1.0f - a4[k][0]) * 3.0f + 0.5f);
        par = al[k] > amin; /* the quad's start corner along the coast (0) or its end (1) */
        if (line < 0 || line > 3) {
            continue;
        }
        for (j = 0; j < sc->nv[line][par]; j++) {
            if (fabsf(sc->val[line][par][j][0] - m[0]) < 2e-3f && fabsf(sc->val[line][par][j][1] - m[1]) < 2e-3f) {
                break;
            }
        }
        if (j == sc->nv[line][par] && j < 8) {
            sc->val[line][par][j][0] = m[0], sc->val[line][par][j][1] = m[1];
            sc->nv[line][par]++;
        }
        if (j < 8) {
            sc->cnt[line][par][j]++;
        }
    }
}

typedef struct Pt {
    float x, z;
} Pt;

typedef struct PtBuf {
    Pt* v;
    int n, cap;
} PtBuf;

static void pt_put(PtBuf* b, float x, float z)
{
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 256;
        b->v = (Pt*)realloc(b->v, sizeof(Pt) * (size_t)b->cap);
        if (b->v == NULL) {
            abort();
        }
    }
    b->v[b->n].x = x, b->v[b->n].z = z;
    b->n++;
}

/* points `step` apart along a chain (closed: not repeating the first; open: both ends) */
static void resample_pts(const Pt* p, int n, int closed, float step, PtBuf* out)
{
    int i, m = closed ? n : n - 1;
    float acc = 0, next = step;

    out->n = 0;
    pt_put(out, p[0].x, p[0].z);
    for (i = 0; i < m; i++) {
        const Pt* a = &p[i];
        const Pt* b = &p[(i + 1) % n];
        float len = hypotf(b->x - a->x, b->z - a->z);

        while (len > 0 && acc + len >= next - 1e-5f) {
            float t = (next - acc) / len;

            if (closed && i == m - 1 && t > 0.999f) {
                break; /* the start again */
            }
            if (!closed && i == m - 1 && t > 0.999f) {
                break; /* the end is added below */
            }
            pt_put(out, a->x + (b->x - a->x) * t, a->z + (b->z - a->z) * t);
            next += step;
        }
        acc += len;
    }
    if (!closed) {
        pt_put(out, p[n - 1].x, p[n - 1].z);
    }
}

/* the shoreline: the shore field's 0 contour over the grid's triangles (each cell cut north-west to south-east), as chains of points
 * (cells); a chain that comes back to its start is closed */
typedef struct ShoreSeg {
    int ea, eb; /* the two triangle sides it crosses, as edge keys */
    float ax, az, bx, bz;
    int used;
} ShoreSeg;

static int edge_key(int g1, int g2)
{
    int lo = g1 < g2 ? g1 : g2, hi = g1 < g2 ? g2 : g1, d = hi - lo;

    /* a grid point and its east, south or south-east neighbour */
    return lo * 3 + (d == 1 ? 0 : d == FKST_VERTS ? 1 : 2);
}

int vg_surf(FkstVg* vg, const FkstStage* s, FkstBuf* out, char* why, size_t why_size)
{
    static const int fallback[] = { 0, 3, 4, 10, 15 };
    static float S[FKST_VERTS][FKST_VERTS];
    static ShoreSeg seg[4 * FKST_CELLS * FKST_CELLS];
    static int by_edge[FKST_VERTS * FKST_VERTS * 3][2];
    static Pt chain[8 * FKST_CELLS * FKST_CELLS];
    static const int geo_dr[4] = { 0, 0, 1, 1 }, geo_dc[4] = { 0, 1, 1, 0 }; /* NW NE SE SW */
    static const int tri_k[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
    int ns = 0, r, c, st, i, k, line, nmesh = 0, nanim = 0;
    VgPiece* p;
    SurfMask sm;
    SurfCtx* sc;
    FkstHsdW w;
    uint32_t dl = FKST_NONE, dobjs[64];
    FkstTexAnim ta[32];
    float y;
    static const float up[3] = { 0, 1, 0 };

    if (!vg_shore(s, S)) {
        return 1;
    }
    for (i = 0; i < FKST_VERTS * FKST_VERTS * 3; i++) {
        by_edge[i][0] = by_edge[i][1] = -1;
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int tri;

            for (tri = 0; tri < 2; tri++) {
                float px[2], pz[2];
                int key[2], nx = 0, e;

                for (e = 0; e < 3; e++) {
                    int ka = tri_k[tri][e], kb = tri_k[tri][(e + 1) % 3];
                    int ga = (r + geo_dr[ka]) * FKST_VERTS + c + geo_dc[ka], gb = (r + geo_dr[kb]) * FKST_VERTS + c + geo_dc[kb];
                    float sa = S[r + geo_dr[ka]][c + geo_dc[ka]], sb = S[r + geo_dr[kb]][c + geo_dc[kb]];

                    if ((sa > 0.0f) != (sb > 0.0f) && nx < 2) {
                        float u = (0.0f - sa) / (sb - sa);

                        px[nx] = (float)(c + geo_dc[ka]) + (float)(geo_dc[kb] - geo_dc[ka]) * u;
                        pz[nx] = (float)(r + geo_dr[ka]) + (float)(geo_dr[kb] - geo_dr[ka]) * u;
                        key[nx] = edge_key(ga, gb);
                        nx++;
                    }
                }
                if (nx == 2 && key[0] != key[1]) {
                    ShoreSeg* q = &seg[ns];

                    q->ea = key[0], q->eb = key[1], q->ax = px[0], q->az = pz[0], q->bx = px[1], q->bz = pz[1], q->used = 0;
                    for (e = 0; e < 2; e++) {
                        int kk = e == 0 ? key[0] : key[1];

                        if (by_edge[kk][0] < 0) {
                            by_edge[kk][0] = ns;
                        } else {
                            by_edge[kk][1] = ns;
                        }
                    }
                    ns++;
                }
            }
        }
    }
    if (ns == 0) {
        return 1;
    }
    st = vg_source_stage(vg, s->tiles, 0, fallback, 5);
    p = st >= 0 ? vg_piece(vg, st, 0) : NULL;
    if (p == NULL) {
        say(why, why_size, "no game stage's surf piece can be read from the disc");
        return 0;
    }
    y = fmaxf(median_y(p, 0), 0.05f); /* over the shore's ground at height 0 (the game's surf lies at 0 to 0.05) */
    sc = (SurfCtx*)calloc(1, sizeof(SurfCtx));
    sc->p = p;
    for (i = 0; i < p->nmesh; i++) {
        fkst_arc_polys(&p->a, p->mesh[i].dobj, surf_poly, sc);
    }
    {
        static const float dv[4] = { 1.0f, 0.0f, 0.661f, 1.0f }, du[2] = { 0.01f, 0.238f };

        for (line = 0; line < 4; line++) {
            for (k = 0; k < 2; k++) {
                int best = -1, bn = 0, j;

                for (j = 0; j < sc->nv[line][k]; j++) {
                    if (sc->cnt[line][k][j] > bn) {
                        bn = sc->cnt[line][k][j];
                        best = j;
                    }
                }
                sm.uv[line][k][0] = best >= 0 ? sc->val[line][k][best][0] : du[k];
                sm.uv[line][k][1] = best >= 0 ? sc->val[line][k][best][1] : dv[line];
            }
        }
    }
    free(sc);
    hw_init(&w);
    for (i = 0; i < ns && nmesh < 64; i++) {
        int n = 0, closed = 0, j, nq = 0, cur, key, start_key, nres;
        FBuf pos = { 0 }, u0 = { 0 }, u3 = { 0 };
        IBuf q = { 0 };
        PtBuf res = { 0 };
        static Pt lines[4][4 * FKST_CELLS * FKST_CELLS];

        if (seg[i].used) {
            continue;
        }
        /* walk back to an open end first (a closed chain has none) */
        cur = i, key = seg[i].ea;
        for (j = 0; j < ns; j++) {
            int other = by_edge[key][0] == cur ? by_edge[key][1] : by_edge[key][0];

            if (other < 0 || other == i) {
                break;
            }
            key = seg[other].ea == key ? seg[other].eb : seg[other].ea;
            cur = other;
        }
        /* now walk forward from `cur`, entering through `key` */
        start_key = key;
        for (;;) {
            ShoreSeg* q2 = &seg[cur];
            int fwd = q2->ea == key, nxt;

            q2->used = 1;
            if (n == 0) {
                chain[n].x = fwd ? q2->ax : q2->bx, chain[n].z = fwd ? q2->az : q2->bz, n++;
            }
            chain[n].x = fwd ? q2->bx : q2->ax, chain[n].z = fwd ? q2->bz : q2->az, n++;
            key = fwd ? q2->eb : q2->ea;
            if (key == start_key) {
                closed = 1;
                n--; /* the start point again */
                break;
            }
            nxt = by_edge[key][0] == cur ? by_edge[key][1] : by_edge[key][0];
            if (nxt < 0 || seg[nxt].used) {
                break;
            }
            cur = nxt;
        }
        if (n < 3) {
            continue;
        }
        /* points about 18 units apart along the shoreline (a closed coast: a multiple of six, so the foam's pattern meets itself) */
        {
            float total = 0, step;
            int m = closed ? n : n - 1, segs;

            for (j = 0; j < m; j++) {
                const Pt* a = &chain[j];
                const Pt* b = &chain[(j + 1) % n];

                total += hypotf(b->x - a->x, b->z - a->z);
            }
            if (total < 2.0f) {
                continue;
            }
            segs = (int)floorf(total / 1.15f + 0.5f);
            if (closed) {
                segs = ((segs + 3) / 6) * 6;
                segs = segs < 6 ? 6 : segs;
            }
            segs = segs < 2 ? 2 : segs;
            step = total / (float)segs;
            resample_pts(chain, n, closed, step, &res);
        }
        nres = res.n;
        /* lines 1 to 3: from each shoreline point up the shore field (away from the land) to where it reads 1, 2 and 3; in a bay or a
         * strait the climb stops where the field stops rising (the middle), so the surf's lines never cross */
        for (j = 0; j < nres; j++) {
            float x = res.v[j].x, z = res.v[j].z, sv = shore_at(S, x, z);
            int steps = 0;

            lines[0][j] = res.v[j];
            for (line = 1; line < 4; line++) {
                while (sv < (float)line && steps < 200) {
                    float gx = shore_at(S, x + 0.1f, z) - shore_at(S, x - 0.1f, z), gz = shore_at(S, x, z + 0.1f) - shore_at(S, x, z - 0.1f);
                    float gl = hypotf(gx, gz), nx2, nz2, s2;

                    if (gl < 1e-5f) {
                        break;
                    }
                    nx2 = x + 0.05f * gx / gl, nz2 = z + 0.05f * gz / gl;
                    nx2 = nx2 < 0 ? 0 : nx2 > FKST_CELLS ? (float)FKST_CELLS : nx2;
                    nz2 = nz2 < 0 ? 0 : nz2 > FKST_CELLS ? (float)FKST_CELLS : nz2;
                    s2 = shore_at(S, nx2, nz2);
                    if (s2 <= sv + 1e-5f) {
                        break;
                    }
                    x = nx2, z = nz2, sv = s2;
                    steps++;
                }
                lines[line][j].x = x, lines[line][j].z = z;
            }
        }
        for (j = 0; j < (closed ? nres : nres - 1); j++) {
            int j2 = (j + 1) % nres;

            for (line = 0; line < 3; line++) { /* three quads across, as the game's surf: the shoreline to three cells out */
                int base = (int)(pos.n / 3), v[4], ex[4][4], a2;

                for (k = 0; k < 4; k++) {
                    int along = k == 1 || k == 2, ln = line + (k >= 2);
                    const Pt* pt = &lines[ln][along ? j2 : j];

                    fb_put(&pos, -720.0f + 16.0f * pt->x);
                    fb_put(&pos, y);
                    fb_put(&pos, -720.0f + 16.0f * pt->z);
                    fb_put(&u0, 1.0f - (float)ln / 3.0f);
                    fb_put(&u0, (float)((j % 3) + along) / 3.0f);
                    fb_put(&u3, sm.uv[ln][along][0]);
                    fb_put(&u3, sm.uv[ln][along][1]);
                    v[k] = base + k;
                }
                for (k = 0; k < 4; k++) {
                    for (a2 = 0; a2 < 4; a2++) {
                        ex[k][a2] = v[k];
                    }
                }
                put_quad(&q, pos.v, v, 0, (const int(*)[4])ex, 4);
                nq++;
            }
        }
        if (nq > 0 && pos.n / 3 < 65535) {
            FkstVAttr at[6];
            uint32_t a0 = hw_f32s(&w, u0.v, u0.n), mo, po;
            int src = nmesh % p->nmesh;

            at[0] = (FkstVAttr){ 9, 1, 12, hw_f32s(&w, pos.v, pos.n) };
            at[1] = (FkstVAttr){ 10, 0, 12, hw_f32s(&w, up, 3) };
            at[2] = (FkstVAttr){ 13, 1, 8, a0 };
            at[3] = (FkstVAttr){ 14, 1, 8, a0 };
            at[4] = (FkstVAttr){ 15, 1, 8, a0 };
            at[5] = (FkstVAttr){ 16, 1, 8, hw_f32s(&w, u3.v, u3.n) };
            po = hw_pobj(&w, at, 6, q.v, nq, NULL, 0, FKST_NONE);
            mo = vg_clone_material(&w, p, src);
            dobjs[nmesh] = hw_dobj(&w, mo, po, FKST_NONE);
            nanim += source_anims(p, src, nmesh, ta + nanim, 32 - nanim);
            nmesh++;
        }
        free(pos.v), free(u0.v), free(u3.v), free(q.v), free(res.v);
    }
    if (nmesh == 0) {
        hw_free(&w);
        return 1;
    }
    for (i = nmesh - 1; i >= 0; i--) {
        hw_ptr(&w, dobjs[i] + 4, dl);
        dl = dobjs[i];
    }
    finish(&w, hw_scene(&w, dl, p->mesh[0].jflags, NULL, nanim > 0 ? hw_matanim(&w, ta, nanim, nmesh) : FKST_NONE), out);
    return 1;
}
