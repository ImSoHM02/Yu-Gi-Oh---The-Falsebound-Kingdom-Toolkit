/*
 * Posing a model (mv_stage.h): joint edits on top of an animation frame, and the model's own place in a scene. The edits change the
 * runtime joints' rotate/scale values after HSD_JObjAnimAll set the frame's, so the game's own matrix code (classical scale, IK
 * solves, envelopes) builds the result. Before the next pose the values the animation left are put back, so channels the animation
 * does not drive never accumulate edits.
 */
#include "mv_model_priv.h"
#include "mv_stage.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/robj.h>

#define DEG2RAD 0.017453292519943295f
#define RAD2DEG 57.29577951308232f

static int ensure_map(MvModel* m);

/* ---- rotation helpers ----------------------------------------------------------------------------------------------------- */

void mv_mtx3_mul(const float a[9], const float b[9], float out[9])
{
    float t[9];
    int i, j;

    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            t[i * 3 + j] = a[i * 3 + 0] * b[0 * 3 + j] + a[i * 3 + 1] * b[1 * 3 + j] + a[i * 3 + 2] * b[2 * 3 + j];
        }
    }
    memcpy(out, t, sizeof(t));
}

static void rad_to_mtx(float x, float y, float z, float r[9])
{
    float cx = cosf(x), sx = sinf(x), cy = cosf(y), sy = sinf(y), cz = cosf(z), sz = sinf(z);

    /* Rz * Ry * Rx (HSD_MtxSRT without the scale) */
    r[0] = cz * cy;
    r[1] = cz * sx * sy - cx * sz;
    r[2] = cz * cx * sy + sx * sz;
    r[3] = sz * cy;
    r[4] = sz * sx * sy + cx * cz;
    r[5] = sz * cx * sy - sx * cz;
    r[6] = -sy;
    r[7] = cy * sx;
    r[8] = cy * cx;
}

void mv_euler_to_mtx(const float deg[3], float r[9])
{
    rad_to_mtx(deg[0] * DEG2RAD, deg[1] * DEG2RAD, deg[2] * DEG2RAD, r);
}

static void mtx_to_rad(const float r[9], float* x, float* y, float* z)
{
    float sy = -r[6];

    if (sy > 1.0f) {
        sy = 1.0f;
    } else if (sy < -1.0f) {
        sy = -1.0f;
    }
    *y = asinf(sy);
    if (fabsf(sy) < 0.99999f) {
        *x = atan2f(r[7], r[8]);
        *z = atan2f(r[3], r[0]);
    } else { /* gimbal lock: put the whole turn into x */
        *z = 0.0f;
        *x = atan2f(-r[5], r[4]);
    }
}

void mv_mtx_to_euler(const float r[9], float deg[3])
{
    float x, y, z;

    mtx_to_rad(r, &x, &y, &z);
    deg[0] = x * RAD2DEG;
    deg[1] = y * RAD2DEG;
    deg[2] = z * RAD2DEG;
}

void mv_axis_angle_mtx(const float axis[3], float deg, float r[9])
{
    float a = deg * DEG2RAD, c = cosf(a), s = sinf(a), t = 1.0f - c;
    float x = axis[0], y = axis[1], z = axis[2];

    r[0] = t * x * x + c;
    r[1] = t * x * y - s * z;
    r[2] = t * x * z + s * y;
    r[3] = t * x * y + s * z;
    r[4] = t * y * y + c;
    r[5] = t * y * z - s * x;
    r[6] = t * x * z - s * y;
    r[7] = t * y * z + s * x;
    r[8] = t * z * z + c;
}

static void quat_to_mtx(const float q[4], float r[9])
{
    float x = q[0], y = q[1], z = q[2], w = q[3];

    r[0] = 1 - 2 * (y * y + z * z);
    r[1] = 2 * (x * y - z * w);
    r[2] = 2 * (x * z + y * w);
    r[3] = 2 * (x * y + z * w);
    r[4] = 1 - 2 * (x * x + z * z);
    r[5] = 2 * (y * z - x * w);
    r[6] = 2 * (x * z - y * w);
    r[7] = 2 * (y * z + x * w);
    r[8] = 1 - 2 * (x * x + y * y);
}

static void mtx_to_quat(const float r[9], float q[4])
{
    float tr = r[0] + r[4] + r[8];

    if (tr > 0) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s;
        q[0] = (r[7] - r[5]) / s;
        q[1] = (r[2] - r[6]) / s;
        q[2] = (r[3] - r[1]) / s;
    } else if (r[0] > r[4] && r[0] > r[8]) {
        float s = sqrtf(1.0f + r[0] - r[4] - r[8]) * 2.0f;
        q[3] = (r[7] - r[5]) / s;
        q[0] = 0.25f * s;
        q[1] = (r[1] + r[3]) / s;
        q[2] = (r[2] + r[6]) / s;
    } else if (r[4] > r[8]) {
        float s = sqrtf(1.0f + r[4] - r[0] - r[8]) * 2.0f;
        q[3] = (r[2] - r[6]) / s;
        q[0] = (r[1] + r[3]) / s;
        q[1] = 0.25f * s;
        q[2] = (r[5] + r[7]) / s;
    } else {
        float s = sqrtf(1.0f + r[8] - r[0] - r[4]) * 2.0f;
        q[3] = (r[3] - r[1]) / s;
        q[0] = (r[2] + r[6]) / s;
        q[1] = (r[5] + r[7]) / s;
        q[2] = 0.25f * s;
    }
}

int mv_edit_is_identity(const MvJointEdit* e)
{
    return e->rot[0] == 0.0f && e->rot[1] == 0.0f && e->rot[2] == 0.0f && e->scale[0] == 1.0f && e->scale[1] == 1.0f && e->scale[2] == 1.0f &&
           e->trans[0] == 0.0f && e->trans[1] == 0.0f && e->trans[2] == 0.0f;
}

/* ---- joints ------------------------------------------------------------------------------------------------------------------ */

int mv_model_joint_count(const MvModel* m)
{
    return m != NULL && m->sc != NULL ? m->sc->n_nodes : 0;
}

int mv_model_joint_parent(const MvModel* m, int i)
{
    return i >= 0 && i < mv_model_joint_count(m) ? m->sc->nodes[i].parent : -1;
}

uint32_t mv_model_joint_flags(const MvModel* m, int i)
{
    return i >= 0 && i < mv_model_joint_count(m) ? m->sc->nodes[i].flags : 0;
}

int mv_model_joint_game_ik(const MvModel* m, int i)
{
    uint32_t f = mv_model_joint_flags(m, i) & JOBJ_JOINT;

    return f == JOBJ_JOINT1 || f == JOBJ_JOINT2 ? 1 : f == JOBJ_EFFECTOR ? 2 : 0;
}

int mv_model_joint_ik_goal(MvModel* m, int i)
{
    const HSD_RObj* rp;
    HSD_JObj* j;
    int k;

    if (mv_model_joint_game_ik(m, i) != 2 || !ensure_map(m) || (j = m->node_jobj[i]) == NULL) {
        return -1;
    }
    /* the effector's position constraint (HSD_RObjGetGlobalPosition type 1, which the IK solve copies into its translation) */
    for (rp = j->robj; rp != NULL; rp = rp->next) {
        if ((rp->flags & ROBJ_TYPE_MASK) == REFTYPE_JOBJ && (rp->flags & 0x80000000u) && (rp->flags & 0x0FFFFFFF) == 1 && rp->u.jobj != NULL) {
            for (k = 0; k < m->sc->n_nodes; k++) {
                if (m->node_jobj[k] == rp->u.jobj) {
                    return k;
                }
            }
        }
    }
    return -1;
}

int mv_model_joint_has_mesh(const MvModel* m, int i)
{
    const HSD_Joint* j;

    if (i < 0 || i >= mv_model_joint_count(m)) {
        return 0;
    }
    j = m->sc->nodes[i].joint;
    return j != NULL && !(j->flags & (JOBJ_PTCL | JOBJ_SPLINE)) && j->u.dobjdesc != NULL;
}

static void map_walk(MvModel* m, HSD_JObj* j, int* idx, int dup_root)
{
    int n = m->sc->n_nodes;

    for (; j != NULL; j = dup_root ? NULL : j->next) {
        int i = (*idx)++;

        if (i >= n) {
            return;
        }
        m->node_jobj[i] = m->sc->nodes[i].dup ? NULL : j;
        if (j->flags & JOBJ_INSTANCE) {
            if (*idx < n && m->sc->nodes[*idx].dup_root && m->sc->nodes[*idx].parent == i) {
                map_walk(m, j->child, idx, 1);
            }
        } else {
            map_walk(m, j->child, idx, 0);
        }
    }
}

static int ensure_map(MvModel* m)
{
    int idx = 0, n;

    if (m == NULL || m->root == NULL || m->sc == NULL || m->sc->n_nodes == 0) {
        return 0;
    }
    n = m->sc->n_nodes;
    if (m->node_jobj == NULL) {
        m->node_jobj = (HSD_JObj**)calloc((size_t)n, sizeof(HSD_JObj*));
        m->base = (float*)calloc((size_t)n * 10, sizeof(float));
        m->map_gen = m->gen - 1;
        m->base_gen = m->gen - 1;
    }
    if (m->map_gen != m->gen) {
        memset(m->node_jobj, 0, (size_t)n * sizeof(HSD_JObj*));
        map_walk(m, m->root->child, &idx, 0);
        m->map_gen = m->gen;
        m->base_gen = m->gen - 1; /* nothing saved for this tree yet */
    }
    return 1;
}

int mv_model_joint_editable(MvModel* m, int i)
{
    if (!ensure_map(m) || i < 0 || i >= m->sc->n_nodes) {
        return 0;
    }
    return m->node_jobj[i] != NULL;
}

/* ---- the model's place ------------------------------------------------------------------------------------------------------- */

void mv_model_set_transform(MvModel* m, const float t[3], const float r_deg[3], const float s[3])
{
    memcpy(m->xf_t, t, sizeof(m->xf_t));
    memcpy(m->xf_r, r_deg, sizeof(m->xf_r));
    memcpy(m->xf_s, s, sizeof(m->xf_s));
    m->has_xf = 1;
    mv_pose_apply_root(m);
}

void mv_pose_apply_root(MvModel* m)
{
    HSD_JObj* r = m->root;

    if (r == NULL || !m->has_xf) {
        return;
    }
    r->flags &= ~JOBJ_USE_QUATERNION;
    r->translate.x = m->xf_t[0];
    r->translate.y = m->xf_t[1];
    r->translate.z = m->xf_t[2];
    r->rotate.x = m->xf_r[0] * DEG2RAD;
    r->rotate.y = m->xf_r[1] * DEG2RAD;
    r->rotate.z = m->xf_r[2] * DEG2RAD;
    r->rotate.w = 0.0f;
    r->scale.x = m->xf_s[0];
    r->scale.y = m->xf_s[1];
    r->scale.z = m->xf_s[2];
    r->flags |= JOBJ_MTX_DIRTY;
}

/* ---- posing ------------------------------------------------------------------------------------------------------------------ */

static void save_base(MvModel* m)
{
    int i;

    for (i = 0; i < m->sc->n_nodes; i++) {
        HSD_JObj* j = m->node_jobj[i];
        float* b = m->base + (size_t)i * 10;

        if (j == NULL) {
            continue;
        }
        b[0] = j->rotate.x;
        b[1] = j->rotate.y;
        b[2] = j->rotate.z;
        b[3] = j->rotate.w;
        b[4] = j->scale.x;
        b[5] = j->scale.y;
        b[6] = j->scale.z;
        b[7] = j->translate.x;
        b[8] = j->translate.y;
        b[9] = j->translate.z;
    }
    m->base_gen = m->gen;
}

static void restore_base(MvModel* m)
{
    int i;

    for (i = 0; i < m->sc->n_nodes; i++) {
        HSD_JObj* j = m->node_jobj[i];
        const float* b = m->base + (size_t)i * 10;

        if (j == NULL) {
            continue;
        }
        j->rotate.x = b[0];
        j->rotate.y = b[1];
        j->rotate.z = b[2];
        j->rotate.w = b[3];
        j->scale.x = b[4];
        j->scale.y = b[5];
        j->scale.z = b[6];
        j->translate.x = b[7];
        j->translate.y = b[8];
        j->translate.z = b[9];
    }
}

static void edit_joint(HSD_JObj* j, const MvJointEdit* e)
{
    float base[9], ed[9], r[9];

    if (j->flags & JOBJ_USE_QUATERNION) {
        float q[4] = { j->rotate.x, j->rotate.y, j->rotate.z, j->rotate.w };

        quat_to_mtx(q, base);
    } else {
        rad_to_mtx(j->rotate.x, j->rotate.y, j->rotate.z, base);
    }
    mv_euler_to_mtx(e->rot, ed);
    mv_mtx3_mul(base, ed, r);
    if (j->flags & JOBJ_USE_QUATERNION) {
        float q[4];

        mtx_to_quat(r, q);
        j->rotate.x = q[0];
        j->rotate.y = q[1];
        j->rotate.z = q[2];
        j->rotate.w = q[3];
    } else {
        float x, y, z;

        mtx_to_rad(r, &x, &y, &z);
        j->rotate.x = x;
        j->rotate.y = y;
        j->rotate.z = z;
    }
    j->scale.x *= e->scale[0];
    j->scale.y *= e->scale[1];
    j->scale.z *= e->scale[2];
    j->translate.x += e->trans[0];
    j->translate.y += e->trans[1];
    j->translate.z += e->trans[2];
}

/* ---- held items ------------------------------------------------------------------------------------------------------------- */

/* A position constraint of an ordinary joint (not one of the game's IK joints or targets): an RObj of type REFTYPE_JOBJ, constraint 1,
 * that puts the joint's world position on another joint (Dark Magician's staff on hidden joint 144 while the attack throws it). */
static int is_pos_constraint(const HSD_JObj* j, const HSD_RObj* rp)
{
    return (j->flags & JOBJ_JOINT) == 0 && (rp->flags & ROBJ_TYPE_MASK) == REFTYPE_JOBJ && (rp->flags & 0x0FFFFFFF) == 1 && rp->u.jobj != NULL;
}

static int is_held_joint(const MvModel* m, int i)
{
    int k;

    for (k = 0; k < m->n_held_joints; k++) {
        if (m->held_joint[k] == i) {
            return 1;
        }
    }
    return 0;
}

/* Which of those constraints are held items: the ones some animation set switches on and off (an RObj animation track, robj.c
 * RObjUpdateFunc). Constraints no set animates are part of the rig and always on (Dark Magician's root joint 1 and his hidden joints
 * 127 to 129, which the staff arm's IK goal hangs below); they are left alone. Found once per model by attaching every set. */
static void scan_held(MvModel* m)
{
    int s, i, any = 0;

    m->held_scanned = 1;
    m->n_held_joints = 0;
    if (!ensure_map(m)) {
        return;
    }
    for (i = 0; i < m->sc->n_nodes && !any; i++) {
        const HSD_JObj* j = m->node_jobj[i];
        const HSD_RObj* rp;

        for (rp = j != NULL ? j->robj : NULL; rp != NULL; rp = rp->next) {
            any |= is_pos_constraint(j, rp);
        }
    }
    if (!any) {
        return;
    }
    for (s = 0; s < MV_MAX_SETS; s++) {
        if (m->anim_len[s] <= 0) {
            continue;
        }
        mv_model_pose(m, s, 0.0f);
        if (!ensure_map(m)) {
            return;
        }
        for (i = 0; i < m->sc->n_nodes; i++) {
            const HSD_JObj* j = m->node_jobj[i];
            const HSD_RObj* rp;

            for (rp = j != NULL ? j->robj : NULL; rp != NULL; rp = rp->next) {
                if (is_pos_constraint(j, rp) && rp->aobj != NULL && !is_held_joint(m, i) &&
                    m->n_held_joints < (int)(sizeof(m->held_joint) / sizeof(m->held_joint[0]))) {
                    m->held_joint[m->n_held_joints++] = i;
                }
            }
        }
    }
}

static int is_held_constraint(const MvModel* m, int i, const HSD_JObj* j, const HSD_RObj* rp)
{
    return is_pos_constraint(j, rp) && is_held_joint(m, i);
}

int mv_model_held_count(MvModel* m)
{
    return m != NULL && m->held_scanned ? m->n_held_joints : 0;
}

int mv_model_joint_held_goal(MvModel* m, int i)
{
    const HSD_JObj* j;
    const HSD_RObj* rp;
    int k;

    if (!ensure_map(m) || i < 0 || i >= m->sc->n_nodes || (j = m->node_jobj[i]) == NULL) {
        return -1;
    }
    for (rp = j->robj; rp != NULL; rp = rp->next) {
        if (is_pos_constraint(j, rp)) {
            for (k = 0; k < m->sc->n_nodes; k++) {
                if (m->node_jobj[k] == rp->u.jobj) {
                    return k;
                }
            }
        }
    }
    return -1;
}

int mv_model_joint_is_held(MvModel* m, int i)
{
    return m != NULL && m->held_scanned && is_held_joint(m, i);
}

void mv_model_set_keep_held(MvModel* m, int on)
{
    if (m != NULL) {
        m->keep_held = on != 0;
    }
}

/* After the animation set the frame's values: with "keep held items in hand" every such constraint is switched off (the state the
 * other animation sets put it in with their RObj animation); without, the states saved when it was switched off are put back (an
 * animation that drives the constraint sets it again on its own; the rest pose and sets without such a track keep the file's state). */
static void apply_keep_held(MvModel* m)
{
    int i;

    if (m->held_gen != m->gen) { /* a new tree: the file's own state again */
        m->n_held = 0;
        m->held_gen = m->gen;
    }
    if (!m->keep_held) {
        for (i = 0; i < m->n_held; i++) {
            m->held_robj[i]->flags = (m->held_robj[i]->flags & ~0x80000000u) | (m->held_flags[i] & 0x80000000u);
        }
        m->n_held = 0;
        return;
    }
    for (i = 0; i < m->sc->n_nodes; i++) {
        HSD_JObj* j = m->node_jobj[i];
        HSD_RObj* rp;

        for (rp = j != NULL ? j->robj : NULL; rp != NULL; rp = rp->next) {
            if (!is_held_constraint(m, i, j, rp)) {
                continue;
            }
            if (m->n_held < (int)(sizeof(m->held_robj) / sizeof(m->held_robj[0]))) {
                int k;

                for (k = 0; k < m->n_held && m->held_robj[k] != rp; k++) {
                }
                if (k == m->n_held) {
                    m->held_robj[k] = rp;
                    m->held_flags[k] = rp->flags;
                    m->n_held++;
                }
            }
            rp->flags &= ~0x80000000u;
        }
    }
}

void mv_model_apply_pose(MvModel* m, int set, float frame, const MvJointEdit* edits)
{
    int i;

    if (m == NULL || m->root == NULL) {
        return;
    }
    if (!m->held_scanned) {
        scan_held(m); /* builds the tree of every set once: the restore below is skipped (a new tree) */
    }
    if (ensure_map(m) && m->base_gen == m->gen) {
        restore_base(m);
    }
    mv_model_pose(m, set, frame); /* may build a new tree (a new set) */
    if (!ensure_map(m)) {
        return;
    }
    apply_keep_held(m);
    save_base(m);
    mv_pose_apply_root(m);
    if (edits != NULL) {
        for (i = 0; i < m->sc->n_nodes; i++) {
            if (m->node_jobj[i] != NULL && !mv_edit_is_identity(&edits[i])) {
                edit_joint(m->node_jobj[i], &edits[i]);
            }
        }
    }
    /* every matrix again: restored, animated and edited values alike */
    m->root->flags |= JOBJ_MTX_DIRTY;
    for (i = 0; i < m->sc->n_nodes; i++) {
        if (m->node_jobj[i] != NULL) {
            m->node_jobj[i]->flags |= JOBJ_MTX_DIRTY;
        }
    }
}

int mv_model_joint_worlds(MvModel* m, float* world)
{
    int n = mv_model_joint_count(m);
    float* trs;

    if (m == NULL || m->root == NULL || n == 0) {
        return 0;
    }
    trs = (float*)malloc((size_t)n * 10 * sizeof(float));
    HSD_JObjSetupMatrix(m->root);
    mv_scene_pose(m->sc, m->root->child, trs, world);
    free(trs);
    return 1;
}
