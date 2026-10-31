/*
 * The 3D editor's C side (s3d_gfx.h): triangles for picking, the meshes (DObjs) of a model, drawing one mesh alone.
 */
#include "s3d_gfx.h"

#include "mv_model_priv.h"
#include "mv_stage.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/pobj.h>

/* ---- numbering ----------------------------------------------------------------------------------------------------------------- */

/* The first mesh number of every scene node (-1 for nodes of instance copies and particle or spline joints). Returns the count. */
static int node_first_parts(const MvScene* sc, int* first)
{
    int i, n = 0;

    for (i = 0; i < sc->n_nodes; i++) {
        const MvNode* nd = &sc->nodes[i];
        const HSD_DObjDesc* d;

        first[i] = -1;
        if (nd->dup || nd->joint == NULL || (nd->flags & (JOBJ_PTCL | JOBJ_SPLINE))) {
            continue;
        }
        first[i] = n;
        for (d = nd->joint->u.dobjdesc; d != NULL; d = d->next) {
            n++;
        }
    }
    return n;
}

static void mul_pt(const float* m, const float* p, float* o)
{
    int k;

    for (k = 0; k < 3; k++) {
        o[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
    }
}

static void mul44(const float* a, const float* b, float* o)
{
    int i, j, k;

    for (j = 0; j < 4; j++) {
        for (i = 0; i < 4; i++) {
            float s = 0;

            for (k = 0; k < 4; k++) {
                s += a[k * 4 + i] * b[j * 4 + k];
            }
            o[j * 4 + i] = s;
        }
    }
}

S3dMesh* s3d_mesh_build(MvModel* m)
{
    const MvScene* sc;
    S3dMesh* s;
    int* first;
    int i, nt = 0, k;
    float* vp;
    int* pp;

    if (m == NULL || m->sc == NULL || m->sc->n_nodes <= 0) {
        return NULL;
    }
    sc = m->sc;
    s = (S3dMesh*)calloc(1, sizeof(*s));
    first = (int*)malloc(sizeof(int) * (size_t)sc->n_nodes);
    if (s == NULL || first == NULL) {
        free(s);
        free(first);
        return NULL;
    }
    s->n_parts = node_first_parts(sc, first);
    s->pbox = (float*)malloc(sizeof(float) * 6 * (size_t)(s->n_parts > 0 ? s->n_parts : 1));
    s->pobjs = (int*)calloc((size_t)(s->n_parts > 0 ? s->n_parts : 1), sizeof(int));
    s->joint = (int*)calloc((size_t)(s->n_parts > 0 ? s->n_parts : 1), sizeof(int));
    for (i = 0; i < s->n_parts; i++) {
        s->pbox[i * 6 + 0] = s->pbox[i * 6 + 1] = s->pbox[i * 6 + 2] = FLT_MAX;
        s->pbox[i * 6 + 3] = s->pbox[i * 6 + 4] = s->pbox[i * 6 + 5] = -FLT_MAX;
    }
    for (i = 0; i < sc->n_nodes; i++) {
        const MvNode* nd = &sc->nodes[i];
        const HSD_DObjDesc* d;
        int di = 0;

        if (first[i] < 0) {
            continue;
        }
        for (d = nd->joint->u.dobjdesc; d != NULL; d = d->next, di++) {
            const HSD_PObjDesc* po;

            s->joint[first[i] + di] = i;
            for (po = d->pobjdesc; po != NULL; po = po->next) {
                s->pobjs[first[i] + di]++;
            }
        }
    }
    for (i = 0; i < sc->n_prims; i++) {
        nt += (int)(sc->prims[i].ni / 3);
    }
    s->v = (float*)malloc(sizeof(float) * 9 * (size_t)(nt > 0 ? nt : 1));
    s->part = (int*)malloc(sizeof(int) * (size_t)(nt > 0 ? nt : 1));
    s->bmin[0] = s->bmin[1] = s->bmin[2] = FLT_MAX;
    s->bmax[0] = s->bmax[1] = s->bmax[2] = -FLT_MAX;
    vp = s->v;
    pp = s->part;
    for (i = 0; i < sc->n_prims; i++) {
        const MvPrim* pr = &sc->prims[i];
        float* wv = (float*)malloc(sizeof(float) * 3 * (size_t)(pr->nv > 0 ? pr->nv : 1));
        int part = pr->node >= 0 && pr->node < sc->n_nodes && first[pr->node] >= 0 ? first[pr->node] + pr->dobj_index : -1;
        uint32_t v, t;

        if (wv == NULL) {
            continue;
        }
        /* the vertices in model space, as the scene builder measures its bounds */
        for (v = 0; v < pr->nv; v++) {
            const float* p = pr->pos + v * 3;

            if (pr->skinned) {
                float acc[3] = { 0, 0, 0 }, wsum = 0;

                for (k = 0; k < 4; k++) {
                    float w = pr->weights[v * 4 + k], sm[16], q[3];
                    int j = pr->joints[v * 4 + k];

                    if (w <= 0.0f || j < 0 || j >= sc->n_nodes) {
                        continue;
                    }
                    mul44(sc->nodes[j].world, sc->nodes[j].ibm4, sm);
                    mul_pt(sm, p, q);
                    acc[0] += w * q[0];
                    acc[1] += w * q[1];
                    acc[2] += w * q[2];
                    wsum += w;
                }
                if (wsum > 0) {
                    memcpy(wv + v * 3, acc, sizeof(acc));
                } else {
                    memcpy(wv + v * 3, p, sizeof(float) * 3);
                }
            } else if (pr->node >= 0 && pr->node < sc->n_nodes) {
                mul_pt(sc->nodes[pr->node].world, p, wv + v * 3);
            } else {
                memcpy(wv + v * 3, p, sizeof(float) * 3);
            }
        }
        for (t = 0; t + 2 < pr->ni; t += 3) {
            for (k = 0; k < 3; k++) {
                uint32_t ix = pr->idx[t + k];
                int a;

                if (ix >= pr->nv) {
                    ix = pr->nv > 0 ? pr->nv - 1 : 0;
                }
                for (a = 0; a < 3; a++) {
                    float c = pr->nv > 0 ? wv[ix * 3 + a] : 0.0f;

                    vp[k * 3 + a] = c;
                    if (c < s->bmin[a]) {
                        s->bmin[a] = c;
                    }
                    if (c > s->bmax[a]) {
                        s->bmax[a] = c;
                    }
                    if (part >= 0 && part < s->n_parts) {
                        if (c < s->pbox[part * 6 + a]) {
                            s->pbox[part * 6 + a] = c;
                        }
                        if (c > s->pbox[part * 6 + 3 + a]) {
                            s->pbox[part * 6 + 3 + a] = c;
                        }
                    }
                }
            }
            *pp++ = part < s->n_parts ? part : -1;
            vp += 9;
            s->n_tris++;
        }
        free(wv);
    }
    free(first);
    if (s->n_tris == 0) {
        s->bmin[0] = s->bmin[1] = s->bmin[2] = 0;
        s->bmax[0] = s->bmax[1] = s->bmax[2] = 0;
    }
    return s;
}

void s3d_mesh_free(S3dMesh* s)
{
    if (s == NULL) {
        return;
    }
    free(s->v);
    free(s->part);
    free(s->pbox);
    free(s->pobjs);
    free(s->joint);
    free(s);
}

/* Moller-Trumbore, both faces */
int s3d_mesh_ray(const S3dMesh* s, const float o[3], const float d[3], int only_part, float* t_out, int* part_out)
{
    float best = FLT_MAX;
    int bp = -1, hit = 0, i;

    if (s == NULL) {
        return 0;
    }
    for (i = 0; i < s->n_tris; i++) {
        const float* a = s->v + i * 9;
        float e1[3], e2[3], p[3], q[3], tv[3], det, inv, u, v, t;

        if (only_part >= 0 && s->part[i] != only_part) {
            continue;
        }
        e1[0] = a[3] - a[0], e1[1] = a[4] - a[1], e1[2] = a[5] - a[2];
        e2[0] = a[6] - a[0], e2[1] = a[7] - a[1], e2[2] = a[8] - a[2];
        p[0] = d[1] * e2[2] - d[2] * e2[1];
        p[1] = d[2] * e2[0] - d[0] * e2[2];
        p[2] = d[0] * e2[1] - d[1] * e2[0];
        det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
        if (fabsf(det) < 1e-12f) {
            continue;
        }
        inv = 1.0f / det;
        tv[0] = o[0] - a[0], tv[1] = o[1] - a[1], tv[2] = o[2] - a[2];
        u = (tv[0] * p[0] + tv[1] * p[1] + tv[2] * p[2]) * inv;
        if (u < 0.0f || u > 1.0f) {
            continue;
        }
        q[0] = tv[1] * e1[2] - tv[2] * e1[1];
        q[1] = tv[2] * e1[0] - tv[0] * e1[2];
        q[2] = tv[0] * e1[1] - tv[1] * e1[0];
        v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
        if (v < 0.0f || u + v > 1.0f) {
            continue;
        }
        t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
        if (t > 1e-6f && t < best) {
            best = t;
            bp = s->part[i];
            hit = 1;
        }
    }
    if (hit) {
        *t_out = best;
        if (part_out != NULL) {
            *part_out = bp;
        }
    }
    return hit;
}

/* ---- the runtime tree ---------------------------------------------------------------------------------------------------------- */

typedef struct PartWalk {
    int part;          /* the mesh to keep (-1 all) */
    uint32_t mask;     /* the first model set's PObjs to hide */
    int index;         /* mesh number */
    int pindex;        /* PObj number in the first model set (the mask's count) */
    int first_set;     /* walking the first model set */
    int n, cap;
    HSD_PObj** pobj;
    u16* flags;
} PartWalk;

static void hide(PartWalk* w, HSD_PObj* p)
{
    if (w->n >= w->cap) {
        int cap = w->cap > 0 ? w->cap * 2 : 64;
        HSD_PObj** np = (HSD_PObj**)realloc(w->pobj, sizeof(HSD_PObj*) * (size_t)cap);
        u16* nf;

        if (np == NULL) {
            return;
        }
        w->pobj = np;
        nf = (u16*)realloc(w->flags, sizeof(u16) * (size_t)cap);
        if (nf == NULL) {
            return;
        }
        w->flags = nf;
        w->cap = cap;
    }
    w->pobj[w->n] = p;
    w->flags[w->n] = p->flags;
    w->n++;
}

static void part_walk(HSD_JObj* j, PartWalk* w)
{
    HSD_JObj* c;

    if (j == NULL) {
        return;
    }
    if (!(j->flags & (JOBJ_PTCL | JOBJ_SPLINE)) && union_type_dobj(j)) {
        HSD_DObj* d;

        for (d = j->u.dobj; d != NULL; d = d->next, w->index++) {
            HSD_PObj* p;

            for (p = d->pobj; p != NULL; p = p->next) {
                int masked = w->first_set && w->pindex < 32 && (w->mask & (1u << w->pindex));

                if (w->first_set) {
                    w->pindex++;
                }
                if (masked || (w->part >= 0 && w->index != w->part)) {
                    hide(w, p);
                }
            }
        }
    }
    if (j->flags & JOBJ_INSTANCE) {
        return;
    }
    for (c = j->child; c != NULL; c = c->next) {
        part_walk(c, w);
    }
}

static void walk_sets(MvModel* m, PartWalk* w)
{
    HSD_JObj* set;
    int first = 1;

    for (set = m->root != NULL ? m->root->child : NULL; set != NULL; set = set->next) {
        w->first_set = first;
        part_walk(set, w);
        first = 0;
    }
}

int s3d_model_part_count(MvModel* m)
{
    PartWalk w;

    if (m == NULL || m->root == NULL) {
        return 0;
    }
    memset(&w, 0, sizeof(w));
    w.part = -1; /* hides nothing: only counts */
    walk_sets(m, &w);
    free(w.pobj);
    free(w.flags);
    return w.index;
}

void s3d_draw(MvModel* m, int pass, int part, uint32_t pobj_mask)
{
    PartWalk w;
    int i;

    if (m == NULL || m->root == NULL) {
        return;
    }
    if (part < 0 && pobj_mask == 0) {
        mv_stage_draw(m, pass);
        return;
    }
    memset(&w, 0, sizeof(w));
    w.part = part;
    w.mask = pobj_mask;
    walk_sets(m, &w);
    for (i = 0; i < w.n; i++) {
        w.pobj[i]->flags |= 0xC000; /* POBJ_CULLFRONT | POBJ_CULLBACK: not drawn (mv_stage_draw_masked's way) */
    }
    mv_stage_draw(m, pass);
    for (i = 0; i < w.n; i++) {
        w.pobj[i]->flags = w.flags[i];
    }
    free(w.pobj);
    free(w.flags);
}
