/*
 * The Scene tab's drawing (mv_stage.h): several models in one picture, a background, the viewer's lights or a game environment's
 * lights and fog, and pictures larger than the window drawn tile by tile (an off-centre frustum per tile, so the tiles join without a
 * seam). The game's own environments (arenas and map stages) are read from the disc's main.dol with the layouts of
 * include/game/scene_def.h; the lights are made the way the battle and the map make them (src/game/effect.c's arena set-up,
 * src/game/unit_800060C8.c's map lights, src/game/light.c, src/game/fog.c).
 */
#include "mv_model_priv.h"
#include "mv_stage.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <aurora/aurora.h>
#include <dolphin/gx.h>
#include <dolphin/mtx.h>
#include <sysdolphin/baselib/cobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/fog.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/lobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/state.h>
#include <sysdolphin/baselib/tobj.h>
#include <sysdolphin/baselib/wobj.h>

#include "mv_texenc.h"

HSD_CObj* mv_gfx_cobj(void);
float mv_gfx_coord_scale(int force_native);

/* ---- the picture in progress ------------------------------------------------------------------------------------------------- */

static struct {
    int active;
    MvStageCam cam;
    float scale;        /* GX units per framebuffer pixel */
} g_st;

int mv_stage_begin(const MvStageCam* c)
{
    HSD_CObj* cobj = mv_gfx_cobj();
    HSD_RectS16 vp;
    Vec3 eye, at;
    float n, top, right, l, r, t, b;
    float s;

    g_st.active = 0;
    if (cobj == NULL || c->tile_w <= 0 || c->tile_h <= 0 || c->full_w <= 0 || c->full_h <= 0) {
        return 0;
    }
    s = mv_gfx_coord_scale(c->native);
    g_st.cam = *c;
    g_st.scale = s;
    eye.x = c->eye[0];
    eye.y = c->eye[1];
    eye.z = c->eye[2];
    at.x = c->target[0];
    at.y = c->target[1];
    at.z = c->target[2];
    HSD_CObjSetEyePosition(cobj, &eye);
    HSD_CObjSetInterest(cobj, &at);
    n = c->near_z;
    HSD_CObjSetNear(cobj, n);
    HSD_CObjSetFar(cobj, c->far_z);
    /* the whole picture's frustum at the near plane, cut to the tile */
    top = n * tanf(c->fov_deg * 0.5f * 0.017453292519943295f);
    right = top * (float)c->full_w / (float)c->full_h;
    l = -right + 2.0f * right * (float)c->tile_x / (float)c->full_w;
    r = -right + 2.0f * right * (float)(c->tile_x + c->tile_w) / (float)c->full_w;
    t = top - 2.0f * top * (float)c->tile_y / (float)c->full_h;
    b = top - 2.0f * top * (float)(c->tile_y + c->tile_h) / (float)c->full_h;
    HSD_CObjSetFrustum(cobj, t, b, l, r);
    if (s == 1.0f) {
        vp.xmin = (s16)c->vp_x;
        vp.xmax = (s16)(c->vp_x + c->tile_w);
        vp.ymin = (s16)c->vp_y;
        vp.ymax = (s16)(c->vp_y + c->tile_h);
    } else {
        vp.xmin = (s16)floorf((float)c->vp_x * s + 0.5f);
        vp.xmax = (s16)floorf((float)(c->vp_x + c->tile_w) * s + 0.5f);
        vp.ymin = (s16)floorf((float)c->vp_y * s + 0.5f);
        vp.ymax = (s16)floorf((float)(c->vp_y + c->tile_h) * s + 0.5f);
    }
    HSD_CObjSetViewport(cobj, &vp);
    HSD_CObjSetScissorx4(cobj, (u16)vp.xmin, (u16)vp.xmax, (u16)vp.ymin, (u16)vp.ymax);
    if (!HSD_CObjSetCurrent(cobj)) {
        return 0;
    }
    HSD_LObjDeleteCurrentAll(NULL);
    HSD_FogSet(NULL);
    g_st.active = 1;
    return 1;
}

void mv_stage_matrices(float view[12], float proj[16])
{
    HSD_CObj* cobj = mv_gfx_cobj();
    Mtx v;
    Mtx44 p;
    int i, j;

    HSD_CObjGetViewingMtx(cobj, v);
    makeProjectionMtx(cobj, p);
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 4; j++) {
            view[i * 4 + j] = v[i][j];
        }
    }
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            proj[i * 4 + j] = p[i][j];
        }
    }
}

void mv_stage_end(void)
{
    if (!g_st.active) {
        return;
    }
    HSD_FogSet(NULL);
    HSD_LObjDeleteCurrentAll(NULL);
    HSD_LObjSetupInit(HSD_CObjGetCurrent());
    HSD_CObjEndCurrent();
    g_st.active = 0;
}

/* ---- backgrounds ------------------------------------------------------------------------------------------------------------- */

/* GX state for flat quads in tile pixel coordinates (0..tile_w, 0..tile_h, y down), no depth. */
static void quad_state(int textured)
{
    Mtx44 o;
    Mtx id;
    const MvStageCam* c = &g_st.cam;

    MTXOrtho(o, 0.0f, (float)c->tile_h, 0.0f, (float)c->tile_w, 0.0f, 1.0f);
    GXSetProjection(o, GX_ORTHOGRAPHIC);
    MTXIdentity(id);
    GXLoadPosMtxImm(id, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetNumTexGens(textured ? 1 : 0);
    if (textured) {
        GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    }
    GXSetNumTevStages(1);
    GXSetTevOrder(GX_TEVSTAGE0, textured ? GX_TEXCOORD0 : GX_TEXCOORD_NULL, textured ? GX_TEXMAP0 : GX_TEXMAP_NULL, GX_COLOR0A0);
    GXSetTevOp(GX_TEVSTAGE0, textured ? GX_MODULATE : GX_PASSCLR);
    GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GXSetCullMode(GX_CULL_NONE);
    {
        GXColor black = { 0, 0, 0, 0 };
        GXSetFog(GX_FOG_NONE, 0.0f, 0.0f, 0.0f, 0.0f, black);
    }
    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    if (textured) {
        GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    }
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
}

static void quad_done(void)
{
    /* the models' camera again (projection and matrices), and HSD's state cache forgets what the quads set */
    HSD_CObjSetCurrent(mv_gfx_cobj());
    HSD_StateInvalidate(HSD_STATE_ALL);
}

static u8 c8(float v)
{
    return (u8)(v <= 0.0f ? 0 : v >= 1.0f ? 255 : (int)(v * 255.0f + 0.5f));
}

void mv_stage_bg_gradient(const float top[3], const float bottom[3])
{
    const MvStageCam* c = &g_st.cam;
    float y0, y1, k0, k1, w = (float)c->tile_w, h = (float)c->tile_h;
    float ct[3], cb[3];
    int i;

    if (!g_st.active) {
        return;
    }
    /* the gradient runs over the whole picture; the tile shows its part */
    k0 = (float)c->tile_y / (float)c->full_h;
    k1 = (float)(c->tile_y + c->tile_h) / (float)c->full_h;
    for (i = 0; i < 3; i++) {
        ct[i] = top[i] + (bottom[i] - top[i]) * k0;
        cb[i] = top[i] + (bottom[i] - top[i]) * k1;
    }
    y0 = 0.0f;
    y1 = h;
    quad_state(0);
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(0.0f, y0, -0.5f);
    GXColor4u8(c8(ct[0]), c8(ct[1]), c8(ct[2]), 255);
    GXPosition3f32(w, y0, -0.5f);
    GXColor4u8(c8(ct[0]), c8(ct[1]), c8(ct[2]), 255);
    GXPosition3f32(w, y1, -0.5f);
    GXColor4u8(c8(cb[0]), c8(cb[1]), c8(cb[2]), 255);
    GXPosition3f32(0.0f, y1, -0.5f);
    GXColor4u8(c8(cb[0]), c8(cb[1]), c8(cb[2]), 255);
    quad_done();
}

#define BD_CHUNK 1024

typedef struct BdChunk {
    int x, y, w, h;      /* in image pixels */
    uint8_t* texels;     /* GX RGBA8 tiles, big-endian */
    GXTexObj obj;
} BdChunk;

struct MvBackdrop {
    int w, h;
    int n;
    BdChunk* ch;
};

MvBackdrop* mv_backdrop_create(const uint8_t* rgba, int w, int h)
{
    MvBackdrop* b;
    int cx, cy, k = 0;

    if (rgba == NULL || w <= 0 || h <= 0) {
        return NULL;
    }
    b = (MvBackdrop*)calloc(1, sizeof(*b));
    b->w = w;
    b->h = h;
    b->n = ((w + BD_CHUNK - 1) / BD_CHUNK) * ((h + BD_CHUNK - 1) / BD_CHUNK);
    b->ch = (BdChunk*)calloc((size_t)b->n, sizeof(BdChunk));
    for (cy = 0; cy < h; cy += BD_CHUNK) {
        for (cx = 0; cx < w; cx += BD_CHUNK) {
            BdChunk* c = &b->ch[k++];
            MvImage im;
            size_t sz = 0;
            int y;

            c->x = cx;
            c->y = cy;
            c->w = w - cx < BD_CHUNK ? w - cx : BD_CHUNK;
            c->h = h - cy < BD_CHUNK ? h - cy : BD_CHUNK;
            im.w = c->w;
            im.h = c->h;
            im.format = 6;
            im.rgba = (uint8_t*)malloc((size_t)c->w * c->h * 4);
            for (y = 0; y < c->h; y++) {
                memcpy(im.rgba + (size_t)y * c->w * 4, rgba + ((size_t)(cy + y) * w + cx) * 4, (size_t)c->w * 4);
            }
            c->texels = mv_gx_encode(&im, MV_TF_RGBA8, 1, &sz);
            free(im.rgba);
            GXInitTexObj(&c->obj, c->texels, (u16)c->w, (u16)c->h, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
            GXInitTexObjLOD(&c->obj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
        }
    }
    return b;
}

void mv_backdrop_free(MvBackdrop* b)
{
    int i;

    if (b == NULL) {
        return;
    }
    for (i = 0; i < b->n; i++) {
        free(b->ch[i].texels);
    }
    free(b->ch);
    free(b);
}

void mv_backdrop_size(const MvBackdrop* b, int* w, int* h)
{
    *w = b != NULL ? b->w : 0;
    *h = b != NULL ? b->h : 0;
}

void mv_stage_bg_image(MvBackdrop* b, int fit, const float fill[3])
{
    const MvStageCam* c = &g_st.cam;
    float fw = (float)c->full_w, fh = (float)c->full_h;
    float ix, iy, iw, ih, sx, sy;
    int i;

    if (!g_st.active) {
        return;
    }
    mv_stage_bg_gradient(fill, fill);
    if (b == NULL) {
        return;
    }
    /* where the image lies in the whole picture */
    if (fit == MV_FIT_STRETCH) {
        ix = iy = 0.0f;
        iw = fw;
        ih = fh;
    } else {
        float k = (fit == MV_FIT_COVER) ? fmaxf(fw / (float)b->w, fh / (float)b->h) : fminf(fw / (float)b->w, fh / (float)b->h);

        iw = (float)b->w * k;
        ih = (float)b->h * k;
        ix = (fw - iw) * 0.5f;
        iy = (fh - ih) * 0.5f;
    }
    sx = iw / (float)b->w;
    sy = ih / (float)b->h;
    quad_state(1);
    for (i = 0; i < b->n; i++) {
        const BdChunk* ch = &b->ch[i];
        float x0 = ix + (float)ch->x * sx - (float)c->tile_x, x1 = ix + (float)(ch->x + ch->w) * sx - (float)c->tile_x;
        float y0 = iy + (float)ch->y * sy - (float)c->tile_y, y1 = iy + (float)(ch->y + ch->h) * sy - (float)c->tile_y;

        if (x1 <= 0.0f || y1 <= 0.0f || x0 >= (float)c->tile_w || y0 >= (float)c->tile_h) {
            continue;
        }
        GXLoadTexObj((GXTexObj*)&ch->obj, GX_TEXMAP0);
        GXBegin(GX_QUADS, GX_VTXFMT0, 4);
        GXPosition3f32(x0, y0, -0.5f);
        GXColor4u8(255, 255, 255, 255);
        GXTexCoord2f32(0.0f, 0.0f);
        GXPosition3f32(x1, y0, -0.5f);
        GXColor4u8(255, 255, 255, 255);
        GXTexCoord2f32(1.0f, 0.0f);
        GXPosition3f32(x1, y1, -0.5f);
        GXColor4u8(255, 255, 255, 255);
        GXTexCoord2f32(1.0f, 1.0f);
        GXPosition3f32(x0, y1, -0.5f);
        GXColor4u8(255, 255, 255, 255);
        GXTexCoord2f32(0.0f, 1.0f);
    }
    quad_done();
}

/* ---- lights ------------------------------------------------------------------------------------------------------------------ */

static HSD_LObj* g_v_amb;
static HSD_LObj* g_v_sun;
static HSD_LightDesc g_v_amb_desc, g_v_sun_desc;
static HSD_WObjDesc g_v_sun_pos;

void mv_stage_lights_viewer(int lit, float ambient, float diffuse, float yaw, float pitch)
{
    GXColor c;
    Vec3 lp;
    float cp = cosf(pitch);

    if (!g_st.active) {
        return;
    }
    if (g_v_amb == NULL) {
        g_v_amb_desc.flags = LOBJ_AMBIENT | 4;
        g_v_amb_desc.color.r = g_v_amb_desc.color.g = g_v_amb_desc.color.b = 0x60;
        g_v_amb_desc.color.a = 0xFF;
        g_v_amb = HSD_LObjLoadDesc(&g_v_amb_desc);
        g_v_sun_pos.pos.x = 1000.0f;
        g_v_sun_pos.pos.y = 2000.0f;
        g_v_sun_pos.pos.z = 1000.0f;
        g_v_sun_desc.flags = LOBJ_INFINITE | 0xC;
        g_v_sun_desc.color.r = g_v_sun_desc.color.g = g_v_sun_desc.color.b = 0xC0;
        g_v_sun_desc.color.a = 0xFF;
        g_v_sun_desc.position = &g_v_sun_pos;
        g_v_sun = HSD_LObjLoadDesc(&g_v_sun_desc);
    }
    if (g_v_amb == NULL || g_v_sun == NULL) {
        return;
    }
    lp.x = 1000.0f * cp * sinf(yaw);
    lp.y = 1000.0f * sinf(pitch);
    lp.z = 1000.0f * cp * cosf(yaw);
    HSD_LObjSetPosition(g_v_sun, &lp);
    c.r = c.g = c.b = c8(diffuse);
    c.a = 255;
    HSD_LObjSetColor(g_v_sun, c);
    c.r = c.g = c.b = lit ? c8(ambient) : 255;
    HSD_LObjSetColor(g_v_amb, c);
    HSD_LObjDeleteCurrentAll(NULL);
    HSD_LObjAddCurrent(g_v_amb);
    if (lit) {
        HSD_LObjAddCurrent(g_v_sun);
    }
    HSD_LObjSetupInit(HSD_CObjGetCurrent());
}

/* A second light for the models (fill or rim): an infinite light from the yaw/pitch direction, added to the lights already current. */
static HSD_LObj* g_fill;
static HSD_LightDesc g_fill_desc;
static HSD_WObjDesc g_fill_pos;

void mv_stage_light_fill(const float color[3], float strength, float yaw, float pitch)
{
    GXColor c;
    Vec3 lp;
    float cp = cosf(pitch);

    if (!g_st.active) {
        return;
    }
    if (g_fill == NULL) {
        g_fill_pos.pos.x = 0.0f;
        g_fill_pos.pos.y = 1000.0f;
        g_fill_pos.pos.z = 0.0f;
        g_fill_desc.flags = LOBJ_INFINITE | 0x4; /* diffuse only: a fill adds no highlight */
        g_fill_desc.color.r = g_fill_desc.color.g = g_fill_desc.color.b = 0x80;
        g_fill_desc.color.a = 0xFF;
        g_fill_desc.position = &g_fill_pos;
        g_fill = HSD_LObjLoadDesc(&g_fill_desc);
        if (g_fill == NULL) {
            return;
        }
    }
    lp.x = 1000.0f * cp * sinf(yaw);
    lp.y = 1000.0f * sinf(pitch);
    lp.z = 1000.0f * cp * cosf(yaw);
    HSD_LObjSetPosition(g_fill, &lp);
    c.r = c8(color[0] * strength);
    c.g = c8(color[1] * strength);
    c.b = c8(color[2] * strength);
    c.a = 255;
    HSD_LObjSetColor(g_fill, c);
    HSD_LObjAddCurrent(g_fill);
    HSD_LObjSetupInit(HSD_CObjGetCurrent());
}

/* The environment's lights, made once per environment (kept until another one is asked for). */
typedef struct EnvLightObj {
    HSD_LObj* lobj;
    HSD_LightDesc desc;
    HSD_WObjDesc pos, interest;
    union {
        HSD_LightPointDesc point;
        HSD_LightSpotDesc spot;
        HSD_LightAttn attn;
    } u;
} EnvLightObj;

static EnvLightObj g_env_l[8];
static MvEnv g_env_made;
static int g_env_valid;

static float wf(uint32_t w)
{
    float f;

    memcpy(&f, &w, sizeof(f));
    return f;
}

static void make_env_lights(const MvEnv* env)
{
    int i;

    for (i = 0; i < 8; i++) {
        EnvLightObj* o = &g_env_l[i];
        const MvEnvLight* l = &env->light[i];

        if (o->lobj != NULL) {
            HSD_LObjRemoveAll(o->lobj);
        }
        memset(o, 0, sizeof(*o));
        if (l->type <= 0 || l->type > 6) {
            continue;
        }
        o->desc.color.r = l->color[0];
        o->desc.color.g = l->color[1];
        o->desc.color.b = l->color[2];
        o->desc.color.a = l->color[3];
        o->pos.pos.x = l->pos[0];
        o->pos.pos.y = l->pos[1];
        o->pos.pos.z = l->pos[2];
        o->interest.pos.x = l->interest[0];
        o->interest.pos.y = l->interest[1];
        o->interest.pos.z = l->interest[2];
        switch (l->type) {
        case 1: /* light_set_ambient */
            o->desc.flags = (u16)(l->flags & ~LOBJ_SPECULAR);
            break;
        case 2: /* light_set_infinite */
            o->desc.flags = (u16)(l->flags | LOBJ_INFINITE);
            o->desc.position = &o->pos;
            break;
        case 3: /* light_set_point */
            o->u.point.ref_br = wf(l->desc[0]);
            o->u.point.ref_dist = wf(l->desc[1]);
            o->u.point.dist_func = l->desc[2];
            o->desc.flags = (u16)(l->flags | LOBJ_POINT);
            o->desc.position = &o->pos;
            o->desc.u.point = &o->u.point;
            break;
        case 4: /* light_set_point_attn */
        case 6: /* light_set_spot_attn */
            o->u.attn.a0 = wf(l->desc[0]);
            o->u.attn.a1 = wf(l->desc[1]);
            o->u.attn.a2 = wf(l->desc[2]);
            o->u.attn.k0 = wf(l->desc[3]);
            o->u.attn.k1 = wf(l->desc[4]);
            o->u.attn.k2 = wf(l->desc[5]);
            o->desc.attnflags = LOBJ_LIGHT_ATTN;
            o->desc.flags = (u16)(l->flags | (l->type == 4 ? LOBJ_POINT : LOBJ_SPOT));
            o->desc.position = &o->pos;
            if (l->type == 6) {
                o->desc.interest = &o->interest;
            }
            o->desc.u.attn = &o->u.attn;
            break;
        case 5: /* light_set_spot */
            o->u.spot.cutoff = wf(l->desc[0]);
            o->u.spot.spot_func = l->desc[1];
            o->u.spot.ref_br = wf(l->desc[2]);
            o->u.spot.ref_dist = wf(l->desc[3]);
            o->u.spot.dist_func = l->desc[4];
            o->desc.flags = (u16)(l->flags | LOBJ_SPOT);
            o->desc.position = &o->pos;
            o->desc.interest = &o->interest;
            o->desc.u.spot = &o->u.spot;
            break;
        }
        o->lobj = HSD_LObjLoadDesc(&o->desc);
    }
    g_env_made = *env;
    g_env_valid = 1;
}

void mv_stage_lights_env(const MvEnv* env)
{
    int i;

    if (!g_st.active || env == NULL) {
        return;
    }
    if (!g_env_valid || memcmp(&g_env_made, env, sizeof(*env)) != 0) {
        make_env_lights(env);
    }
    HSD_LObjDeleteCurrentAll(NULL);
    for (i = 0; i < 8; i++) {
        if (g_env_l[i].lobj != NULL) {
            HSD_LObjAddCurrent(g_env_l[i].lobj);
        }
    }
    HSD_LObjSetupInit(HSD_CObjGetCurrent());
}

/* ---- fog --------------------------------------------------------------------------------------------------------------------- */

static HSD_Fog* g_fog;
static HSD_FogDesc g_fog_desc;
static HSD_Fog* g_fog_cur;

void mv_stage_fog(const MvEnv* env)
{
    static const u32 k_type[6] = { 0, 2, 4, 5, 6, 7 }; /* fog_set: the game's fog types to GXFogType */

    g_fog_cur = NULL;
    if (env == NULL || env->fog_type <= 0 || env->fog_type >= 6) {
        return;
    }
    if (g_fog == NULL) {
        g_fog_desc.type = 2;
        g_fog_desc.start = 100.0f;
        g_fog_desc.end = 1000.0f;
        g_fog = HSD_FogLoadDesc(&g_fog_desc);
        if (g_fog == NULL) {
            return;
        }
    }
    g_fog->type = k_type[env->fog_type];
    g_fog->start = env->fog_start;
    g_fog->end = env->fog_end;
    g_fog->color.r = env->fog_color[0];
    g_fog->color.g = env->fog_color[1];
    g_fog->color.b = env->fog_color[2];
    g_fog->color.a = env->fog_color[3];
    g_fog_cur = g_fog;
}

/* ---- models ------------------------------------------------------------------------------------------------------------------ */

void mv_stage_draw(MvModel* m, int pass)
{
    if (!g_st.active || m == NULL || m->root == NULL) {
        return;
    }
    HSD_FogSet(g_fog_cur);
    HSD_JObjDispAll(m->root, NULL, pass == 0 ? 5 : 2, 0);
}

/* ---- the game's environments --------------------------------------------------------------------------------------------- */

#define ADDR_ARENAS 0x8015B230u /* ArenaDef[20], 0x990 bytes each */
#define ADDR_STAGES 0x80167170u /* StageDef[27], 0x7A0 bytes each */

static uint32_t rd32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int16_t rds16(const uint8_t* p)
{
    return (int16_t)((uint16_t)p[0] << 8 | p[1]);
}

static float rdf(const uint8_t* p)
{
    return wf(rd32(p));
}

int mv_env_read(MvDisc* disc, int stage, int i, MvEnvDef* out)
{
    uint32_t size = stage ? 0x7A0u : 0x990u;
    uint32_t addr = (stage ? ADDR_STAGES : ADDR_ARENAS) + (uint32_t)i * size;
    const uint8_t* p;
    int k, t, l;

    memset(out, 0, sizeof(*out));
    if (i < 0 || i >= (stage ? MV_STAGES : MV_ARENAS)) {
        return 0;
    }
    p = mv_dol_at(disc, addr, size);
    if (p == NULL) {
        return 0;
    }
    for (k = 0; k < 20; k++) {
        const uint8_t* q = p + k * 0x1C;
        MvPlacement* pl = &out->place[k];
        uint8_t fe = q[0xE], ff = q[0xF];

        pl->model_id = (int)((uint16_t)q[0] << 8 | q[1]);
        for (t = 0; t < 3; t++) {
            pl->pos[t] = (float)rds16(q + 2 + 2 * t);
            pl->rot_deg[t] = (float)rds16(q + 8 + 2 * t);
        }
        for (t = 0; t < 3; t++) {
            if (stage) { /* the map reads the time-0 bits only and never hides an object */
                pl->shown[t] = (fe >> 1) & 1;
                pl->fog[t] = (ff >> 6) & 1;
            } else {
                int v = (fe >> 1) & 0x7F;

                pl->shown[t] = (v & (1 << (t * 2))) ? 1 : (v & (2 << (t * 2))) ? 2 : 0;
                pl->fog[t] = ((((int)fe << 8) | ff) >> 6) & 7 & (1 << t) ? 1 : 0;
            }
            /* the parts hidden at that time of day (the map uses the first mask only) */
            pl->pobj_mask[t] = rd32(q + 0x10 + 4 * (stage ? 0 : t));
        }
        if (!stage && k == 19) { /* the battle hides slot 0x27 (model_set_visible(0x27, 0) in the arena set-up) */
            pl->shown[0] = pl->shown[1] = pl->shown[2] = 0;
        }
    }
    for (t = 0; t < 3; t++) {
        const uint8_t* e = p + 0x230 + t * 0x1D0;
        MvEnv* env = &out->env[t];

        env->fog_type = e[0];
        memcpy(env->fog_color, e + 1, 4);
        env->fog_start = rdf(e + 8);
        env->fog_end = rdf(e + 0xC);
        for (l = 0; l < 8; l++) {
            const uint8_t* q = e + 0x10 + l * 0x38;
            MvEnvLight* li = &env->light[l];
            int low = q[0] & 0xF, w;

            li->type = q[0] >> 4;
            li->flags = (low & 1 ? 4 : 0) | (low & 2 ? 8 : 0) | (low & 4 ? 0x10 : 0);
            memcpy(li->color, q + 1, 4);
            for (w = 0; w < 3; w++) {
                li->pos[w] = rdf(q + 8 + 4 * w);
                li->interest[w] = rdf(q + 0x14 + 4 * w);
            }
            for (w = 0; w < 6; w++) {
                li->desc[w] = rd32(q + 0x20 + 4 * w);
            }
            if (stage) { /* the map: lights 0, 1, 2 as ambient, infinite and point (light_set_ambient / light_set_infinite / light_set_point), the others removed */
                li->type = l == 0 ? 1 : l == 1 ? 2 : l == 2 ? 3 : 0;
            }
        }
    }
    return 1;
}

/* ---- a placement's hidden parts (the arena table's mask per time of day) -------------------------------------------------- */

/* The battle hides the PObjs whose bit is set in the placement's mask for the time of day (effect.c's arena set-up ->
 * model_set_pobj_mask; model_draw sets both cull flags, 0xC000, on those PObjs for the draw and puts the file's flags back after).
 * The PObjs are counted as model_for_each_pobj counts them: from the first model set's root joint, DObjs and their PObjs in order,
 * children depth first, no descent below an instance joint. */
#define MV_MASK_MAX 32

typedef struct MaskWalk {
    uint32_t mask;
    int index;
    int n;
    HSD_PObj* pobj[MV_MASK_MAX];
    u16 flags[MV_MASK_MAX];
} MaskWalk;

static void mask_walk(HSD_JObj* j, MaskWalk* w)
{
    HSD_JObj* c;

    if (j == NULL) {
        return;
    }
    if (union_type_dobj(j)) {
        HSD_DObj* d;

        for (d = j->u.dobj; d != NULL; d = d->next) {
            HSD_PObj* p;

            for (p = d->pobj; p != NULL; p = p->next) {
                if (w->index < MV_MASK_MAX && (w->mask & (1u << w->index)) && w->n < MV_MASK_MAX) {
                    w->pobj[w->n] = p;
                    w->flags[w->n] = p->flags;
                    w->n++;
                }
                w->index++;
            }
        }
    }
    if (j->flags & JOBJ_INSTANCE) {
        return;
    }
    for (c = j->child; c != NULL; c = c->next) {
        mask_walk(c, w);
    }
}

void mv_stage_draw_masked(MvModel* m, int pass, uint32_t mask)
{
    MaskWalk w;
    int i;

    if (mask == 0 || m == NULL || m->root == NULL) {
        mv_stage_draw(m, pass);
        return;
    }
    memset(&w, 0, sizeof(w));
    w.mask = mask;
    mask_walk(m->root->child, &w);
    for (i = 0; i < w.n; i++) {
        w.pobj[i]->flags |= 0xC000; /* POBJ_CULLFRONT | POBJ_CULLBACK: not drawn */
    }
    mv_stage_draw(m, pass);
    for (i = 0; i < w.n; i++) {
        w.pobj[i]->flags = w.flags[i];
    }
}

/* ---- diagnostics: the materials of a model ------------------------------------------------------------------------------- */

static void mat_walk(HSD_JObj* j, int* jn, void (*out)(void* u, const char* line), void* u)
{
    char b[400];
    int me = (*jn)++;
    HSD_JObj* c;

    if (union_type_dobj(j)) {
        HSD_DObj* d;
        int dn = 0;

        for (d = j->u.dobj; d != NULL; d = d->next, dn++) {
            HSD_MObj* mo = d->mobj;
            HSD_PObj* p;
            HSD_TObj* t;
            int np = 0, tn = 0;

            for (p = d->pobj; p != NULL; p = p->next) {
                np++;
            }
            if (mo == NULL) {
                continue;
            }
            snprintf(b, sizeof(b), "joint %d dobj %d: %d pobj(s), joint flags %08X, rendermode %08X, diffuse %02X%02X%02X, alpha %.2f", me, dn, np,
                     (unsigned)j->flags, (unsigned)mo->rendermode, mo->mat ? mo->mat->diffuse.r : 0, mo->mat ? mo->mat->diffuse.g : 0,
                     mo->mat ? mo->mat->diffuse.b : 0, mo->mat ? mo->mat->alpha : 0.0f);
            out(u, b);
            if (mo->pe != NULL) {
                const HSD_PEDesc* pe = mo->pe;

                snprintf(b, sizeof(b), "    pe flags %02X type %d src %d dst %d logic %d z %d alpha %d/%d/%d refs %d %d", pe->flags, pe->type,
                         pe->src_factor, pe->dst_factor, pe->logic_op, pe->z_comp, pe->alpha_comp0, pe->alpha_op, pe->alpha_comp1, pe->ref0, pe->ref1);
                out(u, b);
            }
            for (t = mo->tobj; t != NULL; t = t->next, tn++) {
                snprintf(b, sizeof(b), "    tobj %d flags %08X blending %.2f format %d %dx%d", tn, (unsigned)t->flags, t->blending,
                         t->imagedesc ? (int)t->imagedesc->format : -1, t->imagedesc ? (int)t->imagedesc->width : 0,
                         t->imagedesc ? (int)t->imagedesc->height : 0);
                out(u, b);
            }
        }
    }
    if (j->flags & JOBJ_INSTANCE) {
        return;
    }
    for (c = j->child; c != NULL; c = c->next) {
        mat_walk(c, jn, out, u);
    }
}

void mv_model_dump_materials(MvModel* m, void (*out)(void* u, const char* line), void* u)
{
    int jn = 0;
    HSD_JObj* c;

    if (m == NULL || m->root == NULL) {
        return;
    }
    for (c = m->root->child; c != NULL; c = c->next) {
        mat_walk(c, &jn, out, u);
    }
}
