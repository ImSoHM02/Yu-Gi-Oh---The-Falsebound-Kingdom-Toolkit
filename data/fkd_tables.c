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

enum { MG_TEXT, MG_GENERAL, MG_STATS, MG_SIZE, MG_ANIM, MG_PASSIVE, MG_SPECIAL, MG_TRAITS };
static const char* const k_monster_groups[] = { "Text", "General", "Stats", "Size", "Animation", "Passive ability", "Special attack", "Traits", NULL };

#define TRAIT(i)                                                                                                                       \
    U8("trait." #i ".req_level", "Trait " #i " level", 0x2E + 4 * i, MG_TRAITS, 0, 99,                                                 \
       "The trait is active once the monster has reached this level; 0 = no trait."),                                                \
        U8E("trait." #i ".kind", "Trait " #i " kind", 0x2F + 4 * i, MG_TRAITS, 0, 255, FKD_EN_TRAIT_KIND,                            \
            "Trait kind. Seen: 0 speed -1, 1 status at battle start, 2 immune, 3 attack bonus, 4 move kind reset, 5 and 6 terrain "      \
            "tests, 7-13 bonus on terrain 0-6, 14 night bonus, 15 critical +10, 0x15 reduced damage taken. The name shown is the "        \
            "game's description of the kind (message 0x7FE + kind)."),                                                                  \
        U16("trait." #i ".value", "Trait " #i " value", 0x30 + 4 * i, MG_TRAITS, 0, 0xFFFF,                                            \
            "Argument of the trait: kind 3 adds it to the attack, kind 1 passes it to the status code.")

static const FkdField k_monster[] = {
    TEXT("name", "Name", MG_TEXT, 0xB7, 1, 0, 0, "The monster's name (message 0xB7 + id)."),
    BITS("unk0_hi", "Icon class", 0x00, 1, 4, 4, MG_GENERAL, 0, 15,
         "High nibble of byte 0: the monster's icon class (icon index - 0xB, drawn in the status window); passive abilities 1-7 give a "
         "bonus against a class."),
    BITS("growth_class", "Growth class", 0x00, 1, 0, 4, MG_GENERAL, 0, 11, "Row of the growth table (12 classes x 20 level groups)."),
    BITS("slot_mask", "Slot mask", 0x01, 1, 4, 4, MG_GENERAL, 0, 15,
         "Bit n set: usable in unit slot n. Bit 2: the monster is given at the start of challenge mode."),
    BITS("energy", "Energy", 0x01, 1, 0, 4, MG_STATS, 0, 12, "Starting energy (action points), 0 to 12."),
    BITS("move_kind", "Move kind", 0x02, 1, 4, 4, MG_GENERAL, 0, 15, "Movement kind on the map."),
    BITS("speed", "Speed", 0x02, 1, 0, 4, MG_GENERAL, 0, 4, "Map speed class, 0 to 4."),
    U8("size_class", "Size class", 0x03, MG_SIZE, 0, 255, "High nibble x unit scale = the unit's radius on the map."),
    U8("unk4", "Byte 04", 0x04, MG_GENERAL, 0, 255, "Copied to a battle stat (clamped 0 to 99); meaning not known."),
    U8("unk5", "Byte 05", 0x05, MG_GENERAL, 0, 255, "Copied to the roster entry; meaning not known."),
    U8("aff.0", "Affinity 0", 0x06, MG_STATS, 0, 255, "First of the three affinity values compared with the marshal's."),
    U8("aff.1", "Affinity 1", 0x07, MG_STATS, 0, 255, "Second affinity value."),
    U8("aff.2", "Affinity 2", 0x08, MG_STATS, 0, 255, "Third affinity value."),
    U8("unk9", "Byte 09", 0x09, MG_GENERAL, 0, 255, "Not known."),
    U8("unkA", "Byte 0A", 0x0A, MG_GENERAL, 0, 255, "Used by the card screens."),
    U8("unkB", "Byte 0B", 0x0B, MG_GENERAL, 0, 255, "Used by the card screens (list number)."),
    { "fx_module", "Special module", 0x0C, 2, 4, 12, 0, FKD_EN_FX_MODULE, MG_SPECIAL, 0, 310, 0xFFF, 0, 0, 0, 0, 0, 0,
      "Effect module of the special attack: slot n of effect/Z_MODULE.MRG (z000..z310); 4095 = none." },
    BITS("fx_arg", "Module argument", 0x0C, 2, 0, 4, MG_SPECIAL, 0, 15, "4-bit argument passed to the effect module."),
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
    U8("pas.req_level", "Passive level", 0x22, MG_PASSIVE, 0, 99, "The passive ability is active from this level on; 0 = none."),
    U8E("pas.kind", "Passive kind", 0x23, MG_PASSIVE, 0, 255, FKD_EN_PAS_KIND,
        "0 status effect on hit, 1-7 attack bonus against icon class kind - 1, 8 raises the target's initiative value, 9 may drain "
        "energy."),
    U16("pas.value", "Passive value", 0x24, MG_PASSIVE, 0, 0xFFFF, "Value of the passive ability."),
    U8("fx.req_level", "Special level", 0x26, MG_SPECIAL, 0, 99, "The special attack is usable from this level on; 0 = none."),
    U8("fx.target_kind", "Special target kind", 0x27, MG_SPECIAL, 0, 255, "4 = the special attack uses the second target filter."),
    U8E("fx.target_mode", "Special target mode", 0x28, MG_SPECIAL, 0, 255, FKD_EN_TARGET_MODE,
        "Which monsters the special attack targets (the same codes as a skill card's target mode)."),
    U8("fx.eff_up", "Special raises", 0x29, MG_SPECIAL, 0, 255, "Nonzero: the special effect adds its value to the target's stat; 0: subtracts."),
    U16("fx.eff_val", "Special value", 0x2A, MG_SPECIAL, 0, 0xFFFF, "First value of the special effect."),
    U16("fx.eff_val2", "Special value 2", 0x2C, MG_SPECIAL, 0, 0xFFFF, "Second value of the special effect."),
    TRAIT(0),
    TRAIT(1),
    TRAIT(2),
    { "card_number", "Card number", 0, 2, 0, 16, 0, FKD_EN_CARD_NUMBER, MG_GENERAL, 0, 9999, NOSPEC, 0x80179092u, 2, 0, 0, 0, 0,
      "Card number (u16 table at 0x80179092). The key to the monster's model and picture: the first monster with a card number "
      "owns the record of MONSTER.MRG / PICTURE.MRG, so two monsters with one number share model and picture. 9999 = none." },
    TEXT("special1_name", "Special 1 name", MG_TEXT, 0x1AB, 1, 0, 0, "Name of the first special attack (message 0x1AB + id)."),
    TEXT("special1_desc", "Special 1 text", MG_TEXT, 0x690, 1, 0, 0xB7, "Description of the first special attack (0x690 + id, ids up to 0xB6)."),
    TEXT("special2_name", "Special 2 name", MG_TEXT, 0x266, 1, 0, 0, "Name of the second special attack (message 0x266 + id)."),
    TEXT("special2_desc", "Special 2 text", MG_TEXT, 0x747, 1, 0, 0xB7, "Description of the second special attack (0x747 + id, ids up to 0xB6)."),
    TEXT("trait.0.name", "Trait 0 name", MG_TEXT, 0x321, 3, 0, 0, "Name of trait 0 (message 0x321 + id * 3)."),
    TEXT("trait.1.name", "Trait 1 name", MG_TEXT, 0x321, 3, 1, 0, "Name of trait 1 (message 0x321 + id * 3 + 1)."),
    TEXT("trait.2.name", "Trait 2 name", MG_TEXT, 0x321, 3, 2, 0, "Name of trait 2 (message 0x321 + id * 3 + 2)."),
};

/* ---- marshals --------------------------------------------------------------------------------------------------------------- */

enum { RG_TEXT, RG_GENERAL, RG_STATS };
static const char* const k_marshal_groups[] = { "Text", "General", "Stats", NULL };

static const FkdField k_marshal[] = {
    TEXT("name", "Name", RG_TEXT, 0x172, 1, 0, 0, "The marshal's name (message 0x172 + id)."),
    BITS("growth_class", "Growth class", 0x00, 1, 4, 4, RG_GENERAL, 0, 9, "Row of the marshal growth table (10 classes)."),
    BITS("stat_a", "Stat A", 0x00, 1, 0, 4, RG_STATS, 0, 10, "Initial stat A (0 to 10): ATK/DEF bonus row of the affinity table."),
    BITS("stat_b", "Stat B", 0x01, 1, 4, 4, RG_STATS, 0, 10, "Initial stat B (0 to 10): HP bonus row."),
    BITS("stat_c", "Stat C", 0x01, 1, 0, 4, RG_STATS, 0, 10, "Initial stat C (0 to 10): energy bonus row."),
    U8("aff.0", "Affinity 0", 0x02, RG_STATS, 0, 255, "First affinity value, compared with the monsters'."),
    U8("aff.1", "Affinity 1", 0x03, RG_STATS, 0, 255, "Second affinity value."),
    U8("aff.2", "Affinity 2", 0x04, RG_STATS, 0, 255, "Third affinity value."),
    U8("unk5", "Byte 05", 0x05, RG_GENERAL, 0, 255, "Not known."),
    U8("ability_level", "Ability level", 0x06, RG_GENERAL, 0, 255, "Level at which the marshal's ability becomes active; 0 = none."),
    U8("ability", "Ability", 0x07, RG_GENERAL, 0, 255, "Ability kind (4 is a special case in the battle code)."),
    U8("unk8.0", "Byte 08", 0x08, RG_GENERAL, 0, 255, "Not known."),
    U8("unk8.1", "Byte 09", 0x09, RG_GENERAL, 0, 255, "Not known."),
};

/* ---- skill cards -------------------------------------------------------------------------------------------------------------- */

enum { SG_TEXT, SG_GENERAL, SG_SHOP, SG_EFFECT };
static const char* const k_skill_groups[] = { "Text", "General", "Shop", "Effect", NULL };

static const FkdField k_skill[] = {
    TEXT("name", "Name", SG_TEXT, 0x552, 1, 0, 0, "The card's name (message 0x552 + id)."),
    U8("unk0", "Byte 00", 0x00, SG_GENERAL, 0, 255, "Not known."),
    BITSE("category", "Category", 0x01, 1, 4, 4, SG_GENERAL, 0, 15, FKD_EN_SKILL_CATEGORY,
          "0 = permanent stat card (adds its value to ATK), 5-9 = usable attack cards that add the user's power, others usable items."),
    BITSE("target_mode", "Target mode", 0x01, 1, 0, 4, SG_GENERAL, 0, 15, FKD_EN_TARGET_MODE,
          "Which monsters the card targets (0-13, shared with the special attacks)."),
    U8E("effect", "Effect", 0x02, SG_EFFECT, 0, 255, FKD_EN_SKILL_EFFECT, "0 heal %, 1 revive, 3 status related, 6 combination, ..."),
    U8("sub_effect", "Sub effect", 0x03, SG_EFFECT, 0, 255, "4 grants +1 speed and +10 to a battle stat."),
    U16("value", "Value", 0x04, SG_EFFECT, 0, 0xFFFF, "Percentage or stat amount."),
    U16("value2", "Value 2", 0x06, SG_EFFECT, 0, 0xFFFF, "Second value."),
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
    U8("unk3", "Byte 3", 3, 0, 0, 255, "Not known."),
    U8("energy", "Energy", 4, 0, 0, 255, "Energy added every fifth level (capped at 12)."),
};

static const FkdField k_exp[] = {
    U16("level", "Experience", 0, 0, 0, 0xFFFF, "Experience needed for the level (the level is the highest whose threshold is reached)."),
};

static const FkdField k_marshal_growth[] = {
    U8("period.0", "Stat A", 0, 0, 0, 255, "Growth period of stat A for the class."),
    U8("period.1", "Stat B", 1, 0, 0, 255, "Growth period of stat B."),
    U8("period.2", "Stat C", 2, 0, 0, 255, "Growth period of stat C."),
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

static const FkdTable k_tables[] = {
    { "monster", "Monsters", 0x80175540u, 0x3A, 0xBB, { 0xBB, 0 }, 1, 0, k_monster, (int)(sizeof(k_monster) / sizeof(k_monster[0])),
      k_monster_groups, 0xB7, "The 187 monsters (ids 0 to 0xBA): 0..0xB0 playable, 0xB4..0xB6 the Gods' second forms, the rest cut-scene and title models." },
    { "skill", "Skill cards", 0x801788BEu, 0x0E, 0x3D, { 0x3D, 0 }, 1, 0, k_skill, (int)(sizeof(k_skill) / sizeof(k_skill[0])), k_skill_groups,
      0x552, "The 61 skill and magic cards." },
    { "marshal", "Marshals", 0x80177F9Eu, 0x0A, 0x39, { 0x39, 0 }, 1, 0, k_marshal, (int)(sizeof(k_marshal) / sizeof(k_marshal[0])),
      k_marshal_groups, 0x172, "The 57 marshals." },
    { "growth", "Monster growth", 0x801782A0u, 5, 240, { 12, 20 }, 2, 0, k_growth, (int)(sizeof(k_growth) / sizeof(k_growth[0])), k_one_group,
      -1, "Level-up growth: 12 classes (a monster's growth class) x 20 groups of five levels." },
    { "exp", "Experience", 0x801781D8u, 2, 100, { 0, 0 }, 0, 1, k_exp, 1, k_one_group, -1,
      "Experience needed for levels 1 to 100 (monsters and marshals)." },
    { "marshal_growth", "Marshal growth", 0x80178750u, 3, 10, { 10, 0 }, 1, 0, k_marshal_growth, 3, k_one_group, -1,
      "Marshal growth: per class, the growth period of the three stats." },
    { "affinity", "Affinity bonus", 0x8017876Eu, 10, 33, { 3, 11 }, 2, 0, k_affinity, 5, k_one_group, -1,
      "Affinity bonuses: per stat (A = ATK/DEF, B = HP, C = energy) and stat value 0 to 10, the bonus for each of the five buckets." },
    { "affinity_thresholds", "Affinity thresholds", 0x801788B8u, 1, 5, { 0, 0 }, 0, 0, k_affinity_thresholds, 1, k_one_group, -1,
      "The five thresholds that bucket the difference between a monster's and its marshal's affinity values." },
};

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
    } else if (f->special >= 0) {
        snprintf(out, n, "%d to %d, or %d (none)", (int)f->min, (int)f->max, (int)f->special);
    } else {
        snprintf(out, n, "%d to %d", (int)f->min, (int)f->max);
    }
}
