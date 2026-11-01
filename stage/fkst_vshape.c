/*
 * fkst_vg: the smooth shapes of a vanilla-style stage (STAGES.md "Forests, rivers and the sea"), measured on the game's own stages
 * (vanilla-ground.md, "The shapes of rivers, coasts, surf and forests"):
 *
 *   - the shore field: the signed distance in cells from a smooth shoreline (the land cells blurred by one cell, cut at 0.3), seaward
 *     positive, at every grid point. The game's coasts lie on it: the shoreline at 0, the sea's edge and the sunk ground's rim at 1, the
 *     surf's outer edge at 3;
 *   - the river network: the river cells' smoothed skeleton as centre lines between forks and free ends, each with its half-width (0.82 x
 *     the distance to the nearest non-river ground, as the game's strips are narrower than their cells);
 *   - the forest field: the forest cells blurred by one cell, at every grid point.
 *
 * Everything works on a raster of VG_RN samples a cell over the 90 x 90 cells.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fkst_vg_priv.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RW (FKST_CELLS * VG_RN)

/* ---- raster helpers ---------------------------------------------------------------------------------------------------------- */

/* separable Gaussian blur of a RW x RW raster (sigma in cells), the edges extended */
static void blur(float* a, float sigma)
{
    int rad = (int)ceilf(3.0f * sigma * VG_RN), i, x, y, k;
    float* ker = (float*)malloc(sizeof(float) * (size_t)(2 * rad + 1));
    float* line = (float*)malloc(sizeof(float) * RW);
    float sum = 0;

    for (i = -rad; i <= rad; i++) {
        float t = (float)i / VG_RN;

        ker[i + rad] = expf(-t * t / (2.0f * sigma * sigma));
        sum += ker[i + rad];
    }
    for (i = 0; i <= 2 * rad; i++) {
        ker[i] /= sum;
    }
    for (y = 0; y < RW; y++) {
        for (x = 0; x < RW; x++) {
            float v = 0;

            for (k = -rad; k <= rad; k++) {
                int xx = x + k < 0 ? 0 : x + k >= RW ? RW - 1 : x + k;

                v += ker[k + rad] * a[y * RW + xx];
            }
            line[x] = v;
        }
        memcpy(a + y * RW, line, sizeof(float) * RW);
    }
    for (x = 0; x < RW; x++) {
        for (y = 0; y < RW; y++) {
            float v = 0;

            for (k = -rad; k <= rad; k++) {
                int yy = y + k < 0 ? 0 : y + k >= RW ? RW - 1 : y + k;

                v += ker[k + rad] * a[yy * RW + x];
            }
            line[y] = v;
        }
        for (y = 0; y < RW; y++) {
            a[y * RW + x] = line[y];
        }
    }
    free(ker);
    free(line);
}

/* the squared distance transform of one line (Felzenszwalb and Huttenlocher) */
static void edt1(const float* f, float* d, int n, int* v, float* z)
{
    int k = 0, q;

    v[0] = 0;
    z[0] = -1e30f;
    z[1] = 1e30f;
    for (q = 1; q < n; q++) {
        float s = ((f[q] + (float)q * (float)q) - (f[v[k]] + (float)v[k] * (float)v[k])) / (2.0f * (float)q - 2.0f * (float)v[k]);

        while (s <= z[k]) {
            k--;
            s = ((f[q] + (float)q * (float)q) - (f[v[k]] + (float)v[k] * (float)v[k])) / (2.0f * (float)q - 2.0f * (float)v[k]);
        }
        k++;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e30f;
    }
    k = 0;
    for (q = 0; q < n; q++) {
        while (z[k + 1] < (float)q) {
            k++;
        }
        d[q] = ((float)q - (float)v[k]) * ((float)q - (float)v[k]) + f[v[k]];
    }
}

/* out = the distance in cells from each sample to the nearest sample where mask is set (a large value when none is) */
static void edt(const uint8_t* mask, float* out)
{
    float* f = (float*)malloc(sizeof(float) * RW);
    float* d = (float*)malloc(sizeof(float) * RW);
    float* z = (float*)malloc(sizeof(float) * (RW + 1));
    int* v = (int*)malloc(sizeof(int) * RW);
    int x, y;
    const float inf = 1e12f;

    for (x = 0; x < RW; x++) {
        for (y = 0; y < RW; y++) {
            f[y] = mask[y * RW + x] ? 0.0f : inf;
        }
        edt1(f, d, RW, v, z);
        for (y = 0; y < RW; y++) {
            out[y * RW + x] = d[y];
        }
    }
    for (y = 0; y < RW; y++) {
        memcpy(f, out + y * RW, sizeof(float) * RW);
        edt1(f, d, RW, v, z);
        for (x = 0; x < RW; x++) {
            out[y * RW + x] = sqrtf(d[x]) / VG_RN;
        }
    }
    free(f);
    free(d);
    free(z);
    free(v);
}

/* the raster's value at a grid point: the mean of the four samples round it */
static float at_vertex(const float* a, int r, int c)
{
    float s = 0;
    int dr, dc;

    for (dr = -1; dr <= 0; dr++) {
        for (dc = -1; dc <= 0; dc++) {
            int y = r * VG_RN + dr, x = c * VG_RN + dc;

            y = y < 0 ? 0 : y >= RW ? RW - 1 : y;
            x = x < 0 ? 0 : x >= RW ? RW - 1 : x;
            s += a[y * RW + x];
        }
    }
    return s / 4.0f;
}

static float sample(const float* a, float x, float z);

/* the largest value within `r` cells of a point (5 x 5 samples) */
static float local_max(const float* a, float x, float z, float r)
{
    float m = 0;
    int i, j;

    for (i = -2; i <= 2; i++) {
        for (j = -2; j <= 2; j++) {
            float v = sample(a, x + r * (float)i / 2.0f, z + r * (float)j / 2.0f);

            m = v > m ? v : m;
        }
    }
    return m;
}

/* bilinear sample of a raster at a point in cells */
static float sample(const float* a, float x, float z)
{
    float fx = x * VG_RN - 0.5f, fz = z * VG_RN - 0.5f, tx, tz;
    int x0, z0, x1, z1;

    fx = fx < 0 ? 0 : fx > RW - 1 ? (float)(RW - 1) : fx;
    fz = fz < 0 ? 0 : fz > RW - 1 ? (float)(RW - 1) : fz;
    x0 = (int)fx, z0 = (int)fz;
    x1 = x0 + 1 < RW ? x0 + 1 : x0, z1 = z0 + 1 < RW ? z0 + 1 : z0;
    tx = fx - (float)x0, tz = fz - (float)z0;
    return (a[z0 * RW + x0] * (1 - tx) + a[z0 * RW + x1] * tx) * (1 - tz) + (a[z1 * RW + x0] * (1 - tx) + a[z1 * RW + x1] * tx) * tz;
}

static void cells_raster(const FkstStage* s, int (*pred)(int id), float* out)
{
    int y, x;

    for (y = 0; y < RW; y++) {
        for (x = 0; x < RW; x++) {
            out[y * RW + x] = pred(s->ids[y / VG_RN][x / VG_RN]) ? 1.0f : 0.0f;
        }
    }
}

/* ---- the shore field --------------------------------------------------------------------------------------------------------- */

static int is_land(int id)
{
    return id != FKST_WATER;
}

int vg_shore(const FkstStage* s, float S[FKST_VERTS][FKST_VERTS])
{
    float* b = (float*)malloc(sizeof(float) * RW * RW);
    float* din = (float*)malloc(sizeof(float) * RW * RW);
    float* dout = (float*)malloc(sizeof(float) * RW * RW);
    uint8_t* in = (uint8_t*)malloc(RW * RW);
    uint8_t* out = (uint8_t*)malloc(RW * RW);
    static uint8_t keep[FKST_VERTS][FKST_VERTS];
    int r, c, i, any = 0;

    for (r = 0; r < FKST_CELLS && !any; r++) {
        for (c = 0; c < FKST_CELLS && !any; c++) {
            any = s->ids[r][c] == FKST_WATER;
        }
    }
    if (!any) {
        for (r = 0; r < FKST_VERTS; r++) {
            for (c = 0; c < FKST_VERTS; c++) {
                S[r][c] = -99.0f;
            }
        }
        free(b), free(din), free(dout), free(in), free(out);
        return 0;
    }
    if (vg_curve_has_coast(s)) {
        vg_curve_shore_cells(s, b); /* a coast curve's cells count as what is painted under them */
    } else {
        cells_raster(s, is_land, b);
    }
    blur(b, 1.0f);
    for (i = 0; i < RW * RW; i++) {
        in[i] = b[i] >= 0.3f;
    }
    if (vg_curve_has_coast(s)) {
        vg_curve_shore_mask(s, in); /* the drawn shapes: water inside, land inside an island */
    }
    for (i = 0; i < RW * RW; i++) {
        out[i] = !in[i];
    }
    edt(in, din);   /* to the smooth land: positive at sea */
    edt(out, dout); /* to the smooth sea */
    for (i = 0; i < RW * RW; i++) {
        b[i] = din[i] - dout[i];
    }
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            S[r][c] = at_vertex(b, r, c);
        }
    }
    memset(keep, 0, sizeof(keep));
    if (vg_curve_has_coast(s)) {
        vg_curve_shore_exact(s, in, S, keep); /* the drawn shoreline exact */
    }
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            int dr, dc, land = 0;

            if (keep[r][c]) {
                continue;
            }
            for (dr = -1; dr <= 0; dr++) {
                for (dc = -1; dc <= 0; dc++) {
                    int rr = r + dr, cc = c + dc;

                    land |= rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS && s->ids[rr][cc] != FKST_WATER;
                }
            }
            /* a land cell never pokes past the shoreline */
            if (land && S[r][c] > 0.0f) {
                S[r][c] = 0.0f;
            }
        }
    }
    free(b), free(din), free(dout), free(in), free(out);
    return 1;
}

/* ---- the forest field -------------------------------------------------------------------------------------------------------- */

static int is_forest(int id)
{
    return id == FKST_FOREST;
}

void vg_forest_field(const FkstStage* s, float f[FKST_VERTS][FKST_VERTS])
{
    float* b = (float*)malloc(sizeof(float) * RW * RW);
    int r, c;

    cells_raster(s, is_forest, b);
    blur(b, 1.0f);
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            f[r][c] = at_vertex(b, r, c);
        }
    }
    free(b);
}

/* ---- the river network ------------------------------------------------------------------------------------------------------- */

static int is_river(int id)
{
    return vg_is_river(id);
}

/* one pass of Zhang-Suen thinning; returns the samples removed */
static int thin_pass(uint8_t* m, int step, uint8_t* del)
{
    int x, y, n = 0;

    memset(del, 0, RW * RW);
    for (y = 1; y < RW - 1; y++) {
        for (x = 1; x < RW - 1; x++) {
            int p[9], b = 0, a = 0, k;

            if (!m[y * RW + x]) {
                continue;
            }
            /* p2..p9 clockwise from north */
            p[1] = m[(y - 1) * RW + x], p[2] = m[(y - 1) * RW + x + 1], p[3] = m[y * RW + x + 1], p[4] = m[(y + 1) * RW + x + 1];
            p[5] = m[(y + 1) * RW + x], p[6] = m[(y + 1) * RW + x - 1], p[7] = m[y * RW + x - 1], p[8] = m[(y - 1) * RW + x - 1];
            for (k = 1; k <= 8; k++) {
                b += p[k];
                a += !p[k] && p[k % 8 + 1];
            }
            if (b < 2 || b > 6 || a != 1) {
                continue;
            }
            if (step == 0 ? (p[1] && p[3] && p[5]) || (p[3] && p[5] && p[7]) : (p[1] && p[3] && p[7]) || (p[1] && p[5] && p[7])) {
                continue;
            }
            del[y * RW + x] = 1;
            n++;
        }
    }
    for (x = 0; x < RW * RW; x++) {
        if (del[x]) {
            m[x] = 0;
        }
    }
    return n;
}

static const int k_n8[8][2] = { { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 } }; /* (dx, dy) clockwise */

static int sk(const uint8_t* m, int x, int y)
{
    return x >= 0 && x < RW && y >= 0 && y < RW && m[y * RW + x];
}

/* the crossing number: 0 -> 1 transitions round the 8 neighbours (1 on a line, 3 or more at a fork) and the neighbours set */
static void classify(const uint8_t* m, int x, int y, int* cross, int* nb)
{
    int k;

    *cross = 0, *nb = 0;
    for (k = 0; k < 8; k++) {
        int a = sk(m, x + k_n8[k][0], y + k_n8[k][1]), b = sk(m, x + k_n8[(k + 1) & 7][0], y + k_n8[(k + 1) & 7][1]);

        *nb += a;
        *cross += !a && b;
    }
}

typedef struct PBuf {
    float* v; /* (x, z) pairs in cells */
    int n, cap;
} PBuf;

static void pb_put(PBuf* b, float x, float z)
{
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 256;
        b->v = (float*)realloc(b->v, sizeof(float) * 2 * (size_t)b->cap);
        if (b->v == NULL) {
            abort();
        }
    }
    b->v[2 * b->n] = x, b->v[2 * b->n + 1] = z;
    b->n++;
}

/* resample a polyline (cells) at `step` cells along it (closed: the result does not repeat the first point) */
static void resample(const float* p, int n, int closed, float step, PBuf* out)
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
            pb_put(out, p[0], p[1]);
        }
        return;
    }
    segs = (int)floorf(total / step + 0.5f);
    segs = segs < 1 ? 1 : segs;
    step = total / (float)segs;
    pb_put(out, p[0], p[1]);
    next = step;
    for (i = 0; i < m && out->n < segs + (closed ? 0 : 1); i++) {
        const float* a = p + 2 * i;
        const float* b = p + 2 * ((i + 1) % n);
        float len = hypotf(b[0] - a[0], b[1] - a[1]);

        while (len > 0 && acc + len >= next - 1e-5f && out->n < segs) {
            float t = (next - acc) / len;

            pb_put(out, a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t);
            next += step;
        }
        acc += len;
    }
    if (!closed) {
        pb_put(out, p[2 * (n - 1)], p[2 * (n - 1) + 1]);
    }
}

/* Gaussian smoothing along a polyline (sigma in points), the ends kept (closed lines wrap) */
static void smooth_line(float* p, int n, int closed, float sigma)
{
    float* t = (float*)malloc(sizeof(float) * 2 * (size_t)n);
    int rad = (int)ceilf(2.5f * sigma), i, k;

    if (n < 3 || sigma <= 0) {
        free(t);
        return;
    }
    for (i = 0; i < n; i++) {
        float sx = 0, sz = 0, sw = 0;
        int r = rad;

        if (!closed) {
            /* a window that stays inside the line keeps the ends where they are */
            r = i < r ? i : r;
            r = n - 1 - i < r ? n - 1 - i : r;
        }
        for (k = -r; k <= r; k++) {
            int j = i + k;
            float w = expf(-(float)(k * k) / (2.0f * sigma * sigma));

            j = closed ? ((j % n) + n) % n : j;
            sx += w * p[2 * j], sz += w * p[2 * j + 1], sw += w;
        }
        t[2 * i] = sx / sw, t[2 * i + 1] = sz / sw;
    }
    memcpy(p, t, sizeof(float) * 2 * (size_t)n);
    free(t);
}

typedef struct RawEdge {
    int a, b, closed; /* node indices (-1 none) */
    PBuf px;
} RawEdge;

static int near_border(float x, float z, float d)
{
    return x < d || z < d || x > FKST_CELLS - d || z > FKST_CELLS - d;
}

void vg_river_net_free(VgRiverNet* net)
{
    int i;

    for (i = 0; i < net->nl; i++) {
        free(net->l[i].p);
        free(net->l[i].hw);
    }
    net->nl = net->nn = 0;
}

int vg_river_net(const FkstStage* s, VgRiverNet* net)
{
    float* b = (float*)malloc(sizeof(float) * RW * RW);
    float* dist = (float*)malloc(sizeof(float) * RW * RW);
    uint8_t* m = (uint8_t*)malloc(RW * RW);
    uint8_t* del = (uint8_t*)malloc(RW * RW);
    int* node_of = (int*)malloc(sizeof(int) * RW * RW);
    uint8_t* seen = (uint8_t*)calloc(RW * RW, 1);
    static RawEdge edges[256];
    int ne = 0, i, x, y, any = 0, nn = 0, pass;
    float nsx[VG_RIVER_NODES], nsz[VG_RIVER_NODES];
    int ncount[VG_RIVER_NODES];

    memset(net, 0, sizeof(*net));
    cells_raster(s, is_river, b);
    vg_curve_mask_rivers(s, b); /* a river curve's cells: its line is the curve's (vg_curve_rivers) */
    for (i = 0; i < RW * RW && !any; i++) {
        any = b[i] > 0;
    }
    if (!any) {
        free(b), free(dist), free(m), free(del), free(node_of), free(seen);
        return vg_curve_rivers(s, net);
    }
    /* the river cells smoothed (a stair of cells becomes a band), then thinned to their middle line */
    blur(b, 0.7f);
    for (i = 0; i < RW * RW; i++) {
        m[i] = b[i] >= 0.5f;
        del[i] = !m[i];
    }
    edt(del, dist); /* each sample's distance to the ground beside the river */
    for (i = 0; i < RW; i++) {
        m[i] = m[(RW - 1) * RW + i] = m[i * RW] = m[i * RW + RW - 1] = 0;
    }
    while (thin_pass(m, 0, del) + thin_pass(m, 1, del) > 0) {
    }
    /* nodes: forks (crossing number 3 or more) and free ends (one neighbour), forks next to each other as one */
    for (i = 0; i < RW * RW; i++) {
        node_of[i] = -1;
    }
    for (y = 0; y < RW; y++) {
        for (x = 0; x < RW; x++) {
            int cr, nb;

            if (!m[y * RW + x]) {
                continue;
            }
            classify(m, x, y, &cr, &nb);
            if (nb == 0) {
                m[y * RW + x] = 0; /* a lone sample */
                continue;
            }
            if ((cr >= 3 || nb == 1) && node_of[y * RW + x] < 0 && nn < VG_RIVER_NODES) {
                /* flood the node's samples (adjacent fork samples) */
                int stack[64], sp = 0;

                node_of[y * RW + x] = nn;
                nsx[nn] = 0, nsz[nn] = 0, ncount[nn] = 0;
                stack[sp++] = y * RW + x;
                while (sp) {
                    int v = stack[--sp], vx = v % RW, vy = v / RW, k;

                    nsx[nn] += (float)vx, nsz[nn] += (float)vy, ncount[nn]++;
                    if (nb == 1) {
                        break; /* a free end is one sample */
                    }
                    for (k = 0; k < 8; k++) {
                        int qx = vx + k_n8[k][0], qy = vy + k_n8[k][1], c2, n2;

                        if (!sk(m, qx, qy) || node_of[qy * RW + qx] >= 0) {
                            continue;
                        }
                        classify(m, qx, qy, &c2, &n2);
                        if (c2 >= 3 && sp < 64) {
                            node_of[qy * RW + qx] = nn;
                            stack[sp++] = qy * RW + qx;
                        }
                    }
                }
                nn++;
            }
        }
    }
    /* edges: walks from each node along the line to the next node */
    for (y = 0; y < RW; y++) {
        for (x = 0; x < RW; x++) {
            int k, start = y * RW + x;

            if (!m[start] || node_of[start] < 0) {
                continue;
            }
            for (k = 0; k < 8 && ne < 256; k++) {
                int qx = x + k_n8[k][0], qy = y + k_n8[k][1], cur, prev = start, nxt;
                RawEdge* e;

                if (!sk(m, qx, qy) || seen[qy * RW + qx] || node_of[qy * RW + qx] == node_of[start]) {
                    continue;
                }
                e = &edges[ne];
                memset(e, 0, sizeof(*e));
                e->a = node_of[start], e->b = -1;
                pb_put(&e->px, ((float)x + 0.5f) / VG_RN, ((float)y + 0.5f) / VG_RN);
                cur = qy * RW + qx;
                for (;;) {
                    int cx = cur % RW, cy = cur / RW, j, best = -1;

                    pb_put(&e->px, ((float)cx + 0.5f) / VG_RN, ((float)cy + 0.5f) / VG_RN);
                    if (node_of[cur] >= 0) {
                        e->b = node_of[cur];
                        break;
                    }
                    seen[cur] = 1;
                    /* the next sample: an unseen neighbour, the four sides before the corners, a node before anything */
                    for (j = 0; j < 8; j++) {
                        int jj = (j < 4) ? j * 2 : (j - 4) * 2 + 1, tx = cx + k_n8[jj][0], ty = cy + k_n8[jj][1], t = ty * RW + tx;

                        if (!sk(m, tx, ty) || t == prev || seen[t]) {
                            continue;
                        }
                        if (node_of[t] >= 0 && node_of[t] != e->a) {
                            best = t;
                            break;
                        }
                        if (node_of[t] >= 0 && e->px.n <= 2) {
                            continue; /* do not step straight back into the start node */
                        }
                        if (best < 0) {
                            best = t;
                        }
                    }
                    if (best < 0) {
                        break; /* a dead end (a loop back into a seen sample) */
                    }
                    nxt = best;
                    prev = cur;
                    cur = nxt;
                }
                if (e->px.n >= 2) {
                    ne++;
                } else {
                    free(e->px.v);
                }
            }
        }
    }
    /* loops with no node */
    for (y = 0; y < RW; y++) {
        for (x = 0; x < RW && ne < 256; x++) {
            int cur = y * RW + x, prev = -1;
            RawEdge* e;

            if (!m[cur] || seen[cur] || node_of[cur] >= 0) {
                continue;
            }
            e = &edges[ne];
            memset(e, 0, sizeof(*e));
            e->a = e->b = -1, e->closed = 1;
            while (cur >= 0) {
                int cx = cur % RW, cy = cur / RW, j, best = -1;

                seen[cur] = 1;
                pb_put(&e->px, ((float)cx + 0.5f) / VG_RN, ((float)cy + 0.5f) / VG_RN);
                for (j = 0; j < 8; j++) {
                    int jj = (j < 4) ? j * 2 : (j - 4) * 2 + 1, tx = cx + k_n8[jj][0], ty = cy + k_n8[jj][1], t = ty * RW + tx;

                    if (sk(m, tx, ty) && t != prev && !seen[t]) {
                        best = t;
                        break;
                    }
                }
                prev = cur;
                cur = best;
            }
            if (e->px.n >= 8) {
                ne++;
            } else {
                free(e->px.v);
            }
        }
    }
    /* prune the short spurs thinning leaves at a blob's corners, then join the lines that meet two by two */
    for (pass = 0; pass < 4; pass++) {
        int deg[VG_RIVER_NODES] = { 0 }, changed = 0, j;

        for (i = 0; i < ne; i++) {
            if (edges[i].px.n == 0) {
                continue;
            }
            if (edges[i].a >= 0) {
                deg[edges[i].a]++;
            }
            if (edges[i].b >= 0) {
                deg[edges[i].b]++;
            }
        }
        for (i = 0; i < ne; i++) {
            RawEdge* e = &edges[i];
            int fa, fb, fork;
            float len = 0, w;
            const float* q;

            if (e->px.n == 0 || e->closed) {
                continue;
            }
            fa = e->a < 0 || deg[e->a] == 1, fb = e->b < 0 || deg[e->b] == 1;
            if (fa == fb) {
                continue; /* a whole river, or a line between two forks */
            }
            fork = fa ? e->b : e->a;
            if (fork < 0 || deg[fork] < 3) {
                continue;
            }
            q = fa ? e->px.v : e->px.v + 2 * (e->px.n - 1); /* the free end */
            if (near_border(q[0], q[1], 1.5f)) {
                continue; /* a river leaving the map */
            }
            for (j = 0; j + 1 < e->px.n; j++) {
                len += hypotf(e->px.v[2 * j + 2] - e->px.v[2 * j], e->px.v[2 * j + 3] - e->px.v[2 * j + 1]);
            }
            w = sample(dist, nsx[fork] / (float)ncount[fork] / VG_RN + 0.5f / VG_RN, nsz[fork] / (float)ncount[fork] / VG_RN + 0.5f / VG_RN);
            if (len < w + 1.5f) {
                free(e->px.v);
                memset(&e->px, 0, sizeof(e->px));
                deg[fork]--;
                changed = 1;
            }
        }
        /* join at nodes of two */
        for (j = 0; j < nn; j++) {
            int e1 = -1, e2 = -1, cnt = 0;

            for (i = 0; i < ne; i++) {
                if (edges[i].px.n == 0 || edges[i].closed) {
                    continue;
                }
                if (edges[i].a == j || edges[i].b == j) {
                    cnt += (edges[i].a == j) + (edges[i].b == j);
                    if (e1 < 0) {
                        e1 = i;
                    } else if (e2 < 0) {
                        e2 = i;
                    }
                }
            }
            if (cnt != 2) {
                continue;
            }
            if (e2 < 0) {
                /* one line leaving and coming back: a loop */
                edges[e1].closed = 1;
                edges[e1].a = edges[e1].b = -1;
                changed = 1;
                continue;
            }
            {
                RawEdge* A = &edges[e1];
                RawEdge* B = &edges[e2];
                PBuf nb = { 0 };
                int k;

                /* A ends at j, B starts at j */
                if (A->a == j) {
                    for (k = 0; k < A->px.n / 2; k++) {
                        float t0 = A->px.v[2 * k], t1 = A->px.v[2 * k + 1];

                        A->px.v[2 * k] = A->px.v[2 * (A->px.n - 1 - k)], A->px.v[2 * k + 1] = A->px.v[2 * (A->px.n - 1 - k) + 1];
                        A->px.v[2 * (A->px.n - 1 - k)] = t0, A->px.v[2 * (A->px.n - 1 - k) + 1] = t1;
                    }
                    k = A->a, A->a = A->b, A->b = k;
                }
                if (B->b == j) {
                    for (k = 0; k < B->px.n / 2; k++) {
                        float t0 = B->px.v[2 * k], t1 = B->px.v[2 * k + 1];

                        B->px.v[2 * k] = B->px.v[2 * (B->px.n - 1 - k)], B->px.v[2 * k + 1] = B->px.v[2 * (B->px.n - 1 - k) + 1];
                        B->px.v[2 * (B->px.n - 1 - k)] = t0, B->px.v[2 * (B->px.n - 1 - k) + 1] = t1;
                    }
                    k = B->a, B->a = B->b, B->b = k;
                }
                for (k = 0; k < A->px.n; k++) {
                    pb_put(&nb, A->px.v[2 * k], A->px.v[2 * k + 1]);
                }
                for (k = 1; k < B->px.n; k++) {
                    pb_put(&nb, B->px.v[2 * k], B->px.v[2 * k + 1]);
                }
                free(A->px.v);
                A->px = nb;
                A->b = B->b;
                free(B->px.v);
                memset(&B->px, 0, sizeof(B->px));
                if (A->a == A->b && A->a >= 0) {
                    A->closed = 1;
                    A->a = A->b = -1;
                }
                changed = 1;
            }
        }
        if (!changed) {
            break;
        }
    }
    /* the lines: smoothed, resampled a cell apart, the free ends near the border carried to it, the half-widths */
    for (i = 0; i < nn; i++) {
        net->node[i].x = nsx[i] / (float)ncount[i] / VG_RN + 0.5f / VG_RN;
        net->node[i].z = nsz[i] / (float)ncount[i] / VG_RN + 0.5f / VG_RN;
        net->node[i].deg = 0;
    }
    net->nn = nn;
    for (i = 0; i < ne; i++) {
        RawEdge* e = &edges[i];
        PBuf rs = { 0 };
        VgRLine* L;
        float wmed = 0, sig;
        int k, end;

        if (e->px.n < 2) {
            free(e->px.v);
            continue;
        }
        if (net->nl >= VG_RIVER_LINES) {
            free(e->px.v);
            continue;
        }
        /* fork ends on the fork's middle */
        if (!e->closed && e->a >= 0) {
            e->px.v[0] = net->node[e->a].x, e->px.v[1] = net->node[e->a].z;
        }
        if (!e->closed && e->b >= 0) {
            e->px.v[2 * (e->px.n - 1)] = net->node[e->b].x, e->px.v[2 * (e->px.n - 1) + 1] = net->node[e->b].z;
        }
        resample(e->px.v, e->px.n, e->closed, 0.5f, &rs);
        for (k = 0; k < rs.n; k++) {
            wmed += sample(dist, rs.v[2 * k], rs.v[2 * k + 1]);
        }
        wmed /= (float)(rs.n ? rs.n : 1);
        sig = (wmed > 1.5f ? wmed : 1.5f) * 2.0f; /* in points half a cell apart: sigma = max(1.5 cells, the half-width) */
        smooth_line(rs.v, rs.n, e->closed, sig);
        /* free ends: carried to the border when near it, else a little past the thinning's end (it stops short of the river's end) */
        for (end = 0; end < 2 && !e->closed && rs.n >= 2; end++) {
            int fork = end == 0 ? e->a : e->b, deg = 0, j;
            float* p0 = end == 0 ? rs.v : rs.v + 2 * (rs.n - 1);
            const float* p1 = end == 0 ? rs.v + 2 : rs.v + 2 * (rs.n - 2);
            float dx = p0[0] - p1[0], dz = p0[1] - p1[1], l = hypotf(dx, dz), t = 1e9f;

            for (j = 0; j < ne; j++) {
                if (fork >= 0 && edges[j].px.n >= 2 && !edges[j].closed) {
                    deg += (edges[j].a == fork) + (edges[j].b == fork);
                }
            }
            if (fork >= 0 && deg >= 2) {
                continue;
            }
            if (l < 1e-5f) {
                continue;
            }
            dx /= l, dz /= l;
            if (near_border(p0[0], p0[1], 2.5f)) {
                if (dx > 1e-4f) {
                    t = fminf(t, ((float)FKST_CELLS - p0[0]) / dx);
                }
                if (dx < -1e-4f) {
                    t = fminf(t, -p0[0] / dx);
                }
                if (dz > 1e-4f) {
                    t = fminf(t, ((float)FKST_CELLS - p0[1]) / dz);
                }
                if (dz < -1e-4f) {
                    t = fminf(t, -p0[1] / dz);
                }
                if (t > 4.0f) {
                    t = sample(dist, p0[0], p0[1]);
                }
            } else {
                t = sample(dist, p0[0], p0[1]);
            }
            p0[0] += dx * t, p0[1] += dz * t;
        }
        L = &net->l[net->nl];
        memset(L, 0, sizeof(*L));
        L->closed = e->closed;
        L->node[0] = e->closed ? -1 : e->a;
        L->node[1] = e->closed ? -1 : e->b;
        {
            PBuf r2 = { 0 };

            resample(rs.v, rs.n, e->closed, 1.0f, &r2);
            L->n = r2.n;
            L->p = r2.v;
        }
        L->hw = (float*)malloc(sizeof(float) * (size_t)(L->n > 0 ? L->n : 1));
        for (k = 0; k < L->n; k++) {
            float w = 0.82f * local_max(dist, L->p[2 * k], L->p[2 * k + 1], 1.0f);

            L->hw[k] = w < 0.5f ? 0.5f : w > 6.0f ? 6.0f : w;
        }
        /* the width smoothed along the line */
        if (L->n >= 3) {
            float* t = (float*)malloc(sizeof(float) * (size_t)L->n);

            for (k = 0; k < L->n; k++) {
                float sum = 0, sw = 0;
                int j;

                for (j = -2; j <= 2; j++) {
                    int q = k + j;

                    if (L->closed) {
                        q = ((q % L->n) + L->n) % L->n;
                    } else if (q < 0 || q >= L->n) {
                        continue;
                    }
                    sum += L->hw[q], sw += 1;
                }
                t[k] = sum / sw;
            }
            memcpy(L->hw, t, sizeof(float) * (size_t)L->n);
            free(t);
        }
        if (L->n >= 2) {
            if (L->node[0] >= 0) {
                net->node[L->node[0]].deg++;
            }
            if (L->node[1] >= 0) {
                net->node[L->node[1]].deg++;
            }
            net->nl++;
        } else {
            free(L->p);
            free(L->hw);
        }
        free(rs.v);
        free(e->px.v);
    }
    free(b), free(dist), free(m), free(del), free(node_of), free(seen);
    return vg_curve_rivers(s, net);
}

/* the nearest point of the network's lines: distance (cells) and the half-width there; 1e9 when there are no lines */
float vg_river_dist(const VgRiverNet* net, float x, float z, float* hw)
{
    float best = 1e9f;
    int i, k;

    *hw = 0;
    for (i = 0; i < net->nl; i++) {
        const VgRLine* L = &net->l[i];
        int m = L->closed ? L->n : L->n - 1;

        for (k = 0; k < m; k++) {
            int k2 = (k + 1) % L->n;
            float ax = L->p[2 * k], az = L->p[2 * k + 1], bx = L->p[2 * k2], bz = L->p[2 * k2 + 1];
            float dx = bx - ax, dz = bz - az, l2 = dx * dx + dz * dz, t = 0, d;

            if (l2 > 1e-9f) {
                t = ((x - ax) * dx + (z - az) * dz) / l2;
                t = t < 0 ? 0 : t > 1 ? 1 : t;
            }
            d = hypotf(ax + dx * t - x, az + dz * t - z);
            if (d < best) {
                best = d;
                *hw = L->hw[k] + (L->hw[k2] - L->hw[k]) * t;
            }
        }
    }
    return best;
}
