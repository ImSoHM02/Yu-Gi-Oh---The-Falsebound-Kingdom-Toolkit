/*
 * fk_event engine: the block in main.dol, the disassembler, the assembler, the checker and the per-script summaries (fke.h, EVENTS.md).
 */
#include "fke.h"

#include "fkd.h"       /* the text bank, repacked around the cut-scene area of the code patch */
#include "fke_patch.h" /* "More cut-scene numbers" */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- main.dol ---------------------------------------------------------------------------------------------------------- */

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put_be32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

long fke_dol_offset(const uint8_t* dol, size_t size, uint32_t addr)
{
    return fke_patch_dol_offset(dol, size, addr);
}

/* All bytes of [addr, addr + len) inside one section of the file. */
static long dol_range(const uint8_t* dol, size_t size, uint32_t addr, uint32_t len)
{
    long a = fke_dol_offset(dol, size, addr), b = fke_dol_offset(dol, size, addr + len - 1);

    return a >= 0 && b == a + (long)len - 1 ? a : -1;
}

static uint32_t al4(uint32_t v) { return (v + 3u) & ~3u; }

int fke_needs_patch(const FkeBlock* b)
{
    return b->n > FKE_SCRIPTS || b->used > FKE_BLOCK_SIZE;
}

uint32_t fke_block_room(const FkeBlock* b)
{
    uint32_t over, room;

    if (!b->extend) {
        return FKE_BLOCK_SIZE;
    }
    if (b->ext_room == 0) {
        return FKE_CMD_MAX; /* not known (a block file without its main.dol): the 16-bit offsets are the limit */
    }
    over = fke_patch_area_size((uint32_t)b->n, 0);
    room = b->ext_room > over ? (b->ext_room - over) & ~3u : 0;
    if (room > FKE_CMD_MAX) {
        room = FKE_CMD_MAX;
    }
    if (b->n <= FKE_SCRIPTS && room < FKE_BLOCK_SIZE) {
        room = FKE_BLOCK_SIZE; /* 51 scripts that fit go back to the retail place */
    }
    return room;
}

uint32_t fke_ext_room(const uint8_t* dol, size_t size)
{
    char err[200];
    FkdDb* db = fkd_db_open(dol, size, err, sizeof(err));
    FkdBudget bud;
    uint32_t text_bytes, region = FKE_PATCH_AREA_END - FKE_PATCH_TEXT_BLOB;

    if (db == NULL) {
        return 0;
    }
    fkd_text_set_limit(db, region / 2u); /* the whole region: the area is what the shared text leaves */
    fkd_text_budget(db, &bud);
    fkd_db_free(db);
    text_bytes = al4(2u * bud.shared);
    return text_bytes < region ? region - text_bytes : 0;
}

int fke_block_from_dol(const uint8_t* dol, size_t size, FkeBlock* b, char* err, size_t err_size)
{
    long sm = dol_range(dol, size, FKE_SCENE_MEMBERS_ADDR, 25 * 4);
    long em = dol_range(dol, size, FKE_EVENT_GROUPS_ADDR, 10 * 4);
    FkePatch p;
    long t, c, ids;
    uint32_t room;
    int i;

    memset(b, 0, sizeof(*b));
    if (fke_patch_read(dol, size, &p) < 0) {
        snprintf(err, err_size, "the cut-scene player's code in main.dol is not the game's own: %s", p.why);
        return 0;
    }
    room = p.state == 1 ? p.cmd_size : FKE_BLOCK_SIZE;
    t = dol_range(dol, size, p.table, (p.n + 1) * 2);
    c = dol_range(dol, size, p.cmd, room);
    ids = dol_range(dol, size, p.ids, p.n * 4);
    if (t < 0 || c < 0 || ids < 0 || (p.state == 0 && (c != t + FKE_ENTRIES * 2 || ids != c + (long)FKE_BLOCK_SIZE))) {
        snprintf(err, err_size, "main.dol does not have the USA (GYFEA4) layout: the cut-scene tables were not found");
        return 0;
    }
    b->n = (int)p.n;
    b->patched = p.state == 1;
    b->extend = b->patched;
    for (i = 0; i <= b->n; i++) {
        b->entry[i] = (uint16_t)(dol[t + i * 2] << 8 | dol[t + i * 2 + 1]);
    }
    memcpy(b->cmd, dol + c, room);
    for (i = 0; i < b->n; i++) {
        b->id[i] = be32(dol + ids + i * 4);
    }
    if (sm >= 0) {
        for (i = 0; i < 24; i++) {
            uint32_t a = be32(dol + sm + i * 4), z = be32(dol + sm + i * 4 + 4);

            b->scene_size[i] = z > a ? z - a : 0;
        }
    }
    if (em >= 0) {
        for (i = 0; i < 9; i++) {
            uint32_t a = be32(dol + em + i * 4), z = be32(dol + em + i * 4 + 4);

            b->event_size[i] = z > a ? z - a : 0;
        }
    }
    b->ext_room = fke_ext_room(dol, size);
    fke_block_measure(b);
    return 1;
}

/* Repacks the text bank of `dol` in a layout (1 in order, 2 shared) below `limit` units of the region. */
static int repack_text(uint8_t* dol, size_t size, int layout, uint32_t limit, char* err, size_t err_size)
{
    char why[300];
    FkdDb* db = fkd_db_open(dol, size, why, sizeof(why));
    uint8_t* out;
    size_t n = 0;

    if (db == NULL) {
        snprintf(err, err_size, "the text bank cannot be read: %s", why);
        return 0;
    }
    fkd_text_set_limit(db, limit);
    out = fkd_build_layout(db, layout, &n, why, sizeof(why));
    fkd_db_free(db);
    if (out == NULL || n != size) {
        snprintf(err, err_size, "%s", out == NULL ? why : "the text bank changed size");
        free(out);
        return 0;
    }
    memcpy(dol, out, size);
    free(out);
    return 1;
}

static const uint32_t k_god_ids[6] = { 0x055D4A80u, 0x055D4A81u, 0x055D4A82u, 0x055D4A83u, 0x055D4A84u, 0x055D4A85u };

int fke_block_to_dol(const FkeBlock* b, uint8_t* dol, size_t size, char* err, size_t err_size)
{
    FkePatch cur, plan;
    long t, c, ids;
    int i;

    if (fke_patch_read(dol, size, &cur) < 0) {
        snprintf(err, err_size, "the cut-scene player's code in main.dol is not the game's own: %s", cur.why);
        return 0;
    }
    if (b->n < FKE_SCRIPTS || b->n > FKE_MAX_SCRIPTS) {
        snprintf(err, err_size, "a block has 51 to %d scripts with an id (this one %d)", FKE_MAX_SCRIPTS, b->n);
        return 0;
    }
    t = dol_range(dol, size, FKE_TABLE_ADDR, FKE_ENTRIES * 2);
    c = dol_range(dol, size, FKE_BLOCK_ADDR, FKE_BLOCK_SIZE);
    ids = dol_range(dol, size, FKE_IDS_ADDR, FKE_SCRIPTS * 4);
    if (t < 0 || c < 0 || ids < 0) {
        snprintf(err, err_size, "main.dol does not have the USA (GYFEA4) layout");
        return 0;
    }
    if (!fke_needs_patch(b)) {
        /* the retail layout and code (undoes the patch: the text gets its whole region back) */
        if (cur.state == 1) {
            uint32_t region = (FKE_PATCH_AREA_END - FKE_PATCH_TEXT_BLOB) / 2u;
            char e1[300];

            if (!repack_text(dol, size, 1, region, e1, sizeof(e1)) && !repack_text(dol, size, 2, region, err, err_size)) {
                return 0;
            }
            if (!fke_patch_write(dol, size, NULL)) {
                snprintf(err, err_size, "the cut-scene player's code is not in main.dol");
                return 0;
            }
        }
        for (i = 0; i < FKE_ENTRIES; i++) {
            dol[t + i * 2] = (uint8_t)(b->entry[i] >> 8);
            dol[t + i * 2 + 1] = (uint8_t)b->entry[i];
        }
        memcpy(dol + c, b->cmd, FKE_BLOCK_SIZE);
        for (i = 0; i < FKE_SCRIPTS; i++) {
            put_be32(dol + ids + i * 4, b->id[i]);
        }
        return 1;
    }
    if (!b->extend) {
        snprintf(err, err_size, "%d scripts and %u bytes of commands need the code patch \"More cut-scene numbers\" (the game's own tables hold "
                 "51 scripts and %u bytes)", b->n, b->used, FKE_BLOCK_SIZE);
        return 0;
    }
    if (b->used > FKE_CMD_MAX) {
        snprintf(err, err_size, "the commands take %u bytes; offsets are 16 bits, so a block holds 65,536 at most", b->used);
        return 0;
    }
    /* the 3D pass reads the god ids from the old table by script number: past script 50 it reads the rodata that follows the table */
    for (i = FKE_SCRIPTS; i < b->n; i++) {
        long o = fke_dol_offset(dol, size, FKE_IDS_ADDR + 4u * (uint32_t)i);
        int g;

        for (g = 0; o >= 0 && g < 6; g++) {
            if (be32(dol + o) == k_god_ids[g]) {
                snprintf(err, err_size, "script %d would be lit like a god scene: the word at 0x%08X is a god id", i, FKE_IDS_ADDR + 4u * (uint32_t)i);
                return 0;
            }
        }
    }
    fke_patch_plan((uint32_t)b->n, al4(b->used), &plan);
    {
        /* the text below the area, identical messages stored once (the same bytes whatever order the edits came in) */
        uint32_t limit = (plan.area - FKE_PATCH_TEXT_BLOB) / 2u;
        char e2[300];

        if (!repack_text(dol, size, 2, limit, e2, sizeof(e2))) {
            snprintf(err, err_size, "no room for the cut-scene area of %u bytes at the end of the text region: %s", plan.area_size, e2);
            return 0;
        }
    }
    {
        long ao = dol_range(dol, size, plan.area, plan.area_size);
        long nt, nc, ni;

        if (ao < 0) {
            snprintf(err, err_size, "the cut-scene area 0x%08X..0x%08X is not in main.dol", plan.area, FKE_PATCH_AREA_END);
            return 0;
        }
        memset(dol + ao, 0, plan.area_size);
        if (!fke_patch_write(dol, size, &plan)) {
            snprintf(err, err_size, "the cut-scene player's code is not in main.dol");
            return 0;
        }
        ni = fke_dol_offset(dol, size, plan.ids);
        nt = fke_dol_offset(dol, size, plan.table);
        nc = fke_dol_offset(dol, size, plan.cmd);
        for (i = 0; i < (int)(3 * ((b->n + 2) / 3)); i++) {
            put_be32(dol + ni + i * 4, i < b->n ? b->id[i] : 0xFFFFFFFFu); /* padding ids: no mission can name them */
        }
        for (i = 0; i <= b->n; i++) {
            dol[nt + i * 2] = (uint8_t)(b->entry[i] >> 8);
            dol[nt + i * 2 + 1] = (uint8_t)b->entry[i];
        }
        memcpy(dol + nc, b->cmd, b->used);
    }
    /* the old id table keeps the first 51 ids (the 3D pass); the old offset table and commands are not read any more and stay */
    for (i = 0; i < FKE_SCRIPTS; i++) {
        put_be32(dol + ids + i * 4, b->id[i]);
    }
    return 1;
}

size_t fke_block_file(const FkeBlock* b, uint8_t* out, size_t out_size)
{
    return fke_block_file_as(b, fke_needs_patch(b), out, out_size);
}

size_t fke_block_file_as(const FkeBlock* b, int area, uint8_t* out, size_t out_size)
{
    int i;

    if (area) {
        /* the area of the code patch, byte for byte: header, ids, offsets, commands (EVENTS.md "More cut-scene numbers") */
        FkePatch plan;
        uint32_t base;

        fke_patch_plan((uint32_t)b->n, al4(b->used), &plan);
        if (out_size < plan.area_size) {
            return 0;
        }
        base = plan.area;
        memset(out, 0, plan.area_size);
        memcpy(out, "FKEV", 4);
        out[4] = 1;
        out[6] = (uint8_t)(b->n >> 8);
        out[7] = (uint8_t)b->n;
        put_be32(out + 8, plan.cmd_size);
        put_be32(out + 12, plan.area_size);
        for (i = 0; i < 3 * ((b->n + 2) / 3); i++) {
            put_be32(out + (plan.ids - base) + (uint32_t)i * 4, i < b->n ? b->id[i] : 0xFFFFFFFFu);
        }
        for (i = 0; i <= b->n; i++) {
            out[(plan.table - base) + (uint32_t)i * 2] = (uint8_t)(b->entry[i] >> 8);
            out[(plan.table - base) + (uint32_t)i * 2 + 1] = (uint8_t)b->entry[i];
        }
        memcpy(out + (plan.cmd - base), b->cmd, b->used);
        return plan.area_size;
    }
    if (out_size < FKE_ENTRIES * 2 + FKE_BLOCK_SIZE) {
        return 0;
    }
    for (i = 0; i < FKE_ENTRIES; i++) {
        out[i * 2] = (uint8_t)(b->entry[i] >> 8);
        out[i * 2 + 1] = (uint8_t)b->entry[i];
    }
    memcpy(out + FKE_ENTRIES * 2, b->cmd, FKE_BLOCK_SIZE);
    return FKE_ENTRIES * 2 + FKE_BLOCK_SIZE;
}

int fke_block_from_file(const uint8_t* data, size_t size, FkeBlock* b, char* err, size_t err_size)
{
    int i;

    if (size >= 16 && memcmp(data, "FKEV", 4) == 0) {
        uint32_t n = (uint32_t)(data[6] << 8 | data[7]), cmd = be32(data + 8), area = be32(data + 12);
        FkePatch plan;

        fke_patch_plan(n, cmd, &plan);
        if (data[4] != 1 || n < FKE_SCRIPTS || n > FKE_MAX_SCRIPTS || cmd > FKE_CMD_MAX || area != plan.area_size || size != area) {
            snprintf(err, err_size, "this FKEV block file does not have the layout of the code patch (version 1, 51 to 255 scripts, sizes that agree)");
            return 0;
        }
        b->n = (int)n;
        b->extend = 1;
        for (i = 0; i < b->n; i++) {
            b->id[i] = be32(data + (plan.ids - plan.area) + (uint32_t)i * 4);
        }
        for (i = 0; i <= b->n; i++) {
            const uint8_t* q = data + (plan.table - plan.area) + (uint32_t)i * 2;

            b->entry[i] = (uint16_t)(q[0] << 8 | q[1]);
        }
        memset(b->cmd, 0, sizeof(b->cmd));
        memcpy(b->cmd, data + (plan.cmd - plan.area), cmd);
        fke_block_measure(b);
        return 1;
    }
    if (size < FKE_ENTRIES * 2 + 1 || size > FKE_ENTRIES * 2 + FKE_BLOCK_SIZE) {
        snprintf(err, err_size, "a block file is the 104-byte offset table and at most %u bytes of commands, or a block of the code patch (FKEV); "
                 "this one has %zu bytes", FKE_BLOCK_SIZE, size);
        return 0;
    }
    b->n = FKE_SCRIPTS;
    for (i = 0; i < FKE_ENTRIES; i++) {
        b->entry[i] = (uint16_t)(data[i * 2] << 8 | data[i * 2 + 1]);
    }
    memset(b->cmd, 0, sizeof(b->cmd));
    memcpy(b->cmd, data + FKE_ENTRIES * 2, size - FKE_ENTRIES * 2);
    fke_block_measure(b);
    return 1;
}

void fke_patch_listing(const FkeBlock* b, FksBuf* out)
{
    FkePatch plan;
    uint32_t w[FKE_PATCH_SITES];
    int i;

    if (fke_needs_patch(b)) {
        fke_patch_plan((uint32_t)b->n, al4(b->used), &plan);
        fks_buf_printf(out, "; code patch \"More cut-scene numbers\": %d scripts, area 0x%08X..0x%08X (%u bytes): ids 0x%08X, offsets 0x%08X, "
                            "commands 0x%08X (%u bytes)\n",
                       b->n, plan.area, FKE_PATCH_AREA_END, plan.area_size, plan.ids, plan.table, plan.cmd, al4(b->used));
    } else {
        memset(&plan, 0, sizeof(plan));
        fks_buf_puts(out, "; the game's own code (51 scripts in the retail tables)\n");
    }
    fke_patch_words(&plan, w);
    for (i = 0; i < FKE_PATCH_SITES; i++) {
        char d0[40], d1[40];

        fke_patch_disasm(i, fke_patch_site_retail(i), d0, sizeof(d0));
        fke_patch_disasm(i, w[i], d1, sizeof(d1));
        fks_buf_printf(out, "0x%08X  %08X %-22s -> %08X %-22s ; %s\n", fke_patch_site_addr(i), fke_patch_site_retail(i), d0, w[i], d1,
                       fke_patch_site_role(i));
    }
}

/* ---- walking ----------------------------------------------------------------------------------------------------------- */

static int target_of(const uint8_t* c) { return c[1] << 8 | c[2]; }

/* Marks the commands reached from every entry (following jumps and calls, and the mark targets). start[o] = 1 at a reached command,
 * cover[o] = 1 on its bytes. Returns the end of the last reached command. */
static uint32_t reach(const FkeBlock* b, uint8_t* start, uint8_t* cover)
{
    static int stack[FKE_CMD_MAX / 2];
    int sp = 0, i;
    uint32_t end = 0;
    const int lim = (int)fke_block_room(b); /* targets past the room are not followed (the game would run whatever lies there) */

    memset(start, 0, FKE_CMD_MAX);
    memset(cover, 0, FKE_CMD_MAX);
    for (i = 0; i <= b->n; i++) {
        stack[sp++] = b->entry[i];
    }
    while (sp > 0) {
        int pc = stack[--sp];

        while (pc >= 0 && pc < lim && !start[pc]) {
            const FkeOp* op = fke_op_by_code(b->cmd[pc]);
            int k;

            if (op == NULL || pc + 1 + op->len > lim) {
                break;
            }
            start[pc] = 1;
            for (k = 0; k < 1 + op->len; k++) {
                cover[pc + k] = 1;
            }
            if ((uint32_t)(pc + 1 + op->len) > end) {
                end = (uint32_t)(pc + 1 + op->len);
            }
            if (op->flow == FKE_JUMP || op->flow == FKE_CALL || op->flow == FKE_MARK) {
                if (sp < (int)(sizeof(stack) / sizeof(stack[0]))) {
                    stack[sp++] = target_of(b->cmd + pc);
                }
            }
            if (op->flow == FKE_END || op->flow == FKE_JUMP || op->flow == FKE_RETURN) {
                break;
            }
            pc += 1 + op->len;
        }
    }
    return end;
}

void fke_block_measure(FkeBlock* b)
{
    static uint8_t start[FKE_CMD_MAX], cover[FKE_CMD_MAX];
    uint32_t end = reach(b, start, cover), i;

    for (i = fke_block_room(b); i > end; i--) {
        if (b->cmd[i - 1] != 0) {
            end = i;
            break;
        }
    }
    b->used = end;
}

/* ---- text helpers ------------------------------------------------------------------------------------------------------ */

static void msg_short(const FksNames* names, int id, char* out, size_t n, size_t max_chars)
{
    char t[1200];
    size_t i, o = 0;

    out[0] = '\0';
    if (names == NULL || !fks_msg_text(names, id, t, sizeof(t))) {
        return;
    }
    for (i = 0; t[i] != '\0' && o + 4 < n; i++) {
        char c = t[i];

        if (strncmp(t + i, "[100]", 5) == 0) { /* glyph 100 breaks the line */
            if (o + 8 >= n || o >= max_chars) {
                break;
            }
            memcpy(out + o, " / ", 3);
            o += 3;
            i += 4;
            continue;
        }
        if (c == '\n' || c == '\r') {
            c = ' ';
        }
        if (c == '"') {
            c = '\'';
        }
        if (o >= max_chars) {
            out[o++] = '.';
            out[o++] = '.';
            out[o++] = '.';
            break;
        }
        out[o++] = c;
    }
    out[o] = '\0';
}

static void fmt_value(const FkeField* f, int v, char* out, size_t n)
{
    const char* s = fks_sym_name(f->syms, v);

    if (s != NULL) {
        snprintf(out, n, "%s", s);
    } else if (f->sem == SEM_HEX || f->sem == SEM_MSG) {
        snprintf(out, n, f->width == 2 ? "0x%04X" : "0x%02X", v);
    } else {
        snprintf(out, n, "%d", v);
    }
}

static const char* const kind_names[] = { "model", "system", "picture", "minimap", "event", "effect", "general" };

static int event_group_index(int id)
{
    static const int ids[9] = { 0x17, 0x19, 0x65, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0x190 };
    int i;

    for (i = 0; i < 9; i++) {
        if (ids[i] == id) {
            return i;
        }
    }
    return -1;
}

/* A comment for a command (message text, what a value means); "" when there is nothing to say. */
static void cmd_comment(const FkeBlock* b, const uint8_t* c, const FksNames* names, char* out, size_t n)
{
    const uint8_t* a = c + 1;

    out[0] = '\0';
    switch (c[0]) {
    case 0:
        if (a[0] == 0 && a[1] >= 0x14) {
            int id = a[2] << 8 | a[3];

            if (id < 24 && b->scene_size[id] != 0) {
                snprintf(out, n, "scene model %d (%u bytes)", id, b->scene_size[id]);
            } else {
                snprintf(out, n, "no such scene model: the game crashes");
            }
        } else if (a[0] == 4) {
            int g = event_group_index(a[2] << 8 | a[3]);

            if (g < 0) {
                snprintf(out, n, "no such event texture group: the game crashes");
            } else if (b->event_size[g] != 0) {
                snprintf(out, n, "event textures %d (%u bytes)", g, b->event_size[g]);
            }
        }
        break;
    case 8: {
        int m = a[2] << 8 | a[3];

        if (m != 0xFFFF) {
            char t[400];

            msg_short(names, m, t, sizeof(t), 300);
            if (t[0] != '\0') {
                snprintf(out, n, "\"%s\"", t);
            } else if (m >= FKS_TEXT_MESSAGES) {
                snprintf(out, n, "no such message");
            }
        }
        break;
    }
    case 9: {
        int fl = a[1];

        snprintf(out, n, "%s%s%sgroup %d", (fl & 0x80) ? "wide, " : "", (fl & 0x40) ? "closing, " : "", (fl & 0x20) ? "wrap, " : "", fl & 31);
        break;
    }
    case 3:
        if (a[1] >= 1 && a[1] <= 6) {
            snprintf(out, n, "%s image group %d, image %d", kind_names[a[1]], a[2], a[3]);
        } else if (a[1] == 0) {
            snprintf(out, n, "model slot 0x%02X drawn with the scene", a[2]);
        }
        break;
    default:
        break;
    }
}

/* ---- the disassembler -------------------------------------------------------------------------------------------------- */

const char* fke_started_by(int number)
{
    switch (number) {
    case -1:
        return "the map and the story hub, by number: the dialogue host of a script scene (map_windows close starts it, open stops it); "
               "closes the portrait window after a button press";
    case 0:
        return "the map, by number: a facility of kind 1 attacks a unit";
    case 1:
        return "the map, by number: a facility of kind 2 attacks a unit";
    case 35:
        return "the story hub, by its id after the story's last card save: the ending of story 1";
    case 36:
        return "the story hub, by its id after the story's last card save: the ending of story 2";
    case 37:
        return "the story hub, by its id after the story's last card save: the ending of story 3";
    case 45:
        return "a battle: the player's god card 0xA1 (Obelisk)";
    case 46:
        return "a battle: the player's god card 0xA2 (Slifer)";
    case 47:
        return "a battle: the player's god card 0xA3 (Ra)";
    case 48:
        return "a battle: the enemy's god card 0xA1 (Obelisk); also mission scripts";
    case 49:
        return "a battle: the enemy's god card 0xA2 (Slifer); also mission scripts";
    case 50:
        return "a battle: the enemy's god card 0xA3 (Ra); also mission scripts";
    default:
        return "mission scripts (event command)";
    }
}

/* The length of the text line that starts at p: a command (is_cmd = 1) or a run of raw bytes. */
static uint32_t line_len(const FkeBlock* b, uint32_t p, uint32_t used, const uint8_t* start, const uint8_t* bound, int* is_cmd)
{
    const FkeOp* op = fke_op_by_code(b->cmd[p]);
    int ok = op != NULL && p + 1 + op->len <= used;
    uint32_t k, e;

    if (ok && !start[p]) {
        for (k = p + 1; k < p + 1 + op->len; k++) {
            if (bound[k]) {
                ok = 0;
            }
        }
    }
    *is_cmd = ok;
    if (ok) {
        return 1u + op->len;
    }
    e = p + 1;
    while (e < used && e - p < 16 && !bound[e]) {
        e++;
    }
    return e - p;
}

int fke_disassemble(const FkeBlock* b, const FksNames* names, unsigned flags, FksBuf* out)
{
    static uint8_t start[FKE_CMD_MAX], cover[FKE_CMD_MAX];
    static uint8_t bound[FKE_CMD_MAX + 1], label[FKE_CMD_MAX + 1];
    uint8_t printed[FKE_MAX_ENTRIES];
    uint32_t used = b->used, p = 0, i;
    int comments = !(flags & FKE_DIS_NO_COMMENTS);

    reach(b, start, cover);
    memset(bound, 0, sizeof(bound));
    memset(label, 0, sizeof(label));
    for (i = 0; i <= (uint32_t)b->n; i++) {
        bound[b->entry[i]] = 1;
    }
    for (i = 0; i < FKE_CMD_MAX; i++) {
        if (start[i]) {
            const FkeOp* op = fke_op_by_code(b->cmd[i]);

            bound[i] = 1;
            if (op->flow == FKE_JUMP || op->flow == FKE_CALL || op->flow == FKE_MARK) {
                int t = target_of(b->cmd + i);

                if (t < (int)used) {
                    label[t] = 1;
                    bound[t] = 1;
                }
            }
        }
    }
    /* labels only where a line starts (a target inside a command the sweep decodes stays a number) */
    {
        static uint8_t lstart[FKE_CMD_MAX + 1];
        uint32_t q = 0;
        int c;

        memset(lstart, 0, sizeof(lstart));
        while (q < used) {
            lstart[q] = 1;
            q += line_len(b, q, used, start, bound, &c);
        }
        for (i = 0; i < FKE_CMD_MAX; i++) {
            label[i] = (uint8_t)(label[i] && lstart[i]);
        }
    }
    {
        uint32_t room = fke_block_room(b);

        fks_buf_printf(out, "; Cut-scene scripts (event scripts) of main.dol: %d scripts in a block of %u bytes; %u used, %d free.\n", b->n + 1, room,
                       used, (int)room - (int)used);
        if (fke_needs_patch(b)) {
            fks_buf_printf(out, "; Extended: %d scripts with the code patch \"More cut-scene numbers\" (EVENTS.md); `.extend` keeps it on.\n", b->n);
        }
    }
    fks_buf_puts(out, "; One line is one command. `.script N` starts script N (group and number are its id: `event group=G number=M` in a\n"
                      "; mission script plays it). Jump, call and mark targets are labels (L + the offset in hex). EVENTS.md describes it all.\n");
    if (b->extend) {
        fks_buf_puts(out, ".extend\n");
    }
    memset(printed, 0, sizeof(printed));
    while (p < used) {
        int n, numbered = 0;

        /* script starts at p, in number order */
        for (n = -1; n < b->n; n++) {
            if (b->entry[n + 1] == p) {
                printed[n + 1] = 1;
                fks_buf_putc(out, '\n');
                if (n < 0) {
                    fks_buf_printf(out, ".script -1");
                } else {
                    fks_buf_printf(out, ".script %d group=%u number=%u", n, fke_id_group(b->id[n]), fke_id_number(b->id[n]));
                }
                if (comments) {
                    fks_buf_printf(out, "%*s; %s", n < 0 ? 26 : 10, "", fke_started_by(n));
                }
                fks_buf_putc(out, '\n');
                numbered = 1;
            }
        }
        (void)numbered;
        if (label[p]) {
            fks_buf_printf(out, "L%04X:\n", p);
        }
        {
            const FkeOp* op = fke_op_by_code(b->cmd[p]);
            int ok;
            uint32_t k, len = line_len(b, p, used, start, bound, &ok);

            if (ok) {
                char args[200] = "", cm[420] = "";
                size_t al = 0;
                int f;

                for (f = 0; f < op->nf; f++) {
                    const FkeField* fd = &op->f[f];
                    int v = fke_field_get(fd, b->cmd + p + 1);
                    char vs[32];

                    if (fd->sem == SEM_TARGET) {
                        if (v < (int)used && label[v]) {
                            snprintf(vs, sizeof(vs), "L%04X", v);
                        } else {
                            snprintf(vs, sizeof(vs), "0x%04X", v);
                        }
                    } else {
                        fmt_value(fd, v, vs, sizeof(vs));
                    }
                    al += (size_t)snprintf(args + al, sizeof(args) - al, "%s%s=%s", f ? " " : "", fd->name, vs);
                }
                if (comments) {
                    if (!((flags & FKE_DIS_NO_MSG) && op->op == 8)) {
                        cmd_comment(b, b->cmd + p, names, cm, sizeof(cm));
                    }
                    if (!start[p]) {
                        size_t l = strlen(cm);

                        snprintf(cm + l, sizeof(cm) - l, "%snot reached", l ? "; " : "");
                    }
                }
                if (cm[0] != '\0') {
                    fks_buf_printf(out, "    %-14s %-44s ; %s\n", op->name, args, cm);
                } else if (args[0] != '\0') {
                    fks_buf_printf(out, "    %-14s %s\n", op->name, args);
                } else {
                    fks_buf_printf(out, "    %s\n", op->name);
                }
                p += 1 + op->len;
            } else {
                uint32_t e = p + len;

                fks_buf_puts(out, "    .bytes        ");
                for (k = p; k < e; k++) {
                    fks_buf_printf(out, " %02X", b->cmd[k]);
                }
                fks_buf_puts(out, comments ? "   ; not a command the game reaches\n" : "\n");
                p = e;
            }
        }
    }
    /* scripts that start at or after the end of the used bytes, or inside a command */
    for (i = 0; i <= (uint32_t)b->n; i++) {
        if (!printed[i]) {
            int n = (int)i - 1;

            fks_buf_putc(out, '\n');
            if (n < 0) {
                fks_buf_printf(out, ".script -1 at=0x%04X\n", b->entry[i]);
            } else {
                fks_buf_printf(out, ".script %d group=%u number=%u at=0x%04X\n", n, fke_id_group(b->id[n]), fke_id_number(b->id[n]), b->entry[i]);
            }
        }
    }
    return 1;
}

/* ---- the assembler ----------------------------------------------------------------------------------------------------- */

typedef struct ALabel {
    char name[48];
    int off, line;
} ALabel;

typedef struct AItem {
    int line;
    int off;
    const FkeOp* op;   /* NULL: raw bytes */
    int nbytes;
    uint8_t raw[64];
    int val[FKE_MAX_FIELDS];
    char lab[FKE_MAX_FIELDS][48]; /* a target given as a label */
} AItem;

typedef struct Asm {
    const FksNames* names;
    FksDiag* d;
    AItem* it;
    int n_it, cap_it;
    ALabel* lab;
    int n_lab, cap_lab;
    int off;
    int script_line[FKE_MAX_ENTRIES];
    int script_at[FKE_MAX_ENTRIES]; /* explicit at= */
    int extend_line;            /* the .extend directive */
} Asm;

static int ieq(const char* a, const char* b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == *b;
}

static int parse_num(const char* s, long* out)
{
    char* e;
    long v;
    int neg = 0;

    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    if (!isdigit((unsigned char)*s)) {
        return 0;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (!isxdigit((unsigned char)s[2])) {
            return 0;
        }
        v = strtol(s + 2, &e, 16);
    } else {
        v = strtol(s, &e, 10);
    }
    if (*e != '\0') {
        return 0;
    }
    *out = neg ? -v : v;
    return 1;
}

static int is_label_name(const char* s)
{
    if (!(isalpha((unsigned char)*s) || *s == '_' || *s == '.')) {
        return 0;
    }
    for (; *s; s++) {
        if (!(isalnum((unsigned char)*s) || *s == '_' || *s == '.')) {
            return 0;
        }
    }
    return 1;
}

static AItem* new_item(Asm* a, int line)
{
    AItem* it;

    if (a->n_it == a->cap_it) {
        a->cap_it = a->cap_it * 2 + 256;
        a->it = (AItem*)realloc(a->it, (size_t)a->cap_it * sizeof(AItem));
    }
    it = &a->it[a->n_it++];
    memset(it, 0, sizeof(*it));
    it->line = line;
    it->off = a->off;
    return it;
}

static void add_label(Asm* a, const char* name, int line)
{
    int i;

    if (strlen(name) >= sizeof(a->lab[0].name)) {
        fks_diag(a->d, 2, line, "label '%s' is too long (47 characters at most)", name);
        return;
    }
    for (i = 0; i < a->n_lab; i++) {
        if (strcmp(a->lab[i].name, name) == 0) {
            fks_diag(a->d, 2, line, "label '%s' is defined twice (first on line %d)", name, a->lab[i].line);
            return;
        }
    }
    if (a->n_lab == a->cap_lab) {
        a->cap_lab = a->cap_lab * 2 + 64;
        a->lab = (ALabel*)realloc(a->lab, (size_t)a->cap_lab * sizeof(ALabel));
    }
    snprintf(a->lab[a->n_lab].name, sizeof(a->lab[0].name), "%s", name);
    a->lab[a->n_lab].off = a->off;
    a->lab[a->n_lab].line = line;
    a->n_lab++;
}

/* Splits a line (comment already removed) into whitespace-separated tokens. */
static int tokenize(char* s, char** tok, int max)
{
    int n = 0;

    while (*s) {
        while (*s == ' ' || *s == '\t') {
            s++;
        }
        if (*s == '\0') {
            break;
        }
        if (n == max) {
            return -1;
        }
        tok[n++] = s;
        while (*s && *s != ' ' && *s != '\t') {
            s++;
        }
        if (*s) {
            *s++ = '\0';
        }
    }
    return n;
}

/* Arguments a command may leave out, with their value. */
static int field_default(const FkeOp* op, const FkeField* f, int* v)
{
    if ((op->op == 2 && strcmp(f->name, "arg") == 0) || (op->op == 7 && (strcmp(f->name, "b") == 0 || strcmp(f->name, "c") == 0)) ||
        (op->op == 3 && strcmp(f->name, "index") == 0) || (op->op == 4 && strcmp(f->name, "dir") == 0)) {
        *v = op->op == 4 ? 1 : 0;
        return 1;
    }
    if (op->op == 8 && strcmp(f->name, "face") == 0) {
        *v = 0xFF;
        return 1;
    }
    return 0;
}

static int range_ok(const FkeField* f, long v)
{
    if (f->width == 2) {
        return f->sgn ? v >= -32768 && v <= 32767 : v >= 0 && v <= 0xFFFF;
    }
    return f->sgn ? v >= -128 && v <= 127 : v >= 0 && v <= 0xFF;
}

static void dir_script(Asm* a, char** tok, int nt, int line)
{
    long n, g = -1, m = -1, id = -1, at = -1;
    int i;

    if (nt < 2 || !parse_num(tok[1], &n) || n < -1 || n >= FKE_MAX_SCRIPTS) {
        fks_diag(a->d, 2, line, ".script needs a script number from -1 to %d (50 without the code patch)", FKE_MAX_SCRIPTS - 1);
        return;
    }
    for (i = 2; i < nt; i++) {
        char* eq = strchr(tok[i], '=');
        long v;

        if (eq == NULL || !parse_num(eq + 1, &v) || v < 0) {
            fks_diag(a->d, 2, line, ".script: '%s' is not group=N, number=N, id=N or at=N", tok[i]);
            continue;
        }
        *eq = '\0';
        if (ieq(tok[i], "group")) {
            g = v;
        } else if (ieq(tok[i], "number")) {
            m = v;
        } else if (ieq(tok[i], "id")) {
            id = v;
        } else if (ieq(tok[i], "at")) {
            at = v;
        } else {
            fks_diag(a->d, 2, line, ".script: unknown argument '%s' (group, number, id, at)", tok[i]);
        }
    }
    if (a->script_line[n + 1] != 0) {
        fks_diag(a->d, 2, line, "script %ld is started twice (first on line %d)", n, a->script_line[n + 1]);
        return;
    }
    a->script_line[n + 1] = line;
    a->script_at[n + 1] = at >= 0 ? (int)at : -1;
    if (at >= 0 && at > 0xFFFF) {
        fks_diag(a->d, 2, line, ".script at=%ld is past 0xFFFF", at);
    }
    if (n < 0) {
        if (g >= 0 || m >= 0 || id >= 0) {
            fks_diag(a->d, 2, line, "script -1 has no id: the game starts it by number (leave out group, number and id)");
        }
        return;
    }
    if (id >= 0 && (g >= 0 || m >= 0)) {
        fks_diag(a->d, 2, line, "give the id either as group= and number= or as id=, not both");
        return;
    }
    if (g >= 0 || m >= 0) {
        if (g < 0 || m < 0) {
            fks_diag(a->d, 2, line, "the id needs both group= and number=");
            return;
        }
        if (m > 9999) {
            fks_diag(a->d, 2, line, "number=%ld: the number is 0..9999 (the id is group * 10000 + number)", m);
            return;
        }
        id = g * 10000 + m;
    }
    if (id >= 0) {
        if ((unsigned long)id > 0xFFFFFFFFul) {
            fks_diag(a->d, 2, line, "the id does not fit 32 bits");
            return;
        }
        /* an item of no bytes that carries the id (the id table is filled when the items are encoded) */
        AItem* it = new_item(a, line);

        it->val[0] = -2;
        it->val[1] = (int)n;
        it->val[2] = (int)((unsigned long)id >> 16);
        it->val[3] = (int)((unsigned long)id & 0xFFFF);
    }
}

static void dir_bytes(Asm* a, char** tok, int nt, int line)
{
    AItem* it = new_item(a, line);
    int i;

    for (i = 1; i < nt; i++) {
        long v;
        const char* t = tok[i];
        char buf[8];

        if (strlen(t) <= 2 && isxdigit((unsigned char)t[0]) && (t[1] == '\0' || isxdigit((unsigned char)t[1]))) {
            snprintf(buf, sizeof(buf), "0x%s", t);
            t = buf;
        }
        if (!parse_num(t, &v) || v < 0 || v > 255) {
            fks_diag(a->d, 2, line, ".bytes: '%s' is not a byte (two hex digits)", tok[i]);
            continue;
        }
        if (it->nbytes == (int)sizeof(it->raw)) {
            fks_diag(a->d, 2, line, ".bytes: at most %d bytes on a line", (int)sizeof(it->raw));
            break;
        }
        it->raw[it->nbytes++] = (uint8_t)v;
    }
    a->off += it->nbytes;
}

static void cmd_line(Asm* a, char** tok, int nt, int line)
{
    const FkeOp* op = fke_op_by_name(tok[0]);
    AItem* it;
    int given[FKE_MAX_FIELDS] = { 0 };
    int i, pos = 0;

    if (op == NULL) {
        fks_diag(a->d, 2, line, "unknown command '%s'", tok[0]);
        return;
    }
    it = new_item(a, line);
    it->op = op;
    it->nbytes = 1 + op->len;
    for (i = 1; i < nt; i++) {
        char* eq = strchr(tok[i], '=');
        const FkeField* f;
        const char* vs;
        int fi;
        long v;
        int sv;

        if (eq != NULL) {
            *eq = '\0';
            f = fke_field_by_name(op, tok[i]);
            vs = eq + 1;
            if (f == NULL) {
                fks_diag(a->d, 2, line, "%s has no argument '%s'", op->name, tok[i]);
                continue;
            }
        } else {
            while (pos < op->nf && given[pos]) {
                pos++;
            }
            if (pos >= op->nf) {
                fks_diag(a->d, 2, line, "%s takes %d argument(s); '%s' is one too many", op->name, op->nf, tok[i]);
                continue;
            }
            f = &op->f[pos];
            vs = tok[i];
        }
        fi = (int)(f - op->f);
        if (given[fi]) {
            fks_diag(a->d, 2, line, "%s: argument '%s' is given twice", op->name, f->name);
            continue;
        }
        given[fi] = 1;
        if (*vs == '\0') {
            fks_diag(a->d, 2, line, "%s: argument '%s' has no value", op->name, f->name);
            continue;
        }
        if (fks_sym_find(f->syms, vs, &sv)) {
            it->val[fi] = sv;
            continue;
        }
        if (parse_num(vs, &v)) {
            if (!range_ok(f, v)) {
                fks_diag(a->d, 2, line, "%s: %s=%s does not fit (%s)", op->name, f->name, vs,
                         f->width == 2 ? (f->sgn ? "-32768..32767" : "0..0xFFFF") : (f->sgn ? "-128..127" : "0..255"));
                continue;
            }
            it->val[fi] = (int)v;
            continue;
        }
        if (f->sem == SEM_TARGET && is_label_name(vs)) {
            snprintf(it->lab[fi], sizeof(it->lab[fi]), "%s", vs);
            continue;
        }
        if (f->syms != NULL) {
            char opts[160] = "";
            const FksSym* s;
            size_t l = 0;

            for (s = f->syms; s->name != NULL && l + 20 < sizeof(opts); s++) {
                l += (size_t)snprintf(opts + l, sizeof(opts) - l, "%s%s", l ? ", " : "", s->name);
            }
            fks_diag(a->d, 2, line, "%s: '%s' is not a value of %s (a number, or %s)", op->name, vs, f->name, opts);
        } else {
            fks_diag(a->d, 2, line, "%s: '%s' is not a number%s", op->name, vs, f->sem == SEM_TARGET ? " or a label" : "");
        }
    }
    for (i = 0; i < op->nf; i++) {
        if (!given[i] && !field_default(op, &op->f[i], &it->val[i])) {
            fks_diag(a->d, 2, line, "%s: argument '%s' is missing (%s)", op->name, op->f[i].name, op->f[i].doc);
        }
    }
    a->off += it->nbytes;
}

int fke_assemble(const char* text, size_t len, const FksNames* names, FkeBlock* out, FkeAsmInfo* info, FksDiag* d)
{
    Asm a;
    size_t p = 0;
    int line = 0, i, errors0 = d != NULL ? d->errors : 0, own_diag = 0;
    FksDiag local = { 0 };
    uint32_t ids[FKE_MAX_SCRIPTS];
    int n_scripts = FKE_SCRIPTS;

    if (d == NULL) {
        d = &local;
        own_diag = 1;
    }
    errors0 = d->errors;
    memset(&a, 0, sizeof(a));
    a.names = names;
    a.d = d;
    memcpy(ids, out->id, sizeof(ids));
    if (info != NULL) {
        info->mark_bytes = 0;
    }
    while (p < len) {
        size_t e = p, k;
        char buf[1024];
        char* s;
        char* tok[40];
        int nt, q = 0;

        while (e < len && text[e] != '\n') {
            e++;
        }
        line++;
        k = e - p < sizeof(buf) - 1 ? e - p : sizeof(buf) - 1;
        memcpy(buf, text + p, k);
        buf[k] = '\0';
        p = e < len ? e + 1 : e;
        if (info != NULL && line - 1 < info->lines) {
            info->line_off[line - 1] = -1;
            info->line_script[line - 1] = -2;
        }
        /* comment */
        for (k = 0; buf[k]; k++) {
            if (buf[k] == '"') {
                q = !q;
            } else if (buf[k] == ';' && !q) {
                buf[k] = '\0';
                break;
            } else if (buf[k] == '\r') {
                buf[k] = '\0';
                break;
            }
        }
        s = buf;
        while (*s == ' ' || *s == '\t') {
            s++;
        }
        /* label(s) */
        for (;;) {
            char* c = s;

            while (*c && (isalnum((unsigned char)*c) || *c == '_' || *c == '.')) {
                c++;
            }
            if (c > s && *c == ':' && s[0] != '.') {
                *c = '\0';
                if (!is_label_name(s)) {
                    fks_diag(d, 2, line, "'%s' is not a label name (letters, digits, '_' and '.')", s);
                } else {
                    add_label(&a, s, line);
                }
                s = c + 1;
                while (*s == ' ' || *s == '\t') {
                    s++;
                }
                continue;
            }
            break;
        }
        nt = tokenize(s, tok, 40);
        if (nt < 0) {
            fks_diag(d, 2, line, "too many words on one line");
            continue;
        }
        if (nt == 0) {
            continue;
        }
        if (info != NULL && line - 1 < info->lines) {
            info->line_off[line - 1] = tok[0][0] == '.' && !ieq(tok[0], ".bytes") ? -1 : a.off;
        }
        if (ieq(tok[0], ".extend")) {
            if (nt > 1) {
                fks_diag(d, 2, line, ".extend takes no arguments");
            }
            a.extend_line = line;
        } else if (ieq(tok[0], ".script")) {
            dir_script(&a, tok, nt, line);
        } else if (ieq(tok[0], ".bytes")) {
            dir_bytes(&a, tok, nt, line);
        } else if (tok[0][0] == '.') {
            fks_diag(d, 2, line, "unknown directive '%s' (.script, .bytes, .extend)", tok[0]);
        } else {
            cmd_line(&a, tok, nt, line);
            if (a.n_it > 0 && a.it[a.n_it - 1].op != NULL && a.it[a.n_it - 1].op->flow == FKE_MARK && info != NULL) {
                info->mark_bytes += 3;
            }
        }
    }
    if (info != NULL) {
        info->n_lines = line;
        /* the script each line belongs to */
        if (info->line_script != NULL) {
            int curs = -2, ln;

            for (ln = 1; ln <= line && ln - 1 < info->lines; ln++) {
                for (i = 0; i < FKE_MAX_ENTRIES; i++) {
                    if (a.script_line[i] == ln) {
                        curs = i - 1;
                    }
                }
                info->line_script[ln - 1] = curs;
            }
        }
    }
    /* how many scripts: 51, or more with the code patch (the .extend directive, or the caller's out->extend) */
    if (a.extend_line != 0) {
        out->extend = 1;
    }
    for (i = FKE_MAX_ENTRIES - 1; i > FKE_ENTRIES - 1; i--) {
        if (a.script_line[i] != 0) {
            n_scripts = i;
            break;
        }
    }
    if (n_scripts > FKE_SCRIPTS && !out->extend) {
        fks_diag(d, 2, a.script_line[n_scripts], "script %d: more than 51 scripts (numbers past 50) need the code patch \"More cut-scene numbers\" "
                 "(the .extend line, or the option in the Cut-scenes tab)", n_scripts - 1);
    }
    out->n = n_scripts;
    for (i = FKE_SCRIPTS; i < n_scripts; i++) {
        ids[i] = 0xFFFFFFFFu; /* a new script without group/number: no mission can start it */
    }
    /* entries: the offset of the first item after each .script line */
    for (i = 0; i <= n_scripts; i++) {
        int k, at = -1;

        if (a.script_line[i] == 0) {
            fks_diag(d, 2, 0, "script %d is missing (every script -1..%d must be there: the game starts them all)", i - 1, n_scripts - 1);
            continue;
        }
        if (a.script_at[i] >= 0) {
            out->entry[i] = (uint16_t)a.script_at[i];
            continue;
        }
        for (k = 0; k < a.n_it; k++) {
            if (a.it[k].line > a.script_line[i] && (a.it[k].op != NULL || a.it[k].nbytes > 0)) {
                at = a.it[k].off;
                break;
            }
        }
        if (at < 0) {
            /* nothing after it: it starts at the end */
            at = a.off;
            fks_diag(d, 2, a.script_line[i], "script %d has no commands", i - 1);
        }
        out->entry[i] = (uint16_t)at;
    }
    /* labels standing at the very end of a line run: their offset is the next item's (already: a.off at definition time) */
    {
        uint32_t room;

        out->used = (uint32_t)a.off;
        room = fke_block_room(out);
        if (a.off > (int)room) {
            if (out->extend) {
                fks_diag(d, 2, 0,
                         "the scripts take %d bytes, %d more than the room of %u bytes (what the text bank leaves at the end of its region "
                         "for %d scripts): shorten or remove commands (removing every mark command frees %u bytes)",
                         a.off, a.off - (int)room, room, n_scripts, info != NULL ? info->mark_bytes : 0);
            } else {
                fks_diag(d, 2, 0,
                         "the scripts take %d bytes, %d more than the room of %u bytes: shorten or remove commands (every mark command is "
                         "never read: removing them frees %u bytes), or turn on \"More cut-scene numbers\" (a code patch)",
                         a.off, a.off - (int)room, room, info != NULL ? info->mark_bytes : 0);
            }
        }
    }
    /* encode */
    memset(out->cmd, 0, sizeof(out->cmd));
    for (i = 0; i < a.n_it; i++) {
        AItem* it = &a.it[i];
        int f;

        if (it->op == NULL && it->val[0] == -2) {
            ids[it->val[1]] = (uint32_t)it->val[2] << 16 | (uint32_t)(it->val[3] & 0xFFFF);
            continue;
        }
        if (it->off + it->nbytes > (int)FKE_CMD_MAX) {
            continue;
        }
        if (it->op == NULL) {
            memcpy(out->cmd + it->off, it->raw, (size_t)it->nbytes);
            continue;
        }
        out->cmd[it->off] = it->op->op;
        for (f = 0; f < it->op->nf; f++) {
            int v = it->val[f];

            if (it->lab[f][0] != '\0') {
                int k, found = 0;

                for (k = 0; k < a.n_lab; k++) {
                    if (strcmp(a.lab[k].name, it->lab[f]) == 0) {
                        v = a.lab[k].off;
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    fks_diag(d, 2, it->line, "unknown label '%s'", it->lab[f]);
                }
            }
            fke_field_put(&it->op->f[f], out->cmd + it->off + 1, v);
        }
    }
    memcpy(out->id, ids, sizeof(ids));
    fke_block_measure(out);
    if (a.off > (int)out->used) {
        out->used = (uint32_t)a.off; /* what the text needs (the bytes past the room were not written) */
    }
    free(a.it);
    free(a.lab);
    i = d->errors - errors0;
    if (own_diag) {
        fks_diag_free(&local);
    }
    return i == 0;
}

/* ---- the checker ------------------------------------------------------------------------------------------------------- */

typedef struct Chk {
    const FkeBlock* b;
    const FksNames* names;
    FksDiag* d;
    const int* line_of; /* offset -> line (0 none) */
} Chk;

static int line_at(const Chk* c, int off)
{
    return c->line_of != NULL && off >= 0 && off < (int)FKE_CMD_MAX ? c->line_of[off] : 0;
}

static void operand_checks(Chk* c, int pc, int script, uint32_t* arena)
{
    const uint8_t* a = c->b->cmd + pc + 1;
    int ln = line_at(c, pc);
    const char* sn = script < 0 ? "script -1" : NULL;
    char sbuf[24];

    if (sn == NULL) {
        snprintf(sbuf, sizeof(sbuf), "script %d", script);
        sn = sbuf;
    }
    switch (c->b->cmd[pc]) {
    case 0: {
        int id = a[2] << 8 | a[3];

        if (a[0] == 0) {
            if (a[1] >= 0x28) {
                fks_diag(c->d, 1, ln, "%s: load into model slot 0x%02X: the game has slots 0x00..0x27", sn, a[1]);
            }
            if (a[1] >= 0x14) {
                if (id >= 24 || c->b->scene_size[id] == 0) {
                    fks_diag(c->d, 2, ln, "%s: load model slot 0x%02X id=%d: there are 24 scene models (0..23); any other id stops the player "
                             "on a null command (the game crashes)", sn, a[1], id);
                } else {
                    *arena += c->b->scene_size[id];
                }
            }
        } else if (a[0] == 4) {
            int g = event_group_index(id);

            if (g < 0) {
                fks_diag(c->d, 2, ln, "%s: load kind=event id=0x%X: only 0x17, 0x19, 0x65, 0xCA..0xCE and 0x190 exist; any other id stops the "
                         "player on a null command (the game crashes)", sn, id);
            } else {
                *arena += c->b->event_size[g];
            }
        } else if (a[0] > 9) {
            fks_diag(c->d, 1, ln, "%s: load kind=%d does nothing (kinds 0..9)", sn, a[0]);
        }
        break;
    }
    case 1:
        if (a[0] > 6) {
            fks_diag(c->d, 1, ln, "%s: unload kind=%d does nothing (kinds 0..6)", sn, a[0]);
        }
        break;
    case 2:
        if (a[0] == 7 && a[1] == 0) {
            fks_diag(c->d, 2, ln, "%s: wait mode=frames arg=0 never ends (the scene stops there for good)", sn);
        } else if (a[0] > 8) {
            fks_diag(c->d, 1, ln, "%s: wait mode=%d does not wait (modes 0..8)", sn, a[0]);
        }
        break;
    case 3:
        if (a[0] >= FKE_PICTURES) {
            fks_diag(c->d, 1, ln, "%s: picture slot=%d is ignored (pictures 0..9)", sn, a[0]);
        } else if (a[1] > 6) {
            fks_diag(c->d, 1, ln, "%s: picture kind=%d is ignored (kinds 0..6)", sn, a[1]);
        }
        break;
    case 7:
        if (a[0] >= FKE_MODELS && a[3] != 0xFF) {
            fks_diag(c->d, 1, ln, "%s: effect slot=%d is ignored (places 0..9)", sn, a[0]);
        }
        break;
    case 8: {
        int m = a[2] << 8 | a[3];

        if (a[0] >= FKE_WINDOWS && a[0] != 0xFF) {
            fks_diag(c->d, 1, ln, "%s: talk win=%d clears every window (write win=all if that is meant)", sn, a[0]);
        }
        if (m != 0xFFFF && m >= FKS_TEXT_MESSAGES) {
            fks_diag(c->d, 2, ln, "%s: talk msg=0x%04X: the text bank has %d messages (0..0x%04X)", sn, m, FKS_TEXT_MESSAGES, FKS_TEXT_MESSAGES - 1);
        }
        break;
    }
    case 9:
        if (a[0] >= FKE_WINDOWS && a[0] != 0xFF) {
            fks_diag(c->d, 1, ln, "%s: window win=%d resets every window (write win=all if that is meant)", sn, a[0]);
        }
        break;
    case 10:
    case 11:
        if (a[0] >= FKE_CURTAINS) {
            fks_diag(c->d, 1, ln, "%s: curtain n=%d is ignored (curtains 0 and 1)", sn, a[0]);
        }
        break;
    case 12:
        if (a[0] >= FKE_PICTURES) {
            fks_diag(c->d, 1, ln, "%s: picture_fade slot=%d is ignored (pictures 0..9)", sn, a[0]);
        }
        break;
    default:
        break;
    }
}

/* Does the command let a frame pass (or stay)? */
static int yields(const uint8_t* c)
{
    return c[0] == 2 && c[1] <= 8 && !(c[1] == 7 && c[2] == 0);
}

int fke_check(const FkeBlock* b, const FksNames* names, const int* line_off, int n_lines, FksDiag* d)
{
    static uint8_t start[FKE_CMD_MAX], cover[FKE_CMD_MAX];
    static int line_of[FKE_CMD_MAX];
    static int seen[FKE_CMD_MAX];
    Chk c;
    int errors0 = d->errors, s, i;

    c.b = b;
    c.names = names;
    c.d = d;
    c.line_of = NULL;
    if (line_off != NULL) {
        memset(line_of, 0, sizeof(line_of));
        for (i = 0; i < n_lines; i++) {
            if (line_off[i] >= 0 && line_off[i] < (int)FKE_CMD_MAX && line_of[line_off[i]] == 0) {
                line_of[line_off[i]] = i + 1;
            }
        }
        c.line_of = line_of;
    }
    reach(b, start, cover);
    if (b->used > fke_block_room(b)) {
        fks_diag(d, 2, 0, "the commands take %u bytes; the room is %u%s", b->used, fke_block_room(b),
                 b->extend ? " (what the text bank leaves free at the end of its region)" : "");
    }
    if (b->n > FKE_SCRIPTS && !b->extend) {
        fks_diag(d, 2, 0, "%d scripts: more than 51 need the code patch \"More cut-scene numbers\"", b->n);
    }
    /* every script, step by step (the player has no conditions: one path per script) */
    for (s = -1; s < b->n; s++) {
        int pc = b->entry[s + 1], depth = 0, steps = 0, ret[FKE_CALL_DEPTH + 1];
        int since_wait = 0, path_n = 0;
        uint32_t arena = 0;
        char sn[24];

        snprintf(sn, sizeof(sn), "script %d", s);
        memset(seen, 0, sizeof(seen));
        if (pc >= (int)b->used) {
            fks_diag(d, 2, 0, "%s starts at 0x%04X, after the last command", sn, pc);
            continue;
        }
        if (!start[pc]) {
            fks_diag(d, 2, 0, "%s does not start on a command", sn);
            continue;
        }
        for (;;) {
            const FkeOp* op;
            int ln = line_at(&c, pc);

            if (pc < 0 || pc >= (int)FKE_CMD_MAX || pc >= (int)b->used) {
                fks_diag(d, 2, ln, "%s runs past the last command without an end", sn);
                break;
            }
            op = fke_op_by_code(b->cmd[pc]);
            if (op == NULL) {
                fks_diag(d, 2, ln, "%s: byte 0x%02X at 0x%04X is not a command (opcodes 0..20; the game crashes)", sn, b->cmd[pc], pc);
                break;
            }
            if (pc + 1 + op->len > (int)b->used) {
                fks_diag(d, 2, ln, "%s: %s at 0x%04X runs past the last byte", sn, op->name, pc);
                break;
            }
            if (seen[pc] != 0 && seen[pc] == depth + 1) {
                if (since_wait == 0) {
                    fks_diag(d, 2, ln, "%s loops forever without a wait at 0x%04X: the game freezes", sn, pc);
                } else {
                    fks_diag(d, 1, ln, "%s loops forever at 0x%04X (it waits, but never ends: whatever started it waits for good)", sn, pc);
                }
                break;
            }
            seen[pc] = depth + 1;
            if (++steps > 100000) {
                break;
            }
            path_n++;
            operand_checks(&c, pc, s, &arena);
            if (yields(b->cmd + pc)) {
                since_wait++;
            }
            switch (op->flow) {
            case FKE_END:
                goto done;
            case FKE_JUMP: {
                int t = target_of(b->cmd + pc);

                if (t >= (int)b->used || !start[t]) {
                    fks_diag(d, 2, ln, "%s: jump to 0x%04X, which is not a command", sn, t);
                    goto done;
                }
                if (t <= pc) {
                    since_wait = 0;
                    for (i = t; i <= pc; i++) {
                        if (start[i] && yields(b->cmd + i)) {
                            since_wait = 1;
                        }
                    }
                }
                pc = t;
                continue;
            }
            case FKE_CALL: {
                int t = target_of(b->cmd + pc);

                if (depth >= FKE_CALL_DEPTH) {
                    fks_diag(d, 1, ln, "%s: call at 0x%04X is %d levels deep: the player skips it (4 levels)", sn, pc, depth + 1);
                    pc += 3;
                    continue;
                }
                if (t >= (int)b->used || !start[t]) {
                    fks_diag(d, 2, ln, "%s: call to 0x%04X, which is not a command", sn, t);
                    goto done;
                }
                ret[depth++] = pc + 3;
                pc = t;
                continue;
            }
            case FKE_RETURN:
                if (depth > 0) {
                    pc = ret[--depth];
                    continue;
                }
                break;
            case FKE_MARK: {
                int t = target_of(b->cmd + pc);

                if (t >= (int)b->used || !start[t]) {
                    fks_diag(d, 1, ln, "%s: mark target 0x%04X is not a command (nothing reads it)", sn, t);
                }
                break;
            }
            default:
                break;
            }
            pc += 1 + op->len;
        }
    done:
        if (arena > FKE_ARENA_ROOM) {
            fks_diag(d, 2, line_at(&c, b->entry[s + 1]),
                     "%s loads %u bytes of scene models and event textures; the scene arena holds %u (a load past it stops the player on a "
                     "null command: the game crashes)", sn, arena, FKE_ARENA_ROOM);
        }
    }
    /* targets inside a command */
    for (i = 0; i < (int)FKE_CMD_MAX; i++) {
        if (start[i]) {
            const FkeOp* op = fke_op_by_code(b->cmd[i]);

            if (op->flow == FKE_JUMP || op->flow == FKE_CALL || op->flow == FKE_MARK) {
                int t = target_of(b->cmd + i);

                if (t < (int)FKE_CMD_MAX && cover[t] && !start[t]) {
                    fks_diag(d, 2, line_at(&c, i), "the %s at 0x%04X goes into the middle of a command (0x%04X)", op->name, i, t);
                }
            }
        }
    }
    for (i = 0; i <= b->n; i++) {
        int t = b->entry[i];

        if (cover[t] && !start[t]) {
            fks_diag(d, 2, 0, "script %d starts in the middle of a command (0x%04X)", i - 1, t);
        }
    }
    /* two scripts with one id: the first wins */
    for (s = 0; s < b->n; s++) {
        for (i = 0; i < s; i++) {
            if (b->id[i] == b->id[s] && s != 0 && s != 1 && i != 0 && i != 1 && b->id[s] != 0xFFFFFFFFu) {
                fks_diag(d, 1, 0, "scripts %d and %d have the same id %u/%u: a mission's event command plays script %d only", i, s,
                         fke_id_group(b->id[s]), fke_id_number(b->id[s]), i);
            }
        }
    }
    /* new scripts: an id a mission script can name (event group=G number=M: two 16-bit values, M below 10000 for one id per pair) */
    for (s = FKE_SCRIPTS; s < b->n; s++) {
        uint32_t id = b->id[s];

        if (id == 0xFFFFFFFFu) {
            fks_diag(d, 1, 0, "script %d has no id (.script %d group=G number=M): no mission script can start it", s, s);
        } else if (fke_id_group(id) > 0xFFFFu) {
            fks_diag(d, 1, 0, "script %d: id %u is past group 65535: a mission script's event command cannot name it", s, id);
        } else if (id == 0x04A19BA0u) {
            fks_diag(d, 1, 0, "script %d: id 7770/0 is also asked for by the story hub's mode 7 (it plays this script there too)", s);
        }
    }
    return d->errors - errors0;
}

/* ---- summaries --------------------------------------------------------------------------------------------------------- */

void fke_summaries(const FkeBlock* b, const FksNames* names, FkeSummary out[FKE_MAX_ENTRIES])
{
    int i;

    for (i = 0; i <= b->n; i++) {
        FkeSummary* s = &out[i];
        uint32_t st = b->entry[i], end = b->used, pc;
        int k;

        memset(s, 0, sizeof(*s));
        s->number = i - 1;
        s->id = i > 0 ? b->id[i - 1] : 0;
        s->start = st;
        s->first_msg = -1;
        for (k = 0; k <= b->n; k++) {
            if (b->entry[k] > st && b->entry[k] < end) {
                end = b->entry[k];
            }
        }
        s->size = end > st ? end - st : 0;
        snprintf(s->started_by, sizeof(s->started_by), "%s", fke_started_by(i - 1));
        for (pc = st; pc < end;) {
            const FkeOp* op = fke_op_by_code(b->cmd[pc]);

            if (op == NULL) {
                break;
            }
            s->commands++;
            if (op->op == 8) {
                int m = b->cmd[pc + 3] << 8 | b->cmd[pc + 4];

                if (m != 0xFFFF) {
                    s->talks++;
                    if (s->first_msg < 0) {
                        s->first_msg = m;
                        msg_short(names, m, s->first_text, sizeof(s->first_text), 80);
                    }
                }
            } else if (op->op == 2 && b->cmd[pc + 1] == 5) {
                s->waits_button++;
            }
            pc += 1 + op->len;
        }
    }
}
