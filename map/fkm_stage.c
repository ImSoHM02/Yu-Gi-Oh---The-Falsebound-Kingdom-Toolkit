/* fkm: a map stage's terrain and bases (fkm.h). */
#define _CRT_SECURE_NO_WARNINGS
#include "fkm.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static float bef(const uint8_t* p)
{
    uint32_t u = be32(p);
    float f;

    memcpy(&f, &u, 4);
    return f;
}

static void put_bef(uint8_t* p, float f)
{
    uint32_t u;

    memcpy(&u, &f, 4);
    p[0] = (uint8_t)(u >> 24);
    p[1] = (uint8_t)(u >> 16);
    p[2] = (uint8_t)(u >> 8);
    p[3] = (uint8_t)u;
}

void fkm_stage_init(FkmStage* s, int id)
{
    int i;

    memset(s, 0, sizeof(*s));
    s->id = id;
    for (i = 0; i < FKM_BASES; i++) {
        s->base[i].type = 0xFF;
    }
}

void fkm_stage_height_range(FkmStage* s)
{
    int i;

    s->min_h = s->max_h = s->height[0];
    for (i = 1; i < FKM_VERTS * FKM_VERTS; i++) {
        float h = s->height[i];

        if (h == h) { /* NaN stays out of the range */
            if (h < s->min_h) {
                s->min_h = h;
            }
            if (h > s->max_h) {
                s->max_h = h;
            }
        }
    }
}

int fkm_terrain_parse(FkmStage* s, const uint8_t* dat, size_t n, char* why, size_t why_size)
{
    int i;

    if (dat == NULL || n != FKM_TERRAIN_SIZE) {
        if (why != NULL) {
            snprintf(why, why_size, "a terrain file has exactly %u bytes, this one %u", FKM_TERRAIN_SIZE, (unsigned)n);
        }
        return 0;
    }
    for (i = 0; i < FKM_VERTS * FKM_VERTS; i++) {
        s->height[i] = bef(dat + 4 * i);
    }
    memcpy(s->cell, dat + FKM_TERRAIN_IDS, FKM_CELLS * FKM_CELLS);
    fkm_stage_height_range(s);
    s->has_terrain = 1;
    return 1;
}

void fkm_terrain_write(const FkmStage* s, uint8_t out[FKM_TERRAIN_SIZE])
{
    int i;

    memset(out, 0, FKM_TERRAIN_SIZE);
    for (i = 0; i < FKM_VERTS * FKM_VERTS; i++) {
        put_bef(out + 4 * i, s->height[i]);
    }
    memcpy(out + FKM_TERRAIN_IDS, s->cell, FKM_CELLS * FKM_CELLS);
}

void fkm_terrain_name(int stage, char* out, size_t out_size)
{
    snprintf(out, out_size, "map%03d_map_%03d.dat", stage, stage);
}

const uint8_t* fkm_dol_at(const uint8_t* dol, size_t dol_size, uint32_t addr, size_t len)
{
    int i;

    if (dol == NULL || dol_size < 0x100) {
        return NULL;
    }
    for (i = 0; i < 18; i++) {
        uint32_t off = be32(dol + 4 * i), base = be32(dol + 0x48 + 4 * i), size = be32(dol + 0x90 + 4 * i);

        if (size == 0 || addr < base || (uint64_t)addr + len > (uint64_t)base + size) {
            continue;
        }
        if ((uint64_t)off + (addr - base) + len > dol_size) {
            return NULL;
        }
        return dol + off + (addr - base);
    }
    return NULL;
}

void fkm_stage_count_bases(FkmStage* s)
{
    int i;

    s->base_count = FKM_BASES;
    for (i = 0; i < FKM_BASES; i++) {
        if (s->base[i].type == 0xFF) {
            s->base_count = i;
            break;
        }
    }
}

int fkm_bases_from_dol(FkmStage* s, const uint8_t* dol, size_t dol_size, int stage)
{
    const uint8_t* row;
    int i;

    if (stage < 0 || stage >= FKM_RETAIL_STAGES) {
        return 0;
    }
    row = fkm_dol_at(dol, dol_size, FKM_BASE_TABLE + (uint32_t)stage * FKM_BASES * 16u, FKM_BASES * 16u);
    if (row == NULL) {
        return 0;
    }
    for (i = 0; i < FKM_BASES; i++) {
        const uint8_t* r = row + 16 * i;
        FkmBase* b = &s->base[i];

        b->x = 2.0f * bef(r);
        b->y = bef(r + 4);
        b->z = 2.0f * bef(r + 8);
        b->radius = r[12];
        b->type = r[13];
        b->heading = (int16_t)(r[14] << 8 | r[15]);
    }
    fkm_stage_count_bases(s);
    s->has_bases = 1;
    return 1;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

int fkm_cell_at(const FkmStage* s, float x, float z, int* cx, int* cz, int game_read)
{
    int gx = clampi((int)((FKM_HALF + x) / FKM_CELL_SIZE), 0, FKM_CELLS - 1);
    int gz = clampi((int)((FKM_HALF + z) / FKM_CELL_SIZE), 0, FKM_CELLS - 1);
    int id = s->cell[gz * FKM_CELLS + gx];

    if (cx != NULL) {
        *cx = gx;
    }
    if (cz != NULL) {
        *cz = gz;
    }
    return game_read && id == 0x11 ? 3 : id;
}

float fkm_height_at(const FkmStage* s, float x, float z)
{
    int gx = clampi((int)((FKM_HALF + x) / FKM_CELL_SIZE), 0, FKM_CELLS - 1);
    int gz = clampi((int)((FKM_HALF + z) / FKM_CELL_SIZE), 0, FKM_CELLS - 1);
    float fx = (float)fmod(FKM_HALF + x, 32.0), fz = (float)fmod(FKM_HALF + z, 32.0);
    float h0, h1, h2, wa, wb;
    const float* g = s->height;

#define H(r, c) g[(r) * FKM_VERTS + (c)]
    if (fz >= fx) {
        wa = (32.0f - fz) / 32.0f;
        wb = fx / 32.0f;
        h0 = H(gz + 1, gx);
        h1 = H(gz, gx);
        h2 = H(gz + 1, gx + 1);
    } else {
        wa = fz / 32.0f;
        wb = (32.0f - fx) / 32.0f;
        h0 = H(gz, gx + 1);
        h1 = H(gz + 1, gx + 1);
        h2 = H(gz, gx);
    }
#undef H
    return h0 + (wa * (h1 - h0) + wb * (h2 - h0));
}

FkmKind fkm_kind_of(int id)
{
    switch (id) {
    case 0:
        return FKM_KIND_ROAD;
    case 1:
        return FKM_KIND_FOREST;
    case 2:
    case 3:
    case 0x11:
        return FKM_KIND_WATER;
    case 4:
    case 15:
        return FKM_KIND_WASTELAND;
    case 5:
        return FKM_KIND_MOUNTAIN;
    case 16:
        return FKM_KIND_FIELD;
    case 6:
    case 7:
    case 8:
    case 9:
    case 11:
    case 12:
    case 13:
        return FKM_KIND_TOWN;
    case FKM_WALL:
        return FKM_KIND_WALL;
    default:
        return FKM_KIND_OTHER;
    }
}

const char* fkm_kind_name(FkmKind k)
{
    static const char* const names[FKM_KIND_COUNT] = {"road", "field", "wasteland", "forest", "mountains", "water", "castle or town", "wall",
                                                      "other"};

    return k >= 0 && k < FKM_KIND_COUNT ? names[k] : "other";
}

void fkm_cell_describe(int id, char* out, size_t out_size)
{
    FkmKind k = fkm_kind_of(id);

    if (k == FKM_KIND_WALL) {
        snprintf(out, out_size, "Wall (id 0x63): no unit enters it");
    } else if (id == 0x11) {
        snprintf(out, out_size, "Id 17: water, fought in arena 3");
    } else if (k == FKM_KIND_OTHER) {
        snprintf(out, out_size, id <= 19 ? "Arena %d" : "Id %d (no arena)", id);
    } else {
        snprintf(out, out_size, "Arena %d, %s", id, fkm_kind_name(k));
    }
}

int fkm_base_arena(int type)
{
    static const int arena[10] = {13, 7, 6, 11, 8, 9, 12, 14, 10, 14};

    return type >= 0 && type < 10 ? arena[type] : 14;
}
