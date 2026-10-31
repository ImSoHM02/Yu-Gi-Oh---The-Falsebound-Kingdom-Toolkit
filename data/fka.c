/*
 * New battle arenas: the entries, data/arena.toml and the arena view (fka.h).
 */
#include "fka.h"
#include "isotool/fk_iso.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#else
#include <dirent.h>
#endif

#define MODEL_ID_NONE 9999

/* ---- the set ---------------------------------------------------------------------------------------------------------------- */

void fka_set_free(FkaSet* s)
{
    int i;

    for (i = 0; i < s->n; i++) {
        free(s->v[i].edit);
    }
    free(s->v);
    memset(s, 0, sizeof(*s));
}

void fka_set_copy(FkaSet* dst, const FkaSet* src)
{
    int i;

    fka_set_free(dst);
    *dst = *src;
    dst->v = NULL;
    dst->cap = dst->n = 0;
    for (i = 0; i < src->n; i++) {
        FkaArena* a = fka_add(dst, src->v[i].id);
        FkaEdit* e;

        *a = src->v[i];
        a->edit = NULL;
        a->capedit = a->nedit = 0;
        if (src->v[i].nedit > 0) {
            e = (FkaEdit*)malloc(sizeof(FkaEdit) * (size_t)src->v[i].nedit);
            memcpy(e, src->v[i].edit, sizeof(FkaEdit) * (size_t)src->v[i].nedit);
            a->edit = e;
            a->nedit = a->capedit = src->v[i].nedit;
        }
    }
}

FkaArena* fka_find(FkaSet* s, int id)
{
    int i;

    for (i = 0; i < s->n; i++) {
        if (s->v[i].id == id) {
            return &s->v[i];
        }
    }
    return NULL;
}

const FkaArena* fka_find_c(const FkaSet* s, int id)
{
    return fka_find((FkaSet*)s, id);
}

FkaArena* fka_add(FkaSet* s, int id)
{
    FkaArena* a;

    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 8;
        s->v = (FkaArena*)realloc(s->v, sizeof(FkaArena) * (size_t)s->cap);
    }
    a = &s->v[s->n++];
    memset(a, 0, sizeof(*a));
    a->id = id;
    a->donor = -1;
    a->like = -1;
    return a;
}

void fka_remove(FkaSet* s, int index)
{
    if (index < 0 || index >= s->n) {
        return;
    }
    free(s->v[index].edit);
    memmove(&s->v[index], &s->v[index + 1], sizeof(FkaArena) * (size_t)(s->n - index - 1));
    s->n--;
}

int fka_like(const FkaArena* a)
{
    if (a->like >= 0 && a->like < FKA_DISC_ARENAS) {
        return a->like;
    }
    return a->donor >= 0 && a->donor <= FKA_DONOR_LAST ? a->donor : 19;
}

/* ---- members ---------------------------------------------------------------------------------------------------------------- */

typedef struct Member {
    const FkdTable* t;
    int sub;          /* the row inside an arena's rows */
    const FkdField* f;
    char key[64];
} Member;

static Member* g_mem;
static int g_nmem = -1;

static void members_init(void)
{
    static const char* const tabs[] = { "arena_place", "arena_fog", "arena_light", "arena_camera" };
    int pass, k, s, fi, n = 0;

    if (g_nmem >= 0) {
        return;
    }
    for (pass = 0; pass < 2; pass++) {
        n = 0;
        for (k = 0; k < 4; k++) {
            const FkdTable* t = fkd_table_find(tabs[k]);
            int per;

            if (t == NULL) {
                continue;
            }
            per = t->rows / FKA_DISC_ARENAS;
            for (s = 0; s < per; s++) {
                for (fi = 0; fi < t->nf; fi++) {
                    if (t->f[fi].width == 0) {
                        continue;
                    }
                    if (pass == 1) {
                        g_mem[n].t = t;
                        g_mem[n].sub = s;
                        g_mem[n].f = &t->f[fi];
                        fkd_field_key(t, s, &t->f[fi], g_mem[n].key, sizeof(g_mem[n].key));
                    }
                    n++;
                }
            }
        }
        if (pass == 0) {
            g_mem = (Member*)calloc((size_t)(n > 0 ? n : 1), sizeof(Member));
        }
    }
    g_nmem = n;
}

int fka_member_count(void)
{
    members_init();
    return g_nmem;
}

static int row_of(const FkdTable* t, int arena, int sub)
{
    return arena * (t->rows / FKA_DISC_ARENAS) + sub;
}

void fka_member(int i, int arena, const FkdTable** t, int* row, const FkdField** f, char* key, size_t n)
{
    members_init();
    if (i < 0 || i >= g_nmem) {
        *t = NULL;
        *f = NULL;
        *row = 0;
        if (key != NULL && n > 0) {
            key[0] = '\0';
        }
        return;
    }
    *t = g_mem[i].t;
    *f = g_mem[i].f;
    *row = row_of(g_mem[i].t, arena, g_mem[i].sub);
    if (key != NULL) {
        snprintf(key, n, "%s", g_mem[i].key);
    }
}

static int member_index(const char* key)
{
    int i;

    members_init();
    for (i = 0; i < g_nmem; i++) {
        if (strcmp(g_mem[i].key, key) == 0) {
            return i;
        }
    }
    return -1;
}

int fka_member_find(const char* key, const FkdTable** t, int* row, const FkdField** f)
{
    int i = member_index(key);

    if (i < 0) {
        return 0;
    }
    *t = g_mem[i].t;
    *f = g_mem[i].f;
    *row = row_of(g_mem[i].t, 0, g_mem[i].sub);
    return 1;
}

static int is_model_id(const Member* m)
{
    return strcmp(m->t->key, "arena_place") == 0 && strcmp(m->f->key, "model_id") == 0;
}

static int32_t base_of(const FkdDb* db, const FkaArena* a, int i)
{
    const Member* m = &g_mem[i];

    if (a->donor >= 0 && a->donor <= FKA_DONOR_LAST && db != NULL) {
        return fkd_get(db, m->t, row_of(m->t, a->donor, m->sub), m->f, 1);
    }
    return is_model_id(m) ? MODEL_ID_NONE : 0;
}

int32_t fka_base(const FkdDb* db, const FkaArena* a, const char* key)
{
    int i = member_index(key);

    return i >= 0 ? base_of(db, a, i) : 0;
}

static int edit_index(const FkaArena* a, const char* key)
{
    int i;

    for (i = 0; i < a->nedit; i++) {
        if (strcmp(a->edit[i].key, key) == 0) {
            return i;
        }
    }
    return -1;
}

int32_t fka_get(const FkdDb* db, const FkaArena* a, const char* key)
{
    int e = edit_index(a, key);

    return e >= 0 ? a->edit[e].v : fka_base(db, a, key);
}

int fka_edited(const FkaArena* a, const char* key)
{
    return edit_index(a, key) >= 0;
}

void fka_revert(FkaArena* a, const char* key)
{
    int e = edit_index(a, key);

    if (e >= 0) {
        a->edit[e] = a->edit[--a->nedit];
    }
}

int fka_set(const FkdDb* db, FkaArena* a, const char* key, int64_t v, char* why, size_t n)
{
    int i = member_index(key), e;

    if (i < 0) {
        snprintf(why, n, "no member %s in an arena", key);
        return 0;
    }
    if (!fkd_check(NULL, g_mem[i].f, v, why, n)) {
        return 0;
    }
    e = edit_index(a, key);
    if ((int32_t)v == base_of(db, a, i)) {
        if (e >= 0) {
            a->edit[e] = a->edit[--a->nedit];
        }
        return 1;
    }
    if (e < 0) {
        if (a->nedit == a->capedit) {
            a->capedit = a->capedit ? a->capedit * 2 : 16;
            a->edit = (FkaEdit*)realloc(a->edit, sizeof(FkaEdit) * (size_t)a->capedit);
        }
        e = a->nedit++;
        snprintf(a->edit[e].key, sizeof(a->edit[e].key), "%s", key);
    }
    a->edit[e].v = (int32_t)v;
    return 1;
}

void fka_masks(const FkdDb* db, const FkaArena* a, uint16_t m[5])
{
    static const char* const keys[5] = { "cursor_mask.0", "cursor_mask.1", "cursor_mask.2", "cursor_mask_b", "cursor_mask_c" };
    int i;

    for (i = 0; i < 5; i++) {
        m[i] = (uint16_t)fka_get(db, a, keys[i]);
    }
}

void fka_set_donor(const FkdDb* db, FkaArena* a, int donor)
{
    int i;
    const FkdTable* t = fkd_table_find("arena_place");
    int fi = t != NULL ? fkd_field_find(t, "model_id") : -1;

    a->donor = donor >= 0 && donor <= FKA_DONOR_LAST ? donor : -1;
    for (i = 0; i < FKA_PLACES; i++) {
        memset(&a->piece[i], 0, sizeof(a->piece[i]));
        if (a->donor >= 0 && db != NULL && fi >= 0) {
            int id = fkd_get(db, t, row_of(t, a->donor, i), &t->f[fi], 1);

            /* the retail scenery model ids are 100 * arena + piece (17 and 18 reuse 14's) */
            if (id != MODEL_ID_NONE && id >= 0 && id < 1700) {
                a->piece[i].kind = FKA_PIECE_BATTLE;
                a->piece[i].a = id / 100;
                a->piece[i].p = id % 100;
            }
        }
    }
}

/* ---- pieces ---------------------------------------------------------------------------------------------------------------- */

int fka_parse_piece(const char* s, FkaPiece* out, char* why, size_t n)
{
    memset(out, 0, sizeof(*out));
    if (s == NULL || s[0] == '\0') {
        snprintf(why, n, "an empty piece");
        return 0;
    }
    if (strncmp(s, "battle:", 7) == 0 || strncmp(s, "local:", 6) == 0) {
        int battle = s[0] == 'b', a = -1, p = -1;
        char tail = 0;

        if (sscanf(s + (battle ? 7 : 6), "%d:%d%c", &a, &p, &tail) != 2 || p < 0 || p >= FKA_PLACES) {
            snprintf(why, n, "\"%s\": a reference is %s:<%s>:<piece 0-19>", s, battle ? "battle" : "local", battle ? "arena 0-18" : "stage 0-26");
            return 0;
        }
        if (battle ? (a < 0 || a > FKA_DONOR_LAST) : (a < 0 || a > 26)) {
            snprintf(why, n, "\"%s\": %s %d does not exist (%s)", s, battle ? "arena" : "stage", a, battle ? "0 to 18" : "0 to 26");
            return 0;
        }
        out->kind = battle ? FKA_PIECE_BATTLE : FKA_PIECE_LOCAL;
        out->a = a;
        out->p = p;
        return 1;
    }
    if (s[0] == '/' || s[0] == '\\' || strchr(s, ':') != NULL || strstr(s, "..") != NULL) {
        snprintf(why, n, "\"%s\": a piece file is a path inside the mod folder", s);
        return 0;
    }
    out->kind = FKA_PIECE_FILE;
    snprintf(out->path, sizeof(out->path), "%s", s);
    return 1;
}

void fka_piece_text(const FkaPiece* p, char* out, size_t n)
{
    switch (p->kind) {
    case FKA_PIECE_BATTLE: snprintf(out, n, "battle:%d:%d", p->a, p->p); break;
    case FKA_PIECE_LOCAL: snprintf(out, n, "local:%d:%d", p->a, p->p); break;
    case FKA_PIECE_FILE: snprintf(out, n, "%s", p->path); break;
    default: snprintf(out, n, "%s", ""); break;
    }
}

/* ---- data/arena.toml --------------------------------------------------------------------------------------------------------- */

static int arena_cmp(const void* x, const void* y)
{
    return ((const FkaArena*)x)->id - ((const FkaArena*)y)->id;
}

void fka_toml(const FkdDb* db, const FkaSet* s, FkaFilePath file_path, void* ctx, FkdBuf* out)
{
    FkaArena* v;
    int i, k, m;

    fkd_buf_puts(out, "# New battle arenas: each starts as a copy of its donor (a retail arena: scenery, fog, lights, battle camera) or empty;\n"
                      "# scenery.<n> is placement n's piece; the other entries are what differs from the start.\n");
    if (s->n == 0) {
        return;
    }
    v = (FkaArena*)malloc(sizeof(FkaArena) * (size_t)s->n);
    memcpy(v, s->v, sizeof(FkaArena) * (size_t)s->n);
    qsort(v, (size_t)s->n, sizeof(FkaArena), arena_cmp);
    members_init();
    for (i = 0; i < s->n; i++) {
        const FkaArena* a = &v[i];

        fkd_buf_printf(out, "\n[new_arena.%d]\n", a->id);
        if (a->donor >= 0) {
            fkd_buf_printf(out, "donor = %d\n", a->donor);
        }
        if (a->like >= 0) {
            fkd_buf_printf(out, "like = %d\n", a->like);
        }
        for (k = 0; k < FKA_PLACES; k++) {
            char t[220];
            const char* path = NULL;

            if (a->piece[k].kind == FKA_PIECE_NONE) {
                continue;
            }
            if (a->piece[k].kind == FKA_PIECE_FILE && file_path != NULL) {
                path = file_path(ctx, a->id, k);
            }
            if (path != NULL) {
                snprintf(t, sizeof(t), "%s", path);
            } else {
                fka_piece_text(&a->piece[k], t, sizeof(t));
            }
            fkd_buf_printf(out, "scenery.%d = \"%s\"\n", k, t);
        }
        /* the edits in the member order */
        for (m = 0; m < g_nmem; m++) {
            int e = edit_index(a, g_mem[m].key);

            if (e >= 0) {
                fkd_buf_printf(out, "%s = ", g_mem[m].key);
                fkd_file_value(db, g_mem[m].t, row_of(g_mem[m].t, 0, g_mem[m].sub), g_mem[m].f, a->edit[e].v, out);
                fkd_buf_puts(out, "\n");
            }
        }
    }
    free(v);
}

static void trim(char* s)
{
    size_t n = strlen(s), a = 0;

    while (n > 0 && isspace((unsigned char)s[n - 1])) {
        s[--n] = '\0';
    }
    while (s[a] != '\0' && isspace((unsigned char)s[a])) {
        a++;
    }
    if (a > 0) {
        memmove(s, s + a, n - a + 1);
    }
}

/* The value text without a trailing comment (a '#' outside a string). */
static void cut_comment(char* s)
{
    int in = 0;
    char* p;

    for (p = s; *p; p++) {
        if (*p == '"') {
            in = !in;
        } else if (*p == '#' && !in) {
            *p = '\0';
            break;
        }
    }
    trim(s);
}

static int parse_num(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, const char* text, int64_t* v, char* why, size_t n)
{
    char* end = NULL;

    if (db != NULL) {
        return fkd_parse(db, t, row, f, text, v, why, n);
    }
    if (f->type == FKD_T_INT || f->type == FKD_T_HEX) {
        long long x = strtoll(text, &end, 0);

        if (end != text && *end == '\0') {
            *v = x;
            return 1;
        }
    }
    snprintf(why, n, "needs the disc to read");
    return 0;
}

static int set_member_text(const FkdDb* db, FkaArena* a, const char* key, char* val, char* why, size_t n)
{
    const FkdTable* t;
    const FkdField* f;
    int row;
    int64_t v;

    if (fka_member_find(key, &t, &row, &f)) {
        if (!parse_num(db, t, row, f, val, &v, why, n)) {
            return 0;
        }
        return fka_set(db, a, key, v, why, n);
    }
    /* an array for a group of members: cursor_mask = [0, 1023, 0], pos = [x, y, z] */
    if (val[0] == '[') {
        char* p = val + 1;
        int k = 0;
        char* close = strrchr(val, ']');

        if (close == NULL) {
            snprintf(why, n, "%s: an array without its ]", key);
            return 0;
        }
        *close = '\0';
        for (;;) {
            char item[64], sub[96];
            char* comma = strchr(p, ',');
            size_t len = comma != NULL ? (size_t)(comma - p) : strlen(p);

            if (len >= sizeof(item)) {
                len = sizeof(item) - 1;
            }
            memcpy(item, p, len);
            item[len] = '\0';
            trim(item);
            if (item[0] != '\0') {
                snprintf(sub, sizeof(sub), "%s.%d", key, k);
                if (!fka_member_find(sub, &t, &row, &f)) {
                    snprintf(why, n, "no member %s in an arena", sub);
                    return 0;
                }
                if (!parse_num(db, t, row, f, item, &v, why, n) || !fka_set(db, a, sub, v, why, n)) {
                    return 0;
                }
                k++;
            }
            if (comma == NULL) {
                break;
            }
            p = comma + 1;
        }
        return 1;
    }
    snprintf(why, n, "no member %s in an arena", key);
    return 0;
}

int fka_read_toml(const FkdDb* db, const char* text, size_t len, const char* mod, FkaSet* out, FkdDiag* d)
{
    const char* p = text;
    const char* end = text + len;
    FkaArena* cur = NULL;
    int line = 0, count = 0;
    char why[300];

    while (p < end) {
        const char* e = memchr(p, '\n', (size_t)(end - p));
        size_t n = e != NULL ? (size_t)(e - p) : (size_t)(end - p);
        char buf[1024];
        char* eq;

        line++;
        if (n >= sizeof(buf)) {
            n = sizeof(buf) - 1;
        }
        memcpy(buf, p, n);
        buf[n] = '\0';
        p = e != NULL ? e + 1 : end;
        trim(buf);
        if (buf[0] == '\0' || buf[0] == '#') {
            continue;
        }
        if (buf[0] == '[') {
            int id = -1;
            char tail = 0;

            cur = NULL;
            if (sscanf(buf, "[new_arena.%d%c", &id, &tail) == 2 && tail == ']') {
                if (id < FKA_ID_FIRST || id > FKA_ID_LAST) {
                    if (d != NULL) {
                        fkd_diag(d, 2, line, "new_arena.%d: the id is 19 (the game's empty arena) or 20 to 49 (0 to 18: change them with [arena.N])", id);
                    }
                    continue;
                }
                cur = fka_find(out, id);
                if (cur != NULL) {
                    int idx = (int)(cur - out->v);

                    fka_remove(out, idx);
                }
                cur = fka_add(out, id);
                cur->line = line;
                snprintf(cur->mod, sizeof(cur->mod), "%s", mod != NULL ? mod : "");
                count++;
            }
            continue;
        }
        if (cur == NULL) {
            continue;
        }
        eq = strchr(buf, '=');
        if (eq == NULL) {
            if (d != NULL) {
                fkd_diag(d, 2, line, "new_arena.%d: a line without =", cur->id);
            }
            continue;
        }
        *eq = '\0';
        {
            char key[96], val[900];

            snprintf(key, sizeof(key), "%s", buf);
            snprintf(val, sizeof(val), "%s", eq + 1);
            trim(key);
            cut_comment(val);
            if (strcmp(key, "donor") == 0 || strcmp(key, "like") == 0) {
                char* q = NULL;
                long v = strtol(val, &q, 0);

                if (q == val || *q != '\0') {
                    if (d != NULL) {
                        fkd_diag(d, 2, line, "new_arena.%d: %s takes a number", cur->id, key);
                    }
                } else if (key[0] == 'd') {
                    if (v < 0 || v > FKA_DONOR_LAST) {
                        if (d != NULL) {
                            fkd_diag(d, 2, line, "new_arena.%d: donor %ld is not a retail arena with a camera (0 to 18)", cur->id, v);
                        }
                    } else {
                        cur->donor = (int)v; /* the pieces stay as the file gives them */
                    }
                } else if (v < 0 || v > 19) {
                    if (d != NULL) {
                        fkd_diag(d, 2, line, "new_arena.%d: like %ld is not a retail arena (0 to 19)", cur->id, v);
                    }
                } else {
                    cur->like = (int)v;
                }
            } else if (strncmp(key, "scenery.", 8) == 0) {
                char* q = NULL;
                long k = strtol(key + 8, &q, 10);
                size_t vl = strlen(val);

                if (q == key + 8 || *q != '\0' || k < 0 || k >= FKA_PLACES) {
                    if (d != NULL) {
                        fkd_diag(d, 2, line, "new_arena.%d: %s: placements are 0 to 19", cur->id, key);
                    }
                } else if (vl < 2 || val[0] != '"' || val[vl - 1] != '"') {
                    if (d != NULL) {
                        fkd_diag(d, 2, line, "new_arena.%d: %s takes a quoted file or reference", cur->id, key);
                    }
                } else {
                    val[vl - 1] = '\0';
                    if (!fka_parse_piece(val + 1, &cur->piece[k], why, sizeof(why)) && d != NULL) {
                        fkd_diag(d, 2, line, "new_arena.%d: %s: %s", cur->id, key, why);
                    }
                }
            } else if (!set_member_text(db, cur, key, val, why, sizeof(why))) {
                if (d != NULL) {
                    fkd_diag(d, db == NULL && strstr(why, "needs the disc") != NULL ? 0 : 2, line, "new_arena.%d: %s: %s", cur->id, key, why);
                }
            }
        }
    }
    return count;
}

static char* read_text(const char* path, size_t* n)
{
    FILE* f = fopen(path, "rb");
    long sz;
    char* b;

    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    b = (char*)malloc((size_t)sz + 1);
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f);
        free(b);
        return NULL;
    }
    fclose(f);
    b[sz] = '\0';
    *n = (size_t)sz;
    return b;
}

int fka_read_requires(const char* dir, char out[][64], int max)
{
    char path[1024], *t, *line;
    size_t n = 0;
    int count = 0;

    snprintf(path, sizeof(path), "%s/mod.ini", dir);
    t = read_text(path, &n);
    if (t == NULL) {
        return 0;
    }
    for (line = strtok(t, "\n"); line != NULL; line = strtok(NULL, "\n")) {
        char buf[600];
        char* eq;
        char* item;

        snprintf(buf, sizeof(buf), "%s", line);
        cut_comment(buf);
        eq = strchr(buf, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        trim(buf);
        if (strcmp(buf, "requires") != 0) {
            continue;
        }
        for (item = eq + 1;;) {
            char* comma = strchr(item, ',');
            char name[64];
            size_t len = comma != NULL ? (size_t)(comma - item) : strlen(item);

            if (len >= sizeof(name)) {
                len = sizeof(name) - 1;
            }
            memcpy(name, item, len);
            name[len] = '\0';
            trim(name);
            if (name[0] != '\0' && count < max) {
                snprintf(out[count++], 64, "%s", name);
            }
            if (comma == NULL) {
                break;
            }
            item = comma + 1;
        }
    }
    free(t);
    return count;
}

int fka_read_mod(const FkdDb* db, const char* dir, const char* mod, FkaSet* out, FkdDiag* d, char* why, size_t why_size)
{
    char data[1024], name[128];
    const char* base = dir + strlen(dir);
    int count = 0;

    while (base > dir && base[-1] != '/' && base[-1] != '\\') {
        base--;
    }
    snprintf(name, sizeof(name), "%s", mod != NULL && mod[0] != '\0' ? mod : base);
    snprintf(data, sizeof(data), "%s/data", dir);
    {
#ifdef _WIN32
        char pat[1100];
        struct _finddata_t fd;
        intptr_t h;

        snprintf(pat, sizeof(pat), "%s/*.toml", data);
        h = _findfirst(pat, &fd);
        if (h == -1) {
            snprintf(why, why_size, "%s has no data/*.toml file", dir);
        } else {
            do {
                char p[1400];
                size_t n = 0;
                char* t;

                snprintf(p, sizeof(p), "%s/%s", data, fd.name);
                t = read_text(p, &n);
                if (t != NULL) {
                    count += fka_read_toml(db, t, n, name, out, d);
                    free(t);
                }
            } while (_findnext(h, &fd) == 0);
            _findclose(h);
        }
#else
        DIR* dd = opendir(data);
        struct dirent* e;

        if (dd == NULL) {
            snprintf(why, why_size, "%s has no data folder", dir);
        } else {
            while ((e = readdir(dd)) != NULL) {
                size_t l = strlen(e->d_name);
                char p[1400];
                size_t n = 0;
                char* t;

                if (l < 6 || strcmp(e->d_name + l - 5, ".toml") != 0) {
                    continue;
                }
                snprintf(p, sizeof(p), "%s/%s", data, e->d_name);
                t = read_text(p, &n);
                if (t != NULL) {
                    count += fka_read_toml(db, t, n, name, out, d);
                    free(t);
                }
            }
            closedir(dd);
        }
#endif
    }
    out->nreq = fka_read_requires(dir, out->needs, FKA_REQUIRES_MAX);
    snprintf(out->mod, sizeof(out->mod), "%s", name);
    return count;
}

int fka_read_siblings(const FkdDb* db, const char* dir, FkaSet** out)
{
    char parent[1024];
    const char* base = dir + strlen(dir);
    int n = 0, cap = 0;
    size_t pl;

    *out = NULL;
    while (base > dir && base[-1] != '/' && base[-1] != '\\') {
        base--;
    }
    pl = (size_t)(base - dir);
    if (pl == 0 || pl >= sizeof(parent)) {
        return 0;
    }
    memcpy(parent, dir, pl - 1);
    parent[pl - 1] = '\0';
    {
#ifdef _WIN32
        char pat[1100];
        struct _finddata_t fd;
        intptr_t h;

        snprintf(pat, sizeof(pat), "%s/*", parent);
        h = _findfirst(pat, &fd);
        if (h == -1) {
            return 0;
        }
        do {
            const char* name = fd.name;
            int isdir = (fd.attrib & _A_SUBDIR) != 0;
#else
        DIR* dd = opendir(parent);
        struct dirent* e;

        if (dd == NULL) {
            return 0;
        }
        while ((e = readdir(dd)) != NULL) {
            const char* name = e->d_name;
            int isdir = 1;
#endif
            char sub[1400], ini[1500];
            FILE* f;

            if (!isdir || name[0] == '.' || strcmp(name, base) == 0) {
                continue;
            }
            snprintf(sub, sizeof(sub), "%s/%s", parent, name);
            snprintf(ini, sizeof(ini), "%s/mod.ini", sub);
            f = fopen(ini, "rb");
            if (f == NULL) {
                continue;
            }
            fclose(f);
            if (n == cap) {
                cap = cap ? cap * 2 : 8;
                *out = (FkaSet*)realloc(*out, sizeof(FkaSet) * (size_t)cap);
            }
            memset(&(*out)[n], 0, sizeof(FkaSet));
            {
                char why[200];

                fka_read_mod(db, sub, name, &(*out)[n], NULL, why, sizeof(why));
            }
            n++;
#ifdef _WIN32
        } while (_findnext(h, &fd) == 0);
        _findclose(h);
#else
        }
        closedir(dd);
#endif
    }
    return n;
}

FkdDb* fka_open_disc_db(const char* iso, char* why, size_t n)
{
    FkDisc d;
    uint8_t* b;
    size_t sz = 0;
    FkdDb* db;

    if (!fk_disc_open(&d, iso, 2, NULL)) {
        snprintf(why, n, "%s is not a plain disc image of the game", iso);
        return NULL;
    }
    b = fk_disc_original(&d, FK_DOL_PATH, -1, &sz);
    fk_disc_close(&d);
    if (b == NULL) {
        snprintf(why, n, "cannot read main.dol of %s", iso);
        return NULL;
    }
    db = fkd_db_open(b, sz, why, n);
    free(b);
    return db;
}

int fka_view_of_folder(const FkdDb* db, const char* dir, FkaView* v, FkdDiag* d, char* why, size_t n)
{
    FkaSet own;
    FkaSet* sib = NULL;
    const FkaSet** ptr;
    int ns, i, r;

    memset(&own, 0, sizeof(own));
    r = fka_read_mod(db, dir, NULL, &own, d, why, n);
    if (r < 0) {
        return 0;
    }
    own.mod[0] = '\0';
    for (i = 0; i < own.n; i++) {
        own.v[i].mod[0] = '\0';
    }
    ns = fka_read_siblings(db, dir, &sib);
    ptr = (const FkaSet**)malloc(sizeof(FkaSet*) * (size_t)(ns > 0 ? ns : 1));
    for (i = 0; i < ns; i++) {
        ptr[i] = &sib[i];
    }
    if (d != NULL) {
        fka_check(db, &own, d);
    }
    fka_view(db, &own, ptr, ns, v);
    for (i = 0; i < ns; i++) {
        fka_set_free(&sib[i]);
    }
    free(sib);
    free(ptr);
    fka_set_free(&own);
    return 1;
}

/* ---- checks ---------------------------------------------------------------------------------------------------------------- */

int fka_camera_ok(const FkdDb* db, const FkaArena* a, char* why, size_t n)
{
    uint16_t m[5];
    char w[200];

    if (db == NULL && a->donor >= 0 && a->nedit == 0) {
        return 1; /* the donor's masks, as the disc has them (they pass) */
    }
    fka_masks(db, a, m);
    if (!fkd_arena_masks_ok(fka_like(a), m, w, sizeof(w))) {
        snprintf(why, n, "%s%s, so the battle camera's cursor search would never end: every battle in arena %d would hang", w,
                 fka_like(a) == 14 || fka_like(a) == 17 || fka_like(a) == 18 ? " (like 14, 17 and 18 start the cursor at column 2)" : "",
                 a->id);
        return 0;
    }
    return 1;
}

void fka_check(const FkdDb* db, const FkaSet* s, FkdDiag* d)
{
    int i, j, k;
    char why[300];

    for (i = 0; i < s->n; i++) {
        const FkaArena* a = &s->v[i];
        int pieces = 0;

        if (a->id < FKA_ID_FIRST || a->id > FKA_ID_LAST) {
            fkd_diag(d, 2, a->line, "arena %d: a new arena's id is 19 or 20 to 49", a->id);
        }
        for (j = 0; j < i; j++) {
            if (s->v[j].id == a->id) {
                fkd_diag(d, 2, a->line, "arena %d is defined twice", a->id);
            }
        }
        if (a->donor > FKA_DONOR_LAST) {
            fkd_diag(d, 2, a->line, "arena %d: donor %d is not a retail arena with a camera (0 to 18)", a->id, a->donor);
        }
        if (a->like > 19) {
            fkd_diag(d, 2, a->line, "arena %d: like %d is not a retail arena (0 to 19)", a->id, a->like);
        }
        for (k = 0; k < FKA_PLACES; k++) {
            pieces += a->piece[k].kind != FKA_PIECE_NONE;
        }
        if (!fka_camera_ok(db, a, why, sizeof(why))) {
            fkd_diag(d, 2, a->line, "arena %d: %s%s", a->id, why,
                     a->donor < 0 ? " (an arena without a donor has no camera: give it the cursor masks and camera positions)" : "");
        }
        if (pieces == 0) {
            fkd_diag(d, 1, a->line, "arena %d has no scenery piece: its battles are fought on an empty ground", a->id);
        }
        if (a->donor < 0 && db != NULL) {
            int nonzero = 0;

            members_init();
            for (k = 0; k < g_nmem; k++) {
                if (strncmp(g_mem[k].key, "cam_pos_", 8) == 0 && fka_get(db, a, g_mem[k].key) != 0) {
                    nonzero = 1;
                    break;
                }
            }
            if (!nonzero) {
                fkd_diag(d, 1, a->line, "arena %d has no donor and no camera position: the battle camera stays at the ground's middle", a->id);
            }
        }
    }
}

/* ---- the view -------------------------------------------------------------------------------------------------------------- */

static const char* const k_retail[19] = { "road",          "forest",        "shore",          "river",         "desert",
                                          "mountains",     "base arena 6",  "base arena 7",   "base arena 8",  "base arena 9",
                                          "base arena 10", "base arena 11", "base arena 12",  "base arena 13", "base arena 14",
                                          "wasteland",     "field",         "river (reads as 3)", "God summon" };

void fka_view(const FkdDb* db, const FkaSet* own, const FkaSet* const* others, int nothers, FkaView* v)
{
    int id, i, r;
    char why[300];
    int missing = -1; /* a required mod the caller does not know (not installed) */

    memset(v, 0, sizeof(*v));
    for (id = 0; id < 256; id++) {
        v->like[id] = -1;
        if (id <= FKA_DONOR_LAST) {
            v->usable[id] = 1;
            v->like[id] = (signed char)id;
            snprintf(v->label[id], sizeof(v->label[id]), "Arena %d (%s)", id, k_retail[id]);
        } else if (id == 19) {
            snprintf(v->why[id], sizeof(v->why[id]), "arena 19 has no battle camera, so a battle in it would hang as it starts (a mod can take it over "
                                                     "with a [new_arena.19] entry)");
            snprintf(v->label[id], sizeof(v->label[id]), "Arena 19 (no camera)");
        } else if (id <= FKA_ID_LAST) {
            snprintf(v->why[id], sizeof(v->why[id]), "arena %d is not defined (the mod has no [new_arena] entry for it), so a battle in it would crash", id);
            snprintf(v->label[id], sizeof(v->label[id]), "Arena %d (not defined)", id);
        } else if (id == 0x63) {
            snprintf(v->why[id], sizeof(v->why[id]), "id 99 is the wall, not an arena");
            snprintf(v->label[id], sizeof(v->label[id]), "Wall");
        } else {
            snprintf(v->why[id], sizeof(v->why[id]), "there is no arena %d (0 to 18 are the game's, 19 to 49 a mod's), so a battle in it would crash", id);
            snprintf(v->label[id], sizeof(v->label[id]), "Id %d (no arena)", id);
        }
    }
    /* the arenas of the required mods: the first on the line gives an arena */
    for (r = 0; own != NULL && r < own->nreq; r++) {
        int found = 0;

        for (i = 0; i < nothers; i++) {
            const FkaSet* o = others[i];
            int k;

            if (o == NULL || strcmp(o->mod, own->needs[r]) != 0) {
                continue;
            }
            found = 1;
            for (k = 0; k < o->n; k++) {
                const FkaArena* a = &o->v[k];

                if (a->id < FKA_ID_FIRST || a->id > FKA_ID_LAST || v->usable[a->id] || fka_find_c(own, a->id) != NULL) {
                    continue;
                }
                if (fka_camera_ok(db, a, why, sizeof(why))) {
                    v->usable[a->id] = 1;
                    v->like[a->id] = (signed char)fka_like(a);
                    snprintf(v->from[a->id], sizeof(v->from[a->id]), "%s", a->mod);
                    snprintf(v->label[a->id], sizeof(v->label[a->id]), "Arena %d (like %d, %s)", a->id, fka_like(a), a->mod);
                }
            }
        }
        if (!found && missing < 0) {
            missing = r;
        }
    }
    /* the mod's own arenas */
    for (i = 0; own != NULL && i < own->n; i++) {
        const FkaArena* a = &own->v[i];

        if (a->id < FKA_ID_FIRST || a->id > FKA_ID_LAST) {
            continue;
        }
        v->from[a->id][0] = '\0';
        if (fka_camera_ok(db, a, why, sizeof(why))) {
            v->usable[a->id] = 1;
            v->like[a->id] = (signed char)fka_like(a);
            snprintf(v->label[a->id], sizeof(v->label[a->id]), "Arena %d (like %d)", a->id, fka_like(a));
        } else {
            v->usable[a->id] = 0;
            snprintf(v->why[a->id], sizeof(v->why[a->id]), "arena %d's cursor masks are refused: %s", a->id, why);
            snprintf(v->label[a->id], sizeof(v->label[a->id]), "Arena %d (camera refused)", a->id);
        }
    }
    /* hints for the arenas the mod cannot use */
    for (id = FKA_ID_FIRST; id <= FKA_ID_LAST; id++) {
        size_t l;

        if (v->usable[id] || (own != NULL && fka_find_c(own, id) != NULL)) {
            continue;
        }
        l = strlen(v->why[id]);
        for (i = 0; i < nothers; i++) {
            const FkaSet* o = others[i];

            if (o != NULL && fka_find_c(o, id) != NULL) {
                snprintf(v->why[id] + l, sizeof(v->why[id]) - l, "; \"%s\" defines arena %d: add requires = %s to this mod's mod.ini to use it", o->mod, id,
                         o->mod);
                break;
            }
        }
        l = strlen(v->why[id]);
        if (missing >= 0 && i == nothers) {
            snprintf(v->why[id] + l, sizeof(v->why[id]) - l, "; the mod requires \"%s\", which is not installed", own->needs[missing]);
        }
    }
}
