/*
 * fk_script: the disassembler (file bytes -> text) and the pieces it shares with the assembler (record scan, default encodings).
 * The text format is described in SCRIPTS.md.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fks_int.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- shared helpers ----------------------------------------------------------------------------------------------------- */

int fks_off_to_slot(unsigned off)
{
    if (off < FKS_CMD_BASE || off >= FKS_CMD_BASE + FKS_CMD_COUNT * FKS_REC || ((off - FKS_CMD_BASE) % FKS_REC) != 0) {
        return -1;
    }
    return (int)((off - FKS_CMD_BASE) / FKS_REC);
}

static int rec_is_zero(const uint8_t* r)
{
    int i;

    for (i = 0; i < 16; i++) {
        if (r[i] != 0) {
            return 0;
        }
    }
    return 1;
}

void fks_scan(const uint8_t* lsc, FksScan* s)
{
    int i;

    memset(s, 0, sizeof(*s));
    s->last = -1;
    for (i = 0; i < (int)FKS_CMD_COUNT; i++) {
        if (!rec_is_zero(lsc + FKS_SLOT_OFF(i))) {
            s->last = i;
        }
    }
    for (i = 0; i < (int)FKS_CMD_COUNT;) {
        const uint8_t* r = lsc + FKS_SLOT_OFF(i);
        const FksOp* op;

        if (rec_is_zero(r)) {
            s->type[i] = REC_ZERO;
        } else if (r[0] == MARKER_KIND) {
            s->type[i] = REC_MARKER;
        } else if (r[0] == SKIP_KIND) {
            s->type[i] = REC_SKIP;
        } else if (r[0] == 0 && (op = fks_op_by_code(r[1])) != NULL) {
            s->type[i] = REC_CMD;
            if (op->records == 2 && i + 1 < (int)FKS_CMD_COUNT) {
                s->type[i + 1] = REC_DATA;
                i += 2;
                continue;
            }
        } else {
            s->type[i] = REC_RAW;
        }
        i++;
    }
}

void fks_default_cmd(const FksOp* op, const int* values, uint8_t* rec)
{
    int k;

    memset(rec, 0, 32);
    rec[1] = op->op;
    for (k = 0; k < op->nf; k++) {
        fks_field_put(&op->f[k], rec, values[k]);
    }
}

void fks_default_marker(int mode, uint8_t* rec)
{
    memset(rec, 0, 16);
    rec[0] = MARKER_KIND;
    rec[1] = MARKER_OP;
    rec[2] = (uint8_t)(mode >> 8);
    rec[3] = (uint8_t)mode;
}

void fks_default_skip(uint8_t* rec)
{
    memset(rec, 0, 16);
    rec[0] = SKIP_KIND;
    rec[1] = 0xFF;
}

/* ---- formatting --------------------------------------------------------------------------------------------------------- */

typedef struct Dis {
    const uint8_t* lsc;
    FksScan scan;
    const FksNames* names;
    unsigned flags;
    int story; /* from the file name (fks_story_of_name), -1 unknown: names a marshal slot by its start unit */
    uint8_t labelled[FKS_CMD_COUNT];
} Dis;

/* The slot a branch offset names, if the dump can put a label there. */
static int label_slot(const Dis* d, unsigned off)
{
    int s = fks_off_to_slot(off);

    if (s < 0 || s > d->scan.last) {
        return -1;
    }
    switch (d->scan.type[s]) {
    case REC_CMD:
    case REC_MARKER:
    case REC_SKIP:
    case REC_RAW:
        return s;
    default:
        return -1;
    }
}

static void put_value(FksBuf* b, const Dis* d, const FksField* f, int v)
{
    const char* sym = fks_sym_name(f->syms, v);

    if (sym != NULL) {
        fks_buf_puts(b, sym);
        return;
    }
    if (f->sem == SEM_TARGET) {
        int s;

        if (f->role != ROLE_JUMP) {
            if (v == (int)TARGET_NEXT) {
                fks_buf_puts(b, "next");
                return;
            }
            if (v == (int)TARGET_RETURN) {
                fks_buf_puts(b, "return");
                return;
            }
        }
        s = label_slot(d, (unsigned)v);
        if (s >= 0) {
            fks_buf_printf(b, "L%04d", s);
        } else {
            fks_buf_printf(b, "0x%04X", v);
        }
        return;
    }
    switch (f->sem) {
    case SEM_MSG:
        fks_buf_printf(b, "0x%04X", v);
        break;
    case SEM_MONSTER:
        fks_buf_printf(b, v > 0xFF ? "%d" : "0x%02X", v); /* a new monster's id above 255 as a mod writes it */
        break;
    case SEM_MARSHAL:
    case SEM_SKILL:
    case SEM_HEX:
        fks_buf_printf(b, "0x%02X", v);
        break;
    default:
        fks_buf_printf(b, "%d", v);
        break;
    }
}

static void clean_text(char* s, size_t keep)
{
    size_t i, n = strlen(s);

    for (i = 0; i < n; i++) {
        if (s[i] == ';') {
            s[i] = ',';
        } else if (s[i] == '"') {
            s[i] = '\'';
        } else if ((unsigned char)s[i] < 0x20) {
            s[i] = ' ';
        }
    }
    if (n > keep) {
        s[keep] = '\0';
        strcat(s, "...");
    }
}

static void comment_msg(FksBuf* c, const FksNames* n, int id)
{
    char t[300];

    if (n != NULL && id != 0xFFFF && fks_msg_text(n, id, t, sizeof(t))) {
        clean_text(t, 64);
        fks_buf_printf(c, "  \"%s\"", t);
    }
}

static void comment_name(FksBuf* c, const char* who, const char* name)
{
    if (name != NULL && name[0] != '\0') {
        fks_buf_printf(c, "  %s %s", who, name);
    }
}

/* a marshal slot of the story, by the marshal of its start unit */
static void comment_slot(FksBuf* c, const FksNames* n, int story, int slot)
{
    int m = fks_start_marshal(n, story, slot);

    if (m >= 0) {
        comment_name(c, "slot:", fks_marshal_name(n, m));
    }
}

static void build_comment(FksBuf* c, const FksOp* op, const int* v, const FksNames* n, int story)
{
    int k;

    if (n == NULL) {
        return;
    }
    switch (op->op) {
    case 22:
        comment_msg(c, n, v[0]);
        if (v[1] < 3 && v[3] < 0xFF) {
            comment_name(c, v[2] == 0 ? "face:" : "face:", v[2] == 0 ? fks_marshal_name(n, v[3]) : v[2] == 1 ? fks_monster_name(n, v[3]) : NULL);
        }
        return;
    case 35:
        if (v[0] == 0) {
            comment_name(c, "monster:", fks_monster_name(n, v[1]));
        } else if (v[0] == 1) {
            comment_name(c, "skill:", fks_skill_name(n, v[1]));
        } else {
            comment_slot(c, n, story, v[1]);
        }
        return;
    case 36:
        if (v[0] == 0) {
            comment_slot(c, n, story, v[1]);
        } else {
            comment_name(c, "monster:", fks_monster_name(n, v[1]));
        }
        return;
    case 42:
        comment_slot(c, n, story, v[2]);
        return;
    case 58:
        comment_slot(c, n, story, v[0]);
        return;
    case 43:
        if (v[0] == 0) {
            comment_name(c, "marshal:", fks_marshal_name(n, v[1]));
        } else {
            comment_name(c, "monster:", fks_monster_name(n, v[1]));
        }
        return;
    case 60:
        if (v[0] == 0) {
            comment_name(c, "marshal:", fks_marshal_name(n, v[1]));
        }
        return;
    default:
        break;
    }
    for (k = 0; k < op->nf; k++) {
        const FksField* f = &op->f[k];

        if (fks_sym_name(f->syms, v[k]) != NULL) {
            continue;
        }
        switch (f->sem) {
        case SEM_MSG:
            comment_msg(c, n, v[k]);
            break;
        case SEM_MONSTER:
            comment_name(c, k > 0 && op->op == 41 ? "" : "monster:", fks_monster_name(n, v[k]));
            break;
        case SEM_MARSHAL:
            comment_name(c, "marshal:", fks_marshal_name(n, v[k]));
            break;
        case SEM_SKILL:
            comment_name(c, "skill:", fks_skill_name(n, v[k]));
            break;
        default:
            break;
        }
    }
}

static void put_hex_words(FksBuf* b, const uint8_t* p, int n)
{
    int i;

    for (i = 0; i < n; i++) {
        if (i > 0 && (i % 4) == 0) {
            fks_buf_putc(b, ' ');
        }
        fks_buf_printf(b, "%02x", p[i]);
    }
}

/* Writes the end of a command line: padding, the comment and the original bytes when the line alone does not rebuild them. */
static void end_line(FksBuf* out, const Dis* d, FksBuf* line, int slot, const FksBuf* extra, const uint8_t* dflt, int nbytes)
{
    const uint8_t* orig = d->lsc + FKS_SLOT_OFF(slot);
    size_t col = line->n;
    int differs = memcmp(orig, dflt, (size_t)nbytes) != 0;

    fks_buf_puts(out, line->p);
    if (!(d->flags & FKS_DIS_NO_COMMENTS) || (differs && !(d->flags & FKS_DIS_NO_RAW))) {
        while (col < 64) {
            fks_buf_putc(out, ' ');
            col++;
        }
        fks_buf_putc(out, ' ');
    }
    if (!(d->flags & FKS_DIS_NO_COMMENTS)) {
        fks_buf_printf(out, "; %04d", slot);
        if (extra != NULL && extra->p != NULL) {
            fks_buf_puts(out, extra->p);
        }
    }
    if (differs && !(d->flags & FKS_DIS_NO_RAW)) {
        fks_buf_puts(out, d->flags & FKS_DIS_NO_COMMENTS ? ";~ " : "  ;~ ");
        put_hex_words(out, orig, nbytes);
    }
    fks_buf_putc(out, '\n');
}

static void emit_cmd(FksBuf* out, Dis* d, int slot, const FksOp* op)
{
    const uint8_t* rec = d->lsc + FKS_SLOT_OFF(slot);
    FksBuf line = { 0 }, cm = { 0 };
    int v[FKS_MAX_FIELDS];
    uint8_t dflt[32];
    int k;

    for (k = 0; k < op->nf; k++) {
        v[k] = fks_field_get(&op->f[k], rec);
    }
    if (op->op == 63 && v[0] == v[1] && v[0] != (int)TARGET_NEXT && v[0] != (int)TARGET_RETURN) {
        /* both outcomes call the same block: an unconditional call (SCRIPTS.md) */
        fks_buf_printf(&line, "    %-18s target=", "call");
        put_value(&line, d, &op->f[0], v[0]);
    } else {
        fks_buf_printf(&line, "    %-18s", op->name);
        for (k = 0; k < op->nf; k++) {
            fks_buf_printf(&line, " %s=", op->f[k].name);
            put_value(&line, d, &op->f[k], v[k]);
        }
    }
    while (line.n > 0 && line.p[line.n - 1] == ' ') {
        line.p[--line.n] = '\0';
    }
    build_comment(&cm, op, v, d->names, d->story);
    fks_default_cmd(op, v, dflt);
    end_line(out, d, &line, slot, &cm, dflt, (int)op->records * 16);
    fks_buf_free(&line);
    fks_buf_free(&cm);
}

/* ---- the whole file ----------------------------------------------------------------------------------------------------- */

static void csv8(FksBuf* b, const uint8_t* p, int n, const char* fmt)
{
    int i;

    for (i = 0; i < n; i++) {
        fks_buf_printf(b, i ? ",%s" : "%s", "");
        fks_buf_printf(b, fmt, p[i]);
    }
}

static const char* owner_name(int v)
{
    return v == 0 ? "player" : v == 1 ? "enemy" : v == 2 ? "other" : v == 0xFF ? "none" : NULL;
}

static int be16(const uint8_t* p)
{
    return p[0] << 8 | p[1];
}

static void put_msg_list(FksBuf* b, const uint8_t* p)
{
    int i;

    for (i = 0; i < 3; i++) {
        int v = be16(p + 2 * i);

        if (i) {
            fks_buf_putc(b, ',');
        }
        if (v == 0xFFFF) {
            fks_buf_puts(b, "none");
        } else {
            fks_buf_printf(b, "0x%04X", v);
        }
    }
}

static void put_entry(FksBuf* b, const Dis* d, int off)
{
    int s = label_slot(d, (unsigned)off);

    if (s >= 0) {
        fks_buf_printf(b, "L%04d", s);
    } else {
        fks_buf_printf(b, "0x%04X", off);
    }
}

int fks_disassemble(const uint8_t* lsc, size_t size, const char* name, const FksNames* names, unsigned flags, FksBuf* out, FksDiag* dg)
{
    Dis d;
    int i;

    if (size != FKS_LSC_SIZE) {
        fks_diag(dg, 2, 0, "not a mission script: %u bytes, expected %u", (unsigned)size, FKS_LSC_SIZE);
        return 0;
    }
    memset(&d, 0, sizeof(d));
    d.lsc = lsc;
    d.names = names;
    d.flags = flags;
    d.story = fks_story_of_name(name);
    fks_scan(lsc, &d.scan);

    /* labels: every branch target and the two entry points that land on a line */
    for (i = 0; i <= d.scan.last; i++) {
        const FksOp* op;
        int k;

        if (d.scan.type[i] != REC_CMD) {
            continue;
        }
        op = fks_op_by_code(lsc[FKS_SLOT_OFF(i) + 1]);
        for (k = 0; k < op->nf; k++) {
            if (op->f[k].sem == SEM_TARGET) {
                int v = fks_field_get(&op->f[k], lsc + FKS_SLOT_OFF(i));
                int s = label_slot(&d, (unsigned)v);

                if (s >= 0 && (op->f[k].role == ROLE_JUMP || (v != (int)TARGET_NEXT && v != (int)TARGET_RETURN))) {
                    d.labelled[s] = 1;
                }
            }
        }
    }
    for (i = 0; i < 2; i++) {
        int s = label_slot(&d, (unsigned)be16(lsc + FKS_OFF_ENTRY_A + 2 * i));

        if (s >= 0) {
            d.labelled[s] = 1;
        }
    }

    fks_buf_printf(out, "; fk_script mission script: %s (%u bytes)\n", name != NULL ? name : "script", (unsigned)size);
    fks_buf_puts(out, "; One line = one 16-byte command slot. Branch targets are labels (L<slot>). The assembler places lines in order, so inserting\n");
    fks_buf_puts(out, "; or deleting lines is fine: every jump, call and entry point is a label. SCRIPTS.md describes every line.\n");
    if (!(flags & FKS_DIS_NO_RAW)) {
        fks_buf_puts(out, "; A trailing semicolon-tilde comment holds the bytes the game ignores in that slot, kept so that an unchanged script rebuilds\n");
        fks_buf_puts(out, "; byte for byte. Leave them, or delete them (the bytes then become zero).\n");
    }
    fks_buf_putc(out, '\n');

    /* header */
    {
        FksBuf b = { 0 };

        fks_buf_printf(&b, ".header day_sounds=%d mission=%d start=%d,%d,%d end=%d,%d,%d h08=%d prices=", lsc[0], lsc[1], lsc[2], lsc[3], lsc[4],
                       lsc[5], lsc[6], lsc[7], lsc[8]);
        for (i = 0; i < 7; i++) {
            fks_buf_printf(&b, i ? ",%d" : "%d", lsc[9 + i] * 10);
        }
        fks_buf_printf(&b, " h10=%d\n", lsc[0x10]);
        fks_buf_puts(out, b.p);
        fks_buf_free(&b);
    }
    /* nodes */
    for (i = 0; i < FKS_NODE_COUNT; i++) {
        const uint8_t* n = lsc + FKS_OFF_NODES + (unsigned)i * 0x11;
        FksBuf b = { 0 };

        char own[8], fa[8], fb[8], card[8];

        if (names != NULL && n[0] != 0xFF && (n[8] != 0xFF || n[9] != 0xFF || n[10] != 0xFF || (n[6] != 0xFF && fks_skill_name(names, n[6]) != NULL))) {
            int q, any = 0;

            fks_buf_printf(out, "; base %d", i);
            for (q = 0; q < 3; q++) {
                if (n[8 + q] != 0xFF && fks_skill_name(names, n[8 + q]) != NULL) {
                    fks_buf_printf(out, "%s %s", any ? "," : " shop:", fks_skill_name(names, n[8 + q]));
                    any = 1;
                }
            }
            if (n[6] != 0xFF && fks_skill_name(names, n[6]) != NULL) {
                fks_buf_printf(out, "%s card when taken: %s", any ? ";" : "", fks_skill_name(names, n[6]));
            }
            fks_buf_putc(out, '\n');
        }

        if (owner_name(n[0]) != NULL) {
            snprintf(own, sizeof(own), "%s", owner_name(n[0]));
        } else {
            snprintf(own, sizeof(own), "%d", n[0]);
        }
        if (n[3] == 0xFF) snprintf(fa, sizeof(fa), "none"); else snprintf(fa, sizeof(fa), "%d", n[3]);
        if (n[4] == 0xFF) snprintf(fb, sizeof(fb), "none"); else snprintf(fb, sizeof(fb), "%d", n[4]);
        if (n[6] == 0xFF) snprintf(card, sizeof(card), "none"); else snprintf(card, sizeof(card), "0x%02X", n[6]);
        fks_buf_printf(&b, ".node %d owner=%s attitude=%d kind=%d facility_a=%s facility_b=%s value=%d card=%s chance=%d shop=", i, own, n[1], n[2], fa, fb,
                       n[5] * 10, card, n[7]);
        for (int k = 0; k < 3; k++) {
            if (n[8 + k] == 0xFF) {
                fks_buf_printf(&b, k ? ",none" : "none");
            } else {
                fks_buf_printf(&b, k ? ",0x%02X" : "0x%02X", n[8 + k]);
            }
        }
        fks_buf_puts(&b, " pad=");
        csv8(&b, n + 11, 5, "%02x");
        if (i == 7) {
            fks_buf_printf(&b, " reward=%d", n[16] * 10);
        } else {
            fks_buf_printf(&b, " tag=%d", n[16]);
        }
        fks_buf_putc(&b, '\n');
        fks_buf_puts(out, b.p);
        fks_buf_free(&b);
    }
    /* rewards, messages */
    {
        FksBuf b = { 0 };

        if (names != NULL) {
            int q;

            for (q = 0; q < 3; q++) {
                int sk = lsc[FKS_OFF_REWARD_SKILLS + q];

                if (sk != 0xFF && fks_skill_name(names, sk) != NULL) {
                    fks_buf_printf(out, "%s %s", q == 0 ? "; reward skill cards:" : ",", fks_skill_name(names, sk));
                }
            }
            fks_buf_putc(out, '\n');
        }
        fks_buf_puts(&b, ".reward skills=");
        for (i = 0; i < 3; i++) {
            uint8_t s = lsc[FKS_OFF_REWARD_SKILLS + i];

            if (s == 0xFF) {
                fks_buf_printf(&b, i ? ",none" : "none");
            } else {
                fks_buf_printf(&b, i ? ",0x%02X" : "0x%02X", s);
            }
        }
        fks_buf_putc(&b, '\n');
        fks_buf_puts(out, b.p);
        b.n = 0;
        b.p[0] = '\0';
        if (names != NULL) {
            for (i = 0; i < 6; i++) {
                int m = be16(lsc + FKS_OFF_WIN_MSG + 2 * i);
                char t[300];

                if (m != 0xFFFF && fks_msg_text(names, m, t, sizeof(t))) {
                    clean_text(t, 90);
                    fks_buf_printf(out, "; %s condition %d: \"%s\"\n", i < 3 ? "win" : "lose", i % 3 + 1, t);
                }
            }
        }
        fks_buf_puts(&b, ".messages win=");
        put_msg_list(&b, lsc + FKS_OFF_WIN_MSG);
        fks_buf_puts(&b, " lose=");
        put_msg_list(&b, lsc + FKS_OFF_LOSE_MSG);
        fks_buf_putc(&b, '\n');
        fks_buf_puts(out, b.p);
        fks_buf_free(&b);
    }
    /* placements */
    for (i = 0; i < FKS_PLACE_COUNT; i++) {
        const uint8_t* p = lsc + FKS_OFF_PLACEMENTS + (unsigned)i * 8;
        FksBuf b = { 0 };

        fks_buf_printf(&b, ".place %d tag=%d,%d mode=", i, p[0], p[1]);
        if (p[2] == 0) {
            fks_buf_puts(&b, "base");
        } else if (p[2] == 1) {
            fks_buf_puts(&b, "map");
        } else {
            fks_buf_printf(&b, "%d", p[2]);
        }
        fks_buf_printf(&b, " base=%d x=%d z=%d\n", p[3], (int)(int16_t)be16(p + 4), (int)(int16_t)be16(p + 6));
        fks_buf_puts(out, b.p);
        fks_buf_free(&b);
    }
    /* entry points */
    {
        FksBuf b = { 0 };

        fks_buf_puts(&b, ".entry hub=");
        put_entry(&b, &d, be16(lsc + FKS_OFF_ENTRY_A));
        fks_buf_puts(&b, " map=");
        put_entry(&b, &d, be16(lsc + FKS_OFF_ENTRY_B));
        fks_buf_puts(&b, " tail=");
        csv8(&b, lsc + FKS_OFF_TAIL, 4, "%02x");
        fks_buf_putc(&b, '\n');
        fks_buf_puts(out, b.p);
        fks_buf_free(&b);
    }
    fks_buf_puts(out, "\n.code\n");

    /* commands */
    for (i = 0; i <= d.scan.last;) {
        const uint8_t* r = lsc + FKS_SLOT_OFF(i);
        int ty = d.scan.type[i];

        if (ty == REC_ZERO) {
            int j = i;

            while (j <= d.scan.last && d.scan.type[j] == REC_ZERO) {
                j++;
            }
            fks_buf_printf(out, "    .space %d\n", j - i);
            i = j;
            continue;
        }
        if (d.labelled[i]) {
            fks_buf_printf(out, "L%04d:\n", i);
        }
        if (ty == REC_CMD) {
            const FksOp* op = fks_op_by_code(r[1]);

            emit_cmd(out, &d, i, op);
            i += op->records;
            continue;
        }
        {
            FksBuf line = { 0 };
            uint8_t dflt[32];

            if (ty == REC_MARKER) {
                fks_buf_printf(&line, "    %-18s mode=%d", "marker", be16(r + 2));
                fks_default_marker(be16(r + 2), dflt);
            } else if (ty == REC_SKIP) {
                fks_buf_printf(&line, "    %-18s", "skip");
                fks_default_skip(dflt);
            } else {
                fks_buf_printf(&line, "    %-18s ", "raw");
                put_hex_words(&line, r, 16);
                memcpy(dflt, r, 16);
            }
            end_line(out, &d, &line, i, NULL, dflt, 16);
            fks_buf_free(&line);
        }
        i++;
    }
    return 1;
}
