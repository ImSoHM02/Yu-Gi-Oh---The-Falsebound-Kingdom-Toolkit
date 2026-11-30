/*
 * fk_event: the command-line twin of the toolkit's Cut-scenes tab. Lists, dumps, builds and checks the cut-scene (event script) block of
 * Yu-Gi-Oh! The Falsebound Kingdom (USA) in main.dol (EVENTS.md).
 */
#define _CRT_SECURE_NO_WARNINGS
#include "fke.h"
#include "fke_patch.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

    if (f == NULL || fwrite(data, 1, n, f) != n) {
        fprintf(stderr, "cannot write %s\n", path);
        if (f != NULL) {
            fclose(f);
        }
        return 0;
    }
    fclose(f);
    return 1;
}

static int ends_with(const char* s, const char* suf)
{
    size_t a = strlen(s), b = strlen(suf);
    size_t i;

    if (a < b) {
        return 0;
    }
    for (i = 0; i < b; i++) {
        if (tolower((unsigned char)s[a - b + i]) != tolower((unsigned char)suf[i])) {
            return 0;
        }
    }
    return 1;
}

/* A source of main.dol: a disc image (.iso/.gcm) or a main.dol file. */
typedef struct Src {
    FksDisc* disc;
    uint8_t* dol;
    size_t dol_size;
    FksNames* names;
    FkeBlock block;
} Src;

static int open_src(const char* path, Src* s)
{
    char err[300];

    memset(s, 0, sizeof(*s));
    if (ends_with(path, ".dol")) {
        s->dol = read_file(path, &s->dol_size);
        if (s->dol == NULL) {
            fprintf(stderr, "cannot read %s\n", path);
            return 0;
        }
    } else {
        const uint8_t* d;

        s->disc = fks_disc_open(path, 0, err, sizeof(err));
        if (s->disc == NULL) {
            fprintf(stderr, "%s: %s\n", path, err);
            return 0;
        }
        d = fks_disc_dol(s->disc, &s->dol_size);
        s->dol = (uint8_t*)malloc(s->dol_size + 1);
        memcpy(s->dol, d, s->dol_size);
    }
    if (!fke_block_from_dol(s->dol, s->dol_size, &s->block, err, sizeof(err))) {
        fprintf(stderr, "%s: %s\n", path, err);
        return 0;
    }
    s->names = fks_names_from_dol(s->dol, s->dol_size);
    return 1;
}

static void close_src(Src* s)
{
    if (s->disc != NULL) {
        fks_disc_close(s->disc);
    }
    free(s->dol);
    fks_names_free(s->names);
    memset(s, 0, sizeof(*s));
}

static int same_block(const FkeBlock* a, const FkeBlock* b, char* why, size_t n)
{
    int i;

    if (a->n != b->n) {
        snprintf(why, n, "%d scripts != %d", a->n, b->n);
        return 0;
    }
    for (i = 0; i < (int)FKE_CMD_MAX; i++) {
        if (a->cmd[i] != b->cmd[i]) {
            snprintf(why, n, "command byte 0x%04X: 0x%02X != 0x%02X", i, a->cmd[i], b->cmd[i]);
            return 0;
        }
    }
    for (i = 0; i <= a->n; i++) {
        if (a->entry[i] != b->entry[i]) {
            snprintf(why, n, "table entry %d: 0x%04X != 0x%04X", i, a->entry[i], b->entry[i]);
            return 0;
        }
    }
    for (i = 0; i < a->n; i++) {
        if (a->id[i] != b->id[i]) {
            snprintf(why, n, "id of script %d: %u != %u", i, a->id[i], b->id[i]);
            return 0;
        }
    }
    return 1;
}

/* Mission scripts that start each id (the `event` command, opcode 12, of every .lsc file on the disc). */
static void mission_refs(FksDisc* disc, const FkeBlock* b, char refs[FKE_MAX_SCRIPTS][200])
{
    char names[64][16];
    int n = disc != NULL ? fks_disc_scripts(disc, names, 64) : 0, i;
    const FksOp* op = fks_op_by_code(12);

    memset(refs, 0, (size_t)FKE_MAX_SCRIPTS * 200);
    for (i = 0; i < n && op != NULL; i++) {
        size_t sz = 0;
        uint8_t* lsc = fks_disc_read_file(disc, names[i], &sz);
        unsigned slot;

        if (lsc == NULL || sz != FKS_LSC_SIZE) {
            free(lsc);
            continue;
        }
        for (slot = 0; slot < FKS_CMD_COUNT; slot++) {
            const uint8_t* rec = lsc + FKS_CMD_BASE + slot * FKS_REC;
            int g, m, k;
            uint32_t id;

            if (rec[0] != 0 || rec[1] != 12) {
                continue;
            }
            g = fks_field_get(&op->f[0], rec);
            m = fks_field_get(&op->f[1], rec);
            id = (uint32_t)g * 10000u + (uint32_t)m;
            for (k = 0; k < b->n; k++) {
                if (b->id[k] == id) {
                    size_t l = strlen(refs[k]);
                    char nm[16];
                    size_t j;

                    snprintf(nm, sizeof(nm), "%s", names[i]);
                    for (j = 0; nm[j]; j++) {
                        nm[j] = (char)tolower((unsigned char)nm[j]);
                    }
                    if (strstr(refs[k], nm) == NULL && l + 16 < 200) {
                        snprintf(refs[k] + l, 200 - l, "%s%s", l ? ", " : "", nm);
                    }
                    break;
                }
            }
        }
        free(lsc);
    }
}

static int cmd_list(int argc, char** argv)
{
    Src s;
    static FkeSummary sum[FKE_MAX_ENTRIES];
    static char refs[FKE_MAX_SCRIPTS][200];
    int i;

    if (argc < 1 || !open_src(argv[0], &s)) {
        return 2;
    }
    fke_summaries(&s.block, s.names, sum);
    mission_refs(s.disc, &s.block, refs);
    if (s.block.patched) {
        printf("extended: %d scripts (code patch \"More cut-scene numbers\")\n", s.block.n);
    }
    printf("%u of %u bytes used, %d free\n", s.block.used, fke_block_room(&s.block), (int)fke_block_room(&s.block) - (int)s.block.used);
    printf("  #  group/number  offset  bytes  cmds talks  started by / first line\n");
    for (i = 0; i <= s.block.n; i++) {
        const FkeSummary* m = &sum[i];
        char idt[24] = "-";

        if (i > 0) {
            snprintf(idt, sizeof(idt), "%u/%u", fke_id_group(m->id), fke_id_number(m->id));
        }
        printf("%3d  %-12s  0x%04X  %5u  %4d %5d  %s\n", m->number, idt, m->start, m->size, m->commands, m->talks,
               i > 0 && refs[i - 1][0] ? refs[i - 1] : m->started_by);
        if (m->first_text[0]) {
            printf("%46s\"%s\"\n", "", m->first_text);
        }
    }
    close_src(&s);
    return 0;
}

static int dump_text(const FkeBlock* b, const FksNames* names, unsigned flags, FksBuf* out)
{
    return fke_disassemble(b, names, flags, out);
}

static int cmd_dump(int argc, char** argv)
{
    Src s;
    const char* out = NULL;
    unsigned flags = 0;
    FksBuf t = { 0 };
    int i, ok;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out = argv[++i];
        } else if (strcmp(argv[i], "--no-comments") == 0) {
            flags |= FKE_DIS_NO_COMMENTS;
        } else {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (argc < 1 || !open_src(argv[0], &s)) {
        return 2;
    }
    dump_text(&s.block, s.names, flags, &t);
    ok = out != NULL ? write_file(out, t.p, t.n) : (fwrite(t.p, 1, t.n, stdout) == t.n);
    if (out != NULL && ok) {
        fprintf(stderr, "%s: %zu bytes of text\n", out, t.n);
    }
    fks_buf_free(&t);
    close_src(&s);
    return ok ? 0 : 1;
}

/* extend: -1 as the base main.dol has it (or the text's .extend line), 1 on, 0 off */
static int assemble_file(const char* path, Src* base, FkeBlock* out, int strict_check, int extend)
{
    size_t n = 0;
    uint8_t* text = read_file(path, &n);
    FksDiag d = { 0 };
    FkeAsmInfo info = { 0 };
    int ok, lines = 1;
    size_t i;

    if (text == NULL) {
        fprintf(stderr, "cannot read %s\n", path);
        return 0;
    }
    for (i = 0; i < n; i++) {
        lines += text[i] == '\n';
    }
    info.lines = lines;
    info.line_off = (int*)calloc((size_t)lines, sizeof(int));
    info.line_script = (int*)calloc((size_t)lines, sizeof(int));
    *out = base->block;
    if (extend >= 0) {
        out->extend = extend;
    }
    ok = fke_assemble((const char*)text, n, base->names, out, &info, &d);
    if (extend == 0 && out->extend) {
        out->extend = 0; /* --no-extend wins over the text's .extend line */
        if (fke_needs_patch(out)) {
            fks_diag(&d, 2, 0, "--no-extend: the text has %d scripts and %u bytes of commands, which need the code patch", out->n, out->used);
            ok = 0;
        }
    }
    if (ok && strict_check) {
        fke_check(out, base->names, info.line_off, info.n_lines, &d);
        ok = d.errors == 0;
    }
    fks_diag_print(&d, path, stderr, 1);
    if (ok) {
        uint32_t room = fke_block_room(out);

        fprintf(stderr, "%s: %d scripts, %u of %u bytes used, %d free (mark commands: %u bytes)%s%s\n", path, out->n, out->used, room,
                (int)room - (int)out->used, info.mark_bytes, fke_needs_patch(out) ? "; with the code patch" : "",
                d.warnings ? "; see the warnings" : "");
    }
    free(info.line_off);
    free(info.line_script);
    fks_diag_free(&d);
    free(text);
    return ok;
}

static int cmd_build(int argc, char** argv)
{
    const char* out = NULL;
    const char* base_path = NULL;
    int as_block = 0, check = 1, extend = -1, i;
    Src s;
    static FkeBlock b;
    char err[300];

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out = argv[++i];
        } else if ((strcmp(argv[i], "--iso") == 0 || strcmp(argv[i], "--dol") == 0) && i + 1 < argc) {
            base_path = argv[++i];
        } else if (strcmp(argv[i], "--block") == 0) {
            as_block = 1;
        } else if (strcmp(argv[i], "--no-check") == 0) {
            check = 0;
        } else if (strcmp(argv[i], "--extend") == 0) {
            extend = 1;
        } else if (strcmp(argv[i], "--no-extend") == 0) {
            extend = 0;
        } else {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (argc < 1 || out == NULL || base_path == NULL) {
        fprintf(stderr, "usage: fk_event build <file.txt> -o <main.dol|block.bin> --iso <iso> | --dol <main.dol> [--block] [--no-check] "
                        "[--extend | --no-extend]\n");
        return 2;
    }
    if (!open_src(base_path, &s)) {
        return 2;
    }
    if (!assemble_file(argv[0], &s, &b, check, extend)) {
        close_src(&s);
        return 1;
    }
    if (as_block) {
        static uint8_t buf[FKE_BLOCK_FILE_MAX];
        size_t n = fke_block_file(&b, buf, sizeof(buf));

        i = write_file(out, buf, n);
    } else {
        if (!fke_block_to_dol(&b, s.dol, s.dol_size, err, sizeof(err))) {
            fprintf(stderr, "%s\n", err);
            close_src(&s);
            return 1;
        }
        i = write_file(out, s.dol, s.dol_size);
    }
    if (i) {
        fprintf(stderr, "%s written (%s)\n", out, as_block ? "the block: offset table and commands" : "main.dol with the new block");
        if (!as_block && (fke_needs_patch(&b) || s.block.patched)) {
            FksBuf t = { 0 };

            fke_patch_listing(&b, &t);
            fprintf(stderr, "%s", t.p != NULL ? t.p : "");
            fks_buf_free(&t);
        }
    }
    close_src(&s);
    return i ? 0 : 1;
}

static int cmd_check(int argc, char** argv)
{
    const char* base_path = NULL;
    Src s;
    int i, errors;

    for (i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "--iso") == 0 || strcmp(argv[i], "--dol") == 0) && i + 1 < argc) {
            base_path = argv[++i];
        }
    }
    if (argc < 1) {
        fprintf(stderr, "usage: fk_event check <iso|main.dol|file.txt> [--iso <iso> | --dol <main.dol>]\n");
        return 2;
    }
    if (ends_with(argv[0], ".txt")) {
        static FkeBlock b;

        if (base_path == NULL) {
            fprintf(stderr, "checking text needs --iso or --dol (names, archive sizes and the ids it leaves out)\n");
            return 2;
        }
        if (!open_src(base_path, &s)) {
            return 2;
        }
        errors = assemble_file(argv[0], &s, &b, 1, -1) ? 0 : 1;
        close_src(&s);
        return errors;
    } else {
        FksDiag d = { 0 };

        if (!open_src(argv[0], &s)) {
            return 2;
        }
        errors = fke_check(&s.block, s.names, NULL, 0, &d);
        fks_diag_print(&d, argv[0], stdout, 0);
        printf("%s: %d error(s), %d warning(s); %d scripts, %u of %u bytes used%s\n", argv[0], d.errors, d.warnings, s.block.n, s.block.used,
               fke_block_room(&s.block), s.block.patched ? " (extended)" : "");
        fks_diag_free(&d);
        close_src(&s);
        return errors ? 1 : 0;
    }
}

static int cmd_roundtrip(int argc, char** argv)
{
    Src s;
    unsigned pass;
    int bad = 0;

    if (argc < 1 || !open_src(argv[0], &s)) {
        return 2;
    }
    for (pass = 0; pass < 2; pass++) {
        FksBuf t = { 0 };
        FksDiag d = { 0 };
        static FkeBlock b;
        char why[200] = "";
        unsigned flags = pass ? FKE_DIS_NO_COMMENTS : 0;

        b = s.block;
        memset(b.cmd, 0x5A, sizeof(b.cmd));
        memset(b.entry, 0, sizeof(b.entry));
        memset(b.id, 0, sizeof(b.id));
        b.n = FKE_SCRIPTS;
        b.extend = 0; /* the dump's .extend line must turn it on */
        fke_disassemble(&s.block, s.names, flags, &t);
        if (!fke_assemble(t.p, t.n, s.names, &b, NULL, &d)) {
            fks_diag_print(&d, "dump", stderr, 1);
            bad++;
        } else if (!same_block(&s.block, &b, why, sizeof(why))) {
            fprintf(stderr, "roundtrip (%s): %s\n", pass ? "no comments" : "with comments", why);
            bad++;
        } else {
            printf("roundtrip (%s): %zu bytes of text, block, offset table and ids byte-identical\n", pass ? "no comments" : "with comments", t.n);
        }
        fks_buf_free(&t);
        fks_diag_free(&d);
    }
    close_src(&s);
    return bad ? 1 : 0;
}

/* Damaged copies of the block: random bytes, offsets and ids changed. Each one must disassemble, assemble back to the same bytes and
 * go through the checker (which may refuse it) without a crash. */
static int cmd_fuzz(int argc, char** argv)
{
    Src s;
    int count = argc > 1 ? atoi(argv[1]) : 1000, i, bad = 0, refused = 0;
    unsigned seed = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 1u;

    if (argc < 1 || !open_src(argv[0], &s)) {
        return 2;
    }
    srand(seed);
    for (i = 0; i < count; i++) {
        static FkeBlock m, b;
        FksBuf t = { 0 };
        FksDiag d = { 0 };
        int k, n = 1 + rand() % 12;
        int room = (int)(s.block.used > FKE_BLOCK_SIZE ? s.block.used : FKE_BLOCK_SIZE);
        char why[200];

        m = s.block;
        for (k = 0; k < n; k++) {
            int what = rand() % 10;

            if (what < 6) {
                m.cmd[rand() % room] = (uint8_t)(what < 3 ? rand() % 24 : rand() % 256);
            } else if (what < 8) {
                m.entry[rand() % (m.n + 1)] = (uint16_t)(rand() % (room + 64));
            } else if (what < 9) {
                m.id[rand() % m.n] = (uint32_t)rand() * 7919u;
            } else {
                int at = rand() % room, len = 1 + rand() % 64;

                memset(m.cmd + at, rand() % 256, (size_t)(at + len <= room ? len : room - at));
            }
        }
        fke_block_measure(&m);
        fke_disassemble(&m, s.names, (unsigned)(i & 1), &t);
        b = s.block;
        memset(b.cmd, 0xA5, sizeof(b.cmd));
        if (!fke_assemble(t.p, t.n, s.names, &b, NULL, &d)) {
            fprintf(stderr, "fuzz %d: the dump does not assemble:\n", i);
            fks_diag_print(&d, "dump", stderr, 2);
            bad++;
        } else if (!same_block(&m, &b, why, sizeof(why))) {
            fprintf(stderr, "fuzz %d: %s\n", i, why);
            bad++;
        }
        fks_diag_free(&d);
        d = (FksDiag){ 0 };
        if (fke_check(&m, s.names, NULL, 0, &d) > 0) {
            refused++;
        }
        fks_diag_free(&d);
        fks_buf_free(&t);
    }
    printf("fuzz: %d damaged blocks, %d round-trip failures, %d refused by the check, %d accepted\n", count, bad, refused, count - refused);
    close_src(&s);
    return bad ? 1 : 0;
}

static int cmd_block(int argc, char** argv)
{
    Src s;
    static uint8_t buf[FKE_BLOCK_FILE_MAX];
    size_t n;
    int ok;

    if (argc < 3 || strcmp(argv[1], "-o") != 0) {
        fprintf(stderr, "usage: fk_event block <iso|main.dol> -o <block.bin>\n");
        return 2;
    }
    if (!open_src(argv[0], &s)) {
        return 2;
    }
    n = fke_block_file(&s.block, buf, sizeof(buf));
    ok = write_file(argv[2], buf, n);
    close_src(&s);
    return ok ? 0 : 1;
}

/* The code patch of a main.dol: its state and the 15 instructions. */
static int cmd_patch(int argc, char** argv)
{
    Src s;
    FkePatch p;
    FksBuf t = { 0 };

    if (argc < 1) {
        fprintf(stderr, "usage: fk_event patch <iso|main.dol>\n");
        return 2;
    }
    memset(&s, 0, sizeof(s));
    if (!open_src(argv[0], &s)) {
        return 2;
    }
    fke_patch_read(s.dol, s.dol_size, &p);
    if (p.state == 1) {
        printf("extended: %u scripts; area 0x%08X..0x%08X (%u bytes): ids 0x%08X, offsets 0x%08X, commands 0x%08X (%u bytes)\n", p.n, p.area,
               FKE_PATCH_AREA_END, p.area_size, p.ids, p.table, p.cmd, p.cmd_size);
    } else {
        printf("the game's own code: 51 scripts (offsets 0x%08X, commands 0x%08X, ids 0x%08X)\n", p.table, p.cmd, p.ids);
    }
    printf("room for the cut-scene area if the patch is used: %u bytes (the text bank, identical messages stored once, leaves them free)\n",
           s.block.ext_room);
    fke_patch_listing(&s.block, &t);
    printf("%s", t.p != NULL ? t.p : "");
    fks_buf_free(&t);
    close_src(&s);
    return 0;
}

static int cmd_ops(int argc, char** argv)
{
    int md = argc > 0 && strcmp(argv[0], "--markdown") == 0, i, f;

    for (i = 0; i < FKE_OP_COUNT; i++) {
        const FkeOp* op = fke_op_by_code(i);

        if (md) {
            printf("### %d `%s` (%d byte%s)\n\n%s\n\n", op->op, op->name, 1 + op->len, op->len ? "s" : "", op->doc);
            if (op->nf) {
                printf("| argument | bytes | meaning | names |\n|---|---|---|---|\n");
            }
            for (f = 0; f < op->nf; f++) {
                const FkeField* fd = &op->f[f];
                const FksSym* s;
                char syms[300] = "";
                size_t l = 0;

                for (s = fd->syms; s != NULL && s->name != NULL; s++) {
                    l += (size_t)snprintf(syms + l, sizeof(syms) - l, "%s`%s` %d", l ? ", " : "", s->name, s->value);
                }
                printf("| `%s` | %d | %s | %s |\n", fd->name, fd->width, fd->doc, syms);
            }
            printf("\n");
        } else {
            printf("%2d %-14s", op->op, op->name);
            for (f = 0; f < op->nf; f++) {
                printf(" %s", op->f[f].name);
            }
            printf("\n");
        }
    }
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 2 || (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        fprintf(stderr,
                "fk_event: cut-scene (event script) disassembler / assembler / checker (Yu-Gi-Oh! The Falsebound Kingdom, USA)\n"
                "  fk_event list      <iso|main.dol>\n"
                "  fk_event dump      <iso|main.dol> [-o <file.txt>] [--no-comments]\n"
                "  fk_event build     <file.txt> -o <main.dol|block.bin> --iso <iso> | --dol <main.dol> [--block] [--no-check]\n"
                "                     [--extend | --no-extend]   allow (or forbid) the code patch for more cut-scene numbers\n"
                "  fk_event patch     <iso|main.dol>              the code patch: state, room and the 15 instructions\n"
                "  fk_event check     <iso|main.dol|file.txt> [--iso <iso> | --dol <main.dol>]\n"
                "  fk_event roundtrip <iso|main.dol>\n"
                "  fk_event block     <iso|main.dol> -o <block.bin>\n"
                "  fk_event ops       [--markdown]\n"
                "Put a built main.dol into a patched disc copy with: fk_isotool patch --disc <iso> --out <new.iso> --file main.dol=<built main.dol>\n");
        return argc < 2 ? 2 : 0;
    }
    if (strcmp(argv[1], "list") == 0) {
        return cmd_list(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "dump") == 0) {
        return cmd_dump(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "build") == 0) {
        return cmd_build(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "check") == 0) {
        return cmd_check(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "roundtrip") == 0) {
        return cmd_roundtrip(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "block") == 0) {
        return cmd_block(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "fuzz") == 0) {
        return cmd_fuzz(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "patch") == 0) {
        return cmd_patch(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "ops") == 0) {
        return cmd_ops(argc - 2, argv + 2);
    }
    fprintf(stderr, "unknown command %s\n", argv[1]);
    return 2;
}
