/* fkst_vg's internals shared by fkst_vg.c (tiles, ground, vanilla starts) and fkst_vgw.c (forest, river, sea, surf). */
#ifndef FKST_VG_PRIV_H
#define FKST_VG_PRIV_H

#include "fkst_vg.h"

#define VG_NONE 0xFF
#define VG_SQ 64

typedef struct VgRule {
    int stage, forest, water, n_plain;
    int plain[8][2];
    int n_order;
    int order[8];
} VgRule;

typedef struct VgPat {
    uint8_t m[4];
    int n;
    uint8_t sq[12], ori[12];
    int cnt[12];
    int best;
} VgPat;

typedef struct VgPoly {
    int16_t r, c; /* the cell its middle lies in */
    uint8_t n;
    float p[4][3], uv[4][2];
} VgPoly;

typedef struct VgTiles {
    int stage, state; /* 0 not read, 1 ready, -1 refused */
    char why[200];
    const VgRule* rule;
    int cols, rows, aw, ah, afmt;
    uint32_t rendermode;
    uint8_t present[256];
    int plain[256];
    int forest_sq;
    int npat;
    VgPat pat[256];
    float uv[VG_SQ][4][2];
    uint8_t uvok[VG_SQ][4];
    uint8_t corner[VG_SQ][4];
    uint8_t cornok[VG_SQ];
    float mean[256][3];
    /* the stage's own ground: each grid cell's square and turn (rok: a plain quad of the grid), the corner materials of its terrain */
    uint8_t rsq[FKST_CELLS][FKST_CELLS], rori[FKST_CELLS][FKST_CELLS], rok[FKST_CELLS][FKST_CELLS];
    uint8_t rvm[FKST_VERTS][FKST_VERTS];
    VgPoly* xp; /* its polygons off the grid */
    int nxp, cxp;
    uint8_t* rgba;
} VgTiles;

/* a piece of the disc with its images and meshes, read once */
typedef struct VgPiece {
    char src[24];
    uint8_t* b;
    size_t n;
    FkstArc a;
    int ok, nimg, nmesh;
    FkstImg img[16];
    FkstMesh mesh[16];
} VgPiece;

struct FkstVg {
    FkstDisc d;
    VgTiles t[FKST_VANILLA_LAST + 1];
    VgPiece pc[12];
    int npc;
    int pal_state;
    float pal[FKST_VANILLA_LAST + 1][256][3];
    uint8_t pal_ok[FKST_VANILLA_LAST + 1][256];
    float pal_all[256][3];
    uint8_t pal_all_ok[256];
    int bld_state;
    int8_t btype[FKST_VANILLA_LAST + 1][8];
    uint8_t bmodel[FKST_VANILLA_LAST + 1][8];
};

VgTiles* vg_tiles(FkstVg* vg, int stage);
VgPiece* vg_piece(FkstVg* vg, int stage, int piece);
int vg_image_index(const VgPiece* p, uint32_t desc);
/* the vertex materials of the stage's grid (the rule with the stage's looks) */
void vg_vertex_mats(VgTiles* t, const FkstStage* s, uint8_t vm[FKST_VERTS][FKST_VERTS]);
int vg_look(VgTiles* t, const FkstStage* s, int id);
/* a TObj chain and material copied from a mesh of a piece of the disc, its images as references; returns the MObj */
uint32_t vg_clone_material(FkstHsdW* w, const VgPiece* p, int mesh);
/* which stage lends a role's textures: the tile set's stage when it has the piece, else the first of `fallback` that has it */
int vg_source_stage(FkstVg* vg, int tiles, int piece, const int* fallback, int n_fallback);

int vg_forest(FkstVg* vg, const FkstStage* s, FkstBuf* out, char* why, size_t why_size);
int vg_river(FkstVg* vg, const FkstStage* s, int layer, FkstBuf* out, char* why, size_t why_size);
int vg_sea(FkstVg* vg, const FkstStage* s, int layer, FkstBuf* out, char* why, size_t why_size);
int vg_surf(FkstVg* vg, const FkstStage* s, FkstBuf* out, char* why, size_t why_size);
int vg_is_river(int id);
/* the plain square of terrain id `id` in game stage `stage`'s rule (the table in fkst_vg.c, no disc), -1 when the set has none */
int fkst_vg_rule_square(int stage, int id);

/* ---- the smooth shapes (fkst_vshape.c) ---- */
#define VG_RN 4 /* raster samples a cell */
#define VG_RIVER_NODES 128
#define VG_RIVER_LINES 64
/* the signed distance in cells from the smooth shoreline at every grid point, seaward positive (land cells' points never above 0);
 * 0 (and -99 everywhere) when the stage has no water */
int vg_shore(const FkstStage* s, float S[FKST_VERTS][FKST_VERTS]);
/* the forest cells blurred by a cell, at every grid point (0..1) */
void vg_forest_field(const FkstStage* s, float f[FKST_VERTS][FKST_VERTS]);
/* a river's smoothed centre line between two nodes (forks or free ends), points a cell apart, in cells, with its half-width */
typedef struct VgRLine {
    int n, closed, node[2]; /* node at the first and the last point (-1: a free end) */
    float* p;               /* n x (x, z) */
    float* hw;              /* n half-widths (cells) */
    int curve;              /* 1: drawn as a curve (fkst_curve.c) */
} VgRLine;
typedef struct VgRNode {
    float x, z;
    int deg;
} VgRNode;
typedef struct VgRiverNet {
    int nl, nn;
    VgRLine l[VG_RIVER_LINES];
    VgRNode node[VG_RIVER_NODES];
} VgRiverNet;
int vg_river_net(const FkstStage* s, VgRiverNet* net);
void vg_river_net_free(VgRiverNet* net);
float vg_river_dist(const VgRiverNet* net, float x, float z, float* hw);
/* the curves' part (fkst_curve.c): river curves are lines of their own (their cells left out of the skeleton), coast curves give the
 * shoreline itself */
void vg_curve_mask_rivers(const FkstStage* s, float* raster);
int vg_curve_rivers(const FkstStage* s, VgRiverNet* net);
int vg_curve_has_coast(const FkstStage* s);
void vg_curve_shore_cells(const FkstStage* s, float* raster);
void vg_curve_shore_mask(const FkstStage* s, uint8_t* in);
void vg_curve_shore_exact(const FkstStage* s, const uint8_t* in, float S[FKST_VERTS][FKST_VERTS], uint8_t keep[FKST_VERTS][FKST_VERTS]);
/* the river beds: whether the water of a river cell lies over the ground there (a bed not lowered) */
int vg_river_unlowered(const FkstStage* s, int* cx, int* cz);

#endif
