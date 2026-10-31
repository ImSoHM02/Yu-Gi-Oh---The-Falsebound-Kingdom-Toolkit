/*
 * fk_stage: the Stages tab's command-line twin (STAGES.md). Makes, checks and writes new map stages without a window or a disc.
 *
 *   fk_stage new <file.fkstage> [--id 27] [--sample] [--seed N] [--mission y01] [--name NAME]
 *   fk_stage check <file.fkstage> [--arenas <mod folder> [--iso <iso>]] [--console]
 *     --arenas: judge the terrain's arena ids by that mod folder's arena view (its data/*.toml [new_arena] entries, the mods its
 *     mod.ini requires among the folders beside it); --iso reads the donors' camera masks from the disc
 *   fk_stage mod <file.fkstage> --mod-dir <folder> [--name NAME]
 *   fk_stage export <file.fkstage> --out <folder>    the same files without mod.ini (to look at them)
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fka.h"
#include "fkst.h"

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
                    "  fk_stage new <file.fkstage> [--id 27] [--sample] [--seed N] [--mission y01] [--name NAME]\n"
                    "  fk_stage check <file.fkstage> [--arenas <mod folder> [--iso <iso>]] [--console]\n"
                    "  fk_stage mod <file.fkstage> --mod-dir <folder> [--name NAME]\n"
                    "  fk_stage export <file.fkstage> --out <folder>\n");
    return 2;
}

static int load(const char* path, FkstStage* s)
{
    size_t n = 0;
    uint8_t* t = read_file(path, &n);
    char why[300];

    if (t == NULL) {
        fprintf(stderr, "fk_stage: %s cannot be read\n", path);
        return 0;
    }
    if (!fkst_load_text(s, (const char*)t, n, why, sizeof(why))) {
        fprintf(stderr, "fk_stage: %s: %s\n", path, why);
        free(t);
        return 0;
    }
    free(t);
    return 1;
}

static FkaView* g_view;
static int g_console; /* --console: the console's walk check too (fights across thin walls crash the original game) */

static int report(const FkstStage* s)
{
    FkstCheck c;
    int i;
    static const char* lv[3] = { "info", "warning", "error" };
    static const char* why[256];

    memset(&c, 0, sizeof(c));
    if (g_view != NULL) {
        for (i = 0; i < 256; i++) {
            why[i] = g_view->why[i];
        }
        fkst_check_full(s, g_view->usable, why, g_console, &c);
    } else {
        fkst_check_full(s, NULL, NULL, g_console, &c);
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
    int id = 27, sample = 0, seed = 1, i;
    static FkstStage s;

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
        } else if (strcmp(argv[i], "--console") == 0) {
            g_console = 1;
        } else {
            return usage();
        }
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
        printf("wrote %s (stage %d, %s)\n", file, id, sample ? "a sample landscape" : "blank");
        return 0;
    }
    if (!load(file, &s)) {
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
        if (!fkst_build(&s, read_file, &o, why, sizeof(why))) {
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
