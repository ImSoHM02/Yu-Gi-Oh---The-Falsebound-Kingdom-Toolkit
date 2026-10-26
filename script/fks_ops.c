/*
 * fk_script: the opcode table. One row per opcode 12..65 of the mission script interpreters. The meaning of every argument comes
 * from the map interpreter (map_script_step, src/game/unit_800060C8.c: CB_066c(o) = byte, CW_066c(o) = u16, CS_066c(o) = s16 at command
 * offset o) and the hub's (hub_script_step, src/game/unit_8002D674.c); the byte offsets agree with port/src/script_layout.c, which
 * port/tools/check_script_layout.py re-derives from those functions. Display order is the table order, not the byte order.
 */
#include "fks.h"

#include <ctype.h>
#include <string.h>

#define SYM_END { -1, NULL }

static const FksSym S_NONE8[] = { { 0xFF, "none" }, SYM_END };

static const FksSym S_KEEP16[] = { { 0xFFFF, "keep" }, SYM_END };
static const FksSym S_NOMARSHAL[] = { { 0x39, "none" }, { 0xFF, "none" }, SYM_END };
static const FksSym S_ANY8[] = { { 0xFF, "any" }, SYM_END };
static const FksSym S_SIDE[] = { { 0, "player" }, { 1, "enemy" }, { 2, "base" }, SYM_END };
static const FksSym S_FADE[] = { { 0, "out" }, { 1, "in" }, SYM_END };
static const FksSym S_WINDOW[] = { { 3, "clear" }, SYM_END };
static const FksSym S_PORTRAIT[] = { { 0, "marshal" }, { 1, "monster" }, SYM_END };
static const FksSym S_MM[] = { { 0, "marshal" }, { 1, "monster" }, SYM_END };
static const FksSym S_GIVE[] = { { 0, "monster" }, { 1, "skill" }, { 2, "start_unit" }, SYM_END };
static const FksSym S_WINDOWS[] = { { 0, "open" }, { 1, "close" }, SYM_END };
static const FksSym S_PLACE[] = { { 0, "base" }, { 1, "map" }, SYM_END };
static const FksSym S_ARENA[] = { { 0xFF, "terrain" }, SYM_END };
static const FksSym S_DAYANY[] = { { 0xF, "any" }, SYM_END };
static const FksSym S_RESULT[] = { { 0, "lost" }, { 1, "won" }, SYM_END };


#define B(n, o, sem, syms, doc) { n, o, 1, 0, SEM_##sem, ROLE_NONE, syms, doc }
#define W(n, o, sem, syms, doc) { n, o, 2, 0, SEM_##sem, ROLE_NONE, syms, doc }
#define SW(n, o, sem, syms, doc) { n, o, 2, 1, SEM_##sem, ROLE_NONE, syms, doc }
#define JUMP(o) { "target", o, 2, 0, SEM_TARGET, ROLE_JUMP, NULL, "where the script continues (a jump, nothing is pushed)" }
#define TAKEN(o) { "taken", o, 2, 0, SEM_TARGET, ROLE_TAKEN, NULL, "called when the test is true (next = carry on, return = pop the call stack)" }
#define NOT_TAKEN(o) { "not_taken", o, 2, 0, SEM_TARGET, ROLE_NOT_TAKEN, NULL, "called when the test is false (next = carry on, return = pop the call stack)" }

#define WIN(o) { "win", o, 2, 0, SEM_TARGET, ROLE_TAKEN, NULL, "called when the player wins the battle (next = carry on, return = pop the call stack)" }
#define LOSE(o) { "lose", o, 2, 0, SEM_TARGET, ROLE_NOT_TAKEN, NULL, "called when the player does not win (loses or draws)" }
static FksOp ops[] = {
    { 12, FLOW_NEXT, 1, 1, 0, "event", "play event script (cut-scene) number group*10000 + number, wait until it ends",
      { W("group", 2, NUM, NULL, "event script category"), W("number", 4, NUM, NULL, "number within the category") } },
    { 13, FLOW_NEXT, 1, 1, 0, "fade_black", "fade the screen to black (dir out) or back (dir in) in `frames` frames; waits",
      { B("dir", 2, NUM, S_FADE, "0 = fade out to black, 1 = fade back in"), B("frames", 3, FRAMES, NULL, "duration; the step is 128 / frames, so 0 is a division by zero") } },
    { 14, FLOW_NEXT, 1, 1, 0, "fade_white", "the same fade to white",
      { B("dir", 2, NUM, S_FADE, "0 = fade out to white, 1 = fade back in"), B("frames", 3, FRAMES, NULL, "duration; 0 is a division by zero") } },
    { 15, FLOW_NEXT, 0, 1, 0, "nop15", "does nothing", { { NULL } } },
    { 16, FLOW_NEXT, 0, 1, 0, "nop16", "does nothing", { { NULL } } },
    { 17, FLOW_NEXT, 0, 1, 0, "nop17", "does nothing", { { NULL } } },
    { 18, FLOW_NEXT, 0, 1, 0, "set_flag_random", "flag = random number from 0 to max",
      { B("flag", 2, FLAG, NULL, "script flag 0..15"), B("max", 3, NUM, NULL, "inclusive upper bound") } },
    { 19, FLOW_NEXT, 0, 1, 0, "clock_back", "set the mission clock back by day/hour/minute; the end time stays where it is, so the time limit gauge gains that much",
      { B("day", 2, NUM, NULL, ""), B("hour", 3, NUM, NULL, ""), B("minute", 4, NUM, NULL, "") } },
    { 20, FLOW_NEXT, 0, 1, 0, "damage_unit", "reduce the HP of the three monsters of a unit by a percentage of their maximum (never below 1); no script on the disc uses it",
      { B("side", 2, SIDE, S_SIDE, "army slot's side"), B("unit", 3, UNIT, NULL, "army slot index"), B("percent", 4, PERCENT, NULL, "") } },
    { 21, FLOW_NEXT, 0, 1, 0, "damage_base", "reduce the HP of every unit garrisoned in a base by a percentage of its maximum (never below 1)",
      { B("base", 2, BASE, NULL, ""), B("percent", 3, PERCENT, NULL, "") } },
    { 22, FLOW_NEXT, 1, 1, 0, "dialogue", "show message `msg` in dialogue window `slot` with a portrait and wait until the window is done",
      { W("msg", 2, MSG, S_KEEP16, "text bank message id; keep (0xFFFF) continues the text already open"),
        B("slot", 4, NUM, S_WINDOW, "dialogue window 0..2; 3 or more clears all windows"),
        B("kind", 5, NUM, S_PORTRAIT, "portrait group: 0 marshal, 1 monster (any other value is an uninitialised read in the game)"),
        W("face", 6, NUM, NULL, "portrait: marshal or monster id by `kind`; 0xFF or more = no portrait") } },
    { 23, FLOW_NEXT, 0, 1, 0, "camera_base", "move the map camera to a base in `frames` frames; waits",
      { B("base", 8, BASE, NULL, ""), B("frames", 9, FRAMES, NULL, "") } },
    { 24, FLOW_NEXT, 0, 1, 0, "camera_point", "move the map camera to a point in `frames` frames; waits",
      { SW("x", 2, COORD, NULL, ""), SW("y", 4, COORD, NULL, ""), SW("z", 6, COORD, NULL, ""), B("frames", 14, FRAMES, NULL, "") } },
    { 25, FLOW_NEXT, 1, 1, 0, "wait", "wait `frames` frames (30 per second); 0 waits until the loader is idle",
      { W("frames", 2, FRAMES, NULL, "") } },
    { 26, FLOW_NEXT, 0, 1, 0, "popup", "open a popup and wait until the player closes it (mode 0: the briefing with the win and lose conditions of the file's header)",
      { W("mode", 2, NUM, NULL, "0 = mission briefing, other = reward page") } },
    { 27, FLOW_GOTO, 1, 1, 0, "goto", "continue at another command (nothing is pushed)", { JUMP(2) } },
    { 28, FLOW_NEXT, 1, 1, 0, "set_flag", "script flag = value",
      { B("flag", 2, FLAG, NULL, "script flag 0..15"), B("value", 3, NUM, NULL, "") } },
    { 29, FLOW_NEXT, 0, 1, 0, "set_facilities", "set the two facility slots of a base (value 0..6 gives facility kind value+1, anything above 6 clears the slot)",
      { B("base", 2, BASE, NULL, ""), B("a", 3, NUM, NULL, "first slot"), B("b", 4, NUM, NULL, "second slot") } },
    { 30, FLOW_RETURN, 1, 1, 0, "return", "go back to the command after the call that brought the script here (pops one level of the call stack)", { { NULL } } },
    { 31, FLOW_RETURN_ALL, 1, 1, 0, "return_all", "go back to the command after the outermost call (the whole call stack is dropped)", { { NULL } } },
    { 32, FLOW_COND, 0, 1, 0, "battle_marshal", "start a battle when the player's unit led by `marshal` is met by the enemy unit; afterwards `win` or `lose` is called",
      { B("marshal", 3, MARSHAL, NULL, "player marshal id"), B("enemy", 5, UNIT, NULL, "enemy unit index"),
        WIN(6), LOSE(8) } },
    { 33, FLOW_COND, 0, 1, 0, "battle_point", "start a battle when a player unit comes within `radius` of a point (enemy unit placed there); afterwards `win` or `lose` is called",
      { SW("x", 2, COORD, NULL, ""), SW("z", 4, COORD, NULL, ""), W("radius", 6, NUM, NULL, "reach added to the unit's own radius"),
        B("enemy", 10, UNIT, NULL, "enemy unit index"), B("arena", 11, NUM, S_ARENA, "battle arena; 0xFF takes it from the terrain"),
        WIN(12), LOSE(14) } },
    { 34, FLOW_COND, 0, 1, 0, "battle_base", "start a battle at a base between the first unit garrisoned there and the enemy unit; afterwards `win` or `lose` is called",
      { B("base", 2, BASE, NULL, ""), B("enemy", 4, UNIT, NULL, "enemy unit index"),
        WIN(6), LOSE(8) } },
    { 35, FLOW_NEXT, 1, 1, 0, "give", "give the player something: a monster (created at `level`), a skill card, or the story's start unit number `id`",
      { B("mode", 4, NUM, S_GIVE, "0 monster, 1 skill card, 2 start unit"), W("id", 2, NUM, NULL, "monster id, skill id or start unit index by mode"),
        B("level", 5, NUM, NULL, "monster level (mode 0)"), B("popup", 6, NUM, NULL, "nonzero shows the 'obtained' window (mode 0)") } },
    { 36, FLOW_NEXT, 1, 1, 0, "remove", "take a marshal out of the army (and lock it), or a monster out of every formation (and clear its owned flag)",
      { B("kind", 2, NUM, S_MM, "0 marshal, other monster"), B("id", 3, NUM, NULL, "marshal or monster id") } },
    { 37, FLOW_NEXT, 1, 1, 0, "icon_show", "show location icon `icon` on the hub's story map", { B("icon", 2, NUM, NULL, "0..19") } },
    { 38, FLOW_NEXT, 1, 1, 0, "icon_hide", "hide location icon `icon` on the hub's story map", { B("icon", 2, NUM, NULL, "0..19") } },
    { 39, FLOW_END, 0, 1, 0, "end_mission", "end the mission: lost (result 0) or won (gold and up to three skill cards from the header, then back to the hub)",
      { B("result", 2, NUM, S_RESULT, "0 lost, nonzero won") } },
    { 40, FLOW_NEXT, 1, 1, 0, "map_windows", "close (nonzero) or open (0) the map scene's windows and gauges; close before a dialogue, open after it",
      { B("mode", 2, NUM, S_WINDOWS, "nonzero closes the windows, 0 opens them") } },
    { 41, FLOW_NEXT, 0, 2, 0, "enemy_squad", "an enemy unit appears: marshal and up to three monsters with levels and skill cards (spans two command slots)",
      { B("unit", 3, UNIT, NULL, "enemy unit index"), B("marshal", 5, MARSHAL, S_NOMARSHAL, "marshal id (0x39 = no marshal)"), B("marshal_level", 4, NUM, NULL, ""),
        B("mon0", 7, MONSTER, S_NONE8, "first monster (0xFF none)"), B("lv0", 6, NUM, NULL, "its level"),
        B("sk0a", 8, SKILL, S_NONE8, ""), B("sk0b", 9, SKILL, S_NONE8, ""), B("sk0c", 10, SKILL, S_NONE8, ""),
        B("mon1", 12, MONSTER, S_NONE8, "second monster"), B("lv1", 11, NUM, NULL, ""),
        B("sk1a", 13, SKILL, S_NONE8, ""), B("sk1b", 14, SKILL, S_NONE8, ""), B("sk1c", 15, SKILL, S_NONE8, ""),
        B("mon2", 17, MONSTER, S_NONE8, "third monster"), B("lv2", 16, NUM, NULL, "(first byte of the second slot)"),
        B("sk2a", 18, SKILL, S_NONE8, ""), B("sk2b", 19, SKILL, S_NONE8, ""), B("sk2c", 20, SKILL, S_NONE8, "") } },
    { 42, FLOW_NEXT, 0, 1, 0, "unit_from_formation", "a player unit appears from formation `formation` of `side` (the formation's marshal and monsters)",
      { B("side", 2, SIDE, S_SIDE, "formation list (0 = the player's)"), B("unit", 3, UNIT, NULL, "map unit index"), B("formation", 4, NUM, NULL, "formation index 0..9") } },
    { 43, FLOW_NEXT, 1, 1, 0, "load_model", "load the model of a marshal or monster so that it can be shown",
      { B("kind", 4, NUM, S_MM, "0 marshal, other monster"), W("id", 2, NUM, NULL, "marshal or monster id") } },
    { 44, FLOW_NEXT, 0, 1, 0, "unit_on", "switch a map unit on (counts it)", { B("side", 2, SIDE, S_SIDE, ""), B("unit", 3, UNIT, NULL, "") } },
    { 45, FLOW_NEXT, 0, 1, 0, "unit_place", "put a unit into a base, or onto the map at a point heading for another unit",
      { B("side", 2, SIDE, S_SIDE, ""), B("unit", 3, UNIT, NULL, ""), B("mode", 4, NUM, S_PLACE, "0 into `base`, other onto the map at x,z"),
        B("base", 5, BASE, NULL, "mode 0"), SW("x", 6, COORD, NULL, "mode 1"), SW("z", 8, COORD, NULL, "mode 1"),
        B("target_side", 10, SIDE, S_SIDE, "mode 1: unit it walks towards"), B("target_unit", 11, UNIT, NULL, "") } },
    { 46, FLOW_NEXT, 0, 1, 0, "unit_remove", "remove a map unit", { B("side", 2, SIDE, S_SIDE, ""), B("unit", 3, UNIT, NULL, "") } },
    { 47, FLOW_NEXT, 0, 1, 0, "enemy_ai", "set the computer behaviour of an enemy unit",
      { B("unit", 2, UNIT, NULL, "enemy unit index"), B("kind", 3, NUM, NULL, "behaviour kind"), B("state", 4, NUM, NULL, "0 = walking to a base, else chasing a unit"), B("target", 5, NUM, NULL, "base or unit index") } },
    { 48, FLOW_COND, 0, 1, 0, "if_midnight", "test: the mission clock reads exactly 00:00:00", { TAKEN(2), NOT_TAKEN(4) } },
    { 49, FLOW_COND, 0, 1, 0, "if_time_up", "test: the clock reads exactly the end time of the header (the time limit is up)", { TAKEN(2), NOT_TAKEN(4) } },
    { 50, FLOW_COND, 0, 1, 0, "if_base_owner", "test: the base belongs to `owner`",
      { B("base", 2, BASE, NULL, ""), B("owner", 3, SIDE, S_SIDE, "0 player, 1 enemy, 2 third party"), TAKEN(4), NOT_TAKEN(6) } },
    { 51, FLOW_COND, 0, 1, 0, "if_battle_at_base", "test: a battle is running at this base", { B("base", 6, BASE, NULL, ""), TAKEN(2), NOT_TAKEN(4) } },
    { 52, FLOW_COND, 0, 1, 0, "if_flag", "test: script flag equals value",
      { B("flag", 2, FLAG, NULL, ""), B("value", 3, NUM, NULL, ""), TAKEN(4), NOT_TAKEN(6) } },
    { 53, FLOW_COND, 0, 1, 0, "if_battle_between", "test: the battle that just started is between this player marshal and this enemy unit (any = 0xFF matches all)",
      { B("marshal", 3, MARSHAL, S_ANY8, ""), B("enemy", 5, UNIT, S_ANY8, ""), TAKEN(6), NOT_TAKEN(8) } },
    { 54, FLOW_COND, 0, 1, 0, "if_unit_near", "test: a unit of `side` (led by `marshal`, or any) is within `radius` of a point",
      { SW("x", 2, COORD, NULL, ""), SW("z", 4, COORD, NULL, ""), W("radius", 6, NUM, NULL, ""), B("side", 8, SIDE, S_SIDE, ""),
        B("marshal", 9, MARSHAL, S_ANY8, ""), TAKEN(10), NOT_TAKEN(12) } },
    { 55, FLOW_COND, 0, 1, 0, "if_garrison", "test: the base belongs to `owner` and has unit `unit` in its garrison",
      { B("owner", 2, SIDE, S_SIDE, ""), B("unit", 3, UNIT, NULL, ""), B("base", 4, BASE, NULL, ""), TAKEN(6), NOT_TAKEN(8) } },
    { 56, FLOW_COND, 0, 1, 0, "if_base_count", "test: `side` owns exactly `count` bases",
      { B("side", 2, SIDE, S_SIDE, "0 player, 1 enemy, 2 third party"), B("count", 3, NUM, NULL, ""), TAKEN(4), NOT_TAKEN(6) } },
    { 57, FLOW_COND, 0, 1, 0, "if_clock", "test: the clock reads exactly day/hour/minute (day 15 = any day)",
      { B("day", 2, NUM, S_DAYANY, ""), B("hour", 3, NUM, NULL, ""), B("minute", 4, NUM, NULL, ""), TAKEN(6), NOT_TAKEN(8) } },
    { 58, FLOW_COND, 0, 1, 0, "if_marshal_owned", "test: the player has this marshal unlocked",
      { B("marshal", 2, MARSHAL, NULL, ""), TAKEN(4), NOT_TAKEN(6) } },
    { 59, FLOW_COND, 0, 1, 0, "if_monster_owned", "test: the player owns this monster", { W("monster", 2, MONSTER, NULL, ""), TAKEN(4), NOT_TAKEN(6) } },
    { 60, FLOW_COND, 0, 1, 0, "if_unit_down", "test: map unit has been beaten (side 0: the unit of the player's army led by marshal `unit`; else unit index)",
      { B("side", 2, SIDE, S_SIDE, ""), B("unit", 3, NUM, NULL, "unit index, or the marshal id when side is 0"), TAKEN(4), NOT_TAKEN(6) } },
    { 61, FLOW_COND, 0, 1, 0, "if_marshal_has", "test: a unit of the player's army led by `marshal` contains `monster`. Misbehaves unless taken is a call and not_taken is next (SCRIPTS.md, conditions that misbehave)",
      { W("marshal", 2, MARSHAL, NULL, ""), W("monster", 4, MONSTER, NULL, ""), TAKEN(6), NOT_TAKEN(8) } },
    { 62, FLOW_COND, 0, 1, 0, "if_map_bit", "test: bit 11 of the map's state word (set by the game itself); clears it when true", { TAKEN(2), NOT_TAKEN(4) } },
    { 63, FLOW_COND, 0, 1, 0, "if_story_cleared", "test: at least one story (Yugi, Seto or Joey) has been completed on this save, so this is a later playthrough. Note the byte order: not_taken is stored first",
      { TAKEN(4), NOT_TAKEN(2) } },
    { 64, FLOW_NEXT, 1, 1, 0, "sound", "play sound number `id` (the sound driver ids, for example 0x1037 is the victory jingle)", { W("id", 2, HEX, NULL, "sound id") } },
    { 65, FLOW_NEXT, 0, 1, 0, "copy_hp", "copy the HP of the three monsters of one unit to another (capped at their maximum)",
      { B("from_side", 2, SIDE, S_SIDE, ""), B("from_unit", 3, UNIT, NULL, ""), B("to_side", 4, SIDE, S_SIDE, ""), B("to_unit", 5, UNIT, NULL, "") } },
};

static int ops_ready;
static const FksOp* by_code[256];

static void ops_init(void)
{
    size_t i;
    int k;

    if (ops_ready) {
        return;
    }
    for (i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
        for (k = 0; k < FKS_MAX_FIELDS && ops[i].f[k].name != NULL; k++) {
        }
        ops[i].nf = (uint8_t)k;
        by_code[ops[i].op] = &ops[i];
    }
    ops_ready = 1;
}

const FksOp* fks_op_by_code(int op)
{
    ops_init();
    return op >= 0 && op < 256 ? by_code[op] : NULL;
}

int fks_op_count(void)
{
    return (int)(sizeof(ops) / sizeof(ops[0]));
}

const FksOp* fks_op_at(int i)
{
    ops_init();
    return i >= 0 && i < fks_op_count() ? &ops[i] : NULL;
}

static int ieq(const char* a, const char* b)
{
    for (; *a && *b; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
    }
    return *a == *b;
}

const FksOp* fks_op_by_name(const char* name)
{
    int i;

    ops_init();
    for (i = 0; i < fks_op_count(); i++) {
        if (ieq(ops[i].name, name)) {
            return &ops[i];
        }
    }
    return NULL;
}

int fks_field_get(const FksField* f, const uint8_t* rec)
{
    if (f->width == 1) {
        return rec[f->off];
    }
    {
        int v = rec[f->off] << 8 | rec[f->off + 1];

        return f->sgn ? (int)(int16_t)v : v;
    }
}

void fks_field_put(const FksField* f, uint8_t* rec, int value)
{
    if (f->width == 1) {
        rec[f->off] = (uint8_t)value;
    } else {
        rec[f->off] = (uint8_t)(value >> 8);
        rec[f->off + 1] = (uint8_t)value;
    }
}

uint32_t fks_op_used_mask(const FksOp* op)
{
    uint32_t m = 3; /* kind and opcode bytes */
    int k;

    for (k = 0; k < op->nf; k++) {
        const FksField* f = &op->f[k];

        m |= 1u << f->off;
        if (f->width == 2) {
            m |= 1u << (f->off + 1);
        }
    }
    return m;
}

const char* fks_sym_name(const FksSym* s, int value)
{
    for (; s != NULL && s->name != NULL; s++) {
        if (s->value == value) {
            return s->name;
        }
    }
    return NULL;
}

int fks_sym_find(const FksSym* s, const char* name, int* value)
{
    for (; s != NULL && s->name != NULL; s++) {
        if (ieq(s->name, name)) {
            *value = s->value;
            return 1;
        }
    }
    return 0;
}
