/*
 * fkst: the stage engine of the Falsebound Kingdom Toolkit (the Stages tab and its command-line twin fk_stage). Plain C, no Aurora,
 * no disc: a new map stage is made here from nothing but what the user paints and chooses.
 *
 *   - the stage: a 90 x 90 grid of terrain ids, 91 x 91 vertex heights (world units), 8 bases, 20 scenery pieces, the donor stage
 *     whose lights and fog it starts from;
 *   - painting: terrain ids with a round brush (a rough edge if wanted), heights (raise, lower, smooth, flatten), all on the grid the game
 *     walks on; roads, rivers and coasts drawn as curves whose cells are derived (fkst_curve.c);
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
    FKST_RIVER = 17,   /* fought in arena 3 (the forest river); the game's rivers lie on cells of 17 and 3 */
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

/* FKST_PIECE_VANILLA: a stage started from a game stage keeps that stage's piece (nothing is written: the game reads it from the disc);
 * its ground, forest, river and sea pieces are made again by the recipe (fkst_vg.h) where the stage's changes touch them. */
enum { FKST_PIECE_NONE = 0, FKST_PIECE_GEN, FKST_PIECE_FILE, FKST_PIECE_REF, FKST_PIECE_VANILLA };
/* Generated pieces. The V* ones are the vanilla-style pieces made from a game stage's tile set and pieces by reference (fkst_vg.h; they
 * need the disc); FKST_GEN_BUILDING is the game's building of the base's node type, by reference to a stage that has that type. */
enum {
    FKST_GEN_GROUND = 0, FKST_GEN_SKY, FKST_GEN_FORT_AUTO, FKST_GEN_FORT_LARGE, FKST_GEN_FORT_SMALL,
    FKST_GEN_VGROUND, FKST_GEN_VFOREST, FKST_GEN_VRIVER, FKST_GEN_VRIVER2, FKST_GEN_VSEA, FKST_GEN_VSEA2, FKST_GEN_VSURF, FKST_GEN_BUILDING,
    FKST_GEN_COUNT
};
#define FKST_GEN_IS_VANILLA(g) ((g) >= FKST_GEN_VGROUND)
enum { FKST_MINIMAP_AUTO = 0, FKST_MINIMAP_OWN, FKST_MINIMAP_RETAIL };
enum { FKST_OVERVIEW_OWN = 0, FKST_OVERVIEW_RETAIL };
#define FKST_VANILLA_LAST 22

typedef struct FkstPiece {
    int kind;          /* FKST_PIECE_* */
    int gen;           /* FKST_GEN_* (kind GEN) */
    char path[260];    /* kind FILE: the user's own HSD archive (UTF-8) */
    char ref[32];      /* kind REF: "local:<stage>:<piece>" or "battle:<arena>:<piece>" (the game reads it from the user's disc) */
} FkstPiece;

/* Curves (fkst_curve.c): roads, rivers and coasts drawn as smooth lines, the modder's own data. The cells under them are derived: a
 * road's and a river's cells by their width, a coast's (a closed shape of water, or of land: an island) by the cells whose middle lies
 * inside. They sit over the painted cells (coasts first, then islands, rivers, roads on top); a wall painted by hand stays a wall. The
 * painted cell under a curve is kept and comes back when the curve moves away. */
#define FKST_CURVES 64
#define FKST_CURVE_POINTS 128
#define FKST_CURVE_MARGIN 8.0f /* control points may lie this many cells past the map's edge (a sea or a river running off the map) */
enum { FKST_CURVE_ROAD = 0, FKST_CURVE_RIVER, FKST_CURVE_COAST, FKST_CURVE_KINDS };
typedef struct FkstCurve {
    int kind;          /* FKST_CURVE_* */
    int land;          /* a coast: the shape is land (an island) instead of water */
    float width;       /* a road: its cells' width; a river: its water's width (cells; the river's cells reach 1 / 0.82 of it, as the
                          game's do) */
    int n;             /* control points; a coast is closed */
    float p[FKST_CURVE_POINTS][2]; /* x (column) and z (row) in cells: 0..90 across the map */
} FkstCurve;
/* The automatic sand beach and bridges (fkst_coast.h): the stage-wide settings and what the modder did by hand. */
#define FKST_BRIDGE_EDITS 64
typedef struct FkstBridgeEdit {
    int used;
    float x, z;        /* the bridge's automatic middle when the edit was made (world): a crossing is found again by its place */
    int off;           /* removed by hand */
    float dx, dz, dyaw; /* nudged by hand (world units, degrees) */
} FkstBridgeEdit;
typedef struct FkstCoast {
    int beach;         /* sand along every coast (the game's sea stages have it): 1 on */
    float beach_w;     /* its width in cells from the shoreline */
    uint8_t no_beach[FKST_CELLS][FKST_CELLS]; /* 1: erased by hand */
    int bridges;       /* a bridge wherever a road crosses a river: 1 on */
    FkstBridgeEdit edit[FKST_BRIDGE_EDITS];
} FkstCoast;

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
    /* the vanilla-style ground (fkst_vg.h): -1 the coloured generated ground; else the game stage 0..22 (not 16, 17) whose tile set,
     * forest, river and sea pieces the ground is made with, by reference */
    int tiles;
    int vanilla;       /* -1, or the game stage 0..22 this stage starts from (its terrain, bases, texts and pieces by reference) */
    int minimap_mode;  /* FKST_MINIMAP_*: auto (a vanilla start keeps the game's minimap until cells change), own, the game's */
    int overview_mode; /* FKST_OVERVIEW_*: the ground's overview made from the terrain, or the tile set's stage's own (by reference) */
    /* the ground look of a terrain id the tile set has no square for (a mod's arena, the castle, other ids): a material of the set
     * (0xFF: the look of the id the arena is like when the set has it, else field). Walls take the look of their neighbours. */
    uint8_t look[256];
    uint16_t tile_ov[FKST_CELLS][FKST_CELLS]; /* hand-picked tiles: 0 automatic, else 1 + square * 8 + orientation (fkst_vg.h) */
    /* a vanilla start: the game stage's terrain and bases the patch is measured against (fkst_vg_load_vanilla reads them from the disc;
     * never saved); the names are the game's texts */
    int have_retail;
    float rh[FKST_VERTS][FKST_VERTS];
    uint8_t rids[FKST_CELLS][FKST_CELLS];
    FkstBase rbase[FKST_BASES];
    /* after fkst_load_text of a vanilla start: what the project sets (1), the rest comes from the disc (fkst_vg_vanilla_resolve) */
    uint8_t pend_c[FKST_CELLS][FKST_CELLS];
    uint8_t pend_h[FKST_VERTS][FKST_VERTS];
    uint8_t pend_b[FKST_BASES];
    /* the curves, and what they cover: cov 0 a painted cell (ids holds it), else 1 + the curve that set ids there, with the painted cell
     * kept in under (fkst_curves_apply) */
    int n_curves;
    FkstCurve curve[FKST_CURVES];
    uint8_t cov[FKST_CELLS][FKST_CELLS];
    uint8_t under[FKST_CELLS][FKST_CELLS];
    FkstCoast coast;   /* the automatic beach and bridges (fkst_coast.h) */
} FkstStage;

#define FKST_PLACE_FIRST 1 /* the placements a stage may move: 1-8 */
#define FKST_PLACE_LAST 8

/* A blank stage: all field at height 0, two bases (headquarters at opposite corners), stage 3's tiles and lights, the default pieces. */
void fkst_init_blank(FkstStage* s, int id);
/* A generated landscape (hills, a river in its bed with a bridge, forests, mountains, roads, a walled compound with a gate, four
 * bases), from a seed, with the default pieces. */
void fkst_init_sample(FkstStage* s, int id, int seed);
/* The default pieces, all the game's: the vanilla-style ground (5), forest (6), river (2, 4), sea (1, 3) and surf (0) made from the tile
 * set's stage (fkst_vg.h), its sky (9) and pointer (19) by reference, the game's building of each base's node type (10..17). */
void fkst_default_pieces(FkstStage* s);
/* Whether a vanilla-style forest, river or sea piece has nothing to cover (no cells of its kind): it writes no file then. */
int fkst_piece_empty_gen(const FkstStage* s, int i);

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
/* The round brush with a rough edge: a cell is painted when its middle lies within radius * (1 + rough * 0.35 * n) of (fx, fz), n a
 * smooth noise in -1..1 over the map (fixed by `seed`, so strokes join); rough 0 is fkst_paint. */
int fkst_paint_rough(FkstStage* s, float fx, float fz, float radius, float rough, int seed, int id);
/* the brush's reach at a point as a factor of its radius (1 + rough * 0.35 * the noise there): the rough outline to draw */
float fkst_rough_scale(float cx, float cz, float rough, int seed);
/* The painted cell (under a curve: the one kept under it) and setting it: under a curve the kept cell changes, the curve's stays shown. */
int fkst_hand_id(const FkstStage* s, int cx, int cz);
int fkst_set_cell(FkstStage* s, int cx, int cz, int id);

/* ---- curves (fkst_curve.c) ------------------------------------------------------------------------------------------------- */

const char* fkst_curve_kind_name(int kind); /* "road", "river", "coast" */
/* The width limits and the default of a kind (cells). */
void fkst_curve_width_range(int kind, float* lo, float* hi, float* def);
/* The smooth line through the control points (a centripetal Catmull-Rom spline; closed for a coast), resampled `step` cells apart:
 * up to `max` points (x, z) into out; returns the count. */
int fkst_curve_sample(const FkstCurve* c, float step, float* out, int max);
/* The cells' half-width of a road or a river (cells): a road's width / 2, a river's water width / 2 / 0.82. */
float fkst_curve_cell_hw(const FkstCurve* c);
/* The cells curve i takes (1), before the order between curves and painted walls. Returns the count. */
int fkst_curve_cells(const FkstStage* s, int i, uint8_t out[FKST_CELLS][FKST_CELLS]);
int fkst_curve_cells_of(const FkstCurve* c, uint8_t out[FKST_CELLS][FKST_CELLS]); /* the same for a curve of no stage (one being drawn) */
/* Sets the derived cells again after a curve or the painted cells under one changed (cheap). Returns the cells that changed. */
int fkst_curves_apply(FkstStage* s);
/* Curve edits (each keeps the points inside the map's margin and calls fkst_curves_apply): add returns the new index or -1 (no room). */
int fkst_curve_add(FkstStage* s, int kind, const float* pts, int n, float width);
void fkst_curve_remove(FkstStage* s, int i);
/* The curve nearest a point (cells): its index (-1 when none lies within `reach`), the distance, and the segment after control point
 * *seg with the spline parameter t on it. */
int fkst_curve_hit(const FkstStage* s, float x, float z, float reach, float* dist, int* seg, float* t);
/* Inserts a control point on segment `seg` at the spline parameter t (where the line is). Returns the new point's index or -1. */
int fkst_curve_insert(FkstStage* s, int i, int seg, float t);
/* A freehand stroke made a curve's control points: simplified (Ramer-Douglas-Peucker, `tol` cells) and thinned to at most `max`. */
int fkst_curve_simplify(const float* pts, int n, float tol, int closed, float* out, int max);
/* Whether the point lies inside the closed curve (a coast's shape). */
int fkst_curve_inside(const FkstCurve* c, float x, float z);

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
/* Adds an issue (the engine's own checks: fkst_curve.c) */
void fkst_check_add(FkstCheck* c, int level, int base, int cx, int cz, const char* fmt, ...);
/* The curves' checks (part of fkst_check_full): points past the map's margin, a curve wholly off the map, a road or river ending just
 * short of the edge, rivers crossing without meeting, a curve crossing itself, a river turning tighter than its width. */
void fkst_curve_check(const FkstStage* s, FkstCheck* c);

/* The stage's water and forests as the pieces shape them, for a top view (the map's Ground view): the river lines (points in cells,
 * the water's half-width), the shore field (signed distance in cells from the shoreline at the grid points, seaward positive) and the
 * forest field (0..1 at the grid points; the canopy's outline lies at 0.57). */
#define FKST_VIEW_LINES 64
typedef struct FkstWaterView {
    int nl;
    int n[FKST_VIEW_LINES];
    float* p[FKST_VIEW_LINES];
    float* hw[FKST_VIEW_LINES];
    int have_shore;
    float shore[FKST_VERTS][FKST_VERTS];
    float forest[FKST_VERTS][FKST_VERTS];
} FkstWaterView;
void fkst_water_view(const FkstStage* s, FkstWaterView* v);
void fkst_water_view_free(FkstWaterView* v);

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
/* 0 and the line's reason in `why` on an error (the stage is left as fkst_init_blank then); 2 when pieces of an earlier version were
 * replaced by the game's own (the note in `why`). A vanilla start needs fkst_vg_vanilla_resolve next. */
int fkst_load_text(FkstStage* s, const char* text, size_t n, char* why, size_t why_size);

/* Mission names for the optional test entry: "y01" -> 0, "s05" -> 104; -1 when it is not one. */
int fkst_parse_mission(const char* text);
void fkst_mission_name(int m, char out[8]);

#ifdef __cplusplus
}
#endif

#endif
