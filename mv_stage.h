/*
 * The Scene tab's C side: posing a model's joints on top of an animation frame (mv_pose.c), and drawing several models into one
 * picture with a background, the viewer's or a game environment's lights and fog, as a whole view or as one tile of a larger
 * picture (mv_stage.c). Everything here calls HSD: main thread only, never while an engine job runs.
 */
#ifndef MV_STAGE_H
#define MV_STAGE_H

#include "mv_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- posing ------------------------------------------------------------------------------------------------------------ */

/* A joint's change on top of the pose: a rotation in the joint's own frame after the pose's (local = pose * Rz * Ry * Rx, the angles
 * in degrees, the order of the game's own joint rotation), a scale that multiplies the pose's and a move added to its translation. */
typedef struct MvJointEdit {
    float rot[3];
    float scale[3];
    float trans[3];            /* added to the pose's translation (the joint's offset in its parent's frame, model units before the parent's scale) */
} MvJointEdit;

int mv_edit_is_identity(const MvJointEdit* e);

/* The joints of the model in the scene's node order (the glTF export's joint_N): parent (-1 for a root), and whether the joint can be
 * edited (a node of an instance copy shares its joint with the original and cannot). */
int mv_model_joint_count(const MvModel* m);
int mv_model_joint_parent(const MvModel* m, int i);
int mv_model_joint_editable(MvModel* m, int i);
/* Whether a mesh part hangs on the joint (DObjs of the joint itself; skinned meshes hang on the skeleton root). */
int mv_model_joint_has_mesh(const MvModel* m, int i);
/* The joint's HSD_Joint flags, and its part in the game's own IK: 0 none, 1 an IK joint (its turn comes from the game's solver,
 * JOBJ_JOINT1/JOINT2), 2 an IK target (effector) the game aims the chain at. */
uint32_t mv_model_joint_flags(const MvModel* m, int i);
int mv_model_joint_game_ik(const MvModel* m, int i);
/* For a game IK target: the joint whose place it takes every frame (its position constraint), or -1. Moving that joint (Move in the
 * joint list) is how the game's own IK chains are steered: a Move of the target itself is overwritten by the game's solve. */
int mv_model_joint_ik_goal(MvModel* m, int i);

/* The model's place in the scene: translation, rotation (degrees, Rz * Ry * Rx) and scale of its root. */
void mv_model_set_transform(MvModel* m, const float t[3], const float r_deg[3], const float s[3]);

/* Poses the model: animation set `set` (-1 = the file's rest pose) at `frame`, then the edits (`edits` has one entry per joint, or is
 * NULL for none). Edits of a previous call never pile up: the animation's values are put back first. */
void mv_model_apply_pose(MvModel* m, int set, float frame, const MvJointEdit* edits);

/* Held items: position constraints of ordinary joints (not the game's IK joints and targets) that put a joint on another joint, such as
 * Dark Magician's staff (joint 88) on hidden joint 144 while his attack throws it. mv_model_held_count counts them; with keep on
 * (mv_model_set_keep_held, applied by the next mv_model_apply_pose) they are switched off after the animation, the state the model's
 * other animation sets put them in, so the item stays where its own joint puts it (in the hand). */
int mv_model_held_count(MvModel* m);
void mv_model_set_keep_held(MvModel* m, int on);
/* For a joint with a position constraint (an ordinary joint put on another joint): the joint it follows, or -1. Only some of them are
 * held items (mv_model_joint_is_held: an animation set switches it; known after the model's first mv_model_apply_pose). */
int mv_model_joint_held_goal(MvModel* m, int i);
int mv_model_joint_is_held(MvModel* m, int i);

/* World matrices of the current pose, column-major 4x4 per joint (n_joints * 16), as the game computes them (the model's transform
 * included). Returns 0 when the model has no tree. */
int mv_model_joint_worlds(MvModel* m, float* world);

/* ---- rotation helpers (degrees; R = Rz * Ry * Rx, column vectors, row-major 3x3) ---------------------------------------- */
void mv_euler_to_mtx(const float deg[3], float r[9]);
void mv_mtx_to_euler(const float r[9], float deg[3]);
/* r = rotation by `deg` degrees about the unit axis */
void mv_axis_angle_mtx(const float axis[3], float deg, float r[9]);
void mv_mtx3_mul(const float a[9], const float b[9], float out[9]);

/* ---- drawing ----------------------------------------------------------------------------------------------------------- */

/* The camera of one picture. The picture is full_w x full_h pixels; the call draws the sub-rectangle (tile_x, tile_y, tile_w, tile_h) of
 * it into the framebuffer rectangle (vp_x, vp_y, tile_w x tile_h). For the normal view the tile is the whole picture. */
typedef struct MvStageCam {
    float eye[3], target[3];
    float fov_deg;             /* vertical field of view of the whole picture */
    float near_z, far_z;
    int full_w, full_h;
    int tile_x, tile_y, tile_w, tile_h;
    int vp_x, vp_y;
    int native;                /* 1: framebuffer pixel coordinates even in a big window (captures in the framebuffer's corner) */
} MvStageCam;

/* An image for the background, cut into GX textures of at most 1024 x 1024 texels. */
typedef struct MvBackdrop MvBackdrop;
MvBackdrop* mv_backdrop_create(const uint8_t* rgba, int w, int h);
void mv_backdrop_free(MvBackdrop* b);
void mv_backdrop_size(const MvBackdrop* b, int* w, int* h);

enum { MV_FIT_COVER = 0, MV_FIT_CONTAIN = 1, MV_FIT_STRETCH = 2 };

/* The lights and fog of a game environment (one time of day of an arena or a stage), from the tables in main.dol. */
typedef struct MvEnvLight {
    int type;                  /* 0 none, 1 ambient, 2 infinite, 3 point, 4 point + attenuation, 5 spot, 6 spot + attenuation */
    int flags;                 /* the creator flags (LOBJ_DIFFUSE 4, LOBJ_SPECULAR 8, LOBJ_ALPHA 0x10; the shadow bit is dropped) */
    uint8_t color[4];
    float pos[3], interest[3];
    uint32_t desc[6];          /* the type's record, as 32-bit words in host order (3: point {ref_br, ref_dist, dist_func}, 5: spot {cutoff,
                                  spot_func, ref_br, ref_dist, dist_func}, 4 and 6: attenuation {a0, a1, a2, k0, k1, k2}; f32 as bit patterns) */
} MvEnvLight;

typedef struct MvEnv {
    int fog_type;              /* 0 none, 1..5 (the game's fog stage types) */
    uint8_t fog_color[4];
    float fog_start, fog_end;
    MvEnvLight light[8];
} MvEnv;

/* Starts a picture: camera, coordinates; nothing is drawn. Returns 0 when nothing can be drawn. */
int mv_stage_begin(const MvStageCam* cam);
/* Backgrounds (drawn behind everything, no depth). Colours 0..1 RGB. */
void mv_stage_bg_gradient(const float top[3], const float bottom[3]);
void mv_stage_bg_image(MvBackdrop* b, int fit, const float fill[3]);
/* Lights: the viewer's own (an ambient light and one infinite light from the yaw/pitch direction, radians) or a game environment's. */
void mv_stage_lights_viewer(int lit, float ambient, float diffuse, float yaw, float pitch);
void mv_stage_lights_env(const MvEnv* env);
/* Adds a second infinite light (colour 0..1 times strength, from the yaw/pitch direction) to the lights set by one of the above,
 * for what is drawn after it. */
void mv_stage_light_fill(const float color[3], float strength, float yaw, float pitch);
/* Fog for the models drawn after it (NULL = none). */
void mv_stage_fog(const MvEnv* env);
/* Draws one pass of a model: 0 opaque, 1 translucent. */
void mv_stage_draw(MvModel* m, int pass);
/* The same with the PObjs of `mask` hidden (a placement's pobj_mask, counted as the game counts them). */
void mv_stage_draw_masked(MvModel* m, int pass, uint32_t mask);
/* Diagnostics: one line per material of the model (render mode, pixel engine description, textures). */
void mv_model_dump_materials(MvModel* m, void (*out)(void* u, const char* line), void* u);
void mv_stage_end(void);

/* The camera's matrices of the current picture (after mv_stage_begin): view (3x4 row-major) and projection (4x4 row-major, GX). */
void mv_stage_matrices(float view[12], float proj[16]);

/* ---- the game's environments ------------------------------------------------------------------------------------------- */

#define MV_ARENAS 20
#define MV_STAGES 27

typedef struct MvPlacement {
    int model_id;              /* 0x270F = unused */
    float pos[3];
    float rot_deg[3];
    int shown[3];              /* per time of day: 0 hidden, 1 shown, 2 shown in one battle of ten (arenas) */
    int fog[3];                /* takes fog, per time of day */
    uint32_t pobj_mask[3];     /* per time of day: the model's first 32 PObjs that are hidden (bit n = PObj n; 0 = all shown) */
} MvPlacement;

typedef struct MvEnvDef {
    MvPlacement place[20];
    MvEnv env[3];              /* day, evening, night */
} MvEnvDef;

/* Reads arena `i` (stage = 0) or stage `i` (stage = 1) from the disc's main.dol. 0 when out of range or unreadable. */
int mv_env_read(MvDisc* disc, int stage, int i, MvEnvDef* out);

#ifdef __cplusplus
}
#endif

#endif
