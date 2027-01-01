// SPDX-License-Identifier: MIT
/* stock_lib.h - the sound library of the original firmware, loaded from the
 * player at run time.  docs/interface-notes.md describes the interface.
 */
#ifndef BRIDGE_STOCK_LIB_H
#define BRIDGE_STOCK_LIB_H

#include <stddef.h>
#include <stdint.h>

/* One block of audio: 100 bytes on the player. */
typedef struct {
    void *in[10], *out[10];
    uint16_t channels, in_stride, out_stride, frames;
    uint8_t in_bits, out_bits, in_format, out_format;
    uint16_t interleaved, pad;
    uint32_t rate;
} StockIo;

/* An effect's handle.  Only `id` is set by the caller. */
typedef struct {
    uint16_t id, pad;
    void *work, *scratch;
    uint32_t rest[32];
} StockHandle;

/* In every result the low 16 bits are zero on success. */
typedef struct {
    int (*init)(void *handle, void *work, uint32_t work_size, void *scratch, uint32_t scratch_size);
    int (*set_param)(void *handle, const void *param, uint32_t size, uint32_t apply);
    int (*reset)(void *handle);
    int (*execute)(void *handle, StockIo *io);
    int (*finalize)(void *handle);
} StockFns;

static inline int stock_failed(int result) { return (result & 0xffff) != 0; }

/* Checks that the library is a tested build and loads it.  Safe to repeat;
 * the first answer is kept.  0 on success. */
int stock_lib_load(void);

/* Finds a function; `fn` is the address of a function pointer. */
int stock_symbol(const char *name, void *fn);

/* Finds Effect<Verb><suffix> for all five verbs. */
int stock_functions(const char *suffix, StockFns *fns);

/* Path of a tuning file, and its contents, which must be at least `size`. */
void stock_param_path(const char *name, char *path, size_t cap);
int stock_read_param(const char *name, void *dst, size_t size);

/* One running effect. */
typedef struct {
    const StockFns *fns;
    StockHandle *handle;
    void *work, *scratch;
    float *in, *out;
    uint32_t rate, frames, ratio;
    int broken;
} StockEffect;

int stock_effect_open(StockEffect *e, const StockFns *fns, uint16_t id, uint32_t work,
                      uint32_t scratch, uint32_t rate, uint32_t frames, uint32_t ratio);
void stock_effect_close(StockEffect *e);
int stock_effect_process(StockEffect *e, const float *in, float *out, uint32_t frames);

#endif
