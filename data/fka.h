/*
 * New battle arenas (the New arenas tab, arena/arenas_tab.cpp, and the arena checks of the Stages and Scripts tabs and the command-line
 * tools): arenas a mod folder adds next to the game's 20, for the mod-folder output only.
 *
 *     data/arena.toml                  [new_arena.<id>] donor, like, scenery.<n>, any [arena.N] member that differs from the start
 *     arena/<id>/piece<n>.dat          the arena's own scenery pieces (HSD scene archives), when it has some
 *
 * Ids: 19 (the game's own arena 19, which has no battle camera and hangs a battle) and 20 to 49. An arena starts as a copy of a
 * retail arena 0..18 (its donor: scenery placements, the fog and lights of the three times of day, the battle camera) or empty. `like`
 * (0..19) is the retail arena whose special cases it takes where the game tests an arena number: the trait terrain of the Adept
 * traits, the God-summon tint and camera of 14, 17 and 18 (which also start the camera cursor at column 2), the shore sounds of 2,
 * the map's sparks and water rings. Scenery placement n shows piece n: a file of the mod, `battle:<arena 0-18>:<piece>` or
 * `local:<stage 0-26>:<piece>` (read from the player's disc; nothing copied). A placement without a piece is empty.
 *
 * The arena view: which arena ids a battle can use for one mod (its terrain cells, its scripts' engagements, its duels). The disc's
 * 0..18, plus the arenas (19 and up) of the mods its mod.ini requires, plus its own; its own entry wins; an arena is usable when its
 * battle camera's cursor masks pass the rule for its `like` (fkd_arena_masks_ok). Another installed mod's arena is not usable without
 * a `requires` line naming that mod.
 */
#ifndef FKA_H
#define FKA_H

#include <stddef.h>
#include <stdint.h>

#include "fkd.h"
#include "../tk_limits.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FKA_ID_FIRST 19
#define FKA_ID_LAST 49
#define FKA_DISC_ARENAS 20  /* the game's 0..19 */
#define FKA_DONOR_LAST 18
#define FKA_PLACES 20
#define FKA_SCENE_MAX FK_SCENE_ROOM /* every piece of an arena (and its prop groups) is laid out in this many bytes (32-byte boundaries) */
#define FKA_REQUIRES_MAX 16
#define FKA_TOML_FILE "data/arena.toml"

enum { FKA_PIECE_NONE = 0, FKA_PIECE_FILE, FKA_PIECE_BATTLE, FKA_PIECE_LOCAL };

typedef struct FkaPiece {
    int kind;         /* FKA_PIECE_* */
    int a, p;         /* BATTLE: arena 0..18 and piece; LOCAL: stage 0..26 and piece */
    char path[200];   /* FILE: the path inside the mod folder as written ("arena/rocks.dat"); the toolkit keeps the bytes itself */
} FkaPiece;

typedef struct FkaEdit {
    char key[64];     /* an [arena.N] member: "env.2.fog_color", "cursor_mask.1", "place.3.pos.0" */
    int32_t v;        /* raw bits (fkd_get's form) */
} FkaEdit;

typedef struct FkaArena {
    int id;           /* 19..49 */
    int donor;        /* 0..18, -1 none (empty) */
    int like;         /* 0..19, -1: the donor (or 19 without one) */
    FkaPiece piece[FKA_PLACES];
    FkaEdit* edit;
    int nedit, capedit;
    char mod[64];     /* the mod (folder name) that defines it; "" for the mod being edited */
    int line;         /* the section's line in its file (0: not read from a file) */
} FkaArena;

typedef struct FkaSet {
    FkaArena* v;
    int n, cap;
    char needs[FKA_REQUIRES_MAX][64]; /* mod.ini's requires (folder names) */
    int nreq;
    char mod[64];     /* the mod (folder name) the set is of ("" for the mod being edited) */
} FkaSet;

void fka_set_free(FkaSet* s);
/* Copies a set (deep). */
void fka_set_copy(FkaSet* dst, const FkaSet* src);
/* The arena of id `id`, or NULL. */
FkaArena* fka_find(FkaSet* s, int id);
const FkaArena* fka_find_c(const FkaSet* s, int id);
/* A new arena (appended; id not checked), empty: no donor, like -1, no pieces, no edits. */
FkaArena* fka_add(FkaSet* s, int id);
void fka_remove(FkaSet* s, int index);
/* Sets the donor and gives every placement the donor uses its piece by reference (battle:<a>:<p>, from the model id); the edits stay. */
void fka_set_donor(const FkdDb* db, FkaArena* a, int donor);
/* The `like` in effect: like, else the donor, else 19. */
int fka_like(const FkaArena* a);

/* ---- members: every member of [arena.N] (the tables arena_place, arena_fog, arena_light, arena_camera) ---- */

int fka_member_count(void);
/* Member i: its table, the row of arena `arena` (0..19) that holds it, its field, and its key ("env.1.light.2.color"). */
void fka_member(int i, int arena, const FkdTable** t, int* row, const FkdField** f, char* key, size_t n);
/* Finds a member by key: its table, the row of arena 0 that holds it (for fkd_parse, fkd_format), the field. 0 when unknown. */
int fka_member_find(const char* key, const FkdTable** t, int* row, const FkdField** f);
/* The value an arena starts with (the donor's on the disc, or the empty arena's: 0, model ids 9999), and the value now. */
int32_t fka_base(const FkdDb* db, const FkaArena* a, const char* key);
int32_t fka_get(const FkdDb* db, const FkaArena* a, const char* key);
int fka_edited(const FkaArena* a, const char* key);
/* Sets a member (fkd_check's range; a value equal to the start clears the edit). 0 and the reason when refused. */
int fka_set(const FkdDb* db, FkaArena* a, const char* key, int64_t v, char* why, size_t n);
void fka_revert(FkaArena* a, const char* key);
/* The five cursor masks now (row 0, 1, 2, B, C). */
void fka_masks(const FkdDb* db, const FkaArena* a, uint16_t m[5]);

/* ---- files ---- */

/* Parses a piece reference or path ("battle:1:0", "local:5:3", "arena/rocks.dat"). 0 and the reason when it is not one. */
int fka_parse_piece(const char* s, FkaPiece* out, char* why, size_t n);
/* The piece as data/arena.toml writes it (without quotes). */
void fka_piece_text(const FkaPiece* p, char* out, size_t n);
/* The set as data/arena.toml (`file_path(id, n)` names the own file of placement n inside the mod; NULL: the piece's own path). */
typedef const char* (*FkaFilePath)(void* ctx, int id, int place);
void fka_toml(const FkdDb* db, const FkaSet* s, FkaFilePath file_path, void* ctx, FkdBuf* out);
/* Reads the [new_arena.<id>] sections of a TOML text (other sections are skipped) into `out` (an id already there is replaced);
 * `mod` names the mod for the arenas. Problems go to `d` (lines of `file`). Returns the number of arenas read. */
int fka_read_toml(const FkdDb* db, const char* text, size_t len, const char* mod, FkaSet* out, FkdDiag* d);
/* Reads a mod folder: the [new_arena] sections of every data/*.toml file, and mod.ini's requires lines. Returns the number of
 * arenas; -1 and the reason when the folder cannot be read. `mod` defaults to the folder's name. */
int fka_read_mod(const FkdDb* db, const char* dir, const char* mod, FkaSet* out, FkdDiag* d, char* why, size_t why_size);
/* mod.ini's requires lines of a folder (folder names). Returns how many. */
int fka_read_requires(const char* dir, char out[][64], int max);
/* The other mod folders beside `dir` (the folders of its parent that have a mod.ini), each read with fka_read_mod; `*out` is malloc'd
 * (free each set and the array). Returns how many. */
int fka_read_siblings(const FkdDb* db, const char* dir, FkaSet** out);

/* ---- checks ---- */

/* Every problem of the set (errors: an id outside 19..49 or twice, a donor or like out of range, a bad piece reference, cursor masks
 * that hang the battle for the arena's like, an arena without a camera; warnings). Lines of the set's file when read from one. */
void fka_check(const FkdDb* db, const FkaSet* s, FkdDiag* d);
/* Whether an arena's masks let a battle start (for its like), and the reason when not. */
int fka_camera_ok(const FkdDb* db, const FkaArena* a, char* why, size_t n);

/* ---- the arena view ---- */

typedef struct FkaView {
    unsigned char usable[256]; /* a battle can be fought in this arena */
    signed char like[256];     /* the retail arena it behaves like (-1: not an arena) */
    char why[256][240];        /* not usable: the reason, as a sentence part ("arena 20 is not defined (...)") */
    char label[256][64];       /* "Forest", "Arena 20 (like 1, ArenaPack)" */
    char from[256][64];        /* the mod that defines it ("" the disc or this mod) */
} FkaView;

/* The view of the mod being edited: `own` its arenas (and its requires), `others` every other mod folder's arenas the caller knows
 * of (each FkaSet's arenas carry their mod's name; a mod `own` requires gives its usable arenas; the rest only feed the hint). `db` may
 * be NULL (then the donors' masks count as the disc's, which pass). */
void fka_view(const FkdDb* db, const FkaSet* own, const FkaSet* const* others, int nothers, FkaView* v);
/* For the command-line tools: the view of a mod folder (its arenas and requires, the folders beside it as the other mods); the set's
 * problems go to `d` (may be NULL). 0 and the reason when the folder cannot be read. */
int fka_view_of_folder(const FkdDb* db, const char* dir, FkaView* v, FkdDiag* d, char* why, size_t n);
/* main.dol of a plain disc image as a database (for the command-line tools' --iso). NULL and the reason when it cannot. */
FkdDb* fka_open_disc_db(const char* iso, char* why, size_t n);

#ifdef __cplusplus
}
#endif

#endif
