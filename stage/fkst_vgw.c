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
        float g = (fx->f[r][c] - 0.5f) * 4.0f;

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
        t = (0.5f - fx->f[r1][c1]) / (fx->f[r2][c2] - fx->f[r1][c1]);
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
    {
        static float share[FKST_VERTS][FKST_VERTS], tmp[FKST_VERTS][FKST_VERTS];

        for (r = 0; r < FKST_VERTS; r++) {
            for (c = 0; c < FKST_VERTS; c++) {
                int n = 0, dr, dc;

                for (dr = -1; dr <= 0; dr++) {
                    for (dc = -1; dc <= 0; dc++) {
                        int rr = r + dr, cc = c + dc;

                        n += rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS && s->ids[rr][cc] == FKST_FOREST;
                    }
                }
                share[r][c] = (float)n / 4.0f;
            }
        }
        memcpy(tmp, share, sizeof(tmp));
        for (r = 1; r < FKST_VERTS - 1; r++) {
            for (c = 0; c < FKST_VERTS; c++) {
                tmp[r][c] = 0.25f * share[r - 1][c] + 0.5f * share[r][c] + 0.25f * share[r + 1][c];
            }
        }
        memcpy(fx->f, tmp, sizeof(tmp));
        for (r = 0; r < FKST_VERTS; r++) {
            for (c = 1; c < FKST_VERTS - 1; c++) {
                fx->f[r][c] = 0.25f * tmp[r][c - 1] + 0.5f * tmp[r][c] + 0.25f * tmp[r][c + 1];
            }
        }
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int pts[4][2] = { { r, c }, { r, c + 1 }, { r + 1, c + 1 }, { r + 1, c } };
            int ins[4], poly[8], kinds[8], np = 0, k;

            for (k = 0; k < 4; k++) {
                ins[k] = fx->f[pts[k][0]][pts[k][1]] >= 0.5f;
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

typedef struct Run {
    int line, a, b, nsucc, npred, succ, chain;
} Run;

typedef struct Strip {
    int o, n;          /* orientation (0: lines are rows, the strip runs north-south), runs */
    float along0;      /* the first boundary line */
    float centre[FKST_CELLS + 1], half[FKST_CELLS + 1];
} Strip;

static int is_river_cell(const FkstStage* s, int r, int c)
{
    return r >= 0 && r < FKST_CELLS && c >= 0 && c < FKST_CELLS && vg_is_river(s->ids[r][c]);
}

/* the river's strips: per connected river, runs of river cells across its long axis linked from line to line into chains */
static int river_strips(const FkstStage* s, Strip* out, int max)
{
    static int comp[FKST_CELLS][FKST_CELLS];
    static int stack[FKST_CELLS * FKST_CELLS * 2];
    static Run runs[FKST_CELLS * FKST_CELLS];
    int nc = 0, r, c, ns = 0;

    memset(comp, -1, sizeof(comp));
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int sp = 0, r0 = r, r1 = r, c0 = c, c1 = c, o, nr = 0, line, i, j;

            if (!is_river_cell(s, r, c) || comp[r][c] >= 0) {
                continue;
            }
            comp[r][c] = nc;
            stack[sp++] = r * FKST_CELLS + c;
            while (sp) {
                int v = stack[--sp], vr = v / FKST_CELLS, vc = v % FKST_CELLS, dr, dc;

                r0 = vr < r0 ? vr : r0, r1 = vr > r1 ? vr : r1, c0 = vc < c0 ? vc : c0, c1 = vc > c1 ? vc : c1;
                for (dr = -1; dr <= 1; dr++) {
                    for (dc = -1; dc <= 1; dc++) {
                        if (is_river_cell(s, vr + dr, vc + dc) && comp[vr + dr][vc + dc] < 0) {
                            comp[vr + dr][vc + dc] = nc;
                            stack[sp++] = (vr + dr) * FKST_CELLS + vc + dc;
                        }
                    }
                }
            }
            o = (r1 - r0) >= (c1 - c0) ? 0 : 1;
            for (line = o == 0 ? r0 : c0; line <= (o == 0 ? r1 : c1); line++) {
                int k = o == 0 ? c0 : r0, kend = o == 0 ? c1 : r1;

                while (k <= kend) {
                    int a;

                    while (k <= kend && comp[o == 0 ? line : k][o == 0 ? k : line] != nc) {
                        k++;
                    }
                    if (k > kend) {
                        break;
                    }
                    a = k;
                    while (k <= kend && comp[o == 0 ? line : k][o == 0 ? k : line] == nc) {
                        k++;
                    }
                    runs[nr].line = line, runs[nr].a = a, runs[nr].b = k - 1;
                    runs[nr].nsucc = runs[nr].npred = 0, runs[nr].succ = -1, runs[nr].chain = -1;
                    nr++;
                }
            }
            for (i = 0; i < nr; i++) {
                for (j = i + 1; j < nr; j++) {
                    if (runs[j].line == runs[i].line + 1 && runs[j].a <= runs[i].b + 1 && runs[i].a <= runs[j].b + 1) {
                        runs[i].nsucc++;
                        runs[i].succ = j;
                        runs[j].npred++;
                    }
                }
            }
            for (i = 0; i < nr && ns < max; i++) {
                Strip* st;
                int cur, k;

                if (runs[i].chain >= 0) {
                    continue;
                }
                st = &out[ns];
                memset(st, 0, sizeof(*st));
                st->o = o;
                st->along0 = (float)runs[i].line;
                cur = i;
                while (cur >= 0 && runs[cur].chain < 0 && st->n < FKST_CELLS) {
                    runs[cur].chain = ns;
                    st->centre[st->n] = (float)(runs[cur].a + runs[cur].b + 1) / 2.0f;
                    st->half[st->n] = (float)(runs[cur].b - runs[cur].a + 1) / 2.0f;
                    st->n++;
                    if (runs[cur].nsucc == 1 && runs[runs[cur].succ].npred == 1) {
                        cur = runs[cur].succ;
                    } else {
                        cur = -1;
                    }
                }
                /* boundaries: n + 1 lines */
                {
                    float cb[FKST_CELLS + 1], hb[FKST_CELLS + 1], t[FKST_CELLS + 1];
                    int pass;

                    for (k = 0; k <= st->n; k++) {
                        int a = k > 0 ? k - 1 : 0, b = k < st->n ? k : st->n - 1;

                        cb[k] = (st->centre[a] + st->centre[b]) / 2.0f;
                        hb[k] = (st->half[a] + st->half[b]) / 2.0f;
                    }
                    for (pass = 0; pass < 2; pass++) {
                        memcpy(t, cb, sizeof(float) * (size_t)(st->n + 1));
                        for (k = 1; k < st->n; k++) {
                            cb[k] = 0.25f * t[k - 1] + 0.5f * t[k] + 0.25f * t[k + 1];
                        }
                    }
                    memcpy(st->centre, cb, sizeof(float) * (size_t)(st->n + 1));
                    memcpy(st->half, hb, sizeof(float) * (size_t)(st->n + 1));
                }
                ns++;
            }
            nc++;
        }
    }
    return ns;
}

/* the water's height along a strip: 3 model units over the lowest grid point under it (the game's rivers: a bed at -8 world units,
 * the water at -1 model unit) */
static float strip_y(const FkstStage* s, const Strip* st, int k, float hw)
{
    int line = (int)st->along0 + k, a = (int)floorf(st->centre[k] - hw), b = (int)ceilf(st->centre[k] + hw), i;
    float m = 1e9f;

    a = a < 0 ? 0 : a;
    b = b > FKST_CELLS ? FKST_CELLS : b;
    line = line > FKST_CELLS ? FKST_CELLS : line;
    for (i = a; i <= b; i++) {
        float h = st->o == 0 ? s->h[line][i] : s->h[i][line];

        m = h < m ? h : m;
    }
    return m / 2.0f + 3.0f;
}

int vg_river(FkstVg* vg, const FkstStage* s, int layer, FkstBuf* out, char* why, size_t why_size)
{
    static const int fallback[] = { 7, 8, 11, 13, 14 };
    static Strip strips[64];
    static const float mask2[5] = { 0.734f, 0.266f, 0.016f, 0.266f, 0.734f };
    int ns = river_strips(s, strips, 64), piece = layer == 0 ? 2 : 4, cols = layer == 0 ? 5 : 2, st, i, j, k, nq = 0, nanim;
    VgPiece* p;
    FBuf pos = { 0 }, u0 = { 0 }, u1 = { 0 }, u2 = { 0 };
    IBuf q = { 0 };
    FkstHsdW w;
    FkstVAttr at[6];
    FkstTexAnim ta[8];
    uint32_t mo, po, ma;
    static const float up[3] = { 0, 1, 0 };

    if (ns == 0) {
        return 1;
    }
    st = vg_source_stage(vg, s->tiles, piece, fallback, 5);
    p = st >= 0 ? vg_piece(vg, st, piece) : NULL;
    if (p == NULL) {
        say(why, why_size, "no game stage's river piece %d can be read from the disc", piece);
        return 0;
    }
    for (i = 0; i < ns; i++) {
        const Strip* sp = &strips[i];
        int base = (int)(pos.n / 3);

        for (j = 0; j <= sp->n; j++) {
            float hw = sp->half[j] + 0.4f, along = -720.0f + 16.0f * (sp->along0 + (float)j), y = strip_y(s, sp, j, hw);

            for (k = 0; k < cols; k++) {
                float f = (float)k / (float)(cols - 1), across = -720.0f + 16.0f * (sp->centre[j] - hw + 2.0f * hw * f);

                fb_put(&pos, sp->o == 0 ? across : along);
                fb_put(&pos, y);
                fb_put(&pos, sp->o == 0 ? along : across);
                if (layer == 0) {
                    float v = 1.0f - (along + 720.0f) / 64.0f;

                    fb_put(&u0, f), fb_put(&u0, v);
                    fb_put(&u1, f), fb_put(&u1, v);
                    fb_put(&u2, 0.125f), fb_put(&u2, mask2[k]);
                } else {
                    float u = (-across - 210.0f) / 171.6f, v = (along + 720.0f) / 1440.0f;

                    fb_put(&u0, u), fb_put(&u0, v);
                    fb_put(&u1, 1.0f - u), fb_put(&u1, 1.0f - v);
                    fb_put(&u2, (j % 2) == 0 ? 0.994f : 0.756f), fb_put(&u2, 0.997f - 0.493f * f);
                }
            }
        }
        for (j = 0; j < sp->n; j++) {
            for (k = 0; k + 1 < cols; k++) {
                int v[4] = { base + (j + 1) * cols + k + 1, base + (j + 1) * cols + k, base + j * cols + k, base + j * cols + k + 1 };
                int ex[4][4];
                int e;

                for (e = 0; e < 4; e++) {
                    ex[e][0] = ex[e][1] = ex[e][2] = v[e];
                }
                put_quad(&q, pos.v, v, 0, (const int(*)[4])ex, 3);
                nq++;
            }
        }
    }
    if (pos.n / 3 > 65535) {
        say(why, why_size, "the rivers are too long for one mesh");
        free(pos.v), free(u0.v), free(u1.v), free(u2.v), free(q.v);
        return 0;
    }
    hw_init(&w);
    at[0] = (FkstVAttr){ 9, 1, 12, hw_f32s(&w, pos.v, pos.n) };
    at[1] = (FkstVAttr){ 10, 0, 12, hw_f32s(&w, up, 3) };
    at[2] = (FkstVAttr){ 13, 1, 8, hw_f32s(&w, u0.v, u0.n) };
    at[3] = (FkstVAttr){ 14, 1, 8, hw_f32s(&w, u1.v, u1.n) };
    at[4] = (FkstVAttr){ 15, 1, 8, hw_f32s(&w, u2.v, u2.n) };
    po = hw_pobj(&w, at, 5, q.v, nq, NULL, 0, FKST_NONE);
    mo = vg_clone_material(&w, p, 0);
    nanim = source_anims(p, 0, 0, ta, 8);
    ma = nanim > 0 ? hw_matanim(&w, ta, nanim, 1) : FKST_NONE;
    finish(&w, hw_scene(&w, hw_dobj(&w, mo, po, FKST_NONE), p->mesh[0].jflags, NULL, ma), out);
    free(pos.v), free(u0.v), free(u1.v), free(u2.v), free(q.v);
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
    int r, c, k;

    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int high = 0;

            if (!is_river_cell(s, r, c)) {
                continue;
            }
            /* every corner as high as the banks near it (Carve river beds puts each at least 2.8 units below them) */
            for (k = 0; k < 4; k++) {
                int vr = r + (k >> 1), vc = c + (k & 1);

                high += s->h[vr][vc] > bank_at(s, vr, vc) - 1.5f;
            }
            if (high == 4) {
                *cx = c, *cz = r;
                return 1;
            }
        }
    }
    return 0;
}

int fkst_carve_rivers(FkstStage* s)
{
    static float nh[FKST_VERTS][FKST_VERTS];
    int r, c, n = 0;

    memcpy(nh, s->h, sizeof(nh));
    for (r = 0; r <= FKST_CELLS; r++) {
        for (c = 0; c <= FKST_CELLS; c++) {
            float e = 99.0f, wgt, bank;
            int dr, dc;

            if (!touches_river(s, r, c)) {
                continue;
            }
            for (dr = -4; dr <= 3; dr++) {
                for (dc = -4; dc <= 3; dc++) {
                    int rr = r + dr, cc = c + dc;

                    if (rr < 0 || cc < 0 || rr >= FKST_CELLS || cc >= FKST_CELLS || is_river_cell(s, rr, cc)) {
                        continue;
                    }
                    e = fminf(e, sqrtf(((float)cc + 0.5f - (float)c) * ((float)cc + 0.5f - (float)c) + ((float)rr + 0.5f - (float)r) * ((float)rr + 0.5f - (float)r)));
                }
            }
            bank = bank_at(s, r, c);
            wgt = (e - 0.7f) / 0.9f;
            wgt = wgt < 0 ? 0 : wgt > 1 ? 1 : wgt;
            /* the points along the banks still dip a little, so that a narrow river has a bed too */
            if (wgt < 0.35f) {
                wgt = 0.35f;
            }
            if (bank - 8.0f * wgt < nh[r][c] - 0.001f) {
                nh[r][c] = bank - 8.0f * wgt;
                n++;
            }
        }
    }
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

int vg_sea(FkstVg* vg, const FkstStage* s, int layer, FkstBuf* out, char* why, size_t why_size)
{
    static const int fallback[] = { 0, 3, 4, 10, 15 };
    static uint8_t cover[FKST_CELLS][FKST_CELLS];
    int piece = layer == 0 ? 1 : 3, st, r, c, any = 0, nq = 0, na = 0, k, nanim, a;
    VgPiece* p;
    FkstHsdW w;
    FkstVAttr at[8];
    UvRule ur[4];
    int uv_attr[4], nuv = 0;
    IBuf q = { 0 };
    float y;
    uint32_t mo, ma, po;
    FkstTexAnim ta[8];
    static const float up[3] = { 0, 1, 0 };
    float* pos;

    memset(cover, 0, sizeof(cover));
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            if (s->ids[r][c] == FKST_WATER) {
                int dr, dc, shore = 0;

                any = 1;
                /* the game's sea begins a cell out: the water cells next to land carry the ground's sunk shore (fkst_vg.c) */
                for (dr = -1; dr <= 1; dr++) {
                    for (dc = -1; dc <= 1; dc++) {
                        int rr = r + dr, cc = c + dc;

                        shore |= rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS && s->ids[rr][cc] != FKST_WATER;
                    }
                }
                cover[r][c] = (uint8_t)!shore;
            }
        }
    }
    if (!any) {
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
    pos = (float*)malloc(sizeof(float) * 3 * FKST_VERTS * FKST_VERTS);
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            pos[3 * (r * FKST_VERTS + c)] = -720.0f + 16.0f * (float)c;
            pos[3 * (r * FKST_VERTS + c) + 1] = y;
            pos[3 * (r * FKST_VERTS + c) + 2] = -720.0f + 16.0f * (float)r;
        }
    }
    hw_init(&w);
    at[na++] = (FkstVAttr){ 9, 1, 12, hw_f32s(&w, pos, 3 * FKST_VERTS * FKST_VERTS) };
    at[na++] = (FkstVAttr){ 10, 0, 12, hw_f32s(&w, up, 3) };
    for (a = 0; a < nuv; a++) {
        float* uv = (float*)malloc(sizeof(float) * 2 * FKST_VERTS * FKST_VERTS);

        if (ur[a].planar) {
            for (k = 0; k < FKST_VERTS * FKST_VERTS; k++) {
                uv[2 * k] = (float)(ur[a].cu[0] * pos[3 * k] + ur[a].cu[1] * pos[3 * k + 2] + ur[a].cu[2]);
                uv[2 * k + 1] = (float)(ur[a].cv[0] * pos[3 * k] + ur[a].cv[1] * pos[3 * k + 2] + ur[a].cv[2]);
            }
            at[na++] = (FkstVAttr){ (uint32_t)uv_attr[a], 1, 8, hw_f32s(&w, uv, 2 * FKST_VERTS * FKST_VERTS) };
        } else {
            at[na++] = (FkstVAttr){ (uint32_t)uv_attr[a], 1, 8, hw_f32s(&w, &ur[a].corner[0][0], 8) };
        }
        free(uv);
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            static const int corner_order[4][3] = { { 1, 1, 2 }, { 1, 0, 3 }, { 0, 0, 0 }, { 0, 1, 1 } }; /* SE, SW, NW, NE */

            if (!cover[r][c]) {
                continue;
            }
            for (k = 0; k < 4; k++) {
                int g = (r + corner_order[k][0]) * FKST_VERTS + c + corner_order[k][1];

                ib_put(&q, g);
                ib_put(&q, 0);
                for (a = 0; a < nuv; a++) {
                    ib_put(&q, ur[a].planar ? g : corner_order[k][2]);
                }
            }
            nq++;
        }
    }
    po = hw_pobj(&w, at, na, q.v, nq, NULL, 0, FKST_NONE);
    mo = vg_clone_material(&w, p, 0);
    nanim = source_anims(p, 0, 0, ta, 8);
    ma = nanim > 0 ? hw_matanim(&w, ta, nanim, 1) : FKST_NONE;
    finish(&w, hw_scene(&w, hw_dobj(&w, mo, po, FKST_NONE), p->mesh[0].jflags, NULL, ma), out);
    free(pos);
    free(q.v);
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

int vg_surf(FkstVg* vg, const FkstStage* s, FkstBuf* out, char* why, size_t why_size)
{
    static const int fallback[] = { 0, 3, 4, 10, 15 };
    /* coast edges on the grid: from point a to point b with the water on the right */
    static int ea[4 * FKST_CELLS * FKST_CELLS], eb[4 * FKST_CELLS * FKST_CELLS];
    static uint8_t used[4 * FKST_CELLS * FKST_CELLS];
    static Pt chain[4 * FKST_CELLS * FKST_CELLS], tmp[8 * FKST_CELLS * FKST_CELLS];
    int ne = 0, r, c, st, i, k, line, nmesh = 0, nanim = 0;
    VgPiece* p;
    SurfMask sm;
    SurfCtx* sc;
    FkstHsdW w;
    uint32_t dl = FKST_NONE, dobjs[64];
    FkstTexAnim ta[32];
    float y;
    static const float up[3] = { 0, 1, 0 };

    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int wa = s->ids[r][c] == FKST_WATER;

            if (c + 1 < FKST_CELLS && wa != (s->ids[r][c + 1] == FKST_WATER)) { /* the side x = c + 1 */
                int top = r * FKST_VERTS + c + 1, bot = (r + 1) * FKST_VERTS + c + 1;

                ea[ne] = wa ? top : bot, eb[ne] = wa ? bot : top, ne++; /* water west: south; water east: north */
            }
            if (r + 1 < FKST_CELLS && wa != (s->ids[r + 1][c] == FKST_WATER)) { /* the side z = r + 1 */
                int lft = (r + 1) * FKST_VERTS + c, rgt = (r + 1) * FKST_VERTS + c + 1;

                ea[ne] = wa ? rgt : lft, eb[ne] = wa ? lft : rgt, ne++; /* water north: west; water south: east */
            }
        }
    }
    if (ne == 0) {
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
    memset(used, 0, (size_t)ne);
    hw_init(&w);
    for (i = 0; i < ne && nmesh < 64; i++) {
        int n = 0, cur = i, closed = 0, m, j, pass, nq = 0;
        FBuf pos = { 0 }, u0 = { 0 }, u3 = { 0 };
        IBuf q = { 0 };
        float total = 0;
        Pt* res;
        int nres = 0;

        if (used[i]) {
            continue;
        }
        while (cur >= 0) {
            used[cur] = 1;
            if (n == 0) {
                chain[n].x = (float)(ea[cur] % FKST_VERTS), chain[n].z = (float)(ea[cur] / FKST_VERTS), n++;
            }
            chain[n].x = (float)(eb[cur] % FKST_VERTS), chain[n].z = (float)(eb[cur] / FKST_VERTS), n++;
            if (eb[cur] == ea[i]) {
                closed = 1;
                break;
            }
            {
                int nxt = -1;

                for (j = 0; j < ne; j++) {
                    if (!used[j] && ea[j] == eb[cur]) {
                        nxt = j;
                        break;
                    }
                }
                cur = nxt;
            }
        }
        if (n < 3) {
            continue;
        }
        /* two rounds of corner cutting round the staircase of cells */
        for (pass = 0; pass < 2; pass++) {
            m = 0;
            if (!closed) {
                tmp[m++] = chain[0];
            }
            for (j = 0; j + 1 < n; j++) {
                Pt a = chain[j], b = chain[j + 1];

                tmp[m].x = 0.75f * a.x + 0.25f * b.x, tmp[m].z = 0.75f * a.z + 0.25f * b.z, m++;
                tmp[m].x = 0.25f * a.x + 0.75f * b.x, tmp[m].z = 0.25f * a.z + 0.75f * b.z, m++;
            }
            if (closed) {
                tmp[m++] = tmp[0];
            } else {
                tmp[m++] = chain[n - 1];
            }
            memcpy(chain, tmp, sizeof(Pt) * (size_t)m);
            n = m;
        }
        for (j = 0; j + 1 < n; j++) {
            total += sqrtf((chain[j + 1].x - chain[j].x) * (chain[j + 1].x - chain[j].x) + (chain[j + 1].z - chain[j].z) * (chain[j + 1].z - chain[j].z));
        }
        {
            int segs = (int)(total / 1.05f + 0.5f), sgi = 0;
            float acc = 0, step;

            if (segs < 2) {
                continue;
            }
            step = total / (float)segs;
            res = tmp;
            res[nres++] = chain[0];
            for (j = 0; j + 1 < n && nres <= segs; j++) {
                float len = sqrtf((chain[j + 1].x - chain[j].x) * (chain[j + 1].x - chain[j].x) + (chain[j + 1].z - chain[j].z) * (chain[j + 1].z - chain[j].z));

                while (len > 0 && acc + len >= step * (float)(sgi + 1) - 1e-4f && nres <= segs) {
                    float t = (step * (float)(sgi + 1) - acc) / len;

                    res[nres].x = chain[j].x + (chain[j + 1].x - chain[j].x) * t;
                    res[nres].z = chain[j].z + (chain[j + 1].z - chain[j].z) * t;
                    nres++;
                    sgi++;
                }
                acc += len;
            }
        }
        for (j = 0; j + 1 < nres; j++) {
            Pt nn[2];
            int e, a2;

            for (e = 0; e < 2; e++) {
                int ix = j + e, ia = ix > 0 ? ix - 1 : (closed ? nres - 2 : 0), ib = ix + 1 < nres ? ix + 1 : (closed ? 1 : nres - 1);
                float tx = res[ib].x - res[ia].x, tz = res[ib].z - res[ia].z, l = sqrtf(tx * tx + tz * tz);

                if (l < 1e-6f) {
                    l = 1;
                }
                nn[e].x = -tz / l, nn[e].z = tx / l; /* the right-hand side: the water */
            }
            for (line = 0; line < 1; line++) { /* one quad across, as the game's surf: from a quarter of a cell off the shore to a cell further out */
                int base = (int)(pos.n / 3), v[4], ex[4][4];
                static const float off[4] = { 0.25f, 1.25f, 2.25f, 3.25f };

                for (k = 0; k < 4; k++) {
                    int along = k == 1 || k == 2, ln = line + (k >= 2);
                    float px = res[j + along].x + nn[along].x * off[ln], pz = res[j + along].z + nn[along].z * off[ln];
                    int par = along; /* the mask: the quad's start or end along the coast */

                    fb_put(&pos, -720.0f + 16.0f * px);
                    fb_put(&pos, y);
                    fb_put(&pos, -720.0f + 16.0f * pz);
                    fb_put(&u0, 1.0f - (float)ln / 3.0f);
                    fb_put(&u0, (float)((j % 3) + along) / 3.0f);
                    fb_put(&u3, sm.uv[ln][par][0]);
                    fb_put(&u3, sm.uv[ln][par][1]);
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
            dobjs[nmesh] = 0;
            dobjs[nmesh] = po;
            dobjs[nmesh] = hw_dobj(&w, mo, po, FKST_NONE);
            nanim += source_anims(p, src, nmesh, ta + nanim, 32 - nanim);
            nmesh++;
        }
        free(pos.v), free(u0.v), free(u3.v), free(q.v);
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
