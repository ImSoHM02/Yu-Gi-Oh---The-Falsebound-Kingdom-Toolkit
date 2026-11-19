/*
 * fkd: export and import of edits as a small TOML file (DATA.md "The edits file").
 *
 *   [monster.42]          one section per row: table name, then the row's id (two ids for growth and affinity: [growth.2.7])
 *   base_atk = 1500       a member by its name; arrays set consecutive members (aff = [1, 2, 3], anim_win.0 = [5, 9])
 *   name = "Dark Dragon"  text columns set the message they name
 *   [exp]                 tables with one section: the row is in the key (level.5 = 200, or level = [100 values])
 *   [text]                messages by id: 183 = "Blue-Eyes...", line breaks as \n; or an array of glyph codes
 *   [text.wide]           the same with the full-width glyph set
 *
 * TOML was chosen because it is plain text that people can read, comment, diff and merge, and because it names each value
 * (a CSV of 45 columns per monster would not survive a hand edit). The reader is a subset: sections, `key = value` with bare
 * keys, integers (decimal, hex, underscores), true/false, basic and literal strings, flat arrays (also over several lines),
 * comments.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fkd.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- export --------------------------------------------------------------------------------------------------------------- */

static void put_toml_string(FkdBuf* b, const char* s, size_t n)
{
    size_t i;

    fkd_buf_puts(b, "\"");
    for (i = 0; i < n; i++) {
        char c = s[i];

        if (c == '"' || c == '\\') {
            char t[3] = { '\\', c, 0 };

            fkd_buf_puts(b, t);
        } else if (c == '\n') {
            fkd_buf_puts(b, "\\n");
        } else {
            char t[2] = { c, 0 };

            fkd_buf_puts(b, t);
        }
    }
    fkd_buf_puts(b, "\"");
}

/* A message as a TOML value: a string when every glyph is an ASCII glyph of its set or the newline, else the codes. Returns wide. */
static int message_value(const FkdDb* db, int id, int orig, FkdBuf* b, int* is_codes)
{
    uint16_t codes[FKD_TEXT_MAX_GLYPHS + 512];
    FkdBuf t = { 0 };
    int wide = 0, n = fkd_text_codes(db, id, orig, codes, (int)(sizeof(codes) / sizeof(codes[0])));
    size_t i;
    int plain = 1;

    fkd_codes_to_text(db, codes, n, &t, &wide);
    /* the notation writes '[' as "[[" and other glyphs as [n]: a string is only exact when no [n] is in it */
    for (i = 0; t.p != NULL && i < t.n; i++) {
        if (t.p[i] == '[') {
            if (i + 1 < t.n && t.p[i + 1] == '[') {
                i++;
            } else {
                plain = 0;
            }
        }
    }
    if (plain) {
        /* undo the "[[" escape: the file holds the characters themselves */
        FkdBuf u = { 0 };

        for (i = 0; t.p != NULL && i < t.n; i++) {
            char c[2] = { t.p[i], 0 };

            fkd_buf_puts(&u, c);
            if (t.p[i] == '[') {
                i++;
            }
        }
        put_toml_string(b, u.p != NULL ? u.p : "", u.n);
        fkd_buf_free(&u);
        *is_codes = 0;
    } else {
        int k;

        fkd_buf_puts(b, "[");
        for (k = 0; k < n; k++) {
            fkd_buf_printf(b, "%s%u", k ? ", " : "", (unsigned)codes[k]);
        }
        fkd_buf_puts(b, "]");
        *is_codes = 1;
    }
    fkd_buf_free(&t);
    return wide;
}

/* A value as the file writes it: integers in decimal (masks in hex), floats with a point, colours as [r, g, b, a], light description
 * words as the light's type reads them (a float literal for a float, else the integer word). */
static void file_value(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int32_t v, FkdBuf* out)
{
    uint32_t u = (uint32_t)v;
    char tmp[64];
    int is_float = 0;

    switch (f->type) {
    case FKD_T_F32:
        fkd_format(db, t, row, f, v, tmp, sizeof(tmp)); /* a non-finite float (none in the game) would be written as its bits */
        fkd_buf_puts(out, tmp);
        break;
    case FKD_T_RGBA:
        fkd_buf_printf(out, "[%u, %u, %u, %u]", u >> 24, (u >> 16) & 0xFF, (u >> 8) & 0xFF, u & 0xFF);
        break;
    case FKD_T_HEX:
        fkd_buf_printf(out, f->width == 1 ? "0x%02X" : (f->width == 2 ? "0x%04X" : "0x%08X"), u);
        break;
    case FKD_T_LDESC:
        fkd_ldesc_name(db, t, row, f, &is_float);
        if (is_float && (u & 0x7F800000u) != 0x7F800000u) {
            fkd_format(db, t, row, f, v, tmp, sizeof(tmp));
            fkd_buf_puts(out, tmp);
        } else if (u < 0x10000u) {
            fkd_buf_printf(out, "%u", u);
        } else {
            fkd_buf_printf(out, "0x%08X", u);
        }
        break;
    default:
        fkd_buf_printf(out, "%d", (int)v);
        break;
    }
}

void fkd_file_value(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int32_t v, FkdBuf* out)
{
    file_value(db, t, row, f, v, out);
}

static void export_value(const FkdDb* db, const FkdTable* t, int r, const FkdField* f, int comments, FkdBuf* out)
{
    char key[96], en[200], was[64];
    int32_t v = fkd_get(db, t, r, f, 0), o = fkd_get(db, t, r, f, 1);

    fkd_field_key(t, r, f, key, sizeof(key));
    fkd_buf_printf(out, "%s = ", key);
    file_value(db, t, r, f, v, out);
    if (comments) {
        fkd_value_name(db, t, r, f, v, en, sizeof(en));
        if (f->en == FKD_EN_ABILITY_KIND) {
            en[0] = '\0'; /* the game's own sentence: not repeated in the file */
        }
        if (f->type == FKD_T_LDESC) {
            int fl;
            const char* nm = fkd_ldesc_name(db, t, r, f, &fl);

            snprintf(en, sizeof(en), "%s", strcmp(nm, "unused") == 0 ? "" : nm);
        }
        if (f->type == FKD_T_INT) {
            snprintf(was, sizeof(was), "%d", (int)o);
        } else {
            fkd_format(db, t, r, f, o, was, sizeof(was));
        }
        if (v != o && en[0] != '\0') {
            fkd_buf_printf(out, "  # %s; was %s", en, was);
        } else if (v != o) {
            fkd_buf_printf(out, "  # was %s", was);
        } else if (en[0] != '\0') {
            fkd_buf_printf(out, "  # %s", en);
        }
    }
    fkd_buf_puts(out, "\n");
}

static int table_selected(const FkdTable* t, const char* only)
{
    return only == NULL || only[0] == '\0' || strcmp(only, t->key) == 0 || (t->section != NULL && strcmp(only, t->section) == 0);
}

/* The comment of a shared section ("arena 3", "Yugi, mission 4: stage 5"). */
static void section_comment(const FkdDb* db, const FkdTable* t, int row, char* out, size_t n)
{
    int ids[3];

    fkd_row_ids(t, row, ids);
    if (strcmp(t->section, "mission") == 0) {
        const FkdTable* m = fkd_table_find("mission");

        fkd_row_name(db, m, ids[0] * m->dims[1] + ids[1], out, n);
    } else {
        snprintf(out, n, "%s %d", t->section, ids[0]);
    }
}

static void export_tables(const FkdDb* db, unsigned flags, const char* only, FkdBuf* out)
{
    int ti;
    const int comments = !(flags & FKD_EXPORT_NO_COMMENTS);

    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);
        int r, fi, section_open = 0;

        if (t->readonly || !table_selected(t, only)) {
            continue;
        }
        if (t->section != NULL) {
            /* tables that share a section ([arena.3] holds the placements, fog, lights and camera of arena 3): written once per
             * section, every table of the group in turn; the leading ids name the section, so a section's rows are consecutive */
            int tj, s, nsections = 1, k, first = -1;

            for (tj = 0; tj < fkd_table_count(); tj++) {
                const FkdTable* g = fkd_table_at(tj);

                if (g->section != NULL && strcmp(g->section, t->section) == 0 && !g->readonly && table_selected(g, only)) {
                    first = tj;
                    break;
                }
            }
            if (first != ti) {
                continue; /* written with the group's first table */
            }
            for (k = 0; k < t->nsec; k++) {
                nsections *= t->dims[k];
            }
            for (s = 0; s < nsections; s++) {
                int header = 0;

                for (tj = ti; tj < fkd_table_count(); tj++) {
                    const FkdTable* g = fkd_table_at(tj);
                    int per;

                    if (g->section == NULL || strcmp(g->section, t->section) != 0 || g->readonly || !table_selected(g, only)) {
                        continue;
                    }
                    per = g->rows / nsections;
                    for (r = s * per; r < (s + 1) * per; r++) {
                        if (!fkd_row_exists(g, r)) {
                            continue;
                        }
                        for (fi = 0; fi < g->nf; fi++) {
                            const FkdField* f = &g->f[fi];

                            if (f->width == 0 || (!(flags & FKD_EXPORT_ALL) && !fkd_changed(db, g, r, f))) {
                                continue;
                            }
                            if (!header) {
                                char sec[64], name[160];

                                fkd_row_section(g, r, sec, sizeof(sec));
                                section_comment(db, g, r, name, sizeof(name));
                                if (comments) {
                                    fkd_buf_printf(out, "\n[%s]  # %s\n", sec, name);
                                } else {
                                    fkd_buf_printf(out, "\n[%s]\n", sec);
                                }
                                header = 1;
                            }
                            export_value(db, g, r, f, comments, out);
                        }
                    }
                }
            }
            continue;
        }
        for (r = 0; r < t->rows; r++) {
            int row_has = 0;
            char sec[64], name[160];

            if (!fkd_row_exists(t, r)) {
                continue;
            }
            for (fi = 0; fi < t->nf; fi++) {
                const FkdField* f = &t->f[fi];

                if (f->width == 0) {
                    continue;
                }
                if (!(flags & FKD_EXPORT_ALL) && !fkd_changed(db, t, r, f)) {
                    continue;
                }
                if (!row_has && (t->ndim != 0 || !section_open)) {
                    fkd_row_section(t, r, sec, sizeof(sec));
                    fkd_row_name(db, t, r, name, sizeof(name));
                    if (t->ndim == 0) {
                        fkd_buf_printf(out, "\n[%s]\n", sec);
                        section_open = 1;
                    } else if (comments && name[0] != '\0') {
                        fkd_buf_printf(out, "\n[%s]  # %s\n", sec, name);
                    } else {
                        fkd_buf_printf(out, "\n[%s]\n", sec);
                    }
                }
                row_has = 1;
                export_value(db, t, r, f, comments, out);
            }
        }
    }
}

static void export_text(const FkdDb* db, unsigned flags, FkdBuf* out)
{
    int pass, id;
    const int comments = !(flags & FKD_EXPORT_NO_COMMENTS);

    for (pass = 0; pass < 2; pass++) {
        int header = 0;

        for (id = FKD_TEXT_FIRST_EDITABLE; id < FKD_TEXT_MESSAGES; id++) {
            FkdBuf v = { 0 };
            int is_codes = 0, wide;
            char role[120];

            if (!(flags & FKD_EXPORT_ALL) && !fkd_text_changed(db, id)) {
                continue;
            }
            wide = message_value(db, id, 0, &v, &is_codes);
            if (wide != pass) {
                fkd_buf_free(&v);
                continue;
            }
            if (!header) {
                fkd_buf_puts(out, pass == 0 ? "\n[text]\n" : "\n[text.wide]\n");
                header = 1;
            }
            fkd_buf_printf(out, "%d = %s", id, v.p != NULL ? v.p : "\"\"");
            fkd_text_role(db, id, role, sizeof(role));
            if (comments && (role[0] != '\0' || is_codes)) {
                fkd_buf_printf(out, "  #%s%s%s", role[0] ? " " : "", role, is_codes ? (role[0] ? "; glyph codes" : " glyph codes") : "");
            }
            fkd_buf_puts(out, "\n");
            fkd_buf_free(&v);
        }
    }
}

void fkd_export(const FkdDb* db, unsigned flags, const char* only_table, FkdBuf* out)
{
    if (!(flags & FKD_EXPORT_NO_COMMENTS)) {
        if (flags & FKD_EXPORT_ALL) {
            fkd_buf_puts(out, "# Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4): the game's tables and text, as the Falsebound Kingdom Toolkit reads them\n"
                              "# from your main.dol. This is the game's own content: keep it for yourself, share only your own edits.\n");
        } else {
            fkd_buf_puts(out, "# Edits to Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4), made with the Falsebound Kingdom Toolkit.\n"
                              "# Apply them with the Text & Data tab (Import edits...) or `fk_data apply`; values not listed stay as they are.\n");
        }
    } else {
        fkd_buf_puts(out, "");
    }
    if (!(flags & FKD_EXPORT_NO_TABLES)) {
        export_tables(db, flags, only_table, out);
    }
    if (!(flags & FKD_EXPORT_NO_TEXT) && (only_table == NULL || only_table[0] == '\0' || strcmp(only_table, "text") == 0)) {
        export_text(db, flags, out);
    }
}

/* ---- import: the reader ---------------------------------------------------------------------------------------------------- */

typedef enum { V_INT, V_STR, V_ARRAY, V_FLOAT } VKind;

typedef struct Val {
    VKind kind;
    long long i;
    double f;
    char* s;
    struct Val* items;
    int n;
} Val;

static void val_free(Val* v)
{
    int k;

    free(v->s);
    for (k = 0; k < v->n; k++) {
        val_free(&v->items[k]);
    }
    free(v->items);
    memset(v, 0, sizeof(*v));
}

typedef struct Rd {
    const char* p;
    const char* end;
    int line;
    char err[200];
} Rd;

static void skip_ws(Rd* r, int newlines)
{
    for (;;) {
        while (r->p < r->end && (*r->p == ' ' || *r->p == '\t' || *r->p == '\r' || (newlines && *r->p == '\n'))) {
            if (*r->p == '\n') {
                r->line++;
            }
            r->p++;
        }
        if (newlines && r->p < r->end && *r->p == '#') {
            while (r->p < r->end && *r->p != '\n') {
                r->p++;
            }
            continue;
        }
        return;
    }
}

static int parse_value(Rd* r, Val* v);

static int parse_string(Rd* r, Val* v)
{
    char q = *r->p++;
    FkdBuf b = { 0 };

    if (r->p + 1 < r->end && r->p[0] == q && r->p[1] == q) {
        snprintf(r->err, sizeof(r->err), "multi-line strings are not supported: use \\n in a one-line string");
        return 0;
    }
    fkd_buf_puts(&b, "");
    while (r->p < r->end && *r->p != q) {
        char c = *r->p++;

        if (c == '\n') {
            snprintf(r->err, sizeof(r->err), "a string must end on its line");
            fkd_buf_free(&b);
            return 0;
        }
        if (q == '"' && c == '\\' && r->p < r->end) {
            char e = *r->p++;
            char t[2] = { 0, 0 };

            switch (e) {
            case 'n': t[0] = '\n'; break;
            case 't': t[0] = '\t'; break;
            case 'r': t[0] = '\r'; break;
            case '"': t[0] = '"'; break;
            case '\\': t[0] = '\\'; break;
            case 'u': {
                char hx[5] = { 0 };
                unsigned long u;

                if (r->end - r->p < 4) {
                    snprintf(r->err, sizeof(r->err), "bad \\u escape");
                    fkd_buf_free(&b);
                    return 0;
                }
                memcpy(hx, r->p, 4);
                r->p += 4;
                u = strtoul(hx, NULL, 16);
                if (u == 0 || u > 0x7F) {
                    snprintf(r->err, sizeof(r->err), "\\u%s is not an ASCII character (the game's font has ASCII only)", hx);
                    fkd_buf_free(&b);
                    return 0;
                }
                t[0] = (char)u;
                break;
            }
            default:
                snprintf(r->err, sizeof(r->err), "unknown escape \\%c in a string", e);
                fkd_buf_free(&b);
                return 0;
            }
            fkd_buf_puts(&b, t);
        } else {
            char t[2] = { c, 0 };

            fkd_buf_puts(&b, t);
        }
    }
    if (r->p >= r->end) {
        snprintf(r->err, sizeof(r->err), "a string is not closed");
        fkd_buf_free(&b);
        return 0;
    }
    r->p++;
    v->kind = V_STR;
    v->s = b.p;
    return 1;
}

static int parse_value(Rd* r, Val* v)
{
    memset(v, 0, sizeof(*v));
    skip_ws(r, 0);
    if (r->p >= r->end || *r->p == '\n') {
        snprintf(r->err, sizeof(r->err), "a value is missing");
        return 0;
    }
    if (*r->p == '"' || *r->p == '\'') {
        return parse_string(r, v);
    }
    if (*r->p == '[') {
        r->p++;
        v->kind = V_ARRAY;
        for (;;) {
            Val item;

            skip_ws(r, 1);
            if (r->p < r->end && *r->p == ']') {
                r->p++;
                return 1;
            }
            if (!parse_value(r, &item)) {
                return 0;
            }
            if (item.kind == V_ARRAY) {
                val_free(&item);
                snprintf(r->err, sizeof(r->err), "arrays inside arrays are not used here");
                return 0;
            }
            v->items = (Val*)realloc(v->items, (size_t)(v->n + 1) * sizeof(Val));
            if (v->items == NULL) {
                abort();
            }
            v->items[v->n++] = item;
            skip_ws(r, 1);
            if (r->p < r->end && *r->p == ',') {
                r->p++;
                continue;
            }
            skip_ws(r, 1);
            if (r->p < r->end && *r->p == ']') {
                r->p++;
                return 1;
            }
            snprintf(r->err, sizeof(r->err), "',' or ']' expected in an array");
            return 0;
        }
    }
    {
        char tok[64];
        int n = 0;
        char* end;
        long long x;
        const char* s;
        int neg = 0;

        while (r->p < r->end && (isalnum((unsigned char)*r->p) || *r->p == '_' || *r->p == '-' || *r->p == '+' || *r->p == '.') && n < 63) {
            if (*r->p != '_') {
                tok[n++] = *r->p;
            }
            r->p++;
        }
        tok[n] = '\0';
        if (strcmp(tok, "true") == 0 || strcmp(tok, "false") == 0) {
            v->kind = V_INT;
            v->i = tok[0] == 't';
            return 1;
        }
        s = tok;
        if (*s == '+' || *s == '-') {
            neg = *s == '-';
            s++;
        }
        if (!(s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) && (strpbrk(s, ".eE") != NULL || strcmp(s, "inf") == 0 || strcmp(s, "nan") == 0)) {
            /* a float: 1.5, -0.0, 1e3 (inf and nan are read, and refused where a value must be finite) */
            double d;

            if (strcmp(s, "inf") == 0) {
                d = HUGE_VAL;
            } else if (strcmp(s, "nan") == 0) {
                d = NAN;
            } else {
                d = strtod(s, &end);
                if (*end != '\0' || !(isdigit((unsigned char)s[0]) || s[0] == '.')) {
                    snprintf(r->err, sizeof(r->err), "\"%s\" is not a number", tok);
                    return 0;
                }
            }
            v->kind = V_FLOAT;
            v->f = neg ? -d : d;
            return 1;
        }
        if (*s == '\0' || !isdigit((unsigned char)*s)) {
            snprintf(r->err, sizeof(r->err), "\"%s\" is not a value (a number, a \"string\" or an [array])", tok);
            return 0;
        }
        x = strtoll(s, &end, (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? 16 : 10);
        if (*end != '\0') {
            snprintf(r->err, sizeof(r->err), "\"%s\" is not an integer", tok);
            return 0;
        }
        v->kind = V_INT;
        v->i = neg ? -x : x;
        return 1;
    }
}

/* ---- import: resolving entries ------------------------------------------------------------------------------------------ */

typedef struct Op {
    const FkdTable* t;
    int row;
    const FkdField* f;
    long long value;
    int comp;         /* >= 0: only byte `comp` of a colour (0 red .. 3 alpha) */
    int msg;          /* text op: message id, else -1 */
    uint16_t* codes;
    int n;
    int line;
} Op;

typedef struct Ops {
    Op* v;
    int n, cap;
} Ops;

static Op* op_new(Ops* o)
{
    if (o->n == o->cap) {
        o->cap = o->cap ? o->cap * 2 : 64;
        o->v = (Op*)realloc(o->v, (size_t)o->cap * sizeof(Op));
        if (o->v == NULL) {
            abort();
        }
    }
    memset(&o->v[o->n], 0, sizeof(Op));
    o->v[o->n].msg = -1;
    o->v[o->n].comp = -1;
    return &o->v[o->n++];
}

/* A text value (string or codes) of message `msg` into codes; the string's characters are taken as they are ('[' is the bracket). */
static int text_value(const FkdDb* db, int msg, int wide, const Val* v, Op* op, FkdDiag* d, int line)
{
    uint16_t codes[FKD_TEXT_MAX_GLYPHS + 1];
    char why[300];
    int n, k;

    if (msg < FKD_TEXT_FIRST_EDITABLE || msg >= FKD_TEXT_MESSAGES) {
        fkd_diag(d, 2, line, "message %d cannot be edited (%d to %d)", msg, FKD_TEXT_FIRST_EDITABLE, FKD_TEXT_MESSAGES - 1);
        return 0;
    }
    if (v->kind == V_STR) {
        FkdBuf esc = { 0 };
        const char* s;

        fkd_buf_puts(&esc, "");
        for (s = v->s; *s; s++) {
            if (*s == '[') {
                fkd_buf_puts(&esc, "[[");
            } else {
                char t[2] = { *s, 0 };

                fkd_buf_puts(&esc, t);
            }
        }
        n = fkd_text_to_codes(db, esc.p, wide, codes, FKD_TEXT_MAX_GLYPHS + 1, why, sizeof(why));
        fkd_buf_free(&esc);
        if (n < 0) {
            fkd_diag(d, 2, line, "message %d: %s", msg, why);
            return 0;
        }
    } else if (v->kind == V_ARRAY) {
        n = 0;
        for (k = 0; k < v->n; k++) {
            if (v->items[k].kind != V_INT || v->items[k].i < 0 || v->items[k].i > 0x3FFF || n > FKD_TEXT_MAX_GLYPHS) {
                fkd_diag(d, 2, line, "message %d: glyph codes are integers from 0 to 16383, at most %d of them", msg, FKD_TEXT_MAX_GLYPHS);
                return 0;
            }
            codes[n++] = (uint16_t)v->items[k].i;
        }
    } else {
        fkd_diag(d, 2, line, "message %d needs a \"string\" (or an array of glyph codes)", msg);
        return 0;
    }
    if (n == 0 || n > FKD_TEXT_MAX_GLYPHS) {
        fkd_diag(d, 2, line, "message %d: %d glyphs (1 to %d)", msg, n, FKD_TEXT_MAX_GLYPHS);
        return 0;
    }
    for (k = 0; k < n; k++) {
        if ((codes[k] & 0x1FFF) >= 200) {
            fkd_diag(d, 2, line, "message %d: glyph %u is not in the game's font", msg, (unsigned)codes[k]);
            return 0;
        }
    }
    op->msg = msg;
    op->n = n;
    op->codes = (uint16_t*)malloc((size_t)n * sizeof(uint16_t));
    if (op->codes == NULL) {
        abort();
    }
    memcpy(op->codes, codes, (size_t)n * sizeof(uint16_t));
    op->line = line;
    return 1;
}

static int is_wide_message(const FkdDb* db, int msg)
{
    FkdBuf b = { 0 };
    int wide = 0;

    fkd_text_get(db, msg, 1, &b, &wide);
    fkd_buf_free(&b);
    return wide;
}

/* A file value for a typed member: integers for integer members (decimal or 0x..), a float or an integer for a float, [r, g, b, a],
 * an integer word or "#RRGGBBAA" for a colour, the raw word or a float literal for a light description word. */
static int typed_value(const FkdField* f, const Val* v, long long* out, char* why, size_t n)
{
    switch (f->type) {
    case FKD_T_F32: {
        float x;
        uint32_t u;

        if (v->kind == V_FLOAT) {
            x = (float)v->f;
        } else if (v->kind == V_INT) {
            x = (float)v->i;
        } else {
            snprintf(why, n, "%s needs a number", f->key);
            return 0;
        }
        memcpy(&u, &x, 4);
        if ((u & 0x7F800000u) == 0x7F800000u) {
            snprintf(why, n, "%s: not a finite 32-bit float", f->key);
            return 0;
        }
        *out = (long long)u;
        return 1;
    }
    case FKD_T_LDESC:
        if (v->kind == V_FLOAT) {
            float x = (float)v->f;
            uint32_t u;

            memcpy(&u, &x, 4);
            *out = (long long)u;
            return 1;
        }
        if (v->kind == V_INT) {
            *out = v->i < 0 ? (long long)(uint32_t)(int32_t)v->i : v->i;
            return 1;
        }
        snprintf(why, n, "%s needs a number (the raw 32-bit word, or a float literal such as 1.5)", f->key);
        return 0;
    case FKD_T_RGBA:
        if (v->kind == V_ARRAY) {
            uint32_t u = 0;
            int k;

            if (v->n != 4) {
                snprintf(why, n, "%s needs four numbers [r, g, b, a]", f->key);
                return 0;
            }
            for (k = 0; k < 4; k++) {
                if (v->items[k].kind != V_INT || v->items[k].i < 0 || v->items[k].i > 255) {
                    snprintf(why, n, "%s: [r, g, b, a] are integers from 0 to 255", f->key);
                    return 0;
                }
                u = u << 8 | (uint32_t)v->items[k].i;
            }
            *out = (long long)u;
            return 1;
        }
        if (v->kind == V_STR && v->s[0] == '#') {
            size_t l = strlen(v->s + 1);
            char* end;
            unsigned long u = strtoul(v->s + 1, &end, 16);

            if ((l != 6 && l != 8) || *end != '\0') {
                snprintf(why, n, "%s: \"%s\" is not a colour (\"#RRGGBB\" or \"#RRGGBBAA\")", f->key, v->s);
                return 0;
            }
            *out = (long long)(l == 6 ? ((uint32_t)u << 8 | 0xFF) : (uint32_t)u);
            return 1;
        }
        if (v->kind == V_INT) {
            *out = v->i;
            return 1;
        }
        snprintf(why, n, "%s needs a colour: [r, g, b, a] or \"#RRGGBBAA\"", f->key);
        return 0;
    default:
        if (v->kind != V_INT) {
            snprintf(why, n, "%s needs an integer", f->key);
            return 0;
        }
        *out = v->i;
        return 1;
    }
}

static int add_value(const FkdDb* db, Ops* ops, const FkdTable* t, int row, const FkdField* f, const Val* v, FkdDiag* d, int line, const char* key)
{
    char why[300];
    long long value;
    Op* op;

    if (f->width == 0) {
        int msg = fkd_field_message(t, row, f);

        if (msg < 0) {
            fkd_diag(d, 2, line, "%s: row %d of %s has no such message", key, row, t->key);
            return 0;
        }
        op = op_new(ops);
        if (!text_value(db, msg, is_wide_message(db, msg), v, op, d, line)) {
            ops->n--;
            return 0;
        }
        return 1;
    }
    if (!typed_value(f, v, &value, why, sizeof(why))) {
        fkd_diag(d, 2, line, "%s", why);
        return 0;
    }
    if (!fkd_check(t, f, value, why, sizeof(why))) {
        fkd_diag(d, 2, line, "%s", why);
        return 0;
    }
    op = op_new(ops);
    op->t = t;
    op->row = row;
    op->f = f;
    op->value = value;
    op->line = line;
    return 1;
}

static int parse_id(const char* s, long* out)
{
    char* end;
    long v;

    if (s == NULL || !isdigit((unsigned char)s[0])) {
        return 0;
    }
    v = strtol(s, &end, 0);
    if (*end != '\0' || v < 0) {
        return 0;
    }
    *out = v;
    return 1;
}

/* How `key` names members of `t`: 1 a member, 2 an array of consecutive members ("pos" for pos.0..2), 3 one byte of a colour
 * ("color.2"), 0 none. */
static int member_kind(const FkdTable* t, const char* key, int* fi, int* count, int* comp)
{
    size_t kl = strlen(key);
    int k;

    *fi = fkd_field_find(t, key);
    if (*fi >= 0) {
        return 1;
    }
    *count = 0;
    for (k = 0; k < t->nf; k++) {
        if (strncmp(t->f[k].key, key, kl) == 0 && t->f[k].key[kl] == '.' && t->f[k].width != 0) {
            if (*count == 0) {
                *fi = k;
            }
            (*count)++;
        }
    }
    if (*count > 0) {
        return 2;
    }
    {
        const char* dot = strrchr(key, '.');

        if (dot != NULL && dot[1] >= '0' && dot[1] <= '3' && dot[2] == '\0') {
            char base[96];

            snprintf(base, sizeof(base), "%.*s", (int)(dot - key), key);
            k = fkd_field_find(t, base);
            if (k >= 0 && t->f[k].type == FKD_T_RGBA) {
                *fi = k;
                *comp = dot[1] - '0';
                return 3;
            }
        }
    }
    return 0;
}

static void list_members(const FkdTable* t, char* names, size_t size)
{
    size_t len = 0;
    int k;

    names[0] = '\0';
    for (k = 0; k < t->nf && len + 40 < size; k++) {
        len += (size_t)snprintf(names + len, size - len, "%s%s%s", k ? ", " : "", t->prefix != NULL ? t->prefix : "", t->f[k].key);
    }
}

/* The entry `key = v` for row `row` of `t` (the key without the row's prefix). */
static int resolve_member(const FkdDb* db, Ops* ops, const FkdTable* t, int row, const char* sec, const char* key, const char* full_key,
                          const Val* v, FkdDiag* d, int line)
{
    int fi = -1, count = 0, comp = -1, k;
    int kind = member_kind(t, key, &fi, &count, &comp);

    if (kind == 1) {
        return add_value(db, ops, t, row, &t->f[fi], v, d, line, full_key);
    }
    if (kind == 2) {
        if (v->kind != V_ARRAY || v->n != count) {
            fkd_diag(d, 2, line, "%s is %d values: give an array of %d, or set one (%s)", full_key, count, count, t->f[fi].key);
            return 0;
        }
        for (k = 0; k < count; k++) {
            if (!add_value(db, ops, t, row, &t->f[fi + k], &v->items[k], d, line, t->f[fi + k].key)) {
                return 0;
            }
        }
        return 1;
    }
    if (kind == 3) {
        Op* op;

        if (v->kind != V_INT || v->i < 0 || v->i > 255) {
            fkd_diag(d, 2, line, "%s: a colour byte is an integer from 0 to 255", full_key);
            return 0;
        }
        op = op_new(ops);
        op->t = t;
        op->row = row;
        op->f = &t->f[fi];
        op->value = v->i;
        op->comp = comp;
        op->line = line;
        return 1;
    }
    {
        char names[900];

        list_members(t, names, sizeof(names));
        fkd_diag(d, 2, line, "[%s] has no member \"%s\" (members: %s)", sec, full_key, names);
        return 0;
    }
}

/* Reads the ids a key prefix format holds ("env.%d.light.%d." against "env.1.light.2.color"); returns the rest of the key or NULL. */
static const char* match_prefix(const char* fmt, const char* key, int* ids, int* nids)
{
    *nids = 0;
    while (*fmt != '\0') {
        if (fmt[0] == '%' && fmt[1] == 'd') {
            char* end;
            long v;

            if (!isdigit((unsigned char)*key)) {
                return NULL;
            }
            v = strtol(key, &end, 10);
            if (*nids < 2) {
                ids[(*nids)++] = (int)v;
            }
            key = end;
            fmt += 2;
            continue;
        }
        if (*fmt != *key) {
            return NULL;
        }
        fmt++;
        key++;
    }
    return key;
}

/* An entry of a section that several tables share ([arena.3]: placements, fog, lights, camera). */
static int resolve_group(const FkdDb* db, Ops* ops, const char* name, char** part, int np, const char* sec, const char* key, const Val* v,
                         FkdDiag* d, int line)
{
    const FkdTable* g0 = NULL;
    long ids[3] = { 0, 0, 0 };
    int ti, k;
    char names[1200];
    size_t len = 0;

    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);

        if (t->section != NULL && strcmp(t->section, name) == 0 && !t->readonly) {
            g0 = t;
            break;
        }
    }
    if (np - 1 != g0->nsec) {
        fkd_diag(d, 2, line, "[%s]: %s sections are named with %d id(s): [%s%s]", sec, name, g0->nsec, name, g0->nsec == 1 ? ".<id>" : ".<id>.<id>");
        return 0;
    }
    for (k = 0; k < g0->nsec; k++) {
        if (!parse_id(part[1 + k], &ids[k]) || ids[k] >= g0->dims[k]) {
            fkd_diag(d, 2, line, "[%s]: \"%s\" is not an id of the %s table (0 to %d)", sec, part[1 + k], name, g0->dims[k] - 1);
            return 0;
        }
    }
    names[0] = '\0';
    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);
        int inner[2], ni, fi, count, comp, row, all[3];
        const char* rest;

        if (t->section == NULL || strcmp(t->section, name) != 0 || t->readonly) {
            continue;
        }
        if (len + 60 < sizeof(names)) {
            len += (size_t)snprintf(names + len, sizeof(names) - len, "%s%s<member of %s>", len ? ", " : "", t->prefix, t->key);
        }
        rest = match_prefix(t->prefix != NULL ? t->prefix : "", key, inner, &ni);
        if (rest == NULL || ni != t->ndim - t->nsec || member_kind(t, rest, &fi, &count, &comp) == 0) {
            continue;
        }
        all[0] = (int)ids[0];
        all[1] = (int)ids[1];
        all[2] = 0;
        for (k = 0; k < ni; k++) {
            int dim = t->nsec + k;

            if (inner[k] < 0 || inner[k] >= t->dims[dim]) {
                fkd_diag(d, 2, line, "[%s] %s: index %d is out of range (0 to %d)", sec, key, inner[k], t->dims[dim] - 1);
                return 0;
            }
            all[dim] = inner[k];
        }
        row = t->ndim == 1 ? all[0] : (t->ndim == 2 ? all[0] * t->dims[1] + all[1] : (all[0] * t->dims[1] + all[1]) * t->dims[2] + all[2]);
        if (!fkd_row_exists(t, row)) {
            fkd_diag(d, 2, line, "[%s]: there is no such %s (the story has fewer)", sec, name);
            return 0;
        }
        return resolve_member(db, ops, t, row, sec, rest, key, v, d, line);
    }
    fkd_diag(d, 2, line, "[%s] has no member \"%s\" (members: %s)", sec, key, names);
    return 0;
}

/* An entry `key = v` of section `sec`. */
static int resolve(const FkdDb* db, Ops* ops, const char* sec, const char* key, const Val* v, FkdDiag* d, int line)
{
    char sbuf[128];
    char* part[4];
    int np = 0;
    char* p;
    const FkdTable* t;
    long ids[3] = { 0, 0, 0 };
    int row = 0, k, ti;

    snprintf(sbuf, sizeof(sbuf), "%s", sec);
    for (p = sbuf; np < 4;) {
        char* dot = strchr(p, '.');

        part[np++] = p;
        if (dot == NULL) {
            break;
        }
        *dot = '\0';
        p = dot + 1;
    }
    if (strcmp(part[0], "text") == 0) {
        long id;
        int wide = np == 2 && strcmp(part[1], "wide") == 0;
        Op* op;

        if ((np != 1 && !wide) || !parse_id(key, &id)) {
            fkd_diag(d, 2, line, "[text] and [text.wide] hold message ids as keys (183 = \"...\"), got [%s] %s", sec, key);
            return 0;
        }
        op = op_new(ops);
        if (!text_value(db, (int)id, wide, v, op, d, line)) {
            ops->n--;
            return 0;
        }
        return 1;
    }
    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* g = fkd_table_at(ti);

        if (g->section != NULL && strcmp(g->section, part[0]) == 0 && !g->readonly) {
            return resolve_group(db, ops, part[0], part, np, sec, key, v, d, line);
        }
    }
    t = fkd_table_find(part[0]);
    if (t == NULL) {
        char names[600];
        size_t len = 0;

        names[0] = '\0';
        for (ti = 0; ti < fkd_table_count() && len + 40 < sizeof(names); ti++) {
            const FkdTable* g = fkd_table_at(ti);
            const char* nm = g->section != NULL ? g->section : g->key;

            if (g->readonly || strstr(names, nm) != NULL) {
                continue;
            }
            len += (size_t)snprintf(names + len, sizeof(names) - len, "%s, ", nm);
        }
        fkd_diag(d, 2, line, "unknown table [%s] (tables: %stext)", sec, names);
        return 0;
    }
    if (t->readonly) {
        fkd_diag(d, 2, line, "[%s]: the %s table is read-only (%s)", sec, t->key, t->title);
        return 0;
    }
    if (np - 1 != t->ndim) {
        fkd_diag(d, 2, line, "[%s]: the %s table is named with %d id(s): [%s%s]", sec, t->key, t->ndim, t->key,
                 t->ndim == 0 ? "" : (t->ndim == 1 ? ".<id>" : (t->ndim == 2 ? ".<id>.<id>" : ".<id>.<id>.<id>")));
        return 0;
    }
    for (k = 0; k < t->ndim; k++) {
        if (!parse_id(part[1 + k], &ids[k]) || ids[k] >= t->dims[k]) {
            fkd_diag(d, 2, line, "[%s]: \"%s\" is not an id of the %s table (0 to %d)", sec, part[1 + k], t->key, t->dims[k] - 1);
            return 0;
        }
    }
    row = t->ndim == 3 ? (int)((ids[0] * t->dims[1] + ids[1]) * t->dims[2] + ids[2])
                       : (t->ndim == 2 ? (int)(ids[0] * t->dims[1] + ids[1]) : (int)ids[0]);
    if (t->ndim == 0) {
        /* the row is in the key: level.5, or level = [all rows] */
        const FkdField* f = &t->f[0];
        size_t fl = strlen(f->key);
        long idx;

        if (strcmp(key, f->key) == 0) {
            if (v->kind != V_ARRAY || v->n != t->rows) {
                fkd_diag(d, 2, line, "%s needs an array of %d values (or set one: %s.%d = ...)", key, t->rows, f->key, t->first);
                return 0;
            }
            for (k = 0; k < t->rows; k++) {
                if (!add_value(db, ops, t, k, f, &v->items[k], d, line, key)) {
                    return 0;
                }
            }
            return 1;
        }
        if (strncmp(key, f->key, fl) != 0 || key[fl] != '.' || !parse_id(key + fl + 1, &idx) || idx < t->first || idx >= t->first + t->rows) {
            fkd_diag(d, 2, line, "[%s] has %s.%d to %s.%d, not \"%s\"", sec, f->key, t->first, f->key, t->first + t->rows - 1, key);
            return 0;
        }
        return add_value(db, ops, t, (int)(idx - t->first), f, v, d, line, key);
    }
    if (!fkd_row_exists(t, row)) {
        fkd_diag(d, 2, line, "[%s]: no such row of %s", sec, t->key);
        return 0;
    }
    return resolve_member(db, ops, t, row, sec, key, key, v, d, line);
}

int fkd_import(FkdDb* db, const char* text, size_t len, FkdDiag* d)
{
    Rd r;
    Ops ops = { 0 };
    char sec[128] = "";
    int applied = 0, k;

    r.p = text;
    r.end = text + len;
    r.line = 1;
    r.err[0] = '\0';
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        r.p += 3;
    }
    for (;;) {
        skip_ws(&r, 1);
        if (r.p >= r.end) {
            break;
        }
        if (*r.p == '[') {
            const char* s = ++r.p;
            size_t n;

            while (r.p < r.end && *r.p != ']' && *r.p != '\n') {
                r.p++;
            }
            if (r.p >= r.end || *r.p != ']') {
                fkd_diag(d, 2, r.line, "a section name is not closed with ']'");
                break;
            }
            n = (size_t)(r.p - s);
            r.p++;
            while (n > 0 && s[n - 1] == ' ') {
                n--;
            }
            while (n > 0 && *s == ' ') {
                s++;
                n--;
            }
            if (n == 0 || n >= sizeof(sec) || *s == '[') {
                fkd_diag(d, 2, r.line, "bad section name");
                break;
            }
            memcpy(sec, s, n);
            sec[n] = '\0';
            skip_ws(&r, 0);
            if (r.p < r.end && *r.p == '#') {
                while (r.p < r.end && *r.p != '\n') {
                    r.p++;
                }
            }
            continue;
        }
        {
            char key[128];
            int n = 0, line = r.line;
            Val v;

            while (r.p < r.end && (isalnum((unsigned char)*r.p) || *r.p == '_' || *r.p == '.' || *r.p == '-') && n < 127) {
                key[n++] = *r.p++;
            }
            key[n] = '\0';
            skip_ws(&r, 0);
            if (n == 0 || r.p >= r.end || *r.p != '=') {
                fkd_diag(d, 2, line, "\"key = value\" expected");
                break;
            }
            r.p++;
            if (!parse_value(&r, &v)) {
                fkd_diag(d, 2, line, "%s", r.err);
                val_free(&v);
                break;
            }
            skip_ws(&r, 0);
            if (r.p < r.end && *r.p == '#') {
                while (r.p < r.end && *r.p != '\n') {
                    r.p++;
                }
            }
            if (r.p < r.end && *r.p != '\n') {
                fkd_diag(d, 2, line, "unexpected text after the value of %s", key);
                val_free(&v);
                break;
            }
            if (sec[0] == '\0') {
                fkd_diag(d, 2, line, "%s is outside any [section]", key);
            } else {
                resolve(db, &ops, sec, key, &v, d, line);
            }
            val_free(&v);
        }
    }
    if (d->errors == 0) {
        /* the battle camera masks: set one by one, checked as each arena ends up (fkd_arena_masks_check) */
        int32_t* before = (int32_t*)calloc((size_t)(ops.n > 0 ? ops.n : 1), sizeof(int32_t));
        unsigned touched = 0;

        fkd_arena_batch(db, 1);
        for (k = 0; k < ops.n; k++) {
            if (ops.v[k].msg < 0 && fkd_is_arena_mask(ops.v[k].t, ops.v[k].f) && ops.v[k].row >= 0 && ops.v[k].row < 32) {
                before[k] = fkd_get(db, ops.v[k].t, ops.v[k].row, ops.v[k].f, 0);
                touched |= 1u << ops.v[k].row;
            }
        }
        for (k = 0; k < ops.n; k++) {
            const Op* o = &ops.v[k];
            char why[300];

            if (o->msg >= 0) {
                if (fkd_text_set_codes(db, o->msg, o->codes, o->n, why, sizeof(why))) {
                    applied++;
                } else {
                    fkd_diag(d, 2, o->line, "%s", why);
                }
            } else if (o->comp >= 0) {
                /* one byte of a colour: the colour as it is now with that byte replaced */
                uint32_t c = (uint32_t)fkd_get(db, o->t, o->row, o->f, 0);
                int sh = 8 * (3 - o->comp);

                c = (c & ~(0xFFu << sh)) | ((uint32_t)o->value << sh);
                if (fkd_set(db, o->t, o->row, o->f, (long long)c, why, sizeof(why))) {
                    applied++;
                } else {
                    fkd_diag(d, 2, o->line, "%s", why);
                }
            } else if (fkd_set(db, o->t, o->row, o->f, o->value, why, sizeof(why))) {
                applied++;
            } else {
                fkd_diag(d, 2, o->line, "%s", why);
            }
        }
        for (k = 0; touched != 0 && k < 32; k++) {
            char why[300];
            int j, first = -1;

            if (!(touched & (1u << k)) || fkd_arena_masks_check(db, k, why, sizeof(why))) {
                continue;
            }
            /* the file's masks for this arena are not applied: put back what was there before the file (still in batch mode) */
            for (j = ops.n - 1; j >= 0; j--) {
                const Op* o = &ops.v[j];
                char w2[300];

                if (o->msg < 0 && fkd_is_arena_mask(o->t, o->f) && o->row == k) {
                    fkd_set(db, o->t, o->row, o->f, before[j], w2, sizeof(w2));
                    first = j;
                }
            }
            fkd_diag(d, 2, first >= 0 ? ops.v[first].line : 0, "%s; the file's masks for arena %d are not applied", why, k);
        }
        fkd_arena_batch(db, 0);
        free(before);
    }
    for (k = 0; k < ops.n; k++) {
        free(ops.v[k].codes);
    }
    free(ops.v);
    return d->errors == 0 ? applied : 0;
}

int fkd_locate(const char* sec, const char* key, const FkdTable** tp, int* rowp, const FkdField** fp, char* why, size_t n)
{
    char sbuf[128];
    char* part[4];
    int np = 0, ti, k;
    char* p;
    long ids[3] = { 0, 0, 0 };

    snprintf(sbuf, sizeof(sbuf), "%s", sec);
    for (p = sbuf; np < 4;) {
        char* dot = strchr(p, '.');

        part[np++] = p;
        if (dot == NULL) {
            break;
        }
        *dot = '\0';
        p = dot + 1;
    }
    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);
        const char* name = t->section != NULL ? t->section : t->key;
        int nsec = t->section != NULL ? t->nsec : t->ndim, inner[2] = { 0, 0 }, ni = 0, fi, count, comp = -1, all[3] = { 0, 0, 0 }, row;
        const char* rest = key;

        if (strcmp(name, part[0]) != 0 || np - 1 != nsec) {
            continue;
        }
        for (k = 0; k < nsec; k++) {
            if (!parse_id(part[1 + k], &ids[k]) || ids[k] >= t->dims[k]) {
                snprintf(why, n, "[%s]: \"%s\" is not an id (0 to %d)", sec, part[1 + k], t->dims[k] - 1);
                return 0;
            }
            all[k] = (int)ids[k];
        }
        if (t->ndim == 0) {
            size_t fl = strlen(t->f[0].key);
            long idx;

            if (strncmp(key, t->f[0].key, fl) != 0 || key[fl] != '.' || !parse_id(key + fl + 1, &idx) || idx < t->first ||
                idx >= t->first + t->rows) {
                continue;
            }
            *tp = t;
            *rowp = (int)(idx - t->first);
            *fp = &t->f[0];
            return 1;
        }
        if (t->prefix != NULL) {
            rest = match_prefix(t->prefix, key, inner, &ni);
            if (rest == NULL || ni != t->ndim - nsec) {
                continue;
            }
        }
        if (member_kind(t, rest, &fi, &count, &comp) != 1) {
            continue;
        }
        for (k = 0; k < ni; k++) {
            if (inner[k] < 0 || inner[k] >= t->dims[nsec + k]) {
                snprintf(why, n, "%s: index %d is out of range", key, inner[k]);
                return 0;
            }
            all[nsec + k] = inner[k];
        }
        row = t->ndim == 1 ? all[0] : (t->ndim == 2 ? all[0] * t->dims[1] + all[1] : (all[0] * t->dims[1] + all[1]) * t->dims[2] + all[2]);
        if (!fkd_row_exists(t, row)) {
            snprintf(why, n, "[%s]: no such row", sec);
            return 0;
        }
        *tp = t;
        *rowp = row;
        *fp = &t->f[fi];
        return 1;
    }
    snprintf(why, n, "[%s] %s: no such member", sec, key);
    return 0;
}
