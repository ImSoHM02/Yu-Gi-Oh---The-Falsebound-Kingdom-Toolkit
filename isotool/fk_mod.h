/*
 * fk_mod: the mod-folder output of the Falsebound Kingdom Toolkit (the Patch tab's "Mod folder...", fk_isotool --mod-dir). It turns
 * the pending list into a mod folder that a game reads next to the user's own, unchanged disc:
 *
 *     <mod folder>/
 *       mod.ini                    name and description (kept when the folder already has one)
 *       files/<disc path>          a whole file: files/y01.lsc
 *       files/<archive>/<n>.<ext>  record n of a fixed-stride archive: files/Model/MONSTER.MRG/042.dat
 *       data/toolkit_edits.toml    the edits of the game code's tables and text bank ([monster.42] base_atk = 1500, [text] 183 = [...])
 *       data/events.bin            the cut-scene block, when a cut-scene changed
 *       missions/y23.lsc           a new mission's script (a story's mission after its last one)
 *       data/mission.toml          the new missions' table entries: [mission.yugi.22] script = "missions/y23.lsc", title, stage, ...
 *       data/text.toml             the new missions' own lines: [text] 0x4000 = "..."
 *       data/stageNN.toml, files/mapNNN_map_NNN.dat, stageNN/... a new map stage (a mod-only entry: the files of its bundle)
 *       data/routes.toml           the enemy routes of the missions (a mod-only entry, "mod:routes")
 *
 * main.dol itself never goes into the folder: its changes are read back as table, text and cut-scene edits (the Text & Data and
 * Cut-scenes tabs write nothing else there). An entry the folder cannot carry (code modules, a file of the wrong size for the game's
 * buffer, a main.dol byte outside those tables, a cut-scene that jumps backwards) refuses the whole folder with the reason; the
 * patched image and the .fkp outputs are not affected. Plain C; links fk_iso, fkd_core (tables and text) and fke_core (cut-scenes).
 */
#ifndef FK_MOD_H
#define FK_MOD_H

#include "fk_iso.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { FK_MOD_FILE = 0, FK_MOD_RECORD, FK_MOD_DATA, FK_MOD_REFUSED, FK_MOD_MISSION,
       FK_MOD_BUNDLE /* a mod-only entry (fk_iso.h FK_MODONLY_PREFIX): its files */ };

#define FK_MOD_EDITS_FILE "data/toolkit_edits.toml"
#define FK_MOD_EVENTS_FILE "data/events.bin"
#define FK_MOD_MISSIONS_FILE "data/mission.toml"
#define FK_MOD_TEXT_FILE "data/text.toml"

/* A new mission as the pending list carries it (fk_iso.h FK_NEWMISSION_DIR): its story (0 Yugi, 1 Seto, 2 Joey), its 0-based index
 * in the story (the story's retail count plus the new missions before it), the script (0x4130 bytes, as the disc stores scripts),
 * the members of its table entry as TOML lines ("title = \"...\"", "stage = 3", "enemy.0.marshal = 20"; not `script`, which the
 * folder writer sets) and its own lines as TOML lines of a [text] section ("0x4000 = \"Take the fort.\""). */
typedef struct FkNewMission {
    int story, index;
    const uint8_t* lsc;
    size_t lsc_size;
    const char* members;
    const char* lines;
} FkNewMission;

#define FK_NEWMISSION_RETAIL_Y 22
#define FK_NEWMISSION_RETAIL_S 21
#define FK_NEWMISSION_RETAIL_J 10
/* The pending path of a new mission: "newmission/y23.lsc" (the script's name, mission number index + 1). */
void fk_newmission_path(int story, int index, char* out, size_t n);
/* The entry's bytes (malloc'd): "FKNM", version, story, index, then the script, the members and the lines with their lengths. */
uint8_t* fk_newmission_pack(const FkNewMission* m, size_t* n);
/* Reads an entry back (the pointers point into `data`). 0 and the reason when it is not one. */
int fk_newmission_unpack(const uint8_t* data, size_t n, FkNewMission* m, char* why, size_t why_size);

typedef struct FkModEntry {
    int kind;        /* FK_MOD_FILE, FK_MOD_RECORD, FK_MOD_DATA or FK_MOD_REFUSED */
    char dest[160];  /* where it goes in the folder ("files/y01.lsc", "data/toolkit_edits.toml + data/events.bin") */
    char what[200];  /* a short summary ("3 table values, 2 messages; 52 cut-scenes") */
    char why[400];   /* FK_MOD_REFUSED: the reason */
} FkModEntry;

/* What each entry of the job becomes in a mod folder. Returns the number of refused entries, or -1 when the disc's main.dol cannot
 * be read. `out` (may be NULL) gets j->n entries (malloc'd; free()). */
int fk_mod_plan(FkDisc* d, const FkJob* j, FkModEntry** out, const FkLog* log);

/* Writes the mod folder (the folder is created when missing). Nothing is written when an entry is refused. Files of the folder that
 * this write does not produce are kept; a data file left from an earlier write is named in a warning. */
int fk_mod_write(FkDisc* d, const FkJob* j, const char* mod_dir, const char* name, const FkLog* log);
/* The same with mod.ini's requires line ("ArenaPack, OtherMod": the mods whose new arenas this one uses; NULL or "": none). A new
 * mod.ini gets the line; an existing one keeps everything else and its requires lines become this one. */
int fk_mod_write_ex(FkDisc* d, const FkJob* j, const char* mod_dir, const char* name, const char* req_line, const FkLog* log);

#ifdef __cplusplus
}
#endif

#endif
