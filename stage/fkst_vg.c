/*
 * fkst_vg: vanilla-style grounds and stages started from a game stage (fkst_vg.h). The forest, river, sea and surf pieces are in
 * fkst_vgw.c.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fkst_vg_priv.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOCAL_TABLES 0x8018C0C4u  /* u32*[30] -> u32[21]: the scenery pieces' offsets in LOCALnn.MRG */
#define BASE_TABLE 0x80181540u    /* 16 bytes a base, 8 bases a stage */
#define MSG_BASE_NAME 0x856       /* + stage * 8 + node */
#define MSG_BASE_DESC 0x90E

/* The rule's choices per game stage (the table of vanilla-ground.md, Part 1): plain squares (id -> square), what a forest cell and a water
 * cell count as for their neighbours' corners (-1 not counted), the priority of a tie (first wins). Everything else is read from the
 * disc: the square and turn each corner pattern gets, the UVs, the forest square. */
static const VgRule k_rules[] = {
    { 0, 16, 4, 5, { {0, 8}, {1, 31}, {4, 10}, {5, 25}, {16, 9} }, 4, { 5, 16, 0, 4 } },
    { 1, 16, -1, 4, { {0, 8}, {1, 31}, {5, 25}, {16, 9} }, 3, { 5, 16, 0 } },
    { 2, 16, -1, 5, { {0, 8}, {1, 31}, {5, 25}, {15, 27}, {16, 9} }, 4, { 5, 15, 16, 0 } },
    { 3, 16, -1, 6, { {0, 8}, {1, 31}, {4, 10}, {5, 25}, {15, 27}, {16, 9} }, 5, { 5, 15, 16, 0, 4 } },
    { 4, 16, 4, 5, { {0, 8}, {1, 31}, {4, 21}, {15, 27}, {16, 9} }, 4, { 15, 4, 16, 0 } },
    { 5, 16, -1, 6, { {0, 8}, {1, 31}, {4, 10}, {5, 25}, {15, 27}, {16, 9} }, 5, { 5, 15, 4, 16, 0 } },
    { 6, 5, -1, 2, { {5, 25}, {15, 27} }, 2, { 5, 15 } },
    { 7, 16, -1, 5, { {0, 8}, {1, 31}, {5, 25}, {16, 9}, {17, 2} }, 5, { 3, 5, 16, 0, 17 } },
    { 8, 16, -1, 4, { {0, 8}, {1, 31}, {5, 25}, {16, 9} }, 4, { 3, 5, 16, 0 } },
    { 9, 16, -1, 4, { {0, 8}, {1, 31}, {5, 25}, {16, 9} }, 3, { 5, 16, 0 } },
    { 10, 0, -1, 5, { {0, 8}, {4, 10}, {5, 25}, {15, 27}, {16, 9} }, 5, { 5, 15, 4, 16, 0 } },
    { 11, 16, -1, 4, { {0, 8}, {1, 31}, {5, 25}, {16, 9} }, 5, { 3, 5, 16, 0, 17 } },
    { 12, 16, -1, 3, { {1, 31}, {15, 8}, {16, 9} }, 2, { 16, 15 } },
    { 13, 16, -1, 5, { {0, 8}, {1, 31}, {5, 25}, {16, 9}, {17, 2} }, 5, { 5, 16, 0, 3, 17 } },
    { 14, 16, -1, 4, { {0, 8}, {1, 31}, {5, 25}, {16, 9} }, 5, { 3, 5, 16, 0, 17 } },
    { 15, 0, -1, 4, { {0, 8}, {4, 10}, {5, 25}, {15, 27} }, 4, { 5, 15, 0, 4 } },
    { 18, 16, -1, 3, { {1, 31}, {15, 8}, {16, 9} }, 2, { 16, 15 } },
    { 19, 5, -1, 2, { {5, 25}, {15, 27} }, 2, { 5, 15 } },
    { 20, 16, -1, 6, { {0, 8}, {1, 31}, {4, 10}, {5, 25}, {15, 27}, {16, 9} }, 5, { 5, 15, 4, 16, 0 } },
    { 21, 0, -1, 2, { {0, 8}, {5, 25} }, 2, { 5, 0 } },
    { 22, 16, -1, 3, { {1, 31}, {15, 8}, {16, 9} }, 2, { 16, 15 } },
};

const uint8_t fkst_vg_orient[8][4] = {
    { 3, 2, 1, 0 }, { 0, 3, 2, 1 }, { 1, 0, 3, 2 }, { 2, 1, 0, 3 }, /* the four turns */
    { 0, 1, 2, 3 }, { 1, 2, 3, 0 }, { 2, 3, 0, 1 }, { 3, 0, 1, 2 }, /* mirrored */
};

static const int k_geo[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } }; /* NW NE SE SW as (dc, dr) */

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

static uint32_t rd32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static float rdf(const uint8_t* p)
{
    uint32_t u = rd32(p);
    float f;

    memcpy(&f, &u, 4);
    return f;
}

FkstVg* fkst_vg_new(const FkstDisc* disc)
{
    FkstVg* vg = (FkstVg*)calloc(1, sizeof(FkstVg));

    if (vg != NULL && disc != NULL) {
        vg->d = *disc;
    }
    return vg;
}

void fkst_vg_free(FkstVg* vg)
{
    int i;

    if (vg == NULL) {
        return;
    }
    for (i = 0; i <= FKST_VANILLA_LAST; i++) {
        free(vg->t[i].rgba);
        free(vg->t[i].xp);
    }
    for (i = 0; i < vg->npc; i++) {
        free(vg->pc[i].b);
        fkst_arc_close(&vg->pc[i].a);
    }
    free(vg);
}

int fkst_vg_rule_square(int stage, int id)
{
    size_t ri;
    int k;

    for (ri = 0; ri < sizeof(k_rules) / sizeof(k_rules[0]); ri++) {
        if (k_rules[ri].stage == stage) {
            for (k = 0; k < k_rules[ri].n_plain; k++) {
                if (k_rules[ri].plain[k][0] == id) {
                    return k_rules[ri].plain[k][1];
                }
            }
        }
    }
    return -1;
}

int fkst_vg_tiles_usable(int stage)
{
    return stage >= 0 && stage <= FKST_VANILLA_LAST && stage != 16 && stage != 17;
}

/* ---- the disc ---------------------------------------------------------------------------------------------------------------- */

static int vg_terrain(FkstVg* vg, int stage, float h[FKST_VERTS][FKST_VERTS], uint8_t ids[FKST_CELLS][FKST_CELLS])
{
    char name[40];
    size_t n = 0;
    uint8_t* b;
    int r, c;

    if (vg->d.file == NULL) {
        return 0;
    }
    snprintf(name, sizeof(name), "map%03d_map_%03d.dat", stage, stage);
    b = vg->d.file(vg->d.u, name, -1, &n);
    if (b == NULL || n < FKST_TERRAIN_SIZE) {
        free(b);
        return 0;
    }
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            h[r][c] = rdf(b + r * 0x16C + c * 4);
        }
    }
    for (r = 0; r < FKST_CELLS; r++) {
        memcpy(ids[r], b + 0x8164 + r * 90, 90);
    }
    free(b);
    return 1;
}

/* whether a scenery piece of a game stage holds anything (the offset table in main.dol) */
static int vg_piece_exists(FkstVg* vg, int stage, int piece)
{
    uint8_t p[4], q[8];
    uint32_t tab;

    if (vg->d.dol == NULL || stage < 0 || stage > 29 || piece < 0 || piece > 19) {
        return 0;
    }
    if (!vg->d.dol(vg->d.u, LOCAL_TABLES + 4u * (uint32_t)stage, p, 4)) {
        return 0;
    }
    tab = rd32(p);
    if (!vg->d.dol(vg->d.u, tab + 4u * (uint32_t)piece, q, 8)) {
        return 0;
    }
    return rd32(q + 4) > rd32(q);
}

VgPiece* vg_piece(FkstVg* vg, int stage, int piece)
{
    char src[24];
    int i;
    VgPiece* p;

    snprintf(src, sizeof(src), "local:%d:%d", stage, piece);
    for (i = 0; i < vg->npc; i++) {
        if (strcmp(vg->pc[i].src, src) == 0) {
            return vg->pc[i].ok ? &vg->pc[i] : NULL;
        }
    }
    if (vg->npc == (int)(sizeof(vg->pc) / sizeof(vg->pc[0]))) {
        free(vg->pc[0].b);
        fkst_arc_close(&vg->pc[0].a);
        memmove(&vg->pc[0], &vg->pc[1], sizeof(vg->pc[0]) * (size_t)(vg->npc - 1));
        vg->npc--;
    }
    p = &vg->pc[vg->npc++];
    memset(p, 0, sizeof(*p));
    snprintf(p->src, sizeof(p->src), "%s", src);
    p->b = vg->d.piece != NULL ? vg->d.piece(vg->d.u, src, &p->n) : NULL;
    if (p->b != NULL && fkst_arc_open(&p->a, p->b, p->n)) {
        p->nimg = fkst_arc_images(&p->a, p->img, 16);
        p->nmesh = fkst_arc_meshes(&p->a, p->mesh, 16);
        p->ok = p->nimg >= 0 && p->nmesh > 0;
    }
    return p->ok ? p : NULL;
}

int vg_image_index(const VgPiece* p, uint32_t desc)
{
    int i;

    for (i = 0; i < p->nimg; i++) {
        if (p->img[i].desc == desc) {
            return i;
        }
    }
    return -1;
}

int vg_source_stage(FkstVg* vg, int tiles, int piece, const int* fallback, int n_fallback)
{
    int i;

    if (tiles >= 0 && vg_piece_exists(vg, tiles, piece)) {
        return tiles;
    }
    for (i = 0; i < n_fallback; i++) {
        if (vg_piece_exists(vg, fallback[i], piece)) {
            return fallback[i];
        }
    }
    return -1;
}

uint32_t vg_clone_material(FkstHsdW* w, const VgPiece* p, int mesh)
{
    const FkstArc* a = &p->a;
    uint32_t mo = p->mesh[mesh].mobj, t, mat, pe, chain[8], next = FKST_NONE;
    int n = 0, i;
    uint8_t peb[12];

    if (mo == FKST_NONE) {
        return FKST_NONE;
    }
    for (t = fa_ptr(a, mo + 8); t != FKST_NONE && n < 8; t = fa_ptr(a, t + 4)) {
        chain[n++] = t;
    }
    for (i = n - 1; i >= 0; i--) {
        FkstTobjDesc d;
        uint32_t img = fa_ptr(a, chain[i] + 0x4C), lod = fa_ptr(a, chain[i] + 0x54), id;
        int k, ix = img != FKST_NONE ? vg_image_index(p, img) : -1;
        uint8_t lodb[16];

        t = chain[i];
        fkst_tobj_default(&d);
        d.texmap = (int)fa_u32(a, t + 8);
        d.src = (int)fa_u32(a, t + 0xC);
        for (k = 0; k < 3; k++) {
            d.rot[k] = fa_f32(a, t + 0x10 + 4 * k);
            d.scale[k] = fa_f32(a, t + 0x1C + 4 * k);
            d.trans[k] = fa_f32(a, t + 0x28 + 4 * k);
        }
        d.wrap_s = fa_u32(a, t + 0x34);
        d.wrap_t = fa_u32(a, t + 0x38);
        d.rep_s = fa_u8(a, t + 0x3C);
        d.rep_t = fa_u8(a, t + 0x3D);
        d.flags = fa_u32(a, t + 0x40);
        d.blending = fa_f32(a, t + 0x44);
        d.mag = fa_u32(a, t + 0x48);
        if (lod != FKST_NONE && lod + 16 <= a->dsize) {
            memcpy(lodb, a->d + lod, 16);
            d.lod = lodb;
        }
        if (ix < 0) {
            continue;
        }
        id = hw_image(w, p->img[ix].w, p->img[ix].h, p->img[ix].fmt, p->img[ix].mipmap, p->img[ix].max_lod, NULL, p->src, ix);
        next = hw_tobj(w, &d, id, next);
    }
    mat = fa_ptr(a, mo + 0xC);
    pe = fa_ptr(a, mo + 0x14);
    if (pe != FKST_NONE && pe + 12 <= a->dsize) {
        memcpy(peb, a->d + pe, 12);
    }
    return hw_mobj(w, fa_u32(a, mo + 4), next, mat != FKST_NONE ? fa_u32(a, mat) : 0x808080FFu, mat != FKST_NONE ? fa_u32(a, mat + 4) : 0xB3B3B3FFu,
                   mat != FKST_NONE ? fa_u32(a, mat + 8) : 0xFFFFFFFFu, mat != FKST_NONE ? fa_f32(a, mat + 0xC) : 1.0f,
                   mat != FKST_NONE ? fa_f32(a, mat + 0x10) : 50.0f, pe != FKST_NONE ? peb : NULL);
}

/* CMPR (GameCube DXT1: 8 x 8 tiles of four 4 x 4 blocks, big-endian colours) to RGBA */
static void cmpr_decode(const uint8_t* src, int w, int h, uint8_t* rgba)
{
    int bx, by, sb, r, c;

    for (by = 0; by < h; by += 8) {
        for (bx = 0; bx < w; bx += 8) {
            for (sb = 0; sb < 4; sb++) {
                int sx = bx + (sb & 1) * 4, sy = by + (sb >> 1) * 4, pal[4][4], k;
                uint16_t c0 = (uint16_t)(src[0] << 8 | src[1]), c1 = (uint16_t)(src[2] << 8 | src[3]);
                uint16_t cc[2] = { c0, c1 };

                for (k = 0; k < 2; k++) {
                    pal[k][0] = ((cc[k] >> 11) & 31) * 255 / 31;
                    pal[k][1] = ((cc[k] >> 5) & 63) * 255 / 63;
                    pal[k][2] = (cc[k] & 31) * 255 / 31;
                    pal[k][3] = 255;
                }
                for (k = 0; k < 3; k++) {
                    if (c0 > c1) {
                        pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
                        pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
                    } else {
                        pal[2][k] = (pal[0][k] + pal[1][k]) / 2;
                        pal[3][k] = 0;
                    }
                }
                pal[2][3] = 255;
                pal[3][3] = c0 > c1 ? 255 : 0;
                for (r = 0; r < 4; r++) {
                    for (c = 0; c < 4; c++) {
                        int ix = (src[4 + r] >> (6 - 2 * c)) & 3, x = sx + c, y = sy + r;

                        if (x < w && y < h) {
                            rgba[((size_t)y * (size_t)w + (size_t)x) * 4 + 0] = (uint8_t)pal[ix][0];
                            rgba[((size_t)y * (size_t)w + (size_t)x) * 4 + 1] = (uint8_t)pal[ix][1];
                            rgba[((size_t)y * (size_t)w + (size_t)x) * 4 + 2] = (uint8_t)pal[ix][2];
                            rgba[((size_t)y * (size_t)w + (size_t)x) * 4 + 3] = (uint8_t)pal[ix][3];
                        }
                    }
                }
                src += 8;
            }
        }
    }
}

/* ---- the tile set ------------------------------------------------------------------------------------------------------------ */

typedef struct CellRec {
    uint8_t ok, sq, ori;
    float uv[4][2]; /* per geometric corner */
} CellRec;

typedef struct CellCtx {
    const FkstArc* a;
    int cols, rows;
    CellRec (*cell)[FKST_CELLS];
    VgTiles* t;
} CellCtx;

static int orient_code(const int o[4])
{
    int k;

    for (k = 0; k < 8; k++) {
        if (fkst_vg_orient[k][0] == o[0] && fkst_vg_orient[k][1] == o[1] && fkst_vg_orient[k][2] == o[2] && fkst_vg_orient[k][3] == o[3]) {
            return k;
        }
    }
    return -1;
}

/* a polygon of the stage's ground that is not one quad of the grid (the modellers' hand work: cut cells, the coasts' polygons), kept
 * with the cell its middle lies in */
static void keep_poly(CellCtx* cx, int n, float p[4][3], float uv[4][2])
{
    VgTiles* t = cx->t;
    float mx = 0, mz = 0;
    int k;
    VgPoly* q;

    for (k = 0; k < n; k++) {
        mx += p[k][0] / (float)n;
        mz += p[k][2] / (float)n;
    }
    if (t->nxp == t->cxp) {
        t->cxp = t->cxp ? t->cxp * 2 : 1024;
        t->xp = (VgPoly*)realloc(t->xp, sizeof(VgPoly) * (size_t)t->cxp);
        if (t->xp == NULL) {
            abort();
        }
    }
    q = &t->xp[t->nxp++];
    q->r = (int16_t)floorf((mz + 720.0f) / 16.0f);
    q->c = (int16_t)floorf((mx + 720.0f) / 16.0f);
    q->n = (uint8_t)n;
    memcpy(q->p, p, sizeof(float) * 3 * (size_t)n);
    memcpy(q->uv, uv, sizeof(float) * 2 * (size_t)n);
}

static void cell_poly(void* u, int n, const int (*idx)[24], const FkstAttr* attrs, int na)
{
    CellCtx* cx = (CellCtx*)u;
    const FkstAttr* pa = NULL;
    const FkstAttr* ta = NULL;
    float p[4][3], uv[4][2], minx = 1e9f, maxx = -1e9f, minz = 1e9f, maxz = -1e9f, us[4], vs[4], mu = 1e9f, mv = 1e9f;
    int k, i, r, c, o[4], sqc, sqr, code, grid = 1;

    if (n != 3 && n != 4) {
        return;
    }
    for (i = 0; i < na; i++) {
        if (attrs[i].attr == 9) {
            pa = &attrs[i];
        } else if (attrs[i].attr == 13) {
            ta = &attrs[i];
        }
    }
    if (pa == NULL || ta == NULL) {
        return;
    }
    for (k = 0; k < n; k++) {
        float gx, gz;

        if (fkst_attr_read(cx->a, pa, idx[k][9], p[k]) < 3 || fkst_attr_read(cx->a, ta, idx[k][13], uv[k]) < 2) {
            return;
        }
        gx = (p[k][0] + 720.0f) / 16.0f;
        gz = (p[k][2] + 720.0f) / 16.0f;
        if (fabsf(gx - floorf(gx + 0.5f)) > 0.02f || fabsf(gz - floorf(gz + 0.5f)) > 0.02f) {
            grid = 0;
        }
        minx = fminf(minx, p[k][0]), maxx = fmaxf(maxx, p[k][0]), minz = fminf(minz, p[k][2]), maxz = fmaxf(maxz, p[k][2]);
        us[k] = uv[k][0] * (float)cx->cols;
        vs[k] = uv[k][1] * (float)cx->rows;
        mu = fminf(mu, us[k]);
        mv = fminf(mv, vs[k]);
    }
    if (n != 4 || !grid || fabsf(maxx - minx - 16.0f) > 0.05f || fabsf(maxz - minz - 16.0f) > 0.05f) {
        keep_poly(cx, n, p, uv);
        return;
    }
    c = (int)floorf((minx + 720.0f) / 16.0f + 0.5f);
    r = (int)floorf((minz + 720.0f) / 16.0f + 0.5f);
    if (r < 0 || r >= FKST_CELLS || c < 0 || c >= FKST_CELLS) {
        return;
    }
    sqc = (int)floorf(mu + 1e-4f);
    sqr = (int)floorf(mv + 1e-4f);
    for (k = 0; k < 4; k++) {
        o[k] = -1;
        for (i = 0; i < 4; i++) {
            if ((p[i][0] > minx + 8.0f) == (k_geo[k][0] != 0) && (p[i][2] > minz + 8.0f) == (k_geo[k][1] != 0)) {
                int iu = us[i] - (float)sqc > 0.5f, iv = vs[i] - (float)sqr > 0.5f;

                o[k] = iv ? (iu ? 2 : 3) : (iu ? 1 : 0);
                cx->cell[r][c].uv[k][0] = uv[i][0];
                cx->cell[r][c].uv[k][1] = uv[i][1];
            }
        }
    }
    code = orient_code(o);
    if (code < 0 || sqc < 0 || sqr < 0 || sqc >= cx->cols || sqr >= cx->rows || sqc + cx->cols * sqr >= VG_SQ) {
        keep_poly(cx, n, p, uv);
        return;
    }
    cx->cell[r][c].ok = 1;
    cx->cell[r][c].sq = (uint8_t)(sqc + cx->cols * sqr);
    cx->cell[r][c].ori = (uint8_t)code;
}
/* the tie rules: majority; a tie goes to the material first in the set's priority (two materials one of which the priority does not
 * name: the lower id), then the lowest id */
static int vote(const VgRule* ru, const int m[4])
{
    int cnt[4] = { 0, 0, 0, 0 }, mats[4], nm = 0, i, j, top = 0, cand[4], nc = 0;

    for (i = 0; i < 4; i++) {
        if (m[i] == VG_NONE) {
            continue;
        }
        for (j = 0; j < nm && mats[j] != m[i]; j++) {
        }
        if (j == nm) {
            mats[nm++] = m[i];
        }
        cnt[j]++;
    }
    if (nm == 0) {
        return VG_NONE;
    }
    for (j = 0; j < nm; j++) {
        top = cnt[j] > top ? cnt[j] : top;
    }
    for (j = 0; j < nm; j++) {
        if (cnt[j] == top) {
            cand[nc++] = mats[j];
        }
    }
    for (i = 0; i < nc; i++) { /* ascending ids */
        for (j = i + 1; j < nc; j++) {
            if (cand[j] < cand[i]) {
                int t = cand[i];

                cand[i] = cand[j];
                cand[j] = t;
            }
        }
    }
    if (nc == 1) {
        return cand[0];
    }
    {
        int rank[4], best = 0;

        for (i = 0; i < nc; i++) {
            rank[i] = 99;
            for (j = 0; j < ru->n_order; j++) {
                if (ru->order[j] == cand[i]) {
                    rank[i] = j;
                }
            }
        }
        if (nc == 2 && (rank[0] == 99 || rank[1] == 99)) {
            return cand[0];
        }
        for (i = 1; i < nc; i++) {
            if (rank[i] < rank[best]) {
                best = i;
            }
        }
        return cand[best];
    }
}

static int src_cell_mat(const VgRule* ru, int id)
{
    return id == FKST_WATER ? (ru->water < 0 ? VG_NONE : ru->water) : id == FKST_FOREST ? ru->forest : id;
}

static void pat_add(VgTiles* t, const uint8_t m[4], int sq, int ori)
{
    int i, k;
    VgPat* p = NULL;

    for (i = 0; i < t->npat; i++) {
        if (memcmp(t->pat[i].m, m, 4) == 0) {
            p = &t->pat[i];
        }
    }
    if (p == NULL) {
        if (t->npat == 256) {
            return;
        }
        p = &t->pat[t->npat++];
        memset(p, 0, sizeof(*p));
        memcpy(p->m, m, 4);
    }
    for (k = 0; k < p->n; k++) {
        if (p->sq[k] == sq && p->ori[k] == ori) {
            p->cnt[k]++;
            return;
        }
    }
    if (p->n < 12) {
        p->sq[p->n] = (uint8_t)sq;
        p->ori[p->n] = (uint8_t)ori;
        p->cnt[p->n] = 1;
        p->n++;
    }
}

VgTiles* vg_tiles(FkstVg* vg, int stage)
{
    VgTiles* t;
    VgPiece* p;
    uint32_t tobj, img;
    CellRec (*cell)[FKST_CELLS];
    CellCtx cx;
    float(*h)[FKST_VERTS];
    uint8_t(*ids)[FKST_CELLS];
    uint8_t(*vm)[FKST_VERTS];
    int i, r, c, k;
    size_t ri;
    static int fc[VG_SQ];
    uint16_t(*ctab)[4][256];
    struct UvC {
        float u, v;
        int n;
    } (*uvc)[4][6];

    if (!fkst_vg_tiles_usable(stage) || vg == NULL) {
        return NULL;
    }
    t = &vg->t[stage];
    if (t->state != 0) {
        return t->state > 0 ? t : NULL;
    }
    memset(t, 0, sizeof(*t));
    t->stage = stage;
    t->state = -1;
    for (ri = 0; ri < sizeof(k_rules) / sizeof(k_rules[0]); ri++) {
        if (k_rules[ri].stage == stage) {
            t->rule = &k_rules[ri];
        }
    }
    p = vg_piece(vg, stage, 5);
    if (t->rule == NULL || p == NULL) {
        snprintf(t->why, sizeof(t->why), "stage %d's ground (local:%d:5) cannot be read from the disc", stage, stage);
        return NULL;
    }
    tobj = p->mesh[0].mobj != FKST_NONE ? fa_ptr(&p->a, p->mesh[0].mobj + 8) : FKST_NONE;
    img = tobj != FKST_NONE ? fa_ptr(&p->a, tobj + 0x4C) : FKST_NONE;
    i = img != FKST_NONE ? vg_image_index(p, img) : -1;
    if (i < 0 || p->img[i].w < 128 || p->img[i].h < 128) {
        snprintf(t->why, sizeof(t->why), "stage %d's ground has no tile atlas", stage);
        return NULL;
    }
    t->aw = p->img[i].w, t->ah = p->img[i].h, t->afmt = p->img[i].fmt;
    t->cols = t->aw / 128, t->rows = t->ah / 128;
    t->rendermode = fa_u32(&p->a, p->mesh[0].mobj + 4);
    cell = (CellRec(*)[FKST_CELLS])calloc(FKST_CELLS * FKST_CELLS, sizeof(CellRec));
    h = (float(*)[FKST_VERTS])calloc(FKST_VERTS * FKST_VERTS, sizeof(float));
    ids = (uint8_t(*)[FKST_CELLS])calloc(FKST_CELLS * FKST_CELLS, 1);
    vm = (uint8_t(*)[FKST_VERTS])calloc(FKST_VERTS * FKST_VERTS, 1);
    ctab = (uint16_t(*)[4][256])calloc(VG_SQ, sizeof(*ctab));
    uvc = (struct UvC(*)[4][6])calloc(VG_SQ, sizeof(*uvc));
    if (!vg_terrain(vg, stage, h, ids)) {
        snprintf(t->why, sizeof(t->why), "stage %d's terrain cannot be read from the disc", stage);
        goto done;
    }
    cx.a = &p->a;
    cx.cols = t->cols;
    cx.rows = t->rows;
    cx.cell = cell;
    cx.t = t;
    fkst_arc_polys(&p->a, p->mesh[0].dobj, cell_poly, &cx);
    for (i = 0; i < 256; i++) {
        t->plain[i] = -1;
    }
    for (i = 0; i < t->rule->n_plain; i++) {
        t->plain[t->rule->plain[i][0]] = t->rule->plain[i][1];
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            t->present[ids[r][c]] = 1;
        }
    }
    /* the vertex materials of the stage's own terrain */
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            int m[4], q = 0, dr, dc;

            for (dr = -1; dr <= 0; dr++) {
                for (dc = -1; dc <= 0; dc++) {
                    int rr = r + dr, cc = c + dc;

                    m[q++] = rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS ? src_cell_mat(t->rule, ids[rr][cc]) : VG_NONE;
                }
            }
            vm[r][c] = (uint8_t)vote(t->rule, m);
        }
    }
    memset(fc, 0, sizeof(fc));
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            const CellRec* e = &cell[r][c];
            uint8_t m[4];

            if (!e->ok) {
                continue;
            }
            for (k = 0; k < 4; k++) {
                int ic = fkst_vg_orient[e->ori][k], j;

                for (j = 0; j < 6 && uvc[e->sq][ic][j].n; j++) {
                    if (fabsf(uvc[e->sq][ic][j].u - e->uv[k][0]) < 1e-5f && fabsf(uvc[e->sq][ic][j].v - e->uv[k][1]) < 1e-5f) {
                        break;
                    }
                }
                if (j < 6) {
                    uvc[e->sq][ic][j].u = e->uv[k][0];
                    uvc[e->sq][ic][j].v = e->uv[k][1];
                    uvc[e->sq][ic][j].n++;
                }
            }
            if (ids[r][c] == FKST_FOREST) {
                fc[e->sq]++;
                continue;
            }
            if (ids[r][c] == FKST_WATER) {
                continue;
            }
            for (k = 0; k < 4; k++) {
                m[k] = vm[r + k_geo[k][1]][c + k_geo[k][0]];
                if (m[k] != VG_NONE && ctab[e->sq][fkst_vg_orient[e->ori][k]][m[k]] < 65535) {
                    ctab[e->sq][fkst_vg_orient[e->ori][k]][m[k]]++;
                }
            }
            pat_add(t, m, e->sq, e->ori);
        }
    }
    for (i = 0; i < t->npat; i++) {
        VgPat* pp = &t->pat[i];

        pp->best = 0;
        for (k = 1; k < pp->n; k++) {
            if (pp->cnt[k] > pp->cnt[pp->best]) {
                pp->best = k;
            }
        }
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            t->rok[r][c] = cell[r][c].ok;
            t->rsq[r][c] = cell[r][c].sq;
            t->rori[r][c] = cell[r][c].ori;
        }
    }
    memcpy(t->rvm, vm, sizeof(t->rvm));
    t->forest_sq = t->plain[FKST_FOREST];
    for (i = 0, k = 0; i < VG_SQ; i++) {
        if (fc[i] > k) {
            k = fc[i];
            t->forest_sq = i;
        }
    }
    for (i = 0; i < VG_SQ; i++) {
        int ic, any = 0;

        for (ic = 0; ic < 4; ic++) {
            int best = -1, bn = 0, m, j;

            for (m = 0; m < 256; m++) {
                if (ctab[i][ic][m] > bn) {
                    bn = ctab[i][ic][m];
                    best = m;
                }
            }
            t->corner[i][ic] = best < 0 ? VG_NONE : (uint8_t)best;
            any |= best >= 0;
            bn = 0;
            for (j = 0; j < 6; j++) {
                if (uvc[i][ic][j].n > bn) {
                    bn = uvc[i][ic][j].n;
                    t->uv[i][ic][0] = uvc[i][ic][j].u;
                    t->uv[i][ic][1] = uvc[i][ic][j].v;
                    t->uvok[i][ic] = 1;
                }
            }
        }
        t->cornok[i] = (uint8_t)any;
    }
    /* the atlas's pixels (the picker and the overview's colours; never written) */
    t->rgba = (uint8_t*)malloc((size_t)t->aw * (size_t)t->ah * 4);
    {
        int ai = vg_image_index(p, img);

        if (t->rgba != NULL && t->afmt == 14 && p->img[ai].pixels + p->img[ai].bytes <= p->a.dsize) {
            cmpr_decode(p->a.d + p->img[ai].pixels, t->aw, t->ah, t->rgba);
        } else if (t->rgba != NULL) {
            memset(t->rgba, 128, (size_t)t->aw * (size_t)t->ah * 4);
        }
    }
    for (i = 0; i < 256; i++) {
        int sq = t->plain[i];

        if (sq >= 0 && t->rgba != NULL) {
            double s[3] = { 0, 0, 0 };
            int x, y, n = 0, x0 = (sq % t->cols) * 128, y0 = (sq / t->cols) * 128;

            for (y = 8; y < 120; y += 2) {
                for (x = 8; x < 120; x += 2) {
                    const uint8_t* q = t->rgba + ((size_t)(y0 + y) * (size_t)t->aw + (size_t)(x0 + x)) * 4;

                    s[0] += q[0], s[1] += q[1], s[2] += q[2];
                    n++;
                }
            }
            for (k = 0; k < 3; k++) {
                t->mean[i][k] = (float)(s[k] / n);
            }
        }
    }
    t->state = 1;
done:
    free(cell);
    free(h);
    free(ids);
    free(vm);
    free(ctab);
    free(uvc);
    return t->state > 0 ? t : NULL;
}

int fkst_vg_tiles_load(FkstVg* vg, int stage, char* why, size_t why_size)
{
    VgTiles* t;

    if (!fkst_vg_tiles_usable(stage)) {
        say(why, why_size, "stage %d has no tiles: its ground is a modelled corridor (stages 16 and 17) or it is not a game stage with a map", stage);
        return 0;
    }
    if (vg == NULL || vg->d.piece == NULL) {
        say(why, why_size, "the game's tiles are read from the disc: open the disc (fk_stage: --iso)");
        return 0;
    }
    t = vg_tiles(vg, stage);
    if (t == NULL) {
        say(why, why_size, "%s", vg->t[stage].why);
        return 0;
    }
    return 1;
}

int vg_look(VgTiles* t, const FkstStage* s, int id)
{
    int l;

    id &= 0xFF;
    if (t->plain[id] >= 0 || (t->present[id] && id != FKST_WALL && id != FKST_WATER && id != FKST_FOREST)) {
        return id;
    }
    l = s != NULL ? s->look[id] : VG_NONE;
    if (l != VG_NONE && l != id && (t->plain[l] >= 0 || t->present[l]) && l != FKST_WALL && l != FKST_WATER) {
        return l == FKST_FOREST ? t->rule->forest : l;
    }
    if (t->plain[FKST_FIELD] >= 0) {
        return FKST_FIELD;
    }
    return t->rule->order[0];
}

static int cell_mat(VgTiles* t, const FkstStage* s, int id)
{
    if (id == FKST_WATER) {
        return t->rule->water < 0 ? VG_NONE : t->rule->water;
    }
    if (id == FKST_FOREST) {
        return t->rule->forest;
    }
    if (id == FKST_WALL) {
        return VG_NONE; /* a wall shows the ground of its neighbours */
    }
    return vg_look(t, s, id);
}

void vg_vertex_mats(VgTiles* t, const FkstStage* s, uint8_t vm[FKST_VERTS][FKST_VERTS])
{
    int r, c, pass;
    static uint8_t nv[FKST_VERTS][FKST_VERTS];

    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            int m[4], q = 0, dr, dc;

            for (dr = -1; dr <= 0; dr++) {
                for (dc = -1; dc <= 0; dc++) {
                    int rr = r + dr, cc = c + dc;

                    m[q++] = rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS ? cell_mat(t, s, s->ids[rr][cc]) : VG_NONE;
                }
            }
            vm[r][c] = (uint8_t)vote(t->rule, m);
        }
    }
    /* points inside walls take the ground of the points round them */
    for (pass = 0; pass < 45; pass++) {
        int changed = 0;

        memcpy(nv, vm, sizeof(nv));
        for (r = 0; r < FKST_VERTS; r++) {
            for (c = 0; c < FKST_VERTS; c++) {
                int m[4], q = 0, wall = 0, dr, dc;

                if (vm[r][c] != VG_NONE) {
                    continue;
                }
                for (dr = -1; dr <= 0; dr++) {
                    for (dc = -1; dc <= 0; dc++) {
                        int rr = r + dr, cc = c + dc;

                        wall |= rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS && s->ids[rr][cc] == FKST_WALL;
                    }
                }
                if (!wall) {
                    continue;
                }
                m[q++] = r > 0 ? vm[r - 1][c] : VG_NONE;
                m[q++] = c > 0 ? vm[r][c - 1] : VG_NONE;
                m[q++] = c < FKST_CELLS ? vm[r][c + 1] : VG_NONE;
                m[q++] = r < FKST_CELLS ? vm[r + 1][c] : VG_NONE;
                nv[r][c] = (uint8_t)vote(t->rule, m);
                changed |= nv[r][c] != VG_NONE;
            }
        }
        memcpy(vm, nv, sizeof(nv));
        if (!changed) {
            break;
        }
    }
}

/* the square and turn for four corner materials; *fallback when no square of the set fits */
static void pick(VgTiles* t, const uint8_t m[4], int own, int* sq, int* ori, int* fallback)
{
    int i, k, same = 1;

    *fallback = 0;
    for (i = 0; i < t->npat; i++) {
        if (memcmp(t->pat[i].m, m, 4) == 0) {
            *sq = t->pat[i].sq[t->pat[i].best];
            *ori = t->pat[i].ori[t->pat[i].best];
            return;
        }
    }
    for (k = 1; k < 4; k++) {
        same &= m[k] == m[0];
    }
    if (same && m[0] != VG_NONE && t->plain[m[0]] >= 0) {
        *sq = t->plain[m[0]];
        *ori = 0;
        return;
    }
    for (i = 0; i < VG_SQ; i++) {
        int o, uni = 1;

        if (!t->cornok[i]) {
            continue;
        }
        for (k = 1; k < 4; k++) {
            uni &= t->corner[i][k] == t->corner[i][0];
        }
        if (uni) {
            continue;
        }
        for (o = 0; o < 4; o++) {
            for (k = 0; k < 4 && t->corner[i][fkst_vg_orient[o][k]] == m[k]; k++) {
            }
            if (k == 4) {
                *sq = i;
                *ori = o;
                return;
            }
        }
    }
    *fallback = 1;
    {
        int best = -1, bn = 0, j;

        for (k = 0; k < 4; k++) {
            int n = 0;

            if (m[k] == VG_NONE) {
                continue;
            }
            for (j = 0; j < 4; j++) {
                n += m[j] == m[k];
            }
            if (n > bn || (n == bn && m[k] == own)) {
                bn = n;
                best = m[k];
            }
        }
        if (best >= 0 && t->plain[best] >= 0) {
            *sq = t->plain[best];
        } else if (own >= 0 && own < 256 && t->plain[own] >= 0) {
            *sq = t->plain[own];
        } else {
            *sq = t->plain[t->rule->order[0]] >= 0 ? t->plain[t->rule->order[0]] : t->rule->plain[0][1];
        }
        *ori = 0;
    }
}

/* a cell of a stage started from a game stage whose own id, the ids round it and its corners' heights are the game stage's */
static int unchanged(const FkstStage* s, int r, int c)
{
    int dr, dc;

    for (dr = -1; dr <= 1; dr++) {
        for (dc = -1; dc <= 1; dc++) {
            int rr = r + dr, cc = c + dc;

            if (rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS && s->ids[rr][cc] != s->rids[rr][cc]) {
                return 0;
            }
        }
    }
    for (dr = 0; dr <= 1; dr++) {
        for (dc = 0; dc <= 1; dc++) {
            if (s->h[r + dr][c + dc] != s->rh[r + dr][c + dc]) {
                return 0;
            }
        }
    }
    return 1;
}
int fkst_vg_tiles(FkstVg* vg, const FkstStage* s, FkstTile out[FKST_CELLS][FKST_CELLS])
{
    VgTiles* t = vg_tiles(vg, s->tiles);
    static uint8_t vm[FKST_VERTS][FKST_VERTS];
    int r, c, k, nf = 0;

    memset(out, 0, sizeof(FkstTile) * FKST_CELLS * FKST_CELLS);
    if (t == NULL) {
        return 0;
    }
    vg_vertex_mats(t, s, vm);
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            FkstTile* e = &out[r][c];
            int id = s->ids[r][c], sq = 0, ori = 0, fb = 0, own;
            uint16_t ov = s->tile_ov[r][c];

            for (k = 0; k < 4; k++) {
                e->mat[k] = vm[r + k_geo[k][1]][c + k_geo[k][0]];
            }
            if (ov != 0 && (ov - 1) / 8 < t->cols * t->rows) {
                e->square = (uint8_t)((ov - 1) / 8);
                e->orient = (uint8_t)((ov - 1) % 8);
                e->flags = FKST_TILE_DRAWN | FKST_TILE_HAND;
                continue;
            }
            if (s->vanilla == t->stage && s->have_retail && unchanged(s, r, c)) {
                /* a stage started from this one, where the cell and everything round it is as on the game's stage: its own ground (its
                 * square and turn, or the modellers' polygons there: cut cells, the coast) */
                if (t->rok[r][c] && id != FKST_WATER) {
                    e->square = t->rsq[r][c];
                    e->orient = t->rori[r][c];
                    e->flags = (uint8_t)(FKST_TILE_DRAWN | FKST_TILE_RETAIL | (id == FKST_FOREST ? FKST_TILE_FOREST : 0));
                } else {
                    e->flags = FKST_TILE_RETAIL;
                }
                continue;
            }
            if (id == FKST_WATER) {
                continue;
            }
            if (id == FKST_FOREST) {
                int fm = t->rule->forest, plain = 1;

                e->square = (uint8_t)(t->forest_sq >= 0 ? t->forest_sq : 0);
                e->flags = FKST_TILE_DRAWN | FKST_TILE_FOREST;
                for (k = 0; k < 4; k++) {
                    plain &= e->mat[k] == fm || e->mat[k] == VG_NONE;
                }
                if (!plain && fm >= 0 && fm < VG_NONE) {
                    /* a forest cell next to another ground than the one forests count as (a road painted against it; the game's forests
                     * are always ringed by field): the transition its corners call for, so that the neighbour's square meets a matching
                     * edge instead of the forest floor's hard one (under the canopy's outline either way) */
                    pick(t, e->mat, fm, &sq, &ori, &fb);
                    if (!fb) {
                        e->square = (uint8_t)sq;
                        e->orient = (uint8_t)ori;
                    }
                }
                continue;
            }
            own = id == FKST_WALL ? VG_NONE : vg_look(t, s, id);
            if (own == VG_NONE) {
                int cnt[4] = { 0 }, j, bn = 0;

                for (k = 0; k < 4; k++) {
                    for (j = 0; j < 4; j++) {
                        cnt[k] += e->mat[j] == e->mat[k] && e->mat[k] != VG_NONE;
                    }
                    if (cnt[k] > bn) {
                        bn = cnt[k];
                        own = e->mat[k];
                    }
                }
            }
            pick(t, e->mat, own, &sq, &ori, &fb);
            e->square = (uint8_t)sq;
            e->orient = (uint8_t)ori;
            e->flags = (uint8_t)(FKST_TILE_DRAWN | (fb ? FKST_TILE_FALLBACK : 0));
            nf += fb;
        }
    }
    return nf;
}

int fkst_vg_atlas(FkstVg* vg, int stage, uint8_t** rgba, int* w, int* h, int* cols, int* rows)
{
    VgTiles* t = vg_tiles(vg, stage);

    if (t == NULL || t->rgba == NULL) {
        return 0;
    }
    *rgba = (uint8_t*)malloc((size_t)t->aw * (size_t)t->ah * 4);
    if (*rgba == NULL) {
        return 0;
    }
    memcpy(*rgba, t->rgba, (size_t)t->aw * (size_t)t->ah * 4);
    *w = t->aw, *h = t->ah, *cols = t->cols, *rows = t->rows;
    return 1;
}

const char* fkst_vg_mat_name(int mat)
{
    static char buf[4][16];
    static int k;

    switch (mat) {
    case FKST_ROAD: return "road";
    case FKST_FOREST: return "forest";
    case FKST_WATER: return "water";
    case 3: return "river bank";
    case FKST_WASTE: return "wasteland";
    case FKST_MOUNTAIN: return "mountain";
    case 15: return "barren earth";
    case FKST_FIELD: return "field";
    case FKST_RIVER: return "river";
    case VG_NONE: return "nothing";
    default:
        k = (k + 1) & 3;
        snprintf(buf[k], sizeof(buf[k]), "id %d", mat);
        return buf[k];
    }
}

/* ---- the ground -------------------------------------------------------------------------------------------------------------- */

static void corner_uv(const VgTiles* t, int sq, int ic, float uv[2])
{
    static const float U0 = 1.0f / 96, U1 = 379.0f / 384, V0 = 1.0f / 64, V1 = 191.0f / 192;
    int c = sq % t->cols, r = sq / t->cols;

    if (sq < VG_SQ && t->uvok[sq][ic]) {
        uv[0] = t->uv[sq][ic][0];
        uv[1] = t->uv[sq][ic][1];
        return;
    }
    uv[0] = ((float)c + ((ic == 0 || ic == 3) ? U0 : U1)) / (float)t->cols;
    uv[1] = ((float)r + ((ic == 0 || ic == 1) ? V0 : V1)) / (float)t->rows;
}

static int vg_ground(FkstVg* vg, const FkstStage* s, FkstBuf* out, char* why, size_t why_size)
{
    VgTiles* t = vg_tiles(vg, s->tiles);
    static FkstTile tl[FKST_CELLS][FKST_CELLS];
    float* pos;
    float* nrm;
    float* uv;
    uint16_t* quads;
    int nq = 0, nt = 0, nuv, r, c, k, ix[VG_SQ][4], nvert = FKST_VERTS * FKST_VERTS;
    uint16_t* tris = NULL;
    FkstHsdW w;
    uint32_t ap, an, au, po, img0, img1, t0, t1, mo, sd;
    FkstVAttr at[4];
    FkstTobjDesc d;
    uint8_t* ov = NULL;
    char src[24];
    static float shore[FKST_VERTS][FKST_VERTS];
    static uint8_t shore_land[FKST_VERTS][FKST_VERTS], vfill[FKST_VERTS][FKST_VERTS], vtmp[FKST_VERTS][FKST_VERTS];
    int have_shore, napron = 0, npos = FKST_VERTS * FKST_VERTS;

    if (t == NULL) {
        say(why, why_size, "%s", s->tiles >= 0 && s->tiles <= FKST_VANILLA_LAST ? vg->t[s->tiles].why : "no tile set is chosen");
        return 0;
    }
    fkst_vg_tiles(vg, s, tl);
    have_shore = vg_shore(s, shore);
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            int dr, dc;

            shore_land[r][c] = 0;
            for (dr = -1; dr <= 0; dr++) {
                for (dc = -1; dc <= 0; dc++) {
                    int rr = r + dr, cc = c + dc;

                    shore_land[r][c] |= rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS && s->ids[rr][cc] != FKST_WATER;
                }
            }
        }
    }
    for (r = 0; r < FKST_CELLS && have_shore; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            if (s->ids[r][c] == FKST_WATER && fminf(fminf(shore[r][c], shore[r][c + 1]), fminf(shore[r + 1][c], shore[r + 1][c + 1])) < 1.0f) {
                napron++;
            }
        }
    }
    pos = (float*)malloc(sizeof(float) * 3 * (FKST_VERTS * FKST_VERTS + 4 * (size_t)t->nxp + 8 * (size_t)napron));
    nrm = (float*)malloc(sizeof(float) * 3 * (FKST_VERTS * FKST_VERTS + 4 * (size_t)t->nxp + 8 * (size_t)napron));
    uv = (float*)malloc(sizeof(float) * 2 * (FKST_VERTS * FKST_VERTS + VG_SQ * 4 + 8 * (size_t)t->nxp + 24 * (size_t)napron));
    quads = (uint16_t*)malloc(sizeof(uint16_t) * 4 * 4 * (FKST_CELLS * FKST_CELLS + (size_t)t->nxp));
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            float* p = pos + 3 * (r * FKST_VERTS + c);
            float* n = nrm + 3 * (r * FKST_VERTS + c);
            int c0 = c > 0 ? c - 1 : 0, c1 = c < FKST_CELLS ? c + 1 : FKST_CELLS, r0 = r > 0 ? r - 1 : 0, r1 = r < FKST_CELLS ? r + 1 : FKST_CELLS;
            float dx = (s->h[r][c1] - s->h[r][c0]) / 2.0f / (16.0f * (float)(c1 - c0));
            float dz = (s->h[r1][c] - s->h[r0][c]) / 2.0f / (16.0f * (float)(r1 - r0));
            float l = sqrtf(dx * dx + 1.0f + dz * dz);

            p[0] = -720.0f + 16.0f * (float)c;
            p[1] = s->h[r][c] / 2.0f;
            p[2] = -720.0f + 16.0f * (float)r;
            n[0] = -dx / l, n[1] = 1.0f / l, n[2] = -dz / l;
            uv[2 * (r * FKST_VERTS + c)] = (16.0f * (float)c) / 1440.0f;
            uv[2 * (r * FKST_VERTS + c) + 1] = (1440.0f - 16.0f * (float)r) / 1440.0f;
        }
    }
    nuv = FKST_VERTS * FKST_VERTS;
    memset(ix, -1, sizeof(ix));
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            static const int corner_order[4][3] = { { 1, 1, 2 }, { 1, 0, 3 }, { 0, 0, 0 }, { 0, 1, 1 } }; /* SE, SW, NW, NE: (dr, dc, k) */
            const FkstTile* e = &tl[r][c];

            if (!(e->flags & FKST_TILE_DRAWN)) {
                continue;
            }
            for (k = 0; k < 4; k++) {
                int ic = fkst_vg_orient[e->orient][corner_order[k][2]], g = (r + corner_order[k][0]) * FKST_VERTS + c + corner_order[k][1];

                if (ix[e->square][ic] < 0) {
                    ix[e->square][ic] = nuv;
                    corner_uv(t, e->square, ic, uv + 2 * nuv);
                    nuv++;
                }
                quads[16 * nq + 4 * k + 0] = (uint16_t)g;
                quads[16 * nq + 4 * k + 1] = (uint16_t)g;
                quads[16 * nq + 4 * k + 2] = (uint16_t)ix[e->square][ic];
                quads[16 * nq + 4 * k + 3] = (uint16_t)g;
            }
            nq++;
        }
    }
    /* the shore, as the game's sea stages have it (vanilla-ground.md, "The shapes"): the ground goes past the land cells to the smooth
     * shoreline at its own height and on to the line a cell further out, sunk to -0.1 under the sea's upper layer; the sea begins on that
     * line. Each water cell with a corner inside it is drawn as its two triangles (the diagonal north-west to south-east) cut along it */
    if (have_shore) {
        tris = (uint16_t*)malloc(sizeof(uint16_t) * 3 * 4 * (FKST_CELLS * FKST_CELLS + (size_t)t->nxp + 4 * (size_t)napron));
        for (r = 0; r < FKST_VERTS; r++) {
            for (c = 0; c < FKST_VERTS; c++) {
                float g = shore[r][c];

                if (g > 0.0f && !shore_land[r][c]) {
                    g = g > 1.0f ? 1.0f : g;
                    pos[3 * (r * FKST_VERTS + c) + 1] = -0.1f * g; /* the beach at 0 on the shoreline */
                } else if (!shore_land[r][c]) {
                    pos[3 * (r * FKST_VERTS + c) + 1] = 0.0f;
                }
            }
        }
        /* the land's corner materials carried out over the water's grid points, nearest first */
        vg_vertex_mats(t, s, vfill);
        for (k = 0; k < 16; k++) {
            int changed = 0;

            memcpy(vtmp, vfill, sizeof(vtmp));
            for (r = 0; r < FKST_VERTS; r++) {
                for (c = 0; c < FKST_VERTS; c++) {
                    int m[4];

                    if (vfill[r][c] != VG_NONE) {
                        continue;
                    }
                    m[0] = r > 0 ? vfill[r - 1][c] : VG_NONE;
                    m[1] = c > 0 ? vfill[r][c - 1] : VG_NONE;
                    m[2] = c < FKST_CELLS ? vfill[r][c + 1] : VG_NONE;
                    m[3] = r < FKST_CELLS ? vfill[r + 1][c] : VG_NONE;
                    if (m[0] != VG_NONE || m[1] != VG_NONE || m[2] != VG_NONE || m[3] != VG_NONE) {
                        vtmp[r][c] = (uint8_t)vote(t->rule, m);
                        changed = 1;
                    }
                }
            }
            memcpy(vfill, vtmp, sizeof(vtmp));
            if (!changed) {
                break;
            }
        }
        for (r = 0; r < FKST_CELLS; r++) {
            for (c = 0; c < FKST_CELLS; c++) {
                const FkstTile* e = &tl[r][c];
                int sq = 0, ori = 0, fb = 0, j, best = -1, bn = 0, tri;
                uint8_t cm[4];
                float smin = 1e9f;
                static const int geo_dr[4] = { 0, 0, 1, 1 }, geo_dc[4] = { 0, 1, 1, 0 }; /* NW NE SE SW */
                static const int tri_k[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };

                if ((e->flags & (FKST_TILE_DRAWN | FKST_TILE_RETAIL)) || s->ids[r][c] != FKST_WATER) {
                    continue;
                }
                for (k = 0; k < 4; k++) {
                    smin = fminf(smin, shore[r + geo_dr[k]][c + geo_dc[k]]);
                }
                if (smin >= 1.0f) {
                    continue; /* the sea's */
                }
                /* its corners' materials: the ones the rule gives, the corners away from the land the nearest land's (the land's ground
                 * going on into the bays the shoreline bridges) */
                for (k = 0; k < 4; k++) {
                    cm[k] = e->mat[k] != VG_NONE ? e->mat[k] : vfill[r + geo_dr[k]][c + geo_dc[k]];
                }
                for (k = 0; k < 4; k++) {
                    int n = 0;

                    for (j = 0; j < 4; j++) {
                        n += cm[j] == cm[k] && cm[k] != VG_NONE;
                    }
                    if (n > bn) {
                        bn = n;
                        best = cm[k];
                    }
                }
                if (best < 0) {
                    best = t->rule->water >= 0 ? t->rule->water : t->rule->order[0];
                }
                for (k = 0; k < 4; k++) {
                    cm[k] = cm[k] != VG_NONE ? cm[k] : (uint8_t)best;
                }
                pick(t, cm, best, &sq, &ori, &fb);
                for (tri = 0; tri < 2; tri++) {
                    /* the triangle cut to shore <= 1: up to four points, each a corner or a point on a side */
                    float px[4], pz[4], ps[4];
                    int pg[4], np = 0, a;

                    for (a = 0; a < 3; a++) {
                        int ka = tri_k[tri][a], kb = tri_k[tri][(a + 1) % 3];
                        float xa = (float)geo_dc[ka], za = (float)geo_dr[ka], xb = (float)geo_dc[kb], zb = (float)geo_dr[kb];
                        float sa = shore[r + geo_dr[ka]][c + geo_dc[ka]], sb = shore[r + geo_dr[kb]][c + geo_dc[kb]];

                        if (sa <= 1.0f) {
                            px[np] = xa, pz[np] = za, ps[np] = sa, pg[np] = (r + geo_dr[ka]) * FKST_VERTS + c + geo_dc[ka], np++;
                        }
                        if ((sa <= 1.0f) != (sb <= 1.0f)) {
                            float u = (1.0f - sa) / (sb - sa);

                            px[np] = xa + (xb - xa) * u, pz[np] = za + (zb - za) * u, ps[np] = 1.0f, pg[np] = -1, np++;
                        }
                    }
                    if (np < 3) {
                        continue;
                    }
                    for (a = 1; a + 1 < np; a++) {
                        int vv[3] = { 0, a, a + 1 }, b;

                        for (b = 0; b < 3; b++) {
                            int q = vv[b], pidx, uidx;
                            float uvc[4][2], fx = px[q], fz = pz[q];

                            if (pg[q] >= 0) {
                                pidx = pg[q];
                            } else {
                                int gr = r + (fz > 0.5f), gc = c + (fx > 0.5f);

                                pidx = npos;
                                pos[3 * npos] = -720.0f + 16.0f * ((float)c + fx);
                                pos[3 * npos + 1] = -0.1f;
                                pos[3 * npos + 2] = -720.0f + 16.0f * ((float)r + fz);
                                memcpy(nrm + 3 * npos, nrm + 3 * (gr * FKST_VERTS + gc), sizeof(float) * 3);
                                npos++;
                            }
                            /* the square's UV at the point: the four corners' UVs, bilinear */
                            {
                                int ck;

                                for (ck = 0; ck < 4; ck++) {
                                    corner_uv(t, sq, fkst_vg_orient[ori][ck], uvc[ck]);
                                }
                            }
                            uidx = nuv;
                            uv[2 * nuv] = (uvc[0][0] * (1 - fx) + uvc[1][0] * fx) * (1 - fz) + (uvc[3][0] * (1 - fx) + uvc[2][0] * fx) * fz;
                            uv[2 * nuv + 1] = (uvc[0][1] * (1 - fx) + uvc[1][1] * fx) * (1 - fz) + (uvc[3][1] * (1 - fx) + uvc[2][1] * fx) * fz;
                            nuv++;
                            tris[12 * nt + 4 * b + 0] = (uint16_t)pidx;
                            tris[12 * nt + 4 * b + 1] = (uint16_t)pidx;
                            tris[12 * nt + 4 * b + 2] = (uint16_t)uidx;
                            if (pidx < FKST_VERTS * FKST_VERTS) {
                                tris[12 * nt + 4 * b + 3] = (uint16_t)pidx; /* the overview's planar UV of the grid point */
                            } else {
                                uv[2 * nuv] = (pos[3 * pidx] + 720.0f) / 1440.0f;
                                uv[2 * nuv + 1] = (720.0f - pos[3 * pidx + 2]) / 1440.0f;
                                tris[12 * nt + 4 * b + 3] = (uint16_t)nuv;
                                nuv++;
                            }
                        }
                        /* faces up: the ground's order (clockwise seen from above, as SE SW NW) */
                        {
                            const float* A = pos + 3 * tris[12 * nt];
                            const float* B = pos + 3 * tris[12 * nt + 4];
                            const float* C = pos + 3 * tris[12 * nt + 8];
                            float cross = (B[0] - A[0]) * (C[2] - A[2]) - (B[2] - A[2]) * (C[0] - A[0]);

                            if (cross < 0.0f) {
                                uint16_t tmp[4];

                                memcpy(tmp, tris + 12 * nt + 4, sizeof(tmp));
                                memcpy(tris + 12 * nt + 4, tris + 12 * nt + 8, sizeof(tmp));
                                memcpy(tris + 12 * nt + 8, tmp, sizeof(tmp));
                            }
                        }
                        nt++;
                    }
                }
            }
        }
    } else {
        tris = (uint16_t*)malloc(sizeof(uint16_t) * 3 * 4 * (FKST_CELLS * FKST_CELLS + (size_t)t->nxp));
    }
    /* a stage started from the tile set's stage: that stage's own polygons on its unchanged cells (cut cells, the coasts' polygons) */
    {
        int i, j;

        for (i = 0; i < t->nxp; i++) {
            const VgPoly* q = &t->xp[i];
            uint16_t vi[4][4];

            if (q->r < 0 || q->r >= FKST_CELLS || q->c < 0 || q->c >= FKST_CELLS || !(tl[q->r][q->c].flags & FKST_TILE_RETAIL)) {
                continue;
            }
            for (j = 0; j < q->n; j++) {
                int gr = (int)floorf((q->p[j][2] + 720.0f) / 16.0f + 0.5f), gc = (int)floorf((q->p[j][0] + 720.0f) / 16.0f + 0.5f);

                gr = gr < 0 ? 0 : gr > FKST_CELLS ? FKST_CELLS : gr;
                gc = gc < 0 ? 0 : gc > FKST_CELLS ? FKST_CELLS : gc;
                memcpy(pos + 3 * npos, q->p[j], sizeof(float) * 3);
                memcpy(nrm + 3 * npos, nrm + 3 * (gr * FKST_VERTS + gc), sizeof(float) * 3); /* the normal of the nearest grid point */
                uv[2 * nuv] = q->uv[j][0];
                uv[2 * nuv + 1] = q->uv[j][1];
                uv[2 * nuv + 2] = (q->p[j][0] + 720.0f) / 1440.0f; /* the overview's planar UV */
                uv[2 * nuv + 3] = (720.0f - q->p[j][2]) / 1440.0f;
                vi[j][0] = (uint16_t)npos;
                vi[j][1] = (uint16_t)npos;
                vi[j][2] = (uint16_t)nuv;
                vi[j][3] = (uint16_t)(nuv + 1);
                nuv += 2;
                npos++;
            }
            if (q->n == 4) {
                memcpy(quads + 16 * nq, vi, sizeof(uint16_t) * 16);
                nq++;
            } else {
                memcpy(tris + 12 * nt, vi, sizeof(uint16_t) * 12);
                nt++;
            }
        }
        nvert = npos;
    }
    hw_init(&w);
    ap = hw_f32s(&w, pos, 3 * (size_t)nvert);
    an = hw_f32s(&w, nrm, 3 * (size_t)nvert);
    au = hw_f32s(&w, uv, 2 * (size_t)nuv);
    at[0] = (FkstVAttr){ 9, 1, 12, ap };
    at[1] = (FkstVAttr){ 10, 0, 12, an };
    at[2] = (FkstVAttr){ 13, 1, 8, au };
    at[3] = (FkstVAttr){ 14, 1, 8, au };
    po = hw_pobj(&w, at, 4, quads, nq, tris, nt, FKST_NONE);
    snprintf(src, sizeof(src), "local:%d:5", s->tiles);
    img0 = hw_image(&w, t->aw, t->ah, t->afmt, 0, 0.0f, NULL, src, 0);
    if (s->overview_mode == FKST_OVERVIEW_RETAIL) {
        img1 = hw_image(&w, 256, 256, 14, 0, 0.0f, NULL, src, 1);
    } else {
        uint8_t* rgb = (uint8_t*)malloc(256 * 256 * 3);

        ov = (uint8_t*)malloc(256 * 256 / 2);
        fkst_vg_overview(vg, s, rgb);
        fkst_cmpr_image(rgb, 256, 256, ov);
        free(rgb);
        img1 = hw_image(&w, 256, 256, 14, 0, 0.0f, ov, NULL, 0);
    }
    fkst_tobj_default(&d);
    d.texmap = 1, d.src = 5, d.flags = 0x30010, d.blending = 0.5f, d.scale[1] = -1.0f, d.trans[1] = 1.0f;
    t1 = hw_tobj(&w, &d, img1, FKST_NONE);
    fkst_tobj_default(&d);
    d.texmap = 0, d.src = 4, d.flags = 0x30010, d.blending = 1.0f;
    t0 = hw_tobj(&w, &d, img0, t1);
    mo = hw_mobj(&w, t->rendermode ? t->rendermode : 0x2035, t0, 0x808080FFu, 0xB3B3B3FFu, 0xFFFFFFFFu, 1.0f, 50.0f, NULL);
    sd = hw_scene(&w, hw_dobj(&w, mo, po, FKST_NONE), 0x10040080u, NULL, FKST_NONE);

    {
        uint8_t* b;
        size_t n;

        hw_finish(&w, sd, &b, &n);
        out->p = b, out->n = n, out->cap = n;
    }
    hw_free(&w);
    free(ov);
    free(pos);
    free(nrm);
    free(uv);
    free(quads);
    free(tris);
    return 1;
}

/* ---- the overview ------------------------------------------------------------------------------------------------------------ */

static float hashf(int a, int b)
{
    uint32_t h = (uint32_t)a * 73856093u ^ (uint32_t)b * 19349663u;

    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)(h & 0xFFFF) / 65535.0f;
}

void fkst_vg_overview(FkstVg* vg, const FkstStage* s, uint8_t rgb[256 * 256 * 3])
{
    VgTiles* t = vg_tiles(vg, s->tiles);
    static uint8_t vm[FKST_VERTS][FKST_VERTS];
    static float img[256][256][3], tmp[256][256][3];
    float col[256][3], beach[3] = { 196, 182, 140 }, bed[3] = { 84, 75, 67 }, gauss[9];
    int x, y, k, i, b, have_net;
    float sum = 0;
    static float ffield[FKST_VERTS][FKST_VERTS];
    VgRiverNet* net;

    memset(rgb, 128, 256 * 256 * 3);
    if (t == NULL) {
        return;
    }
    vg_vertex_mats(t, s, vm);
    net = (VgRiverNet*)calloc(1, sizeof(VgRiverNet));
    have_net = vg_river_net(s, net) > 0;
    vg_forest_field(s, ffield);
    for (i = 0; i < 256; i++) {
        int m = t->plain[i] >= 0 ? i : FKST_FIELD;

        for (k = 0; k < 3; k++) {
            col[i][k] = t->plain[m] >= 0 ? t->mean[m][k] : 110.0f;
        }
    }
    if (t->rule->water >= 0) {
        memcpy(beach, col[t->rule->water], sizeof(beach));
    } else if (t->plain[FKST_WASTE] >= 0) {
        memcpy(beach, col[FKST_WASTE], sizeof(beach));
    }
    for (y = 0; y < 256; y++) {
        for (x = 0; x < 256; x++) {
            float gz = (float)y * 90.0f / 256.0f, gx = (float)x * 90.0f / 256.0f, fz, fx, v[3], kk;
            int r = (int)gz, c = (int)gx, id;
            const float* cs[4];

            r = r > 89 ? 89 : r;
            c = c > 89 ? 89 : c;
            fz = gz - (float)r, fx = gx - (float)c;
            id = s->ids[r][c];
            cs[0] = vm[r][c] != VG_NONE ? col[vm[r][c]] : beach;
            cs[1] = vm[r][c + 1] != VG_NONE ? col[vm[r][c + 1]] : beach;
            cs[2] = vm[r + 1][c] != VG_NONE ? col[vm[r + 1][c]] : beach;
            cs[3] = vm[r + 1][c + 1] != VG_NONE ? col[vm[r + 1][c + 1]] : beach;
            for (k = 0; k < 3; k++) {
                v[k] = (cs[0][k] * (1 - fx) + cs[1][k] * fx) * (1 - fz) + (cs[2][k] * (1 - fx) + cs[3][k] * fx) * fz;
            }
            if (id == FKST_WATER) {
                memcpy(v, beach, sizeof(v)); /* the retail overviews paint the sea as the beach */
            }
            if (have_net) {
                /* a river's bed grey-brown, under its smooth strip */
                float hw, d = vg_river_dist(net, gx, gz, &hw), wb = (hw + 0.6f - d) / 0.8f;

                wb = wb < 0 ? 0 : wb > 1 ? 1 : wb;
                for (k = 0; k < 3; k++) {
                    v[k] += (bed[k] - v[k]) * wb;
                }
            }
            {
                /* the canopy's shadow, under its smooth outline */
                float ff = (ffield[r][c] * (1 - fx) + ffield[r][c + 1] * fx) * (1 - fz) + (ffield[r + 1][c] * (1 - fx) + ffield[r + 1][c + 1] * fx) * fz;
                float wf = (ff - 0.42f) / 0.25f;

                wf = wf < 0 ? 0 : wf > 1 ? 1 : wf;
                for (k = 0; k < 3; k++) {
                    v[k] *= 1.0f - 0.58f * wf;
                }
            }
            kk = 0.88f + 0.24f * hashf(x / 4, y / 4);
            for (k = 0; k < 3; k++) {
                img[y][x][k] = v[k] * kk;
            }
        }
    }
    for (k = -4; k <= 4; k++) {
        gauss[k + 4] = expf(-(float)(k * k) / (2.0f * 1.6f * 1.6f));
        sum += gauss[k + 4];
    }
    for (k = 0; k < 9; k++) {
        gauss[k] /= sum;
    }
    for (y = 0; y < 256; y++) {
        for (x = 0; x < 256; x++) {
            float a[3] = { 0, 0, 0 };

            for (k = -4; k <= 4; k++) {
                int xx = x + k < 0 ? 0 : x + k > 255 ? 255 : x + k;

                for (i = 0; i < 3; i++) {
                    a[i] += img[y][xx][i] * gauss[k + 4];
                }
            }
            memcpy(tmp[y][x], a, sizeof(a));
        }
    }
    for (y = 0; y < 256; y++) {
        for (x = 0; x < 256; x++) {
            float a[3] = { 0, 0, 0 };

            for (k = -4; k <= 4; k++) {
                int yy = y + k < 0 ? 0 : y + k > 255 ? 255 : y + k;

                for (i = 0; i < 3; i++) {
                    a[i] += tmp[yy][x][i] * gauss[k + 4];
                }
            }
            memcpy(img[y][x], a, sizeof(a));
        }
    }
    vg_river_net_free(net);
    free(net);
    for (b = 0; b < FKST_BASES; b++) {
        const FkstBase* bs = &s->base[b];
        float cx = (bs->x + 1440.0f) / 2880.0f * 256.0f, cy = (bs->z + 1440.0f) / 2880.0f * 256.0f;
        float rr = (float)bs->radius * 10.0f / 2880.0f * 256.0f * 0.8f;

        if (!bs->used || rr <= 0.5f) {
            continue;
        }
        for (y = (int)(cy - rr) - 1; y <= (int)(cy + rr) + 1; y++) {
            for (x = (int)(cx - rr) - 1; x <= (int)(cx + rr) + 1; x++) {
                float d;

                if (x < 0 || y < 0 || x > 255 || y > 255) {
                    continue;
                }
                d = sqrtf(((float)x - cx) * ((float)x - cx) + ((float)y - cy) * ((float)y - cy));
                if (d < rr) {
                    for (k = 0; k < 3; k++) {
                        img[y][x][k] *= 0.15f + 0.85f * (d / rr) * (d / rr); /* the dark footprint under a base */
                    }
                }
            }
        }
    }
    for (y = 0; y < 256; y++) {
        for (x = 0; x < 256; x++) {
            for (k = 0; k < 3; k++) {
                float v = img[y][x][k];

                rgb[(y * 256 + x) * 3 + k] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
            }
        }
    }
}

/* ---- pictures for the tab (in memory only) ----------------------------------------------------------------------------------- */

static void tile_decode(const uint8_t* src, size_t n, int w, int h, int fmt, uint8_t* rgba)
{
    int bw = fmt == 0 ? 8 : fmt == 1 || fmt == 2 ? 8 : 4, bh = fmt == 0 ? 8 : 4, bx, by, x, y;
    size_t p = 0;

    for (by = 0; by < h; by += bh) {
        for (bx = 0; bx < w; bx += bw) {
            for (y = 0; y < bh; y++) {
                for (x = 0; x < bw; x++) {
                    uint8_t c[4] = { 0, 0, 0, 255 };
                    int px = bx + x, py = by + y;

                    if (fmt == 0) { /* I4 */
                        int v = p / 2 < n ? (src[p / 2] >> ((p & 1) ? 0 : 4)) & 15 : 0;

                        c[0] = c[1] = c[2] = (uint8_t)(v * 17);
                        p++;
                    } else if (fmt == 1) { /* I8 */
                        c[0] = c[1] = c[2] = p < n ? src[p] : 0;
                        p++;
                    } else if (fmt == 2) { /* IA4 */
                        int v = p < n ? src[p] : 0;

                        c[0] = c[1] = c[2] = (uint8_t)((v & 15) * 17);
                        c[3] = (uint8_t)((v >> 4) * 17);
                        p++;
                    } else if (fmt == 3) { /* IA8 */
                        c[3] = p < n ? src[p] : 0;
                        c[0] = c[1] = c[2] = p + 1 < n ? src[p + 1] : 0;
                        p += 2;
                    } else if (fmt == 4 || fmt == 5) { /* RGB565, RGB5A3 */
                        int v = p + 1 < n ? (src[p] << 8 | src[p + 1]) : 0;

                        if (fmt == 4) {
                            c[0] = (uint8_t)(((v >> 11) & 31) * 255 / 31), c[1] = (uint8_t)(((v >> 5) & 63) * 255 / 63), c[2] = (uint8_t)((v & 31) * 255 / 31);
                        } else if (v & 0x8000) {
                            c[0] = (uint8_t)(((v >> 10) & 31) * 255 / 31), c[1] = (uint8_t)(((v >> 5) & 31) * 255 / 31), c[2] = (uint8_t)((v & 31) * 255 / 31);
                        } else {
                            c[3] = (uint8_t)(((v >> 12) & 7) * 255 / 7);
                            c[0] = (uint8_t)(((v >> 8) & 15) * 17), c[1] = (uint8_t)(((v >> 4) & 15) * 17), c[2] = (uint8_t)((v & 15) * 17);
                        }
                        p += 2;
                    }
                    if (px < w && py < h) {
                        memcpy(rgba + ((size_t)py * (size_t)w + (size_t)px) * 4, c, 4);
                    }
                }
            }
        }
    }
}

int fkst_vg_piece_image(FkstVg* vg, const char* src, int index, uint8_t** rgba, int* w, int* h)
{
    int stage, piece;
    VgPiece* p;
    const FkstImg* im;

    *rgba = NULL;
    if (vg == NULL || sscanf(src, "local:%d:%d", &stage, &piece) != 2 || (p = vg_piece(vg, stage, piece)) == NULL || index < 0 || index >= p->nimg) {
        return 0;
    }
    im = &p->img[index];
    if (im->pixels == FKST_NONE || im->pixels + fkst_tex_size(im->w, im->h, im->fmt, 0, 1) > p->a.dsize || im->fmt > 14 || (im->fmt > 6 && im->fmt != 14)) {
        return 0;
    }
    *rgba = (uint8_t*)malloc((size_t)im->w * (size_t)im->h * 4);
    if (*rgba == NULL) {
        return 0;
    }
    if (im->fmt == 14) {
        cmpr_decode(p->a.d + im->pixels, im->w, im->h, *rgba);
    } else if (im->fmt == 6) {
        memset(*rgba, 128, (size_t)im->w * (size_t)im->h * 4);
    } else {
        tile_decode(p->a.d + im->pixels, fkst_tex_size(im->w, im->h, im->fmt, 0, 1), im->w, im->h, im->fmt, *rgba);
    }
    *w = im->w;
    *h = im->h;
    return 1;
}

int fkst_vg_square_of(FkstVg* vg, int tiles, int id)
{
    VgTiles* t = vg_tiles(vg, tiles);

    if (t == NULL || id < 0 || id > 255) {
        return -1;
    }
    if (id == FKST_FOREST) {
        return t->forest_sq;
    }
    return t->plain[id];
}

int fkst_vg_look_of(FkstVg* vg, const FkstStage* s, int id)
{
    VgTiles* t = vg_tiles(vg, s->tiles);

    if (t == NULL) {
        return -1;
    }
    if (id == FKST_FOREST || id == FKST_WATER) {
        return id;
    }
    return id == FKST_WALL ? -1 : vg_look(t, s, id);
}
/* ---- the minimap ------------------------------------------------------------------------------------------------------------- */

static void vg_palettes(FkstVg* vg)
{
    static double sum[256][3];
    static int cnt[256];
    int st, r, c, k;

    if (vg->pal_state) {
        return;
    }
    vg->pal_state = 1;
    memset(sum, 0, sizeof(sum));
    memset(cnt, 0, sizeof(cnt));
    for (st = 0; st <= FKST_VANILLA_LAST; st++) {
        size_t n = 0;
        uint8_t* tpl = vg->d.file != NULL ? vg->d.file(vg->d.u, "Texture/MINIMAP.MRG", st, &n) : NULL;
        static float h[FKST_VERTS][FKST_VERTS];
        static uint8_t ids[FKST_CELLS][FKST_CELLS];
        static uint8_t px[96 * 96 * 4];
        double ss[256][3];
        int sc[256];
        uint32_t data;

        if (tpl == NULL || n < 0x40 + 96 * 96 / 2 || !vg_terrain(vg, st, h, ids)) {
            free(tpl);
            continue;
        }
        data = rd32(tpl + 0x1C);
        if (data + 96 * 96 / 2 > n || rd32(tpl + 0x18) != 14) {
            free(tpl);
            continue;
        }
        cmpr_decode(tpl + data, 96, 96, px);
        free(tpl);
        memset(ss, 0, sizeof(ss));
        memset(sc, 0, sizeof(sc));
        for (r = 0; r < FKST_CELLS; r++) {
            for (c = 0; c < FKST_CELLS; c++) {
                int id = ids[r][c];

                for (k = 0; k < 3; k++) {
                    ss[id][k] += px[(r * 96 + c) * 4 + k];
                }
                sc[id]++;
            }
        }
        for (k = 0; k < 256; k++) {
            int i;

            if (sc[k] == 0) {
                continue;
            }
            vg->pal_ok[st][k] = 1;
            for (i = 0; i < 3; i++) {
                vg->pal[st][k][i] = (float)(ss[k][i] / sc[k]);
                sum[k][i] += ss[k][i];
            }
            cnt[k] += sc[k];
        }
    }
    for (k = 0; k < 256; k++) {
        int i;

        if (cnt[k] == 0) {
            continue;
        }
        vg->pal_all_ok[k] = 1;
        for (i = 0; i < 3; i++) {
            vg->pal_all[k][i] = (float)(sum[k][i] / cnt[k]);
        }
    }
}

int fkst_vg_own_minimap(const FkstStage* s)
{
    int r, c;

    if (s->minimap_mode == FKST_MINIMAP_OWN || s->vanilla < 0) {
        return 1;
    }
    if (s->minimap_mode == FKST_MINIMAP_RETAIL || !s->have_retail) {
        return 0;
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            if (s->ids[r][c] != s->rids[r][c]) {
                return 1;
            }
        }
    }
    return 0;
}

void fkst_vg_minimap(FkstVg* vg, const FkstStage* s, uint8_t out[FKST_MINIMAP_SIZE])
{
    static uint8_t img[96 * 96 * 3];

    if (vg == NULL || vg->d.file == NULL) {
        fkst_minimap(s, out);
        return;
    }
    fkst_vg_minimap_rgb(vg, s, img);
    fkst_minimap_from(img, out);
}

void fkst_vg_minimap_rgb(FkstVg* vg, const FkstStage* s, uint8_t img[96 * 96 * 3])
{
    int r, c, k, st = s->vanilla >= 0 ? s->vanilla : s->tiles;

    if (vg == NULL || vg->d.file == NULL) {
        memset(img, 0, 96 * 96 * 3);
        for (r = 0; r < FKST_CELLS; r++) {
            for (c = 0; c < FKST_CELLS; c++) {
                fkst_cell_colour(s, c, r, img + (r * 96 + c) * 3);
            }
        }
        return;
    }
    vg_palettes(vg);
    memset(img, 0, 96 * 96 * 3);
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int id = s->ids[r][c];
            uint8_t* p = img + (r * 96 + c) * 3;

            if (st >= 0 && st <= FKST_VANILLA_LAST && vg->pal_ok[st][id]) {
                for (k = 0; k < 3; k++) {
                    p[k] = (uint8_t)(vg->pal[st][id][k] + 0.5f);
                }
            } else if (vg->pal_all_ok[id]) {
                for (k = 0; k < 3; k++) {
                    p[k] = (uint8_t)(vg->pal_all[id][k] + 0.5f);
                }
            } else {
                int look = id;

                if (st >= 0 && fkst_vg_tiles_usable(st) && vg_tiles(vg, st) != NULL) {
                    look = vg_look(vg_tiles(vg, st), s, id);
                }
                if (look != id && st >= 0 && st <= FKST_VANILLA_LAST && vg->pal_ok[st][look]) {
                    for (k = 0; k < 3; k++) {
                        p[k] = (uint8_t)(vg->pal[st][look][k] + 0.5f);
                    }
                } else {
                    fkst_cell_colour(s, c, r, p);
                }
            }
        }
    }
}

/* ---- the game's buildings ---------------------------------------------------------------------------------------------------- */

static void vg_buildings(FkstVg* vg)
{
    int st, b;

    if (vg->bld_state) {
        return;
    }
    vg->bld_state = 1;
    for (st = 0; st <= FKST_VANILLA_LAST; st++) {
        uint8_t row[0x80];

        for (b = 0; b < 8; b++) {
            vg->btype[st][b] = -1;
        }
        if (vg->d.dol == NULL || !vg->d.dol(vg->d.u, BASE_TABLE + 0x80u * (uint32_t)st, row, sizeof(row))) {
            continue;
        }
        for (b = 0; b < 8; b++) {
            int type = row[b * 16 + 13];

            if (type > 9) {
                continue;
            }
            vg->btype[st][b] = (int8_t)type;
            vg->bmodel[st][b] = (uint8_t)vg_piece_exists(vg, st, 10 + b);
        }
    }
}

int fkst_vg_building(FkstVg* vg, int prefer, int type, char ref[32])
{
    int pass, st, b;

    ref[0] = 0;
    if (vg == NULL || type < 0 || type > 9) {
        return 0;
    }
    vg_buildings(vg);
    for (pass = 0; pass < 2; pass++) {
        for (st = 0; st <= FKST_VANILLA_LAST; st++) {
            if ((pass == 0) != (st == prefer)) {
                continue;
            }
            for (b = 0; b < 8; b++) {
                if (vg->btype[st][b] == type && vg->bmodel[st][b]) {
                    snprintf(ref, 32, "local:%d:%d", st, 10 + b);
                    return 1;
                }
            }
        }
    }
    return 0;
}

int fkst_vg_fill(FkstVg* vg, uint8_t* arc, size_t n)
{
    char why[200];

    if (vg == NULL || vg->d.piece == NULL) {
        return 0;
    }
    return fkst_texref_fill(arc, n, vg->d.piece, vg->d.u, why, sizeof(why));
}

/* ---- a stage started from a game stage --------------------------------------------------------------------------------------- */

static int vg_read_bases(FkstVg* vg, int stage, FkstBase out[FKST_BASES])
{
    uint8_t row[0x80];
    int b;

    memset(out, 0, sizeof(FkstBase) * FKST_BASES);
    if (vg->d.dol == NULL || !vg->d.dol(vg->d.u, BASE_TABLE + 0x80u * (uint32_t)stage, row, sizeof(row))) {
        return 0;
    }
    for (b = 0; b < FKST_BASES; b++) {
        const uint8_t* p = row + b * 16;
        FkstBase* bs = &out[b];
        int type = p[13];

        bs->radius = p[12];
        bs->type = type > 9 ? 3 : type;
        bs->used = type <= 9;
        bs->x = 2.0f * rdf(p);
        bs->z = 2.0f * rdf(p + 8);
        bs->heading = (int16_t)(p[14] << 8 | p[15]);
        if (bs->radius < 1) {
            bs->radius = 8;
        }
        if (vg->d.text != NULL) {
            vg->d.text(vg->d.u, MSG_BASE_NAME + stage * 8 + b, bs->name, sizeof(bs->name));
            vg->d.text(vg->d.u, MSG_BASE_DESC + stage * 8 + b, bs->desc, sizeof(bs->desc));
        }
    }
    /* the list ends at the first unused row (node_count) */
    for (b = 0; b < FKST_BASES; b++) {
        if (!out[b].used) {
            for (; b < FKST_BASES; b++) {
                out[b].used = 0;
            }
        }
    }
    return 1;
}

static int vg_read_retail(FkstVg* vg, FkstStage* s, int stage, char* why, size_t why_size)
{
    if (stage < 0 || stage > FKST_VANILLA_LAST) {
        say(why, why_size, "a stage starts from a game stage 0 to 22 (23 to 26 have no map)");
        return 0;
    }
    if (vg == NULL || vg->d.file == NULL) {
        say(why, why_size, "a stage started from a game stage reads that stage from the disc: open the disc (fk_stage: --iso)");
        return 0;
    }
    if (!vg_terrain(vg, stage, s->rh, s->rids) || !vg_read_bases(vg, stage, s->rbase)) {
        say(why, why_size, "stage %d cannot be read from the disc", stage);
        return 0;
    }
    s->have_retail = 1;
    return 1;
}

int fkst_vg_load_vanilla(FkstVg* vg, FkstStage* s, int stage, char* why, size_t why_size)
{
    int i;

    if (!vg_read_retail(vg, s, stage, why, why_size)) {
        return 0;
    }
    s->vanilla = stage;
    s->donor = stage;
    s->tiles = fkst_vg_tiles_usable(stage) ? stage : 3;
    s->overview_mode = FKST_OVERVIEW_RETAIL;
    s->minimap_mode = FKST_MINIMAP_AUTO;
    memcpy(s->h, s->rh, sizeof(s->h));
    memcpy(s->ids, s->rids, sizeof(s->ids));
    memset(s->tile_ov, 0, sizeof(s->tile_ov));
    for (i = 0; i < FKST_BASES; i++) {
        s->base[i] = s->rbase[i];
        s->base[i].name[0] = 0; /* the game's own text: shown, not written */
        s->base[i].desc[0] = 0;
    }
    memset(s->piece, 0, sizeof(s->piece));
    for (i = 0; i < FKST_PIECES; i++) {
        s->piece[i].kind = FKST_PIECE_VANILLA;
    }
    memset(s->place_set, 0, sizeof(s->place_set));
    memset(s->pend_c, 0, sizeof(s->pend_c));
    memset(s->pend_h, 0, sizeof(s->pend_h));
    memset(s->pend_b, 0, sizeof(s->pend_b));
    memset(s->cov, 0, sizeof(s->cov)); /* the painted cells are all in ids now: the curves go over them */
    fkst_curves_apply(s);
    return 1;
}

int fkst_vg_vanilla_resolve(FkstVg* vg, FkstStage* s, char* why, size_t why_size)
{
    int r, c, i;

    if (s->vanilla < 0) {
        return 1;
    }
    if (!vg_read_retail(vg, s, s->vanilla, why, why_size)) {
        return 0;
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            if (!s->pend_c[r][c]) {
                s->ids[r][c] = s->rids[r][c];
            }
        }
    }
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            if (!s->pend_h[r][c]) {
                s->h[r][c] = s->rh[r][c];
            }
        }
    }
    for (i = 0; i < FKST_BASES; i++) {
        if (!s->pend_b[i]) {
            char n[48], d[160];

            memcpy(n, s->base[i].name, sizeof(n));
            memcpy(d, s->base[i].desc, sizeof(d));
            s->base[i] = s->rbase[i];
            memcpy(s->base[i].name, n, sizeof(n));
            memcpy(s->base[i].desc, d, sizeof(d));
        }
    }
    memset(s->pend_c, 0, sizeof(s->pend_c));
    memset(s->pend_h, 0, sizeof(s->pend_h));
    memset(s->pend_b, 0, sizeof(s->pend_b));
    memset(s->cov, 0, sizeof(s->cov)); /* the painted cells are all in ids now: the curves go over them */
    fkst_curves_apply(s);
    return 1;
}

const char* fkst_base_shown_name(const FkstStage* s, int b)
{
    if (s->base[b].name[0] || s->vanilla < 0 || !s->have_retail) {
        return s->base[b].name;
    }
    return s->rbase[b].name;
}

int fkst_base_changed(const FkstStage* s, int b)
{
    const FkstBase* a = &s->base[b];
    const FkstBase* r = &s->rbase[b];

    if (!s->have_retail) {
        return 1;
    }
    if (a->used != r->used) {
        return 1;
    }
    if (!a->used) {
        return 0;
    }
    return fabsf(a->x - r->x) > 0.01f || fabsf(a->z - r->z) > 0.01f || a->radius != r->radius || a->type != r->type || a->heading != r->heading;
}

static void bprintf(FkstBuf* b, const char* fmt, ...)
{
    char tmp[256];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if (b->n + (size_t)n + 1 > b->cap) {
        b->cap = (b->n + (size_t)n + 1) * 2;
        b->p = (uint8_t*)realloc(b->p, b->cap);
    }
    memcpy(b->p + b->n, tmp, (size_t)n);
    b->n += (size_t)n;
}

/* rectangles of equal changed values: runs along a row, merged with the same run of the next rows */
static int patch_rects(int rows, int cols, const float* cur, const float* ref, int is_id, FkstBuf* out)
{
    int r, c, n = 0, i;
    uint8_t* done = (uint8_t*)calloc((size_t)rows * (size_t)cols, 1);

    bprintf(out, "[");
    for (r = 0; r < rows; r++) {
        for (c = 0; c < cols; c++) {
            int c1, r1, k;
            float v;

            i = r * cols + c;
            if (done[i] || cur[i] == ref[i]) {
                continue;
            }
            v = cur[i];
            for (c1 = c; c1 + 1 < cols && !done[r * cols + c1 + 1] && cur[r * cols + c1 + 1] != ref[r * cols + c1 + 1] && cur[r * cols + c1 + 1] == v; c1++) {
            }
            for (r1 = r; r1 + 1 < rows; r1++) {
                for (k = c; k <= c1; k++) {
                    int j = (r1 + 1) * cols + k;

                    if (done[j] || cur[j] == ref[j] || cur[j] != v) {
                        break;
                    }
                }
                if (k <= c1) {
                    break;
                }
            }
            for (k = r; k <= r1; k++) {
                memset(done + k * cols + c, 1, (size_t)(c1 - c + 1));
            }
            bprintf(out, "%s", n ? ", " : "");
            if (r1 == r && c1 == c) {
                bprintf(out, "[%d, %d, ", r, c);
            } else {
                bprintf(out, "[%d, %d, %d, %d, ", r, c, r1, c1);
            }
            if (is_id) {
                bprintf(out, "%d]", (int)v);
            } else {
                bprintf(out, "%.9g]", (double)v);
            }
            n++;
        }
    }
    bprintf(out, "]");
    free(done);
    return n;
}

int fkst_patch_cells(const FkstStage* s, const uint8_t ids[FKST_CELLS][FKST_CELLS], FkstBuf* out)
{
    static float cur[FKST_CELLS * FKST_CELLS], ref[FKST_CELLS * FKST_CELLS];
    int i, n;

    for (i = 0; i < FKST_CELLS * FKST_CELLS; i++) {
        cur[i] = (float)ids[i / FKST_CELLS][i % FKST_CELLS];
        ref[i] = (float)s->rids[i / FKST_CELLS][i % FKST_CELLS];
    }
    n = patch_rects(FKST_CELLS, FKST_CELLS, cur, ref, 1, out);
    return n > 4096 ? -1 : n;
}

int fkst_patch_heights(const FkstStage* s, FkstBuf* out)
{
    int n = patch_rects(FKST_VERTS, FKST_VERTS, &s->h[0][0], &s->rh[0][0], 0, out);

    return n > 4096 ? -1 : n;
}

/* ---- pieces ------------------------------------------------------------------------------------------------------------------ */

/* what a game stage's placements hold (the fixed roles of the scenery pieces) */
static int role_gen(int piece)
{
    switch (piece) {
    case 0: return FKST_GEN_VSURF;
    case 1: return FKST_GEN_VSEA;
    case 2: return FKST_GEN_VRIVER;
    case 3: return FKST_GEN_VSEA2;
    case 4: return FKST_GEN_VRIVER2;
    case 5: return FKST_GEN_VGROUND;
    case 6: return FKST_GEN_VFOREST;
    default: return -1;
    }
}

int vg_is_river(int id)
{
    return id == FKST_RIVER || id == 3;
}

/* whether a vanilla start's changes touch a role: the ground (any cell or height), the forest, the river, the sea */
static int touched(const FkstStage* s, int gen)
{
    int r, c;

    if (!s->have_retail) {
        return 0;
    }
    for (r = 0; r < FKST_VERTS; r++) {
        for (c = 0; c < FKST_VERTS; c++) {
            int dr, dc, near = 0;

            if (s->h[r][c] == s->rh[r][c]) {
                continue;
            }
            if (gen == FKST_GEN_VGROUND) {
                return 1;
            }
            /* a height under a forest or a river: that piece follows it */
            for (dr = -1; dr <= 0; dr++) {
                for (dc = -1; dc <= 0; dc++) {
                    int rr = r + dr, cc = c + dc;

                    if (rr >= 0 && rr < FKST_CELLS && cc >= 0 && cc < FKST_CELLS) {
                        near |= gen == FKST_GEN_VFOREST && (s->ids[rr][cc] == FKST_FOREST || s->rids[rr][cc] == FKST_FOREST);
                        near |= (gen == FKST_GEN_VRIVER || gen == FKST_GEN_VRIVER2) && (vg_is_river(s->ids[rr][cc]) || vg_is_river(s->rids[rr][cc]));
                    }
                }
            }
            if (near) {
                return 1;
            }
        }
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int a = s->ids[r][c], b = s->rids[r][c];

            if (a == b) {
                continue;
            }
            if (gen == FKST_GEN_VGROUND || (gen == FKST_GEN_VFOREST && (a == FKST_FOREST || b == FKST_FOREST)) ||
                ((gen == FKST_GEN_VRIVER || gen == FKST_GEN_VRIVER2) && (vg_is_river(a) || vg_is_river(b))) ||
                ((gen == FKST_GEN_VSEA || gen == FKST_GEN_VSEA2 || gen == FKST_GEN_VSURF) && (a == FKST_WATER || b == FKST_WATER))) {
                return 1;
            }
        }
    }
    return 0;
}

void fkst_vg_piece(FkstVg* vg, const FkstStage* s, int i, FkstPiece* out, char ref[32])
{
    *out = s->piece[i];
    ref[0] = 0;
    if (out->kind == FKST_PIECE_VANILLA) {
        int g = role_gen(i);

        if (s->vanilla >= 0 && g >= 0 && touched(s, g)) {
            out->kind = FKST_PIECE_GEN;
            out->gen = g;
        } else {
            out->kind = FKST_PIECE_NONE;
            if (s->vanilla >= 0 && vg != NULL && vg_piece_exists(vg, s->vanilla, i)) {
                snprintf(ref, 32, "local:%d:%d", s->vanilla, i);
            }
        }
    }
    if (out->kind == FKST_PIECE_GEN && i >= 10 && i <= 17 &&
        (out->gen == FKST_GEN_BUILDING || out->gen == FKST_GEN_FORT_AUTO || out->gen == FKST_GEN_FORT_LARGE || out->gen == FKST_GEN_FORT_SMALL)) {
        char r2[32];

        if (fkst_vg_building(vg, s->vanilla >= 0 ? s->vanilla : s->tiles, s->base[i - 10].type, r2)) {
            out->kind = FKST_PIECE_REF;
            snprintf(out->ref, sizeof(out->ref), "%s", r2);
        } else {
            out->kind = FKST_PIECE_NONE;
        }
    }
}

int fkst_vg_archive(FkstVg* vg, const FkstStage* s, int gen, FkstBuf* out, char* why, size_t why_size)
{
    memset(out, 0, sizeof(*out));
    if (vg == NULL || vg->d.piece == NULL) {
        say(why, why_size, "the game's pieces are read from the disc: open the disc (fk_stage: --iso)");
        return 0;
    }
    if (!fkst_vg_tiles_load(vg, s->tiles, why, why_size)) {
        return 0;
    }
    switch (gen) {
    case FKST_GEN_VGROUND: return vg_ground(vg, s, out, why, why_size);
    case FKST_GEN_VFOREST: return vg_forest(vg, s, out, why, why_size);
    case FKST_GEN_VRIVER: return vg_river(vg, s, 0, out, why, why_size);
    case FKST_GEN_VRIVER2: return vg_river(vg, s, 1, out, why, why_size);
    case FKST_GEN_VSEA: return vg_sea(vg, s, 0, out, why, why_size);
    case FKST_GEN_VSEA2: return vg_sea(vg, s, 1, out, why, why_size);
    case FKST_GEN_VSURF: return vg_surf(vg, s, out, why, why_size);
    default: say(why, why_size, "not a vanilla-style piece"); return 0;
    }
}

void fkst_vg_source(FkstVg* vg, const FkstStage* s, int gen, char out[32])
{
    static const int forest_fb[] = { 3, 0 }, river_fb[] = { 7, 8, 11, 13, 14 }, sea_fb[] = { 0, 3, 4, 10, 15 };
    int st = -1, piece = 0;

    out[0] = 0;
    if (vg == NULL) {
        return;
    }
    switch (gen) {
    case FKST_GEN_VGROUND: st = s->tiles, piece = 5; break;
    case FKST_GEN_VFOREST: piece = 6, st = vg_source_stage(vg, s->tiles, 6, forest_fb, 2); break;
    case FKST_GEN_VRIVER: piece = 2, st = vg_source_stage(vg, s->tiles, 2, river_fb, 5); break;
    case FKST_GEN_VRIVER2: piece = 4, st = vg_source_stage(vg, s->tiles, 4, river_fb, 5); break;
    case FKST_GEN_VSEA: piece = 1, st = vg_source_stage(vg, s->tiles, 1, sea_fb, 5); break;
    case FKST_GEN_VSEA2: piece = 3, st = vg_source_stage(vg, s->tiles, 3, sea_fb, 5); break;
    case FKST_GEN_VSURF: piece = 0, st = vg_source_stage(vg, s->tiles, 0, sea_fb, 5); break;
    default: return;
    }
    if (st >= 0) {
        snprintf(out, 32, "local:%d:%d", st, piece);
    }
}

/* ---- checks ------------------------------------------------------------------------------------------------------------------ */

static void add_issue(FkstCheck* c, int level, int cx, int cz, const char* fmt, ...)
{
    FkstIssue* is;
    va_list ap;

    if (c->n == c->cap) {
        c->cap = c->cap ? c->cap * 2 : 32;
        c->v = (FkstIssue*)realloc(c->v, sizeof(FkstIssue) * (size_t)c->cap);
    }
    is = &c->v[c->n++];
    memset(is, 0, sizeof(*is));
    is->level = level;
    is->base = -1;
    is->cx = cx;
    is->cz = cz;
    va_start(ap, fmt);
    vsnprintf(is->text, sizeof(is->text), fmt, ap);
    va_end(ap);
    if (level == FKST_ISSUE_WARN) {
        c->warnings++;
    } else if (level == FKST_ISSUE_ERROR) {
        c->errors++;
    }
}

void fkst_vg_check(FkstVg* vg, const FkstStage* s, FkstCheck* chk)
{
    static FkstTile tl[FKST_CELLS][FKST_CELLS];
    VgTiles* t;
    int r, c, k, i, cx, cz;
    struct {
        uint8_t m[4];
        int n, cx, cz;
    } fb[16];
    int nfb = 0, more = 0;

    if (s->vanilla >= 0) {
        FkstBuf b = { 0 };
        int n = fkst_patch_cells(s, s->ids, &b);

        fkst_buf_free(&b);
        if (n < 0) {
            add_issue(chk, FKST_ISSUE_ERROR, -1, -1, "The changed cells need more than 4,096 rectangles of one id (the game reads at most 4,096 a list): change fewer cells.");
        }
        n = fkst_patch_heights(s, &b);
        fkst_buf_free(&b);
        if (n < 0) {
            add_issue(chk, FKST_ISSUE_ERROR, -1, -1, "The changed heights need more than 4,096 entries (the game reads at most 4,096 a list): change fewer heights.");
        }
        if (s->minimap_mode == FKST_MINIMAP_RETAIL && s->have_retail && memcmp(s->ids, s->rids, sizeof(s->ids)) != 0) {
            add_issue(chk, FKST_ISSUE_WARN, -1, -1, "The minimap is stage %d's and does not show the changed cells: give the stage its own (Stage: Minimap, Made from the terrain).",
                      s->vanilla);
        }
    }
    if (vg_river_unlowered(s, &cx, &cz)) {
        add_issue(chk, FKST_ISSUE_WARN, cx, cz,
                  "River cells lie as high as their banks (the first at cell %d, %d): the river's water floats over the ground there. The game's "
                  "rivers lie in a bed 8 units deep (Tool: Height, Carve river beds).",
                  cx, cz);
    }
    t = vg != NULL && vg->d.piece != NULL ? vg_tiles(vg, s->tiles) : NULL;
    if (t == NULL) {
        return;
    }
    fkst_vg_tiles(vg, s, tl);
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            uint8_t key[4] = { 0, VG_NONE, VG_NONE, VG_NONE }, mats[4];
            const uint8_t* m = tl[r][c].mat;
            int nm = 0, j, a, b2;

            if (!(tl[r][c].flags & FKST_TILE_FALLBACK)) {
                continue;
            }
            /* the kind of pattern (0 a pair without an edge, 1 corner to corner, 2 three materials) and its materials in id order */
            for (k = 0; k < 4; k++) {
                for (j = 0; j < nm && mats[j] != m[k]; j++) {
                }
                if (j == nm) {
                    mats[nm++] = m[k];
                }
            }
            for (a = 0; a < nm; a++) {
                for (b2 = a + 1; b2 < nm; b2++) {
                    if (mats[b2] < mats[a]) {
                        uint8_t x = mats[a];

                        mats[a] = mats[b2];
                        mats[b2] = x;
                    }
                }
            }
            key[0] = (uint8_t)(nm >= 3 ? 2 : nm == 2 && m[0] == m[2] && m[1] == m[3] ? 1 : 0);
            for (k = 0; k < nm && k < 3; k++) {
                key[1 + k] = mats[k];
            }
            for (i = 0; i < nfb && memcmp(fb[i].m, key, 4) != 0; i++) {
            }
            if (i == nfb) {
                if (nfb == 16) {
                    more++;
                    continue;
                }
                memcpy(fb[nfb].m, key, 4);
                fb[nfb].n = 0;
                fb[nfb].cx = c;
                fb[nfb].cz = r;
                nfb++;
            }
            fb[i].n++;
        }
    }
    for (i = 0; i < nfb; i++) {
        char what[160];
        const uint8_t* m = fb[i].m;

        if (m[0] == 2) {
            snprintf(what, sizeof(what), "three materials meet at one cell (%s, %s, %s)", fkst_vg_mat_name(m[1]), fkst_vg_mat_name(m[2]), fkst_vg_mat_name(m[3]));
        } else if (m[0] == 1) {
            snprintf(what, sizeof(what), "%s and %s meet corner to corner", fkst_vg_mat_name(m[1]), fkst_vg_mat_name(m[2]));
        } else if (m[2] != VG_NONE) {
            snprintf(what, sizeof(what), "stage %d's tiles have no edge between %s and %s", s->tiles, fkst_vg_mat_name(m[1]), fkst_vg_mat_name(m[2]));
        } else {
            snprintf(what, sizeof(what), "stage %d's tiles have no square of %s", s->tiles, fkst_vg_mat_name(m[1]));
        }
        add_issue(chk, FKST_ISSUE_WARN, fb[i].cx, fb[i].cz,
                  "%d cell%s a plain square where %s: the ground looks blocky there. Widen one of the regions by a cell, or pick the tile by hand.",
                  fb[i].n, fb[i].n == 1 ? " shows" : "s show", what);
    }
    if (more) {
        add_issue(chk, FKST_ISSUE_WARN, -1, -1, "%d more cells show a plain square where the tiles lack the pattern.", more);
    }
    {
        int seen[256] = { 0 };

        for (r = 0; r < FKST_CELLS; r++) {
            for (c = 0; c < FKST_CELLS; c++) {
                int id = s->ids[r][c];

                if (seen[id] || id == FKST_WALL || id == FKST_WATER || id == FKST_FOREST || vg_is_river(id)) {
                    continue;
                }
                seen[id] = 1;
                if (t->plain[id] < 0 && !t->present[id]) {
                    add_issue(chk, FKST_ISSUE_INFO, c, r, "Cells of id %d look like %s: stage %d's tiles have no square of their own for them (Tool: Terrain, the id's Ground look).",
                              id, fkst_vg_mat_name(vg_look(t, s, id)), s->tiles);
                }
            }
        }
    }
}
