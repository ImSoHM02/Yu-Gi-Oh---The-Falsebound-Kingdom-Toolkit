/*
 * New monsters (the New monsters tab, monsters_tab.cpp): monsters added to the game without replacing one, for the mod-folder output
 * only (the game on a disc has no room in its monster tables). A new monster starts as a copy of a roster monster (its donor): every
 * member of the donor's monster record, its card number (so its model and picture), its eight texts, its sounds and its basic-attack
 * effect. The modder changes members and texts, and may give it a model and a picture of its own.
 *
 * In a mod folder (MANUAL "Making a mod"):
 *
 *     data/new_monsters.toml           [new_monster.<key>] donor = 6, the members and texts that differ from the donor's
 *     monsters/<key>/model.dat         its own model (a monster model archive, at most 512 KB), when it has one
 *     monsters/<key>/picture.tpl       its own card picture (a 96 x 96 texture of 4,672 bytes), when it has one
 *
 * The game gives the new monsters their ids when it loads the mods: first those with a fixed id, then the others at the lowest free id,
 * in load order. A script can name a new monster only by a fixed id. The id range is in one place (NMON_ID_FIRST, NMON_ID_LAST,
 * nmon_id_reserved): 187 to 9999 without the four reserved ids, 9,809 monsters.
 */
#ifndef TK_NEWMON_H
#define TK_NEWMON_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fkd.h"

namespace tk {

#define NMON_ID_FIRST 0xBB        /* the first id of a new monster (the retail table ends at 0xBA) */
#define NMON_ID_LAST 9999         /* the last one (the game's cap is 10,000 monsters) */
#define NMON_MAX (NMON_ID_LAST - NMON_ID_FIRST + 1 - 4) /* without the reserved ids */
#define NMON_ORDER_LAST 9999      /* book_order and alpha_order of a new monster: 0 to 9999 */
#define NMON_CARD_LAST 9998       /* card_number of a monster with its own model: 0 to 9998, unique (9999 is the blank card) */
/* 255 (the byte-wide "none" of the game's tables and scripts) and 439, 530, 531 (their ability-name text would be a description's):
 * the game never defines a monster at these ids. */
inline bool nmon_id_reserved(int id)
{
    return id == 0xFF || id == 439 || id == 530 || id == 531;
}
#define NMON_DONOR_LAST 0xB0      /* donors are roster monsters, 0 to 176 */
#define NMON_BASIC_EFFECT_LAST 186 /* basic-attack modules b000..b182 (183..186 hold none) */
#define NMON_MODEL_MAX 0x80000    /* a record of Model/MONSTER.MRG */
#define NMON_PICTURE_SIZE 0x1240  /* a record of Texture/PICTURE.MRG: a 96 x 96 CMPR texture */
#define NMON_PICTURE_SIDE 96
#define NMON_TEXT_MAX_CHARS 250   /* what the game takes for a text of a mod */
#define NMON_KEY_MAX 47

#define NMON_TOML_FILE "data/new_monsters.toml"

struct NmText {
    bool set = false;  /* false: the donor's text */
    std::string text;  /* the toolkit's text notation (DATA.md "The text") */
    bool wide = false;
};

struct NewMonster {
    std::string key;
    int id = 0;        /* 0 = automatic, else a fixed id NMON_ID_FIRST..NMON_ID_LAST, not reserved */
    int donor = 0;
    std::map<std::string, int32_t> vals; /* member key -> value; a member not in the map has the donor's value */
    std::map<std::string, NmText> texts; /* text key (name, ability.0.name, battle_art_name...) */
    int basic_effect = -1;               /* -1: the donor's module */
    std::string effect_skin;             /* an effect skin named by another part of the mod ("" = none) */
    std::vector<uint8_t> model;          /* its own model (empty: the donor's) */
    std::string model_from;              /* where the model came from (a file name, "the Import tab") */
    std::vector<uint8_t> picture;        /* its own picture, a whole TPL (empty: the donor's) */
    std::string picture_from;
    std::vector<std::string> extra;      /* lines of a mod folder the toolkit does not edit, written back as they were */
};

/* A problem of the set: level 1 warning, 2 error; `mon` the monster (-1: the set). */
struct NmIssue {
    int level = 2;
    int mon = -1;
    std::string text;
};

/* The monster table of the data engine and its fields. */
const FkdTable* nmon_table();
/* Whether a key is one the game takes (1 to 47 letters, digits, '_' and '-'); the reason. */
bool nmon_key_ok(const std::string& key, std::string& why);
/* The donor's value of a member (the disc's), and the monster's. */
int32_t nmon_donor_value(const FkdDb* db, const NewMonster& m, const FkdField* f);
int32_t nmon_value(const FkdDb* db, const NewMonster& m, const FkdField* f);
/* Whether a member's value is one the game takes for a new monster (the table's range; book_order and alpha_order 0..9999). */
bool nmon_member_check(const FkdField* f, int64_t v, std::string& why);
/* Sets a member (checked; a value equal to the donor's clears the edit). */
bool nmon_set_value(const FkdDb* db, NewMonster& m, const FkdField* f, int64_t v, std::string& why);
/* The donor's text and the monster's (notation). */
std::string nmon_donor_text(const FkdDb* db, const NewMonster& m, const FkdField* f, bool* wide);
std::string nmon_text(const FkdDb* db, const NewMonster& m, const FkdField* f, bool* wide);
/* Sets a text (checked: glyphs the game has, at most 250 characters, not empty); text equal to the donor's clears the edit. */
bool nmon_set_text(const FkdDb* db, NewMonster& m, const FkdField* f, const std::string& text, bool wide, std::string& why);
/* Sets any entry by its key as typed or as a mod file writes it: "key", "id" ("auto" or a number), "donor", "basic_effect" ("donor"
 * or a number), "effect_skin", a member ("base_atk", "ability.1.kind") or a text ("name"). */
bool nmon_set(const FkdDb* db, NewMonster& m, const std::string& key, const std::string& value, std::string& why);
/* A new monster from a donor, with a key that no other monster of `set` has. */
NewMonster nmon_make(const FkdDb* db, int donor, const std::vector<NewMonster>& set);

/* The ids the game would give the set if it were installed alone (fixed ids first, then the lowest free one, in list order); 0 for a
 * monster that would not be added (a fixed id another one holds, or past the last id). */
std::vector<int> nmon_plan_ids(const std::vector<NewMonster>& set);
/* Every problem of the set (errors refuse Add to patch). */
/* `skins`: names of skins the same mod defines (no warning for those), or NULL. */
std::vector<NmIssue> nmon_check(const FkdDb* db, const std::vector<NewMonster>& set, const std::vector<std::string>* skins = nullptr);
/* The Special modules a monster may name (the effect modules the game has, 4095 = none). */
bool nmon_fx_module_ok(int v);

/* Checks a model file (a monster model archive, at most 512 KB) and a picture (a 96 x 96 CMPR texture); the reason. */
bool nmon_model_ok(const std::vector<uint8_t>& b, std::string& why);
bool nmon_picture_ok(const std::vector<uint8_t>& b, std::string& why);
/* A picture from an RGBA image of any size (scaled to 96 x 96, encoded as the game's pictures are). `header` is the first 0x40 bytes
 * of a disc picture (copied), or NULL for the standard header. */
std::vector<uint8_t> nmon_picture_from_rgba(const uint8_t* rgba, int w, int h, const uint8_t* header);

/* The set as data/new_monsters.toml. */
std::string nmon_toml(const FkdDb* db, const std::vector<NewMonster>& set);
/* The mod-folder bundle of the set (isotool/fk_iso.h FK_MODONLY_PREFIX entries): the TOML file and the monsters' own files. */
std::vector<uint8_t> nmon_bundle(const FkdDb* db, const std::vector<NewMonster>& set);
/* The pending-list path of the set ("mod:monsters"). */
const char* nmon_patch_path();
/* A hash of the set (patch freshness). */
uint64_t nmon_hash(const std::vector<NewMonster>& set);

/* Reads the new monsters of a mod folder back: every [new_monster.<key>] section of its data/*.toml files, and the model and picture
 * files they name. Returns false and the reason when the folder has none or an entry cannot be read; `notes` gets lines about
 * entries kept as they were. */
bool nmon_read_mod(const FkdDb* db, const std::string& dir, std::vector<NewMonster>& out, std::vector<std::string>& notes, std::string& why);

} // namespace tk

#endif
