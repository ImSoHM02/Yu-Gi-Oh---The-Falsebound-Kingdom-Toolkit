/*
 * fk_script: the assembler (text -> file bytes). Two passes: the first reads lines, takes the directives (.header, .node, ...) into
 * the image and lays commands out in slots; the second resolves labels and encodes. SCRIPTS.md describes the syntax.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fks_int.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TOK 40
#define MAX_ITEMS 2048

typedef struct Tok {
    char key[40]; /* empty for a positional word */
    char val[200];
} Tok;

typedef struct Line {
    char label[48];
    char head[48];
    Tok tok[MAX_TOK];
    int ntok;
    uint8_t raw[32];
    int nraw;
} Line;

typedef struct Val {
    int is_label;
    int is_name; /* a quoted name whose kind (monster, marshal, skill card) depends on another argument */
    int num;
    char lab[48];
    char name[96];
} Val;

typedef enum ItemType { IT_CMD, IT_MARKER, IT_SKIP, IT_RAW } ItemType;

typedef struct Item {
    int line, slot;
    ItemType type;
    const FksOp* op;
    Val v[FKS_MAX_FIELDS];
    uint8_t raw[32];
    int nraw;
    uint8_t bytes[16]; /* IT_RAW */
} Item;

typedef struct Label {
    char name[48];
    int slot, line;
} Label;

typedef struct Asm {
    const FksNames* names;
    FksDiag* d;
    uint8_t* img;
    Item* items;
    int n_items;
    Label* labels;
    int n_labels, cap_labels;
    int cur; /* next free slot */
    int seen_header, seen_nodes, seen_places;
    Val entry[2];
    int entry_line;
    int tail_set;
    int entry_set[2];
} Asm;

static int ieq(const char* a, const char* b)
{
    for (; *a && *b; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
    }
    return *a == *b;
}

#define ERR(a, line, ...) fks_diag((a)->d, 2, (line), __VA_ARGS__)
#define WARN(a, line, ...) fks_diag((a)->d, 1, (line), __VA_ARGS__)

/* ---- lexing ------------------------------------------------------------------------------------------------------------- */

static int hexval(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static int lex_line(Asm* a, const char* s, size_t n, Line* L, int lineno)
{
    size_t i = 0, code_end = n;
    int in_q = 0;
    size_t k;

    memset(L, 0, sizeof(*L));
    /* comment and original bytes */
    for (k = 0; k < n; k++) {
        if (s[k] == '"') {
            in_q = !in_q;
        } else if (s[k] == ';' && !in_q) {
            code_end = k;
            break;
        }
    }
    {
        size_t t = 0;

        while (t < code_end && isspace((unsigned char)s[t])) {
            t++;
        }
        if (t == code_end) {
            code_end = n; /* a comment-only line: nothing to take the original bytes for */
            i = n;
            goto lexed;
        }
    }
    if (code_end < n) {
        const char* c = s + code_end;
        size_t rest = n - code_end;

        for (k = 0; k + 1 < rest; k++) {
            if (c[k] == ';' && c[k + 1] == '~') {
                size_t j = k + 2;
                int hi = -1;

                while (j < rest) {
                    int h = hexval(c[j]);

                    if (h >= 0) {
                        if (hi < 0) {
                            hi = h;
                        } else {
                            if (L->nraw < 32) {
                                L->raw[L->nraw++] = (uint8_t)(hi << 4 | h);
                            }
                            hi = -1;
                        }
                    } else if (!isspace((unsigned char)c[j])) {
                        break;
                    }
                    j++;
                }
                if (hi >= 0 || j < rest) {
                    WARN(a, lineno, "';~' original bytes are malformed and ignored");
                    L->nraw = 0;
                }
                break;
            }
        }
    }
    while (i < code_end && isspace((unsigned char)s[i])) {
        i++;
    }
    /* label */
    {
        size_t j = i;

        if (j < code_end && (isalpha((unsigned char)s[j]) || s[j] == '_')) {
            while (j < code_end && (isalnum((unsigned char)s[j]) || s[j] == '_' || s[j] == '.')) {
                j++;
            }
            if (j < code_end && s[j] == ':') {
                if (j - i >= sizeof(L->label)) {
                    ERR(a, lineno, "label too long");
                    return 0;
                }
                memcpy(L->label, s + i, j - i);
                L->label[j - i] = '\0';
                i = j + 1;
                while (i < code_end && isspace((unsigned char)s[i])) {
                    i++;
                }
            }
        }
    }
    /* head word */
    {
        size_t j = i;

        while (j < code_end && !isspace((unsigned char)s[j])) {
            j++;
        }
        if (j - i >= sizeof(L->head)) {
            ERR(a, lineno, "word too long");
            return 0;
        }
        memcpy(L->head, s + i, j - i);
        L->head[j - i] = '\0';
        i = j;
    }
    /* arguments */
    while (i < code_end) {
        size_t j;
        Tok* t;
        char tmp[240];
        size_t len = 0;
        char* eq = NULL;
        int q = 0;

        while (i < code_end && isspace((unsigned char)s[i])) {
            i++;
        }
        if (i >= code_end) {
            break;
        }
        for (j = i; j < code_end && (q || !isspace((unsigned char)s[j])); j++) {
            if (s[j] == '"') {
                q = !q;
            }
            if (len + 1 < sizeof(tmp)) {
                tmp[len++] = s[j];
            }
        }
        tmp[len] = '\0';
        if (q) {
            ERR(a, lineno, "unterminated quote");
            return 0;
        }
        if (L->ntok == MAX_TOK) {
            ERR(a, lineno, "too many arguments");
            return 0;
        }
        t = &L->tok[L->ntok++];
        q = 0;
        for (k = 0; k < len; k++) {
            if (tmp[k] == '"') {
                q = !q;
            } else if (tmp[k] == '=' && !q) {
                eq = tmp + k;
                break;
            }
        }
        if (eq != NULL && eq != tmp && eq - tmp < (long)sizeof(t->key)) {
            memcpy(t->key, tmp, (size_t)(eq - tmp));
            t->key[eq - tmp] = '\0';
            snprintf(t->val, sizeof(t->val), "%s", eq + 1);
        } else {
            snprintf(t->val, sizeof(t->val), "%s", tmp);
        }
        i = j;
    }
lexed:
    return 1;
}

/* Splits a comma separated value into items (commas inside quotes stay). */
static int split_items(const char* v, char items[][200], int max)
{
    int n = 0, q = 0;
    size_t len = 0;

    for (;; v++) {
        if (*v == '"') {
            q = !q;
        }
        if ((*v == ',' && !q) || *v == '\0') {
            if (n < max) {
                items[n][len] = '\0';
                n++;
            }
            len = 0;
            if (*v == '\0') {
                break;
            }
        } else if (len + 1 < 200 && n < max) {
            items[n][len++] = *v;
        }
    }
    return n;
}

static int parse_num(const char* s, long* out)
{
    char* end;
    int neg = 0;
    long v;

    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    if (!isdigit((unsigned char)*s)) {
        return 0;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        v = (long)strtoul(s + 2, &end, 16);
        if (end == s + 2) {
            return 0;
        }
    } else {
        v = (long)strtoul(s, &end, 10);
    }
    if (*end != '\0') {
        return 0;
    }
    *out = neg ? -v : v;
    return 1;
}

/* ---- values ------------------------------------------------------------------------------------------------------------- */

static int is_ident(const char* s)
{
    if (!(isalpha((unsigned char)*s) || *s == '_')) {
        return 0;
    }
    for (; *s; s++) {
        if (!(isalnum((unsigned char)*s) || *s == '_' || *s == '.')) {
            return 0;
        }
    }
    return 1;
}

static int range_ok(int width, int sgn, long v)
{
    if (width == 1) {
        return v >= 0 && v <= 255;
    }
    return sgn ? v >= -32768 && v <= 32767 : v >= 0 && v <= 65535;
}

static int parse_name_value(Asm* a, int line, const FksField* f, const char* s, Val* v)
{
    char name[96];
    size_t n = strlen(s);
    int id;

    if (n < 2 || s[n - 1] != '"') {
        ERR(a, line, "bad quoted name %s", s);
        return 0;
    }
    memcpy(name, s + 1, n - 2);
    name[n - 2] = '\0';
    if (f->sem != SEM_MONSTER && f->sem != SEM_MARSHAL && f->sem != SEM_SKILL) {
        ERR(a, line, "argument `%s` does not take a name", f->name);
        return 0;
    }
    if (a->names == NULL) {
        ERR(a, line, "\"%s\": names need the game's text bank; pass --iso <disc> (or write the number)", name);
        return 0;
    }
    id = fks_name_lookup(a->names, f->sem, name);
    if (id == -1) {
        ERR(a, line, "no %s named \"%s\" (names as the game's text bank spells them, case and punctuation ignored)",
            f->sem == SEM_MONSTER ? "monster" : f->sem == SEM_MARSHAL ? "marshal" : "skill card", name);
        return 0;
    }
    if (id == -2) {
        ERR(a, line, "\"%s\" matches more than one entry; use the number", name);
        return 0;
    }
    v->num = id;
    return 1;
}

static int parse_field(Asm* a, int line, const FksField* f, const char* s, Val* v)
{
    long num;

    int sym;

    memset(v, 0, sizeof(*v));
    if (s[0] == '"') {
        if (f->sem != SEM_MONSTER && f->sem != SEM_MARSHAL && f->sem != SEM_SKILL && f->sem == SEM_NUM) {
            size_t n = strlen(s);

            if (n < 2 || s[n - 1] != '"' || n - 2 >= sizeof(v->name)) {
                ERR(a, line, "bad quoted name %s", s);
                return 0;
            }
            memcpy(v->name, s + 1, n - 2);
            v->name[n - 2] = '\0';
            v->is_name = 1;
            return 1;
        }
        return parse_name_value(a, line, f, s, v);
    }
    if (fks_sym_find(f->syms, s, &sym)) {
        v->num = sym;
        return 1;
    }
    if (f->sem == SEM_MSG && (ieq(s, "none") || ieq(s, "keep"))) {
        v->num = 0xFFFF;
        return 1;
    }
    if (f->sem == SEM_TARGET) {
        if (f->role != ROLE_JUMP && ieq(s, "next")) {
            v->num = (int)TARGET_NEXT;
            return 1;
        }
        if (f->role != ROLE_JUMP && ieq(s, "return")) {
            v->num = (int)TARGET_RETURN;
            return 1;
        }
        if (s[0] == '@') {
            if (!parse_num(s + 1, &num) || num < 0 || num >= (long)FKS_CMD_COUNT) {
                ERR(a, line, "bad slot number %s", s);
                return 0;
            }
            v->num = (int)FKS_SLOT_OFF((int)num);
            return 1;
        }
        if (parse_num(s, &num)) {
            if (!range_ok(2, 0, num)) {
                ERR(a, line, "%s=%s does not fit in 16 bits", f->name, s);
                return 0;
            }
            v->num = (int)num;
            return 1;
        }
        if (is_ident(s)) {
            v->is_label = 1;
            snprintf(v->lab, sizeof(v->lab), "%s", s);
            return 1;
        }
        ERR(a, line, "%s=%s is not a label, @slot or offset", f->name, s);
        return 0;
    }
    if (!parse_num(s, &num)) {
        ERR(a, line, "%s=%s: expected a number%s", f->name, s, f->syms != NULL ? " or a name from the table (see SCRIPTS.md)" : "");
        return 0;
    }
    if (f->ext != 0 && num > 255 && num <= 0xFFFF) {
        /* a monster id above 255: written in the extended form (0xBA in the byte, the id in the field's halfword) */
    } else if (!range_ok(f->width, f->sgn, num)) {
        ERR(a, line, "%s=%ld is out of range (%s)", f->name, num,
            f->ext != 0 ? "0..65535; ids above 255 take the extended form" : f->width == 1 ? "0..255" : f->sgn ? "-32768..32767" : "0..65535");
        return 0;
    }
    v->num = (int)num;
    return 1;
}

/* A missing argument: some have an obvious default. */
static int field_default(const FksField* f, int* value)
{
    const FksSym* s;

    if (f->role == ROLE_TAKEN || f->role == ROLE_NOT_TAKEN || strcmp(f->name, "win") == 0 || strcmp(f->name, "lose") == 0) {
        *value = 0;
        return 1;
    }
    for (s = f->syms; s != NULL && s->name != NULL; s++) {
        if (strcmp(s->name, "none") == 0) {
            *value = s->value;
            return 1;
        }
    }
    if (strncmp(f->name, "lv", 2) == 0 || strcmp(f->name, "popup") == 0 || strcmp(f->name, "marshal_level") == 0) {
        *value = 0;
        return 1;
    }
    return 0;
}

/* ---- directives --------------------------------------------------------------------------------------------------------- */

static const Tok* find_tok(const Line* L, const char* key)
{
    int i;

    for (i = 0; i < L->ntok; i++) {
        if (ieq(L->tok[i].key, key)) {
            return &L->tok[i];
        }
    }
    return NULL;
}

/* Rejects keys the directive does not know. */
static int check_keys(Asm* a, int line, const Line* L, const char* const* keys)
{
    int i, k, ok = 1;

    for (i = 0; i < L->ntok; i++) {
        int found = 0;

        for (k = 0; keys[k] != NULL; k++) {
            if (ieq(L->tok[i].key, keys[k])) {
                found = 1;
            }
        }
        if (!found) {
            ERR(a, line, "%s: unknown argument `%s` (known: %s%s%s%s%s%s)", L->head, L->tok[i].key[0] ? L->tok[i].key : L->tok[i].val, keys[0],
                keys[1] ? ", " : "", keys[1] ? keys[1] : "", keys[1] && keys[2] ? ", " : "", keys[1] && keys[2] ? keys[2] : "",
                keys[1] && keys[2] && keys[3] ? ", ..." : "");
            ok = 0;
        }
    }
    return ok;
}

/* A plain number or one of `syms`; a quoted name for SEM_* kinds. */
static int get_byte(Asm* a, int line, const Tok* t, int width, const FksSym* syms, int sem, long* out)
{
    FksField f;
    Val v;

    memset(&f, 0, sizeof(f));
    f.name = t->key;
    f.width = (uint8_t)width;
    f.sem = (uint8_t)sem;
    f.syms = syms;
    if (!parse_field(a, line, &f, t->val, &v)) {
        return 0;
    }
    if (v.is_label) {
        ERR(a, line, "%s: a number is expected", t->key);
        return 0;
    }
    *out = v.num;
    return 1;
}

static int get_list(Asm* a, int line, const Tok* t, int count, int width, const FksSym* syms, int sem, long* out, int mult)
{
    char items[8][200];
    int n = split_items(t->val, items, 8), i;

    if (n != count) {
        ERR(a, line, "%s needs %d comma separated values", t->key, count);
        return 0;
    }
    for (i = 0; i < n; i++) {
        Tok one;

        memset(&one, 0, sizeof(one));
        snprintf(one.key, sizeof(one.key), "%s", t->key);
        snprintf(one.val, sizeof(one.val), "%s", items[i]);
        if (mult > 1) {
            long v;

            if (!parse_num(items[i], &v) || v < 0 || v % mult != 0 || v / mult > 255) {
                ERR(a, line, "%s: %s is not a multiple of %d up to %d", t->key, items[i], mult, 255 * mult);
                return 0;
            }
            out[i] = v / mult;
        } else if (!get_byte(a, line, &one, width, syms, sem, &out[i])) {
            return 0;
        }
    }
    return 1;
}

static const FksSym SYM_OWNER[] = { { 0, "player" }, { 1, "enemy" }, { 2, "other" }, { 0xFF, "none" }, { -1, NULL } };
static const FksSym SYM_NONE[] = { { 0xFF, "none" }, { -1, NULL } };
static const FksSym SYM_PMODE[] = { { 0, "base" }, { 1, "map" }, { -1, NULL } };

static void set_byte(Asm* a, unsigned off, long v)
{
    a->img[off] = (uint8_t)v;
}

static void set_be16(Asm* a, unsigned off, long v)
{
    a->img[off] = (uint8_t)(v >> 8);
    a->img[off + 1] = (uint8_t)v;
}

static void dir_header(Asm* a, const Line* L, int line)
{
    static const char* const keys[] = { "day_sounds", "mission", "start", "end", "h08", "prices", "h10", NULL };
    long v[7];
    const Tok* t;
    int i;

    check_keys(a, line, L, keys);
    a->seen_header = 1;
    if ((t = find_tok(L, "day_sounds")) && get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, 0, v[0]);
    if ((t = find_tok(L, "mission")) && get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, 1, v[0]);
    if ((t = find_tok(L, "start")) && get_list(a, line, t, 3, 1, NULL, SEM_NUM, v, 1)) for (i = 0; i < 3; i++) set_byte(a, 2 + i, v[i]);
    if ((t = find_tok(L, "end")) && get_list(a, line, t, 3, 1, NULL, SEM_NUM, v, 1)) for (i = 0; i < 3; i++) set_byte(a, 5 + i, v[i]);
    if ((t = find_tok(L, "h08")) && get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, 8, v[0]);
    if ((t = find_tok(L, "prices")) && get_list(a, line, t, 7, 1, NULL, SEM_NUM, v, 10)) for (i = 0; i < 7; i++) set_byte(a, 9 + i, v[i]);
    if ((t = find_tok(L, "h10")) && get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, 0x10, v[0]);
}

static void dir_node(Asm* a, const Line* L, int line)
{
    static const char* const keys[] = { "owner", "attitude", "unk1", "kind", "facility_a", "facility_b", "value", "card", "unk6", "chance", "shop", "pad", "tag",
                                        "reward", NULL };
    long idx, v[8];
    unsigned o;
    const Tok* t;
    int i;

    if (L->ntok < 1 || L->tok[0].key[0] != '\0' || !parse_num(L->tok[0].val, &idx) || idx < 0 || idx >= FKS_NODE_COUNT) {
        ERR(a, line, ".node needs a base number 0..7 first");
        return;
    }
    {
        Line M = *L;

        memmove(&M.tok[0], &M.tok[1], sizeof(Tok) * (size_t)(M.ntok - 1));
        M.ntok--;
        L = &M;
        check_keys(a, line, L, keys);
        o = FKS_OFF_NODES + (unsigned)idx * 0x11;
        a->seen_nodes |= 1 << idx;
        if ((t = find_tok(L, "owner")) && get_byte(a, line, t, 1, SYM_OWNER, SEM_NUM, v)) set_byte(a, o, v[0]);
        /* attitude and card were `unk1` and `unk6` in the first dumps; both spellings are read */
        if ((t = find_tok(L, "attitude")) != NULL || (t = find_tok(L, "unk1")) != NULL) {
            if (get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, o + 1, v[0]);
        }
        if ((t = find_tok(L, "kind")) && get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, o + 2, v[0]);
        if ((t = find_tok(L, "facility_a")) && get_byte(a, line, t, 1, SYM_NONE, SEM_NUM, v)) set_byte(a, o + 3, v[0]);
        if ((t = find_tok(L, "facility_b")) && get_byte(a, line, t, 1, SYM_NONE, SEM_NUM, v)) set_byte(a, o + 4, v[0]);
        if ((t = find_tok(L, "value")) && get_list(a, line, t, 1, 1, NULL, SEM_NUM, v, 10)) set_byte(a, o + 5, v[0]);
        if ((t = find_tok(L, "card")) != NULL || (t = find_tok(L, "unk6")) != NULL) {
            if (get_byte(a, line, t, 1, SYM_NONE, SEM_SKILL, v)) set_byte(a, o + 6, v[0]);
        }
        if ((t = find_tok(L, "chance")) && get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, o + 7, v[0]);
        if ((t = find_tok(L, "shop")) && get_list(a, line, t, 3, 1, SYM_NONE, SEM_SKILL, v, 1)) for (i = 0; i < 3; i++) set_byte(a, o + 8 + (unsigned)i, v[i]);
        if ((t = find_tok(L, "pad")) && get_list(a, line, t, 5, 1, NULL, SEM_NUM, v, 1)) for (i = 0; i < 5; i++) set_byte(a, o + 11 + (unsigned)i, v[i]);
        if ((t = find_tok(L, "tag")) && get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, o + 16, v[0]);
        if ((t = find_tok(L, "reward"))) {
            if (idx != 7) {
                ERR(a, line, "`reward` belongs to .node 7 (the mission's gold is that record's last byte)");
            } else if (get_list(a, line, t, 1, 1, NULL, SEM_NUM, v, 10)) {
                set_byte(a, o + 16, v[0]);
            }
        }
    }
}

/* `pad=` bytes are written in hex by the dumper: accept hex digits without a prefix there */
static void fix_hex_pad(Line* L)
{
    int i;

    for (i = 0; i < L->ntok; i++) {
        if (ieq(L->tok[i].key, "pad") || ieq(L->tok[i].key, "tail")) {
            char out[200];
            char items[8][200];
            int n = split_items(L->tok[i].val, items, 8), k;

            out[0] = '\0';
            for (k = 0; k < n; k++) {
                char one[220];
                int all_hex = items[k][0] != '\0';
                const char* p;

                for (p = items[k]; *p; p++) {
                    if (hexval(*p) < 0) {
                        all_hex = 0;
                    }
                }
                if (all_hex && !(items[k][0] == '0' && (items[k][1] == 'x' || items[k][1] == 'X'))) {
                    snprintf(one, sizeof(one), "%s0x%s", k ? "," : "", items[k]);
                } else {
                    snprintf(one, sizeof(one), "%s%s", k ? "," : "", items[k]);
                }
                strncat(out, one, sizeof(out) - strlen(out) - 1);
            }
            snprintf(L->tok[i].val, sizeof(L->tok[i].val), "%s", out);
        }
    }
}

static void dir_reward(Asm* a, const Line* L, int line)
{
    static const char* const keys[] = { "skills", NULL };
    long v[3];
    const Tok* t;
    int i;

    check_keys(a, line, L, keys);
    if ((t = find_tok(L, "skills")) && get_list(a, line, t, 3, 1, SYM_NONE, SEM_SKILL, v, 1)) {
        for (i = 0; i < 3; i++) set_byte(a, FKS_OFF_REWARD_SKILLS + (unsigned)i, v[i]);
    }
}

static const FksSym SYM_MSGNONE[] = { { 0xFFFF, "none" }, { -1, NULL } };

static void dir_messages(Asm* a, const Line* L, int line)
{
    static const char* const keys[] = { "win", "lose", NULL };
    long v[3];
    const Tok* t;
    int i;

    check_keys(a, line, L, keys);
    if ((t = find_tok(L, "win")) && get_list(a, line, t, 3, 2, SYM_MSGNONE, SEM_MSG, v, 1)) {
        for (i = 0; i < 3; i++) set_be16(a, FKS_OFF_WIN_MSG + 2 * (unsigned)i, v[i]);
    }
    if ((t = find_tok(L, "lose")) && get_list(a, line, t, 3, 2, SYM_MSGNONE, SEM_MSG, v, 1)) {
        for (i = 0; i < 3; i++) set_be16(a, FKS_OFF_LOSE_MSG + 2 * (unsigned)i, v[i]);
    }
}

static void dir_place(Asm* a, const Line* L, int line)
{
    static const char* const keys[] = { "tag", "mode", "base", "x", "z", NULL };
    long idx, v[2];
    unsigned o;
    const Tok* t;
    Line M;

    if (L->ntok < 1 || L->tok[0].key[0] != '\0' || !parse_num(L->tok[0].val, &idx) || idx < 0 || idx >= FKS_PLACE_COUNT) {
        ERR(a, line, ".place needs a number 0..15 first (side * 8 + unit)");
        return;
    }
    M = *L;
    memmove(&M.tok[0], &M.tok[1], sizeof(Tok) * (size_t)(M.ntok - 1));
    M.ntok--;
    L = &M;
    check_keys(a, line, L, keys);
    o = FKS_OFF_PLACEMENTS + (unsigned)idx * 8;
    a->seen_places |= 1 << idx;
    if ((t = find_tok(L, "tag")) && get_list(a, line, t, 2, 1, NULL, SEM_NUM, v, 1)) {
        set_byte(a, o, v[0]);
        set_byte(a, o + 1, v[1]);
    }
    if ((t = find_tok(L, "mode")) && get_byte(a, line, t, 1, SYM_PMODE, SEM_NUM, v)) set_byte(a, o + 2, v[0]);
    if ((t = find_tok(L, "base")) && get_byte(a, line, t, 1, NULL, SEM_NUM, v)) set_byte(a, o + 3, v[0]);
    if ((t = find_tok(L, "x"))) {
        FksField f = { "x", 0, 2, 1, SEM_COORD, ROLE_NONE, NULL, "" };
        Val val;

        if (parse_field(a, line, &f, t->val, &val)) set_be16(a, o + 4, val.num);
    }
    if ((t = find_tok(L, "z"))) {
        FksField f = { "z", 0, 2, 1, SEM_COORD, ROLE_NONE, NULL, "" };
        Val val;

        if (parse_field(a, line, &f, t->val, &val)) set_be16(a, o + 6, val.num);
    }
}

static void dir_entry(Asm* a, const Line* L, int line)
{
    static const char* const keys[] = { "hub", "map", "tail", NULL };
    FksField f = { "entry", 0, 2, 0, SEM_TARGET, ROLE_JUMP, NULL, "" };
    const Tok* t;
    long v[4];
    int i;

    check_keys(a, line, L, keys);
    a->entry_line = line;
    for (i = 0; i < 2; i++) {
        if ((t = find_tok(L, i == 0 ? "hub" : "map"))) {
            parse_field(a, line, &f, t->val, &a->entry[i]);
            a->entry_set[i] = 1;
        }
    }
    if ((t = find_tok(L, "tail")) && get_list(a, line, t, 4, 1, NULL, SEM_NUM, v, 1)) {
        for (i = 0; i < 4; i++) set_byte(a, FKS_OFF_TAIL + (unsigned)i, v[i]);
        a->tail_set = 1;
    }
}

/* ---- commands ----------------------------------------------------------------------------------------------------------- */

static Item* new_item(Asm* a, int line, int nslots, ItemType type)
{
    Item* it;

    if (a->cur + nslots > (int)FKS_CMD_COUNT) {
        ERR(a, line, "the script is full: slot %d needs room for %d, the file has %u command slots", a->cur, nslots, FKS_CMD_COUNT);
        return NULL;
    }
    if (a->n_items == MAX_ITEMS) {
        ERR(a, line, "too many lines");
        return NULL;
    }
    it = &a->items[a->n_items++];
    memset(it, 0, sizeof(*it));
    it->line = line;
    it->slot = a->cur;
    it->type = type;
    a->cur += nslots;
    return it;
}

static void add_label(Asm* a, const char* name, int slot, int line)
{
    int i;

    for (i = 0; i < a->n_labels; i++) {
        if (strcmp(a->labels[i].name, name) == 0) {
            ERR(a, line, "label %s is already defined at line %d", name, a->labels[i].line);
            return;
        }
    }
    if (a->n_labels == a->cap_labels) {
        a->cap_labels = a->cap_labels * 2 + 64;
        a->labels = (Label*)realloc(a->labels, (size_t)a->cap_labels * sizeof(Label));
    }
    snprintf(a->labels[a->n_labels].name, sizeof(a->labels[0].name), "%s", name);
    a->labels[a->n_labels].slot = slot;
    a->labels[a->n_labels].line = line;
    a->n_labels++;
}


/* Quoted names in an argument that holds a monster, marshal or skill card id depending on another argument. */
static void resolve_names(Asm* a, int line, Item* it)
{
    const FksOp* op = it->op;
    int k;

    for (k = 0; k < op->nf; k++) {
        const FksField* f = &op->f[k];
        int sem = -1, sel = -1, j;
        char q[100];
        int id;

        if (!it->v[k].is_name) {
            continue;
        }
        for (j = 0; j < op->nf; j++) {
            if (strcmp(op->f[j].name, op->op == 35 ? "mode" : op->op == 60 ? "side" : "kind") == 0) {
                sel = it->v[j].num;
            }
        }
        switch (op->op) {
        case 35:
            sem = sel == 0 ? SEM_MONSTER : sel == 1 ? SEM_SKILL : -1;
            break;
        case 36: /* kind 0 names a marshal slot of the story, not a marshal: a number only */
            sem = sel > 0 ? SEM_MONSTER : -1;
            break;
        case 43:
            sem = sel == 0 ? SEM_MARSHAL : sel > 0 ? SEM_MONSTER : -1;
            break;
        case 22:
            sem = strcmp(f->name, "face") == 0 ? (sel == 0 ? SEM_MARSHAL : sel == 1 ? SEM_MONSTER : -1) : -1;
            break;
        case 60:
            sem = sel == 0 ? SEM_MARSHAL : -1;
            break;
        default:
            break;
        }
        if (sem < 0) {
            ERR(a, line, "%s: a name does not fit here (it needs mode/kind to name a monster, marshal or skill card)", f->name);
            continue;
        }
        if (a->names == NULL) {
            ERR(a, line, "\"%s\": names need the game's text bank; pass --iso <disc> (or write the number)", it->v[k].name);
            continue;
        }
        snprintf(q, sizeof(q), "%s", it->v[k].name);
        id = fks_name_lookup(a->names, sem, q);
        if (id < 0) {
            ERR(a, line, id == -2 ? "\"%s\" matches more than one entry; use the number" : "no %s named \"%s\"", id == -2 ? q : (sem == SEM_MONSTER ? "monster" : sem == SEM_MARSHAL ? "marshal" : "skill card"), q);
            continue;
        }
        it->v[k].num = id;
        it->v[k].is_name = 0;
    }
}

static void cmd_line(Asm* a, const Line* L, int line)
{
    const FksOp* op;
    Item* it;
    int k, i;
    int given[FKS_MAX_FIELDS];

    if (ieq(L->head, "marker") || ieq(L->head, "skip")) {
        int marker = ieq(L->head, "marker");
        const Tok* t = find_tok(L, "mode");

        for (i = 0; i < L->ntok; i++) {
            if (!ieq(L->tok[i].key, marker ? "mode" : "")) {
                ERR(a, line, "%s: unknown argument `%s`", L->head, L->tok[i].key[0] ? L->tok[i].key : L->tok[i].val);
                return;
            }
        }
        if (marker && t == NULL) {
            ERR(a, line, "marker needs mode=<number>");
            return;
        }
        it = new_item(a, line, 1, marker ? IT_MARKER : IT_SKIP);
        if (it == NULL) {
            return;
        }
        if (marker) {
            FksField f = { "mode", 0, 2, 0, SEM_NUM, ROLE_NONE, NULL, "" };

            parse_field(a, line, &f, t->val, &it->v[0]);
        }
        memcpy(it->raw, L->raw, sizeof(it->raw));
        it->nraw = L->nraw;
        return;
    }
    if (ieq(L->head, "raw")) {
        uint8_t b[16];
        int nb = 0, hi = -1;

        for (i = 0; i < L->ntok; i++) {
            const char* p;

            for (p = L->tok[i].val; *p; p++) {
                int h = hexval(*p);

                if (h < 0) {
                    ERR(a, line, "raw needs 32 hex digits");
                    return;
                }
                if (hi < 0) {
                    hi = h;
                } else {
                    if (nb < 16) b[nb] = (uint8_t)(hi << 4 | h);
                    nb++;
                    hi = -1;
                }
            }
        }
        if (nb != 16 || hi >= 0) {
            ERR(a, line, "raw needs exactly 16 bytes (32 hex digits), got %d", nb);
            return;
        }
        it = new_item(a, line, 1, IT_RAW);
        if (it != NULL) {
            memcpy(it->bytes, b, 16);
        }
        return;
    }
    if (ieq(L->head, "call")) {
        /* an unconditional call: opcode 63 with the same target for both outcomes */
        const Tok* t = find_tok(L, "target");
        FksField f = { "target", 0, 2, 0, SEM_TARGET, ROLE_TAKEN, NULL, "" };

        op = fks_op_by_code(63);
        if (L->ntok != 1 || t == NULL) {
            ERR(a, line, "call needs exactly target=<label>");
            return;
        }
        it = new_item(a, line, 1, IT_CMD);
        if (it == NULL) {
            return;
        }
        it->op = op;
        if (parse_field(a, line, &f, t->val, &it->v[0])) {
            it->v[1] = it->v[0];
        }
        memcpy(it->raw, L->raw, sizeof(it->raw));
        it->nraw = L->nraw;
        return;
    }
    op = fks_op_by_name(L->head);
    if (op == NULL) {
        ERR(a, line, "unknown command `%s`", L->head);
        return;
    }
    memset(given, 0, sizeof(given));
    it = new_item(a, line, op->records, IT_CMD);
    if (it == NULL) {
        return;
    }
    it->op = op;
    for (i = 0; i < L->ntok; i++) {
        const Tok* t = &L->tok[i];

        if (t->key[0] == '\0') {
            ERR(a, line, "%s: arguments are written name=value (`%s`)", op->name, t->val);
            continue;
        }
        for (k = 0; k < op->nf; k++) {
            if (ieq(op->f[k].name, t->key) || (op->f[k].alias != NULL && ieq(op->f[k].alias, t->key))) {
                break;
            }
        }
        if (k == op->nf) {
            FksBuf names = { 0 };
            int j;

            for (j = 0; j < op->nf; j++) {
                fks_buf_printf(&names, "%s%s", j ? ", " : "", op->f[j].name);
            }
            ERR(a, line, "%s has no argument `%s` (it has: %s)", op->name, t->key, names.p ? names.p : "none");
            fks_buf_free(&names);
            continue;
        }
        if (given[k]) {
            ERR(a, line, "%s: `%s` given twice", op->name, t->key);
            continue;
        }
        given[k] = 1;
        parse_field(a, line, &op->f[k], t->val, &it->v[k]);
    }
    for (k = 0; k < op->nf; k++) {
        if (!given[k]) {
            int dv;

            if (field_default(&op->f[k], &dv)) {
                it->v[k].num = dv;
            } else {
                ERR(a, line, "%s: missing argument `%s`", op->name, op->f[k].name);
            }
        }
    }
    resolve_names(a, line, it);
    memcpy(it->raw, L->raw, sizeof(it->raw));
    it->nraw = L->nraw;
}

/* ---- pass 2 ------------------------------------------------------------------------------------------------------------- */

static int resolve(Asm* a, int line, const Val* v, int* out)
{
    int i;

    if (!v->is_label) {
        *out = v->num;
        return 1;
    }
    for (i = 0; i < a->n_labels; i++) {
        if (strcmp(a->labels[i].name, v->lab) == 0) {
            *out = (int)FKS_SLOT_OFF(a->labels[i].slot);
            return 1;
        }
    }
    ERR(a, line, "unknown label `%s`", v->lab);
    return 0;
}

static void encode_item(Asm* a, const Item* it, int* slot_line)
{
    uint8_t rec[32];
    int nrec = 1;
    uint32_t used = 0;
    int j;

    memset(rec, 0, sizeof(rec));
    if (it->type == IT_RAW) {
        memcpy(rec, it->bytes, 16);
        used = 0xFFFF;
    } else if (it->type == IT_SKIP) {
        fks_default_skip(rec);
        used = 1;
    } else if (it->type == IT_MARKER) {
        fks_default_marker(it->v[0].num, rec);
        used = 0xD;
    } else {
        int vals[FKS_MAX_FIELDS], k, ok = 1;

        for (k = 0; k < it->op->nf; k++) {
            if (!resolve(a, it->line, &it->v[k], &vals[k])) {
                ok = 0;
                vals[k] = 0;
            }
        }
        (void)ok;
        fks_default_cmd(it->op, vals, rec);
        nrec = it->op->records;
        used = fks_cmd_used_mask(it->op, rec);
    }
    for (j = 0; j < 16 * nrec && j < it->nraw; j++) {
        if (!(used & (1u << j))) {
            rec[j] = it->raw[j];
        }
    }
    memcpy(a->img + FKS_SLOT_OFF(it->slot), rec, (size_t)nrec * 16);
    for (j = 0; j < nrec && slot_line != NULL; j++) {
        slot_line[it->slot + j] = it->line;
    }
}

int fks_assemble(const char* text, size_t len, const FksNames* names, uint8_t out[FKS_LSC_SIZE], int* slot_line, FksDiag* d)
{
    Asm a;
    Line* L = (Line*)malloc(sizeof(Line));
    size_t pos = 0;
    int lineno = 0, i, in_code = 0;
    int errors_before = d != NULL ? d->errors : 0;

    memset(&a, 0, sizeof(a));
    a.names = names;
    a.d = d;
    a.img = out;
    a.items = (Item*)malloc(sizeof(Item) * MAX_ITEMS);
    memset(out, 0, FKS_LSC_SIZE);
    if (slot_line != NULL) {
        memset(slot_line, 0, sizeof(int) * FKS_CMD_COUNT);
    }
    /* unused records of a hand-written script are 0x4C-free; entry points default to "none" */
    set_be16(&a, FKS_OFF_ENTRY_A, 0xFFF0);

    while (pos < len) {
        size_t e = pos;

        while (e < len && text[e] != '\n') {
            e++;
        }
        lineno++;
        {
            size_t n = e - pos;

            if (n > 0 && text[pos + n - 1] == '\r') {
                n--;
            }
            if (lex_line(&a, text + pos, n, L, lineno)) {
                if (L->label[0] != '\0') {
                    add_label(&a, L->label, a.cur, lineno);
                }
                if (L->head[0] != '\0') {
                    if (L->head[0] == '.') {
                        fix_hex_pad(L);
                        if (ieq(L->head, ".header")) dir_header(&a, L, lineno);
                        else if (ieq(L->head, ".node")) dir_node(&a, L, lineno);
                        else if (ieq(L->head, ".reward")) dir_reward(&a, L, lineno);
                        else if (ieq(L->head, ".messages")) dir_messages(&a, L, lineno);
                        else if (ieq(L->head, ".place")) dir_place(&a, L, lineno);
                        else if (ieq(L->head, ".entry")) dir_entry(&a, L, lineno);
                        else if (ieq(L->head, ".code")) in_code = 1;
                        else if (ieq(L->head, ".org") || ieq(L->head, ".space")) {
                            long v;

                            if (L->ntok != 1 || !parse_num(L->tok[0].val, &v) || v < 0 || v > (long)FKS_CMD_COUNT) {
                                ERR(&a, lineno, "%s needs a slot count 0..%u", L->head, FKS_CMD_COUNT);
                            } else if (ieq(L->head, ".org")) {
                                if (v < a.cur) {
                                    ERR(&a, lineno, ".org %ld is behind the current slot %d", v, a.cur);
                                } else {
                                    a.cur = (int)v;
                                }
                            } else if (a.cur + v > (long)FKS_CMD_COUNT) {
                                ERR(&a, lineno, ".space %ld runs past the last slot", v);
                            } else {
                                a.cur += (int)v;
                            }
                        } else {
                            ERR(&a, lineno, "unknown directive %s", L->head);
                        }
                    } else {
                        if (!in_code) {
                            WARN(&a, lineno, "command before `.code`: taken as part of the code");
                            in_code = 1;
                        }
                        cmd_line(&a, L, lineno);
                    }
                }
            }
        }
        pos = e + 1;
    }
    if (!a.seen_header) {
        WARN(&a, 0, "no .header: its bytes stay zero");
    }
    {
        char list[96];
        int n, first;

        for (n = 0, first = -1, i = 0, list[0] = '\0'; i < FKS_NODE_COUNT; i++) {
            if (!(a.seen_nodes & (1 << i))) {
                n++;
                first = first < 0 ? i : first;
                snprintf(list + strlen(list), sizeof(list) - strlen(list), "%s%d", list[0] ? "," : "", i);
            }
        }
        if (n > 0) {
            WARN(&a, 0, "no .node line for base%s %s: its bytes stay zero", n > 1 ? "s" : "", list);
        }
        for (n = 0, i = 0, list[0] = '\0'; i < FKS_PLACE_COUNT; i++) {
            if (!(a.seen_places & (1 << i))) {
                n++;
                snprintf(list + strlen(list), sizeof(list) - strlen(list), "%s%d", list[0] ? "," : "", i);
            }
        }
        if (n > 0) {
            WARN(&a, 0, "no .place line for placement%s %s: its bytes stay zero", n > 1 ? "s" : "", list);
        }
    }
    /* entry points */
    for (i = 0; i < 2; i++) {
        int off;

        if (a.entry_line == 0) {
            if (i == 1) WARN(&a, 0, "no .entry: the script has no start");
            break;
        }
        if (a.entry_set[i]) {
            if (resolve(&a, a.entry_line, &a.entry[i], &off)) {
                set_be16(&a, FKS_OFF_ENTRY_A + 2u * (unsigned)i, off);
            }
        }
    }
    for (i = 0; i < a.n_items; i++) {
        encode_item(&a, &a.items[i], slot_line);
    }
    free(a.items);
    free(a.labels);
    free(L);
    return d == NULL || d->errors == errors_before;
}
