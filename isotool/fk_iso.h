/*
 * fk_iso: the disc patcher library of the Falsebound Kingdom Toolkit. Shared by the command-line tool (fk_isotool.c) and the
 * Patch tab of fk_toolkit (tk_tab_patch.cpp); plain C, no Aurora. See IMPORT.md ("fk_isotool") for what it does.
 *
 * It reads a plain GameCube image of Yu-Gi-Oh! The Falsebound Kingdom (GYFEA4, .iso/.gcm) and never writes to it. It builds:
 *   - a patched COPY of the image (records of the fixed-stride archives in place, whole files in place or moved to the free area),
 *   - (with fk_mod.h) the same replacements as a mod folder,
 *   - .fkp patch files that carry only what is new (COPY ranges point into the receiver's own disc),
 * and verifies a patched image against the original.
 *
 * Messages go to an FkLog callback (one line each, no trailing newline); long operations take an FkProgress that reports
 * (done, total) and is cancelled by setting `cancel` from any thread. Functions return 1 on success, 0 on failure or cancel.
 * One FkDisc must not be used by two threads at once (open a second FkDisc on the same path for a background job).
 */
#ifndef FK_ISO_H
#define FK_ISO_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FK_DISC_SIZE 1459978240ull
#define FK_DOL_SHA1 "1fad2150196a99221f9f52bf748eb25b17076825"
/* main.dol is not a file of the disc's file system table; replacements name it by this path (or plain "main.dol"). It is written in
 * place and cannot grow: the Text & Data tab and fk_data change values inside it and never move a section. */
#define FK_DOL_PATH "&&systemdata/main.dol"
/* The mod-folder output (fk_mod.h; the Patch tab's "Mod folder..." and fk_isotool --mod-dir): 1 = on. A build with 0 leaves the
 * output out of the Patch tab and fk_isotool. */
#ifndef FK_MOD_FOLDER_ENABLED
#define FK_MOD_FOLDER_ENABLED 1
#endif

enum { FK_INFO = 0, FK_WARN = 1, FK_ERROR = 2 };

typedef struct FkLog {
    void (*fn)(void* ctx, int level, const char* line);
    void* ctx;
} FkLog;

typedef struct FkProgress {
    void (*fn)(void* ctx, uint64_t done, uint64_t total); /* may be NULL */
    void* ctx;
    volatile int cancel; /* set to 1 (any thread) to stop at the next block; the function then fails with "cancelled" */
} FkProgress;

/* ---- the disc ----------------------------------------------------------------------------------------------------------- */

typedef struct FkDiscFile {
    char path[256]; /* "Model/MONSTER.MRG" */
    int entry;      /* FST entry index */
    uint32_t off, size;
} FkDiscFile;

typedef struct FkDisc {
    FILE* f;
    uint64_t size;
    uint8_t boot[0x440];
    uint32_t fst_off, fst_size, dol_off, dol_size;
    uint8_t* fst;
    FkDiscFile* files;
    int n_files;
    char game_id[7];
    char dol_sha1[41]; /* filled when the disc was opened with `check` */
    int is_retail;     /* game id GYFEA4 and the retail main.dol */
    FkDiscFile dol_file; /* main.dol as a pseudo file (FK_DOL_PATH, entry -1): what fk_disc_find returns for it */
} FkDisc;

/* Opens a plain image. `check` = 1 refuses anything but GYFEA4 with the retail main.dol (the reason is logged as an error).
 * `check` = 2 is for a patched copy: GYFEA4 is required, a main.dol that is not the retail one is accepted (an info line says so).
 * With check = 0 a wrong disc opens with a warning. */
int fk_disc_open(FkDisc* d, const char* path, int check, const FkLog* log);
void fk_disc_close(FkDisc* d);
int fk_disc_read(FkDisc* d, uint64_t off, void* dst, size_t n);
const FkDiscFile* fk_disc_find(const FkDisc* d, const char* path); /* case-insensitive, '\\' = '/'; FK_DOL_PATH = main.dol */
/* SHA-1 of the whole image (about 1.4 GB: seconds), lower-case hex. */
int fk_disc_image_sha1(FkDisc* d, char hex[41], FkProgress* pr, const FkLog* log);
/* Bytes of a file of the disc (malloc'd) or of one record of it (record >= 0: the whole stride). NULL on failure. */
uint8_t* fk_disc_original(FkDisc* d, const char* path, int record, size_t* n);

/* Record stride of the fixed-stride archives (Model/MONSTER.MRG 0x80000, Texture/PICTURE.MRG and MINIMAP.MRG 0x1240,
 * Texture/GENERAL.MRG and BASE.MRG 0x1840, sd_intr/SECTL.MRG 0x100), 0 for any other file. */
uint32_t fk_record_stride(const char* path);
/* The extension a record of that archive gets in a mod folder ("dat", "tpl", "bin"). */
const char* fk_record_ext(const char* path);

/* Entries only a mod folder can carry: files the disc does not have (a new map stage). The path is FK_MODONLY_PREFIX and a name
 * ("mod:stage27"), the record -1, the data a bundle of folder-relative files ("FKMB", u32 count, per file u16 path length, path,
 * u32 size, bytes; big-endian). The mod folder writes the files (fk_mod.h); the .fkp and patched-image outputs refuse such an entry. */
#define FK_MODONLY_PREFIX "mod:"
int fk_is_modonly(const char* path);
/* "New stage 27" for "mod:stage27", else the name after the prefix. */
void fk_modonly_name(const char* path, char* out, size_t n);
/* Why the console outputs cannot carry it (one sentence). */
void fk_modonly_refusal(const char* path, char* out, size_t n);

/* ---- replacements (the pending list) ------------------------------------------------------------------------------------- */

/* A new mission (a story's mission after its last one) is not a disc file: its pending entry is "newmission/<y|s|j><NN>.lsc" (the
 * name the game gives the mission's script) and carries the script, the mission's table entry and its own lines (fk_mod.h,
 * fk_newmission_pack). Only a mod folder carries one: the console game has no room for more missions, so the .fkp and patched-image
 * outputs refuse it. */
#define FK_NEWMISSION_DIR "newmission/"
int fk_is_newmission(const char* path);

typedef struct FkRepl {
    char path[256];   /* the disc file, spelt as the disc spells it */
    int record;       /* -1 = the whole file */
    uint8_t* data;    /* malloc'd, owned by the job */
    size_t size;
    char source[512]; /* where the bytes came from (a local file, "import of x.gltf onto 042", "patch y.fkp"); shown, never read */
} FkRepl;

typedef struct FkJob {
    FkRepl* r;
    int n;
} FkJob;

/* Checks that (path, record, size) can be written to this disc; 0 and the reason in `why` otherwise. */
int fk_repl_check(const FkDisc* d, const char* path, int record, size_t size, char* why, size_t why_size);
/* Adds a replacement; `data` is taken over (freed by the job). A later replacement of the same target replaces the earlier one.
 * Returns the index. The path is not checked (call fk_repl_check first). */
int fk_job_add(FkJob* j, const char* path, int record, uint8_t* data, size_t size, const char* source);
void fk_job_remove(FkJob* j, int i);
void fk_job_move(FkJob* j, int from, int to);
void fk_job_clear(FkJob* j);
/* The reason the .fkp and patched-image outputs give for a new mission ("" when the job has none); returns how many it has. */
int fk_job_newmissions(const FkJob* j, char* why, size_t why_size);
/* A deep copy (for a background job working while the list may change). */
void fk_job_copy(FkJob* dst, const FkJob* src);

/* "<disc path>=<file>" (is_record 0) or "<disc path>:<index>=<file>" (is_record 1): reads the local file and adds it. */
int fk_parse_repl(FkDisc* d, FkJob* j, const char* arg, int is_record, const FkLog* log);
/* Reads a local file (malloc'd). NULL when it cannot be read. */
uint8_t* fk_read_local(const char* path, size_t* n);

/* ---- outputs ------------------------------------------------------------------------------------------------------------ */

/* .fkp: "FKP1", u32 count, then per entry: u16 path length, path, s32 record (-1 = whole file), 20-byte SHA-1 of the original
 * bytes (the record's stride or the whole file), u32 result size, 20-byte SHA-1 of the result, u32 op count, ops: u8 0 = COPY
 * (u32 source offset, u32 length) from the original bytes, u8 1 = ADD (u32 length, bytes). Big-endian. */
int fk_make_patch(FkDisc* d, const FkJob* j, const char* out_path, const char* name, FkProgress* pr, const FkLog* log);
/* Rebuilds every entry of a patch from the disc (source and result SHA-1 checked) and adds them to the job. */
int fk_load_patch(FkDisc* d, FkJob* j, const char* path, const FkLog* log);

/* Writes the patched copy. Refuses when `out_path` is the disc image itself (any spelling, links), when the drive has not
 * enough free space, or when the replacements overlap. Writes `<out>.partial` and renames it at the end, so a cancelled or
 * failed run leaves no image behind. An existing `out_path` (not the disc) is replaced. */
int fk_write_patched(FkDisc* d, const FkJob* j, const char* disc_path, const char* out_path, FkProgress* pr, const FkLog* log);
/* Compares the file tables and every file's SHA-1, lists changed files and records, checks placement and overlaps.
 * Returns 1 when nothing is wrong; `*changed` (may be NULL) gets the number of changed files. */
int fk_verify(FkDisc* orig, FkDisc* patched, int* changed, FkProgress* pr, const FkLog* log);

/* A file by a UTF-8 path (fopen modes), and a folder with every missing parent (for the mod-folder output). */
FILE* fk_file_open(const char* path, const char* mode);
void fk_make_dirs(const char* path);

/* 1 when the two paths name the same existing file (same volume and file id on Windows, same device and inode elsewhere). */
int fk_same_file(const char* a, const char* b);
/* Free bytes on the drive that holds `path` (a file or folder that may not exist yet: its folder is used); -1 when unknown. */
int64_t fk_free_space(const char* path);

/* SHA-1 helpers (hex is lower case). */
void fk_sha1(const void* d, size_t n, uint8_t out[20]);
void fk_sha1_hex(const void* d, size_t n, char hex[41]);

#ifdef __cplusplus
}
#endif

#endif
