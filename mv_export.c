/*
 * Model viewer and extractor: glTF 2.0 export (.gltf + .bin + PNG textures) of a model archive.
 *
 * What is written (docs: README.md "glTF export"): the joint tree as nodes with the rest pose of the file (translation, rotation
 * from the joint's XYZ Euler angles, scale), every DObj/PObj as a mesh primitive (positions, normals, TEXCOORD_0, COLOR_0 where
 * the material uses vertex colours), materials with the first UV texture layer as base colour, envelope (weighted) PObjs as
 * skinned meshes with JOINTS_0/WEIGHTS_0 and the inverse bind matrices of the file, optionally the animation sets baked at a
 * fixed sample rate. Not written: shape animations (morph targets), texture transforms (kept as extras), TEV layers beyond
 * the first (kept as extras), particle and spline joints, lights, fog, cameras.
 */
#include "mv_model_priv.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

int mv_mkdir(const char* dir)
{
    char tmp[512];
    size_t i, n;

    snprintf(tmp, sizeof(tmp), "%s", dir);
    n = strlen(tmp);
    for (i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\' || tmp[i] == '\0') {
            char c = tmp[i];

            tmp[i] = '\0';
#ifdef _WIN32
            if (!(i == 2 && tmp[1] == ':')) {
                _mkdir(tmp);
            }
#else
            mkdir(tmp, 0777);
#endif
            tmp[i] = c;
        }
    }
    return 0;
}

/* ---- string and binary buffers -------------------------------------------------------------------------------------- */

typedef struct Str {
    char* d;
    size_t n, cap;
} Str;

static void str_add(Str* s, const char* fmt, ...)
{
    va_list ap;
    int need;

    va_start(ap, fmt);
    need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (s->n + (size_t)need + 1 > s->cap) {
        s->cap = (s->n + (size_t)need + 1) * 2;
        s->d = (char*)realloc(s->d, s->cap);
    }
    va_start(ap, fmt);
    vsnprintf(s->d + s->n, s->cap - s->n, fmt, ap);
    va_end(ap);
    s->n += (size_t)need;
}

typedef struct Bin {
    uint8_t* d;
    size_t n, cap;
} Bin;

static size_t bin_add(Bin* b, const void* data, size_t n)
{
    size_t off;

    while (b->n % 4 != 0) {
        if (b->n + 1 > b->cap) {
            b->cap = b->cap * 2 + 4096;
            b->d = (uint8_t*)realloc(b->d, b->cap);
        }
        b->d[b->n++] = 0;
    }
    off = b->n;
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2 + 4096;
        b->d = (uint8_t*)realloc(b->d, b->cap);
    }
    memcpy(b->d + b->n, data, n);
    b->n += n;
    return off;
}

typedef struct Doc {
    Str views;   /* bufferViews array body */
    Str accs;    /* accessors array body */
    int n_views, n_accs;
    Bin bin;
} Doc;

enum { CT_UBYTE = 5121, CT_USHORT = 5123, CT_UINT = 5125, CT_FLOAT = 5126 };

static int add_view(Doc* d, const void* data, size_t n, int target)
{
    size_t off = bin_add(&d->bin, data, n);

    str_add(&d->views, "%s{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu", d->n_views ? "," : "", off, n);
    if (target != 0) {
        str_add(&d->views, ",\"target\":%d", target);
    }
    str_add(&d->views, "}");
    return d->n_views++;
}

static int add_acc(Doc* d, int view, int ctype, int count, const char* type, int normalized, const float* mn, const float* mx, int ncomp)
{
    int i;

    str_add(&d->accs, "%s{\"bufferView\":%d,\"componentType\":%d,\"count\":%d,\"type\":\"%s\"", d->n_accs ? "," : "", view, ctype, count, type);
    if (normalized) {
        str_add(&d->accs, ",\"normalized\":true");
    }
    if (mn != NULL && mx != NULL) {
        str_add(&d->accs, ",\"min\":[");
        for (i = 0; i < ncomp; i++) {
            str_add(&d->accs, "%s%.9g", i ? "," : "", (double)mn[i]);
        }
        str_add(&d->accs, "],\"max\":[");
        for (i = 0; i < ncomp; i++) {
            str_add(&d->accs, "%s%.9g", i ? "," : "", (double)mx[i]);
        }
        str_add(&d->accs, "]");
    }
    str_add(&d->accs, "}");
    return d->n_accs++;
}

/* ---- matrices ------------------------------------------------------------------------------------------------------- */

static void invert_affine(const float* m, float* r) /* column-major 4x4, affine */
{
    float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    float id = fabsf(det) > 1e-20f ? 1.0f / det : 0.0f;
    float t[3] = { m[12], m[13], m[14] };

    r[0] = (e * i - f * h) * id;
    r[4] = (c * h - b * i) * id;
    r[8] = (b * f - c * e) * id;
    r[1] = (f * g - d * i) * id;
    r[5] = (a * i - c * g) * id;
    r[9] = (c * d - a * f) * id;
    r[2] = (d * h - e * g) * id;
    r[6] = (b * g - a * h) * id;
    r[10] = (a * e - b * d) * id;
    r[3] = r[7] = r[11] = 0.0f;
    r[12] = -(r[0] * t[0] + r[4] * t[1] + r[8] * t[2]);
    r[13] = -(r[1] * t[0] + r[5] * t[1] + r[9] * t[2]);
    r[14] = -(r[2] * t[0] + r[6] * t[1] + r[10] * t[2]);
    r[15] = 1.0f;
}

static void mul44(const float* a, const float* b, float* r)
{
    int i, j, k;
    float t[16];

    for (j = 0; j < 4; j++) {
        for (i = 0; i < 4; i++) {
            float s = 0;

            for (k = 0; k < 4; k++) {
                s += a[k * 4 + i] * b[j * 4 + k];
            }
            t[j * 4 + i] = s;
        }
    }
    memcpy(r, t, sizeof(t));
}

static void ibm_of(const MvNode* n, float* out)
{
    memcpy(out, n->ibm4, 16 * sizeof(float));
}

/* ---- textures ------------------------------------------------------------------------------------------------------- */

static int write_texture(const MvScene* sc, int i, const char* dir, const char* base)
{
    MvImage im;
    char path[600];
    int ok;

    if (!mv_scene_texture(sc, i, &im)) {
        return 0;
    }
    snprintf(path, sizeof(path), "%s/%s_tex%d.png", dir, base, i);
    ok = mv_png_write(path, im.rgba, im.w, im.h);
    mv_image_free(&im);
    return ok;
}

int mv_export_textures(MvModel* m, const char* dir, const char* base)
{
    int i, n = 0;

    mv_mkdir(dir);
    for (i = 0; i < m->sc->n_texs; i++) {
        n += write_texture(m->sc, i, dir, base);
    }
    return n;
}

/* ---- the document ------------------------------------------------------------------------------------------------------ */

static int wrap_code(int w)
{
    return w == 0 ? 33071 : (w == 2 ? 33648 : 10497);
}

/* ---- envelope DObjs on non-root joints: helper joints -------------------------------------------------------------------

   HSD draws an envelope PObj whose DObj sits on a joint M that is not the skeleton root with the skin matrices
   S_i(t) = W_i(t) * IBM_i * right(t), right(t) = inverse(X(t)) * M(t) (or inverse(X(t) * IBM_X) * M(t)), X the skeleton joint above M
   (pobj.c SetupEnvelopeModelMtx, displayfunc.c _HSD_mkEnvelopeModelNodeMtx). The positions hold right(rest) * v. While M keeps its
   place relative to X, right(t) = right(rest) and glTF's W_i * IBM_i reproduces HSD. When an animation moves M relative to X,
   D(t) = right(t) * inverse(right(rest)) is not the identity, and those vertices are skinned to helper joints instead: per (i, M) pair a
   helper H under joint i, inverse bind matrix IBM_i, local matrix IBM_i * D(t) * inverse(IBM_i) (the identity at rest, so H sits on i in
   the bind and rest poses), so that W_i * local_H * IBM_i * right(rest) * v = W_i * IBM_i * right(t) * v. D(t) can hold a stretch along
   turned axes (Hercules Beetle: scale 0.87 / 1.18), which one translation-rotation-scale node cannot, so H is two nodes (affine_split):
   an outer one (rotation, scale) under joint i and an inner one (rotation) under it, the skin joint of the vertices. */

typedef struct Helpers {
    int n;               /* helper pairs: nodes first + 2k (outer) and first + 2k + 1 (inner), first = after the split joints' nodes */
    int* base;           /* the joint i whose bind pose it shares */
    int* dobj;           /* the DObj's joint M whose right matrix it carries */
    uint16_t** joints;   /* per primitive: JOINTS_0 with helpers, or NULL (the primitive's own) */
    int* mov;            /* per node: for a DObj joint whose right matrix moves, its index among the candidates (below), else -1 */
    int n_mov;           /* candidates: DObj joints with right-matrix primitives (the stride of dm) */
    float** dm;          /* per clip: D(t) per frame and candidate (16 floats each) */
} Helpers;

/* right(t) of primitive p from the node world matrices `world` (n_nodes * 16) */
static void right_of(const MvScene* sc, const MvPrim* p, const float* world, float* r)
{
    float xi[16], nm[16];
    const float* mw = world + (size_t)p->node * 16;
    const float* xw = world + (size_t)p->right_x * 16;

    if (p->right_case == 2) {
        invert_affine(xw, xi);
    } else {
        mul44(xw, sc->nodes[p->right_x].ibm4, nm);
        invert_affine(nm, xi);
    }
    mul44(xi, mw, r);
}

static void helpers_plan(const MvScene* sc, const MvAnimClip* clips, int n_clips, int first, Helpers* h)
{
    int n = sc->n_nodes, i, c, f, k;
    float* rest_world = (float*)malloc((size_t)(n > 0 ? n : 1) * 16 * sizeof(float));
    float* world = (float*)malloc((size_t)(n > 0 ? n : 1) * 16 * sizeof(float));
    int* prim_of = (int*)malloc((size_t)(n > 0 ? n : 1) * sizeof(int)); /* per DObj joint: one of its right-matrix primitives */
    float* rest_inv = NULL;
    int* cand = (int*)malloc((size_t)(n > 0 ? n : 1) * sizeof(int));
    int n_cand = 0;
    float* maxdev;

    memset(h, 0, sizeof(*h));
    h->mov = (int*)malloc((size_t)(n > 0 ? n : 1) * sizeof(int));
    h->joints = (uint16_t**)calloc((size_t)(sc->n_prims > 0 ? sc->n_prims : 1), sizeof(uint16_t*));
    for (i = 0; i < n; i++) {
        memcpy(rest_world + (size_t)i * 16, sc->nodes[i].world, 16 * sizeof(float));
        prim_of[i] = -1;
        h->mov[i] = -1;
    }
    for (i = 0; i < sc->n_prims; i++) {
        const MvPrim* p = &sc->prims[i];

        if (p->skinned && (p->right_case == 2 || p->right_case == 3) && prim_of[p->node] < 0) {
            prim_of[p->node] = i;
            cand[n_cand++] = p->node;
        }
    }
    if (n_cand == 0 || n_clips == 0) {
        free(rest_world);
        free(world);
        free(prim_of);
        free(cand);
        return;
    }
    /* D(t) of every candidate DObj joint at every baked frame */
    rest_inv = (float*)malloc((size_t)n_cand * 16 * sizeof(float));
    maxdev = (float*)calloc((size_t)n_cand, sizeof(float));
    for (k = 0; k < n_cand; k++) {
        float r[16];

        right_of(sc, &sc->prims[prim_of[cand[k]]], rest_world, r);
        invert_affine(r, rest_inv + (size_t)k * 16);
    }
    h->dm = (float**)calloc((size_t)n_clips, sizeof(float*));
    for (c = 0; c < n_clips; c++) {
        h->dm[c] = (float*)malloc((size_t)clips[c].n_frames * (size_t)n_cand * 16 * sizeof(float));
        for (f = 0; f < clips[c].n_frames; f++) {
            memcpy(world, clips[c].world + (size_t)f * (size_t)n * 16, (size_t)n * 16 * sizeof(float));
            for (k = 0; k < n_cand; k++) {
                float r[16], *dmk = h->dm[c] + ((size_t)f * (size_t)n_cand + (size_t)k) * 16;
                int e;

                right_of(sc, &sc->prims[prim_of[cand[k]]], world, r);
                mul44(r, rest_inv + (size_t)k * 16, dmk);
                for (e = 0; e < 16; e++) {
                    /* the 3x3 part is unitless; the translation is in model units */
                    float dev = fabsf(dmk[e] - ((e % 5 == 0) ? 1.0f : 0.0f)) * (e >= 12 ? 0.1f : 1.0f);

                    if (dev > maxdev[k]) {
                        maxdev[k] = dev;
                    }
                }
            }
        }
    }
    /* the candidates whose right matrix moves keep their D(t); h->dm is indexed by the candidate's place among all candidates */
    h->n_mov = n_cand;
    for (k = 0; k < n_cand; k++) {
        if (maxdev[k] > 1e-4f) {
            h->mov[cand[k]] = k;
        }
    }
    /* helpers and the remapped joints of the primitives on moving DObj joints */
    for (i = 0; i < sc->n_prims; i++) {
        const MvPrim* p = &sc->prims[i];
        uint32_t v;

        if (!p->skinned || (p->right_case != 2 && p->right_case != 3) || h->mov[p->node] < 0) {
            continue;
        }
        h->joints[i] = (uint16_t*)malloc((size_t)p->nv * 4 * sizeof(uint16_t));
        for (v = 0; v < p->nv * 4; v++) {
            int base = p->joints[v], q;

            h->joints[i][v] = p->joints[v];
            if (p->weights[v] <= 0.0f) {
                continue;
            }
            for (q = 0; q < h->n; q++) {
                if (h->base[q] == base && h->dobj[q] == p->node) {
                    break;
                }
            }
            if (q == h->n) {
                h->base = (int*)realloc(h->base, (size_t)(h->n + 1) * sizeof(int));
                h->dobj = (int*)realloc(h->dobj, (size_t)(h->n + 1) * sizeof(int));
                h->base[q] = base;
                h->dobj[q] = p->node;
                h->n++;
            }
            h->joints[i][v] = (uint16_t)(first + 2 * q + 1); /* the inner node of the pair */
        }
    }
    free(rest_inv);
    free(maxdev);
    free(rest_world);
    free(world);
    free(prim_of);
    free(cand);
}

static void helpers_free(Helpers* h, const MvScene* sc, int n_clips)
{
    int i;

    for (i = 0; h->joints != NULL && i < sc->n_prims; i++) {
        free(h->joints[i]);
    }
    for (i = 0; h->dm != NULL && i < n_clips; i++) {
        free(h->dm[i]);
    }
    free(h->joints);
    free(h->dm);
    free(h->base);
    free(h->dobj);
    free(h->mov);
}

/* The helper's local matrix at a frame: IBM_i * D * inverse(IBM_i) */
static void helper_local(const MvScene* sc, const Helpers* h, int q, const float* dmk, float* out)
{
    const float* ibm = sc->nodes[h->base[q]].ibm4;
    float b[16], t[16];

    invert_affine(ibm, b);
    mul44(ibm, dmk, t);
    mul44(t, b, out);
}

/* Splits an affine matrix whose 3x3 part may hold a stretch along rotated axes (which one glTF node, translation * rotation * scale,
 * cannot hold) into two nodes: outer = translation * rotation(U) * scale(S), inner = rotation(V^T), so that outer * inner = the matrix
 * (M = U S V^T, a singular value decomposition). V is found by Jacobi rotations of V_prev^T (M^T M) V_prev starting from the previous
 * frame's V, which keeps V, U and S continuous from frame to frame (glTF interpolates each node's values separately); rotations whose
 * angle is undetermined (an isotropic stretch, as at rest) are skipped, so V stays where it was. `vv` (3x3, column-major) is V in and
 * out. outer: translation 3, quaternion 4, scale 3; inner: quaternion 4. */
static void affine_split(const float* a, float* vv, float* outer, float* inner)
{
    double m[3][3], b[3][3], v[3][3], t[3][3], s[3];
    int i, j, k, sweep;
    float rm[16], dummy_t[3], dummy_s[3];

    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            m[i][j] = a[j * 4 + i];
            v[i][j] = vv[j * 3 + i];
        }
    }
    /* b = V^T (M^T M) V */
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            double acc = 0;

            for (k = 0; k < 3; k++) {
                acc += m[k][i] * m[k][j];
            }
            t[i][j] = acc; /* M^T M */
        }
    }
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            double acc = 0;
            int p, q;

            for (p = 0; p < 3; p++) {
                for (q = 0; q < 3; q++) {
                    acc += v[p][i] * t[p][q] * v[q][j];
                }
            }
            b[i][j] = acc;
        }
    }
    for (sweep = 0; sweep < 12; sweep++) {
        int p, q;

        for (p = 0; p < 2; p++) {
            for (q = p + 1; q < 3; q++) {
                double scale = fabs(b[p][p]) + fabs(b[q][q]), th, c, sn;

                if (fabs(b[p][q]) <= 1e-12 * (scale > 0 ? scale : 1.0)) {
                    continue;
                }
                th = 0.5 * atan2(2.0 * b[p][q], b[q][q] - b[p][p]);
                /* the smaller of the two equivalent angles keeps the axes where they were */
                if (th > 0.7853981633974483) {
                    th -= 1.5707963267948966;
                } else if (th < -0.7853981633974483) {
                    th += 1.5707963267948966;
                }
                c = cos(th);
                sn = sin(th);
                /* b = J^T b J, v = v J with J the rotation in the (p, q) plane */
                for (k = 0; k < 3; k++) {
                    double bkp = b[k][p], bkq = b[k][q];

                    b[k][p] = c * bkp - sn * bkq;
                    b[k][q] = sn * bkp + c * bkq;
                }
                for (k = 0; k < 3; k++) {
                    double bpk = b[p][k], bqk = b[q][k];

                    b[p][k] = c * bpk - sn * bqk;
                    b[q][k] = sn * bpk + c * bqk;
                }
                for (k = 0; k < 3; k++) {
                    double vkp = v[k][p], vkq = v[k][q];

                    v[k][p] = c * vkp - sn * vkq;
                    v[k][q] = sn * vkp + c * vkq;
                }
            }
        }
    }
    for (i = 0; i < 3; i++) {
        s[i] = sqrt(b[i][i] > 0 ? b[i][i] : 0);
    }
    /* U = M V S^-1; a reflection (negative determinant) goes into the first scale */
    {
        double u[3][3], det;

        for (i = 0; i < 3; i++) {
            for (j = 0; j < 3; j++) {
                double acc = 0;

                for (k = 0; k < 3; k++) {
                    acc += m[i][k] * v[k][j];
                }
                u[i][j] = s[j] > 1e-12 ? acc / s[j] : (i == j ? 1.0 : 0.0);
            }
        }
        {
            /* an axis stretched to (almost) 0 has no direction of its own: complete U from the other two columns */
            double smax = fmax(s[0], fmax(s[1], s[2]));

            for (j = 0; j < 3; j++) {
                int a = (j + 1) % 3, b = (j + 2) % 3;
                double x, y, z, l;

                if (s[j] > 1e-5 * smax || s[a] <= 1e-5 * smax || s[b] <= 1e-5 * smax) {
                    continue;
                }
                x = u[1][a] * u[2][b] - u[2][a] * u[1][b];
                y = u[2][a] * u[0][b] - u[0][a] * u[2][b];
                z = u[0][a] * u[1][b] - u[1][a] * u[0][b];
                l = sqrt(x * x + y * y + z * z);
                if (l > 0) {
                    u[0][j] = x / l;
                    u[1][j] = y / l;
                    u[2][j] = z / l;
                }
            }
        }
        det =u[0][0] * (u[1][1] * u[2][2] - u[1][2] * u[2][1]) - u[0][1] * (u[1][0] * u[2][2] - u[1][2] * u[2][0]) +
              u[0][2] * (u[1][0] * u[2][1] - u[1][1] * u[2][0]);
        if (det < 0) {
            for (i = 0; i < 3; i++) {
                u[i][0] = -u[i][0];
            }
            s[0] = -s[0];
        }
        memset(rm, 0, sizeof(rm));
        for (i = 0; i < 3; i++) {
            for (j = 0; j < 3; j++) {
                rm[j * 4 + i] = (float)u[i][j];
            }
        }
        rm[15] = 1.0f;
        mv_decompose(rm, dummy_t, outer + 3, dummy_s);
    }
    outer[0] = a[12];
    outer[1] = a[13];
    outer[2] = a[14];
    outer[7] = (float)s[0];
    outer[8] = (float)s[1];
    outer[9] = (float)s[2];
    memset(rm, 0, sizeof(rm));
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            rm[j * 4 + i] = (float)v[j][i]; /* V^T */
            vv[j * 3 + i] = (float)v[i][j];
        }
    }
    rm[15] = 1.0f;
    mv_decompose(rm, dummy_t, inner, dummy_s);
}

static void trs_matrix(const float* v, float* l) /* translation 3, quaternion 4, scale 3 -> column-major 4x4 */
{
    float x = v[3], y = v[4], z = v[5], w = v[6];

    l[0] = (1 - 2 * (y * y + z * z)) * v[7];
    l[1] = (2 * (x * y + z * w)) * v[7];
    l[2] = (2 * (x * z - y * w)) * v[7];
    l[4] = (2 * (x * y - z * w)) * v[8];
    l[5] = (1 - 2 * (x * x + z * z)) * v[8];
    l[6] = (2 * (y * z + x * w)) * v[8];
    l[8] = (2 * (x * z + y * w)) * v[9];
    l[9] = (2 * (y * z - x * w)) * v[9];
    l[10] = (1 - 2 * (x * x + y * y)) * v[9];
    l[3] = l[7] = l[11] = 0.0f;
    l[12] = v[0];
    l[13] = v[1];
    l[14] = v[2];
    l[15] = 1.0f;
}

/* ---- nodes: joints written as two nodes ---------------------------------------------------------------------------------

   A glTF node holds translation * rotation * scale. The game's local matrix of a joint (inverse(parent) * joint) can hold more: a joint
   without the classical-scale flag compensates its parent's accumulated scale (jobj.c HSD_JObjMakeMatrix, mtx.c HSD_MtxSRT), so under
   a parent scaled unevenly its local matrix is a stretch along turned axes, and a parent scaled to 0 along an axis has no inverse.
   Such a joint is written as two nodes: joint_N_stretch (the parent's child: translation, rotation, scale) and joint_N (its child: a
   rotation), whose product is the local matrix (affine_split), so that every joint_N node has the game's matrix. A joint whose local
   matrix one node holds (within 1e-4 at every sample) stays one node. */

typedef struct Layout {
    int n;            /* scene nodes (joint_N) */
    int n_split;      /* joints written as two nodes; their outer nodes are n .. n + n_split - 1 */
    int* split_of;    /* per scene node: its index among the split joints, or -1 */
    int* split_node;  /* per split joint: the scene node */
    int hfirst;       /* the first helper node (n + n_split) */
    int bfirst;       /* the first bind helper node (hfirst + 2 * helper pairs) */
    int n_bind;       /* bind helpers (see "bind helpers" below) */
    int* bind_base;   /* per bind helper: the weighted node whose bind matrix it straightens */
    int* bind_first;  /* per bind helper: its first node */
    int* bind_pair;   /* per bind helper: 1 = two nodes (outer, inner) */
    float* bind_vals; /* per bind helper: its nodes' constant values (2 x 10 floats) */
    int nn;           /* all nodes but the skinned mesh's */
} Layout;

static float trs_loss(const float* l);

/* ---- bind helpers ---------------------------------------------------------------------------------------------------------

   Some joints' inverse bind matrices hold a scale (the game's envelope matrices of scaled joints; 56 monsters). glTF allows that, but a
   tool that builds its skeleton's rest pose from the bind pose cannot always hold it (Blender's bones have no scale at rest), and the
   mesh then moves by (scale - 1) times its distance from the joint. Such a joint's vertices are bound to a bind helper instead: a child
   joint_N_bind with the constant local matrix L = V S^-1 V^T (the bind matrix B = U S V^T straightened: B L = U V^T is a rotation) and the
   inverse bind matrix inverse(B L), so that W L inverse(B L) = W inverse(B): the same skinning, with a bind pose without scale. When S
   is not uniform, L is a stretch along turned axes and the helper is two nodes (joint_N_bind_stretch, joint_N_bind). */

static const float* node_ibm(const MvScene* sc, const Layout* L, const Helpers* h, int k)
{
    if (k < L->n) {
        return sc->nodes[k].ibm4;
    }
    if (k >= L->hfirst && k < L->hfirst + 2 * h->n) {
        return sc->nodes[h->base[(k - L->hfirst) / 2]].ibm4;
    }
    return NULL;
}

static void bind_plan(const MvScene* sc, Layout* L, const Helpers* h, uint16_t** fj)
{
    int nn = L->nn, i, k;
    int* need = (int*)calloc((size_t)(nn > 0 ? nn : 1), sizeof(int));
    float* lm = (float*)malloc((size_t)(nn > 0 ? nn : 1) * 16 * sizeof(float));
    int* skin_of = (int*)malloc((size_t)(nn > 0 ? nn : 1) * sizeof(int));

    L->bfirst = nn;
    L->n_bind = 0;
    L->bind_base = (int*)malloc((size_t)(nn > 0 ? nn : 1) * sizeof(int));
    L->bind_first = (int*)malloc((size_t)(nn > 0 ? nn : 1) * sizeof(int));
    L->bind_pair = (int*)malloc((size_t)(nn > 0 ? nn : 1) * sizeof(int));
    L->bind_vals = (float*)malloc((size_t)(nn > 0 ? nn : 1) * 20 * sizeof(float));
    for (i = 0; i < sc->n_prims; i++) {
        const MvPrim* p = &sc->prims[i];
        const uint16_t* jt = h->joints[i] != NULL ? h->joints[i] : p->joints;
        uint32_t v;

        if (!p->skinned) {
            continue;
        }
        for (v = 0; v < p->nv * 4; v++) {
            if (p->weights[v] > 0.0f && jt[v] < nn) {
                need[jt[v]] = 1;
            }
        }
    }
    for (k = 0; k < nn; k++) {
        const float* ibm = need[k] ? node_ibm(sc, L, h, k) : NULL;
        float b[16], mtb[3][3], dev = 0;
        int r, c;

        skin_of[k] = k;
        if (ibm == NULL) {
            continue;
        }
        mv_affine_inverse(ibm, b);
        for (r = 0; r < 3; r++) {
            for (c = 0; c < 3; c++) {
                mtb[r][c] = b[r * 4] * b[c * 4] + b[r * 4 + 1] * b[c * 4 + 1] + b[r * 4 + 2] * b[c * 4 + 2]; /* B^T B */
                if (fabsf(mtb[r][c] - (r == c ? 1.0f : 0.0f)) > dev) {
                    dev = fabsf(mtb[r][c] - (r == c ? 1.0f : 0.0f));
                }
            }
        }
        if (dev <= 2e-4f) {
            continue;
        }
        {
            /* L = V S^-1 V^T from the singular value decomposition of the bind matrix's 3x3 part (affine_split of B gives V) */
            float vv[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }, outer[10], q[4], s[3], vm[3][3], l[16];
            float* vals = L->bind_vals + (size_t)L->n_bind * 20;
            int j2;

            b[12] = b[13] = b[14] = 0.0f;
            affine_split(b, vv, outer, q);
            s[0] = outer[7], s[1] = outer[8], s[2] = outer[9];
            for (r = 0; r < 3; r++) {
                for (c = 0; c < 3; c++) {
                    vm[r][c] = vv[c * 3 + r];
                }
            }
            if (fabsf(s[0]) < 1e-12f || fabsf(s[1]) < 1e-12f || fabsf(s[2]) < 1e-12f) {
                continue; /* a bind scaled to 0: nothing sensible to straighten */
            }
            memset(l, 0, sizeof(l));
            for (r = 0; r < 3; r++) {
                for (c = 0; c < 3; c++) {
                    float acc = 0;

                    for (j2 = 0; j2 < 3; j2++) {
                        acc += vm[r][j2] / s[j2] * vm[c][j2];
                    }
                    l[c * 4 + r] = acc;
                }
            }
            l[15] = 1.0f;
            memcpy(lm + (size_t)k * 16, l, sizeof(l));
            L->bind_base[L->n_bind] = k;
            L->bind_first[L->n_bind] = L->nn;
            if (trs_loss(l) <= 1e-5f) {
                L->bind_pair[L->n_bind] = 0;
                mv_decompose(l, vals, vals + 3, vals + 7);
                skin_of[k] = L->nn;
                L->nn += 1;
            } else {
                float v2[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };

                L->bind_pair[L->n_bind] = 1;
                affine_split(l, v2, vals, vals + 13);
                vals[10] = vals[11] = vals[12] = 0.0f;
                vals[17] = vals[18] = vals[19] = 1.0f;
                skin_of[k] = L->nn + 1;
                L->nn += 2;
            }
            L->n_bind++;
        }
    }
    /* the primitives' joints: weighted joints with a bind helper move to it */
    for (i = 0; i < sc->n_prims; i++) {
        const MvPrim* p = &sc->prims[i];
        const uint16_t* jt = h->joints[i] != NULL ? h->joints[i] : p->joints;
        uint32_t v;
        int any = 0;

        if (!p->skinned) {
            continue;
        }
        for (v = 0; v < p->nv * 4 && !any; v++) {
            any = p->weights[v] > 0.0f && jt[v] < nn && skin_of[jt[v]] != jt[v];
        }
        if (!any) {
            continue;
        }
        fj[i] = (uint16_t*)malloc((size_t)p->nv * 4 * sizeof(uint16_t));
        for (v = 0; v < p->nv * 4; v++) {
            fj[i][v] = (p->weights[v] > 0.0f && jt[v] < nn) ? (uint16_t)skin_of[jt[v]] : jt[v];
        }
    }
    free(need);
    free(lm);
    free(skin_of);
}

/* the bind helper a node at index j >= bfirst belongs to, and whether it is the second (inner) node of a pair */
static int bind_of_node(const Layout* L, int j, int* second)
{
    int b;

    for (b = 0; b < L->n_bind; b++) {
        if (j >= L->bind_first[b] && j < L->bind_first[b] + 1 + L->bind_pair[b]) {
            *second = j > L->bind_first[b];
            return b;
        }
    }
    *second = 0;
    return -1;
}

static int layout_parent(const MvScene* sc, const Layout* L, const Helpers* h, int j)
{
    if (j < L->n) {
        return L->split_of[j] >= 0 ? L->n + L->split_of[j] : sc->nodes[j].parent;
    }
    if (j < L->hfirst) {
        return sc->nodes[L->split_node[j - L->n]].parent;
    }
    if (L->n_bind > 0 && j >= L->bfirst) {
        int second, b = bind_of_node(L, j, &second);

        return b < 0 ? -1 : (second ? j - 1 : L->bind_base[b]);
    }
    return (j - L->hfirst) % 2 == 0 ? h->base[(j - L->hfirst) / 2] : j - 1;
}

/* the game's local matrix of scene node j from the nodes' world matrices (a pseudo-inverse for a parent scaled to 0) */
static void local_of(const MvScene* sc, const float* worlds, int j, float* l)
{
    int p = sc->nodes[j].parent;
    float pi[16];

    if (p < 0) {
        memcpy(l, worlds + (size_t)j * 16, 16 * sizeof(float));
        return;
    }
    mv_affine_inverse(worlds + (size_t)p * 16, pi);
    mul44(pi, worlds + (size_t)j * 16, l);
}

/* how much of a matrix's 3x3 part one translation-rotation-scale node loses (relative to its largest entry) */
static float trs_loss(const float* l)
{
    static const int ix[9] = { 0, 1, 2, 4, 5, 6, 8, 9, 10 };
    float v[10], r[16], mx = 0, e = 0;
    int k;

    mv_decompose(l, v, v + 3, v + 7);
    trs_matrix(v, r);
    for (k = 0; k < 9; k++) {
        float a = fabsf(l[ix[k]]), d = fabsf(r[ix[k]] - l[ix[k]]);

        if (a > mx) {
            mx = a;
        }
        if (d > e || d != d) {
            e = d != d ? 1e30f : d;
        }
    }
    return mx > 0 ? e / mx : e;
}

static void layout_plan(const MvScene* sc, const MvAnimClip* clips, int n_clips, Layout* L)
{
    int n = sc->n_nodes, i, c, f;
    float* rw = (float*)malloc((size_t)(n > 0 ? n : 1) * 16 * sizeof(float));
    float* worst = (float*)calloc((size_t)(n > 0 ? n : 1), sizeof(float));
    float l[16];

    memset(L, 0, sizeof(*L));
    L->n = n;
    L->split_of = (int*)malloc((size_t)(n > 0 ? n : 1) * sizeof(int));
    L->split_node = (int*)malloc((size_t)(n > 0 ? n : 1) * sizeof(int));
    for (i = 0; i < n; i++) {
        memcpy(rw + (size_t)i * 16, sc->nodes[i].world, 16 * sizeof(float));
    }
    for (i = 0; i < n; i++) {
        local_of(sc, rw, i, l);
        worst[i] = trs_loss(l);
    }
    for (c = 0; c < n_clips; c++) {
        for (f = 0; f < clips[c].n_frames; f++) {
            const float* w = clips[c].world + (size_t)f * (size_t)n * 16;

            for (i = 0; i < n; i++) {
                float e;

                local_of(sc, w, i, l);
                e = trs_loss(l);
                if (e >= 1e30f) {
                    continue; /* the game's matrix is not finite here (a joint under a parent scaled to 0: 0 * 1/0) */
                }
                if (e > worst[i]) {
                    worst[i] = e;
                }
            }
        }
    }
    for (i = 0; i < n; i++) {
        L->split_of[i] = -1;
        if (worst[i] > 1e-4f) {
            L->split_of[i] = L->n_split;
            L->split_node[L->n_split++] = i;
        }
    }
    L->hfirst = n + L->n_split;
    L->nn = L->hfirst;
    free(rw);
    free(worst);
}

/* the split state (affine_split's V, 3x3) of every split joint and helper pair, the identity */
static void vstate_reset(const Layout* L, const Helpers* h, float* vs)
{
    int k;

    for (k = 0; k < L->n_split + h->n; k++) {
        float* v = vs + (size_t)k * 9;

        memset(v, 0, 9 * sizeof(float));
        v[0] = v[4] = v[8] = 1.0f;
    }
}

/* Every node's translation, rotation (x y z w), scale (10 floats) from the game's world matrices of the scene nodes at one sample;
 * dm_frame: the helpers' D matrices of that sample (Helpers.dm at the frame), NULL at the rest pose; vs: the split state, carried from
 * sample to sample. */
static void node_values(const MvScene* sc, const Layout* L, const Helpers* h, const float* worlds, const float* dm_frame, float* vs,
                        const float* fallback, float* out)
{
    int j, k;

    for (j = 0; j < L->n; j++) {
        float l[16], *o = out + (size_t)j * 10;

        local_of(sc, worlds, j, l);
        if (L->split_of[j] < 0) {
            mv_decompose(l, o, o + 3, o + 7);
        } else {
            k = L->split_of[j];
            affine_split(l, vs + (size_t)k * 9, out + (size_t)(L->n + k) * 10, o + 3);
            o[0] = o[1] = o[2] = 0.0f;
            o[7] = o[8] = o[9] = 1.0f;
        }
    }
    for (k = 0; k < h->n; k++) {
        float* vo = out + (size_t)(L->hfirst + 2 * k) * 10;
        float* vi = vo + 10;

        if (dm_frame == NULL) {
            static const float ident[10] = { 0, 0, 0, 0, 0, 0, 1, 1, 1, 1 };

            memcpy(vo, ident, sizeof(ident));
        } else {
            float l[16];

            helper_local(sc, h, k, dm_frame + (size_t)h->mov[h->dobj[k]] * 16, l);
            affine_split(l, vs + (size_t)(L->n_split + k) * 9, vo, vi + 3);
        }
        vi[0] = vi[1] = vi[2] = 0.0f;
        if (dm_frame == NULL) {
            vi[3] = vi[4] = vi[5] = 0.0f;
            vi[6] = 1.0f;
        }
        vi[7] = vi[8] = vi[9] = 1.0f;
    }
    for (k = 0; k < L->n_bind; k++) {
        memcpy(out + (size_t)L->bind_first[k] * 10, L->bind_vals + (size_t)k * 20, (size_t)(1 + L->bind_pair[k]) * 10 * sizeof(float));
    }
    /* A joint under a parent scaled to 0 can get a matrix that is not finite in the game (0 * 1/0 in the parent-scale compensation; seen
     * only on joints without meshes): such a node keeps its previous value. */
    for (j = 0; j < L->nn; j++) {
        float* o = out + (size_t)j * 10;
        int c, bad = 0;

        for (c = 0; c < 10; c++) {
            bad |= !(o[c] == o[c] && fabsf(o[c]) < 1e30f);
        }
        if (bad) {
            static const float ident[10] = { 0, 0, 0, 0, 0, 0, 1, 1, 1, 1 };

            memcpy(o, fallback != NULL ? fallback + (size_t)j * 10 : ident, 10 * sizeof(float));
        }
    }
}

/* world matrices of all nodes (nn * 16) from per-node values, as a glTF reader composes them */
static void layout_chain(const MvScene* sc, const Layout* L, const Helpers* h, const float* vals, float* gw)
{
    int j;

    /* parents can come after their children here (split outer nodes, helpers): resolve in dependency order */
    unsigned char* done = (unsigned char*)calloc((size_t)L->nn, 1);
    int left = L->nn, guard = 0;

    while (left > 0 && guard++ < 64) {
        for (j = 0; j < L->nn; j++) {
            int p;
            float l[16];

            if (done[j]) {
                continue;
            }
            p = layout_parent(sc, L, h, j);
            if (p >= 0 && !done[p]) {
                continue;
            }
            trs_matrix(vals + (size_t)j * 10, l);
            if (p >= 0) {
                mul44(gw + (size_t)p * 16, l, gw + (size_t)j * 16);
            } else {
                memcpy(gw + (size_t)j * 16, l, sizeof(l));
            }
            done[j] = 1;
            left--;
        }
    }
    free(done);
}

static void layout_free(Layout* L)
{
    free(L->split_of);
    free(L->split_node);
    free(L->bind_base);
    free(L->bind_first);
    free(L->bind_pair);
    free(L->bind_vals);
}

/* The inverse bind matrix of every node. A bind matrix that holds a scale is straightened to its rotation (polar decomposition, same
 * translation): tools that build the skeleton's rest from the bind pose drop the scale of each joint's bind relative to its parent
 * (Blender), which then misplaces every joint below it and the mesh with them. The vertices of such a joint are bound to its bind
 * helper (see "bind helpers"), whose inverse bind matrix is already the straightened one, so the skinning is unchanged. */
static void compute_ibms(const MvScene* sc, const Layout* lay_, const Helpers* hp_, const float* restv, const unsigned char* weighted, float* ibms,
                         unsigned char* straightened)
{
    const Layout L0 = *lay_;
    const Layout* lay = &L0;
    int i, n = sc->n_nodes, nj = lay->nn;

    for (i = 0; i < nj; i++) {
        float* o = ibms + (size_t)i * 16;

        if (i < n) {
            ibm_of(&sc->nodes[i], o);
        } else if (i < lay->hfirst) {
            /* a split joint's outer node: in the bind pose it sits at bind(N) * inverse(inner rest rotation) */
            float r[16];
            int N = lay->split_node[i - n];

            trs_matrix(restv + (size_t)N * 10, r);
            mul44(r, sc->nodes[N].ibm4, o);
        } else if (i < lay->bfirst) {
            ibm_of(&sc->nodes[hp_->base[(i - lay->hfirst) / 2]], o);
        } else {
            /* a bind helper's node: inverse(bind of its base * the node's place below the base) */
            int second, b = bind_of_node(lay, i, &second);
            float bb[16], l1[16], l2[16], t[16];

            mv_affine_inverse(node_ibm(sc, lay, hp_, lay->bind_base[b]), bb);
            trs_matrix(lay->bind_vals + (size_t)b * 20, l1);
            if (second) {
                trs_matrix(lay->bind_vals + (size_t)b * 20 + 10, l2);
                mul44(l1, l2, t);
                memcpy(l1, t, sizeof(t));
            }
            mul44(bb, l1, t);
            mv_affine_inverse(t, o);
        }
        straightened[i] = 0;
        {
            float b[16], dev = 0;
            int r, c;

            mv_affine_inverse(o, b);
            for (r = 0; r < 3; r++) {
                for (c = 0; c < 3; c++) {
                    float d2 = b[r * 4] * b[c * 4] + b[r * 4 + 1] * b[c * 4 + 1] + b[r * 4 + 2] * b[c * 4 + 2] - (r == c ? 1.0f : 0.0f);

                    if (fabsf(d2) > dev) {
                        dev = fabsf(d2);
                    }
                }
            }
            if (dev > 2e-4f && !weighted[i]) { /* a node vertices are bound to keeps its matrix (they get a bind helper when it has scale) */
                /* B = U S V^T -> [U V^T | t] */
                float vv[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }, outer[10], q[4], ru[16], rv[16], rot[16], v1[10], v2[10];

                affine_split(b, vv, outer, q);
                memcpy(v1, outer, sizeof(v1));
                v1[0] = v1[1] = v1[2] = 0.0f;
                v1[7] = v1[8] = v1[9] = 1.0f;
                v2[0] = v2[1] = v2[2] = 0.0f;
                memcpy(v2 + 3, q, sizeof(q));
                v2[7] = v2[8] = v2[9] = 1.0f;
                trs_matrix(v1, ru);
                trs_matrix(v2, rv);
                mul44(ru, rv, rot);
                rot[12] = b[12];
                rot[13] = b[13];
                rot[14] = b[14];
                if (fabsf(outer[7]) > 1e-6f && fabsf(outer[8]) > 1e-6f && fabsf(outer[9]) > 1e-6f) {
                    mv_affine_inverse(rot, o);
                    straightened[i] = 1;
                }
            }
        }
    }
}

int mv_export_gltf(MvModel* m, const char* dir, const char* base, const MvExportOptions* opt, MvExportStats* st, char* err, int err_size)
{
    const MvScene* sc = m->sc;
    Doc d;
    Str js = { 0 };
    char path[600];
    int i, k, n = sc->n_nodes;
    int* tex_ok = (int*)calloc((size_t)(sc->n_texs > 0 ? sc->n_texs : 1), sizeof(int));
    int skin_node = -1;
    int* mesh_of_node = (int*)malloc((size_t)(n > 0 ? n : 1) * sizeof(int));
    int n_meshes = 0, skin_mesh = -1;
    Str meshes = { 0 };
    int first_mesh = 1;
    int bytes_written = 0;
    MvExportStats stat;
    FILE* f;
    MvAnimClip* clips = NULL;
    int n_clips = 0;
    Helpers hp;
    Layout lay;
    float* restv;      /* every node's own (rest pose) translation, rotation, scale */
    float* rest_vs;    /* the split state (affine_split's V) of the rest pose: each clip starts from it */
    uint16_t** fj;     /* per primitive: the final JOINTS_0 (bind helpers), or NULL */
    float* ibms;       /* every node's inverse bind matrix */
    unsigned char* straightened; /* per node: its inverse bind matrix was straightened */

    memset(&d, 0, sizeof(d));
    memset(&stat, 0, sizeof(stat));
    for (i = 0; i < n; i++) {
        mesh_of_node[i] = -1;
    }
    mv_mkdir(dir);
    for (i = 0; i < sc->n_texs; i++) {
        tex_ok[i] = write_texture(sc, i, dir, base);
    }
    /* the animations are baked first: the helper joints of non-root envelope DObjs depend on them */
    if (opt != NULL && opt->animations && n > 0) {
        clips = mv_model_bake(m, opt->bake_fps > 0 ? opt->bake_fps : 30, &n_clips);
        if (clips == NULL) {
            n_clips = 0;
        }
    }
    layout_plan(sc, clips, n_clips, &lay);
    helpers_plan(sc, clips, n_clips, lay.hfirst, &hp);
    lay.nn = lay.hfirst + 2 * hp.n;
    fj = (uint16_t**)calloc((size_t)(sc->n_prims > 0 ? sc->n_prims : 1), sizeof(uint16_t*));
    bind_plan(sc, &lay, &hp, fj);
    stat.helper_joints = 2 * hp.n;
    stat.split_joints = lay.n_split;
    stat.bind_helpers = lay.n_bind;
    restv = (float*)malloc((size_t)lay.nn * 10 * sizeof(float));
    rest_vs = (float*)malloc((size_t)(lay.n_split + hp.n + 1) * 9 * sizeof(float));
    vstate_reset(&lay, &hp, rest_vs);
    {
        float* rw = (float*)malloc((size_t)(n > 0 ? n : 1) * 16 * sizeof(float));

        for (i = 0; i < n; i++) {
            memcpy(rw + (size_t)i * 16, sc->nodes[i].world, 16 * sizeof(float));
        }
        node_values(sc, &lay, &hp, rw, NULL, rest_vs, NULL, restv);
        free(rw);
    }
    ibms = (float*)malloc((size_t)lay.nn * 16 * sizeof(float));
    straightened = (unsigned char*)calloc((size_t)lay.nn, 1);
    {
        unsigned char* weighted = (unsigned char*)calloc((size_t)lay.nn, 1);

        for (i = 0; i < sc->n_prims; i++) {
            const MvPrim* p = &sc->prims[i];
            const uint16_t* jt = fj[i] != NULL ? fj[i] : (hp.joints[i] != NULL ? hp.joints[i] : p->joints);
            uint32_t v;

            for (v = 0; p->skinned && v < p->nv * 4; v++) {
                if (p->weights[v] > 0.0f && jt[v] < lay.nn) {
                    weighted[jt[v]] = 1;
                }
            }
        }
        compute_ibms(sc, &lay, &hp, restv, weighted, ibms, straightened);
        free(weighted);
    }
    for (i = 0; i < lay.nn; i++) {
        stat.straightened_binds += straightened[i];
    }
    for (i = 0; i < n; i++) {
        stat.right_moving_dobjs += hp.mov[i] >= 0;
    }

    /* per primitive: accessors */
    {
        int* prim_acc = (int*)calloc((size_t)(sc->n_prims > 0 ? sc->n_prims : 1), 8 * sizeof(int)); /* pos nrm uv col joints weights idx */
        Str skin_prims = { 0 };
        int n_skin_prims = 0;

        for (i = 0; i < sc->n_prims; i++) {
            const MvPrim* p = &sc->prims[i];
            int* a = prim_acc + (size_t)i * 8;
            float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
            uint32_t v;
            int view;

            for (v = 0; v < p->nv; v++) {
                for (k = 0; k < 3; k++) {
                    float x = p->pos[v * 3 + k];

                    if (x < mn[k]) mn[k] = x;
                    if (x > mx[k]) mx[k] = x;
                }
            }
            view = add_view(&d, p->pos, (size_t)p->nv * 12, 34962);
            a[0] = add_acc(&d, view, CT_FLOAT, (int)p->nv, "VEC3", 0, mn, mx, 3);
            a[1] = a[2] = a[3] = a[4] = a[5] = -1;
            if (p->nrm != NULL) {
                a[1] = add_acc(&d, add_view(&d, p->nrm, (size_t)p->nv * 12, 34962), CT_FLOAT, (int)p->nv, "VEC3", 0, NULL, NULL, 0);
            }
            if (p->uv != NULL) {
                a[2] = add_acc(&d, add_view(&d, p->uv, (size_t)p->nv * 8, 34962), CT_FLOAT, (int)p->nv, "VEC2", 0, NULL, NULL, 0);
            }
            if (p->col != NULL && sc->mats[p->material].vertex_color) {
                a[3] = add_acc(&d, add_view(&d, p->col, (size_t)p->nv * 4, 34962), CT_UBYTE, (int)p->nv, "VEC4", 1, NULL, NULL, 0);
            }
            if (p->skinned) {
                a[4] = add_acc(&d, add_view(&d, fj[i] != NULL ? fj[i] : (hp.joints[i] != NULL ? hp.joints[i] : p->joints), (size_t)p->nv * 8, 34962), CT_USHORT,
                               (int)p->nv, "VEC4", 0,
                               NULL, NULL, 0);
                a[5] = add_acc(&d, add_view(&d, p->weights, (size_t)p->nv * 16, 34962), CT_FLOAT, (int)p->nv, "VEC4", 0, NULL, NULL, 0);
            }
            if (p->nv <= 65535) {
                uint16_t* idx16 = (uint16_t*)malloc((size_t)p->ni * 2);
                uint32_t q;

                for (q = 0; q < p->ni; q++) {
                    idx16[q] = (uint16_t)p->idx[q];
                }
                a[6] = add_acc(&d, add_view(&d, idx16, (size_t)p->ni * 2, 34963), CT_USHORT, (int)p->ni, "SCALAR", 0, NULL, NULL, 0);
                free(idx16);
            } else {
                a[6] = add_acc(&d, add_view(&d, p->idx, (size_t)p->ni * 4, 34963), CT_UINT, (int)p->ni, "SCALAR", 0, NULL, NULL, 0);
            }
            stat.prims++;
            stat.verts += (int)p->nv;
            stat.tris += (int)(p->ni / 3);
            if (p->skinned) {
                stat.skinned_prims++;
            }
        }

        /* meshes: one per node for its rigid primitives, one shared (skinned) for the envelope primitives */
        str_add(&meshes, "");
        for (i = 0; i < n; i++) {
            int any = 0;
            Str one = { 0 };

            for (k = 0; k < sc->n_prims; k++) {
                const MvPrim* p = &sc->prims[k];
                int* a = prim_acc + (size_t)k * 8;

                if (p->node != i || p->skinned) {
                    continue;
                }
                str_add(&one, "%s{\"attributes\":{\"POSITION\":%d", any ? "," : "", a[0]);
                if (a[1] >= 0) str_add(&one, ",\"NORMAL\":%d", a[1]);
                if (a[2] >= 0) str_add(&one, ",\"TEXCOORD_0\":%d", a[2]);
                if (a[3] >= 0) str_add(&one, ",\"COLOR_0\":%d", a[3]);
                str_add(&one, "},\"indices\":%d,\"material\":%d,\"mode\":4}", a[6], p->material);
                any = 1;
            }
            if (any) {
                str_add(&meshes, "%s{\"name\":\"mesh_%d\",\"primitives\":[%s]}", first_mesh ? "" : ",", i, one.d);
                first_mesh = 0;
                mesh_of_node[i] = n_meshes++;
            }
            free(one.d);
        }
        for (k = 0; k < sc->n_prims; k++) {
            const MvPrim* p = &sc->prims[k];
            int* a = prim_acc + (size_t)k * 8;

            if (!p->skinned) {
                continue;
            }
            str_add(&skin_prims, "%s{\"attributes\":{\"POSITION\":%d", n_skin_prims ? "," : "", a[0]);
            if (a[1] >= 0) str_add(&skin_prims, ",\"NORMAL\":%d", a[1]);
            if (a[2] >= 0) str_add(&skin_prims, ",\"TEXCOORD_0\":%d", a[2]);
            if (a[3] >= 0) str_add(&skin_prims, ",\"COLOR_0\":%d", a[3]);
            str_add(&skin_prims, ",\"JOINTS_0\":%d,\"WEIGHTS_0\":%d},\"indices\":%d,\"material\":%d,\"mode\":4}", a[4], a[5], a[6], p->material);
            n_skin_prims++;
        }
        if (n_skin_prims > 0) {
            str_add(&meshes, "%s{\"name\":\"skinned\",\"primitives\":[%s]}", first_mesh ? "" : ",", skin_prims.d);
            first_mesh = 0;
            skin_mesh = n_meshes++;
            skin_node = lay.nn;
        }
        free(skin_prims.d);
        free(prim_acc);
    }
    stat.meshes = n_meshes;

    /* skin check: in the rest pose a joint's world matrix times its inverse bind matrix should be the identity for the joints that
     * vertices use */
    if (skin_node >= 0) {
        int* used = (int*)calloc((size_t)n, sizeof(int));
        float worst = 0;

        for (i = 0; i < sc->n_prims; i++) {
            const MvPrim* p = &sc->prims[i];
            uint32_t v;
            int prim_bad = 0;

            if (!p->skinned) {
                continue;
            }
            for (v = 0; v < p->nv; v++) {
                for (k = 0; k < 4; k++) {
                    if (p->weights[v * 4 + k] > 0) {
                        used[p->joints[v * 4 + k]] = 1;
                    }
                }
            }
            (void)prim_bad;
        }
        for (i = 0; i < n; i++) {
            float ib[16], prod[16];
            int r;

            if (!used[i]) {
                continue;
            }
            ibm_of(&sc->nodes[i], ib);
            mul44(sc->nodes[i].world, ib, prod);
            for (r = 0; r < 16; r++) {
                float e = fabsf(prod[r] - ((r % 5 == 0) ? 1.0f : 0.0f));

                if (e > worst) {
                    worst = e;
                }
            }
        }
        stat.skin_bind_error = worst;
        free(used);
    }

    /* nodes */
    str_add(&js, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"fk_modelview (Yu-Gi-Oh! The Falsebound Kingdom model extractor)\"");
    str_add(&js, ",\"extras\":{\"source\":\"%s\",\"entry\":\"%s\"}}", m->entry.path, m->entry.label);
    str_add(&js, ",\"scene\":0,\"scenes\":[{\"nodes\":[");
    {
        int first = 1;

        for (i = 0; i < lay.nn; i++) {
            if (layout_parent(sc, &lay, &hp, i) < 0) {
                str_add(&js, "%s%d", first ? "" : ",", i);
                first = 0;
            }
        }
        if (skin_node >= 0) {
            str_add(&js, "%s%d", first ? "" : ",", skin_node);
        }
    }
    str_add(&js, "]}],\"nodes\":[");
    for (i = 0; i < lay.nn; i++) {
        const float* v = restv + (size_t)i * 10;
        int c, first = 1;

        if (i < n) {
            str_add(&js, "%s{\"name\":\"joint_%d\"", i ? "," : "", i);
        } else if (i < lay.hfirst) {
            str_add(&js, ",{\"name\":\"joint_%d_stretch\"", lay.split_node[i - n]);
        } else if (i >= lay.bfirst) {
            int second, b = bind_of_node(&lay, i, &second), k2 = lay.bind_base[b];

            if (k2 < n) {
                str_add(&js, ",{\"name\":\"joint_%d_bind%s\"", k2, lay.bind_pair[b] && !second ? "_stretch" : "");
            } else {
                int q = (k2 - lay.hfirst) / 2;

                str_add(&js, ",{\"name\":\"joint_%d_dobj_%d_bind%s\"", hp.base[q], hp.dobj[q], lay.bind_pair[b] && !second ? "_stretch" : "");
            }
        } else {
            int q = (i - lay.hfirst) / 2;

            /* helper joints (see "helper joints" above), a pair: the outer node holds rotation and stretch, the inner one (the skin joint
             * of the vertices) a rotation; both the identity at rest, animated by the clips */
            str_add(&js, ",{\"name\":\"joint_%d_dobj_%d%s\"", hp.base[q], hp.dobj[q], (i - lay.hfirst) % 2 == 0 ? "_stretch" : "");
        }
        str_add(&js, ",\"translation\":[%.9g,%.9g,%.9g],\"rotation\":[%.9g,%.9g,%.9g,%.9g],\"scale\":[%.9g,%.9g,%.9g]", (double)v[0], (double)v[1],
                (double)v[2], (double)v[3], (double)v[4], (double)v[5], (double)v[6], (double)v[7], (double)v[8], (double)v[9]);
        for (c = 0; c < lay.nn; c++) {
            if (layout_parent(sc, &lay, &hp, c) == i) {
                str_add(&js, "%s%d", first ? ",\"children\":[" : ",", c);
                first = 0;
            }
        }
        if (!first) {
            str_add(&js, "]");
        }
        if (i < n) {
            const MvNode* nd = &sc->nodes[i];

            if (mesh_of_node[i] >= 0) {
                str_add(&js, ",\"mesh\":%d", mesh_of_node[i]);
            }
            str_add(&js, ",\"extras\":{\"hsd_flags\":%u%s%s%s}}", (unsigned)nd->flags, nd->hidden ? ",\"hidden\":true" : "",
                    lay.split_of[i] >= 0 ? ",\"split\":true" : "", straightened[i] ? ",\"ibm_straightened\":true" : "");
        } else if (i < lay.hfirst) {
            str_add(&js, ",\"extras\":{\"stretch_of\":%d}}", lay.split_node[i - n]);
        } else if (i >= lay.bfirst) {
            int second, b = bind_of_node(&lay, i, &second);

            str_add(&js, ",\"extras\":{\"bind_of\":%d}}", lay.bind_base[b]);
        } else {
            int q = (i - lay.hfirst) / 2;

            str_add(&js, ",\"extras\":{\"helper_of\":%d,\"dobj_joint\":%d}}", hp.base[q], hp.dobj[q]);
        }
    }
    if (skin_node >= 0) {
        str_add(&js, ",{\"name\":\"skinned_meshes\",\"mesh\":%d,\"skin\":0}", skin_mesh);
    }
    str_add(&js, "]");
    if (n_meshes > 0) {
        str_add(&js, ",\"meshes\":[%s]", meshes.d);
    }
    if (skin_node >= 0) {
        int nj = lay.nn;
        int view, acc;

        view = add_view(&d, ibms, (size_t)nj * 64, 0);
        acc = add_acc(&d, view, CT_FLOAT, nj, "MAT4", 0, NULL, NULL, 0);
        str_add(&js, ",\"skins\":[{\"inverseBindMatrices\":%d,\"joints\":[", acc);
        for (i = 0; i < nj; i++) {
            str_add(&js, "%s%d", i ? "," : "", i);
        }
        str_add(&js, "]}]");
        stat.skins = 1;
    }

    /* materials, textures, images, samplers */
    {
        int* tex_of_mat = (int*)malloc((size_t)(sc->n_mats > 0 ? sc->n_mats : 1) * sizeof(int));
        int n_gtex = 0;
        Str texs = { 0 }, samplers = { 0 };
        int n_samp = 0;
        int sampler_key[64][2];

        for (i = 0; i < sc->n_mats; i++) {
            const MvMaterial* mt = &sc->mats[i];
            int s;

            tex_of_mat[i] = -1;
            if (mt->tex < 0 || !tex_ok[mt->tex]) {
                continue;
            }
            for (s = 0; s < n_samp; s++) {
                if (sampler_key[s][0] == mt->wrap_s && sampler_key[s][1] == mt->wrap_t) {
                    break;
                }
            }
            if (s == n_samp && n_samp < 64) {
                sampler_key[n_samp][0] = mt->wrap_s;
                sampler_key[n_samp][1] = mt->wrap_t;
                str_add(&samplers, "%s{\"magFilter\":9729,\"minFilter\":9987,\"wrapS\":%d,\"wrapT\":%d}", n_samp ? "," : "", wrap_code(mt->wrap_s),
                        wrap_code(mt->wrap_t));
                n_samp++;
            }
            for (k = 0; k < i; k++) {
                if (tex_of_mat[k] >= 0 && sc->mats[k].tex == mt->tex && sc->mats[k].wrap_s == mt->wrap_s && sc->mats[k].wrap_t == mt->wrap_t) {
                    tex_of_mat[i] = tex_of_mat[k];
                    break;
                }
            }
            if (tex_of_mat[i] < 0) {
                str_add(&texs, "%s{\"source\":%d,\"sampler\":%d}", n_gtex ? "," : "", mt->tex, s < 64 ? s : 0);
                tex_of_mat[i] = n_gtex++;
            }
        }
        str_add(&js, ",\"materials\":[");
        for (i = 0; i < sc->n_mats; i++) {
            const MvMaterial* mt = &sc->mats[i];
            int l;
            const char* mode = "OPAQUE";

            if (mt->blend) {
                mode = "BLEND";
            } else if (mt->texedge && mt->tex >= 0 && sc->texs[mt->tex].has_alpha) {
                mode = "MASK";
            }
            str_add(&js, "%s{\"name\":\"mat_%d\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[%.5g,%.5g,%.5g,%.5g],\"metallicFactor\":0,\"roughnessFactor\":1",
                    i ? "," : "", i, (double)mt->base[0], (double)mt->base[1], (double)mt->base[2], (double)(mt->blend ? mt->base[3] : 1.0f));
            if (tex_of_mat[i] >= 0) {
                str_add(&js, ",\"baseColorTexture\":{\"index\":%d,\"texCoord\":0}", tex_of_mat[i]);
            }
            str_add(&js, "},\"alphaMode\":\"%s\",\"doubleSided\":%s", mode, mt->double_sided ? "true" : "false");
            str_add(&js, ",\"extras\":{\"hsd_rendermode\":%u,\"layers\":[", (unsigned)mt->rendermode);
            for (l = 0; l < mt->n_layers; l++) {
                str_add(&js, "%s{\"texture\":%d,\"coord\":%d,\"colormap\":%d,\"lightmap\":%d,\"scale\":[%.5g,%.5g,%.5g],\"translate\":[%.5g,%.5g,%.5g]}", l ? "," : "",
                        mt->layer[l].tex, mt->layer[l].coord, mt->layer[l].colormap, mt->layer[l].lightmap, (double)mt->layer[l].scale[0],
                        (double)mt->layer[l].scale[1], (double)mt->layer[l].scale[2], (double)mt->layer[l].trans[0], (double)mt->layer[l].trans[1],
                        (double)mt->layer[l].trans[2]);
            }
            str_add(&js, "]}}");
        }
        str_add(&js, "]");
        if (n_gtex > 0) {
            str_add(&js, ",\"textures\":[%s],\"samplers\":[%s],\"images\":[", texs.d, samplers.d);
            for (i = 0; i < sc->n_texs; i++) {
                str_add(&js, "%s{\"uri\":\"%s_tex%d.png\"}", i ? "," : "", base, i);
            }
            str_add(&js, "]");
        }
        stat.materials = sc->n_mats;
        for (i = 0; i < sc->n_texs; i++) {
            stat.textures += tex_ok[i];
        }
        free(texs.d);
        free(samplers.d);
        free(tex_of_mat);
    }

    /* check of the rest pose: the nodes' own values composed as a glTF reader does, against the game's matrices */
    {
        float* gw = (float*)malloc((size_t)lay.nn * 16 * sizeof(float));

        layout_chain(sc, &lay, &hp, restv, gw);
        for (i = 0; i < n; i++) {
            for (k = 0; k < 16; k++) {
                float dv = fabsf(gw[(size_t)i * 16 + k] - sc->nodes[i].world[k]);

                if (dv > stat.anim_error && sc->nodes[i].world[k] == sc->nodes[i].world[k]) {
                    stat.anim_error = dv;
                }
            }
        }
        free(gw);
    }

    /* baked animations */
    if (clips != NULL && n_clips > 0) {
        static const int comps[3] = { 3, 4, 3 };
        static const char* paths[3] = { "translation", "rotation", "scale" };
        static const char* types[3] = { "VEC3", "VEC4", "VEC3" };
        Str anims = { 0 };
        int c, nn = lay.nn;
        float* vs = (float*)malloc((size_t)(lay.n_split + hp.n + 1) * 9 * sizeof(float));
        float* eff = (float*)malloc((size_t)nn * 10 * sizeof(float));  /* per frame: what a glTF reader gets (channel or node value) */
        float* gw = (float*)malloc((size_t)nn * 16 * sizeof(float));    /* glTF chain */
        float** allv = (float**)calloc((size_t)n_clips, sizeof(float*));
        /* A node without a channel keeps its own value (the rest pose) by the glTF rules, but tools that switch between clips (Blender's
         * actions) keep whatever the previous clip left there. So a channel any clip needs is written in every clip. */
        unsigned char* any = (unsigned char*)calloc((size_t)nn * 3, 1);

        /* pass 1: every node's values from the game's matrices (quaternions kept on one side of the sphere from sample to sample) and
         * the channels that differ from the node's own value somewhere */
        for (c = 0; c < n_clips; c++) {
            const MvAnimClip* cl = &clips[c];
            int node, fr, ch;
            float* vals = (float*)malloc((size_t)cl->n_frames * (size_t)nn * 10 * sizeof(float));

            allv[c] = vals;
            memcpy(vs, rest_vs, (size_t)(lay.n_split + hp.n) * 9 * sizeof(float));
            for (fr = 0; fr < cl->n_frames; fr++) {
                float* v = vals + (size_t)fr * (size_t)nn * 10;

                node_values(sc, &lay, &hp, cl->world + (size_t)fr * (size_t)n * 16, hp.dm != NULL ? hp.dm[c] + (size_t)fr * (size_t)hp.n_mov * 16 : NULL, vs,
                            fr > 0 ? v - (size_t)nn * 10 : restv, v);
                for (node = 0; node < nn; node++) {
                    float* q = v + (size_t)node * 10 + 3;
                    const float* pq = (fr > 0 ? v - (size_t)nn * 10 : restv) + (size_t)node * 10 + 3;

                    if (pq[0] * q[0] + pq[1] * q[1] + pq[2] * q[2] + pq[3] * q[3] < 0) {
                        q[0] = -q[0], q[1] = -q[1], q[2] = -q[2], q[3] = -q[3];
                    }
                    for (ch = 0; ch < 3; ch++) {
                        int off = ch == 0 ? 0 : (ch == 1 ? 3 : 7);
                        const float* s = v + (size_t)node * 10 + off;
                        const float* r0 = restv + (size_t)node * 10 + off;
                        float dot = 0;

                        for (k = 0; k < comps[ch]; k++) {
                            dot += s[k] * r0[k];
                        }
                        for (k = 0; k < comps[ch]; k++) {
                            float r = (ch == 1 && dot < 0) ? -r0[k] : r0[k]; /* q and -q are the same rotation */

                            if (fabsf(s[k] - r) > 1e-5f * (fabsf(r) > 1.0f ? fabsf(r) : 1.0f)) {
                                any[node * 3 + ch] = 1;
                            }
                        }
                    }
                }
            }
        }
        /* pass 2: the clips */
        for (c = 0; c < n_clips; c++) {
            const MvAnimClip* cl = &clips[c];
            Str samplers = { 0 }, channels = { 0 };
            int n_s = 0, node, fr;
            float* times = (float*)malloc((size_t)cl->n_frames * sizeof(float));
            float* vals = allv[c];
            int time_acc;
            float tmin = 0, tmax = (float)(cl->n_frames - 1) / cl->fps;

            for (i = 0; i < cl->n_frames; i++) {
                times[i] = (float)i / cl->fps;
            }
            time_acc = add_acc(&d, add_view(&d, times, (size_t)cl->n_frames * 4, 0), CT_FLOAT, cl->n_frames, "SCALAR", 0, &tmin, &tmax, 1);
            free(times);
            for (node = 0; node < nn; node++) {
                int ch;

                for (ch = 0; ch < 3; ch++) {
                    float* out;
                    int off = ch == 0 ? 0 : (ch == 1 ? 3 : 7), changed = 0, moved = 0, acc;
                    const float* r0 = restv + (size_t)node * 10 + off;
                    const float* s0 = vals + (size_t)node * 10 + off;

                    if (!any[node * 3 + ch]) {
                        continue;
                    }
                    out = (float*)malloc((size_t)cl->n_frames * (size_t)comps[ch] * sizeof(float));
                    for (i = 0; i < cl->n_frames; i++) {
                        const float* s = vals + ((size_t)i * (size_t)nn + (size_t)node) * 10 + off;
                        float dot = 0;

                        for (k = 0; k < comps[ch]; k++) {
                            out[i * comps[ch] + k] = s[k];
                            dot += s[k] * r0[k];
                        }
                        for (k = 0; k < comps[ch]; k++) {
                            float r = (ch == 1 && dot < 0) ? -r0[k] : r0[k];

                            if (fabsf(s[k] - r) > 1e-5f * (fabsf(r) > 1.0f ? fabsf(r) : 1.0f)) {
                                changed = 1;
                            }
                            if (fabsf(s[k] - s0[k]) > 1e-5f * (fabsf(s0[k]) > 1.0f ? fabsf(s0[k]) : 1.0f)) {
                                moved = 1;
                            }
                        }
                    }
                    acc = add_acc(&d, add_view(&d, out, (size_t)cl->n_frames * (size_t)comps[ch] * 4, 0), CT_FLOAT, cl->n_frames, types[ch], 0, NULL, NULL, 0);
                    str_add(&samplers, "%s{\"input\":%d,\"output\":%d,\"interpolation\":\"LINEAR\"}", n_s ? "," : "", time_acc, acc);
                    str_add(&channels, "%s{\"sampler\":%d,\"target\":{\"node\":%d,\"path\":\"%s\"}}", n_s ? "," : "", n_s, node, paths[ch]);
                    n_s++;
                    if (changed && !moved) {
                        stat.anim_const_channels++; /* held all through the clip at a value other than the rest pose */
                    }
                    free(out);
                }
            }
            if (n_s == 0 && nn > 0) {
                /* no clip moves anything: one channel of node 0 at its own value, so that the clip still exists */
                float* out = (float*)malloc((size_t)cl->n_frames * 3 * sizeof(float));
                int acc;

                for (i = 0; i < cl->n_frames; i++) {
                    memcpy(out + (size_t)i * 3, restv, 3 * sizeof(float));
                }
                acc = add_acc(&d, add_view(&d, out, (size_t)cl->n_frames * 12, 0), CT_FLOAT, cl->n_frames, "VEC3", 0, NULL, NULL, 0);
                str_add(&samplers, "{\"input\":%d,\"output\":%d,\"interpolation\":\"LINEAR\"}", time_acc, acc);
                str_add(&channels, "{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}}");
                n_s++;
                free(out);
            }
            /* check: the glTF chain (written channels, else the node values) against the game's matrices at every frame; a helper's inner
             * node against its joint's matrix times its exact local matrix; the outer nodes of split joints and helpers have no matrix of
             * their own in the game */
            for (fr = 0; fr < cl->n_frames; fr++) {
                const float* hw = cl->world + (size_t)fr * (size_t)n * 16;

                for (node = 0; node < nn; node++) {
                    const float* src = vals + ((size_t)fr * (size_t)nn + (size_t)node) * 10;
                    const float* r0 = restv + (size_t)node * 10;
                    float* e = eff + (size_t)node * 10;

                    memcpy(e, any[node * 3] ? src : r0, 3 * sizeof(float));
                    memcpy(e + 3, any[node * 3 + 1] ? src + 3 : r0 + 3, 4 * sizeof(float));
                    memcpy(e + 7, any[node * 3 + 2] ? src + 7 : r0 + 7, 3 * sizeof(float));
                }
                layout_chain(sc, &lay, &hp, eff, gw);
                for (node = 0; node < nn; node++) {
                    float truth[16];
                    int e;

                    if (node < n) {
                        memcpy(truth, hw + (size_t)node * 16, sizeof(truth));
                    } else if (node >= lay.hfirst && node < lay.bfirst && (node - lay.hfirst) % 2 == 1) {
                        int q = (node - lay.hfirst) / 2;
                        float hl[16];

                        helper_local(sc, &hp, q, hp.dm[c] + ((size_t)fr * (size_t)hp.n_mov + (size_t)hp.mov[hp.dobj[q]]) * 16, hl);
                        mul44(hw + (size_t)hp.base[q] * 16, hl, truth);
                    } else {
                        continue;
                    }
                    for (e = 0; e < 16 && truth[e] == truth[e]; e++) {
                    }
                    if (e < 16) {
                        stat.nonfinite_samples++; /* the game's own matrix is not finite here */
                        continue;
                    }
                    for (e = 0; e < 16; e++) {
                        float dv = fabsf(gw[(size_t)node * 16 + e] - truth[e]);

                        if (dv > stat.anim_error || dv != dv) {
                            stat.anim_error = dv != dv ? 1e30f : dv;
                        }
                    }
                }
            }
            free(vals);
            allv[c] = NULL;
            str_add(&anims, "%s{\"name\":\"set_%d\",\"samplers\":[%s],\"channels\":[%s],\"extras\":{\"game_frames\":%d}}", stat.anim_clips ? "," : "", cl->set,
                    samplers.d, channels.d, m->anim_len[cl->set]);
            stat.anim_clips++;
            free(samplers.d);
            free(channels.d);
        }
        if (stat.anim_clips > 0) {
            str_add(&js, ",\"animations\":[%s]", anims.d);
        }
        free(anims.d);
        free(allv);
        free(any);
        free(vs);
        free(eff);
        free(gw);
    }
    helpers_free(&hp, sc, n_clips);
    for (i = 0; i < sc->n_prims; i++) {
        free(fj[i]);
    }
    free(fj);
    free(ibms);
    free(straightened);
    layout_free(&lay);
    free(restv);
    free(rest_vs);
    mv_anim_clips_free(clips, n_clips);

    str_add(&js, ",\"accessors\":[%s],\"bufferViews\":[%s],\"buffers\":[{\"uri\":\"%s.bin\",\"byteLength\":%zu}]}", d.accs.d != NULL ? d.accs.d : "",
            d.views.d != NULL ? d.views.d : "", base, d.bin.n);

    snprintf(path, sizeof(path), "%s/%s.bin", dir, base);
    f = fopen(path, "wb");
    if (f == NULL) {
        if (err != NULL) {
            snprintf(err, (size_t)err_size, "cannot write %s", path);
        }
        bytes_written = -1;
    } else {
        fwrite(d.bin.d != NULL ? d.bin.d : (const uint8_t*)"", 1, d.bin.n, f);
        fclose(f);
    }
    if (bytes_written == 0) {
        snprintf(path, sizeof(path), "%s/%s.gltf", dir, base);
        f = fopen(path, "wb");
        if (f == NULL) {
            if (err != NULL) {
                snprintf(err, (size_t)err_size, "cannot write %s", path);
            }
            bytes_written = -1;
        } else {
            fwrite(js.d, 1, js.n, f);
            fclose(f);
        }
    }
    stat.nodes = n;
    stat.rest_differs = sc->n_rest_differs;
    stat.dropped_weights = sc->dropped_weights;
    stat.shape_prims_skipped = sc->n_shape_pobjs;
    stat.unsupported_prims = sc->n_unsupported;
    stat.right_matrix_prims = sc->right_matrix_prims;
    stat.shared_vtx_prims = sc->n_shared_pobjs;
    if (st != NULL) {
        *st = stat;
    }
    free(js.d);
    free(meshes.d);
    free(d.views.d);
    free(d.accs.d);
    free(d.bin.d);
    free(tex_ok);
    free(mesh_of_node);
    return bytes_written == 0 ? 0 : -1;
}
