/*
 * fk_stage: the Stages tab's command-line twin (STAGES.md). Makes, checks and writes new map stages without a window.
 *
 *   fk_stage new <file.fkstage> [--id 27] [--sample] [--seed N] [--tiles S] [--vanilla S --iso <iso>] [--mission y01] [--name NAME]
 *   fk_stage check <file.fkstage> [--iso <iso>] [--arenas <mod folder>] [--console]
 *     --arenas: judge the terrain's arena ids by that mod folder's arena view (its data/*.toml [new_arena] entries, the mods its
 *     mod.ini requires among the folders beside it); --iso reads the donors' camera masks and the tile set from the disc
 *   fk_stage mod <file.fkstage> --mod-dir <folder> --iso <iso> [--name NAME]
 *   fk_stage export <file.fkstage> --out <folder> --iso <iso>    the same files without mod.ini (to look at them)
 *
 * The pieces made from a game stage's tiles, the game's base buildings and a stage started from a game stage are read from the user's
 * disc (--iso): the files written hold texture references and numbers, never the disc's pictures.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fka.h"
#include "fkst.h"
#include "fkst_vg.h"
#include "fkst_coast.h"
#include "../isotool/fk_iso.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

static uint8_t* read_file(const char* path, size_t* n)
{
    FILE* f;
    uint8_t* b;
    long sz;

#ifdef _WIN32
    wchar_t w[1200];

    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1200) <= 0) {
        return NULL;
    }
    f = _wfopen(w, L"rb");
#else
    f = fopen(path, "rb");
#endif
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = (uint8_t*)malloc((size_t)sz + 1);
    if (b == NULL || fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        fclose(f);
        return NULL;
    }
    fclose(f);
    b[sz] = 0;
    *n = (size_t)sz;
    return b;
}

static int usage(void)
{
    fprintf(stderr, "usage:\n"
                    "  fk_stage new <file.fkstage> [--id 27] [--sample] [--seed N] [--tiles S] [--vanilla S --iso <iso>] [--mission y01] [--name NAME]\n"
                    "  fk_stage check <file.fkstage> [--iso <iso>] [--arenas <mod folder>] [--console]\n"
                    "  fk_stage mod <file.fkstage> --mod-dir <folder> --iso <iso> [--name NAME]\n"
                    "  fk_stage export <file.fkstage> --out <folder> --iso <iso>\n");
    return 2;
}

/* ---- the user's disc (--iso): the game's tiles, pieces, terrains and minimaps the vanilla-style pieces are made from ------------- */

static FkDisc g_disc;
static int g_have_disc;
static uint8_t* g_dol;
static size_t g_dol_n;

static uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int dol_read(void* u, uint32_t addr, void* dst, size_t n)
{
    int i;

    (void)u;
    if (g_dol == NULL || g_dol_n < 0x100) {
        return 0;
    }
    for (i = 0; i < 18; i++) {
        uint32_t off = be32(g_dol + 4 * i), a = be32(g_dol + 0x48 + 4 * i), sz = be32(g_dol + 0x90 + 4 * i);

        if (sz && addr >= a && addr + n <= (uint64_t)a + sz && off + (addr - a) + n <= g_dol_n) {
            memcpy(dst, g_dol + off + (addr - a), n);
            return 1;
        }
    }
    return 0;
}

static uint8_t* disc_file(void* u, const char* path, int record, size_t* n)
{
    (void)u;
    return g_have_disc ? fk_disc_original(&g_disc, path, record, n) : NULL;
}

static uint8_t* disc_piece(void* u, const char* src, size_t* n)
{
    int a, p;
    char kind[16], path[40];
    uint8_t q[4], r[8];
    uint32_t tab;
    const FkDiscFile* f;
    uint8_t* b;

    (void)u;
    if (sscanf(src, "%15[a-z]:%d:%d", kind, &a, &p) != 3 || p < 0 || p > 19 || a < 0) {
        return NULL;
    }
    if (strcmp(kind, "local") == 0 && a < 30) {
        snprintf(path, sizeof(path), "Model/LOCAL%02d.MRG", a);
        if (!dol_read(NULL, 0x8018C0C4u + 4u * (uint32_t)a, q, 4)) {
            return NULL;
        }
    } else if (strcmp(kind, "battle") == 0 && a < 20) {
        snprintf(path, sizeof(path), "Model/BATTLE%02d.MRG", a);
        if (!dol_read(NULL, 0x8018B69Cu + 4u * (uint32_t)a, q, 4)) {
            return NULL;
        }
    } else {
        return NULL;
    }
    tab = be32(q);
    if (!dol_read(NULL, tab + 4u * (uint32_t)p, r, 8) || be32(r + 4) <= be32(r) || (f = fk_disc_find(&g_disc, path)) == NULL ||
        be32(r + 4) > f->size) {
        return NULL;
    }
    *n = be32(r + 4) - be32(r);
    b = (uint8_t*)malloc(*n);
    if (b == NULL || !fk_disc_read(&g_disc, f->off + be32(r), b, *n)) {
        free(b);
        return NULL;
    }
    return b;
}

static void log_line(void* ctx, int level, const char* line)
{
    (void)ctx;
    if (level >= 2) {
        fprintf(stderr, "fk_stage: %s\n", line);
    }
}

static FkstVg* open_vg(const char* iso)
{
    FkstDisc d;
    FkLog lg = { log_line, NULL };

    memset(&d, 0, sizeof(d));
    if (iso != NULL) {
        if (!fk_disc_open(&g_disc, iso, 2, &lg)) {
            return NULL;
        }
        g_have_disc = 1;
        g_dol = fk_disc_original(&g_disc, FK_DOL_PATH, -1, &g_dol_n);
        d.piece = disc_piece;
        d.file = disc_file;
        d.dol = dol_read;
    }
    return fkst_vg_new(&d);
}

static int load(const char* path, FkstStage* s, FkstVg* vg)
{
    size_t n = 0;
    uint8_t* t = read_file(path, &n);
    char why[400];
    int r;

    if (t == NULL) {
        fprintf(stderr, "fk_stage: %s cannot be read\n", path);
        return 0;
    }
    r = fkst_load_text(s, (const char*)t, n, why, sizeof(why));
    free(t);
    if (!r) {
        fprintf(stderr, "fk_stage: %s: %s\n", path, why);
        return 0;
    }
    if (r == 2) {
        printf("note: %s\n", why);
    }
    if (s->vanilla >= 0 && !fkst_vg_vanilla_resolve(vg, s, why, sizeof(why))) {
        fprintf(stderr, "fk_stage: %s: %s\n", path, why);
        return 0;
    }
    return 1;
}

static FkaView* g_view;
static int g_console; /* --console: the console's walk check too (fights across thin walls crash the original game) */

static FkstVg* g_vg;

static int report(const FkstStage* s)
{
    FkstCheck c;
    int i;
    static const char* lv[3] = { "info", "warning", "error" };
    static const char* why[256];
    FkstCoastOut* co = (FkstCoastOut*)malloc(sizeof(FkstCoastOut));
    FkstBridgeModel bm;
    FkstStage* ds = NULL;
    const FkstStage* cs = s;

    memset(&c, 0, sizeof(c));
    if (co != NULL && fkst_coast_any(s)) {
        /* the terrain the mod gets: the painted cells with the automatic beach and the crossings (fkst_coast.h) */
        fkst_coast_bridge_model(g_vg, &bm);
        fkst_coast_derive(s, &bm, co);
        ds = fkst_coast_stage(s, co);
        cs = ds != NULL ? ds : s;
    }
    if (g_view != NULL) {
        for (i = 0; i < 256; i++) {
            why[i] = g_view->why[i];
        }
        fkst_check_full(cs, g_view->usable, why, g_console, &c);
    } else {
        fkst_check_full(cs, NULL, NULL, g_console, &c);
    }
    fkst_vg_check(g_vg, cs, &c);
    if (co != NULL && fkst_coast_any(s)) {
        int nb = 0;

        fkst_coast_check(s, co, &bm, &c);
        for (i = 0; i < co->nb; i++) {
            nb += !co->b[i].off;
        }
        printf("coast: %d beach cell(s), %d crossing cell(s), %d bridge(s)%s\n", co->beach_cells, co->cross_cells, nb,
               co->nb > 0 && !bm.ok ? " (their size needs the disc: --iso)" : "");
        for (i = 0; i < co->nb; i++) {
            const FkstBridge* b = &co->b[i];

            printf("bridge %d: at %.1f, %.1f, height %.2f, turned %.1f, %.3f times the game's length; the river %.0f wide, %.0f degrees from "
                   "square, cell %d, %d%s\n",
                   i + 1, b->px, b->pz, b->y, b->pyaw, b->scale, b->river_w, b->angle, b->cx, b->cz, b->off ? " (removed)" : "");
        }
    }
    free(ds);
    free(co);
    if (s->n_curves > 0) {
        int kinds[FKST_CURVE_KINDS] = { 0 }, cells = 0, x, z;

        for (i = 0; i < s->n_curves; i++) {
            kinds[s->curve[i].kind >= 0 && s->curve[i].kind < FKST_CURVE_KINDS ? s->curve[i].kind : 0]++;
        }
        for (z = 0; z < FKST_CELLS; z++) {
            for (x = 0; x < FKST_CELLS; x++) {
                cells += s->cov[z][x] != 0;
            }
        }
        printf("curves: %d (%d road, %d river, %d coast), %d cells from them\n", s->n_curves, kinds[FKST_CURVE_ROAD], kinds[FKST_CURVE_RIVER],
               kinds[FKST_CURVE_COAST], cells);
    }
    for (i = 0; i < c.n; i++) {
        printf("%s: %s\n", lv[c.v[i].level], c.v[i].text);
    }
    printf("stage %d: %d error(s), %d warning(s)\n", s->id, c.errors, c.warnings);
    i = c.errors;
    fkst_check_free(&c);
    return i;
}

int main(int argc, char** argv)
{
    const char *cmd, *file, *mod_dir = NULL, *out = NULL, *name = NULL, *mission = NULL, *arenas = NULL, *iso = NULL;
    int id = 27, sample = 0, seed = 1, i, tiles = -1, vanilla = -1;
    static FkstStage s;

    if (argc >= 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        usage();
        return 0;
    }
    if (argc < 3) {
        return usage();
    }
    cmd = argv[1];
    file = argv[2];
    for (i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--id") == 0 && i + 1 < argc) {
            id = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--sample") == 0) {
            sample = 1;
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            seed = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--mission") == 0 && i + 1 < argc) {
            mission = argv[++i];
        } else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            name = argv[++i];
        } else if (strcmp(argv[i], "--mod-dir") == 0 && i + 1 < argc) {
            mod_dir = argv[++i];
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out = argv[++i];
        } else if (strcmp(argv[i], "--arenas") == 0 && i + 1 < argc) {
            arenas = argv[++i];
        } else if (strcmp(argv[i], "--iso") == 0 && i + 1 < argc) {
            iso = argv[++i];
        } else if (strcmp(argv[i], "--tiles") == 0 && i + 1 < argc) {
            tiles = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--vanilla") == 0 && i + 1 < argc) {
            vanilla = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--console") == 0) {
            g_console = 1;
        } else {
            return usage();
        }
    }
    g_vg = open_vg(iso);
    if (g_vg == NULL) {
        return 1;
    }
    if (strcmp(cmd, "new") == 0) {
        FkstBuf b = { 0 };
        FILE* f;

        if (id < 23 || id > 28) {
            fprintf(stderr, "fk_stage: --id is 27 or 28 (free), or 23 to 26 (the retail game's unused stages)\n");
            return 2;
        }
        if (sample) {
            fkst_init_sample(&s, id, seed);
        } else {
            fkst_init_blank(&s, id);
        }
        if (tiles >= 0) {
            if (!fkst_vg_tiles_usable(tiles)) {
                fprintf(stderr, "fk_stage: --tiles is a game stage 0 to 22 but 16 and 17 (their grounds are modelled corridors)\n");
                return 2;
            }
            s.tiles = tiles;
            s.donor = tiles;
            fkst_default_pieces(&s);
        }
        if (vanilla >= 0) {
            char why[300];

            if (!fkst_vg_load_vanilla(g_vg, &s, vanilla, why, sizeof(why))) {
                fprintf(stderr, "fk_stage: %s\n", why);
                return 2;
            }
        }
        if (mission != NULL && (s.mission = fkst_parse_mission(mission)) < 0) {
            fprintf(stderr, "fk_stage: --mission is y01..y23, s01..s22 or j01..j11\n");
            return 2;
        }
        if (name != NULL) {
            snprintf(s.name, sizeof(s.name), "%s", name);
        }
        fkst_save_text(&s, &b);
        f = fopen(file, "wb");
        if (f == NULL || fwrite(b.p, 1, b.n, f) != b.n) {
            fprintf(stderr, "fk_stage: %s cannot be written\n", file);
            return 1;
        }
        fclose(f);
        fkst_buf_free(&b);
        printf("wrote %s (stage %d, %s, stage %d's tiles)\n", file, id, vanilla >= 0 ? "started from a game stage" : sample ? "a sample landscape" : "blank",
               s.tiles);
        return 0;
    }
    if (!load(file, &s, g_vg)) {
        return 1;
    }
    if (arenas == NULL && mod_dir != NULL) {
        arenas = mod_dir; /* the folder the stage goes into */
    }
    if (arenas != NULL) {
        char why[300];
        FkdDb* db = NULL;
        FkdDiag d = { 0 };
        int k;

        if (iso != NULL && (db = fka_open_disc_db(iso, why, sizeof(why))) == NULL) {
            fprintf(stderr, "fk_stage: %s\n", why);
            return 1;
        }
        g_view = (FkaView*)calloc(1, sizeof(FkaView));
        if (!fka_view_of_folder(db, arenas, g_view, &d, why, sizeof(why))) {
            fprintf(stderr, "fk_stage: %s\n", why);
            return 1;
        }
        for (k = 0; k < d.n; k++) {
            printf("%s: %s (arenas)\n", d.v[k].level == 2 ? "error" : d.v[k].level == 1 ? "warning" : "info", d.v[k].text);
        }
        fkd_diag_free(&d);
        fkd_db_free(db);
    }
    if (name != NULL) {
        snprintf(s.name, sizeof(s.name), "%s", name);
    }
    if (strcmp(cmd, "check") == 0) {
        return report(&s) > 0 ? 1 : 0;
    }
    if ((strcmp(cmd, "mod") == 0 && mod_dir != NULL) || (strcmp(cmd, "export") == 0 && out != NULL)) {
        FkstOutput o;
        char why[400];
        const char* dir = mod_dir != NULL ? mod_dir : out;
        int k;

        if (report(&s) > 0) {
            fprintf(stderr, "fk_stage: the stage has errors; nothing written\n");
            return 1;
        }
        if (!fkst_build_vg(&s, &s, read_file, g_vg, &o, why, sizeof(why))) {
            fprintf(stderr, "fk_stage: %s\n", why);
            return 1;
        }
        if (!fkst_write_dir(&o, dir, why, sizeof(why))) {
            fprintf(stderr, "fk_stage: %s\n", why);
            fkst_output_free(&o);
            return 1;
        }
        for (k = 0; k < o.n; k++) {
            printf("  %s (%zu bytes)\n", o.f[k].path, o.f[k].size);
        }
        if (mod_dir != NULL) {
            char p[1200];
            FILE* f;

            snprintf(p, sizeof(p), "%s/mod.ini", mod_dir);
            f = fopen(p, "rb");
            if (f != NULL) {
                fclose(f);
            } else if ((f = fopen(p, "wb")) != NULL) {
                fprintf(f, "name = %s\ndescription = a map stage made with the Falsebound Kingdom Toolkit\n", s.name);
                fclose(f);
            }
        }
        printf("wrote %s (%d files)\n", dir, o.n);
        fkst_output_free(&o);
        return 0;
    }
    return usage();
}
