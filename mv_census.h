/* The animation census (mv_census.c): material, texture and shape animations of an archive, per animation set. */
#ifndef MV_CENSUS_H
#define MV_CENSUS_H

#include <stdio.h>

#include "mv_core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MvCensusCounts {
    int mat_color;      /* material colour / alpha tracks (per DObj and set) */
    int tex_swap;       /* texture layers with an image-swap track (TIMG) over more than one image */
    int tex_scroll;     /* texture layers with translation / scale / rotation tracks only */
    int tex_other;      /* other texture tracks (blend, TEV colours...) */
    int render_anim;    /* channel / TEV register animations */
    int shape;          /* DObjs with shape (blend shape) tracks */
    int sets_with_mat;  /* bit per animation set that has a material animation tree */
    int sets_with_shape;
    int pngs;           /* swap images written */
    int ik_joints;      /* joints of the game's own IK chains (JOBJ_JOINT1/JOINT2) */
    int ik_effectors;   /* their targets (JOBJ_EFFECTOR) */
} MvCensusCounts;

/* Writes one line per animated material, texture layer and shape of the model to `out`; with `png_dir`, the images of every texture-swap
 * table as `<png_dir>/<base>_set<S>_j<J>_d<D>_l<L>_img<K>.png`. Returns 0 on failure. */
int mv_anim_census(MvModel* m, FILE* out, const char* png_dir, const char* base, MvCensusCounts* counts);

#ifdef __cplusplus
}
#endif

#endif
