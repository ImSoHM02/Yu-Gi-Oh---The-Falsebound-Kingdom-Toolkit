/*
 * fkm: the stage engine of the Falsebound Kingdom Toolkit (the Stages tab and its command-line twin fk_stage). Plain C, no Aurora,
 * no disc: a new map stage is made here from nothing but what the user paints and chooses.
 *
 *   - the stage: a 90 x 90 grid of terrain ids, 91 x 91 vertex heights (world units), 8 bases, 20 scenery pieces, the donor stage
 *     whose lights and fog it starts from;
 *   - painting: terrain ids with a round brush, heights (raise, lower, smooth, flatten), all on the grid the game walks on;
 *   - checks, the way the map reads the grid: a base on a wall, a base outside the walkable area, bases walls cut off, ground no unit
 *     can reach, wall corners units may slip through;
 *   - generated scenery: the ground mesh coloured by terrain id with its walls and trees, a sky dome, forts for the bases, written as
 *     HSD model archives; the minimap as a 90 x 90 CMPR TPL;
 *   - the stage project file (.fkstage, text) and the mod folder a game that loads mods reads:
 *
 *       data/stageNN.toml                  [new_stage.NN]: donor, scenery pieces, bases, placement flags
 *       files/mapNNN_map_NNN.dat           the terrain (91 x 91 big-endian f32 heights, 90 x 90 ids, 24 zero bytes; 0xA120 bytes)
 *       files/MAPNNNW.DAT                  1236 zero bytes (read with every mission, never used)
 *       files/Texture/MINIMAP.MRG/NNN.tpl  the minimap record
 *       stageNN/<piece>.dat                the scenery pieces of the stage
 *
 * Nothing here reads or copies a file of the game: a retail stage can be shown for reference by the tab (read from the user's disc),
 * never put into a new stage.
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
#define FKM_CELL 32.0f
#define FKM_ORIGIN (-1440.0f)
#define FKM_TERRAIN_SIZE 0xA120
#define FKM_WORLD_SIZE 1236
#define FKM_MINIMAP_SIZE 0x1240
#define FKM_PIECES 20
#define FKM_BASES 8
#define FKM_SCENE_MAX 0x1D0000u /* the stage's scenery archive is read whole into this many bytes */
#define FKM_WALK_LIMIT 1408.0f  /* units stay inside +-(1408 - their radius) */
#define FKM_HEIGHT_MIN (-400.0f)
#define FKM_HEIGHT_MAX (800.0f)

/* terrain ids (the grid stores the arena an engagement in the open is fought in) */
enum {
    FKM_ROAD = 0,
    FKM_FOREST = 1,
    FKM_WATER = 2,
    FKM_WASTE = 4,
    FKM_MOUNTAIN = 5,
    FKM_CASTLE = 6,
    FKM_FIELD = 16,
    FKM_WALL = 0x63,
};

/* One paintable kind: its id, name, what the game does with it. */
typedef struct FkmKind {
    int id;
    const char* name;  /* "Road" */
    const char* what;  /* "Battles here are fought in arena 0 (a road)." */
    uint8_t rgb[3];    /* the map view's colour */
} FkmKind;
extern const FkmKind fkm_kinds[];
extern const int fkm_n_kinds;
/* The kind of an id (an id the list does not name gets a neutral entry with name "Id N"). */
const FkmKind* fkm_kind(int id);

/* ---- the stage ------------------------------------------------------------------------------------------------------------- */

typedef struct FkmBase {
    int used;
    float x, z;        /* world position (the table stores half of it; the writer halves) */
    int radius;        /* x 10 world units, 1..40 */
    int type;          /* node type 0..9: the base's picture, defence tier and base arena */
    int heading;       /* degrees */
    char name[48];     /* optional: shown by the game when the stage entry carries base texts */
    char desc[160];
} FkmBase;

enum { FKM_PIECE_NONE = 0, FKM_PIECE_GEN, FKM_PIECE_FILE, FKM_PIECE_REF };
enum { FKM_GEN_GROUND = 0, FKM_GEN_SKY, FKM_GEN_FORT_AUTO, FKM_GEN_FORT_LARGE, FKM_GEN_FORT_SMALL, FKM_GEN_COUNT };

typedef struct FkmPiece {
    int kind;          /* FKM_PIECE_* */
    int gen;           /* FKM_GEN_* (kind GEN) */
    char path[260];    /* kind FILE: the user's own HSD archive (UTF-8) */
    char ref[32];      /* kind REF: "local:<stage>:<piece>" or "battle:<arena>:<piece>" (the game reads it from the user's disc) */
} FkmPiece;

typedef struct FkmStage {
    int id;            /* 27 or 28 (free), 23..26 (the retail game's unused stages) */
    int donor;         /* retail stage 0..26 the lights and fog come from; -1 none */
    char name[64];     /* the mod's name */
    int mission;       /* optional test: -1, else story * 100 + index (0.. : y01 = 0, s01 = 100, j01 = 200); writes [mission.S.N] stage = id */
    int trees;         /* the generated ground has trees on forest cells */
    int seed;          /* varies the generated colours and trees */
    float h[FKM_VERTS][FKM_VERTS]; /* [z][x] */
    uint8_t ids[FKM_CELLS][FKM_CELLS]; /* [z][x] */
    FkmBase base[FKM_BASES];
    FkmPiece piece[FKM_PIECES];
} FkmStage;

/* A blank stage: all field at height 0, two bases (headquarters at opposite corners), the default pieces (generated ground, sky and
 * forts, the pointer by reference to stage 0's). */
void fkm_init_blank(FkmStage* s, int id);
/* A generated landscape (hills, a river with a bridge, forests, mountains, roads, a walled compound with a gate, four bases), from a
 * seed; the same as the sample mod generator. */
void fkm_init_sample(FkmStage* s, int id, int seed);
/* Pieces that follow the stage: ground 0, sky 9, a fort for every used base (10..17), the pointer (19, local:0:19). */
void fkm_default_pieces(FkmStage* s);

/* Height under a world point, interpolated over the triangle the game uses (map_terrain_at). */
float fkm_height_at(const FkmStage* s, float x, float z);
/* The cell under a world point (clamped), and its world middle. */
void fkm_cell_of(float x, float z, int* cx, int* cz);
float fkm_world(int i); /* -1440 + 32 i */

/* ---- painting -------------------------------------------------------------------------------------------------------------- */

/* Paints `id` on the cells whose middle is within `radius` cells of (fx, fz) (cell units, 0..90; radius 0.5 = one cell). Returns
 * the cells changed. */
int fkm_paint(FkmStage* s, float fx, float fz, float radius, int id);
enum { FKM_RAISE = 0, FKM_LOWER, FKM_SMOOTH, FKM_FLATTEN };
/* A height tool on the vertices within `radius` (vertex units) of (fx, fz), with a soft edge; `amount` world units per call for
 * raise and lower, 0..1 for smooth and flatten; `level` the flatten height. Returns the vertices changed. */
int fkm_height_tool(FkmStage* s, int tool, float fx, float fz, float radius, float amount, float level);
/* A straight line of cells (Bresenham, 4-connected so that a wall drawn with it has no corner gaps). */
int fkm_paint_line(FkmStage* s, int x0, int z0, int x1, int z1, float radius, int id);
/* Fills the 4-connected area of the id at (cx, cz) with `id`. */
int fkm_fill(FkmStage* s, int cx, int cz, int id);

/* ---- checks ---------------------------------------------------------------------------------------------------------------- */

enum { FKM_ISSUE_INFO = 0, FKM_ISSUE_WARN, FKM_ISSUE_ERROR };
typedef struct FkmIssue {
    int level;
    int base;          /* -1 or the base it is about */
    int cx, cz;        /* -1 or a cell to show */
    char text[200];
} FkmIssue;

typedef struct FkmCheck {
    FkmIssue* v;
    int n, cap;
    uint8_t reach[FKM_CELLS][FKM_CELLS]; /* 0 out of reach, 1 reachable from a base, 2 a wall, 3 the border ring */
    int unreachable;   /* open cells no base reaches */
    int corner_gaps;
    int errors, warnings;
} FkmCheck;

/* Runs every check (cheap: run it after every stroke). */
void fkm_check(const FkmStage* s, FkmCheck* out);
void fkm_check_free(FkmCheck* c);

/* ---- output ---------------------------------------------------------------------------------------------------------------- */

typedef struct FkmBuf {
    uint8_t* p;
    size_t n, cap;
} FkmBuf;
void fkm_buf_free(FkmBuf* b);

/* The terrain file (0xA120 bytes, the disc's layout and byte order). */
void fkm_terrain_file(const FkmStage* s, uint8_t out[FKM_TERRAIN_SIZE]);
/* Reads a terrain file (0xA120 bytes) into the grid. 0 when the size is wrong. */
int fkm_terrain_read(FkmStage* s, const uint8_t* data, size_t n);
/* The minimap TPL (0x1240 bytes: 90 x 90 CMPR, one pixel per cell). */
void fkm_minimap(const FkmStage* s, uint8_t out[FKM_MINIMAP_SIZE]);
/* The minimap colour of a cell (also the ground mesh's), RGB. */
void fkm_cell_colour(const FkmStage* s, int cx, int cz, uint8_t rgb[3]);
/* Generated scenery: an HSD archive with public symbol scene_data. 1 on success. */
int fkm_gen_archive(const FkmStage* s, int gen, FkmBuf* out);
/* Which generated fort a base gets (FKM_GEN_FORT_LARGE for radius 12 and more). */
int fkm_fort_for(const FkmStage* s, int base);

/* The mod folder's files, in order. */
typedef struct FkmFile {
    char path[160];    /* folder-relative, forward slashes */
    uint8_t* data;
    size_t size;
} FkmFile;
typedef struct FkmOutput {
    FkmFile* f;
    int n;
    char toml_name[64];
} FkmOutput;
/* Builds every file of the stage's mod folder (`read_file` reads a user's own piece file; NULL refuses FILE pieces). 0 and the reason
 * in `why` when it cannot (a piece file that does not read, the pieces past the archive's room...). */
typedef uint8_t* (*FkmReadFile)(const char* path, size_t* n);
int fkm_build(const FkmStage* s, FkmReadFile read_file, FkmOutput* out, char* why, size_t why_size);
void fkm_output_free(FkmOutput* o);
/* The stage entry alone (data/stageNN.toml); `piece_path[i]` names the file of piece i inside the mod (NULL for no file). */
void fkm_toml(const FkmStage* s, const char* const piece_path[FKM_PIECES], FkmBuf* out);

/* The pending-list bundle (fk_iso.h FK_MODONLY): "FKMB", u32 count, per file u16 path length, path, u32 size, bytes (big-endian). */
void fkm_bundle(const FkmOutput* o, FkmBuf* out);
/* Writes the files under `dir` (folders created). 1 on success; `why` names the file that failed. */
int fkm_write_dir(const FkmOutput* o, const char* dir, char* why, size_t why_size);

/* ---- the project file (.fkstage, text) ------------------------------------------------------------------------------------- */

void fkm_save_text(const FkmStage* s, FkmBuf* out);
/* 0 and the line's reason in `why` on an error (the stage is left as fkm_init_blank then). */
int fkm_load_text(FkmStage* s, const char* text, size_t n, char* why, size_t why_size);

/* Mission names for the optional test entry: "y01" -> 0, "s05" -> 104; -1 when it is not one. */
int fkm_parse_mission(const char* text);
void fkm_mission_name(int m, char out[8]);

#ifdef __cplusplus
}
#endif

#endif
