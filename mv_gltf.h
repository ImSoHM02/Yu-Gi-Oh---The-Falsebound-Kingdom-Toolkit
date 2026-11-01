/*
 * glTF 2.0 reading shared by the model importer (mv_import.c) and the prop converter (mv_gltfprop.c), and the triangle strips both
 * write into display lists. See mv_gltf.c.
 */
#ifndef MV_GLTF_H
#define MV_GLTF_H

#include <stddef.h>
#include <stdint.h>

#include "mv_json.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MvGltf {
    MjVal* j;
    char dir[600];
    uint8_t** buf;
    size_t* buf_n;
    int n_buf;
    uint8_t* glb_bin; /* the GLB's binary chunk (buffer 0) */
    size_t glb_bin_n;
    uint8_t* file;
    float* world; /* per node, column-major, the default pose */
    int* parent;
    int n_nodes;
} MvGltf;

/* The whole file (NUL-terminated copy), NULL when it cannot be read. */
uint8_t* mv_read_file(const char* path, size_t* n);

/* Opens a .gltf (with its buffers) or a .glb; refuses files that require an extension. 0 and a message on failure (call mv_gltf_free
 * either way). */
int mv_gltf_open(MvGltf* g, const char* path, char* err, int err_size);
void mv_gltf_free(MvGltf* g);
/* A buffer or image URI: a data: URI or a file beside the glTF. */
uint8_t* mv_gltf_load_uri(const MvGltf* g, const char* uri, size_t* n);
/* A node's local matrix (matrix, or translation/rotation/scale), column-major. */
void mv_gltf_node_local(const MjVal* nd, float* m);
/* Accessor `ai` as floats (normalised integers scaled to 0..1 / -1..1, others as their value); the element count and components. */
float* mv_gltf_read_acc(const MvGltf* g, int ai, int* count, int* ncomp, char* err, int err_size);
/* The encoded bytes of image `img` (PNG, JPEG ...): its URI or its buffer view. NULL and a message when it has none. */
uint8_t* mv_gltf_image_bytes(const MvGltf* g, int img, size_t* n, char* err, int err_size);

/* Greedy triangle strips over triangles given as vertex ids (winding kept: GX strips flip every second triangle). `out` holds the
 * strips separated by -1, then a -2 and the leftover single triangles (3 ids each). */
typedef struct MvStrips {
    int* out;
    int n, cap;
} MvStrips;
void mv_make_strips(const int* tri, int nt, MvStrips* s);

#ifdef __cplusplus
}
#endif

#endif
