/*
 * fkm: a map stage as the map scene sees it, for the map view (map_view.h) and the tools built on it. Plain C, no Aurora.
 *
 * A stage is 90 x 90 cells of 32 world units, from -1440 to +1440 on x and z. Its terrain file (`mapNNN_map_NNN.dat`, 0xA120 bytes,
 * big-endian) holds 91 x 91 f32 vertex heights (row = z, column = x, row stride 0x16C) and then, at +0x8164, 90 x 90 cell ids (row =
 * z): the arena a battle on that cell is fought in, or 0x63 for a wall that no unit may enter. Every stage has eight base slots; the
 * game's table of them is in main.dol (0x80181540, 25 stages x 8 x 16 bytes) and stores half the world x and z.
 *
 * Coordinates here are always world units, as the mission scripts and the game use them (a placement's x and z, a base's position).
 * Cell (cx, cz) covers x in [-1440 + 32 cx, -1440 + 32 (cx + 1)) and the same for z.
 */
#ifndef FKM_H
#define FKM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FKM_CELLS 90
#define FKM_VERTS 91
#define FKM_CELL_SIZE 32.0f
#define FKM_HALF 1440.0f          /* the map runs from -1440 to +1440 on x and z; the camera stops there */
#define FKM_UNIT_LIMIT 1408.0f    /* a unit's centre stays within 1408 - its radius */
#define FKM_TERRAIN_SIZE 0xA120u
#define FKM_TERRAIN_IDS 0x8164u
#define FKM_WALL 0x63
#define FKM_BASES 8
#define FKM_RETAIL_STAGES 25      /* rows of the game's base table (stages 0..24) */
#define FKM_BASE_TABLE 0x80181540u

/* Terrain kinds, the game's own names (the Adept ability descriptions): what a cell id (an arena) looks like. */
typedef enum FkmKind {
    FKM_KIND_ROAD = 0,
    FKM_KIND_FIELD,
    FKM_KIND_WASTELAND,
    FKM_KIND_FOREST,
    FKM_KIND_MOUNTAIN,
    FKM_KIND_WATER,
    FKM_KIND_TOWN,     /* castles and towns: the base arenas */
    FKM_KIND_WALL,     /* 0x63 */
    FKM_KIND_OTHER,    /* an id no retail grid uses */
    FKM_KIND_COUNT
} FkmKind;

typedef struct FkmBase {
    float x, y, z;     /* world position (the game's table holds x / 2 and z / 2; y as it is) */
    int radius;        /* the table's byte: x 10 world units */
    int type;          /* node type 0..9 (picture, battle arena, defence); 0xFF = no base in this slot */
    int heading;       /* s16 as stored */
} FkmBase;

typedef struct FkmStage {
    int id;                                  /* stage number, -1 when not known */
    int has_terrain;                         /* height[] and cell[] are filled */
    int has_bases;                           /* base[] is filled */
    float height[FKM_VERTS * FKM_VERTS];     /* [z * 91 + x], host floats */
    uint8_t cell[FKM_CELLS * FKM_CELLS];     /* [z * 90 + x] */
    float min_h, max_h;                      /* the height range (for shading) */
    FkmBase base[FKM_BASES];
    int base_count;                          /* the first slot with type 0xFF (the game's node count), or 8 */
} FkmStage;

/* An empty stage (no terrain, no bases). */
void fkm_stage_init(FkmStage* s, int id);
/* Reads a terrain file of exactly 0xA120 bytes; 0 and the reason in `why` otherwise. */
int fkm_terrain_parse(FkmStage* s, const uint8_t* dat, size_t n, char* why, size_t why_size);
/* Writes the terrain back as the game reads it (0xA120 bytes, the 24 bytes after the ids zero). */
void fkm_terrain_write(const FkmStage* s, uint8_t out[FKM_TERRAIN_SIZE]);
/* Recomputes min_h / max_h (after editing heights). */
void fkm_stage_height_range(FkmStage* s);
/* The disc file of a stage's terrain: "map000_map_000.dat". */
void fkm_terrain_name(int stage, char* out, size_t out_size);

/* Bytes of a main.dol image at a GameCube address (NULL when the range is not inside one section). */
const uint8_t* fkm_dol_at(const uint8_t* dol, size_t dol_size, uint32_t addr, size_t len);
/* The game's eight base slots of a retail stage (0..24) from main.dol; 0 when the stage has no row or the DOL is not readable. */
int fkm_bases_from_dol(FkmStage* s, const uint8_t* dol, size_t dol_size, int stage);
/* Sets base_count from the types (the first 0xFF, as the game counts nodes). */
void fkm_stage_count_bases(FkmStage* s);

/* The cell under a world position (clamped to the map, as the game clamps it); the id, with 0x11 read as 3 as the game does when
 * `game_read` is set. */
int fkm_cell_at(const FkmStage* s, float x, float z, int* cx, int* cz, int game_read);
/* The ground height under a world position, interpolated on the diagonal split the game walks on. */
float fkm_height_at(const FkmStage* s, float x, float z);

/* What a cell id looks like, and its name ("road", "wall", "id 32"). */
FkmKind fkm_kind_of(int id);
const char* fkm_kind_name(FkmKind k);
/* "Arena 5, mountains" / "Wall" / "Id 32 (not used by the game's maps)": a cell's plain description. */
void fkm_cell_describe(int id, char* out, size_t out_size);
/* The battle arena of a base by its node type (a battle at a base is fought there): 0 -> 13, 1 -> 7, ... 8 -> 10, else 14. */
int fkm_base_arena(int type);

#ifdef __cplusplus
}
#endif

#endif
