/*
 * fk_event engine: the cut-scene (event script) block of Yu-Gi-Oh! The Falsebound Kingdom (USA, GYFEA4): disassembler, assembler and
 * checker. Plain C, no Aurora, no game code; the names and the message texts come from the mission-script engine (fks.h).
 *
 * The block lives in main.dol's .rodata (EVENTS.md "Where the scripts live"):
 *   0x8017AF80  offset table, 52 big-endian u16: entry 0 starts the script played by number -1, entry i + 1 starts script i
 *   0x8017AFE8  the commands, 0x60D0 bytes (offsets in the table and in jump/call/mark are counted from here)
 *   0x801810B8  the id table, 51 big-endian u32: the id of script i is group * 10000 + number (a mission's `event` command names it)
 * A command is one opcode byte (0..20) and a fixed number of operand bytes; 16-bit operands are big-endian. The player reads every
 * operand byte, so a block rebuilt from its text is byte for byte the original. Provenance of every rule: the player in the game's code
 * (the 21 command handlers, the id lookup and the start function), see the handbook section on event scripts.
 */
#ifndef FKE_H
#define FKE_H

#include <stddef.h>
#include <stdint.h>

#include "fks.h" /* FksBuf, FksDiag, FksNames, FksSym, FksSem */

#ifdef __cplusplus
extern "C" {
#endif

#define FKE_TABLE_ADDR 0x8017AF80u
#define FKE_BLOCK_ADDR 0x8017AFE8u
#define FKE_BLOCK_SIZE 0x60D0u /* the retail room: the id table follows the commands at once */
#define FKE_IDS_ADDR 0x801810B8u
#define FKE_SCRIPTS 51         /* the retail scripts with an id: numbers 0..50 */
#define FKE_ENTRIES 52         /* retail offset table entries: script -1 and scripts 0..50 */

/* "More cut-scene numbers" (fke_patch.h, EVENTS.md): with the code patch the three tables move to an area at the end of the text bank's
 * region, and a block may have up to 255 scripts with an id and up to 64 KB of commands (offsets are 16 bits). */
#define FKE_CMD_MAX 0x10000u
#define FKE_MAX_SCRIPTS 255
#define FKE_MAX_ENTRIES (FKE_MAX_SCRIPTS + 1)
#define FKE_BLOCK_FILE_MAX (16u + 12u * 85u + 2u * FKE_MAX_ENTRIES + FKE_CMD_MAX) /* the largest block file (fke_block_file) */
#define FKE_OP_COUNT 21
#define FKE_SCENE_MEMBERS_ADDR 0x8018CD94u /* 25 u32: member offsets of Model/SCENE.MRG (the load command's scene models) */
#define FKE_EVENT_GROUPS_ADDR 0x8018CDF8u  /* 10 u32: member offsets of Texture/EVENT.MRG */
#define FKE_ARENA_ROOM 0x1D0000u           /* bytes a script may load from those two archives in all (0xD38000 down to 0xB68000) */

/* Limits of the player. */
#define FKE_WINDOWS 16
#define FKE_PICTURES 10
#define FKE_MODELS 10
#define FKE_CURTAINS 2
#define FKE_CALL_DEPTH 4

/* ---- the block ------------------------------------------------------------------------------------------------------- */

typedef struct FkeBlock {
    uint8_t cmd[FKE_CMD_MAX];
    uint16_t entry[FKE_MAX_ENTRIES]; /* n + 1 entries: script -1, then 0..n-1 */
    uint32_t id[FKE_MAX_SCRIPTS];
    int n;                 /* scripts with an id: 51, up to 255 with the code patch */
    uint32_t used;         /* bytes up to the end of the last command (fke_block_measure); the rest is zero padding */
    /* "More cut-scene numbers" (EVENTS.md): */
    int patched;           /* read from a main.dol with the code patch */
    int extend;            /* builds may use the code patch (set by the caller; on when the main.dol already has it) */
    uint32_t ext_room;     /* bytes the cut-scene area may take at the end of the text region (fke_ext_room; 0 unknown) */
    /* sizes of the archive members the load command can name (from the DOL; 0 when unknown) */
    uint32_t scene_size[24];
    uint32_t event_size[9];
} FkeBlock;

/* Reads the three tables out of main.dol (any version with the USA section layout; with the code patch, from its area). Returns 0
 * with a reason in `err` (also for a main.dol whose cut-scene code another tool changed). Sets patched, extend and ext_room. */
int fke_block_from_dol(const uint8_t* dol, size_t size, FkeBlock* b, char* err, size_t err_size);
/* Writes them into `dol` (same layout; the file never grows). A block of 51 scripts that fits the retail room goes to the retail
 * places with the retail code (this undoes the patch, and the text bank gets its region back in message order when it fits); a larger
 * one needs b->extend and writes the code patch, the area at the end of the text region and the first 51 ids at the old place, with
 * the text bank repacked below the area (identical messages stored once). */
int fke_block_to_dol(const FkeBlock* b, uint8_t* dol, size_t size, char* err, size_t err_size);
/* Byte offset in main.dol of a GameCube address of its sections, or -1. */
long fke_dol_offset(const uint8_t* dol, size_t size, uint32_t addr);
/* The block as one file: the offset table (104 bytes, big-endian) followed by the 0x60D0 command bytes; a block that needs the code
 * patch is written as its area instead ("FKEV" header, ids, offsets, commands; EVENTS.md "More cut-scene numbers"). */
size_t fke_block_file(const FkeBlock* b, uint8_t* out, size_t out_size);
/* The same with the layout chosen: `area` 1 writes the FKEV area also for a block that fits the retail room (it carries its own ids). */
size_t fke_block_file_as(const FkeBlock* b, int area, uint8_t* out, size_t out_size);
int fke_block_from_file(const uint8_t* data, size_t size, FkeBlock* b, char* err, size_t err_size); /* ids stay as they are (FKEV: its own) */
/* Sets b->used from the reachable commands (and any non-zero byte after them). */
void fke_block_measure(FkeBlock* b);
/* Table entry of script `number` (-1..n-1). */
static inline int fke_entry_of(int number) { return number + 1; }

/* ---- "More cut-scene numbers" ---------------------------------------------------------------------------------------------- */

/* Does the block need the code patch (more than 51 scripts, or more commands than the retail room)? */
int fke_needs_patch(const FkeBlock* b);
/* The room for commands: the retail 0x60D0, or with b->extend what the area may take for n scripts (at least the retail room while
 * n is 51). */
uint32_t fke_block_room(const FkeBlock* b);
/* Bytes free at the end of the text region of `dol` once its text bank is repacked with identical messages stored once: what the
 * cut-scene area may take. 0 when the text cannot be read. */
uint32_t fke_ext_room(const uint8_t* dol, size_t size);
/* The patch listing: every instruction with its address, the game's word, the word a build of this block writes and the disassembly
 * of both, one per line. */
void fke_patch_listing(const FkeBlock* b, FksBuf* out);
/* The id as group and number ("event group=1209 number=10" in a mission script). */
static inline uint32_t fke_id_group(uint32_t id) { return id / 10000u; }
static inline uint32_t fke_id_number(uint32_t id) { return id % 10000u; }

/* ---- the commands ---------------------------------------------------------------------------------------------------- */

typedef enum FkeFlow {
    FKE_NEXT = 0,
    FKE_JUMP,   /* goes to its target */
    FKE_CALL,   /* goes to its target, `return` comes back (4 levels; a fifth call is skipped) */
    FKE_RETURN, /* back after the last call (outside a call it does nothing) */
    FKE_END,    /* the script is over */
    FKE_MARK    /* stores its target; nothing reads it (a removable command) */
} FkeFlow;

typedef struct FkeField {
    const char* name;
    uint8_t off;   /* operand byte (0 = the byte after the opcode) */
    uint8_t width; /* 1 or 2 (big-endian) */
    uint8_t sgn;
    uint8_t sem;   /* FksSem: SEM_NUM, SEM_HEX, SEM_MSG, SEM_TARGET, SEM_FRAMES */
    const FksSym* syms;
    const char* doc;
} FkeField;

#define FKE_MAX_FIELDS 7

typedef struct FkeOp {
    uint8_t op;
    uint8_t len;  /* operand bytes */
    uint8_t flow; /* FkeFlow */
    uint8_t nf;
    const char* name;
    const char* doc;
    FkeField f[FKE_MAX_FIELDS];
    uint8_t pause; /* 1: the command lets frames pass (`wait`, the only one) */
} FkeOp;

const FkeOp* fke_op_by_code(int op); /* NULL for 21 and up (the player has no handler for them: the game crashes) */
const FkeOp* fke_op_by_name(const char* name);
/* Flow control: a command that decides where the script goes or lets time pass (jump, call, return, end, wait): flow is FKE_JUMP,
 * FKE_CALL, FKE_RETURN or FKE_END, or pause (mark only stores a target nothing reads). The editor shows these apart. */
int fke_op_is_flow(const FkeOp* op);
int fke_field_get(const FkeField* f, const uint8_t* operands);
void fke_field_put(const FkeField* f, uint8_t* operands, int value);
const FkeField* fke_field_by_name(const FkeOp* op, const char* name);

/* ---- text ------------------------------------------------------------------------------------------------------------- */

#define FKE_DIS_NO_COMMENTS 1u /* no message texts and notes */
#define FKE_DIS_NO_MSG 2u      /* no message texts (an editor shows them itself) */

/* The whole block as text (EVENTS.md "The text format"). `names` may be NULL. */
int fke_disassemble(const FkeBlock* b, const FksNames* names, unsigned flags, FksBuf* out);
/* Builds the block from text. Every script -1..n-1 must appear once (n = 51, or more with out->extend). `line_off` (may be NULL; one int per text line, filled with the
 * offset a line's command starts at, -1 for other lines) and `line_script` (the script number a line belongs to, -2 before the first
 * .script) help the editor. Returns 0 when there were errors. The archive member sizes of `out` are kept (set them first). */
typedef struct FkeAsmInfo {
    int* line_off;
    int* line_script;
    int lines;      /* capacity of the two arrays */
    int n_lines;    /* lines of the text */
    uint32_t mark_bytes; /* bytes of mark commands (removable) */
} FkeAsmInfo;
int fke_assemble(const char* text, size_t len, const FksNames* names, FkeBlock* out, FkeAsmInfo* info, FksDiag* d);

/* Checks a block the way the player reads it (EVENTS.md "Checks"). `line_off` maps offsets back to lines for the messages (may be
 * NULL; the inverse of FkeAsmInfo.line_off). Returns the number of errors. */
int fke_check(const FkeBlock* b, const FksNames* names, const int* line_off, int n_lines, FksDiag* d);

/* ---- per script ------------------------------------------------------------------------------------------------------- */

typedef struct FkeSummary {
    int number;          /* -1..n-1 */
    uint32_t id;         /* 0 for -1 */
    uint32_t start, size; /* bytes from the start to the next start (or to the end of the commands) */
    int commands, talks, waits_button;
    int first_msg;       /* first talk message, -1 none */
    char first_text[96]; /* its text (ASCII, shortened) */
    char speakers[96];   /* names that open lines ("NAME: ..." / quoted speakers), comma separated, or "" */
    char started_by[96]; /* how the game starts it */
} FkeSummary;

/* Summaries of the n + 1 scripts (index 0 = script -1). */
void fke_summaries(const FkeBlock* b, const FksNames* names, FkeSummary out[FKE_MAX_ENTRIES]);
/* How the game starts a script, from the code (not from the mission scripts): "map: facility 1 attack", "hub ending", ... */
const char* fke_started_by(int number);

#ifdef __cplusplus
}
#endif

#endif
