/*
 * fk_script: command line tool for the mission scripts of Yu-Gi-Oh! The Falsebound Kingdom (USA). Plain C, no Aurora.
 *
 *   fk_script list      <iso>
 *   fk_script dump      <iso|file.lsc> [--script y01|all] [-o <file|dir>] [--iso <iso>] [--no-raw] [--no-comments]
 *   fk_script build     <file.txt> -o <file.lsc> [--iso <iso>] [--strict] [--no-check] [--new-mission] [--text <text.toml>] [--new-monster <id>=<name>] [--arenas <mod folder>]
 *   fk_script check     <file.lsc|file.txt> [--iso <iso>] [--strict] [--new-mission] [--text <text.toml>] [--new-monster <id>=<name>] [--arenas <mod folder>]
 *   fk_script roundtrip <iso> [--script y01]
 *   fk_script ops       [--markdown]
 *   fk_script hexdump   <iso|file.lsc|file.txt> [--script y01] [--annotate] [--iso-offsets] [--iso <iso>] [-o <file.txt>]
 *   fk_script bytediff  <original> <new> [--script y01] [--iso <iso>] [-o <file.txt>]
 *
 * An edited script goes into a patched disc copy (or an .fkp patch) with fk_isotool or the Patch tab of fk_toolkit:
 *   fk_isotool patch --disc <iso> --out <new.iso> --file y01.lsc=<built file>
 * See SCRIPTS.md.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fka.h"
#include "fks.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir(p, 0777)
#endif

static uint8_t* read_file(const char* path, size_t* n)
{
    FILE* f = fopen(path, "rb");
    uint8_t* buf;
    long len;

    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0) {
        fclose(f);
        return NULL;
    }
    buf = (uint8_t*)malloc((size_t)len + 1);
    if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        free(buf);
        return NULL;
    }
    fclose(f);
    buf[len] = 0;
    *n = (size_t)len;
    return buf;
}

static int write_file(const char* path, const void* data, size_t n)
{
    FILE* f = fopen(path, "wb");

    if (f == NULL) {
        fprintf(stderr, "cannot write %s\n", path);
        return 0;
    }
    if (fwrite(data, 1, n, f) != n) {
        fclose(f);
        fprintf(stderr, "short write to %s\n", path);
        return 0;
    }
    fclose(f);
    return 1;
}

static int is_iso(const char* path)
{
    FILE* f = fopen(path, "rb");
    char id[6];
    int ok = 0;

    if (f != NULL) {
        ok = fread(id, 1, 6, f) == 6 && memcmp(id, "GYFEA4", 6) == 0;
        fclose(f);
    }
    return ok;
}

static int add_new_monster(const char* arg);

typedef struct Opts {
    const char* iso;
    const char* script;
    const char* out;
    unsigned dis_flags;
    int strict, no_check, markdown, annotate, iso_offsets;
    int new_mission;          /* --new-mission (or --text): message ids 0x4000..0x7FFF are the mission's own lines */
    const char* text;         /* --text: the mission's lines (a text.toml); ids without a line are reported */
} Opts;

/* --text: the message ids a text.toml has a line for (keys of its [text] section, decimal or hex). */
static uint8_t g_text_ids[0x10000 / 8];

static int has_text(void* ctx, int id)
{
    (void)ctx;
    return id >= 0 && id < 0x10000 && (g_text_ids[id >> 3] >> (id & 7) & 1);
}

static int load_text_ids(const char* path)
{
    FILE* f = fopen(path, "rb");
    char line[4096];
    int in_text = 0, n = 0;

    if (f == NULL) {
        fprintf(stderr, "cannot read %s\n", path);
        return -1;
    }
    memset(g_text_ids, 0, sizeof(g_text_ids));
    while (fgets(line, sizeof(line), f) != NULL) {
        char* p = line;
        char* e;
        long id;

        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '[') {
            in_text = strncmp(p, "[text]", 6) == 0;
            continue;
        }
        if (!in_text || *p == '#' || *p == '\0' || *p == '\r' || *p == '\n') {
            continue;
        }
        id = strtol(p, &e, 0);
        while (*e == ' ' || *e == '\t') {
            e++;
        }
        if (e != p && *e == '=' && id >= 0 && id < 0x10000) {
            g_text_ids[id >> 3] |= (uint8_t)(1u << (id & 7));
            n++;
        }
    }
    fclose(f);
    return n;
}

static void check_opts(const Opts* o, FksCheckOpts* co)
{
    memset(co, 0, sizeof(*co));
    co->strict = o->strict;
    co->new_mission = o->new_mission || o->text != NULL;
    if (o->text != NULL) {
        co->has_text = has_text;
    }
}

/* --arenas <mod folder>: engagements are judged by that mod folder's arena view (fka.h) */
static const char* g_arenas;

static int parse_opts(int argc, char** argv, int first, Opts* o, const char** positional, int max_pos)
{
    int i, np = 0;

    memset(o, 0, sizeof(*o));
    for (i = first; i < argc; i++) {
        const char* a = argv[i];

        if (strcmp(a, "--iso") == 0 && i + 1 < argc) o->iso = argv[++i];
        else if (strcmp(a, "--script") == 0 && i + 1 < argc) o->script = argv[++i];
        else if ((strcmp(a, "-o") == 0 || strcmp(a, "--out") == 0) && i + 1 < argc) o->out = argv[++i];
        else if (strcmp(a, "--no-raw") == 0) o->dis_flags |= FKS_DIS_NO_RAW;
        else if (strcmp(a, "--no-comments") == 0) o->dis_flags |= FKS_DIS_NO_COMMENTS;
        else if (strcmp(a, "--strict") == 0) o->strict = 1;
        else if (strcmp(a, "--no-check") == 0) o->no_check = 1;
        else if (strcmp(a, "--markdown") == 0) o->markdown = 1;
        else if (strcmp(a, "--annotate") == 0) o->annotate = 1;
        else if (strcmp(a, "--iso-offsets") == 0) o->iso_offsets = 1;
        else if (strcmp(a, "--new-mission") == 0) o->new_mission = 1;
        else if (strcmp(a, "--text") == 0 && i + 1 < argc) o->text = argv[++i];
        else if (strcmp(a, "--arenas") == 0 && i + 1 < argc) g_arenas = argv[++i];
        else if (strcmp(a, "--new-monster") == 0 && i + 1 < argc) {
            if (!add_new_monster(argv[++i])) {
                return 0;
            }
        } else if (a[0] == '-' && a[1] != '\0') {
            fprintf(stderr, "unknown option %s\n", a);
            return 0;
        } else if (np < max_pos) {
            positional[np++] = a;
        } else {
            fprintf(stderr, "unexpected argument %s\n", a);
            return 0;
        }
    }
    return 1;
}

/* --new-monster <id>=<name>: new monsters of a mod (fixed ids) a script may name */
static int g_newmon_ids[FKS_NEWMON_LAST - FKS_NEWMON_FIRST + 1];
static const char* g_newmon_names[FKS_NEWMON_LAST - FKS_NEWMON_FIRST + 1];
static char g_newmon_buf[FKS_NEWMON_LAST - FKS_NEWMON_FIRST + 1][48];
static int g_newmon_n;

static int add_new_monster(const char* arg)
{
    const char* eq = strchr(arg, '=');
    char* end = NULL;
    long id = strtol(arg, &end, 0);

    if (eq == NULL || end != eq || id < FKS_NEWMON_FIRST || id > FKS_NEWMON_LAST || g_newmon_n >= FKS_NEWMON_LAST - FKS_NEWMON_FIRST + 1) {
        fprintf(stderr, "--new-monster takes <id>=<name> with an id from %d to %d\n", FKS_NEWMON_FIRST, FKS_NEWMON_LAST);
        return 0;
    }
    if (fks_monster_reserved((int)id)) {
        fprintf(stderr, "--new-monster: %ld is a reserved id (255, 439, 530 and 531 are never defined)\n", id);
        return 0;
    }
    snprintf(g_newmon_buf[g_newmon_n], sizeof(g_newmon_buf[0]), "%s", eq + 1);
    g_newmon_ids[g_newmon_n] = (int)id;
    g_newmon_names[g_newmon_n] = g_newmon_buf[g_newmon_n];
    g_newmon_n++;
    return 1;
}

static FksNames* names_from_disc(FksDisc* d)
{
    size_t sz;
    const uint8_t* dol = fks_disc_dol(d, &sz);
    FksNames* n = fks_names_from_dol(dol, sz);

    fks_names_set_new_monsters(n, g_newmon_ids, g_newmon_names, g_newmon_n);

    if (n == NULL) {
        fprintf(stderr, "the text bank was not found in main.dol\n");
    } else if (g_arenas != NULL) {
        char why[300];
        FkdDb* db = fkd_db_open(dol, sz, why, sizeof(why));
        FkaView* v = (FkaView*)calloc(1, sizeof(FkaView));
        FkdDiag dg = { 0 };
        static const char* w[256];
        int i;

        if (db == NULL || !fka_view_of_folder(db, g_arenas, v, &dg, why, sizeof(why))) {
            fprintf(stderr, "--arenas %s: %s\n", g_arenas, why);
        } else {
            for (i = 0; i < 256; i++) {
                w[i] = v->why[i];
            }
            fks_names_set_arenas(n, v->usable, w);
            for (i = 0; i < dg.n; i++) {
                fprintf(stderr, "%s: %s: %s\n", g_arenas, dg.v[i].level == 2 ? "error" : "warning", dg.v[i].text);
            }
        }
        fkd_diag_free(&dg);
        fkd_db_free(db);
        free(v);
    }
    return n;
}

static FksNames* names_from_iso(const char* iso)
{
    char err[256];
    FksDisc* d;
    FksNames* n;

    if (iso == NULL) {
        return NULL;
    }
    d = fks_disc_open(iso, 1, err, sizeof(err));
    if (d == NULL) {
        fprintf(stderr, "%s\n", err);
        return NULL;
    }
    n = names_from_disc(d);
    fks_disc_close(d);
    return n;
}

static int ieq(const char* a, const char* b)
{
    for (; *a && *b; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
    }
    return *a == *b;
}

/* "y01", "Y01.lsc" -> the disc's spelling */
static const char* find_script(char names[][16], int n, const char* want)
{
    char key[32];
    size_t l;
    int i;

    snprintf(key, sizeof(key), "%s", want);
    l = strlen(key);
    if (l > 4 && ieq(key + l - 4, ".lsc")) {
        key[l - 4] = '\0';
    }
    for (i = 0; i < n; i++) {
        char base[16];

        snprintf(base, sizeof(base), "%s", names[i]);
        base[strlen(base) - 4] = '\0';
        if (ieq(base, key)) {
            return names[i];
        }
    }
    return NULL;
}

static int cmp_msg(const void* a, const void* b)
{
    const FksMsg* x = (const FksMsg*)a;
    const FksMsg* y = (const FksMsg*)b;
    int lx = x->line > 0 ? x->line : 1 << 30, ly = y->line > 0 ? y->line : 1 << 30;

    return lx != ly ? (lx < ly ? -1 : 1) : 0;
}

/* messages in source order (stable enough: equal lines keep their order because the sort key ties are rare), header ones last */
static void report(const FksDiag* d, const char* file, int min_level)
{
    FksDiag sorted = *d;

    sorted.v = (FksMsg*)malloc(sizeof(FksMsg) * (size_t)(d->n + 1));
    if (d->n > 0) {
        memcpy(sorted.v, d->v, sizeof(FksMsg) * (size_t)d->n);
        qsort(sorted.v, (size_t)d->n, sizeof(FksMsg), cmp_msg);
    }
    fks_diag_print(&sorted, file, stderr, min_level);
    free(sorted.v);
}

/* ---- commands ----------------------------------------------------------------------------------------------------------- */

static int cmd_list(int argc, char** argv)
{
    const char* pos[1] = { NULL };
    Opts o;
    char err[256];
    FksDisc* d;
    char names[64][16];
    int i, n;

    if (!parse_opts(argc, argv, 2, &o, pos, 1) || pos[0] == NULL) {
        fprintf(stderr, "usage: fk_script list <iso>\n");
        return 2;
    }
    d = fks_disc_open(pos[0], 1, err, sizeof(err));
    if (d == NULL) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    n = fks_disc_scripts(d, names, 64);
    for (i = 0; i < n; i++) {
        printf("%s\n", names[i]);
    }
    fks_disc_close(d);
    return 0;
}

static int dump_one(const uint8_t* lsc, size_t size, const char* name, const FksNames* names, const Opts* o, const char* out_path)
{
    FksBuf b = { 0 };
    FksDiag dg = { 0 };
    int ok = fks_disassemble(lsc, size, name, names, o->dis_flags, &b, &dg);

    report(&dg, name, 1);
    fks_diag_free(&dg);
    if (!ok) {
        fks_buf_free(&b);
        return 0;
    }
    if (out_path != NULL) {
        ok = write_file(out_path, b.p, b.n);
    } else {
        fwrite(b.p, 1, b.n, stdout);
    }
    fks_buf_free(&b);
    return ok;
}

static int cmd_dump(int argc, char** argv)
{
    const char* pos[1] = { NULL };
    Opts o;
    FksNames* names = NULL;
    int rc = 0;

    if (!parse_opts(argc, argv, 2, &o, pos, 1) || pos[0] == NULL) {
        fprintf(stderr, "usage: fk_script dump <iso|file.lsc> [--script y01|all] [-o <file|dir>] [--iso <iso>] [--no-raw] [--no-comments]\n");
        return 2;
    }
    if (is_iso(pos[0])) {
        char err[256];
        FksDisc* d = fks_disc_open(pos[0], 1, err, sizeof(err));
        char list[64][16];
        int n, i;

        if (d == NULL) {
            fprintf(stderr, "%s\n", err);
            return 1;
        }
        names = names_from_disc(d);
        n = fks_disc_scripts(d, list, 64);
        if (o.script == NULL) {
            fprintf(stderr, "dump of a disc needs --script <name> (see `fk_script list`) or --script all with -o <dir>\n");
            rc = 2;
        } else if (ieq(o.script, "all")) {
            if (o.out == NULL) {
                fprintf(stderr, "--script all needs -o <dir>\n");
                rc = 2;
            } else {
                MKDIR(o.out);
                for (i = 0; i < n; i++) {
                    size_t sz;
                    uint8_t* lsc = fks_disc_read_file(d, list[i], &sz);
                    char path[600];

                    if (lsc == NULL) {
                        fprintf(stderr, "cannot read %s\n", list[i]);
                        rc = 1;
                        continue;
                    }
                    snprintf(path, sizeof(path), "%s/%.*s.txt", o.out, (int)strlen(list[i]) - 4, list[i]);
                    if (!dump_one(lsc, sz, list[i], names, &o, path)) {
                        rc = 1;
                    }
                    free(lsc);
                }
                printf("%d scripts written to %s\n", n, o.out);
            }
        } else {
            const char* nm = find_script(list, n, o.script);
            size_t sz;
            uint8_t* lsc;

            if (nm == NULL) {
                fprintf(stderr, "no script %s on the disc (see `fk_script list`)\n", o.script);
                rc = 1;
            } else if ((lsc = fks_disc_read_file(d, nm, &sz)) == NULL) {
                fprintf(stderr, "cannot read %s\n", nm);
                rc = 1;
            } else {
                rc = dump_one(lsc, sz, nm, names, &o, o.out) ? 0 : 1;
                free(lsc);
            }
        }
        fks_disc_close(d);
    } else {
        size_t sz;
        uint8_t* lsc = read_file(pos[0], &sz);

        if (lsc == NULL) {
            fprintf(stderr, "cannot read %s\n", pos[0]);
            return 1;
        }
        names = names_from_iso(o.iso);
        rc = dump_one(lsc, sz, pos[0], names, &o, o.out) ? 0 : 1;
        free(lsc);
    }
    fks_names_free(names);
    return rc;
}

/* Assembles a text file into `out`; returns the error count. */
static int assemble_file(const char* path, const FksNames* names, uint8_t* out, int* slot_line, FksDiag* dg)
{
    size_t n;
    uint8_t* text = read_file(path, &n);
    int ok;

    if (text == NULL) {
        fprintf(stderr, "cannot read %s\n", path);
        return 1;
    }
    ok = fks_assemble((const char*)text, n, names, out, slot_line, dg);
    free(text);
    return ok ? 0 : (dg->errors > 0 ? dg->errors : 1);
}

static int cmd_build(int argc, char** argv)
{
    const char* pos[1] = { NULL };
    Opts o;
    FksNames* names;
    FksDiag dg = { 0 };
    uint8_t img[FKS_LSC_SIZE];
    static int slot_line[FKS_CMD_COUNT];
    int errs;

    if (!parse_opts(argc, argv, 2, &o, pos, 1) || pos[0] == NULL || o.out == NULL) {
        fprintf(stderr, "usage: fk_script build <file.txt> -o <file.lsc> [--iso <iso>] [--strict] [--no-check] [--new-mission] [--text <text.toml>] [--new-monster <id>=<name>] [--arenas <mod folder>]\n");
        return 2;
    }
    if (o.text != NULL && load_text_ids(o.text) < 0) {
        return 1;
    }
    names = names_from_iso(o.iso);
    errs = assemble_file(pos[0], names, img, slot_line, &dg);
    if (errs == 0 && !o.no_check) {
        FksCheckOpts co;

        check_opts(&o, &co);
        fks_check_ex(img, sizeof(img), names, &co, slot_line, &dg);
    }
    report(&dg, pos[0], 1);
    errs = dg.errors;
    printf("%s: %d error(s), %d warning(s)\n", pos[0], dg.errors, dg.warnings);
    fks_diag_free(&dg);
    fks_names_free(names);
    if (errs != 0) {
        fprintf(stderr, "not written\n");
        return 1;
    }
    return write_file(o.out, img, sizeof(img)) ? 0 : 1;
}

static int cmd_check(int argc, char** argv)
{
    const char* pos[1] = { NULL };
    Opts o;
    FksNames* names;
    FksDiag dg = { 0 };
    static int slot_line[FKS_CMD_COUNT];
    uint8_t img[FKS_LSC_SIZE];
    size_t sz;
    uint8_t* data;

    if (!parse_opts(argc, argv, 2, &o, pos, 1) || pos[0] == NULL) {
        fprintf(stderr, "usage: fk_script check <file.lsc|file.txt> [--iso <iso>] [--strict] [--new-mission] [--text <text.toml>] [--new-monster <id>=<name>] [--arenas <mod folder>]\n");
        return 2;
    }
    if (o.text != NULL && load_text_ids(o.text) < 0) {
        return 1;
    }
    names = names_from_iso(o.iso);
    data = read_file(pos[0], &sz);
    if (data == NULL) {
        fprintf(stderr, "cannot read %s\n", pos[0]);
        return 1;
    }
    {
        FksCheckOpts co;

        check_opts(&o, &co);
        if (sz == FKS_LSC_SIZE) {
            memcpy(img, data, sz);
            fks_check_ex(img, sz, names, &co, NULL, &dg);
        } else if (fks_assemble((const char*)data, sz, names, img, slot_line, &dg)) {
            fks_check_ex(img, sizeof(img), names, &co, slot_line, &dg);
        }
    }
    free(data);
    report(&dg, pos[0], o.strict ? 0 : 1);
    printf("%s: %d error(s), %d warning(s)\n", pos[0], dg.errors, dg.warnings);
    {
        int e = dg.errors;

        fks_diag_free(&dg);
        fks_names_free(names);
        return e ? 1 : 0;
    }
}

static int cmd_roundtrip(int argc, char** argv)
{
    const char* pos[1] = { NULL };
    Opts o;
    char err[256];
    FksDisc* d;
    FksNames* names;
    char list[64][16];
    int n, i, same = 0, total = 0, same_clean = 0, chk_err = 0, chk_warn = 0;

    if (!parse_opts(argc, argv, 2, &o, pos, 1) || pos[0] == NULL) {
        fprintf(stderr, "usage: fk_script roundtrip <iso> [--script y01]\n");
        return 2;
    }
    d = fks_disc_open(pos[0], 1, err, sizeof(err));
    if (d == NULL) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    names = names_from_disc(d);
    n = fks_disc_scripts(d, list, 64);
    for (i = 0; i < n; i++) {
        size_t sz;
        uint8_t* lsc;
        FksBuf b = { 0 };
        FksDiag dg = { 0 };
        uint8_t img[FKS_LSC_SIZE];
        int ok, diff = -1, j;

        if (o.script != NULL && find_script(list + i, 1, o.script) == NULL) {
            continue;
        }
        lsc = fks_disc_read_file(d, list[i], &sz);
        if (lsc == NULL || sz != FKS_LSC_SIZE) {
            printf("%-10s cannot read\n", list[i]);
            total++;
            continue;
        }
        total++;
        fks_disassemble(lsc, sz, list[i], names, o.dis_flags, &b, &dg);
        ok = fks_assemble(b.p, b.n, names, img, NULL, &dg);
        for (j = 0; ok && j < (int)FKS_LSC_SIZE; j++) {
            if (img[j] != lsc[j]) {
                diff = j;
                break;
            }
        }
        if (ok && diff < 0) {
            same++;
            printf("%-10s identical (%u bytes of text)", list[i], (unsigned)b.n);
        } else {
            printf("%-10s DIFFERENT%s", list[i], ok ? "" : " (assembler errors)");
            if (diff >= 0) {
                printf(": first difference at offset 0x%04X (slot %d): original %02X, rebuilt %02X", diff,
                       diff >= (int)FKS_CMD_BASE ? (diff - (int)FKS_CMD_BASE) / 16 : -1, lsc[diff], img[diff]);
            }
            report(&dg, list[i], 2);
        }
        /* without the original bytes only the meaningful bytes survive: it must still assemble and check */
        {
            FksBuf b2 = { 0 };
            FksDiag d2 = { 0 };
            uint8_t img2[FKS_LSC_SIZE];
            FksDiag dc = { 0 };

            fks_disassemble(lsc, sz, list[i], names, FKS_DIS_NO_RAW | FKS_DIS_NO_COMMENTS, &b2, &d2);
            if (fks_assemble(b2.p, b2.n, names, img2, NULL, &d2)) {
                /* the clean text must rebuild a file whose own clean text is the same: every meaningful byte survives */
                FksBuf b3 = { 0 };

                fks_disassemble(img2, FKS_LSC_SIZE, list[i], names, FKS_DIS_NO_RAW | FKS_DIS_NO_COMMENTS, &b3, &d2);
                if (b3.n == b2.n && memcmp(b3.p, b2.p, b2.n) == 0) {
                    same_clean++;
                } else {
                    fks_diag(&d2, 2, 0, "clean text differs after a rebuild");
                }
                fks_buf_free(&b3);
            }
            fks_check(lsc, sz, names, 0, NULL, &dc);
            chk_err += dc.errors;
            chk_warn += dc.warnings;
            printf("  [clean text assembles: %s; check: %d error(s), %d warning(s)]\n", d2.errors ? "NO" : "yes", dc.errors, dc.warnings);
            fks_diag_free(&dc);
            fks_diag_free(&d2);
            fks_buf_free(&b2);
        }
        fks_buf_free(&b);
        fks_diag_free(&dg);
        free(lsc);
    }
    printf("round trip: %d/%d byte-identical (clean text assembled: %d/%d; checker on the originals: %d errors, %d warnings)\n", same, total, same_clean,
           total, chk_err, chk_warn);
    fks_names_free(names);
    fks_disc_close(d);
    return same == total ? 0 : 1;
}

/* ---- hexdump and bytediff --------------------------------------------------------------------------------------------------- */

/* The file name part of a path. */
static const char* base_name(const char* p)
{
    const char* s = p;

    for (; *p; p++) {
        if (*p == '/' || *p == '\\') {
            s = p + 1;
        }
    }
    return s;
}

typedef struct Loaded {
    uint8_t img[FKS_LSC_SIZE];
    char name[64];       /* the disc's spelling when known ("y01.lsc"), else the file name */
    long long iso_base;  /* where the disc's file of that name starts in the image, -1 when unknown */
} Loaded;

/* A script from a disc image (with --script), a built .lsc file or a text file (assembled). `disc` (may be NULL) gives the names and
 * the ISO offset. Returns 0 with a message on failure. */
static int load_script_arg(const char* path, const char* script, FksDisc* disc, const FksNames* names, Loaded* out)
{
    size_t sz = 0;
    uint8_t* data;
    char list[64][16];
    int n;
    const char* nm;

    memset(out, 0, sizeof(*out));
    out->iso_base = -1;
    if (is_iso(path)) {
        char err[256];
        FksDisc* d = fks_disc_open(path, 1, err, sizeof(err));

        if (d == NULL) {
            fprintf(stderr, "%s\n", err);
            return 0;
        }
        n = fks_disc_scripts(d, list, 64);
        if (script == NULL || (nm = find_script(list, n, script)) == NULL) {
            fprintf(stderr, script == NULL ? "%s: a disc image needs --script <name> (see `fk_script list`)\n" : "no script %s on the disc\n",
                    script == NULL ? path : script);
            fks_disc_close(d);
            return 0;
        }
        data = fks_disc_read_file(d, nm, &sz);
        snprintf(out->name, sizeof(out->name), "%s", nm);
        out->iso_base = fks_disc_file_offset(d, nm);
        fks_disc_close(d);
        if (data == NULL || sz != FKS_LSC_SIZE) {
            fprintf(stderr, "cannot read %s\n", nm);
            free(data);
            return 0;
        }
        memcpy(out->img, data, FKS_LSC_SIZE);
        free(data);
        return 1;
    }
    data = read_file(path, &sz);
    if (data == NULL) {
        fprintf(stderr, "cannot read %s\n", path);
        return 0;
    }
    if (sz == FKS_LSC_SIZE) {
        memcpy(out->img, data, FKS_LSC_SIZE);
    } else {
        FksDiag dg = { 0 };
        int ok = fks_assemble((const char*)data, sz, names, out->img, NULL, &dg);

        if (!ok || dg.errors > 0) {
            report(&dg, path, 2);
            fprintf(stderr, "%s: not a %u-byte script and its text does not assemble\n", path, FKS_LSC_SIZE);
            fks_diag_free(&dg);
            free(data);
            return 0;
        }
        fks_diag_free(&dg);
    }
    free(data);
    /* the name: --script, else the file name (a text file "y01.txt" stands for y01.lsc) */
    snprintf(out->name, sizeof(out->name), "%s", script != NULL ? script : base_name(path));
    {
        size_t l = strlen(out->name);

        if (l > 4 && out->name[l - 4] == '.') {
            out->name[l - 4] = '\0';
        }
    }
    if (disc != NULL) {
        n = fks_disc_scripts(disc, list, 64);
        nm = find_script(list, n, out->name);
        if (nm != NULL) {
            snprintf(out->name, sizeof(out->name), "%s", nm);
            out->iso_base = fks_disc_file_offset(disc, nm);
            return 1;
        }
    }
    strncat(out->name, ".lsc", sizeof(out->name) - strlen(out->name) - 1);
    return 1;
}

/* The disc for names and offsets: the --iso option, or the first argument when it is an image. */
static FksDisc* open_names_disc(const char* iso, const char* first, FksNames** names)
{
    char err[256];
    const char* p = iso != NULL ? iso : (first != NULL && is_iso(first) ? first : NULL);
    FksDisc* d;

    *names = NULL;
    if (p == NULL) {
        return NULL;
    }
    d = fks_disc_open(p, 1, err, sizeof(err));
    if (d == NULL) {
        fprintf(stderr, "%s\n", err);
        return NULL;
    }
    *names = names_from_disc(d);
    return d;
}

static int write_or_print(const char* out, const FksBuf* b)
{
    if (out != NULL) {
        if (!write_file(out, b->p, b->n)) {
            return 0;
        }
        fprintf(stderr, "written to %s\n", out);
        return 1;
    }
    fwrite(b->p, 1, b->n, stdout);
    return 1;
}

static int cmd_hexdump(int argc, char** argv)
{
    const char* pos[1] = { NULL };
    Opts o;
    FksNames* names = NULL;
    FksDisc* disc;
    Loaded* l = (Loaded*)malloc(sizeof(Loaded));
    FksBuf b = { 0 };
    int rc = 1;

    if (!parse_opts(argc, argv, 2, &o, pos, 1) || pos[0] == NULL) {
        fprintf(stderr, "usage: fk_script hexdump <iso|file.lsc|file.txt> [--script y01] [--annotate] [--iso-offsets] [--iso <iso>] [-o <file.txt>]\n");
        free(l);
        return 2;
    }
    disc = open_names_disc(o.iso, pos[0], &names);
    if (load_script_arg(pos[0], o.script, disc, names, l)) {
        if (o.iso_offsets && l->iso_base < 0) {
            fprintf(stderr, "--iso-offsets needs the disc (--iso <iso>) and a script name it has (--script)\n");
        } else {
            fks_hexdump(l->img, FKS_LSC_SIZE, l->name, names, l->iso_base, (o.annotate ? FKS_HEX_ANNOTATE : 0u) | (o.iso_offsets ? FKS_HEX_ISO : 0u), &b);
            rc = write_or_print(o.out, &b) ? 0 : 1;
        }
    }
    fks_buf_free(&b);
    fks_names_free(names);
    fks_disc_close(disc);
    free(l);
    return rc;
}

static int cmd_bytediff(int argc, char** argv)
{
    const char* pos[2] = { NULL, NULL };
    Opts o;
    FksNames* names = NULL;
    FksDisc* disc;
    Loaded* a = (Loaded*)malloc(sizeof(Loaded));
    Loaded* b = (Loaded*)malloc(sizeof(Loaded));
    FksBuf t = { 0 };
    FksByteDiff d;
    int rc = 1;

    if (!parse_opts(argc, argv, 2, &o, pos, 2) || pos[0] == NULL || pos[1] == NULL) {
        fprintf(stderr, "usage: fk_script bytediff <original: iso|file.lsc|file.txt> <new: file.lsc|file.txt> [--script y01] [--iso <iso>] [-o <file.txt>]\n");
        free(a);
        free(b);
        return 2;
    }
    disc = open_names_disc(o.iso, pos[0], &names);
    if (load_script_arg(pos[0], o.script, disc, names, a) && load_script_arg(pos[1], o.script != NULL ? o.script : a->name, disc, names, b)) {
        fks_bytediff(a->img, b->img, names, &d);
        fks_bytediff_text(&d, a->name, a->iso_base, &t);
        rc = write_or_print(o.out, &t) ? 0 : 1;
        fks_bytediff_free(&d);
    }
    fks_buf_free(&t);
    fks_names_free(names);
    fks_disc_close(disc);
    free(a);
    free(b);
    return rc;
}

static void ops_text(void)
{
    int i, k;

    for (i = 0; i < fks_op_count(); i++) {
        const FksOp* op = fks_op_at(i);

        printf("%2d %-20s", op->op, op->name);
        for (k = 0; k < op->nf; k++) {
            printf(" %s", op->f[k].name);
        }
        printf("\n");
    }
}

static void ops_markdown(void)
{
    int i, k;

    for (i = 0; i < fks_op_count(); i++) {
        const FksOp* op = fks_op_at(i);

        printf("### %d `%s`%s\n\n%s.%s\n\n", op->op, op->name, op->hub == FKS_HUB_YES ? " (map and hub)" : op->hub == FKS_HUB_ONLY ? " (story hub only)" : "", op->doc,
               op->flow == FLOW_COND ? " Conditional: `taken` and `not_taken` are call targets." : "");
        if (op->alias != NULL) {
            printf("The assembler also reads the older name `%s`.\n\n", op->alias);
        }
        if (op->nf > 0) {
            printf("| Argument | Byte | Meaning |\n|---|---|---|\n");
            for (k = 0; k < op->nf; k++) {
                const FksField* f = &op->f[k];
                const FksSym* s;
                char syms[200] = "";

                for (s = f->syms; s != NULL && s->name != NULL; s++) {
                    char one[40];

                    snprintf(one, sizeof(one), "%s%s=%d", syms[0] ? ", " : "", s->name, s->value);
                    strncat(syms, one, sizeof(syms) - strlen(syms) - 1);
                }
                printf("| `%s` | %u%s | %s%s%s%s%s%s%s |\n", f->name, f->off, f->width == 2 ? (f->sgn ? " (s16)" : " (u16)") : "", f->doc,
                       syms[0] && f->doc[0] ? "; " : "", syms[0] ? "names: " : "", syms, f->alias != NULL ? "; also read as `" : "",
                       f->alias != NULL ? f->alias : "", f->alias != NULL ? "`" : "");
            }
            printf("\n");
        }
    }
}

static int cmd_ops(int argc, char** argv)
{
    Opts o;

    if (!parse_opts(argc, argv, 2, &o, NULL, 0)) {
        return 2;
    }
    if (o.markdown) {
        ops_markdown();
    } else {
        ops_text();
    }
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 2 || (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        fprintf(stderr,
                "fk_script: mission script disassembler / assembler / validator (Yu-Gi-Oh! The Falsebound Kingdom, USA)\n"
                "  fk_script list      <iso>\n"
                "  fk_script dump      <iso|file.lsc> [--script y01|all] [-o <file|dir>] [--iso <iso>] [--no-raw] [--no-comments]\n"
                "  fk_script build     <file.txt> -o <file.lsc> [--iso <iso>] [--strict] [--no-check] [--new-mission] [--text <text.toml>] [--new-monster <id>=<name>] [--arenas <mod folder>]\n"
                "  fk_script check     <file.lsc|file.txt> [--iso <iso>] [--strict] [--new-mission] [--text <text.toml>] [--new-monster <id>=<name>] [--arenas <mod folder>]\n"
                "  fk_script roundtrip <iso> [--script y01]\n"
                "  fk_script ops       [--markdown]\n"
                "  fk_script hexdump   <iso|file.lsc|file.txt> [--script y01] [--annotate] [--iso-offsets] [--iso <iso>] [-o <file.txt>]\n"
                "  fk_script bytediff  <original: iso|file.lsc|file.txt> <new: file.lsc|file.txt> [--script y01] [--iso <iso>] [-o <file.txt>]\n"
                "Put a built script into a patched disc copy with: fk_isotool patch --disc <iso> --out <new.iso> --file y01.lsc=<built file>\n");
        return argc < 2 ? 2 : 0;
    }
    if (strcmp(argv[1], "list") == 0) return cmd_list(argc, argv);
    if (strcmp(argv[1], "dump") == 0) return cmd_dump(argc, argv);
    if (strcmp(argv[1], "build") == 0) return cmd_build(argc, argv);
    if (strcmp(argv[1], "check") == 0) return cmd_check(argc, argv);
    if (strcmp(argv[1], "roundtrip") == 0) return cmd_roundtrip(argc, argv);
    if (strcmp(argv[1], "ops") == 0) return cmd_ops(argc, argv);
    if (strcmp(argv[1], "hexdump") == 0) return cmd_hexdump(argc, argv);
    if (strcmp(argv[1], "bytediff") == 0) return cmd_bytediff(argc, argv);
    fprintf(stderr, "unknown command %s\n", argv[1]);
    return 2;
}
