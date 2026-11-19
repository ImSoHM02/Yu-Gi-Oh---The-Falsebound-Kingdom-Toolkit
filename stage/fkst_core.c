/*
 * fkst: the stage, painting, checks, the stage entry, the mod folder's files and the project file (fkst.h). The generated scenery and
 * the minimap are in fkst_gen.c.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fkst.h"
#include "fkst_vg.h"
#include "fkst_coast.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#endif

const FkstKind fkst_kinds[] = {
    { FKST_ROAD, "Road", "Battles in the open here are fought in arena 0, a road (the road terrain of the Adept abilities).", { 192, 168, 118 } },
    { FKST_FIELD, "Field", "Arena 16, a field.", { 108, 156, 70 } },
    { FKST_WASTE, "Wasteland", "Arena 4, a wasteland.", { 156, 128, 86 } },
    { FKST_FOREST, "Forest", "Arena 1, a forest. The map shows falling leaves over it.", { 52, 104, 44 } },
    { FKST_MOUNTAIN, "Mountain", "Arena 5, the mountains. The map shows sparks of rock over it.", { 132, 122, 112 } },
    { FKST_RIVER, "River", "Fought in arena 3, the forest river. A vanilla-style ground runs the game's river water along these cells.", { 111, 105, 95 } },
    { FKST_WATER, "Water", "Arena 2, water. The map shows splashes over it and keeps the unit rings at height 0.", { 56, 104, 176 } },
    { FKST_CASTLE, "Castle or town", "Arena 6, a castle courtyard (the castle and town terrain).", { 168, 112, 150 } },
    { FKST_WALL, "Wall", "Units cannot stand here: a move that would put a unit's middle on it is refused.", { 112, 108, 102 } },
};
const int fkst_n_kinds = (int)(sizeof(fkst_kinds) / sizeof(fkst_kinds[0]));

const FkstKind* fkst_kind(int id)
{
    static FkstKind other[256];
    static char names[256][12];
    int i;

    for (i = 0; i < fkst_n_kinds; i++) {
        if (fkst_kinds[i].id == id) {
            return &fkst_kinds[i];
        }
    }
    id &= 0xFF;
    if (other[id].name == NULL) {
        snprintf(names[id], sizeof(names[id]), "Id %d", id);
        other[id].id = id;
        other[id].name = names[id];
        other[id].what = id < 20 ? "Battles in the open here are fought in the arena of this number." : "Not an arena: a battle here could not set up.";
        other[id].rgb[0] = (uint8_t)(90 + (id * 37) % 120);
        other[id].rgb[1] = (uint8_t)(90 + (id * 59) % 120);
        other[id].rgb[2] = (uint8_t)(90 + (id * 83) % 120);
    }
    return &other[id];
}

float fkst_world(int i)
{
    return FKST_ORIGIN + FKST_CELL * (float)i;
}

void fkst_cell_of(float x, float z, int* cx, int* cz)
{
    int gx = (int)((1440.0f + x) / 32.0f), gz = (int)((1440.0f + z) / 32.0f);

    *cx = gx < 0 ? 0 : gx > 89 ? 89 : gx;
    *cz = gz < 0 ? 0 : gz > 89 ? 89 : gz;
}

float fkst_height_at(const FkstStage* s, float x, float z)
{
    int gx, gz;
    float fx, fz, wa, wb, h0, h1, h2;

    fkst_cell_of(x, z, &gx, &gz);
    fx = (float)fmod(1440.0f + x, 32.0);
    fz = (float)fmod(1440.0f + z, 32.0);
    if (fz >= fx) {
        wa = (32.0f - fz) / 32.0f;
        wb = fx / 32.0f;
        h0 = s->h[gz + 1][gx];
        h1 = s->h[gz][gx];
        h2 = s->h[gz + 1][gx + 1];
    } else {
        wa = fz / 32.0f;
        wb = (32.0f - fx) / 32.0f;
        h0 = s->h[gz][gx + 1];
        h1 = s->h[gz + 1][gx + 1];
        h2 = s->h[gz][gx];
    }
    return h0 + (wa * (h1 - h0) + wb * (h2 - h0));
}

/* ---- the stage ------------------------------------------------------------------------------------------------------------- */

void fkst_default_pieces(FkstStage* s)
{
    int i;

    static const int roles[7][2] = { { 5, FKST_GEN_VGROUND }, { 6, FKST_GEN_VFOREST }, { 2, FKST_GEN_VRIVER }, { 4, FKST_GEN_VRIVER2 },
                                     { 1, FKST_GEN_VSEA },    { 3, FKST_GEN_VSEA2 },   { 0, FKST_GEN_VSURF } };
    int t = s->tiles >= 0 ? s->tiles : 3;

    /* every piece is the game's: the vanilla-style ground, forest, river and sea at the placements the game's stages use for them (a
     * piece with nothing to cover writes nothing), the tile set's stage's sky and pointer, the game's building of each base's type */
    memset(s->piece, 0, sizeof(s->piece));
    for (i = 0; i < 7; i++) {
        s->piece[roles[i][0]].kind = FKST_PIECE_GEN;
        s->piece[roles[i][0]].gen = roles[i][1];
    }
    s->piece[9].kind = FKST_PIECE_REF;
    snprintf(s->piece[9].ref, sizeof(s->piece[9].ref), "local:%d:9", t);
    for (i = 0; i < FKST_BASES; i++) {
        s->piece[10 + i].kind = FKST_PIECE_GEN;
        s->piece[10 + i].gen = FKST_GEN_BUILDING;
    }
    s->piece[19].kind = FKST_PIECE_REF;
    snprintf(s->piece[19].ref, sizeof(s->piece[19].ref), "local:%d:19", t);
}

int fkst_piece_empty_gen(const FkstStage* s, int i)
{
    const FkstPiece* p = &s->piece[i];
    int r, c, need = -1;

    if (p->kind != FKST_PIECE_GEN) {
        return 0;
    }
    switch (p->gen) {
    case FKST_GEN_VFOREST: need = FKST_FOREST; break;
    case FKST_GEN_VRIVER: case FKST_GEN_VRIVER2: need = FKST_RIVER; break;
    case FKST_GEN_VSEA: case FKST_GEN_VSEA2: case FKST_GEN_VSURF: need = FKST_WATER; break;
    default: return 0;
    }
    for (r = 0; r < FKST_CELLS; r++) {
        for (c = 0; c < FKST_CELLS; c++) {
            int id = s->ids[r][c];

            if (id == need || (need == FKST_RIVER && id == 3)) {
                return 0;
            }
        }
    }
    return 1;
}

static void base_set(FkstBase* b, float x, float z, int r, int type)
{
    memset(b, 0, sizeof(*b));
    b->used = 1;
    b->x = x;
    b->z = z;
    b->radius = r;
    b->type = type;
}

void fkst_init_blank(FkstStage* s, int id)
{
    int i;

    memset(s, 0, sizeof(*s));
    s->id = id;
    s->donor = 3;
    s->tiles = 3;
    s->vanilla = -1;
    memset(s->look, 0xFF, sizeof(s->look));
    s->mission = -1;
    s->trees = 1;
    s->seed = 1;
    snprintf(s->name, sizeof(s->name), "NewStage%d", id);
    memset(s->ids, FKST_FIELD, sizeof(s->ids));
    base_set(&s->base[0], 900.0f, -900.0f, 13, 5);
    base_set(&s->base[1], -900.0f, 900.0f, 13, 5);
    for (i = 2; i < FKST_BASES; i++) {
        s->base[i].radius = 8;
        s->base[i].type = 3;
    }
    fkst_default_pieces(s);
    fkst_coast_defaults(s); /* new stages: the sand beach and the bridges on */
}

/* ---- painting -------------------------------------------------------------------------------------------------------------- */

int fkst_paint(FkstStage* s, float fx, float fz, float radius, int id)
{
    int x, z, n = 0;
    int x0 = (int)floorf(fx - radius - 1), x1 = (int)ceilf(fx + radius + 1);
    int z0 = (int)floorf(fz - radius - 1), z1 = (int)ceilf(fz + radius + 1);

    for (z = z0 < 0 ? 0 : z0; z <= z1 && z < FKST_CELLS; z++) {
        for (x = x0 < 0 ? 0 : x0; x <= x1 && x < FKST_CELLS; x++) {
            float dx = (float)x + 0.5f - fx, dz = (float)z + 0.5f - fz;

            if (dx * dx + dz * dz <= radius * radius) {
                n += fkst_set_cell(s, x, z, id);
            }
        }
    }
    return n;
}

int fkst_hand_id(const FkstStage* s, int cx, int cz)
{
    return s->cov[cz][cx] ? s->under[cz][cx] : s->ids[cz][cx];
}

/* the painted layer: under a curve the kept cell (the curve's stays shown; a wall painted under one shows at once: walls stay walls) */
int fkst_set_cell(FkstStage* s, int cx, int cz, int id)
{
    if (cx < 0 || cz < 0 || cx >= FKST_CELLS || cz >= FKST_CELLS || fkst_hand_id(s, cx, cz) == id) {
        return 0;
    }
    if (s->cov[cz][cx]) {
        s->under[cz][cx] = (uint8_t)id;
        if (id == FKST_WALL) {
            s->ids[cz][cx] = FKST_WALL;
            s->cov[cz][cx] = 0;
        }
        return 1;
    }
    s->ids[cz][cx] = (uint8_t)id;
    return 1;
}

/* a smooth value noise over the map in -1..1 (about three cells a wave), fixed by the seed */
static float hash01(int x, int z, int seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u + (uint32_t)seed * 2246822519u;

    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFF) / (float)0xFFFFFF;
}

static float noise2(float x, float z, int seed)
{
    int x0 = (int)floorf(x), z0 = (int)floorf(z);
    float tx = x - (float)x0, tz = z - (float)z0, a, b;

    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    a = hash01(x0, z0, seed) + (hash01(x0 + 1, z0, seed) - hash01(x0, z0, seed)) * tx;
    b = hash01(x0, z0 + 1, seed) + (hash01(x0 + 1, z0 + 1, seed) - hash01(x0, z0 + 1, seed)) * tx;
    return (a + (b - a) * tz) * 2.0f - 1.0f;
}

float fkst_rough_scale(float cx, float cz, float rough, int seed)
{
    /* two octaves: the outline wanders about three cells a wave, with a finer ripple */
    float nz = 0.7f * noise2(cx / 3.0f, cz / 3.0f, seed) + 0.3f * noise2(cx / 1.3f, cz / 1.3f, seed + 7);

    return 1.0f + (rough > 0 ? rough : 0) * 0.35f * nz;
}

int fkst_paint_rough(FkstStage* s, float fx, float fz, float radius, float rough, int seed, int id)
{
    int x, z, n = 0;
    float reach = radius * (1.0f + 0.35f * (rough > 0 ? rough : 0));
    int x0 = (int)floorf(fx - reach - 1), x1 = (int)ceilf(fx + reach + 1);
    int z0 = (int)floorf(fz - reach - 1), z1 = (int)ceilf(fz + reach + 1);

    if (!(rough > 0)) {
        return fkst_paint(s, fx, fz, radius, id);
    }
    for (z = z0 < 0 ? 0 : z0; z <= z1 && z < FKST_CELLS; z++) {
        for (x = x0 < 0 ? 0 : x0; x <= x1 && x < FKST_CELLS; x++) {
            float cx = (float)x + 0.5f, cz = (float)z + 0.5f, dx = cx - fx, dz = cz - fz;
            float r = radius * fkst_rough_scale(cx, cz, rough, seed);

            if (dx * dx + dz * dz <= r * r) {
                n += fkst_set_cell(s, x, z, id);
            }
        }
    }
    return n;
}

int fkst_paint_line(FkstStage* s, int x0, int z0, int x1, int z1, float radius, int id)
{
    int dx = abs(x1 - x0), dz = abs(z1 - z0), sx = x0 < x1 ? 1 : -1, sz = z0 < z1 ? 1 : -1, n = 0, ix = 0, iz = 0;

    n += fkst_paint(s, (float)x0 + 0.5f, (float)z0 + 0.5f, radius, id);
    while (ix < dx || iz < dz) {
        /* one axis per step, the one that is further behind the line: the line stays 4-connected (a wall drawn with it has no corner gaps) */
        if (iz >= dz || (ix < dx && (2 * ix + 1) * dz < (2 * iz + 1) * dx)) {
            x0 += sx;
            ix++;
        } else {
            z0 += sz;
            iz++;
        }
        n += fkst_paint(s, (float)x0 + 0.5f, (float)z0 + 0.5f, radius, id);
    }
    return n;
}

int fkst_footprint(FkstStage* s, float x, float z, float hx, float hz, float deg, int id)
{
    float a = deg * 3.14159265f / 180.0f, c = cosf(a), sn = sinf(a);
    float reach = sqrtf(hx * hx + hz * hz);
    int cx0, cz0, cx1, cz1, cx, cz, n = 0;

    if (!(hx > 0.0f) || !(hz > 0.0f) || id < 0 || id > 255) {
        return 0;
    }
    fkst_cell_of(x - reach, z - reach, &cx0, &cz0);
    fkst_cell_of(x + reach, z + reach, &cx1, &cz1);
    for (cz = cz0; cz <= cz1; cz++) {
        for (cx = cx0; cx <= cx1; cx++) {
            float dx = fkst_world(cx) + FKST_CELL * 0.5f - x, dz = fkst_world(cz) + FKST_CELL * 0.5f - z;
            /* back into the box's own axes: the inverse of world = (lx c + lz s, -lx s + lz c) */
            float lx = dx * c - dz * sn, lz = dx * sn + dz * c;

            if (fabsf(lx) <= hx && fabsf(lz) <= hz && s->ids[cz][cx] != (uint8_t)id) {
                s->ids[cz][cx] = (uint8_t)id;
                n++;
            }
        }
    }
    return n;
}

int fkst_fill(FkstStage* s, int cx, int cz, int id)
{
    int* stack;
    int sp = 0, n = 0;
    uint8_t from;

    if (cx < 0 || cz < 0 || cx >= FKST_CELLS || cz >= FKST_CELLS) {
        return 0;
    }
    from = s->ids[cz][cx];
    if (from == (uint8_t)id || s->cov[cz][cx]) {
        return 0; /* the kind already, or a curve's cell (curves sit over the painted cells) */
    }
    stack = (int*)malloc(sizeof(int) * FKST_CELLS * FKST_CELLS * 4);
    if (stack == NULL) {
        return 0;
    }
    stack[sp++] = cz * FKST_CELLS + cx;
    s->ids[cz][cx] = (uint8_t)id;
    while (sp > 0) {
        int c = stack[--sp], x = c % FKST_CELLS, z = c / FKST_CELLS, k;
        static const int d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };

        n++;
        for (k = 0; k < 4; k++) {
            int nx = x + d[k][0], nz = z + d[k][1];

            if (nx >= 0 && nz >= 0 && nx < FKST_CELLS && nz < FKST_CELLS && s->ids[nz][nx] == from && !s->cov[nz][nx]) {
                s->ids[nz][nx] = (uint8_t)id;
                stack[sp++] = nz * FKST_CELLS + nx;
            }
        }
    }
    free(stack);
    return n;
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

int fkst_height_tool(FkstStage* s, int tool, float fx, float fz, float radius, float amount, float level)
{
    static float src[FKST_VERTS][FKST_VERTS];
    int x, z, n = 0;
    float r = radius < 0.5f ? 0.5f : radius;
    int x0 = (int)floorf(fx - r), x1 = (int)ceilf(fx + r), z0 = (int)floorf(fz - r), z1 = (int)ceilf(fz + r);

    if (tool == FKST_SMOOTH) {
        memcpy(src, s->h, sizeof(src));
    }
    for (z = z0 < 0 ? 0 : z0; z <= z1 && z < FKST_VERTS; z++) {
        for (x = x0 < 0 ? 0 : x0; x <= x1 && x < FKST_VERTS; x++) {
            float dx = (float)x - fx, dz = (float)z - fz, d = sqrtf(dx * dx + dz * dz), w, v = s->h[z][x], nv = v;

            if (d > r) {
                continue;
            }
            w = 1.0f - d / (r + 0.5f); /* soft edge, never 0 inside */
            w = w * w * (3.0f - 2.0f * w);
            switch (tool) {
            case FKST_RAISE:
                nv = v + amount * w;
                break;
            case FKST_LOWER:
                nv = v - amount * w;
                break;
            case FKST_SMOOTH: {
                float sum = 0;
                int k = 0, a, b;

                for (b = -1; b <= 1; b++) {
                    for (a = -1; a <= 1; a++) {
                        int xx = x + a, zz = z + b;

                        if (xx >= 0 && zz >= 0 && xx < FKST_VERTS && zz < FKST_VERTS) {
                            sum += src[zz][xx];
                            k++;
                        }
                    }
                }
                nv = v + (sum / (float)k - v) * clampf(amount, 0, 1) * w;
                break;
            }
            case FKST_FLATTEN:
                nv = v + (level - v) * clampf(amount, 0, 1) * (w < 0.5f ? w * 2.0f : 1.0f);
                break;
            }
            nv = clampf(nv, FKST_HEIGHT_MIN, FKST_HEIGHT_MAX);
            if (nv != v) {
                s->h[z][x] = nv;
                n++;
            }
        }
    }
    return n;
}

/* ---- checks ---------------------------------------------------------------------------------------------------------------- */

static void issue(FkstCheck* c, int level, int base, int cx, int cz, const char* fmt, ...)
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
    e->base = base;
    e->cx = cx;
    e->cz = cz;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof(e->text), fmt, ap);
    va_end(ap);
    c->errors += level == FKST_ISSUE_ERROR;
    c->warnings += level == FKST_ISSUE_WARN;
}

void fkst_check_free(FkstCheck* c)
{
    free(c->v);
    memset(c, 0, sizeof(*c));
}

/* Cells whose middle a unit can stand on: inside the walkable square (units keep their middle within 1408 - radius of the middle;
 * the outer ring of cells, -1440..-1408 and 1408..1440, is never stood on). */
static int border_cell(int x, int z)
{
    return x == 0 || z == 0 || x == FKST_CELLS - 1 || z == FKST_CELLS - 1;
}

void fkst_check(const FkstStage* s, FkstCheck* c)
{
    fkst_check_arenas(s, NULL, NULL, c);
}

void fkst_check_arenas(const FkstStage* s, const unsigned char* usable, const char* const* why, FkstCheck* c)
{
    fkst_check_full(s, usable, why, 0, c);
}

void fkst_check_full(const FkstStage* s, const unsigned char* usable, const char* const* why, int console, FkstCheck* c)
{
    int* q;
    int qh = 0, qt = 0, i, j, x, z, used = 0;
    int comp[FKST_BASES];

    free(c->v);
    memset(c, 0, sizeof(*c));
    for (z = 0; z < FKST_CELLS; z++) {
        for (x = 0; x < FKST_CELLS; x++) {
            c->reach[z][x] = border_cell(x, z) ? 3 : s->ids[z][x] == FKST_WALL ? 2 : 0;
        }
    }
    q = (int*)malloc(sizeof(int) * FKST_CELLS * FKST_CELLS);
    if (q == NULL) {
        abort();
    }
    for (i = 0; i < FKST_BASES; i++) {
        const FkstBase* b = &s->base[i];
        int cx, cz;
        float lim = FKST_WALK_LIMIT - 32.0f;

        comp[i] = -1;
        if (!b->used) {
            continue;
        }
        used++;
        fkst_cell_of(b->x, b->z, &cx, &cz);
        if (fabsf(b->x) > lim || fabsf(b->z) > lim) {
            issue(c, FKST_ISSUE_ERROR, i, cx, cz, "Base %d is outside the area units walk (|x| and |z| at most %.0f).", i, lim);
        }
        if (s->ids[cz][cx] == FKST_WALL) {
            issue(c, FKST_ISSUE_ERROR, i, cx, cz, "Base %d stands on a wall: units could not reach it or leave it.", i);
        }
        {
            const char* t[2] = { b->name, b->desc };
            int k;

            for (k = 0; k < 2; k++) {
                const unsigned char* q;

                for (q = (const unsigned char*)t[k]; *q; q++) {
                    if (*q < 0x20 || *q > 0x7E || *q == '[' || *q == ']') {
                        issue(c, FKST_ISSUE_WARN, i, cx, cz, "Base %d's %s has '%c'%s: keep to plain letters, digits and punctuation.", i,
                              k == 0 ? "name" : "description", *q >= 0x20 && *q < 0x7F ? *q : '?',
                              *q == '[' || *q == ']' ? " (brackets write glyph codes)" : " (the game's font may not have it)");
                        break;
                    }
                }
            }
        }
        if (b->type < 0 || b->type > 9) {
            issue(c, FKST_ISSUE_ERROR, i, cx, cz, "Base %d has node type %d; the game knows types 0 to 9.", i, b->type);
        }
        for (j = 0; j < i; j++) {
            const FkstBase* o = &s->base[j];
            float d;

            if (!o->used) {
                continue;
            }
            d = sqrtf((b->x - o->x) * (b->x - o->x) + (b->z - o->z) * (b->z - o->z));
            if (d < 10.0f * (float)(b->radius + o->radius)) {
                issue(c, FKST_ISSUE_WARN, i, cx, cz, "Bases %d and %d overlap (%.0f apart, their radii add up to %d).", j, i, d, 10 * (b->radius + o->radius));
            }
        }
    }
    for (i = 1; i < FKST_BASES; i++) {
        if (s->base[i].used && !s->base[i - 1].used) {
            issue(c, FKST_ISSUE_ERROR, i, -1, -1, "Base %d comes after an unused base %d: the game's list of bases ends at the first unused one.", i, i - 1);
            break;
        }
    }
    if (used == 0) {
        issue(c, FKST_ISSUE_ERROR, -1, -1, -1, "The stage has no base: a mission's units start in bases.");
    }
    {
        /* a battle in the open is fought in the arena the cell's id names: arenas 0 to 18 (17 is read as 3) and the wall; arena 19
         * has no camera positions (the battle hangs as it starts) and there is no arena 20 or above (the battle crashes), unless the
         * mod's arena view (usable) says the mod defines it */
        int count[256] = { 0 }, first[256], id;

        for (z = 0; z < FKST_CELLS; z++) {
            for (x = 0; x < FKST_CELLS; x++) {
                id = s->ids[z][x];
                if (count[id]++ == 0) {
                    first[id] = z * FKST_CELLS + x;
                }
            }
        }
        for (id = 19; id < 256; id++) {
            if (count[id] == 0 || id == FKST_WALL) {
                continue;
            }
            if (usable != NULL && usable[id]) {
                continue;
            }
            if (usable != NULL) {
                issue(c, FKST_ISSUE_ERROR, -1, first[id] % FKST_CELLS, first[id] / FKST_CELLS, "%d cell%s of id %d: %s.", count[id],
                      count[id] == 1 ? "" : "s", id, why != NULL && why[id] != NULL ? why[id] : "no battle can use it as its arena");
            } else if (id == 19) {
                issue(c, FKST_ISSUE_ERROR, -1, first[id] % FKST_CELLS, first[id] / FKST_CELLS,
                      "%d cell%s of id 19: a battle there would hang as it starts (arena 19 has no camera positions).", count[id],
                      count[id] == 1 ? "" : "s");
            } else {
                issue(c, FKST_ISSUE_ERROR, -1, first[id] % FKST_CELLS, first[id] / FKST_CELLS,
                      "%d cell%s of id %d: a battle there would crash as it starts (there is no arena %d; ids 0 to 18 are arenas, %d is a wall).",
                      count[id], count[id] == 1 ? "" : "s", id, id, FKST_WALL);
            }
        }
    }
    /* reach: 8-connected flood from every base (a move can cut a corner; corners are reported below) */
    for (i = 0; i < FKST_BASES; i++) {
        int cx, cz, mark = 10 + i;

        if (!s->base[i].used) {
            continue;
        }
        fkst_cell_of(s->base[i].x, s->base[i].z, &cx, &cz);
        if (c->reach[cz][cx] >= 10) {
            comp[i] = comp[c->reach[cz][cx] - 10];
            continue;
        }
        if (c->reach[cz][cx] != 0) {
            continue;
        }
        comp[i] = i;
        qh = qt = 0;
        c->reach[cz][cx] = (uint8_t)mark;
        q[qt++] = cz * FKST_CELLS + cx;
        while (qh < qt) {
            int cc = q[qh++], px = cc % FKST_CELLS, pz = cc / FKST_CELLS, a, b2;

            for (b2 = -1; b2 <= 1; b2++) {
                for (a = -1; a <= 1; a++) {
                    int nx = px + a, nz = pz + b2;

                    if ((a || b2) && nx >= 0 && nz >= 0 && nx < FKST_CELLS && nz < FKST_CELLS && c->reach[nz][nx] == 0) {
                        c->reach[nz][nx] = (uint8_t)mark;
                        q[qt++] = nz * FKST_CELLS + nx;
                    }
                }
            }
        }
    }
    free(q);
    {
        int size[FKST_BASES] = { 0 }, big = -1;

        for (i = 0; i < FKST_BASES; i++) {
            if (s->base[i].used && comp[i] >= 0) {
                size[comp[i]]++;
            }
        }
        for (i = 0; i < FKST_BASES; i++) { /* the largest group of bases that reach each other (the first one on a tie) */
            if (size[i] > 0 && (big < 0 || size[i] > size[big])) {
                big = i;
            }
        }
        for (i = 0; i < FKST_BASES; i++) {
            int cx, cz;

            if (s->base[i].used && comp[i] >= 0 && comp[i] != big) {
                fkst_cell_of(s->base[i].x, s->base[i].z, &cx, &cz);
                issue(c, FKST_ISSUE_WARN, i, cx, cz, "Walls cut base %d off from base %d: no unit can walk from one to the other.", i, big);
            }
        }
    }
    {
        int fx = -1, fz = -1;

        for (z = 0; z < FKST_CELLS; z++) {
            for (x = 0; x < FKST_CELLS; x++) {
                if (c->reach[z][x] >= 10) {
                    c->reach[z][x] = 1;
                } else if (c->reach[z][x] == 0) {
                    c->unreachable++;
                    if (fx < 0) {
                        fx = x;
                        fz = z;
                    }
                }
            }
        }
        if (c->unreachable > 0 && used > 0) {
            issue(c, FKST_ISSUE_INFO, -1, fx, fz, "%d cell%s of open ground no unit can reach (walls close them in).", c->unreachable,
                  c->unreachable == 1 ? "" : "s");
        }
    }
    /* wall corners: two wall cells that meet only at a corner, with open ground on both other sides */
    {
        int fx = -1, fz = -1;

        for (z = 0; z + 1 < FKST_CELLS; z++) {
            for (x = 0; x + 1 < FKST_CELLS; x++) {
                int a = s->ids[z][x] == FKST_WALL, b = s->ids[z][x + 1] == FKST_WALL, d = s->ids[z + 1][x] == FKST_WALL, e = s->ids[z + 1][x + 1] == FKST_WALL;

                if ((a && e && !b && !d) || (b && d && !a && !e)) {
                    c->corner_gaps++;
                    if (fx < 0) {
                        fx = x;
                        fz = z;
                    }
                }
            }
        }
        if (c->corner_gaps > 0) {
            issue(c, FKST_ISSUE_WARN, -1, fx, fz, "%d wall corner%s where two wall cells meet only diagonally: a unit moving diagonally can slip through.",
                  c->corner_gaps, c->corner_gaps == 1 ? "" : "s");
        }
    }
    {
        int edge_paint = 0;

        for (i = 0; i < FKST_CELLS; i++) {
            edge_paint += s->ids[0][i] == FKST_WALL || s->ids[FKST_CELLS - 1][i] == FKST_WALL || s->ids[i][0] == FKST_WALL || s->ids[i][FKST_CELLS - 1] == FKST_WALL;
        }
        if (edge_paint > 0) {
            issue(c, FKST_ISSUE_INFO, -1, -1, -1, "Walls on the border ring are not needed: units never stand on the outer ring of cells.");
        }
    }
    /* the walk check (warnings): units walk in straight lines, the map camera, and (console) fights across walls */
    for (i = 0; i < FKST_BASES; i++) {
        for (j = i + 1; j < FKST_BASES; j++) {
            const FkstBase* a = &s->base[i];
            const FkstBase* b = &s->base[j];
            float dx, dz, len;
            int steps, k, wx = -1, wz = -1;

            if (!a->used || !b->used) {
                continue;
            }
            dx = b->x - a->x;
            dz = b->z - a->z;
            len = sqrtf(dx * dx + dz * dz);
            steps = (int)(len / 8.0f);
            for (k = 1; k < steps; k++) {
                int cx, cz;

                fkst_cell_of(a->x + dx * (float)k / (float)steps, a->z + dz * (float)k / (float)steps, &cx, &cz);
                if (s->ids[cz][cx] == FKST_WALL) {
                    wx = cx;
                    wz = cz;
                    break;
                }
            }
            if (wx >= 0) {
                issue(c, FKST_ISSUE_WARN, i, wx, wz,
                      "Bases %d and %d: the straight line between them crosses a wall at cell (%d, %d). Units walk straight, so a team sent "
                      "from one to the other stops at the wall: leave a gate on that line.", i, j, wx, wz);
            }
        }
    }
    {
        int high = 0, hx = 0, hz = 0;
        float top = FKST_HIGH_WARN;

        for (z = 0; z < FKST_VERTS; z++) {
            for (x = 0; x < FKST_VERTS; x++) {
                if (s->h[z][x] > FKST_HIGH_WARN) {
                    high++;
                    if (s->h[z][x] > top) {
                        top = s->h[z][x];
                        hx = x;
                        hz = z;
                    }
                }
            }
        }
        if (high > 0) {
            issue(c, FKST_ISSUE_WARN, -1, hx < FKST_CELLS ? hx : FKST_CELLS - 1, hz < FKST_CELLS ? hz : FKST_CELLS - 1,
                  "%d point%s higher than %.0f (the highest %.0f, at vertex %d, %d): the map camera ends up inside hills that tall.", high,
                  high == 1 ? " is" : "s are", FKST_HIGH_WARN, top, hx, hz);
        }
    }
    if (console) {
        /* two teams pressed against the two faces of a wall can touch through it (their radii reach 110 units each); the battle takes
         * the point between them, which can be a wall cell: the original game crashes there (the PC game moves the point off the wall) */
        static const int dir[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
        int places = 0, fx = -1, fz = -1, d, k;

        for (z = 1; z < FKST_CELLS - 1; z++) {
            for (x = 1; x < FKST_CELLS - 1; x++) {
                int hit = 0;

                if (s->ids[z][x] == FKST_WALL || c->reach[z][x] != 1) {
                    continue;
                }
                for (d = 0; d < 8 && !hit; d++) {
                    float step = dir[d][0] != 0 && dir[d][1] != 0 ? FKST_CELL * 1.41421356f : FKST_CELL;

                    for (k = 1; k < 8; k++) {
                        int nx = x + dir[d][0] * k, nz = z + dir[d][1] * k;

                        if (nx < 1 || nz < 1 || nx >= FKST_CELLS - 1 || nz >= FKST_CELLS - 1) {
                            break;
                        }
                        if (s->ids[nz][nx] == FKST_WALL) {
                            continue;
                        }
                        if (k >= 2 && (float)k * step <= FKST_TOUCH_ACROSS) {
                            hit = 1;
                        }
                        break;
                    }
                }
                if (hit) {
                    if (places++ == 0) {
                        fx = x;
                        fz = z;
                    }
                }
            }
        }
        if (places > 0) {
            issue(c, FKST_ISSUE_WARN, -1, fx, fz,
                  "%d open cell%s within %.0f units of open ground across a wall: on the console the original game crashes when a fight starts "
                  "between teams on the two sides (the battle takes the point between them, a wall cell). Walls thicker than %.0f units "
                  "avoid it; the PC game is safe at any thickness.", places, places == 1 ? " lies" : "s lie", FKST_TOUCH_ACROSS,
                  FKST_TOUCH_ACROSS);
        }
    }
    fkst_curve_check(s, c);
    (void)j;
}

void fkst_check_add(FkstCheck* c, int level, int base, int cx, int cz, const char* fmt, ...)
{
    va_list ap;
    char t[400];

    va_start(ap, fmt);
    vsnprintf(t, sizeof(t), fmt, ap);
    va_end(ap);
    issue(c, level, base, cx, cz, "%s", t);
}

/* ---- buffers --------------------------------------------------------------------------------------------------------------- */

static void buf_put(FkstBuf* b, const void* p, size_t n)
{
    if (b->n + n > b->cap) {
        size_t c = b->cap ? b->cap : 4096;

        while (c < b->n + n) {
            c *= 2;
        }
        b->p = (uint8_t*)realloc(b->p, c);
        if (b->p == NULL) {
            abort();
        }
        b->cap = c;
    }
    memcpy(b->p + b->n, p, n);
    b->n += n;
}

static void buf_printf(FkstBuf* b, const char* fmt, ...)
{
    char tmp[2048];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) {
        buf_put(b, tmp, (size_t)(n < (int)sizeof(tmp) ? n : (int)sizeof(tmp) - 1));
    }
}

void fkst_buf_free(FkstBuf* b)
{
    free(b->p);
    memset(b, 0, sizeof(*b));
}

static void be32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t rd32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* ---- the terrain file ------------------------------------------------------------------------------------------------------ */

void fkst_terrain_file(const FkstStage* s, uint8_t out[FKST_TERRAIN_SIZE])
{
    int x, z;
    uint8_t* p = out;

    memset(out, 0, FKST_TERRAIN_SIZE);
    for (z = 0; z < FKST_VERTS; z++) {
        for (x = 0; x < FKST_VERTS; x++) {
            uint32_t u;

            memcpy(&u, &s->h[z][x], 4);
            be32(p, u);
            p += 4;
        }
    }
    memcpy(out + 0x8164, s->ids, sizeof(s->ids));
}

int fkst_terrain_read(FkstStage* s, const uint8_t* data, size_t n)
{
    int x, z;

    if (n != FKST_TERRAIN_SIZE) {
        return 0;
    }
    for (z = 0; z < FKST_VERTS; z++) {
        for (x = 0; x < FKST_VERTS; x++) {
            uint32_t u = rd32(data + 4 * (z * FKST_VERTS + x));
            float f;

            memcpy(&f, &u, 4);
            s->h[z][x] = f == f ? f : 0.0f;
        }
    }
    memcpy(s->ids, data + 0x8164, sizeof(s->ids));
    return 1;
}

/* ---- missions --------------------------------------------------------------------------------------------------------------- */

static const int k_mission_counts[3] = { 23, 22, 11 };

int fkst_parse_mission(const char* t)
{
    const char* letters = "ysj";
    const char* p;
    int n;

    if (t == NULL || strlen(t) != 3 || (p = strchr(letters, tolower((unsigned char)t[0]))) == NULL || !isdigit((unsigned char)t[1]) ||
        !isdigit((unsigned char)t[2])) {
        return -1;
    }
    n = (t[1] - '0') * 10 + (t[2] - '0');
    if (n < 1 || n > k_mission_counts[p - letters]) {
        return -1;
    }
    return (int)(p - letters) * 100 + n - 1;
}

void fkst_mission_name(int m, char out[8])
{
    if (m < 0) {
        snprintf(out, 8, "none");
        return;
    }
    snprintf(out, 8, "%c%02d", "ysj"[(m / 100) % 3], m % 100 + 1);
}

/* ---- the stage entry ------------------------------------------------------------------------------------------------------- */

int fkst_fort_for(const FkstStage* s, int base)
{
    const FkstPiece* p = &s->piece[10 + base];

    if (p->kind == FKST_PIECE_GEN && p->gen != FKST_GEN_FORT_AUTO) {
        return p->gen;
    }
    return s->base[base].radius >= 12 ? FKST_GEN_FORT_LARGE : FKST_GEN_FORT_SMALL;
}

static void toml_str(FkstBuf* b, const char* s)
{
    buf_put(b, "\"", 1);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') {
            buf_put(b, "\\", 1);
        }
        if ((unsigned char)*s < 0x20) {
            continue;
        }
        buf_put(b, s, 1);
    }
    buf_put(b, "\"", 1);
}

static const char* k_piece_job[FKST_PIECES] = {
    "the surf",    "the sea", "the river's ripples", "the sea's lower layer", "the river's water", "the ground", "the forests", "scenery", "scenery", "the sky",
    "base 0",      "base 1",  "base 2",  "base 3",  "base 4",  "base 5",  "base 6",  "base 7",  "unused",  "the map's pointer",
};

/* the entry; `res` are the pieces as the mod writes them (fkst_vg_piece), `pp` their files, `vgen` 1 for a vanilla-style piece */
static void toml_write(const FkstStage* s, const FkstStage* eff, const FkstPiece* res, const char* const pp[FKST_PIECES], const int* vgen,
                       FkstBuf* b)
{
    int i;
    const int van = s->vanilla >= 0;

    buf_printf(b, "# A map stage made with the Falsebound Kingdom Toolkit.\n\n[new_stage.%d]\n", s->id);
    if (van) {
        buf_printf(b, "vanilla = %d                            # starts as stage %d: its terrain, bases, texts and pieces, read from the disc\n",
                   s->vanilla, s->vanilla);
    } else if (s->donor >= 0) {
        buf_printf(b, "donor = %d                              # the lights and fog of the three times of day come from stage %d\n", s->donor, s->donor);
    }
    for (i = 0; i < FKST_PIECES; i++) {
        const FkstPiece* p = &res[i];

        if (p->kind == FKST_PIECE_REF && p->ref[0]) {
            buf_printf(b, "scenery.%d = ", i);
            toml_str(b, p->ref);
            buf_printf(b, "   # %s, read from the disc\n", k_piece_job[i]);
        } else if (pp != NULL && pp[i] != NULL) {
            buf_printf(b, "scenery.%d = ", i);
            toml_str(b, pp[i]);
            buf_printf(b, "   # %s\n", k_piece_job[i]);
        }
    }
    for (i = 0; i < FKST_PIECES; i++) {
        int k;

        if (s->place_set[i]) {
            for (k = 0; k < 3; k++) {
                buf_printf(b, "place.%d.pos.%d = %d\n", i, k, s->place_pos[i][k]);
            }
            for (k = 0; k < 3; k++) {
                buf_printf(b, "place.%d.rot_deg.%d = %d\n", i, k, s->place_rot[i][k]);
            }
        } else if (!van && vgen != NULL && vgen[i] && i <= 8) {
            /* a vanilla-style piece stands where the game's stages put theirs: at the middle, unturned */
            for (k = 0; k < 3; k++) {
                buf_printf(b, "place.%d.pos.%d = 0\n", i, k);
            }
            for (k = 0; k < 3; k++) {
                buf_printf(b, "place.%d.rot_deg.%d = 0\n", i, k);
            }
        }
        if (!van && vgen != NULL && vgen[i] && i <= 8) {
            buf_printf(b, "place.%d.flags_e = 43                  # shown at every time of day, with fog\nplace.%d.flags_f = 192\n", i, i);
            for (k = 0; k < 3; k++) {
                buf_printf(b, "place.%d.joint_mask.%d = 0\n", i, k);
            }
        }
    }
    if (!van && pp != NULL && pp[9] != NULL && s->piece[9].kind == FKST_PIECE_GEN) {
        buf_printf(b, "place.9.flags_f = 0                    # the generated sky takes no fog\n");
    }
    if (!van && res[19].kind != FKST_PIECE_NONE) {
        buf_printf(b, "place.19.flags_e = 0                   # the pointer: the map shows and moves it itself\nplace.19.flags_f = 0\n");
    }
    for (i = 0; i < FKST_BASES; i++) {
        const FkstBase* bs = &s->base[i];
        float y = fkst_height_at(eff, bs->x, bs->z);
        int changed = !van || fkst_base_changed(s, i);

        if (van && !changed && bs->used) {
            /* the game's base, unmoved: its height follows the patched heights */
            FkstStage* r = (FkstStage*)malloc(sizeof(FkstStage));

            memcpy(r->h, s->rh, sizeof(r->h));
            if (fabsf(fkst_height_at(r, bs->x, bs->z) - y) > 0.01f) {
                buf_printf(b, "base.%d.y = %.2f\n", i, y);
            }
            free(r);
        }
        if (changed && !bs->used) {
            buf_printf(b, "base.%d.type = 255                      # no base %d\n", i, i);
            continue;
        }
        if (changed) {
            buf_printf(b, "base.%d.x = %.2f\nbase.%d.z = %.2f\nbase.%d.y = %.2f\nbase.%d.radius = %d\nbase.%d.type = %d\nbase.%d.heading = %d\n", i,
                       bs->x / 2.0f, i, bs->z / 2.0f, i, y, i, bs->radius, i, bs->type, i, bs->heading);
        }
        if (FKST_BASE_TEXTS && bs->used && bs->name[0]) {
            buf_printf(b, "base.%d.name = ", i);
            toml_str(b, bs->name);
            buf_put(b, "\n", 1);
        }
        if (FKST_BASE_TEXTS && bs->used && bs->desc[0]) {
            buf_printf(b, "base.%d.desc = ", i);
            toml_str(b, bs->desc);
            buf_put(b, "\n", 1);
        }
    }
    if (van && s->have_retail) {
        FkstBuf pc = { 0 }, ph = { 0 };
        int nc = fkst_patch_cells(s, eff->ids, &pc), nh = fkst_patch_heights(s, &ph);

        if (nc > 0) {
            buf_printf(b, "terrain.cells = ");
            buf_put(b, pc.p, pc.n);
            buf_printf(b, "   # [row, column, id] or [row0, column0, row1, column1, id]\n");
        }
        if (nh > 0) {
            buf_printf(b, "terrain.heights = ");
            buf_put(b, ph.p, ph.n);
            buf_printf(b, "   # grid points, world units\n");
        }
        fkst_buf_free(&pc);
        fkst_buf_free(&ph);
    }
    if (s->mission >= 0) {
        char m[8];

        fkst_mission_name(s->mission, m);
        buf_printf(b, "\n[mission.%d.%d]\nstage = %d                             # %s is played on this map\n", s->mission / 100, s->mission % 100, s->id, m);
    }
}

void fkst_toml(const FkstStage* s, const char* const piece_path[FKST_PIECES], FkstBuf* b)
{
    toml_write(s, s, s->piece, piece_path, NULL, b);
}

/* ---- the mod folder's files ------------------------------------------------------------------------------------------------ */

static void out_add(FkstOutput* o, const char* path, uint8_t* data, size_t n)
{
    o->f = (FkstFile*)realloc(o->f, sizeof(FkstFile) * (size_t)(o->n + 1));
    if (o->f == NULL) {
        abort();
    }
    snprintf(o->f[o->n].path, sizeof(o->f[o->n].path), "%s", path);
    o->f[o->n].data = data;
    o->f[o->n].size = n;
    o->n++;
}

void fkst_output_free(FkstOutput* o)
{
    int i;

    for (i = 0; i < o->n; i++) {
        free(o->f[i].data);
    }
    free(o->f);
    memset(o, 0, sizeof(*o));
}

static const char* base_name_of(const char* p)
{
    const char* b = p;

    for (; *p; p++) {
        if (*p == '/' || *p == '\\') {
            b = p + 1;
        }
    }
    return b;
}

static const char* k_gen_file[FKST_GEN_COUNT] = { "ground_coloured.dat", "sky_generated.dat", "fort.dat", "fort_large.dat", "fort_small.dat",
                                                  "ground.dat",          "forest.dat",        "river.dat", "river_body.dat", "sea.dat",
                                                  "sea_lower.dat",       "surf.dat",          "building.dat" };

int fkst_build(const FkstStage* s, FkstReadFile read_file, FkstOutput* o, char* why, size_t why_size)
{
    return fkst_build_vg(s, s, read_file, NULL, o, why, why_size);
}

static int build_vg(const FkstStage* s, const FkstStage* eff, FkstReadFile read_file, FkstVg* vg, const FkstCoastOut* co,
                    const FkstBridgeModel* bm, FkstOutput* o, char* why, size_t why_size);

/* The mod folder of a stage with its automatic beach and bridges: the pieces, the terrain file, the minimap and the patch are made from
 * the painted terrain with the derived cells (fkst_coast.h), and the bridges go into the entry as the stage's props. */
int fkst_build_vg(const FkstStage* s, const FkstStage* eff, FkstReadFile read_file, FkstVg* vg, FkstOutput* o, char* why, size_t why_size)
{
    FkstCoastOut* co;
    FkstBridgeModel bm;
    FkstStage *ds, *de;
    int r;

    if (eff == NULL) {
        eff = s;
    }
    if (!fkst_coast_any(s)) {
        return build_vg(s, eff, read_file, vg, NULL, NULL, o, why, why_size);
    }
    co = (FkstCoastOut*)malloc(sizeof(FkstCoastOut));
    if (co == NULL) {
        snprintf(why, why_size, "out of memory");
        return 0;
    }
    fkst_coast_bridge_model(vg, &bm);
    fkst_coast_derive(s, &bm, co);
    ds = fkst_coast_stage(s, co);
    de = fkst_coast_stage(eff, co);
    r = build_vg(ds != NULL ? ds : s, de != NULL ? de : eff, read_file, vg, co, &bm, o, why, why_size);
    free(ds);
    free(de);
    free(co);
    return r;
}

static int build_vg(const FkstStage* s, const FkstStage* eff, FkstReadFile read_file, FkstVg* vg, const FkstCoastOut* co,
                    const FkstBridgeModel* bm, FkstOutput* o, char* why, size_t why_size)
{
    char path[FKST_PIECES][160];
    const char* pp[FKST_PIECES];
    FkstPiece res[FKST_PIECES];
    int vgen[FKST_PIECES];
    char p[200];
    int i, j, gen_done[FKST_GEN_COUNT];
    size_t total = 0;
    FkstBuf t = { 0 };
    uint8_t* b;

    if (eff == NULL) {
        eff = s;
    }
    memset(o, 0, sizeof(*o));
    memset(gen_done, -1, sizeof(gen_done));
    memset(vgen, 0, sizeof(vgen));
    if (s->id < 23 || s->id > 28) {
        snprintf(why, why_size, "the stage id is %d; a new stage is 27 or 28, or one of the unused stages 23 to 26", s->id);
        return 0;
    }
    if (s->vanilla >= 0 && !s->have_retail) {
        snprintf(why, why_size, "the stage starts from stage %d, which is read from the disc: open the disc (fk_stage: --iso)", s->vanilla);
        return 0;
    }
    for (i = 0; i < FKST_PIECES; i++) {
        char ref[32];
        const FkstPiece* pc;

        if (vg != NULL) {
            fkst_vg_piece(vg, s, i, &res[i], ref);
        } else {
            res[i] = s->piece[i];
            if (res[i].kind == FKST_PIECE_VANILLA) {
                res[i].kind = FKST_PIECE_NONE;
            }
        }
        pc = &res[i];
        pp[i] = NULL;
        if (i >= 10 && i <= 17 && !s->base[i - 10].used) {
            res[i].kind = FKST_PIECE_NONE; /* a base model without its base is never shown */
            continue;
        }
        if (pc->kind == FKST_PIECE_GEN && FKST_GEN_IS_VANILLA(pc->gen)) {
            FkstBuf a = { 0 };

            if (pc->gen == FKST_GEN_BUILDING) {
                snprintf(why, why_size, "base %d's building is the game's, read from the disc: open the disc (fk_stage: --iso)", i - 10);
                fkst_output_free(o);
                return 0;
            }
            if (!fkst_vg_archive(vg, s, pc->gen, &a, why, why_size)) {
                fkst_output_free(o);
                return 0;
            }
            if (a.n == 0) {
                res[i].kind = FKST_PIECE_NONE; /* nothing to cover (no river cells...) */
                continue;
            }
            snprintf(path[i], sizeof(path[i]), "stage%d/%s", s->id, k_gen_file[pc->gen]);
            pp[i] = path[i];
            vgen[i] = 1;
            total += (a.n + 31) & ~(size_t)31;
            out_add(o, path[i], a.p, a.n);
        } else if (pc->kind == FKST_PIECE_GEN) {
            int g = pc->gen == FKST_GEN_FORT_AUTO ? fkst_fort_for(s, i - 10) : pc->gen;
            FkstBuf a = { 0 };

            snprintf(path[i], sizeof(path[i]), "stage%d/%s", s->id, k_gen_file[g]);
            pp[i] = path[i];
            if (gen_done[g] >= 0) {
                continue; /* the same file serves several placements */
            }
            if (!fkst_gen_archive(s, g, &a)) {
                snprintf(why, why_size, "the %s could not be generated", k_gen_file[g]);
                fkst_output_free(o);
                return 0;
            }
            gen_done[g] = i;
            total += (a.n + 31) & ~(size_t)31;
            out_add(o, path[i], a.p, a.n);
        } else if (pc->kind == FKST_PIECE_FILE) {
            size_t n = 0;
            uint8_t* d = read_file != NULL && pc->path[0] ? read_file(pc->path, &n) : NULL;

            if (d == NULL || n < 0x20) {
                snprintf(why, why_size, "scenery piece %d (%s): the file %s %s", i, k_piece_job[i], pc->path[0] ? pc->path : "(none)",
                         d == NULL ? "cannot be read" : "is too small for a model archive");
                free(d);
                fkst_output_free(o);
                return 0;
            }
            if (rd32(d) > n || rd32(d) < 0x20) {
                snprintf(why, why_size, "scenery piece %d: %s is not a model archive (its size word does not fit the file)", i, pc->path);
                free(d);
                fkst_output_free(o);
                return 0;
            }
            snprintf(path[i], sizeof(path[i]), "stage%d/piece%02d_%s", s->id, i, base_name_of(pc->path));
            for (j = 0; path[i][j]; j++) {
                if (path[i][j] == ' ') {
                    path[i][j] = '_';
                }
            }
            pp[i] = path[i];
            total += (n + 31) & ~(size_t)31;
            out_add(o, path[i], d, n);
        }
    }
    if (total > FKST_SCENE_MAX) {
        snprintf(why, why_size, "the scenery pieces take %zu bytes; the stage's scenery archive is read whole into 0x%X (%u) bytes", total, FKST_SCENE_MAX,
                 FKST_SCENE_MAX);
        fkst_output_free(o);
        return 0;
    }
    if (s->vanilla < 0) {
        b = (uint8_t*)malloc(FKST_TERRAIN_SIZE);
        fkst_terrain_file(eff, b);
        snprintf(p, sizeof(p), "files/map%03d_map_%03d.dat", s->id, s->id);
        out_add(o, p, b, FKST_TERRAIN_SIZE);
        b = (uint8_t*)calloc(1, FKST_WORLD_SIZE);
        snprintf(p, sizeof(p), "files/MAP%03dW.DAT", s->id);
        out_add(o, p, b, FKST_WORLD_SIZE);
    }
    if (s->vanilla < 0 || fkst_vg_own_minimap(eff)) {
        b = (uint8_t*)malloc(FKST_MINIMAP_SIZE);
        if (vg != NULL) {
            fkst_vg_minimap(vg, eff, b);
        } else {
            fkst_minimap(eff, b);
        }
        snprintf(p, sizeof(p), "files/Texture/MINIMAP.MRG/%03d.tpl", s->id);
        out_add(o, p, b, FKST_MINIMAP_SIZE);
    }
    toml_write(s, eff, res, pp, vgen, &t);
    if (co != NULL && bm != NULL) {
        /* the bridges, as the stage's props: in placement 8 (the game's bridges') when it is free */
        fkst_coast_props_toml(s, co, bm, res[8].kind == FKST_PIECE_NONE && s->vanilla < 0 ? 8 : -1, &t);
    }
    snprintf(o->toml_name, sizeof(o->toml_name), "data/stage%d.toml", s->id);
    out_add(o, o->toml_name, t.p, t.n);
    return 1;
}

void fkst_bundle(const FkstOutput* o, FkstBuf* b)
{
    uint8_t h[8];
    int i;

    memcpy(h, "FKMB", 4);
    be32(h + 4, (uint32_t)o->n);
    buf_put(b, h, 8);
    for (i = 0; i < o->n; i++) {
        uint16_t l = (uint16_t)strlen(o->f[i].path);
        uint8_t t[4];

        t[0] = (uint8_t)(l >> 8);
        t[1] = (uint8_t)l;
        buf_put(b, t, 2);
        buf_put(b, o->f[i].path, l);
        be32(t, (uint32_t)o->f[i].size);
        buf_put(b, t, 4);
        buf_put(b, o->f[i].data, o->f[i].size);
    }
}

static void make_dirs_for(const char* file)
{
    char d[1200];
    size_t i;

    snprintf(d, sizeof(d), "%s", file);
    for (i = 1; d[i]; i++) {
        if (d[i] == '/' || d[i] == '\\') {
            char c = d[i];

            d[i] = 0;
#ifdef _WIN32
            {
                wchar_t w[1200];

                if (MultiByteToWideChar(CP_UTF8, 0, d, -1, w, 1200) > 0) {
                    CreateDirectoryW(w, NULL);
                }
            }
#else
            mkdir(d, 0777);
#endif
            d[i] = c;
        }
    }
}

static FILE* open_utf8(const char* path, const char* mode)
{
#ifdef _WIN32
    wchar_t w[1200], m[8];

    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1200) <= 0 || MultiByteToWideChar(CP_UTF8, 0, mode, -1, m, 8) <= 0) {
        return NULL;
    }
    return _wfopen(w, m);
#else
    return fopen(path, mode);
#endif
}

int fkst_write_dir(const FkstOutput* o, const char* dir, char* why, size_t why_size)
{
    int i;

    for (i = 0; i < o->n; i++) {
        char p[1200];
        FILE* f;

        snprintf(p, sizeof(p), "%s/%s", dir, o->f[i].path);
        make_dirs_for(p);
        f = open_utf8(p, "wb");
        if (f == NULL || fwrite(o->f[i].data, 1, o->f[i].size, f) != o->f[i].size) {
            if (f) {
                fclose(f);
            }
            snprintf(why, why_size, "%s could not be written", p);
            return 0;
        }
        fclose(f);
    }
    return 1;
}

/* ---- the project file ------------------------------------------------------------------------------------------------------- */

static const char* k_kind_name[5] = { "none", "generated", "file", "reference", "vanilla" };
static const char* k_gen_name[FKST_GEN_COUNT] = { "ground", "sky", "fort", "fort_large", "fort_small", "vground", "vforest", "vriver", "vriver2", "vsea", "vsea2", "vsurf", "building" };

static void text_str(FkstBuf* b, const char* key, const char* v)
{
    buf_printf(b, "%s = ", key);
    toml_str(b, v);
    buf_put(b, "\n", 1);
}

void fkst_save_text(const FkstStage* s, FkstBuf* b)
{
    int i, x, z;

    buf_printf(b, "# Falsebound Kingdom Toolkit stage project\nformat = 1\nid = %d\ndonor = %d\n", s->id, s->donor);
    text_str(b, "name", s->name);
    if (s->mission >= 0) {
        char m[8];

        fkst_mission_name(s->mission, m);
        text_str(b, "mission", m);
    }
    buf_printf(b, "seed = %d\ntiles = %d\nminimap = %d\noverview = %d\n", s->seed, s->tiles, s->minimap_mode, s->overview_mode);
    if (s->vanilla >= 0) {
        buf_printf(b, "vanilla = %d\n", s->vanilla);
    }
    for (i = 0; i < FKST_BASES; i++) {
        const FkstBase* bs = &s->base[i];

        if (s->vanilla >= 0 && s->have_retail && !fkst_base_changed(s, i) && !bs->name[0] && !bs->desc[0]) {
            continue; /* the game stage's base, unchanged */
        }
        buf_printf(b, "\n[base.%d]\nused = %d\nx = %.3f\nz = %.3f\nradius = %d\ntype = %d\nheading = %d\n", i, bs->used, bs->x, bs->z, bs->radius, bs->type,
                   bs->heading);
        if (bs->name[0]) {
            text_str(b, "name", bs->name);
        }
        if (bs->desc[0]) {
            text_str(b, "desc", bs->desc);
        }
    }
    for (i = 0; i < FKST_PIECES; i++) {
        const FkstPiece* p = &s->piece[i];

        if (p->kind == FKST_PIECE_NONE) {
            continue;
        }
        buf_printf(b, "\n[piece.%d]\nkind = %s\n", i, k_kind_name[p->kind]);
        if (p->kind == FKST_PIECE_GEN) {
            buf_printf(b, "gen = %s\n", k_gen_name[p->gen]);
        } else if (p->kind == FKST_PIECE_FILE) {
            text_str(b, "path", p->path);
        } else if (p->kind == FKST_PIECE_REF) {
            text_str(b, "ref", p->ref);
        }
    }
    for (i = 0; i < FKST_PIECES; i++) {
        if (s->place_set[i]) {
            buf_printf(b, "\n[place.%d]\npos = %d %d %d\nrot = %d %d %d\n", i, s->place_pos[i][0], s->place_pos[i][1], s->place_pos[i][2],
                       s->place_rot[i][0], s->place_rot[i][1], s->place_rot[i][2]);
        }
    }
    {
        int any = 0;

        for (i = 0; i < 256; i++) {
            if (s->look[i] != 0xFF) {
                buf_printf(b, "%s%d = %d\n", any++ ? "" : "\n[look]\n# the ground look of a terrain id the tile set has no square for\n", i, s->look[i]);
            }
        }
        any = 0;
        for (z = 0; z < FKST_CELLS; z++) {
            for (x = 0; x < FKST_CELLS; x++) {
                if (s->tile_ov[z][x]) {
                    buf_printf(b, "%scell = %d %d %d %d\n", any++ ? "" : "\n[tiles]\n# tiles picked by hand: row, column, square, orientation\n", z, x,
                               (s->tile_ov[z][x] - 1) / 8, (s->tile_ov[z][x] - 1) % 8);
                }
            }
        }
    }
    for (i = 0; i < s->n_curves; i++) {
        const FkstCurve* c = &s->curve[i];
        int k;

        if (i == 0) {
            buf_printf(b, "\n# curves (roads, rivers, coasts): points are column,row in cells, 0 to 90 across the map\n");
        }
        buf_printf(b, "\n[curve.%d]\nkind = %s\n", i, fkst_curve_kind_name(c->kind));
        if (c->kind == FKST_CURVE_COAST) {
            buf_printf(b, "land = %d\n", c->land);
        } else {
            buf_printf(b, "width = %.3g\n", c->width);
        }
        buf_printf(b, "points =");
        for (k = 0; k < c->n; k++) {
            buf_printf(b, " %.3f,%.3f", c->p[k][0], c->p[k][1]);
        }
        buf_put(b, "\n", 1);
    }
    fkst_coast_save(s, b);
    if (s->vanilla >= 0 && s->have_retail) {
        /* a vanilla start keeps only its changes: the game stage's terrain is read from the disc when the project opens */
        buf_printf(b, "\n[terrain]\n# the changes to stage %d's terrain: cell = row column id, height = row column world units\n", s->vanilla);
        for (z = 0; z < FKST_CELLS; z++) {
            for (x = 0; x < FKST_CELLS; x++) {
                if (fkst_hand_id(s, x, z) != s->rids[z][x]) {
                    buf_printf(b, "cell = %d %d %d\n", z, x, fkst_hand_id(s, x, z)); /* the painted cells: the curves' follow from them */
                }
            }
        }
        for (z = 0; z < FKST_VERTS; z++) {
            for (x = 0; x < FKST_VERTS; x++) {
                if (s->h[z][x] != s->rh[z][x]) {
                    buf_printf(b, "height = %d %d %.9g\n", z, x, s->h[z][x]);
                }
            }
        }
        return;
    }

    buf_printf(b, "\n[terrain]\n# 90 rows of 90 terrain ids (hex), north (z = -1440) first\n");
    for (z = 0; z < FKST_CELLS; z++) {
        buf_printf(b, "ids = ");
        for (x = 0; x < FKST_CELLS; x++) {
            buf_printf(b, "%02x", fkst_hand_id(s, x, z)); /* the painted cells: the curves' cells follow from the curves */
        }
        buf_put(b, "\n", 1);
    }
    buf_printf(b, "# 91 rows of 91 vertex heights (world units)\n");
    for (z = 0; z < FKST_VERTS; z++) {
        buf_printf(b, "heights =");
        for (x = 0; x < FKST_VERTS; x++) {
            buf_printf(b, " %.6g", s->h[z][x]);
        }
        buf_put(b, "\n", 1);
    }
}

static int find_index(const char* const* names, int n, const char* v)
{
    int i;

    for (i = 0; i < n; i++) {
        if (strcmp(names[i], v) == 0) {
            return i;
        }
    }
    return -1;
}

static void unquote(char* v)
{
    size_t n = strlen(v), i, o = 0;

    if (n >= 2 && v[0] == '"' && v[n - 1] == '"') {
        for (i = 1; i + 1 < n; i++) {
            if (v[i] == '\\' && i + 2 < n) {
                i++;
            }
            v[o++] = v[i];
        }
        v[o] = 0;
    }
}

int fkst_load_text(FkstStage* s, const char* text, size_t n, char* why, size_t why_size)
{
    char sect[32] = "";
    int idx = -1, line = 0, idrow = 0, hrow = 0, ok = 1, have_tiles = 0, patch_lines = 0;
    size_t pos = 0;
    char* buf = (char*)malloc(n + 1);
    char* ln;
    char* next;

    fkst_init_blank(s, 27);
    memset(s->piece, 0, sizeof(s->piece));
    s->coast.beach = s->coast.bridges = 0; /* projects of earlier versions: neither (a [coast] section sets them) */
    memcpy(buf, text, n);
    buf[n] = 0;
    (void)pos;
    for (ln = buf; ln != NULL && ok; ln = next) {
        char* k = ln;
        char* v;
        char* e;

        next = strchr(ln, '\n');
        if (next != NULL) {
            *next++ = 0;
        }
        line++;
        while (*k == ' ' || *k == '\t') {
            k++;
        }
        e = k + strlen(k);
        while (e > k && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) {
            *--e = 0;
        }
        if (*k == 0 || *k == '#') {
            continue;
        }
        if (*k == '[') {
            char* d;

            snprintf(sect, sizeof(sect), "%s", k + 1);
            if ((d = strchr(sect, ']')) != NULL) {
                *d = 0;
            }
            idx = -1;
            if ((d = strchr(sect, '.')) != NULL) {
                *d = 0;
                idx = atoi(d + 1);
            }
            if (strcmp(sect, "curve") == 0) {
                if (idx < 0 || idx >= FKST_CURVES) {
                    snprintf(why, why_size, "line %d: [curve.%d]: curves are numbered 0 to %d", line, idx, FKST_CURVES - 1);
                    ok = 0;
                } else if (idx >= s->n_curves) {
                    s->n_curves = idx + 1;
                }
                continue;
            }
            if ((strcmp(sect, "base") == 0 && (idx < 0 || idx >= FKST_BASES)) ||
                ((strcmp(sect, "piece") == 0 || strcmp(sect, "place") == 0) && (idx < 0 || idx >= FKST_PIECES))) {
                snprintf(why, why_size, "line %d: [%s.%d] is out of range", line, sect, idx);
                ok = 0;
            }
            continue;
        }
        v = strchr(k, '=');
        if (v == NULL) {
            snprintf(why, why_size, "line %d: \"key = value\" expected", line);
            ok = 0;
            break;
        }
        *v++ = 0;
        e = v - 1;
        while (e > k && (e[-1] == ' ' || e[-1] == '\t')) {
            *--e = 0;
        }
        while (*v == ' ' || *v == '\t') {
            v++;
        }
        if (sect[0] == 0) {
            if (strcmp(k, "id") == 0) {
                s->id = atoi(v);
            } else if (strcmp(k, "donor") == 0) {
                s->donor = atoi(v);
            } else if (strcmp(k, "name") == 0) {
                unquote(v);
                snprintf(s->name, sizeof(s->name), "%s", v);
            } else if (strcmp(k, "mission") == 0) {
                unquote(v);
                s->mission = fkst_parse_mission(v);
            } else if (strcmp(k, "trees") == 0) {
                s->trees = atoi(v);
            } else if (strcmp(k, "seed") == 0) {
                s->seed = atoi(v);
            } else if (strcmp(k, "tiles") == 0) {
                s->tiles = atoi(v);
                have_tiles = 1;
            } else if (strcmp(k, "vanilla") == 0) {
                s->vanilla = atoi(v);
            } else if (strcmp(k, "minimap") == 0) {
                s->minimap_mode = atoi(v);
            } else if (strcmp(k, "overview") == 0) {
                s->overview_mode = atoi(v);
            }
        } else if (strcmp(sect, "curve") == 0) {
            FkstCurve* c = &s->curve[idx];

            unquote(v);
            if (strcmp(k, "kind") == 0) {
                c->kind = strcmp(v, "road") == 0 ? FKST_CURVE_ROAD : strcmp(v, "river") == 0 ? FKST_CURVE_RIVER : strcmp(v, "coast") == 0 ? FKST_CURVE_COAST : -1;
                if (c->kind < 0) {
                    snprintf(why, why_size, "line %d: curve kind \"%s\" (road, river, coast)", line, v);
                    ok = 0;
                }
            } else if (strcmp(k, "width") == 0) {
                c->width = (float)atof(v);
            } else if (strcmp(k, "land") == 0) {
                c->land = atoi(v) != 0;
            } else if (strcmp(k, "points") == 0) {
                char* q = v;

                c->n = 0;
                while (*q) {
                    char* end;
                    float px = strtof(q, &end), pz;

                    if (end == q) {
                        break;
                    }
                    q = end;
                    while (*q == ',' || *q == ' ') {
                        q++;
                    }
                    pz = strtof(q, &end);
                    if (end == q || c->n >= FKST_CURVE_POINTS) {
                        snprintf(why, why_size, "line %d: points = column,row pairs, at most %d", line, FKST_CURVE_POINTS);
                        ok = 0;
                        break;
                    }
                    q = end;
                    while (*q == ' ' || *q == '\t') {
                        q++;
                    }
                    c->p[c->n][0] = px, c->p[c->n][1] = pz;
                    c->n++;
                }
            }
        } else if (strcmp(sect, "coast") == 0) {
            fkst_coast_load(s, k, v);
        } else if (strcmp(sect, "look") == 0) {
            int id = atoi(k), m = atoi(v);

            if (id >= 0 && id < 256 && m >= 0 && m < 256) {
                s->look[id] = (uint8_t)m;
            }
        } else if (strcmp(sect, "tiles") == 0) {
            int r, c, sq, o;

            if (strcmp(k, "cell") == 0 && sscanf(v, "%d %d %d %d", &r, &c, &sq, &o) == 4 && r >= 0 && r < FKST_CELLS && c >= 0 && c < FKST_CELLS && sq >= 0 &&
                sq < 64 && o >= 0 && o < 8) {
                s->tile_ov[r][c] = (uint16_t)(1 + sq * 8 + o);
            }
        } else if (strcmp(sect, "terrain") == 0 && (strcmp(k, "cell") == 0 || strcmp(k, "height") == 0)) {
            int r, c;
            double val;

            if (sscanf(v, "%d %d %lf", &r, &c, &val) != 3 || r < 0 || c < 0 || r >= (k[0] == 'c' ? FKST_CELLS : FKST_VERTS) ||
                c >= (k[0] == 'c' ? FKST_CELLS : FKST_VERTS)) {
                snprintf(why, why_size, "line %d: %s = row column value", line, k);
                ok = 0;
                break;
            }
            if (k[0] == 'c') {
                s->ids[r][c] = (uint8_t)val;
                s->pend_c[r][c] = 1;
            } else {
                s->h[r][c] = clampf((float)val, FKST_HEIGHT_MIN, FKST_HEIGHT_MAX);
                s->pend_h[r][c] = 1;
            }
            patch_lines++;
        } else if (strcmp(sect, "base") == 0) {
            FkstBase* b = &s->base[idx];

            s->pend_b[idx] = 1;
            if (strcmp(k, "used") == 0) {
                b->used = atoi(v);
            } else if (strcmp(k, "x") == 0) {
                b->x = (float)atof(v);
            } else if (strcmp(k, "z") == 0) {
                b->z = (float)atof(v);
            } else if (strcmp(k, "radius") == 0) {
                b->radius = atoi(v);
            } else if (strcmp(k, "type") == 0) {
                b->type = atoi(v);
            } else if (strcmp(k, "heading") == 0) {
                b->heading = atoi(v);
            } else if (strcmp(k, "name") == 0) {
                unquote(v);
                snprintf(b->name, sizeof(b->name), "%s", v);
            } else if (strcmp(k, "desc") == 0) {
                unquote(v);
                snprintf(b->desc, sizeof(b->desc), "%s", v);
            }
        } else if (strcmp(sect, "place") == 0) {
            int* d = strcmp(k, "pos") == 0 ? s->place_pos[idx] : strcmp(k, "rot") == 0 ? s->place_rot[idx] : NULL;

            if (d != NULL) {
                if (sscanf(v, "%d %d %d", &d[0], &d[1], &d[2]) != 3) {
                    snprintf(why, why_size, "line %d: %s needs three whole numbers", line, k);
                    ok = 0;
                }
                s->place_set[idx] = 1;
            }
        } else if (strcmp(sect, "piece") == 0) {
            FkstPiece* p = &s->piece[idx];

            unquote(v);
            if (strcmp(k, "kind") == 0) {
                p->kind = find_index(k_kind_name, 5, v);
                if (p->kind < 0) {
                    snprintf(why, why_size, "line %d: piece kind \"%s\" (none, generated, file, reference)", line, v);
                    ok = 0;
                }
            } else if (strcmp(k, "gen") == 0) {
                p->gen = find_index(k_gen_name, FKST_GEN_COUNT, v);
                if (p->gen < 0) {
                    snprintf(why, why_size, "line %d: generated piece \"%s\" (ground, sky, fort, fort_large, fort_small)", line, v);
                    ok = 0;
                }
            } else if (strcmp(k, "path") == 0) {
                snprintf(p->path, sizeof(p->path), "%s", v);
            } else if (strcmp(k, "ref") == 0) {
                snprintf(p->ref, sizeof(p->ref), "%s", v);
            }
        } else if (strcmp(sect, "terrain") == 0) {
            if (strcmp(k, "ids") == 0) {
                int x;

                if (idrow >= FKST_CELLS || strlen(v) != 2 * FKST_CELLS) {
                    snprintf(why, why_size, "line %d: a row of terrain ids has 180 hex digits, and there are 90 rows", line);
                    ok = 0;
                    break;
                }
                for (x = 0; x < FKST_CELLS; x++) {
                    char hx[3] = { v[2 * x], v[2 * x + 1], 0 };

                    s->ids[idrow][x] = (uint8_t)strtoul(hx, NULL, 16);
                }
                idrow++;
            } else if (strcmp(k, "heights") == 0) {
                int x;
                char* q = v;

                if (hrow >= FKST_VERTS) {
                    snprintf(why, why_size, "line %d: more than 91 rows of heights", line);
                    ok = 0;
                    break;
                }
                for (x = 0; x < FKST_VERTS; x++) {
                    char* end;
                    double d = strtod(q, &end);

                    if (end == q) {
                        snprintf(why, why_size, "line %d: a row of heights has 91 numbers", line);
                        ok = 0;
                        break;
                    }
                    s->h[hrow][x] = clampf((float)d, FKST_HEIGHT_MIN, FKST_HEIGHT_MAX);
                    q = end;
                }
                hrow++;
            }
        }
    }
    free(buf);
    if (ok && s->vanilla >= 0) {
        if (s->vanilla > FKST_VANILLA_LAST) {
            snprintf(why, why_size, "vanilla = %d: a stage starts from a game stage 0 to 22", s->vanilla);
            ok = 0;
        }
        idrow = FKST_CELLS, hrow = FKST_VERTS; /* the rest of the terrain comes from the disc (fkst_vg_vanilla_resolve) */
    }
    (void)patch_lines;
    if (ok && (idrow != FKST_CELLS || hrow != FKST_VERTS)) {
        snprintf(why, why_size, "the terrain is incomplete (%d of 90 rows of ids, %d of 91 rows of heights)", idrow, hrow);
        ok = 0;
    }
    if (ok && (s->id < 23 || s->id > 28)) {
        snprintf(why, why_size, "id = %d: a new stage is 23 to 28", s->id);
        ok = 0;
    }
    if (ok && (s->donor < -1 || s->donor > 26)) {
        snprintf(why, why_size, "donor = %d: a retail stage 0 to 26, or -1", s->donor);
        ok = 0;
    }
    if (!ok) {
        fkst_init_blank(s, 27);
        return 0;
    }
    if (s->vanilla < 0) {
        fkst_curves_apply(s); /* a vanilla start: once its terrain is read from the disc (fkst_vg_vanilla_resolve) */
    }
    if (!have_tiles) {
        s->tiles = s->donor >= 0 && s->donor <= FKST_VANILLA_LAST && s->donor != 16 && s->donor != 17 ? s->donor : 3;
    }
    if (s->tiles < 0 || s->tiles > FKST_VANILLA_LAST || s->tiles == 16 || s->tiles == 17) {
        s->tiles = 3;
    }
    /* projects of earlier versions: their generated looks become the game's own */
    {
        int i, replaced = 0, had_ground = 0;

        for (i = 0; i < FKST_PIECES; i++) {
            FkstPiece* p = &s->piece[i];

            if (p->kind != FKST_PIECE_GEN || FKST_GEN_IS_VANILLA(p->gen)) {
                continue;
            }
            replaced++;
            if (p->gen == FKST_GEN_GROUND) {
                memset(p, 0, sizeof(*p));
                had_ground = 1;
            } else if (p->gen == FKST_GEN_SKY) {
                memset(p, 0, sizeof(*p));
                p->kind = FKST_PIECE_REF;
                snprintf(p->ref, sizeof(p->ref), "local:%d:9", s->tiles);
            } else {
                p->gen = FKST_GEN_BUILDING;
            }
        }
        if (had_ground) {
            static const int roles[7][2] = { { 5, FKST_GEN_VGROUND }, { 6, FKST_GEN_VFOREST }, { 2, FKST_GEN_VRIVER }, { 4, FKST_GEN_VRIVER2 },
                                             { 1, FKST_GEN_VSEA },    { 3, FKST_GEN_VSEA2 },   { 0, FKST_GEN_VSURF } };

            for (i = 0; i < 7; i++) {
                FkstPiece* p = &s->piece[roles[i][0]];

                if (p->kind == FKST_PIECE_NONE) {
                    p->kind = FKST_PIECE_GEN;
                    p->gen = roles[i][1];
                }
            }
        }
        if (replaced) {
            snprintf(why, why_size,
                     "%d generated piece%s of an earlier version became the game's own: the ground made from stage %d's tiles with the game's forest, "
                     "river and sea, the sky by reference, the game's buildings at the bases.",
                     replaced, replaced == 1 ? "" : "s", s->tiles);
            return 2;
        }
    }
    return 1;
}
