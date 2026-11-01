/*
 * fkst_curve: roads, rivers and coasts drawn as smooth lines (fkst.h "curves", STAGES.md "Curves").
 *
 *   - the line: a centripetal Catmull-Rom spline through the control points (it passes through every point and never loops between
 *     two close ones), closed for a coast;
 *   - the derived cells: a road's and a river's cells are those whose middle lies within the cells' half-width of the line, made
 *     4-connected (a diagonal step gets the cell nearer the line, so the tile set's transitions meet and units walk through); a coast's
 *     are those whose middle lies inside its shape. They sit over the painted cells: coasts (water) first, then islands, rivers, roads
 *     on top; a wall painted by hand stays a wall. The painted cell under a curve is kept (FkstStage::under) and comes back when the curve
 *     moves away;
 *   - the shapes the pieces are made from (fkst_vshape.c calls in here): a river curve is a river line of its own (its drawn middle line
 *     and width, sections a cell apart as the game's), forks where a river ends on another; a coast's shoreline is the drawn line (the
 *     shore field is its exact signed distance near it, so the surf's line 0 lies on it and lines 1 to 3 are its offsets);
 *   - the checks.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fkst_vg_priv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RW (FKST_CELLS * VG_RN)

static const char* const k_kind_names[FKST_CURVE_KINDS] = { "road", "river", "coast" };

const char* fkst_curve_kind_name(int kind)
{
    return kind >= 0 && kind < FKST_CURVE_KINDS ? k_kind_names[kind] : "curve";
}

void fkst_curve_width_range(int kind, float* lo, float* hi, float* def)
{
    if (kind == FKST_CURVE_RIVER) {
        *lo = 1.0f, *hi = 9.0f, *def = 2.5f;
    } else {
        /* a road shows about a cell narrower than its cells: each grid point takes the material most of its four cells have, so the
         * points along its edge go to the ground beside it. Under two cells the tile set would show it in pieces; three by default */
        *lo = 2.0f, *hi = 6.0f, *def = kind == FKST_CURVE_ROAD ? 3.0f : 0.0f;
    }
}

float fkst_curve_cell_hw(const FkstCurve* c)
{
    float lo, hi, def, w;

    fkst_curve_width_range(c->kind, &lo, &hi, &def);
    w = c->width < lo ? lo : c->width > hi ? hi : c->width;
    return c->kind == FKST_CURVE_RIVER ? w * 0.5f / 0.82f : w * 0.5f;
}

/* ---- the spline -------------------------------------------------------------------------------------------------------------- */

typedef struct Poly {
    float* v; /* (x, z) pairs */
    float* t; /* the spline position of each point: segment + t (dense lines only) */
    int n, cap;
} Poly;

static void poly_put(Poly* p, float x, float z, float t)
{
    if (p->n == p->cap) {
        p->cap = p->cap ? p->cap * 2 : 256;
        p->v = (float*)realloc(p->v, sizeof(float) * 2 * (size_t)p->cap);
        p->t = (float*)realloc(p->t, sizeof(float) * (size_t)p->cap);
        if (p->v == NULL || p->t == NULL) {
            abort();
        }
    }
    p->v[2 * p->n] = x, p->v[2 * p->n + 1] = z, p->t[p->n] = t;
    p->n++;
}

static void poly_free(Poly* p)
{
    free(p->v);
    free(p->t);
    memset(p, 0, sizeof(*p));
}

static int closed_of(const FkstCurve* c)
{
    return c->kind == FKST_CURVE_COAST;
}

static int seg_count(const FkstCurve* c)
{
    if (c->n < 2) {
        return 0;
    }
    return closed_of(c) && c->n >= 3 ? c->n : c->n - 1;
}

/* the four points of segment i (open ends reflected) */
static void seg_ctrl(const FkstCurve* c, int i, float q[4][2])
{
    int n = c->n, k;

    for (k = 0; k < 4; k++) {
        int j = i - 1 + k;

        if (closed_of(c) && n >= 3) {
            j = ((j % n) + n) % n;
            q[k][0] = c->p[j][0], q[k][1] = c->p[j][1];
        } else if (j < 0) {
            q[k][0] = 2 * c->p[0][0] - c->p[1][0], q[k][1] = 2 * c->p[0][1] - c->p[1][1];
        } else if (j >= n) {
            q[k][0] = 2 * c->p[n - 1][0] - c->p[n - 2][0], q[k][1] = 2 * c->p[n - 1][1] - c->p[n - 2][1];
        } else {
            q[k][0] = c->p[j][0], q[k][1] = c->p[j][1];
        }
    }
}

static void cr_point(float q[4][2], float t, float* ox, float* oz)
{
    float k[4], a1[2], a2[2], a3[2], b1[2], b2[2], tt;
    int i, d;

    k[0] = 0;
    for (i = 1; i < 4; i++) {
        float dd = hypotf(q[i][0] - q[i - 1][0], q[i][1] - q[i - 1][1]);

        k[i] = k[i - 1] + sqrtf(dd > 1e-4f ? dd : 1e-4f);
    }
    tt = k[1] + (k[2] - k[1]) * t;
    for (d = 0; d < 2; d++) {
        a1[d] = (k[1] - tt) / (k[1] - k[0]) * q[0][d] + (tt - k[0]) / (k[1] - k[0]) * q[1][d];
        a2[d] = (k[2] - tt) / (k[2] - k[1]) * q[1][d] + (tt - k[1]) / (k[2] - k[1]) * q[2][d];
        a3[d] = (k[3] - tt) / (k[3] - k[2]) * q[2][d] + (tt - k[2]) / (k[3] - k[2]) * q[3][d];
        b1[d] = (k[2] - tt) / (k[2] - k[0]) * a1[d] + (tt - k[0]) / (k[2] - k[0]) * a2[d];
        b2[d] = (k[3] - tt) / (k[3] - k[1]) * a2[d] + (tt - k[1]) / (k[3] - k[1]) * a3[d];
    }
    *ox = (k[2] - tt) / (k[2] - k[1]) * b1[0] + (tt - k[1]) / (k[2] - k[1]) * b2[0];
    *oz = (k[2] - tt) / (k[2] - k[1]) * b1[1] + (tt - k[1]) / (k[2] - k[1]) * b2[1];
}

/* the line about every `fine` cells, with each point's spline position (closed: the first point not repeated) */
static void dense(const FkstCurve* c, float fine, Poly* out)
{
    int ns = seg_count(c), i, k;

    out->n = 0;
    if (c->n == 1) {
        poly_put(out, c->p[0][0], c->p[0][1], 0);
    }
    for (i = 0; i < ns; i++) {
        float q[4][2], len;
        int sub;

        seg_ctrl(c, i, q);
        len = hypotf(q[2][0] - q[1][0], q[2][1] - q[1][1]);
        sub = (int)ceilf(len / fine);
        sub = sub < 2 ? 2 : sub > 400 ? 400 : sub;
        for (k = 0; k < sub; k++) {
            float x, z;

            cr_point(q, (float)k / (float)sub, &x, &z);
            poly_put(out, x, z, (float)i + (float)k / (float)sub);
        }
    }
    if (ns > 0 && !(closed_of(c) && c->n >= 3)) {
        poly_put(out, c->p[c->n - 1][0], c->p[c->n - 1][1], (float)ns);
    }
}

/* resample a polyline at `step` along it (closed: not repeating the first point) */
static void resample(const float* p, int n, int closed, float step, Poly* out)
{
    float total = 0, acc = 0, next;
    int i, segs, m = closed ? n : n - 1;

    out->n = 0;
    for (i = 0; i < m; i++) {
        const float* a = p + 2 * i;
        const float* b = p + 2 * ((i + 1) % n);

        total += hypotf(b[0] - a[0], b[1] - a[1]);
    }
    if (n < 2 || total < 1e-4f) {
        if (n > 0) {
            poly_put(out, p[0], p[1], 0);
        }
        return;
    }
    segs = (int)floorf(total / step + 0.5f);
    segs = segs < 1 ? 1 : segs;
    step = total / (float)segs;
    poly_put(out, p[0], p[1], 0);
    next = step;
    for (i = 0; i < m && out->n < segs; i++) {
        const float* a = p + 2 * i;
        const float* b = p + 2 * ((i + 1) % n);
        float len = hypotf(b[0] - a[0], b[1] - a[1]);

        while (len > 0 && acc + len >= next - 1e-5f && out->n < segs) {
            float t = (next - acc) / len;

            poly_put(out, a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, 0);
            next += step;
        }
        acc += len;
    }
    if (!closed) {
        poly_put(out, p[2 * (n - 1)], p[2 * (n - 1) + 1], 0);
    }
}

int fkst_curve_sample(const FkstCurve* c, float step, float* out, int max)
{
    Poly d = { 0 }, r = { 0 };
    int i, n;

    dense(c, 0.1f, &d);
    resample(d.v, d.n, closed_of(c) && c->n >= 3, step, &r);
    n = r.n < max ? r.n : max;
    for (i = 0; i < n; i++) {
        out[2 * i] = r.v[2 * i], out[2 * i + 1] = r.v[2 * i + 1];
    }
    poly_free(&d);
    poly_free(&r);
    return n;
}

static float seg_dist(float px, float pz, const float* a, const float* b, float* tt)
{
    float dx = b[0] - a[0], dz = b[1] - a[1], l2 = dx * dx + dz * dz, t = 0;

    if (l2 > 1e-12f) {
        t = ((px - a[0]) * dx + (pz - a[1]) * dz) / l2;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
    }
    if (tt != NULL) {
        *tt = t;
    }
    return hypotf(a[0] + dx * t - px, a[1] + dz * t - pz);
}

/* ---- the shape's inside (scanlines) -------------------------------------------------------------------------------------------- */

static int cmp_float(const void* a, const void* b)
{
    float x = *(const float*)a, y = *(const float*)b;

    return x < y ? -1 : x > y;
}

/* marks out[y * w + x] = val where the sample's middle ((x + 0.5) / res, (y + 0.5) / res) lies inside the closed polygon */
static void poly_fill(const float* p, int n, float res, int w, uint8_t* out, uint8_t val)
{
    float* xs = (float*)malloc(sizeof(float) * (size_t)(n + 2));
    int y, i;

    if (xs == NULL) {
        abort();
    }
    for (y = 0; y < w; y++) {
        float yc = ((float)y + 0.5f) / res;
        int m = 0;

        for (i = 0; i < n; i++) {
            const float* a = p + 2 * i;
            const float* b = p + 2 * ((i + 1) % n);

            if ((a[1] <= yc) != (b[1] <= yc)) {
                xs[m++] = a[0] + (yc - a[1]) / (b[1] - a[1]) * (b[0] - a[0]);
            }
        }
        qsort(xs, (size_t)m, sizeof(float), cmp_float);
        for (i = 0; i + 1 < m; i += 2) {
            int x0 = (int)ceilf(xs[i] * res - 0.5f), x1 = (int)floorf(xs[i + 1] * res - 0.5f), x;

            x0 = x0 < 0 ? 0 : x0;
            x1 = x1 >= w ? w - 1 : x1;
            for (x = x0; x <= x1; x++) {
                out[y * w + x] = val;
            }
        }
    }
    free(xs);
}

int fkst_curve_inside(const FkstCurve* c, float x, float z)
{
    Poly d = { 0 };
    int i, in = 0;

    if (!closed_of(c) || c->n < 3) {
        return 0;
    }
    dense(c, 0.25f, &d);
    for (i = 0; i < d.n; i++) {
        const float* a = d.v + 2 * i;
        const float* b = d.v + 2 * ((i + 1) % d.n);

        if ((a[1] <= z) != (b[1] <= z) && x < a[0] + (z - a[1]) / (b[1] - a[1]) * (b[0] - a[0])) {
            in = !in;
        }
    }
    poly_free(&d);
    return in;
}

/* ---- the derived cells ------------------------------------------------------------------------------------------------------- */

int fkst_curve_cells(const FkstStage* s, int ci, uint8_t out[FKST_CELLS][FKST_CELLS])
{
    if (ci < 0 || ci >= s->n_curves) {
        memset(out, 0, FKST_CELLS * FKST_CELLS);
        return 0;
    }
    return fkst_curve_cells_of(&s->curve[ci], out);
}

int fkst_curve_cells_of(const FkstCurve* c, uint8_t out[FKST_CELLS][FKST_CELLS])
{
    Poly d = { 0 };
    int i, x, z, n = 0, pass;
    static float dm[FKST_CELLS][FKST_CELLS];

    memset(out, 0, FKST_CELLS * FKST_CELLS);
    if (c->n < 1) {
        return 0;
    }
    if (closed_of(c)) {
        if (c->n < 3) {
            return 0;
        }
        dense(c, 0.25f, &d);
        poly_fill(d.v, d.n, 1.0f, FKST_CELLS, &out[0][0], 1);
    } else {
        float hw = fkst_curve_cell_hw(c);

        for (z = 0; z < FKST_CELLS; z++) {
            for (x = 0; x < FKST_CELLS; x++) {
                dm[z][x] = 1e9f;
            }
        }
        dense(c, 0.25f, &d);
        for (i = 0; i + 1 < d.n || (d.n == 1 && i == 0); i++) {
            const float* a = d.v + 2 * i;
            const float* b = d.n == 1 ? a : d.v + 2 * (i + 1);
            int x0 = (int)floorf(fminf(a[0], b[0]) - hw - 2), x1 = (int)ceilf(fmaxf(a[0], b[0]) + hw + 2);
            int z0 = (int)floorf(fminf(a[1], b[1]) - hw - 2), z1 = (int)ceilf(fmaxf(a[1], b[1]) + hw + 2);

            for (z = z0 < 0 ? 0 : z0; z <= z1 && z < FKST_CELLS; z++) {
                for (x = x0 < 0 ? 0 : x0; x <= x1 && x < FKST_CELLS; x++) {
                    float dd = seg_dist((float)x + 0.5f, (float)z + 0.5f, a, b, NULL);

                    if (dd < dm[z][x]) {
                        dm[z][x] = dd;
                    }
                }
            }
        }
        for (z = 0; z < FKST_CELLS; z++) {
            for (x = 0; x < FKST_CELLS; x++) {
                out[z][x] = dm[z][x] <= hw;
            }
        }
        /* 4-connected: a diagonal step gets the cell nearer the line */
        for (pass = 0; pass < 2; pass++) {
            for (z = 0; z + 1 < FKST_CELLS; z++) {
                for (x = 0; x + 1 < FKST_CELLS; x++) {
                    if (out[z][x] && out[z + 1][x + 1] && !out[z][x + 1] && !out[z + 1][x]) {
                        if (dm[z][x + 1] <= dm[z + 1][x]) {
                            out[z][x + 1] = 1;
                        } else {
                            out[z + 1][x] = 1;
                        }
                    }
                    if (out[z][x + 1] && out[z + 1][x] && !out[z][x] && !out[z + 1][x + 1]) {
                        if (dm[z][x] <= dm[z + 1][x + 1]) {
                            out[z][x] = 1;
                        } else {
                            out[z + 1][x + 1] = 1;
                        }
                    }
                }
            }
        }
    }
    poly_free(&d);
    for (z = 0; z < FKST_CELLS; z++) {
        for (x = 0; x < FKST_CELLS; x++) {
            n += out[z][x];
        }
    }
    return n;
}

int fkst_curves_apply(FkstStage* s)
{
    static uint8_t k[FKST_CELLS][FKST_CELLS], who[FKST_CELLS][FKST_CELLS], m[FKST_CELLS][FKST_CELLS], before[FKST_CELLS][FKST_CELLS];
    static const int order[4][2] = { { FKST_CURVE_COAST, 0 }, { FKST_CURVE_COAST, 1 }, { FKST_CURVE_RIVER, 0 }, { FKST_CURVE_ROAD, 0 } };
    int x, z, o, i, changed = 0;

    memcpy(before, s->ids, sizeof(before));
    /* the painted cells back */
    for (z = 0; z < FKST_CELLS; z++) {
        for (x = 0; x < FKST_CELLS; x++) {
            if (s->cov[z][x]) {
                s->ids[z][x] = s->under[z][x];
                s->cov[z][x] = 0;
            }
        }
    }
    if (s->n_curves < 0) {
        s->n_curves = 0;
    }
    if (s->n_curves > FKST_CURVES) {
        s->n_curves = FKST_CURVES;
    }
    memset(k, 0xFF, sizeof(k)); /* 0xFF: the painted cell; 0xFE: the painted cell again (an island over a water shape) */
    memset(who, 0, sizeof(who));
    for (o = 0; o < 4; o++) {
        for (i = 0; i < s->n_curves; i++) {
            const FkstCurve* c = &s->curve[i];

            if (c->kind != order[o][0] || (c->kind == FKST_CURVE_COAST && (c->land != 0) != order[o][1])) {
                continue;
            }
            if (fkst_curve_cells(s, i, m) == 0) {
                continue;
            }
            for (z = 0; z < FKST_CELLS; z++) {
                for (x = 0; x < FKST_CELLS; x++) {
                    if (!m[z][x]) {
                        continue;
                    }
                    if (c->kind == FKST_CURVE_COAST && c->land) {
                        /* an island: land where a water shape or painted water would be (field over painted water) */
                        if (s->ids[z][x] == FKST_WATER) {
                            k[z][x] = FKST_FIELD;
                        } else if (k[z][x] != 0xFF) {
                            k[z][x] = 0xFE;
                        } else {
                            continue;
                        }
                    } else if (c->kind == FKST_CURVE_RIVER && (k[z][x] == FKST_WATER || (k[z][x] == 0xFF && s->ids[z][x] == FKST_WATER))) {
                        continue; /* a river ends at the sea or a lake: no river cells in the water */
                    } else {
                        k[z][x] = c->kind == FKST_CURVE_COAST ? FKST_WATER : c->kind == FKST_CURVE_RIVER ? FKST_RIVER : FKST_ROAD;
                    }
                    who[z][x] = (uint8_t)(i + 1);
                }
            }
        }
    }
    for (z = 0; z < FKST_CELLS; z++) {
        for (x = 0; x < FKST_CELLS; x++) {
            if (k[z][x] >= 0xFE || s->ids[z][x] == FKST_WALL) {
                continue; /* a wall painted by hand stays a wall */
            }
            s->under[z][x] = s->ids[z][x];
            s->ids[z][x] = k[z][x];
            s->cov[z][x] = who[z][x];
        }
    }
    for (z = 0; z < FKST_CELLS; z++) {
        for (x = 0; x < FKST_CELLS; x++) {
            changed += before[z][x] != s->ids[z][x];
        }
    }
    return changed;
}

/* ---- edits ------------------------------------------------------------------------------------------------------------------- */

static float clamp_pt(float v)
{
    return v < -FKST_CURVE_MARGIN ? -FKST_CURVE_MARGIN : v > FKST_CELLS + FKST_CURVE_MARGIN ? FKST_CELLS + FKST_CURVE_MARGIN : v;
}

int fkst_curve_add(FkstStage* s, int kind, const float* pts, int n, float width)
{
    FkstCurve* c;
    int i;

    if (s->n_curves >= FKST_CURVES || kind < 0 || kind >= FKST_CURVE_KINDS || n < 1) {
        return -1;
    }
    n = n > FKST_CURVE_POINTS ? FKST_CURVE_POINTS : n;
    c = &s->curve[s->n_curves];
    memset(c, 0, sizeof(*c));
    c->kind = kind;
    c->width = width;
    if (kind != FKST_CURVE_COAST && !(width > 0)) {
        float lo, hi;

        fkst_curve_width_range(kind, &lo, &hi, &c->width);
    }
    c->n = n;
    for (i = 0; i < n; i++) {
        c->p[i][0] = clamp_pt(pts[2 * i]);
        c->p[i][1] = clamp_pt(pts[2 * i + 1]);
    }
    s->n_curves++;
    fkst_curves_apply(s);
    return s->n_curves - 1;
}

void fkst_curve_remove(FkstStage* s, int i)
{
    if (i < 0 || i >= s->n_curves) {
        return;
    }
    memmove(&s->curve[i], &s->curve[i + 1], sizeof(FkstCurve) * (size_t)(s->n_curves - 1 - i));
    s->n_curves--;
    memset(&s->curve[s->n_curves], 0, sizeof(FkstCurve));
    fkst_curves_apply(s);
}

int fkst_curve_hit(const FkstStage* s, float x, float z, float reach, float* dist, int* seg, float* t)
{
    int best = -1, i, k;
    float bd = reach;

    for (i = 0; i < s->n_curves; i++) {
        Poly d = { 0 };

        dense(&s->curve[i], 0.25f, &d);
        for (k = 0; k + 1 < d.n || (closed_of(&s->curve[i]) && d.n >= 3 && k < d.n); k++) {
            const float* a = d.v + 2 * k;
            int k2 = (k + 1) % d.n;
            const float* b = d.v + 2 * k2;
            float u, dd = seg_dist(x, z, a, b, &u);

            if (dd <= bd) {
                float ta = d.t[k], tb = k2 == 0 ? (float)seg_count(&s->curve[i]) : d.t[k2], tt = ta + (tb - ta) * u;

                bd = dd;
                best = i;
                if (seg != NULL) {
                    *seg = (int)floorf(tt);
                    if (*seg >= seg_count(&s->curve[i])) {
                        *seg = seg_count(&s->curve[i]) - 1;
                    }
                }
                if (t != NULL) {
                    *t = tt - floorf(tt);
                    if (seg != NULL && tt >= (float)seg_count(&s->curve[i])) {
                        *t = 1.0f;
                    }
                }
            }
        }
        if (d.n == 1 && hypotf(d.v[0] - x, d.v[1] - z) <= bd) {
            bd = hypotf(d.v[0] - x, d.v[1] - z);
            best = i;
            if (seg != NULL) {
                *seg = 0;
            }
            if (t != NULL) {
                *t = 0;
            }
        }
        poly_free(&d);
    }
    if (dist != NULL) {
        *dist = bd;
    }
    return best;
}

int fkst_curve_insert(FkstStage* s, int i, int seg, float t)
{
    FkstCurve* c;
    float q[4][2], x, z;

    if (i < 0 || i >= s->n_curves) {
        return -1;
    }
    c = &s->curve[i];
    if (c->n >= FKST_CURVE_POINTS || seg < 0 || seg >= seg_count(c)) {
        return -1;
    }
    seg_ctrl(c, seg, q);
    cr_point(q, t < 0 ? 0 : t > 1 ? 1 : t, &x, &z);
    memmove(&c->p[seg + 2], &c->p[seg + 1], sizeof(c->p[0]) * (size_t)(c->n - seg - 1));
    c->p[seg + 1][0] = x, c->p[seg + 1][1] = z;
    c->n++;
    fkst_curves_apply(s);
    return seg + 1;
}

/* Ramer-Douglas-Peucker on the points a..b (inclusive), marking the kept ones */
static void rdp(const float* p, int a, int b, float tol, uint8_t* keep)
{
    int stack[2 * 4096], sp = 0;

    stack[sp++] = a, stack[sp++] = b;
    while (sp > 0) {
        int j = stack[--sp], i = stack[--sp], k, far = -1;
        float fd = tol;

        for (k = i + 1; k < j; k++) {
            float d = seg_dist(p[2 * k], p[2 * k + 1], p + 2 * i, p + 2 * j, NULL);

            if (d > fd) {
                fd = d;
                far = k;
            }
        }
        if (far >= 0 && sp + 4 <= (int)(sizeof(stack) / sizeof(stack[0]))) {
            keep[far] = 1;
            stack[sp++] = i, stack[sp++] = far;
            stack[sp++] = far, stack[sp++] = j;
        }
    }
}

int fkst_curve_simplify(const float* pts, int n, float tol, int closed, float* out, int max)
{
    uint8_t* keep;
    int i, m = 0, tries;

    if (n <= 0 || max <= 0) {
        return 0;
    }
    if (n > 4096) {
        n = 4096;
    }
    keep = (uint8_t*)malloc((size_t)n);
    if (keep == NULL) {
        return 0;
    }
    for (tries = 0; tries < 40; tries++, tol *= 1.4f) {
        memset(keep, 0, (size_t)n);
        keep[0] = keep[n - 1] = 1;
        if (closed && n >= 4) {
            /* a closed stroke: split at the point furthest from the start, so both halves have their own ends */
            int far = 0, k;
            float fd = -1;

            for (k = 1; k < n; k++) {
                float d = hypotf(pts[2 * k] - pts[0], pts[2 * k + 1] - pts[1]);

                if (d > fd) {
                    fd = d, far = k;
                }
            }
            keep[far] = 1;
            rdp(pts, 0, far, tol, keep);
            rdp(pts, far, n - 1, tol, keep);
        } else {
            rdp(pts, 0, n - 1, tol, keep);
        }
        m = 0;
        for (i = 0; i < n; i++) {
            m += keep[i];
        }
        /* a closed shape does not repeat its first point at its end */
        if (closed && n >= 2 && hypotf(pts[2 * (n - 1)] - pts[0], pts[2 * (n - 1) + 1] - pts[1]) < tol * 2.0f + 1.0f) {
            m--;
            keep[n - 1] = 0;
        }
        if (m <= max) {
            break;
        }
    }
    m = 0;
    for (i = 0; i < n && m < max; i++) {
        if (keep[i]) {
            out[2 * m] = pts[2 * i], out[2 * m + 1] = pts[2 * i + 1];
            m++;
        }
    }
    free(keep);
    return m;
}

/* ---- the shapes the pieces are made from (fkst_vshape.c) ----------------------------------------------------------------------- */

/* the cells covered by a curve of this kind (or any curve: -1) */
static int covered_by(const FkstStage* s, int cz, int cx, int kind)
{
    int w = s->cov[cz][cx];

    return w > 0 && w <= s->n_curves && (kind < 0 || s->curve[w - 1].kind == kind);
}

void vg_curve_mask_rivers(const FkstStage* s, float* b)
{
    static uint8_t m[FKST_CELLS][FKST_CELLS], all[FKST_CELLS][FKST_CELLS];
    int y, x, i, any = 0;

    /* the river curves' cells (also those a road over them took, given back to the river under a bridge): their lines come from the
     * curves */
    memset(all, 0, sizeof(all));
    for (i = 0; i < s->n_curves; i++) {
        if (s->curve[i].kind != FKST_CURVE_RIVER || fkst_curve_cells_of(&s->curve[i], m) == 0) {
            continue;
        }
        for (y = 0; y < FKST_CELLS; y++) {
            for (x = 0; x < FKST_CELLS; x++) {
                all[y][x] |= m[y][x];
            }
        }
        any = 1;
    }
    for (y = 0; y < RW && any; y++) {
        for (x = 0; x < RW; x++) {
            if (all[y / VG_RN][x / VG_RN] || covered_by(s, y / VG_RN, x / VG_RN, FKST_CURVE_RIVER)) {
                b[y * RW + x] = 0;
            }
        }
    }
}

/* a polyline clipped to the map square: the runs inside, each into its own Poly */
static int clip_runs(const float* p, int n, Poly* runs, int max_runs)
{
    int nr = 0, i;
    const float lo = 0.0f, hi = (float)FKST_CELLS;
    Poly* cur = NULL;

    for (i = 0; i + 1 < n; i++) {
        float ax = p[2 * i], az = p[2 * i + 1], bx = p[2 * i + 2], bz = p[2 * i + 3];
        float t0 = 0, t1 = 1, dx = bx - ax, dz = bz - az;
        float pp[4] = { -dx, dx, -dz, dz }, qq[4] = { ax - lo, hi - ax, az - lo, hi - az };
        int k, ok = 1;

        /* Liang-Barsky */
        for (k = 0; k < 4 && ok; k++) {
            if (fabsf(pp[k]) < 1e-9f) {
                ok = qq[k] >= 0;
            } else {
                float r = qq[k] / pp[k];

                if (pp[k] < 0) {
                    t0 = r > t0 ? r : t0;
                } else {
                    t1 = r < t1 ? r : t1;
                }
            }
        }
        if (!ok || t0 > t1) {
            cur = NULL;
            continue;
        }
        if (cur == NULL || t0 > 0) {
            if (nr >= max_runs) {
                break;
            }
            cur = &runs[nr++];
            memset(cur, 0, sizeof(*cur));
            poly_put(cur, ax + dx * t0, az + dz * t0, 0);
        }
        poly_put(cur, ax + dx * t1, az + dz * t1, 0);
        if (t1 < 1) {
            cur = NULL;
        }
    }
    return nr;
}

/* a river's runs end where they enter the sea (water cells), a cell past the shore so the surf covers the joint; a river crossing a lake
 * becomes two */
static int cut_at_sea(const FkstStage* s, Poly* runs, int nr, int max)
{
    Poly out[16];
    int no = 0, j, k;

    for (j = 0; j < nr; j++) {
        Poly* r = &runs[j];
        int start = -1, dry = 0;
        float wet = 0;

        for (k = 0; k <= r->n; k++) {
            int water = 0;

            if (k < r->n) {
                int cx = (int)floorf(r->v[2 * k]), cz = (int)floorf(r->v[2 * k + 1]);

                cx = cx < 0 ? 0 : cx >= FKST_CELLS ? FKST_CELLS - 1 : cx;
                cz = cz < 0 ? 0 : cz >= FKST_CELLS ? FKST_CELLS - 1 : cz;
                water = s->ids[cz][cx] == FKST_WATER;
                if (water && k > 0) {
                    wet += hypotf(r->v[2 * k] - r->v[2 * k - 2], r->v[2 * k + 1] - r->v[2 * k - 1]);
                } else if (!water) {
                    wet = 0;
                }
                dry |= !water && start >= 0;
            }
            if (k < r->n && (!water || wet < 1.0f) && start < 0) {
                /* a run starts: back up a cell into the water it comes from */
                float back = 0;
                start = k;
                while (start > 0 && back < 1.0f) {
                    back += hypotf(r->v[2 * start] - r->v[2 * start - 2], r->v[2 * start + 1] - r->v[2 * start - 1]);
                    start--;
                }
            }
            if (start >= 0 && (k == r->n || (water && wet >= 1.0f))) {
                if (k - start >= 2 && dry && no < 16) { /* a stub wholly in the sea is left out */
                    Poly* o = &out[no++];
                    int m;

                    memset(o, 0, sizeof(*o));
                    for (m = start; m < k; m++) {
                        poly_put(o, r->v[2 * m], r->v[2 * m + 1], 0);
                    }
                }
                start = -1;
                dry = 0;
            }
        }
        poly_free(r);
    }
    for (j = 0; j < no; j++) {
        if (j < max) {
            runs[j] = out[j];
        } else {
            poly_free(&out[j]);
        }
    }
    return no < max ? no : max;
}

typedef struct CLine {
    Poly p;
    float hw;
    int node[2];
} CLine;

int vg_curve_rivers(const FkstStage* s, VgRiverNet* net)
{
    static CLine cl[VG_RIVER_LINES];
    int nc = 0, i, e, j, k;
    int ncurve0 = net->nl;

    for (i = 0; i < s->n_curves && nc < VG_RIVER_LINES; i++) {
        const FkstCurve* c = &s->curve[i];
        Poly d = { 0 }, runs[8];
        int nr;

        if (c->kind != FKST_CURVE_RIVER || c->n < 2) {
            continue;
        }
        dense(c, 0.1f, &d);
        nr = clip_runs(d.v, d.n, runs, 8);
        nr = cut_at_sea(s, runs, nr, 8);
        for (j = 0; j < nr; j++) {
            float lo, hi, def, w;

            if (nc >= VG_RIVER_LINES || runs[j].n < 2) {
                poly_free(&runs[j]);
                continue;
            }
            fkst_curve_width_range(FKST_CURVE_RIVER, &lo, &hi, &def);
            w = c->width < lo ? lo : c->width > hi ? hi : c->width;
            cl[nc].p = runs[j];
            cl[nc].hw = w * 0.5f;
            cl[nc].node[0] = cl[nc].node[1] = -1;
            nc++;
        }
        poly_free(&d);
    }
    /* forks: a river ending on another (its end within the other's water and a cell) splits that one there */
    for (i = 0; i < nc; i++) {
        for (e = 0; e < 2; e++) {
            CLine* a = &cl[i];
            float* pe = e == 0 ? a->p.v : a->p.v + 2 * (a->p.n - 1);
            int bj = -1, bk = -1;
            float bd = 1e9f, bt = 0;

            if (a->node[e] >= 0 || pe[0] < 0.6f || pe[1] < 0.6f || pe[0] > FKST_CELLS - 0.6f || pe[1] > FKST_CELLS - 0.6f) {
                continue;
            }
            for (j = 0; j < nc; j++) {
                if (j == i) {
                    continue;
                }
                for (k = 0; k + 1 < cl[j].p.n; k++) {
                    float t, d = seg_dist(pe[0], pe[1], cl[j].p.v + 2 * k, cl[j].p.v + 2 * k + 2, &t);

                    if (d < bd) {
                        bd = d, bj = j, bk = k, bt = t;
                    }
                }
            }
            if (bj < 0 || bd > cl[bj].hw + 1.0f || net->nn >= VG_RIVER_NODES || nc >= VG_RIVER_LINES) {
                continue;
            }
            {
                CLine* b = &cl[bj];
                float fx = b->p.v[2 * bk] + (b->p.v[2 * bk + 2] - b->p.v[2 * bk]) * bt;
                float fz = b->p.v[2 * bk + 1] + (b->p.v[2 * bk + 3] - b->p.v[2 * bk + 1]) * bt;
                float along = 0, total = 0;
                int nd, m;
                CLine* c2;

                for (m = 0; m + 1 < b->p.n; m++) {
                    float l = hypotf(b->p.v[2 * m + 2] - b->p.v[2 * m], b->p.v[2 * m + 3] - b->p.v[2 * m + 1]);

                    along += m < bk ? l : m == bk ? l * bt : 0;
                    total += l;
                }
                if (along < 1.0f || total - along < 1.0f) {
                    continue; /* near the other's end: no fork */
                }
                nd = net->nn++;
                net->node[nd].x = fx, net->node[nd].z = fz, net->node[nd].deg = 0;
                /* the arm's end on the fork */
                if (hypotf(pe[0] - fx, pe[1] - fz) > 0.05f) {
                    if (e == 0) {
                        Poly q = { 0 };

                        poly_put(&q, fx, fz, 0);
                        for (m = 0; m < a->p.n; m++) {
                            poly_put(&q, a->p.v[2 * m], a->p.v[2 * m + 1], 0);
                        }
                        poly_free(&a->p);
                        a->p = q;
                    } else {
                        poly_put(&a->p, fx, fz, 0);
                    }
                }
                a->node[e] = nd;
                /* the other split in two at the fork */
                c2 = &cl[nc++];
                memset(c2, 0, sizeof(*c2));
                b = &cl[bj];
                poly_put(&c2->p, fx, fz, 0);
                for (m = bk + 1; m < b->p.n; m++) {
                    poly_put(&c2->p, b->p.v[2 * m], b->p.v[2 * m + 1], 0);
                }
                c2->hw = b->hw;
                c2->node[0] = nd;
                c2->node[1] = b->node[1];
                b->p.n = bk + 1;
                poly_put(&b->p, fx, fz, 0);
                b->node[1] = nd;
            }
        }
    }
    /* into the network: a point a cell apart (the game's sections), the water's half-width */
    for (i = 0; i < nc; i++) {
        Poly r = { 0 };
        VgRLine* L;

        if (net->nl >= VG_RIVER_LINES) {
            poly_free(&cl[i].p);
            continue;
        }
        resample(cl[i].p.v, cl[i].p.n, 0, 1.0f, &r);
        poly_free(&cl[i].p);
        if (r.n < 2) {
            poly_free(&r);
            continue;
        }
        L = &net->l[net->nl];
        memset(L, 0, sizeof(*L));
        L->n = r.n;
        L->p = r.v;
        free(r.t);
        L->hw = (float*)malloc(sizeof(float) * (size_t)r.n);
        if (L->hw == NULL) {
            abort();
        }
        for (k = 0; k < r.n; k++) {
            L->hw[k] = cl[i].hw < 0.5f ? 0.5f : cl[i].hw > 6.0f ? 6.0f : cl[i].hw;
        }
        L->node[0] = cl[i].node[0];
        L->node[1] = cl[i].node[1];
        L->curve = 1;
        for (e = 0; e < 2; e++) {
            if (L->node[e] >= 0) {
                net->node[L->node[e]].deg++;
            }
        }
        net->nl++;
    }
    (void)ncurve0;
    return net->nl;
}

/* the land raster of the shore from the cells: a coast curve's cells count as what is painted under them */
void vg_curve_shore_cells(const FkstStage* s, float* b)
{
    int y, x;

    for (y = 0; y < RW; y++) {
        for (x = 0; x < RW; x++) {
            int cz = y / VG_RN, cx = x / VG_RN;
            int id = covered_by(s, cz, cx, FKST_CURVE_COAST) ? s->under[cz][cx] : s->ids[cz][cx];

            b[y * RW + x] = id != FKST_WATER ? 1.0f : 0.0f;
        }
    }
}

/* the coast curves on the smooth land mask, at the raster's samples: water inside a water shape, land inside an island */
static void curve_state(const FkstStage* s, uint8_t* st)
{
    int i;

    memset(st, 0, RW * RW);
    for (i = 0; i < s->n_curves; i++) {
        const FkstCurve* c = &s->curve[i];
        Poly d = { 0 };

        if (c->kind != FKST_CURVE_COAST || c->land || c->n < 3) {
            continue;
        }
        dense(c, 0.1f, &d);
        poly_fill(d.v, d.n, (float)VG_RN, RW, st, 1);
        poly_free(&d);
    }
    for (i = 0; i < s->n_curves; i++) {
        const FkstCurve* c = &s->curve[i];
        Poly d = { 0 };

        if (c->kind != FKST_CURVE_COAST || !c->land || c->n < 3) {
            continue;
        }
        dense(c, 0.1f, &d);
        poly_fill(d.v, d.n, (float)VG_RN, RW, st, 2);
        poly_free(&d);
    }
}

int vg_curve_has_coast(const FkstStage* s)
{
    int i;

    for (i = 0; i < s->n_curves; i++) {
        if (s->curve[i].kind == FKST_CURVE_COAST && s->curve[i].n >= 3) {
            return 1;
        }
    }
    return 0;
}

void vg_curve_shore_mask(const FkstStage* s, uint8_t* in)
{
    uint8_t* st = (uint8_t*)malloc(RW * RW);
    int i;

    if (st == NULL) {
        abort();
    }
    curve_state(s, st);
    for (i = 0; i < RW * RW; i++) {
        if (st[i] == 1) {
            in[i] = 0;
        } else if (st[i] == 2) {
            in[i] = 1;
        }
    }
    free(st);
}

static int in_at(const uint8_t* in, float x, float z)
{
    int sx = (int)floorf(x * VG_RN), sz = (int)floorf(z * VG_RN);

    sx = sx < 0 ? 0 : sx >= RW ? RW - 1 : sx;
    sz = sz < 0 ? 0 : sz >= RW ? RW - 1 : sz;
    return in[sz * RW + sx];
}

/* near a drawn shoreline the field is its exact signed distance (keep[r][c] = 1 there: the land cells' clamp does not apply) */
void vg_curve_shore_exact(const FkstStage* s, const uint8_t* in, float S[FKST_VERTS][FKST_VERTS], uint8_t keep[FKST_VERTS][FKST_VERTS])
{
    Poly seg = { 0 };
    int i, k, r, c;

    memset(keep, 0, FKST_VERTS * FKST_VERTS);
    /* the drawn lines' pieces that are shore: land on one side, sea on the other (a water shape's edge inside another is not) */
    for (i = 0; i < s->n_curves; i++) {
        const FkstCurve* cv = &s->curve[i];
        Poly d = { 0 };

        if (cv->kind != FKST_CURVE_COAST || cv->n < 3) {
            continue;
        }
        dense(cv, 0.2f, &d);
        for (k = 0; k < d.n; k++) {
            const float* a = d.v + 2 * k;
            const float* b = d.v + 2 * ((k + 1) % d.n);
            float mx = (a[0] + b[0]) * 0.5f, mz = (a[1] + b[1]) * 0.5f, dx = b[0] - a[0], dz = b[1] - a[1], l = hypotf(dx, dz);

            if (l < 1e-6f || mx < -0.5f || mz < -0.5f || mx > FKST_CELLS + 0.5f || mz > FKST_CELLS + 0.5f) {
                continue;
            }
            if (in_at(in, mx - dz / l * 0.3f, mz + dx / l * 0.3f) == in_at(in, mx + dz / l * 0.3f, mz - dx / l * 0.3f)) {
                continue;
            }
            poly_put(&seg, a[0], a[1], 0);
            poly_put(&seg, b[0], b[1], 0);
        }
        poly_free(&d);
    }
    if (seg.n == 0) {
        poly_free(&seg);
        return;
    }
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            float best = 1e9f, sr = S[r][c], sign;

            if (fabsf(sr) > 6.0f) {
                continue;
            }
            for (k = 0; k + 1 < seg.n; k += 2) {
                float d = seg_dist((float)c, (float)r, seg.v + 2 * k, seg.v + 2 * k + 2, NULL);

                best = d < best ? d : best;
            }
            if (best > fabsf(sr) + 0.5f) {
                continue; /* a painted shore is nearer */
            }
            /* the side: the smooth mask's majority round the point */
            sign = (float)(in_at(in, (float)c - 0.1f, (float)r - 0.1f) + in_at(in, (float)c + 0.1f, (float)r - 0.1f) + in_at(in, (float)c - 0.1f, (float)r + 0.1f) +
                           in_at(in, (float)c + 0.1f, (float)r + 0.1f)) >= 2
                       ? -1.0f
                       : 1.0f;
            S[r][c] = sign * best;
            keep[r][c] = 1;
        }
    }
    poly_free(&seg);
}

/* ---- the checks -------------------------------------------------------------------------------------------------------------- */

static int seg_cross(const float* a, const float* b, const float* c, const float* d, float* ix, float* iz)
{
    float r0 = b[0] - a[0], r1 = b[1] - a[1], s0 = d[0] - c[0], s1 = d[1] - c[1];
    float den = r0 * s1 - r1 * s0, t, u;

    if (fabsf(den) < 1e-9f) {
        return 0;
    }
    t = ((c[0] - a[0]) * s1 - (c[1] - a[1]) * s0) / den;
    u = ((c[0] - a[0]) * r1 - (c[1] - a[1]) * r0) / den;
    if (t < 0 || t > 1 || u < 0 || u > 1) {
        return 0;
    }
    *ix = a[0] + r0 * t, *iz = a[1] + r1 * t;
    return 1;
}

static int cellc(float v)
{
    int c = (int)floorf(v);

    return c < 0 ? 0 : c >= FKST_CELLS ? FKST_CELLS - 1 : c;
}

void fkst_curve_check(const FkstStage* s, FkstCheck* chk)
{
    int i, j, k, m;

    for (i = 0; i < s->n_curves; i++) {
        const FkstCurve* c = &s->curve[i];
        const char* kn = fkst_curve_kind_name(c->kind);
        Poly d = { 0 };
        int inside = 0, out_pt = -1, closed = closed_of(c);
        int need = closed ? 3 : 2;

        for (k = 0; k < c->n; k++) {
            if (c->p[k][0] < -FKST_CURVE_MARGIN - 1e-3f || c->p[k][1] < -FKST_CURVE_MARGIN - 1e-3f || c->p[k][0] > FKST_CELLS + FKST_CURVE_MARGIN + 1e-3f ||
                c->p[k][1] > FKST_CELLS + FKST_CURVE_MARGIN + 1e-3f) {
                out_pt = k;
                break;
            }
        }
        if (out_pt >= 0) {
            fkst_check_add(chk, FKST_ISSUE_ERROR, -1, -1, -1, "Curve %d (a %s): point %d lies more than %.0f cells past the map's edge.", i, kn, out_pt,
                           FKST_CURVE_MARGIN);
        }
        if (c->n < need) {
            fkst_check_add(chk, FKST_ISSUE_ERROR, -1, c->n > 0 ? cellc(c->p[0][0]) : -1, c->n > 0 ? cellc(c->p[0][1]) : -1,
                           "Curve %d (a %s) has %d point%s: it needs %d.", i, kn, c->n, c->n == 1 ? "" : "s", need);
            continue;
        }
        dense(c, 0.25f, &d);
        for (k = 0; k < d.n && !inside; k++) {
            inside = d.v[2 * k] > 0 && d.v[2 * k + 1] > 0 && d.v[2 * k] < FKST_CELLS && d.v[2 * k + 1] < FKST_CELLS;
        }
        if (!inside && !(closed && fkst_curve_inside(c, FKST_CELLS * 0.5f, FKST_CELLS * 0.5f))) {
            fkst_check_add(chk, FKST_ISSUE_WARN, -1, -1, -1, "Curve %d (a %s) lies wholly outside the map: it changes no cell.", i, kn);
            poly_free(&d);
            continue;
        }
        /* an open line's end just short of the map's edge leaves a sliver of other ground there */
        for (k = 0; k < 2 && !closed; k++) {
            const float* p = k == 0 ? c->p[0] : c->p[c->n - 1];
            float edge = fminf(fminf(p[0], p[1]), fminf((float)FKST_CELLS - p[0], (float)FKST_CELLS - p[1]));

            if (edge > 0.05f && edge < 1.5f) {
                fkst_check_add(chk, FKST_ISSUE_INFO, -1, cellc(p[0]), cellc(p[1]),
                               "The %s of curve %d ends %.1f cells short of the map's edge: carry it past the edge, or end it clearly inside.", kn, i, edge);
            }
        }
        /* a line crossing itself */
        {
            int found = 0, nseg = closed ? d.n : d.n - 1;
            float ix = 0, iz = 0;

            for (k = 0; k < nseg && !found; k++) {
                for (m = k + 2; m < nseg && !found; m++) {
                    if (closed && k == 0 && m == nseg - 1) {
                        continue;
                    }
                    found = seg_cross(d.v + 2 * k, d.v + 2 * ((k + 1) % d.n), d.v + 2 * m, d.v + 2 * ((m + 1) % d.n), &ix, &iz);
                }
            }
            if (found && closed) {
                fkst_check_add(chk, FKST_ISSUE_WARN, -1, cellc(ix), cellc(iz),
                               "The coast of curve %d crosses itself at cell %d, %d: its inside is ambiguous there. Move its points apart.", i, cellc(ix),
                               cellc(iz));
            } else if (found) {
                fkst_check_add(chk, FKST_ISSUE_WARN, -1, cellc(ix), cellc(iz), "The %s of curve %d crosses itself at cell %d, %d.", kn, i, cellc(ix),
                               cellc(iz));
            }
        }
        /* a river turning tighter than its width folds its banks over */
        if (c->kind == FKST_CURVE_RIVER) {
            float hw = fkst_curve_cell_hw(c) * 0.82f, worst = 1e9f;
            int wk = -1;
            float buf[2 * 512];
            int n = fkst_curve_sample(c, 0.5f, buf, 512);

            for (k = 1; k + 1 < n; k++) {
                float ax = buf[2 * k] - buf[2 * k - 2], az = buf[2 * k + 1] - buf[2 * k - 1];
                float bx = buf[2 * k + 2] - buf[2 * k], bz = buf[2 * k + 3] - buf[2 * k + 1];
                float la = hypotf(ax, az), lb = hypotf(bx, bz), turn, rad;

                if (la < 1e-6f || lb < 1e-6f) {
                    continue;
                }
                turn = acosf(fmaxf(-1.0f, fminf(1.0f, (ax * bx + az * bz) / (la * lb))));
                rad = turn > 1e-4f ? 0.5f * (la + lb) / turn : 1e9f;
                if (rad < worst) {
                    worst = rad, wk = k;
                }
            }
            if (wk >= 0 && worst < hw) {
                fkst_check_add(chk, FKST_ISSUE_WARN, -1, cellc(buf[2 * wk]), cellc(buf[2 * wk + 1]),
                               "The river of curve %d turns tighter than its width near cell %d, %d (radius %.1f cells, half its water %.1f): its banks fold "
                               "over. Ease the turn or narrow the river.",
                               i, cellc(buf[2 * wk]), cellc(buf[2 * wk + 1]), worst, hw);
            }
        }
        /* rivers crossing without a fork */
        if (c->kind == FKST_CURVE_RIVER) {
            for (j = i + 1; j < s->n_curves; j++) {
                const FkstCurve* o = &s->curve[j];
                Poly e = { 0 };
                int found = 0;
                float ix = 0, iz = 0;

                if (o->kind != FKST_CURVE_RIVER || o->n < 2) {
                    continue;
                }
                dense(o, 0.25f, &e);
                for (k = 0; k + 1 < d.n && !found; k++) {
                    for (m = 0; m + 1 < e.n && !found; m++) {
                        if (seg_cross(d.v + 2 * k, d.v + 2 * k + 2, e.v + 2 * m, e.v + 2 * m + 2, &ix, &iz)) {
                            /* near an end of either it is a fork */
                            float r1 = fkst_curve_cell_hw(c) + 1.5f, r2 = fkst_curve_cell_hw(o) + 1.5f;

                            found = hypotf(ix - c->p[0][0], iz - c->p[0][1]) > r2 && hypotf(ix - c->p[c->n - 1][0], iz - c->p[c->n - 1][1]) > r2 &&
                                    hypotf(ix - o->p[0][0], iz - o->p[0][1]) > r1 && hypotf(ix - o->p[o->n - 1][0], iz - o->p[o->n - 1][1]) > r1;
                        }
                    }
                }
                poly_free(&e);
                if (found) {
                    fkst_check_add(chk, FKST_ISSUE_WARN, -1, cellc(ix), cellc(iz),
                                   "The rivers of curves %d and %d cross at cell %d, %d without meeting: draw one so that it ends on the other to make "
                                   "a fork.",
                                   i, j, cellc(ix), cellc(iz));
                }
            }
        }
        poly_free(&d);
    }
}

/* ---- the top view of the water ------------------------------------------------------------------------------------------------- */

void fkst_water_view(const FkstStage* s, FkstWaterView* v)
{
    VgRiverNet* net = (VgRiverNet*)calloc(1, sizeof(VgRiverNet));
    int i;

    memset(v, 0, sizeof(*v));
    if (net == NULL) {
        abort();
    }
    vg_river_net(s, net);
    for (i = 0; i < net->nl && v->nl < FKST_VIEW_LINES; i++) {
        v->n[v->nl] = net->l[i].n;
        v->p[v->nl] = net->l[i].p;
        v->hw[v->nl] = net->l[i].hw;
        net->l[i].p = NULL;
        net->l[i].hw = NULL;
        v->nl++;
    }
    vg_river_net_free(net);
    free(net);
    v->have_shore = vg_shore(s, v->shore);
    vg_forest_field(s, v->forest);
}

void fkst_water_view_free(FkstWaterView* v)
{
    int i;

    for (i = 0; i < v->nl; i++) {
        free(v->p[i]);
        free(v->hw[i]);
    }
    v->nl = 0;
}
