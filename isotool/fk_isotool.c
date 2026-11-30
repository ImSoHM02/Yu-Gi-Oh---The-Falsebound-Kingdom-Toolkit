/*
 * fk_isotool: the command-line twin of the Falsebound Kingdom Toolkit's Patch tab. Writes a patched COPY of the user's own
 * Yu-Gi-Oh! The Falsebound Kingdom disc image (GYFEA4) with replaced files or archive records, the same replacements as a mod
 * folder (fk_mod.h), and small patch files (.fkp) that carry only what is new so a modder can share a change without sharing the game.
 * The input image is only ever read. The work is done by the shared library fk_iso.c (fk_iso.h); see IMPORT.md.
 *
 *   fk_isotool info   --disc <iso>
 *   fk_isotool patch  --disc <iso> --out <new.iso> [--file <disc path>=<local file>]... [--record <disc path>:<index>=<local file>]...
 *                     [--patch <mod.fkp>]... [--mod-dir <mods/Name>] [--name <text>] [--no-iso]
 *   fk_isotool make-patch --disc <iso> --out <mod.fkp> [--file ...] [--record ...] [--patch ...] [--name <text>]
 *   fk_isotool mod    --disc <iso> --mod-dir <folder> [--file ...] [--record ...] [--patch ...] [--name <text>]
 *   fk_isotool verify --disc <iso> --patched <new.iso>
 */
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fk_iso.h"
#include "fk_mod.h"

static void usage(void)
{
    printf("fk_isotool info --disc <iso>\n"
           "fk_isotool patch --disc <iso> --out <new.iso> [--file <disc path>=<file>]... [--record <disc path>:<index>=<file>]... [--patch <mod.fkp>]...\n"
           "                 [--name <text>] [--mod-dir <folder>] [--no-iso]\n"
           "fk_isotool make-patch --disc <iso> --out <mod.fkp> [--file ...] [--record ...]\n"
#if FK_MOD_FOLDER_ENABLED
           "fk_isotool mod --disc <iso> --mod-dir <folder> [--file ...] [--record ...] [--patch <mod.fkp>]... [--name <text>]\n"
           "                 a mod folder: mod.ini, files/<disc path> and files/<archive>/<n>.<ext> for files and records, and\n"
           "                 data/toolkit_edits.toml and data/events.bin for changes of main.dol's tables, text and cut-scenes\n"
#endif
           "fk_isotool verify --disc <iso> --patched <new.iso>\n"
           "main.dol is named " FK_DOL_PATH " (--file " FK_DOL_PATH "=main.dol replaces it in place; it cannot grow).\n"
           "The disc image is only read; the patched copy is a new file (never share it: it is the game).\n");
}

int main(int argc, char** argv)
{
    const char *cmd, *disc = NULL, *out = NULL, *patched = NULL, *mod_dir = NULL, *name = NULL;
    FkDisc d;
    FkJob j = { 0 };
    int i, ok = 1, no_iso = 0;

    if (argc < 2 || (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        usage();
        return argc < 2 ? 2 : 0;
    }
    cmd = argv[1];
    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--disc") == 0 && i + 1 < argc) disc = argv[++i];
        else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) out = argv[++i];
        else if (strcmp(argv[i], "--patched") == 0 && i + 1 < argc) patched = argv[++i];
        else if (strcmp(argv[i], "--mod-dir") == 0 && i + 1 < argc) mod_dir = argv[++i];
        else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) name = argv[++i];
        else if (strcmp(argv[i], "--no-iso") == 0) no_iso = 1;
        else if ((strcmp(argv[i], "--file") == 0 || strcmp(argv[i], "--record") == 0 || strcmp(argv[i], "--patch") == 0) && i + 1 < argc) i++;
        else {
            usage();
            return 2;
        }
    }
    if (mod_dir != NULL && !FK_MOD_FOLDER_ENABLED) {
        fprintf(stderr, "--mod-dir: this build has no mod-folder output\n");
        return 2;
    }
    if (disc == NULL) {
        usage();
        return 2;
    }
    if (!fk_disc_open(&d, disc, 1, NULL)) {
        return 1;
    }
    if (strcmp(cmd, "info") == 0) {
        char hex[41];

        printf("GYFEA4, main.dol retail, %d files, FST at 0x%X (%u bytes), image %llu bytes\n", d.n_files, d.fst_off, d.fst_size, (unsigned long long)d.size);
        if (fk_disc_image_sha1(&d, hex, NULL, NULL)) {
            printf("image SHA-1 %s\n", hex);
        }
        fk_disc_close(&d);
        return 0;
    }
    if (strcmp(cmd, "verify") == 0) {
        FkDisc p;

        if (patched == NULL || !fk_disc_open(&p, patched, 2, NULL)) {
            fk_disc_close(&d);
            return 1;
        }
        ok = fk_verify(&d, &p, NULL, NULL, NULL);
        fk_disc_close(&p);
        fk_disc_close(&d);
        return ok ? 0 : 1;
    }
    for (i = 2; i < argc && ok; i++) {
        if (strcmp(argv[i], "--file") == 0) ok = fk_parse_repl(&d, &j, argv[++i], 0, NULL);
        else if (strcmp(argv[i], "--record") == 0) ok = fk_parse_repl(&d, &j, argv[++i], 1, NULL);
        else if (strcmp(argv[i], "--patch") == 0) ok = fk_load_patch(&d, &j, argv[++i], NULL);
        else if (strcmp(argv[i], "--disc") == 0 || strcmp(argv[i], "--out") == 0 || strcmp(argv[i], "--patched") == 0 || strcmp(argv[i], "--mod-dir") == 0 ||
                 strcmp(argv[i], "--name") == 0) i++;
    }
    if (ok && j.n == 0) {
        fprintf(stderr, "nothing to replace\n");
        ok = 0;
    }
    if (ok && strcmp(cmd, "make-patch") == 0) {
        ok = out != NULL && fk_make_patch(&d, &j, out, name, NULL, NULL);
    } else if (ok && strcmp(cmd, "patch") == 0) {
        if (!no_iso) {
            if (out == NULL) {
                fprintf(stderr, "--out <new.iso> is needed\n");
                ok = 0;
            } else {
                ok = fk_write_patched(&d, &j, disc, out, NULL, NULL);
            }
        }
        if (ok && mod_dir != NULL) {
            ok = fk_mod_write(&d, &j, mod_dir, name, NULL);
        }
    } else if (ok && strcmp(cmd, "mod") == 0 && FK_MOD_FOLDER_ENABLED) {
        if (mod_dir == NULL) {
            fprintf(stderr, "--mod-dir <folder> is needed\n");
            ok = 0;
        } else {
            ok = fk_mod_write(&d, &j, mod_dir, name, NULL);
        }
    } else if (ok) {
        usage();
        ok = 0;
    }
    fk_job_clear(&j);
    fk_disc_close(&d);
    return ok ? 0 : 1;
}
