/*
 * New missions in the Scripts tab: a story's mission after its last one, for the mod-folder output only (the game on a disc has no
 * room for more missions). A new mission is a script written from a blank skeleton (never a copy of a game script), its entry in the
 * mission table (title, stage, teams, allowed and required units, the enemy army) and its own lines of text (message ids 0x4000 to
 * 0x7FFF). The pending list carries all three as one entry (isotool/fk_mod.h, fk_newmission_pack).
 */
#ifndef TK_NEW_MISSION_H
#define TK_NEW_MISSION_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fks.h"

namespace tk {

#define NM_DEF_SIZE 0x8E    /* a mission table entry: stage, teams, allowed, required, eight enemy units of 0x11 bytes */
#define NM_UNIT_SIZE 0x11
#define NM_KEY_MAX 47       /* a save key: 1 to 47 letters, digits, '_' and '-' */
#define NM_MAX_PER_STORY 16 /* the game reads up to 16 new missions a story */

struct NewMission {
    int story = 0;          /* 0 Yugi, 1 Seto (Kaiba), 2 Joey */
    int index = 0;          /* 0-based mission index in the story: the retail count + the new missions before it */
    std::string title;
    uint8_t def[NM_DEF_SIZE] = {}; /* the table entry as the game stores it (big-endian) */
    /* enemy monsters whose id is above 255 (new monsters): unit * 3 + slot -> id. The table's byte cannot hold them (it holds 0xFF);
     * the mod folder writes the id. Read and set them through nm_enemy_monster / nm_set_enemy_monster. */
    std::map<int, int> mon_wide;
    std::map<int, std::string> lines; /* the mission's own text: message id -> text (printable ASCII, \n line breaks) */
    std::string key;        /* what a save remembers the mission by (empty: the game uses "<mod folder>/<script path>") */
    struct Icon {
        int x = 320, y = 240, image = 1; /* on the 640 x 480 hub picture; image 1..19: a retail icon's picture */
    };
    std::map<int, Icon> icons; /* own hub location icons 20..31 (opcodes 37 and 38 with that number) */
    int enemy_sel = 0;      /* the Mission view's selected enemy unit */
    std::string start_text; /* opened from a mod folder: the script's text (else the skeleton is the start) */
};

/* A new mission read back from a mod folder (what the mod-folder output writes): data/mission.toml's [mission.<story>.<n>] sections
 * that name a `script`, the script, and data/text.toml's lines 0x4000-0x7FFF (each mission gets the ids its script names; the
 * others go to the first one). `lsc` is the script file's bytes. Returns false and the reason when the folder has none. */
struct NmLoaded {
    NewMission m;
    std::vector<uint8_t> lsc;
    std::string script_path;
};
bool nm_read_mod(const std::string& dir, std::vector<NmLoaded>& out, std::string& why);

/* The retail mission count of a story (22, 21, 10). */
int nm_retail_count(int story);
/* "y23" for Yugi's index 22. */
std::string nm_name(int story, int index);
/* The hero's marshal id (Yugi 55, Kaiba 27, Joey 1), from the story's start unit 0 when the names are known. */
int nm_hero(const FksNames* names, int story);
/* A blank table entry: stage 0, eight teams, every unit allowed, the hero's unit required, no enemy army. */
void nm_blank_def(uint8_t def[NM_DEF_SIZE]);
/* The blank skeleton in the script text format: the five sections the interpreters expect (two empty ones, the hub part, the map's
 * set-up, the main loop), one base each for the player (base 1) and the enemy (base 0), eight units in each, the four conditions
 * every mission has (the hero's unit beaten, the player's base lost and the time limit lose, taking the enemy's base wins) and their
 * blocks; and its lines: the win and loss conditions and a line for the hub, the win and the loss. */
std::string nm_skeleton(const NewMission& m, const FksNames* names);
void nm_skeleton_lines(NewMission& m);

/* Whether a line of text can go into the game (empty, longer than 250 characters, or a character outside printable ASCII); the reason. */
bool nm_line_ok(const std::string& text, std::string& why);
/* The next free message id of the mission (0x4000 up), or -1. */
int nm_next_id(const NewMission& m);

#define NM_ICON_FIRST 20
#define NM_ICON_LAST 31
/* Whether a key is one the game takes: 1 to 47 letters, digits, '_' and '-'. */
bool nm_key_ok(const std::string& key, std::string& why);

/* The table entry as TOML member lines (title, key, the own icons, stage, deploy_max, allowed, required, enemy.N.* of the units that
 * have a marshal). */
std::string nm_members_toml(const NewMission& m);
/* The lines as TOML [text] member lines ("0x4000 = \"...\""). */
std::string nm_lines_toml(const NewMission& m);
/* A hash of the entry and the lines (patch freshness). */
uint64_t nm_hash(const NewMission& m);

/* The Mission view: the table entry and the lines. Returns true when something changed (the caller marks the script changed).
 * `stage_note(stage)` names a stage for its menu; `used_by(id)` says how many script lines name a message id. */
bool nm_draw_entry(NewMission& m, const FksNames* names, float width, float height, const std::vector<std::string>& stage_names,
                   const std::vector<int>& line_uses, int* goto_line_of_id);

/* An enemy unit's monster (unit 0..7, slot 0..2): a roster monster 0..176, a new monster's id, or 0xFF for none. */
int nm_enemy_monster(const NewMission& m, int u, int k);
void nm_set_enemy_monster(NewMission& m, int u, int k, int id);
/* Whether a monster id can go into an enemy unit: 0..176, 255 (none) or a new monster's id (187..9999, not reserved); the reason. */
bool nm_monster_id_ok(int id, std::string& why);
/* The enemy monsters with a new monster's id that the names do not know (no fixed id in the New monsters tab), one line each. */
std::vector<std::string> nm_undefined_monsters(const NewMission& m, const FksNames* names);

/* Edits from test actions: "title=...", "stage=3", "deploy_max=6", "allowed=0x00FF", "required=0x0001", "enemy.0.marshal=20",
 * "enemy.0.monster.1.id=27"... Returns false and the reason when the key or the value is refused. */
bool nm_set_member(NewMission& m, const std::string& key, const std::string& value, std::string& why);

} // namespace tk

#endif
