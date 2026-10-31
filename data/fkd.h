/*
 * fkd: the data and text editor engine of the Falsebound Kingdom Toolkit (the Text & Data tab, data_tab.cpp, and the command-line
 * tool fk_data, fk_data.c; DATA.md). Plain C, no Aurora, no game code.
 *
 * Everything it edits lives in main.dol's .rodata, at fixed addresses of the USA game (GYFEA4):
 *   - the static tables: monsters (MonsterDef, 0x3A bytes x 187 at 0x80175540), their card numbers (u16 x 0xBC at 0x80179092),
 *     marshals (MarshalDef, 10 x 57 at 0x80177F9E), skill cards (SkillDef, 14 x 61 at 0x801788BE), the experience table
 *     (u16 x 100 at 0x801781D8), the monster growth table (5 x 240 at 0x801782A0), the marshal growth table (3 x 10 at 0x80178750),
 *     the affinity bonuses (u16 x 3 x 11 x 5 at 0x8017876E) and thresholds (u8 x 5 at 0x801788B8);
 *   - the scene tables: arenas (ArenaDef, 0x990 bytes x 20 at 0x8015B230: scenery placements, fog and lights of three times of
 *     day, the battle camera) and stages (StageDef, 0x7A0 x 27 at 0x80167170: placements, fog, lights), shown as several views
 *     (placements, fog, lights, camera) that share the export section [arena.<n>] / [stage.<n>];
 *   - the missions (MissionDef, 0x8E bytes, arrays of 22, 21 and 10 at 0x80159118, 0x80159D4C, 0x8015A8F4) with their enemy
 *     armies (UnitSetup x 8 each), the start units (UnitSetup x 3 x 10 at 0x8015B000), the debug duels (0x8015AE80) and, read-only,
 *     the mission counts (u8 x 3 at 0x8015AFFC);
 *   - the text bank: 4,791 messages, a table of u32 start indexes at 0x800ECAA0 (in u16 units) into a blob of u16 glyph codes at
 *     0x800F157C (0x57940 bytes, 179,360 codes; the retail bank fills it exactly). A message is a run of codes; bit 15 marks its
 *     last code. Bit 14 would mark a reference node; the retail bank has none and this engine never writes one.
 *
 * Field layouts are the game's own (the types MonsterDef, MarshalDef, SkillDef, GrowthRec in the game's headers; big-endian, bit-fields
 * from the most significant bit). Values are read from and written to a copy of main.dol; edits never move or grow a section.
 *
 * Text: a message is edited as a string in the toolkit's notation (printable ASCII, a line break for the game's newline glyph,
 * `[n]` for any glyph code n, `[[` for a literal '['), plus a "wide" flag: the game has two ASCII glyph sets, half-width (12 pixels,
 * what almost every message uses) and full-width (24 pixels, 39 headings). The output repacks the blob in message order inside its
 * own region and rewrites the start table: when it can, every unedited message stays where it is and an edited one goes into its own
 * place or into room that shorter edits freed (small patches); else the messages are repacked in order; when the edited text no
 * longer fits that way, identical messages and messages that end another message are stored once and shared (the game reads every message through the start table, so two entries may point at the same
 * codes). Anything that still does not fit is refused.
 */
#ifndef FKD_H
#define FKD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FKD_DOL_SIZE 0x18C200u
#define FKD_TEXT_MESSAGES 4791
#define FKD_TEXT_INDEX_ADDR 0x800ECAA0u
#define FKD_TEXT_BLOB_ADDR 0x800F157Cu
#define FKD_TEXT_BLOB_UNITS 179360u /* 0x57940 bytes */
#define FKD_TEXT_MAX_GLYPHS 255     /* the game expands a message into buffers of at most 0x100 (some 0x12C) codes */
#define FKD_TEXT_FIRST_EDITABLE 4   /* messages 0..3 are the newline, the space and the two ASCII glyph sets */

/* ---- small buffers and diagnostics ---------------------------------------------------------------------------------------- */

typedef struct FkdBuf {
    char* p;
    size_t n, cap;
} FkdBuf;

void fkd_buf_free(FkdBuf* b);
void fkd_buf_printf(FkdBuf* b, const char* fmt, ...);
void fkd_buf_puts(FkdBuf* b, const char* s);

typedef struct FkdMsg {
    int line;   /* 1-based line of the input file, 0 = none */
    int level;  /* 0 note, 1 warning, 2 error */
    char text[300];
} FkdMsg;

typedef struct FkdDiag {
    FkdMsg* v;
    int n, cap;
    int errors, warnings;
} FkdDiag;

void fkd_diag_free(FkdDiag* d);
void fkd_diag(FkdDiag* d, int level, int line, const char* fmt, ...);

/* ---- the tables ------------------------------------------------------------------------------------------------------------ */

typedef enum FkdEnum {
    FKD_EN_NONE = 0,
    FKD_EN_FX_MODULE,   /* effect module of Z_MODULE.MRG: z000..z310, 0xFFF = none */
    FKD_EN_TRAIT_KIND,  /* named by the game's own description (message 0x7FE + kind) */
    FKD_EN_PAS_KIND,    /* passive ability kind */
    FKD_EN_TARGET_MODE, /* special-attack / skill target mode */
    FKD_EN_SKILL_CATEGORY,
    FKD_EN_SKILL_EFFECT,
    FKD_EN_CARD_NUMBER, /* 9999 = none */
    FKD_EN_FLAG,        /* 0 / 1 */
    FKD_EN_MONSTER,     /* monster id: its name */
    FKD_EN_MARSHAL,     /* marshal index: its name; 0x39 and up = no unit */
    FKD_EN_SKILL,       /* skill card id: its name; 0xFF = none */
    FKD_EN_FOG_TYPE,    /* 0 none, 1 linear, 2 exp, 3 exp2, 4 reverse exp, 5 reverse exp2 */
    FKD_EN_LIGHT_FLAGS, /* high nibble the light type, low bits diffuse / specular / alpha / shadow */
    FKD_EN_UNIT_MASK,   /* bit n = the player's unit n */
    FKD_EN_MODEL_ID,    /* scenery model id, 9999 = unused */
    FKD_EN_PLACE_FLAGS, /* ModelPlacement byte 0x0E: visible / sometimes visible per time of day */
    FKD_EN_PLACE_FLAGS_F, /* ModelPlacement byte 0x0F: fog and shadow per time of day */
    FKD_EN_STORY,       /* 0 Yugi, 1 Seto, 2 Joey */
    FKD_EN_CLASS,       /* monster class: 0 Dragon .. 6 Machine */
    FKD_EN_MOVE_KIND,   /* 0 flying, 1 walking, 2 swimming */
    FKD_EN_FX_KIND,     /* the special attack's effect kind 0..8 */
    FKD_EN_ABILITY,     /* marshal ability: its name (message 0x29 + ability) */
    FKD_EN_SUB_EFFECT,  /* a skill card's sub effect: what it means depends on the card's category and effect (fkd_value_name) */
    FKD_EN_COUNT
} FkdEnum;

/* How a value is stored and shown. Every value is handled as its raw bits in an int32 (fkd_get / fkd_set); the type says how to
 * read them. */
typedef enum FkdType {
    FKD_T_INT = 0, /* an integer (signed when sgn), shown in decimal */
    FKD_T_HEX,     /* an integer shown in hex (masks, flag bytes) */
    FKD_T_F32,     /* a 32-bit float (width 4) */
    FKD_T_RGBA,    /* a GXColor, 4 bytes r g b a (width 4); shown as #RRGGBBAA, written to files as [r, g, b, a] */
    FKD_T_LDESC    /* one 32-bit word of a light's description: a float or an integer depending on the light's type (the row's
                      member "flags", high nibble); raw bits in files, a float literal there sets the float */
} FkdType;

typedef struct FkdField {
    const char* key;    /* member path, as in an exported file: "base_atk", "trait.1.kind"; text columns: "name" */
    const char* label;  /* column header */
    uint16_t off;       /* byte offset in the row (or in the ext table) */
    uint8_t width;      /* 1, 2 or 4 bytes (big-endian); 0 = a text column (a message of the text bank) */
    uint8_t shift;      /* bit-field: value = (raw >> shift) & ((1 << bits) - 1) */
    uint8_t bits;       /* 8 * width for a whole value */
    uint8_t sgn;
    uint8_t en;         /* FkdEnum */
    uint8_t group;      /* column group (FkdTable.groups) */
    int32_t min, max;   /* values the editor accepts (inside the bit width); not used for 4-byte values */
    int32_t special;    /* one more accepted value outside min..max (0xFFF "none" of fx_module), -1 = none */
    uint32_t ext_addr;  /* != 0: the member lives at ext_addr + row * ext_stride + off, not in the table */
    uint16_t ext_stride;
    uint16_t text_base; /* text column: message id = text_base + row * text_mul + text_add */
    uint8_t text_mul, text_add;
    uint16_t text_rows; /* text column: exists for rows < text_rows (0 = every row) */
    const char* doc;    /* what the member does, as far as it is known */
    uint8_t type;       /* FkdType */
} FkdField;

typedef struct FkdTable {
    const char* key;        /* "monster" (export sections [monster.42]); also the name of the view */
    const char* title;      /* "Monsters" */
    uint32_t addr;          /* the first row */
    uint32_t stride;        /* bytes per row (when strides[0] is 0) */
    int rows;
    int dims[3];            /* ids of a row: rows = dims[0] (ndim 1), dims[0] * dims[1] (ndim 2), dims[0] * dims[1] * dims[2] */
    int ndim;               /* 0: one section, the row is an index in the key ("level.5"); 1 to 3 */
    int first;              /* ndim 0: the index of row 0 in the key (1 for the experience levels) */
    const FkdField* f;
    int nf;
    const char* const* groups; /* column group names */
    int name_text;          /* rows are named by message name_text + row (-1: by a formula, fkd_row_name) */
    const char* doc;
    /* v2: tables that are views of a part of a larger record (the arena's placements, its lights...) */
    const char* section;    /* NULL: the key; else the table name of the export section ("arena": [arena.3]) */
    int nsec;               /* how many leading ids name the section (0: all of them) */
    const char* prefix;     /* the member keys' prefix, a printf format of the remaining ids ("env.%d.light.%d.") */
    uint32_t strides[3];    /* strides[0] != 0: row address = addr + sum(ids[k] * strides[k]) */
    const char* category;   /* the view group the tab shows the table in */
    int readonly;           /* shown, never edited, written or read from edits files; `doc` says why */
    const uint32_t* seg_addr; /* != NULL: ids[0] picks the base address (missions: one array per story); strides[0] unused */
    const uint8_t* seg_rows;  /* != NULL: rows whose ids[1] >= seg_rows[ids[0]] do not exist */
} FkdTable;

int fkd_table_count(void);
const FkdTable* fkd_table_at(int i);
const FkdTable* fkd_table_find(const char* key);
/* The field index of `key` in `t` (-1 when unknown). */
int fkd_field_find(const FkdTable* t, const char* key);
/* The range of a field as text: "0 to 4", "0 to 310, or 4095 (none)", "any finite number". */
void fkd_field_range(const FkdField* f, char* out, size_t n);
/* The ids of a row (ids[0] first; unused ones 0), and whether the row exists (the mission tables have fewer missions in some
 * stories than the grid's width). */
void fkd_row_ids(const FkdTable* t, int row, int ids[3]);
int fkd_row_exists(const FkdTable* t, int row);
/* The address of a field of a row in the game's memory (0 for a text column). */
uint32_t fkd_field_addr(const FkdTable* t, int row, const FkdField* f);

/* ---- the database: one main.dol, its original and the edits ----------------------------------------------------------- */

typedef struct FkdDb FkdDb;

/* Opens a copy of main.dol (bytes are copied). Refused unless its section layout is the USA game's (any SHA-1 is accepted: a DOL
 * that was already edited opens with its own values as the originals; fkd_db_retail tells). */
FkdDb* fkd_db_open(const uint8_t* dol, size_t size, char* err, size_t err_size);
void fkd_db_free(FkdDb* db);
int fkd_db_retail(const FkdDb* db);
/* The original bytes, and the bytes with the table edits (the text region is only rebuilt by fkd_build). */
const uint8_t* fkd_db_orig(const FkdDb* db, size_t* size);
/* Bytes of the original DOL at a GameCube address (NULL outside the sections). */
const uint8_t* fkd_db_at(const FkdDb* db, uint32_t addr, size_t len);
/* The same bytes with the table edits (the text region as the disc has it until fkd_build). */
const uint8_t* fkd_db_cur_at(const FkdDb* db, uint32_t addr, size_t len);

/* Row names: "Blue-Eyes White Dragon (Azrael)", "class 2, levels 6-10", "level 5". */
void fkd_row_name(const FkdDb* db, const FkdTable* t, int row, char* out, size_t n);
/* The section name of a row ("monster.42", "growth.2.1", "exp") and the key of a field in it ("base_atk", "level.5"). */
void fkd_row_section(const FkdTable* t, int row, char* out, size_t n);
void fkd_field_key(const FkdTable* t, int row, const FkdField* f, char* out, size_t n);

/* Values. `orig` = 1 reads the original. Text columns are not values (use fkd_text_*: fkd_field_message gives the message id). */
int32_t fkd_get(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int orig);
/* Checks a value for a field; 0 and a reason otherwise. */
int fkd_check(const FkdTable* t, const FkdField* f, int64_t value, char* why, size_t n);
/* Sets a value (checked); returns 0 and a reason when refused. A battle camera mask is also checked with the arena's other masks
 * (fkd_arena_masks_check) unless an edits file is being applied (fkd_arena_batch). */
int fkd_set(FkdDb* db, const FkdTable* t, int row, const FkdField* f, int64_t value, char* why, size_t n);

/* New monsters in the unit tables (start units, mission enemies, debug duels): a monster member may hold a new monster's id (187 to
 * 9999 without the reserved 255, 439, 530 and 531), which only a mod folder carries. main.dol's byte cannot hold it, so fkd_set keeps
 * such a value apart (the byte keeps the disc's value; fkd_get, fkd_changed and the edits files see the id) and fkd_build leaves it
 * out: a caller that builds a disc output refuses when fkd_wide_count is not 0, and the mod folder writes the values of fkd_wide_at. */
#define FKD_NEWMON_FIRST 187
#define FKD_NEWMON_LAST 9999
/* A debug duel's arena (scene_arg) may be a mod's arena (19 to 49) the same way: a disc battle there would hang or crash. */
#define FKD_ARENA_MOD_FIRST 19
#define FKD_ARENA_MOD_LAST 49
int fkd_is_wide_id(const FkdField* f, int64_t v);
int fkd_wide_count(const FkdDb* db);
int fkd_wide_at(const FkdDb* db, int i, const FkdTable** t, int* row, const FkdField** f, int32_t* v);

/* The battle camera's cursor masks of an arena (the arena_camera table: Mask row 0-2, Mask B, Mask C). The game hangs at the start of
 * every battle in an arena whose masks let its cursor search run for ever: row 1 must allow a position 0 to 9, some row the start
 * position (2 in arenas 14, 17 and 18, else 3), masks B and C a position 0 to 4. fkd_arena_masks_ok checks five masks;
 * fkd_arena_masks_check checks an arena's current masks (masks equal to the original's always pass: the original arena 19 has none);
 * 0 and a reason when they would hang the game. */
int fkd_is_arena_mask(const FkdTable* t, const FkdField* f);
int fkd_arena_masks_ok(int arena, const uint16_t m[5], char* why, size_t n);
int fkd_arena_masks_check(const FkdDb* db, int arena, char* why, size_t n);
/* While on, fkd_set leaves the mask check to the caller (an edits file sets the masks one by one; their end state counts). */
void fkd_arena_batch(FkdDb* db, int on);
int fkd_changed(const FkdDb* db, const FkdTable* t, int row, const FkdField* f);
void fkd_revert(FkdDb* db, const FkdTable* t, int row, const FkdField* f);
/* The message of a text column for a row, or -1 when the column has no message for that row. */
int fkd_field_message(const FkdTable* t, int row, const FkdField* f);
/* The name of an enum value ("z112", "none", the game's description of a trait kind); "" when there is none. */
void fkd_enum_name(const FkdDb* db, int en, int32_t value, char* out, size_t n);
/* The same for a value of a row: members whose meaning depends on another member of the row (a skill card's target mode and sub
 * effect, by its category and effect) are named for that row; any other member as fkd_enum_name. */
void fkd_value_name(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int32_t value, char* out, size_t n);
/* A value as the editor shows it and takes it back: "1500", "0x00F0", "-12.5", "#FF8020FF"; for a light description word, as the
 * row's light type reads it. `orig` = 1 reads the original light type. */
void fkd_format(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int32_t raw, char* out, size_t n);
/* Reads a value typed into the editor (numbers, 0x.., floats, #RRGGBB[AA], "r g b a", the enum names fkd_enum_name gives for
 * monsters, marshals, skills and "none"). Returns 1 and the raw bits, or 0 and the reason. The range is not checked here. */
int fkd_parse(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, const char* text, int64_t* raw, char* why, size_t n);
/* What a light description word is for the row's light type ("ref_br", "cutoff", "a0"...; "unused"). */
const char* fkd_ldesc_name(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int* is_float);
/* A float value as files write it: "%.9g", with ".0" added to whole numbers. */
void fkd_format_float(float v, char* out, size_t n);

/* ---- text ------------------------------------------------------------------------------------------------------------------- */

/* Glyph codes of a message (bit 15 cleared); returns the count (0 for a bad id). `orig` = 1: the original. */
int fkd_text_codes(const FkdDb* db, int id, int orig, uint16_t* out, int max);
/* A message in the notation ("Line one\nLine two", wide = 1 for full-width text). Returns 0 for a bad id. */
int fkd_text_get(const FkdDb* db, int id, int orig, FkdBuf* out, int* wide);
/* Notation <-> glyph codes. `codes_to_text` writes a line break for the newline glyph; `text_to_codes` takes a line break or [100]. */
void fkd_codes_to_text(const FkdDb* db, const uint16_t* codes, int n, FkdBuf* out, int* wide);
int fkd_text_to_codes(const FkdDb* db, const char* text, int wide, uint16_t* out, int max, char* why, size_t why_size);
/* Sets a message from codes or from text; returns 0 and a reason when refused (bad id, control message 0..3, empty, too long,
 * a glyph outside the font). Setting the original text again clears the edit. */
int fkd_text_set_codes(FkdDb* db, int id, const uint16_t* codes, int n, char* why, size_t why_size);
int fkd_text_set(FkdDb* db, int id, const char* text, int wide, char* why, size_t why_size);
int fkd_text_changed(const FkdDb* db, int id);
void fkd_text_revert(FkdDb* db, int id);
/* Width of the widest line in pixels (half-width glyphs 12, others 24) and the number of lines. */
void fkd_text_metrics(const FkdDb* db, const uint16_t* codes, int n, int* width, int* lines);
/* What the message is ("monster 42 name", "skill card 3 name", "special attack 1 of monster 7"), or "" for plain messages. */
void fkd_text_role(const FkdDb* db, int id, char* out, size_t n);
/* Warnings about a text that fits but may not show well (longer than the longest original of its block). */
void fkd_text_advice(const FkdDb* db, int id, const uint16_t* codes, int n, char* out, size_t size);

typedef struct FkdBudget {
    uint32_t capacity;  /* u16 codes the region holds (179,360) */
    uint32_t used;      /* codes the messages take in message order */
    uint32_t shared;    /* codes with identical messages and message endings stored once */
    int fits;           /* 1: fits as it is, 2: fits with sharing, 0: does not fit */
    int changed;        /* edited messages */
    int layout;         /* what fkd_build writes: 0 every unedited message stays where it is (edited ones in their own place or in
                           room freed by shorter ones), 1 the messages repacked in order, 2 repacked with sharing; -1 does not fit */
} FkdBudget;

void fkd_text_budget(const FkdDb* db, FkdBudget* b);

/* The room of the text: u16 units from the start of the region. All of it, or, in a main.dol with the "More cut-scene numbers" code
 * patch (fke_patch.h), up to the cut-scene area at the end of the region (set at open). fkd_text_set_limit sets another limit (the
 * Text & Data tab: the area of a Cut-scenes main.dol waiting in the patch list); builds never write past it. */
void fkd_text_set_limit(FkdDb* db, uint32_t units);
uint32_t fkd_text_limit(const FkdDb* db);
/* End of the original text (units past the last code of any message). */
uint32_t fkd_text_end(const FkdDb* db);

/* ---- changes, output, import and export --------------------------------------------------------------------------------- */

typedef struct FkdChange {
    const FkdTable* t;  /* NULL for a text change */
    int row;
    const FkdField* f;
    int msg;            /* text change: the message id */
    int32_t old_v, new_v;
} FkdChange;

/* Every change, tables first (in table, row and field order), then messages. Returns the count; free with free(). */
int fkd_changes(const FkdDb* db, FkdChange** out);
int fkd_change_count(const FkdDb* db);
void fkd_revert_all(FkdDb* db);

/* The edited main.dol (malloc'd, the original's size): the tables with their edits, the text bank repacked when a message changed
 * (unchanged text keeps its bytes). Returns NULL and the reason when the text does not fit. Without edits the result is the
 * original byte for byte. */
uint8_t* fkd_build(const FkdDb* db, size_t* size, char* why, size_t why_size);
/* The same with the text repacked in a given layout: 1 in message order, 2 with sharing (0: as fkd_build). Used by the cut-scene
 * engine, which repacks the text below its area (shared) or gives the region back (in order) when the code patch is undone. */
uint8_t* fkd_build_layout(const FkdDb* db, int layout, size_t* size, char* why, size_t why_size);

/* Takes every difference between `other` (an edited main.dol of the same layout) and the database's original as edits. Returns
 * the number of changes, or -1 (reason in `why`) when `other` is not readable. */
int fkd_load_dol_edits(FkdDb* db, const uint8_t* other, size_t size, char* why, size_t why_size);

#define FKD_EXPORT_ALL 1u      /* every value and message, not only the changes */
#define FKD_EXPORT_NO_TEXT 2u  /* tables only */
#define FKD_EXPORT_NO_TABLES 4u
#define FKD_EXPORT_NO_COMMENTS 8u

/* A value as an edits file writes it ("370.0", "[236, 248, 255, 255]", "0x2B"), without a comment. */
void fkd_file_value(const FkdDb* db, const FkdTable* t, int row, const FkdField* f, int32_t v, FkdBuf* out);
/* The edits (or everything) as a TOML file: [monster.42] base_atk = 1500, [text] 183 = "...", [text.wide] for full-width text. */
void fkd_export(const FkdDb* db, unsigned flags, const char* only_table, FkdBuf* out);
/* Reads such a file and applies it. All or nothing: with an error nothing changes. Values equal to the original clear an edit.
 * Read-only tables refuse entries. Returns the number of entries applied. */
int fkd_import(FkdDb* db, const char* text, size_t len, FkdDiag* d);

/* The table, row and member a section and key of an edits file name ("arena.3", "env.1.light.2.color"; "exp", "level.5").
 * Returns 1, or 0 and the reason. */
int fkd_locate(const char* sec, const char* key, const FkdTable** t, int* row, const FkdField** f, char* why, size_t n);

#ifdef __cplusplus
}
#endif

#endif
