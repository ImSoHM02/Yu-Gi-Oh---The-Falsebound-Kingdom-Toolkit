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
    const FksCheckOpts* o;
    const FksNames* names;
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
    char buf[360];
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

/* A message id: the text bank's, or (a new mission) one of its own lines. */
static void check_msg(Chk* c, int slot, const char* what, int v)
{
    int mod = v >= FKS_MOD_MSG_FIRST && v <= FKS_MOD_MSG_LAST;

    if (v == 0xFFFF || v < FKS_TEXT_MESSAGES) {
        return;
    }
    if (mod && c->o != NULL && c->o->new_mission) {
        if (c->o->has_text != NULL && !c->o->has_text(c->o->text_ctx, v)) {
            slot_msg(c, 1, slot, "%s: message 0x%04X has no line in this mission's text (the game shows a blank)", what, v);
        }
        return;
    }
    if (mod) {
        slot_msg(c, 2, slot, "%s: message 0x%04X is beyond the text bank (%d messages); ids 0x%04X-0x%04X are a new mission's own lines, which "
                 "only a mod folder carries", what, v, FKS_TEXT_MESSAGES, FKS_MOD_MSG_FIRST, FKS_MOD_MSG_LAST);
    } else {
        slot_msg(c, 2, slot, "%s: message 0x%04X is beyond the text bank (%d messages)", what, v, FKS_TEXT_MESSAGES);
    }
}

/* A monster id a command names (opcodes 35, 36, 41, 43...): the table, a new monster given to the names, or a warning/error. */
static void check_monster(Chk* c, int slot, const char* what, int v)
{
    const FksNames* n = c->names;
    char id[32];

    if (v > 0xFF) {
        snprintf(id, sizeof(id), "%d (0x%04X)", v, v);
    } else {
        snprintf(id, sizeof(id), "0x%02X", v);
    }
    if (v < FKS_MONSTER_TABLE) {
        return;
    }
    if (fks_is_new_monster(n, v)) {
        if (c->o == NULL || !c->o->new_mission) {
            slot_msg(c, 0, slot, "%s: monster %s (%s) is a new monster: only a mod folder adds it", what, id, fks_monster_name(n, v));
        }
    } else if (v != 0xFF && fks_monster_reserved(v)) {
        slot_msg(c, 2, slot, "%s: monster %s is a reserved id: the game never defines a monster there (255, 439, 530 and 531)", what, id);
    } else if (v > FKS_NEWMON_LAST) {
        slot_msg(c, 2, slot, "%s: monster %s is past the last monster id the game takes (%d)", what, id, FKS_NEWMON_LAST);
    } else {
        slot_msg(c, 1, slot, "%s: monster %s is not in the monster table (0..0xBA)%s", what, id,
                 "; a new monster needs a fixed id in the New monsters tab for a script to name it");
    }
}

static void check_value(Chk* c, int slot, const FksOp* op, const FksField* f, int v, const FksNames* n)
{
    int sentinel = fks_sym_name(f->syms, v) != NULL;

    switch (f->sem) {
    case SEM_MSG:
        check_msg(c, slot, f->name, v);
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
        if (!sentinel) {
            check_monster(c, slot, f->name, v);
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
    case SEM_ARENA:
        if (!sentinel) {
            const char* why = "";

            if (!fks_arena_usable(n, v, &why)) {
                slot_msg(c, 2, slot, "%s: %s", f->name, why);
            }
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
        } else if (v[0] != 0) {
            check_monster(c, slot, "remove", v[1]);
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
        } else if (v[0] == 0 && fks_is_new_monster(c->names, v[1])) {
            if (c->o == NULL || !c->o->new_mission) {
                slot_msg(c, 0, slot, "give: monster 0x%02X (%s) is a new monster: only a mod folder adds it (on a disc the player gets nothing)", v[1],
                         fks_monster_name(c->names, v[1]));
            }
            if (v[2] < 1 || v[2] > 99) {
                slot_msg(c, 1, slot, "give: level %d (1..99 expected)", v[2]);
            }
        } else if (v[0] == 0) {
            if (v[1] >= 0xB4 && v[1] <= 0xB6) {
                slot_msg(c, 1, slot, "give: monster 0x%02X shares the roster entry of 0x%02X: the player gets that monster", v[1], v[1] - 0x13);
            } else if (v[1] >= FKS_MONSTER_TABLE) {
                check_monster(c, slot, "give", v[1]);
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
    case 37:
    case 38:
        /* the hub picture's location icons: 0..19 the game's, 20..31 a new mission's own (a mod folder), above 31 none */
        if (v[0] > 31) {
            slot_msg(c, 1, slot, "%s: icon %d does not exist (0..19; a new mission's own icons are 20..31)", op->name, v[0]);
        } else if (v[0] >= 20 && (c->o == NULL || !c->o->new_mission)) {
            slot_msg(c, 1, slot, "%s: icon %d is not one of the game's (0..19): only a new mission has icons 20..31, and nothing draws it here",
                     op->name, v[0]);
        } else if (v[0] >= 20 && c->o->has_icon != NULL && !c->o->has_icon(c->o->text_ctx, v[0])) {
            slot_msg(c, 1, slot, "%s: icon %d is not one of this mission's own icons (add it in the Mission view): nothing is drawn", op->name, v[0]);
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

/* ---- structure checks ---------------------------------------------------------------------------------------------------- */

/* Commands that let time pass (the interpreter stops for the frame): 12-14, 22-26, 32-34, 39, 41, 42, 35 with its popup, the skip
 * record (one frame) and unknown records (for good). The returns (30, 31) wait only during an engagement and end a block anyway. */
static int slot_waits(const Chk* c, int s)
{
    const uint8_t* r = c->lsc + FKS_SLOT_OFF(s);

    switch (c->sc.type[s]) {
    case REC_SKIP:
    case REC_RAW:
    case REC_ZERO:
    case REC_DATA:
        return 1;
    case REC_MARKER:
        return 0;
    default:
        break;
    }
    switch (r[1]) {
    case 12: case 13: case 14: case 22: case 23: case 24: case 25: case 26: case 32: case 33: case 34: case 39: case 41: case 42:
        return 1;
    case 35:
        return r[6] != 0;
    default:
        return 0;
    }
}

/* The successors of a slot for the structure checks: the fall-through, a jump's target, a condition's fall-through (a call comes
 * back there). `calls` (may be NULL) gets a condition's call targets, `returns` whether the slot can return. Returns the count. */
static int slot_succ(const Chk* c, int s, int* out, int* calls, int* ncalls, int* returns)
{
    const uint8_t* r = c->lsc + FKS_SLOT_OFF(s);
    int n = 0, k;

    if (ncalls != NULL) {
        *ncalls = 0;
    }
    if (returns != NULL) {
        *returns = 0;
    }
    if (c->sc.type[s] == REC_MARKER) {
        out[n++] = s + 1;
    } else if (c->sc.type[s] == REC_CMD) {
        const FksOp* op = fks_op_by_code(r[1]);
        int nxt = s + op->records;

        switch (op->flow) {
        case FLOW_NEXT:
            out[n++] = nxt;
            break;
        case FLOW_GOTO: {
            int slot = 0;
            const char* why = "";

            if (target_ok(c, fks_field_get(&op->f[0], r), &slot, &why)) {
                out[n++] = slot;
            }
            break;
        }
        case FLOW_COND: {
            int falls = 0;

            for (k = 0; k < op->nf; k++) {
                const FksField* fl = &op->f[k];
                int v, slot = 0;
                const char* why = "";

                if (fl->sem != SEM_TARGET) {
                    continue;
                }
                v = fks_field_get(fl, r);
                if (v == (int)TARGET_NEXT) {
                    falls = 1;
                } else if (v == (int)TARGET_RETURN) {
                    if (returns != NULL) {
                        *returns = 1;
                    }
                } else if (target_ok(c, v, &slot, &why)) {
                    falls = 1; /* the call comes back after the condition */
                    if (calls != NULL && *ncalls < 4) {
                        calls[(*ncalls)++] = slot;
                    }
                }
            }
            if (falls) {
                out[n++] = nxt;
            }
            break;
        }
        case FLOW_RETURN:
        case FLOW_RETURN_ALL:
            if (returns != NULL) {
                *returns = 1;
            }
            break;
        default:
            break;
        }
    }
    for (k = 0; k < n; k++) {
        if (out[k] >= (int)FKS_CMD_COUNT) {
            out[k--] = out[--n];
        }
    }
    return n;
}

/* Loops that never wait: cycles of slots none of which waits, over the fall-through, jump and (as a step over the call) condition
 * edges, among the slots the entry points reach. A condition's call is taken as returning without waiting: when the condition does
 * not hold, nothing waits. */
static void check_wait_loops(Chk* c, const uint8_t* seen)
{
    static int idx[FKS_CMD_COUNT], low[FKS_CMD_COUNT], stk[FKS_CMD_COUNT], cs[FKS_CMD_COUNT][2];
    static uint8_t on[FKS_CMD_COUNT], comp[FKS_CMD_COUNT];
    int counter = 1, sp = 0, i;

    memset(idx, 0, sizeof(idx));
    memset(on, 0, sizeof(on));
    for (i = 0; i < (int)FKS_CMD_COUNT; i++) {
        int csp = 0;

        if (!seen[i] || idx[i] || slot_waits(c, i)) {
            continue;
        }
        /* iterative Tarjan: cs = (slot, next successor index) */
        cs[csp][0] = i;
        cs[csp][1] = 0;
        csp++;
        idx[i] = low[i] = counter++;
        stk[sp++] = i;
        on[i] = 1;
        while (csp > 0) {
            int v = cs[csp - 1][0], succ[4], n = slot_succ(c, v, succ, NULL, NULL, NULL);

            if (cs[csp - 1][1] < n) {
                int w = succ[cs[csp - 1][1]++];

                if (!seen[w] || slot_waits(c, w)) {
                    continue;
                }
                if (!idx[w]) {
                    idx[w] = low[w] = counter++;
                    stk[sp++] = w;
                    on[w] = 1;
                    cs[csp][0] = w;
                    cs[csp][1] = 0;
                    csp++;
                } else if (on[w] && idx[w] < low[v]) {
                    low[v] = idx[w];
                }
                continue;
            }
            csp--;
            if (csp > 0 && low[v] < low[cs[csp - 1][0]]) {
                low[cs[csp - 1][0]] = low[v];
            }
            if (low[v] == idx[v]) {
                int size = 0, first = FKS_CMD_COUNT, last = -1, w, jump = -1;

                memset(comp, 0, sizeof(comp));
                do {
                    w = stk[--sp];
                    on[w] = 0;
                    comp[w] = 1;
                    size++;
                    first = w < first ? w : first;
                    last = w > last ? w : last;
                } while (w != v);
                if (size < 2) {
                    continue; /* a single slot jumping to itself is reported as an error already */
                }
                /* the jump that closes the loop: a slot inside it whose successor inside it is at or before it */
                for (w = first; w <= last; w++) {
                    int succ[4], n, k;

                    if (!comp[w]) {
                        continue;
                    }
                    n = slot_succ(c, w, succ, NULL, NULL, NULL);
                    for (k = 0; k < n; k++) {
                        if (comp[succ[k]] && succ[k] <= w) {
                            jump = w;
                        }
                    }
                }
                slot_msg(c, 1, jump >= 0 ? jump : first,
                         "a loop without a command that waits (slots %d-%d): when none of its conditions calls a block that waits, the game runs it "
                         "again and again inside one frame and freezes. Put a skip, a wait or another waiting command into it",
                         first, last);
            }
        }
    }
}

/* Blocks that run on into the next block: a marker reached by falling through from the command before it, in the main loop's mode
 * or a block's (4 and up). */
static void check_block_ends(Chk* c, const Flow* mapf)
{
    int s, m;

    for (s = 1; s < (int)FKS_CMD_COUNT; s++) {
        int prev = s - 1, succ[4], n, k, hit = 0;

        if (c->sc.type[s] != REC_MARKER) {
            continue;
        }
        if (c->sc.type[prev] == REC_DATA) {
            prev--;
        }
        if (prev < 0 || (c->sc.type[prev] != REC_CMD && c->sc.type[prev] != REC_MARKER)) {
            continue;
        }
        for (m = 4; m < MODES; m++) {
            if (mapf->reach[prev][m]) {
                hit = 1;
            }
        }
        if (!hit) {
            continue;
        }
        if (c->sc.type[prev] == REC_CMD && fks_op_by_code(c->lsc[FKS_SLOT_OFF(prev) + 1])->flow == FLOW_GOTO) {
            continue; /* a jump to the next block is an end of its own */
        }
        n = slot_succ(c, prev, succ, NULL, NULL, NULL);
        for (k = 0; k < n; k++) {
            if (succ[k] == s) {
                slot_msg(c, 1, prev,
                         "the block runs on into the next one (the marker at slot %d): end it with return, goto or skip, or the commands after "
                         "the marker run as part of it",
                         s);
                break;
            }
        }
    }
}

/* The hub's part must fade in: the hub starts black. */
static void check_hub_fade(Chk* c, const Flow* hubf)
{
    int s, m, wait_slot = -1;

    for (s = 0; s < (int)FKS_CMD_COUNT; s++) {
        int reached = 0;

        for (m = 0; m < MODES; m++) {
            reached |= hubf->reach[s][m];
        }
        if (!reached) {
            continue;
        }
        if (c->sc.type[s] == REC_SKIP && hubf->reach[s][2] && wait_slot < 0) {
            wait_slot = s;
        }
        if (c->sc.type[s] == REC_CMD) {
            const uint8_t* r = c->lsc + FKS_SLOT_OFF(s);

            if ((r[1] == 13 || r[1] == 14) && r[2] == 1) {
                return;
            }
        }
    }
    if (wait_slot >= 0) {
        slot_msg(c, 1, wait_slot,
                 "the story hub's part never fades in (fade_black or fade_white dir=in): the hub starts black, so it stays black until START");
    }
}

static int hub_reached(const Flow* hubf, int s)
{
    int m;

    for (m = 0; m < MODES; m++) {
        if (hubf->reach[s][m]) {
            return 1;
        }
    }
    return 0;
}

/* Whether slot s loads picture `id` of portrait group `group` (0 marshals, 1 monsters). */
static int load_of(const Chk* c, int s, int group, int id)
{
    const uint8_t* r = c->lsc + FKS_SLOT_OFF(s);

    if (c->sc.type[s] != REC_CMD) {
        return 0;
    }
    switch (r[1]) {
    case 43:
        return (group == 0) == (r[4] == 0) && (r[2] << 8 | r[3]) == id;
    case 41:
        return group == 0 ? r[5] == id : (r[7] == id || r[12] == id || (s + 1 < (int)FKS_CMD_COUNT && c->lsc[FKS_SLOT_OFF(s + 1) + 1] == id));
    case 42:
        return group == 0; /* a start unit's marshal: not known here */
    default:
        return 0;
    }
}

/* A dialogue's portrait: in the story hub's part, loaded (load_picture) on some path before the dialogue (the map scene has the
 * portraits of the armies' marshals already, which the script cannot know, so map dialogues are not checked); and anywhere, a
 * load_picture not followed straight away by its dialogue with nothing that waits in between. */
static void check_portraits(Chk* c, const uint8_t* seen, const Flow* hubf, int map_slot)
{
    static uint8_t reach[FKS_CMD_COUNT], done[FKS_CMD_COUNT];
    static int queue[FKS_CMD_COUNT * 2];
    static int call_site_next[FKS_CMD_COUNT];
    int ncs = 0, s;

    /* where a return can go: after any condition that calls */
    for (s = 0; s < (int)FKS_CMD_COUNT; s++) {
        int succ[4], calls[4], nc = 0;

        if (!seen[s] || c->sc.type[s] != REC_CMD) {
            continue;
        }
        slot_succ(c, s, succ, calls, &nc, NULL);
        if (nc > 0) {
            call_site_next[ncs++] = s + fks_op_by_code(c->lsc[FKS_SLOT_OFF(s) + 1])->records;
        }
    }
    memset(done, 0, sizeof(done));
    for (s = 0; s < (int)FKS_CMD_COUNT; s++) {
        const uint8_t* r = c->lsc + FKS_SLOT_OFF(s);
        int group, id, head = 0, tail = 0, q;

        if (!seen[s] || done[s] || c->sc.type[s] != REC_CMD || r[1] != 22 || !hub_reached(hubf, s)) {
            continue;
        }
        group = r[5];
        id = r[6] << 8 | r[7];
        if (group > 1 || id >= 0xFF) {
            continue;
        }
        /* everything reachable from a load of this picture */
        memset(reach, 0, sizeof(reach));
        for (q = 0; q < (int)FKS_CMD_COUNT; q++) {
            if (seen[q] && load_of(c, q, group, id)) {
                reach[q] = 1;
                queue[tail++] = q;
            }
        }
        while (head < tail) {
            int v = queue[head++], succ[12], calls[4], nc = 0, ret = 0, n, k;

            n = slot_succ(c, v, succ, calls, &nc, &ret);
            for (k = 0; k < nc; k++) {
                succ[n++] = calls[k];
            }
            if (c->sc.type[v] == REC_SKIP) {
                succ[n++] = v + 1;
                if (map_slot >= 0) {
                    succ[n++] = map_slot;
                }
            }
            for (k = 0; k < n; k++) {
                int w = succ[k];

                if (w >= 0 && w < (int)FKS_CMD_COUNT && !reach[w]) {
                    reach[w] = 1;
                    queue[tail++] = w;
                }
            }
            if (ret) {
                for (k = 0; k < ncs; k++) {
                    int w = call_site_next[k];

                    if (w < (int)FKS_CMD_COUNT && !reach[w]) {
                        reach[w] = 1;
                        queue[tail++] = w;
                    }
                }
            }
        }
        for (q = 0; q < (int)FKS_CMD_COUNT; q++) {
            const uint8_t* rq = c->lsc + FKS_SLOT_OFF(q);

            if (seen[q] && hub_reached(hubf, q) && c->sc.type[q] == REC_CMD && rq[1] == 22 && rq[5] == group && (rq[6] << 8 | rq[7]) == id) {
                done[q] = 1;
                if (!reach[q]) {
                    slot_msg(c, 1, q,
                             "dialogue face=%d: no load_picture id=%d kind=%s comes before it, so the window shows no portrait. Load it first, "
                             "then wait frames=0",
                             id, id, group == 0 ? "marshal" : "monster");
                }
            }
        }
    }
    /* a load followed by its dialogue with nothing in between that lets the load finish */
    for (s = 0; s < (int)FKS_CMD_COUNT; s++) {
        const uint8_t* r = c->lsc + FKS_SLOT_OFF(s);
        int v, steps;

        if (!seen[s] || c->sc.type[s] != REC_CMD || r[1] != 43) {
            continue;
        }
        v = s + 1;
        for (steps = 0; steps < 64 && v < (int)FKS_CMD_COUNT; steps++) {
            const uint8_t* rv = c->lsc + FKS_SLOT_OFF(v);
            int succ[4], n;

            if (c->sc.type[v] == REC_CMD && rv[1] == 22) {
                if (rv[5] == (r[4] == 0 ? 0 : 1) && (rv[6] << 8 | rv[7]) == (r[2] << 8 | r[3])) {
                    slot_msg(c, 1, v, "dialogue right after load_picture with nothing that waits in between: the portrait may not be loaded yet. "
                             "Put wait frames=0 after the load_picture");
                }
                break;
            }
            if (slot_waits(c, v)) {
                break;
            }
            n = slot_succ(c, v, succ, NULL, NULL, NULL);
            if (n != 1 || (c->sc.type[v] == REC_CMD && fks_op_by_code(rv[1])->flow == FLOW_COND)) {
                break;
            }
            v = succ[0];
        }
    }
}

/* ---- the whole check ---------------------------------------------------------------------------------------------------- */

int fks_check(const uint8_t* lsc, size_t size, const FksNames* names, int strict, const int* slot_line, FksDiag* d)
{
    FksCheckOpts o;

    memset(&o, 0, sizeof(o));
    o.strict = strict;
    return fks_check_ex(lsc, size, names, &o, slot_line, d);
}

int fks_check_ex(const uint8_t* lsc, size_t size, const FksNames* names, const FksCheckOpts* o, const int* slot_line, FksDiag* d)
{
    int strict = o != NULL ? o->strict : 0;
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
    c.o = o;
    c.names = names;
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
        if (n[0] != 0xFF && n[1] > 5) {
            fks_diag(d, 1, 0, "node %d: attitude %d: a base in play takes 0 to 5 (the base window's scale; a garrison's healing depends on it)", i,
                     n[1]);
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

        char what[32];

        snprintf(what, sizeof(what), "%s message %d", k < 3 ? "win" : "lose", k % 3 + 1);
        check_msg(&c, -1, what, m);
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
                if (op->f[k].ext != 0 && r[op->f[k].off] == FKS_MON_EXT && v[k] <= 0xFF && !(op->op == 36 && v[0] == 0)) {
                    /* 0xBA in the byte always means the extended form: the game reads the id from the halfword */
                    slot_msg(&c, 2, i,
                             "%s: 0xBA means the extended form (the id in bytes %d..%d, for ids above 255), and they hold 0x%04X; an id below 256 "
                             "goes in the byte (0xBA is no monster)",
                             op->f[k].name, op->f[k].ext, op->f[k].ext + 1, v[k]);
                    continue;
                }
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
    /* structure */
    if (map_slot >= 3) {
        /* (a story's end has no map part: its hub part plays the ending, which needs no fade) */
        check_hub_fade(&c, hubf);
        check_block_ends(&c, mapf);
    }
    check_wait_loops(&c, seen);
    check_portraits(&c, seen, hubf, map_slot);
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
