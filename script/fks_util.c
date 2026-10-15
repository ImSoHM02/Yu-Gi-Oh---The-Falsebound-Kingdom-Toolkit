/* fk_script: diagnostics and string buffers. */
#include "fks.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void fks_diag_free(FksDiag* d)
{
    free(d->v);
    memset(d, 0, sizeof(*d));
}

void fks_diag(FksDiag* d, int level, int line, const char* fmt, ...)
{
    va_list ap;
    FksMsg* m;

    if (d == NULL) {
        return;
    }
    if (d->n == d->cap) {
        d->cap = d->cap * 2 + 32;
        d->v = (FksMsg*)realloc(d->v, (size_t)d->cap * sizeof(FksMsg));
    }
    m = &d->v[d->n++];
    m->line = line;
    m->level = level;
    va_start(ap, fmt);
    vsnprintf(m->text, sizeof(m->text), fmt, ap);
    va_end(ap);
    if (level >= 2) {
        d->errors++;
    } else if (level == 1) {
        d->warnings++;
    }
}

int fks_diag_print(const FksDiag* d, const char* file, void* stdio_file, int min_level)
{
    FILE* f = stdio_file != NULL ? (FILE*)stdio_file : stderr;
    int i;

    for (i = 0; i < d->n; i++) {
        const FksMsg* m = &d->v[i];
        const char* lv = m->level >= 2 ? "error" : m->level == 1 ? "warning" : "note";

        if (m->level < min_level) {
            continue;
        }
        if (m->line > 0) {
            fprintf(f, "%s:%d: %s: %s\n", file != NULL ? file : "input", m->line, lv, m->text);
        } else {
            fprintf(f, "%s: %s: %s\n", file != NULL ? file : "input", lv, m->text);
        }
    }
    return d->errors;
}

void fks_buf_free(FksBuf* b)
{
    free(b->p);
    memset(b, 0, sizeof(*b));
}

static void buf_reserve(FksBuf* b, size_t extra)
{
    if (b->n + extra + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 4096;

        while (nc < b->n + extra + 1) {
            nc *= 2;
        }
        b->p = (char*)realloc(b->p, nc);
        b->cap = nc;
    }
}

void fks_buf_putc(FksBuf* b, char c)
{
    buf_reserve(b, 1);
    b->p[b->n++] = c;
    b->p[b->n] = '\0';
}

void fks_buf_puts(FksBuf* b, const char* s)
{
    size_t l = strlen(s);

    buf_reserve(b, l);
    memcpy(b->p + b->n, s, l + 1);
    b->n += l;
}

void fks_buf_printf(FksBuf* b, const char* fmt, ...)
{
    va_list ap, ap2;
    int need;

    va_start(ap, fmt);
    va_copy(ap2, ap);
    need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (need < 0) {
        va_end(ap2);
        return;
    }
    buf_reserve(b, (size_t)need);
    vsnprintf(b->p + b->n, (size_t)need + 1, fmt, ap2);
    va_end(ap2);
    b->n += (size_t)need;
}
