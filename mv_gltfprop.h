/*
 * Static props from glTF: a .gltf or .glb of the modder's own becomes a model archive the game reads as a prop (an HSD archive with
 * scene_data, one model set, no external symbols, no animations). See mv_gltfprop.c and README.md "Props from glTF".
 */
#ifndef MV_GLTFPROP_H
#define MV_GLTFPROP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Model units per glTF unit (glTF is in metres): a 1 m cube becomes 10 units, a base building is about 90 x 44 x 60 units and a
 * monster about 25 units tall. */
#define MV_PROP_SCALE_DEFAULT 10.0f

typedef struct MvPropOptions {
    float scale;      /* model units per metre; 0 = MV_PROP_SCALE_DEFAULT */
    int tex_format;   /* -1 automatic (CMPR when opaque, RGB5A3 with alpha), else 14 CMPR, 5 RGB5A3, 6 RGBA8 for every texture */
    int max_tex;      /* the largest texture side (a power of two, 8 to 1024); 0 = 1024 */
    int no_mipmaps;   /* 1 = no mip levels */
} MvPropOptions;

void mv_prop_options_default(MvPropOptions* o);

typedef struct MvPropReport {
    int nodes, joints, meshes, prims, dobjs, pobjs, verts, tris, materials, textures;
    int warnings, dropped;
    uint32_t dl_bytes, texture_bytes, file_size;
    float box[6];     /* the model's bounds in model units (min xyz, max xyz) */
    char lines[8192]; /* one line each: "texture ...", "warning: ...", "dropped: ...", "note: ..." */
} MvPropReport;

/* Converts `path` (.gltf with its files, or .glb). Returns the archive (malloc'd, *out_size bytes) or NULL and the reason in `err`. */
uint8_t* mv_gltf_prop(const char* path, const MvPropOptions* opt, size_t* out_size, MvPropReport* rep, char* err, int err_size);

/* One line: meshes, triangles, vertices, textures, display-list bytes, joints, the file's bytes and the bounds. */
void mv_prop_summary(const MvPropReport* r, char* buf, size_t n);

/* "CMPR", "RGB5A3", "RGBA8" for a format number, "?" otherwise; and back (-1 for "auto"/unknown). */
const char* mv_prop_tex_format_name(int fmt);
int mv_prop_tex_format_parse(const char* s);

#ifdef __cplusplus
}
#endif

#endif
