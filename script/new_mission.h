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
#define NM_MAX_PER_STORY 16 /* the game reads up to 16 new missions a story */

struct NewMission {
    int story = 0;          /* 0 Yugi, 1 Seto (Kaiba), 2 Joey */
    int index = 0;          /* 0-based mission index in the story: the retail count + the new missions before it */
    std::string title;
    uint8_t def[NM_DEF_SIZE] = {}; /* the table entry as the game stores it (big-endian) */
    std::map<int, std::string> lines; /* the mission's own text: message id -> text (printable ASCII, \n line breaks) */
    int enemy_sel = 0;      /* the Mission view's selected enemy unit */
};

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

/* The table entry as TOML member lines (title, stage, deploy_max, allowed, required, enemy.N.* of the units that have a marshal). */
std::string nm_members_toml(const NewMission& m);
/* The lines as TOML [text] member lines ("0x4000 = \"...\""). */
std::string nm_lines_toml(const NewMission& m);
/* A hash of the entry and the lines (patch freshness). */
uint64_t nm_hash(const NewMission& m);

/* The Mission view: the table entry and the lines. Returns true when something changed (the caller marks the script changed).
 * `stage_note(stage)` names a stage for its menu; `used_by(id)` says how many script lines name a message id. */
bool nm_draw_entry(NewMission& m, const FksNames* names, float width, float height, const std::vector<std::string>& stage_names,
                   const std::vector<int>& line_uses, int* goto_line_of_id);

/* Edits from test actions: "title=...", "stage=3", "deploy_max=6", "allowed=0x00FF", "required=0x0001", "enemy.0.marshal=20",
 * "enemy.0.monster.1.id=27"... Returns false and the reason when the key or the value is refused. */
bool nm_set_member(NewMission& m, const std::string& key, const std::string& value, std::string& why);

} // namespace tk

#endif
