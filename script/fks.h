/*
 * fk_script engine: mission script (.lsc) disassembler, assembler and validator for Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4).
 * Plain C, no Aurora, no game code. The file format is the game's own (docs/game-engine.md 3.3; MissionScript in include/game/map.h);
 * the meaning of every field is taken from the two interpreters (fn_8002066C for the map, fn_8002E738 for the story hub). See SCRIPTS.md.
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
#define FKS_MARSHAL_COUNT 0x39
#define FKS_SKILL_COUNT 0x3D

/* ---- diagnostics and string buffers ------------------------------------------------------------------------------------ */

typedef struct FksMsg {
    int line;     /* 1-based source line, 0 when not tied to a line */
    int level;    /* 0 note, 1 warning, 2 error */
    char text[220];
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

typedef struct FksNames FksNames;

/* The text bank and the name tables, read from main.dol (the disc's, or a dol file's bytes; the arrays are copied). */
FksNames* fks_names_from_dol(const uint8_t* dol, size_t size);
void fks_names_free(FksNames* n);
/* Message `id` as ASCII text ("[nnn]" for a glyph that is not ASCII); returns 0 for a bad id. */
int fks_msg_text(const FksNames* n, int id, char* out, size_t out_size);
/* Bytes of the DOL at a GameCube address (NULL when the range is not inside a section): the mission tables, for example. */
const uint8_t* fks_names_dol_at(const FksNames* n, uint32_t addr, size_t len);
const char* fks_monster_name(const FksNames* n, int id); /* NULL when out of range */
const char* fks_marshal_name(const FksNames* n, int id);
const char* fks_skill_name(const FksNames* n, int id);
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
    SEM_PERCENT  /* 0..100 */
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
    uint8_t hub;    /* the story hub's interpreter knows this opcode */
    uint8_t records; /* 1, or 2 for opcode 41 */
    uint8_t nf;
    const char* name;
    const char* doc;
    FksField f[FKS_MAX_FIELDS];
} FksOp;

const FksOp* fks_op_by_code(int op);       /* NULL for an unknown opcode */
const FksOp* fks_op_by_name(const char* name);
int fks_op_count(void);
const FksOp* fks_op_at(int i);
/* Reads/writes a field of a command (rec = pointer to the first of its records). */
int fks_field_get(const FksField* f, const uint8_t* rec);
void fks_field_put(const FksField* f, uint8_t* rec, int value);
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

#ifdef __cplusplus
}
#endif

#endif
