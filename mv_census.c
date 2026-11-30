/*
 * The animation census (fk_toolkit --anim-census): which archives carry material animations (colour, alpha, texture scrolls,
 * texture swaps) and shape animations, per animation set, and on which joint and mesh part they sit. Made to answer whether the
 * game's monsters have facial animation data (MANUAL.md "Scene tab", "Expressions"). Walks the converted descriptors only: the
 * material animation tree mirrors the joint tree (one HSD_MatAnim per DObj of the joint, one HSD_TexAnim per texture layer), the
 * shape animation tree likewise (one HSD_ShapeAnim list per DObj).
 */
#include "mv_model_priv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sysdolphin/baselib/aobj.h>
#include <sysdolphin/baselib/fobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/tobj.h>

#include "mv_census.h"

typedef struct CenCtx {
    FILE* out;
    const char* png_dir;
    const char* base;
    int set;
    int joint;          /* preorder joint index of the current walk */
    MvCensusCounts* c;
    int pngs;
} CenCtx;

static unsigned track_mask(const HSD_AObjDesc* a)
{
    unsigned m = 0;
    const HSD_FObjDesc* f;

    if (a == NULL) {
        return 0;
    }
    for (f = a->fobjdesc; f != NULL; f = f->next) {
        if (f->type < 32) {
            m |= 1u << f->type;
        }
    }
    return m;
}

static void put_tracks(FILE* out, unsigned m, const char* const* names, int n)
{
    int i, first = 1;

    for (i = 0; i < 32; i++) {
        if (m & (1u << i)) {
            fprintf(out, "%s%s", first ? "" : ",", i < n && names[i] != NULL ? names[i] : "?");
            first = 0;
        }
    }
}

static const char* const k_mat_tracks[] = { NULL, "amb.r", "amb.g", "amb.b", "dif.r", "dif.g", "dif.b", "spc.r", "spc.g", "spc.b", "alpha", "pe.ref0", "pe.ref1", "pe.dstalpha" };
static const char* const k_tex_tracks[] = { NULL, "TIMG", "trans.u", "trans.v", "scale.u", "scale.v", "rot.x", "rot.y", "rot.z", "blend", "TCLT", "lodbias",
                                            "konst.r", "konst.g", "konst.b", "konst.a", "tev0.r", "tev0.g", "tev0.b", "tev0.a", "tev1.r", "tev1.g", "tev1.b", "tev1.a", "ts_blend" };

static void dump_image(CenCtx* x, const HSD_ImageDesc* img, const HSD_TlutDesc* tl, int joint, int dobj, int layer, int k)
{
    MvImage im;
    char path[600];
    const uint8_t* pal = NULL;
    int n_pal = 0, pal_fmt = 0;

    if (x->png_dir == NULL || img == NULL || img->image_ptr == NULL) {
        return;
    }
    if (tl != NULL && tl->lut != NULL) {
        pal = (const uint8_t*)tl->lut;
        n_pal = tl->n_entries;
        pal_fmt = (int)tl->fmt;
    }
    if (!mv_gx_decode((const uint8_t*)img->image_ptr, (size_t)1 << 26, img->width, img->height, (int)img->format, pal, n_pal, pal_fmt, &im)) {
        return;
    }
    snprintf(path, sizeof(path), "%s/%s_set%d_j%d_d%d_l%d_img%02d.png", x->png_dir, x->base, x->set, joint, dobj, layer, k);
    if (mv_png_write(path, im.rgba, im.w, im.h)) {
        x->pngs++;
    }
    mv_image_free(&im);
}

static void walk_mat(CenCtx* x, const HSD_Joint* j, const HSD_MatAnimJoint* mj)
{
    for (; j != NULL; j = j->next, mj = mj != NULL ? mj->next : NULL) {
        int me = x->joint++;

        if (mj != NULL && !(j->flags & (JOBJ_PTCL | JOBJ_SPLINE))) {
            const HSD_DObjDesc* d = j->u.dobjdesc;
            const HSD_MatAnim* ma = mj->matanim;
            int di = 0;

            for (; ma != NULL; ma = ma->next, d = d != NULL ? d->next : NULL, di++) {
                unsigned mm = track_mask(ma->aobjdesc);
                const HSD_TexAnim* ta;
                int layer = 0;

                if (mm != 0) {
                    fprintf(x->out, "    set %d joint %d dobj %d: material ", x->set, me, di);
                    put_tracks(x->out, mm, k_mat_tracks, (int)(sizeof(k_mat_tracks) / sizeof(k_mat_tracks[0])));
                    fprintf(x->out, "\n");
                    x->c->mat_color++;
                }
                for (ta = ma->texanim; ta != NULL; ta = ta->next, layer++) {
                    unsigned tm = track_mask(ta->aobjdesc);
                    int k;

                    if (tm == 0 && ta->n_imagetbl == 0) {
                        continue;
                    }
                    fprintf(x->out, "    set %d joint %d dobj %d: texture map %d: ", x->set, me, di, (int)ta->id);
                    put_tracks(x->out, tm, k_tex_tracks, (int)(sizeof(k_tex_tracks) / sizeof(k_tex_tracks[0])));
                    fprintf(x->out, "  images %u palettes %u", (unsigned)ta->n_imagetbl, (unsigned)ta->n_tluttbl);
                    if (ta->n_imagetbl > 0 && ta->imagetbl != NULL) {
                        for (k = 0; k < ta->n_imagetbl; k++) {
                            const HSD_ImageDesc* im = ta->imagetbl[k];

                            if (im != NULL) {
                                fprintf(x->out, " [%dx%d f%d]", im->width, im->height, (int)im->format);
                                dump_image(x, im, ta->tluttbl != NULL && k < ta->n_tluttbl ? ta->tluttbl[k] : NULL, me, di, layer, k);
                            }
                        }
                    }
                    fprintf(x->out, "\n");
                    if ((tm & (1u << HSD_A_T_TIMG)) && ta->n_imagetbl > 1) {
                        x->c->tex_swap++;
                    } else if (tm & ((1u << HSD_A_T_TRAU) | (1u << HSD_A_T_TRAV) | (1u << HSD_A_T_SCAU) | (1u << HSD_A_T_SCAV) | (1u << HSD_A_T_ROTZ))) {
                        x->c->tex_scroll++;
                    } else {
                        x->c->tex_other++;
                    }
                }
                if (ma->renderanim != NULL) {
                    x->c->render_anim++;
                    fprintf(x->out, "    set %d joint %d dobj %d: render (channel/TEV register) animation\n", x->set, me, di);
                }
            }
        }
        if (!(j->flags & JOBJ_INSTANCE)) {
            walk_mat(x, j->child, mj != NULL ? mj->child : NULL);
        }
    }
}

static void walk_shape(CenCtx* x, const HSD_Joint* j, const HSD_ShapeAnimJoint* sj)
{
    for (; j != NULL; j = j->next, sj = sj != NULL ? sj->next : NULL) {
        int me = x->joint++;

        if (sj != NULL) {
            const HSD_ShapeAnimDObj* sd;
            int di = 0;

            for (sd = sj->shapeanimdobj; sd != NULL; sd = sd->next, di++) {
                const HSD_ShapeAnim* s;
                int n = 0;
                unsigned m = 0;

                for (s = sd->shapeanim; s != NULL; s = s->next) {
                    m |= track_mask(s->aobjdesc);
                    n++;
                }
                if (m != 0) {
                    fprintf(x->out, "    set %d joint %d dobj %d: shape animation (%d pobj lists, tracks 0x%X)\n", x->set, me, di, n, m);
                    x->c->shape++;
                }
            }
        }
        if (!(j->flags & JOBJ_INSTANCE)) {
            walk_shape(x, j->child, sj != NULL ? sj->child : NULL);
        }
    }
}

int mv_anim_census(MvModel* m, FILE* out, const char* png_dir, const char* base, MvCensusCounts* counts)
{
    CenCtx x;
    int i, s;

    memset(counts, 0, sizeof(*counts));
    memset(&x, 0, sizeof(x));
    x.out = out;
    x.png_dir = png_dir;
    x.base = base;
    x.c = counts;
    if (m->scene->models == NULL) {
        return 0;
    }
    for (i = 0; m->scene->models[i] != NULL; i++) {
        const ModelSetDesc* d = m->scene->models[i];

        for (s = 0; d->matanim != NULL && d->matanim[s] != NULL && s < MV_MAX_SETS; s++) {
            x.set = s;
            x.joint = 0;
            walk_mat(&x, d->joint, d->matanim[s]);
            counts->sets_with_mat |= 1 << s;
        }
        for (s = 0; d->shapeanim != NULL && d->shapeanim[s] != NULL && s < MV_MAX_SETS; s++) {
            x.set = s;
            x.joint = 0;
            walk_shape(&x, d->joint, d->shapeanim[s]);
            counts->sets_with_shape |= 1 << s;
        }
    }
    counts->pngs = x.pngs;
    /* the game's own IK: joints whose turn its solver sets (JOBJ_JOINT1/JOINT2) and the targets (effectors) it aims them at */
    for (i = 0; m->sc != NULL && i < m->sc->n_nodes; i++) {
        uint32_t f = m->sc->nodes[i].flags & JOBJ_JOINT;

        if (m->sc->nodes[i].dup) {
            continue;
        }
        counts->ik_joints += f == JOBJ_JOINT1 || f == JOBJ_JOINT2;
        counts->ik_effectors += f == JOBJ_EFFECTOR;
    }
    if (counts->ik_joints != 0) {
        fprintf(out, "    game IK: %d joints, %d targets\n", counts->ik_joints, counts->ik_effectors);
    }
    return 1;
}
