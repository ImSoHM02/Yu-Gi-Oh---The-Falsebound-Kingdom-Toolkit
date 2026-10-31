/*
 * fk_iso: the disc patcher library (fk_iso.h). Moved out of fk_isotool.c so the command-line tool and the toolkit's Patch tab
 * share one implementation.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fk_iso.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <io.h>
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#define fseek64 fseeko
#define ftell64 ftello
#endif

/* ---- messages ----------------------------------------------------------------------------------------------------------- */

static void logf_(const FkLog* log, int level, const char* fmt, ...)
{
    char line[1024];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (log != NULL && log->fn != NULL) {
        log->fn(log->ctx, level, line);
    } else {
        fprintf(level >= FK_ERROR ? stderr : stdout, "%s\n", line);
    }
}

static int progress(FkProgress* pr, uint64_t done, uint64_t total)
{
    if (pr == NULL) {
        return 1;
    }
    if (pr->fn != NULL) {
        pr->fn(pr->ctx, done, total);
    }
    return !pr->cancel;
}

/* ---- files: UTF-8 paths on Windows (the GUI's dialogs answer in UTF-8; a command line in the ANSI code page still works) ---- */

#ifdef _WIN32
static int to_wide(const char* s, wchar_t* w, int wn)
{
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, wn) > 0;
}
#endif

static FILE* fk_fopen(const char* path, const char* mode)
{
#ifdef _WIN32
    wchar_t wp[1024], wm[8];

    if (to_wide(path, wp, 1024) && to_wide(mode, wm, 8)) {
        return _wfopen(wp, wm);
    }
#endif
    return fopen(path, mode);
}

static int fk_mkdir(const char* path)
{
#ifdef _WIN32
    wchar_t wp[1024];

    if (to_wide(path, wp, 1024)) {
        return _wmkdir(wp);
    }
    return _mkdir(path);
#else
    return mkdir(path, 0777);
#endif
}

static int fk_rename_replace(const char* from, const char* to)
{
#ifdef _WIN32
    wchar_t a[1024], b[1024];

    if (to_wide(from, a, 1024) && to_wide(to, b, 1024)) {
        return MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING) != 0;
    }
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(from, to) == 0;
#endif
}

static void fk_remove(const char* path)
{
#ifdef _WIN32
    wchar_t wp[1024];

    if (to_wide(path, wp, 1024)) {
        _wremove(wp);
        return;
    }
#endif
    remove(path);
}

int fk_same_file(const char* a, const char* b)
{
#ifdef _WIN32
    wchar_t wa[1024], wb[1024];
    HANDLE ha, hb;
    BY_HANDLE_FILE_INFORMATION ia, ib;
    int same = 0;

    if (!to_wide(a, wa, 1024) || !to_wide(b, wb, 1024)) {
        return 0;
    }
    ha = CreateFileW(wa, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    hb = CreateFileW(wb, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE && GetFileInformationByHandle(ha, &ia) && GetFileInformationByHandle(hb, &ib)) {
        same = ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber && ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
    }
    if (ha != INVALID_HANDLE_VALUE) {
        CloseHandle(ha);
    }
    if (hb != INVALID_HANDLE_VALUE) {
        CloseHandle(hb);
    }
    return same;
#else
    struct stat sa, sb;

    return stat(a, &sa) == 0 && stat(b, &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
#endif
}

int64_t fk_free_space(const char* path)
{
    char dir[1024];
    char* cut;

    snprintf(dir, sizeof(dir), "%s", path);
    cut = strrchr(dir, '/');
    {
        char* c2 = strrchr(dir, '\\');

        if (c2 != NULL && (cut == NULL || c2 > cut)) {
            cut = c2;
        }
    }
    if (cut != NULL) {
        cut[1] = '\0';
    } else {
        snprintf(dir, sizeof(dir), ".");
    }
#ifdef _WIN32
    {
        wchar_t wd[1024];
        ULARGE_INTEGER avail;

        if (to_wide(dir, wd, 1024) && GetDiskFreeSpaceExW(wd, &avail, NULL, NULL)) {
            return (int64_t)avail.QuadPart;
        }
        return -1;
    }
#else
    {
        struct statvfs s;

        if (statvfs(dir, &s) != 0) {
            return -1;
        }
        return (int64_t)s.f_bavail * (int64_t)s.f_frsize;
    }
#endif
}

uint8_t* fk_read_local(const char* path, size_t* n)
{
    FILE* f = fk_fopen(path, "rb");
    int64_t len;
    uint8_t* d;

    if (f == NULL) {
        return NULL;
    }
    fseek64(f, 0, SEEK_END);
    len = ftell64(f);
    fseek64(f, 0, SEEK_SET);
    if (len < 0) {
        fclose(f);
        return NULL;
    }
    d = (uint8_t*)malloc((size_t)len + 1);
    if (d == NULL || fread(d, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        free(d);
        return NULL;
    }
    fclose(f);
    *n = (size_t)len;
    return d;
}

/* ---- SHA-1 -------------------------------------------------------------------------------------------------------------- */

typedef struct Sha1 {
    uint32_t h[5];
    uint8_t buf[64];
    uint64_t len;
    int n;
} Sha1;

static uint32_t rol(uint32_t x, int k)
{
    return (x << k) | (x >> (32 - k));
}

static void sha1_block(uint32_t h[5], const uint8_t* p)
{
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    int i;

    for (i = 0; i < 16; i++) {
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    }
    for (i = 16; i < 80; i++) {
        w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    for (i = 0; i < 80; i++) {
        uint32_t f, k, t;

        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        t = rol(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rol(b, 30);
        b = a;
        a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

static void sha1_init(Sha1* s)
{
    s->h[0] = 0x67452301; s->h[1] = 0xEFCDAB89; s->h[2] = 0x98BADCFE; s->h[3] = 0x10325476; s->h[4] = 0xC3D2E1F0;
    s->len = 0;
    s->n = 0;
}

static void sha1_add(Sha1* s, const void* data, size_t n)
{
    const uint8_t* p = (const uint8_t*)data;

    s->len += n;
    while (n > 0) {
        if (s->n == 0 && n >= 64) {
            sha1_block(s->h, p);
            p += 64;
            n -= 64;
            continue;
        }
        s->buf[s->n++] = *p++;
        n--;
        if (s->n == 64) {
            sha1_block(s->h, s->buf);
            s->n = 0;
        }
    }
}

static void sha1_end(Sha1* s, uint8_t out[20])
{
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80, z = 0, lb[8];
    int i;

    sha1_add(s, &pad, 1);
    while (s->n != 56) {
        sha1_add(s, &z, 1);
    }
    for (i = 0; i < 8; i++) {
        lb[i] = (uint8_t)(bits >> (56 - 8 * i));
    }
    sha1_add(s, lb, 8);
    for (i = 0; i < 5; i++) {
        out[i * 4] = (uint8_t)(s->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(s->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(s->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)s->h[i];
    }
}

static void to_hex(const uint8_t o[20], char hex[41])
{
    int i;

    for (i = 0; i < 20; i++) {
        snprintf(hex + i * 2, 3, "%02x", o[i]);
    }
}

void fk_sha1(const void* d, size_t n, uint8_t out[20])
{
    Sha1 s;

    sha1_init(&s);
    sha1_add(&s, d, n);
    sha1_end(&s, out);
}

void fk_sha1_hex(const void* d, size_t n, char hex[41])
{
    uint8_t o[20];

    fk_sha1(d, n, o);
    to_hex(o, hex);
}

/* ---- the disc ----------------------------------------------------------------------------------------------------------- */

static uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void wbe32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

int fk_disc_read(FkDisc* d, uint64_t off, void* dst, size_t n)
{
    return fseek64(d->f, (int64_t)off, SEEK_SET) == 0 && fread(dst, 1, n, d->f) == n;
}

static int fst_walk(FkDisc* d, int i, int end, const char* prefix, int* cap, int depth)
{
    uint32_t n = be32(d->fst + 8);
    const char* strs = (const char*)d->fst + (size_t)n * 12;

    if (depth > 32) {
        return 0;
    }
    while (i < end && (uint32_t)i < n) {
        const uint8_t* e = d->fst + (size_t)i * 12;
        uint32_t name_off = be32(e) & 0xFFFFFF;
        const char* name = (size_t)n * 12 + name_off < d->fst_size ? strs + name_off : "?";
        char path[256];

        snprintf(path, sizeof(path), "%s%s", prefix, name);
        if (e[0] != 0) {
            char sub[256];
            int next = (int)be32(e + 8);

            snprintf(sub, sizeof(sub), "%s/", path);
            if (next <= i || !fst_walk(d, i + 1, next, sub, cap, depth + 1)) {
                return 0;
            }
            i = next;
        } else {
            if (d->n_files == *cap) {
                *cap = *cap * 2 + 64;
                d->files = (FkDiscFile*)realloc(d->files, (size_t)*cap * sizeof(FkDiscFile));
            }
            snprintf(d->files[d->n_files].path, sizeof(d->files[0].path), "%s", path);
            d->files[d->n_files].entry = i;
            d->files[d->n_files].off = be32(e + 4);
            d->files[d->n_files].size = be32(e + 8);
            d->n_files++;
            i++;
        }
    }
    return 1;
}

static uint32_t dol_end_of(const uint8_t hdr[0x100])
{
    uint32_t end = 0;
    int i;

    for (i = 0; i < 18; i++) {
        uint32_t o = be32(hdr + i * 4), s = be32(hdr + 0x90 + i * 4);

        if (o + s > end) {
            end = o + s;
        }
    }
    return end;
}

int fk_disc_open(FkDisc* d, const char* path, int check, const FkLog* log)
{
    int cap = 0;
    uint8_t hdr[0x100];

    memset(d, 0, sizeof(*d));
    d->f = fk_fopen(path, "rb");
    if (d->f == NULL) {
        logf_(log, FK_ERROR, "cannot open %s", path);
        return 0;
    }
    fseek64(d->f, 0, SEEK_END);
    d->size = (uint64_t)ftell64(d->f);
    if (!fk_disc_read(d, 0, d->boot, sizeof(d->boot))) {
        logf_(log, FK_ERROR, "%s: too short for a GameCube image", path);
        fk_disc_close(d);
        return 0;
    }
    memcpy(d->game_id, d->boot, 6);
    d->game_id[6] = '\0';
    {
        int k;

        for (k = 0; k < 6; k++) {
            if (d->game_id[k] < 0x20 || d->game_id[k] > 0x7E) {
                d->game_id[k] = '?';
            }
        }
    }
    if (be32(d->boot + 0x1C) != 0xC2339F3D) {
        logf_(log, check ? FK_ERROR : FK_WARN, "%s: not a plain GameCube image (no disc magic; compressed images such as RVZ cannot be patched)", path);
        if (check) {
            fk_disc_close(d);
            return 0;
        }
    } else if (memcmp(d->boot, "GYFEA4", 6) != 0) {
        logf_(log, check ? FK_ERROR : FK_WARN, "%s: this is disc %s, not Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4)", path, d->game_id);
        if (check) {
            fk_disc_close(d);
            return 0;
        }
    }
    d->dol_off = be32(d->boot + 0x420);
    d->fst_off = be32(d->boot + 0x424);
    d->fst_size = be32(d->boot + 0x428);
    if (d->fst_size < 12 || d->fst_size > 0x1000000 || (uint64_t)d->fst_off + d->fst_size > d->size) {
        logf_(log, FK_ERROR, "%s: no file system table", path);
        fk_disc_close(d);
        return 0;
    }
    d->fst = (uint8_t*)malloc(d->fst_size + 1);
    if (!fk_disc_read(d, d->fst_off, d->fst, d->fst_size) || (uint64_t)be32(d->fst + 8) * 12 > d->fst_size ||
        !fst_walk(d, 1, (int)be32(d->fst + 8), "", &cap, 0)) {
        logf_(log, FK_ERROR, "%s: the file system table cannot be read", path);
        fk_disc_close(d);
        return 0;
    }
    /* main.dol: the size from its header, then its SHA-1 */
    if (fk_disc_read(d, d->dol_off, hdr, sizeof(hdr))) {
        uint32_t end = dol_end_of(hdr);
        uint8_t* dol = end != 0 && end <= 0x800000 ? (uint8_t*)malloc(end + 1) : NULL;

        if (dol != NULL && fk_disc_read(d, d->dol_off, dol, end)) {
            d->dol_size = end;
            fk_sha1_hex(dol, end, d->dol_sha1);
        }
        free(dol);
    }
    d->is_retail = memcmp(d->boot, "GYFEA4", 6) == 0 && strcmp(d->dol_sha1, FK_DOL_SHA1) == 0;
    snprintf(d->dol_file.path, sizeof(d->dol_file.path), "%s", FK_DOL_PATH);
    d->dol_file.entry = -1;
    d->dol_file.off = d->dol_off;
    d->dol_file.size = d->dol_size;
    if (check == 2 && !d->is_retail && memcmp(d->boot, "GYFEA4", 6) == 0 && d->dol_sha1[0] != '\0') {
        logf_(log, FK_INFO, "%s: main.dol is not the retail one (SHA-1 %s): a patched copy", path, d->dol_sha1);
    } else if (check && !d->is_retail) {
        if (d->dol_sha1[0] == '\0') {
            logf_(log, FK_ERROR, "%s: cannot read main.dol", path);
        } else {
            logf_(log, FK_ERROR, "%s: main.dol SHA-1 %s is not the retail one (%s)", path, d->dol_sha1, FK_DOL_SHA1);
        }
        fk_disc_close(d);
        return 0;
    }
    return 1;
}

void fk_disc_close(FkDisc* d)
{
    if (d->f != NULL) {
        fclose(d->f);
    }
    free(d->fst);
    free(d->files);
    memset(d, 0, sizeof(*d));
}

static int str_ieq(const char* a, const char* b)
{
    for (; *a && *b; a++, b++) {
        char x = *a == '\\' ? '/' : *a, y = *b == '\\' ? '/' : *b;

        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) {
            return 0;
        }
    }
    return *a == *b;
}

const FkDiscFile* fk_disc_find(const FkDisc* d, const char* path)
{
    int i;

    if (path[0] == '/') {
        path++;
    }
    if ((str_ieq(path, FK_DOL_PATH) || str_ieq(path, "main.dol")) && d->dol_size != 0) {
        return &d->dol_file;
    }
    for (i = 0; i < d->n_files; i++) {
        if (str_ieq(d->files[i].path, path)) {
            return &d->files[i];
        }
    }
    return NULL;
}

int fk_disc_image_sha1(FkDisc* d, char hex[41], FkProgress* pr, const FkLog* log)
{
    Sha1 s;
    const size_t CH = 4 << 20;
    uint8_t* b = (uint8_t*)malloc(CH);
    uint64_t pos;
    uint8_t o[20];

    sha1_init(&s);
    for (pos = 0; pos < d->size; pos += CH) {
        size_t n = (size_t)(d->size - pos < CH ? d->size - pos : CH);

        if (!progress(pr, pos, d->size)) {
            logf_(log, FK_WARN, "cancelled");
            free(b);
            return 0;
        }
        if (!fk_disc_read(d, pos, b, n)) {
            logf_(log, FK_ERROR, "read error at 0x%llX", (unsigned long long)pos);
            free(b);
            return 0;
        }
        sha1_add(&s, b, n);
    }
    progress(pr, d->size, d->size);
    free(b);
    sha1_end(&s, o);
    to_hex(o, hex);
    return 1;
}

/* fixed-stride record archives (the game's own reads: port/docs/mods.md "Archives with records") */
uint32_t fk_record_stride(const char* path)
{
    static const struct { const char* p; uint32_t s; } t[] = {
        { "Model/MONSTER.MRG", 0x80000 }, { "Texture/PICTURE.MRG", 0x1240 }, { "Texture/MINIMAP.MRG", 0x1240 },
        { "Texture/GENERAL.MRG", 0x1840 }, { "Texture/BASE.MRG", 0x1840 }, { "sd_intr/SECTL.MRG", 0x100 },
    };
    size_t i;

    if (path[0] == '/') {
        path++;
    }
    for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        if (str_ieq(t[i].p, path)) {
            return t[i].s;
        }
    }
    return 0;
}

const char* fk_record_ext(const char* path)
{
    return strstr(path, "MONSTER") ? "dat" : (strstr(path, "SECTL") ? "bin" : "tpl");
}

uint8_t* fk_disc_original(FkDisc* d, const char* path, int record, size_t* n)
{
    const FkDiscFile* df = fk_disc_find(d, path);
    uint32_t st;
    uint64_t off;
    size_t len;
    uint8_t* b;

    if (df == NULL) {
        return NULL;
    }
    st = record >= 0 ? fk_record_stride(df->path) : 0;
    if (record >= 0 && (st == 0 || (uint64_t)(record + 1) * st > df->size)) {
        return NULL;
    }
    off = df->off + (record >= 0 ? (uint64_t)record * st : 0);
    len = record >= 0 ? st : df->size;
    b = (uint8_t*)malloc(len + 1);
    if (b == NULL || !fk_disc_read(d, off, b, len)) {
        free(b);
        return NULL;
    }
    *n = len;
    return b;
}

/* ---- replacements ------------------------------------------------------------------------------------------------------- */

int fk_is_modonly(const char* path)
{
    return path != NULL && strncmp(path, FK_MODONLY_PREFIX, strlen(FK_MODONLY_PREFIX)) == 0;
}

void fk_modonly_name(const char* path, char* out, size_t n)
{
    const char* p = path + strlen(FK_MODONLY_PREFIX);

    if (strncmp(p, "stage", 5) == 0 && p[5] >= '0' && p[5] <= '9') {
        snprintf(out, n, "New stage %s", p + 5);
    } else if (strcmp(p, "monsters") == 0) {
        snprintf(out, n, "New monsters");
    } else if (strcmp(p, "skins") == 0) {
        snprintf(out, n, "Effect skins");
    } else if (strcmp(p, "units") == 0) {
        snprintf(out, n, "Units with new monsters or arenas");
    } else if (strcmp(p, "arenas") == 0) {
        snprintf(out, n, "New arenas");
    } else if (strcmp(p, "props") == 0) {
        snprintf(out, n, "Props");
    } else if (strcmp(p, "routes") == 0) {
        snprintf(out, n, "Enemy routes");
    } else {
        snprintf(out, n, "%s", p);
    }
}

void fk_modonly_refusal(const char* path, char* out, size_t n)
{
    char nm[96];

    fk_modonly_name(path, nm, sizeof(nm));
    if (strcmp(path + strlen(FK_MODONLY_PREFIX), "monsters") == 0) {
        snprintf(out, n, "%s can only go into a mod folder: a patched disc has no room for a new monster (its monster, card number and "
                         "text tables are full), so a patched image or an .fkp file cannot carry them. Write a mod folder, or remove the entry.",
                 nm);
        return;
    }
    if (strcmp(path + strlen(FK_MODONLY_PREFIX), "skins") == 0) {
        snprintf(out, n, "%s can only go into a mod folder: the game on a disc has no effect skins and always plays a monster's own attack "
                         "effect, so a patched image or an .fkp file cannot carry them. Write a mod folder, or remove the entry.",
                 nm);
        return;
    }
    if (strcmp(path + strlen(FK_MODONLY_PREFIX), "arenas") == 0) {
        snprintf(out, n, "%s can only go into a mod folder: a patched disc has no room for a new arena (its arena table and scenery archives "
                         "are fixed), so a patched image or an .fkp file cannot carry them. Write a mod folder, or remove the entry.",
                 nm);
        return;
    }
    if (strcmp(path + strlen(FK_MODONLY_PREFIX), "props") == 0) {
        snprintf(out, n, "%s can only go into a mod folder: the game on a disc places nothing beyond each place's own scenery pieces, so a "
                         "patched image or an .fkp file cannot carry them. Write a mod folder, or remove the entry.",
                 nm);
        return;
    }
    if (strcmp(path + strlen(FK_MODONLY_PREFIX), "routes") == 0) {
        snprintf(out, n, "%s can only go into a mod folder: the game on a disc has no enemy routes (its enemy teams walk straight at their "
                         "targets), so a patched image or an .fkp file cannot carry them. Write a mod folder, or remove the entry.",
                 nm);
        return;
    }
    if (strcmp(path + strlen(FK_MODONLY_PREFIX), "units") == 0) {
        snprintf(out, n, "%s can only go into a mod folder: the disc's unit tables hold a monster in one byte and the game on a disc has no "
                         "new monsters or arenas, so a patched image or an .fkp file cannot carry them. Write a mod folder, or remove the entry.",
                 nm);
        return;
    }
    snprintf(out, n, "%s can only go into a mod folder: a patched disc has no room for a new map stage (its stage, base and minimap tables are "
                     "full), so a patched image or an .fkp file cannot carry it. Write a mod folder, or remove the entry.",
             nm);
}

int fk_is_newmission(const char* path)
{
    size_t n = strlen(FK_NEWMISSION_DIR);

    return path != NULL && strncmp(path, FK_NEWMISSION_DIR, n) == 0 && path[n] != '\0';
}

int fk_job_newmissions(const FkJob* j, char* why, size_t why_size)
{
    int i, n = 0;
    char names[200] = "";

    for (i = 0; i < j->n; i++) {
        if (fk_is_newmission(j->r[i].path)) {
            size_t l = strlen(names);

            if (l + 40 < sizeof(names)) {
                snprintf(names + l, sizeof(names) - l, "%s%.12s", n > 0 ? ", " : "", j->r[i].path + strlen(FK_NEWMISSION_DIR));
            }
            n++;
        }
    }
    if (why != NULL && why_size > 0) {
        why[0] = '\0';
        if (n > 0) {
            snprintf(why, why_size,
                     "the list has %d new mission%s (%s): the game on a disc has no room for more missions, so only a mod folder can carry %s. "
                     "Write a mod folder, or take the new mission%s out of the list",
                     n, n == 1 ? "" : "s", names, n == 1 ? "it" : "them", n == 1 ? "" : "s");
        }
    }
    return n;
}

int fk_repl_check(const FkDisc* d, const char* path, int record, size_t size, char* why, size_t why_size)
{
    const FkDiscFile* df;

    if (fk_is_modonly(path)) {
        if (record >= 0 || size < 8) {
            snprintf(why, why_size, "%s: a mod-folder entry is one whole bundle", path);
            return 0;
        }
        return 1;
    }
    if (fk_is_newmission(path)) {
        if (record >= 0 || size == 0) {
            snprintf(why, why_size, "%s: a new mission is one entry with no records", path);
            return 0;
        }
        return 1;
    }
    df = fk_disc_find(d, path);

    if (df == NULL) {
        snprintf(why, why_size, "the disc has no file %s", path);
        return 0;
    }
    if (df->entry < 0) { /* main.dol: in place, never larger */
        if (record >= 0) {
            snprintf(why, why_size, "%s has no records; replace it whole", df->path);
            return 0;
        }
        if (size > df->size) {
            snprintf(why, why_size, "%s is written in place and cannot grow (%zu bytes, it has %u)", df->path, size, df->size);
            return 0;
        }
    }
    if (record >= 0) {
        uint32_t st = fk_record_stride(df->path);

        if (st == 0) {
            snprintf(why, why_size, "%s has no fixed-size records the tool knows; replace the whole file", df->path);
            return 0;
        }
        if ((uint64_t)(record + 1) * st > df->size) {
            snprintf(why, why_size, "%s has no record %d (%u records)", df->path, record, df->size / st);
            return 0;
        }
        if (size > st) {
            snprintf(why, why_size, "%s record %d: %zu bytes, the record holds 0x%X", df->path, record, size, st);
            return 0;
        }
    }
    if (size == 0) {
        snprintf(why, why_size, "the replacement for %s is empty", df->path);
        return 0;
    }
    if (size > 0xFFFFFFFFull) {
        snprintf(why, why_size, "the replacement for %s is larger than 4 GB", df->path);
        return 0;
    }
    return 1;
}

int fk_job_add(FkJob* j, const char* path, int record, uint8_t* data, size_t size, const char* source)
{
    int i;

    for (i = 0; i < j->n; i++) { /* a later replacement of the same target wins */
        if (str_ieq(j->r[i].path, path) && j->r[i].record == record) {
            free(j->r[i].data);
            j->r[i].data = data;
            j->r[i].size = size;
            snprintf(j->r[i].source, sizeof(j->r[i].source), "%s", source != NULL ? source : "");
            return i;
        }
    }
    j->r = (FkRepl*)realloc(j->r, (size_t)(j->n + 1) * sizeof(FkRepl));
    snprintf(j->r[j->n].path, sizeof(j->r[0].path), "%s", path[0] == '/' ? path + 1 : path);
    j->r[j->n].record = record;
    j->r[j->n].data = data;
    j->r[j->n].size = size;
    snprintf(j->r[j->n].source, sizeof(j->r[0].source), "%s", source != NULL ? source : "");
    return j->n++;
}

void fk_job_remove(FkJob* j, int i)
{
    if (i < 0 || i >= j->n) {
        return;
    }
    free(j->r[i].data);
    memmove(&j->r[i], &j->r[i + 1], (size_t)(j->n - i - 1) * sizeof(FkRepl));
    j->n--;
}

void fk_job_move(FkJob* j, int from, int to)
{
    FkRepl t;

    if (from < 0 || from >= j->n || to < 0 || to >= j->n || from == to) {
        return;
    }
    t = j->r[from];
    if (from < to) {
        memmove(&j->r[from], &j->r[from + 1], (size_t)(to - from) * sizeof(FkRepl));
    } else {
        memmove(&j->r[to + 1], &j->r[to], (size_t)(from - to) * sizeof(FkRepl));
    }
    j->r[to] = t;
}

void fk_job_clear(FkJob* j)
{
    int i;

    for (i = 0; i < j->n; i++) {
        free(j->r[i].data);
    }
    free(j->r);
    j->r = NULL;
    j->n = 0;
}

void fk_job_copy(FkJob* dst, const FkJob* src)
{
    int i;

    dst->r = NULL;
    dst->n = 0;
    for (i = 0; i < src->n; i++) {
        uint8_t* b = (uint8_t*)malloc(src->r[i].size + 1);

        memcpy(b, src->r[i].data, src->r[i].size);
        fk_job_add(dst, src->r[i].path, src->r[i].record, b, src->r[i].size, src->r[i].source);
    }
}

/* "--file <disc path>=<local>" / "--record <disc path>:<index>=<local>" */
int fk_parse_repl(FkDisc* d, FkJob* j, const char* arg, int is_record, const FkLog* log)
{
    const char* eq = strrchr(arg, '=');
    char target[256], why[300];
    int rec = -1;
    uint8_t* data;
    size_t n = 0;
    const FkDiscFile* df;

    if (eq == NULL || (size_t)(eq - arg) >= sizeof(target)) {
        logf_(log, FK_ERROR, "bad replacement '%s' (expected <disc path>%s=<file>)", arg, is_record ? ":<index>" : "");
        return 0;
    }
    snprintf(target, sizeof(target), "%.*s", (int)(eq - arg), arg);
    if (is_record) {
        char* c = strrchr(target, ':');

        if (c == NULL) {
            logf_(log, FK_ERROR, "bad record '%s'", arg);
            return 0;
        }
        *c = '\0';
        rec = (int)strtol(c + 1, NULL, 0);
        if (rec < 0) {
            logf_(log, FK_ERROR, "bad record index in '%s'", arg);
            return 0;
        }
    }
    df = fk_disc_find(d, target);
    if (df == NULL) {
        logf_(log, FK_ERROR, "the disc has no file %s", target);
        return 0;
    }
    data = fk_read_local(eq + 1, &n);
    if (data == NULL) {
        logf_(log, FK_ERROR, "cannot read %s", eq + 1);
        return 0;
    }
    if (!fk_repl_check(d, df->path, rec, n, why, sizeof(why))) {
        logf_(log, FK_ERROR, "%s", why);
        free(data);
        return 0;
    }
    if (is_record && fk_record_stride(df->path) == 0x80000 && (n < 4 || be32(data) != n)) {
        logf_(log, FK_WARN, "warning: %s is not an archive whose first word is its size (%zu bytes)", eq + 1, n);
    }
    fk_job_add(j, df->path, rec, data, n, eq + 1);
    return 1;
}

/* ---- patch files (.fkp) ------------------------------------------------------------------------------------------------- */
/* Only ADD carries data; COPY points into the user's own disc, so a patch holds nothing of the game but what the modder changed
 * (plus the bytes the change moves around, such as rewritten pointer words). */

typedef struct Buf {
    uint8_t* d;
    size_t n, cap;
} Buf;

static void put(Buf* b, const void* p, size_t n)
{
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2 + 4096;
        b->d = (uint8_t*)realloc(b->d, b->cap);
    }
    memcpy(b->d + b->n, p, n);
    b->n += n;
}

static void put32(Buf* b, uint32_t v)
{
    uint8_t t[4];

    wbe32(t, v);
    put(b, t, 4);
}

#define MIN_COPY 16

static uint32_t h16(const uint8_t* p)
{
    uint32_t h = 2166136261u;
    int i;

    for (i = 0; i < MIN_COPY; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

/* greedy delta of `dst` against `src` (hash of every 16-byte window of the source at 4-byte steps) */
static void delta(Buf* out, const uint8_t* src, size_t sn, const uint8_t* dst, size_t dn, uint32_t* n_ops, size_t* added)
{
    size_t hcap = 1, i;
    int64_t* head;
    int64_t* next;
    size_t pos = 0, lit = 0;

    while (hcap < sn / 2 + 16) {
        hcap <<= 1;
    }
    head = (int64_t*)malloc(hcap * sizeof(int64_t));
    next = (int64_t*)malloc((sn / 4 + 1) * sizeof(int64_t));
    for (i = 0; i < hcap; i++) {
        head[i] = -1;
    }
    for (i = 0; i + MIN_COPY <= sn; i += 4) {
        uint32_t h = h16(src + i) & (uint32_t)(hcap - 1);

        next[i / 4] = head[h];
        head[h] = (int64_t)i;
    }
    *n_ops = 0;
    *added = 0;
#define FLUSH_LIT()                                                                                                                   \
    if (lit > 0) {                                                                                                                    \
        uint8_t t = 1;                                                                                                                \
        put(out, &t, 1);                                                                                                              \
        put32(out, (uint32_t)lit);                                                                                                    \
        put(out, dst + pos - lit, lit);                                                                                               \
        *added += lit;                                                                                                                \
        (*n_ops)++;                                                                                                                   \
        lit = 0;                                                                                                                      \
    }
    while (pos < dn) {
        size_t best_len = 0, best_off = 0;

        if (pos + MIN_COPY <= dn) {
            int64_t c = head[h16(dst + pos) & (uint32_t)(hcap - 1)];
            int tries = 0;

            while (c >= 0 && tries++ < 64) {
                size_t l = 0;

                while ((size_t)c + l < sn && pos + l < dn && src[c + l] == dst[pos + l]) {
                    l++;
                }
                if (l > best_len) {
                    best_len = l;
                    best_off = (size_t)c;
                }
                c = next[c / 4];
            }
        }
        if (best_len >= MIN_COPY) {
            uint8_t t = 0;

            FLUSH_LIT();
            put(out, &t, 1);
            put32(out, (uint32_t)best_off);
            put32(out, (uint32_t)best_len);
            (*n_ops)++;
            pos += best_len;
        } else {
            pos++;
            lit++;
        }
    }
    FLUSH_LIT();
#undef FLUSH_LIT
    free(head);
    free(next);
}

int fk_make_patch(FkDisc* d, const FkJob* j, const char* out_path, const char* name, FkProgress* pr, const FkLog* log)
{
    {
        char why[400];

        if (fk_job_newmissions(j, why, sizeof(why)) > 0) {
            logf_(log, FK_ERROR, "no patch file written: %s", why);
            return 0;
        }
    }
    Buf b = { 0 };
    int i;
    FILE* f;

    (void)name;
    for (i = 0; i < j->n; i++) {
        if (fk_is_modonly(j->r[i].path)) {
            char why[400];

            fk_modonly_refusal(j->r[i].path, why, sizeof(why));
            logf_(log, FK_ERROR, "no patch file written: %s", why);
            return 0;
        }
    }
    put(&b, "FKP1", 4);
    put32(&b, (uint32_t)j->n);
    for (i = 0; i < j->n; i++) {
        const FkRepl* r = &j->r[i];
        size_t on = 0, added = 0;
        uint8_t* orig;
        uint8_t sha[20];
        uint32_t n_ops = 0;
        Buf ops = { 0 };
        uint16_t pl = (uint16_t)strlen(r->path);
        uint8_t t2[2] = { (uint8_t)(pl >> 8), (uint8_t)pl };

        if (!progress(pr, (uint64_t)i, (uint64_t)j->n)) {
            logf_(log, FK_WARN, "cancelled: no patch file written");
            free(b.d);
            return 0;
        }
        orig = fk_disc_original(d, r->path, r->record, &on);
        if (orig == NULL) {
            logf_(log, FK_ERROR, "cannot read %s from the disc", r->path);
            free(b.d);
            return 0;
        }
        put(&b, t2, 2);
        put(&b, r->path, pl);
        put32(&b, (uint32_t)r->record);
        fk_sha1(orig, on, sha);
        put(&b, sha, 20);
        put32(&b, (uint32_t)r->size);
        fk_sha1(r->data, r->size, sha);
        put(&b, sha, 20);
        delta(&ops, orig, on, r->data, r->size, &n_ops, &added);
        put32(&b, n_ops);
        put(&b, ops.d, ops.n);
        {
            char tgt[300];
            if (r->record >= 0) {
                snprintf(tgt, sizeof(tgt), "%s record %d", r->path, r->record);
            } else {
                snprintf(tgt, sizeof(tgt), "%s", r->path);
            }
            logf_(log, FK_INFO, "%s: %zu bytes, %u ops, %zu new bytes (%.1f%%), the rest copied from the user's disc", tgt, r->size, n_ops, added,
                  r->size ? 100.0 * (double)added / (double)r->size : 0.0);
        }
        free(ops.d);
        free(orig);
    }
    progress(pr, (uint64_t)j->n, (uint64_t)j->n);
    f = fk_fopen(out_path, "wb");
    if (f == NULL || fwrite(b.d, 1, b.n, f) != b.n) {
        logf_(log, FK_ERROR, "cannot write %s", out_path);
        if (f != NULL) {
            fclose(f);
            fk_remove(out_path);
        }
        free(b.d);
        return 0;
    }
    if (fclose(f) != 0) {
        logf_(log, FK_ERROR, "cannot write %s", out_path);
        free(b.d);
        return 0;
    }
    logf_(log, FK_INFO, "wrote %s (%zu bytes)", out_path, b.n);
    free(b.d);
    return 1;
}

int fk_load_patch(FkDisc* d, FkJob* j, const char* path, const FkLog* log)
{
    size_t n = 0, p = 8;
    uint8_t* b = fk_read_local(path, &n);
    uint32_t cnt, i;
    FkJob tmpj = { 0 };
    const char* base = path;

    {
        const char* s1 = strrchr(path, '/');
        const char* s2 = strrchr(path, '\\');

        if (s2 > s1) {
            s1 = s2;
        }
        if (s1 != NULL) {
            base = s1 + 1;
        }
    }
    if (b == NULL || n < 8 || memcmp(b, "FKP1", 4) != 0) {
        logf_(log, FK_ERROR, "%s is not an fk_isotool patch", path);
        free(b);
        return 0;
    }
    cnt = be32(b + 4);
    for (i = 0; i < cnt; i++) {
        char tpath[256], src[600];
        uint32_t pl, out_size, n_ops, k;
        int32_t rec;
        uint8_t want_src[20], want_out[20], got[20];
        uint8_t* orig;
        uint8_t* outb;
        size_t on = 0, w = 0;
        const FkDiscFile* df;

        if (p + 2 > n) goto bad;
        pl = (uint32_t)(b[p] << 8 | b[p + 1]);
        p += 2;
        if (p + pl + 52 > n || pl >= sizeof(tpath)) goto bad;
        memcpy(tpath, b + p, pl);
        tpath[pl] = '\0';
        p += pl;
        rec = (int32_t)be32(b + p);
        memcpy(want_src, b + p + 4, 20);
        out_size = be32(b + p + 24);
        memcpy(want_out, b + p + 28, 20);
        n_ops = be32(b + p + 48);
        p += 52;
        df = fk_disc_find(d, tpath);
        if (df == NULL) {
            logf_(log, FK_ERROR, "%s: the disc has no %s", path, tpath);
            goto fail;
        }
        orig = fk_disc_original(d, df->path, rec, &on);
        if (orig == NULL) {
            logf_(log, FK_ERROR, "%s: %s has no record %d", path, df->path, rec);
            goto fail;
        }
        fk_sha1(orig, on, got);
        if (memcmp(got, want_src, 20) != 0) {
            logf_(log, FK_ERROR, "%s: %s%s differs from the disc the patch was made for (another version or an already modified disc)", path,
                  tpath, rec >= 0 ? " record" : "");
            free(orig);
            goto fail;
        }
        if (out_size > 0x40000000u) {
            free(orig);
            goto bad;
        }
        outb = (uint8_t*)malloc((size_t)out_size + 1);
        for (k = 0; k < n_ops; k++) {
            if (p + 5 > n) goto bad_ops;
            if (b[p] == 0) {
                uint32_t so, len;

                if (p + 9 > n) goto bad_ops;
                so = be32(b + p + 1);
                len = be32(b + p + 5);
                if ((uint64_t)so + len > on || w + len > out_size) goto bad_ops;
                memcpy(outb + w, orig + so, len);
                w += len;
                p += 9;
            } else {
                uint32_t len = be32(b + p + 1);

                if (p + 5 + len > n || w + len > out_size) goto bad_ops;
                memcpy(outb + w, b + p + 5, len);
                w += len;
                p += 5 + len;
            }
        }
        fk_sha1(outb, w, got);
        if (w != out_size || memcmp(got, want_out, 20) != 0) {
            logf_(log, FK_ERROR, "%s: %s rebuilt wrongly (damaged patch)", path, tpath);
            free(outb);
            free(orig);
            goto fail;
        }
        free(orig);
        snprintf(src, sizeof(src), "patch %s", base);
        fk_job_add(&tmpj, df->path, rec, outb, out_size, src);
        if (rec >= 0) {
            logf_(log, FK_INFO, "patch %s: %s record %d (%u bytes) rebuilt from the disc", path, df->path, rec, out_size);
        } else {
            logf_(log, FK_INFO, "patch %s: %s (%u bytes) rebuilt from the disc", path, df->path, out_size);
        }
        continue;
    bad_ops:
        free(outb);
        free(orig);
        goto bad;
    }
    /* all entries good: only now they join the job (a damaged patch adds nothing) */
    for (i = 0; i < (uint32_t)tmpj.n; i++) {
        fk_job_add(j, tmpj.r[i].path, tmpj.r[i].record, tmpj.r[i].data, tmpj.r[i].size, tmpj.r[i].source);
    }
    free(tmpj.r);
    free(b);
    return 1;
bad:
    logf_(log, FK_ERROR, "%s: damaged patch", path);
fail:
    fk_job_clear(&tmpj);
    free(b);
    return 0;
}

/* ---- writing the patched copy ------------------------------------------------------------------------------------------- */

typedef struct Span {
    uint64_t off;
    const uint8_t* data;
    size_t n;   /* bytes of data */
    size_t len; /* bytes the span covers (zero-filled past n) */
} Span;

static int cmp_span(const void* a, const void* b)
{
    const Span* x = (const Span*)a;
    const Span* y = (const Span*)b;

    return x->off < y->off ? -1 : (x->off > y->off ? 1 : 0);
}

int fk_write_patched(FkDisc* d, const FkJob* j, const char* disc_path, const char* out_path, FkProgress* pr, const FkLog* log)
{
    {
        char why[400];

        if (fk_job_newmissions(j, why, sizeof(why)) > 0) {
            logf_(log, FK_ERROR, "no image written: %s", why);
            return 0;
        }
    }
    Span* sp;
    int ns = 0, i;
    uint8_t* fst;
    uint64_t free_lo, free_hi = FK_DISC_SIZE, pos;
    FILE* o;
    uint8_t* chunk;
    const size_t CH = 4 << 20;
    char tmp[1100];
    int64_t avail;

    if (j->n == 0) {
        logf_(log, FK_ERROR, "nothing to replace");
        return 0;
    }
    for (i = 0; i < j->n; i++) {
        if (fk_is_modonly(j->r[i].path)) {
            char why[400];

            fk_modonly_refusal(j->r[i].path, why, sizeof(why));
            logf_(log, FK_ERROR, "no image written: %s", why);
            return 0;
        }
    }
    if (str_ieq(out_path, disc_path) || fk_same_file(out_path, disc_path)) {
        logf_(log, FK_ERROR, "the output must be a new file, never the disc image itself (%s)", out_path);
        return 0;
    }
    if (strlen(out_path) + 9 >= sizeof(tmp)) {
        logf_(log, FK_ERROR, "the output path is too long");
        return 0;
    }
    snprintf(tmp, sizeof(tmp), "%s.partial", out_path);
    avail = fk_free_space(out_path);
    if (avail >= 0 && (uint64_t)avail < d->size + (64u << 20)) {
        logf_(log, FK_ERROR, "not enough free space for %s: %.2f GB free, the image needs %.2f GB", out_path, (double)avail / 1e9,
              (double)d->size / 1e9);
        return 0;
    }
    sp = (Span*)calloc((size_t)j->n + 2, sizeof(Span));
    fst = (uint8_t*)malloc(d->fst_size);
    memcpy(fst, d->fst, d->fst_size);
    /* free area: after the system files (boot, bi2, apploader, main.dol, FST), before the lowest file */
    free_lo = (uint64_t)d->fst_off + be32(d->boot + 0x42C); /* the FST's maximum size */
    {
        /* never below the end of main.dol (its sections from the header) */
        uint8_t hdr[0x100];
        uint64_t dol_end = d->dol_off;
        int k;

        if (fk_disc_read(d, d->dol_off, hdr, sizeof(hdr))) {
            for (k = 0; k < 18; k++) {
                uint64_t e = (uint64_t)d->dol_off + be32(hdr + k * 4) + be32(hdr + 0x90 + k * 4);

                if (e > dol_end) {
                    dol_end = e;
                }
            }
        }
        if (dol_end > free_lo) {
            free_lo = dol_end;
        }
    }
    for (i = 0; i < d->n_files; i++) {
        if (d->files[i].off < free_hi) {
            free_hi = d->files[i].off;
        }
    }
    free_lo = (free_lo + 0x7FFF) & ~0x7FFFull;
    for (i = 0; i < j->n; i++) {
        const FkRepl* r = &j->r[i];
        const FkDiscFile* df = fk_disc_find(d, r->path);
        uint8_t* e;
        char why[300];

        if (df == NULL || !fk_repl_check(d, r->path, r->record, r->size, why, sizeof(why))) {
            logf_(log, FK_ERROR, "%s", df == NULL ? "a replacement names a file the disc does not have" : why);
            free(sp);
            free(fst);
            return 0;
        }
        e = df->entry >= 0 ? fst + (size_t)df->entry * 12 : NULL; /* NULL: main.dol, not in the file table */
        if (r->record >= 0) {
            uint32_t st = fk_record_stride(df->path);

            sp[ns].off = df->off + (uint64_t)r->record * st;
            sp[ns].data = r->data;
            sp[ns].n = r->size;
            sp[ns].len = st;
            ns++;
            logf_(log, FK_INFO, "%s record %d: %zu bytes at 0x%llX (in place, zero-filled to 0x%X)", df->path, r->record, r->size,
                  (unsigned long long)sp[ns - 1].off, st);
            continue;
        }
        if (r->size <= df->size) {
            sp[ns].off = df->off;
            sp[ns].data = r->data;
            sp[ns].n = r->size;
            sp[ns].len = df->size;
            ns++;
            if (e != NULL) {
                wbe32(e + 8, (uint32_t)r->size);
            }
            logf_(log, FK_INFO, "%s: %zu bytes in place (was %u)", df->path, r->size, df->size);
        } else {
            if (e == NULL) {
                logf_(log, FK_ERROR, "%s cannot grow", df->path);
                free(sp);
                free(fst);
                return 0;
            }
            if (free_lo + r->size > free_hi) {
                logf_(log, FK_ERROR, "%s: %zu bytes do not fit the free area of the disc (%llu bytes left)", df->path, r->size,
                      (unsigned long long)(free_hi > free_lo ? free_hi - free_lo : 0));
                free(sp);
                free(fst);
                return 0;
            }
            sp[ns].off = free_lo;
            sp[ns].data = r->data;
            sp[ns].n = r->size;
            sp[ns].len = r->size;
            ns++;
            wbe32(e + 4, (uint32_t)free_lo);
            wbe32(e + 8, (uint32_t)r->size);
            logf_(log, FK_INFO, "%s: %zu bytes (was %u) moved to 0x%llX", df->path, r->size, df->size, (unsigned long long)free_lo);
            free_lo = (free_lo + r->size + 0x7FFF) & ~0x7FFFull;
        }
    }
    sp[ns].off = d->fst_off;
    sp[ns].data = fst;
    sp[ns].n = d->fst_size;
    sp[ns].len = d->fst_size;
    ns++;
    qsort(sp, (size_t)ns, sizeof(Span), cmp_span);
    for (i = 0; i + 1 < ns; i++) {
        if (sp[i].off + sp[i].len > sp[i + 1].off) {
            logf_(log, FK_ERROR, "two replacements overlap at 0x%llX", (unsigned long long)sp[i + 1].off);
            free(sp);
            free(fst);
            return 0;
        }
    }
    o = fk_fopen(tmp, "wb");
    if (o == NULL) {
        logf_(log, FK_ERROR, "cannot create %s", tmp);
        free(sp);
        free(fst);
        return 0;
    }
    chunk = (uint8_t*)malloc(CH);
    for (pos = 0; pos < d->size; pos += CH) {
        size_t n = (size_t)(d->size - pos < CH ? d->size - pos : CH);
        int k;
        const char* fail = NULL;

        if (!progress(pr, pos, d->size)) {
            fail = "cancelled: no image written";
        } else if (!fk_disc_read(d, pos, chunk, n)) {
            fail = "read error";
        }
        if (fail == NULL) {
            for (k = 0; k < ns; k++) {
                uint64_t a = sp[k].off > pos ? sp[k].off : pos, b = sp[k].off + sp[k].len < pos + n ? sp[k].off + sp[k].len : pos + n;
                uint64_t q;

                for (q = a; q < b; q++) {
                    uint64_t r = q - sp[k].off;

                    chunk[q - pos] = r < sp[k].n ? sp[k].data[r] : 0;
                }
            }
            if (fwrite(chunk, 1, n, o) != n) {
                fail = "write error (disk full?)";
            }
        }
        if (fail != NULL) {
            if (strncmp(fail, "cancelled", 9) == 0) {
                logf_(log, FK_WARN, "%s", fail);
            } else {
                logf_(log, FK_ERROR, "%s at 0x%llX", fail, (unsigned long long)pos);
            }
            fclose(o);
            fk_remove(tmp);
            free(chunk);
            free(sp);
            free(fst);
            return 0;
        }
    }
    free(chunk);
    free(sp);
    free(fst);
    if (fclose(o) != 0) {
        logf_(log, FK_ERROR, "write error (disk full?) closing %s", tmp);
        fk_remove(tmp);
        return 0;
    }
    if (!fk_rename_replace(tmp, out_path)) {
        logf_(log, FK_ERROR, "cannot rename %s to %s", tmp, out_path);
        fk_remove(tmp);
        return 0;
    }
    progress(pr, d->size, d->size);
    logf_(log, FK_INFO, "wrote %s", out_path);
    return 1;
}

/* ---- files for the mod-folder output (fk_mod.c) -------------------------------------------------------------------------- */

FILE* fk_file_open(const char* path, const char* mode)
{
    return fk_fopen(path, mode);
}

void fk_make_dirs(const char* path)
{
    char t[1024];
    size_t i, n;

    snprintf(t, sizeof(t), "%s", path);
    n = strlen(t);
    for (i = 1; i <= n; i++) {
        if (t[i] == '/' || t[i] == '\\' || t[i] == '\0') {
            char c = t[i];

            t[i] = '\0';
            if (!(i == 2 && t[1] == ':')) {
                fk_mkdir(t);
            }
            t[i] = c;
        }
    }
}

/* ---- verify ------------------------------------------------------------------------------------------------------------- */

static int file_sha(FkDisc* d, uint32_t off, uint32_t size, char hex[41])
{
    Sha1 s;
    uint8_t* b = (uint8_t*)malloc(1 << 20);
    uint32_t done = 0;
    uint8_t o[20];

    sha1_init(&s);
    while (done < size) {
        uint32_t n = size - done < (1u << 20) ? size - done : (1u << 20);

        if (!fk_disc_read(d, (uint64_t)off + done, b, n)) {
            free(b);
            return 0;
        }
        sha1_add(&s, b, n);
        done += n;
    }
    free(b);
    sha1_end(&s, o);
    to_hex(o, hex);
    return 1;
}

int fk_verify(FkDisc* a, FkDisc* b, int* changed_out, FkProgress* pr, const FkLog* log)
{
    int i, same = 0, changed = 0, bad = 0;
    uint64_t total = 0, done = 0;

    for (i = 0; i < a->n_files; i++) {
        total += a->files[i].size;
    }
    if (a->n_files != b->n_files || memcmp(a->boot, b->boot, 0x440) != 0 || a->size != b->size) {
        logf_(log, FK_ERROR, "boot block, size or file count differ (%d vs %d files)", a->n_files, b->n_files);
        bad++;
    }
    for (i = 0; i < a->n_files && i < b->n_files; i++) {
        FkDiscFile* x = &a->files[i];
        FkDiscFile* y = &b->files[i];
        char h1[41], h2[41];

        if (!progress(pr, done, total)) {
            logf_(log, FK_WARN, "cancelled after %d of %d files", i, a->n_files);
            return 0;
        }
        done += x->size;
        if (strcmp(x->path, y->path) != 0) {
            logf_(log, FK_ERROR, "file %d: %s vs %s", i, x->path, y->path);
            bad++;
            continue;
        }
        if (y->off % 4 != 0 || (uint64_t)y->off + y->size > b->size) {
            logf_(log, FK_ERROR, "%s: bad place 0x%X + %u", y->path, y->off, y->size);
            bad++;
        }
        if (!file_sha(a, x->off, x->size, h1) || !file_sha(b, y->off, y->size, h2)) {
            logf_(log, FK_ERROR, "%s: read error", x->path);
            bad++;
            continue;
        }
        if (x->size == y->size && strcmp(h1, h2) == 0) {
            same++;
        } else {
            changed++;
            logf_(log, FK_INFO, "changed: %-28s %9u -> %9u bytes at 0x%08X%s  sha1 %s", y->path, x->size, y->size, y->off,
                  x->off != y->off ? " (moved)" : "", h2);
            if (fk_record_stride(y->path) != 0 && x->size == y->size) {
                uint32_t st = fk_record_stride(y->path), r;
                uint8_t* p = (uint8_t*)malloc(st);
                uint8_t* q = (uint8_t*)malloc(st);

                for (r = 0; r < x->size / st; r++) {
                    fk_disc_read(a, x->off + (uint64_t)r * st, p, st);
                    fk_disc_read(b, y->off + (uint64_t)r * st, q, st);
                    if (memcmp(p, q, st) != 0) {
                        logf_(log, FK_INFO, "         record %u differs", r);
                    }
                }
                free(p);
                free(q);
            }
        }
    }
    /* main.dol (not in the file table) */
    if (a->dol_size != 0 || b->dol_size != 0) {
        if (a->dol_size != b->dol_size || strcmp(a->dol_sha1, b->dol_sha1) != 0) {
            uint8_t* p = (uint8_t*)malloc((size_t)a->dol_size + 1);
            uint8_t* q = (uint8_t*)malloc((size_t)b->dol_size + 1);
            uint32_t k, n = a->dol_size < b->dol_size ? a->dol_size : b->dol_size, diff = 0, runs = 0;

            if (p != NULL && q != NULL && fk_disc_read(a, a->dol_off, p, a->dol_size) && fk_disc_read(b, b->dol_off, q, b->dol_size)) {
                for (k = 0; k < n; k++) {
                    if (p[k] != q[k]) {
                        diff++;
                        runs += k == 0 || p[k - 1] == q[k - 1];
                    }
                }
            }
            changed++;
            logf_(log, FK_INFO, "changed: %-28s %9u -> %9u bytes at 0x%08X  sha1 %s (%u bytes differ in %u places)", FK_DOL_PATH, a->dol_size,
                  b->dol_size, b->dol_off, b->dol_sha1, diff, runs);
            if (a->dol_off != b->dol_off || a->dol_size != b->dol_size) {
                logf_(log, FK_ERROR, "%s moved or changed size", FK_DOL_PATH);
                bad++;
            }
            free(p);
            free(q);
        }
    }
    /* files must not overlap */
    for (i = 0; i < b->n_files; i++) {
        int k;

        for (k = i + 1; k < b->n_files; k++) {
            FkDiscFile* x = &b->files[i];
            FkDiscFile* y = &b->files[k];

            if (x->size && y->size && x->off < y->off + y->size && y->off < x->off + x->size) {
                logf_(log, FK_ERROR, "overlap: %s and %s", x->path, y->path);
                bad++;
            }
        }
    }
    progress(pr, total, total);
    logf_(log, bad == 0 ? FK_INFO : FK_ERROR, "verify: %d files identical, %d changed, %d problems", same, changed, bad);
    if (changed_out != NULL) {
        *changed_out = changed;
    }
    return bad == 0;
}
