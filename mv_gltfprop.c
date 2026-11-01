/*
 * Static props from glTF (mv_gltfprop.h). The glTF's default scene becomes one model set of an HSD archive written from scratch with
 * the archive writer (mv_hsdarc.c), built the way the game's own scenery pieces are:
 *
 *   scene_data -> SceneData { models = [set, NULL], no camera, no lights, no fog }
 *   set        -> ModelSetDesc { joint = root, no animations }
 *   root       -> a joint without a transform whose children are the scene's root nodes; every node that carries a mesh (or has one
 *                 below it) is a joint with the node's turn (Euler XYZ, R = Rz * Ry * Rx), scale and position
 *   a joint    -> one DObj per primitive: an MObj (lit like the scenery: RENDER_DIFFUSE, ambient 0x808080, the base colour as the
 *                 diffuse colour, the base colour texture as TEXMAP0 modulating it) and rigid PObjs (no envelopes) with indexed
 *                 float positions, normals, texture coordinates and RGBA8 vertex colours, drawn by display lists of triangle strips
 *
 * The scale (model units per metre) is baked into every position and translation, so no joint carries it. Skins draw in their
 * rest pose on the root, morph targets keep their base shape, animations, cameras and lights are left out (each with a "dropped"
 * line). Textures are resized to powers of two (GX repeats and mipmaps need them) up to 1024, and encoded to CMPR (opaque) or
 * RGB5A3 (with alpha), with mip levels. glTF colours (base colour factor, vertex colours) are linear: they are written in sRGB, as
 * the GameCube's colours are what the screen shows.
 */
#include "mv_gltfprop.h"

#include "mv_arcwalk.h"
#include "mv_gltf.h"
#include "mv_hsdarc.h"
#include "mv_texenc.h"
#include "tk_limits.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_image.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

/* HSD flags (the game's own scenery uses exactly these: joints 0x00140080 / root 0x50000000, render modes 0x14 / 0x40000014) */
#define J_LIGHTING (1u << 7)
#define J_CLASSICAL_SCALE (1u << 3)
#define J_OPA (1u << 18)
#define J_XLU (1u << 19)
#define J_TEXEDGE (1u << 20)
#define RM_CONSTANT (1u << 0)
#define RM_VERTEX (1u << 1)
#define RM_DIFFUSE (1u << 2)
#define RM_TEX0 (1u << 4)
#define RM_NO_ZUPDATE (1u << 29)
#define RM_XLU (1u << 30)
#define TEX_LIGHTMAP_DIFFUSE (1u << 4)
#define TEX_COLORMAP_MODULATE (4u << 16)
#define TEX_ALPHAMAP_MODULATE (3u << 20)
#define POBJ_CULLBACK 0x8000
#define MAT_SIZE 0x14
#define LOD_SIZE 0x14
#define PE_SIZE 0x0C

#define MAX_PObj_VERTS 65535
#define MAX_PObj_TRIS 60000

enum { A_POS = 0, A_NRM, A_CLR, A_TEX, A_COUNT };

typedef struct Corner {
    float p[3], n[3], uv[2];
    uint8_t c[4];
} Corner;

typedef struct Jnt {
    int node;          /* glTF node, -1 for the root */
    int parent;        /* joint index */
    float t[3], r[3], s[3];
    uint32_t flags;
    int blk;
    int dobj_first, dobj_last;
    int first_child, next_sibling;
} Jnt;

typedef struct Mat {
    int gmat;          /* glTF material, -1 the default */
    int vtx;           /* the primitive has vertex colours */
    int pass;          /* 0 opaque, 1 mask (texedge pass), 2 blend (translucent pass) */
    int dbl;           /* double-sided */
    int img;           /* glTF image of the base colour texture, -1 none */
    int texcoord;
    float uvm[6];      /* KHR_texture_transform: u' = m0 u + m1 v + m2, v' = m3 u + m4 v + m5 */
    float lin[4];      /* the base colour factor: linear RGB, alpha */
    int blk;           /* the MObjDesc */
} Mat;

typedef struct ImgEnt {
    int img, opaque;   /* glTF image, alpha ignored (an OPAQUE material) */
    int alpha;         /* mv_image_alpha_kind of what was encoded */
    int blk;           /* the ImageDesc */
} ImgEnt;

typedef struct Ctx {
    MvGltf g;
    const MvPropOptions* opt;
    MvPropReport* rep;
    HaArc* a;
    float scale;
    Jnt* j;
    int nj, capj;
    int* node_joint;   /* glTF node -> joint, -1 none */
    Mat* m;
    int nm, capm;
    ImgEnt* im;
    int nim, capim;
    char err[400];
    int failed;
    int noted[16];
} Ctx;

/* ---- report --------------------------------------------------------------------------------------------------------------------- */

static void line(Ctx* c, const char* fmt, ...)
{
    MvPropReport* r = c->rep;
    size_t used = strlen(r->lines);
    va_list ap;

    if (used + 2 >= sizeof(r->lines)) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(r->lines + used, sizeof(r->lines) - used - 1, fmt, ap);
    va_end(ap);
    used = strlen(r->lines);
    if (used + 1 < sizeof(r->lines)) {
        r->lines[used] = '\n';
        r->lines[used + 1] = 0;
    }
}

#define WARN(c, ...) ((c)->rep->warnings++, line((c), "warning: " __VA_ARGS__))
#define DROP(c, ...) ((c)->rep->dropped++, line((c), "dropped: " __VA_ARGS__))

/* once per kind */
static int first_time(Ctx* c, int kind)
{
    if (c->noted[kind]) {
        return 0;
    }
    c->noted[kind] = 1;
    return 1;
}

static int fail(Ctx* c, const char* fmt, ...)
{
    va_list ap;

    if (!c->failed) {
        va_start(ap, fmt);
        vsnprintf(c->err, sizeof(c->err), fmt, ap);
        va_end(ap);
        c->failed = 1;
    }
    return 0;
}

/* ---- small maths ---------------------------------------------------------------------------------------------------------------- */

static float srgb(float lin)
{
    if (lin <= 0.0f) {
        return 0.0f;
    }
    if (lin >= 1.0f) {
        return 1.0f;
    }
    return lin <= 0.0031308f ? lin * 12.92f : 1.055f * powf(lin, 1.0f / 2.4f) - 0.055f;
}

static uint8_t u8c(float v)
{
    v = v * 255.0f + 0.5f;
    return v <= 0.0f ? 0 : v >= 255.0f ? 255 : (uint8_t)v;
}

/* column-major point transform */
static void xform(const float* m, const float* p, float* o)
{
    int i;

    for (i = 0; i < 3; i++) {
        o[i] = m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i];
    }
}

static float det3(const float* m)
{
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

/* A local matrix (column-major) into translation, Euler XYZ (R = Rz * Ry * Rx, as HSD joints turn) and scale. */
static void decompose(const float* m, float* t, float* r, float* s)
{
    float rm[9];
    int i;

    t[0] = m[12];
    t[1] = m[13];
    t[2] = m[14];
    for (i = 0; i < 3; i++) {
        s[i] = sqrtf(m[i * 4] * m[i * 4] + m[i * 4 + 1] * m[i * 4 + 1] + m[i * 4 + 2] * m[i * 4 + 2]);
    }
    if (det3(m) < 0) {
        s[0] = -s[0];
    }
    for (i = 0; i < 3; i++) {
        float d = s[i] != 0 ? s[i] : 1.0f;

        rm[i * 3] = m[i * 4] / d; /* column i */
        rm[i * 3 + 1] = m[i * 4 + 1] / d;
        rm[i * 3 + 2] = m[i * 4 + 2] / d;
    }
    {
        /* r[row][col] = rm[col * 3 + row] */
        float r20 = rm[2], r21 = rm[5], r22 = rm[8], r10 = rm[1], r00 = rm[0], r12 = rm[7], r11 = rm[4];
        float sy = -r20;

        sy = sy > 1 ? 1 : sy < -1 ? -1 : sy;
        r[1] = asinf(sy);
        if (cosf(r[1]) > 1e-5f) {
            r[0] = atan2f(r21, r22);
            r[2] = atan2f(r10, r00);
        } else {
            r[0] = atan2f(-r12, r11);
            r[2] = 0;
        }
    }
}

static void be32w(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void bef32w(uint8_t* p, float f)
{
    uint32_t u;

    memcpy(&u, &f, 4);
    be32w(p, u);
}

/* ---- textures ------------------------------------------------------------------------------------------------------------------- */

static int pow2_near(int v, int max)
{
    int p = 8;

    while (p < max && p * 2 <= v) {
        p *= 2;
    }
    /* round to the nearer power in log space: 600 -> 512, 800 -> 1024 */
    if (p < max && (float)v > (float)p * 1.41421356f) {
        p *= 2;
    }
    return p;
}

/* separable resampling: an area average when shrinking, bilinear when growing */
static uint8_t* resample(const uint8_t* src, int sw, int sh, int dw, int dh)
{
    float* tmp = (float*)malloc((size_t)dw * (size_t)sh * 4 * sizeof(float));
    uint8_t* out = (uint8_t*)malloc((size_t)dw * (size_t)dh * 4);
    int x, y, k;

    if (tmp == NULL || out == NULL) {
        free(tmp);
        free(out);
        return NULL;
    }
    for (y = 0; y < sh; y++) {
        for (x = 0; x < dw; x++) {
            float acc[4] = { 0, 0, 0, 0 }, wsum = 0;
            float f0 = (float)x * sw / dw, f1 = (float)(x + 1) * sw / dw;

            if (dw < sw) {
                int i0 = (int)f0, i1 = (int)ceilf(f1), i;

                for (i = i0; i < i1 && i < sw; i++) {
                    float w = fminf(f1, (float)i + 1) - fmaxf(f0, (float)i);

                    for (k = 0; k < 4; k++) {
                        acc[k] += w * src[((size_t)y * sw + i) * 4 + k];
                    }
                    wsum += w;
                }
            } else {
                float c = (x + 0.5f) * sw / dw - 0.5f;
                int i0 = (int)floorf(c), i1 = i0 + 1;
                float w1 = c - i0;

                i0 = i0 < 0 ? 0 : i0;
                i1 = i1 >= sw ? sw - 1 : i1;
                for (k = 0; k < 4; k++) {
                    acc[k] = (1 - w1) * src[((size_t)y * sw + i0) * 4 + k] + w1 * src[((size_t)y * sw + i1) * 4 + k];
                }
                wsum = 1;
            }
            for (k = 0; k < 4; k++) {
                tmp[((size_t)y * dw + x) * 4 + k] = wsum > 0 ? acc[k] / wsum : 0;
            }
        }
    }
    for (x = 0; x < dw; x++) {
        for (y = 0; y < dh; y++) {
            float acc[4] = { 0, 0, 0, 0 }, wsum = 0;
            float f0 = (float)y * sh / dh, f1 = (float)(y + 1) * sh / dh;

            if (dh < sh) {
                int i0 = (int)f0, i1 = (int)ceilf(f1), i;

                for (i = i0; i < i1 && i < sh; i++) {
                    float w = fminf(f1, (float)i + 1) - fmaxf(f0, (float)i);

                    for (k = 0; k < 4; k++) {
                        acc[k] += w * tmp[((size_t)i * dw + x) * 4 + k];
                    }
                    wsum += w;
                }
            } else {
                float c = (y + 0.5f) * sh / dh - 0.5f;
                int i0 = (int)floorf(c), i1 = i0 + 1;
                float w1 = c - i0;

                i0 = i0 < 0 ? 0 : i0;
                i1 = i1 >= sh ? sh - 1 : i1;
                for (k = 0; k < 4; k++) {
                    acc[k] = (1 - w1) * tmp[((size_t)i0 * dw + x) * 4 + k] + w1 * tmp[((size_t)i1 * dw + x) * 4 + k];
                }
                wsum = 1;
            }
            for (k = 0; k < 4; k++) {
                float v = wsum > 0 ? acc[k] / wsum : 0;

                out[((size_t)y * dw + x) * 4 + k] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
            }
        }
    }
    free(tmp);
    return out;
}

static const char* image_name(Ctx* c, int img, char* buf, size_t n)
{
    const MjVal* im = mj_at(mj_get(c->g.j, "images"), img);
    const char* s = mj_str(mj_get(im, "name"), NULL);

    if (s == NULL) {
        s = mj_str(mj_get(im, "uri"), NULL);
        if (s != NULL && strncmp(s, "data:", 5) == 0) {
            s = NULL;
        }
    }
    if (s != NULL) {
        snprintf(buf, n, "'%s'", s);
    } else {
        snprintf(buf, n, "%d", img);
    }
    return buf;
}

/* The ImageDesc of glTF image `img` (shared by every material that uses it with the same wrapping); -1 when it cannot be read (the
 * material then draws untextured, with a warning). */
static int image_block(Ctx* c, int img, int opaque, int* alpha_out)
{
    HaArc* a = c->a;
    uint8_t* bytes;
    size_t n = 0;
    char e[300], nm[160];
    int w, h, ch, i, alpha, fmt, levels = 1, dw, dh, max = c->opt->max_tex > 0 ? c->opt->max_tex : 1024;
    uint8_t* px;
    MvImage mi;
    size_t tn;
    uint8_t* tex;
    int b_img, b_data;

    for (i = 0; i < c->nim; i++) {
        if (c->im[i].img == img && c->im[i].opaque == opaque) {
            *alpha_out = c->im[i].alpha;
            return c->im[i].blk;
        }
    }
    image_name(c, img, nm, sizeof(nm));
    bytes = mv_gltf_image_bytes(&c->g, img, &n, e, sizeof(e));
    if (bytes == NULL) {
        WARN(c, "texture %s: %s; its materials draw without it", nm, e);
        return -1;
    }
    px = stbi_load_from_memory(bytes, (int)n, &w, &h, &ch, 4);
    free(bytes);
    if (px == NULL) {
        WARN(c, "texture %s cannot be decoded (%s; PNG and JPEG are read); its materials draw without it", nm,
             stbi_failure_reason() != NULL ? stbi_failure_reason() : "unknown");
        return -1;
    }
    if (opaque) {
        for (i = 0; i < w * h; i++) {
            px[i * 4 + 3] = 255;
        }
    }
    dw = pow2_near(w, max);
    dh = pow2_near(h, max);
    mi.w = w;
    mi.h = h;
    mi.format = 0;
    mi.rgba = px;
    if (dw != w || dh != h) {
        uint8_t* r = resample(px, w, h, dw, dh);

        if (r == NULL) {
            stbi_image_free(px);
            return fail(c, "out of memory"), -1;
        }
        if (w > max || h > max) {
            WARN(c, "texture %s is %dx%d: reduced to %dx%d (the largest side is %d)", nm, w, h, dw, dh, max);
        } else {
            line(c, "note: texture %s is %dx%d: resized to %dx%d (the GameCube repeats and mipmaps powers of two)", nm, w, h, dw, dh);
        }
        mi.w = dw;
        mi.h = dh;
        mi.rgba = r;
    }
    alpha = mv_image_alpha_kind(&mi);
    fmt = c->opt->tex_format;
    if (fmt != MV_TF_CMPR && fmt != MV_TF_RGB5A3 && fmt != MV_TF_RGBA8) {
        fmt = alpha == 0 ? MV_TF_CMPR : MV_TF_RGB5A3;
    } else if (fmt == MV_TF_CMPR && alpha == 2) {
        WARN(c, "texture %s has soft alpha, which CMPR cannot hold: RGB5A3 instead", nm);
        fmt = MV_TF_RGB5A3;
    }
    if (!c->opt->no_mipmaps) {
        int s = mi.w < mi.h ? mi.w : mi.h;

        while (levels < 10 && (s >> levels) >= 8) {
            levels++;
        }
    }
    tex = mv_gx_encode(&mi, fmt, levels, &tn);
    if (mi.rgba != px) {
        free(mi.rgba);
    }
    stbi_image_free(px);
    if (tex == NULL) {
        return fail(c, "out of memory"), -1;
    }
    b_data = ha_new_block(a, tex, (uint32_t)tn, 32);
    free(tex);
    b_img = ha_new_block(a, NULL, ID_SIZE, 4);
    ha_set_ptr(a, b_img, ID_IMAGE, b_data, 0);
    ha_put_u16(a, b_img, ID_W, (uint16_t)dw);
    ha_put_u16(a, b_img, ID_H, (uint16_t)dh);
    ha_put_u32(a, b_img, ID_FMT, (uint32_t)fmt);
    ha_put_u32(a, b_img, ID_MIPMAP, levels > 1 ? 1u : 0u);
    ha_put_f32(a, b_img, ID_MINLOD, 0.0f);
    ha_put_f32(a, b_img, ID_MAXLOD, (float)(levels - 1));
    c->rep->textures++;
    c->rep->texture_bytes += (uint32_t)tn;
    line(c, "texture %s: %dx%d %s, %d level%s, %u bytes", nm, dw, dh, mv_prop_tex_format_name(fmt), levels, levels == 1 ? "" : "s",
         (unsigned)tn);
    if (c->nim == c->capim) {
        c->capim = c->capim * 2 + 8;
        c->im = (ImgEnt*)realloc(c->im, (size_t)c->capim * sizeof(ImgEnt));
    }
    c->im[c->nim].img = img;
    c->im[c->nim].opaque = opaque;
    c->im[c->nim].alpha = alpha;
    c->im[c->nim].blk = b_img;
    c->nim++;
    *alpha_out = alpha;
    return b_img;
}

static int gx_wrap(int gl)
{
    return gl == 33071 ? 0 : gl == 33648 ? 2 : 1; /* CLAMP_TO_EDGE, MIRRORED_REPEAT, REPEAT */
}

/* ---- materials ------------------------------------------------------------------------------------------------------------------ */

static void tex_transform(const MjVal* ti, float* m)
{
    const MjVal* tt = mj_get(mj_get(ti, "extensions"), "KHR_texture_transform");
    float off[2] = { 0, 0 }, sc[2] = { 1, 1 }, rot = 0, cr, sr;
    int i;

    for (i = 0; i < 2; i++) {
        off[i] = (float)mj_num(mj_at(mj_get(tt, "offset"), i), 0);
        sc[i] = (float)mj_num(mj_at(mj_get(tt, "scale"), i), 1);
    }
    rot = (float)mj_num(mj_get(tt, "rotation"), 0);
    cr = cosf(rot);
    sr = sinf(rot);
    m[0] = cr * sc[0];
    m[1] = sr * sc[1];
    m[2] = off[0];
    m[3] = -sr * sc[0];
    m[4] = cr * sc[1];
    m[5] = off[1];
}

/* The material for (glTF material, vertex colours): looked up or made. */
static int material(Ctx* c, int gmat, int vtx)
{
    const MjVal* mats = mj_get(c->g.j, "materials");
    const MjVal* gm = gmat >= 0 ? mj_at(mats, gmat) : NULL;
    const MjVal* pbr = mj_get(gm, "pbrMetallicRoughness");
    const MjVal* bct = mj_get(pbr, "baseColorTexture");
    const char* am = mj_str(mj_get(gm, "alphaMode"), "OPAQUE");
    Mat* m;
    int i;

    for (i = 0; i < c->nm; i++) {
        if (c->m[i].gmat == gmat && c->m[i].vtx == vtx) {
            return i;
        }
    }
    if (c->nm == c->capm) {
        c->capm = c->capm * 2 + 8;
        c->m = (Mat*)realloc(c->m, (size_t)c->capm * sizeof(Mat));
    }
    m = &c->m[c->nm];
    memset(m, 0, sizeof(*m));
    m->gmat = gmat;
    m->vtx = vtx;
    m->img = -1;
    m->blk = -1;
    m->pass = strcmp(am, "MASK") == 0 ? 1 : strcmp(am, "BLEND") == 0 ? 2 : 0;
    m->dbl = mj_int(mj_get(gm, "doubleSided"), 0) != 0;
    for (i = 0; i < 4; i++) {
        float f = (float)mj_num(mj_at(mj_get(pbr, "baseColorFactor"), i), 1.0);

        m->lin[i] = f < 0 ? 0 : f > 1 ? 1 : f;
    }
    m->uvm[0] = m->uvm[4] = 1.0f;
    if (bct != NULL) {
        const MjVal* t = mj_at(mj_get(c->g.j, "textures"), mj_int(mj_get(bct, "index"), -1));
        int src = mj_int(mj_get(t, "source"), -1);

        if (src < 0 && first_time(c, 0)) {
            DROP(c, "a texture without a PNG or JPEG source (an extension's image format); its materials draw without it");
        }
        m->img = src;
        m->texcoord = mj_int(mj_get(bct, "texCoord"), 0);
        tex_transform(bct, m->uvm);
    }
    if (gm != NULL) {
        if ((mj_get(gm, "normalTexture") || mj_get(gm, "occlusionTexture") || mj_get(gm, "emissiveTexture") ||
             mj_get(pbr, "metallicRoughnessTexture")) &&
            first_time(c, 1)) {
            DROP(c, "normal, occlusion, emissive and metal/roughness textures (the game's materials take one colour texture)");
        }
    }
    c->nm++;
    return c->nm - 1;
}

static int write_material(Ctx* c, Mat* m)
{
    HaArc* a = c->a;
    const MjVal* gm = m->gmat >= 0 ? mj_at(mj_get(c->g.j, "materials"), m->gmat) : NULL;
    int unlit = mj_get(mj_get(gm, "extensions"), "KHR_materials_unlit") != NULL;
    uint32_t rm = unlit ? (m->vtx ? RM_VERTEX : RM_CONSTANT) : (RM_DIFFUSE | (m->vtx ? RM_VERTEX : 0));
    int b_mobj = ha_new_block(a, NULL, MD_SIZE, 4);
    int b_mat = ha_new_block(a, NULL, MAT_SIZE, 4);
    int tex_alpha = 0;
    uint8_t col[4];

    if (m->img >= 0) {
        const MjVal* bct = mj_get(mj_get(gm, "pbrMetallicRoughness"), "baseColorTexture");
        const MjVal* t = mj_at(mj_get(c->g.j, "textures"), mj_int(mj_get(bct, "index"), -1));
        const MjVal* smp = mj_at(mj_get(c->g.j, "samplers"), mj_int(mj_get(t, "sampler"), -1));
        int ws = gx_wrap(mj_int(mj_get(smp, "wrapS"), 10497)), wt = gx_wrap(mj_int(mj_get(smp, "wrapT"), 10497));
        int b_img = image_block(c, m->img, m->pass == 0, &tex_alpha);

        if (c->failed) {
            return 0;
        }
        if (b_img >= 0) {
            int b_tobj = ha_new_block(a, NULL, TD_SIZE, 4);
            uint32_t fl = TEX_LIGHTMAP_DIFFUSE | TEX_COLORMAP_MODULATE | (tex_alpha != 0 ? TEX_ALPHAMAP_MODULATE : 0);

            ha_put_u32(a, b_tobj, TD_ID, 0);  /* GX_TEXMAP0 */
            ha_put_u32(a, b_tobj, TD_SRC, 4); /* GX_TG_TEX0 */
            ha_put_f32(a, b_tobj, 0x1C, 1.0f);
            ha_put_f32(a, b_tobj, 0x20, 1.0f);
            ha_put_f32(a, b_tobj, 0x24, 1.0f);
            ha_put_u32(a, b_tobj, 0x34, (uint32_t)ws);
            ha_put_u32(a, b_tobj, 0x38, (uint32_t)wt);
            a->b[b_tobj].data[0x3C] = 1;
            a->b[b_tobj].data[0x3D] = 1;
            ha_put_u32(a, b_tobj, TD_BLEND, fl);
            ha_put_f32(a, b_tobj, 0x44, 1.0f);
            ha_put_u32(a, b_tobj, 0x48, mj_int(mj_get(smp, "magFilter"), 9729) == 9728 ? 0u : 1u); /* GX_NEAR / GX_LINEAR */
            ha_set_ptr(a, b_tobj, TD_IMAGE, b_img, 0);
            if (ha_u32(a, b_img, ID_MIPMAP) != 0) {
                /* the scenery's own mipmapped textures: GX_LIN_MIP_LIN, LOD bias -4, edge LOD, 4x anisotropy */
                int b_lod = ha_new_block(a, NULL, LOD_SIZE, 4);

                ha_put_u32(a, b_lod, 0, 5);
                ha_put_f32(a, b_lod, 4, -4.0f);
                a->b[b_lod].data[9] = 1;
                ha_put_u32(a, b_lod, 0xC, 2);
                ha_set_ptr(a, b_tobj, 0x54, b_lod, 0);
            }
            ha_set_ptr(a, b_mobj, MD_TEXDESC, b_tobj, 0);
            rm |= RM_TEX0;
        }
    }
    if (m->pass == 2) {
        rm |= RM_XLU | RM_NO_ZUPDATE; /* the translucent pass */
    } else if (m->pass == 1) {
        /* the texture-edge pass with an alpha test at the cutoff (the scenery's own cut-outs test alpha == 255 this way) */
        int b_pe = ha_new_block(a, NULL, PE_SIZE, 4);
        float cut = (float)mj_num(mj_get(gm, "alphaCutoff"), 0.5);
        uint8_t* pe = a->b[b_pe].data;

        rm |= RM_XLU;
        pe[0] = 0x31; /* colour update, z compare, z update */
        pe[1] = u8c(cut);
        pe[4] = 0;    /* GX_BM_NONE */
        pe[5] = 4;
        pe[6] = 5;
        pe[7] = 15;
        pe[8] = 3;    /* GX_LEQUAL */
        pe[9] = 6;    /* alpha >= ref0 */
        pe[10] = 0;   /* GX_AOP_AND */
        pe[11] = 7;   /* GX_ALWAYS */
        ha_set_ptr(a, b_mobj, 0x14, b_pe, 0);
    }
    ha_put_u32(a, b_mobj, MD_RENDERMODE, rm);
    ha_set_ptr(a, b_mobj, MD_MAT, b_mat, 0);
    be32w(col, 0x808080FFu);
    memcpy(a->b[b_mat].data, col, 4); /* ambient */
    col[0] = u8c(srgb(m->lin[0]));
    col[1] = u8c(srgb(m->lin[1]));
    col[2] = u8c(srgb(m->lin[2]));
    col[3] = 0xFF;
    memcpy(a->b[b_mat].data + 4, col, 4); /* diffuse */
    be32w(a->b[b_mat].data + 8, 0x000000FFu); /* specular */
    ha_put_f32(a, b_mat, MAT_ALPHA, m->lin[3]);
    ha_put_f32(a, b_mat, 0x10, 2.0f); /* shininess */
    m->blk = b_mobj;
    c->rep->materials++;
    return 1;
}

/* ---- geometry ------------------------------------------------------------------------------------------------------------------- */

typedef struct VHash {
    int* slot;
    int cap;
} VHash;

static uint32_t corner_hash(const Corner* k)
{
    const uint8_t* p = (const uint8_t*)k;
    uint32_t h = 2166136261u;
    size_t i;

    for (i = 0; i < sizeof(Corner); i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

/* Writes one DObj of corners (triangles) on joint `ji`, split into PObjs of at most 65535 vertices and 60000 triangles. */
static int write_prim(Ctx* c, int ji, int mi, const Corner* cs, int n_c, const int use[A_COUNT])
{
    HaArc* a = c->a;
    Mat* m = &c->m[mi];
    int rec = 0, k, start = 0, b_dobj, prev_pobj = -1;
    int nattr = 0;

    for (k = 0; k < A_COUNT; k++) {
        if (use[k]) {
            rec += 2;
            nattr++;
        }
    }
    if (m->blk < 0 && !write_material(c, m)) {
        return 0;
    }
    b_dobj = ha_new_block(a, NULL, DD_SIZE, 4);
    ha_set_ptr(a, b_dobj, DD_MOBJ, m->blk, 0);
    c->rep->dobjs++;
    while (start < n_c) {
        int cap = 1 << 17, nv = 0, end = start, t, i;
        int* ids;
        Corner* verts;
        VHash vh;
        int b_vd, b_arr[A_COUNT], b_dl, b_pobj;
        MvStrips st = { 0 };
        uint8_t* dl = NULL;
        size_t dn = 0, dcap = 0;

        vh.cap = cap;
        vh.slot = (int*)malloc((size_t)cap * sizeof(int));
        ids = (int*)malloc(((size_t)(n_c - start) + 3) * sizeof(int));
        verts = (Corner*)malloc(((size_t)MAX_PObj_VERTS + 3) * sizeof(Corner));
        if (vh.slot == NULL || ids == NULL || verts == NULL) {
            free(vh.slot);
            free(ids);
            free(verts);
            return fail(c, "out of memory");
        }
        for (i = 0; i < cap; i++) {
            vh.slot[i] = -1;
        }
        /* triangles until the vertices or the triangles would pass a PObj's room */
        while (end + 3 <= n_c && (end - start) / 3 < MAX_PObj_TRIS) {
            int tri[3], q, added = 0;

            for (q = 0; q < 3; q++) {
                const Corner* cr = &cs[end + q];
                uint32_t h = corner_hash(cr) & (uint32_t)(cap - 1);

                while (vh.slot[h] >= 0 && memcmp(&verts[vh.slot[h]], cr, sizeof(Corner)) != 0) {
                    h = (h + 1) & (uint32_t)(cap - 1);
                }
                if (vh.slot[h] < 0) {
                    if (nv + added >= MAX_PObj_VERTS - 3) {
                        break;
                    }
                    verts[nv + added] = *cr;
                    vh.slot[h] = nv + added;
                    added++;
                }
                tri[q] = vh.slot[h];
            }
            if (q < 3) {
                /* undo this triangle's new vertices: they go to the next PObj */
                int z;

                for (z = 0; z < cap; z++) {
                    if (vh.slot[z] >= nv) {
                        vh.slot[z] = -1;
                    }
                }
                break;
            }
            nv += added;
            ids[end - start] = tri[0];
            ids[end - start + 1] = tri[1];
            ids[end - start + 2] = tri[2];
            end += 3;
            if (nv * 2 > cap) { /* grow the table */
                int z, ncap = cap * 2;
                int* ns = (int*)malloc((size_t)ncap * sizeof(int));

                if (ns == NULL) {
                    break;
                }
                for (z = 0; z < ncap; z++) {
                    ns[z] = -1;
                }
                for (z = 0; z < nv; z++) {
                    uint32_t h = corner_hash(&verts[z]) & (uint32_t)(ncap - 1);

                    while (ns[h] >= 0) {
                        h = (h + 1) & (uint32_t)(ncap - 1);
                    }
                    ns[h] = z;
                }
                free(vh.slot);
                vh.slot = ns;
                cap = vh.cap = ncap;
            }
        }
        free(vh.slot);
        if (end == start) {
            free(ids);
            free(verts);
            return fail(c, "a triangle does not fit a polygon object");
        }
        /* the vertex arrays (one entry per vertex for every attribute: the display list repeats one index) */
        for (k = 0; k < A_COUNT; k++) {
            static const uint32_t sz[A_COUNT] = { 12, 12, 4, 8 };

            b_arr[k] = -1;
            if (!use[k]) {
                continue;
            }
            b_arr[k] = ha_new_block(a, NULL, (uint32_t)nv * sz[k], 32);
            for (i = 0; i < nv; i++) {
                uint8_t* p = a->b[b_arr[k]].data + (size_t)i * sz[k];
                const Corner* v = &verts[i];

                if (k == A_POS) {
                    bef32w(p, v->p[0]), bef32w(p + 4, v->p[1]), bef32w(p + 8, v->p[2]);
                } else if (k == A_NRM) {
                    bef32w(p, v->n[0]), bef32w(p + 4, v->n[1]), bef32w(p + 8, v->n[2]);
                } else if (k == A_CLR) {
                    memcpy(p, v->c, 4);
                } else {
                    bef32w(p, v->uv[0]), bef32w(p + 4, v->uv[1]);
                }
            }
        }
        free(verts);
        b_vd = ha_new_block(a, NULL, (uint32_t)(nattr + 1) * VD_SIZE, 4);
        {
            static const uint32_t attr[A_COUNT] = { 9, 10, 11, 13 }, cnt[A_COUNT] = { 1, 0, 1, 1 }, comp[A_COUNT] = { 4, 4, 5, 4 },
                                  stride[A_COUNT] = { 12, 12, 4, 8 };
            uint32_t off = 0;

            for (k = 0; k < A_COUNT; k++) {
                if (!use[k]) {
                    continue;
                }
                ha_put_u32(a, b_vd, off + VD_ATTR, attr[k]);
                ha_put_u32(a, b_vd, off + VD_ATTRTYPE, 3); /* GX_INDEX16 */
                ha_put_u32(a, b_vd, off + VD_COMPCNT, cnt[k]);
                ha_put_u32(a, b_vd, off + VD_COMPTYPE, comp[k]);
                ha_put_u16(a, b_vd, off + VD_STRIDE, (uint16_t)stride[k]);
                ha_set_ptr(a, b_vd, off + VD_VERTEX, b_arr[k], 0);
                off += VD_SIZE;
            }
            ha_put_u32(a, b_vd, off + VD_ATTR, 0xFF); /* GX_VA_NULL */
        }
        /* the display list: strips, then the leftover triangles */
        mv_make_strips(ids, (end - start) / 3, &st);
        free(ids);
        {
            int p = 0;

#define DL_NEED(more)                                                                                                                  \
    do {                                                                                                                               \
        if (dn + (more) > dcap) {                                                                                                      \
            dcap = (dn + (more)) * 2 + 256;                                                                                            \
            dl = (uint8_t*)realloc(dl, dcap);                                                                                          \
        }                                                                                                                              \
    } while (0)
#define DL_VERT(id)                                                                                                                    \
    do {                                                                                                                               \
        int z_;                                                                                                                        \
        for (z_ = 0; z_ < nattr; z_++) {                                                                                               \
            dl[dn++] = (uint8_t)((id) >> 8);                                                                                           \
            dl[dn++] = (uint8_t)(id);                                                                                                  \
        }                                                                                                                              \
    } while (0)
            while (p < st.n && st.out[p] != -2) {
                int q = p;

                while (st.out[q] != -1) {
                    q++;
                }
                DL_NEED(3 + (size_t)(q - p) * (size_t)rec);
                dl[dn++] = 0x98; /* GX_TRIANGLESTRIP */
                dl[dn++] = (uint8_t)((q - p) >> 8);
                dl[dn++] = (uint8_t)(q - p);
                for (; p < q; p++) {
                    DL_VERT(st.out[p]);
                }
                p = q + 1;
            }
            p++;
            while (p < st.n) {
                int cnt = st.n - p < 21840 * 3 ? st.n - p : 21840 * 3, v;

                DL_NEED(3 + (size_t)cnt * (size_t)rec);
                dl[dn++] = 0x90; /* GX_TRIANGLES */
                dl[dn++] = (uint8_t)(cnt >> 8);
                dl[dn++] = (uint8_t)cnt;
                for (v = 0; v < cnt; v++, p++) {
                    DL_VERT(st.out[p]);
                }
            }
            DL_NEED(32);
            while (dn % 32 != 0) {
                dl[dn++] = 0;
            }
#undef DL_NEED
#undef DL_VERT
        }
        free(st.out);
        if (dn / 32 > 0xFFFF) {
            free(dl);
            return fail(c, "a display list is too long");
        }
        b_dl = ha_new_block(a, dl, (uint32_t)dn, 32);
        free(dl);
        b_pobj = ha_new_block(a, NULL, PD_SIZE, 4);
        ha_set_ptr(a, b_pobj, PD_VERTS, b_vd, 0);
        ha_put_u16(a, b_pobj, PD_FLAGS, (uint16_t)(m->dbl ? 0 : POBJ_CULLBACK));
        ha_put_u16(a, b_pobj, PD_NDISPLAY, (uint16_t)(dn / 32));
        ha_set_ptr(a, b_pobj, PD_DISPLAY, b_dl, 0);
        if (prev_pobj < 0) {
            ha_set_ptr(a, b_dobj, DD_POBJ, b_pobj, 0);
        } else {
            ha_set_ptr(a, prev_pobj, PD_NEXT, b_pobj, 0);
        }
        prev_pobj = b_pobj;
        c->rep->pobjs++;
        c->rep->verts += nv;
        c->rep->tris += (end - start) / 3;
        c->rep->dl_bytes += (uint32_t)dn;
        start = end;
    }
    /* chain the DObj on its joint */
    {
        Jnt* j = &c->j[ji];
        uint32_t pass = m->pass == 2 ? J_XLU : m->pass == 1 ? J_TEXEDGE : J_OPA;

        if (j->dobj_last >= 0) {
            ha_set_ptr(a, j->dobj_last, DD_NEXT, b_dobj, 0);
        } else {
            j->dobj_first = b_dobj;
        }
        j->dobj_last = b_dobj;
        j->flags |= J_LIGHTING | pass;
    }
    return 1;
}

/* glTF primitive -> triangles of corners. Returns the corner count (a multiple of 3), 0 when it has no triangles. */
static int read_prim(Ctx* c, const MjVal* pr, const float* world, int skinned, Corner** out, int use[A_COUNT], int* mat_out)
{
    const MjVal* at = mj_get(pr, "attributes");
    int mode = mj_int(mj_get(pr, "mode"), 4), gmat = mj_int(mj_get(pr, "material"), -1);
    int np = 0, nn = 0, nt = 0, ncol = 0, cc = 0, nc = 0, ni = 0, k, i, mi, tc;
    float* pos = NULL;
    float* nrm = NULL;
    float* uv = NULL;
    float* col = NULL;
    float* idx = NULL;
    int* tri = NULL;
    int ntri = 0;
    Corner* cs;
    char e[300], key[16];
    Mat* m;
    float box_p[3];
    /* the game's front faces wind clockwise, glTF's counter-clockwise: every triangle is turned round, but in a mirrored node */
    int flip = skinned || det3(world) >= 0;

    *out = NULL;
    if (mode != 4 && mode != 5 && mode != 6) {
        if (first_time(c, 2)) {
            DROP(c, "points and lines (primitive mode %d): the game draws triangles", mode);
        }
        return 0;
    }
    if (mj_get(pr, "targets") != NULL && first_time(c, 3)) {
        DROP(c, "morph targets: the meshes keep their base shape");
    }
    pos = mv_gltf_read_acc(&c->g, mj_int(mj_get(at, "POSITION"), -1), &np, &k, e, sizeof(e));
    if (pos == NULL || k != 3) {
        free(pos);
        return fail(c, "a primitive without usable positions: %s", pos == NULL ? e : "not VEC3");
    }
    if (mj_get(at, "NORMAL") != NULL) {
        nrm = mv_gltf_read_acc(&c->g, mj_int(mj_get(at, "NORMAL"), -1), &nn, &k, e, sizeof(e));
        if (nrm != NULL && (k != 3 || nn != np)) {
            free(nrm);
            nrm = NULL;
        }
    }
    mi = material(c, gmat, mj_get(at, "COLOR_0") != NULL);
    m = &c->m[mi];
    tc = m->texcoord;
    if (m->img >= 0) {
        snprintf(key, sizeof(key), "TEXCOORD_%d", tc);
        if (mj_get(at, key) != NULL) {
            uv = mv_gltf_read_acc(&c->g, mj_int(mj_get(at, key), -1), &nt, &k, e, sizeof(e));
            if (uv != NULL && (k != 2 || nt != np)) {
                free(uv);
                uv = NULL;
            }
        }
        if (uv == NULL) {
            WARN(c, "a primitive has a texture but no %s: drawn without it", key);
        }
    }
    if (m->vtx) {
        col = mv_gltf_read_acc(&c->g, mj_int(mj_get(at, "COLOR_0"), -1), &ncol, &cc, e, sizeof(e));
        if (col != NULL && ((cc != 3 && cc != 4) || ncol != np)) {
            free(col);
            col = NULL;
        }
    }
    if (mj_get(pr, "indices") != NULL) {
        idx = mv_gltf_read_acc(&c->g, mj_int(mj_get(pr, "indices"), -1), &ni, &k, e, sizeof(e));
        if (idx == NULL) {
            free(pos), free(nrm), free(uv), free(col);
            return fail(c, "indices: %s", e);
        }
    } else {
        ni = np;
    }
#define IX(n) (idx != NULL ? (int)idx[n] : (n))
    tri = (int*)malloc(((size_t)ni + 3) * 3 * sizeof(int));
    if (mode == 4) {
        for (i = 0; i + 2 < ni; i += 3) {
            tri[ntri * 3] = IX(i), tri[ntri * 3 + 1] = IX(i + 1), tri[ntri * 3 + 2] = IX(i + 2), ntri++;
        }
    } else if (mode == 5) {
        for (i = 0; i + 2 < ni; i++) {
            if (i & 1) {
                tri[ntri * 3] = IX(i + 1), tri[ntri * 3 + 1] = IX(i), tri[ntri * 3 + 2] = IX(i + 2);
            } else {
                tri[ntri * 3] = IX(i), tri[ntri * 3 + 1] = IX(i + 1), tri[ntri * 3 + 2] = IX(i + 2);
            }
            ntri++;
        }
    } else {
        for (i = 1; i + 1 < ni; i++) {
            tri[ntri * 3] = IX(0), tri[ntri * 3 + 1] = IX(i), tri[ntri * 3 + 2] = IX(i + 1), ntri++;
        }
    }
#undef IX
    free(idx);
    cs = (Corner*)calloc((size_t)ntri * 3 + 3, sizeof(Corner));
    for (i = 0; i < ntri; i++) {
        int v[3], q, bad = 0;
        float fn[3] = { 0, 1, 0 };

        for (q = 0; q < 3; q++) {
            v[q] = tri[i * 3 + q];
            bad |= v[q] < 0 || v[q] >= np;
        }
        if (bad) {
            continue;
        }
        if (nrm == NULL) { /* flat normals, as glTF asks when a mesh has none */
            const float* p0 = pos + v[0] * 3;
            const float* p1 = pos + v[1] * 3;
            const float* p2 = pos + v[2] * 3;
            float e1[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] }, e2[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
            float l;

            fn[0] = e1[1] * e2[2] - e1[2] * e2[1];
            fn[1] = e1[2] * e2[0] - e1[0] * e2[2];
            fn[2] = e1[0] * e2[1] - e1[1] * e2[0];
            l = sqrtf(fn[0] * fn[0] + fn[1] * fn[1] + fn[2] * fn[2]);
            if (l > 0) {
                fn[0] /= l, fn[1] /= l, fn[2] /= l;
            }
        }
        if (flip) {
            int s = v[1];

            v[1] = v[2];
            v[2] = s;
        }
        for (q = 0; q < 3; q++) {
            Corner* o = &cs[nc + q];
            int x = v[q];

            o->p[0] = pos[x * 3] * c->scale;
            o->p[1] = pos[x * 3 + 1] * c->scale;
            o->p[2] = pos[x * 3 + 2] * c->scale;
            if (nrm != NULL) {
                memcpy(o->n, nrm + x * 3, 12);
            } else {
                memcpy(o->n, fn, 12);
            }
            if (uv != NULL) {
                float u0 = uv[x * 2], v0 = uv[x * 2 + 1];

                o->uv[0] = m->uvm[0] * u0 + m->uvm[1] * v0 + m->uvm[2];
                o->uv[1] = m->uvm[3] * u0 + m->uvm[4] * v0 + m->uvm[5];
            }
            if (m->vtx) {
                float r = 1, g = 1, b = 1, al = 1;

                if (col != NULL) {
                    r = col[x * cc], g = col[x * cc + 1], b = col[x * cc + 2], al = cc == 4 ? col[x * cc + 3] : 1.0f;
                }
                /* the base colour factor times the vertex colour (linear), shown in sRGB */
                o->c[0] = u8c(srgb(r * m->lin[0]));
                o->c[1] = u8c(srgb(g * m->lin[1]));
                o->c[2] = u8c(srgb(b * m->lin[2]));
                o->c[3] = u8c(al * m->lin[3]);
            }
            /* bounds of the rest pose, in model units */
            xform(world, pos + x * 3, box_p);
            for (k = 0; k < 3; k++) {
                float vv = box_p[k] * c->scale;

                if (vv < c->rep->box[k]) c->rep->box[k] = vv;
                if (vv > c->rep->box[3 + k]) c->rep->box[3 + k] = vv;
            }
        }
        nc += 3;
    }
    free(tri);
    use[A_POS] = 1;
    use[A_NRM] = 1;
    use[A_CLR] = m->vtx;
    use[A_TEX] = uv != NULL && m->img >= 0;
    free(pos), free(nrm), free(uv), free(col);
    *out = cs;
    *mat_out = mi;
    return nc;
}

/* ---- joints --------------------------------------------------------------------------------------------------------------------- */

static int add_joint(Ctx* c, int node, int parent)
{
    Jnt* j;

    if (c->nj == c->capj) {
        c->capj = c->capj * 2 + 16;
        c->j = (Jnt*)realloc(c->j, (size_t)c->capj * sizeof(Jnt));
    }
    j = &c->j[c->nj];
    memset(j, 0, sizeof(*j));
    j->node = node;
    j->parent = parent;
    j->s[0] = j->s[1] = j->s[2] = 1.0f;
    j->dobj_first = j->dobj_last = -1;
    j->first_child = j->next_sibling = -1;
    j->blk = -1;
    if (parent >= 0) {
        int* p = &c->j[parent].first_child;

        while (*p >= 0) {
            p = &c->j[*p].next_sibling;
        }
        *p = c->nj;
    }
    if (node >= 0) {
        float m[16];

        mv_gltf_node_local(mj_at(mj_get(c->g.j, "nodes"), node), m);
        decompose(m, j->t, j->r, j->s);
        j->t[0] *= c->scale;
        j->t[1] *= c->scale;
        j->t[2] *= c->scale;
        c->node_joint[node] = c->nj;
    }
    return c->nj++;
}

/* does the node or a node below it carry a mesh? (cycles cut by depth) */
static int has_mesh(Ctx* c, int node, int depth)
{
    const MjVal* nd = mj_at(mj_get(c->g.j, "nodes"), node);
    const MjVal* ch = mj_get(nd, "children");
    int i;

    if (nd == NULL || depth > 200) {
        return 0;
    }
    if (mj_get(nd, "mesh") != NULL) {
        return 1;
    }
    for (i = 0; i < mj_len(ch); i++) {
        if (has_mesh(c, mj_int(mj_at(ch, i), -1), depth + 1)) {
            return 1;
        }
    }
    return 0;
}

static void add_nodes(Ctx* c, int node, int parent, int depth)
{
    const MjVal* nd = mj_at(mj_get(c->g.j, "nodes"), node);
    const MjVal* ch = mj_get(nd, "children");
    int i, ji;

    if (nd == NULL || depth > 200 || c->node_joint[node] >= 0) {
        return;
    }
    c->rep->nodes++;
    if (!has_mesh(c, node, 0)) {
        return;
    }
    ji = add_joint(c, node, parent);
    for (i = 0; i < mj_len(ch); i++) {
        add_nodes(c, mj_int(mj_at(ch, i), -1), ji, depth + 1);
    }
}

static int write_joint(Ctx* c, int ji, int classical)
{
    HaArc* a = c->a;
    Jnt* j = &c->j[ji];
    int b = ha_new_block(a, NULL, JD_SIZE, 4), k;
    uint32_t fl = j->flags;

    j->blk = b;
    if (classical && j->node >= 0) {
        fl |= J_CLASSICAL_SCALE;
    }
    ha_put_u32(a, b, JD_FLAGS, fl);
    for (k = 0; k < 3; k++) {
        ha_put_f32(a, b, 0x14 + 4 * k, j->r[k]);
        ha_put_f32(a, b, 0x20 + 4 * k, j->s[k]);
        ha_put_f32(a, b, 0x2C + 4 * k, j->t[k]);
    }
    if (j->dobj_first >= 0) {
        ha_set_ptr(a, b, JD_DOBJ, j->dobj_first, 0);
    }
    if (j->first_child >= 0) {
        int cb = write_joint(c, j->first_child, classical);

        ha_set_ptr(a, b, JD_CHILD, cb, 0);
    }
    if (j->next_sibling >= 0) {
        int nb = write_joint(c, j->next_sibling, classical);

        ha_set_ptr(a, b, JD_NEXT, nb, 0);
    }
    return b;
}

/* ---- the whole conversion ------------------------------------------------------------------------------------------------------- */

void mv_prop_options_default(MvPropOptions* o)
{
    memset(o, 0, sizeof(*o));
    o->scale = MV_PROP_SCALE_DEFAULT;
    o->tex_format = -1;
    o->max_tex = 1024;
}

const char* mv_prop_tex_format_name(int fmt)
{
    return fmt == MV_TF_CMPR ? "CMPR" : fmt == MV_TF_RGB5A3 ? "RGB5A3" : fmt == MV_TF_RGBA8 ? "RGBA8" : "?";
}

void mv_prop_summary(const MvPropReport* r, char* buf, size_t n)
{
    snprintf(buf, n,
             "%d mesh%s (%d primitive%s), %d triangle%s, %d vertices, %d texture%s, %d material%s; %u bytes of display lists, %d polygon "
             "object%s, %d joint%s; %u bytes; %.1f x %.1f x %.1f units",
             r->meshes, r->meshes == 1 ? "" : "es", r->prims, r->prims == 1 ? "" : "s", r->tris, r->tris == 1 ? "" : "s", r->verts,
             r->textures, r->textures == 1 ? "" : "s", r->materials, r->materials == 1 ? "" : "s", (unsigned)r->dl_bytes, r->pobjs,
             r->pobjs == 1 ? "" : "s", r->joints, r->joints == 1 ? "" : "s", (unsigned)r->file_size, r->box[3] - r->box[0],
             r->box[4] - r->box[1], r->box[5] - r->box[2]);
}

int mv_prop_tex_format_parse(const char* s)
{
    if (s == NULL) {
        return -1;
    }
    if (strcmp(s, "cmpr") == 0 || strcmp(s, "CMPR") == 0) return MV_TF_CMPR;
    if (strcmp(s, "rgb5a3") == 0 || strcmp(s, "RGB5A3") == 0) return MV_TF_RGB5A3;
    if (strcmp(s, "rgba8") == 0 || strcmp(s, "RGBA8") == 0) return MV_TF_RGBA8;
    return -1;
}

uint8_t* mv_gltf_prop(const char* path, const MvPropOptions* opt_in, size_t* out_size, MvPropReport* rep, char* err, int err_size)
{
    Ctx cx;
    Ctx* c = &cx;
    MvPropOptions opt;
    const MjVal* scenes;
    const MjVal* nodes;
    const MjVal* roots = NULL;
    int i, root, classical = 0, sc;
    uint8_t* out = NULL;
    size_t on = 0;

    memset(c, 0, sizeof(*c));
    memset(rep, 0, sizeof(*rep));
    *out_size = 0;
    if (opt_in != NULL) {
        opt = *opt_in;
    } else {
        mv_prop_options_default(&opt);
    }
    if (!(opt.scale > 0.0f)) {
        opt.scale = MV_PROP_SCALE_DEFAULT;
    }
    if (opt.max_tex <= 0 || opt.max_tex > 1024) {
        opt.max_tex = 1024;
    }
    c->opt = &opt;
    c->rep = rep;
    c->scale = opt.scale;
    for (i = 0; i < 3; i++) {
        rep->box[i] = 1e30f;
        rep->box[3 + i] = -1e30f;
    }
    if (!mv_gltf_open(&c->g, path, c->err, sizeof(c->err))) {
        snprintf(err, (size_t)err_size, "%s", c->err);
        mv_gltf_free(&c->g);
        return NULL;
    }
    c->a = (HaArc*)calloc(1, sizeof(HaArc));
    nodes = mj_get(c->g.j, "nodes");
    c->node_joint = (int*)malloc(((size_t)c->g.n_nodes + 1) * sizeof(int));
    for (i = 0; i < c->g.n_nodes; i++) {
        c->node_joint[i] = -1;
    }
    /* what is left out */
    if (mj_len(mj_get(c->g.j, "animations")) > 0) {
        DROP(c, "%d animation%s: a prop of this kind is static", mj_len(mj_get(c->g.j, "animations")),
             mj_len(mj_get(c->g.j, "animations")) == 1 ? "" : "s");
    }
    if (mj_len(mj_get(c->g.j, "cameras")) > 0) {
        DROP(c, "cameras");
    }
    {
        const MjVal* used = mj_get(c->g.j, "extensionsUsed");

        for (i = 0; i < mj_len(used); i++) {
            const char* x = mj_str(mj_at(used, i), "");

            if (strcmp(x, "KHR_texture_transform") != 0 && strcmp(x, "KHR_materials_unlit") != 0) {
                DROP(c, "the extension %s", x);
            }
        }
    }
    /* the joints: a root without a transform, then the default scene's nodes that carry meshes */
    root = add_joint(c, -1, -1);
    scenes = mj_get(c->g.j, "scenes");
    sc = mj_int(mj_get(c->g.j, "scene"), 0);
    if (mj_len(scenes) > 0) {
        roots = mj_get(mj_at(scenes, sc < mj_len(scenes) ? sc : 0), "nodes");
        for (i = 0; i < mj_len(roots); i++) {
            add_nodes(c, mj_int(mj_at(roots, i), -1), root, 0);
        }
    } else {
        for (i = 0; i < c->g.n_nodes; i++) {
            if (c->g.parent[i] < 0) {
                add_nodes(c, i, root, 0);
            }
        }
    }
    /* the meshes */
    {
        int n_skinned = 0;

        for (i = 0; i < c->g.n_nodes && !c->failed; i++) {
            const MjVal* nd = mj_at(nodes, i);
            const MjVal* mesh;
            const MjVal* prims;
            int ji = c->node_joint[i], p, skinned;
            float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

            if (ji < 0 || mj_get(nd, "mesh") == NULL) {
                continue;
            }
            mesh = mj_at(mj_get(c->g.j, "meshes"), mj_int(mj_get(nd, "mesh"), -1));
            prims = mj_get(mesh, "primitives");
            skinned = mj_get(nd, "skin") != NULL;
            if (skinned) {
                n_skinned++;
                ji = root; /* a skinned mesh's vertices are in the skeleton's space: drawn in its rest pose */
            }
            rep->meshes++;
            for (p = 0; p < mj_len(prims) && !c->failed; p++) {
                Corner* cs = NULL;
                int use[A_COUNT] = { 0 }, mi = 0;
                int n = read_prim(c, mj_at(prims, p), skinned ? ident : c->g.world + (size_t)i * 16, skinned, &cs, use, &mi);

                if (n > 0 && !c->failed) {
                    rep->prims++;
                    write_prim(c, ji, mi, cs, n, use);
                }
                free(cs);
            }
        }
        if (n_skinned > 0) {
            DROP(c, "the skin of %d mesh%s: drawn in the rest pose", n_skinned, n_skinned == 1 ? "" : "es");
        }
    }
    if (!c->failed && rep->tris == 0) {
        fail(c, "the file's default scene has no triangles to draw");
    }
    if (!c->failed) {
        int sd, list, ms, j;

        /* draw-pass bits: each joint's own, and the ROOT bits on it and every joint above it */
        for (j = c->nj - 1; j >= 0; j--) {
            uint32_t pass = c->j[j].flags & (J_OPA | J_XLU | J_TEXEDGE);
            int p;

            if (pass == 0) {
                continue;
            }
            for (p = j; p >= 0; p = c->j[p].parent) {
                c->j[p].flags |= ((pass >> 18) & 7u) << 28;
            }
        }
        for (j = 0; j < c->nj; j++) {
            if (c->j[j].node >= 0 && (fabsf(c->j[j].s[0] - c->j[j].s[1]) > 1e-4f || fabsf(c->j[j].s[1] - c->j[j].s[2]) > 1e-4f)) {
                classical = 1; /* a stretched joint: children follow it as in glTF (no compensation of the parent's scale) */
            }
        }
        rep->joints = c->nj;
        write_joint(c, root, classical);
        ms = ha_new_block(c->a, NULL, 0x10, 4);
        ha_set_ptr(c->a, ms, MS_JOINT, c->j[root].blk, 0);
        list = ha_new_block(c->a, NULL, 8, 4);
        ha_set_ptr(c->a, list, 0, ms, 0);
        sd = ha_new_block(c->a, NULL, 0x10, 4);
        ha_set_ptr(c->a, sd, SD_MODELS, list, 0);
        c->a->pub = (HaSym*)calloc(1, sizeof(HaSym));
        snprintf(c->a->pub[0].name, sizeof(c->a->pub[0].name), "scene_data");
        c->a->pub[0].blk = sd;
        c->a->pub[0].off = 0;
        c->a->n_pub = 1;
        out = ha_write(c->a, HA_LAYOUT_ORIGINAL, &on);
        if (out == NULL) {
            fail(c, "the archive could not be written");
        }
    }
    if (!c->failed) {
        rep->file_size = (uint32_t)on;
        if (on > FK_SCENE_ROOM) {
            fail(c, "the model is %zu bytes, over the %u bytes a place's scenery may take", on, (unsigned)FK_SCENE_ROOM);
        } else {
            if (rep->dobjs > FK_PROPS_MESHES) {
                WARN(c, "%d meshes: the game takes %d per place, so it would leave this prop out", rep->dobjs, FK_PROPS_MESHES);
            }
            if (rep->joints > FK_PROPS_JOINTS) {
                WARN(c, "%d joints: the game takes %d per place, so it would leave this prop out", rep->joints, FK_PROPS_JOINTS);
            }
            if (rep->dl_bytes > FK_PROPS_DL_BYTES) {
                WARN(c, "%u bytes of display lists: the game draws at most %u per place every frame, so it would leave this prop out",
                     (unsigned)rep->dl_bytes, (unsigned)FK_PROPS_DL_BYTES);
            } else if (rep->dl_bytes > FK_PROPS_DL_BYTES / 4) {
                WARN(c, "%u bytes of display lists: a quarter of the %u a place may draw every frame", (unsigned)rep->dl_bytes,
                     (unsigned)FK_PROPS_DL_BYTES);
            }
            if (rep->pobjs > rep->dobjs) {
                line(c, "note: %d polygon objects for %d mesh%s (a polygon object holds at most %d vertices)", rep->pobjs, rep->dobjs, rep->dobjs == 1 ? "" : "es",
                     MAX_PObj_VERTS);
            }
        }
    }
    if (c->failed) {
        free(out);
        out = NULL;
        snprintf(err, (size_t)err_size, "%s", c->err);
    } else {
        *out_size = on;
    }
    if (rep->box[0] > rep->box[3]) {
        memset(rep->box, 0, sizeof(rep->box));
    }
    ha_free(c->a);
    free(c->j);
    free(c->m);
    free(c->im);
    free(c->node_joint);
    mv_gltf_free(&c->g);
    return out;
}
