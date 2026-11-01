/*
 * fkst_hsd: HSD model archives for the stage engine (fkst_hsd.h). Reads and writes the big-endian layout the game's archives use.
 */
#include "fkst_hsd.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define J_PTCL 0x20u
#define J_INSTANCE 0x1000u
#define J_SPLINE 0x4000u

static uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* ---- reading ----------------------------------------------------------------------------------------------------------------- */

int fkst_arc_open(FkstArc* a, const uint8_t* b, size_t n)
{
    uint32_t fsize, dsize, nrel, npub, next, i;
    const uint8_t* pub;
    const uint8_t* str;

    memset(a, 0, sizeof(*a));
    a->scene = a->refs = FKST_NONE;
    if (b == NULL || n < 0x20) {
        return 0;
    }
    fsize = be32(b);
    dsize = be32(b + 4);
    nrel = be32(b + 8);
    npub = be32(b + 12);
    next = be32(b + 16);
    if (fsize > n || fsize < 0x20 || dsize > fsize - 0x20 || nrel > fsize / 4 || npub > 4096 || next > 4096 ||
        0x20ull + dsize + 4ull * nrel + 8ull * (npub + next) > fsize) {
        return 0;
    }
    a->file = b;
    a->file_n = fsize;
    a->d = b + 0x20;
    a->dsize = dsize;
    a->reloc = (uint8_t*)calloc(dsize / 4 + 1, 1);
    if (a->reloc == NULL) {
        return 0;
    }
    for (i = 0; i < nrel; i++) {
        uint32_t r = be32(b + 0x20 + dsize + 4 * i);

        if (r + 4 <= dsize && (r & 3) == 0) {
            a->reloc[r / 4] = 1;
        }
    }
    pub = b + 0x20 + dsize + 4 * nrel;
    str = pub + 8 * (npub + next);
    for (i = 0; i < npub; i++) {
        uint32_t off = be32(pub + 8 * i), no = be32(pub + 8 * i + 4);
        const char* name = (const char*)str + no;

        if ((const uint8_t*)name >= b + fsize || off >= dsize) {
            continue;
        }
        if (strncmp(name, "scene_data", (size_t)(b + fsize - (const uint8_t*)name)) == 0) {
            a->scene = off;
        } else if (strncmp(name, "texture_refs", (size_t)(b + fsize - (const uint8_t*)name)) == 0) {
            a->refs = off;
        } else if (a->scene == FKST_NONE && i == 0) {
            a->scene = off;
        }
    }
    return 1;
}

void fkst_arc_close(FkstArc* a)
{
    free(a->reloc);
    memset(a, 0, sizeof(*a));
}

uint32_t fa_u32(const FkstArc* a, uint32_t off)
{
    return off != FKST_NONE && off + 4 <= a->dsize ? be32(a->d + off) : 0;
}

uint16_t fa_u16(const FkstArc* a, uint32_t off)
{
    return off != FKST_NONE && off + 2 <= a->dsize ? (uint16_t)(a->d[off] << 8 | a->d[off + 1]) : 0;
}

uint8_t fa_u8(const FkstArc* a, uint32_t off)
{
    return off != FKST_NONE && off < a->dsize ? a->d[off] : 0;
}

float fa_f32(const FkstArc* a, uint32_t off)
{
    uint32_t u = fa_u32(a, off);
    float f;

    memcpy(&f, &u, 4);
    return f;
}

uint32_t fa_ptr(const FkstArc* a, uint32_t off)
{
    if (off == FKST_NONE || off + 4 > a->dsize || (off & 3) || !a->reloc[off / 4]) {
        return FKST_NONE;
    }
    off = be32(a->d + off);
    return off < a->dsize ? off : FKST_NONE;
}

uint32_t fkst_tex_size(int w, int h, int fmt, int mipmap, int levels)
{
    int bw, bh, bb, l;
    uint32_t n = 0;

    switch (fmt) {
    case 0: case 8: bw = 8, bh = 8, bb = 32; break;        /* I4, C4 */
    case 1: case 2: case 9: bw = 8, bh = 4, bb = 32; break; /* I8, IA4, C8 */
    case 14: bw = 8, bh = 8, bb = 32; break;                /* CMPR */
    case 6: bw = 4, bh = 4, bb = 64; break;                 /* RGBA8 */
    default: bw = 4, bh = 4, bb = 32; break;                /* IA8, RGB565, RGB5A3, C14X2 */
    }
    if (!mipmap || levels < 1) {
        levels = 1;
    }
    for (l = 0; l < levels; l++) {
        n += (uint32_t)((w + bw - 1) / bw) * (uint32_t)((h + bh - 1) / bh) * (uint32_t)bb;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    return n;
}

typedef struct Walk {
    const FkstArc* a;
    FkstImg* img;
    int max, n;
    FkstMesh* mesh;
    int nmesh;
    int nodes, bad;
} Walk;

static void see_image(Walk* w, uint32_t desc, uint32_t tobj)
{
    const FkstArc* a = w->a;
    FkstImg* im;
    int i;
    uint32_t lb;

    for (i = 0; i < w->n; i++) {
        if (w->img[i].desc == desc) {
            return;
        }
    }
    if (w->n >= w->max) {
        w->n++;
        return;
    }
    im = &w->img[w->n++];
    memset(im, 0, sizeof(*im));
    im->desc = desc;
    im->pixels = fa_ptr(a, desc);
    im->w = fa_u16(a, desc + 4);
    im->h = fa_u16(a, desc + 6);
    im->fmt = (int)fa_u32(a, desc + 8);
    im->mipmap = fa_u32(a, desc + 0xC) != 0;
    lb = fa_u32(a, desc + 0x14);
    memcpy(&im->max_lod, &lb, 4);
    if (!(im->max_lod >= 0.0f && im->max_lod <= 10.0f)) {
        im->max_lod = 0.0f;
    }
    im->bytes = fkst_tex_size(im->w, im->h, im->fmt, im->mipmap, (int)(im->max_lod + 1.0f));
    im->lod = fa_ptr(a, tobj + 0x54);
}

static void walk_joint(Walk* w, uint32_t j, int depth)
{
    const FkstArc* a = w->a;

    while (j != FKST_NONE && !w->bad) {
        uint32_t flags, dobj;
        int guard = 0;

        if (depth > 64 || ++w->nodes > 65536 || j + 0x40 > a->dsize) {
            w->bad = 1;
            return;
        }
        flags = fa_u32(a, j + 4);
        if (!(flags & (J_PTCL | J_SPLINE))) {
            for (dobj = fa_ptr(a, j + 0x10); dobj != FKST_NONE && guard < 4096; dobj = fa_ptr(a, dobj + 4), guard++) {
                uint32_t mobj = fa_ptr(a, dobj + 8), t;
                int tg = 0;

                if (w->mesh != NULL) {
                    if (w->nmesh < w->max) {
                        w->mesh[w->nmesh].joint = j;
                        w->mesh[w->nmesh].jflags = flags;
                        w->mesh[w->nmesh].dobj = dobj;
                        w->mesh[w->nmesh].mobj = mobj;
                    }
                    w->nmesh++;
                }
                if (mobj == FKST_NONE || w->img == NULL) {
                    continue;
                }
                for (t = fa_ptr(a, mobj + 8); t != FKST_NONE && tg < 64; t = fa_ptr(a, t + 4), tg++) {
                    uint32_t img = fa_ptr(a, t + 0x4C);

                    if (img != FKST_NONE) {
                        see_image(w, img, t);
                    }
                }
            }
        }
        if (!(flags & J_INSTANCE)) {
            walk_joint(w, fa_ptr(a, j + 8), depth + 1);
        }
        j = fa_ptr(a, j + 0xC);
    }
}

static int walk(const FkstArc* a, Walk* w)
{
    uint32_t list, i;

    if (a->scene == FKST_NONE) {
        return 0;
    }
    list = fa_ptr(a, a->scene);
    for (i = 0; list != FKST_NONE && i < 64 && !w->bad; i++) {
        uint32_t ms = fa_ptr(a, list + 4 * i);

        if (ms == FKST_NONE) {
            break;
        }
        walk_joint(w, fa_ptr(a, ms), 0);
    }
    return !w->bad;
}

int fkst_arc_images(const FkstArc* a, FkstImg* out, int max)
{
    Walk w;

    memset(&w, 0, sizeof(w));
    w.a = a;
    w.img = out;
    w.max = max;
    if (!walk(a, &w)) {
        return -1;
    }
    return w.n < max ? w.n : max;
}

int fkst_arc_meshes(const FkstArc* a, FkstMesh* out, int max)
{
    Walk w;

    memset(&w, 0, sizeof(w));
    w.a = a;
    w.mesh = out;
    w.max = max;
    if (!walk(a, &w)) {
        return -1;
    }
    return w.nmesh < max ? w.nmesh : max;
}

static int comp_count(const FkstAttr* d)
{
    if (d->attr == 9) {
        return d->cnt == 1 ? 3 : 2;
    }
    if (d->attr == 10) {
        return 3;
    }
    if (d->attr >= 13) {
        return d->cnt == 1 ? 2 : 1;
    }
    return 4;
}

static int ct_size(uint32_t ct)
{
    return ct == 0 || ct == 1 ? 1 : ct == 2 || ct == 3 ? 2 : 4;
}

static int direct_size(const FkstAttr* d)
{
    static const int clr[6] = { 2, 3, 4, 2, 3, 4 };

    if (d->attr <= 8) {
        return 1;
    }
    if (d->attr == 11 || d->attr == 12) {
        return d->ct < 6 ? clr[d->ct] : 4;
    }
    return ct_size(d->ct) * comp_count(d);
}

int fkst_attr_read(const FkstArc* a, const FkstAttr* at, int index, float out[3])
{
    int n = comp_count(at), sz = ct_size(at->ct), k;
    uint32_t o;

    if (at->ptr == FKST_NONE || index < 0) {
        return 0;
    }
    o = at->ptr + (uint32_t)index * at->stride;
    if (n > 3) {
        return 0;
    }
    for (k = 0; k < n; k++) {
        uint32_t p = o + (uint32_t)(k * sz);
        float v;

        switch (at->ct) {
        case 0: v = (float)fa_u8(a, p); break;
        case 1: v = (float)(int8_t)fa_u8(a, p); break;
        case 2: v = (float)fa_u16(a, p); break;
        case 3: v = (float)(int16_t)fa_u16(a, p); break;
        default: v = fa_f32(a, p); break;
        }
        if (at->ct != 4 && at->frac) {
            v /= (float)(1u << at->frac);
        }
        out[k] = v;
    }
    return n;
}

int fkst_arc_polys(const FkstArc* a, uint32_t dobj, FkstPolyCb cb, void* u)
{
    uint32_t po;
    int guard = 0;

    for (po = fa_ptr(a, dobj + 0xC); po != FKST_NONE && guard < 4096; po = fa_ptr(a, po + 4), guard++) {
        FkstAttr at[24];
        int na = 0;
        uint32_t vd = fa_ptr(a, po + 8), o, end;
        uint16_t flags = fa_u16(a, po + 0xC);
        static int (*vx)[24] = NULL;
        static int vcap = 0;

        if (flags & 0x2000) { /* shape set */
            continue;
        }
        while (vd != FKST_NONE && na < 24) {
            FkstAttr* d = &at[na];

            d->attr = fa_u32(a, vd);
            if (d->attr == 0xFF) {
                break;
            }
            d->type = fa_u32(a, vd + 4);
            d->cnt = fa_u32(a, vd + 8);
            d->ct = fa_u32(a, vd + 0xC);
            d->frac = fa_u8(a, vd + 0x10);
            d->stride = fa_u16(a, vd + 0x12);
            d->ptr = fa_ptr(a, vd + 0x14);
            na++;
            vd += 0x18;
        }
        o = fa_ptr(a, po + 0x10);
        if (o == FKST_NONE) {
            continue;
        }
        end = o + 32u * fa_u16(a, po + 0xE);
        if (end > a->dsize) {
            return 0;
        }
        while (o + 3 <= end) {
            uint8_t op = a->d[o];
            int prim = op & 0xF8, cnt = (a->d[o + 1] << 8) | a->d[o + 2], v, k;

            if (op == 0) {
                break;
            }
            o += 3;
            if (cnt > vcap) {
                vcap = cnt + 64;
                vx = (int (*)[24])realloc(vx, sizeof(*vx) * (size_t)vcap);
                if (vx == NULL) {
                    return 0;
                }
            }
            for (v = 0; v < cnt; v++) {
                for (k = 0; k < 24; k++) {
                    vx[v][k] = -1;
                }
                for (k = 0; k < na; k++) {
                    const FkstAttr* d = &at[k];

                    if (o >= end) {
                        return 0;
                    }
                    if (d->type == 2) {
                        if (d->attr < 24) {
                            vx[v][d->attr] = a->d[o];
                        }
                        o += 1;
                    } else if (d->type == 3) {
                        if (d->attr < 24) {
                            vx[v][d->attr] = (a->d[o] << 8) | a->d[o + 1];
                        }
                        o += 2;
                    } else if (d->type == 1) {
                        o += (uint32_t)direct_size(d);
                    }
                }
            }
            if (prim == 0x80) {
                for (v = 0; v + 3 < cnt; v += 4) {
                    cb(u, 4, (const int (*)[24])&vx[v], at, na);
                }
            } else if (prim == 0x90) {
                for (v = 0; v + 2 < cnt; v += 3) {
                    cb(u, 3, (const int (*)[24])&vx[v], at, na);
                }
            } else if (prim == 0x98 || prim == 0xA0) {
                for (v = 0; v + 2 < cnt; v++) {
                    int t[3][24];

                    if (prim == 0x98) {
                        memcpy(t[0], vx[(v & 1) ? v + 1 : v], sizeof(t[0]));
                        memcpy(t[1], vx[(v & 1) ? v : v + 1], sizeof(t[1]));
                        memcpy(t[2], vx[v + 2], sizeof(t[2]));
                    } else {
                        memcpy(t[0], vx[0], sizeof(t[0]));
                        memcpy(t[1], vx[v + 1], sizeof(t[1]));
                        memcpy(t[2], vx[v + 2], sizeof(t[2]));
                    }
                    cb(u, 3, (const int (*)[24])t, at, na);
                }
            }
        }
    }
    return 1;
}

/* fobj.c's key streams */
static int key_float(const uint8_t* b, size_t n, size_t* p, int frac, float* out)
{
    int kind = frac & 0xE0;
    float den = (float)(1u << (frac & 0x1F));

    if (kind == 0x00) {
        uint32_t u;

        if (*p + 4 > n) {
            return 0;
        }
        u = (uint32_t)b[*p] | (uint32_t)b[*p + 1] << 8 | (uint32_t)b[*p + 2] << 16 | (uint32_t)b[*p + 3] << 24;
        memcpy(out, &u, 4);
        *p += 4;
    } else if (kind == 0x20 || kind == 0x40) {
        if (*p + 2 > n) {
            return 0;
        }
        *out = (kind == 0x20 ? (float)(int16_t)(b[*p] | b[*p + 1] << 8) : (float)(uint16_t)(b[*p] | b[*p + 1] << 8)) / den;
        *p += 2;
    } else if (kind == 0x60 || kind == 0x80) {
        if (*p + 1 > n) {
            return 0;
        }
        *out = (kind == 0x60 ? (float)(int8_t)b[*p] : (float)b[*p]) / den;
        *p += 1;
    } else {
        return 0;
    }
    return 1;
}

static void parse_keys(const uint8_t* b, size_t n, int fv, int fs, FkstTrack* t)
{
    size_t p = 0;

    t->n = 0;
    while (p < n && t->n < FKST_ANIM_KEYS) {
        int d = b[p++], op = d & 0xF, cnt = ((d >> 4) & 7) + 1, shift = 3, i;

        while (d & 0x80) {
            if (p >= n) {
                return;
            }
            d = b[p++];
            cnt += (d & 0x7F) << shift;
            shift += 7;
        }
        for (i = 0; i < cnt && p < n && t->n < FKST_ANIM_KEYS; i++) {
            FkstKey* k = &t->key[t->n];

            memset(k, 0, sizeof(*k));
            k->op = op;
            if (op == 1 || op == 2 || op == 3 || op == 6) {
                if (!key_float(b, n, &p, fv, &k->val)) {
                    return;
                }
            } else if (op == 4) {
                if (!key_float(b, n, &p, fv, &k->val) || !key_float(b, n, &p, fs, &k->slope)) {
                    return;
                }
            } else if (op == 5) {
                if (!key_float(b, n, &p, fs, &k->slope)) {
                    return;
                }
            } else {
                return;
            }
            if (op != 5) {
                int sh = 0;

                for (;;) {
                    int dd;

                    if (p >= n) {
                        return;
                    }
                    dd = b[p++];
                    k->wait |= (dd & 0x7F) << sh;
                    sh += 7;
                    if (!(dd & 0x80)) {
                        break;
                    }
                }
            }
            t->n++;
        }
    }
}

static void read_aobj(const FkstArc* a, uint32_t ao, FkstTexAnim* ta)
{
    uint32_t fo;
    int guard = 0;

    ta->flags = fa_u32(a, ao);
    ta->end = fa_f32(a, ao + 4);
    ta->n = 0;
    for (fo = fa_ptr(a, ao + 8); fo != FKST_NONE && guard < 64 && ta->n < FKST_ANIM_TRACKS; fo = fa_ptr(a, fo), guard++) {
        FkstTrack* t = &ta->track[ta->n++];
        uint32_t len = fa_u32(a, fo + 4), ad = fa_ptr(a, fo + 0x10);

        t->start = fa_f32(a, fo + 8);
        t->type = fa_u8(a, fo + 0xC);
        t->n = 0;
        if (ad != FKST_NONE && ad + len <= a->dsize) {
            parse_keys(a->d + ad, len, fa_u8(a, fo + 0xD), fa_u8(a, fo + 0xE), t);
        }
    }
}

typedef struct AnimWalk {
    const FkstArc* a;
    FkstTexAnim* out;
    int max, n, mesh, nodes;
} AnimWalk;

static void anim_joint(AnimWalk* w, uint32_t j, int depth)
{
    const FkstArc* a = w->a;

    while (j != FKST_NONE && depth < 64 && ++w->nodes < 65536) {
        uint32_t ma;
        int g = 0;

        for (ma = fa_ptr(a, j + 8); ma != FKST_NONE && g < 4096; ma = fa_ptr(a, ma), g++) {
            uint32_t ta;
            int g2 = 0;

            for (ta = fa_ptr(a, ma + 8); ta != FKST_NONE && g2 < 64; ta = fa_ptr(a, ta), g2++) {
                uint32_t ao = fa_ptr(a, ta + 8);

                if (ao == FKST_NONE || w->n >= w->max) {
                    continue;
                }
                memset(&w->out[w->n], 0, sizeof(w->out[w->n]));
                w->out[w->n].mesh = w->mesh;
                w->out[w->n].texmap = (int)fa_u32(a, ta + 4);
                read_aobj(a, ao, &w->out[w->n]);
                w->n++;
            }
            w->mesh++;
        }
        anim_joint(w, fa_ptr(a, j), depth + 1);
        j = fa_ptr(a, j + 4);
    }
}

int fkst_arc_texanims(const FkstArc* a, FkstTexAnim* out, int max)
{
    AnimWalk w;
    uint32_t list, i;

    memset(&w, 0, sizeof(w));
    w.a = a;
    w.out = out;
    w.max = max;
    if (a->scene == FKST_NONE) {
        return 0;
    }
    list = fa_ptr(a, a->scene);
    for (i = 0; list != FKST_NONE && i < 64; i++) {
        uint32_t ms = fa_ptr(a, list + 4 * i), lst, k;

        if (ms == FKST_NONE) {
            break;
        }
        lst = fa_ptr(a, ms + 8);
        for (k = 0; lst != FKST_NONE && k < 64; k++) {
            uint32_t mj = fa_ptr(a, lst + 4 * k);

            if (mj == FKST_NONE) {
                break;
            }
            anim_joint(&w, mj, 0);
        }
        break; /* the scenery slot plays the first model set's animations */
    }
    return w.n;
}

/* ---- texture references ------------------------------------------------------------------------------------------------------ */

int fkst_texref_fill(uint8_t* arc, size_t n, FkstPieceRead read, void* u, char* why, size_t why_size)
{
    FkstArc a;
    uint32_t cnt, i;
    int filled = 0;
    struct {
        char src[32];
        uint8_t* b;
        size_t n;
        FkstArc a;
        FkstImg img[64];
        int nimg;
    } cache[4];
    int nc = 0;

    if (why_size) {
        why[0] = 0;
    }
    if (!fkst_arc_open(&a, arc, n)) {
        return -1;
    }
    if (a.refs == FKST_NONE) {
        fkst_arc_close(&a);
        return 0;
    }
    memset(cache, 0, sizeof(cache));
    cnt = fa_u32(&a, a.refs);
    if (cnt < 1 || cnt > 64) {
        fkst_arc_close(&a);
        return -1;
    }
    for (i = 0; i < cnt; i++) {
        uint32_t e = a.refs + 4 + 16 * i;
        uint32_t slot = fa_ptr(&a, e), sp = fa_ptr(&a, e + 4), index = fa_u32(&a, e + 8), px;
        char src[32];
        int k, c = -1, sw, sh, sf;
        uint32_t bytes;

        if (slot == FKST_NONE || sp == FKST_NONE) {
            continue;
        }
        for (k = 0; k < 31 && sp + (uint32_t)k < a.dsize && a.d[sp + k]; k++) {
            src[k] = (char)a.d[sp + k];
        }
        src[k] = 0;
        for (k = 0; k < nc; k++) {
            if (strcmp(cache[k].src, src) == 0) {
                c = k;
            }
        }
        if (c < 0) {
            if (nc == 4) {
                free(cache[0].b);
                fkst_arc_close(&cache[0].a);
                memmove(&cache[0], &cache[1], sizeof(cache[0]) * 3);
                nc = 3;
            }
            c = nc++;
            memset(&cache[c], 0, sizeof(cache[c]));
            snprintf(cache[c].src, sizeof(cache[c].src), "%s", src);
            cache[c].b = read != NULL ? read(u, src, &cache[c].n) : NULL;
            if (cache[c].b != NULL && fkst_arc_open(&cache[c].a, cache[c].b, cache[c].n)) {
                cache[c].nimg = fkst_arc_images(&cache[c].a, cache[c].img, 64);
            } else {
                cache[c].nimg = -1;
            }
        }
        if (cache[c].nimg <= (int)index) {
            snprintf(why, why_size, "texture reference %u: %s has no image %u", i, src, index);
            continue;
        }
        px = fa_ptr(&a, slot);
        sw = fa_u16(&a, slot + 4);
        sh = fa_u16(&a, slot + 6);
        sf = (int)fa_u32(&a, slot + 8);
        bytes = cache[c].img[index].bytes;
        if (px == FKST_NONE || sw != cache[c].img[index].w || sh != cache[c].img[index].h || sf != cache[c].img[index].fmt ||
            px + bytes > a.dsize || cache[c].img[index].pixels + bytes > cache[c].a.dsize) {
            snprintf(why, why_size, "texture reference %u: the slot does not match image %u of %s", i, index, src);
            continue;
        }
        memcpy(arc + 0x20 + px, cache[c].a.d + cache[c].img[index].pixels, bytes);
        filled++;
    }
    for (i = 0; i < (uint32_t)nc; i++) {
        free(cache[i].b);
        fkst_arc_close(&cache[i].a);
    }
    fkst_arc_close(&a);
    return filled;
}

/* ---- writing ----------------------------------------------------------------------------------------------------------------- */

void hw_init(FkstHsdW* w)
{
    memset(w, 0, sizeof(*w));
}

void hw_free(FkstHsdW* w)
{
    free(w->d);
    free(w->rel);
    memset(w, 0, sizeof(*w));
}

static void hw_reserve(FkstHsdW* w, size_t need)
{
    if (need <= w->cap) {
        return;
    }
    while (w->cap < need) {
        w->cap = w->cap ? w->cap * 2 : 65536;
    }
    w->d = (uint8_t*)realloc(w->d, w->cap);
    if (w->d == NULL) {
        abort();
    }
}

uint32_t hw_alloc(FkstHsdW* w, size_t n, size_t align)
{
    size_t o = (w->n + align - 1) & ~(align - 1);

    hw_reserve(w, o + n);
    memset(w->d + w->n, 0, o + n - w->n);
    w->n = o + n;
    return (uint32_t)o;
}

uint32_t hw_blob(FkstHsdW* w, const void* p, size_t n, size_t align)
{
    uint32_t o = hw_alloc(w, n, align);

    if (n) {
        memcpy(w->d + o, p, n);
    }
    return o;
}

void hw_u32(FkstHsdW* w, uint32_t at, uint32_t v)
{
    w->d[at] = (uint8_t)(v >> 24);
    w->d[at + 1] = (uint8_t)(v >> 16);
    w->d[at + 2] = (uint8_t)(v >> 8);
    w->d[at + 3] = (uint8_t)v;
}

void hw_u16(FkstHsdW* w, uint32_t at, uint16_t v)
{
    w->d[at] = (uint8_t)(v >> 8);
    w->d[at + 1] = (uint8_t)v;
}

void hw_u8(FkstHsdW* w, uint32_t at, uint8_t v)
{
    w->d[at] = v;
}

void hw_f32(FkstHsdW* w, uint32_t at, float f)
{
    uint32_t u;

    memcpy(&u, &f, 4);
    hw_u32(w, at, u);
}

void hw_ptr(FkstHsdW* w, uint32_t at, uint32_t target)
{
    if (target == FKST_NONE) {
        hw_u32(w, at, 0);
        return;
    }
    hw_u32(w, at, target);
    if (w->nrel == w->crel) {
        w->crel = w->crel ? w->crel * 2 : 1024;
        w->rel = (uint32_t*)realloc(w->rel, sizeof(uint32_t) * (size_t)w->crel);
        if (w->rel == NULL) {
            abort();
        }
    }
    w->rel[w->nrel++] = at;
}

uint32_t hw_f32s(FkstHsdW* w, const float* v, size_t n)
{
    uint32_t o = hw_alloc(w, n * 4, 32);
    size_t i;

    for (i = 0; i < n; i++) {
        hw_f32(w, o + (uint32_t)(4 * i), v[i]);
    }
    return o;
}

uint32_t hw_image(FkstHsdW* w, int wd, int ht, int fmt, int mipmap, float max_lod, const uint8_t* px, const char* ref_src, int ref_index)
{
    uint32_t bytes = fkst_tex_size(wd, ht, fmt, mipmap, (int)(max_lod + 1.0f));
    uint32_t p = hw_alloc(w, bytes, 32);
    uint32_t d;

    if (px != NULL) {
        memcpy(w->d + p, px, bytes);
    }
    d = hw_alloc(w, 0x18, 4);
    hw_ptr(w, d, p);
    hw_u16(w, d + 4, (uint16_t)wd);
    hw_u16(w, d + 6, (uint16_t)ht);
    hw_u32(w, d + 8, (uint32_t)fmt);
    hw_u32(w, d + 0xC, (uint32_t)(mipmap != 0));
    hw_f32(w, d + 0x10, 0.0f);
    hw_f32(w, d + 0x14, max_lod);
    if (px == NULL && ref_src != NULL && w->nref < 64) {
        w->ref[w->nref].img = d;
        snprintf(w->ref[w->nref].src, sizeof(w->ref[w->nref].src), "%s", ref_src);
        w->ref[w->nref].index = ref_index;
        w->nref++;
    }
    return d;
}

void fkst_tobj_default(FkstTobjDesc* t)
{
    memset(t, 0, sizeof(*t));
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    t->rep_s = t->rep_t = 1;
    t->blending = 1.0f;
    t->mag = 1;
    t->src = 4;
}

uint32_t hw_tobj(FkstHsdW* w, const FkstTobjDesc* t, uint32_t image, uint32_t next)
{
    uint32_t lod = t->lod != NULL ? hw_blob(w, t->lod, 16, 4) : FKST_NONE;
    uint32_t o = hw_alloc(w, 0x5C, 4);
    int k;

    hw_ptr(w, o + 4, next);
    hw_u32(w, o + 8, (uint32_t)t->texmap);
    hw_u32(w, o + 0xC, (uint32_t)t->src);
    for (k = 0; k < 3; k++) {
        hw_f32(w, o + 0x10 + 4 * k, t->rot[k]);
        hw_f32(w, o + 0x1C + 4 * k, t->scale[k]);
        hw_f32(w, o + 0x28 + 4 * k, t->trans[k]);
    }
    hw_u32(w, o + 0x34, t->wrap_s);
    hw_u32(w, o + 0x38, t->wrap_t);
    hw_u8(w, o + 0x3C, (uint8_t)t->rep_s);
    hw_u8(w, o + 0x3D, (uint8_t)t->rep_t);
    hw_u32(w, o + 0x40, t->flags);
    hw_f32(w, o + 0x44, t->blending);
    hw_u32(w, o + 0x48, t->mag);
    hw_ptr(w, o + 0x4C, image);
    hw_ptr(w, o + 0x54, lod);
    return o;
}

uint32_t hw_mobj(FkstHsdW* w, uint32_t rendermode, uint32_t tobj, uint32_t amb, uint32_t dif, uint32_t spec, float alpha, float shininess,
                 const uint8_t* pe)
{
    uint32_t mat = hw_alloc(w, 0x14, 4), pd = pe != NULL ? hw_blob(w, pe, 12, 4) : FKST_NONE, o;

    hw_u32(w, mat, amb);
    hw_u32(w, mat + 4, dif);
    hw_u32(w, mat + 8, spec);
    hw_f32(w, mat + 0xC, alpha);
    hw_f32(w, mat + 0x10, shininess);
    o = hw_alloc(w, 0x18, 4);
    hw_u32(w, o + 4, rendermode);
    hw_ptr(w, o + 8, tobj);
    hw_ptr(w, o + 0xC, mat);
    hw_ptr(w, o + 0x14, pd);
    return o;
}

static void dl_put(uint8_t** dl, size_t* n, size_t* cap, const void* p, size_t k)
{
    if (*n + k > *cap) {
        while (*n + k > *cap) {
            *cap = *cap ? *cap * 2 : 4096;
        }
        *dl = (uint8_t*)realloc(*dl, *cap);
        if (*dl == NULL) {
            abort();
        }
    }
    memcpy(*dl + *n, p, k);
    *n += k;
}

uint32_t hw_pobj(FkstHsdW* w, const FkstVAttr* attrs, int n_attrs, const uint16_t* quads, int n_quads, const uint16_t* tris, int n_tris,
                 uint32_t next)
{
    uint8_t* dl = NULL;
    size_t n = 0, cap = 0;
    int pass, i, k;
    uint32_t disp, vd, o;

    for (pass = 0; pass < 2; pass++) {
        const uint16_t* v = pass == 0 ? quads : tris;
        int per = pass == 0 ? 4 : 3, total = (pass == 0 ? n_quads : n_tris) * per, step = 0xFFFF - 0xFFFF % 12, at;

        for (at = 0; at < total; at += step) {
            int cnt = total - at < step ? total - at : step;
            uint8_t hd[3] = { (uint8_t)(pass == 0 ? 0x80 : 0x90), (uint8_t)(cnt >> 8), (uint8_t)cnt };

            dl_put(&dl, &n, &cap, hd, 3);
            for (i = 0; i < cnt; i++) {
                for (k = 0; k < n_attrs; k++) {
                    uint16_t x = v[(size_t)(at + i) * (size_t)n_attrs + (size_t)k];
                    uint8_t b2[2] = { (uint8_t)(x >> 8), (uint8_t)x };

                    dl_put(&dl, &n, &cap, b2, 2);
                }
            }
        }
    }
    while (n % 32) {
        uint8_t z = 0;

        dl_put(&dl, &n, &cap, &z, 1);
    }
    disp = hw_blob(w, dl, n, 32);
    free(dl);
    vd = hw_alloc(w, 0x18 * (size_t)(n_attrs + 1), 4);
    for (k = 0; k < n_attrs; k++) {
        uint32_t e = vd + 0x18 * (uint32_t)k;

        hw_u32(w, e, attrs[k].attr);
        hw_u32(w, e + 4, 3); /* GX_INDEX16 */
        hw_u32(w, e + 8, attrs[k].cnt);
        hw_u32(w, e + 0xC, 4); /* GX_F32 */
        hw_u16(w, e + 0x12, (uint16_t)attrs[k].stride);
        hw_ptr(w, e + 0x14, attrs[k].array);
    }
    hw_u32(w, vd + 0x18 * (uint32_t)n_attrs, 0xFF);
    o = hw_alloc(w, 0x18, 4);
    hw_ptr(w, o + 4, next);
    hw_ptr(w, o + 8, vd);
    hw_u16(w, o + 0xE, (uint16_t)(n / 32));
    hw_ptr(w, o + 0x10, disp);
    return o;
}

uint32_t hw_dobj(FkstHsdW* w, uint32_t mobj, uint32_t pobj, uint32_t next)
{
    uint32_t o = hw_alloc(w, 0x10, 4);

    hw_ptr(w, o + 4, next);
    hw_ptr(w, o + 8, mobj);
    hw_ptr(w, o + 0xC, pobj);
    return o;
}

uint32_t hw_scene(FkstHsdW* w, uint32_t dobj, uint32_t jflags, const float scale[3], uint32_t matanim)
{
    uint32_t j = hw_alloc(w, 0x40, 4), ms, models, sd;

    hw_u32(w, j + 4, jflags);
    hw_ptr(w, j + 0x10, dobj);
    hw_f32(w, j + 0x20, scale ? scale[0] : 1.0f);
    hw_f32(w, j + 0x24, scale ? scale[1] : 1.0f);
    hw_f32(w, j + 0x28, scale ? scale[2] : 1.0f);
    ms = hw_alloc(w, 0x10, 4);
    hw_ptr(w, ms, j);
    hw_ptr(w, ms + 8, matanim);
    models = hw_alloc(w, 8, 4);
    hw_ptr(w, models, ms);
    sd = hw_alloc(w, 0x10, 4);
    hw_ptr(w, sd, models);
    return sd;
}

static void put_varint(uint8_t* b, size_t* n, uint32_t v)
{
    do {
        uint8_t c = (uint8_t)(v & 0x7F);

        v >>= 7;
        b[(*n)++] = (uint8_t)(c | (v ? 0x80 : 0));
    } while (v);
}

static void put_lef32(uint8_t* b, size_t* n, float f)
{
    uint32_t u;

    memcpy(&u, &f, 4);
    b[(*n)++] = (uint8_t)u;
    b[(*n)++] = (uint8_t)(u >> 8);
    b[(*n)++] = (uint8_t)(u >> 16);
    b[(*n)++] = (uint8_t)(u >> 24);
}

/* A track as a float key stream: per key [op][f32 little-endian (value, and slope for SPL; the slope alone for SLP)][wait varint] */
static uint32_t write_track(FkstHsdW* w, const FkstTrack* t, uint32_t next)
{
    uint8_t buf[FKST_ANIM_KEYS * 16];
    size_t n = 0;
    int i;
    uint32_t ad, o;

    for (i = 0; i < t->n; i++) {
        const FkstKey* k = &t->key[i];

        buf[n++] = (uint8_t)k->op;
        if (k->op == 5) {
            put_lef32(buf, &n, k->slope);
            continue;
        }
        put_lef32(buf, &n, k->val);
        if (k->op == 4) {
            put_lef32(buf, &n, k->slope);
        }
        put_varint(buf, &n, (uint32_t)k->wait);
    }
    ad = hw_blob(w, buf, n, 4);
    o = hw_alloc(w, 0x14, 4);
    hw_ptr(w, o, next);
    hw_u32(w, o + 4, (uint32_t)n);
    hw_f32(w, o + 8, t->start);
    hw_u8(w, o + 0xC, (uint8_t)t->type);
    hw_ptr(w, o + 0x10, ad);
    return o;
}

uint32_t hw_matanim(FkstHsdW* w, const FkstTexAnim* ta, int n, int n_mesh)
{
    uint32_t ma_next = FKST_NONE, maj, lst;
    int m, i, k;

    for (m = n_mesh - 1; m >= 0; m--) {
        uint32_t tnext = FKST_NONE, ma;

        for (i = n - 1; i >= 0; i--) {
            uint32_t fo = FKST_NONE, ao, t;

            if (ta[i].mesh != m) {
                continue;
            }
            for (k = ta[i].n - 1; k >= 0; k--) {
                fo = write_track(w, &ta[i].track[k], fo);
            }
            ao = hw_alloc(w, 0x10, 4);
            hw_u32(w, ao, ta[i].flags);
            hw_f32(w, ao + 4, ta[i].end);
            hw_ptr(w, ao + 8, fo);
            t = hw_alloc(w, 0x18, 4);
            hw_ptr(w, t, tnext);
            hw_u32(w, t + 4, (uint32_t)ta[i].texmap);
            hw_ptr(w, t + 8, ao);
            tnext = t;
        }
        ma = hw_alloc(w, 0x10, 4);
        hw_ptr(w, ma, ma_next);
        hw_ptr(w, ma + 8, tnext);
        ma_next = ma;
    }
    maj = hw_alloc(w, 0xC, 4);
    hw_ptr(w, maj + 8, ma_next);
    lst = hw_alloc(w, 8, 4);
    hw_ptr(w, lst, maj);
    return lst;
}

static int cmp_u32(const void* a, const void* b)
{
    uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;

    return x < y ? -1 : x > y;
}

void hw_finish(FkstHsdW* w, uint32_t scene_data, uint8_t** out, size_t* out_n)
{
    uint32_t tab = FKST_NONE, dsize, npub;
    int i, j, nr = 0;
    uint8_t* f;
    size_t fn, p, strs;
    static const char* names[2] = { "scene_data", "texture_refs" };

    if (w->nref > 0) {
        uint32_t so[64];

        for (i = 0; i < w->nref; i++) {
            so[i] = FKST_NONE;
            for (j = 0; j < i; j++) {
                if (strcmp(w->ref[j].src, w->ref[i].src) == 0) {
                    so[i] = so[j];
                }
            }
            if (so[i] == FKST_NONE) {
                so[i] = hw_blob(w, w->ref[i].src, strlen(w->ref[i].src) + 1, 4);
            }
        }
        tab = hw_alloc(w, 4 + 16 * (size_t)w->nref, 4);
        hw_u32(w, tab, (uint32_t)w->nref);
        for (i = 0; i < w->nref; i++) {
            hw_ptr(w, tab + 4 + 16 * (uint32_t)i, w->ref[i].img);
            hw_ptr(w, tab + 8 + 16 * (uint32_t)i, so[i]);
            hw_u32(w, tab + 12 + 16 * (uint32_t)i, (uint32_t)w->ref[i].index);
        }
    }
    hw_alloc(w, 0, 4);
    dsize = (uint32_t)w->n;
    qsort(w->rel, (size_t)w->nrel, sizeof(uint32_t), cmp_u32);
    for (i = 0; i < w->nrel; i++) {
        if (nr == 0 || w->rel[nr - 1] != w->rel[i]) {
            w->rel[nr++] = w->rel[i];
        }
    }
    npub = tab != FKST_NONE ? 2 : 1;
    strs = strlen(names[0]) + 1 + (npub == 2 ? strlen(names[1]) + 1 : 0);
    fn = 0x20 + dsize + 4 * (size_t)nr + 8 * npub + strs;
    fn = (fn + 31) & ~(size_t)31;
    f = (uint8_t*)calloc(1, fn);
    memcpy(f + 0x20, w->d, dsize);
    p = 0x20 + dsize;
    for (i = 0; i < nr; i++, p += 4) {
        f[p] = (uint8_t)(w->rel[i] >> 24), f[p + 1] = (uint8_t)(w->rel[i] >> 16), f[p + 2] = (uint8_t)(w->rel[i] >> 8), f[p + 3] = (uint8_t)w->rel[i];
    }
    {
        uint32_t offs[2] = { scene_data, tab }, no[2] = { 0, (uint32_t)strlen(names[0]) + 1 };
        uint32_t k;

        for (k = 0; k < npub; k++, p += 8) {
            f[p] = (uint8_t)(offs[k] >> 24), f[p + 1] = (uint8_t)(offs[k] >> 16), f[p + 2] = (uint8_t)(offs[k] >> 8), f[p + 3] = (uint8_t)offs[k];
            f[p + 4] = (uint8_t)(no[k] >> 24), f[p + 5] = (uint8_t)(no[k] >> 16), f[p + 6] = (uint8_t)(no[k] >> 8), f[p + 7] = (uint8_t)no[k];
        }
        for (k = 0; k < npub; k++) {
            memcpy(f + p, names[k], strlen(names[k]) + 1);
            p += strlen(names[k]) + 1;
        }
    }
    {
        uint32_t hd[5] = { (uint32_t)fn, dsize, (uint32_t)nr, npub, 0 };
        int k;

        for (k = 0; k < 5; k++) {
            f[4 * k] = (uint8_t)(hd[k] >> 24), f[4 * k + 1] = (uint8_t)(hd[k] >> 16), f[4 * k + 2] = (uint8_t)(hd[k] >> 8), f[4 * k + 3] = (uint8_t)hd[k];
        }
    }
    *out = f;
    *out_n = fn;
}
