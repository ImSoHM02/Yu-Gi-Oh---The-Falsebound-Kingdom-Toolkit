/*
 * fk_script: a small reader for plain GameCube disc images (.iso / .gcm) of GYFEA4 and the game's text bank. Plain C, read only.
 * The same walk as fk_isotool's (isotool/fk_isotool.c); the text bank is decoded as port/toolkit/mv_disc.c and
 * build/cw/worker_tools/text/monster_names.py do (docs/game-engine.md 2.6).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fks.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
#define fseek64 fseeko
#define ftell64 ftello
#endif

#define DOL_SHA1 "1fad2150196a99221f9f52bf748eb25b17076825"

static uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint16_t be16(const uint8_t* p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

/* ---- SHA-1 (for the main.dol check) ------------------------------------------------------------------------------------- */

static uint32_t rol(uint32_t v, int s)
{
    return (v << s) | (v >> (32 - s));
}

static void sha1_hex(const uint8_t* data, size_t len, char hex[41])
{
    uint32_t h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    uint8_t tail[128];
    size_t full = len / 64, rem = len % 64, i, tl;
    uint64_t bits = (uint64_t)len * 8;
    int blk;

    memset(tail, 0, sizeof(tail));
    memcpy(tail, data + full * 64, rem);
    tail[rem] = 0x80;
    tl = rem < 56 ? 64 : 128;
    for (i = 0; i < 8; i++) {
        tail[tl - 1 - i] = (uint8_t)(bits >> (8 * i));
    }
    for (blk = 0; blk < (int)full + (int)(tl / 64); blk++) {
        const uint8_t* p = blk < (int)full ? data + (size_t)blk * 64 : tail + (size_t)(blk - (int)full) * 64;
        uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        int k;

        for (k = 0; k < 16; k++) {
            w[k] = be32(p + k * 4);
        }
        for (k = 16; k < 80; k++) {
            w[k] = rol(w[k - 3] ^ w[k - 8] ^ w[k - 14] ^ w[k - 16], 1);
        }
        for (k = 0; k < 80; k++) {
            uint32_t f, kk, t;

            if (k < 20) {
                f = (b & c) | (~b & d);
                kk = 0x5A827999u;
            } else if (k < 40) {
                f = b ^ c ^ d;
                kk = 0x6ED9EBA1u;
            } else if (k < 60) {
                f = (b & c) | (b & d) | (c & d);
                kk = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                kk = 0xCA62C1D6u;
            }
            t = rol(a, 5) + f + e + kk + w[k];
            e = d;
            d = c;
            c = rol(b, 30);
            b = a;
            a = t;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }
    for (i = 0; i < 5; i++) {
        snprintf(hex + i * 8, 9, "%08x", h[i]);
    }
}

/* ---- the disc ----------------------------------------------------------------------------------------------------------- */

typedef struct DFile {
    char path[256];
    uint32_t off, size;
} DFile;

struct FksDisc {
    FILE* f;
    uint8_t boot[0x440];
    uint8_t* fst;
    uint32_t fst_size, dol_off;
    DFile* files;
    int n_files, cap;
    uint8_t* dol;
    size_t dol_size;
};

static int disc_read(FksDisc* d, uint64_t off, void* dst, size_t n)
{
    return fseek64(d->f, (int64_t)off, SEEK_SET) == 0 && fread(dst, 1, n, d->f) == n;
}

static void fst_walk(FksDisc* d, int i, int end, const char* prefix)
{
    uint32_t n = be32(d->fst + 8);
    const char* strs = (const char*)d->fst + n * 12;

    while (i < end) {
        const uint8_t* e = d->fst + (size_t)i * 12;
        const char* name = strs + (be32(e) & 0xFFFFFF);
        char path[256];

        snprintf(path, sizeof(path), "%s%s", prefix, name);
        if (e[0] != 0) {
            char sub[260];

            snprintf(sub, sizeof(sub), "%s/", path);
            fst_walk(d, i + 1, (int)be32(e + 8), sub);
            i = (int)be32(e + 8);
        } else {
            if (d->n_files == d->cap) {
                d->cap = d->cap * 2 + 64;
                d->files = (DFile*)realloc(d->files, (size_t)d->cap * sizeof(DFile));
            }
            snprintf(d->files[d->n_files].path, sizeof(d->files[0].path), "%s", path);
            d->files[d->n_files].off = be32(e + 4);
            d->files[d->n_files].size = be32(e + 8);
            d->n_files++;
            i++;
        }
    }
}

static int dol_size_of(const uint8_t* hdr)
{
    uint32_t end = 0;
    int i;

    for (i = 0; i < 18; i++) {
        uint32_t o = be32(hdr + i * 4), s = be32(hdr + 0x90 + i * 4);

        if (o + s > end) {
            end = o + s;
        }
    }
    return (int)end;
}

FksDisc* fks_disc_open(const char* path, int verify, char* err, size_t err_size)
{
    FksDisc* d = (FksDisc*)calloc(1, sizeof(*d));
    uint8_t hdr[0x100];
    int sz;

    d->f = fopen(path, "rb");
    if (d->f == NULL) {
        snprintf(err, err_size, "cannot open %s", path);
        goto fail;
    }
    if (!disc_read(d, 0, d->boot, sizeof(d->boot))) {
        snprintf(err, err_size, "%s: too short", path);
        goto fail;
    }
    if (memcmp(d->boot, "GYFEA4", 6) != 0 || be32(d->boot + 0x1C) != 0xC2339F3Du) {
        snprintf(err, err_size, "%s: not Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4); only plain .iso/.gcm images are read", path);
        goto fail;
    }
    d->dol_off = be32(d->boot + 0x420);
    d->fst_size = be32(d->boot + 0x428);
    d->fst = (uint8_t*)malloc(d->fst_size + 1);
    if (d->fst_size < 12 || !disc_read(d, be32(d->boot + 0x424), d->fst, d->fst_size)) {
        snprintf(err, err_size, "%s: no file system table", path);
        goto fail;
    }
    fst_walk(d, 1, (int)be32(d->fst + 8), "");
    if (!disc_read(d, d->dol_off, hdr, sizeof(hdr))) {
        snprintf(err, err_size, "%s: cannot read main.dol", path);
        goto fail;
    }
    sz = dol_size_of(hdr);
    if (sz <= 0 || sz > 0x800000) {
        snprintf(err, err_size, "%s: bad main.dol header", path);
        goto fail;
    }
    d->dol = (uint8_t*)malloc((size_t)sz + 1);
    d->dol_size = (size_t)sz;
    if (!disc_read(d, d->dol_off, d->dol, d->dol_size)) {
        snprintf(err, err_size, "%s: cannot read main.dol", path);
        goto fail;
    }
    if (verify) {
        char hex[41];

        sha1_hex(d->dol, d->dol_size, hex);
        if (strcmp(hex, DOL_SHA1) != 0) {
            snprintf(err, err_size, "%s: main.dol SHA-1 %s is not the retail one", path, hex);
            goto fail;
        }
    }
    return d;
fail:
    fks_disc_close(d);
    return NULL;
}

void fks_disc_close(FksDisc* d)
{
    if (d == NULL) {
        return;
    }
    if (d->f != NULL) {
        fclose(d->f);
    }
    free(d->fst);
    free(d->files);
    free(d->dol);
    free(d);
}

static int path_ieq(const char* a, const char* b)
{
    for (; *a && *b; a++, b++) {
        char x = *a == '\\' ? '/' : (char)tolower((unsigned char)*a), y = *b == '\\' ? '/' : (char)tolower((unsigned char)*b);

        if (x != y) {
            return 0;
        }
    }
    return *a == *b;
}

uint8_t* fks_disc_read_file(FksDisc* d, const char* path, size_t* size)
{
    int i;

    for (i = 0; i < d->n_files; i++) {
        if (path_ieq(d->files[i].path, path)) {
            uint8_t* buf = (uint8_t*)malloc(d->files[i].size + 1);

            if (!disc_read(d, d->files[i].off, buf, d->files[i].size)) {
                free(buf);
                return NULL;
            }
            *size = d->files[i].size;
            return buf;
        }
    }
    return NULL;
}

long long fks_disc_file_offset(FksDisc* d, const char* path)
{
    int i;

    for (i = 0; i < d->n_files; i++) {
        if (path_ieq(d->files[i].path, path)) {
            return (long long)d->files[i].off;
        }
    }
    return -1;
}

static int cmp_names(const void* a, const void* b)
{
    const char* x = (const char*)a;
    const char* y = (const char*)b;

    for (; *x && *y; x++, y++) {
        int cx = tolower((unsigned char)*x), cy = tolower((unsigned char)*y);

        if (cx != cy) {
            return cx - cy;
        }
    }
    return tolower((unsigned char)*x) - tolower((unsigned char)*y);
}

int fks_disc_scripts(FksDisc* d, char names[][16], int max)
{
    int i, n = 0;

    for (i = 0; i < d->n_files && n < max; i++) {
        const char* p = d->files[i].path;
        size_t l = strlen(p);

        if (strchr(p, '/') == NULL && l == 7 && path_ieq(p + 3, ".lsc") && strchr("yYsSjJ", p[0]) != NULL && d->files[i].size == FKS_LSC_SIZE) {
            snprintf(names[n++], 16, "%.15s", p);
        }
    }
    qsort(names, (size_t)n, 16, cmp_names);
    return n;
}

const uint8_t* fks_disc_dol(FksDisc* d, size_t* size)
{
    *size = d->dol_size;
    return d->dol;
}

/* ---- the text bank and names -------------------------------------------------------------------------------------------- */

#define TEXT_TABLE 0x800ECAA0u /* u32[4791]: where each message starts, in u16 units of the blob */
#define TEXT_BLOB 0x800F157Cu  /* u16 glyph codes */
#define NAME_LEN 48

struct FksNames {
    uint8_t* dol;
    size_t dol_size;
    char monster[FKS_MONSTER_TABLE][NAME_LEN];
    char marshal[FKS_MARSHAL_COUNT][NAME_LEN];
    char skill[FKS_SKILL_COUNT][NAME_LEN];
    /* the new monsters given to fks_names_set_new_monsters, sorted by id */
    int* newmon_id;
    char (*newmon)[NAME_LEN];
    int newmon_n;
    /* the arena view given to fks_names_set_arenas (NULL: the disc's rule, 0..18) */
    unsigned char* arena_ok;
    char (*arena_why)[240];
};

void fks_names_set_arenas(FksNames* n, const unsigned char* usable, const char* const* why)
{
    int i;

    if (n == NULL) {
        return;
    }
    free(n->arena_ok);
    free(n->arena_why);
    n->arena_ok = NULL;
    n->arena_why = NULL;
    if (usable == NULL) {
        return;
    }
    n->arena_ok = (unsigned char*)malloc(256);
    n->arena_why = (char (*)[240])calloc(256, 240);
    memcpy(n->arena_ok, usable, 256);
    for (i = 0; i < 256; i++) {
        snprintf(n->arena_why[i], 240, "%s", why != NULL && why[i] != NULL ? why[i] : "");
    }
}

int fks_arena_usable(const FksNames* n, int arena, const char** why)
{
    static char w[240];

    if (n != NULL && n->arena_ok != NULL && arena >= 0 && arena < 256) {
        if (why != NULL) {
            *why = n->arena_why[arena];
        }
        return n->arena_ok[arena];
    }
    if (arena >= 0 && arena <= 18) {
        return 1;
    }
    if (why != NULL) {
        if (arena == 19) {
            snprintf(w, sizeof(w), "arena 19 has no battle camera, so a battle in it would hang as it starts (a mod can take it over with a "
                                   "[new_arena.19] entry)");
        } else {
            snprintf(w, sizeof(w), "arena %d is not defined (0 to 18 are the game's; a mod folder defines 19 to 49), so a battle in it would crash", arena);
        }
        *why = w;
    }
    return 0;
}

static const uint8_t* dol_at(const FksNames* n, uint32_t addr, size_t len)
{
    int i;

    if (n->dol_size < 0x100) {
        return NULL;
    }
    for (i = 0; i < 18; i++) {
        uint32_t off = be32(n->dol + i * 4), a = be32(n->dol + 0x48 + i * 4), s = be32(n->dol + 0x90 + i * 4);

        if (s != 0 && addr >= a && addr + len <= a + s && (size_t)off + (addr - a) + len <= n->dol_size) {
            return n->dol + off + (addr - a);
        }
    }
    return NULL;
}

static uint32_t text_idx(const FksNames* n, uint32_t i)
{
    const uint8_t* p = i < FKS_TEXT_MESSAGES ? dol_at(n, TEXT_TABLE + 4 * i, 4) : NULL;

    return p != NULL ? be32(p) : 0;
}

static uint16_t text_u16(const FksNames* n, uint32_t i)
{
    const uint8_t* p = dol_at(n, TEXT_BLOB + 2 * i, 2);

    return p != NULL ? be16(p) : 0;
}

typedef struct TextOut {
    uint16_t codes[512];
    int n;
} TextOut;

static uint32_t text_expand(const FksNames* n, uint32_t pos, TextOut* out, int depth)
{
    uint16_t head = text_u16(n, pos);

    if (head & 0x4000) {
        uint32_t left = head & 0x3Fu;
        uint32_t sub = text_idx(n, text_u16(n, pos + 1) & 0x3FFFu) + ((head >> 6) & 0x7Fu);

        while (left != 0 && depth < 8 && out->n < 500) {
            uint32_t k = text_expand(n, sub, out, depth + 1);

            if (text_u16(n, sub + k - 1) & 0x8000) {
                break;
            }
            sub += k;
            left = left > k ? left - k : 0;
        }
        return 2;
    }
    if (out->n < 512) {
        out->codes[out->n++] = (uint16_t)(head & 0x3FFF);
    }
    return 1;
}

int fks_msg_text(const FksNames* n, int id, char* out, size_t out_size)
{
    TextOut t;
    uint32_t p;
    int base_a, base_b, i, guard = 0;
    size_t o = 0;

    if (out_size == 0) {
        return 0;
    }
    out[0] = '\0';
    if (n == NULL || id < 0 || id >= FKS_TEXT_MESSAGES) {
        return 0;
    }
    t.n = 0;
    p = text_idx(n, (uint32_t)id);
    for (;;) {
        uint32_t k = text_expand(n, p, &t, 0);

        if ((text_u16(n, p + k - 1) & 0x8000) || ++guard > 600) {
            break;
        }
        p += k;
    }
    base_a = text_u16(n, text_idx(n, 2)) & 0x1FFF;
    base_b = text_u16(n, text_idx(n, 3)) & 0x1FFF;
    for (i = 0; i < t.n && o + 8 < out_size; i++) {
        int c = t.codes[i] & 0x1FFF;

        if (c >= base_a && c < base_a + 95) {
            out[o++] = (char)(0x20 + c - base_a);
        } else if (c >= base_b && c < base_b + 95) {
            out[o++] = (char)(0x20 + c - base_b);
        } else {
            o += (size_t)snprintf(out + o, out_size - o, "[%d]", c);
        }
    }
    out[o] = '\0';
    return 1;
}

FksNames* fks_names_from_dol(const uint8_t* dol, size_t size)
{
    FksNames* n = (FksNames*)calloc(1, sizeof(*n));
    int i;

    n->dol = (uint8_t*)malloc(size + 1);
    memcpy(n->dol, dol, size);
    n->dol_size = size;
    if (dol_at(n, TEXT_TABLE, 4 * FKS_TEXT_MESSAGES) == NULL) {
        free(n->dol);
        free(n);
        return NULL;
    }
    for (i = 0; i < FKS_MONSTER_TABLE; i++) {
        fks_msg_text(n, 0xB7 + i, n->monster[i], NAME_LEN);
    }
    for (i = 0; i < FKS_MARSHAL_COUNT; i++) {
        fks_msg_text(n, 0x172 + i, n->marshal[i], NAME_LEN);
    }
    for (i = 0; i < FKS_SKILL_COUNT; i++) {
        fks_msg_text(n, 0x552 + i, n->skill[i], NAME_LEN);
    }
    return n;
}

void fks_names_free(FksNames* n)
{
    if (n != NULL) {
        free(n->dol);
        free(n->newmon_id);
        free(n->newmon);
        free(n->arena_ok);
        free(n->arena_why);
        free(n);
    }
}

const uint8_t* fks_names_dol_at(const FksNames* n, uint32_t addr, size_t len)
{
    return n != NULL ? dol_at(n, addr, len) : NULL;
}

static int newmon_find(const FksNames* n, int id)
{
    int lo = 0, hi;

    if (n == NULL || id < FKS_NEWMON_FIRST || id > FKS_NEWMON_LAST) {
        return -1;
    }
    hi = n->newmon_n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;

        if (n->newmon_id[mid] == id) {
            return mid;
        }
        if (n->newmon_id[mid] < id) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return -1;
}

const char* fks_monster_name(const FksNames* n, int id)
{
    int i = newmon_find(n, id);

    if (i >= 0) {
        return n->newmon[i];
    }
    return n != NULL && id >= 0 && id < FKS_MONSTER_TABLE ? n->monster[id] : NULL;
}

int fks_new_monster_count(const FksNames* n)
{
    return n != NULL ? n->newmon_n : 0;
}

int fks_new_monster_at(const FksNames* n, int i)
{
    return n != NULL && i >= 0 && i < n->newmon_n ? n->newmon_id[i] : -1;
}

typedef struct NewmonIn {
    int id;
    const char* name;
} NewmonIn;

static int newmon_cmp(const void* a, const void* b)
{
    return ((const NewmonIn*)a)->id - ((const NewmonIn*)b)->id;
}

void fks_names_set_new_monsters(FksNames* n, const int* ids, const char* const* names, int count)
{
    int i;

    if (n == NULL) {
        return;
    }
    free(n->newmon_id);
    free(n->newmon);
    n->newmon_id = NULL;
    n->newmon = NULL;
    n->newmon_n = 0;
    if (count <= 0) {
        return;
    }
    {
        NewmonIn* v = (NewmonIn*)malloc(sizeof(NewmonIn) * (size_t)count);
        int k = 0;

        for (i = 0; i < count; i++) {
            if (ids[i] >= FKS_NEWMON_FIRST && ids[i] <= FKS_NEWMON_LAST && !fks_monster_reserved(ids[i])) {
                v[k].id = ids[i];
                v[k].name = names[i] != NULL ? names[i] : "";
                k++;
            }
        }
        qsort(v, (size_t)k, sizeof(NewmonIn), newmon_cmp);
        n->newmon_id = (int*)malloc(sizeof(int) * (size_t)(k > 0 ? k : 1));
        n->newmon = (char (*)[NAME_LEN])malloc(NAME_LEN * (size_t)(k > 0 ? k : 1));
        for (i = 0; i < k; i++) {
            if (n->newmon_n > 0 && n->newmon_id[n->newmon_n - 1] == v[i].id) {
                continue; /* the first name of an id */
            }
            n->newmon_id[n->newmon_n] = v[i].id;
            snprintf(n->newmon[n->newmon_n], NAME_LEN, "%s", v[i].name);
            n->newmon_n++;
        }
        free(v);
    }
}

int fks_is_new_monster(const FksNames* n, int id)
{
    return newmon_find(n, id) >= 0;
}

const char* fks_marshal_name(const FksNames* n, int id)
{
    return n != NULL && id >= 0 && id < FKS_MARSHAL_COUNT ? n->marshal[id] : NULL;
}

const char* fks_skill_name(const FksNames* n, int id)
{
    return n != NULL && id >= 0 && id < FKS_SKILL_COUNT ? n->skill[id] : NULL;
}

#define START_UNITS 0x8015B000u /* UnitSetup[3][10], 0x11 bytes each; byte 1 is the marshal (0x39 and up: no unit) */

int fks_start_marshal(const FksNames* n, int story, int slot)
{
    const uint8_t* p;

    if (n == NULL || story < 0 || story > 2 || slot < 0 || slot > 9) {
        return -1;
    }
    p = dol_at(n, START_UNITS + (uint32_t)(story * 10 + slot) * 0x11u, 0x11);
    return p != NULL && p[1] < FKS_MARSHAL_COUNT ? p[1] : -1;
}

int fks_story_of_name(const char* name)
{
    const char* b;
    char c;

    if (name == NULL) {
        return -1;
    }
    b = name + strlen(name);
    while (b > name && b[-1] != '/' && b[-1] != '\\') {
        b--;
    }
    c = (char)tolower((unsigned char)b[0]);
    if (!isdigit((unsigned char)b[1]) || !isdigit((unsigned char)b[2])) {
        return -1;
    }
    return c == 'y' ? 0 : c == 's' ? 1 : c == 'j' ? 2 : -1;
}

/* case-insensitive comparison that ignores everything but letters and digits */
static int name_key_eq(const char* a, const char* b)
{
    for (;;) {
        while (*a && !isalnum((unsigned char)*a)) {
            a++;
        }
        while (*b && !isalnum((unsigned char)*b)) {
            b++;
        }
        if (!*a || !*b) {
            return *a == *b;
        }
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
        a++;
        b++;
    }
}

int fks_name_lookup(const FksNames* n, int sem, const char* name)
{
    int count, i, found = -1;
    const char* (*get)(const FksNames*, int);

    if (n == NULL) {
        return -1;
    }
    switch (sem) {
    case SEM_MONSTER:
        /* the table, then the new monsters given to fks_names_set_new_monsters */
        for (i = 0; i < FKS_MONSTER_TABLE + n->newmon_n; i++) {
            int id = i < FKS_MONSTER_TABLE ? i : n->newmon_id[i - FKS_MONSTER_TABLE];
            const char* nm = fks_monster_name(n, id);

            if (nm != NULL && name_key_eq(nm, name)) {
                if (found >= 0) {
                    return -2;
                }
                found = id;
            }
        }
        return found;
    case SEM_MARSHAL:
        count = FKS_MARSHAL_COUNT;
        get = fks_marshal_name;
        break;
    case SEM_SKILL:
        count = FKS_SKILL_COUNT;
        get = fks_skill_name;
        break;
    default:
        return -1;
    }
    for (i = 0; i < count; i++) {
        if (name_key_eq(get(n, i), name)) {
            if (found >= 0) {
                return -2;
            }
            found = i;
        }
    }
    return found;
}
