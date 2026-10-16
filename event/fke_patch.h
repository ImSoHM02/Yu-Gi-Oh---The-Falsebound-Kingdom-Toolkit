/*
 * "More cut-scene numbers": the main.dol code patch that lets the cut-scene player use more than 51 scripts (EVENTS.md "More cut-scene
 * numbers"). Plain C with no dependencies: the cut-scene engine (fke_core) writes the patch, and the data engine (fkd_core) reads it
 * to keep its text out of the cut-scene area.
 *
 * The retail player reads three tables at fixed addresses (offsets 0x8017AF80, commands 0x8017AFE8, ids 0x801810B8) and the count
 * 51 in three instructions. The block is full and the id table cannot grow in place, so the patch moves all three tables into one
 * area at the end of the text bank's region (0x800F157C..0x80148EBC), which the text bank leaves free once identical messages are
 * stored once (the Text & Data tab's "shared" layout frees about 45 KB). Fifteen instructions change, all D-form with a 16-bit
 * immediate: only the immediate differs from the retail word.
 *
 * The area (big-endian; it ends at 0x80148EBC, so the text keeps everything below its start):
 *     +0x00  "FKEV", version (u8, 1), 0 (u8), n (u16: scripts with an id), command bytes (u32), area size (u32)
 *     +0x10  the id table: 3 * ceil(n / 3) u32 (the search runs in rounds of 3; the last entries 0xFFFFFFFF, no mission can name them)
 *     then   the offset table: n + 1 u16 (entry 0 script -1), padded to 4 bytes
 *     then   the commands (offsets count from here), padded to 4 bytes
 * The old id table at 0x801810B8 keeps the first 51 ids: the 3D pass picks the god scenes' lights from it by script number.
 */
#ifndef FKE_PATCH_H
#define FKE_PATCH_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FKE_PATCH_SITES 15
#define FKE_PATCH_TEXT_BLOB 0x800F157Cu /* start of the text bank's codes (its region ends where the area ends) */
#define FKE_PATCH_AREA_END 0x80148EBCu  /* end of the text bank's region: the font follows */
#define FKE_PATCH_HEADER 16u
#define FKE_PATCH_MAX_SCRIPTS 255        /* the running script's number is one byte, and 255 stands for script -1 */
#define FKE_PATCH_RETAIL_SCRIPTS 51
#define FKE_PATCH_RETAIL_TABLE 0x8017AF80u
#define FKE_PATCH_RETAIL_CMD 0x8017AFE8u
#define FKE_PATCH_RETAIL_IDS 0x801810B8u
#define FKE_PATCH_RETAIL_ROOM 0x60D0u

typedef struct FkePatch {
    int state;          /* 0 the retail code, 1 the patch (this layout), -1 other code (refused) */
    uint32_t n;         /* scripts with an id */
    uint32_t table;     /* address of the offset table (n + 1 u16) */
    uint32_t cmd;       /* address of the commands */
    uint32_t ids;       /* address of the id table */
    uint32_t cmd_size;  /* patched: command bytes in the area (from its header) */
    uint32_t area;      /* patched: start of the area (it ends at FKE_PATCH_AREA_END) */
    uint32_t area_size; /* patched: bytes of the area */
    char why[200];      /* state -1: what is not as expected */
} FkePatch;

/* The instruction sites (0..14): address, retail word and what each one does. */
uint32_t fke_patch_site_addr(int i);
uint32_t fke_patch_site_retail(int i);
const char* fke_patch_site_role(int i);

/* Byte offset of an address in main.dol (any section), or -1. */
long fke_patch_dol_offset(const uint8_t* dol, size_t size, uint32_t addr);

/* Reads the 15 instructions (and, when patched, the area header) of a main.dol. Returns p->state. */
int fke_patch_read(const uint8_t* dol, size_t size, FkePatch* p);

/* Size of the area for n scripts and `cmd_bytes` bytes of commands, and the layout of a new area: fills table/cmd/ids/area/area_size
 * of `p` (state 1). */
uint32_t fke_patch_area_size(uint32_t n, uint32_t cmd_bytes);
void fke_patch_plan(uint32_t n, uint32_t cmd_bytes, FkePatch* p);

/* The 15 instruction words of a layout (p == NULL or p->state == 0: the retail words). */
void fke_patch_words(const FkePatch* p, uint32_t out[FKE_PATCH_SITES]);

/* Writes the 15 instructions of `p` (NULL: the retail code) and, when patched, the area header. Returns 0 when a site is not in
 * main.dol. The tables themselves are written by the caller. */
int fke_patch_write(uint8_t* dol, size_t size, const FkePatch* p);

/* A disassembly of one instruction word of a site ("lis r6,0x8015"), for listings. */
void fke_patch_disasm(int site, uint32_t word, char* out, size_t n);

#ifdef __cplusplus
}
#endif

#endif
