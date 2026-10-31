/*
 * fkd: the database (one main.dol, its original and the edits), values, the text bank and the output (fkd.h, DATA.md).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fkd.h"

#include "fke_patch.h" /* the cut-scene area that the code patch puts at the end of the text region */

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "isotool/fk_iso.h" /* fk_sha1_hex */

/* ---- buffers and diagnostics -------------------------------------------------------------------------------------------- */

void fkd_buf_free(FkdBuf* b)
{
    free(b->p);
    b->p = NULL;
    b->n = b->cap = 0;
}

static void buf_reserve(FkdBuf* b, size_t more)
{
    if (b->n + more + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 256;

        while (c < b->n + more + 1) {
            c *= 2;
        }
        b->p = (char*)realloc(b->p, c);
        if (b->p == NULL) {
            abort();
        }
        b->cap = c;
    }
}

void fkd_buf_puts(FkdBuf* b, const char* s)
{
    size_t l = strlen(s);

    buf_reserve(b, l);
    memcpy(b->p + b->n, s, l);
    b->n += l;
    b->p[b->n] = '\0';
}

void fkd_buf_printf(FkdBuf* b, const char* fmt, ...)
{
    va_list ap;
    int need;

    va_start(ap, fmt);
    need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (need <= 0) {
        buf_reserve(b, 0);
        return;
    }
    buf_reserve(b, (size_t)need);
    va_start(ap, fmt);
    vsnprintf(b->p + b->n, (size_t)need + 1, fmt, ap);
    va_end(ap);
    b->n += (size_t)need;
}

static void buf_putc(FkdBuf* b, char c)
{
    buf_reserve(b, 1);
    b->p[b->n++] = c;
    b->p[b->n] = '\0';
}

void fkd_diag_free(FkdDiag* d)
{
    free(d->v);
    memset(d, 0, sizeof(*d));
}

void fkd_diag(FkdDiag* d, int level, int line, const char* fmt, ...)
{
    va_list ap;
    FkdMsg* m;

    if (d == NULL) {
        return;
    }
    if (d->n == d->cap) {
        d->cap = d->cap ? d->cap * 2 : 32;
        d->v = (FkdMsg*)realloc(d->v, (size_t)d->cap * sizeof(FkdMsg));
        if (d->v == NULL) {
            abort();
        }
    }
    m = &d->v[d->n++];
    m->line = line;
    m->level = level;
    va_start(ap, fmt);
    vsnprintf(m->text, sizeof(m->text), fmt, ap);
    va_end(ap);
    if (level >= 2) {
        d->errors++;
    } else if (level == 1) {
        d->warnings++;
    }
}

/* ---- the DOL ------------------------------------------------------------------------------------------------------------- */

static uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint16_t be16(const uint8_t* p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static void wbe32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void wbe16(uint8_t* p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

/* The section table of the USA main.dol (offsets, load addresses, sizes; then bss address, bss size, entry point). */
static const uint32_t k_dol_header[57] = {
    0x100, 0x2620, 0, 0, 0, 0, 0, 0xE7760, 0xE79C0, 0xE7CE0, 0xE7D00, 0xE7D20, 0x17E540, 0x18B280, 0x18B6E0, 0, 0, 0,
    0x80003100, 0x80005BA0, 0, 0, 0, 0, 0, 0x80005620, 0x80005880, 0x800EACE0, 0x800EAD00, 0x800EAD20, 0x80181540, 0x802845E0, 0x80285140, 0, 0, 0,
    0x2520, 0xE5140, 0, 0, 0, 0, 0, 0x260, 0x320, 0x20, 0x20, 0x96820, 0xCD40, 0x460, 0xB20, 0, 0, 0,
    0x8018E280, 0xF79F8, 0x80003140,
};

static long dol_off(const uint8_t* dol, size_t size, uint32_t addr, size_t len)
{
    int i;

    for (i = 0; i < 18; i++) {
        uint32_t off = be32(dol + i * 4), a = be32(dol + 0x48 + i * 4), s = be32(dol + 0x90 + i * 4);

        if (s != 0 && addr >= a && (uint64_t)addr + len <= (uint64_t)a + s && (size_t)off + (addr - a) + len <= size) {
            return (long)(off + (addr - a));
        }
    }
    return -1;
}

typedef struct Msg {
    uint16_t* c; /* codes, bit 15 cleared */
    int n;
} Msg;

struct FkdDb {
    uint8_t* orig;
    uint8_t* cur;
    size_t size;
    int retail;
    Msg omsg[FKD_TEXT_MESSAGES];
    Msg nmsg[FKD_TEXT_MESSAGES]; /* edited text; c == NULL: unchanged */
    uint32_t ostart[FKD_TEXT_MESSAGES]; /* where each original message starts in the blob (u16 units) */
    int oshared;                        /* the original layout has messages that overlap (then nothing is edited in place) */
    uint32_t oend;                      /* end of the original text (u16 units past the last code of any message) */
    uint32_t limit;                     /* u16 units the text may use from the start of the region: all of it, or up to the cut-scene
                                           area of the "More cut-scene numbers" patch (fke_patch.h) */
    uint16_t nl, half_base, full_base; /* the newline glyph, the half-width (with 0x2000) and full-width ASCII bases */
    int arena_batch;                   /* fkd_arena_batch: the camera mask check waits for the end of an edits file */
    /* unit-table monsters set to a new monster's id (fkd_is_wide_id): main.dol's byte cannot hold them, so they are kept here (the
     * byte keeps the disc's value) and only a mod folder carries them (fkd_wide_*) */
    struct FkdWide {
        uint32_t addr;
        const FkdTable* t;
        int row;
        const FkdField* f;
        int32_t v;
    } * wide;
    int nwide, capwide;
};

/* the unit tables' monsters and a debug duel's arena: members whose mod-folder values do not fit the disc */
static int wide_field(const FkdField* f)
{
    return f != NULL && ((f->en == FKD_EN_MONSTER && f->width == 1) || strcmp(f->key, "scene_arg") == 0);
}

int fkd_is_wide_id(const FkdField* f, int64_t v)
{
    if (f != NULL && strcmp(f->key, "scene_arg") == 0) {
        return v >= FKD_ARENA_MOD_FIRST && v <= FKD_ARENA_MOD_LAST; /* a mod's arena */
    }
    return f != NULL && f->en == FKD_EN_MONSTER && f->width == 1 && v >= FKD_NEWMON_FIRST && v <= FKD_NEWMON_LAST && v != 0xFF && v != 439 &&
           v != 530 && v != 531;
}

static int wide_find(const FkdDb* db, uint32_t addr)
{
    int i;

    for (i = 0; i < db->nwide; i++) {
        if (db->wide[i].addr == addr) {
            return i;
        }
    }
    return -1;
}

static void wide_drop(FkdDb* db, uint32_t addr)
{
    int i = wide_find(db, addr);

    if (i >= 0) {
        db->wide[i] = db->wide[--db->nwide];
    }
}

int fkd_wide_count(const FkdDb* db)
{
    return db != NULL ? db->nwide : 0;
}

int fkd_wide_at(const FkdDb* db, int i, const FkdTable** t, int* row, const FkdField** f, int32_t* v)
{
    if (db == NULL || i < 0 || i >= db->nwide) {
        return 0;
    }
    *t = db->wide[i].t;
    *row = db->wide[i].row;
    *f = db->wide[i].f;
    *v = db->wide[i].v;
    return 1;
}

static int layout_ok(const uint8_t* dol, size_t size)
{
    int i;

    if (size != FKD_DOL_SIZE) {
        return 0;
    }
    for (i = 0; i < 57; i++) {
        if (be32(dol + i * 4) != k_dol_header[i]) {
            return 0;
        }
    }
    return 1;
}

/* Decodes the bank of a DOL. Returns 1, or 0 and the reason. */
static int decode_bank(const uint8_t* dol, size_t size, Msg* out, uint32_t* starts, char* why, size_t why_size)
{
    long io = dol_off(dol, size, FKD_TEXT_INDEX_ADDR, 4u * FKD_TEXT_MESSAGES);
    long bo = dol_off(dol, size, FKD_TEXT_BLOB_ADDR, 2u * FKD_TEXT_BLOB_UNITS);
    int m;

    if (io < 0 || bo < 0) {
        snprintf(why, why_size, "the text bank is not inside main.dol's sections");
        return 0;
    }
    for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
        uint32_t p = be32(dol + io + 4 * m), k;
        int n = 0;

        for (k = p;; k++) {
            uint16_t u;

            if (k >= FKD_TEXT_BLOB_UNITS) {
                snprintf(why, why_size, "message %d runs past the end of the text region", m);
                return 0;
            }
            u = be16(dol + bo + 2 * k);
            if (u & 0x4000) {
                snprintf(why, why_size, "message %d uses a reference node (not written by this tool, not in the retail game)", m);
                return 0;
            }
            n++;
            if (u & 0x8000) {
                break;
            }
            if (n > 4096) {
                snprintf(why, why_size, "message %d has no end", m);
                return 0;
            }
        }
        out[m].n = n;
        if (starts != NULL) {
            starts[m] = p;
        }
        out[m].c = (uint16_t*)malloc((size_t)n * sizeof(uint16_t));
        if (out[m].c == NULL) {
            abort();
        }
        for (k = 0; k < (uint32_t)n; k++) {
            out[m].c[k] = (uint16_t)(be16(dol + bo + 2 * (p + k)) & 0x3FFF);
        }
    }
    return 1;
}

static void free_msgs(Msg* v)
{
    int m;

    for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
        free(v[m].c);
        v[m].c = NULL;
        v[m].n = 0;
    }
}

FkdDb* fkd_db_open(const uint8_t* dol, size_t size, char* err, size_t err_size)
{
    FkdDb* db;
    char hex[41];

    if (size < 0x100 || !layout_ok(dol, size)) {
        snprintf(err, err_size, "this main.dol does not have the section layout of Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4)");
        return NULL;
    }
    db = (FkdDb*)calloc(1, sizeof(*db));
    if (db == NULL) {
        abort();
    }
    db->size = size;
    db->orig = (uint8_t*)malloc(size);
    db->cur = (uint8_t*)malloc(size);
    if (db->orig == NULL || db->cur == NULL) {
        abort();
    }
    memcpy(db->orig, dol, size);
    memcpy(db->cur, dol, size);
    fk_sha1_hex(dol, size, hex);
    db->retail = strcmp(hex, FK_DOL_SHA1) == 0;
    if (!decode_bank(dol, size, db->omsg, db->ostart, err, err_size)) {
        fkd_db_free(db);
        return NULL;
    }
    if (db->omsg[0].n < 1 || db->omsg[2].n < 95 || db->omsg[3].n < 95) {
        snprintf(err, err_size, "the control messages 0 to 3 of the text bank are not as the game needs them");
        fkd_db_free(db);
        return NULL;
    }
    {
        /* does any message overlap another one (a bank written with sharing)? */
        uint32_t* end_at = (uint32_t*)calloc(FKD_TEXT_BLOB_UNITS, sizeof(uint32_t));
        int m;

        if (end_at == NULL) {
            abort();
        }
        for (m = 0; m < FKD_TEXT_MESSAGES && !db->oshared; m++) {
            uint32_t k;

            for (k = db->ostart[m]; k < db->ostart[m] + (uint32_t)db->omsg[m].n; k++) {
                if (end_at[k] != 0) {
                    db->oshared = 1;
                    break;
                }
                end_at[k] = 1;
            }
        }
        free(end_at);
    }
    {
        /* the end of the text, and the cut-scene area of the code patch that may follow it (EVENTS.md "More cut-scene numbers") */
        FkePatch ep;
        int m;

        for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
            if (db->ostart[m] + (uint32_t)db->omsg[m].n > db->oend) {
                db->oend = db->ostart[m] + (uint32_t)db->omsg[m].n;
            }
        }
        db->limit = FKD_TEXT_BLOB_UNITS;
        if (fke_patch_read(dol, size, &ep) == 1 && ep.area > FKD_TEXT_BLOB_ADDR && ep.area <= FKD_TEXT_BLOB_ADDR + 2u * FKD_TEXT_BLOB_UNITS) {
            db->limit = (ep.area - FKD_TEXT_BLOB_ADDR) / 2u;
        }
    }
    db->nl = (uint16_t)(db->omsg[0].c[0] & 0x1FFF);
    db->half_base = (uint16_t)((db->omsg[2].c[0] & 0x1FFF) | 0x2000);
    db->full_base = (uint16_t)(db->omsg[3].c[0] & 0x1FFF);
    return db;
}

void fkd_db_free(FkdDb* db)
{
    if (db == NULL) {
        return;
    }
    free_msgs(db->omsg);
    free_msgs(db->nmsg);
    free(db->orig);
    free(db->cur);
    free(db->wide);
    free(db);
}

int fkd_db_retail(const FkdDb* db)
{
    return db->retail;
}

const uint8_t* fkd_db_orig(const FkdDb* db, size_t* size)
{
    *size = db->size;
    return db->orig;
}

const uint8_t* fkd_db_at(const FkdDb* db, uint32_t addr, size_t len)
{
    long o = dol_off(db->orig, db->size, addr, len);

    return o < 0 ? NULL : db->orig + o;
}

const uint8_t* fkd_db_cur_at(const FkdDb* db, uint32_t addr, size_t len)
{
    long o = dol_off(db->orig, db->size, addr, len);

    return o < 0 ? NULL : db->cur + o;
}

/* ---- values --------------------------------------------------------------------------------------------------------------- */

static uint8_t* field_ptr(const FkdDb* db, const uint8_t* dol, const FkdTable* t, int row, const FkdField* f)
{
    long o = dol_off(db->orig, db->size, fkd_field_addr(t, row, f), f->width);

    return o < 0 ? NULL : (uint8_t*)dol + o;
}

static int32_t read_value(const uint8_t* p, const FkdField* f)
{
    uint32_t raw = f->width == 4 ? be32(p) : (f->width == 2 ? be16(p) : p[0]);
    uint32_t mask = f->bits >= 32 ? 0xFFFFFFFFu : ((1u << f->bits) - 1u);
    uint32_t v = (raw >> f->shift) & mask;

    if (f->sgn && f->bits < 32 && (v & (1u << (f->bits - 1)))) {
        return (int32_t)(v | ~mask);
    }
    return (int32_t)v;
}

static void write_value(uint8_t* p, const FkdField* f, int32_t value)
{
    uint32_t raw, mask;

    if (f->width == 4) {
        wbe32(p, (uint32_t)value); /* 4-byte members are whole words */
        return;
    }
    raw = f->width == 2 ? be16(p) : p[0];
    mask = ((1u << f->bits) - 1u) << f->shift;
    raw = (raw & ~mask) | (((uint32_t)value << f->shift) & mask);
    if (f->width == 2) {
        wbe16(p, (uint16_t)raw);
    } else {
        p[0] = (uint8_t)raw;
    }
}

int32_t fkd_get(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int orig)
{
    const uint8_t* p;

    if (f->width == 0 || !fkd_row_exists(t, row)) {
        return 0;
    }
    if (!orig && db->nwide > 0 && wide_field(f)) {
        int i = wide_find(db, fkd_field_addr(t, row, f));

        if (i >= 0) {
            return db->wide[i].v;
        }
    }
    p = field_ptr(db, orig ? db->orig : db->cur, t, row, f);
    return p != NULL ? read_value(p, f) : 0;
}

static float bits_float(uint32_t u)
{
    float v;

    memcpy(&v, &u, 4);
    return v;
}

static uint32_t float_bits(float v)
{
    uint32_t u;

    memcpy(&u, &v, 4);
    return u;
}

static int finite_bits(uint32_t u)
{
    return (u & 0x7F800000u) != 0x7F800000u;
}

int fkd_check(const FkdTable* t, const FkdField* f, int64_t value, char* why, size_t n)
{
    char r[80];

    if (f->width == 0) {
        snprintf(why, n, "%s is a text, not a number", f->key);
        return 0;
    }
    if (t != NULL && t->readonly) {
        snprintf(why, n, "the %s table is read-only", t->key);
        return 0;
    }
    if (f->width == 4) {
        /* raw 32-bit words: any word, but a float member takes only finite numbers */
        if (value < -2147483648LL || value > 0xFFFFFFFFLL) {
            snprintf(why, n, "%s: %lld does not fit in 32 bits", f->key, (long long)value);
            return 0;
        }
        if (f->type == FKD_T_F32 && !finite_bits((uint32_t)value)) {
            snprintf(why, n, "%s: not a finite number", f->key);
            return 0;
        }
        return 1;
    }
    if ((value >= f->min && value <= f->max) || (f->special >= 0 && value == f->special)) {
        return 1;
    }
    if (fkd_is_wide_id(f, value)) {
        return 1; /* a new monster (a mod folder only) */
    }
    fkd_field_range(f, r, sizeof(r));
    if (f->type == FKD_T_HEX) {
        snprintf(why, n, "%s = 0x%llX is out of range (%s)", f->key, (unsigned long long)value, r);
    } else {
        snprintf(why, n, "%s = %lld is out of range (%s)", f->key, (long long)value, r);
    }
    return 0;
}

int fkd_set(FkdDb* db, const FkdTable* t, int row, const FkdField* f, int64_t value, char* why, size_t n)
{
    uint8_t* p;
    int32_t old;

    if (!fkd_row_exists(t, row)) {
        snprintf(why, n, "%s has no row %d", t->key, row);
        return 0;
    }
    if (!fkd_check(t, f, value, why, n)) {
        return 0;
    }
    p = field_ptr(db, db->cur, t, row, f);
    if (p == NULL) {
        snprintf(why, n, "%s is outside main.dol", f->key);
        return 0;
    }
    old = fkd_get(db, t, row, f, 0);
    if (wide_field(f)) {
        uint32_t a = fkd_field_addr(t, row, f);

        wide_drop(db, a);
        if (fkd_is_wide_id(f, value)) {
            if (db->nwide == db->capwide) {
                db->capwide = db->capwide ? db->capwide * 2 : 16;
                db->wide = (struct FkdWide*)realloc(db->wide, sizeof(*db->wide) * (size_t)db->capwide);
            }
            db->wide[db->nwide].addr = a;
            db->wide[db->nwide].t = t;
            db->wide[db->nwide].row = row;
            db->wide[db->nwide].f = f;
            db->wide[db->nwide].v = (int32_t)value;
            db->nwide++;
            write_value(p, f, fkd_get(db, t, row, f, 1)); /* the byte keeps the disc's value */
            return 1;
        }
    }
    write_value(p, f, (int32_t)value);
    if (fkd_is_arena_mask(t, f) && !db->arena_batch && !fkd_arena_masks_check(db, row, why, n)) {
        write_value(p, f, old);
        return 0;
    }
    return 1;
}

/* ---- the battle camera's cursor masks ------------------------------------------------------------------------------------------- */

int fkd_is_arena_mask(const FkdTable* t, const FkdField* f)
{
    return t != NULL && f != NULL && strcmp(t->key, "arena_camera") == 0 && strncmp(f->key, "cursor_mask", 11) == 0;
}

void fkd_arena_batch(FkdDb* db, int on)
{
    db->arena_batch = on;
}

/*
 * At the start of a battle the camera cursor is put on position 3 of row 1 (position 2 in arenas 14, 17 and 18) and stepped a random
 * number of times along the row and across the rows; each step goes on until it reaches a position the arena's masks allow. So the game
 * hangs unless row 1 allows a position 0 to 9, some row allows the start position (when the cursor does not first step along the row),
 * and masks B and C each allow a position 0 to 4 (cursors 1 and 2 start at 0 and step by one over 5 positions). Bits above those are
 * never read.
 */
int fkd_arena_masks_ok(int arena, const uint16_t m[5], char* why, size_t n)
{
    int start = arena == 14 || arena == 17 || arena == 18 ? 2 : 3;

    if ((m[1] & 0x3FF) == 0) {
        snprintf(why, n, "Mask row 1 allows no position 0 to 9");
        return 0;
    }
    if (((m[0] | m[1] | m[2]) & (1u << start)) == 0) {
        snprintf(why, n, "no mask row allows position %d, where the cursor starts", start);
        return 0;
    }
    if ((m[3] & 0x1F) == 0 || (m[4] & 0x1F) == 0) {
        snprintf(why, n, "Mask %s allows no position 0 to 4", (m[3] & 0x1F) == 0 ? "B" : "C");
        return 0;
    }
    return 1;
}

int fkd_arena_masks_check(const FkdDb* db, int arena, char* why, size_t n)
{
    static const char* const keys[5] = { "cursor_mask.0", "cursor_mask.1", "cursor_mask.2", "cursor_mask_b", "cursor_mask_c" };
    const FkdTable* t = fkd_table_find("arena_camera");
    uint16_t cur[5], orig[5];
    char w[160];
    int i;

    if (t == NULL || !fkd_row_exists(t, arena)) {
        return 1;
    }
    for (i = 0; i < 5; i++) {
        int fi = fkd_field_find(t, keys[i]);

        if (fi < 0) {
            return 1;
        }
        cur[i] = (uint16_t)fkd_get(db, t, arena, &t->f[fi], 0);
        orig[i] = (uint16_t)fkd_get(db, t, arena, &t->f[fi], 1);
    }
    if (memcmp(cur, orig, sizeof(cur)) == 0 || fkd_arena_masks_ok(arena, cur, w, sizeof(w))) {
        return 1; /* the disc's own masks (arena 19's are all 0, as on the disc) or masks that work */
    }
    snprintf(why, n, "arena %d: %s, so the battle camera's cursor search would never end and every battle in this arena would hang", arena, w);
    return 0;
}

int fkd_changed(const FkdDb* db, const FkdTable* t, int row, const FkdField* f)
{
    if (!fkd_row_exists(t, row)) {
        return 0;
    }
    if (f->width == 0) {
        int m = fkd_field_message(t, row, f);

        return m >= 0 && fkd_text_changed(db, m);
    }
    return fkd_get(db, t, row, f, 0) != fkd_get(db, t, row, f, 1);
}

void fkd_revert(FkdDb* db, const FkdTable* t, int row, const FkdField* f)
{
    if (f->width == 0) {
        int m = fkd_field_message(t, row, f);

        if (m >= 0) {
            fkd_text_revert(db, m);
        }
        return;
    }
    if (wide_field(f)) {
        wide_drop(db, fkd_field_addr(t, row, f));
    }
    {
        uint8_t* p = field_ptr(db, db->cur, t, row, f);

        if (p != NULL) {
            write_value(p, f, fkd_get(db, t, row, f, 1));
        }
    }
}

int fkd_field_message(const FkdTable* t, int row, const FkdField* f)
{
    int m;

    if (f->width != 0 || row < 0 || row >= t->rows || (f->text_rows != 0 && row >= f->text_rows)) {
        return -1;
    }
    m = f->text_base + row * f->text_mul + f->text_add;
    return m < FKD_TEXT_MESSAGES ? m : -1;
}

void fkd_row_section(const FkdTable* t, int row, char* out, size_t n)
{
    int ids[3], ns = t->nsec > 0 ? t->nsec : t->ndim, k;
    size_t o;

    if (t->ndim == 0) {
        snprintf(out, n, "%s", t->key);
        return;
    }
    fkd_row_ids(t, row, ids);
    snprintf(out, n, "%s", t->section != NULL ? t->section : t->key);
    for (k = 0; k < ns && k < 3; k++) {
        o = strlen(out);
        snprintf(out + o, n - o, ".%d", ids[k]);
    }
}

/* The prefix of a row's member keys ("env.1.light.2."): the table's format with the ids after the section's. */
static void row_prefix(const FkdTable* t, int row, char* out, size_t n)
{
    int ids[3], ns = t->nsec > 0 ? t->nsec : t->ndim;

    out[0] = '\0';
    if (t->prefix == NULL || t->ndim == 0) {
        return;
    }
    fkd_row_ids(t, row, ids);
    switch (t->ndim - ns) {
    case 0: snprintf(out, n, "%s", t->prefix); break;
    case 1: snprintf(out, n, t->prefix, ids[ns]); break;
    default: snprintf(out, n, t->prefix, ids[ns], ids[ns + 1]); break;
    }
}

void fkd_field_key(const FkdTable* t, int row, const FkdField* f, char* out, size_t n)
{
    char pre[64];

    if (t->ndim == 0) {
        snprintf(out, n, "%s.%d", f->key, row + t->first);
    } else {
        row_prefix(t, row, pre, sizeof(pre));
        snprintf(out, n, "%s%s", pre, f->key);
    }
}

static void plain_text(const FkdDb* db, int id, char* out, size_t n)
{
    FkdBuf b = { 0 };
    int wide = 0;
    size_t i, o = 0;

    out[0] = '\0';
    if (id < 0 || id >= FKD_TEXT_MESSAGES || n == 0) {
        return;
    }
    fkd_text_get(db, id, 0, &b, &wide);
    for (i = 0; b.p != NULL && i < b.n && o + 1 < n; i++) {
        out[o++] = b.p[i] == '\n' ? ' ' : b.p[i];
    }
    out[o] = '\0';
    fkd_buf_free(&b);
}

static const char* const k_story_names[3] = { "Yugi", "Seto", "Joey" };
/* the monster classes (MonsterDef.class_id; the class target modes and the -Killer arts use the same numbers) */
static const char* const k_class_names[7] = { "Dragon", "Spirit", "Beast", "Warrior", "Fiend", "Spellcaster", "Machine" };
static const char* const k_time_names[3] = { "time 0", "time 1", "time 2" };
static const char* const k_light_types[16] = { "none", "ambient", "infinite", "point", "point, attenuation", "spot", "spot, attenuation" };

/* "Blue-Eyes White Dragon": a name of the text bank, or "" */
static void unit_name(const FkdDb* db, int marshal, char* out, size_t n)
{
    if (marshal >= 0 && marshal < 0x39) {
        plain_text(db, 0x172 + marshal, out, n);
    } else {
        snprintf(out, n, "no unit");
    }
}

void fkd_row_name(const FkdDb* db, const FkdTable* t, int row, char* out, size_t n)
{
    static const char* const stat_names[3] = { "stat A (ATK/DEF)", "stat B (HP)", "stat C (energy)" };
    int ids[3];
    char u[160];

    fkd_row_ids(t, row, ids);
    if (t->name_text >= 0) {
        plain_text(db, t->name_text + row, out, n);
    } else if (strcmp(t->key, "arena_place") == 0 || strcmp(t->key, "stage_place") == 0) {
        int32_t m = fkd_get(db, t, row, &t->f[0], 0);

        if (m == 9999) {
            snprintf(out, n, "%s %d, place %d: unused", t->section, ids[0], ids[1]);
        } else {
            snprintf(out, n, "%s %d, place %d: model %d", t->section, ids[0], ids[1], (int)m);
        }
    } else if (strcmp(t->key, "arena_fog") == 0 || strcmp(t->key, "stage_fog") == 0) {
        snprintf(out, n, "%s %d, %s", t->section, ids[0], k_time_names[ids[1] % 3]);
    } else if (strcmp(t->key, "arena_light") == 0 || strcmp(t->key, "stage_light") == 0) {
        int32_t fl = fkd_get(db, t, row, &t->f[0], 0);
        const char* ty = k_light_types[(fl >> 4) & 0xF];

        if (strcmp(t->key, "stage_light") == 0) {
            ty = ids[2] == 0 ? "ambient (map)" : (ids[2] == 1 ? "infinite (map)" : (ids[2] == 2 ? "point (map)" : "not used on the map"));
        }
        snprintf(out, n, "%s %d, %s, light %d: %s", t->section, ids[0], k_time_names[ids[1] % 3], ids[2], ty != NULL ? ty : "?");
    } else if (strcmp(t->key, "arena_camera") == 0) {
        snprintf(out, n, "arena %d", ids[0]);
    } else if (strcmp(t->key, "mission") == 0) {
        snprintf(out, n, "%s, mission %d: stage %d", k_story_names[ids[0] % 3], ids[1], (int)fkd_get(db, t, row, &t->f[0], 0));
    } else if (strcmp(t->key, "enemy") == 0) {
        unit_name(db, fkd_get(db, t, row, &t->f[1], 0), u, sizeof(u));
        snprintf(out, n, "%s, mission %d, enemy unit %d: %s", k_story_names[ids[0] % 3], ids[1], ids[2], u);
    } else if (strcmp(t->key, "start_unit") == 0) {
        unit_name(db, fkd_get(db, t, row, &t->f[1], 0), u, sizeof(u));
        snprintf(out, n, "%s, unit %d: %s", k_story_names[ids[0] % 3], ids[1], u);
    } else if (strcmp(t->key, "debug_duel") == 0) {
        unit_name(db, fkd_get(db, t, row, &t->f[3], 0), u, sizeof(u));
        snprintf(out, n, "set %d, duel %d: %s", ids[0], ids[1], u);
    } else if (strcmp(t->key, "mission_count") == 0) {
        snprintf(out, n, "%s", k_story_names[row % 3]);
    } else if (strcmp(t->key, "growth") == 0) {
        int g = row % 20;

        snprintf(out, n, "class %d, levels %d-%d", row / 20, g * 5 + 1, g * 5 + 5);
    } else if (strcmp(t->key, "exp") == 0) {
        snprintf(out, n, "level %d", row + 1);
    } else if (strcmp(t->key, "marshal_growth") == 0) {
        snprintf(out, n, "class %d", row);
    } else if (strcmp(t->key, "affinity") == 0) {
        snprintf(out, n, "%s, value %d", stat_names[(row / 11) % 3], row % 11);
    } else if (strcmp(t->key, "affinity_thresholds") == 0) {
        snprintf(out, n, "bucket %d", row);
    } else {
        snprintf(out, n, "%d", row);
    }
}

void fkd_value_name(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int32_t v, char* out, size_t n)
{
    int is_skill = t != NULL && strcmp(t->key, "skill") == 0;
    int cat = -1, eff = -1, k;

    if (is_skill && (k = fkd_field_find(t, "category")) >= 0) {
        cat = (int)fkd_get(db, t, row, &t->f[k], 0);
    }
    if (is_skill && (k = fkd_field_find(t, "effect")) >= 0) {
        eff = (int)fkd_get(db, t, row, &t->f[k], 0);
    }
    out[0] = '\0';
    if (is_skill && f->en == FKD_EN_TARGET_MODE && cat == 0) {
        /* a permanent card: who may equip it */
        if (v == 0) {
            snprintf(out, n, "equip: any monster");
        } else if (v >= 1 && v <= 7) {
            snprintf(out, n, "equip: %s only", k_class_names[v - 1]);
        } else if (v == 8) {
            snprintf(out, n, "equip: Spirit or Warrior");
        } else if (v == 9) {
            snprintf(out, n, "equip: the Harpie Ladies");
        } else if (v == 10) {
            snprintf(out, n, "equip: Basic Insect");
        } else if (v == 11) {
            snprintf(out, n, "equip: Kuriboh");
        }
        return;
    }
    if (is_skill && f->en == FKD_EN_SUB_EFFECT) {
        if (cat == 0) {
            static const char* const s[5] = { "a status on hit", "certain critical hits against class value 2", "enables a special attack",
                                               "attacks cannot be dodged", "+1 energy, +10 luck" };

            if (v >= 0 && v <= 4) {
                snprintf(out, n, "%s", s[v]);
            }
        } else if (eff == 0) {
            snprintf(out, n, "%s", v ? "also cures every status" : "heal only");
        } else if ((eff == 2 || eff == 4) && v == 0) {
            snprintf(out, n, "adds a status (value 2)");
        } else if (eff == 2 && v == 6) {
            snprintf(out, n, "drains energy (value 2)");
        } else if (eff == 4 && v == 5) {
            snprintf(out, n, "takes the allies' HP into the boost");
        } else if (eff == 4 && v == 6) {
            snprintf(out, n, "adds energy (value 2)");
        } else if (eff == 1 || eff == 3 || eff == 5 || eff == 6 || eff == 7) {
            snprintf(out, n, "not read");
        }
        return;
    }
    fkd_enum_name(db, f->en, v, out, n);
}

void fkd_enum_name(const FkdDb* db, int en, int32_t v, char* out, size_t n)
{
    out[0] = '\0';
    switch (en) {
    case FKD_EN_FX_MODULE:
        if (v == 0xFFF) {
            snprintf(out, n, "none");
        } else {
            snprintf(out, n, "z%03d", (int)v);
        }
        break;
    case FKD_EN_CARD_NUMBER:
        if (v == 9999) {
            snprintf(out, n, "none");
        }
        break;
    case FKD_EN_FLAG:
        snprintf(out, n, "%s", v ? "yes" : "no");
        break;
    case FKD_EN_TRAIT_KIND:
        if (v >= 0 && 0x7FE + v <= 0x818) {
            char t[200];

            plain_text(db, 0x7FE + v, t, sizeof(t));
            snprintf(out, n, "%s", t);
        }
        break;
    case FKD_EN_PAS_KIND:
        if (v == 0) {
            snprintf(out, n, "a status on hit");
        } else if (v >= 1 && v <= 7) {
            snprintf(out, n, "+value attack against %s", k_class_names[v - 1]);
        } else if (v == 8) {
            snprintf(out, n, "raises the target's initiative value");
        } else if (v == 9) {
            snprintf(out, n, "may drain energy");
        } else if (v == 10) {
            snprintf(out, n, "attacks cannot be dodged");
        }
        break;
    case FKD_EN_TARGET_MODE:
        if (v >= 0 && v <= 5) {
            static const char* const m[6] = { "one own monster", "all own monsters", "the user", "one enemy", "all enemies", "everyone" };

            snprintf(out, n, "%s", m[v]);
        } else if (v >= 6 && v <= 12) {
            snprintf(out, n, "every %s (both sides)", k_class_names[v - 6]);
        } else if (v == 13) {
            snprintf(out, n, "every Night Adept (both sides)");
        }
        break;
    case FKD_EN_SKILL_CATEGORY:
        if (v == 0) {
            snprintf(out, n, "permanent (equipped)");
        } else if (v == 1) {
            snprintf(out, n, "healing and revival");
        } else if (v == 2) {
            snprintf(out, n, "battle item");
        } else if (v == 3) {
            snprintf(out, n, "map use");
        } else if (v == 4) {
            snprintf(out, n, "transformation item");
        } else if (v >= 5 && v <= 9) {
            snprintf(out, n, "magic level %d", (int)v - 4);
        }
        break;
    case FKD_EN_SKILL_EFFECT:
        if (v >= 0 && v <= 7) {
            static const char* const e[8] = { "heal", "revive", "damage", "status", "ATK up", "ATK and energy down", "combination", "God summon" };

            snprintf(out, n, "%s", e[v]);
        } else if (v >= 8 && v <= 10) {
            snprintf(out, n, "map use (no effect)");
        }
        break;
    case FKD_EN_CLASS:
        if (v >= 0 && v <= 6) {
            snprintf(out, n, "%s", k_class_names[v]);
        }
        break;
    case FKD_EN_MOVE_KIND:
        if (v >= 0 && v <= 2) {
            static const char* const k[3] = { "flying", "walking", "swimming" };

            snprintf(out, n, "%s", k[v]);
        }
        break;
    case FKD_EN_FX_KIND:
        if (v >= 0 && v <= 8) {
            static const char* const k[9] = { "damage", "combination", "heal", "status", "revive", "ATK up or down", "initiative up or down",
                                              "energy up or down", "damage, needs an equipped card" };

            snprintf(out, n, "%s", k[v]);
        }
        break;
    case FKD_EN_ABILITY:
        if (v >= 0 && v <= 4) {
            plain_text(db, 0x29 + v, out, n);
        }
        break;
    case FKD_EN_MONSTER:
        if (v >= 0 && v < 0xBB) {
            plain_text(db, 0xB7 + v, out, n);
        } else if (v == 0xFF) {
            snprintf(out, n, "none");
        }
        break;
    case FKD_EN_MARSHAL:
        if (v >= 0 && v < 0x39) {
            plain_text(db, 0x172 + v, out, n);
        } else {
            snprintf(out, n, "no unit");
        }
        break;
    case FKD_EN_SKILL:
        if (v >= 0 && v < 0x3D) {
            plain_text(db, 0x552 + v, out, n);
        } else if (v == 0xFF) {
            snprintf(out, n, "none");
        }
        break;
    case FKD_EN_FOG_TYPE: {
        static const char* const fog[6] = { "none", "linear", "exp", "exp2", "reverse exp", "reverse exp2" };

        if (v >= 0 && v < 6) {
            snprintf(out, n, "%s", fog[v]);
        }
        break;
    }
    case FKD_EN_LIGHT_FLAGS: {
        const char* ty = k_light_types[(v >> 4) & 0xF];

        snprintf(out, n, "%s%s%s%s%s", ty != NULL ? ty : "unknown type", (v & 1) ? ", diffuse" : "", (v & 2) ? ", specular" : "",
                 (v & 4) ? ", alpha" : "", (v & 8) ? ", shadow" : "");
        break;
    }
    case FKD_EN_UNIT_MASK: {
        size_t o = 0;
        int b;

        if ((v & 0x3FF) == 0x3FF) {
            snprintf(out, n, "all units");
            break;
        }
        if ((v & 0x3FF) == 0) {
            snprintf(out, n, "no unit");
            break;
        }
        o = (size_t)snprintf(out, n, "units");
        for (b = 0; b < 10 && o + 4 < n; b++) {
            if (v & (1 << b)) {
                o += (size_t)snprintf(out + o, n - o, " %d", b);
            }
        }
        break;
    }
    case FKD_EN_MODEL_ID:
        if (v == 9999) {
            snprintf(out, n, "none");
        }
        break;
    case FKD_EN_PLACE_FLAGS: {
        size_t o = 0;
        int k;

        out[0] = '\0';
        for (k = 0; k < 3 && o + 24 < n; k++) {
            if (v & (2 << (2 * k))) {
                o += (size_t)snprintf(out + o, n - o, "%sshown t%d", o ? ", " : "", k);
            } else if (v & (4 << (2 * k))) {
                o += (size_t)snprintf(out + o, n - o, "%s1 in 10 t%d", o ? ", " : "", k);
            }
        }
        if (o == 0) {
            o = (size_t)snprintf(out, n, "hidden");
        }
        if (v & 1) {
            snprintf(out + o, n - o, ", fog t2");
        }
        break;
    }
    case FKD_EN_PLACE_FLAGS_F: {
        size_t o = 0;

        out[0] = '\0';
        if (v & 0xC0) {
            o += (size_t)snprintf(out + o, n - o, "fog%s%s", (v & 0x40) ? " t0" : "", (v & 0x80) ? " t1" : "");
        }
        if (v & 0x38) {
            o += (size_t)snprintf(out + o, n - o, "%sshadow%s%s%s", o ? ", " : "", (v & 0x08) ? " t0" : "", (v & 0x10) ? " t1" : "",
                                  (v & 0x20) ? " t2" : "");
        }
        break;
    }
    case FKD_EN_STORY:
        if (v >= 0 && v < 3) {
            snprintf(out, n, "%s", k_story_names[v]);
        }
        break;
    default:
        break;
    }
}

/* ---- typed values: floats, colours, light descriptions -------------------------------------------------------------------- */

void fkd_format_float(float v, char* out, size_t n)
{
    int prec;

    /* the shortest text that reads back as the same float (0.0001, not 9.99999975e-05) */
    for (prec = 6; prec <= 9; prec++) {
        snprintf(out, n, "%.*g", prec, (double)v);
        if ((float)strtod(out, NULL) == v) {
            break;
        }
    }
    if (strchr(out, '.') == NULL && strchr(out, 'e') == NULL && strchr(out, 'n') == NULL && strchr(out, 'i') == NULL) {
        size_t o = strlen(out);

        snprintf(out + o, n - o, ".0");
    }
}

const char* fkd_ldesc_name(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int* is_float)
{
    static const char* const point[3] = { "ref_br", "ref_dist", "dist_func" };
    static const char* const spot[5] = { "cutoff", "spot_func", "ref_br", "ref_dist", "dist_func" };
    static const char* const attn[6] = { "a0", "a1", "a2", "k0", "k1", "k2" };
    int i = (f->off - 0x20) / 4, type, ids[3];

    *is_float = 0;
    if (f->type != FKD_T_LDESC || i < 0 || i > 5) {
        return "";
    }
    fkd_row_ids(t, row, ids);
    if (strcmp(t->key, "stage_light") == 0) {
        type = ids[2] == 2 ? 3 : 0; /* the map reads light 2 as a point light, the others' descriptions not at all */
    } else {
        type = (fkd_get(db, t, row, &t->f[0], 0) >> 4) & 0xF;
    }
    if (type == 3 && i < 3) {
        *is_float = i < 2;
        return point[i];
    }
    if (type == 5 && i < 5) {
        *is_float = i != 1 && i != 4;
        return spot[i];
    }
    if (type == 4 || type == 6) {
        *is_float = 1;
        return attn[i];
    }
    return "unused";
}

void fkd_format(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int32_t raw, char* out, size_t n)
{
    uint32_t u = (uint32_t)raw;
    int is_float = 0;

    switch (f->type) {
    case FKD_T_F32:
        if (finite_bits(u)) {
            fkd_format_float(bits_float(u), out, n);
        } else {
            snprintf(out, n, "0x%08X", u);
        }
        return;
    case FKD_T_RGBA:
        snprintf(out, n, "#%08X", u);
        return;
    case FKD_T_HEX:
        snprintf(out, n, f->width == 1 ? "0x%02X" : (f->width == 2 ? "0x%04X" : "0x%08X"), u);
        return;
    case FKD_T_LDESC:
        fkd_ldesc_name(db, t, row, f, &is_float);
        if (is_float && finite_bits(u)) {
            fkd_format_float(bits_float(u), out, n);
        } else if (u < 0x10000u) {
            snprintf(out, n, "%u", u);
        } else {
            snprintf(out, n, "0x%08X", u);
        }
        return;
    default:
        snprintf(out, n, "%d", (int)raw);
        return;
    }
}

static int is_float_text(const char* s)
{
    if ((s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) || ((s[0] == '-' || s[0] == '+') && s[1] == '0' && (s[2] == 'x' || s[2] == 'X'))) {
        return 0;
    }
    return strpbrk(s, ".eE") != NULL || strstr(s, "inf") != NULL || strstr(s, "nan") != NULL;
}

/* a name of the text bank typed for an enum value (case-insensitive, whole name) */
static int name_lookup(const FkdDb* db, int base, int count, const char* s, int64_t* out)
{
    int k;

    for (k = 0; k < count; k++) {
        char nm[200];
        size_t i;

        plain_text(db, base + k, nm, sizeof(nm));
        for (i = 0; nm[i] && s[i] && tolower((unsigned char)nm[i]) == tolower((unsigned char)s[i]); i++) {
        }
        if (nm[i] == '\0' && s[i] == '\0' && i > 0) {
            *out = k;
            return 1;
        }
    }
    return 0;
}

int fkd_parse(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, const char* text, int64_t* raw, char* why, size_t n)
{
    char s[200];
    size_t a = 0, b = strlen(text);
    char* end = NULL;

    while (a < b && isspace((unsigned char)text[a])) {
        a++;
    }
    while (b > a && isspace((unsigned char)text[b - 1])) {
        b--;
    }
    if (b - a >= sizeof(s)) {
        snprintf(why, n, "the value is too long");
        return 0;
    }
    memcpy(s, text + a, b - a);
    s[b - a] = '\0';
    if (s[0] == '\0') {
        snprintf(why, n, "a value is needed");
        return 0;
    }
    /* a name as the grid shows it (names may hold parentheses themselves) */
    if (!isdigit((unsigned char)s[0]) && s[0] != '-' && s[0] != '+' && s[0] != '#' && s[0] != '.' && s[0] != '[') {
        if ((f->en == FKD_EN_MONSTER && name_lookup(db, 0xB7, 0xBB, s, raw)) || (f->en == FKD_EN_MARSHAL && name_lookup(db, 0x172, 0x39, s, raw)) ||
            (f->en == FKD_EN_SKILL && name_lookup(db, 0x552, 0x3D, s, raw))) {
            return 1;
        }
    }
    /* a value as the grid shows it: "75 (z075)", "3 (Dark Magician)" */
    if (f->type != FKD_T_RGBA) {
        char* paren = strstr(s, " (");

        if (paren != NULL && s[strlen(s) - 1] == ')') {
            *paren = '\0';
        }
    }
    if (strcmp(s, "none") == 0 || strcmp(s, "None") == 0) {
        switch (f->en) {
        case FKD_EN_FX_MODULE: *raw = 0xFFF; return 1;
        case FKD_EN_CARD_NUMBER:
        case FKD_EN_MODEL_ID: *raw = 9999; return 1;
        case FKD_EN_SKILL:
        case FKD_EN_MONSTER:
        case FKD_EN_MARSHAL: *raw = 0xFF; return 1;
        default: break;
        }
    }
    if (f->en == FKD_EN_MARSHAL && strcmp(s, "no unit") == 0) {
        *raw = 0xFF;
        return 1;
    }
    if (f->en == FKD_EN_FLAG) {
        if (strcmp(s, "yes") == 0 || strcmp(s, "true") == 0) {
            *raw = 1;
            return 1;
        }
        if (strcmp(s, "no") == 0 || strcmp(s, "false") == 0) {
            *raw = 0;
            return 1;
        }
    }
    if (f->en == FKD_EN_FX_MODULE && (s[0] == 'z' || s[0] == 'Z') && isdigit((unsigned char)s[1])) {
        *raw = strtol(s + 1, NULL, 10);
        return 1;
    }
    if (!isdigit((unsigned char)s[0]) && s[0] != '-' && s[0] != '+' && s[0] != '#' && s[0] != '.' && s[0] != '[') {
        if ((f->en == FKD_EN_MONSTER && name_lookup(db, 0xB7, 0xBB, s, raw)) || (f->en == FKD_EN_MARSHAL && name_lookup(db, 0x172, 0x39, s, raw)) ||
            (f->en == FKD_EN_SKILL && name_lookup(db, 0x552, 0x3D, s, raw))) {
            return 1;
        }
    }
    if (f->type == FKD_T_RGBA) {
        unsigned c[4] = { 0, 0, 0, 255 };
        const char* p = s;
        int k = 0;

        if (s[0] == '#' || (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))) {
            const char* h = s + (s[0] == '#' ? 1 : 2);
            size_t hl = strlen(h);
            unsigned long v = strtoul(h, &end, 16);

            if ((hl != 6 && hl != 8) || *end != '\0') {
                snprintf(why, n, "\"%s\" is not a colour (#RRGGBB or #RRGGBBAA, or four numbers r g b a)", s);
                return 0;
            }
            *raw = (int64_t)(hl == 6 ? ((uint32_t)v << 8 | 0xFF) : (uint32_t)v);
            return 1;
        }
        while (*p != '\0' && k < 4) {
            long v;

            while (*p == ' ' || *p == ',' || *p == '[' || *p == ']') {
                p++;
            }
            if (*p == '\0') {
                break;
            }
            v = strtol(p, &end, 0);
            if (end == p || v < 0 || v > 255) {
                snprintf(why, n, "\"%s\" is not a colour (#RRGGBBAA, or four numbers 0 to 255: r g b a)", s);
                return 0;
            }
            c[k++] = (unsigned)v;
            p = end;
        }
        while (*p == ' ' || *p == ']') {
            p++;
        }
        if (k < 3 || *p != '\0') {
            snprintf(why, n, "\"%s\" is not a colour (#RRGGBBAA, or four numbers 0 to 255: r g b a)", s);
            return 0;
        }
        *raw = (int64_t)((uint32_t)c[0] << 24 | (uint32_t)c[1] << 16 | (uint32_t)c[2] << 8 | c[3]);
        return 1;
    }
    if (f->type == FKD_T_F32 || f->type == FKD_T_LDESC) {
        int want_float = f->type == FKD_T_F32;

        if (f->type == FKD_T_LDESC) {
            fkd_ldesc_name(db, t, row, f, &want_float);
        }
        if (is_float_text(s) || (want_float && !(s[0] == '0' && (s[1] == 'x' || s[1] == 'X')))) {
            double d = strtod(s, &end);
            float fv = (float)d;

            if (end == s || *end != '\0') {
                snprintf(why, n, "\"%s\" is not a number", s);
                return 0;
            }
            if (!finite_bits(float_bits(fv))) {
                snprintf(why, n, "\"%s\" is not a finite 32-bit float", s);
                return 0;
            }
            *raw = (int64_t)float_bits(fv);
            return 1;
        }
        if (f->type == FKD_T_F32) {
            snprintf(why, n, "\"%s\" is not a number", s);
            return 0;
        }
    }
    {
        long long v;

        if (s[0] == '-') {
            v = strtoll(s, &end, 0);
        } else {
            v = (long long)strtoull(s, &end, 0);
        }
        if (end == s || *end != '\0') {
            snprintf(why, n, "\"%s\" is not a number (decimal, or hex as 0x..)", s);
            return 0;
        }
        if (f->width == 4 && v < 0) {
            v &= 0xFFFFFFFFLL;
        }
        *raw = v;
        return 1;
    }
}

/* ---- text ------------------------------------------------------------------------------------------------------------------- */

static const Msg* msg_of(const FkdDb* db, int id, int orig)
{
    if (!orig && db->nmsg[id].c != NULL) {
        return &db->nmsg[id];
    }
    return &db->omsg[id];
}

int fkd_text_codes(const FkdDb* db, int id, int orig, uint16_t* out, int max)
{
    const Msg* m;
    int i;

    if (id < 0 || id >= FKD_TEXT_MESSAGES) {
        return 0;
    }
    m = msg_of(db, id, orig);
    for (i = 0; i < m->n && i < max; i++) {
        out[i] = m->c[i];
    }
    return m->n;
}

static int is_half(const FkdDb* db, uint16_t c)
{
    return c >= db->half_base && c < db->half_base + 95;
}

static int is_full(const FkdDb* db, uint16_t c)
{
    return c >= db->full_base && c < db->full_base + 95;
}

void fkd_codes_to_text(const FkdDb* db, const uint16_t* codes, int n, FkdBuf* out, int* wide)
{
    int i, half = 0, full = 0, w;

    for (i = 0; i < n; i++) {
        half += is_half(db, codes[i]);
        full += is_full(db, codes[i]);
    }
    w = full > 0 && half == 0;
    if (wide != NULL) {
        *wide = w;
    }
    buf_reserve(out, 0);
    for (i = 0; i < n; i++) {
        uint16_t c = codes[i];
        int ch = -1;

        if (c == db->nl) {
            buf_putc(out, '\n');
            continue;
        }
        if (!w && is_half(db, c)) {
            ch = 0x20 + (c - db->half_base);
        } else if (w && is_full(db, c)) {
            ch = 0x20 + (c - db->full_base);
        }
        if (ch == '[') {
            fkd_buf_puts(out, "[[");
        } else if (ch >= 0) {
            buf_putc(out, (char)ch);
        } else {
            fkd_buf_printf(out, "[%u]", (unsigned)c);
        }
    }
}

int fkd_text_get(const FkdDb* db, int id, int orig, FkdBuf* out, int* wide)
{
    const Msg* m;

    if (id < 0 || id >= FKD_TEXT_MESSAGES) {
        return 0;
    }
    m = msg_of(db, id, orig);
    fkd_codes_to_text(db, m->c, m->n, out, wide);
    return 1;
}

static int glyph_ok(const FkdDb* db, unsigned c)
{
    (void)db;
    return c < 0x4000 && (c & 0x1FFF) < 200; /* two font pages of 10 x 10 cells; bit 0x2000 = half-width */
}

int fkd_text_to_codes(const FkdDb* db, const char* s, int wide, uint16_t* out, int max, char* why, size_t why_size)
{
    int n = 0;
    size_t i, len = strlen(s);

    for (i = 0; i < len;) {
        unsigned char ch = (unsigned char)s[i];
        unsigned code;

        if (ch == '\r') {
            i++;
            continue;
        }
        if (ch == '\n') {
            code = db->nl;
            i++;
        } else if (ch == '[' && i + 1 < len && s[i + 1] == '[') {
            code = (unsigned)((wide ? db->full_base : db->half_base) + ('[' - 0x20));
            i += 2;
        } else if (ch == '[') {
            size_t j = i + 1;
            char* end;
            unsigned long v;

            while (j < len && s[j] != ']' && j - i < 12) {
                j++;
            }
            if (j >= len || s[j] != ']') {
                snprintf(why, why_size, "'[' at position %zu has no ']': write a glyph code as [n] (for example [100], the line break) or a '[' as [[",
                         i + 1);
                return -1;
            }
            {
                char num[16];

                memcpy(num, s + i + 1, j - i - 1);
                num[j - i - 1] = '\0';
                v = strtoul(num, &end, 0);
                if (num[0] == '\0' || *end != '\0') {
                    snprintf(why, why_size, "[%s] at position %zu is not a glyph code (a number in brackets, for example [100])", num, i + 1);
                    return -1;
                }
            }
            if (!glyph_ok(db, (unsigned)v)) {
                snprintf(why, why_size, "[%lu] at position %zu is not a glyph of the game's font (cells 0 to 199, plus 8192 for half-width)", v, i + 1);
                return -1;
            }
            code = (unsigned)v;
            i = j + 1;
        } else if (ch >= 0x20 && ch <= 0x7E) {
            code = (unsigned)((wide ? db->full_base : db->half_base) + (ch - 0x20));
            i++;
        } else if (ch == '\t') {
            snprintf(why, why_size, "a tab at position %zu: the game has no tab glyph", i + 1);
            return -1;
        } else {
            snprintf(why, why_size, "the character at position %zu (byte 0x%02X) is not in the game's font: plain ASCII, line breaks and [n] glyph codes only", i + 1,
                     ch);
            return -1;
        }
        if (n >= max) {
            snprintf(why, why_size, "the text is longer than %d glyphs", max);
            return -1;
        }
        out[n++] = (uint16_t)code;
    }
    return n;
}

int fkd_text_set_codes(FkdDb* db, int id, const uint16_t* codes, int n, char* why, size_t why_size)
{
    int i;

    if (id < 0 || id >= FKD_TEXT_MESSAGES) {
        snprintf(why, why_size, "there is no message %d (0 to %d)", id, FKD_TEXT_MESSAGES - 1);
        return 0;
    }
    if (id < FKD_TEXT_FIRST_EDITABLE) {
        snprintf(why, why_size, "messages 0 to 3 are the game's newline, space and glyph sets: they cannot be edited");
        return 0;
    }
    if (n <= 0) {
        snprintf(why, why_size, "message %d: a message needs at least one glyph (a space will do)", id);
        return 0;
    }
    if (n > FKD_TEXT_MAX_GLYPHS) {
        snprintf(why, why_size, "message %d: %d glyphs, at most %d", id, n, FKD_TEXT_MAX_GLYPHS);
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (!glyph_ok(db, codes[i])) {
            snprintf(why, why_size, "message %d: glyph %u is not in the game's font", id, (unsigned)codes[i]);
            return 0;
        }
    }
    free(db->nmsg[id].c);
    db->nmsg[id].c = NULL;
    db->nmsg[id].n = 0;
    if (n == db->omsg[id].n && memcmp(codes, db->omsg[id].c, (size_t)n * sizeof(uint16_t)) == 0) {
        return 1; /* the original again */
    }
    db->nmsg[id].c = (uint16_t*)malloc((size_t)n * sizeof(uint16_t));
    if (db->nmsg[id].c == NULL) {
        abort();
    }
    memcpy(db->nmsg[id].c, codes, (size_t)n * sizeof(uint16_t));
    db->nmsg[id].n = n;
    return 1;
}

int fkd_text_set(FkdDb* db, int id, const char* text, int wide, char* why, size_t why_size)
{
    uint16_t codes[FKD_TEXT_MAX_GLYPHS + 1];
    int n = fkd_text_to_codes(db, text, wide, codes, FKD_TEXT_MAX_GLYPHS + 1, why, why_size);

    if (n < 0) {
        return 0;
    }
    if (n > FKD_TEXT_MAX_GLYPHS) {
        snprintf(why, why_size, "message %d: more than %d glyphs", id, FKD_TEXT_MAX_GLYPHS);
        return 0;
    }
    return fkd_text_set_codes(db, id, codes, n, why, why_size);
}

int fkd_text_changed(const FkdDb* db, int id)
{
    return id >= 0 && id < FKD_TEXT_MESSAGES && db->nmsg[id].c != NULL;
}

void fkd_text_revert(FkdDb* db, int id)
{
    if (id >= 0 && id < FKD_TEXT_MESSAGES) {
        free(db->nmsg[id].c);
        db->nmsg[id].c = NULL;
        db->nmsg[id].n = 0;
    }
}

void fkd_text_metrics(const FkdDb* db, const uint16_t* codes, int n, int* width, int* lines)
{
    int i, w = 0, best = 0, l = 1;

    for (i = 0; i < n; i++) {
        if (codes[i] == db->nl) {
            l++;
            w = 0;
            continue;
        }
        w += (codes[i] & 0x2000) ? 12 : 24;
        if (w > best) {
            best = w;
        }
    }
    *width = best;
    *lines = l;
}

/* The blocks of messages the game addresses by a formula (docs: "Text ids"). */
typedef struct Block {
    int first, count, per; /* `per` messages per element */
    const char* what;
} Block;

static const Block k_blocks[] = {
    { 0xB7, 0xBB, 1, "monster %d name" },
    { 0x172, 0x39, 1, "marshal %d name" },
    { 0x1AB, 0xBB, 1, "monster %d special attack 1 name" },
    { 0x266, 0xBB, 1, "monster %d special attack 2 name" },
    { 0x321, 0xBB * 3, 3, "monster %d trait %d name" },
    { 0x552, 0x3D, 1, "skill card %d name" },
    { 0x690, 0xB7, 1, "monster %d special attack 1 text" },
    { 0x747, 0xB7, 1, "monster %d special attack 2 text" },
    { 0x7FE, 27, 1, "description of trait kind %d" },
};

void fkd_text_role(const FkdDb* db, int id, char* out, size_t n)
{
    size_t i;

    (void)db;
    out[0] = '\0';
    if (id >= 0 && id < 4) {
        static const char* const ctl[4] = { "the newline glyph", "the space glyph", "the half-width ASCII glyphs", "the full-width ASCII glyphs" };

        snprintf(out, n, "%s (not editable)", ctl[id]);
        return;
    }
    for (i = 0; i < sizeof(k_blocks) / sizeof(k_blocks[0]); i++) {
        const Block* b = &k_blocks[i];

        if (id >= b->first && id < b->first + b->count) {
            int k = id - b->first;

            if (b->per == 3) {
                snprintf(out, n, b->what, k / 3, k % 3);
            } else {
                snprintf(out, n, b->what, k);
            }
            return;
        }
    }
    if (id >= 0x35 && id <= 0x40) {
        snprintf(out, n, "battle command menu");
    }
}

void fkd_text_advice(const FkdDb* db, int id, const uint16_t* codes, int n, char* out, size_t size)
{
    size_t i;
    int k, w, l, ow = 0, ol = 0, longest = 0;

    out[0] = '\0';
    for (i = 0; i < sizeof(k_blocks) / sizeof(k_blocks[0]); i++) {
        const Block* b = &k_blocks[i];

        if (id >= b->first && id < b->first + b->count) {
            for (k = b->first; k < b->first + b->count; k++) {
                if (db->omsg[k].n > longest) {
                    longest = db->omsg[k].n;
                }
            }
            if (n > longest) {
                snprintf(out, size, "longer than any original of its kind (%d glyphs, the longest has %d): the game's windows were laid out for "
                                    "the originals and may cut it or run over",
                         n, longest);
                return;
            }
            break;
        }
    }
    fkd_text_metrics(db, codes, n, &w, &l);
    fkd_text_metrics(db, db->omsg[id].c, db->omsg[id].n, &ow, &ol);
    if (l > ol && l > 1) {
        snprintf(out, size, "%d lines, the original has %d: a window may not have room for them", l, ol);
    } else if (w > ow && w > 480) {
        snprintf(out, size, "a line is %d pixels wide (the original's widest is %d): it may run past its window", w, ow);
    }
}

/* ---- budget and layout -------------------------------------------------------------------------------------------------- */

/* qsort has no context argument: the database being sorted (the engine is used from one thread at a time) */
static const FkdDb* g_sort_db;

static int cmp_rev(const void* a, const void* b)
{
    int x = *(const int*)a, y = *(const int*)b;
    const Msg* mx = msg_of(g_sort_db, x, 0);
    const Msg* my = msg_of(g_sort_db, y, 0);
    int i = mx->n - 1, j = my->n - 1;

    while (i >= 0 && j >= 0) {
        if (mx->c[i] != my->c[j]) {
            return mx->c[i] < my->c[j] ? -1 : 1;
        }
        i--;
        j--;
    }
    if (i < 0 && j < 0) {
        return x < y ? -1 : (x > y ? 1 : 0);
    }
    return i < 0 ? -1 : 1;
}

/* Is a (the codes) an ending of b? */
static int is_suffix(const Msg* a, const Msg* b)
{
    return a->n <= b->n && memcmp(a->c, b->c + (b->n - a->n), (size_t)a->n * sizeof(uint16_t)) == 0;
}

/* Sharing: host[m] = the message whose stored codes m points into, at offset off[m]. Returns the codes stored. */
static uint32_t plan_shared(const FkdDb* db, int* host, int* off)
{
    int order[FKD_TEXT_MESSAGES];
    int m, p;
    uint32_t total = 0;

    for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
        order[m] = m;
    }
    g_sort_db = db;
    qsort(order, FKD_TEXT_MESSAGES, sizeof(int), cmp_rev);
    g_sort_db = NULL;
    for (p = FKD_TEXT_MESSAGES - 1; p >= 0; p--) {
        int a = order[p];

        if (p + 1 < FKD_TEXT_MESSAGES && is_suffix(msg_of(db, a, 0), msg_of(db, order[p + 1], 0))) {
            int b = order[p + 1];

            host[a] = host[b];
            off[a] = off[b] + (msg_of(db, b, 0)->n - msg_of(db, a, 0)->n);
        } else {
            host[a] = a;
            off[a] = 0;
            total += (uint32_t)msg_of(db, a, 0)->n;
        }
    }
    return total;
}

typedef struct Gap {
    uint32_t at, n;
} Gap;

static int cmp_gap(const void* a, const void* b)
{
    const Gap* x = (const Gap*)a;
    const Gap* y = (const Gap*)b;

    return x->at < y->at ? -1 : (x->at > y->at ? 1 : 0);
}

/* Every unedited message where it is; an edited one in its own place when it fits there, else in the first gap (the freed ends of
 * shorter edits, the old places of longer ones) that holds it. Fills start[] and returns 1, or 0 when some message finds no room. */
static int plan_inplace(const FkdDb* db, uint32_t* start)
{
    Gap* gaps;
    int m, ng = 0, ok = 1;

    if (db->oshared) {
        return 0;
    }
    gaps = (Gap*)malloc(sizeof(Gap) * (FKD_TEXT_MESSAGES + 1));
    if (gaps == NULL) {
        abort();
    }
    for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
        int on = db->omsg[m].n;

        start[m] = db->ostart[m];
        if (db->nmsg[m].c == NULL) {
            continue;
        }
        if (db->nmsg[m].n <= on) {
            if (db->nmsg[m].n < on) {
                gaps[ng].at = db->ostart[m] + (uint32_t)db->nmsg[m].n;
                gaps[ng].n = (uint32_t)(on - db->nmsg[m].n);
                ng++;
            }
        } else {
            gaps[ng].at = db->ostart[m];
            gaps[ng].n = (uint32_t)on;
            ng++;
        }
    }
    {
        /* the end of the region past the last original message (none in the retail bank; a bank written in order with shorter text
         * has some) */
        uint32_t end = 0;

        for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
            if (db->ostart[m] + (uint32_t)db->omsg[m].n > end) {
                end = db->ostart[m] + (uint32_t)db->omsg[m].n;
            }
        }
        if (end > db->limit) {
            free(gaps);
            return 0; /* the original text reaches into the room the limit keeps free: it is repacked */
        }
        if (end < db->limit) {
            gaps[ng].at = end;
            gaps[ng].n = db->limit - end;
            ng++;
        }
    }
    qsort(gaps, (size_t)ng, sizeof(Gap), cmp_gap);
    /* neighbouring gaps join (two edited messages one after the other) */
    {
        int i, o = 0;

        for (i = 0; i < ng; i++) {
            if (o > 0 && gaps[o - 1].at + gaps[o - 1].n == gaps[i].at) {
                gaps[o - 1].n += gaps[i].n;
            } else {
                gaps[o++] = gaps[i];
            }
        }
        ng = o;
    }
    for (m = 0; m < FKD_TEXT_MESSAGES && ok; m++) {
        int g;

        if (db->nmsg[m].c == NULL || db->nmsg[m].n <= db->omsg[m].n) {
            continue;
        }
        ok = 0;
        for (g = 0; g < ng; g++) {
            if (gaps[g].n >= (uint32_t)db->nmsg[m].n) {
                start[m] = gaps[g].at;
                gaps[g].at += (uint32_t)db->nmsg[m].n;
                gaps[g].n -= (uint32_t)db->nmsg[m].n;
                ok = 1;
                break;
            }
        }
    }
    free(gaps);
    return ok;
}

void fkd_text_budget(const FkdDb* db, FkdBudget* b)
{
    int m;
    int* host = (int*)malloc(2 * FKD_TEXT_MESSAGES * sizeof(int));

    if (host == NULL) {
        abort();
    }
    memset(b, 0, sizeof(*b));
    b->capacity = db->limit;
    for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
        b->used += (uint32_t)msg_of(db, m, 0)->n;
        b->changed += db->nmsg[m].c != NULL;
    }
    b->shared = plan_shared(db, host, host + FKD_TEXT_MESSAGES);
    free(host);
    b->fits = b->used <= b->capacity ? 1 : (b->shared <= b->capacity ? 2 : 0);
    b->layout = b->fits == 0 ? -1 : (b->fits == 2 ? 2 : 1);
    if (b->changed == 0 && db->oend <= db->limit) {
        b->layout = 0;
    } else if (b->fits == 1) {
        uint32_t* st = (uint32_t*)malloc(FKD_TEXT_MESSAGES * sizeof(uint32_t));

        if (st == NULL) {
            abort();
        }
        if (plan_inplace(db, st)) {
            b->layout = 0;
        }
        free(st);
    }
}

void fkd_text_set_limit(FkdDb* db, uint32_t units)
{
    db->limit = units < FKD_TEXT_BLOB_UNITS ? units : FKD_TEXT_BLOB_UNITS;
}

uint32_t fkd_text_limit(const FkdDb* db)
{
    return db->limit;
}

uint32_t fkd_text_end(const FkdDb* db)
{
    return db->oend;
}

/* force: 0 the layout fkd_text_budget picks, 1 in message order, 2 shared */
static uint8_t* build_impl(const FkdDb* db, int force, size_t* size, char* why, size_t why_size)
{
    uint8_t* out = (uint8_t*)malloc(db->size);
    FkdBudget bud;
    long io, bo;
    int m, layout;

    if (out == NULL) {
        abort();
    }
    memcpy(out, db->cur, db->size);
    *size = db->size;
    fkd_text_budget(db, &bud);
    if (force == 0 && bud.changed == 0 && db->oend <= db->limit) {
        return out; /* the text region as it was */
    }
    if (bud.fits == 0 || (force == 1 && bud.fits != 1)) {
        uint32_t need = force == 1 ? bud.used : bud.shared;

        snprintf(why, why_size, "the text does not fit: %u glyph codes (%u bytes)%s, the region holds %u (%u bytes)%s; shorten the edits by "
                                "%u bytes",
                 need, need * 2, force == 1 ? "" : " with repeated text shared", bud.capacity, bud.capacity * 2,
                 bud.capacity < FKD_TEXT_BLOB_UNITS ? " next to the cut-scene area" : "", (need - bud.capacity) * 2);
        free(out);
        return NULL;
    }
    layout = force != 0 ? force : bud.layout;
    io = dol_off(db->orig, db->size, FKD_TEXT_INDEX_ADDR, 4u * FKD_TEXT_MESSAGES);
    bo = dol_off(db->orig, db->size, FKD_TEXT_BLOB_ADDR, 2u * FKD_TEXT_BLOB_UNITS);
    if (layout == 0) {
        uint32_t* st = (uint32_t*)malloc(FKD_TEXT_MESSAGES * sizeof(uint32_t));

        if (st == NULL) {
            abort();
        }
        plan_inplace(db, st);
        /* the old places of the edited messages are cleared first, then every edited message is written at its new start */
        for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
            if (db->nmsg[m].c != NULL) {
                memset(out + bo + 2 * db->ostart[m], 0, 2u * (uint32_t)db->omsg[m].n);
            }
        }
        for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
            const Msg* g = &db->nmsg[m];
            int k;

            if (g->c == NULL) {
                continue;
            }
            wbe32(out + io + 4 * m, st[m]);
            for (k = 0; k < g->n; k++) {
                wbe16(out + bo + 2 * (st[m] + (uint32_t)k), (uint16_t)(g->c[k] | (k == g->n - 1 ? 0x8000 : 0)));
            }
        }
        free(st);
        return out;
    }
    /* repacked: the region up to the limit is written again (past the limit, the cut-scene area is kept) */
    memset(out + bo, 0, 2u * db->limit);
    if (layout == 1) {
        uint32_t pos = 0;

        for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
            const Msg* g = msg_of(db, m, 0);
            int k;

            wbe32(out + io + 4 * m, pos);
            for (k = 0; k < g->n; k++) {
                wbe16(out + bo + 2 * (pos + (uint32_t)k), (uint16_t)(g->c[k] | (k == g->n - 1 ? 0x8000 : 0)));
            }
            pos += (uint32_t)g->n;
        }
    } else {
        int* host = (int*)malloc(2 * FKD_TEXT_MESSAGES * sizeof(int));
        int* off;
        uint32_t* at = (uint32_t*)malloc(FKD_TEXT_MESSAGES * sizeof(uint32_t));
        uint32_t pos = 0;

        if (host == NULL || at == NULL) {
            abort();
        }
        off = host + FKD_TEXT_MESSAGES;
        plan_shared(db, host, off);
        for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
            at[m] = 0xFFFFFFFFu;
        }
        for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
            int h = host[m];

            if (at[h] == 0xFFFFFFFFu) {
                const Msg* g = msg_of(db, h, 0);
                int k;

                at[h] = pos;
                for (k = 0; k < g->n; k++) {
                    wbe16(out + bo + 2 * (pos + (uint32_t)k), (uint16_t)(g->c[k] | (k == g->n - 1 ? 0x8000 : 0)));
                }
                pos += (uint32_t)g->n;
            }
            wbe32(out + io + 4 * m, at[h] + (uint32_t)off[m]);
        }
        free(host);
        free(at);
    }
    return out;
}

uint8_t* fkd_build(const FkdDb* db, size_t* size, char* why, size_t why_size)
{
    return build_impl(db, 0, size, why, why_size);
}

uint8_t* fkd_build_layout(const FkdDb* db, int layout, size_t* size, char* why, size_t why_size)
{
    return build_impl(db, layout == 1 || layout == 2 ? layout : 0, size, why, why_size);
}

/* ---- changes ------------------------------------------------------------------------------------------------------------ */

int fkd_changes(const FkdDb* db, FkdChange** out)
{
    int ti, n = 0, cap = 64;
    FkdChange* v = (FkdChange*)malloc((size_t)cap * sizeof(FkdChange));

    if (v == NULL) {
        abort();
    }
    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);
        int r, fi;

        for (r = 0; r < t->rows; r++) {
            for (fi = 0; fi < t->nf; fi++) {
                const FkdField* f = &t->f[fi];

                if (f->width == 0 || t->readonly || !fkd_changed(db, t, r, f)) {
                    continue;
                }
                if (n == cap) {
                    cap *= 2;
                    v = (FkdChange*)realloc(v, (size_t)cap * sizeof(FkdChange));
                    if (v == NULL) {
                        abort();
                    }
                }
                v[n].t = t;
                v[n].row = r;
                v[n].f = f;
                v[n].msg = -1;
                v[n].old_v = fkd_get(db, t, r, f, 1);
                v[n].new_v = fkd_get(db, t, r, f, 0);
                n++;
            }
        }
    }
    for (ti = 0; ti < FKD_TEXT_MESSAGES; ti++) {
        if (db->nmsg[ti].c == NULL) {
            continue;
        }
        if (n == cap) {
            cap *= 2;
            v = (FkdChange*)realloc(v, (size_t)cap * sizeof(FkdChange));
            if (v == NULL) {
                abort();
            }
        }
        memset(&v[n], 0, sizeof(v[n]));
        v[n].msg = ti;
        v[n].row = -1;
        n++;
    }
    *out = v;
    return n;
}

int fkd_change_count(const FkdDb* db)
{
    FkdChange* v = NULL;
    int n = fkd_changes(db, &v);

    free(v);
    return n;
}

void fkd_revert_all(FkdDb* db)
{
    memcpy(db->cur, db->orig, db->size);
    free_msgs(db->nmsg);
    db->nwide = 0;
}

int fkd_load_dol_edits(FkdDb* db, const uint8_t* other, size_t size, char* why, size_t why_size)
{
    Msg* om = (Msg*)calloc(FKD_TEXT_MESSAGES, sizeof(Msg));
    int ti, m, count = 0;

    if (!layout_ok(other, size)) {
        snprintf(why, why_size, "that main.dol does not have the section layout of the USA game");
        free(om);
        return -1;
    }
    if (om == NULL) {
        abort();
    }
    if (!decode_bank(other, size, om, NULL, why, why_size)) {
        free_msgs(om);
        free(om);
        return -1;
    }
    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);
        int r, fi;

        for (r = 0; r < t->rows; r++) {
            for (fi = 0; fi < t->nf; fi++) {
                const FkdField* f = &t->f[fi];
                const uint8_t* q;
                uint8_t* p;

                if (f->width == 0 || t->readonly || !fkd_row_exists(t, r)) {
                    continue;
                }
                q = field_ptr(db, other, t, r, f);
                p = field_ptr(db, db->cur, t, r, f);
                if (q != NULL && p != NULL && read_value(q, f) != read_value(p, f)) {
                    write_value(p, f, read_value(q, f));
                }
            }
        }
    }
    for (m = 0; m < FKD_TEXT_MESSAGES; m++) {
        const Msg* cur = msg_of(db, m, 0);

        if (om[m].n != cur->n || memcmp(om[m].c, cur->c, (size_t)om[m].n * sizeof(uint16_t)) != 0) {
            char w2[200];

            if (m < FKD_TEXT_FIRST_EDITABLE || !fkd_text_set_codes(db, m, om[m].c, om[m].n, w2, sizeof(w2))) {
                /* control messages and impossible texts are taken as they are */
                free(db->nmsg[m].c);
                db->nmsg[m].c = (uint16_t*)malloc((size_t)om[m].n * sizeof(uint16_t));
                if (db->nmsg[m].c == NULL) {
                    abort();
                }
                memcpy(db->nmsg[m].c, om[m].c, (size_t)om[m].n * sizeof(uint16_t));
                db->nmsg[m].n = om[m].n;
            }
        }
    }
    free_msgs(om);
    free(om);
    count = fkd_change_count(db);
    return count;
}
