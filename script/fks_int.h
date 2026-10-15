/* fk_script: internal definitions shared by the disassembler, the assembler and the validator. */
#ifndef FKS_INT_H
#define FKS_INT_H

#include "fks.h"

typedef enum FksRec {
    REC_ZERO = 0, /* sixteen zero bytes */
    REC_CMD,      /* kind 0 with a known opcode (spans op->records slots) */
    REC_MARKER,   /* kind 0x4C */
    REC_SKIP,     /* kind 0xFF */
    REC_DATA,     /* the second record of opcode 41 */
    REC_RAW       /* anything else */
} FksRec;

typedef struct FksScan {
    uint8_t type[FKS_CMD_COUNT]; /* FksRec per slot */
    int last;                    /* last slot with a nonzero byte, -1 if none */
} FksScan;

void fks_scan(const uint8_t* lsc, FksScan* s);

/* The pseudo records that are not opcodes. */
#define MARKER_KIND 0x4C
#define MARKER_OP 0x6B
#define SKIP_KIND 0xFF

/* The record(s) a line produces from its field values alone: kind, opcode and fields set, every other byte zero (the marker's second
 * byte is 0x6B and a skip's is 0xFF). `rec` must hold 32 bytes. */
void fks_default_cmd(const FksOp* op, const int* values, uint8_t* rec);
void fks_default_marker(int mode, uint8_t* rec);
void fks_default_skip(uint8_t* rec);

/* Byte offset of command slot `slot`; and the reverse (returns -1 when the offset is not a record boundary inside the command area). */
#define FKS_SLOT_OFF(slot) (FKS_CMD_BASE + (unsigned)(slot) * FKS_REC)
int fks_off_to_slot(unsigned off);

/* How the game reads a branch field. */
#define TARGET_NEXT 0u
#define TARGET_RETURN 0xFFFFu

#endif
