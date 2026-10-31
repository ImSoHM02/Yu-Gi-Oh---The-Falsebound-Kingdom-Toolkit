/*
 * fkst: the stage engine of the Falsebound Kingdom Toolkit (the Stages tab and its command-line twin fk_stage). Plain C, no Aurora,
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
#ifndef FKST_H
#define FKST_H

#include <stddef.h>
#include <stdint.h>

#include "../tk_limits.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FKST_CELLS 90
#define FKST_VERTS 91
#define FKST_CELL 32.0f
#define FKST_ORIGIN (-1440.0f)
#define FKST_TERRAIN_SIZE 0xA120
#define FKST_WORLD_SIZE 1236
#define FKST_MINIMAP_SIZE 0x1240
#define FKST_PIECES 20
#define FKST_BASES 8
/* Base names and descriptions in the stage entry (base.<n>.name / .desc). Without them the game names a new stage's base "Base <n + 1>"
 * with an empty description. */
#define FKST_BASE_TEXTS 1
#define FKST_SCENE_MAX FK_SCENE_ROOM /* the stage's scenery archive is read whole into this many bytes */
#define FKST_WALK_LIMIT 1408.0f  /* units stay inside +-(1408 - their radius) */
#define FKST_HEIGHT_MIN (-400.0f)
#define FKST_HEIGHT_MAX (800.0f)
#define FKST_HIGH_WARN 150.0f      /* above this the map camera ends up inside the hill (a walk check warning) */
#define FKST_TOUCH_ACROSS 220.0f   /* two teams touch within this distance (their radii reach 110 units each) */

/* terrain ids (the grid stores the arena an engagement in the open is fought in) */
enum {
    FKST_ROAD = 0,
    FKST_FOREST = 1,
    FKST_WATER = 2,
    FKST_WASTE = 4,
    FKST_MOUNTAIN = 5,
    FKST_CASTLE = 6,
    FKST_FIELD = 16,
    FKST_WALL = 0x63,
};

/* One paintable kind: its id, name, what the game does with it. */
typedef struct FkstKind {
    int id;
    const char* name;  /* "Road" */
    const char* what;  /* "Battles here are fought in arena 0 (a road)." */
    uint8_t rgb[3];    /* the map view's colour */
} FkstKind;
extern const FkstKind fkst_kinds[];
extern const int fkst_n_kinds;
/* The kind of an id (an id the list does not name gets a neutral entry with name "Id N"). */
const FkstKind* fkst_kind(int id);

/* ---- the stage ------------------------------------------------------------------------------------------------------------- */

typedef struct FkstBase {
    int used;
    float x, z;        /* world position (the table stores half of it; the writer halves) */
    int radius;        /* x 10 world units, 1..40 */
    int type;          /* node type 0..9: the base's picture, defence tier and base arena */
    int heading;       /* degrees */
    char name[48];     /* optional: shown by the game when the stage entry carries base texts */
    char desc[160];
} FkstBase;

enum { FKST_PIECE_NONE = 0, FKST_PIECE_GEN, FKST_PIECE_FILE, FKST_PIECE_REF };
enum { FKST_GEN_GROUND = 0, FKST_GEN_SKY, FKST_GEN_FORT_AUTO, FKST_GEN_FORT_LARGE, FKST_GEN_FORT_SMALL, FKST_GEN_COUNT };

typedef struct FkstPiece {
    int kind;          /* FKST_PIECE_* */
    int gen;           /* FKST_GEN_* (kind GEN) */
    char path[260];    /* kind FILE: the user's own HSD archive (UTF-8) */
    char ref[32];      /* kind REF: "local:<stage>:<piece>" or "battle:<arena>:<piece>" (the game reads it from the user's disc) */
} FkstPiece;

typedef struct FkstStage {
    int id;            /* 27 or 28 (free), 23..26 (the retail game's unused stages) */
    int donor;         /* retail stage 0..26 the lights and fog come from; -1 none */
    char name[64];     /* the mod's name */
    int mission;       /* optional test: -1, else story * 100 + index (0.. : y01 = 0, s01 = 100, j01 = 200); writes [mission.S.N] stage = id */
    int trees;         /* the generated ground has trees on forest cells */
    int seed;          /* varies the generated colours and trees */
    float h[FKST_VERTS][FKST_VERTS]; /* [z][x] */
    uint8_t ids[FKST_CELLS][FKST_CELLS]; /* [z][x] */
    FkstBase base[FKST_BASES];
    FkstPiece piece[FKST_PIECES];
    /* placements moved by hand (the 3D view): the map draws placements 1-8 where they are placed (0, the ground, and 9, the sky, stay
     * where the donor has them; 10-17 follow the bases). Written as place.<n>.pos.<k> and place.<n>.rot_deg.<k>: whole world units and
     * whole degrees (the game's s16); a placement not set keeps the donor's place. */
    int place_set[FKST_PIECES];
    int place_pos[FKST_PIECES][3];
    int place_rot[FKST_PIECES][3];
} FkstStage;

#define FKST_PLACE_FIRST 1 /* the placements a stage may move: 1-8 */
#define FKST_PLACE_LAST 8

/* A blank stage: all field at height 0, two bases (headquarters at opposite corners), the default pieces (generated ground, sky and
 * forts, the pointer by reference to stage 0's). */
void fkst_init_blank(FkstStage* s, int id);
/* A generated landscape (hills, a river with a bridge, forests, mountains, roads, a walled compound with a gate, four bases), from a
 * seed; the same as the sample mod generator. */
void fkst_init_sample(FkstStage* s, int id, int seed);
/* Pieces that follow the stage: ground 0, sky 9, a fort for every used base (10..17), the pointer (19, local:0:19). */
void fkst_default_pieces(FkstStage* s);

/* Height under a world point, interpolated over the triangle the game uses for its own height lookup. */
float fkst_height_at(const FkstStage* s, float x, float z);
/* The cell under a world point (clamped), and its world middle. */
void fkst_cell_of(float x, float z, int* cx, int* cz);
float fkst_world(int i); /* -1440 + 32 i */

/* ---- painting -------------------------------------------------------------------------------------------------------------- */

/* Paints `id` on the cells whose middle is within `radius` cells of (fx, fz) (cell units, 0..90; radius 0.5 = one cell). Returns
 * the cells changed. */
int fkst_paint(FkstStage* s, float fx, float fz, float radius, int id);
enum { FKST_RAISE = 0, FKST_LOWER, FKST_SMOOTH, FKST_FLATTEN };
/* A height tool on the vertices within `radius` (vertex units) of (fx, fz), with a soft edge; `amount` world units per call for
 * raise and lower, 0..1 for smooth and flatten; `level` the flatten height. Returns the vertices changed. */
int fkst_height_tool(FkstStage* s, int tool, float fx, float fz, float radius, float amount, float level);
/* A straight line of cells (Bresenham, 4-connected so that a wall drawn with it has no corner gaps). */
int fkst_paint_line(FkstStage* s, int x0, int z0, int x1, int z1, float radius, int id);
/* Fills the 4-connected area of the id at (cx, cz) with `id`. */
int fkst_fill(FkstStage* s, int cx, int cz, int id);
/* A footprint on the ground (the "blocks units" of an object standing on the stage): writes `id` (FKST_WALL to stop units) into every
 * cell whose middle lies inside a box of half sizes (hx, hz) world units round (x, z), turned `deg` degrees about the vertical the way
 * a model turned by (0, deg, 0) lies (local x goes to (cos, -sin), local z to (sin, cos)). Returns the cells changed. */
int fkst_footprint(FkstStage* s, float x, float z, float hx, float hz, float deg, int id);

/* ---- checks ---------------------------------------------------------------------------------------------------------------- */

enum { FKST_ISSUE_INFO = 0, FKST_ISSUE_WARN, FKST_ISSUE_ERROR };
typedef struct FkstIssue {
    int level;
    int base;          /* -1 or the base it is about */
    int cx, cz;        /* -1 or a cell to show */
    char text[400];
} FkstIssue;

typedef struct FkstCheck {
    FkstIssue* v;
    int n, cap;
    uint8_t reach[FKST_CELLS][FKST_CELLS]; /* 0 out of reach, 1 reachable from a base, 2 a wall, 3 the border ring */
    int unreachable;   /* open cells no base reaches */
    int corner_gaps;
    int errors, warnings;
} FkstCheck;

/* Runs every check (cheap: run it after every stroke). */
void fkst_check(const FkstStage* s, FkstCheck* out);
/* The same with the arena view of the mod the stage goes into: `usable` (256 flags) says which cell ids a battle can use as its arena
 * (the disc's 0..18, the mod's own arenas, those of the mods it requires), `why` (256 reasons, may be NULL) why not. NULL usable: the
 * disc's rule (0 to 18). */
void fkst_check_arenas(const FkstStage* s, const unsigned char* usable, const char* const* why, FkstCheck* out);
/* The same with the console's walk check too (`console`): open ground on the two sides of a wall within FKST_TOUCH_ACROSS units (a fight
 * there crashes the original game on the console; the PC game is safe). The other walk checks (a wall on the straight line between
 * two bases, heights above FKST_HIGH_WARN) always run. */
void fkst_check_full(const FkstStage* s, const unsigned char* usable, const char* const* why, int console, FkstCheck* out);
void fkst_check_free(FkstCheck* c);

/* ---- output ---------------------------------------------------------------------------------------------------------------- */

typedef struct FkstBuf {
    uint8_t* p;
    size_t n, cap;
} FkstBuf;
void fkst_buf_free(FkstBuf* b);

/* The terrain file (0xA120 bytes, the disc's layout and byte order). */
void fkst_terrain_file(const FkstStage* s, uint8_t out[FKST_TERRAIN_SIZE]);
/* Reads a terrain file (0xA120 bytes) into the grid. 0 when the size is wrong. */
int fkst_terrain_read(FkstStage* s, const uint8_t* data, size_t n);
/* The minimap TPL (0x1240 bytes: 90 x 90 CMPR, one pixel per cell). */
void fkst_minimap(const FkstStage* s, uint8_t out[FKST_MINIMAP_SIZE]);
/* The minimap colour of a cell (also the ground mesh's), RGB. */
void fkst_cell_colour(const FkstStage* s, int cx, int cz, uint8_t rgb[3]);
/* Generated scenery: an HSD archive with public symbol scene_data. 1 on success. */
int fkst_gen_archive(const FkstStage* s, int gen, FkstBuf* out);
/* Which generated fort a base gets (FKST_GEN_FORT_LARGE for radius 12 and more). */
int fkst_fort_for(const FkstStage* s, int base);

/* The mod folder's files, in order. */
typedef struct FkstFile {
    char path[160];    /* folder-relative, forward slashes */
    uint8_t* data;
    size_t size;
} FkstFile;
typedef struct FkstOutput {
    FkstFile* f;
    int n;
    char toml_name[64];
} FkstOutput;
/* Builds every file of the stage's mod folder (`read_file` reads a user's own piece file; NULL refuses FILE pieces). 0 and the reason
 * in `why` when it cannot (a piece file that does not read, the pieces past the archive's room...). */
typedef uint8_t* (*FkstReadFile)(const char* path, size_t* n);
int fkst_build(const FkstStage* s, FkstReadFile read_file, FkstOutput* out, char* why, size_t why_size);
void fkst_output_free(FkstOutput* o);
/* The stage entry alone (data/stageNN.toml); `piece_path[i]` names the file of piece i inside the mod (NULL for no file). */
void fkst_toml(const FkstStage* s, const char* const piece_path[FKST_PIECES], FkstBuf* out);

/* The pending-list bundle (fk_iso.h FK_MODONLY_PREFIX): "FKMB", u32 count, per file u16 path length, path, u32 size, bytes (big-endian). */
void fkst_bundle(const FkstOutput* o, FkstBuf* out);
/* Writes the files under `dir` (folders created). 1 on success; `why` names the file that failed. */
int fkst_write_dir(const FkstOutput* o, const char* dir, char* why, size_t why_size);

/* ---- the project file (.fkstage, text) ------------------------------------------------------------------------------------- */

void fkst_save_text(const FkstStage* s, FkstBuf* out);
/* 0 and the line's reason in `why` on an error (the stage is left as fkst_init_blank then). */
int fkst_load_text(FkstStage* s, const char* text, size_t n, char* why, size_t why_size);

/* Mission names for the optional test entry: "y01" -> 0, "s05" -> 104; -1 when it is not one. */
int fkst_parse_mission(const char* text);
void fkst_mission_name(int m, char out[8]);

#ifdef __cplusplus
}
#endif

#endif
