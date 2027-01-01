/* tk.h - small helpers shared by the test programs. Owner: core-testkit. */
#ifndef TK_H
#define TK_H

#include "decoder.h"

#include <stdio.h>

extern int tk_fails, tk_checks;
#define CHECK(c, ...) do { tk_checks++; if (!(c)) { tk_fails++; \
    fprintf(stderr, "FAIL %s:%d ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* whole file, malloc'ed, at most max bytes. NULL on failure */
uint8_t *tk_load(const char *path, size_t *size, size_t max);
int      tk_save(const char *path, const void *data, size_t size);
const char *tk_ext(const char *path, char out[8]);      /* lower case, no dot */
void     tk_join(char *out, size_t cap, const char *a, const char *b);

/* dec_io over memory. chunk: 0 gives whole reads, else short reads of 1..chunk bytes.
 * fail_after: after that many read calls every read fails; 0 never. */
typedef struct tk_mem {
    const uint8_t *data;
    size_t size, pos;
    uint32_t chunk, rnd, reads, fail_after;
} tk_mem;
dec_io tk_mem_io(tk_mem *m, const uint8_t *data, size_t size);

/* dec_io over a file. Returns 0, or -1. */
int  tk_file_io(dec_io *io, const char *path);
void tk_file_io_close(dec_io *io);

uint32_t tk_rand(uint32_t *state);

/* 16-bit or 32-bit PCM WAV */
typedef struct tk_wav { FILE *f; uint32_t bytes, rate; int channels, bits; } tk_wav;
int tk_wav_open(tk_wav *w, const char *path, uint32_t rate, int channels, int bits);
int tk_wav_write(tk_wav *w, const int32_t *frames, int n);   /* left-justified s32 */
int tk_wav_close(tk_wav *w);

double tk_now(void);

#endif
