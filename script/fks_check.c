/*
 * fk_script: the validator. It reads a built file the way the interpreters do: argument widths and ranges as the opcodes index their
 * arrays, branch targets as map_script_offset_to_index turns them into slots, and the control flow of the two interpreters (the map's and the
 * hub's) to find places where a script would hang or run into empty slots.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fks_int.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Chk {
    const uint8_t* lsc;
    const int* slot_line;
    FksDiag* d;
    FksScan sc;
    int strict;
} Chk;

/* Script modes the flow analysis tells apart: 0..4 exactly, and index 5 for "5 or more". Mode 4 must stay apart from the higher ones:
 * the map's skip record returns to the map entry only in mode 4 and runs on into the next command in any other mode. */
#define MODES 6

static int be16(const uint8_t* p)
{
    return p[0] << 8 | p[1];
}

static void slot_msg(Chk* c, int level, int slot, const char* fmt, ...)
{
    char buf[200];
    va_list ap;
    int n;

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    n = c->slot_line != NULL && slot >= 0 && slot < (int)FKS_CMD_COUNT ? c->slot_line[slot] : 0;
    if (slot >= 0) {
        fks_diag(c->d, level, n, "slot %d (offset 0x%04X): %s", slot, FKS_SLOT_OFF(slot), buf);
    } else {
        fks_diag(c->d, level, 0, "%s", buf);
    }
}

/* A branch target must be a command boundary holding something the interpreter can run. */
static int target_ok(const Chk* c, int off, int* slot, const char** why)
{
    int s = fks_off_to_slot((unsigned)off);

    if (s < 0) {
        *why = off < (int)FKS_CMD_BASE ? "is before the first command" : (off - (int)FKS_CMD_BASE) % 16 ? "is not on a 16-byte command boundary" : "is past the last command slot";
        return 0;
    }
    *slot = s;
    switch (c->sc.type[s]) {
    case REC_CMD:
    case REC_MARKER:
    case REC_SKIP:
        return 1;
    case REC_ZERO:
        *why = "is an empty slot (the interpreter would hang there)";
        return 0;
    case REC_DATA:
        *why = "is the data half of an enemy_squad (two-slot command)";
        return 0;
    default:
        *why = "is a record the interpreter does not know (it would hang there)";
        return 0;
    }
}

static void check_value(Chk* c, int slot, const FksOp* op, const FksField* f, int v, const FksNames* n)
{
    int sentinel = fks_sym_name(f->syms, v) != NULL;

    switch (f->sem) {
    case SEM_MSG:
        if (v != 0xFFFF && v >= FKS_TEXT_MESSAGES) {
            slot_msg(c, 2, slot, "%s: message 0x%04X is beyond the text bank (%d messages)", f->name, v, FKS_TEXT_MESSAGES);
        }
        break;
    case SEM_BASE:
        if (!sentinel && v >= FKS_NODE_COUNT) {
            slot_msg(c, 2, slot, "%s: base %d does not exist (0..7)", f->name, v);
        }
        break;
    case SEM_FLAG:
        if (v >= 16) {
            slot_msg(c, 2, slot, "%s: script flag %d does not exist (0..15); it would overwrite the interpreter's own state", f->name, v);
        }
        break;
    case SEM_UNIT:
        if (!sentinel && v >= 8) {
            slot_msg(c, 2, slot, "%s: unit %d does not exist (0..7)", f->name, v);
        }
        break;
    case SEM_SIDE:
        if (v > 2) {
            slot_msg(c, 2, slot, "%s: side %d does not exist (0 player, 1 enemy, 2 bases)", f->name, v);
        }
        break;
    case SEM_MONSTER:
        if (!sentinel && v >= FKS_MONSTER_TABLE) {
            slot_msg(c, 1, slot, "%s: monster 0x%02X is not in the monster table (0..0xBA)", f->name, v);
        }
        break;
    case SEM_MARSHAL:
        if (!sentinel && v >= FKS_MARSHAL_COUNT) {
            slot_msg(c, 1, slot, "%s: marshal 0x%02X does not exist (0..0x38)", f->name, v);
        }
        break;
    case SEM_SKILL:
        if (!sentinel && v >= FKS_SKILL_COUNT) {
            slot_msg(c, 1, slot, "%s: skill card 0x%02X does not exist (0..0x3C)", f->name, v);
        }
        break;
    case SEM_PERCENT:
        if (v > 100) {
            slot_msg(c, 1, slot, "%s: %d percent", f->name, v);
        }
        break;
    case SEM_FRAMES:
        if (v == 0 && (op->op == 13 || op->op == 14)) {
            slot_msg(c, 1, slot, "%s: 0 frames divides by zero in the game", f->name);
        }
        break;
    default:
        break;
    }
    (void)n;
}

/* op-specific rules */
static void check_op(Chk* c, int slot, const FksOp* op, const int* v)
{
    switch (op->op) {
    case 13:
    case 14:
        if (v[0] > 1) {
            slot_msg(c, 2, slot, "%s dir %d: only 0 (out) and 1 (in) end; the game would wait on this fade forever", op->name, v[0]);
        }
        break;
    case 36:
        if (v[0] == 0 && v[1] >= 10) {
            slot_msg(c, 1, slot, "remove: marshal slot %d does not exist (0..9; kind=marshal takes a slot of the story, not a marshal id)", v[1]);
        }
        break;
    case 58:
        if (v[0] >= 10) {
            slot_msg(c, 1, slot, "if_marshal_owned: slot %d is outside 0..9 and always counts as no (the argument is a marshal slot, not a marshal id)", v[0]);
        }
        break;
    case 22:
        if (v[2] > 1) {
            slot_msg(c, 1, slot, "dialogue kind %d: the game reads an uninitialised portrait group (only 0 and 1 are defined)", v[2]);
        }
        break;
    case 35:
        if (v[0] > 2) {
            slot_msg(c, 1, slot, "give mode %d behaves like 2 (start unit)", v[0]);
        } else if (v[0] == 0) {
            if (v[1] >= 0xB4 && v[1] <= 0xB6) {
                slot_msg(c, 1, slot, "give: monster 0x%02X shares the roster entry of 0x%02X: the player gets that monster", v[1], v[1] - 0x13);
            } else if (v[1] > 0xB0) {
                slot_msg(c, 1, slot, "give: monster 0x%02X has no roster entry (0..0xB0, and 0xB4..0xB6): the player gets nothing", v[1]);
            }
            if (v[2] < 1 || v[2] > 99) {
                slot_msg(c, 1, slot, "give: level %d (1..99 expected)", v[2]);
            }
        } else if (v[0] == 1 && v[1] >= FKS_SKILL_COUNT) {
            slot_msg(c, 2, slot, "give: skill card 0x%02X does not exist (0..0x3C)", v[1]);
        } else if (v[0] == 2 && v[1] >= 10) {
            slot_msg(c, 2, slot, "give: start unit %d does not exist (0..9)", v[1]);
        }
        break;
    case 41:
        if (v[1] != 0xFF && v[1] > FKS_MARSHAL_COUNT) {
            slot_msg(c, 1, slot, "enemy_squad: marshal 0x%02X does not exist", v[1]);
        }
        break;
    case 54:
        if (v[5] == 0) {
            slot_msg(c, 1, slot, "if_unit_near taken=next: the game advances once per matching unit and still runs not_taken afterwards; give `taken` a target");
        }
        break;
    case 61:
        if (v[2] == 0) {
            slot_msg(c, 1, slot, "if_marshal_has taken=next: the game ignores the test and always runs not_taken; give `taken` a target");
        } else if (v[3] != 0) {
            slot_msg(c, 1, slot, "if_marshal_has with both targets: when the test is true the game calls taken and then also not_taken");
        } else {
            int ts = fks_off_to_slot((unsigned)v[2]);

            if (ts >= 0 && c->sc.type[ts] != REC_MARKER) {
                slot_msg(c, 1, slot, "if_marshal_has skips the first command of its taken block (the game steps past it after the call): start that block with a marker");
            }
        }
        break;
    case 42:
        if (v[2] >= 10) {
            slot_msg(c, 2, slot, "unit_from_formation: formation %d does not exist (0..9)", v[2]);
        }
        break;
    default:
        break;
    }
}

/* ---- control flow ------------------------------------------------------------------------------------------------------- */

typedef struct Flow {
    uint8_t reach[FKS_CMD_COUNT][MODES];
    uint8_t is_ret[FKS_CMD_COUNT];  /* slots that follow a call: bit m set when a call was made from there in mode m */
    uint8_t warned[FKS_CMD_COUNT];  /* a mode warning was given for this slot */
    int hub;                        /* hub rules */
    int changed;
} Flow;

/* A return reached in mode m can go back to the call site q only if some call from q was made in a mode that can turn into m: below 4
 * any mode is possible (markers set it), from 4 and up the mode never changes again. */
static int ret_ok(const Flow* f, int q, int m)
{
    uint8_t calls = f->is_ret[q];

    return (calls & 0x0F) != 0 || (m >= 4 && (calls & (1u << m)) != 0);
}

static void push_state(Flow* f, int slot, int mode)
{
    if (slot < 0 || slot >= (int)FKS_CMD_COUNT) {
        return;
    }
    if (mode >= MODES) {
        mode = MODES - 1;
    }
    if (!f->reach[slot][mode]) {
        f->reach[slot][mode] = 1;
        f->changed = 1;
    }
}

/* the successor slot s+n must hold something */
static void fall_into(Chk* c, Flow* f, int slot, int next, int mode, uint8_t* reported)
{
    if (next >= (int)FKS_CMD_COUNT || c->sc.type[next] == REC_ZERO) {
        if (!*reported) {
            slot_msg(c, 2, slot, "the script runs on into %s here and would hang", next >= (int)FKS_CMD_COUNT ? "the end of the file" : "empty slots");
            *reported = 1;
        }
        return;
    }
    push_state(f, next, mode);
}

static void flow_run(Chk* c, Flow* f, int map_slot, const char* what, uint8_t* hung)
{
    uint8_t reported[FKS_CMD_COUNT];
    int pass;

    memset(reported, 0, sizeof(reported));
    for (pass = 0; pass < 64; pass++) {
        int s, m;

        f->changed = 0;
        for (s = 0; s < (int)FKS_CMD_COUNT; s++) {
            for (m = 0; m < MODES; m++) {
                const uint8_t* r;
                int t;

                if (!f->reach[s][m]) {
                    continue;
                }
                r = c->lsc + FKS_SLOT_OFF(s);
                t = c->sc.type[s];
                if (t == REC_MARKER) {
                    int w = be16(r + 2);

                    if (f->hub) {
                        fall_into(c, f, s, s + 1, w, &reported[s]);
                    } else {
                        /* a marker sets the mode only while it is below 4: one of mode 5 or more reached from the set-up part (mode 3,
                         * for example in a block that the set-up part calls) leaves the mode above 4 for the rest of the mission */
                        if (m < 4 && w > 4 && !f->warned[s]) {
                            slot_msg(c, 1, s,
                                     "marker mode=%d is reached while the script mode is still %d (the set-up part): a marker sets the mode while it "
                                     "is below 4, so the mode becomes %d and the main loop's skip, which returns to the map entry only in mode 4, "
                                     "will run on into the next block. A block called from the set-up part needs no marker (or marker mode=3)",
                                     w, m, w);
                            f->warned[s] = 1;
                        }
                        fall_into(c, f, s, s + 1, m < 4 ? w : m, &reported[s]);
                    }
                } else if (t == REC_SKIP) {
                    if (f->hub) {
                        if (m != 2) {
                            fall_into(c, f, s, s + 1, m, &reported[s]);
                        }
                    } else if (m == 4) {
                        push_state(f, map_slot, 4);
                    } else {
                        if (m > 4 && !f->warned[s]) {
                            slot_msg(c, 1, s,
                                     "this skip is reached in script mode 5 or more: it returns to the map entry only in mode 4 and here runs on "
                                     "into the next command (see the marker warning above)");
                            f->warned[s] = 1;
                        }
                        fall_into(c, f, s, s + 1, m, &reported[s]);
                    }
                } else if (t == REC_CMD) {
                    const FksOp* op = fks_op_by_code(r[1]);
                    int k, nxt = s + op->records;

                    if (f->hub && op->hub == FKS_HUB_NO) {
                        if (!hung[s]) {
                            slot_msg(c, 2, s, "%s is reached from the story hub's part of the script, whose interpreter does not know it: it would hang (%s)",
                                     op->name, what);
                            hung[s] = 1;
                        }
                        continue;
                    }
                    if (!f->hub && op->hub == FKS_HUB_ONLY) {
                        if (!hung[s]) {
                            slot_msg(c, 2, s, "%s is reached from the map part of the script; only the story hub knows it, the map would hang (%s)", op->name,
                                     what);
                            hung[s] = 1;
                        }
                        continue;
                    }
                    switch (op->flow) {
                    case FLOW_NEXT:
                        fall_into(c, f, s, nxt, m, &reported[s]);
                        break;
                    case FLOW_GOTO: {
                        int slot = 0;
                        const char* why = "";

                        if (target_ok(c, fks_field_get(&op->f[0], r), &slot, &why)) {
                            push_state(f, slot, m);
                        }
                        break;
                    }
                    case FLOW_COND:
                        for (k = 0; k < op->nf; k++) {
                            const FksField* fl = &op->f[k];
                            int v, slot = 0;
                            const char* why = "";

                            if (fl->sem != SEM_TARGET) {
                                continue;
                            }
                            v = fks_field_get(fl, r);
                            if (v == (int)TARGET_NEXT) {
                                fall_into(c, f, s, nxt, m, &reported[s]);
                            } else if (v == (int)TARGET_RETURN) {
                                int q;

                                for (q = 0; q < (int)FKS_CMD_COUNT; q++) {
                                    if (ret_ok(f, q, m)) {
                                        push_state(f, q, m);
                                    }
                                }
                            } else if (target_ok(c, v, &slot, &why)) {
                                push_state(f, slot, m);
                                if (nxt < (int)FKS_CMD_COUNT && !(f->is_ret[nxt] & (1u << m))) {
                                    f->is_ret[nxt] |= (uint8_t)(1u << m);
                                    f->changed = 1;
                                }
                            }
                        }
                        break;
                    case FLOW_RETURN:
                    case FLOW_RETURN_ALL: {
                        int q;

                        if (!f->hub) {
                            for (q = 0; q < (int)FKS_CMD_COUNT; q++) {
                                if (ret_ok(f, q, m)) {
                                    push_state(f, q, m);
                                }
                            }
                        }
                        break;
                    }
                    default:
                        break;
                    }
                } else {
                    if (!hung[s]) {
                        slot_msg(c, 2, s, "%s: the interpreter hangs on this record (%s)",
                                 t == REC_ZERO ? "an empty slot is reached" : t == REC_DATA ? "the data half of an enemy_squad is reached" : "an unknown record is reached", what);
                        hung[s] = 1;
                    }
                }
            }
        }
        if (!f->changed) {
            break;
        }
    }
}


/* ---- call depth ---------------------------------------------------------------------------------------------------------- */

/* The return stack has four entries (HubScript.stack); a fifth push writes into the script flags. Walks the blocks with the number of
 * calls open and reports a call made with four open, and a return with none open. */
#define MAX_DEPTH 4

static void depth_walk(Chk* c, int start, uint8_t* reported_over, uint8_t* reported_ret)
{
    static uint8_t visited[FKS_CMD_COUNT][MAX_DEPTH + 2];
    static int stack[FKS_CMD_COUNT * (MAX_DEPTH + 2)][2];
    int sp = 0;

    stack[sp][0] = start;
    stack[sp][1] = 0;
    sp++;
    while (sp > 0) {
        int s, depth;

        sp--;
        s = stack[sp][0];
        depth = stack[sp][1];
        while (s >= 0 && s < (int)FKS_CMD_COUNT && !visited[s][depth]) {
            const uint8_t* r = c->lsc + FKS_SLOT_OFF(s);
            int t = c->sc.type[s];

            visited[s][depth] = 1;
            if (t == REC_MARKER) {
                s++;
                continue;
            }
            if (t == REC_CMD) {
                const FksOp* op = fks_op_by_code(r[1]);
                int k, nxt = s + op->records, cont = 0;

                switch (op->flow) {
                case FLOW_NEXT:
                    s = nxt;
                    continue;
                case FLOW_GOTO: {
                    int slot = 0;
                    const char* why = "";

                    if (target_ok(c, fks_field_get(&op->f[0], r), &slot, &why)) {
                        s = slot;
                        continue;
                    }
                    s = -1;
                    continue;
                }
                case FLOW_COND:
                    for (k = 0; k < op->nf; k++) {
                        const FksField* fl = &op->f[k];
                        int v, slot = 0;
                        const char* why = "";

                        if (fl->sem != SEM_TARGET) {
                            continue;
                        }
                        v = fks_field_get(fl, r);
                        if (v == (int)TARGET_NEXT) {
                            cont = 1;
                        } else if (v == (int)TARGET_RETURN) {
                            if (depth == 0 && !reported_ret[s]) {
                                slot_msg(c, 1, s, "%s=return with no call open: the game returns to a stale address", fl->name);
                                reported_ret[s] = 1;
                            }
                        } else if (target_ok(c, v, &slot, &why)) {
                            cont = 1;
                            if (depth >= MAX_DEPTH) {
                                if (!reported_over[s]) {
                                    slot_msg(c, 2, s, "call nesting too deep: %d calls are already open and the return stack holds %d (the next one overwrites the script flags)", depth, MAX_DEPTH);
                                    reported_over[s] = 1;
                                }
                            } else if (sp < (int)(sizeof(stack) / sizeof(stack[0]))) {
                                stack[sp][0] = slot;
                                stack[sp][1] = depth + 1;
                                sp++;
                            }
                        }
                    }
                    if (cont) {
                        s = nxt;
                        continue;
                    }
                    s = -1;
                    continue;
                case FLOW_RETURN:
                case FLOW_RETURN_ALL:
                    if (depth == 0 && !reported_ret[s]) {
                        slot_msg(c, 1, s, "%s with no call open: the game returns to a stale address", op->name);
                        reported_ret[s] = 1;
                    }
                    s = -1;
                    continue;
                default:
                    s = -1;
                    continue;
                }
            }
            break; /* skip, unknown record: the walk of this block ends */
        }
    }
}

/* ---- the whole check ---------------------------------------------------------------------------------------------------- */

int fks_check(const uint8_t* lsc, size_t size, const FksNames* names, int strict, const int* slot_line, FksDiag* d)
{
    Chk c;
    int errors_before = d != NULL ? d->errors : 0;
    int i, k, used = 0;
    int hub_slot = -1, map_slot = -1;
    Flow* mapf;
    Flow* hubf;
    uint8_t hung[FKS_CMD_COUNT];
    uint8_t seen[FKS_CMD_COUNT];

    if (size != FKS_LSC_SIZE) {
        fks_diag(d, 2, 0, "wrong size: %u bytes, a mission script has %u", (unsigned)size, FKS_LSC_SIZE);
        return 1;
    }
    memset(&c, 0, sizeof(c));
    c.lsc = lsc;
    c.slot_line = slot_line;
    c.d = d;
    c.strict = strict;
    fks_scan(lsc, &c.sc);

    /* header */
    if (lsc[3] >= 24 || lsc[6] >= 24) {
        fks_diag(d, 1, 0, "header: hour out of range (start %d, end %d)", lsc[3], lsc[6]);
    }
    if (lsc[4] >= 60 || lsc[7] >= 60) {
        fks_diag(d, 1, 0, "header: minute out of range (start %d, end %d)", lsc[4], lsc[7]);
    }
    if ((lsc[5] * 1440 + lsc[6] * 60 + lsc[7]) <= (lsc[2] * 1440 + lsc[3] * 60 + lsc[4])) {
        fks_diag(d, 1, 0, "header: the end time is not after the start time (no time limit)");
    }
    for (i = 0; i < FKS_NODE_COUNT; i++) {
        const uint8_t* n = lsc + FKS_OFF_NODES + (unsigned)i * 0x11;

        if (n[0] != 0xFF && n[0] > 2) {
            fks_diag(d, 1, 0, "node %d: owner %d (0 player, 1 enemy, 2 other)", i, n[0]);
        }
        if (n[7] > 100) {
            fks_diag(d, 1, 0, "node %d: event chance %d percent", i, n[7]);
        }
        for (k = 0; k < 3; k++) {
            if (n[8 + k] != 0xFF && n[8 + k] >= FKS_SKILL_COUNT) {
                fks_diag(d, 1, 0, "node %d: shop skill card 0x%02X does not exist", i, n[8 + k]);
            }
        }
        if ((n[3] != 0xFF && n[3] > 7) || (n[4] != 0xFF && n[4] > 7)) {
            fks_diag(d, 1, 0, "node %d: facility %d/%d (0 none, 1..7)", i, n[3], n[4]);
        }
    }
    for (k = 0; k < 3; k++) {
        int s = lsc[FKS_OFF_REWARD_SKILLS + k];

        if (s != 0xFF && s >= FKS_SKILL_COUNT) {
            fks_diag(d, 1, 0, "reward skill card 0x%02X does not exist", s);
        }
    }
    for (k = 0; k < 6; k++) {
        int m = be16(lsc + FKS_OFF_WIN_MSG + 2 * k);

        if (m != 0xFFFF && m >= FKS_TEXT_MESSAGES) {
            fks_diag(d, 2, 0, "%s message %d: 0x%04X is beyond the text bank", k < 3 ? "win" : "lose", k % 3 + 1, m);
        }
    }
    for (i = 0; i < FKS_PLACE_COUNT; i++) {
        const uint8_t* p = lsc + FKS_OFF_PLACEMENTS + (unsigned)i * 8;

        if (p[2] == 0 && p[3] >= FKS_NODE_COUNT && p[3] != 0xFF) {
            fks_diag(d, 2, 0, "placement %d: garrisoned in base %d, which does not exist", i, p[3]);
        }
    }
    /* entry points */
    {
        int hub = be16(lsc + FKS_OFF_ENTRY_A), map = be16(lsc + FKS_OFF_ENTRY_B);
        const char* why = "";

        if (hub != 0xFFF0 && hub != 0) {
            if (!target_ok(&c, hub, &hub_slot, &why)) {
                fks_diag(d, 2, 0, "entry hub 0x%04X %s", hub, why);
                hub_slot = -1;
            }
        }
        if (map != 0) {
            if (!target_ok(&c, map, &map_slot, &why)) {
                fks_diag(d, 2, 0, "entry map 0x%04X %s", map, why);
                map_slot = -1;
            } else if (map_slot < 3) {
                fks_diag(d, 2, 0, "entry map is slot %d: the game starts 3 slots earlier", map_slot);
                map_slot = -1;
            }
        } else {
            fks_diag(d, 0, 0, "no map entry (offset 0): the file has no mission part");
        }
    }

    /* every record */
    for (i = 0; i <= c.sc.last; i++) {
        const uint8_t* r = lsc + FKS_SLOT_OFF(i);

        if (c.sc.type[i] == REC_ZERO) {
            continue;
        }
        used++;
        if (c.sc.type[i] == REC_CMD) {
            const FksOp* op = fks_op_by_code(r[1]);
            int v[FKS_MAX_FIELDS];

            if (op->records == 2) {
                used++;
                if (i + 1 >= (int)FKS_CMD_COUNT) {
                    slot_msg(&c, 2, i, "%s needs a second slot and this is the last", op->name);
                }
            }
            for (k = 0; k < op->nf; k++) {
                v[k] = fks_field_get(&op->f[k], r);
                if (op->f[k].sem == SEM_TARGET) {
                    int slot = 0;
                    const char* why = "";

                    if (op->f[k].role != ROLE_JUMP && (v[k] == (int)TARGET_NEXT || v[k] == (int)TARGET_RETURN)) {
                        continue;
                    }
                    if (!target_ok(&c, v[k], &slot, &why)) {
                        slot_msg(&c, 2, i, "%s=0x%04X %s", op->f[k].name, v[k], why);
                    } else if (slot == i) {
                        /* the map scene runs commands until one waits, and neither a jump nor a call waits: the game freezes here */
                        slot_msg(&c, 2, i, "%s: points at its own slot (an endless loop%s that never waits: the game freezes)", op->f[k].name,
                                 op->flow == FLOW_COND ? ", or a call into itself" : "");
                    }
                } else {
                    check_value(&c, i, op, &op->f[k], v[k], names);
                }
            }
            check_op(&c, i, op, v);
        } else if (c.sc.type[i] == REC_RAW) {
            slot_msg(&c, 1, i, "unknown record (kind 0x%02X, opcode %d): the interpreter hangs if it runs it", r[0], r[1]);
        } else if (c.sc.type[i] == REC_MARKER && r[1] != MARKER_OP) {
            slot_msg(&c, 0, i, "marker with opcode byte 0x%02X (the game ignores it)", r[1]);
        }
        if (c.sc.type[i] == REC_CMD) {
            i += fks_op_by_code(r[1])->records - 1;
        }
    }

    /* control flow: the hub reads the script from slot 0 (or the hub entry) up to a skip at mode 2, where it waits; the map scene then
     * carries on from that same position with its own interpreter (the context is shared). The map also has a start 3 slots in front of
     * its entry (the challenge / debug path). */
    mapf = (Flow*)calloc(1, sizeof(Flow));
    hubf = (Flow*)calloc(1, sizeof(Flow));
    memset(hung, 0, sizeof(hung));
    hubf->hub = 1;
    push_state(hubf, 0, 0);
    if (hub_slot >= 0) {
        push_state(hubf, hub_slot, 2);
    }
    flow_run(&c, hubf, map_slot, "hub part", hung);
    if (map_slot >= 3) {
        /* (a script with no map entry is a story end: the hub plays it and no map scene follows) */
        for (i = 0; i < (int)FKS_CMD_COUNT; i++) {
            if (hubf->reach[i][2] && c.sc.type[i] == REC_SKIP) {
                push_state(mapf, i, 2);
            }
        }
        push_state(mapf, map_slot - 3, 3);
        flow_run(&c, mapf, map_slot, "map part", hung);
    }

    {
        static uint8_t over[FKS_CMD_COUNT], ret[FKS_CMD_COUNT];

        memset(over, 0, sizeof(over));
        memset(ret, 0, sizeof(ret));
        if (map_slot >= 3) {
            for (i = 0; i < (int)FKS_CMD_COUNT; i++) {
                if (hubf->reach[i][2] && c.sc.type[i] == REC_SKIP) {
                    depth_walk(&c, i + 1, over, ret);
                }
            }
            depth_walk(&c, map_slot - 3, over, ret);
        }
    }
    memset(seen, 0, sizeof(seen));
    for (i = 0; i < (int)FKS_CMD_COUNT; i++) {
        for (k = 0; k < MODES; k++) {
            if (mapf->reach[i][k] || hubf->reach[i][k]) {
                seen[i] = 1;
            }
        }
    }
    if (strict) {
        int run_start = -1;

        for (i = 0; i <= c.sc.last + 1; i++) {
            int dead = i <= c.sc.last && c.sc.type[i] != REC_ZERO && c.sc.type[i] != REC_DATA && !seen[i];

            if (dead && run_start < 0) {
                run_start = i;
            }
            if (!dead && run_start >= 0) {
                slot_msg(&c, 0, run_start, "slots %d-%d are never reached from the entry points", run_start, i - 1);
                run_start = -1;
            }
        }
    }
    fks_diag(d, 0, 0, "%d of %u command slots used, %u free", used, FKS_CMD_COUNT, FKS_CMD_COUNT - (unsigned)used);
    free(mapf);
    free(hubf);
    return d != NULL ? d->errors - errors_before : 0;
}
