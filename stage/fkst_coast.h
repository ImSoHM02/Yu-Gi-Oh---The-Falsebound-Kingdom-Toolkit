/*
 * fkst_coast: the automatic sand beach along the coasts and the bridges where a road crosses a river, the way the game's own stages have
 * them (STAGES.md "Beaches and bridges"). Plain C.
 *
 *   - the beach: the game's beaches are wasteland cells (id 4) along the sea, about 2 to 3 cells deep with a wandering inner edge. The
 *     stage keeps what the modder painted; the beach is derived from it: field cells within the width of the smooth shoreline become
 *     wasteland in the terrain the mod gets, except where the modder erased it by hand (FkstCoast.no_beach). Other kinds win.
 *   - the crossings: a road painted across a river cuts the river's middle line into two free ends facing each other. The road cells
 *     between them become river cells (id 17, as under every bridge of the game) in the terrain the mod gets, so the river's strip runs on
 *     under the bridge.
 *   - the bridges: the game's own bridge (stage 14's piece 8, one joint with its deck and sides) by reference, one per crossing, as props of
 *     the stage ([props.stage.<id>] in the stage's entry, group FKST_BRIDGE_GROUP, props FKST_BRIDGE_PROP_FIRST on): turned along the
 *     road, stretched along its length to cover the river (the game stretches its own up to 1.5), standing at the banks' height.
 *
 * What the derived terrain changes is never painted into the stage: switching the beach or the bridges off gives the painted cells back.
 */
#ifndef FKST_COAST_H
#define FKST_COAST_H

#include "fkst.h"
#include "fkst_vg.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FKST_BEACH_W_DEFAULT 2.5f /* the game's sea stages: most often 2 or 3 cells deep (stage 3's mean 2.6) */
#define FKST_BEACH_W_MIN 1.0f
#define FKST_BEACH_W_MAX 6.0f
#define FKST_BRIDGE_MAX 64
#define FKST_BRIDGE_PROP_FIRST 4032 /* the bridges' prop numbers in [props.stage.<id>]: 4032 to 4095 */
#define FKST_BRIDGE_GROUP 19
#define FKST_BRIDGE_ASSET "local:14:8"
#define FKST_BRIDGE_LONGEST 1.5f    /* the game's longest bridge (stage 13) is 1.5 times its length: longer ones warn */
#define FKST_BRIDGE_SCALE_MAX 2.0f  /* never stretched further */
#define FKST_BRIDGE_ANGLE_WARN 30.0f /* the game's bridges cross square; past this the deck's ends stand over the water on one side */

enum { FKST_COAST_BEACH = 1, FKST_COAST_CROSS = 2 };
enum { FKST_BRIDGE_WIDE = 1, FKST_BRIDGE_TOO_WIDE = 2, FKST_BRIDGE_ANGLED = 4 };

/* The bridge model of the disc, measured once: its middle in model space (y 0: the joint's height), its length (local x) and width. */
typedef struct FkstBridgeModel {
    int ok;
    char ref[32];
    float c[3];
    float len, width;
    char why[160];
} FkstBridgeModel;

typedef struct FkstBridge {
    float x, z, y;      /* the automatic middle (world) and the banks' height there */
    float yaw;          /* degrees about the vertical: the deck's length along the road */
    float scale;        /* along its length (1: the game's bridge) */
    float need;         /* the length it needs (world units): the river strip across, the deck's width at the angle, a cell of bank each side */
    float river_w;      /* the river strip's width there (world units) */
    float angle;        /* degrees between the road and the square across the river */
    int cx, cz, cells;  /* a cell of its crossing and the crossing's cells */
    int warn;           /* FKST_BRIDGE_* */
    int edit;           /* the slot of FkstCoast.edit that holds what was done to it by hand, -1 */
    int off;            /* removed by hand */
    float px, pz, pyaw; /* where it stands: the automatic place with the nudge */
} FkstBridge;

typedef struct FkstCoastOut {
    uint8_t ids[FKST_CELLS][FKST_CELLS];  /* the terrain with the beach and the crossings */
    uint8_t flag[FKST_CELLS][FKST_CELLS]; /* FKST_COAST_* */
    int beach_cells, cross_cells;
    int beach_unavailable;                /* the beach is on but the tile set has no sand (wasteland square) */
    int nb;
    FkstBridge b[FKST_BRIDGE_MAX];
} FkstCoastOut;

/* New stages: the beach and the bridges on, the beach 2.5 cells wide. */
void fkst_coast_defaults(FkstStage* s);
/* Whether the stage uses either (a project of an earlier version has both off). */
int fkst_coast_any(const FkstStage* s);
/* Whether a tile set can show the beach: it has a wasteland (sand) square. */
int fkst_coast_beach_ok(int tiles);

/* The beach, the crossings and the bridges of the painted stage. `m` (may be NULL) is the bridge model: without it the bridges are found
 * but take scale 1 and no length warnings. On a stage started from a game stage only what its changes touch: the beach where a changed
 * cell moved the coast, the crossings with a changed cell. */
void fkst_coast_derive(const FkstStage* s, const FkstBridgeModel* m, FkstCoastOut* o);
/* Writes the derived cells into `dst` (a copy of the stage, or of the stage with the props' footprints: their wall cells stay walls). */
void fkst_coast_apply(FkstStage* dst, const FkstCoastOut* o);
/* A copy of `s` with the derived cells (malloc'd; NULL when it has nothing to change: use `s`). */
FkstStage* fkst_coast_stage(const FkstStage* s, const FkstCoastOut* o);

/* The bridge model read from the disc (`vg` NULL: m->ok 0). */
int fkst_coast_bridge_model(FkstVg* vg, FkstBridgeModel* m);
/* The prop of a bridge as the game reads it: position (world units, the model's origin), turn (degrees) and scale. */
void fkst_coast_bridge_prop(const FkstBridge* b, const FkstBridgeModel* m, float pos[3], float rot[3], float scale[3]);
/* The bridges as the stage entry's [props.stage.<id>] section (nothing when none stands): group FKST_BRIDGE_GROUP in placement `place` (-1:
 * the first free one), one prop per bridge not removed. */
void fkst_coast_props_toml(const FkstStage* s, const FkstCoastOut* o, const FkstBridgeModel* m, int place, FkstBuf* out);
/* The checks: a crossing too wide for the game's bridge, one at an angle it cannot cover, the beach on a tile set without sand. */
void fkst_coast_check(const FkstStage* s, const FkstCoastOut* o, const FkstBridgeModel* m, FkstCheck* c);

/* Erases (erase 1) or gives back (0) the automatic beach on the cells within `radius` cells of (fx, fz) (cell units). Returns the cells
 * changed. */
int fkst_coast_paint(FkstStage* s, float fx, float fz, float radius, int erase);
/* The slot of FkstCoast.edit for bridge `b` (made when it has none; -1 when all are taken). */
int fkst_coast_edit_slot(FkstStage* s, const FkstBridge* b);
/* Drops the edit slots that no longer do anything (no nudge, not removed). */
void fkst_coast_tidy(FkstStage* s);

/* The project file: the [coast] section, and one of its lines read back (1 when the line was the coast's). */
void fkst_coast_save(const FkstStage* s, FkstBuf* b);
int fkst_coast_load(FkstStage* s, const char* key, const char* value);

#ifdef __cplusplus
}
#endif

#endif
