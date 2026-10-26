/*
 * "More cut-scene numbers": the code patch of the cut-scene player (fke_patch.h, EVENTS.md "More cut-scene numbers").
 */
#include "fke_patch.h"

#include <stdio.h>
#include <string.h>

typedef struct Site {
    uint32_t addr, retail;
    const char* role;
} Site;

/* The player's reads of the three tables and of the count 51 (evt_cmd_mark mark, evt_cmd_call call, evt_cmd_jump jump, evt_start
 * start by number, evt_start_id start by id). Every word is D-form: opcode and registers in the high half, the immediate in the low. */
static const Site k_sites[FKE_PATCH_SITES] = {
    { 0x800D2074u, 0x3CC08018u, "mark: command base, high half" },
    { 0x800D2084u, 0x38C6AFE8u, "mark: command base, low half" },
    { 0x800D2110u, 0x3CA08018u, "call: command base, high half" },
    { 0x800D211Cu, 0x3805AFE8u, "call: command base, low half" },
    { 0x800D2138u, 0x3CA08018u, "jump: command base, high half" },
    { 0x800D2148u, 0x3865AFE8u, "jump: command base, low half" },
    { 0x800D34D0u, 0x2C1D0033u, "start by number: scripts (a number at or past it plays nothing)" },
    { 0x800D34F8u, 0x3C808018u, "start: offset table, high half" },
    { 0x800D3508u, 0x3884AF80u, "start: offset table, low half" },
    { 0x800D3510u, 0x3C608018u, "start: command base, high half" },
    { 0x800D3518u, 0x3803AFE8u, "start: command base, low half" },
    { 0x800D3794u, 0x3C808018u, "start by id: id table, high half" },
    { 0x800D37A0u, 0x38000011u, "start by id: rounds of the search (3 ids each)" },
    { 0x800D37A4u, 0x388410B8u, "start by id: id table, low half" },
    { 0x800D37E4u, 0x2C050033u, "start by id: scripts (the search found nothing)" },
};

/* Which sites form the address pairs (high, low) and the counts. */
enum { S_CMD_MARK = 0, S_CMD_CALL = 2, S_CMD_JUMP = 4, S_CMP_START = 6, S_TABLE = 7, S_CMD_START = 9, S_IDS_HI = 11, S_ROUNDS = 12,
       S_IDS_LO = 13, S_CMP_SEARCH = 14 };

static const char k_magic[4] = { 'F', 'K', 'E', 'V' };

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static void put32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
static void put16(uint8_t* p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

uint32_t fke_patch_site_addr(int i) { return i >= 0 && i < FKE_PATCH_SITES ? k_sites[i].addr : 0; }
uint32_t fke_patch_site_retail(int i) { return i >= 0 && i < FKE_PATCH_SITES ? k_sites[i].retail : 0; }
const char* fke_patch_site_role(int i) { return i >= 0 && i < FKE_PATCH_SITES ? k_sites[i].role : ""; }

long fke_patch_dol_offset(const uint8_t* dol, size_t size, uint32_t addr)
{
    int i;

    if (dol == NULL || size < 0x100) {
        return -1;
    }
    for (i = 0; i < 18; i++) {
        uint32_t off = be32(dol + i * 4), a = be32(dol + 0x48 + i * 4), n = be32(dol + 0x90 + i * 4);

        if (n != 0 && addr >= a && addr - a < n && (size_t)off + (addr - a) < size) {
            return (long)(off + (addr - a));
        }
    }
    return -1;
}

static uint32_t rounds_of(uint32_t n) { return (n + 2) / 3; }
static uint32_t al4(uint32_t v) { return (v + 3u) & ~3u; }

uint32_t fke_patch_area_size(uint32_t n, uint32_t cmd_bytes)
{
    return FKE_PATCH_HEADER + 4u * 3u * rounds_of(n) + al4(2u * (n + 1u)) + al4(cmd_bytes);
}

void fke_patch_plan(uint32_t n, uint32_t cmd_bytes, FkePatch* p)
{
    memset(p, 0, sizeof(*p));
    p->state = 1;
    p->n = n;
    p->cmd_size = cmd_bytes;
    p->area_size = fke_patch_area_size(n, cmd_bytes);
    p->area = FKE_PATCH_AREA_END - p->area_size;
    p->ids = p->area + FKE_PATCH_HEADER;
    p->table = p->ids + 4u * 3u * rounds_of(n);
    p->cmd = p->table + al4(2u * (n + 1u));
}

/* @ha and @l of an address (the low half is added signed) */
static uint32_t ha(uint32_t a) { return ((a + 0x8000u) >> 16) & 0xFFFFu; }
static uint32_t lo(uint32_t a) { return a & 0xFFFFu; }

void fke_patch_words(const FkePatch* p, uint32_t out[FKE_PATCH_SITES])
{
    int i;

    for (i = 0; i < FKE_PATCH_SITES; i++) {
        out[i] = k_sites[i].retail;
    }
    if (p == NULL || p->state != 1) {
        return;
    }
#define SET(i, imm) out[i] = (k_sites[i].retail & 0xFFFF0000u) | ((imm) & 0xFFFFu)
    SET(S_CMD_MARK, ha(p->cmd));
    SET(S_CMD_MARK + 1, lo(p->cmd));
    SET(S_CMD_CALL, ha(p->cmd));
    SET(S_CMD_CALL + 1, lo(p->cmd));
    SET(S_CMD_JUMP, ha(p->cmd));
    SET(S_CMD_JUMP + 1, lo(p->cmd));
    SET(S_CMP_START, p->n);
    SET(S_TABLE, ha(p->table));
    SET(S_TABLE + 1, lo(p->table));
    SET(S_CMD_START, ha(p->cmd));
    SET(S_CMD_START + 1, lo(p->cmd));
    SET(S_IDS_HI, ha(p->ids));
    SET(S_ROUNDS, rounds_of(p->n));
    SET(S_IDS_LO, lo(p->ids));
    SET(S_CMP_SEARCH, p->n);
#undef SET
}

static uint32_t pair(const uint32_t* w, int hi, int lo_site)
{
    return ((w[hi] & 0xFFFFu) << 16) + (uint32_t)(int32_t)(int16_t)(w[lo_site] & 0xFFFFu);
}

int fke_patch_read(const uint8_t* dol, size_t size, FkePatch* p)
{
    uint32_t w[FKE_PATCH_SITES];
    int i, retail = 1;
    uint32_t cmd, n;
    FkePatch want;
    long ho;

    memset(p, 0, sizeof(*p));
    for (i = 0; i < FKE_PATCH_SITES; i++) {
        long o = fke_patch_dol_offset(dol, size, k_sites[i].addr);

        if (o < 0 || (size_t)o + 4 > size) {
            p->state = -1;
            snprintf(p->why, sizeof(p->why), "the cut-scene player's code at 0x%08X is not in this main.dol", k_sites[i].addr);
            return p->state;
        }
        w[i] = be32(dol + o);
        if (w[i] != k_sites[i].retail) {
            retail = 0;
        }
    }
    if (retail) {
        p->state = 0;
        p->n = FKE_PATCH_RETAIL_SCRIPTS;
        p->table = FKE_PATCH_RETAIL_TABLE;
        p->cmd = FKE_PATCH_RETAIL_CMD;
        p->ids = FKE_PATCH_RETAIL_IDS;
        p->cmd_size = FKE_PATCH_RETAIL_ROOM;
        return p->state;
    }
    p->state = -1;
    for (i = 0; i < FKE_PATCH_SITES; i++) {
        if ((w[i] & 0xFFFF0000u) != (k_sites[i].retail & 0xFFFF0000u)) {
            snprintf(p->why, sizeof(p->why), "the instruction at 0x%08X is %08X: neither the game's own (%08X) nor this patch's; another tool "
                     "changed the cut-scene player", k_sites[i].addr, w[i], k_sites[i].retail);
            return p->state;
        }
    }
    cmd = pair(w, S_CMD_START, S_CMD_START + 1);
    if (pair(w, S_CMD_MARK, S_CMD_MARK + 1) != cmd || pair(w, S_CMD_CALL, S_CMD_CALL + 1) != cmd || pair(w, S_CMD_JUMP, S_CMD_JUMP + 1) != cmd) {
        snprintf(p->why, sizeof(p->why), "the four reads of the command base do not agree (start 0x%08X, mark 0x%08X, call 0x%08X, jump 0x%08X)", cmd,
                 pair(w, S_CMD_MARK, S_CMD_MARK + 1), pair(w, S_CMD_CALL, S_CMD_CALL + 1), pair(w, S_CMD_JUMP, S_CMD_JUMP + 1));
        return p->state;
    }
    n = w[S_CMP_START] & 0xFFFFu;
    if ((w[S_CMP_SEARCH] & 0xFFFFu) != n || (w[S_ROUNDS] & 0xFFFFu) != rounds_of(n) || n < FKE_PATCH_RETAIL_SCRIPTS ||
        n > FKE_PATCH_MAX_SCRIPTS) {
        snprintf(p->why, sizeof(p->why), "the script counts do not agree (start %u, search %u, rounds %u)", n, w[S_CMP_SEARCH] & 0xFFFFu,
                 w[S_ROUNDS] & 0xFFFFu);
        return p->state;
    }
    p->n = n;
    p->cmd = cmd;
    p->table = pair(w, S_TABLE, S_TABLE + 1);
    p->ids = ((w[S_IDS_HI] & 0xFFFFu) << 16) + (uint32_t)(int32_t)(int16_t)(w[S_IDS_LO] & 0xFFFFu);
    p->area = p->ids - FKE_PATCH_HEADER;
    ho = fke_patch_dol_offset(dol, size, p->area);
    if (ho < 0 || (size_t)ho + FKE_PATCH_HEADER > size || memcmp(dol + ho, k_magic, 4) != 0 || dol[ho + 4] != 1) {
        snprintf(p->why, sizeof(p->why), "the id table at 0x%08X has no cut-scene area header in front of it", p->ids);
        return p->state;
    }
    p->cmd_size = be32(dol + ho + 8);
    p->area_size = be32(dol + ho + 12);
    fke_patch_plan(n, p->cmd_size, &want);
    if (be16(dol + ho + 6) != n || want.area != p->area || want.area_size != p->area_size || want.table != p->table || want.cmd != p->cmd ||
        p->cmd_size > 0x10000u || fke_patch_dol_offset(dol, size, FKE_PATCH_AREA_END - 1) - ho != (long)p->area_size - 1) {
        snprintf(p->why, sizeof(p->why), "the cut-scene area at 0x%08X does not have the layout of this patch", p->area);
        return p->state;
    }
    p->state = 1;
    return p->state;
}

int fke_patch_write(uint8_t* dol, size_t size, const FkePatch* p)
{
    uint32_t w[FKE_PATCH_SITES];
    int i;

    fke_patch_words(p, w);
    for (i = 0; i < FKE_PATCH_SITES; i++) {
        long o = fke_patch_dol_offset(dol, size, k_sites[i].addr);

        if (o < 0) {
            return 0;
        }
        put32(dol + o, w[i]);
    }
    if (p != NULL && p->state == 1) {
        long ho = fke_patch_dol_offset(dol, size, p->area);

        if (ho < 0 || (size_t)ho + FKE_PATCH_HEADER > size) {
            return 0;
        }
        memcpy(dol + ho, k_magic, 4);
        dol[ho + 4] = 1;
        dol[ho + 5] = 0;
        put16(dol + ho + 6, (uint16_t)p->n);
        put32(dol + ho + 8, p->cmd_size);
        put32(dol + ho + 12, p->area_size);
    }
    return 1;
}

void fke_patch_disasm(int site, uint32_t word, char* out, size_t n)
{
    unsigned op = word >> 26, d = (word >> 21) & 31, a = (word >> 16) & 31;
    int simm = (int)(int16_t)(word & 0xFFFFu);

    (void)site;
    if (op == 15 && a == 0) {
        snprintf(out, n, "lis r%u,0x%X", d, word & 0xFFFFu);
    } else if (op == 14 && a == 0) {
        snprintf(out, n, "li r%u,%d", d, simm);
    } else if (op == 14) {
        snprintf(out, n, "addi r%u,r%u,%s0x%X", d, a, simm < 0 ? "-" : "", (unsigned)(simm < 0 ? -simm : simm));
    } else if (op == 11) {
        snprintf(out, n, "cmpwi r%u,%d", a, simm);
    } else {
        snprintf(out, n, ".long 0x%08X", word);
    }
}
