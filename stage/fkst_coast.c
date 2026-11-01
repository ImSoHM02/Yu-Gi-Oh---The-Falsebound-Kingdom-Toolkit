/* fkst_coast: the automatic sand beach and the bridges where roads cross rivers (fkst_coast.h). */
#include "fkst_coast.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fkst_vg_priv.h"

#define PI_F 3.14159265f
#define BANK 32.0f        /* world units of bank the deck reaches past the river strip on each side (stage 7: 180 for a 115 strip) */
#define GAP_MAX 10.0f     /* cells: the widest road a crossing is found across */
#define END_COS 0.64f     /* two free ends point about opposite ways (within about 50 degrees) */

/* ---- small helpers ----------------------------------------------------------------------------------------------------------- */

static void bput(FkstBuf* b, const char* fmt, ...)
{
    char tmp[1024];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    if (n >= (int)sizeof(tmp)) {
        n = (int)sizeof(tmp) - 1;
    }
    if (b->n + (size_t)n > b->cap) {
        size_t c = b->cap ? b->cap : 1024;

        while (c < b->n + (size_t)n) {
            c *= 2;
        }
        b->p = (uint8_t*)realloc(b->p, c);
        if (b->p == NULL) {
            abort();
        }
        b->cap = c;
    }
    memcpy(b->p + b->n, tmp, (size_t)n);
    b->n += (size_t)n;
}

static void add_issue(FkstCheck* c, int level, int cx, int cz, const char* fmt, ...)
{
    va_list ap;
    FkstIssue* e;

    if (c->n == c->cap) {
        c->cap = c->cap ? c->cap * 2 : 16;
        c->v = (FkstIssue*)realloc(c->v, sizeof(FkstIssue) * (size_t)c->cap);
        if (c->v == NULL) {
            abort();
        }
    }
    e = &c->v[c->n++];
    e->level = level;
    e->base = -1;
    e->cx = cx;
    e->cz = cz;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof(e->text), fmt, ap);
    va_end(ap);
    c->errors += level == FKST_ISSUE_ERROR;
    c->warnings += level == FKST_ISSUE_WARN;
}

/* a number as the props file writes it: whole numbers plain, else up to three decimals */
static void num(char* out, size_t n, float v)
{
    char* e;

    if (fabsf(v - roundf(v)) < 0.0005f) {
        snprintf(out, n, "%d", (int)lroundf(v));
        return;
    }
    snprintf(out, n, "%.3f", v);
    e = out + strlen(out) - 1;
    while (e > out && *e == '0') {
        *e-- = 0;
    }
}

static float wx(float cells)
{
    return FKST_ORIGIN + FKST_CELL * cells;
}

/* smooth value noise in -1..1, a period of about 6 cells, from the stage's seed: the beach's wandering inner edge */
static float hash01(int x, int z, int seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u + (uint32_t)seed * 2246822519u;

    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFF) / 16777215.0f;
}

static float vnoise(float x, float z, int seed)
{
    int ix, iz;
    float fx, fz, a, b, c, d;

    x /= 6.0f, z /= 6.0f;
    ix = (int)floorf(x), iz = (int)floorf(z);
    fx = x - (float)ix, fz = z - (float)iz;
    fx = fx * fx * (3 - 2 * fx), fz = fz * fz * (3 - 2 * fz);
    a = hash01(ix, iz, seed), b = hash01(ix + 1, iz, seed), c = hash01(ix, iz + 1, seed), d = hash01(ix + 1, iz + 1, seed);
    return ((a * (1 - fx) + b * fx) * (1 - fz) + (c * (1 - fx) + d * fx) * fz) * 2.0f - 1.0f;
}

/* ---- settings ---------------------------------------------------------------------------------------------------------------- */

void fkst_coast_defaults(FkstStage* s)
{
    s->coast.beach = 1;
    s->coast.beach_w = FKST_BEACH_W_DEFAULT;
    s->coast.bridges = 1;
}

int fkst_coast_any(const FkstStage* s)
{
    return s->coast.beach || s->coast.bridges;
}

int fkst_coast_beach_ok(int tiles)
{
    return fkst_vg_rule_square(tiles, FKST_WASTE) >= 0;
}

/* ---- the crossings ----------------------------------------------------------------------------------------------------------- */

typedef struct End {
    float x, z, ux, uz, hw;
    int line, k, used;
} End;

typedef struct Pair {
    int a, b;
    float d;
} Pair;

static int cmp_pair(const void* x, const void* y)
{
    float a = ((const Pair*)x)->d, b = ((const Pair*)y)->d;

    return a < b ? -1 : a > b;
}

static int cell_id(const uint8_t ids[FKST_CELLS][FKST_CELLS], float x, float z)
{
    int cx = (int)floorf(x), cz = (int)floorf(z);

    if (cx < 0 || cz < 0 || cx >= FKST_CELLS || cz >= FKST_CELLS) {
        return -1;
    }
    return ids[cz][cx];
}

static int plain_ground(int id)
{
    return id == FKST_ROAD || id == FKST_FIELD || id == 15 || id == FKST_WASTE;
}

/* the free ends of the river's middle lines: a line's end that meets no other line, away from the map's border */
static int free_ends(const VgRiverNet* net, End* e, int max)
{
    int i, k, n = 0;

    for (i = 0; i < net->nl; i++) {
        const VgRLine* L = &net->l[i];

        if (L->closed || L->n < 2) {
            continue;
        }
        for (k = 0; k < 2 && n < max; k++) {
            /* its direction from a point four cells back: the thinned line bends towards the sharp corner of a road cut at an angle */
            int bk = L->n > 4 ? 4 : L->n - 1;
            int nd = L->node[k], q = k == 0 ? 0 : L->n - 1, back = k == 0 ? bk : L->n - 1 - bk;
            float x = L->p[2 * q], z = L->p[2 * q + 1], ux = x - L->p[2 * back], uz = z - L->p[2 * back + 1], l = hypotf(ux, uz);

            if ((nd >= 0 && net->node[nd].deg > 1) || l < 1e-4f) {
                continue;
            }
            if (x < 1.5f || z < 1.5f || x > FKST_CELLS - 1.5f || z > FKST_CELLS - 1.5f) {
                continue; /* the river leaves the map here */
            }
            e[n].x = x, e[n].z = z, e[n].ux = ux / l, e[n].uz = uz / l, e[n].hw = L->hw[q] > 0.5f ? L->hw[q] : 0.5f;
            e[n].line = i, e[n].k = k, e[n].used = 0;
            n++;
        }
    }
    return n;
}

/* the share of the cells between two ends (outside the river) that are road */
static float road_share(const uint8_t ids[FKST_CELLS][FKST_CELLS], const End* a, const End* b)
{
    float d = hypotf(b->x - a->x, b->z - a->z);
    int n = (int)(d * 4.0f) + 1, i, road = 0, other = 0;

    for (i = 0; i <= n; i++) {
        float t = (float)i / (float)n;
        int id = cell_id(ids, a->x + (b->x - a->x) * t, a->z + (b->z - a->z) * t);

        if (id < 0 || vg_is_river(id)) {
            continue;
        }
        if (id == FKST_ROAD) {
            road++;
        } else {
            other++;
        }
    }
    return road + other > 0 ? (float)road / (float)(road + other) : 0.0f;
}

typedef struct Cross {
    float mx, mz, dx, dz, hw; /* the gap's middle and the river's direction across it (cells), its half-width */
    int cells, cx, cz;
} Cross;

/* the main axis of the river cells within `rad` of (mx, mz) (cells not in `skip`): 0 when there are too few */
static int river_axis(const uint8_t ids[FKST_CELLS][FKST_CELLS], const uint8_t skip[FKST_CELLS][FKST_CELLS], float mx, float mz, float rad, float* ex,
                      float* ez)
{
    float sx = 0, sz = 0, sxx = 0, sxz = 0, szz = 0, cxx, cxz, czz, a;
    int r, c, n = 0;

    for (r = (int)(mz - rad); r <= (int)(mz + rad); r++) {
        for (c = (int)(mx - rad); c <= (int)(mx + rad); c++) {
            float px = (float)c + 0.5f - mx, pz = (float)r + 0.5f - mz;

            if (r < 0 || c < 0 || r >= FKST_CELLS || c >= FKST_CELLS || (skip != NULL && skip[r][c]) || !vg_is_river(ids[r][c]) || px * px + pz * pz > rad * rad) {
                continue;
            }
            sx += px, sz += pz, sxx += px * px, sxz += px * pz, szz += pz * pz;
            n++;
        }
    }
    if (n < 6) {
        return 0;
    }
    cxx = sxx / n - (sx / n) * (sx / n), cxz = sxz / n - (sx / n) * (sz / n), czz = szz / n - (sz / n) * (sz / n);
    a = 0.5f * atan2f(2.0f * cxz, cxx - czz);
    *ex = cosf(a), *ez = sinf(a);
    return n;
}

/* the crossing's id: 17 where the tile set gives it a ground of its own (stages 7 and 13: the ground under their bridges), else the
 * river's own beside it (3 or 17: the game fights both as arena 3) */
static int crossing_id(const FkstStage* s, int near_id)
{
    return fkst_vg_rule_square(s->tiles, FKST_RIVER) >= 0 ? FKST_RIVER : near_id >= 0 && vg_is_river(near_id) ? near_id : FKST_RIVER;
}

/* Crossings the river's lines do not show as two free ends (a wide river, whose cut ends thin into forks): road cells with river cells
 * on both sides within GAP_MAX along a direction that runs with the river's own axis there. */
static int find_cell_crossings(const FkstStage* s, FkstCoastOut* o, Cross* cr, int nc, int max)
{
    static const int dirs[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 1, -1 } };
    uint8_t (*cand)[FKST_CELLS] = (uint8_t(*)[FKST_CELLS])calloc(FKST_CELLS, FKST_CELLS);
    uint8_t (*comp)[FKST_CELLS] = (uint8_t(*)[FKST_CELLS])calloc(FKST_CELLS, FKST_CELLS);
    int* stack = (int*)malloc(sizeof(int) * FKST_CELLS * FKST_CELLS);
    int r, c, k;

    if (cand == NULL || comp == NULL || stack == NULL) {
        free(cand), free(comp), free(stack);
        return nc;
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            if (o->ids[r][c] != FKST_ROAD) {
                continue;
            }
            for (k = 0; k < 4; k++) {
                int a = 0, b = 0, j;

                for (j = 1; j <= (int)GAP_MAX && !a; j++) {
                    int rr = r + dirs[k][1] * j, cc = c + dirs[k][0] * j;

                    if (rr < 0 || cc < 0 || rr >= FKST_CELLS || cc >= FKST_CELLS || (o->ids[rr][cc] != FKST_ROAD && !vg_is_river(o->ids[rr][cc]))) {
                        break;
                    }
                    a = vg_is_river(o->ids[rr][cc]) ? j : 0;
                }
                for (j = 1; j <= (int)GAP_MAX && !b; j++) {
                    int rr = r - dirs[k][1] * j, cc = c - dirs[k][0] * j;

                    if (rr < 0 || cc < 0 || rr >= FKST_CELLS || cc >= FKST_CELLS || (o->ids[rr][cc] != FKST_ROAD && !vg_is_river(o->ids[rr][cc]))) {
                        break;
                    }
                    b = vg_is_river(o->ids[rr][cc]) ? j : 0;
                }
                if (a && b && a + b - 1 <= (int)GAP_MAX) {
                    cand[r][c] |= (uint8_t)(1 << k);
                }
            }
        }
    }
    for (r = 0; r < FKST_CELLS && nc < max; r++) {
        for (c = 0; c < FKST_CELLS && nc < max; c++) {
            int sp = 0, n = 0, dn[4] = { 0 }, best = 0, changed = 0, fx = c, fz = r, rr, cc, rid;
            float mx = 0, mz = 0, ex, ez, dx, dz, dl, w = 0;

            if (!cand[r][c] || comp[r][c]) {
                continue;
            }
            for (rr = 0; rr < FKST_CELLS; rr++) { /* the components looked at before are done */
                for (cc = 0; cc < FKST_CELLS; cc++) {
                    comp[rr][cc] = comp[rr][cc] ? 2 : 0;
                }
            }
            /* the candidates joined to this one */
            comp[r][c] = 1;
            stack[sp++] = r * FKST_CELLS + c;
            while (sp > 0) {
                int v = stack[--sp], vr = v / FKST_CELLS, vc = v % FKST_CELLS, a, b;

                mx += (float)vc + 0.5f, mz += (float)vr + 0.5f, n++;
                for (k = 0; k < 4; k++) {
                    dn[k] += (cand[vr][vc] >> k) & 1;
                }
                for (a = -1; a <= 1; a++) {
                    for (b = -1; b <= 1; b++) {
                        int qr = vr + a, qc = vc + b;

                        if (qr >= 0 && qc >= 0 && qr < FKST_CELLS && qc < FKST_CELLS && cand[qr][qc] && !comp[qr][qc]) {
                            comp[qr][qc] = 1;
                            stack[sp++] = qr * FKST_CELLS + qc;
                        }
                    }
                }
            }
            mx /= (float)n, mz /= (float)n;
            for (k = 0; k < nc; k++) {
                if (hypotf(cr[k].mx - mx, cr[k].mz - mz) < 2.0f * cr[k].hw + GAP_MAX * 0.5f + 2.0f) {
                    break; /* the road's cells beside a crossing already found */
                }
            }
            if (k < nc) {
                continue;
            }
            for (k = 1; k < 4; k++) {
                best = dn[k] > dn[best] ? k : best;
            }
            dx = (float)dirs[best][0], dz = (float)dirs[best][1], dl = hypotf(dx, dz);
            dx /= dl, dz /= dl;
            if (!river_axis(o->ids, NULL, mx, mz, 9.0f, &ex, &ez) || fabsf(ex * dx + ez * dz) < 0.8f) {
                continue; /* the gap does not run with the river (a road between two arms) */
            }
            if (ex * dx + ez * dz < 0) {
                ex = -ex, ez = -ez;
            }
            /* the river's width: across its axis, a little upstream of the gap */
            for (k = -1; k <= 1; k += 2) {
                float px = mx + ex * k * (GAP_MAX * 0.5f + 1.5f), pz = mz + ez * k * (GAP_MAX * 0.5f + 1.5f), t, cnt = 0;

                for (t = -12.0f; t <= 12.0f; t += 0.25f) {
                    int id = cell_id(o->ids, px - ez * t, pz + ex * t);

                    cnt += id >= 0 && vg_is_river(id) ? 0.25f : 0.0f;
                }
                w = cnt > w ? cnt : w;
            }
            if (w < 1.0f) {
                continue;
            }
            rid = crossing_id(s, cell_id(o->ids, mx + ex * (GAP_MAX * 0.5f + 1.5f), mz + ez * (GAP_MAX * 0.5f + 1.5f)));
            for (rr = 0; rr < FKST_CELLS; rr++) {
                for (cc = 0; cc < FKST_CELLS; cc++) {
                    if (comp[rr][cc] == 1) {
                        changed |= s->vanilla >= 0 && s->have_retail && s->ids[rr][cc] != s->rids[rr][cc];
                    }
                }
            }
            if (s->vanilla >= 0 && s->have_retail && !changed) {
                for (rr = 0; rr < FKST_CELLS; rr++) {
                    for (cc = 0; cc < FKST_CELLS; cc++) {
                        comp[rr][cc] = comp[rr][cc] == 1 ? 2 : comp[rr][cc];
                    }
                }
                continue;
            }
            for (rr = 0; rr < FKST_CELLS; rr++) {
                for (cc = 0; cc < FKST_CELLS; cc++) {
                    if (comp[rr][cc] == 1) {
                        o->ids[rr][cc] = (uint8_t)rid;
                        o->flag[rr][cc] |= FKST_COAST_CROSS;
                        o->cross_cells++;
                        if (hypotf((float)cc + 0.5f - mx, (float)rr + 0.5f - mz) < hypotf((float)fx + 0.5f - mx, (float)fz + 0.5f - mz)) {
                            fx = cc, fz = rr;
                        }
                        comp[rr][cc] = 2;
                    }
                }
            }
            cr[nc].mx = mx, cr[nc].mz = mz, cr[nc].dx = ex, cr[nc].dz = ez, cr[nc].hw = 0.41f * w; /* the strip: 0.82 x the river cells */
            cr[nc].cells = n, cr[nc].cx = fx, cr[nc].cz = fz;
            nc++;
        }
    }
    free(cand), free(comp), free(stack);
    return nc;
}

static int find_crossings(const FkstStage* s, FkstCoastOut* o, Cross* cr, int max)
{
    FkstStage* t = (FkstStage*)malloc(sizeof(FkstStage));
    VgRiverNet* net = (VgRiverNet*)calloc(1, sizeof(VgRiverNet));
    End e[2 * VG_RIVER_LINES];
    Pair* pr;
    int ne, np = 0, i, j, nc = 0;

    if (t == NULL || net == NULL) {
        free(t), free(net);
        return 0;
    }
    memcpy(t, s, sizeof(*t));
    memcpy(t->ids, o->ids, sizeof(t->ids));
    vg_river_net(t, net);
    ne = free_ends(net, e, 2 * VG_RIVER_LINES);
    pr = (Pair*)malloc(sizeof(Pair) * (size_t)(ne * ne + 1));
    for (i = 0; i < ne; i++) {
        for (j = i + 1; j < ne; j++) {
            float dx = e[j].x - e[i].x, dz = e[j].z - e[i].z, d = hypotf(dx, dz);

            if (d < 0.3f || d > GAP_MAX || (e[i].line == e[j].line && net->l[e[i].line].n < 4)) {
                continue;
            }
            dx /= d, dz /= d;
            {
                /* the two ends point at each other: each runs on towards the other, the lines are about opposite, and the other lies
                 * within about the river's width to the side (a road crossing at an angle offsets them along the road) */
                float ai = e[i].ux * dx + e[i].uz * dz, aj = -(e[j].ux * dx + e[j].uz * dz), opp = e[i].ux * e[j].ux + e[i].uz * e[j].uz;
                float side = 2.5f * fmaxf(e[i].hw, e[j].hw) + 1.5f;

                if (ai < 0.3f || aj < 0.3f || opp > -END_COS || fabsf(e[i].ux * dz - e[i].uz * dx) * d > side ||
                    fabsf(e[j].ux * dz - e[j].uz * dx) * d > side) {
                    continue;
                }
            }
            if (road_share(o->ids, &e[i], &e[j]) < 0.6f) {
                continue; /* not a road between them (a lake, a mountain: the river just ends) */
            }
            pr[np].a = i, pr[np].b = j, pr[np].d = d;
            np++;
        }
    }
    qsort(pr, (size_t)np, sizeof(Pair), cmp_pair);
    for (i = 0; i < np && nc < max; i++) {
        End* a = &e[pr[i].a];
        End* b = &e[pr[i].b];
        float dx = b->x - a->x, dz = b->z - a->z, d = pr[i].d, hw = (a->hw + b->hw) * 0.5f, reach;
        int r, c, r0, r1, c0, c1, changed = 0, n = 0, fx = -1, fz = -1, rid;
        uint8_t mark[FKST_CELLS][FKST_CELLS];

        if (a->used || b->used) {
            continue;
        }
        reach = hw + 0.35f;
        r0 = (int)floorf(fminf(a->z, b->z) - reach - 1), r1 = (int)ceilf(fmaxf(a->z, b->z) + reach + 1);
        c0 = (int)floorf(fminf(a->x, b->x) - reach - 1), c1 = (int)ceilf(fmaxf(a->x, b->x) + reach + 1);
        memset(mark, 0, sizeof(mark));
        for (r = r0 < 0 ? 0 : r0; r <= r1 && r < FKST_CELLS; r++) {
            for (c = c0 < 0 ? 0 : c0; c <= c1 && c < FKST_CELLS; c++) {
                float px = (float)c + 0.5f - a->x, pz = (float)r + 0.5f - a->z, tt = (px * dx + pz * dz) / (d * d);
                float qx = px - dx * tt, qz = pz - dz * tt;

                if (tt < -0.1f || tt > 1.1f || hypotf(qx, qz) > reach || o->ids[r][c] != FKST_ROAD) {
                    continue;
                }
                mark[r][c] = 1;
                n++;
                changed |= s->vanilla >= 0 && s->have_retail && s->ids[r][c] != s->rids[r][c];
                if (fx < 0 || hypotf(qx, qz) < 0.5f) {
                    fx = c, fz = r;
                }
            }
        }
        if (n == 0 || (s->vanilla >= 0 && s->have_retail && !changed)) {
            continue;
        }
        a->used = b->used = 1;
        {
            /* the crossing's id: 17 where the tile set gives it a ground of its own (stages 7 and 13: the ground under their bridges), else
             * the river's own (3 or 17: the game fights both as arena 3) */
            int ia = cell_id(o->ids, a->x - a->ux * 0.75f, a->z - a->uz * 0.75f), ib = cell_id(o->ids, b->x - b->ux * 0.75f, b->z - b->uz * 0.75f);

            rid = fkst_vg_rule_square(s->tiles, FKST_RIVER) >= 0 ? FKST_RIVER /* the game's ground under its bridges */
                  : ia >= 0 && vg_is_river(ia) ? ia : ib >= 0 && vg_is_river(ib) ? ib : FKST_RIVER;
        }
        for (r = 0; r < FKST_CELLS; r++) {
            for (c = 0; c < FKST_CELLS; c++) {
                if (mark[r][c]) {
                    o->ids[r][c] = (uint8_t)rid;
                    o->flag[r][c] |= FKST_COAST_CROSS;
                    o->cross_cells++;
                }
            }
        }
        cr[nc].mx = (a->x + b->x) * 0.5f, cr[nc].mz = (a->z + b->z) * 0.5f;
        {
            /* the river's direction across the gap: the main axis of its cells round the gap (the line between the two ends leans along a
             * road that crosses at an angle, and the thinned lines bend towards the cut's sharp corner) */
            float ux = a->ux - b->ux, uz = a->uz - b->uz, l = hypotf(ux, uz), mx = (a->x + b->x) * 0.5f, mz = (a->z + b->z) * 0.5f;
            float rad = 2.0f * hw + 3.0f, sx = 0, sz = 0, sxx = 0, sxz = 0, szz = 0;
            int nr = 0;

            for (r = (int)(mz - rad); r <= (int)(mz + rad); r++) {
                for (c = (int)(mx - rad); c <= (int)(mx + rad); c++) {
                    float px = (float)c + 0.5f - mx, pz = (float)r + 0.5f - mz;

                    if (r < 0 || c < 0 || r >= FKST_CELLS || c >= FKST_CELLS || mark[r][c] || !vg_is_river(o->ids[r][c]) || px * px + pz * pz > rad * rad) {
                        continue;
                    }
                    sx += px, sz += pz, sxx += px * px, sxz += px * pz, szz += pz * pz;
                    nr++;
                }
            }
            if (nr >= 6) {
                float cxx = sxx / nr - (sx / nr) * (sx / nr), cxz = sxz / nr - (sx / nr) * (sz / nr), czz = szz / nr - (sz / nr) * (sz / nr);
                float ang = 0.5f * atan2f(2.0f * cxz, cxx - czz), ex = cosf(ang), ez = sinf(ang);

                if (ex * ux + ez * uz < 0) {
                    ex = -ex, ez = -ez;
                }
                ux = ex, uz = ez, l = 1.0f;
            }
            cr[nc].dx = l > 1e-3f ? ux / l : dx / d, cr[nc].dz = l > 1e-3f ? uz / l : dz / d;
        }
        cr[nc].hw = hw;
        cr[nc].cells = n, cr[nc].cx = fx, cr[nc].cz = fz;
        nc++;
    }
    free(pr);
    vg_river_net_free(net);
    free(net);
    free(t);
    return find_cell_crossings(s, o, cr, nc, max);
}

/* a bridge over a crossing: turned along the road, long enough for the river at that angle, at the banks' height */
static void lay_bridge(const FkstStage* s, const FkstCoastOut* o, const Cross* c, const FkstBridgeModel* m, FkstBridge* b)
{
    uint8_t (*seen)[FKST_CELLS] = (uint8_t(*)[FKST_CELLS])calloc(FKST_CELLS, FKST_CELLS);
    int* stack = (int*)malloc(sizeof(int) * FKST_CELLS * FKST_CELLS * 8);
    int sp = 0, r, cc, k, na = 0, nb = 0;
    float ax = 0, az = 0, bx = 0, bz = 0, nx = -c->dz, nz = c->dx, rx, rz, cx = c->mx, cz = c->mz, cosv, ang, w, deck, len, need;

    /* the road on the two banks: the road cells joined to the crossing, within 7 cells of it */
    if (seen == NULL || stack == NULL) {
        free(seen), free(stack);
        memset(b, 0, sizeof(*b));
        b->edit = -1;
        return;
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (cc = 0; cc < FKST_CELLS; cc++) {
            if ((o->flag[r][cc] & FKST_COAST_CROSS) && hypotf((float)cc + 0.5f - c->mx, (float)r + 0.5f - c->mz) <= c->hw + GAP_MAX) {
                seen[r][cc] = 1;
                stack[sp++] = r * FKST_CELLS + cc;
            }
        }
    }
    while (sp > 0) {
        int v = stack[--sp], vr = v / FKST_CELLS, vc = v % FKST_CELLS;

        for (k = 0; k < 8; k++) {
            static const int d8[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
            int qr = vr + d8[k][1], qc = vc + d8[k][0];
            float px, pz, side;

            if (qr < 0 || qc < 0 || qr >= FKST_CELLS || qc >= FKST_CELLS || seen[qr][qc] || o->ids[qr][qc] != FKST_ROAD) {
                continue;
            }
            px = (float)qc + 0.5f, pz = (float)qr + 0.5f;
            if (hypotf(px - c->mx, pz - c->mz) > 7.0f) {
                continue;
            }
            seen[qr][qc] = 1;
            stack[sp++] = qr * FKST_CELLS + qc;
            side = c->dx * (pz - c->mz) - c->dz * (px - c->mx);
            if (side > 0.5f) {
                ax += px, az += pz, na++;
            } else if (side < -0.5f) {
                bx += px, bz += pz, nb++;
            }
        }
    }
    free(seen), free(stack);
    rx = nx, rz = nz;
    if (na > 0 && nb > 0) {
        float l, den;

        ax /= (float)na, az /= (float)na, bx /= (float)nb, bz /= (float)nb;
        rx = ax - bx, rz = az - bz;
        l = hypotf(rx, rz);
        if (l > 1e-3f) {
            rx /= l, rz /= l;
        } else {
            rx = nx, rz = nz;
        }
        /* the middle: where the road's line crosses the river's */
        den = c->dx * rz - c->dz * rx;
        if (fabsf(den) > 0.2f) {
            float px = (ax + bx) * 0.5f - c->mx, pz = (az + bz) * 0.5f - c->mz, t = (px * rz - pz * rx) / den;

            if (t > -2.0f && t < 2.0f) {
                cx = c->mx + c->dx * t, cz = c->mz + c->dz * t;
            }
        }
    }
    cosv = fabsf(rx * nx + rz * nz);
    if (cosv > 1.0f) {
        cosv = 1.0f;
    }
    ang = acosf(cosv) * 180.0f / PI_F;
    if (cosv < 0.2f) {
        cosv = 0.2f; /* a road along the river: no sensible bridge (warned) */
    }
    w = 2.0f * c->hw * FKST_CELL;
    deck = m != NULL && m->ok ? m->width * 2.0f : 100.0f;
    len = m != NULL && m->ok ? m->len * 2.0f : 180.0f;
    need = w / cosv + deck * sqrtf(1.0f - cosv * cosv) / cosv + 2.0f * BANK;
    memset(b, 0, sizeof(*b));
    b->x = wx(cx), b->z = wx(cz);
    b->river_w = w;
    b->angle = ang;
    b->need = need;
    b->cx = c->cx, b->cz = c->cz, b->cells = c->cells;
    b->scale = m != NULL && m->ok ? need / len : 1.0f;
    if (b->scale < 1.0f) {
        b->scale = 1.0f;
    }
    if (m != NULL && m->ok) {
        if (b->scale > FKST_BRIDGE_SCALE_MAX) {
            b->warn |= FKST_BRIDGE_TOO_WIDE;
            b->scale = FKST_BRIDGE_SCALE_MAX;
        } else if (b->scale > FKST_BRIDGE_LONGEST + 0.005f) {
            b->warn |= FKST_BRIDGE_WIDE;
        }
    }
    if (ang > FKST_BRIDGE_ANGLE_WARN) {
        b->warn |= FKST_BRIDGE_ANGLED;
    }
    b->yaw = atan2f(-rz, rx) * 180.0f / PI_F;
    while (b->yaw > 90.0f) {
        b->yaw -= 180.0f;
    }
    while (b->yaw <= -90.0f) {
        b->yaw += 180.0f;
    }
    b->yaw = roundf(b->yaw * 10.0f) / 10.0f;
    {
        /* the banks: just past the strip on the road's line */
        float reach = (w * 0.5f / cosv + 16.0f) / FKST_CELL;
        float h1 = fkst_height_at(s, wx(cx + rx * reach), wx(cz + rz * reach)), h2 = fkst_height_at(s, wx(cx - rx * reach), wx(cz - rz * reach));

        b->y = h1 > h2 ? h1 : h2;
    }
    b->x = roundf(b->x * 10.0f) / 10.0f, b->z = roundf(b->z * 10.0f) / 10.0f, b->y = roundf(b->y * 100.0f) / 100.0f;
    b->scale = roundf(b->scale * 1000.0f) / 1000.0f;
    b->edit = -1;
    b->px = b->x, b->pz = b->z, b->pyaw = b->yaw;
}

/* ---- the beach --------------------------------------------------------------------------------------------------------------- */

/* cells within `reach` of a cell whose water changed against the game stage (a vanilla start adds the beach only there) */
static void changed_coast(const FkstStage* s, int reach, uint8_t out[FKST_CELLS][FKST_CELLS])
{
    int r, c, dr, dc;

    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            if (s->ids[r][c] == s->rids[r][c] || (s->ids[r][c] != FKST_WATER && s->rids[r][c] != FKST_WATER)) {
                continue;
            }
            for (dr = -reach; dr <= reach; dr++) {
                for (dc = -reach; dc <= reach; dc++) {
                    int rr = r + dr, cc = c + dc;

                    if (rr >= 0 && cc >= 0 && rr < FKST_CELLS && cc < FKST_CELLS) {
                        out[rr][cc] = 1;
                    }
                }
            }
        }
    }
}

static void make_beach(const FkstStage* s, FkstCoastOut* o)
{
    FkstStage* t = (FkstStage*)malloc(sizeof(FkstStage));
    float (*S)[FKST_VERTS] = (float(*)[FKST_VERTS])malloc(sizeof(float) * FKST_VERTS * FKST_VERTS);
    uint8_t (*near)[FKST_CELLS] = (uint8_t(*)[FKST_CELLS])calloc(FKST_CELLS, FKST_CELLS);
    float w = s->coast.beach_w, amp;
    int r, c, van = s->vanilla >= 0 && s->have_retail;

    if (t == NULL || S == NULL || near == NULL) {
        free(t), free(S), free(near);
        return;
    }
    if (w < FKST_BEACH_W_MIN) {
        w = FKST_BEACH_W_MIN;
    }
    if (w > FKST_BEACH_W_MAX) {
        w = FKST_BEACH_W_MAX;
    }
    amp = 0.35f * w < 0.9f ? 0.35f * w : 0.9f;
    memcpy(t, s, sizeof(*t));
    memcpy(t->ids, o->ids, sizeof(t->ids));
    if (!vg_shore(t, S)) {
        free(t), free(S), free(near);
        return; /* no water */
    }
    if (van) {
        changed_coast(s, (int)ceilf(w) + 2, near);
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            float sc, thr;
            int coastal = 0, k;

            if (o->ids[r][c] != FKST_FIELD || s->coast.no_beach[r][c] || (van && !near[r][c])) {
                continue;
            }
            for (k = 0; k < 4; k++) {
                static const int d4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                int rr = r + d4[k][1], cc = c + d4[k][0];

                coastal |= rr >= 0 && cc >= 0 && rr < FKST_CELLS && cc < FKST_CELLS && o->ids[rr][cc] == FKST_WATER;
            }
            sc = (S[r][c] + S[r][c + 1] + S[r + 1][c] + S[r + 1][c + 1]) * 0.25f; /* the cell's middle from the shoreline, negative inland */
            thr = w + 0.4f + amp * vnoise((float)c, (float)r, s->seed);
            if (coastal || sc >= -thr) {
                o->flag[r][c] |= FKST_COAST_BEACH;
            }
        }
    }
    /* the game's beaches meet only plain ground, forest and water: no sand beside a road, a mountain or another kind (the tiles have no
     * edge between sand and most of them) */
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int dr, dc, ok = 1;

            if (!(o->flag[r][c] & FKST_COAST_BEACH)) {
                continue;
            }
            for (dr = -1; dr <= 1 && ok; dr++) {
                for (dc = -1; dc <= 1 && ok; dc++) {
                    int rr = r + dr, cc = c + dc, id;

                    if (rr < 0 || cc < 0 || rr >= FKST_CELLS || cc >= FKST_CELLS) {
                        continue;
                    }
                    id = o->ids[rr][cc];
                    ok = id == FKST_FIELD || id == FKST_WASTE || id == FKST_WATER || id == FKST_FOREST || vg_is_river(id);
                }
            }
            if (ok) {
                o->beach_cells++;
            } else {
                o->flag[r][c] &= (uint8_t)~FKST_COAST_BEACH;
            }
        }
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            if (o->flag[r][c] & FKST_COAST_BEACH) {
                o->ids[r][c] = FKST_WASTE;
            }
        }
    }
    free(t), free(S), free(near);
}

/* ---- deriving ---------------------------------------------------------------------------------------------------------------- */

void fkst_coast_derive(const FkstStage* s, const FkstBridgeModel* m, FkstCoastOut* o)
{
    Cross cr[FKST_BRIDGE_MAX];
    int nc = 0, i, k;

    memset(o, 0, sizeof(*o));
    memcpy(o->ids, s->ids, sizeof(o->ids));
    if (s->coast.bridges) {
        nc = find_crossings(s, o, cr, FKST_BRIDGE_MAX);
    }
    if (s->coast.beach) {
        if (fkst_coast_beach_ok(s->tiles)) {
            make_beach(s, o);
        } else {
            o->beach_unavailable = 1;
        }
    }
    for (i = 0; i < nc; i++) {
        FkstBridge* b = &o->b[o->nb];
        float best = 64.0f;

        lay_bridge(s, o, &cr[i], m, b);
        for (k = 0; k < FKST_BRIDGE_EDITS; k++) {
            const FkstBridgeEdit* e = &s->coast.edit[k];
            float d = hypotf(e->x - b->x, e->z - b->z);

            if (e->used && d <= best) {
                best = d;
                b->edit = k;
            }
        }
        if (b->edit >= 0) {
            const FkstBridgeEdit* e = &s->coast.edit[b->edit];

            b->off = e->off;
            b->px = b->x + e->dx, b->pz = b->z + e->dz, b->pyaw = b->yaw + e->dyaw;
        }
        o->nb++;
    }
}

void fkst_coast_apply(FkstStage* dst, const FkstCoastOut* o)
{
    int r, c;

    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            if (o->flag[r][c] && dst->ids[r][c] != FKST_WALL) {
                dst->ids[r][c] = o->ids[r][c];
            }
        }
    }
}

FkstStage* fkst_coast_stage(const FkstStage* s, const FkstCoastOut* o)
{
    FkstStage* d;

    if (o->beach_cells == 0 && o->cross_cells == 0) {
        return NULL;
    }
    d = (FkstStage*)malloc(sizeof(FkstStage));
    if (d == NULL) {
        return NULL;
    }
    memcpy(d, s, sizeof(*d));
    fkst_coast_apply(d, o);
    return d;
}

/* ---- the bridge model -------------------------------------------------------------------------------------------------------- */

typedef struct BoxCtx {
    const FkstArc* a;
    float lo[3], hi[3];
    int n;
} BoxCtx;

static void box_poly(void* u, int n, const int (*idx)[24], const FkstAttr* attrs, int na)
{
    BoxCtx* b = (BoxCtx*)u;
    int i, k, j;

    for (i = 0; i < na; i++) {
        if (attrs[i].attr != 9) {
            continue;
        }
        for (k = 0; k < n; k++) {
            float P[3];

            if (fkst_attr_read(b->a, &attrs[i], idx[k][9], P) != 3) {
                continue;
            }
            for (j = 0; j < 3; j++) {
                if (b->n == 0 || P[j] < b->lo[j]) {
                    b->lo[j] = P[j];
                }
                if (b->n == 0 || P[j] > b->hi[j]) {
                    b->hi[j] = P[j];
                }
            }
            b->n++;
        }
    }
}

int fkst_coast_bridge_model(FkstVg* vg, FkstBridgeModel* m)
{
    VgPiece* p;
    BoxCtx bc;
    uint32_t joint;
    float rot[3], sc[3], tr[3];
    int i;

    memset(m, 0, sizeof(*m));
    snprintf(m->ref, sizeof(m->ref), "%s", FKST_BRIDGE_ASSET);
    if (vg == NULL) {
        snprintf(m->why, sizeof(m->why), "the bridge is the game's own (%s), read from the disc: open the disc", FKST_BRIDGE_ASSET);
        return 0;
    }
    p = vg_piece(vg, 14, 8);
    if (p == NULL || p->nmesh < 1) {
        snprintf(m->why, sizeof(m->why), "the game's bridge (%s) could not be read from the disc", FKST_BRIDGE_ASSET);
        return 0;
    }
    memset(&bc, 0, sizeof(bc));
    bc.a = &p->a;
    joint = p->mesh[0].joint;
    for (i = 0; i < p->nmesh; i++) {
        if (p->mesh[i].joint != joint) {
            snprintf(m->why, sizeof(m->why), "the game's bridge (%s) is not one joint on this disc", FKST_BRIDGE_ASSET);
            return 0;
        }
        fkst_arc_polys(&p->a, p->mesh[i].dobj, box_poly, &bc);
    }
    if (bc.n == 0) {
        snprintf(m->why, sizeof(m->why), "the game's bridge (%s) has no polygons on this disc", FKST_BRIDGE_ASSET);
        return 0;
    }
    for (i = 0; i < 3; i++) {
        rot[i] = fa_f32(&p->a, joint + 0x14 + 4u * (uint32_t)i);
        sc[i] = fa_f32(&p->a, joint + 0x20 + 4u * (uint32_t)i);
        tr[i] = fa_f32(&p->a, joint + 0x2C + 4u * (uint32_t)i);
    }
    if (fabsf(rot[0]) + fabsf(rot[1]) + fabsf(rot[2]) > 1e-4f) {
        snprintf(m->why, sizeof(m->why), "the game's bridge (%s) is turned in its file on this disc", FKST_BRIDGE_ASSET);
        return 0;
    }
    m->c[0] = (bc.lo[0] + bc.hi[0]) * 0.5f * sc[0] + tr[0];
    m->c[1] = 0.0f; /* the joint's height: the banks' */
    m->c[2] = (bc.lo[2] + bc.hi[2]) * 0.5f * sc[2] + tr[2];
    m->len = (bc.hi[0] - bc.lo[0]) * sc[0];
    m->width = (bc.hi[2] - bc.lo[2]) * sc[2];
    if (m->len <= m->width || m->width <= 1.0f) {
        snprintf(m->why, sizeof(m->why), "the game's bridge (%s) is not the expected shape on this disc", FKST_BRIDGE_ASSET);
        return 0;
    }
    m->ok = 1;
    return 1;
}

void fkst_coast_bridge_prop(const FkstBridge* b, const FkstBridgeModel* m, float pos[3], float rot[3], float scale[3])
{
    float a = b->pyaw * PI_F / 180.0f, co = cosf(a), si = sinf(a);
    float lx = m->c[0] * b->scale, lz = m->c[2];

    /* the map draws the group at 2: world = pos + 2 R S c, so the bridge's middle lands on (px, pz) */
    pos[0] = b->px - 2.0f * (lx * co + lz * si);
    pos[1] = b->y;
    pos[2] = b->pz - 2.0f * (-lx * si + lz * co);
    pos[0] = roundf(pos[0] * 100.0f) / 100.0f;
    pos[2] = roundf(pos[2] * 100.0f) / 100.0f;
    rot[0] = 0, rot[1] = b->pyaw, rot[2] = 0;
    scale[0] = b->scale, scale[1] = 1, scale[2] = 1;
}

void fkst_coast_props_toml(const FkstStage* s, const FkstCoastOut* o, const FkstBridgeModel* m, int place, FkstBuf* out)
{
    int i, n = 0;

    if (m == NULL || !m->ok) {
        return;
    }
    for (i = 0; i < o->nb; i++) {
        float pos[3], rot[3], sc[3];
        char a[24], b2[24], c[24], y[24], s0[24];

        if (o->b[i].off) {
            continue;
        }
        if (n == 0) {
            bput(out,
                 "\n[props.stage.%d]\n# the bridges where roads cross rivers: the game's own bridge (stage 14's piece 8) by reference, made by the Stages tab "
                 "from the terrain\n# group.%d = \"Bridges\"\n",
                 s->id, FKST_BRIDGE_GROUP);
            if (place >= 0) {
                bput(out, "group.%d.place = %d\n", FKST_BRIDGE_GROUP, place);
            }
        }
        fkst_coast_bridge_prop(&o->b[i], m, pos, rot, sc);
        num(a, sizeof a, pos[0]), num(y, sizeof y, pos[1]), num(c, sizeof c, pos[2]), num(b2, sizeof b2, rot[1]), num(s0, sizeof s0, sc[0]);
        bput(out, "prop.%d.asset = \"%s\"\nprop.%d.pos = [%s, %s, %s]\n", FKST_BRIDGE_PROP_FIRST + i, m->ref, FKST_BRIDGE_PROP_FIRST + i, a, y, c);
        if (rot[1] != 0.0f) {
            bput(out, "prop.%d.rot = [0, %s, 0]\n", FKST_BRIDGE_PROP_FIRST + i, b2);
        }
        if (sc[0] != 1.0f) {
            bput(out, "prop.%d.scale = [%s, 1, 1]\n", FKST_BRIDGE_PROP_FIRST + i, s0);
        }
        bput(out, "prop.%d.group = %d\n", FKST_BRIDGE_PROP_FIRST + i, FKST_BRIDGE_GROUP);
        n++;
    }
}

/* ---- checks ------------------------------------------------------------------------------------------------------------------ */

void fkst_coast_check(const FkstStage* s, const FkstCoastOut* o, const FkstBridgeModel* m, FkstCheck* c)
{
    int i;

    if (o->beach_unavailable) {
        add_issue(c, FKST_ISSUE_INFO, -1, -1,
                  "No sand beach is made: stage %d's tiles have no sand (wasteland) square. The tiles of stages 0, 3, 4, 5, 10, 15 and 20 have one "
                  "(Stage: Tiles).",
                  s->tiles);
    }
    for (i = 0; i < o->nb; i++) {
        const FkstBridge* b = &o->b[i];

        if (b->off) {
            continue;
        }
        if (b->warn & FKST_BRIDGE_TOO_WIDE) {
            add_issue(c, FKST_ISSUE_WARN, b->cx, b->cz,
                      "The road crosses a river %.0f units wide at cell %d, %d: the game's bridge, stretched to twice its length (%.0f units), "
                      "falls short of the banks (it needs %.0f). Narrow the river there or cross it elsewhere.",
                      b->river_w, b->cx, b->cz, m != NULL && m->ok ? m->len * 2.0f * FKST_BRIDGE_SCALE_MAX : 360.0f, b->need);
        } else if (b->warn & FKST_BRIDGE_WIDE) {
            add_issue(c, FKST_ISSUE_WARN, b->cx, b->cz,
                      "The bridge at cell %d, %d is stretched to %.2f times its length to reach the banks (the game's longest is %.1f): its planks "
                      "look drawn out. Narrow the river there.",
                      b->cx, b->cz, b->scale, FKST_BRIDGE_LONGEST);
        }
        if (b->warn & FKST_BRIDGE_ANGLED) {
            add_issue(c, FKST_ISSUE_WARN, b->cx, b->cz,
                      "The road crosses the river %.0f degrees from square at cell %d, %d: the game's bridges cross square, so the deck's ends stand "
                      "over the water on one side. Cross the river more squarely.",
                      b->angle, b->cx, b->cz);
        }
    }
}

/* ---- edits ------------------------------------------------------------------------------------------------------------------- */

int fkst_coast_paint(FkstStage* s, float fx, float fz, float radius, int erase)
{
    int x, z, n = 0;

    for (z = 0; z < FKST_CELLS; z++) {
        for (x = 0; x < FKST_CELLS; x++) {
            float dx = (float)x + 0.5f - fx, dz = (float)z + 0.5f - fz;

            if (dx * dx + dz * dz <= radius * radius && s->coast.no_beach[z][x] != (uint8_t)(erase != 0)) {
                s->coast.no_beach[z][x] = (uint8_t)(erase != 0);
                n++;
            }
        }
    }
    return n;
}

int fkst_coast_edit_slot(FkstStage* s, const FkstBridge* b)
{
    int k;

    if (b->edit >= 0 && b->edit < FKST_BRIDGE_EDITS && s->coast.edit[b->edit].used) {
        return b->edit;
    }
    for (k = 0; k < FKST_BRIDGE_EDITS; k++) {
        if (!s->coast.edit[k].used) {
            memset(&s->coast.edit[k], 0, sizeof(s->coast.edit[k]));
            s->coast.edit[k].used = 1;
            s->coast.edit[k].x = b->x;
            s->coast.edit[k].z = b->z;
            return k;
        }
    }
    return -1;
}

void fkst_coast_tidy(FkstStage* s)
{
    int k;

    for (k = 0; k < FKST_BRIDGE_EDITS; k++) {
        FkstBridgeEdit* e = &s->coast.edit[k];

        if (e->used && !e->off && e->dx == 0 && e->dz == 0 && e->dyaw == 0) {
            memset(e, 0, sizeof(*e));
        }
    }
}

/* ---- the project file -------------------------------------------------------------------------------------------------------- */

void fkst_coast_save(const FkstStage* s, FkstBuf* b)
{
    int r, c, k;

    bput(b, "\n[coast]\n# the automatic sand beach and the bridges where roads cross rivers\nbeach = %d\nbeach_width = %.2f\nbridges = %d\n", s->coast.beach,
         s->coast.beach_w, s->coast.bridges);
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int c1 = c;

            if (!s->coast.no_beach[r][c]) {
                continue;
            }
            while (c1 + 1 < FKST_CELLS && s->coast.no_beach[r][c1 + 1]) {
                c1++;
            }
            bput(b, "no_beach = %d %d %d\n", r, c, c1);
            c = c1;
        }
    }
    for (k = 0; k < FKST_BRIDGE_EDITS; k++) {
        const FkstBridgeEdit* e = &s->coast.edit[k];

        if (e->used && (e->off || e->dx != 0 || e->dz != 0 || e->dyaw != 0)) {
            bput(b, "bridge = %.1f %.1f %d %.2f %.2f %.2f\n", e->x, e->z, e->off, e->dx, e->dz, e->dyaw);
        }
    }
}

int fkst_coast_load(FkstStage* s, const char* key, const char* v)
{
    if (strcmp(key, "beach") == 0) {
        s->coast.beach = atoi(v) != 0;
    } else if (strcmp(key, "beach_width") == 0) {
        float w = (float)atof(v);

        s->coast.beach_w = w < FKST_BEACH_W_MIN ? FKST_BEACH_W_MIN : w > FKST_BEACH_W_MAX ? FKST_BEACH_W_MAX : w;
    } else if (strcmp(key, "bridges") == 0) {
        s->coast.bridges = atoi(v) != 0;
    } else if (strcmp(key, "no_beach") == 0) {
        int r, c0, c1, c;

        if (sscanf(v, "%d %d %d", &r, &c0, &c1) == 3 && r >= 0 && r < FKST_CELLS && c0 >= 0 && c1 < FKST_CELLS) {
            for (c = c0; c <= c1; c++) {
                s->coast.no_beach[r][c] = 1;
            }
        }
    } else if (strcmp(key, "bridge") == 0) {
        float x, z, dx, dz, dyaw;
        int off, k;

        if (sscanf(v, "%f %f %d %f %f %f", &x, &z, &off, &dx, &dz, &dyaw) == 6) {
            for (k = 0; k < FKST_BRIDGE_EDITS; k++) {
                FkstBridgeEdit* e = &s->coast.edit[k];

                if (!e->used) {
                    e->used = 1, e->x = x, e->z = z, e->off = off != 0, e->dx = dx, e->dz = dz, e->dyaw = dyaw;
                    break;
                }
            }
        }
    } else {
        return 0;
    }
    return 1;
}
