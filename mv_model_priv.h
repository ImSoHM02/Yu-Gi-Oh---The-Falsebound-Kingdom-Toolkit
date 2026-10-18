/* Model viewer and extractor, private: the loaded model's state, shared by mv_model.c and mv_export.c. */
#ifndef MV_MODEL_PRIV_H
#define MV_MODEL_PRIV_H

#include "mv_scene.h"

struct MvModel {
    MvEntry entry;
    uint8_t* raw;            /* the archive's bytes, big-endian, kept: the converted structs point into it */
    size_t raw_size;
    DatCtx* ctx;
    SceneData* scene;
    int anim_len[MV_MAX_SETS];
    MvModelInfo info;
    MvScene* sc;             /* the neutral scene (built at load) */
    /* runtime (needs mv_gfx_init) */
    HSD_JObj* root;
    int cur_set;
    int rate_zero;
    /* posing (mv_pose.c): the tree's generation (mv_model_build counts up), the joint of every scene node in it, the pose values the
     * animation left before the edits were applied (restored before the next pose so that edits never pile up), the model's place */
    int gen;
    int map_gen;
    HSD_JObj** node_jobj;   /* n_nodes; NULL for a node of an instance copy */
    float* base;            /* n_nodes * 10: rotate (4), scale (3), translate (3) */
    int base_gen;
    int has_xf;
    float xf_t[3], xf_r[3], xf_s[3];
    /* "keep held items in hand" (mv_pose.c): the position constraints of ordinary joints switched off, with their state before */
    int keep_held;
    int held_scanned;       /* the joints below found (once per model) */
    int n_held_joints;
    int held_joint[16];     /* joints whose position constraint an animation set switches on and off */
    int held_gen;           /* the tree generation the saved states belong to */
    int n_held;
    struct HSD_RObj* held_robj[32];
    uint32_t held_flags[32];
};

/* mv_pose.c: puts the model's own transform on the root joint (after mv_model_build made a new root). */
void mv_pose_apply_root(MvModel* m);

/* One baked animation clip of an animation set: for each sample, each node's translation (3), rotation quaternion (4) and scale (3). */
typedef struct MvAnimClip {
    int set;
    int n_frames;     /* samples */
    float fps;        /* samples per second of game time */
    float* trs;       /* n_frames * n_nodes * 10 */
    float* world;     /* n_frames * n_nodes * 16: the game's matrices of the nodes as drawn (column-major 4x4) */
} MvAnimClip;

/* Samples the animation sets of the model with the game's HSD animation code (needs mv_gfx_init). Returns the clips (free with
 * mv_anim_clips_free), or NULL. `fps` samples per second of game time (the game steps one frame per 1/30 s). */
MvAnimClip* mv_model_bake(MvModel* m, int fps, int* n_clips);
void mv_anim_clips_free(MvAnimClip* c, int n);

#endif
