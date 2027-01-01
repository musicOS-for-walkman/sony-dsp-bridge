// SPDX-License-Identifier: MIT
/* vinyl.c - Vinyl Processor, same rate in and out. */
#include "effect.h"
#include "stock_lib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WORK = 0xc340, SCRATCH = 0x14010, TYPES = 4, PARAM_BYTES = 0x1048 };

/* A std::string as libc++ lays it out when the text is not stored inside. */
typedef struct { size_t capacity, size; char *text; } LibcxxString;

static StockFns fns;
/* The library's own reader turns a row of its table into settings. */
static uint32_t params[TYPES][PARAM_BYTES / 4 + 1];

static LibcxxString cxx_string(char *text) {
    LibcxxString s = { 256u | 1u, strlen(text), text };     /* bit 0: text is outside */
    return s;
}

static int vinyl_load(void) {
    void (*construct)(void *reader);
    int (*read_row)(void *reader, const LibcxxString *file, const LibcxxString *row,
                    void *param, const uint8_t *debug);
    if (stock_lib_load() != 0 || stock_functions("RealVinyl", &fns) != 0 ||
        stock_symbol("_ZN3pst8services5sound6mobile16VinylParamReaderC1Ev", &construct) != 0 ||
        stock_symbol("_ZN3pst8services5sound6mobile16VinylParamReader15LoadEffectParam"
                     "ERKNSt3__112basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEE"
                     "SC_R25ST_EFFECT_REALVINYL_PARAMRKb", &read_row) != 0)
        return -1;
    static uint64_t reader[32];
    static const uint8_t debug;
    static char path[256], row[256];
    stock_param_path("vinylcoeff.csv", path, sizeof(path));
    construct(reader);
    for (int i = 0; i < TYPES; i++) {
        snprintf(row, sizeof(row), "%d", i + 1);    /* row 0 is "off" */
        LibcxxString file = cxx_string(path), which = cxx_string(row);
        if (stock_failed(read_row(reader, &file, &which, params[i], &debug))) return -1;
    }
    return 0;
}

/* New settings take effect at once and without a click, so no reset here. */
static void vinyl_select(void *state, int type) {
    StockEffect *e = state;
    if (type < 0 || type >= TYPES ||
        stock_failed(fns.set_param(e->handle, params[type], PARAM_BYTES, 1)))
        e->broken = 1;
}

static void vinyl_reset(void *state) {
    StockEffect *e = state;
    if (stock_failed(fns.reset(e->handle))) e->broken = 1;
}

static void vinyl_close(void *state) {
    stock_effect_close(state);
    free(state);
}

static void *vinyl_open(uint32_t rate, uint32_t frames, int type) {
    StockEffect *e = calloc(1, sizeof(*e));
    if (!e) return NULL;
    if (stock_effect_open(e, &fns, 0, WORK, SCRATCH, rate, frames, 1) == 0) {
        vinyl_select(e, type);
        vinyl_reset(e);
        if (!e->broken) return e;
    }
    vinyl_close(e);
    return NULL;
}

static int vinyl_process(void *state, const float *in, float *out, uint32_t frames) {
    return stock_effect_process(state, in, out, frames);
}

static uint32_t vinyl_latency(const void *state) { (void)state; return 0; }

const EffectBackend vinyl_backend = {
    vinyl_load, vinyl_open, vinyl_close, vinyl_select, vinyl_reset, vinyl_process, vinyl_latency,
};
