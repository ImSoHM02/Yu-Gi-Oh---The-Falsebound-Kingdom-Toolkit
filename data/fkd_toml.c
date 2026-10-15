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

static void export_tables(const FkdDb* db, unsigned flags, const char* only, FkdBuf* out)
{
    int ti;
    const int comments = !(flags & FKD_EXPORT_NO_COMMENTS);

    for (ti = 0; ti < fkd_table_count(); ti++) {
        const FkdTable* t = fkd_table_at(ti);
        int r, fi, section_open = 0;

        if (only != NULL && only[0] != '\0' && strcmp(only, t->key) != 0) {
            continue;
        }
        for (r = 0; r < t->rows; r++) {
            int row_has = 0;
            char sec[64], name[160];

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
                {
                    char key[64], en[200];
                    int32_t v = fkd_get(db, t, r, f, 0), o = fkd_get(db, t, r, f, 1);

                    fkd_field_key(t, r, f, key, sizeof(key));
                    fkd_buf_printf(out, "%s = %d", key, (int)v);
                    if (comments) {
                        fkd_enum_name(db, f->en, v, en, sizeof(en));
                        if (f->en == FKD_EN_TRAIT_KIND) {
                            en[0] = '\0'; /* the game's own sentence: not repeated in the file */
                        }
                        if (v != o && en[0] != '\0') {
                            fkd_buf_printf(out, "  # %s; was %d", en, (int)o);
                        } else if (v != o) {
                            fkd_buf_printf(out, "  # was %d", (int)o);
                        } else if (en[0] != '\0') {
                            fkd_buf_printf(out, "  # %s", en);
                        }
                    }
                    fkd_buf_puts(out, "\n");
                }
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

typedef enum { V_INT, V_STR, V_ARRAY } VKind;

typedef struct Val {
    VKind kind;
    long long i;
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

static int add_value(const FkdDb* db, Ops* ops, const FkdTable* t, int row, const FkdField* f, const Val* v, FkdDiag* d, int line, const char* key)
{
    char why[300];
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
    if (v->kind != V_INT) {
        fkd_diag(d, 2, line, "%s needs an integer", key);
        return 0;
    }
    if (!fkd_check(t, f, v->i, why, sizeof(why))) {
        fkd_diag(d, 2, line, "%s", why);
        return 0;
    }
    op = op_new(ops);
    op->t = t;
    op->row = row;
    op->f = f;
    op->value = v->i;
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

/* An entry `key = v` of section `sec`. */
static int resolve(const FkdDb* db, Ops* ops, const char* sec, const char* key, const Val* v, FkdDiag* d, int line)
{
    char sbuf[128];
    char* part[4];
    int np = 0;
    char* p;
    const FkdTable* t;
    long ids[2] = { 0, 0 };
    int row = 0, fi, k;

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
    t = fkd_table_find(part[0]);
    if (t == NULL) {
        fkd_diag(d, 2, line, "unknown table [%s] (tables: monster, skill, marshal, growth, exp, marshal_growth, affinity, affinity_thresholds, text)",
                 sec);
        return 0;
    }
    if (np - 1 != t->ndim) {
        fkd_diag(d, 2, line, "[%s]: the %s table is named with %d id(s): [%s%s]", sec, t->key, t->ndim, t->key,
                 t->ndim == 0 ? "" : (t->ndim == 1 ? ".<id>" : ".<id>.<id>"));
        return 0;
    }
    for (k = 0; k < t->ndim; k++) {
        if (!parse_id(part[1 + k], &ids[k]) || ids[k] >= t->dims[k]) {
            fkd_diag(d, 2, line, "[%s]: \"%s\" is not an id of the %s table (0 to %d)", sec, part[1 + k], t->key, t->dims[k] - 1);
            return 0;
        }
    }
    row = t->ndim == 2 ? (int)(ids[0] * t->dims[1] + ids[1]) : (int)ids[0];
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
    fi = fkd_field_find(t, key);
    if (fi >= 0) {
        if (v->kind == V_ARRAY && t->f[fi].width == 0) {
            return add_value(db, ops, t, row, &t->f[fi], v, d, line, key); /* glyph codes */
        }
        return add_value(db, ops, t, row, &t->f[fi], v, d, line, key);
    }
    {
        /* an array for the members "key.0", "key.1"... (or "key.0.0", ... in order) */
        size_t kl = strlen(key);
        int first = -1, count = 0;

        for (k = 0; k < t->nf; k++) {
            if (strncmp(t->f[k].key, key, kl) == 0 && t->f[k].key[kl] == '.' && t->f[k].width != 0) {
                if (first < 0) {
                    first = k;
                }
                count++;
            }
        }
        if (count == 0) {
            char names[600];
            size_t len = 0;

            names[0] = '\0';
            for (k = 0; k < t->nf && len + 40 < sizeof(names); k++) {
                len += (size_t)snprintf(names + len, sizeof(names) - len, "%s%s", k ? ", " : "", t->f[k].key);
            }
            fkd_diag(d, 2, line, "[%s] has no member \"%s\" (members: %s)", sec, key, names);
            return 0;
        }
        if (v->kind != V_ARRAY || v->n != count) {
            fkd_diag(d, 2, line, "%s is %d values: give an array of %d, or set one (%s)", key, count, count, t->f[first].key);
            return 0;
        }
        for (k = 0; k < count; k++) {
            if (!add_value(db, ops, t, row, &t->f[first + k], &v->items[k], d, line, t->f[first + k].key)) {
                return 0;
            }
        }
        return 1;
    }
}

int fkd_import(FkdDb* db, const char* text, size_t len, FkdDiag* d)
{
    Rd r;
    Ops ops = { 0 };
    char sec[128] = "";
    int skip_section = 0, applied = 0, k;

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
            skip_section = 0;
            {
                char first[40];
                size_t fl = strcspn(sec, ".");

                snprintf(first, sizeof(first), "%.*s", (int)(fl < 39 ? fl : 39), sec);
                if (strcmp(first, "arena") == 0 || strcmp(first, "stage") == 0) {
                    skip_section = 1;
                    fkd_diag(d, 1, r.line, "[%s] skipped: the arena and stage tables are not edited by this version", sec);
                }
            }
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
            if (!skip_section) {
                if (sec[0] == '\0') {
                    fkd_diag(d, 2, line, "%s is outside any [section]", key);
                } else {
                    resolve(db, &ops, sec, key, &v, d, line);
                }
            }
            val_free(&v);
        }
    }
    if (d->errors == 0) {
        for (k = 0; k < ops.n; k++) {
            const Op* o = &ops.v[k];
            char why[300];

            if (o->msg >= 0) {
                if (fkd_text_set_codes(db, o->msg, o->codes, o->n, why, sizeof(why))) {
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
    }
    for (k = 0; k < ops.n; k++) {
        free(ops.v[k].codes);
    }
    free(ops.v);
    return d->errors == 0 ? applied : 0;
}
