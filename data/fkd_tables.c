/*
 * fkd: the table descriptors. One row per member of the game's static tables, with its byte offset, width and bit position in the
 * big-endian row, the range the editor accepts and what the member does. Offsets and widths are those of the game's own types
 * (MonsterDef, MarshalDef, SkillDef and GrowthRec in the game's card header; docs/game-engine.md 4.2-4.4 of the project these
 * tools grew out of); the member names are the ones the game's headers use, so an exported file names every value the same way.
 * No values are stored here: they are read from the user's main.dol.
 */
#include "fkd.h"

#include <stdio.h>
#include <string.h>

#define NOSPEC -1

/* whole values */
#define U8(k, l, o, g, lo, hi, d) { k, l, o, 1, 0, 8, 0, FKD_EN_NONE, g, lo, hi, NOSPEC, 0, 0, 0, 0, 0, 0, d }
#define U16(k, l, o, g, lo, hi, d) { k, l, o, 2, 0, 16, 0, FKD_EN_NONE, g, lo, hi, NOSPEC, 0, 0, 0, 0, 0, 0, d }
#define U8E(k, l, o, g, lo, hi, en, d) { k, l, o, 1, 0, 8, 0, en, g, lo, hi, NOSPEC, 0, 0, 0, 0, 0, 0, d }
/* bit-fields of a byte or halfword: `sh` = position of the lowest bit */
#define BITS(k, l, o, w, sh, nb, g, lo, hi, d) { k, l, o, w, sh, nb, 0, FKD_EN_NONE, g, lo, hi, NOSPEC, 0, 0, 0, 0, 0, 0, d }
#define BITSE(k, l, o, w, sh, nb, g, lo, hi, en, d) { k, l, o, w, sh, nb, 0, en, g, lo, hi, NOSPEC, 0, 0, 0, 0, 0, 0, d }
/* a message of the text bank: id = base + row * mul + add, for rows < rows (0 = all) */
#define TEXT(k, l, g, base, mul, add, rows, d) { k, l, 0, 0, 0, 0, 0, FKD_EN_NONE, g, 0, 0, NOSPEC, 0, 0, base, mul, add, rows, d }

/* ---- monsters ------------------------------------------------------------------------------------------------------------- */

enum { MG_TEXT, MG_GENERAL, MG_STATS, MG_SIZE, MG_ANIM, MG_BATTLE_ARTS, MG_ABILITIES };
static const char* const k_monster_groups[] = { "Text", "General", "Stats", "Size", "Animation", "Battle Arts", "Abilities", NULL };

#define ABILITY(i)                                                                                                                     \
    U8("ability." #i ".req_level", "Ability " #i " level", 0x2E + 4 * i, MG_ABILITIES, 0, 99,                                          \
       "The ability is active once the monster has reached this level; 0 = no ability."),                                              \
        U8E("ability." #i ".kind", "Ability " #i " kind", 0x2F + 4 * i, MG_ABILITIES, 0, 255, FKD_EN_ABILITY_KIND,                     \
            "Ability kind: 0 Swift, 1 Super Stamina (a status at battle start), 2 Status Guard, 3 Magic Craft (attack bonus), "        \
            "4 Aerial (flies), 5 and 6 the sea monsters' land rules, 7-13 Road, Field, Wasteland, Forest, Mountain, Water and "        \
            "Castle Adept (on that terrain: -10 initiative, +500 ATK and DEF, +1 energy), 14 Night Adept, 15 Lucky (+10 luck), "       \
            "16-20 magic level 1-5 (the magic cards the monster may carry), 21 Armor (less damage taken). The name shown is the "      \
            "game's description of the kind (message 0x7FE + kind)."),                                                                 \
        U16("ability." #i ".value", "Ability " #i " value", 0x30 + 4 * i, MG_ABILITIES, 0, 0xFFFF,                                     \
            "Argument of the ability: kind 3 adds it to the attack, kind 1 passes it to the status code.")

static const FkdField k_monster[] = {
    TEXT("name", "Name", MG_TEXT, 0xB7, 1, 0, 0, "The monster's name (message 0xB7 + id)."),
    BITSE("class_id", "Class", 0x00, 1, 4, 4, MG_GENERAL, 0, 15, FKD_EN_CLASS,
          "High nibble of byte 0: the monster's class, 0 Dragon, 1 Spirit, 2 Beast, 3 Warrior, 4 Fiend, 5 Spellcaster, 6 Machine (its "
          "icon is index class + 0xB in the status window). The -Killer Battle Arts, the class-bound items and the class target "
          "modes test it."),
    BITS("growth_class", "Growth class", 0x00, 1, 0, 4, MG_GENERAL, 0, 11, "Row of the growth table (12 classes x 20 level groups)."),
    BITS("slot_mask", "Model and start bits", 0x01, 1, 4, 4, MG_GENERAL, 0, 15,
         "Bit 0: the model has a walk animation (set 4), bit 1: it has a Special animation (set 3); without the bit the idle "
         "animation (set 0) or the basic attack (set 1) plays instead. Bit 2: the monster is owned at the start of challenge mode."),
    BITS("energy", "Energy", 0x01, 1, 0, 4, MG_STATS, 0, 12, "Starting energy (action points), 0 to 12."),
    BITSE("move_kind", "Move kind", 0x02, 1, 4, 4, MG_GENERAL, 0, 15, FKD_EN_MOVE_KIND,
          "How the unit moves on the map: 0 flying, 1 walking, 2 swimming (a Navy marshal makes swimmers a speed class faster; the "
          "Aerial ability sets 0)."),
    BITS("speed", "Speed", 0x02, 1, 0, 4, MG_GENERAL, 0, 4, "Map speed class, 0 (fastest) to 4 (slowest)."),
    U8("size_class", "Size class", 0x03, MG_SIZE, 0, 255, "High nibble x unit scale = the unit's radius on the map."),
    U8("luck", "Luck", 0x04, MG_GENERAL, 0, 255,
       "The luck stat (clamped 0 to 99): the attacker's critical-hit chance, and the target's chance to avoid a hit or a status "
       "(luck x 5 in 1,000, x 20 while guarding). The Lucky ability adds 10."),
    U8("initiative", "Initiative", 0x05, MG_GENERAL, 0, 255, "Base of the turn order, copied to the roster entry; lower acts first."),
    U8("aff.0", "Affinity 0", 0x06, MG_STATS, 0, 255, "First of the three affinity values compared with the marshal's."),
    U8("aff.1", "Affinity 1", 0x07, MG_STATS, 0, 255, "Second affinity value."),
    U8("aff.2", "Affinity 2", 0x08, MG_STATS, 0, 255, "Third affinity value."),
    U8("unk9", "Byte 09", 0x09, MG_GENERAL, 0, 255, "0 in every monster; nothing is known to read it."),
    U8("book_order", "Book order", 0x0A, MG_GENERAL, 0, 255, "Position in the card menu's book order (sort key 0)."),
    U8("alpha_order", "Alphabetical order", 0x0B, MG_GENERAL, 0, 255, "Position in the card menu's alphabetical order (sort key 1)."),
    { "fx_module", "Special module", 0x0C, 2, 4, 12, 0, FKD_EN_FX_MODULE, MG_BATTLE_ARTS, 0, 310, 0xFFF, 0, 0, 0, 0, 0, 0,
      "Effect module of the Special: slot n of effect/Z_MODULE.MRG (z000..z310); 4095 = none." },
    BITS("fx_arg", "Module argument", 0x0C, 2, 0, 4, MG_BATTLE_ARTS, 0, 15, "4-bit argument passed to the effect module."),
    U16("base_hp", "HP", 0x0E, MG_STATS, 0, 9999, "Life points at level 1."),
    U16("base_atk", "ATK", 0x10, MG_STATS, 0, 9999, "Attack at level 1."),
    U16("base_def", "DEF", 0x12, MG_STATS, 0, 9999, "Defense at level 1."),
    U16("size_x", "Size X", 0x14, MG_SIZE, 0, 0xFFFF, "Model width in tenths of a unit."),
    U16("size_y", "Size Y", 0x16, MG_SIZE, 0, 0xFFFF, "Model height in tenths of a unit."),
    U16("size_z", "Size Z", 0x18, MG_SIZE, 0, 0xFFFF, "Model depth in tenths of a unit."),
    U16("anim_win.0.0", "Window A first", 0x1A, MG_ANIM, 0, 0xFFFF,
        "Battle: first animation-frame window {first, last}; the position of the model's frame in it gives how far the monster has "
        "moved."),
    U16("anim_win.0.1", "Window A last", 0x1C, MG_ANIM, 0, 0xFFFF, "Last frame of the first window."),
    U16("anim_win.1.0", "Window B first", 0x1E, MG_ANIM, 0, 0xFFFF, "Second window (counts back): first frame."),
    U16("anim_win.1.1", "Window B last", 0x20, MG_ANIM, 0, 0xFFFF, "Second window: last frame."),
    U8("battle_art.req_level", "Battle Art level", 0x22, MG_BATTLE_ARTS, 0, 99, "The Battle Art is active from this level on; 0 = none."),
    U8E("battle_art.kind", "Battle Art kind", 0x23, MG_BATTLE_ARTS, 0, 255, FKD_EN_BATTLE_ART_KIND,
        "0 a status on hit, 1-7 +value attack against class kind - 1 (the -Killer Battle Arts), 8 raises the "
        "target's initiative value, 9 may drain energy, 10 the attacks cannot be dodged."),
    U16("battle_art.value", "Battle Art value", 0x24, MG_BATTLE_ARTS, 0, 0xFFFF,
        "Kind 0: high byte the status, low byte its chance or duration; kinds 1-7: the attack bonus."),
    U8("special.req_level", "Special level", 0x26, MG_BATTLE_ARTS, 0, 99,
       "The Special (the battle command next to ATTACK) is usable from this level on; 0 = none."),
    U8E("special.target_kind", "Special effect kind", 0x27, MG_BATTLE_ARTS, 0, 255, FKD_EN_SPECIAL_KIND,
        "What the Special does: 0 damage, 1 combination with the partners in value 2 (they must stand beside the user), 2 heal, "
        "3 status, 4 revive (targets the fallen), 5 ATK, 6 initiative, 7 energy up or down, 8 damage that needs an equipped card with "
        "sub effect 2 (otherwise as 0)."),
    U8E("special.target_mode", "Special target mode", 0x28, MG_BATTLE_ARTS, 0, 255, FKD_EN_TARGET_MODE,
        "Which monsters the Special targets (the same codes as an item's target mode)."),
    U8("special.eff_up", "Special mode", 0x29, MG_BATTLE_ARTS, 0, 255,
       "Kinds 5-7: nonzero raises the stat, 0 lowers it. Kind 0: 2 subtracts the value, 1 also lowers the target's ATK by value 2. "
       "Kind 1: 0 one partner, else two. Kind 3: 0 (or an own target) always lands, else the target may resist."),
    U16("special.eff_val", "Special value", 0x2A, MG_BATTLE_ARTS, 0, 0xFFFF,
        "Kinds 0, 1, 8: added to the ATK; kind 2: the heal (value x 100 + level x 50 hundredths of a percent of the maximum HP); "
        "kind 3: the status (8 = all); kinds 5-7: the amount."),
    U16("special.eff_val2", "Special value 2", 0x2C, MG_BATTLE_ARTS, 0, 0xFFFF,
        "Kind 0: ATK taken from the target (mode 1); kind 1: the partners' monster ids (low byte, and high byte for a second); "
        "kind 3: the status argument (0 cures)."),
    ABILITY(0),
    ABILITY(1),
    ABILITY(2),
    { "card_number", "Card number", 0, 2, 0, 16, 0, FKD_EN_CARD_NUMBER, MG_GENERAL, 0, 9999, NOSPEC, 0x80179092u, 2, 0, 0, 0, 0,
      "Card number (u16 table at 0x80179092). The key to the monster's model and picture: the first monster with a card number "
      "owns the record of MONSTER.MRG / PICTURE.MRG, so two monsters with one number share model and picture. 9999 = none." },
    TEXT("battle_art_name", "Battle Art name", MG_TEXT, 0x1AB, 1, 0, 0, "Name of the Battle Art (message 0x1AB + id)."),
    TEXT("battle_art_desc", "Battle Art text", MG_TEXT, 0x690, 1, 0, 0xB7, "Description of the Battle Art (0x690 + id, ids up to 0xB6)."),
    TEXT("special_name", "Special name", MG_TEXT, 0x266, 1, 0, 0, "Name of the Special (message 0x266 + id)."),
    TEXT("special_desc", "Special text", MG_TEXT, 0x747, 1, 0, 0xB7, "Description of the Special (0x747 + id, ids up to 0xB6)."),
    TEXT("ability.0.name", "Ability 0 name", MG_TEXT, 0x321, 3, 0, 0, "Name of ability 0 (message 0x321 + id * 3)."),
    TEXT("ability.1.name", "Ability 1 name", MG_TEXT, 0x321, 3, 1, 0, "Name of ability 1 (message 0x321 + id * 3 + 1)."),
    TEXT("ability.2.name", "Ability 2 name", MG_TEXT, 0x321, 3, 2, 0, "Name of ability 2 (message 0x321 + id * 3 + 2)."),
};

/* ---- marshals --------------------------------------------------------------------------------------------------------------- */

enum { RG_TEXT, RG_GENERAL, RG_STATS };
static const char* const k_marshal_groups[] = { "Text", "General", "Stats", NULL };

static const FkdField k_marshal[] = {
    TEXT("name", "Name", RG_TEXT, 0x172, 1, 0, 0, "The marshal's name (message 0x172 + id)."),
    BITS("growth_class", "Growth class", 0x00, 1, 4, 4, RG_GENERAL, 0, 9, "Row of the marshal growth table (10 classes)."),
    BITS("battle_power", "Battle-P", 0x00, 1, 0, 4, RG_STATS, 0, 10, "Initial Battle-P (0 to 10): ATK/DEF bonus row of the affinity table."),
    BITS("life_power", "Life-P", 0x01, 1, 4, 4, RG_STATS, 0, 10, "Initial Life-P (0 to 10): HP bonus row."),
    BITS("action_power", "Action-P", 0x01, 1, 0, 4, RG_STATS, 0, 10, "Initial Action-P (0 to 10): energy bonus row."),
    U8("aff.0", "Affinity 0", 0x02, RG_STATS, 0, 255, "First affinity value, compared with the monsters'."),
    U8("aff.1", "Affinity 1", 0x03, RG_STATS, 0, 255, "Second affinity value."),
    U8("aff.2", "Affinity 2", 0x04, RG_STATS, 0, 255, "Third affinity value."),
    U8("unk5", "Byte 05", 0x05, RG_GENERAL, 0, 255, "Not known."),
    U8("ability_level", "Ability level", 0x06, RG_GENERAL, 0, 255, "Level at which the marshal's ability becomes active; 0 = none."),
    U8E("ability", "Ability", 0x07, RG_GENERAL, 0, 255, FKD_EN_MARSHAL_ABILITY,
        "0 Navy (swimming monsters a speed class faster), 1 Constructor (facilities cost three quarters while the marshal is in the "
        "base), 2 Discount (shop items cost three quarters), 3 Healing (+1 HP per rest tick in a base), 4 Master of the Egyptian "
        "Gods (needed for the God summon cards). The name shown is the game's (message 0x29 + ability)."),
    U8("unk8.0", "Byte 08", 0x08, RG_GENERAL, 0, 255, "Not known."),
    U8("unk8.1", "Byte 09", 0x09, RG_GENERAL, 0, 255, "Not known."),
};

/* ---- items ------------------------------------------------------------------------------------------------------------------- */

enum { SG_TEXT, SG_GENERAL, SG_SHOP, SG_EFFECT };
static const char* const k_skill_groups[] = { "Text", "General", "Shop", "Effect", NULL };

static const FkdField k_skill[] = {
    TEXT("name", "Name", SG_TEXT, 0x552, 1, 0, 0, "The card's name (message 0x552 + id)."),
    U8("unk0", "Level needed", 0x00, SG_GENERAL, 0, 255,
       "The level a monster needs to carry the card; 0 = no monster can. Every original card has 1."),
    BITSE("category", "Category", 0x01, 1, 4, 4, SG_GENERAL, 0, 15, FKD_EN_SKILL_CATEGORY,
          "Who may carry the card: 0 a permanent card (equipped, adds its value to ATK), 1-3 anyone (1 healing and revival, 2 other "
          "battle items, 3 map use), 4 a transformation item, 5-9 magic of level 1-5 (needs the matching magic ability; adds the user's "
          "power)."),
    BITSE("target_mode", "Target mode", 0x01, 1, 0, 4, SG_GENERAL, 0, 15, FKD_EN_TARGET_MODE,
          "Who the card targets: 0 one own monster, 1 all own, 2 the user, 3 one enemy, 4 all enemies, 5 everyone, 6-12 every monster "
          "of class mode - 6 on both sides, 13 every Night Adept on both sides. For a permanent card (category 0): who may equip it, "
          "0 any monster, 1-7 class mode - 1, 8 Spirit or Warrior, 9 the Harpie Ladies, 10 Basic Insect, 11 Kuriboh."),
    U8E("effect", "Effect", 0x02, SG_EFFECT, 0, 255, FKD_EN_SKILL_EFFECT,
        "What the card does in battle: 0 heal (value percent of the maximum HP), 1 revive a fallen monster (half HP), 2 damage "
        "(value), 3 status (value the status, value 2 its argument, 0 cures), 4 ATK up (value), 5 ATK and energy down (value, value "
        "2), 6 combination (Polymerization), 7 God summon (value the God). 8-10 are map-use codes with no effect."),
    BITSE("sub_effect", "Sub effect", 0x03, 1, 0, 8, SG_EFFECT, 0, 255, FKD_EN_SUB_EFFECT,
          "Permanent card: 0 a status on hit, 1 certain critical hits against class value 2 (negative: every class), 2 enables a "
          "Special of effect kind 8, 3 the attacks cannot be dodged, 4 +1 energy and +10 luck. Heal: nonzero also cures "
          "every status. Damage: 0 adds the status in value 2 (high byte the status, low byte its argument), 6 drains value 2 "
          "energy. ATK up: 0 adds a status as damage does, 5 each other own monster gives value 2 percent of its HP to the boost, "
          "6 adds value 2 energy."),
    U16("value", "Value", 0x04, SG_EFFECT, 0, 0xFFFF,
        "Heal: percent of the maximum HP; damage and ATK cards: the amount (magic cards add the user's power); status: the status "
        "(8 = all); God summon: the God's monster id; permanent card: the ATK it adds."),
    U16("value2", "Value 2", 0x06, SG_EFFECT, 0, 0xFFFF, "The second value of the effect (see Sub effect and Effect)."),
    BITSE("start_stock", "Start stock", 0x08, 2, 15, 1, SG_SHOP, 0, 1, FKD_EN_FLAG,
          "1: three of these cards are in the stock of a new game."),
    BITS("price", "Price", 0x08, 2, 0, 15, SG_SHOP, 0, 0x7FFF, "Shop price in gold."),
    BITS("refill_price", "Refill price", 0x0A, 2, 3, 13, SG_SHOP, 0, 0x1FFF, "Price per use to recharge."),
    BITS("max_uses", "Uses", 0x0A, 2, 0, 3, SG_SHOP, 0, 7, "Charges of the card."),
    { "fx_module", "Effect module", 0x0C, 2, 4, 12, 0, FKD_EN_FX_MODULE, SG_EFFECT, 0, 310, 0xFFF, 0, 0, 0, 0, 0, 0,
      "Effect module of the card: slot n of effect/Z_MODULE.MRG (z000..z310); 4095 = none." },
    BITS("fx_arg", "Module argument", 0x0C, 2, 0, 4, SG_EFFECT, 0, 15, "4-bit argument passed to the effect module."),
};

/* ---- growth and levels ---------------------------------------------------------------------------------------------------------- */

static const char* const k_one_group[] = { "Values", NULL };

static const FkdField k_growth[] = {
    U8("min", "Min", 0, 0, 0, 255, "ATK and DEF grow by a random value in [min, max) per level of the group."),
    U8("max", "Max", 1, 0, 0, 255, "Upper end of the random growth (exclusive)."),
    U8("hp", "HP", 2, 0, 0, 255, "HP grows by hp + the random value when max > min."),
    U8("unk3", "Byte 3", 3, 0, 0, 255,
       "Not read by the game. It looks like the top of an HP range, but the HP a level gives is hp + a random value below max - min."),
    U8("energy", "Energy", 4, 0, 0, 255, "Energy added every fifth level (capped at 12)."),
};

static const FkdField k_exp[] = {
    U16("level", "Experience", 0, 0, 0, 0xFFFF, "Experience needed for the level (the level is the highest whose threshold is reached)."),
};

static const FkdField k_marshal_growth[] = {
    U8("period.0", "Battle-P", 0, 0, 0, 255, "Growth period of Battle-P for the class."),
    U8("period.1", "Life-P", 1, 0, 0, 255, "Growth period of Life-P."),
    U8("period.2", "Action-P", 2, 0, 0, 255, "Growth period of Action-P."),
};

static const FkdField k_affinity[] = {
    U16("bonus.0", "Bucket 0", 0, 0, 0, 0xFFFF, "Bonus when the affinity difference is in the first bucket (closest)."),
    U16("bonus.1", "Bucket 1", 2, 0, 0, 0xFFFF, "Second bucket."),
    U16("bonus.2", "Bucket 2", 4, 0, 0, 0xFFFF, "Third bucket."),
    U16("bonus.3", "Bucket 3", 6, 0, 0, 0xFFFF, "Fourth bucket."),
    U16("bonus.4", "Bucket 4", 8, 0, 0, 0xFFFF, "Fifth bucket (farthest)."),
};

static const FkdField k_affinity_thresholds[] = {
    U8("value", "Threshold", 0, 0, 0, 255, "Affinity differences are bucketed with these five thresholds."),
};

/* ---- v2: arenas and stages (the scene tables) ------------------------------------------------------------------------------ */

#define T_(k, l, o, w, sg, en, g, lo, hi, d, ty) { k, l, o, w, 0, (uint8_t)(8 * (w)), sg, en, g, lo, hi, NOSPEC, 0, 0, 0, 0, 0, 0, d, ty }
#define S16(k, l, o, g, d) T_(k, l, o, 2, 1, FKD_EN_NONE, g, -32768, 32767, d, FKD_T_INT)
#define F32(k, l, o, g, d) T_(k, l, o, 4, 0, FKD_EN_NONE, g, 0, 0, d, FKD_T_F32)
#define HEX8(k, l, o, g, en, d) T_(k, l, o, 1, 0, en, g, 0, 255, d, FKD_T_HEX)
#define HEX16(k, l, o, g, en, d) T_(k, l, o, 2, 0, en, g, 0, 0xFFFF, d, FKD_T_HEX)
#define HEX32(k, l, o, g, d) T_(k, l, o, 4, 0, FKD_EN_NONE, g, 0, 0, d, FKD_T_HEX)
#define RGBA(k, l, o, g, d) T_(k, l, o, 4, 0, FKD_EN_NONE, g, 0, 0, d, FKD_T_RGBA)

/* ModelPlacement (0x1C bytes): one scenery object; entry i is loaded into model slot 0x14 + i */
enum { PG_MODEL, PG_POS, PG_FLAGS };
static const char* const k_place_groups[] = { "Model", "Position and rotation", "Flags and masks", NULL };

#define PLACE_COMMON                                                                                                                   \
    { "model_id", "Model", 0x00, 2, 0, 16, 0, FKD_EN_MODEL_ID, PG_MODEL, 0, 0xFFFF, NOSPEC, 0, 0, 0, 0, 0, 0,                          \
      "Model id loaded into model slot 0x14 + the placement's index (from the scene's own model archive); 9999 = no model.", 0 },      \
        S16("pos.0", "X", 0x02, PG_POS, "Position X, whole units (converted to a float)."),                                            \
        S16("pos.1", "Y", 0x04, PG_POS, "Position Y (height)."), S16("pos.2", "Z", 0x06, PG_POS, "Position Z."),                         \
        S16("rot_deg.0", "Rot X", 0x08, PG_POS, "Rotation about X in whole degrees."),                                                 \
        S16("rot_deg.1", "Rot Y", 0x0A, PG_POS, "Rotation about Y in whole degrees."),                                                 \
        S16("rot_deg.2", "Rot Z", 0x0C, PG_POS, "Rotation about Z in whole degrees.")

static const FkdField k_arena_place[] = {
    PLACE_COMMON,
    HEX8("flags_e", "Flags E", 0x0E, PG_FLAGS, FKD_EN_PLACE_FLAGS,
         "Visibility per time of day t (0 to 2): bit 2t + 1 shows the object, bit 2t + 2 shows it in one battle of ten (random); bit 0 "
         "is the fog flag of time 2 (see Flags F)."),
    HEX8("flags_f", "Flags F", 0x0F, PG_FLAGS, FKD_EN_PLACE_FLAGS_F,
         "Bits 6 and 7: the object takes fog at times 0 and 1 (time 2: bit 0 of Flags E); bits 3, 4, 5: it casts shadows at times 0, 1, "
         "2. When any object takes fog (or casts shadows), the arena's fog (shadow) setting is on for every slot."),
    HEX32("joint_mask.0", "Mask t0", 0x10, PG_FLAGS,
          "Time 0: bit n hides part n of the model (its first 32 polygon objects); 0 = the whole model is drawn."),
    HEX32("joint_mask.1", "Mask t1", 0x14, PG_FLAGS, "The same for time 1."),
    HEX32("joint_mask.2", "Mask t2", 0x18, PG_FLAGS, "The same for time 2."),
};

static const FkdField k_stage_place[] = {
    PLACE_COMMON,
    HEX8("flags_e", "Flags E", 0x0E, PG_FLAGS, FKD_EN_PLACE_FLAGS,
         "On the map only bit 1 is read: set, the object is shown (the map never hides one). The other bits have the arenas' meaning "
         "and are not read here."),
    HEX8("flags_f", "Flags F", 0x0F, PG_FLAGS, FKD_EN_PLACE_FLAGS_F,
         "On the map: bit 6 the object takes fog, bit 3 it casts shadows (only the time-0 bits are read)."),
    HEX32("joint_mask.0", "Mask", 0x10, PG_FLAGS, "Bit n hides part n of the model (its first 32 polygon objects); 0 = the whole model. "
                                                 "The map reads only this first mask."),
    HEX32("joint_mask.1", "Mask t1", 0x14, PG_FLAGS, "Not read on the map."),
    HEX32("joint_mask.2", "Mask t2", 0x18, PG_FLAGS, "Not read on the map."),
};

/* SceneEnv (0x1D0 bytes): the fog of one time of day (and its eight lights, the light tables) */
static const FkdField k_fog[] = {
    U8E("fog_type", "Fog type", 0x00, 0, 0, 5, FKD_EN_FOG_TYPE,
        "0 no fog, 1 linear, 2 exponential, 3 exponential squared, 4 reverse exponential, 5 reverse exponential squared (perspective "
        "fog of the graphics chip). Other values leave the previous fog in place."),
    RGBA("fog_color", "Fog colour", 0x01, 0, "Fog colour, red green blue alpha (alpha is not used)."),
    F32("fog_start", "Fog start", 0x08, 0, "Distance from the camera where the fog starts."),
    F32("fog_end", "Fog end", 0x0C, 0, "Distance where the fog is complete."),
};

/* SceneLight (0x38 bytes) */
enum { LG_LIGHT, LG_POS, LG_DESC };
static const char* const k_light_groups[] = { "Light", "Position and target", "Description", NULL };

#define LDESC_DOC                                                                                                                     \
    "The light's description, six 32-bit words whose meaning depends on the light's type (Flags, high nibble): type 3 (point) "     \
    "ref_br, ref_dist, dist_func; type 5 (spot) cutoff, spot_func, ref_br, ref_dist, dist_func; types 4 and 6 (with attenuation) "      \
    "a0, a1, a2, k0, k1, k2; other types do not read it. The grid shows each word as the row's type reads it (a float or an "          \
    "integer); files keep the raw 32-bit word, and a float written there (1.5) sets the float. The game's tables declare the words "  \
    "as plain 32-bit values because three description types overlap here."
#define LDESC(i)                                                                                                                      \
    T_("desc." #i, "Desc " #i, 0x20 + 4 * (i), 4, 0, FKD_EN_NONE, LG_DESC, 0, 0,                                                      \
       "Word " #i " of the light's description (see desc.0: its meaning depends on the light's type).", FKD_T_LDESC)
#define LDESC0 T_("desc.0", "Desc 0", 0x20, 4, 0, FKD_EN_NONE, LG_DESC, 0, 0, LDESC_DOC, FKD_T_LDESC)

#define LIGHT_FIELDS(fl_doc, pos_doc, int_doc)                                                                                       \
    HEX8("flags", "Flags", 0x00, LG_LIGHT, FKD_EN_LIGHT_FLAGS, fl_doc),                                                               \
        RGBA("color", "Colour", 0x01, LG_LIGHT, "Light colour, red green blue alpha."),                                                \
        F32("pos.0", "Pos X", 0x08, LG_POS, pos_doc), F32("pos.1", "Pos Y", 0x0C, LG_POS, "Position Y."),                             \
        F32("pos.2", "Pos Z", 0x10, LG_POS, "Position Z."), F32("interest.0", "Target X", 0x14, LG_POS, int_doc),                     \
        F32("interest.1", "Target Y", 0x18, LG_POS, "Target Y."), F32("interest.2", "Target Z", 0x1C, LG_POS, "Target Z."), LDESC0,   \
        LDESC(1), LDESC(2), LDESC(3), LDESC(4), LDESC(5)

static const FkdField k_arena_light[] = {
    LIGHT_FIELDS("High nibble: the light type, 0 none, 1 ambient, 2 infinite (a direction), 3 point, 4 point with attenuation, 5 spot, "
                 "6 spot with attenuation. Low bits: 1 diffuse, 2 specular, 4 alpha, 8 casts a shadow map.",
                 "Position X (types 2 and up; for an infinite light the direction it shines from).",
                 "Target X: where a spot light (types 5 and 6) points."),
};

static const FkdField k_stage_light[] = {
    LIGHT_FIELDS("On the map the type nibble is not read: lights 0, 1 and 2 are always an ambient, an infinite and a point light, and "
                 "lights 3 to 7 are not used. Low bits: 1 diffuse, 2 specular, 4 alpha (bit 8, the shadow, is not read).",
                 "Position X (lights 1 and 2: the direction of the infinite light, the place of the point light).",
                 "Not read on the map."),
};

/* the battle camera of an arena (ArenaDef +0x7A0); offsets are from the record's start */
enum { CG_A0, CG_A5, CG_BC, CG_LIM };
static const char* const k_cam_groups[] = { "Cursor 0, positions 0-4", "Cursor 0, positions 5-9", "Cursors 1 and 2", "Limits", NULL };

#define CAMV(k, l, o, g) F32(k ".0", l " X", o, g, "Battle camera eye position, X."), F32(k ".1", l " Y", (o) + 4, g, "Eye position, Y."), \
                         F32(k ".2", l " Z", (o) + 8, g, "Eye position, Z.")
#define CAMA(p, g)                                                                                                                    \
    CAMV("cam_pos_a." #p ".0", "P" #p " row 0", 0x7A0 + 36 * (p), g), CAMV("cam_pos_a." #p ".1", "P" #p " row 1", 0x7AC + 36 * (p), g), \
        CAMV("cam_pos_a." #p ".2", "P" #p " row 2", 0x7B8 + 36 * (p), g)

static const FkdField k_arena_cam[] = {
    CAMA(0, CG_A0), CAMA(1, CG_A0), CAMA(2, CG_A0), CAMA(3, CG_A0), CAMA(4, CG_A0),
    CAMA(5, CG_A5), CAMA(6, CG_A5), CAMA(7, CG_A5), CAMA(8, CG_A5), CAMA(9, CG_A5),
    CAMV("cam_pos_b.0", "B0", 0x908, CG_BC), CAMV("cam_pos_b.1", "B1", 0x914, CG_BC), CAMV("cam_pos_b.2", "B2", 0x920, CG_BC),
    CAMV("cam_pos_b.3", "B3", 0x92C, CG_BC), CAMV("cam_pos_b.4", "B4", 0x938, CG_BC),
    CAMV("cam_pos_c.0", "C0", 0x944, CG_BC), CAMV("cam_pos_c.1", "C1", 0x950, CG_BC), CAMV("cam_pos_c.2", "C2", 0x95C, CG_BC),
    CAMV("cam_pos_c.3", "C3", 0x968, CG_BC), CAMV("cam_pos_c.4", "C4", 0x974, CG_BC),
    HEX16("cursor_mask.0", "Mask row 0", 0x980, CG_LIM, FKD_EN_NONE, "Battle camera: bit n set = position n (0 to 9) of cursor 0 is allowed in row 0."),
    HEX16("cursor_mask.1", "Mask row 1", 0x982, CG_LIM, FKD_EN_NONE,
          "The same for row 1. A battle starts with cursor 0 on position 3 of row 1 (position 2 in arenas 14, 17 and 18) and steps it "
          "until it reaches an allowed position: row 1 must allow a position 0 to 9, and some row the start position, or every battle "
          "in the arena hangs as it starts. Masks that would hang it are refused; the original masks always pass."),
    HEX16("cursor_mask.2", "Mask row 2", 0x984, CG_LIM, FKD_EN_NONE, "The same for row 2."),
    HEX16("cursor_mask_b", "Mask B", 0x986, CG_LIM, FKD_EN_NONE,
          "Allowed positions 0 to 4 of cursor 1. At least one must be allowed, or moving the cursor hangs the battle."),
    HEX16("cursor_mask_c", "Mask C", 0x988, CG_LIM, FKD_EN_NONE,
          "Allowed positions 0 to 4 of cursor 2. At least one must be allowed, or moving the cursor hangs the battle."),
    F32("cam_max", "Max offset", 0x98C, CG_LIM, "Upper limit of the battle camera's offsets."),
};

/* ---- v2: missions, enemy armies, start units ------------------------------------------------------------------------------- */

/* UnitSetup (0x11 bytes): a marshal and three monsters with their levels and equipped items */
enum { UG_MARSHAL, UG_M0, UG_M1, UG_M2 };
static const char* const k_unit_groups[] = { "Marshal", "Monster 1", "Monster 2", "Monster 3", NULL };

#define UMON(P, k, o, g)                                                                                                              \
    U8(P "monster." #k ".level", "M" #k " level", (o), g, 0, 99, "The monster's level (it is built with the level-up rolls of its growth class)."), \
        { P "monster." #k ".id", "M" #k " monster", (o) + 1, 1, 0, 8, 0, FKD_EN_MONSTER, g, 0, 0xB0, 0xFF, 0, 0, 0, 0, 0, 0,          \
          "Monster id (0 to 0xB0, the playable monsters); 255 = no monster in this place. Ignored when the unit has no marshal.", 0 },  \
        { P "monster." #k ".skill.0", "M" #k " card 1", (o) + 2, 1, 0, 8, 0, FKD_EN_SKILL, g, 0, 0x3C, 0xFF, 0, 0, 0, 0, 0, 0,          \
          "Equipped item (0 to 0x3C), 255 = none. Its uses are set to the card's full charges.", 0 },                            \
        { P "monster." #k ".skill.1", "M" #k " card 2", (o) + 3, 1, 0, 8, 0, FKD_EN_SKILL, g, 0, 0x3C, 0xFF, 0, 0, 0, 0, 0, 0,          \
          "Second equipped item, 255 = none.", 0 },                                                                              \
        { P "monster." #k ".skill.2", "M" #k " card 3", (o) + 4, 1, 0, 8, 0, FKD_EN_SKILL, g, 0, 0x3C, 0xFF, 0, 0, 0, 0, 0, 0,          \
          "Third equipped item, 255 = none.", 0 }

#define UNIT_FIELDS(P, o, lvl_doc)                                                                                                     \
    U8(P "marshal_level", "Marshal level", (o), UG_MARSHAL, 0, 99, lvl_doc),                                                            \
        { P "marshal", "Marshal", (o) + 1, 1, 0, 8, 0, FKD_EN_MARSHAL, UG_MARSHAL, 0, 255, NOSPEC, 0, 0, 0, 0, 0, 0,                    \
          "Marshal (0 to 0x38); 0x39 and up (the game uses 99 and 255) = no unit in this slot: its monsters are not read.", 0 },       \
        UMON(P, 0, (o) + 2, UG_M0), UMON(P, 1, (o) + 7, UG_M1), UMON(P, 2, (o) + 12, UG_M2)

enum { MG2_MISSION };
static const char* const k_mission_groups[] = { "Mission", NULL };

static const FkdField k_mission[] = {
    U8("stage", "Stage", 0x00, MG2_MISSION, 0, 26,
       "The mission's stage: its map (terrain, scenery, lights and fog of that stage) and its mission script. Changing it plays another "
       "stage's map and script."),
    U8("deploy_max", "Teams", 0x01, MG2_MISSION, 0, 10, "How many of the player's units can be sent on the mission (the \"n/max\" of the unit "
                                                        "screen before the mission)."),
    HEX16("allowed", "Allowed units", 0x02, MG2_MISSION, FKD_EN_UNIT_MASK,
          "Bit n set: the player's unit n may be chosen; the others are greyed out. 0xFFFF = every unit."),
    HEX16("required", "Required units", 0x04, MG2_MISSION, FKD_EN_UNIT_MASK,
          "Bit n set: unit n is always sent (marked GO and cannot be taken off). The debug start sends these units (all when 0)."),
};

static const FkdField k_enemy[] = {
    UNIT_FIELDS("", 0, "The marshal's level. Both levels of an enemy unit get +30 for every story the player has already cleared."),
};

static const FkdField k_start_unit[] = {
    UNIT_FIELDS("", 0, "The marshal's level at the start of the story (the monster levels get +30 per story already cleared when "
                       "a further story starts)."),
};

static const FkdField k_debug_duel[] = {
    U8("scene_arg", "Scene value", 0x00, UG_MARSHAL, 0, 18,
       "The duel's battle arena (written to debug variable 3 of the scene state before the duel). Arena 19 has no camera positions and "
       "hangs the battle; there is no arena 20 or above."),
    U8("variant", "Variant", 0x01, UG_MARSHAL, 0, 2, "Written as the battle variant (0 to 2; the time of day)."),
    UNIT_FIELDS("foe.", 2, "The opponent marshal's level."),
};

static const FkdField k_mission_count[] = {
    U8("count", "Missions", 0, 0, 0, 255, "Missions of the story."),
};

static const uint32_t k_mission_addr[3] = { 0x80159118u, 0x80159D4Cu, 0x8015A8F4u };
static const uint32_t k_enemy_addr[3] = { 0x80159118u + 6u, 0x80159D4Cu + 6u, 0x8015A8F4u + 6u };
static const uint8_t k_mission_rows[3] = { 22, 21, 10 };

#define NF(a) (int)(sizeof(a) / sizeof((a)[0]))

#define CARDS "Cards and levels"
#define V2(sec, nsec, pre, s0, s1, s2, cat, ro, sa, sr) sec, nsec, pre, { s0, s1, s2 }, cat, ro, sa, sr

static const FkdTable k_tables[] = {
    { "monster", "Monsters", 0x80175540u, 0x3A, 0xBB, { 0xBB, 0, 0 }, 1, 0, k_monster, NF(k_monster), k_monster_groups, 0xB7,
      "The 187 monsters (ids 0 to 0xBA): 0..0xB0 playable, 0xB4..0xB6 the Gods' second forms, the rest cut-scene and title models.",
      V2(NULL, 0, NULL, 0, 0, 0, CARDS, 0, NULL, NULL) },
    { "skill", "Items", 0x801788BEu, 0x0E, 0x3D, { 0x3D, 0, 0 }, 1, 0, k_skill, NF(k_skill), k_skill_groups, 0x552,
      "The 61 items, magic cards included.", V2(NULL, 0, NULL, 0, 0, 0, CARDS, 0, NULL, NULL) },
    { "marshal", "Marshals", 0x80177F9Eu, 0x0A, 0x39, { 0x39, 0, 0 }, 1, 0, k_marshal, NF(k_marshal), k_marshal_groups, 0x172,
      "The 57 marshals.", V2(NULL, 0, NULL, 0, 0, 0, CARDS, 0, NULL, NULL) },
    { "growth", "Monster growth", 0x801782A0u, 5, 240, { 12, 20, 0 }, 2, 0, k_growth, NF(k_growth), k_one_group, -1,
      "Level-up growth: 12 classes (a monster's growth class) x 20 groups of five levels.", V2(NULL, 0, NULL, 0, 0, 0, CARDS, 0, NULL, NULL) },
    { "exp", "Experience", 0x801781D8u, 2, 100, { 0, 0, 0 }, 0, 1, k_exp, 1, k_one_group, -1,
      "Experience needed for levels 1 to 100 (monsters and marshals).", V2(NULL, 0, NULL, 0, 0, 0, CARDS, 0, NULL, NULL) },
    { "marshal_growth", "Marshal growth", 0x80178750u, 3, 10, { 10, 0, 0 }, 1, 0, k_marshal_growth, 3, k_one_group, -1,
      "Marshal growth: per class, the growth period of the three stats.", V2(NULL, 0, NULL, 0, 0, 0, CARDS, 0, NULL, NULL) },
    { "affinity", "Affinity bonus", 0x8017876Eu, 10, 33, { 3, 11, 0 }, 2, 0, k_affinity, 5, k_one_group, -1,
      "Affinity bonuses: per stat (A = ATK/DEF, B = HP, C = energy) and stat value 0 to 10, the bonus for each of the five buckets.",
      V2(NULL, 0, NULL, 0, 0, 0, CARDS, 0, NULL, NULL) },
    { "affinity_thresholds", "Affinity thresholds", 0x801788B8u, 1, 5, { 0, 0, 0 }, 0, 0, k_affinity_thresholds, 1, k_one_group, -1,
      "The five thresholds that bucket the difference between a monster's and its marshal's affinity values.",
      V2(NULL, 0, NULL, 0, 0, 0, CARDS, 0, NULL, NULL) },

    /* arenas: ArenaDef x 20 at 0x8015B230, 0x990 bytes each; files name them [arena.<n>] */
    { "arena_place", "Scenery", 0x8015B230u, 0x1C, 20 * 20, { 20, 20, 0 }, 2, 0, k_arena_place, NF(k_arena_place), k_place_groups, -1,
      "The 20 scenery objects of each of the 20 battle arenas (arena n loads Model/BATTLEnn.MRG; placement i is model slot 0x14 + i).",
      V2("arena", 1, "place.%d.", 0x990, 0x1C, 0, "Arenas", 0, NULL, NULL) },
    { "arena_fog", "Fog", 0x8015B230u + 0x230u, 0x1D0, 20 * 3, { 20, 3, 0 }, 2, 0, k_fog, NF(k_fog), k_one_group, -1,
      "The fog of each arena at its three times of day.", V2("arena", 1, "env.%d.", 0x990, 0x1D0, 0, "Arenas", 0, NULL, NULL) },
    { "arena_light", "Lights", 0x8015B230u + 0x240u, 0x38, 20 * 3 * 8, { 20, 3, 8 }, 3, 0, k_arena_light, NF(k_arena_light),
      k_light_groups, -1, "The eight lights of each arena at its three times of day (light slots 0 to 7 of the battle).",
      V2("arena", 1, "env.%d.light.%d.", 0x990, 0x1D0, 0x38, "Arenas", 0, NULL, NULL) },
    { "arena_camera", "Battle camera", 0x8015B230u, 0x990, 20, { 20, 0, 0 }, 1, 0, k_arena_cam, NF(k_arena_cam), k_cam_groups, -1,
      "The battle camera of each arena: the eye positions the three camera cursors step through, the positions each cursor row may "
      "use, and the largest camera offset.",
      V2("arena", 1, "", 0x990, 0, 0, "Arenas", 0, NULL, NULL) },

    /* stages (the maps of the missions): StageDef x 27 at 0x80167170, 0x7A0 bytes each; [stage.<n>] */
    { "stage_place", "Scenery", 0x80167170u, 0x1C, 27 * 20, { 27, 20, 0 }, 2, 0, k_stage_place, NF(k_stage_place), k_place_groups, -1,
      "The 20 scenery objects of each of the 27 stages (the maps of the missions; stage n loads Model/LOCALnn.MRG).",
      V2("stage", 1, "place.%d.", 0x7A0, 0x1C, 0, "Stages", 0, NULL, NULL) },
    { "stage_fog", "Fog", 0x80167170u + 0x230u, 0x1D0, 27 * 3, { 27, 3, 0 }, 2, 0, k_fog, NF(k_fog), k_one_group, -1,
      "The fog of each stage at its three times of day. The map blends from one to the next as its clock runs (they start at 07:00, "
      "17:00 and 19:00; the colour and the end distance move to the next one in the last hour, at night the last two hours).",
      V2("stage", 1, "env.%d.", 0x7A0, 0x1D0, 0, "Stages", 0, NULL, NULL) },
    { "stage_light", "Lights", 0x80167170u + 0x240u, 0x38, 27 * 3 * 8, { 27, 3, 8 }, 3, 0, k_stage_light, NF(k_stage_light),
      k_light_groups, -1,
      "The lights of each stage at its three times of day. The map uses only lights 0, 1 and 2 (ambient, infinite, point) and blends "
      "their colour and position, and the point light's ref_br and ref_dist, from one time to the next.",
      V2("stage", 1, "env.%d.light.%d.", 0x7A0, 0x1D0, 0x38, "Stages", 0, NULL, NULL) },

    /* missions: MissionDef arrays of 22, 21 and 10 (Yugi, Seto, Joey); [mission.<story>.<n>] */
    { "mission", "Missions", 0x80159118u, 0x8E, 3 * 22, { 3, 22, 0 }, 2, 0, k_mission, NF(k_mission), k_mission_groups, -1,
      "The missions of the three stories: the stage, and which of the player's units may or must go.",
      V2("mission", 2, "", 0, 0x8E, 0, "Missions", 0, k_mission_addr, k_mission_rows) },
    { "enemy", "Enemy armies", 0x80159118u + 6u, 0x11, 3 * 22 * 8, { 3, 22, 8 }, 3, 0, k_enemy, NF(k_enemy), k_unit_groups, -1,
      "The enemy army of each mission: eight units, each a marshal and three monsters with levels and items.",
      V2("mission", 2, "enemy.%d.", 0, 0x8E, 0x11, "Missions", 0, k_enemy_addr, k_mission_rows) },
    { "start_unit", "Start units", 0x8015B000u, 0x11, 3 * 10, { 3, 10, 0 }, 2, 0, k_start_unit, NF(k_start_unit), k_unit_groups, -1,
      "The player's ten units at the start of each story (unit n is formation n; its monsters become the player's).",
      V2(NULL, 0, NULL, 0xAA, 0x11, 0, "Missions", 0, NULL, NULL) },
    { "debug_duel", "Debug duels", 0x8015AE80u, 0x13, 2 * 10, { 2, 10, 0 }, 2, 0, k_debug_duel, NF(k_debug_duel), k_unit_groups, -1,
      "The duels of the debug menu (set 0 offers entries 0 to 6, set 1 entries 0 to 9): an opponent unit and two debug values. Not "
      "reachable in normal play.",
      V2(NULL, 0, NULL, 0xBE, 0x13, 0, "Missions", 0, NULL, NULL) },
    { "mission_count", "Mission counts", 0x8015AFFCu, 1, 3, { 0, 0, 0 }, 0, 0, k_mission_count, 1, k_one_group, -1,
      "How many missions each story has (22, 21, 10). Not editable: the mission arrays have exactly that many records, one story's "
      "right after the other's, and each story has that many mission scripts on the disc, so a larger count would read the next "
      "story's missions and a smaller one cuts the story short. Shown for reference.",
      V2(NULL, 0, NULL, 0, 0, 0, "Missions", 1, NULL, NULL) },
};

void fkd_row_ids(const FkdTable* t, int row, int ids[3])
{
    ids[0] = ids[1] = ids[2] = 0;
    if (t->ndim <= 1) {
        ids[0] = row;
    } else if (t->ndim == 2) {
        ids[0] = row / t->dims[1];
        ids[1] = row % t->dims[1];
    } else {
        ids[0] = row / (t->dims[1] * t->dims[2]);
        ids[1] = (row / t->dims[2]) % t->dims[1];
        ids[2] = row % t->dims[2];
    }
}

int fkd_row_exists(const FkdTable* t, int row)
{
    int ids[3];

    if (row < 0 || row >= t->rows) {
        return 0;
    }
    if (t->seg_rows == NULL) {
        return 1;
    }
    fkd_row_ids(t, row, ids);
    return ids[1] < t->seg_rows[ids[0]];
}

uint32_t fkd_field_addr(const FkdTable* t, int row, const FkdField* f)
{
    int ids[3], k;
    uint32_t a;

    if (f->width == 0) {
        return 0;
    }
    if (f->ext_addr != 0) {
        return f->ext_addr + (uint32_t)row * f->ext_stride + f->off;
    }
    if (t->seg_addr == NULL && t->strides[0] == 0) {
        return t->addr + (uint32_t)row * t->stride + f->off;
    }
    fkd_row_ids(t, row, ids);
    a = t->seg_addr != NULL ? t->seg_addr[ids[0]] : t->addr + (uint32_t)ids[0] * t->strides[0];
    for (k = 1; k < t->ndim && k < 3; k++) {
        a += (uint32_t)ids[k] * t->strides[k];
    }
    return a + f->off;
}

int fkd_table_count(void)
{
    return (int)(sizeof(k_tables) / sizeof(k_tables[0]));
}

const FkdTable* fkd_table_at(int i)
{
    return i >= 0 && i < fkd_table_count() ? &k_tables[i] : NULL;
}

const FkdTable* fkd_table_find(const char* key)
{
    int i;

    for (i = 0; i < fkd_table_count(); i++) {
        if (strcmp(k_tables[i].key, key) == 0) {
            return &k_tables[i];
        }
    }
    return NULL;
}

int fkd_field_find(const FkdTable* t, const char* key)
{
    int i;

    for (i = 0; i < t->nf; i++) {
        if (strcmp(t->f[i].key, key) == 0) {
            return i;
        }
    }
    return -1;
}

void fkd_field_range(const FkdField* f, char* out, size_t n)
{
    if (f->width == 0) {
        snprintf(out, n, "text");
    } else if (f->type == FKD_T_F32) {
        snprintf(out, n, "any finite number");
    } else if (f->type == FKD_T_RGBA) {
        snprintf(out, n, "a colour: #RRGGBBAA, or [r, g, b, a] in files");
    } else if (f->type == FKD_T_LDESC) {
        snprintf(out, n, "a 32-bit word (a float or an integer, by the light's type)");
    } else if (f->width == 4) {
        snprintf(out, n, "0 to 0xFFFFFFFF");
    } else if (f->type == FKD_T_HEX && f->special < 0) {
        snprintf(out, n, "0x%X to 0x%X", (unsigned)f->min, (unsigned)f->max);
    } else if (f->special >= 0) {
        snprintf(out, n, "%d to %d, or %d (none)", (int)f->min, (int)f->max, (int)f->special);
    } else {
        snprintf(out, n, "%d to %d", (int)f->min, (int)f->max);
    }
}
