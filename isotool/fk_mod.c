/*
 * fk_mod: the mod-folder output (fk_mod.h). Every entry of the pending list is mapped to the folder the way a game that loads mods
 * next to the disc reads them:
 *   - a whole file goes to files/<disc path>, a record of a fixed-stride archive to files/<archive>/<index>.<ext>; the size rules of
 *     the game's buffers are checked here (a mission script is exactly 0x4130 bytes, a terrain 0xA120, ...), and the effect modules
 *     (code) are refused;
 *   - main.dol is read back as edits: the tables and the text bank through the data engine (fkd), the cut-scene block through the
 *     cut-scene engine (fke). Its tables go to data/toolkit_edits.toml (the members by their names), its messages to the same file
 *     as glyph codes (exact, whatever glyph set they use), the cut-scenes to data/events.bin (the 104-byte offset table and the
 *     commands, or the FKEV area when there are more than 51 scripts, more commands than the retail room or other ids). A byte of
 *     main.dol that none of them covers cannot be carried, and refuses the folder.
 * The cut-scene block is checked the way the mod loader checks it: besides what the game itself needs, jumps and calls must go
 * forward (with forward-only jumps every script ends).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fk_mod.h"

#include "fkd.h"
#include "fke.h"
#include "fke_patch.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void logf_(const FkLog* log, int level, const char* fmt, ...)
{
    char line[1200];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (log != NULL && log->fn != NULL) {
        log->fn(log->ctx, level, line);
    } else {
        fprintf(level >= FK_ERROR ? stderr : stdout, "%s\n", line);
    }
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int path_ieq(const char* a, const char* b)
{
    for (; *a && *b; a++, b++) {
        int x = *a == '\\' ? '/' : lower((unsigned char)*a), y = *b == '\\' ? '/' : lower((unsigned char)*b);

        if (x != y) {
            return 0;
        }
    }
    return *a == *b;
}

/* glob with * and ?, case-insensitive, '\\' = '/' */
static int glob_ieq(const char* p, const char* s)
{
    const char *star = NULL, *resume = NULL;

    while (*s != '\0') {
        int x = *s == '\\' ? '/' : lower((unsigned char)*s);

        if (*p == '*') {
            star = p++;
            resume = s;
        } else if (*p == '?' || lower((unsigned char)*p) == x) {
            p++;
            s++;
        } else if (star != NULL) {
            p = star + 1;
            s = ++resume;
        } else {
            return 0;
        }
    }
    while (*p == '*') {
        p++;
    }
    return *p == '\0';
}

/* ---- files/: what the game's buffers take ------------------------------------------------------------------------------ */

typedef struct Rule {
    const char* glob;
    uint32_t max;    /* 0 = any size */
    uint32_t exact;  /* != 0: exactly this size */
    int refused;
    const char* what;
} Rule;

static const Rule k_rules[] = {
    { "effect/*", 0, 0, 1, "the effect modules are program code, and a mod folder holds data only" },
    { "y??.lsc", 0, 0x4130, 0, "a mission script is read into a buffer of its own size and converted by that layout" },
    { "s??.lsc", 0, 0x4130, 0, "a mission script is read into a buffer of its own size and converted by that layout" },
    { "j??.lsc", 0, 0x4130, 0, "a mission script is read into a buffer of its own size and converted by that layout" },
    { "map???_map_???.dat", 0, 0xA120, 0, "a map's terrain is read into a buffer of its own size and converted by that layout" },
    { "map???w.dat", 0, 1236, 0, "a world map file is read into a buffer of its own size and converted by that layout" },
    { "icon/card_?.bin", 0x4000, 0, 0, "the memory card banner and icons go into a 0x4000-byte area" },
    { "texture/picture.mrg", 0x1D0000, 0, 0, "the card menu reads the whole archive into 0x1D0000 bytes" },
    { "model/battle??.mrg", 0x1D0000, 0, 0, "an arena's scenery archive is read whole into 0x1D0000 bytes" },
    { "model/local??.mrg", 0x1D0000, 0, 0, "a stage's scenery archive is read whole into 0x1D0000 bytes" },
    { "sd_intr/sectl.mrg", 0x10000, 0, 0, "the sound cue archive is read whole into 256 slots of 0x100 bytes" },
};

static int file_rule_ok(const FkRepl* r, char* why, size_t n)
{
    size_t i;

    for (i = 0; i < sizeof(k_rules) / sizeof(k_rules[0]); i++) {
        const Rule* u = &k_rules[i];

        if (!glob_ieq(u->glob, r->path)) {
            continue;
        }
        if (u->refused) {
            snprintf(why, n, "%s cannot go into a mod folder: %s", r->path, u->what);
            return 0;
        }
        if (r->record < 0 && u->exact != 0 && r->size != u->exact) {
            snprintf(why, n, "%s is %zu bytes; in a mod folder it must be exactly %u bytes (%s)", r->path, r->size, u->exact, u->what);
            return 0;
        }
        if (r->record < 0 && u->max != 0 && r->size > u->max) {
            snprintf(why, n, "%s is %zu bytes; in a mod folder it may have at most %u bytes (%s)", r->path, r->size, u->max, u->what);
            return 0;
        }
        break;
    }
    return 1;
}

/* ---- main.dol: tables, text and cut-scenes ------------------------------------------------------------------------------- */

static uint32_t rd32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* the GameCube address of a byte of main.dol (0 outside the sections) */
static uint32_t dol_addr(const uint8_t* dol, size_t size, size_t off)
{
    int i;

    if (size < 0x100) {
        return 0;
    }
    for (i = 0; i < 18; i++) {
        uint32_t o = rd32(dol + i * 4), a = rd32(dol + 0x48 + i * 4), s = rd32(dol + 0x90 + i * 4);

        if (s != 0 && off >= o && off < (size_t)o + s) {
            return a + (uint32_t)(off - o);
        }
    }
    return 0;
}

static void cover(uint8_t* cov, const uint8_t* dol, size_t size, uint32_t addr, uint32_t len)
{
    long off = fke_patch_dol_offset(dol, size, addr);
    uint32_t i;

    if (off < 0) {
        return;
    }
    for (i = 0; i < len && (size_t)off + i < size; i++) {
        cov[off + i] = 1;
    }
}

typedef struct DolData {
    FkdBuf toml;       /* data/toolkit_edits.toml, empty when no table or text edit */
    int tables, texts; /* edits */
    uint8_t* ev;       /* data/events.bin, NULL when the cut-scenes did not change */
    size_t ev_n;
    int ev_scripts, ev_ext;
} DolData;

static void dol_data_free(DolData* m)
{
    fkd_buf_free(&m->toml);
    free(m->ev);
    memset(m, 0, sizeof(*m));
}

/* The loader's check of a cut-scene block: every script start, jump, call and mark target is the start of a command, commands do
 * not overlap or run past the end, opcodes are 0..20, every path reaches `end` (or a jump), and jumps and calls only go forward. */
static int events_loader_ok(const uint8_t* code, size_t n, const uint16_t* start, int nstart, char* why, size_t why_size)
{
    uint8_t* len = (uint8_t*)calloc(n + 16, 1);
    uint8_t* covered = (uint8_t*)calloc(n + 16, 1);
    uint32_t* work = (uint32_t*)malloc((n + 64 + (size_t)nstart) * sizeof(uint32_t));
    size_t nwork = 0;
    int i, ok = 1;

    if (len == NULL || covered == NULL || work == NULL) {
        abort();
    }
    for (i = 0; i < nstart; i++) {
        if (start[i] >= n) {
            snprintf(why, why_size, "cut-scene %d starts past the end of the commands", i - 1);
            ok = 0;
            break;
        }
        work[nwork++] = start[i];
    }
    while (ok && nwork > 0) {
        uint32_t pc = work[--nwork];

        for (;;) {
            const FkeOp* op;
            uint32_t l, j;

            if (pc >= n) {
                snprintf(why, why_size, "the cut-scene commands run off the end of the block (a script without `end`)");
                ok = 0;
                break;
            }
            if (len[pc] != 0) {
                break;
            }
            if (covered[pc]) {
                snprintf(why, why_size, "the cut-scene command at 0x%X starts inside another command", pc);
                ok = 0;
                break;
            }
            op = fke_op_by_code(code[pc]);
            if (op == NULL) {
                snprintf(why, why_size, "the cut-scene block has opcode %u at 0x%X (the player has 0 to 20)", code[pc], pc);
                ok = 0;
                break;
            }
            l = 1u + op->len;
            if ((size_t)pc + l > n) {
                snprintf(why, why_size, "the cut-scene command at 0x%X runs past the end of the block", pc);
                ok = 0;
                break;
            }
            for (j = 0; j < l; j++) {
                if (covered[pc + j]) {
                    snprintf(why, why_size, "the cut-scene command at 0x%X overlaps another command", pc);
                    ok = 0;
                    break;
                }
            }
            if (!ok) {
                break;
            }
            len[pc] = (uint8_t)l;
            memset(covered + pc, 1, l);
            if (code[pc] == 15 || code[pc] == 16 || code[pc] == 19) {
                uint32_t t = (uint32_t)code[pc + 1] << 8 | code[pc + 2];

                if (t >= n) {
                    snprintf(why, why_size, "the %s at cut-scene offset 0x%X targets 0x%X, past the end of the block", op->name, pc, t);
                    ok = 0;
                    break;
                }
                if (code[pc] != 19 && t <= pc) {
                    snprintf(why, why_size,
                             "the %s at cut-scene offset 0x%X goes back to 0x%X: in a mod folder cut-scene jumps and calls may only go forward "
                             "(so that every cut-scene ends)",
                             op->name, pc, t);
                    ok = 0;
                    break;
                }
                work[nwork++] = t;
            }
            if (code[pc] == 18 || code[pc] == 15) {
                break;
            }
            pc += l;
        }
    }
    free(len);
    free(covered);
    free(work);
    return ok;
}

/* the block as a file: the retail layout (offset table + commands) when it can, else the FKEV area */
static size_t events_file(const FkeBlock* b, int same_ids, uint8_t** out)
{
    *out = (uint8_t*)malloc(FKE_BLOCK_FILE_MAX);
    if (*out == NULL) {
        abort();
    }
    return fke_block_file_as(b, !same_ids || fke_needs_patch(b), *out, FKE_BLOCK_FILE_MAX);
}

/* Reads main.dol `cur` against the disc's `orig`. Returns 1 and the data files, or 0 and the reason. */
static int dol_to_data(const uint8_t* orig, size_t on, const uint8_t* cur, size_t cn, DolData* m, char* why, size_t why_size)
{
    FkdDb* db;
    uint8_t* cov;
    FkdChange* ch = NULL;
    FkeBlock *a = NULL, *b = NULL;
    char err[300];
    int n, i, ok = 0;
    size_t k, diff = 0, first[4];
    int nfirst = 0;

    memset(m, 0, sizeof(*m));
    if (on != cn) {
        snprintf(why, why_size, "it has %zu bytes where the disc's has %zu", cn, on);
        return 0;
    }
    db = fkd_db_open(orig, on, err, sizeof(err));
    if (db == NULL) {
        snprintf(why, why_size, "the disc's main.dol cannot be read: %s", err);
        return 0;
    }
    n = fkd_load_dol_edits(db, cur, cn, err, sizeof(err));
    if (n < 0) {
        snprintf(why, why_size, "the changed main.dol cannot be read as table and text edits: %s", err);
        fkd_db_free(db);
        return 0;
    }

    /* every byte the three engines account for */
    cov = (uint8_t*)calloc(on, 1);
    if (cov == NULL) {
        abort();
    }
    for (i = 0; i < fkd_table_count(); i++) {
        const FkdTable* t = fkd_table_at(i);
        int r, fi;

        if (t->readonly) {
            continue;
        }
        for (r = 0; r < t->rows; r++) {
            if (!fkd_row_exists(t, r)) {
                continue;
            }
            for (fi = 0; fi < t->nf; fi++) {
                if (t->f[fi].width != 0) {
                    cover(cov, orig, on, fkd_field_addr(t, r, &t->f[fi]), t->f[fi].width);
                }
            }
        }
    }
    cover(cov, orig, on, FKD_TEXT_INDEX_ADDR, 4u * FKD_TEXT_MESSAGES);
    cover(cov, orig, on, FKD_TEXT_BLOB_ADDR, FKE_PATCH_AREA_END - FKD_TEXT_BLOB_ADDR); /* the text region, and the cut-scene area at its end */
    cover(cov, orig, on, FKE_PATCH_RETAIL_TABLE, 2u * FKE_ENTRIES);
    cover(cov, orig, on, FKE_PATCH_RETAIL_CMD, FKE_PATCH_RETAIL_ROOM);
    cover(cov, orig, on, FKE_PATCH_RETAIL_IDS, 4u * FKE_PATCH_RETAIL_SCRIPTS);
    for (i = 0; i < FKE_PATCH_SITES; i++) {
        cover(cov, orig, on, fke_patch_site_addr(i), 4);
    }
    for (k = 0; k < on; k++) {
        if (orig[k] != cur[k] && !cov[k]) {
            if (nfirst < 4) {
                first[nfirst++] = k;
            }
            diff++;
        }
    }
    free(cov);
    if (diff > 0) {
        char at[120] = "";

        for (i = 0; i < nfirst; i++) {
            char one[24];

            snprintf(one, sizeof(one), "%s0x%08X", i ? ", " : "", dol_addr(orig, on, first[i]));
            strncat(at, one, sizeof(at) - strlen(at) - 1);
        }
        snprintf(why, why_size,
                 "it differs from the disc's in %zu byte(s) outside the game's tables, text bank and cut-scenes (at %s%s); a mod folder "
                 "carries only edits of those",
                 diff, at, diff > (size_t)nfirst ? ", ..." : "");
        fkd_db_free(db);
        return 0;
    }

    /* tables and text */
    n = fkd_changes(db, &ch);
    for (i = 0; i < n; i++) {
        if (ch[i].t != NULL) {
            m->tables++;
        } else {
            m->texts++;
        }
    }
    if (m->tables > 0 || m->texts > 0) {
        fkd_buf_puts(&m->toml, "# Edits of the game's tables and text bank, written by the Falsebound Kingdom Toolkit for this mod folder.\n"
                               "# Values not listed stay the game's own. Messages are glyph codes (the text is in the comment).\n");
    }
    if (m->tables > 0) {
        FkdBuf t = { 0 };
        const char* p;

        fkd_export(db, FKD_EXPORT_NO_TEXT, NULL, &t);
        p = t.p != NULL ? t.p : "";
        while (*p == '#') { /* the export's own heading */
            const char* e = strchr(p, '\n');

            p = e != NULL ? e + 1 : p + strlen(p);
        }
        fkd_buf_puts(&m->toml, p);
        fkd_buf_free(&t);
    }
    if (m->texts > 0) {
        fkd_buf_puts(&m->toml, "\n[text]\n");
        for (i = 0; i < n; i++) {
            uint16_t codes[FKD_TEXT_MAX_GLYPHS + 512];
            int c, nc, wide = 0;
            FkdBuf txt = { 0 };

            if (ch[i].t != NULL) {
                continue;
            }
            nc = fkd_text_codes(db, ch[i].msg, 0, codes, (int)(sizeof(codes) / sizeof(codes[0])));
            if (nc <= 0 || nc > 256) {
                snprintf(why, why_size, "message %d has %d glyphs; a mod folder takes 1 to 256", ch[i].msg, nc);
                free(ch);
                fkd_db_free(db);
                dol_data_free(m);
                return 0;
            }
            fkd_buf_printf(&m->toml, "%d = [", ch[i].msg);
            for (c = 0; c < nc; c++) {
                fkd_buf_printf(&m->toml, "%s%u", c ? ", " : "", (unsigned)(codes[c] & 0x3FFF));
            }
            fkd_codes_to_text(db, codes, nc, &txt, &wide);
            fkd_buf_puts(&m->toml, "]  # ");
            for (c = 0; txt.p != NULL && txt.p[c] != '\0' && c < 120; c++) {
                fkd_buf_printf(&m->toml, "%c", txt.p[c] == '\n' ? '/' : txt.p[c]);
            }
            fkd_buf_puts(&m->toml, wide ? " (full-width)\n" : "\n");
            fkd_buf_free(&txt);
        }
    }
    free(ch);
    fkd_db_free(db);

    /* cut-scenes */
    a = (FkeBlock*)calloc(1, sizeof(FkeBlock));
    b = (FkeBlock*)calloc(1, sizeof(FkeBlock));
    if (a == NULL || b == NULL) {
        abort();
    }
    if (!fke_block_from_dol(orig, on, a, err, sizeof(err))) {
        snprintf(why, why_size, "the disc's cut-scenes cannot be read: %s", err);
        goto done;
    }
    if (!fke_block_from_dol(cur, cn, b, err, sizeof(err))) {
        snprintf(why, why_size, "the changed main.dol's cut-scenes cannot be read: %s", err);
        goto done;
    }
    {
        int same_ids = a->n == b->n && memcmp(a->id, b->id, sizeof(uint32_t) * (size_t)b->n) == 0;
        int same = same_ids && memcmp(a->entry, b->entry, sizeof(uint16_t) * (size_t)(b->n + 1)) == 0 && memcmp(a->cmd, b->cmd, FKE_CMD_MAX) == 0;

        if (!same) {
            size_t fn = events_file(b, same_ids && b->n == FKE_PATCH_RETAIL_SCRIPTS, &m->ev);
            const uint8_t* code;
            size_t code_n;
            uint16_t start[FKE_MAX_ENTRIES];
            int e;

            if (fn == 0) {
                snprintf(why, why_size, "the cut-scene block cannot be written as a file");
                goto done;
            }
            m->ev_n = fn;
            m->ev_scripts = b->n;
            m->ev_ext = memcmp(m->ev, "FKEV", 4) == 0;
            if (m->ev_ext) {
                FkePatch plan;

                fke_patch_plan((uint32_t)b->n, rd32(m->ev + 8), &plan);
                code = m->ev + (plan.cmd - plan.area);
                code_n = rd32(m->ev + 8);
            } else {
                code = m->ev + 2 * FKE_ENTRIES;
                code_n = fn - 2 * FKE_ENTRIES;
            }
            for (e = 0; e <= b->n; e++) {
                start[e] = b->entry[e];
            }
            if (!events_loader_ok(code, code_n, start, b->n + 1, why, why_size)) {
                goto done;
            }
        }
    }
    ok = 1;
done:
    free(a);
    free(b);
    if (!ok) {
        dol_data_free(m);
    }
    return ok;
}

/* ---- plan and write -------------------------------------------------------------------------------------------------------- */

/* A mod-only entry's bundle (fk_iso.h): calls `each` per file; 0 and the reason when it is malformed, a path leaves the folder, or a
 * file under files/ breaks the size rules of the game's buffers. */
static int bundle_walk(const FkRepl* r, char* why, size_t why_size, int (*each)(void* u, const char* path, const uint8_t* data, size_t n), void* u,
                       int* count)
{
    const uint8_t* p = r->data;
    size_t left = r->size;
    uint32_t n, i;

    if (left < 8 || memcmp(p, "FKMB", 4) != 0) {
        snprintf(why, why_size, "%s is not a mod-folder bundle", r->path);
        return 0;
    }
    n = rd32(p + 4);
    p += 8;
    left -= 8;
    for (i = 0; i < n; i++) {
        char path[300];
        size_t pl, k;
        uint32_t sz;

        if (left < 2 || (pl = (size_t)p[0] << 8 | p[1]) == 0 || pl >= sizeof(path) || left < 2 + pl + 4) {
            snprintf(why, why_size, "%s: the bundle is cut short", r->path);
            return 0;
        }
        memcpy(path, p + 2, pl);
        path[pl] = 0;
        sz = rd32(p + 2 + pl);
        p += 2 + pl + 4;
        left -= 2 + pl + 4;
        if (sz > left) {
            snprintf(why, why_size, "%s: the bundle is cut short in %s", r->path, path);
            return 0;
        }
        for (k = 0; k < pl; k++) {
            path[k] = path[k] == '\\' ? '/' : path[k];
        }
        if (path[0] == '/' || strchr(path, ':') != NULL || strstr(path, "..") != NULL || path_ieq(path, "mod.ini")) {
            snprintf(why, why_size, "%s: the file %s would leave the mod folder", r->path, path);
            return 0;
        }
        if (strncmp(path, "files/", 6) == 0) {
            FkRepl t;

            memset(&t, 0, sizeof(t));
            snprintf(t.path, sizeof(t.path), "%s", path + 6);
            t.record = -1;
            t.size = sz;
            if (!file_rule_ok(&t, why, why_size)) {
                return 0;
            }
        }
        if (each != NULL && !each(u, path, p, sz)) {
            snprintf(why, why_size, "%s could not be written", path);
            return 0;
        }
        p += sz;
        left -= sz;
    }
    if (count != NULL) {
        *count = (int)n;
    }
    return 1;
}

/* ---- new missions ------------------------------------------------------------------------------------------------------- */

static const char* const k_story_key[3] = { "yugi", "seto", "joey" };

void fk_newmission_path(int story, int index, char* out, size_t n)
{
    snprintf(out, n, "%s%c%02d.lsc", FK_NEWMISSION_DIR, "ysj"[story >= 0 && story < 3 ? story : 0], index + 1);
}

static void put32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

uint8_t* fk_newmission_pack(const FkNewMission* m, size_t* n)
{
    size_t ml = strlen(m->members != NULL ? m->members : "") + 1, ll = strlen(m->lines != NULL ? m->lines : "") + 1;
    size_t total = 8 + 4 + m->lsc_size + 4 + ml + 4 + ll, o = 0;
    uint8_t* b = (uint8_t*)malloc(total);

    if (b == NULL) {
        abort();
    }
    memcpy(b, "FKNM", 4);
    b[4] = 1;
    b[5] = (uint8_t)m->story;
    b[6] = (uint8_t)m->index;
    b[7] = 0;
    o = 8;
    put32(b + o, (uint32_t)m->lsc_size);
    memcpy(b + o + 4, m->lsc, m->lsc_size);
    o += 4 + m->lsc_size;
    put32(b + o, (uint32_t)ml);
    memcpy(b + o + 4, m->members != NULL ? m->members : "", ml);
    o += 4 + ml;
    put32(b + o, (uint32_t)ll);
    memcpy(b + o + 4, m->lines != NULL ? m->lines : "", ll);
    *n = total;
    return b;
}

int fk_newmission_unpack(const uint8_t* data, size_t n, FkNewMission* m, char* why, size_t why_size)
{
    size_t o = 8, l;

    memset(m, 0, sizeof(*m));
    if (n < 8 + 12 || memcmp(data, "FKNM", 4) != 0 || data[4] != 1 || data[5] > 2) {
        snprintf(why, why_size, "not a new mission entry");
        return 0;
    }
    m->story = data[5];
    m->index = data[6];
    l = rd32(data + o);
    if (l != 0x4130u || o + 4 + l + 4 > n) {
        snprintf(why, why_size, "the new mission's script is %u bytes; a mission script has exactly 16,688", (unsigned)l);
        return 0;
    }
    m->lsc = data + o + 4;
    m->lsc_size = l;
    o += 4 + l;
    l = rd32(data + o);
    if (l == 0 || o + 4 + l + 4 > n || data[o + 4 + l - 1] != '\0') {
        snprintf(why, why_size, "a damaged new mission entry");
        return 0;
    }
    m->members = (const char*)data + o + 4;
    o += 4 + l;
    l = rd32(data + o);
    if (l == 0 || o + 4 + l > n || data[o + 4 + l - 1] != '\0') {
        snprintf(why, why_size, "a damaged new mission entry");
        return 0;
    }
    m->lines = (const char*)data + o + 4;
    return 1;
}

static void plan_one(FkDisc* d, const FkRepl* r, const uint8_t* orig_dol, size_t orig_n, FkModEntry* e, DolData* dd)
{
    memset(e, 0, sizeof(*e));
    if (fk_is_modonly(r->path)) {
        int n = 0;
        char nm[96];

        if (!bundle_walk(r, e->why, sizeof(e->why), NULL, NULL, &n)) {
            e->kind = FK_MOD_REFUSED;
            return;
        }
        fk_modonly_name(r->path, nm, sizeof(nm));
        e->kind = FK_MOD_BUNDLE;
        if (strcmp(r->path + strlen(FK_MODONLY_PREFIX), "monsters") == 0) {
            snprintf(e->dest, sizeof(e->dest), "%d file%s (data/new_monsters.toml and the monsters' own folders)", n, n == 1 ? "" : "s");
        } else if (strcmp(r->path + strlen(FK_MODONLY_PREFIX), "skins") == 0) {
            snprintf(e->dest, sizeof(e->dest), "%d file%s (data/effect_skins.toml and the skins' pictures)", n, n == 1 ? "" : "s");
        } else if (strcmp(r->path + strlen(FK_MODONLY_PREFIX), "arenas") == 0) {
            snprintf(e->dest, sizeof(e->dest), "%d file%s (data/arena.toml and the arenas' own pieces)", n, n == 1 ? "" : "s");
        } else if (strcmp(r->path + strlen(FK_MODONLY_PREFIX), "units") == 0) {
            snprintf(e->dest, sizeof(e->dest), "data/mod_units.toml");
        } else if (strcmp(r->path + strlen(FK_MODONLY_PREFIX), "props") == 0) {
            snprintf(e->dest, sizeof(e->dest), "%d file%s (data/props.toml and the props' own models)", n, n == 1 ? "" : "s");
        } else if (strcmp(r->path + strlen(FK_MODONLY_PREFIX), "routes") == 0) {
            snprintf(e->dest, sizeof(e->dest), "data/routes.toml");
        } else {
            snprintf(e->dest, sizeof(e->dest), "%d files (data/, files/ and the stage's own folder)", n);
        }
        snprintf(e->what, sizeof(e->what), "%s", nm);
        return;
    }
    if (fk_is_newmission(r->path)) {
        FkNewMission m;

        if (!fk_newmission_unpack(r->data, r->size, &m, e->why, sizeof(e->why))) {
            e->kind = FK_MOD_REFUSED;
            return;
        }
        e->kind = FK_MOD_MISSION;
        snprintf(e->dest, sizeof(e->dest), "missions/%s + %s [mission.%s.%d] + %s", r->path + strlen(FK_NEWMISSION_DIR), FK_MOD_MISSIONS_FILE,
                 k_story_key[m.story], m.index, FK_MOD_TEXT_FILE);
        snprintf(e->what, sizeof(e->what), "new mission %d of %s's story", m.index + 1, m.story == 0 ? "Yugi" : m.story == 1 ? "Kaiba" : "Joey");
        return;
    }
    if (path_ieq(r->path, FK_DOL_PATH) || path_ieq(r->path, "main.dol")) {
        char why[400];

        if (orig_dol == NULL) {
            e->kind = FK_MOD_REFUSED;
            snprintf(e->why, sizeof(e->why), "the disc's main.dol cannot be read");
            return;
        }
        if (!dol_to_data(orig_dol, orig_n, r->data, r->size, dd, why, sizeof(why))) {
            e->kind = FK_MOD_REFUSED;
            snprintf(e->why, sizeof(e->why), "%s", why);
            return;
        }
        e->kind = FK_MOD_DATA;
        snprintf(e->dest, sizeof(e->dest), "%s%s%s", dd->toml.n > 0 ? FK_MOD_EDITS_FILE : "", dd->toml.n > 0 && dd->ev != NULL ? " + " : "",
                 dd->ev != NULL ? FK_MOD_EVENTS_FILE : "");
        if (dd->toml.n == 0 && dd->ev == NULL) {
            snprintf(e->dest, sizeof(e->dest), "(nothing: main.dol has no edits)");
        }
        snprintf(e->what, sizeof(e->what), "%d table value(s), %d message(s)", dd->tables, dd->texts);
        if (dd->ev != NULL) {
            size_t l = strlen(e->what);

            snprintf(e->what + l, sizeof(e->what) - l, "; the cut-scenes (%d scripts%s)", dd->ev_scripts, dd->ev_ext ? ", with their ids" : "");
        }
        return;
    }
    (void)d;
    if (!file_rule_ok(r, e->why, sizeof(e->why))) {
        e->kind = FK_MOD_REFUSED;
        return;
    }
    if (r->record >= 0) {
        e->kind = FK_MOD_RECORD;
        snprintf(e->dest, sizeof(e->dest), "files/%s/%03d.%s", r->path, r->record, fk_record_ext(r->path));
        snprintf(e->what, sizeof(e->what), "record %d (%zu bytes)", r->record, r->size);
    } else {
        e->kind = FK_MOD_FILE;
        snprintf(e->dest, sizeof(e->dest), "files/%s", r->path);
        snprintf(e->what, sizeof(e->what), "%zu bytes", r->size);
    }
}

static int dol_count(const FkJob* j)
{
    int i, n = 0;

    for (i = 0; i < j->n; i++) {
        n += path_ieq(j->r[i].path, FK_DOL_PATH) || path_ieq(j->r[i].path, "main.dol");
    }
    return n;
}

int fk_mod_plan(FkDisc* d, const FkJob* j, FkModEntry** out, const FkLog* log)
{
    FkModEntry* v = (FkModEntry*)calloc((size_t)(j->n > 0 ? j->n : 1), sizeof(FkModEntry));
    uint8_t* orig = NULL;
    size_t on = 0;
    int i, refused = 0;

    if (v == NULL) {
        abort();
    }
    if (dol_count(j) > 0) {
        orig = fk_disc_original(d, FK_DOL_PATH, -1, &on);
        if (orig == NULL) {
            logf_(log, FK_ERROR, "the disc's main.dol cannot be read");
            free(v);
            return -1;
        }
    }
    for (i = 0; i < j->n; i++) {
        DolData dd;

        memset(&dd, 0, sizeof(dd));
        plan_one(d, &j->r[i], orig, on, &v[i], &dd);
        dol_data_free(&dd);
        refused += v[i].kind == FK_MOD_REFUSED;
    }
    free(orig);
    if (out != NULL) {
        *out = v;
    } else {
        free(v);
    }
    return refused;
}

typedef struct FkMBuf {
    char* p;
    size_t n, cap;
} FkMBuf;

static void fk_mbuf_puts(FkMBuf* b, const char* s)
{
    size_t l = strlen(s);

    if (b->n + l + 1 > b->cap) {
        b->cap = (b->n + l + 1) * 2;
        b->p = (char*)realloc(b->p, b->cap);
        if (b->p == NULL) {
            abort();
        }
    }
    memcpy(b->p + b->n, s, l + 1);
    b->n += l;
}

static int write_file(const char* path, const void* data, size_t n, const FkLog* log)
{
    FILE* f;
    char dir[1024];
    const char* sl = strrchr(path, '/');

    snprintf(dir, sizeof(dir), "%.*s", sl != NULL ? (int)(sl - path) : 0, path);
    if (dir[0] != '\0') {
        fk_make_dirs(dir);
    }
    f = fk_file_open(path, "wb");
    if (f == NULL || (n > 0 && fwrite(data, 1, n, f) != n)) {
        logf_(log, FK_ERROR, "cannot write %s", path);
        if (f != NULL) {
            fclose(f);
        }
        return 0;
    }
    if (fclose(f) != 0) {
        logf_(log, FK_ERROR, "write error (disk full?) closing %s", path);
        return 0;
    }
    return 1;
}

static int file_exists(const char* path)
{
    FILE* f = fk_file_open(path, "rb");

    if (f != NULL) {
        fclose(f);
        return 1;
    }
    return 0;
}

typedef struct BundleOut {
    const char* dir;
    const FkLog* log;
} BundleOut;

static int bundle_write_one(void* u, const char* path, const uint8_t* data, size_t n)
{
    BundleOut* bo = (BundleOut*)u;
    char p[1024];

    snprintf(p, sizeof(p), "%s/%s", bo->dir, path);
    return write_file(p, data, n, bo->log);
}

int fk_mod_write(FkDisc* d, const FkJob* j, const char* mod_dir, const char* name, const FkLog* log)
{
    return fk_mod_write_ex(d, j, mod_dir, name, NULL, log);
}

int fk_mod_write_ex(FkDisc* d, const FkJob* j, const char* mod_dir, const char* name, const char* req_line, const FkLog* log)
{
    uint8_t* orig = NULL;
    size_t on = 0;
    FkModEntry* plan;
    DolData* dd;
    int i, refused = 0, ok = 1, wrote_toml = 0, wrote_ev = 0;
    char p[1024];
    const char* base;
    FkMBuf missions = { 0 }, texts = { 0 };

    if (j->n == 0) {
        logf_(log, FK_ERROR, "nothing to replace");
        return 0;
    }
    if (dol_count(j) > 1) {
        logf_(log, FK_ERROR, "the list holds main.dol more than once");
        return 0;
    }
    if (dol_count(j) > 0) {
        orig = fk_disc_original(d, FK_DOL_PATH, -1, &on);
        if (orig == NULL) {
            logf_(log, FK_ERROR, "the disc's main.dol cannot be read");
            return 0;
        }
    }
    plan = (FkModEntry*)calloc((size_t)j->n, sizeof(FkModEntry));
    dd = (DolData*)calloc((size_t)j->n, sizeof(DolData));
    if (plan == NULL || dd == NULL) {
        abort();
    }
    for (i = 0; i < j->n; i++) {
        plan_one(d, &j->r[i], orig, on, &plan[i], &dd[i]);
        if (plan[i].kind == FK_MOD_REFUSED) {
            logf_(log, FK_ERROR, "%s: %s", j->r[i].record >= 0 ? j->r[i].path : (path_ieq(j->r[i].path, FK_DOL_PATH) ? "main.dol" : j->r[i].path),
                  plan[i].why);
            refused++;
        }
    }
    free(orig);
    if (refused > 0) {
        logf_(log, FK_ERROR, "mod folder not written: %d of %d entries cannot go into a mod folder (a patched image or an .fkp file can carry them)", refused,
              j->n);
        ok = 0;
        goto out;
    }
    base = mod_dir + strlen(mod_dir);
    while (base > mod_dir && base[-1] != '/' && base[-1] != '\\') {
        base--;
    }
    if (base[0] == '.' || base[0] == '_') {
        logf_(log, FK_WARN, "the folder name %s starts with '%c': a game that loads mods skips such folders (a place for work in progress)", base, base[0]);
    }
    fk_make_dirs(mod_dir);
    for (i = 0; i < j->n && ok; i++) {
        const FkRepl* r = &j->r[i];

        if (plan[i].kind == FK_MOD_BUNDLE) {
            BundleOut bo = { mod_dir, log };
            char why[400];

            ok = bundle_walk(r, why, sizeof(why), bundle_write_one, &bo, NULL);
            if (ok) {
                logf_(log, FK_INFO, "%s -> %s", plan[i].what, plan[i].dest);
            } else {
                logf_(log, FK_ERROR, "%s", why);
            }
            continue;
        }
        if (plan[i].kind == FK_MOD_MISSION) {
            FkNewMission m;
            char why[200];

            fk_newmission_unpack(r->data, r->size, &m, why, sizeof(why));
            snprintf(p, sizeof(p), "%s/missions/%s", mod_dir, r->path + strlen(FK_NEWMISSION_DIR));
            ok = write_file(p, m.lsc, m.lsc_size, log);
            if (ok) {
                char head[200];

                if (missions.n == 0) {
                    fk_mbuf_puts(&missions, "# New missions: each one follows its story's last mission (written by the Falsebound Kingdom Toolkit).\n");
                }
                snprintf(head, sizeof(head), "\n[mission.%s.%d]\nscript = \"missions/%s\"\n", k_story_key[m.story], m.index,
                         r->path + strlen(FK_NEWMISSION_DIR));
                fk_mbuf_puts(&missions, head);
                fk_mbuf_puts(&missions, m.members);
                if (m.lines[0] != '\0') {
                    if (texts.n == 0) {
                        fk_mbuf_puts(&texts, "# The new missions' own lines (message ids 0x4000 to 0x7FFF).\n[text]\n");
                    }
                    fk_mbuf_puts(&texts, m.lines);
                }
                logf_(log, FK_INFO, "%s -> %s", r->path, plan[i].dest);
            }
            continue;
        }
        if (plan[i].kind == FK_MOD_DATA) {
            if (dd[i].toml.n > 0) {
                snprintf(p, sizeof(p), "%s/%s", mod_dir, FK_MOD_EDITS_FILE);
                ok = write_file(p, dd[i].toml.p, dd[i].toml.n, log);
                wrote_toml = 1;
            }
            if (ok && dd[i].ev != NULL) {
                snprintf(p, sizeof(p), "%s/%s", mod_dir, FK_MOD_EVENTS_FILE);
                ok = write_file(p, dd[i].ev, dd[i].ev_n, log);
                wrote_ev = 1;
            }
            if (ok) {
                logf_(log, FK_INFO, "main.dol: %s -> %s", plan[i].what, plan[i].dest);
            }
            continue;
        }
        snprintf(p, sizeof(p), "%s/%s", mod_dir, plan[i].dest);
        ok = write_file(p, r->data, r->size, log);
        if (ok) {
            logf_(log, FK_INFO, "%s%s -> %s (%s)", r->path, r->record >= 0 ? " record" : "", plan[i].dest, plan[i].what);
        }
    }
    if (ok && missions.n > 0) {
        snprintf(p, sizeof(p), "%s/%s", mod_dir, FK_MOD_MISSIONS_FILE);
        ok = write_file(p, missions.p, missions.n, log);
        if (ok) {
            snprintf(p, sizeof(p), "%s/%s", mod_dir, FK_MOD_TEXT_FILE);
            if (texts.n > 0) {
                ok = write_file(p, texts.p, texts.n, log);
            } else if (file_exists(p)) {
                logf_(log, FK_WARN, "%s is from an earlier write and stays in the folder (the new missions have no lines); delete it if it is not wanted",
                      FK_MOD_TEXT_FILE);
            }
        }
    } else if (ok) {
        snprintf(p, sizeof(p), "%s/%s", mod_dir, FK_MOD_MISSIONS_FILE);
        if (file_exists(p)) {
            logf_(log, FK_WARN, "%s is from an earlier write and stays in the folder (this one has no new mission); delete it if it is not wanted",
                  FK_MOD_MISSIONS_FILE);
        }
    }
    if (!ok) {
        goto out;
    }
    if (!wrote_toml) {
        snprintf(p, sizeof(p), "%s/%s", mod_dir, FK_MOD_EDITS_FILE);
        if (file_exists(p)) {
            logf_(log, FK_WARN, "%s is from an earlier write and stays in the folder (this one has no table or text edits); delete it if it is not wanted",
                  FK_MOD_EDITS_FILE);
        }
    }
    if (!wrote_ev) {
        snprintf(p, sizeof(p), "%s/%s", mod_dir, FK_MOD_EVENTS_FILE);
        if (file_exists(p)) {
            logf_(log, FK_WARN, "%s is from an earlier write and stays in the folder (this one does not change the cut-scenes); delete it if it is not wanted",
                  FK_MOD_EVENTS_FILE);
        }
    }
    snprintf(p, sizeof(p), "%s/mod.ini", mod_dir);
    if (!file_exists(p)) {
        char ini[1600];

        snprintf(ini, sizeof(ini), "name = %s\ndescription = made with the Falsebound Kingdom Toolkit\n%s%s%s",
                 name != NULL && name[0] != '\0' ? name : base, req_line != NULL && req_line[0] != '\0' ? "requires = " : "",
                 req_line != NULL ? req_line : "", req_line != NULL && req_line[0] != '\0' ? "\n" : "");
        ok = write_file(p, ini, strlen(ini), log);
    } else if (req_line != NULL && req_line[0] != '\0') {
        /* the folder's own mod.ini stays; its requires lines become this write's */
        size_t n = 0;
        uint8_t* old = fk_read_local(p, &n);
        FkdBuf nb = { 0 };
        const char* q = old != NULL ? (const char*)old : "";
        const char* end = q + (old != NULL ? n : 0);

        while (q < end) {
            const char* e = memchr(q, '\n', (size_t)(end - q));
            size_t l = e != NULL ? (size_t)(e - q) + 1 : (size_t)(end - q);
            const char* s = q;

            while (s < q + l && (*s == ' ' || *s == '\t')) {
                s++;
            }
            if (!(strncmp(s, "requires", 8) == 0 && (s[8] == ' ' || s[8] == '=' || s[8] == '\t'))) {
                char line[1024];
                size_t c = l < sizeof(line) - 1 ? l : sizeof(line) - 1;

                memcpy(line, q, c);
                line[c] = '\0';
                fkd_buf_puts(&nb, line);
            }
            q += l;
        }
        if (nb.n > 0 && nb.p[nb.n - 1] != '\n') {
            fkd_buf_puts(&nb, "\n");
        }
        fkd_buf_printf(&nb, "requires = %s\n", req_line);
        ok = write_file(p, nb.p, nb.n, log);
        fkd_buf_free(&nb);
        free(old);
    }
    if (ok && req_line != NULL && req_line[0] != '\0') {
        logf_(log, FK_INFO, "mod.ini: requires = %s (the mods whose arenas this one uses)", req_line);
    }
    if (ok) {
        logf_(log, FK_INFO, "wrote the mod folder %s (%d entr%s)", mod_dir, j->n, j->n == 1 ? "y" : "ies");
    }
out:
    free(missions.p);
    free(texts.p);
    for (i = 0; i < j->n; i++) {
        dol_data_free(&dd[i]);
    }
    free(dd);
    free(plan);
    return ok;
}
