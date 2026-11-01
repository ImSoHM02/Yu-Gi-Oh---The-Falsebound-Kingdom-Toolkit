/*
 * glTF 2.0 reading shared by the model importer (mv_import.c) and the prop converter (mv_gltfprop.c): the file (glTF with its buffers,
 * or GLB), node matrices of the default pose, accessors as floats, images as bytes; and greedy triangle strips for display lists.
 */
#include "mv_gltf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

/* paths are UTF-8 (the toolkit's dialogs and settings) */
static FILE* open_rb(const char* path)
{
#ifdef _WIN32
    wchar_t w[1200];

    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1200) > 0) {
        return _wfopen(w, L"rb");
    }
#endif
    return fopen(path, "rb");
}

static void ident(float* m)
{
    int i;

    for (i = 0; i < 16; i++) {
        m[i] = (i % 5) == 0 ? 1.0f : 0.0f;
    }
}

static void mul44(const float* a, const float* b, float* r) /* column-major r = a * b */
{
    float t[16];
    int i, j, k;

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

uint8_t* mv_read_file(const char* path, size_t* n)
{
    FILE* f = open_rb(path);
    long len;
    uint8_t* d;

    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = (uint8_t*)malloc((size_t)len + 1);
    if (len < 0 || fread(d, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        free(d);
        return NULL;
    }
    fclose(f);
    d[len] = 0;
    *n = (size_t)len;
    return d;
}

static uint32_t le32(const uint8_t* p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---- glTF ------------------------------------------------------------------------------------------------------------- */


static int b64v(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

static uint8_t* b64dec(const char* s, size_t* n)
{
    size_t len = strlen(s), i, k = 0;
    uint8_t* o = (uint8_t*)malloc(len * 3 / 4 + 4);
    uint32_t acc = 0;
    int bits = 0;

    for (i = 0; i < len; i++) {
        int v = b64v((unsigned char)s[i]);

        if (v < 0) {
            continue;
        }
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            o[k++] = (uint8_t)(acc >> bits);
        }
    }
    *n = k;
    return o;
}

uint8_t* mv_gltf_load_uri(const MvGltf* g, const char* uri, size_t* n)
{
    char path[1200];

    if (strncmp(uri, "data:", 5) == 0) {
        const char* c = strstr(uri, ";base64,");

        return c != NULL ? b64dec(c + 8, n) : NULL;
    }
    snprintf(path, sizeof(path), "%s%s", g->dir, uri);
    {
        /* undo %20-style escapes */
        char* p = path;
        char* q = path;

        while (*p) {
            if (p[0] == '%' && p[1] && p[2]) {
                char hx[3] = { p[1], p[2], 0 };

                *q++ = (char)strtol(hx, NULL, 16);
                p += 3;
            } else {
                *q++ = *p++;
            }
        }
        *q = 0;
    }
    return mv_read_file(path, n);
}

void mv_gltf_free(MvGltf* g)
{
    int i;

    for (i = 0; i < g->n_buf; i++) {
        if (g->buf[i] != g->glb_bin) {
            free(g->buf[i]);
        }
    }
    free(g->buf);
    free(g->buf_n);
    free(g->file);
    free(g->world);
    free(g->parent);
    mj_free(g->j);
}

void mv_gltf_node_local(const MjVal* nd, float* m)
{
    const MjVal* mat = mj_get(nd, "matrix");
    int i;

    if (mj_len(mat) == 16) {
        for (i = 0; i < 16; i++) {
            m[i] = (float)mj_num(mj_at(mat, i), 0);
        }
        return;
    }
    {
        float t[3] = { 0, 0, 0 }, q[4] = { 0, 0, 0, 1 }, s[3] = { 1, 1, 1 };
        const MjVal* tv = mj_get(nd, "translation");
        const MjVal* rv = mj_get(nd, "rotation");
        const MjVal* sv = mj_get(nd, "scale");
        float x, y, z, w;

        for (i = 0; i < 3 && i < mj_len(tv); i++) t[i] = (float)mj_num(mj_at(tv, i), 0);
        for (i = 0; i < 4 && i < mj_len(rv); i++) q[i] = (float)mj_num(mj_at(rv, i), 0);
        for (i = 0; i < 3 && i < mj_len(sv); i++) s[i] = (float)mj_num(mj_at(sv, i), 1);
        x = q[0]; y = q[1]; z = q[2]; w = q[3];
        m[0] = (1 - 2 * (y * y + z * z)) * s[0];
        m[1] = (2 * (x * y + z * w)) * s[0];
        m[2] = (2 * (x * z - y * w)) * s[0];
        m[3] = 0;
        m[4] = (2 * (x * y - z * w)) * s[1];
        m[5] = (1 - 2 * (x * x + z * z)) * s[1];
        m[6] = (2 * (y * z + x * w)) * s[1];
        m[7] = 0;
        m[8] = (2 * (x * z + y * w)) * s[2];
        m[9] = (2 * (y * z - x * w)) * s[2];
        m[10] = (1 - 2 * (x * x + y * y)) * s[2];
        m[11] = 0;
        m[12] = t[0];
        m[13] = t[1];
        m[14] = t[2];
        m[15] = 1;
    }
}

int mv_gltf_open(MvGltf* g, const char* path, char* err, int err_size)
{
    size_t n = 0, json_n;
    const char* json;
    const char* slash;
    const MjVal* bufs;
    const MjVal* nodes;
    int i;

    memset(g, 0, sizeof(*g));
    g->file = mv_read_file(path, &n);
    if (g->file == NULL) {
        snprintf(err, (size_t)err_size, "cannot read %s", path);
        return 0;
    }
    slash = strrchr(path, '/');
    {
        const char* bs = strrchr(path, '\\');

        if (bs != NULL && (slash == NULL || bs > slash)) {
            slash = bs;
        }
    }
    if (slash != NULL) {
        snprintf(g->dir, sizeof(g->dir), "%.*s", (int)(slash - path + 1), path);
    }
    json = (const char*)g->file;
    json_n = n;
    if (n >= 20 && memcmp(g->file, "glTF", 4) == 0) { /* GLB: header, JSON chunk, BIN chunk */
        size_t pos = 12;

        json = NULL;
        while (pos + 8 <= n) {
            uint32_t clen = le32(g->file + pos), ctype = le32(g->file + pos + 4);

            if (pos + 8 + clen > n) {
                break;
            }
            if (ctype == 0x4E4F534A) {
                json = (const char*)g->file + pos + 8;
                json_n = clen;
            } else if (ctype == 0x004E4942) {
                g->glb_bin = g->file + pos + 8;
                g->glb_bin_n = clen;
            }
            pos += 8 + ((clen + 3) & ~3u);
        }
        if (json == NULL) {
            snprintf(err, (size_t)err_size, "GLB without a JSON chunk");
            return 0;
        }
    }
    g->j = mj_parse(json, json_n, err, err_size);
    if (g->j == NULL) {
        return 0;
    }
    bufs = mj_get(g->j, "buffers");
    g->n_buf = mj_len(bufs);
    g->buf = (uint8_t**)calloc((size_t)g->n_buf + 1, sizeof(uint8_t*));
    g->buf_n = (size_t*)calloc((size_t)g->n_buf + 1, sizeof(size_t));
    for (i = 0; i < g->n_buf; i++) {
        const char* uri = mj_str(mj_get(mj_at(bufs, i), "uri"), NULL);

        if (uri == NULL) {
            g->buf[i] = g->glb_bin;
            g->buf_n[i] = g->glb_bin_n;
        } else {
            g->buf[i] = mv_gltf_load_uri(g, uri, &g->buf_n[i]);
        }
        if (g->buf[i] == NULL) {
            snprintf(err, (size_t)err_size, "buffer %d (%s) cannot be read", i, uri != NULL ? uri : "GLB chunk");
            return 0;
        }
    }
    /* node world matrices of the default scene's pose */
    nodes = mj_get(g->j, "nodes");
    g->n_nodes = mj_len(nodes);
    g->world = (float*)malloc(((size_t)g->n_nodes + 1) * 16 * sizeof(float));
    g->parent = (int*)malloc(((size_t)g->n_nodes + 1) * sizeof(int));
    for (i = 0; i < g->n_nodes; i++) {
        g->parent[i] = -1;
    }
    for (i = 0; i < g->n_nodes; i++) {
        const MjVal* ch = mj_get(mj_at(nodes, i), "children");
        int c;

        for (c = 0; c < mj_len(ch); c++) {
            int k = mj_int(mj_at(ch, c), -1);

            if (k >= 0 && k < g->n_nodes) {
                g->parent[k] = i;
            }
        }
    }
    for (i = 0; i < g->n_nodes; i++) {
        float m[16], l[16];
        int k = i, depth = 0;

        ident(m);
        while (k >= 0 && depth++ < 1000) {
            mv_gltf_node_local(mj_at(nodes, k), l);
            mul44(l, m, m);
            k = g->parent[k];
        }
        memcpy(g->world + (size_t)i * 16, m, sizeof(m));
    }
    {
        const MjVal* req = mj_get(g->j, "extensionsRequired");

        if (mj_len(req) > 0) {
            snprintf(err, (size_t)err_size, "the file requires glTF extension %s (not supported; export without compression/extensions)",
                     mj_str(mj_at(req, 0), "?"));
            return 0;
        }
    }
    return 1;
}

static int comp_bytes(int ct)
{
    return ct == 5120 || ct == 5121 ? 1 : (ct == 5122 || ct == 5123 ? 2 : 4);
}

static int type_n(const char* t)
{
    if (strcmp(t, "SCALAR") == 0) return 1;
    if (strcmp(t, "VEC2") == 0) return 2;
    if (strcmp(t, "VEC3") == 0) return 3;
    if (strcmp(t, "VEC4") == 0) return 4;
    if (strcmp(t, "MAT4") == 0) return 16;
    return 0;
}

/* Reads accessor `ai` as floats (normalised integers scaled to 0..1 / -1..1, others as their value). Returns the element
 * count, *ncomp the components; NULL on error. */
float* mv_gltf_read_acc(const MvGltf* g, int ai, int* count, int* ncomp, char* err, int err_size)
{
    const MjVal* acc = mj_at(mj_get(g->j, "accessors"), ai);
    const MjVal* bv;
    int ct, n, nc, norm, stride, i, k;
    size_t off;
    const uint8_t* base;
    float* out;
    int bvi;

    if (acc == NULL) {
        snprintf(err, (size_t)err_size, "accessor %d missing", ai);
        return NULL;
    }
    if (mj_get(acc, "sparse") != NULL) {
        snprintf(err, (size_t)err_size, "sparse accessors are not supported (accessor %d)", ai);
        return NULL;
    }
    ct = mj_int(mj_get(acc, "componentType"), 0);
    n = mj_int(mj_get(acc, "count"), 0);
    nc = type_n(mj_str(mj_get(acc, "type"), ""));
    norm = mj_int(mj_get(acc, "normalized"), 0);
    bvi = mj_int(mj_get(acc, "bufferView"), -1);
    if (nc == 0 || n < 0) {
        snprintf(err, (size_t)err_size, "accessor %d has an unknown type", ai);
        return NULL;
    }
    out = (float*)calloc((size_t)n * (size_t)nc + 1, sizeof(float));
    *count = n;
    *ncomp = nc;
    if (bvi < 0) {
        return out; /* all zeros */
    }
    bv = mj_at(mj_get(g->j, "bufferViews"), bvi);
    {
        int b = mj_int(mj_get(bv, "buffer"), 0);

        if (b < 0 || b >= g->n_buf) {
            snprintf(err, (size_t)err_size, "buffer view %d names a missing buffer", bvi);
            free(out);
            return NULL;
        }
        off = (size_t)mj_num(mj_get(bv, "byteOffset"), 0) + (size_t)mj_num(mj_get(acc, "byteOffset"), 0);
        stride = mj_int(mj_get(bv, "byteStride"), 0);
        if (stride == 0) {
            stride = comp_bytes(ct) * nc;
        }
        if (n > 0 && off + (size_t)(n - 1) * (size_t)stride + (size_t)(comp_bytes(ct) * nc) > g->buf_n[b]) {
            snprintf(err, (size_t)err_size, "accessor %d reads past its buffer", ai);
            free(out);
            return NULL;
        }
        base = g->buf[b] + off;
    }
    for (i = 0; i < n; i++) {
        const uint8_t* e = base + (size_t)i * (size_t)stride;

        for (k = 0; k < nc; k++) {
            const uint8_t* c = e + k * comp_bytes(ct);
            float v;

            switch (ct) {
            case 5120: v = (float)(int8_t)c[0]; if (norm) v = v / 127.0f < -1 ? -1 : v / 127.0f; break;
            case 5121: v = (float)c[0]; if (norm) v /= 255.0f; break;
            case 5122: v = (float)(int16_t)(c[0] | c[1] << 8); if (norm) v = v / 32767.0f < -1 ? -1 : v / 32767.0f; break;
            case 5123: v = (float)(uint16_t)(c[0] | c[1] << 8); if (norm) v /= 65535.0f; break;
            case 5125: v = (float)le32(c); break;
            default: memcpy(&v, c, 4); break;
            }
            out[(size_t)i * (size_t)nc + (size_t)k] = v;
        }
    }
    return out;
}

/* ---- triangle strips ---------------------------------------------------------------------------------------------------- */

typedef struct EdgeEnt {
    uint32_t u, v;
    int tri;
} EdgeEnt;


static void st_push(MvStrips* s, int v)
{
    if (s->n == s->cap) {
        s->cap = s->cap * 2 + 256;
        s->out = (int*)realloc(s->out, (size_t)s->cap * sizeof(int));
    }
    s->out[s->n++] = v;
}

/* the unused triangle that has the directed edge u -> v, or -1; its third vertex in *w */
static int edge_find(const EdgeEnt* tab, int cap, const uint8_t* used, const int* tri, uint32_t u, uint32_t v, int* w)
{
    uint32_t h = ((u * 2654435761u) ^ (v * 40503u)) & (uint32_t)(cap - 1);

    while (tab[h].tri >= 0) {
        if (tab[h].u == u && tab[h].v == v && !used[tab[h].tri]) {
            const int* t = tri + (size_t)tab[h].tri * 3;
            int k;

            for (k = 0; k < 3; k++) {
                if ((uint32_t)t[k] == u) {
                    *w = t[(k + 2) % 3];
                    return tab[h].tri;
                }
            }
        }
        h = (h + 1) & (uint32_t)(cap - 1);
    }
    return -1;
}

/* Greedy strips over triangles given as vertex ids (winding kept: GX strips flip every second triangle). */
void mv_make_strips(const int* tri, int nt, MvStrips* s)
{
    int cap = 16, i, k;
    EdgeEnt* tab;
    uint8_t* used = (uint8_t*)calloc((size_t)nt + 1, 1);
    int* singles = (int*)malloc(((size_t)nt * 3 + 3) * sizeof(int));
    int n_single = 0;

    while (cap < nt * 6) {
        cap <<= 1;
    }
    tab = (EdgeEnt*)malloc((size_t)cap * sizeof(EdgeEnt));
    for (i = 0; i < cap; i++) {
        tab[i].tri = -1;
    }
    for (i = 0; i < nt; i++) {
        for (k = 0; k < 3; k++) {
            uint32_t u = (uint32_t)tri[i * 3 + k], v = (uint32_t)tri[i * 3 + (k + 1) % 3];
            uint32_t h = ((u * 2654435761u) ^ (v * 40503u)) & (uint32_t)(cap - 1);

            while (tab[h].tri >= 0) {
                h = (h + 1) & (uint32_t)(cap - 1);
            }
            tab[h].u = u;
            tab[h].v = v;
            tab[h].tri = i;
        }
    }
    for (i = 0; i < nt; i++) {
        int best_rot = 0, best_len = -1, r;

        if (used[i]) {
            continue;
        }
        /* try the three starting rotations, keep the longest (a dry run marks nothing) */
        for (r = 0; r < 3; r++) {
            int a0 = tri[i * 3 + r], b0 = tri[i * 3 + (r + 1) % 3], c0 = tri[i * 3 + (r + 2) % 3];
            int p = b0, q = c0, len = 0, par = 1, guard = 0;
            int* mark = NULL;
            int n_mark = 0, cap_mark = 0;

            (void)a0;
            used[i] = 1;
            while (guard++ < nt) {
                int w, t = par ? edge_find(tab, cap, used, tri, (uint32_t)q, (uint32_t)p, &w) : edge_find(tab, cap, used, tri, (uint32_t)p, (uint32_t)q, &w);

                if (t < 0) {
                    break;
                }
                used[t] = 1;
                if (n_mark == cap_mark) {
                    cap_mark = cap_mark * 2 + 16;
                    mark = (int*)realloc(mark, (size_t)cap_mark * sizeof(int));
                }
                mark[n_mark++] = t;
                p = q;
                q = w;
                par ^= 1;
                len++;
            }
            for (k = 0; k < n_mark; k++) {
                used[mark[k]] = 0;
            }
            used[i] = 0;
            free(mark);
            if (len > best_len) {
                best_len = len;
                best_rot = r;
            }
        }
        if (best_len == 0) {
            used[i] = 1;
            singles[n_single * 3] = tri[i * 3];
            singles[n_single * 3 + 1] = tri[i * 3 + 1];
            singles[n_single * 3 + 2] = tri[i * 3 + 2];
            n_single++;
            continue;
        }
        {
            int a0 = tri[i * 3 + best_rot], b0 = tri[i * 3 + (best_rot + 1) % 3], c0 = tri[i * 3 + (best_rot + 2) % 3];
            int p = b0, q = c0, par = 1, guard = 0;

            used[i] = 1;
            st_push(s, a0);
            st_push(s, b0);
            st_push(s, c0);
            while (guard++ < nt) {
                int w, t = par ? edge_find(tab, cap, used, tri, (uint32_t)q, (uint32_t)p, &w) : edge_find(tab, cap, used, tri, (uint32_t)p, (uint32_t)q, &w);

                if (t < 0) {
                    break;
                }
                used[t] = 1;
                st_push(s, w);
                p = q;
                q = w;
                par ^= 1;
            }
            st_push(s, -1);
        }
    }
    st_push(s, -2);
    for (i = 0; i < n_single * 3; i++) {
        st_push(s, singles[i]);
    }
    free(singles);
    free(tab);
    free(used);
}
uint8_t* mv_gltf_image_bytes(const MvGltf* g, int img, size_t* n, char* err, int err_size)
{
    const MjVal* im = mj_at(mj_get(g->j, "images"), img);
    const char* uri = mj_str(mj_get(im, "uri"), NULL);
    uint8_t* d;

    *n = 0;
    if (im == NULL) {
        snprintf(err, (size_t)err_size, "image %d is missing", img);
        return NULL;
    }
    if (uri != NULL) {
        d = mv_gltf_load_uri(g, uri, n);
        if (d == NULL) {
            snprintf(err, (size_t)err_size, "image %s cannot be read", uri);
        }
        return d;
    }
    {
        int bvi = mj_int(mj_get(im, "bufferView"), -1);
        const MjVal* bv = mj_at(mj_get(g->j, "bufferViews"), bvi);
        int b = mj_int(mj_get(bv, "buffer"), -1);
        size_t off = (size_t)mj_num(mj_get(bv, "byteOffset"), 0), len = (size_t)mj_num(mj_get(bv, "byteLength"), 0);

        if (bv == NULL || b < 0 || b >= g->n_buf || off + len > g->buf_n[b]) {
            snprintf(err, (size_t)err_size, "image %d has no data", img);
            return NULL;
        }
        d = (uint8_t*)malloc(len + 1);
        if (d == NULL) {
            snprintf(err, (size_t)err_size, "out of memory");
            return NULL;
        }
        memcpy(d, g->buf[b] + off, len);
        *n = len;
        return d;
    }
}
