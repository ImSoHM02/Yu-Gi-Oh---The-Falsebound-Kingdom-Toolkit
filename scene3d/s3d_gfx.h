/*
 * The 3D editor's C side (s3d_gfx.c): a model's triangles for picking, its single meshes (DObjs) numbered, their bounds, and drawing
 * one mesh of a model alone. Drawing calls HSD: main thread only, never while an engine job runs (the same rules as mv_stage.h).
 *
 * The meshes of a model are numbered the way the game walks a model's parts for its part masks: from the first model set's root joint,
 * depth first, a joint's DObjs in their chain order, no descent below an instance joint; the other model sets follow in their order.
 * Joints of instance copies are not counted (their meshes belong to the joint tree they copy).
 */
#ifndef S3D_GFX_H
#define S3D_GFX_H

#include <stdint.h>

#include "mv_core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct S3dMesh {
    int n_tris;
    float* v;          /* n_tris * 9: the three corners of each triangle in model space (the file's rest pose) */
    int* part;         /* n_tris: the mesh (DObj) number of the triangle, -1 for a triangle of an instance copy */
    int n_parts;       /* meshes (DObjs) of the model, numbered as above */
    float* pbox;       /* n_parts * 6: per mesh min x y z, max x y z (model space; a mesh without triangles has min > max) */
    int* pobjs;        /* n_parts: polygon objects (PObjs) of each mesh */
    int* joint;        /* n_parts: the joint (scene node) the mesh hangs on */
    float bmin[3], bmax[3]; /* every triangle (the model's bounds) */
} S3dMesh;

/* Builds the triangles of a loaded model (needs mv_model_build for the instance numbering). NULL when the model has no geometry. */
S3dMesh* s3d_mesh_build(MvModel* m);
void s3d_mesh_free(S3dMesh* s);

/* Meshes (DObjs) of the model's runtime joint tree, numbered as above (equals S3dMesh.n_parts). */
int s3d_model_part_count(MvModel* m);

/* Draws one pass (0 opaque, 1 translucent) of the model between mv_stage_begin and mv_stage_end: every mesh (part -1) or only mesh
 * `part`; `pobj_mask` hides the PObjs as mv_stage_draw_masked does (a placement's part mask; 0 none). */
void s3d_draw(MvModel* m, int pass, int part, uint32_t pobj_mask);

/* Nearest hit of a ray (origin o, direction d, model space) on the triangles: 1 and the distance along d (in units of |d|) and the hit
 * triangle's mesh number when it hits. `only_part` >= 0 tests only that mesh's triangles. */
int s3d_mesh_ray(const S3dMesh* s, const float o[3], const float d[3], int only_part, float* t_out, int* part_out);

#ifdef __cplusplus
}
#endif

#endif
