/*
 * fk_script: the bytes of a script. What every byte of a file is (header field, record kind, opcode, argument, unread byte, empty
 * slot), its name and meaning for the Bytes view of the Scripts tab, the annotated hex listing (`fk_script hexdump`) and the byte
 * change listing (`fk_script bytediff`). The layout is the one fks_dis.c reads (SCRIPTS.md "The bytes").
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fks_int.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the header fields --------------------------------------------------------------------------------------------------- */

enum {
    HK_NUM,       /* plain number */
    HK_X10,       /* gold / 10 */
    HK_OWNER,     /* 0 player, 1 enemy, 2 other, FF none */
    HK_FAC,       /* facility kind, FF none */
    HK_SKILL,     /* skill card id, FF none */
    HK_MSG,       /* u16 message id, FFFF none */
    HK_ENTRY,     /* u16 file offset of a slot */
    HK_PLACEMODE, /* 0 base, 1 map */
    HK_S16,       /* signed big-endian halfword */
    HK_RAW,       /* bytes nothing reads */
    HK_BOOL       /* 0 / 1 */
};

typedef struct HField {
    uint16_t off;
    uint8_t len, kind, group;
    char label[40];
    const char* text; /* the text form: where the value appears in the disassembly */
    const char* doc;
} HField;

static HField hf[240]; /* 229 fields: 17 settings, 8 x 13 base, 3 reward cards, 6 messages, 16 x 6 placement, 3 entry */
static int n_hf;

static void hadd(unsigned off, unsigned len, int kind, int group, const char* text, const char* doc, const char* fmt, ...)
{
    HField* f;

    if (n_hf >= (int)(sizeof(hf) / sizeof(hf[0]))) {
        return;
    }
    f = &hf[n_hf++];
    va_list ap;

    f->off = (uint16_t)off;
    f->len = (uint8_t)len;
    f->kind = (uint8_t)kind;
    f->group = (uint8_t)group;
    f->text = text;
    f->doc = doc;
    va_start(ap, fmt);
    vsnprintf(f->label, sizeof(f->label), fmt, ap);
    va_end(ap);
}

static void header_table(void)
{
    int i, k;

    if (n_hf > 0) {
        return;
    }
    hadd(0x00, 1, HK_BOOL, 0, ".header day_sounds=", "nonzero = play the dawn and dusk cues at 06:15 and 18:45 (the originals have 1 or 12)", "day sounds");
    hadd(0x01, 1, HK_NUM, 0, ".header mission=", "not read by the game (the mission's number in its story in y01-Y17 only; other scripts hold 17, 1 or 0)", "mission number");
    hadd(0x02, 1, HK_NUM, 0, ".header start=day,hour,minute", "the clock at the start of the mission (day)", "start day");
    hadd(0x03, 1, HK_NUM, 0, ".header start=day,hour,minute", "the clock at the start of the mission (hour)", "start hour");
    hadd(0x04, 1, HK_NUM, 0, ".header start=day,hour,minute", "the clock at the start of the mission (minute)", "start minute");
    hadd(0x05, 1, HK_NUM, 0, ".header end=day,hour,minute", "the time limit: the clock runs from the start to here (day)", "end day");
    hadd(0x06, 1, HK_NUM, 0, ".header end=day,hour,minute", "the time limit (hour)", "end hour");
    hadd(0x07, 1, HK_NUM, 0, ".header end=day,hour,minute", "the time limit (minute)", "end minute");
    hadd(0x08, 1, HK_NUM, 0, ".header h08=", "not understood", "h08");
    for (i = 0; i < 7; i++) {
        hadd(0x09 + (unsigned)i, 1, HK_X10, 0, ".header prices=", "a facility price in gold / 10 (the text shows it x10)", "price %d", i + 1);
    }
    hadd(0x10, 1, HK_NUM, 0, ".header h10=", "not understood", "h10");
    for (i = 0; i < FKS_NODE_COUNT; i++) {
        unsigned b = FKS_OFF_NODES + (unsigned)i * 0x11;

        hadd(b + 0, 1, HK_OWNER, 1 + i, ".node N owner=", "who holds the base at the start: 0 player, 1 enemy, 2 the third party, FF none", "base %d owner", i);
        hadd(b + 1, 1, HK_NUM, 1 + i, ".node N attitude=",
             "the base's attitude 0..5 (SUBJUGATED .. REBELLIOUS in the base window); a player garrison heals twice a minute at attitude 0 and every "
             "second minute at 5, an enemy garrison the other way round",
             "base %d attitude", i);
        hadd(b + 2, 1, HK_NUM, 1 + i, ".node N kind=", "1 = headquarters", "base %d kind", i);
        hadd(b + 3, 1, HK_FAC, 1 + i, ".node N facility_a=", "first facility (kinds 1..7, FF none)", "base %d facility a", i);
        hadd(b + 4, 1, HK_FAC, 1 + i, ".node N facility_b=", "second facility (kinds 1..7, FF none)", "base %d facility b", i);
        hadd(b + 5, 1, HK_X10, 1 + i, ".node N value=", "gold / 10 the player gets the first time a player unit takes the base", "base %d value", i);
        hadd(b + 6, 1, HK_SKILL, 1 + i, ".node N card=", "a skill card the player gets, with the value in gold, the first time a player unit takes the base (FF none)",
             "base %d card", i);
        hadd(b + 7, 1, HK_NUM, 1 + i, ".node N chance=", "percent chance of the base's random event", "base %d chance", i);
        for (k = 0; k < 3; k++) {
            hadd(b + 8 + (unsigned)k, 1, HK_SKILL, 1 + i, ".node N shop=a,b,c", "a skill card on sale in the base's shop (FF none)", "base %d shop card %d", i, k + 1);
        }
        hadd(b + 11, 5, HK_RAW, 1 + i, ".node N pad=", "bytes nothing reads (zero in every original)", "base %d pad", i);
        if (i == 7) {
            hadd(b + 16, 1, HK_X10, 1 + i, ".node 7 reward=",
                 "the gold the mission pays on a win, / 10 (end_mission takes a tenth of the army's summed rating off it)", "win gold (base 7 reward)");
        } else {
            hadd(b + 16, 1, HK_NUM, 1 + i, ".node N tag=", "a byte nothing reads (the base number + 1 in the originals)", "base %d tag", i);
        }
    }
    for (k = 0; k < 3; k++) {
        hadd(FKS_OFF_REWARD_SKILLS + (unsigned)k, 1, HK_SKILL, 9, ".reward skills=a,b,c",
             k == 0 ? "the 1st of the three skill cards a win gives (FF none)" : k == 1 ? "the 2nd of the three skill cards a win gives (FF none)"
                                                                               : "the 3rd of the three skill cards a win gives (FF none)",
             "reward card %d", k + 1);
    }
    for (k = 0; k < 6; k++) {
        hadd(FKS_OFF_WIN_MSG + 2u * (unsigned)k, 2, HK_MSG, 10, k < 3 ? ".messages win=a,b,c" : ".messages lose=a,b,c",
             "a message of the briefing (16-bit message id, FFFF none)", "%s condition %d message", k < 3 ? "win" : "lose", k % 3 + 1);
    }
    for (i = 0; i < FKS_PLACE_COUNT; i++) {
        unsigned b = FKS_OFF_PLACEMENTS + (unsigned)i * 8;

        hadd(b + 0, 1, HK_NUM, 11 + i, ".place N tag=a,b", "a byte nothing reads", "unit %d placement tag a", i);
        hadd(b + 1, 1, HK_NUM, 11 + i, ".place N tag=a,b", "a byte nothing reads", "unit %d placement tag b", i);
        hadd(b + 2, 1, HK_PLACEMODE, 11 + i, ".place N mode=", "0 = starts inside a base, 1 = on the map at x,z", "unit %d placement mode", i);
        hadd(b + 3, 1, HK_NUM, 11 + i, ".place N base=", "the base it starts in (mode 0)", "unit %d placement base", i);
        hadd(b + 4, 2, HK_S16, 11 + i, ".place N x=", "map x (mode 1; signed 16-bit)", "unit %d placement x", i);
        hadd(b + 6, 2, HK_S16, 11 + i, ".place N z=", "map z (mode 1; signed 16-bit)", "unit %d placement z", i);
    }
    hadd(FKS_OFF_ENTRY_A, 2, HK_ENTRY, 27, ".entry hub=", "where the story hub resumes the script: the skip that ends the intro (file offset of a slot; FFF0 or 0 = none)", "hub entry point");
    hadd(FKS_OFF_ENTRY_B, 2, HK_ENTRY, 27, ".entry map=", "where the map part loops back to: the main loop's marker (file offset of a slot; the debug and challenge start begins three slots earlier)",
         "map entry point");
    hadd(FKS_OFF_TAIL, 4, HK_RAW, 27, ".entry tail=", "bytes nothing reads (00 00 00 5A in every original)", "tail");
}

/* ---- small helpers ------------------------------------------------------------------------------------------------------- */

static int be16(const uint8_t* p)
{
    return p[0] << 8 | p[1];
}

static int field_index(const FksOp* op, const char* name)
{
    int k;

    for (k = 0; k < op->nf; k++) {
        if (strcmp(op->f[k].name, name) == 0) {
            return k;
        }
    }
    return -1;
}

static void put_name(FksBuf* b, int v, const char* name)
{
    if (name != NULL && name[0] != '\0') {
        fks_buf_printf(b, "0x%02X (%s)", v, name);
    } else {
        fks_buf_printf(b, "0x%02X", v);
    }
}

static void put_msg(FksBuf* b, const FksNames* n, int id)
{
    char t[300];

    fks_buf_printf(b, "0x%04X", id);
    if (n != NULL && fks_msg_text(n, id, t, sizeof(t))) {
        size_t i, l = strlen(t);

        for (i = 0; i < l; i++) {
            if ((unsigned char)t[i] < 0x20 || t[i] == '"') {
                t[i] = t[i] == '"' ? '\'' : ' ';
            }
        }
        if (l > 60) {
            strcpy(t + 57, "...");
        }
        fks_buf_printf(b, " \"%s\"", t);
    } else if (n != NULL) {
        fks_buf_puts(b, " (past the text bank)");
    }
}

static void put_number(FksBuf* b, int v)
{
    if (v > 9 || v < -9) {
        fks_buf_printf(b, "%d (0x%X)", v, v < 0 ? v & 0xFFFF : v);
    } else {
        fks_buf_printf(b, "%d", v);
    }
}

static void put_target(FksBuf* b, int v, int jump)
{
    int s = fks_off_to_slot((unsigned)v);

    if (!jump && v == (int)TARGET_NEXT) {
        fks_buf_puts(b, "0x0000 = next (carry on)");
    } else if (!jump && v == (int)TARGET_RETURN) {
        fks_buf_puts(b, "0xFFFF = return");
    } else if (s >= 0) {
        fks_buf_printf(b, "0x%04X = slot %d", v, s);
    } else {
        fks_buf_printf(b, "0x%04X (not the start of a slot)", v);
    }
}

/* The value of argument k of a command record (`rec` = first record), with the names the other arguments select. */
static void cmd_value(const uint8_t* rec, const FksOp* op, int k, const FksNames* n, FksBuf* b)
{
    const FksField* f = &op->f[k];
    int v = fks_field_get(f, rec);
    const char* sym = fks_sym_name(f->syms, v);
    int sel;

    if (f->sem == SEM_TARGET) {
        put_target(b, v, f->role == ROLE_JUMP);
        return;
    }
    /* arguments whose kind another argument chooses (as the disassembler's comments) */
    if (op->op == 35 && strcmp(f->name, "id") == 0 && (sel = field_index(op, "mode")) >= 0) {
        int m = fks_field_get(&op->f[sel], rec);

        if (m == 0) {
            put_name(b, v, fks_monster_name(n, v));
        } else if (m == 1) {
            put_name(b, v, fks_skill_name(n, v));
        } else {
            fks_buf_printf(b, "%d (start unit)", v);
        }
        return;
    }
    if (op->op == 36 && strcmp(f->name, "id") == 0 && (sel = field_index(op, "kind")) >= 0 && fks_field_get(&op->f[sel], rec) == 0) {
        fks_buf_printf(b, "%d (marshal slot)", v);
        return;
    }
    if ((op->op == 36 || op->op == 43) && strcmp(f->name, "id") == 0 && (sel = field_index(op, "kind")) >= 0) {
        put_name(b, v, fks_field_get(&op->f[sel], rec) == 0 ? fks_marshal_name(n, v) : fks_monster_name(n, v));
        return;
    }
    if ((op->op == 58 || op->op == 42) && f->off == (op->op == 58 ? 2 : 4)) {
        fks_buf_printf(b, "%d (marshal slot)", v);
        return;
    }
    if (op->op == 22 && strcmp(f->name, "face") == 0 && (sel = field_index(op, "kind")) >= 0) {
        int kd = fks_field_get(&op->f[sel], rec);

        if (v >= 0xFF) {
            fks_buf_printf(b, "0x%02X (no portrait)", v);
        } else {
            put_name(b, v, kd == 0 ? fks_marshal_name(n, v) : kd == 1 ? fks_monster_name(n, v) : NULL);
        }
        return;
    }
    if (op->op == 60 && strcmp(f->name, "unit") == 0 && (sel = field_index(op, "side")) >= 0 && fks_field_get(&op->f[sel], rec) == 0) {
        put_name(b, v, fks_marshal_name(n, v));
        fks_buf_puts(b, " (marshal id: side is player)");
        return;
    }
    if (sym != NULL) {
        if (f->width == 2) {
            fks_buf_printf(b, "0x%04X (%s)", v & 0xFFFF, sym);
        } else {
            fks_buf_printf(b, "%d (%s)", v, sym);
        }
        return;
    }
    switch (f->sem) {
    case SEM_MSG:
        put_msg(b, n, v);
        break;
    case SEM_MONSTER:
        put_name(b, v, fks_monster_name(n, v));
        break;
    case SEM_MARSHAL:
        put_name(b, v, fks_marshal_name(n, v));
        break;
    case SEM_SKILL:
        put_name(b, v, fks_skill_name(n, v));
        break;
    case SEM_HEX:
        fks_buf_printf(b, "0x%X", v);
        break;
    case SEM_FRAMES:
        put_number(b, v);
        fks_buf_puts(b, " frames");
        break;
    default:
        put_number(b, v);
        break;
    }
}

static void header_value(const uint8_t* lsc, const HField* f, const FksNames* n, FksBuf* b)
{
    const uint8_t* p = lsc + f->off;
    int v = p[0];
    unsigned i;

    switch (f->kind) {
    case HK_X10:
        fks_buf_printf(b, "%d = %d gold", v, v * 10);
        break;
    case HK_OWNER:
        fks_buf_printf(b, "%d (%s)", v, v == 0 ? "player" : v == 1 ? "enemy" : v == 2 ? "third party" : v == 0xFF ? "none" : "?");
        break;
    case HK_FAC:
        if (v == 0xFF) {
            fks_buf_puts(b, "0xFF (none)");
        } else {
            fks_buf_printf(b, "%d", v);
        }
        break;
    case HK_SKILL:
        if (v == 0xFF) {
            fks_buf_puts(b, "0xFF (none)");
        } else {
            put_name(b, v, fks_skill_name(n, v));
        }
        break;
    case HK_MSG:
        if (be16(p) == 0xFFFF) {
            fks_buf_puts(b, "0xFFFF (none)");
        } else {
            put_msg(b, n, be16(p));
        }
        break;
    case HK_ENTRY:
        put_target(b, be16(p), 1);
        break;
    case HK_PLACEMODE:
        fks_buf_printf(b, "%d (%s)", v, v == 0 ? "in a base" : v == 1 ? "on the map" : "unused");
        break;
    case HK_S16:
        fks_buf_printf(b, "%d", (int)(int16_t)be16(p));
        break;
    case HK_RAW:
        for (i = 0; i < f->len; i++) {
            fks_buf_printf(b, i ? " %02X" : "%02X", p[i]);
        }
        fks_buf_puts(b, " (not read)");
        break;
    case HK_BOOL:
        fks_buf_printf(b, "%d (%s)", v, v ? "on" : "off");
        break;
    default:
        put_number(b, v);
        break;
    }
}

/* ---- the map -------------------------------------------------------------------------------------------------------------- */

static int add_unit(FksByteMap* m, unsigned start, unsigned len, int role, int slot, int field, int part, int group)
{
    FksUnit* u;
    unsigned i;

    if (len == 0) {
        return -1;
    }
    u = &m->unit[m->n_units];
    u->start = (uint16_t)start;
    u->len = (uint8_t)len;
    u->role = (uint8_t)role;
    u->slot = (int16_t)slot;
    u->field = (int16_t)field;
    u->part = (uint8_t)part;
    u->group = (uint8_t)group;
    for (i = 0; i < len; i++) {
        m->of[start + i] = (uint16_t)m->n_units;
    }
    return m->n_units++;
}

void fks_bytemap_free(FksByteMap* m)
{
    free(m->unit);
    m->unit = NULL;
    m->n_units = 0;
}

/* Units of one record of `nrec` slots: one per field, kind and opcode byte, and one per run of unread bytes (split at slot ends). */
static void add_record(FksByteMap* m, int slot, int nrec, const signed char* field_at, const int* role_at)
{
    unsigned base = FKS_SLOT_OFF(slot);
    int i = 0, end = nrec * 16, part = 0;

    while (i < end) {
        int j = i + 1;

        if (role_at[i] == FKS_BYTE_ARG) {
            while (j < end && j % 16 != 0 && role_at[j] == FKS_BYTE_ARG && field_at[j] == field_at[i]) {
                j++;
            }
        } else if (role_at[i] == FKS_BYTE_UNUSED) {
            while (j < end && j % 16 != 0 && role_at[j] == FKS_BYTE_UNUSED) {
                j++;
            }
        }
        add_unit(m, base + (unsigned)i, (unsigned)(j - i), role_at[i], slot, role_at[i] == FKS_BYTE_ARG ? field_at[i] : -1, part++, 0);
        i = j;
    }
}

void fks_bytemap_build(const uint8_t* lsc, FksByteMap* m)
{
    FksScan scan;
    int i, s;

    header_table();
    fks_bytemap_free(m);
    m->unit = (FksUnit*)calloc(FKS_LSC_SIZE, sizeof(FksUnit));
    memset(m->of, 0, sizeof(m->of));
    for (i = 0; i < n_hf; i++) {
        add_unit(m, hf[i].off, hf[i].len, FKS_BYTE_HEADER, -1, i, i, hf[i].group);
    }
    fks_scan(lsc, &scan);
    for (s = 0; s < (int)FKS_CMD_COUNT;) {
        const uint8_t* r = lsc + FKS_SLOT_OFF(s);
        signed char field_at[32];
        int role_at[32];
        int nrec = 1, k;

        memset(field_at, -1, sizeof(field_at));
        for (k = 0; k < 32; k++) {
            role_at[k] = FKS_BYTE_UNUSED;
        }
        switch (scan.type[s]) {
        case REC_ZERO:
            add_unit(m, FKS_SLOT_OFF(s), 16, FKS_BYTE_EMPTY, s, -1, 0, 0);
            s++;
            continue;
        case REC_RAW:
        case REC_DATA: /* a lone second record (cannot happen after a command, kept for safety) */
            add_unit(m, FKS_SLOT_OFF(s), 16, FKS_BYTE_UNKNOWN, s, -1, 0, 0);
            s++;
            continue;
        case REC_MARKER:
            role_at[0] = FKS_BYTE_KIND;
            role_at[1] = FKS_BYTE_OPCODE;
            role_at[2] = role_at[3] = FKS_BYTE_ARG;
            field_at[2] = field_at[3] = 0;
            break;
        case REC_SKIP:
            role_at[0] = FKS_BYTE_KIND;
            role_at[1] = FKS_BYTE_OPCODE;
            break;
        default: {
            const FksOp* op = fks_op_by_code(r[1]);

            nrec = op->records;
            if (s + nrec > (int)FKS_CMD_COUNT) {
                nrec = 1;
            }
            role_at[0] = FKS_BYTE_KIND;
            role_at[1] = FKS_BYTE_OPCODE;
            for (k = 0; k < op->nf; k++) {
                const FksField* f = &op->f[k];
                int b;

                for (b = 0; b < f->width; b++) {
                    if (f->off + b < nrec * 16) {
                        role_at[f->off + b] = FKS_BYTE_ARG;
                        field_at[f->off + b] = (signed char)k;
                    }
                }
                /* a monster operand in the extended form: its halfword is read too */
                if (f->ext != 0 && r[f->off] == FKS_MON_EXT && f->ext + 1 < nrec * 16) {
                    role_at[f->ext] = role_at[f->ext + 1] = FKS_BYTE_ARG;
                    field_at[f->ext] = field_at[f->ext + 1] = (signed char)k;
                }
            }
            break;
        }
        }
        add_record(m, s, nrec, field_at, role_at);
        s += nrec;
    }
}

/* ---- names and values ----------------------------------------------------------------------------------------------------- */

static const char* const role_names[FKS_BYTE_ROLES] = { "header field", "record kind", "opcode", "argument", "not read by the game", "empty slot",
                                                        "unknown record" };

static const FksOp* unit_op(const uint8_t* lsc, const FksUnit* u)
{
    const uint8_t* r;

    if (u->slot < 0) {
        return NULL;
    }
    r = lsc + FKS_SLOT_OFF(u->slot);
    return r[0] == 0 ? fks_op_by_code(r[1]) : NULL;
}

static const char* record_name(const uint8_t* lsc, int slot)
{
    const uint8_t* r = lsc + FKS_SLOT_OFF(slot);
    const FksOp* op;

    if (r[0] == MARKER_KIND) {
        return "marker";
    }
    if (r[0] == SKIP_KIND) {
        return "skip";
    }
    if (r[0] == 0 && (op = fks_op_by_code(r[1])) != NULL) {
        return op->name;
    }
    return NULL;
}

void fks_unit_label(const uint8_t* lsc, const FksByteMap* m, int ui, FksBuf* out)
{
    const FksUnit* u = &m->unit[ui];
    const FksOp* op = unit_op(lsc, u);
    const char* rn;

    if (u->role == FKS_BYTE_HEADER) {
        fks_buf_puts(out, hf[u->field].label);
        return;
    }
    rn = record_name(lsc, u->slot);
    switch (u->role) {
    case FKS_BYTE_EMPTY:
        fks_buf_printf(out, "slot %d", u->slot);
        return;
    case FKS_BYTE_UNKNOWN:
        fks_buf_printf(out, "slot %d (unknown record)", u->slot);
        return;
    case FKS_BYTE_KIND:
        fks_buf_printf(out, "slot %d %s: record kind", u->slot, rn != NULL ? rn : "?");
        return;
    case FKS_BYTE_OPCODE:
        fks_buf_printf(out, "slot %d %s: %s", u->slot, rn != NULL ? rn : "?", op != NULL ? "opcode" : "second byte");
        return;
    case FKS_BYTE_ARG:
        if (op != NULL) {
            fks_buf_printf(out, "slot %d %s: argument '%s'", u->slot, op->name, op->f[u->field].name);
        } else {
            fks_buf_printf(out, "slot %d %s: argument 'mode'", u->slot, rn != NULL ? rn : "?");
        }
        return;
    default:
        fks_buf_printf(out, "slot %d %s: bytes +%02X..+%02X", u->slot, rn != NULL ? rn : "?", u->start - FKS_SLOT_OFF(u->slot),
                       u->start + u->len - 1 - FKS_SLOT_OFF(u->slot));
        return;
    }
}

void fks_unit_value(const uint8_t* lsc, const FksByteMap* m, int ui, const FksNames* n, FksBuf* out)
{
    const FksUnit* u = &m->unit[ui];
    const FksOp* op = unit_op(lsc, u);
    const uint8_t* p = lsc + u->start;

    switch (u->role) {
    case FKS_BYTE_HEADER:
        header_value(lsc, &hf[u->field], n, out);
        return;
    case FKS_BYTE_KIND:
        fks_buf_printf(out, "0x%02X (%s)", p[0], p[0] == 0 ? "command" : p[0] == MARKER_KIND ? "marker" : p[0] == SKIP_KIND ? "section end, skip" : "?");
        return;
    case FKS_BYTE_OPCODE:
        if (op != NULL) {
            fks_buf_printf(out, "%d = 0x%02X (%s)", p[0], p[0], op->name);
        } else {
            fks_buf_printf(out, "0x%02X (fixed byte of a %s; not read)", p[0], p[-1] == MARKER_KIND ? "marker" : "section end");
        }
        return;
    case FKS_BYTE_ARG:
        if (op != NULL) {
            cmd_value(lsc + FKS_SLOT_OFF(u->slot), op, u->field, n, out);
        } else {
            int v = be16(p);

            fks_buf_printf(out, "%d", v);
            fks_buf_puts(out, v < 4 ? " (sets the script mode)" : " (a block header)");
        }
        return;
    case FKS_BYTE_EMPTY:
        fks_buf_puts(out, "empty (all 00)");
        return;
    case FKS_BYTE_UNKNOWN:
        fks_buf_puts(out, "a record the game does not know (it would hang on it)");
        return;
    default: {
        int k;

        for (k = 0; k < u->len; k++) {
            fks_buf_printf(out, k ? " %02X" : "%02X", p[k]);
        }
        fks_buf_puts(out, " (not read by the game)");
        return;
    }
    }
}

void fks_unit_doc(const uint8_t* lsc, const FksByteMap* m, int ui, FksBuf* out)
{
    const FksUnit* u = &m->unit[ui];
    const FksOp* op = unit_op(lsc, u);

    switch (u->role) {
    case FKS_BYTE_HEADER:
        fks_buf_printf(out, "%s (text: %s)", hf[u->field].doc, hf[u->field].text);
        return;
    case FKS_BYTE_KIND:
        fks_buf_puts(out, "byte +0 of a record: 00 command, 4C marker, FF section end (all 16 bytes 00 = empty)");
        return;
    case FKS_BYTE_OPCODE:
        if (op != NULL) {
            fks_buf_printf(out, "%s: %s", op->name, op->doc);
        } else {
            fks_buf_puts(out, "the original files always have this byte; the game only looks at byte +0");
        }
        return;
    case FKS_BYTE_ARG:
        if (op != NULL) {
            const FksField* f = &op->f[u->field];

            fks_buf_printf(out, "byte +%02X%s: %s", f->off, f->width == 2 ? (f->sgn ? " (signed 16-bit, high byte first)" : " (16-bit, high byte first)") : "",
                           f->doc[0] ? f->doc : op->doc);
            if (f->sem == SEM_TARGET) {
                fks_buf_puts(out, ". A target is the file offset of a slot: 0x130 + slot * 0x10");
            }
        } else {
            fks_buf_puts(out, "marker mode (16-bit, high byte first): below 4 it sets the script mode, 4 and up only head a block");
        }
        return;
    case FKS_BYTE_EMPTY:
        fks_buf_puts(out, "an empty slot does nothing; the game waits on it forever if the script reaches it");
        return;
    case FKS_BYTE_UNKNOWN:
        fks_buf_puts(out, "a record that is no known command");
        return;
    default:
        fks_buf_puts(out, "the game ignores these bytes; the original files carry leftovers of the authoring tool here, any value works");
        return;
    }
}

void fks_byte_tooltip(const uint8_t* lsc, const FksByteMap* m, unsigned off, const FksNames* n, const char* file, long long iso_base, FksBuf* out)
{
    int ui;
    const FksUnit* u;
    const FksOp* op;

    if (off >= FKS_LSC_SIZE) {
        return;
    }
    ui = m->of[off];
    u = &m->unit[ui];
    op = unit_op(lsc, u);
    fks_buf_printf(out, "%s +0x%04X", file != NULL ? file : "script", off);
    if (iso_base >= 0) {
        fks_buf_printf(out, " (ISO 0x%08llX)", (unsigned long long)(iso_base + off));
    }
    fks_buf_puts(out, ": ");
    if (u->role == FKS_BYTE_HEADER) {
        fks_buf_printf(out, "header, %s", hf[u->field].label);
        if (u->len > 1) {
            fks_buf_printf(out, " (0x%04X-0x%04X)", u->start, u->start + u->len - 1);
        }
        fks_buf_puts(out, " = ");
        header_value(lsc, &hf[u->field], n, out);
    } else {
        const char* rn = record_name(lsc, u->slot);

        fks_buf_printf(out, "slot %d", u->slot);
        if ((int)((off - FKS_CMD_BASE) / FKS_REC) != u->slot) {
            fks_buf_printf(out, " (second slot %d)", (int)((off - FKS_CMD_BASE) / FKS_REC));
        }
        if (op != NULL) {
            fks_buf_printf(out, ", opcode %d (%s)", op->op, op->name);
        } else if (rn != NULL) {
            fks_buf_printf(out, ", %s", rn);
        }
        switch (u->role) {
        case FKS_BYTE_KIND:
            fks_buf_puts(out, ", record kind = ");
            fks_unit_value(lsc, m, ui, n, out);
            break;
        case FKS_BYTE_OPCODE:
            fks_buf_puts(out, op != NULL ? ", opcode byte" : ", second byte = ");
            if (op == NULL) {
                fks_buf_printf(out, "0x%02X (not read)", lsc[off]);
            }
            break;
        case FKS_BYTE_ARG:
            fks_buf_printf(out, ", argument '%s' = ", op != NULL ? op->f[u->field].name : "mode");
            fks_unit_value(lsc, m, ui, n, out);
            break;
        case FKS_BYTE_EMPTY:
            fks_buf_puts(out, ", empty");
            break;
        case FKS_BYTE_UNKNOWN:
            fks_buf_puts(out, ", unknown record");
            break;
        default:
            fks_buf_printf(out, ", byte +%02X not read by the game", (unsigned)((off - FKS_CMD_BASE) % FKS_REC));
            break;
        }
    }
    fks_buf_puts(out, "\n");
    fks_unit_doc(lsc, m, ui, out);
}

void fks_slot_text(const uint8_t* lsc, const FksByteMap* m, int slot, FksBuf* out)
{
    const uint8_t* r = lsc + FKS_SLOT_OFF(slot);
    const FksOp* op;
    int k;
    const FksUnit* u = &m->unit[m->of[FKS_SLOT_OFF(slot)]];

    if (u->slot >= 0 && u->slot != slot) {
        const uint8_t* q = lsc + FKS_SLOT_OFF(u->slot);

        op = fks_op_by_code(q[1]);
        fks_buf_printf(out, "(second slot of %s at slot %d)", op != NULL ? op->name : "?", u->slot);
        return;
    }
    for (k = 0; k < 16 && r[k] == 0; k++) {
    }
    if (k == 16) {
        fks_buf_puts(out, "empty");
        return;
    }
    if (r[0] == MARKER_KIND) {
        fks_buf_printf(out, "marker mode=%d", be16(r + 2));
        return;
    }
    if (r[0] == SKIP_KIND) {
        fks_buf_puts(out, "skip (section end)");
        return;
    }
    if (r[0] != 0 || (op = fks_op_by_code(r[1])) == NULL) {
        fks_buf_puts(out, "unknown record");
        return;
    }
    fks_buf_puts(out, op->name);
    for (k = 0; k < op->nf; k++) {
        const FksField* f = &op->f[k];
        int v;
        const char* sym;

        if (slot == (int)FKS_CMD_COUNT - 1 && f->off >= 16) {
            break;
        }
        v = fks_field_get(f, r);
        sym = fks_sym_name(f->syms, v);
        fks_buf_printf(out, " %s=", f->name);
        if (f->sem == SEM_TARGET) {
            int s = fks_off_to_slot((unsigned)v);

            if (f->role != ROLE_JUMP && v == (int)TARGET_NEXT) {
                fks_buf_puts(out, "next");
            } else if (f->role != ROLE_JUMP && v == (int)TARGET_RETURN) {
                fks_buf_puts(out, "return");
            } else if (s >= 0) {
                fks_buf_printf(out, "@%d", s);
            } else {
                fks_buf_printf(out, "0x%04X", v);
            }
        } else if (sym != NULL) {
            fks_buf_puts(out, sym);
        } else if (f->sem == SEM_MSG) {
            fks_buf_printf(out, "0x%04X", v);
        } else if (f->sem == SEM_MONSTER || f->sem == SEM_MARSHAL || f->sem == SEM_SKILL || f->sem == SEM_HEX) {
            fks_buf_printf(out, "0x%02X", v);
        } else {
            fks_buf_printf(out, "%d", v);
        }
    }
}

/* ---- hexdump -------------------------------------------------------------------------------------------------------------- */

static void put_row(FksBuf* out, const uint8_t* lsc, unsigned row, unsigned long long shown)
{
    int k;

    fks_buf_printf(out, "%08llX  ", shown);
    for (k = 0; k < 16; k++) {
        fks_buf_printf(out, "%02X ", lsc[row + (unsigned)k]);
    }
    fks_buf_putc(out, ' ');
    for (k = 0; k < 16; k++) {
        uint8_t c = lsc[row + (unsigned)k];

        fks_buf_putc(out, c >= 0x20 && c < 0x7F ? (char)c : '.');
    }
}

static int row_zero(const uint8_t* p)
{
    int k;

    for (k = 0; k < 16; k++) {
        if (p[k]) {
            return 0;
        }
    }
    return 1;
}

static void put_unit_line(FksBuf* out, const uint8_t* lsc, const FksByteMap* m, int ui, unsigned row, const FksNames* n)
{
    const FksUnit* u = &m->unit[ui];
    FksBuf t = { 0 };
    /* the part of the unit on this row */
    unsigned a = u->start > row ? u->start : row;
    unsigned e = u->start + u->len < row + 16 ? u->start + u->len : row + 16;
    unsigned k;
    int pos;

    if (e - a == 1) {
        fks_buf_printf(out, "          +%02X      ", a - row);
    } else {
        fks_buf_printf(out, "          +%02X..+%02X  ", a - row, e - 1 - row);
    }
    pos = 0;
    for (k = a; k < e && (e - a <= 5 || k < a + 4); k++) {
        fks_buf_printf(out, "%02X ", lsc[k]);
        pos += 3;
    }
    if (k < e) {
        fks_buf_puts(out, "... ");
        pos += 4;
    }
    while (pos++ < 16) {
        fks_buf_putc(out, ' ');
    }
    if (u->role == FKS_BYTE_UNUSED) {
        fks_buf_puts(out, "not read by the game");
    } else if (u->start < row) {
        fks_unit_label(lsc, m, ui, &t);
        fks_buf_printf(out, "%s (continued from the row above)", t.p);
    } else {
        fks_unit_label(lsc, m, ui, &t);
        if (u->role != FKS_BYTE_HEADER) {
            /* the slot is on the row already: keep the part after "slot N name: " */
            const char* c = strstr(t.p, ": ");

            fks_buf_puts(out, c != NULL ? c + 2 : t.p);
        } else {
            fks_buf_puts(out, t.p);
        }
        fks_buf_puts(out, " = ");
        t.n = 0;
        t.p[0] = '\0';
        fks_unit_value(lsc, m, ui, n, &t);
        fks_buf_puts(out, t.p);
        if (u->start + u->len > row + 16) {
            fks_buf_puts(out, " (continues on the next row)");
        }
    }
    fks_buf_putc(out, '\n');
    fks_buf_free(&t);
}

int fks_hexdump(const uint8_t* lsc, size_t size, const char* file, const FksNames* n, long long iso_base, unsigned flags, FksBuf* out)
{
    FksByteMap* m;
    unsigned row;
    int annotate = (flags & FKS_HEX_ANNOTATE) != 0;
    long long shift = (flags & FKS_HEX_ISO) && iso_base >= 0 ? iso_base : 0;
    FksScan scan;

    if (size != FKS_LSC_SIZE) {
        return 0;
    }
    if ((flags & FKS_HEX_ISO) && iso_base < 0) {
        return 0;
    }
    m = (FksByteMap*)calloc(1, sizeof(*m));
    fks_bytemap_build(lsc, m);
    fks_scan(lsc, &scan);
    if (annotate) {
        fks_buf_printf(out, "; %s: mission script of Yu-Gi-Oh! The Falsebound Kingdom (USA), %u bytes (0x%X).\n", file, FKS_LSC_SIZE, FKS_LSC_SIZE);
        fks_buf_puts(out, "; Offsets and bytes are hexadecimal, 0-based, 16 bytes per row, as a hex editor such as HxD shows them.\n");
        if (iso_base >= 0) {
            fks_buf_printf(out, "; %s starts at 0x%08llX in the disc image: disc offset = file offset + 0x%llX.\n", file, (unsigned long long)iso_base,
                           (unsigned long long)iso_base);
        }
        fks_buf_printf(out, "; The offset column shows offsets %s.\n", shift ? "in the disc image" : "in the file");
        fks_buf_puts(out, ";\n; Layout of the file:\n");
        fks_buf_puts(out, ";   0x0000-0x0010  mission settings: day sounds, mission number, start and end clock (day, hour, minute), facility prices / 10\n");
        fks_buf_puts(out, ";   0x0011-0x0098  8 bases of 17 bytes (base N at 0x11 + N * 0x11): owner, kind, facilities, value / 10, shop cards...;\n");
        fks_buf_puts(out, ";                  the last byte of base 7 (0x98) is the gold a win pays, / 10\n");
        fks_buf_puts(out, ";   0x0099-0x009B  the three skill cards a win gives (FF = none)\n");
        fks_buf_puts(out, ";   0x009C-0x00A7  six 16-bit message ids of the briefing: three win conditions, three lose conditions (FFFF = none)\n");
        fks_buf_puts(out, ";   0x00A8-0x0127  16 unit placements of 8 bytes (player units 0-7, then enemy units 0-7)\n");
        fks_buf_puts(out, ";   0x0128-0x012F  two 16-bit entry points (hub, map: file offsets of a slot) and 4 bytes nothing reads\n");
        fks_buf_puts(out, ";   0x0130-0x412F  1024 command slots of 16 bytes: slot N starts at 0x130 + N * 0x10, so every row below is one slot\n");
        fks_buf_puts(out, "; In a slot, byte +00 is the kind (00 command, 4C marker, FF section end; all 16 bytes 00 = empty slot), byte +01 the\n");
        fks_buf_puts(out, "; opcode of a command, bytes +02..+0F its arguments. 16-bit values are big-endian (high byte first). A branch target\n");
        fks_buf_puts(out, "; is the file offset of a slot (00 00 = carry on, FF FF = return; @N below = slot N). enemy_squad (opcode 41 = 0x29)\n");
        fks_buf_puts(out, "; takes two slots. Bytes \"not read by the game\" can hold anything (the original files carry leftovers there).\n");
        fks_buf_puts(out, "; The lines under a row explain its bytes: +NN is the position in the row.\n;\n");
    }
    fks_buf_puts(out, "Offset    00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F  ");
    fks_buf_puts(out, annotate ? "ASCII             Decoded\n" : "ASCII\n");
    for (row = 0; row < FKS_LSC_SIZE; row += 16) {
        if (annotate && row >= FKS_CMD_BASE && row_zero(lsc + row) && row + 16 < FKS_LSC_SIZE && row_zero(lsc + row + 16)) {
            unsigned end = row;
            int s0 = (int)((row - FKS_CMD_BASE) / 16);

            while (end < FKS_LSC_SIZE && row_zero(lsc + end)) {
                end += 16;
            }
            fks_buf_printf(out, "%08llX  ... 0x%X bytes of 00 up to %08llX: empty slots %d-%d\n", (unsigned long long)(row + shift), end - row,
                           (unsigned long long)(end - 1 + shift), s0, s0 + (int)((end - row) / 16) - 1);
            row = end - 16;
            continue;
        }
        put_row(out, lsc, row, (unsigned long long)(row + shift));
        if (!annotate) {
            fks_buf_putc(out, '\n');
            continue;
        }
        if (row < FKS_CMD_BASE) {
            int g, last_g = -1;

            fks_buf_puts(out, "  header:");
            for (g = (int)row; g < (int)row + 16; g++) {
                int gr = m->unit[m->of[g]].group;

                if (gr != last_g) {
                    fks_buf_puts(out, last_g >= 0 ? ", " : " ");
                    if (gr == 0) {
                        fks_buf_puts(out, "mission settings");
                    } else if (gr <= 8) {
                        fks_buf_printf(out, "base %d", gr - 1);
                    } else if (gr == 9) {
                        fks_buf_puts(out, "reward cards");
                    } else if (gr == 10) {
                        fks_buf_puts(out, "briefing messages");
                    } else if (gr <= 26) {
                        fks_buf_printf(out, "unit placement %d", gr - 11);
                    } else {
                        fks_buf_puts(out, "entry points");
                    }
                    last_g = gr;
                }
            }
            fks_buf_putc(out, '\n');
            {
                int last = -1;
                unsigned k;

                for (k = row; k < row + 16; k++) {
                    int ui = m->of[k];

                    if (ui != last) {
                        put_unit_line(out, lsc, m, ui, row, n);
                    }
                    last = ui;
                }
            }
            continue;
        }
        {
            int slot = (int)((row - FKS_CMD_BASE) / 16);
            FksBuf t = { 0 };
            int last = -1;
            unsigned k;

            fks_slot_text(lsc, m, slot, &t);
            fks_buf_printf(out, "  slot %d: %s\n", slot, t.p != NULL ? t.p : "");
            fks_buf_free(&t);
            if (scan.type[slot] == REC_ZERO) {
                continue;
            }
            for (k = row; k < row + 16; k++) {
                int ui = m->of[k];

                if (ui != last) {
                    put_unit_line(out, lsc, m, ui, row, n);
                }
                last = ui;
            }
        }
    }
    fks_bytemap_free(m);
    free(m);
    return 1;
}

/* ---- bytediff ------------------------------------------------------------------------------------------------------------- */

static FksByteChange* new_change(FksByteDiff* d)
{
    FksByteChange* c;

    if (d->n == d->cap) {
        d->cap = d->cap * 2 + 32;
        d->v = (FksByteChange*)realloc(d->v, (size_t)d->cap * sizeof(FksByteChange));
    }
    c = &d->v[d->n++];
    memset(c, 0, sizeof(*c));
    c->slot = -1;
    c->was_slot = -1;
    return c;
}

void fks_bytediff_free(FksByteDiff* d)
{
    free(d->v);
    memset(d, 0, sizeof(*d));
}

/* A record's bytes with its branch targets cleared: two records with the same key are the same command placed elsewhere. */
static void record_key(const uint8_t* lsc, int slot, const FksScan* sc, uint8_t key[16])
{
    const uint8_t* r = lsc + FKS_SLOT_OFF(slot);
    const FksOp* op;
    int k;

    memcpy(key, r, 16);
    if (sc->type[slot] == REC_CMD && (op = fks_op_by_code(r[1])) != NULL) {
        for (k = 0; k < op->nf; k++) {
            if (op->f[k].sem == SEM_TARGET && op->f[k].off + 1 < 16) {
                int v = fks_field_get(&op->f[k], r);

                if (v != (int)TARGET_NEXT && v != (int)TARGET_RETURN) {
                    key[op->f[k].off] = 0xEE;
                    key[op->f[k].off + 1] = 0xEE;
                }
            }
        }
    }
}

/* Old slot that each new slot's command came from (longest common subsequence of the used slots, targets ignored). */
static void match_slots(const uint8_t* a, const uint8_t* b, int* from)
{
    FksScan sa, sb;
    int na, nb, i, j;
    uint16_t* t;
    uint8_t(*ka)[16];
    uint8_t(*kb)[16];

    fks_scan(a, &sa);
    fks_scan(b, &sb);
    na = sa.last + 1;
    nb = sb.last + 1;
    for (i = 0; i < (int)FKS_CMD_COUNT; i++) {
        from[i] = -1;
    }
    if (na <= 0 || nb <= 0) {
        return;
    }
    ka = malloc((size_t)na * 16);
    kb = malloc((size_t)nb * 16);
    for (i = 0; i < na; i++) {
        record_key(a, i, &sa, ka[i]);
    }
    for (j = 0; j < nb; j++) {
        record_key(b, j, &sb, kb[j]);
    }
    t = (uint16_t*)calloc((size_t)(na + 1) * (size_t)(nb + 1), sizeof(uint16_t));
    for (i = na; i-- > 0;) {
        for (j = nb; j-- > 0;) {
            uint16_t* c = &t[(size_t)i * (size_t)(nb + 1) + (size_t)j];

            if (memcmp(ka[i], kb[j], 16) == 0) {
                *c = (uint16_t)(t[(size_t)(i + 1) * (size_t)(nb + 1) + (size_t)(j + 1)] + 1);
            } else {
                uint16_t x = t[(size_t)(i + 1) * (size_t)(nb + 1) + (size_t)j], y = t[(size_t)i * (size_t)(nb + 1) + (size_t)(j + 1)];

                *c = x > y ? x : y;
            }
        }
    }
    i = j = 0;
    while (i < na && j < nb) {
        if (memcmp(ka[i], kb[j], 16) == 0) {
            from[j] = i;
            i++;
            j++;
        } else if (t[(size_t)(i + 1) * (size_t)(nb + 1) + (size_t)j] >= t[(size_t)i * (size_t)(nb + 1) + (size_t)(j + 1)]) {
            i++;
        } else {
            j++;
        }
    }
    free(t);
    free(ka);
    free(kb);
}

static void unit_value_str(const uint8_t* lsc, const FksByteMap* m, int u, const FksNames* n, char* dst, size_t cap)
{
    FksBuf b = { 0 };

    fks_unit_value(lsc, m, u, n, &b);
    snprintf(dst, cap, "%s", b.p != NULL ? b.p : "");
    fks_buf_free(&b);
}

static void slot_str(const uint8_t* lsc, const FksByteMap* m, int slot, char* dst, size_t cap)
{
    FksBuf b = { 0 };

    fks_slot_text(lsc, m, slot, &b);
    snprintf(dst, cap, "%s", b.p != NULL ? b.p : "");
    fks_buf_free(&b);
}

/* Same record layout in both files at this slot: the same kind, and for commands the same opcode. */
static int same_shape(const uint8_t* a, const uint8_t* b, const FksByteMap* ma, const FksByteMap* mb, int slot)
{
    unsigned o = FKS_SLOT_OFF(slot), k;

    for (k = o; k < o + 16; k++) {
        const FksUnit* ua = &ma->unit[ma->of[k]];
        const FksUnit* ub = &mb->unit[mb->of[k]];

        if (ua->start != ub->start || ua->len != ub->len || ua->role != ub->role || ua->field != ub->field || ua->slot != ub->slot) {
            return 0;
        }
        if (ua->role == FKS_BYTE_EMPTY || ua->role == FKS_BYTE_UNKNOWN) {
            return 0;
        }
    }
    return a[o] == b[o] && (a[o] != 0 || a[o + 1] == b[o + 1]);
}

void fks_bytediff(const uint8_t* a, const uint8_t* b, const FksNames* n, FksByteDiff* d)
{
    FksByteMap* ma = (FksByteMap*)calloc(1, sizeof(*ma));
    FksByteMap* mb = (FksByteMap*)calloc(1, sizeof(*mb));
    static int from[FKS_CMD_COUNT];
    unsigned i;
    int s;

    memset(d, 0, sizeof(*d));
    for (i = 0; i < FKS_LSC_SIZE; i++) {
        d->bytes += a[i] != b[i];
    }
    fks_bytemap_build(a, ma);
    fks_bytemap_build(b, mb);
    match_slots(a, b, from);
    /* the header: one row per field with a difference */
    for (i = 0; i < FKS_CMD_BASE;) {
        int u = mb->of[i];
        const FksUnit* un = &mb->unit[u];

        if (memcmp(a + un->start, b + un->start, un->len) != 0) {
            FksByteChange* c = new_change(d);
            FksBuf t = { 0 };
            unsigned k;

            c->off = un->start;
            c->len = un->len;
            memcpy(c->old_b, a + un->start, un->len);
            memcpy(c->new_b, b + un->start, un->len);
            for (k = 0; k < un->len; k++) {
                c->changed += a[un->start + k] != b[un->start + k];
            }
            fks_unit_label(b, mb, u, &t);
            snprintf(c->what, sizeof(c->what), "%s", t.p);
            fks_buf_free(&t);
            unit_value_str(a, ma, ma->of[un->start], n, c->old_v, sizeof(c->old_v));
            unit_value_str(b, mb, u, n, c->new_v, sizeof(c->new_v));
        }
        i = un->start + un->len;
    }
    /* the slots */
    for (s = 0; s < (int)FKS_CMD_COUNT; s++) {
        unsigned o = FKS_SLOT_OFF(s);

        if (memcmp(a + o, b + o, 16) == 0) {
            continue;
        }
        if (same_shape(a, b, ma, mb, s)) {
            for (i = o; i < o + 16;) {
                int u = mb->of[i];
                const FksUnit* un = &mb->unit[u];

                if (memcmp(a + un->start, b + un->start, un->len) != 0) {
                    FksByteChange* c = new_change(d);
                    FksBuf t = { 0 };
                    unsigned k;

                    c->off = un->start;
                    c->len = un->len;
                    c->slot = s;
                    c->was_slot = from[s];
                    memcpy(c->old_b, a + un->start, un->len);
                    memcpy(c->new_b, b + un->start, un->len);
                    for (k = 0; k < un->len; k++) {
                        c->changed += a[un->start + k] != b[un->start + k];
                    }
                    fks_unit_label(b, mb, u, &t);
                    snprintf(c->what, sizeof(c->what), "%s", t.p);
                    fks_buf_free(&t);
                    unit_value_str(a, ma, ma->of[un->start], n, c->old_v, sizeof(c->old_v));
                    unit_value_str(b, mb, u, n, c->new_v, sizeof(c->new_v));
                }
                i = un->start + un->len;
            }
        } else {
            FksByteChange* c = new_change(d);
            unsigned k;

            c->off = o;
            c->len = 16;
            c->slot = s;
            c->was_slot = from[s];
            c->whole = 1;
            memcpy(c->old_b, a + o, 16);
            memcpy(c->new_b, b + o, 16);
            for (k = 0; k < 16; k++) {
                c->changed += a[o + k] != b[o + k];
            }
            snprintf(c->what, sizeof(c->what), "slot %d", s);
            slot_str(a, ma, s, c->old_v, sizeof(c->old_v));
            slot_str(b, mb, s, c->new_v, sizeof(c->new_v));
        }
    }
    /* moves: commands of the original now at another slot, and the longest run with one shift */
    {
        int run_from = -1, run_by = 0, run_len = 0, best_len = 0;

        for (s = 0; s < (int)FKS_CMD_COUNT; s++) {
            int by = from[s] >= 0 ? s - from[s] : 0;

            if (from[s] >= 0 && by != 0) {
                d->moved_count++;
            }
            if (from[s] >= 0 && by != 0 && run_len > 0 && by == run_by && from[s] == run_from + run_len) {
                run_len++;
            } else if (from[s] >= 0 && by != 0) {
                run_from = from[s];
                run_by = by;
                run_len = 1;
            } else {
                run_len = 0;
            }
            if (run_len > best_len) {
                best_len = run_len;
                d->moved_from = run_from;
                d->moved_to = run_from + run_len - 1;
                d->moved_by = run_by;
            }
        }
    }
    fks_bytemap_free(ma);
    fks_bytemap_free(mb);
    free(ma);
    free(mb);
}

static void hex_list(FksBuf* out, const uint8_t* p, unsigned n)
{
    unsigned k;

    for (k = 0; k < n; k++) {
        fks_buf_printf(out, k ? " %02X" : "%02X", p[k]);
    }
}

void fks_bytediff_text(const FksByteDiff* d, const char* file, long long iso_base, FksBuf* out)
{
    int i;

    fks_buf_printf(out, "; Byte changes of %s: %d byte(s) differ, in %d row(s).\n", file, d->bytes, d->n);
    fks_buf_puts(out, "; Offsets and bytes are hexadecimal and 0-based, as a hex editor such as HxD shows them.\n");
    if (iso_base >= 0) {
        fks_buf_printf(out, "; %s starts at 0x%08llX in the disc image: disc offset = file offset + 0x%llX.\n", file, (unsigned long long)iso_base,
                       (unsigned long long)iso_base);
    }
    if (d->moved_count > 0) {
        fks_buf_printf(out, "; %d command(s) of the original sit at another slot now", d->moved_count);
        if (d->moved_by != 0) {
            fks_buf_printf(out, " (for example the original slots %d-%d moved by %+d slot(s) = %+d bytes)", d->moved_from, d->moved_to, d->moved_by,
                           d->moved_by * 16);
        }
        fks_buf_puts(out, ".\n; Lines were inserted or deleted: every slot behind the change is rewritten, and so is every target that points behind it.\n");
    }
    fks_buf_puts(out, ";\n");
    for (i = 0; i < d->n; i++) {
        const FksByteChange* c = &d->v[i];
        char off[64];

        if (c->len == 1) {
            snprintf(off, sizeof(off), "0x%04X", c->off);
        } else {
            snprintf(off, sizeof(off), "0x%04X-0x%04X", c->off, c->off + c->len - 1);
        }
        fks_buf_printf(out, "%s %s", file, off);
        if (iso_base >= 0) {
            if (c->len == 1) {
                fks_buf_printf(out, " (ISO 0x%08llX)", (unsigned long long)(iso_base + c->off));
            } else {
                fks_buf_printf(out, " (ISO 0x%08llX-0x%08llX)", (unsigned long long)(iso_base + c->off), (unsigned long long)(iso_base + c->off + c->len - 1));
            }
        }
        if (c->whole) {
            fks_buf_printf(out, ": whole slot %d rewritten (%d byte(s) differ)%s\n", c->slot, c->changed, "");
            fks_buf_puts(out, "    old: ");
            hex_list(out, c->old_b, c->len);
            fks_buf_printf(out, "  %s\n    new: ", c->old_v);
            hex_list(out, c->new_b, c->len);
            fks_buf_printf(out, "  %s", c->new_v);
            if (c->was_slot >= 0 && c->was_slot != c->slot) {
                fks_buf_printf(out, "  (the command of the original slot %d)", c->was_slot);
            } else if (c->was_slot < 0) {
                fks_buf_puts(out, "  (new)");
            }
            fks_buf_putc(out, '\n');
            continue;
        }
        fks_buf_puts(out, ": ");
        hex_list(out, c->old_b, c->len);
        fks_buf_puts(out, " -> ");
        hex_list(out, c->new_b, c->len);
        fks_buf_printf(out, "  %s: %s -> %s", c->what, c->old_v, c->new_v);
        if (c->slot >= 0 && c->was_slot >= 0 && c->was_slot != c->slot) {
            fks_buf_printf(out, " (the command of the original slot %d)", c->was_slot);
        }
        fks_buf_putc(out, '\n');
    }
}
