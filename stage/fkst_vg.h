/*
 * fkst_vg: vanilla-style grounds and stages started from a game stage (STAGES.md "The ground: the game's tiles" and "From a game stage"). Plain C; what it
 * needs from the user's disc comes through FkstDisc (the Stages tab reads the open disc, fk_stage an image named with --iso).
 *
 *   - the tile set of a game stage (its ground's atlas by reference): which square and turn the stage shows for each pattern of corner
 *     materials, the square corners' UVs, the forest square, measured on the stage's own ground and terrain; the rule's per-stage choices
 *     (plain squares, what forest and water count as, the priority of ties) are the table in fkst_vg.c;
 *   - the ground made by the rule from the stage's terrain: one quad per land cell, each corner's material by majority with the set's
 *     priority, the square and turn that fits the four corners (hand-picked tiles override it), the atlas by reference, an overview of
 *     the stage's own made from the terrain;
 *   - the forest canopy and trunk skirt, the river's two layers, the sea's two layers and the surf, each with its game piece's textures
 *     by reference, its materials and its material animations (decoded from the disc and written again with the same values);
 *   - the minimap in the game's colours, the game's building for a base of each node type, the patch of a vanilla start.
 *
 * Nothing of the disc is written: the archives carry texture references (slots of zeros the game fills from the disc), numbers measured
 * on the disc (UVs, material and texture settings, animation keys) and the modder's own pictures.
 */
#ifndef FKST_VG_H
#define FKST_VG_H

#include "fkst.h"
#include "fkst_hsd.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FkstDisc {
    void* u;
    /* "local:<stage>:<piece>" -> the piece's bytes (malloc'd), NULL when empty */
    FkstPieceRead piece;
    /* a file of the disc (record < 0), or one record of a fixed-stride archive (Texture/MINIMAP.MRG), malloc'd */
    uint8_t* (*file)(void* u, const char* path, int record, size_t* n);
    /* bytes of main.dol at a GameCube address; 1 on success */
    int (*dol)(void* u, uint32_t addr, void* dst, size_t n);
    /* message `id` of the game's text bank (ASCII); 1 on success */
    int (*text)(void* u, int id, char* out, size_t n);
} FkstDisc;

typedef struct FkstVg FkstVg;
FkstVg* fkst_vg_new(const FkstDisc* disc);
void fkst_vg_free(FkstVg* vg);

/* Whether `stage` can lend its tiles (0..22 but 16 and 17, whose grounds are modelled corridors), and the tile set read from the disc. */
int fkst_vg_tiles_usable(int stage);
int fkst_vg_tiles_load(FkstVg* vg, int stage, char* why, size_t why_size);

/* Orientations: orient[k] = the image corner (0 top-left, 1 top-right, 2 bottom-right, 3 bottom-left) at cell corner k (NW, NE, SE, SW).
 * 0..3 are the four turns (0 the plain squares' turn: the image's top-left at the south-west corner), 4..7 their mirror images. */
extern const uint8_t fkst_vg_orient[8][4];
#define FKST_TILE_OV(square, orient) ((uint16_t)(1 + (square) * 8 + (orient)))

/* FKST_TILE_RETAIL: a stage started from the tile set's stage keeps that stage's own polygons on this unchanged cell */
enum { FKST_TILE_DRAWN = 1, FKST_TILE_FALLBACK = 2, FKST_TILE_HAND = 4, FKST_TILE_FOREST = 8, FKST_TILE_NEW = 16, FKST_TILE_RETAIL = 32 };
typedef struct FkstTile {
    uint8_t square, orient, flags;
    uint8_t mat[4];    /* the corner materials NW NE SE SW (0xFF none) */
} FkstTile;
/* The ground's tiles for the stage (its tile set must be loaded). Returns the cells with no square that fits (FKST_TILE_FALLBACK). */
int fkst_vg_tiles(FkstVg* vg, const FkstStage* s, FkstTile out[FKST_CELLS][FKST_CELLS]);
/* The atlas's squares (columns x rows) and its pixels (RGBA, malloc'd, for the tab's picker; never written anywhere). */
int fkst_vg_atlas(FkstVg* vg, int stage, uint8_t** rgba, int* w, int* h, int* cols, int* rows);
/* A material's name ("road", "id 3"). */
const char* fkst_vg_mat_name(int mat);

/* Checks of the vanilla-style ground and of a vanilla start, added to `c` (after fkst_check*): patterns the tile set lacks, cells whose
 * id the set has no tile for, a river whose water lies under the ground, the minimap of a changed vanilla start, a patch too long. */
void fkst_vg_check(FkstVg* vg, const FkstStage* s, FkstCheck* c);

/* The piece the stage's mod writes for placement i (FKST_PIECE_VANILLA resolved: the game's own piece (kind NONE: nothing is written) or
 * a generated one where the changes touch it; FKST_GEN_FORT_AUTO and FKST_GEN_BUILDING resolved). `ref` gets the game stage's piece
 * ("local:V:i") when the piece is the game's own. */
void fkst_vg_piece(FkstVg* vg, const FkstStage* s, int i, FkstPiece* out, char ref[32]);
/* A vanilla-style piece (FKST_GEN_V*). 0 and the reason when it cannot be made; 1 and an empty buffer when there is nothing to make (a
 * river piece on a stage without river cells). */
int fkst_vg_archive(FkstVg* vg, const FkstStage* s, int gen, FkstBuf* out, char* why, size_t why_size);
/* Which source a vanilla-style piece takes its textures from ("local:7:2"), for the tab's labels. */
void fkst_vg_source(FkstVg* vg, const FkstStage* s, int gen, char out[32]);
/* The overview picture (256 x 256 RGB, row = z) the ground gets with FKST_OVERVIEW_OWN. */
void fkst_vg_overview(FkstVg* vg, const FkstStage* s, uint8_t rgb[256 * 256 * 3]);
/* The minimap in the game's colours (the tile set's stage's minimap colours per terrain id, else the game's other stages'). */
void fkst_vg_minimap(FkstVg* vg, const FkstStage* s, uint8_t out[FKST_MINIMAP_SIZE]);
/* The same colours as a 96 x 96 RGB picture (90 x 90 used), for the tab's preview. */
void fkst_vg_minimap_rgb(FkstVg* vg, const FkstStage* s, uint8_t rgb[96 * 96 * 3]);
/* An image of a piece of the disc ("local:S:P", image `index` in the reference numbering) as RGBA (malloc'd): the palette's swatches of
 * the game's water and forest. In memory only. */
int fkst_vg_piece_image(FkstVg* vg, const char* src, int index, uint8_t** rgba, int* w, int* h);
/* The tile set's plain square of a terrain id (the forest square for 1), -1 when the set has none: the palette's swatches. */
int fkst_vg_square_of(FkstVg* vg, int tiles, int id);
/* The material whose look cells of `id` take (the id itself when the set has a square for it; walls -1: their neighbours'). */
int fkst_vg_look_of(FkstVg* vg, const FkstStage* s, int id);
/* Whether the stage writes a minimap of its own (a vanilla start keeps the game's until its cells change, FKST_MINIMAP_AUTO). */
int fkst_vg_own_minimap(const FkstStage* s);
/* The game's building for a base of node type `type`: "local:S:P" of a stage whose base of that type has a model (the tile set's
 * stage first). 0 when no stage has one. */
int fkst_vg_building(FkstVg* vg, int prefer_stage, int type, char ref[32]);
/* Fills the texture references of an archive from the disc (the preview; the pixels stay in memory). Returns the slots filled. */
int fkst_vg_fill(FkstVg* vg, uint8_t* arc, size_t n);

/* ---- a stage started from a game stage --------------------------------------------------------------------------------------- */

/* Makes `s` the game stage `stage` (0..22): its terrain and bases (with their names, read only), the donor and tile set, every piece
 * the stage's own (FKST_PIECE_VANILLA), the overview the stage's own. Keeps id, name, mission. */
int fkst_vg_load_vanilla(FkstVg* vg, FkstStage* s, int stage, char* why, size_t why_size);
/* After fkst_load_text of a vanilla start: reads the game stage and puts the project's patch and changed bases on top. */
int fkst_vg_vanilla_resolve(FkstVg* vg, FkstStage* s, char* why, size_t why_size);
/* The stage the base names are shown from when a base has no name of its own (the game's text). */
const char* fkst_base_shown_name(const FkstStage* s, int base);

/* The patch: the changed cells (`ids`: the terrain the mod gets, with the props' footprints) and heights as rectangles, in the stage
 * entry's syntax ("[[30, 50, 30, 89, 99], [40, 41, 0]]"). Returns the entries (-1 past the game's 4096 per list). */
int fkst_patch_cells(const FkstStage* s, const uint8_t ids[FKST_CELLS][FKST_CELLS], FkstBuf* out);
int fkst_patch_heights(const FkstStage* s, FkstBuf* out);
/* Whether a base differs from the game stage's (moved, another type, radius or heading, removed or added). */
int fkst_base_changed(const FkstStage* s, int base);

/* The mod folder's files with the vanilla-style pieces and the vanilla start (fkst_build with the disc). `eff` is the terrain the mod
 * gets (the props' footprints as walls), NULL for the stage's own. */
int fkst_build_vg(const FkstStage* s, const FkstStage* eff, FkstReadFile read_file, FkstVg* vg, FkstOutput* out, char* why, size_t why_size);

/* Lowers the terrain under river cells (ids 17 and 3) into a bed 8 units below its banks, as the game's rivers lie, so the river's water
 * sits between the banks. Returns the grid points changed. */
int fkst_carve_rivers(FkstStage* s);

/* shared with fkst_gen.c */
void fkst_cmpr_image(const uint8_t* rgb, int w, int h, uint8_t* out);
void fkst_minimap_from(const uint8_t* rgb96, uint8_t out[FKST_MINIMAP_SIZE]); /* 96 x 96 RGB (90 x 90 used) */

#ifdef __cplusplus
}
#endif

#endif
