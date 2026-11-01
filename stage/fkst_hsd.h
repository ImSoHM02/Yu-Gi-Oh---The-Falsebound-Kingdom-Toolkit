/*
 * fkst_hsd: a small reader and writer of HSD model archives for the stage engine (plain C). The reader takes the archives the game
 * stores its scenery in (big-endian, a relocation table, public symbols) and reads joints, meshes, materials, textures, display lists
 * and material animations; the writer builds the vanilla-style pieces (fkst_vg.c), with texture references ("texture_refs": a texture
 * slot whose pixels the game takes from an image of the disc when it reads the archive).
 */
#ifndef FKST_HSD_H
#define FKST_HSD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FKST_NONE 0xFFFFFFFFu

/* ---- reading ----------------------------------------------------------------------------------------------------------------- */

typedef struct FkstArc {
    const uint8_t* file;
    size_t file_n;
    const uint8_t* d;  /* the data section */
    uint32_t dsize;
    uint8_t* reloc;    /* one flag per data word: the word is a pointer */
    uint32_t scene;    /* scene_data (or the first public symbol), FKST_NONE */
    uint32_t refs;     /* texture_refs, FKST_NONE */
} FkstArc;

int fkst_arc_open(FkstArc* a, const uint8_t* file, size_t n);
void fkst_arc_close(FkstArc* a);
uint32_t fa_u32(const FkstArc* a, uint32_t off);
uint16_t fa_u16(const FkstArc* a, uint32_t off);
uint8_t fa_u8(const FkstArc* a, uint32_t off);
float fa_f32(const FkstArc* a, uint32_t off);
uint32_t fa_ptr(const FkstArc* a, uint32_t off); /* FKST_NONE unless the word is relocated */

/* GXGetTexBufferSize */
uint32_t fkst_tex_size(int w, int h, int fmt, int mipmap, int levels);

/* An image of the archive in draw-tree order (the numbering of texture references: model sets in order; in a joint its meshes in list
 * order, each mesh's textures in list order; then the children depth first, then the next joint; every image once). */
typedef struct FkstImg {
    uint32_t desc, pixels, bytes;
    int w, h, fmt, mipmap;
    float max_lod;
    uint32_t lod;      /* the first texture's LOD description (16 bytes), FKST_NONE */
} FkstImg;
/* Lists up to `max` images; returns the count (-1 for a damaged archive). */
int fkst_arc_images(const FkstArc* a, FkstImg* out, int max);

/* The meshes in draw order: joint, its flags, the mesh (DObj), its material (MObj, FKST_NONE) */
typedef struct FkstMesh {
    uint32_t joint, jflags, dobj, mobj;
} FkstMesh;
int fkst_arc_meshes(const FkstArc* a, FkstMesh* out, int max);

/* One vertex attribute of a PObj (an HSD vertex description) */
typedef struct FkstAttr {
    uint32_t attr, type, cnt, ct, frac, stride, ptr;
} FkstAttr;
/* Decodes the PObjs of a mesh into polygons (quads, triangles, strips cut into triangles): `cb` gets each polygon's corners (3 or 4),
 * each a vertex of attribute indices (idx[attr], -1 absent) and the descriptions. Returns 0 on a damaged list. */
typedef void (*FkstPolyCb)(void* u, int n, const int (*idx)[24], const FkstAttr* attrs, int n_attrs);
int fkst_arc_polys(const FkstArc* a, uint32_t dobj, FkstPolyCb cb, void* u);
/* Reads attribute `at`'s element `index` as floats (up to 3). Returns the component count. */
int fkst_attr_read(const FkstArc* a, const FkstAttr* at, int index, float out[3]);

/* Material animations: one entry per texture animation of a mesh (meshes counted in the joint tree's draw order). */
#define FKST_ANIM_KEYS 24
#define FKST_ANIM_TRACKS 8
typedef struct FkstKey {
    int op;            /* 1 CON, 2 LIN, 3 SPL0, 4 SPL, 5 SLP, 6 KEY */
    float val, slope;
    int wait;
} FkstKey;
typedef struct FkstTrack {
    int type;          /* HSD_A_T_*: 2 TRAU, 3 TRAV, 4 SCAU, 5 SCAV, 6-8 ROTX-Z, 9 BLEND ... */
    float start;
    int n;
    FkstKey key[FKST_ANIM_KEYS];
} FkstTrack;
typedef struct FkstTexAnim {
    int mesh;          /* the mesh's number in draw order */
    int texmap;        /* the TObj's texture map (GX_TEXMAP0..) */
    float end;
    uint32_t flags;
    int n;
    FkstTrack track[FKST_ANIM_TRACKS];
} FkstTexAnim;
/* Returns the count (up to max). */
int fkst_arc_texanims(const FkstArc* a, FkstTexAnim* out, int max);

/* ---- texture references (the archive format the game reads) ----------------------------------------------------------------- */

/* The bytes of a scenery piece of the disc ("local:<stage>:<piece>" or "battle:<arena>:<piece>"), malloc'd, or NULL. */
typedef uint8_t* (*FkstPieceRead)(void* u, const char* source, size_t* n);
/* Fills every texture slot of `arc` that names an image of the disc (texture_refs) from that image, as the game does when it reads
 * the archive. Returns the slots filled, -1 when the table is damaged; `why` names a reference that could not be filled. */
int fkst_texref_fill(uint8_t* arc, size_t n, FkstPieceRead read, void* u, char* why, size_t why_size);

/* ---- writing ----------------------------------------------------------------------------------------------------------------- */

typedef struct FkstHsdRef {
    uint32_t img;
    char src[24];
    int index;
} FkstHsdRef;

typedef struct FkstHsdW {
    uint8_t* d;
    size_t n, cap;
    uint32_t* rel;
    int nrel, crel;
    FkstHsdRef ref[64];
    int nref;
} FkstHsdW;

void hw_init(FkstHsdW* w);
void hw_free(FkstHsdW* w);
uint32_t hw_alloc(FkstHsdW* w, size_t n, size_t align); /* zeroed */
uint32_t hw_blob(FkstHsdW* w, const void* p, size_t n, size_t align);
void hw_u32(FkstHsdW* w, uint32_t at, uint32_t v);
void hw_u16(FkstHsdW* w, uint32_t at, uint16_t v);
void hw_u8(FkstHsdW* w, uint32_t at, uint8_t v);
void hw_f32(FkstHsdW* w, uint32_t at, float v);
void hw_ptr(FkstHsdW* w, uint32_t at, uint32_t target); /* FKST_NONE: a null pointer */
uint32_t hw_f32s(FkstHsdW* w, const float* v, size_t n);

/* An image: own pixels (`px`, exactly the size), or a slot of zeros filled from `ref_src` image `ref_index` by the game (and the
 * preview). Returns the HSD_ImageDesc. */
uint32_t hw_image(FkstHsdW* w, int wd, int ht, int fmt, int mipmap, float max_lod, const uint8_t* px, const char* ref_src, int ref_index);

typedef struct FkstTobjDesc {
    int texmap, src;   /* GX_TEXMAP, GX_TEXCOORD (4 + n) */
    float rot[3], scale[3], trans[3];
    uint32_t wrap_s, wrap_t;
    int rep_s, rep_t;
    uint32_t flags;
    float blending;
    uint32_t mag;
    const uint8_t* lod; /* 16 bytes or NULL */
} FkstTobjDesc;
void fkst_tobj_default(FkstTobjDesc* t);
uint32_t hw_tobj(FkstHsdW* w, const FkstTobjDesc* t, uint32_t image, uint32_t next);

/* A material: render mode, the first TObj, ambient, diffuse, specular colours (RGBA), alpha, shininess, an optional 12-byte PE
 * description */
uint32_t hw_mobj(FkstHsdW* w, uint32_t rendermode, uint32_t tobj, uint32_t amb, uint32_t dif, uint32_t spec, float alpha, float shininess,
                 const uint8_t* pe);

/* A PObj: attributes (attr, comp count kind, stride, array offset; all GX_INDEX16 f32) and its primitives as a display list. */
typedef struct FkstVAttr {
    uint32_t attr, cnt, stride, array;
} FkstVAttr;
/* `quads` are n_quads x 4 corners, `tris` n_tris x 3, each corner `n_attrs` u16 indices in attribute order. */
uint32_t hw_pobj(FkstHsdW* w, const FkstVAttr* attrs, int n_attrs, const uint16_t* quads, int n_quads, const uint16_t* tris, int n_tris,
                 uint32_t next);
uint32_t hw_dobj(FkstHsdW* w, uint32_t mobj, uint32_t pobj, uint32_t next);
/* The scene: one joint with the meshes (dobj list), its flags and scale, an optional material animation list; returns scene_data. */
uint32_t hw_scene(FkstHsdW* w, uint32_t dobj, uint32_t jflags, const float scale[3], uint32_t matanim);
/* The material animation list of a one-joint model: one MatAnim per mesh (n_mesh), each with the texture animations whose mesh is it. */
uint32_t hw_matanim(FkstHsdW* w, const FkstTexAnim* ta, int n, int n_mesh);
/* Finishes the archive (public symbols scene_data and, when references were made, texture_refs). */
void hw_finish(FkstHsdW* w, uint32_t scene_data, uint8_t** out, size_t* out_n);

#ifdef __cplusplus
}
#endif

#endif
