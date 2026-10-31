/*
 * fk_script engine: mission script (.lsc) disassembler, assembler and validator for Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4).
 * Plain C, no Aurora, no game code. The file format is the game's own (docs/game-engine.md 3.3; MissionScript in include/game/map_types.h);
 * the meaning of every field is taken from the two interpreters (map_script_step for the map, hub_script_step for the story hub). See SCRIPTS.md.
 */
#ifndef FKS_H
#define FKS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the file --------------------------------------------------------------------------------------------------------- */

#define FKS_LSC_SIZE 0x4130u
#define FKS_CMD_BASE 0x130u /* offset of command slot 0 */
#define FKS_CMD_COUNT 0x400u
#define FKS_REC 16u
#define FKS_NODE_COUNT 8
#define FKS_PLACE_COUNT 16
#define FKS_OFF_NODES 0x11u
#define FKS_OFF_REWARD_SKILLS 0x99u
#define FKS_OFF_WIN_MSG 0x9Cu
#define FKS_OFF_LOSE_MSG 0xA2u
#define FKS_OFF_PLACEMENTS 0xA8u
#define FKS_OFF_ENTRY_A 0x128u
#define FKS_OFF_ENTRY_B 0x12Au
#define FKS_OFF_TAIL 0x12Cu

#define FKS_TEXT_MESSAGES 4791
#define FKS_MONSTER_TABLE 0xBB /* MonsterDef entries 0..0xBA */
/* The ids of new monsters a mod adds (only a mod folder carries them; a script names one by its fixed id): 187 to 9999, except the
 * reserved ids (fks_monster_reserved). */
#define FKS_NEWMON_FIRST 0xBB
#define FKS_NEWMON_LAST 9999
/* The extended form of a monster operand that is one byte (opcode 36's id, opcode 41's three monsters): the byte holds FKS_MON_EXT and
 * the id is a big-endian halfword in bytes the game reads for nothing else (FksField.ext). Ids above 255 need it. */
#define FKS_MON_EXT 0xBA
/* Whether a new-monster id is one the game never defines: 255 (the byte-wide "none") and 439, 530, 531. */
int fks_monster_reserved(int id);
#define FKS_MARSHAL_COUNT 0x39
#define FKS_SKILL_COUNT 0x3D

/* ---- diagnostics and string buffers ------------------------------------------------------------------------------------ */

typedef struct FksMsg {
    int line;     /* 1-based source line, 0 when not tied to a line */
    int level;    /* 0 note, 1 warning, 2 error */
    char text[400];
} FksMsg;

typedef struct FksDiag {
    FksMsg* v;
    int n, cap;
    int errors, warnings;
} FksDiag;

void fks_diag_free(FksDiag* d);
void fks_diag(FksDiag* d, int level, int line, const char* fmt, ...);
/* Prints every message ("file:line: error: ..."), errors first or in order; returns the number of errors. */
int fks_diag_print(const FksDiag* d, const char* file, void* stdio_file, int min_level);

typedef struct FksBuf {
    char* p;
    size_t n, cap;
} FksBuf;

void fks_buf_free(FksBuf* b);
void fks_buf_printf(FksBuf* b, const char* fmt, ...);
void fks_buf_puts(FksBuf* b, const char* s);
void fks_buf_putc(FksBuf* b, char c);

/* ---- the disc and the game's names -------------------------------------------------------------------------------------- */

typedef struct FksDisc FksDisc;

/* Opens a plain .iso/.gcm image of GYFEA4. `verify` checks the SHA-1 of main.dol. Returns NULL with a message in `err`. */
FksDisc* fks_disc_open(const char* path, int verify, char* err, size_t err_size);
void fks_disc_close(FksDisc* d);
/* A file of the disc by path (case-insensitive), malloc'd; NULL when missing. */
uint8_t* fks_disc_read_file(FksDisc* d, const char* path, size_t* size);
/* The names of the 56 mission scripts found in the disc's root ("y01.lsc" as the disc spells them); returns how many (max `max`). */
int fks_disc_scripts(FksDisc* d, char names[][16], int max);
/* main.dol as the disc carries it (owned by the disc, valid until it is closed). */
const uint8_t* fks_disc_dol(FksDisc* d, size_t* size);
/* Where a file of the disc starts in the image (byte offset), or -1 when it is missing. */
long long fks_disc_file_offset(FksDisc* d, const char* path);

typedef struct FksNames FksNames;

/* The text bank and the name tables, read from main.dol (the disc's, or a dol file's bytes; the arrays are copied). */
FksNames* fks_names_from_dol(const uint8_t* dol, size_t size);
void fks_names_free(FksNames* n);
/* Message `id` as ASCII text ("[nnn]" for a glyph that is not ASCII); returns 0 for a bad id. */
int fks_msg_text(const FksNames* n, int id, char* out, size_t out_size);
/* Bytes of the DOL at a GameCube address (NULL when the range is not inside a section): the mission tables, for example. */
const uint8_t* fks_names_dol_at(const FksNames* n, uint32_t addr, size_t len);
const char* fks_monster_name(const FksNames* n, int id); /* NULL when out of range (new monsters: the names given below) */
/* The new monsters a script may name (the toolkit's New monsters tab: those with a fixed id): replaces the list. Ids outside
 * FKS_NEWMON_FIRST..FKS_NEWMON_LAST and reserved ids are ignored. fks_monster_name and fks_name_lookup then know them, and the checker
 * takes their ids. The list has no fixed size. */
void fks_names_set_new_monsters(FksNames* n, const int* ids, const char* const* names, int count);
/* Whether `id` is one of those new monsters. */
int fks_is_new_monster(const FksNames* n, int id);
/* The arenas a battle can use (SEM_ARENA: an engagement's arena byte): `usable` 256 flags and `why` 256 reasons (sentence parts;
 * NULL entries allowed), as the toolkit's arena view gives them (the disc's 0..18, the mod's own arenas, those of the mods it
 * requires). NULL usable: the disc's rule (0..18). The arrays are copied. */
void fks_names_set_arenas(FksNames* n, const unsigned char* usable, const char* const* why);
/* Whether arena `arena` can hold a battle, and the reason when not (valid until the next call). */
int fks_arena_usable(const FksNames* n, int arena, const char** why);
/* The new monsters given, in id order: how many, and the i-th one's id (its name through fks_monster_name). */
int fks_new_monster_count(const FksNames* n);
int fks_new_monster_at(const FksNames* n, int i);
const char* fks_marshal_name(const FksNames* n, int id);
const char* fks_skill_name(const FksNames* n, int id);
/* The marshal id of a story's start unit (story 0 Yugi, 1 Seto, 2 Joey; slot 0..9: the player's marshal slot of that story), or -1
 * (no unit there, or the table is not in this main.dol). */
int fks_start_marshal(const FksNames* n, int story, int slot);
/* The story of a mission script by its file name ("y01.lsc" 0, "S07" 1, "j03.txt" 2), or -1. */
int fks_story_of_name(const char* name);
/* Looks a name up (case-insensitive, spaces and punctuation ignored); kind is a FksSem. Returns -1 when unknown, -2 when ambiguous. */
int fks_name_lookup(const FksNames* n, int sem, const char* name);

/* ---- opcodes ----------------------------------------------------------------------------------------------------------- */

typedef enum FksSem {
    SEM_NUM = 0, /* plain number */
    SEM_HEX,     /* number shown in hex */
    SEM_MSG,     /* message id of the text bank (0xFFFF = none) */
    SEM_MONSTER, /* monster id (MonsterDef index) */
    SEM_MARSHAL, /* marshal id (MarshalDef index) */
    SEM_SKILL,   /* skill card id (SkillDef index) */
    SEM_BASE,    /* base (node) 0..7 */
    SEM_FLAG,    /* script flag 0..15 */
    SEM_SIDE,    /* unit group: 0 player, 1 enemy (2 = the bases, only where the interpreter indexes it) */
    SEM_UNIT,    /* unit index 0..7 */
    SEM_TARGET,  /* command offset in the file (label) */
    SEM_COORD,   /* signed map coordinate */
    SEM_FRAMES,  /* a duration in frames */
    SEM_PERCENT, /* 0..100 */
    SEM_ARENA    /* a battle arena: 0..18, or one the checked mod defines (fks_names_set_arenas), 0xFF the terrain's */
} FksSem;

typedef struct FksSym {
    int value;
    const char* name;
} FksSym;

typedef enum FksRole {
    ROLE_NONE = 0,
    ROLE_JUMP,      /* goto target */
    ROLE_TAKEN,     /* condition true: 0 falls through, 0xFFFF returns, else a call */
    ROLE_NOT_TAKEN  /* condition false */
} FksRole;

typedef struct FksField {
    const char* name;
    uint8_t off;    /* byte offset in the command (up to 20 for opcode 41, whose second record is part of it) */
    uint8_t width;  /* 1 or 2 (big-endian) */
    uint8_t sgn;    /* signed */
    uint8_t sem;    /* FksSem */
    uint8_t role;   /* FksRole */
    const FksSym* syms; /* symbolic names for special values, or NULL */
    const char* doc;
    const char* alias;  /* an older name the assembler still takes (NULL: none) */
    uint8_t ext;        /* a monster operand of one byte: where its extended halfword is (byte offset in the command; 0 = none).
                           fks_field_get reads it when the byte is FKS_MON_EXT; fks_field_put writes it for a value above 0xFF */
} FksField;

typedef enum FksFlow {
    FLOW_NEXT = 0, /* continues with the next slot */
    FLOW_GOTO,     /* jumps */
    FLOW_COND,     /* two call targets */
    FLOW_RETURN,   /* pops one level */
    FLOW_RETURN_ALL, /* back to the first level */
    FLOW_END       /* ends the mission: nothing runs after it */
} FksFlow;

#define FKS_MAX_FIELDS 24

typedef struct FksOp {
    uint8_t op;
    uint8_t flow;   /* FksFlow */
    uint8_t hub;    /* FKS_HUB_*: which interpreters know this opcode */
    uint8_t records; /* 1, or 2 for opcode 41 */
    uint8_t nf;
    const char* name;
    const char* doc;
    FksField f[FKS_MAX_FIELDS];
    const char* alias; /* an older name the assembler still takes (NULL: none) */
    uint8_t pause;     /* 1: the command's only job is to let time pass (`wait`) */
} FksOp;

/* FksOp.hub: an opcode the map's interpreter knows and the hub's does not (the hub then waits there forever), both, or only the
 * hub (the map then waits there forever). */
#define FKS_HUB_NO 0
#define FKS_HUB_YES 1
#define FKS_HUB_ONLY 2

const FksOp* fks_op_by_code(int op);       /* NULL for an unknown opcode */
const FksOp* fks_op_by_name(const char* name);
/* Flow control: a command that decides where the script goes or lets time pass (a jump, a condition or battle with its calls, a
 * return, the end, a wait): flow != FLOW_NEXT, or pause. The editor shows these apart from the other commands. */
int fks_op_is_flow(const FksOp* op);
int fks_op_count(void);
const FksOp* fks_op_at(int i);
/* Reads/writes a field of a command (rec = pointer to the first of its records). */
int fks_field_get(const FksField* f, const uint8_t* rec);
void fks_field_put(const FksField* f, uint8_t* rec, int value);
/* fks_op_used_mask plus the extension bytes of the monster operands that use the extended form in `rec`. */
uint32_t fks_cmd_used_mask(const FksOp* op, const uint8_t* rec);
/* The bytes of the first record(s) that no field covers (offsets 2..15, plus the second record's 5..15 for opcode 41):
 * returns a bitmap with one bit per byte of the (up to 32 byte) command, set where a field reads that byte. */
uint32_t fks_op_used_mask(const FksOp* op);
/* Symbolic name of a value, or NULL. */
const char* fks_sym_name(const FksSym* s, int value);
int fks_sym_find(const FksSym* s, const char* name, int* value);

/* ---- disassembler, assembler, validator ------------------------------------------------------------------------------- */

#define FKS_DIS_NO_RAW 1u       /* leave out the ";~" lines of original bytes (unused bytes then assemble as zero) */
#define FKS_DIS_NO_COMMENTS 2u  /* no message texts / names / slot numbers */

/* Text for a script of exactly FKS_LSC_SIZE bytes. `name` is only used in the header comment. `names` may be NULL. */
int fks_disassemble(const uint8_t* lsc, size_t size, const char* name, const FksNames* names, unsigned flags, FksBuf* out, FksDiag* d);

/* Builds the file from text. `names` (may be NULL) resolves quoted names. Returns 0 when there were errors (see `d`). */
int fks_assemble(const char* text, size_t len, const FksNames* names, uint8_t out[FKS_LSC_SIZE], int* slot_line, FksDiag* d);

/* Validates a built file the way the game reads it. `strict` also reports unreachable commands. Returns the number of errors. */
int fks_check(const uint8_t* lsc, size_t size, const FksNames* names, int strict, const int* slot_line, FksDiag* d);

/* Message ids a new mission may use for its own lines (a mod folder's data/text.toml): none of them is in the game's text bank. */
#define FKS_MOD_MSG_FIRST 0x4000
#define FKS_MOD_MSG_LAST 0x7FFF

typedef struct FksCheckOpts {
    int strict;       /* also report unreachable commands */
    int new_mission;  /* the script is a new mission (a mod folder only): message ids FKS_MOD_MSG_FIRST..LAST are its own lines */
    /* new_mission: whether the mission's text has a line for a message id (NULL: not checked) */
    int (*has_text)(void* ctx, int id);
    void* text_ctx;
    /* new_mission: whether the mission has its own hub icon n (20..31) (NULL: not checked); called with text_ctx */
    int (*has_icon)(void* ctx, int n);
} FksCheckOpts;

/* fks_check with options. The structure checks run for every script (warnings): the story hub's part fades in from black, every
 * block ends in a return, a jump or a skip, every loop has a command that waits, and a dialogue's portrait is loaded (and waited for)
 * before it. */
int fks_check_ex(const uint8_t* lsc, size_t size, const FksNames* names, const FksCheckOpts* o, const int* slot_line, FksDiag* d);

/* ---- the bytes: what every byte of a script is (fks_bytes.c; the Bytes view, `fk_script hexdump` and `bytediff`) ---------- */

typedef enum FksByteRole {
    FKS_BYTE_HEADER = 0, /* a field of the header (0x000..0x12F) */
    FKS_BYTE_KIND,       /* byte +0 of a record: 00 command, 4C marker, FF section end */
    FKS_BYTE_OPCODE,     /* byte +1: the opcode of a command, or the fixed second byte of a marker (6B) or a section end (FF) */
    FKS_BYTE_ARG,        /* an argument the game reads */
    FKS_BYTE_UNUSED,     /* a byte of a used slot that the game does not read */
    FKS_BYTE_EMPTY,      /* a slot that is all zero */
    FKS_BYTE_UNKNOWN,    /* a record the opcode table does not know */
    FKS_BYTE_ROLES
} FksByteRole;

/* A unit is one field (or one run of unread bytes, or one empty slot): the bytes that belong together. */
typedef struct FksUnit {
    uint16_t start;  /* first byte in the file */
    uint8_t len;     /* 1..16 */
    uint8_t role;    /* FksByteRole */
    int16_t slot;    /* first slot of the record's command; -1 in the header */
    int16_t field;   /* FKS_BYTE_ARG: index into the command's fields (marker: 0 = mode); FKS_BYTE_HEADER: header field; else -1 */
    uint8_t part;    /* ordinal of the unit inside its record (or of the field in the header), for alternating colours */
    uint8_t group;   /* header: 0 settings, 1..8 bases 0..7, 9 reward cards, 10 messages, 11..26 placements 0..15, 27 entry points */
} FksUnit;

typedef struct FksByteMap {
    FksUnit* unit;
    int n_units;
    uint16_t of[FKS_LSC_SIZE]; /* unit of every byte */
} FksByteMap;

/* Builds the map of a file of FKS_LSC_SIZE bytes (frees the old units of `m` first; zero-initialise a new map). */
void fks_bytemap_build(const uint8_t* lsc, FksByteMap* m);
void fks_bytemap_free(FksByteMap* m);
/* The unit's name: "reward card 1", "base 2 owner", "slot 276 give: argument 'mode'", "slot 276: opcode". */
void fks_unit_label(const uint8_t* lsc, const FksByteMap* m, int u, FksBuf* out);
/* Its value with its meaning: "0x1B (Monster Reborn)", "35 = 0x23 (give)", "0 (monster)", "not read by the game". */
void fks_unit_value(const uint8_t* lsc, const FksByteMap* m, int u, const FksNames* n, FksBuf* out);
/* A longer explanation of the unit (the argument's documentation, the header field's text form). */
void fks_unit_doc(const uint8_t* lsc, const FksByteMap* m, int u, FksBuf* out);
/* Hover text of byte `off`, one line then the explanation:
 * "y01.lsc +0x1274 (ISO 0x...): slot 276, opcode 35 (give), argument 'mode' = 0 (monster)". iso_base < 0: no ISO offset. */
void fks_byte_tooltip(const uint8_t* lsc, const FksByteMap* m, unsigned off, const FksNames* n, const char* file, long long iso_base, FksBuf* out);
/* The command of a slot as short text ("give mode=monster id=0x01 level=5 popup=1"; targets as @slot, next, return). */
void fks_slot_text(const uint8_t* lsc, const FksByteMap* m, int slot, FksBuf* out);

/* hexdump: rows of 16 bytes like a hex editor (offset, bytes, ASCII). FKS_HEX_ANNOTATE adds the layout explanation, the command of
 * each slot and one line per field (runs of empty slots are folded into one line). `iso_base` (< 0 = unknown) is where the file
 * starts in the disc image; FKS_HEX_ISO prints offsets in the image instead of the file. */
#define FKS_HEX_ANNOTATE 1u
#define FKS_HEX_ISO 2u
int fks_hexdump(const uint8_t* lsc, size_t size, const char* file, const FksNames* n, long long iso_base, unsigned flags, FksBuf* out);

/* bytediff: the bytes that differ between two versions of a script, one row per field (or per slot when the record changed). */
typedef struct FksByteChange {
    unsigned off, len; /* bytes of the file (1..16) */
    uint8_t old_b[16], new_b[16];
    int changed;       /* bytes of the row that differ */
    int slot;          /* slot of the row, -1 in the header */
    int was_slot;      /* slot rows: the slot of the original the new command came from (-1: none, a new or rewritten command) */
    int whole;         /* the row is a whole slot (the record changed kind or command) */
    char what[112];    /* "reward card 1", "slot 276 give: argument 'id'", "slot 120" */
    char old_v[200], new_v[200];
} FksByteChange;

typedef struct FksByteDiff {
    FksByteChange* v;
    int n, cap;
    int bytes;          /* bytes that differ in all */
    int moved_from, moved_to, moved_by; /* the longest run of commands that only moved: original slots from..to now at +by (by 0 = none) */
    int moved_count;    /* commands of the original that sit at another slot now */
} FksByteDiff;

/* Compares `a` (the original) with `b` (the new file). */
void fks_bytediff(const uint8_t* a, const uint8_t* b, const FksNames* n, FksByteDiff* d);
void fks_bytediff_free(FksByteDiff* d);
/* The change listing as text ("y01.lsc 0x0099 (ISO 0x...): 1B -> 2A  reward card 1: Monster Reborn -> Polymerization"). */
void fks_bytediff_text(const FksByteDiff* d, const char* file, long long iso_base, FksBuf* out);

#ifdef __cplusplus
}
#endif

#endif
