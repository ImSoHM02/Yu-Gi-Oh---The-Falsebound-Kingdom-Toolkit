/*
 * fk_script: the opcode table. One row per opcode 12..65 of the mission script interpreters. The meaning of every argument comes
 * from the map interpreter (map_script_step, src/game/map.c: CB_066c(o) = byte, CW_066c(o) = u16, CS_066c(o) = s16 at command
 * offset o) and the hub's (hub_script_step, src/game/hub.c); the byte offsets agree with port/src/script_layout.c, which
 * port/tools/check_script_layout.py re-derives from those functions. Display order is the table order, not the byte order.
 * The descriptions follow the handbook's command reference (docs/game-engine.md 3.3, audited 2026-10-28/29).
 */
#include "fks.h"

#include <ctype.h>
#include <string.h>

#define SYM_END { -1, NULL }

static const FksSym S_NONE8[] = { { 0xFF, "none" }, SYM_END };

/* "keep" was this tool's first name for 0xFFFF; the assembler still takes it (fks_asm.c) */
static const FksSym S_NONE16[] = { { 0xFFFF, "none" }, SYM_END };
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
static const FksSym S_FIELD[] = { { 0xFF, "field" }, SYM_END };
static const FksSym S_BRIEF[] = { { 0, "conditions" }, { 1, "results" }, SYM_END };


#define B(n, o, sem, syms, doc) { n, o, 1, 0, SEM_##sem, ROLE_NONE, syms, doc, NULL }
#define BA(n, o, sem, syms, doc, alias) { n, o, 1, 0, SEM_##sem, ROLE_NONE, syms, doc, alias }
#define BX(n, o, sem, syms, doc, ext) { n, o, 1, 0, SEM_##sem, ROLE_NONE, syms, doc, NULL, ext }
#define W(n, o, sem, syms, doc) { n, o, 2, 0, SEM_##sem, ROLE_NONE, syms, doc, NULL }
#define SW(n, o, sem, syms, doc) { n, o, 2, 1, SEM_##sem, ROLE_NONE, syms, doc, NULL }
#define JUMP(o) { "target", o, 2, 0, SEM_TARGET, ROLE_JUMP, NULL, "where the script continues (a jump, nothing is pushed)", NULL }
#define TAKEN(o) { "taken", o, 2, 0, SEM_TARGET, ROLE_TAKEN, NULL, "called when the test is true (next = carry on, return = pop the call stack)", NULL }
#define NOT_TAKEN(o) { "not_taken", o, 2, 0, SEM_TARGET, ROLE_NOT_TAKEN, NULL, "called when the test is false (next = carry on, return = pop the call stack)", NULL }

#define WIN(o) { "win", o, 2, 0, SEM_TARGET, ROLE_TAKEN, NULL, "called when the player wins the battle (next = carry on, return = pop the call stack)", NULL }
#define LOSE(o) { "lose", o, 2, 0, SEM_TARGET, ROLE_NOT_TAKEN, NULL, "called when the player does not win (loses or draws)", NULL }

#define NO FKS_HUB_NO
#define YES FKS_HUB_YES
#define ONLY FKS_HUB_ONLY

#define NOP_DOC "does nothing (the map steps over it; the story hub does not know it and waits there forever)"

static FksOp ops[] = {
    { 12, FLOW_NEXT, YES, 1, 0, "event",
      "play the cut-scene (event script) with the id group * 10000 + number and wait until it ends; afterwards the map puts its base models "
      "back. An id the game does not have starts nothing: the command then ends at once, or, inside a script scene (map_windows mode=close), "
      "waits for the scene's dialogue host, which may never end there (likely a hang)",
      { W("group", 2, NUM, NULL, "cut-scene category (the id's ten-thousands)"), W("number", 4, NUM, NULL, "number within the category") } },
    { 13, FLOW_NEXT, YES, 1, 0, "fade_black", "fade the screen to black (dir out) or back from black (dir in) and wait until the fade is done",
      { B("dir", 2, NUM, S_FADE, "0 = fade out to black, 1 = fade back in; any other value never ends (the script waits there forever)"),
        B("frames", 3, FRAMES, NULL, "duration: the screen changes by 128 / frames (whole numbers) each frame, so 0 divides by zero") } },
    { 14, FLOW_NEXT, YES, 1, 0, "fade_white", "the same fade with white",
      { B("dir", 2, NUM, S_FADE, "0 = fade out to white, 1 = fade back in; any other value never ends"),
        B("frames", 3, FRAMES, NULL, "duration; 0 divides by zero") } },
    { 15, FLOW_NEXT, NO, 1, 0, "nop15", NOP_DOC, { { NULL } } },
    { 16, FLOW_NEXT, NO, 1, 0, "nop16", NOP_DOC, { { NULL } } },
    { 17, FLOW_NEXT, NO, 1, 0, "nop17", NOP_DOC, { { NULL } } },
    { 18, FLOW_NEXT, NO, 1, 0, "set_flag_random", "flag = a random number from 0 to max (both included)",
      { B("flag", 2, FLAG, NULL, "script flag 0..15"), B("max", 3, NUM, NULL, "largest value (included)") } },
    { 19, FLOW_NEXT, NO, 1, 0, "clock_back",
      "set the mission clock back by days, hours and minutes (the seconds become 0); the end time stays where it is, so the time limit "
      "gains that much. Nothing stops the clock going below day 0",
      { B("day", 2, NUM, NULL, "days"), B("hour", 3, NUM, NULL, "hours"), B("minute", 4, NUM, NULL, "minutes") } },
    { 20, FLOW_NEXT, NO, 1, 0, "damage_unit",
      "each of the three monsters of an army slot loses `percent` of its maximum HP (rounded down), never below 1 HP (a monster at 0 HP is "
      "set to 1); no original script uses it",
      { B("side", 2, SIDE, S_SIDE, "0 player, 1 enemy"), B("unit", 3, UNIT, NULL, "army slot 0..7 (another value does nothing)"),
        B("percent", 4, PERCENT, NULL, "of the maximum HP") } },
    { 21, FLOW_NEXT, NO, 1, 0, "damage_base", "the same for every unit in a base's garrison: each monster loses `percent` of its maximum HP, never below 1",
      { B("base", 2, BASE, NULL, ""), B("percent", 3, PERCENT, NULL, "of the maximum HP") } },
    { 22, FLOW_NEXT, YES, 1, 0, "dialogue",
      "show message `msg` in a dialogue window with a portrait and wait until the player presses A (msg none: until the windows stop "
      "moving). It needs the dialogue host of a script scene (map_windows mode=close before it, mode=open after it); without one nothing "
      "is shown",
      { W("msg", 2, MSG, S_NONE16, "text bank message id; none (0xFFFF) = no text: the window's text fades out"),
        B("slot", 4, NUM, S_WINDOW, "dialogue window 0..2; any other value (clear = 3) empties all three windows"),
        B("kind", 5, NUM, S_PORTRAIT, "portrait group: 0 a marshal's portrait, 1 a monster's card picture (drawn narrower, in a frame); any other value is an uninitialised read in the game"),
        W("face", 6, NUM, NULL, "the marshal or monster id of a picture loaded with load_picture; 0xFF or more = no portrait") } },
    { 23, FLOW_NEXT, NO, 1, 0, "camera_base",
      "move the map camera's focus to a base in a straight line over `frames` frames and wait until it is there (0 frames: ends at once without moving)",
      { B("base", 8, BASE, NULL, ""), B("frames", 9, FRAMES, NULL, "") } },
    { 24, FLOW_NEXT, NO, 1, 0, "camera_point",
      "move the map camera's focus to a point in a straight line over `frames` frames and wait until it is there (0 frames: ends at once without moving)",
      { SW("x", 2, COORD, NULL, ""), SW("y", 4, COORD, NULL, "height"), SW("z", 6, COORD, NULL, ""), B("frames", 14, FRAMES, NULL, "") } },
    { 25, FLOW_NEXT, YES, 1, 0, "wait",
      "wait: the command takes `frames` + 1 frames (30 per second); frames=0 waits until every picture that is loading (load_picture) is loaded",
      { W("frames", 2, FRAMES, NULL, "") }, NULL, 1 },
    { 26, FLOW_NEXT, NO, 1, 0, "popup",
      "open the briefing window on a page and wait until the player closes it with A; A only reaches it inside a script scene "
      "(map_windows mode=close), so without one the script waits there forever",
      { W("mode", 2, NUM, S_BRIEF, "the page: 0 = the win and lose conditions of the header (.messages), 1 = the results page (gold and skill cards; end_mission shows it)") } },
    { 27, FLOW_GOTO, YES, 1, 0, "goto", "continue at another command (nothing is pushed)", { JUMP(2) } },
    { 28, FLOW_NEXT, YES, 1, 0, "set_flag", "script flag = value",
      { B("flag", 2, FLAG, NULL, "script flag 0..15"), B("value", 3, NUM, NULL, "") } },
    { 29, FLOW_NEXT, NO, 1, 0, "set_facilities",
      "set the two facility slots of a base: a value 0..6 builds facility kind value + 1 (1 Anti-Air Cannon, 2 Anti-Ground Cannon, "
      "3 Barricade, 4 Healer, 5 Watch Tower, 6 Trade Union, 7 Supply Unit), a value above 6 empties the slot; a new cannon gets a random reload time",
      { B("base", 2, BASE, NULL, ""), B("a", 3, NUM, NULL, "first slot: facility kind - 1, above 6 = empty"), B("b", 4, NUM, NULL, "second slot: the same") } },
    { 30, FLOW_RETURN, YES, 1, 0, "return",
      "go back to the command after the call that brought the script here (pops one level of the call stack); during a battle on the map "
      "that has run 90 frames or more it first waits until the battle is over",
      { { NULL } } },
    { 31, FLOW_RETURN_ALL, YES, 1, 0, "return_all",
      "go back to the command after the outermost call (the whole call stack is dropped); waits for a running battle as return does",
      { { NULL } } },
    { 32, FLOW_COND, NO, 1, 0, "battle_marshal",
      "start a battle at once between the player's unit led by `marshal` (the first one out on the map) and enemy unit `enemy`, which is "
      "moved to its starting place, wherever the two are; with no such unit nothing happens. While a battle on the map runs, the command "
      "waits for its result and calls `win` or `lose`",
      { B("marshal", 3, MARSHAL, NULL, "marshal id of the player's unit"), B("enemy", 5, UNIT, NULL, "enemy unit 0..7"),
        WIN(6), LOSE(8) } },
    { 33, FLOW_COND, NO, 1, 0, "battle_point",
      "start a battle when a player unit out on the map comes within `radius` (plus its own radius) of a point: enemy unit `enemy` is moved "
      "there and fights it; then `win` or `lose` is called as for battle_marshal",
      { SW("x", 2, COORD, NULL, ""), SW("z", 4, COORD, NULL, ""), W("radius", 6, NUM, NULL, "reach added to the unit's own radius"),
        B("enemy", 10, UNIT, NULL, "enemy unit 0..7"), B("arena", 11, ARENA, S_ARENA, "battle arena 0..18, or 19..49 when the mod defines that arena (or a mod it requires); terrain (0xFF) takes it from the ground under the player unit"),
        WIN(12), LOSE(14) } },
    { 34, FLOW_COND, NO, 1, 0, "battle_base",
      "start a battle at a base between the first unit of its garrison (taken as a player unit) and enemy unit `enemy`; the arena comes "
      "from the base's type. Then `win` or `lose` is called as for battle_marshal",
      { B("base", 2, BASE, NULL, ""), B("enemy", 4, UNIT, NULL, "enemy unit 0..7"),
        WIN(6), LOSE(8) } },
    { 35, FLOW_NEXT, YES, 1, 0, "give",
      "give the player a monster (built at `level`; a monster the player has already is built again: its level reset, its experience 0, "
      "its skill cards taken off), a skill card, or the story's start unit `id` (its marshal unlocked, its monsters owned)",
      { B("mode", 4, NUM, S_GIVE, "0 monster, 1 skill card, any other value the start unit"), W("id", 2, NUM, NULL, "monster id, skill card id or start unit 0..9 by mode"),
        B("level", 5, NUM, NULL, "monster level (mode 0)"),
        B("popup", 6, NUM, NULL, "nonzero: show the 'has joined your army' window and wait until it is closed (mode 0; the story hub never shows it)") } },
    { 36, FLOW_NEXT, YES, 1, 0, "remove",
      "take a marshal slot out of the army (it leaves the map's army and is locked; its formation stays), or take a monster out of all ten "
      "formations (it is no longer owned; it stays seen)",
      { B("kind", 2, NUM, S_MM, "0 a marshal slot, other a monster"), BX("id", 3, NUM, NULL, "marshal slot 0..9 of the current story (kind 0) or monster id (above 255: the byte holds 0xBA and the id "
                                    "is the halfword at bytes 4..5)", 4) } },
    { 37, FLOW_NEXT, ONLY, 1, 0, "icon_show", "show location icon `icon` on the story hub's map (the map scene does not know this command and waits there forever)",
      { B("icon", 2, NUM, NULL, "0..19") } },
    { 38, FLOW_NEXT, ONLY, 1, 0, "icon_hide", "hide location icon `icon` on the story hub's map (story hub only, as icon_show)", { B("icon", 2, NUM, NULL, "0..19") } },
    { 39, FLOW_END, NO, 1, 0, "end_mission",
      "end the mission. Lost (result 0): back to the story hub, to play the same mission again. Won: the fanfare, the win gold (.node 7 "
      "reward, less a tenth of the summed rating of the player's monsters, never below 0) and the header's three skill cards, the results "
      "window, and on to the next mission when the player presses A",
      { B("result", 2, NUM, S_RESULT, "0 lost, nonzero won") } },
    { 40, FLOW_NEXT, YES, 1, 0, "map_windows",
      "start (close) or end (open) a script scene: close hides the map's play windows, takes the input away from play and starts the "
      "dialogue host that `dialogue` needs; open brings the windows back and stops the host. Bracket dialogues and the briefing popup with it",
      { B("mode", 2, NUM, S_WINDOWS, "close (nonzero) starts the scene, open (0) ends it") } },
    { 41, FLOW_NEXT, NO, 2, 0, "enemy_squad",
      "build enemy unit `unit` from the command: a marshal and up to three monsters with their levels and skill cards, and load its "
      "pictures and its first monster's model (the command waits for the loads). The unit stays off the map until unit_on and unit_place. "
      "The levels are used as written (no bonus for cleared stories). Spans two command slots",
      { B("unit", 3, UNIT, NULL, "enemy unit (formation and army slot) 0..7"), B("marshal", 5, MARSHAL, S_NOMARSHAL, "marshal id (0x39 = no marshal)"), B("marshal_level", 4, NUM, NULL, ""),
        BX("mon0", 7, MONSTER, S_NONE8, "first monster (0xFF none; above 255: the byte holds 0xBA and the id is the halfword at bytes 22..23)", 22), B("lv0", 6, NUM, NULL, "its level"),
        B("sk0a", 8, SKILL, S_NONE8, ""), B("sk0b", 9, SKILL, S_NONE8, ""), B("sk0c", 10, SKILL, S_NONE8, ""),
        BX("mon1", 12, MONSTER, S_NONE8, "second monster (above 255: the halfword at bytes 24..25)", 24), B("lv1", 11, NUM, NULL, ""),
        B("sk1a", 13, SKILL, S_NONE8, ""), B("sk1b", 14, SKILL, S_NONE8, ""), B("sk1c", 15, SKILL, S_NONE8, ""),
        BX("mon2", 17, MONSTER, S_NONE8, "third monster (above 255: the halfword at bytes 26..27)", 26), B("lv2", 16, NUM, NULL, "(first byte of the second slot)"),
        B("sk2a", 18, SKILL, S_NONE8, ""), B("sk2b", 19, SKILL, S_NONE8, ""), B("sk2c", 20, SKILL, S_NONE8, "") } },
    { 42, FLOW_NEXT, NO, 1, 0, "unit_from_formation",
      "a player unit from a start unit: the story's start unit `formation` is given first (that formation set up, its marshal unlocked), "
      "then player unit `unit` is built from it and its pictures and model loaded (the command waits for the loads). The unit stays off "
      "the map until unit_on and unit_place",
      { B("side", 2, SIDE, S_SIDE, "0 (the unit is always a player unit)"), B("unit", 3, UNIT, NULL, "player unit (army slot) 0..7"),
        B("formation", 4, NUM, NULL, "marshal slot 0..9 of the current story: the start unit and the formation") } },
    { 43, FLOW_NEXT, YES, 1, 0, "load_picture",
      "load the picture a dialogue portrait shows: the marshal's portrait (kind 0) or the monster's card picture (another kind). Pictures "
      "only, no model; the command does not wait, so follow it with `wait frames=0`",
      { B("kind", 4, NUM, S_MM, "0 marshal portrait, other monster picture"), W("id", 2, NUM, NULL, "marshal or monster id") }, "load_model" },
    { 44, FLOW_NEXT, NO, 1, 0, "unit_on",
      "switch a unit on and count it for its side; switch the units of a side on in index order (the game's loops over units stop at the count)",
      { B("side", 2, SIDE, S_SIDE, "0 player, other enemy"), B("unit", 3, UNIT, NULL, "") } },
    { 45, FLOW_NEXT, NO, 1, 0, "unit_place",
      "put a unit into a base (mode base: garrisoned and hidden), or onto the map at x,z walking to where another unit or a base is now "
      "(mode map). Its ground ring takes the colour of `side` (0 green, 1 red, 2 orange)",
      { B("side", 2, SIDE, S_SIDE, "0 player, 1 enemy"), B("unit", 3, UNIT, NULL, ""), B("mode", 4, NUM, S_PLACE, "0 into `base`, other onto the map at x,z"),
        B("base", 5, BASE, NULL, "mode base"), SW("x", 6, COORD, NULL, "mode map"), SW("z", 8, COORD, NULL, "mode map"),
        B("target_side", 10, SIDE, S_SIDE, "mode map: what it walks to: 0 a player unit, 1 an enemy unit, 2 a base"), B("target_unit", 11, UNIT, NULL, "its index") } },
    { 46, FLOW_NEXT, NO, 1, 0, "unit_remove", "remove a unit: it is cleared, its model hidden, and it no longer counts for its side",
      { B("side", 2, SIDE, S_SIDE, ""), B("unit", 3, UNIT, NULL, "") } },
    { 47, FLOW_NEXT, NO, 1, 0, "enemy_ai", "set how the computer moves an enemy unit",
      { B("unit", 2, UNIT, NULL, "enemy unit index"),
        B("kind", 3, NUM, NULL, "0 go to base `target` (with state nonzero: stand still), 1 attack the nearest player base or unit, 2 go to base "
                                "`target`, then to the nearest player base once `target` belongs to the third party, or chase a player unit"),
        B("state", 4, NUM, NULL, "0 aim at bases, other at player units"), B("target", 5, NUM, NULL, "base index (state 0) or player unit index") } },
    { 48, FLOW_COND, NO, 1, 0, "if_midnight", "test: the mission clock reads exactly 00:00 (any day)", { TAKEN(2), NOT_TAKEN(4) } },
    { 49, FLOW_COND, NO, 1, 0, "if_time_up", "test: the clock's day, hour and minute are the end time of the header (the time limit is up)", { TAKEN(2), NOT_TAKEN(4) } },
    { 50, FLOW_COND, NO, 1, 0, "if_base_owner", "test: the base belongs to `owner`",
      { B("base", 2, BASE, NULL, ""), B("owner", 3, SIDE, S_SIDE, "0 player, 1 enemy, 2 third party"), TAKEN(4), NOT_TAKEN(6) } },
    { 51, FLOW_COND, NO, 1, 0, "if_battle_at_base",
      "test: a battle on the map is running at this base; a true test's block holds the battle until it returns",
      { B("base", 6, BASE, S_FIELD, "base 0..7; field (0xFF) = a battle away from the bases"), TAKEN(2), NOT_TAKEN(4) } },
    { 52, FLOW_COND, NO, 1, 0, "if_flag", "test: script flag equals value",
      { B("flag", 2, FLAG, NULL, ""), B("value", 3, NUM, NULL, ""), TAKEN(4), NOT_TAKEN(6) } },
    { 53, FLOW_COND, NO, 1, 0, "if_battle_between",
      "test: a battle on the map is running between the player's unit led by `marshal` and enemy unit `enemy` (any = 0xFF matches all); "
      "a true test's block holds the battle until it returns",
      { B("marshal", 3, MARSHAL, S_ANY8, ""), B("enemy", 5, UNIT, S_ANY8, ""), TAKEN(6), NOT_TAKEN(8) } },
    { 54, FLOW_COND, NO, 1, 0, "if_unit_near",
      "test: a unit of `side` (led by `marshal`, or any) out on the map is within `radius` (plus its own radius) of a point; all 8 units of "
      "the side are tested",
      { SW("x", 2, COORD, NULL, ""), SW("z", 4, COORD, NULL, ""), W("radius", 6, NUM, NULL, ""), B("side", 8, SIDE, S_SIDE, "0 player, 1 enemy"),
        B("marshal", 9, MARSHAL, S_ANY8, ""), TAKEN(10), NOT_TAKEN(12) } },
    { 55, FLOW_COND, NO, 1, 0, "if_garrison", "test: the base belongs to `owner` and has unit `unit` in its garrison",
      { B("owner", 2, SIDE, S_SIDE, ""), B("unit", 3, UNIT, NULL, ""), B("base", 4, BASE, NULL, ""), TAKEN(6), NOT_TAKEN(8) } },
    { 56, FLOW_COND, NO, 1, 0, "if_base_count", "test: `side` owns exactly `count` bases",
      { B("side", 2, SIDE, S_SIDE, "0 player, 1 enemy, 2 third party"), B("count", 3, NUM, NULL, ""), TAKEN(4), NOT_TAKEN(6) } },
    { 57, FLOW_COND, NO, 1, 0, "if_clock", "test: the clock reads exactly day/hour/minute (day 15 = any day)",
      { B("day", 2, NUM, S_DAYANY, ""), B("hour", 3, NUM, NULL, ""), B("minute", 4, NUM, NULL, ""), TAKEN(6), NOT_TAKEN(8) } },
    { 58, FLOW_COND, NO, 1, 0, "if_marshal_owned",
      "test: the player's marshal slot `slot` of the current story (its start unit) is unlocked; a slot outside 0..9 counts as no",
      { BA("slot", 2, NUM, NULL, "marshal slot 0..9 (not a marshal id)", "marshal"), TAKEN(4), NOT_TAKEN(6) } },
    { 59, FLOW_COND, NO, 1, 0, "if_monster_owned", "test: the player owns this monster (an id without a roster entry counts as no)",
      { W("monster", 2, MONSTER, NULL, ""), TAKEN(4), NOT_TAKEN(6) } },
    { 60, FLOW_COND, NO, 1, 0, "if_unit_down", "test: a unit has been beaten (side 0: any of the player's units led by marshal `unit`; else enemy unit `unit`)",
      { B("side", 2, SIDE, S_SIDE, ""), B("unit", 3, NUM, NULL, "unit index, or the marshal id when side is 0"), TAKEN(4), NOT_TAKEN(6) } },
    { 61, FLOW_COND, NO, 1, 0, "if_marshal_has",
      "test: a unit of the player's army led by `marshal` has `monster` in its army slot. Misbehaves unless taken is a call and not_taken is next (SCRIPTS.md, conditions that misbehave)",
      { W("marshal", 2, MARSHAL, NULL, ""), W("monster", 4, MONSTER, NULL, ""), TAKEN(6), NOT_TAKEN(8) } },
    { 62, FLOW_COND, NO, 1, 0, "if_cannon_fired",
      "test: a cannon of an enemy-owned base has fired at a player unit since the last test (a true test clears it)",
      { TAKEN(2), NOT_TAKEN(4) }, "if_map_bit" },
    { 63, FLOW_COND, NO, 1, 0, "if_story_cleared",
      "test: at least one story (Yugi, Seto or Joey) has been completed on this save, so this is a later playthrough. Note the byte order: not_taken is stored first",
      { TAKEN(4), NOT_TAKEN(2) } },
    { 64, FLOW_NEXT, YES, 1, 0, "sound",
      "play sound `id` (a sound driver id: end_mission, for example, plays 0x1037, a 2-second fade of the map music, then the fanfare 0x8704 and 0x8705)",
      { W("id", 2, HEX, NULL, "sound id") } },
    { 65, FLOW_NEXT, NO, 1, 0, "copy_hp",
      "each of the three monsters of the destination unit gets the current HP of the monster in the same place of the source unit, capped "
      "at its own maximum; nothing happens when either unit has no army slot",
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

int fks_op_is_flow(const FksOp* op)
{
    return op != NULL && (op->flow != FLOW_NEXT || op->pause);
}

const FksOp* fks_op_by_name(const char* name)
{
    int i;

    ops_init();
    for (i = 0; i < fks_op_count(); i++) {
        if (ieq(ops[i].name, name) || (ops[i].alias != NULL && ieq(ops[i].alias, name))) {
            return &ops[i];
        }
    }
    return NULL;
}

int fks_field_get(const FksField* f, const uint8_t* rec)
{
    if (f->width == 1) {
        if (f->ext != 0 && rec[f->off] == FKS_MON_EXT) {
            return rec[f->ext] << 8 | rec[f->ext + 1];
        }
        return rec[f->off];
    }
    {
        int v = rec[f->off] << 8 | rec[f->off + 1];

        return f->sgn ? (int)(int16_t)v : v;
    }
}

void fks_field_put(const FksField* f, uint8_t* rec, int value)
{
    if (f->width == 1 && f->ext != 0 && value > 0xFF) {
        rec[f->off] = FKS_MON_EXT;
        rec[f->ext] = (uint8_t)(value >> 8);
        rec[f->ext + 1] = (uint8_t)value;
    } else if (f->width == 1) {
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

uint32_t fks_cmd_used_mask(const FksOp* op, const uint8_t* rec)
{
    uint32_t m = fks_op_used_mask(op);
    int k;

    for (k = 0; k < op->nf; k++) {
        const FksField* f = &op->f[k];

        if (f->ext != 0 && rec[f->off] == FKS_MON_EXT) {
            m |= 3u << f->ext;
        }
    }
    return m;
}

int fks_monster_reserved(int id)
{
    return id == 0xFF || id == 0x1B7 || id == 0x212 || id == 0x213;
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
