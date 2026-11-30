/*
 * fk_data: the command-line twin of the Falsebound Kingdom Toolkit's Text & Data tab (DATA.md). Reads the game's tables and text bank
 * from main.dol (inside a plain disc image, or a main.dol file), writes edits files, applies them and writes the edited main.dol,
 * a patched copy of the image or an .fkp patch file (through fk_iso, as fk_isotool does).
 *
 *   fk_data dump <iso|dol> [-o <file.toml>] [--table <name>] [--no-text] [--no-tables]
 *   fk_data diff <iso|dol> <patched iso|dol> [-o <edits.toml>]
 *   fk_data check <iso|dol> <edits.toml>...
 *   fk_data apply <iso|dol> <edits.toml>... [--out-dol <main.dol>] [--out-iso <new.iso>] [--out-fkp <mod.fkp>] [--name <text>]
 *   fk_data text <iso|dol> <id>[,<id>...]|all
 *   fk_data fields [--markdown]
 *   fk_data roundtrip <iso|dol>
 */
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fkd.h"
#include "isotool/fk_iso.h"

static int g_no_verify;

static void usage(void)
{
    printf("fk_data dump <iso|main.dol> [-o <file.toml>] [--table <name>] [--no-text] [--no-tables]   every value and message\n"
           "fk_data diff <iso|main.dol> <patched iso|main.dol> [-o <edits.toml>]                        the edits between two\n"
           "fk_data check <iso|main.dol> <edits.toml>...                                                read and check edits files\n"
           "fk_data apply <iso|main.dol> <edits.toml>... [--out-dol <main.dol>] [--out-iso <new.iso>] [--out-fkp <mod.fkp>] [--name <text>]\n"
           "fk_data text <iso|main.dol> <id>[,<id>...]|all                                             messages in the toolkit's notation\n"
           "fk_data fields [--markdown]                                                                 every table and member\n"
           "fk_data roundtrip <iso|main.dol>                                                            dump, re-apply, compare\n"
           "Options: --no-verify (accept a disc or main.dol that is not the retail one). The image is only read.\n"
           "Dumps contain the game's own data and text: keep them for yourself, share edits files or .fkp patches.\n");
}

static int ends_with(const char* s, const char* e)
{
    size_t a = strlen(s), b = strlen(e);

    if (a < b) {
        return 0;
    }
    for (size_t i = 0; i < b; i++) {
        char x = s[a - b + i], y = e[i];

        if (x >= 'A' && x <= 'Z') {
            x = (char)(x - 'A' + 'a');
        }
        if (x != y) {
            return 0;
        }
    }
    return 1;
}

static void log_fn(void* ctx, int level, const char* line)
{
    (void)ctx;
    fprintf(level >= FK_WARN ? stderr : stdout, "%s%s\n", level == FK_ERROR ? "error: " : (level == FK_WARN ? "warning: " : ""), line);
}

static const FkLog g_log = { log_fn, NULL };

/* main.dol of a disc image (check: 1 retail, 2 any GYFEA4) or of a file. */
static uint8_t* read_dol(const char* path, int check, size_t* n)
{
    if (ends_with(path, ".dol")) {
        uint8_t* b = fk_read_local(path, n);

        if (b == NULL) {
            fprintf(stderr, "error: cannot read %s\n", path);
        }
        return b;
    } else {
        FkDisc d;
        uint8_t* b;

        if (!fk_disc_open(&d, path, g_no_verify ? 0 : check, &g_log)) {
            return NULL;
        }
        b = fk_disc_original(&d, FK_DOL_PATH, -1, n);
        fk_disc_close(&d);
        if (b == NULL) {
            fprintf(stderr, "error: cannot read main.dol of %s\n", path);
        }
        return b;
    }
}

static FkdDb* open_db(const char* path, int check)
{
    size_t n = 0;
    uint8_t* b = read_dol(path, check, &n);
    char err[300];
    FkdDb* db;

    if (b == NULL) {
        return NULL;
    }
    db = fkd_db_open(b, n, err, sizeof(err));
    free(b);
    if (db == NULL) {
        fprintf(stderr, "error: %s: %s\n", path, err);
        return NULL;
    }
    if (!fkd_db_retail(db)) {
        fprintf(stderr, "warning: %s: main.dol is not the retail one; its own values are the originals\n", path);
    }
    return db;
}

static int write_out(const char* path, const char* text, size_t n)
{
    FILE* f;

    if (path == NULL) {
        fwrite(text, 1, n, stdout);
        return 1;
    }
    f = fopen(path, "wb");
    if (f == NULL || fwrite(text, 1, n, f) != n) {
        fprintf(stderr, "error: cannot write %s\n", path);
        if (f != NULL) {
            fclose(f);
        }
        return 0;
    }
    fclose(f);
    fprintf(stderr, "wrote %s (%zu bytes)\n", path, n);
    return 1;
}

static void print_budget(const FkdDb* db)
{
    FkdBudget b;

    fkd_text_budget(db, &b);
    printf("text: %d message(s) edited; %u of %u bytes in message order", b.changed, b.used * 2, b.capacity * 2);
    if (b.fits == 1) {
        printf(" (%d bytes free, %d with repeated text shared); %s\n", (int)(b.capacity - b.used) * 2, (int)(b.capacity - b.shared) * 2,
               b.changed == 0 ? "nothing to write" : (b.layout == 0 ? "unedited messages stay where they are" : "the messages are repacked in order"));
    } else if (b.fits == 2) {
        printf(": too long in order; with repeated text shared %u bytes, fits (%u free)\n", b.shared * 2, (b.capacity - b.shared) * 2);
    } else {
        printf(": does NOT fit, %u bytes even with repeated text shared (%u over)\n", b.shared * 2, (b.shared - b.capacity) * 2);
    }
}

static int import_file(FkdDb* db, const char* path)
{
    size_t n = 0;
    uint8_t* b = fk_read_local(path, &n);
    FkdDiag d = { 0 };
    int k, applied;

    if (b == NULL) {
        fprintf(stderr, "error: cannot read %s\n", path);
        return 0;
    }
    applied = fkd_import(db, (const char*)b, n, &d);
    for (k = 0; k < d.n; k++) {
        fprintf(stderr, "%s:%d: %s: %s\n", path, d.v[k].line, d.v[k].level >= 2 ? "error" : (d.v[k].level == 1 ? "warning" : "note"), d.v[k].text);
    }
    free(b);
    if (d.errors > 0) {
        fprintf(stderr, "%s: %d error(s): nothing applied\n", path, d.errors);
        fkd_diag_free(&d);
        return 0;
    }
    printf("%s: %d entr%s applied\n", path, applied, applied == 1 ? "y" : "ies");
    fkd_diag_free(&d);
    return 1;
}

static void print_changes(const FkdDb* db)
{
    FkdChange* v = NULL;
    int n = fkd_changes(db, &v), k;

    for (k = 0; k < n; k++) {
        if (v[k].t != NULL) {
            char sec[64], key[96], name[160], was[64], now[64];

            fkd_row_section(v[k].t, v[k].row, sec, sizeof(sec));
            fkd_field_key(v[k].t, v[k].row, v[k].f, key, sizeof(key));
            fkd_row_name(db, v[k].t, v[k].row, name, sizeof(name));
            fkd_format(db, v[k].t, v[k].row, v[k].f, v[k].old_v, was, sizeof(was));
            fkd_format(db, v[k].t, v[k].row, v[k].f, v[k].new_v, now, sizeof(now));
            printf("  [%s] %s: %s -> %s  (%s)\n", sec, key, was, now, name);
        } else {
            FkdBuf a = { 0 }, b = { 0 };
            int w;

            fkd_text_get(db, v[k].msg, 1, &a, &w);
            fkd_text_get(db, v[k].msg, 0, &b, &w);
            printf("  text %d: \"%s\" -> \"%s\"\n", v[k].msg, a.p ? a.p : "", b.p ? b.p : "");
            fkd_buf_free(&a);
            fkd_buf_free(&b);
        }
    }
    printf("%d change(s)\n", n);
    free(v);
}

static int cmd_fields(int markdown)
{
    int ti, fi;

    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);

        static const char* const idn[4] = { "", ".<id>", ".<id>.<id>", ".<id>.<id>.<id>" };
        int nsec = t->section != NULL ? t->nsec : t->ndim, rows = 0, r;
        char pre[64] = "";

        for (r = 0; r < t->rows; r++) {
            rows += fkd_row_exists(t, r);
        }

        if (t->prefix != NULL) {
            /* "env.%d.light.%d." -> "env.<n>.light.<n>." */
            const char* s = t->prefix;
            size_t o = 0;

            while (*s != '\0' && o + 4 < sizeof(pre)) {
                if (s[0] == '%' && s[1] == 'd') {
                    o += (size_t)snprintf(pre + o, sizeof(pre) - o, "<n>");
                    s += 2;
                } else {
                    pre[o++] = *s++;
                    pre[o] = '\0';
                }
            }
        }
        if (markdown) {
            if (t->readonly) {
                printf("\n### `%s`: %s (read-only)\n\n%s Rows: %d at `0x%08X`; not written to or read from edits files.\n\n| Member | Column | Bytes | Range | "
                       "What it is |\n|---|---|---|---|---|\n",
                       t->key, t->title, t->doc, rows, t->addr);
            } else {
                printf("\n### `%s`: %s\n\n%s Rows: %d at `0x%08X`; sections `[%s%s]`%s%s%s.\n\n| Member | Column | Bytes | Range | What it is |\n|---|---|---|---|---|\n",
                       t->key, t->title, t->doc, rows, t->addr, t->section != NULL ? t->section : t->key, idn[nsec], pre[0] ? ", keys `" : "", pre,
                       pre[0] ? "<member>`" : "");
            }
        } else {
            printf("%s (%s): %d rows at 0x%08X%s\n", t->key, t->title, rows, t->addr, t->readonly ? " (read-only)" : "");
        }
        for (fi = 0; fi < t->nf; fi++) {
            const FkdField* f = &t->f[fi];
            char range[80], where[80];
            const char* wn = f->width == 4 ? (f->type == FKD_T_F32 ? " (f32)" : (f->type == FKD_T_RGBA ? " (rgba)" : " (u32)"))
                                           : (f->width == 2 ? (f->sgn ? " (s16)" : " (u16)") : "");

            fkd_field_range(f, range, sizeof(range));
            if (f->width == 0) {
                snprintf(where, sizeof(where), "message");
            } else if (f->ext_addr != 0) {
                snprintf(where, sizeof(where), "`0x%08X` + id x %u", f->ext_addr, f->ext_stride);
            } else if (f->bits != f->width * 8) {
                snprintf(where, sizeof(where), "+0x%02X%s bits %d-%d", f->off, wn, f->shift + f->bits - 1, f->shift);
            } else {
                snprintf(where, sizeof(where), "+0x%02X%s", f->off, wn);
            }
            if (markdown) {
                printf("| `%s%s` | %s | %s | %s | %s |\n", f->key, t->ndim == 0 ? ".<n>" : "", f->label, where, range, f->doc);
            } else {
                printf("  %-22s %-22s %-24s %-28s %s\n", f->key, f->label, where, range, f->doc);
            }
        }
    }
    return 0;
}

static int cmd_text(FkdDb* db, const char* which)
{
    int id;

    if (strcmp(which, "all") == 0) {
        for (id = 0; id < FKD_TEXT_MESSAGES; id++) {
            FkdBuf b = { 0 };
            int w;

            fkd_text_get(db, id, 0, &b, &w);
            printf("%d%s\t%s\n", id, w ? " (wide)" : "", b.p ? b.p : "");
            fkd_buf_free(&b);
        }
        return 0;
    }
    {
        char buf[1024];
        char* tok;

        snprintf(buf, sizeof(buf), "%s", which);
        for (tok = strtok(buf, ","); tok != NULL; tok = strtok(NULL, ",")) {
            FkdBuf b = { 0 };
            int w;
            char role[120];

            id = (int)strtol(tok, NULL, 0);
            if (!fkd_text_get(db, id, 0, &b, &w)) {
                fprintf(stderr, "error: no message %s\n", tok);
                return 1;
            }
            fkd_text_role(db, id, role, sizeof(role));
            printf("%d%s%s%s%s: %s\n", id, w ? " (wide)" : "", role[0] ? " [" : "", role, role[0] ? "]" : "", b.p ? b.p : "");
            fkd_buf_free(&b);
        }
    }
    return 0;
}

static int cmd_roundtrip(FkdDb* db, const char* path)
{
    FkdBuf all = { 0 };
    FkdDiag d = { 0 };
    size_t on = 0, n = 0;
    const uint8_t* orig = fkd_db_orig(db, &on);
    uint8_t* built;
    char why[300], err[300];
    int id, bad_text = 0, applied, ti, bad_check = 0;
    FkdDb* fresh;

    /* 1. every message through the notation and back */
    for (id = 0; id < FKD_TEXT_MESSAGES; id++) {
        uint16_t a[FKD_TEXT_MAX_GLYPHS + 512], b[FKD_TEXT_MAX_GLYPHS + 512];
        FkdBuf t = { 0 };
        int w, na = fkd_text_codes(db, id, 1, a, FKD_TEXT_MAX_GLYPHS + 512), nb;

        fkd_codes_to_text(db, a, na, &t, &w);
        nb = fkd_text_to_codes(db, t.p ? t.p : "", w, b, FKD_TEXT_MAX_GLYPHS + 512, why, sizeof(why));
        if (nb != na || memcmp(a, b, (size_t)na * sizeof(uint16_t)) != 0) {
            if (bad_text++ < 5) {
                fprintf(stderr, "message %d does not round-trip through the notation (%s)\n", id, nb < 0 ? why : "codes differ");
            }
        }
        fkd_buf_free(&t);
    }
    printf("text: %d of %d messages round-trip through the notation\n", FKD_TEXT_MESSAGES - bad_text, FKD_TEXT_MESSAGES);
    /* 2. every original value passes the editor's checks */
    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);
        int r, fi;

        if (t->readonly) {
            continue;
        }
        for (r = 0; r < t->rows; r++) {
            if (!fkd_row_exists(t, r)) {
                continue;
            }
            for (fi = 0; fi < t->nf; fi++) {
                const FkdField* f = &t->f[fi];
                int32_t v = fkd_get(db, t, r, f, 1);

                if (f->width != 0) {
                    /* the editor's text of the value reads back as the same bits */
                    char txt[64], w2[200];
                    int64_t back = 0;

                    fkd_format(db, t, r, f, v, txt, sizeof(txt));
                    if (!fkd_parse(db, t, r, f, txt, &back, w2, sizeof(w2)) || (int32_t)back != v) {
                        if (bad_check++ < 5) {
                            fprintf(stderr, "%s row %d %s: \"%s\" does not read back (%s)\n", t->key, r, f->key, txt, w2);
                        }
                        continue;
                    }
                }
                if (f->width != 0 && !fkd_check(t, f, (f->width == 4 ? (int64_t)(uint32_t)v : v), why, sizeof(why))) {
                    if (bad_check++ < 5) {
                        fprintf(stderr, "%s row %d: the original value fails the check: %s\n", t->key, r, why);
                    }
                }
            }
        }
    }
    printf("tables: %d original values fail the editor's range checks\n", bad_check);
    /* 3. dump everything, apply it to a fresh copy, build */
    fkd_export(db, FKD_EXPORT_ALL, NULL, &all);
    fresh = open_db(path, 1);
    if (fresh == NULL) {
        return 1;
    }
    applied = fkd_import(fresh, all.p, all.n, &d);
    printf("dump: %zu bytes, %d entries applied, %d error(s), %d change(s) after applying\n", all.n, applied, d.errors, fkd_change_count(fresh));
    for (id = 0; id < d.n && id < 5; id++) {
        fprintf(stderr, "  line %d: %s\n", d.v[id].line, d.v[id].text);
    }
    built = fkd_build(fresh, &n, err, sizeof(err));
    if (built == NULL || n != on || memcmp(built, orig, on) != 0) {
        printf("FAIL: the rebuilt main.dol differs from the original\n");
        free(built);
        fkd_db_free(fresh);
        fkd_buf_free(&all);
        fkd_diag_free(&d);
        return 1;
    }
    printf("main.dol rebuilt from the dump: byte-identical (%zu bytes)\n", n);
    free(built);
    fkd_db_free(fresh);
    /* 3b. the same onto a main.dol whose table bytes are all cleared: the dump alone must bring back every byte the tables cover */
    {
        uint8_t* blank = (uint8_t*)malloc(on);
        size_t cleared = 0, q;
        FkdDb* z;
        FkdDiag d2 = { 0 };
        int applied2;

        memcpy(blank, orig, on);
        for (ti = 0; ti < fkd_table_count(); ti++) {
            const FkdTable* t = fkd_table_at(ti);
            int r, fi;

            if (t->readonly) {
                continue;
            }
            for (r = 0; r < t->rows; r++) {
                if (!fkd_row_exists(t, r)) {
                    continue;
                }
                for (fi = 0; fi < t->nf; fi++) {
                    const FkdField* f = &t->f[fi];
                    const uint8_t* p = f->width ? fkd_db_at(db, fkd_field_addr(t, r, f), f->width) : NULL;

                    if (p != NULL) {
                        for (q = 0; q < f->width; q++) {
                            cleared += blank[(size_t)(p - orig) + q] != 0;
                            blank[(size_t)(p - orig) + q] = 0;
                        }
                    }
                }
            }
        }
        z = fkd_db_open(blank, on, err, sizeof(err));
        free(blank);
        if (z == NULL) {
            printf("FAIL: the cleared main.dol does not open: %s\n", err);
            fkd_buf_free(&all);
            fkd_diag_free(&d);
            return 1;
        }
        applied2 = fkd_import(z, all.p, all.n, &d2);
        built = fkd_build(z, &n, err, sizeof(err));
        if (built == NULL || n != on || memcmp(built, orig, on) != 0) {
            size_t diff = 0;

            for (q = 0; built != NULL && q < n && q < on; q++) {
                diff += built[q] != orig[q];
            }
            printf("FAIL: main.dol with its tables cleared, rebuilt from the dump, differs in %zu bytes (%d entries, %d errors)\n", diff, applied2,
                   d2.errors);
            free(built);
            fkd_db_free(z);
            fkd_buf_free(&all);
            fkd_diag_free(&d);
            fkd_diag_free(&d2);
            return 1;
        }
        printf("main.dol with every table byte cleared (%zu non-zero bytes), rebuilt from the dump: byte-identical (%d entries)\n", cleared, applied2);
        free(built);
        fkd_db_free(z);
        fkd_diag_free(&d2);
    }
    fkd_buf_free(&all);
    fkd_diag_free(&d);
    /* 4. the three layouts of the text: a shorter message (in place), a longer one beside a shorter one (repacked in order), then
     * 30 messages made 200 glyphs long (needs sharing); each build is read back and every message must be what was set */
    {
        int pass, fail = 0;

        for (pass = 0; pass < 3 && !fail; pass++) {
            FkdDb* e = open_db(path, 1);
            FkdDb* back;
            FkdBudget bud;
            int k;

            if (e == NULL) {
                return 1;
            }
            if (pass == 0) {
                fkd_text_set(e, 0xB7, "Test", 0, why, sizeof(why));
                fkd_text_set(e, 0xB8, "A longer name, still in place", 0, why, sizeof(why));
                fkd_text_set(e, 0xB9, "Short", 0, why, sizeof(why));
                fkd_text_set(e, 0xBA, "Shorter", 0, why, sizeof(why));
            } else if (pass == 1) {
                fkd_text_set(e, 0xB7, "Test", 0, why, sizeof(why));
                fkd_text_set(e, 0x805, "x", 0, why, sizeof(why));
                fkd_text_set(e, 0x806, "x", 0, why, sizeof(why));
                fkd_text_set(e, 0xB8, "A name that is longer than every gap the other edits leave, 70 glyphs.", 0, why, sizeof(why));
            } else {
                char longtext[220];

                memset(longtext, 'x', 200);
                longtext[200] = '\0';
                for (k = 0; k < 30; k++) {
                    longtext[0] = (char)('A' + k % 26);
                    fkd_text_set(e, 0x690 + k, longtext, 0, why, sizeof(why));
                }
            }
            fkd_text_budget(e, &bud);
            built = fkd_build(e, &n, err, sizeof(err));
            back = built != NULL ? fkd_db_open(built, n, err, sizeof(err)) : NULL;
            if (back == NULL) {
                printf("FAIL: layout %d: %s\n", pass, err);
                fail = 1;
            } else {
                for (k = 0; k < FKD_TEXT_MESSAGES; k++) {
                    uint16_t a[1024], b[1024];
                    int na = fkd_text_codes(e, k, 0, a, 1024), nb = fkd_text_codes(back, k, 1, b, 1024);

                    if (na != nb || memcmp(a, b, (size_t)na * sizeof(uint16_t)) != 0) {
                        printf("FAIL: layout %d: message %d reads back wrong\n", pass, k);
                        fail = 1;
                        break;
                    }
                }
                if (!fail) {
                    size_t on2 = 0;
                    const uint8_t* o2 = fkd_db_orig(e, &on2);
                    size_t diff = 0, q;

                    for (q = 0; q < n; q++) {
                        diff += built[q] != o2[q];
                    }
                    printf("text layout %s: %d messages read back exactly (%u of %u bytes used%s; %zu bytes of main.dol differ)\n",
                           pass == 0 ? "in place" : (pass == 1 ? "in order" : "shared"), FKD_TEXT_MESSAGES, (bud.fits == 1 ? bud.used : bud.shared) * 2,
                           bud.capacity * 2, bud.fits == 2 ? ", repeated text shared" : "", diff);
                }
                if (bud.layout != pass) {
                    printf("FAIL: pass %d chose layout %d\n", pass, bud.layout);
                    fail = 1;
                }
            }
            fkd_db_free(back);
            free(built);
            fkd_db_free(e);
        }
        if (fail) {
            return 1;
        }
    }
    return bad_text || bad_check ? 1 : 0;
}

int main(int argc, char** argv)
{
    const char* cmd;
    const char *out = NULL, *out_dol = NULL, *out_iso = NULL, *out_fkp = NULL, *table = NULL, *name = NULL;
    const char* pos[64];
    int npos = 0, i, flags = 0, markdown = 0, rc = 0;
    FkdDb* db;

    if (argc < 2 || (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        usage();
        return argc < 2 ? 2 : 0;
    }
    cmd = argv[1];
    for (i = 2; i < argc; i++) {
        if ((strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--out") == 0) && i + 1 < argc) out = argv[++i];
        else if (strcmp(argv[i], "--out-dol") == 0 && i + 1 < argc) out_dol = argv[++i];
        else if (strcmp(argv[i], "--out-iso") == 0 && i + 1 < argc) out_iso = argv[++i];
        else if (strcmp(argv[i], "--out-fkp") == 0 && i + 1 < argc) out_fkp = argv[++i];
        else if (strcmp(argv[i], "--table") == 0 && i + 1 < argc) table = argv[++i];
        else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) name = argv[++i];
        else if (strcmp(argv[i], "--no-text") == 0) flags |= FKD_EXPORT_NO_TEXT;
        else if (strcmp(argv[i], "--no-tables") == 0) flags |= FKD_EXPORT_NO_TABLES;
        else if (strcmp(argv[i], "--no-comments") == 0) flags |= FKD_EXPORT_NO_COMMENTS;
        else if (strcmp(argv[i], "--no-verify") == 0) g_no_verify = 1;
        else if (strcmp(argv[i], "--markdown") == 0) markdown = 1;
        else if (argv[i][0] == '-' && argv[i][1] == '-') {
            usage();
            return 2;
        } else if (npos < 64) pos[npos++] = argv[i];
    }
    if (strcmp(cmd, "fields") == 0) {
        return cmd_fields(markdown);
    }
    if (npos < 1) {
        usage();
        return 2;
    }
    db = open_db(pos[0], 1);
    if (db == NULL) {
        return 1;
    }
    if (strcmp(cmd, "dump") == 0) {
        FkdBuf b = { 0 };

        fkd_export(db, FKD_EXPORT_ALL | (unsigned)flags, table, &b);
        rc = write_out(out, b.p ? b.p : "", b.n) ? 0 : 1;
        fkd_buf_free(&b);
    } else if (strcmp(cmd, "text") == 0) {
        rc = npos < 2 ? (usage(), 2) : cmd_text(db, pos[1]);
    } else if (strcmp(cmd, "roundtrip") == 0) {
        rc = cmd_roundtrip(db, pos[0]);
    } else if (strcmp(cmd, "diff") == 0) {
        size_t n = 0;
        uint8_t* other;
        char why[300];

        if (npos < 2) {
            usage();
            rc = 2;
        } else if ((other = read_dol(pos[1], 2, &n)) == NULL) {
            rc = 1;
        } else if (fkd_load_dol_edits(db, other, n, why, sizeof(why)) < 0) {
            fprintf(stderr, "error: %s: %s\n", pos[1], why);
            free(other);
            rc = 1;
        } else {
            FkdBuf b = { 0 };

            free(other);
            print_changes(db);
            if (out != NULL) {
                fkd_export(db, (unsigned)flags, table, &b);
                rc = write_out(out, b.p ? b.p : "", b.n) ? 0 : 1;
                fkd_buf_free(&b);
            }
        }
    } else if (strcmp(cmd, "check") == 0 || strcmp(cmd, "apply") == 0) {
        int ok = npos >= 2;

        for (i = 1; i < npos && ok; i++) {
            ok = import_file(db, pos[i]);
        }
        if (!ok) {
            rc = 1;
        } else {
            FkdBudget bud;

            int arenas = 0, k;

            print_changes(db);
            print_budget(db);
            fkd_text_budget(db, &bud);
            /* a duel in a mod's arena (19 to 49): the disc's table has no such arena (19 hangs a battle, 20 and up crash it) */
            for (k = 0; k < fkd_wide_count(db); k++) {
                const FkdTable* t;
                const FkdField* f;
                int row;
                int32_t v;
                char sec[64];

                fkd_wide_at(db, k, &t, &row, &f, &v);
                if (strcmp(f->key, "scene_arg") == 0) {
                    fkd_row_section(t, row, sec, sizeof(sec));
                    fprintf(stderr, "error: [%s] scene_arg = %d: %s; only a mod folder that defines arena %d can use it (the New arenas tab)\n", sec, v,
                            v == 19 ? "the game's arena 19 has no battle camera, so the duel would hang as it starts"
                                    : "the game has no such arena, so the duel would crash as it starts",
                            v);
                    arenas++;
                }
            }
            if (bud.fits == 0 || arenas > 0) {
                rc = 1;
            } else if (strcmp(cmd, "apply") == 0 && fkd_wide_count(db) > 0) {
                fprintf(stderr, "error: %d unit monster(s) name a new monster's id (187 to 9999): only a mod folder carries those (the disc's "
                                "tables hold a byte); apply writes disc outputs\n", fkd_wide_count(db));
                rc = 1;
            } else if (strcmp(cmd, "apply") == 0) {
                size_t n = 0;
                char why[400];
                uint8_t* built = fkd_build(db, &n, why, sizeof(why));

                if (built == NULL) {
                    fprintf(stderr, "error: %s\n", why);
                    rc = 1;
                } else {
                    if (out_dol == NULL && out_iso == NULL && out_fkp == NULL) {
                        fprintf(stderr, "nothing written: give --out-dol, --out-iso or --out-fkp\n");
                    }
                    if (out_dol != NULL && !write_out(out_dol, (const char*)built, n)) {
                        rc = 1;
                    }
                    if (rc == 0 && (out_iso != NULL || out_fkp != NULL)) {
                        FkDisc d;
                        FkJob j = { 0 };
                        uint8_t* copy = (uint8_t*)malloc(n);

                        if (ends_with(pos[0], ".dol")) {
                            fprintf(stderr, "error: --out-iso and --out-fkp need the disc image as the first argument\n");
                            rc = 1;
                            free(copy);
                        } else if (!fk_disc_open(&d, pos[0], g_no_verify ? 0 : 1, &g_log)) {
                            rc = 1;
                            free(copy);
                        } else {
                            memcpy(copy, built, n);
                            fk_job_add(&j, FK_DOL_PATH, -1, copy, n, "fk_data apply");
                            if (out_fkp != NULL && !fk_make_patch(&d, &j, out_fkp, name, NULL, &g_log)) {
                                rc = 1;
                            }
                            if (rc == 0 && out_iso != NULL && !fk_write_patched(&d, &j, pos[0], out_iso, NULL, &g_log)) {
                                rc = 1;
                            }
                            fk_job_clear(&j);
                            fk_disc_close(&d);
                        }
                    }
                    free(built);
                }
            }
        }
    } else {
        usage();
        rc = 2;
    }
    fkd_db_free(db);
    return rc;
}
