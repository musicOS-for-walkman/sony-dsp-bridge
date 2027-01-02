// SPDX-License-Identifier: MIT
/* dsee.c - DSEE HX, 44.1 and 48 kHz to four times the rate. */
#include "effect.h"
#include "stock_lib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HANDLE_ID = 6000, WORK = 0x56cc, SCRATCH = 0x4000, MODES = 5, MODE_BYTES = 1536 };

/* The effect's settings, 0x648 bytes. */
typedef struct {
    int32_t on, channels, in_rate, out_rate;
    int32_t codec, codec_rate, variable_rate, bitrate;
    int32_t tune_a[3], zero, tune_b[2];
    int32_t rest[4];
    uint8_t mode[MODE_BYTES];
} DseeParam;
_Static_assert(sizeof(DseeParam) == 0x648, "settings layout");

/* Headphone tuning.  The original firmware uses ICX1277 on the ZX300, ZX300A
 * and WM1A, and ICX1278 on the WM1Z (which shares the WM1A library build). */
#define TUNING_ICX1277 "DseeHxCustom_HP_ICX1277.dcfg"
#define TUNING_ICX1278 "DseeHxCustom_HP_ICX1278.dcfg"

#ifndef MUSICOS_RELEASE_PATH
#define MUSICOS_RELEASE_PATH "/etc/musicos-release"
#endif

static int is_wm1z_model(void) {
    FILE *f = fopen(MUSICOS_RELEASE_PATH, "r");
    if (!f) return 0;
    int has_device = 0, device_wm1z = 0, board_wm1z = 0;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        if (n == sizeof(line) - 1 && line[n - 1] != '\n') {
            int ch;
            while ((ch = fgetc(f)) != EOF && ch != '\n') {}
        }
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r' ||
                         line[n - 1] == ' ' || line[n - 1] == '\t'))
            line[--n] = '\0';
        if (strncmp(line, "device=", 7) == 0) {
            const char *v = line + 7;
            if (*v == '"' || *v == '\'') {
                char q = *v++;
                if (n > 8 && line[n - 1] == q) line[--n] = '\0';
            }
            has_device = 1;
            device_wm1z = strcmp(v, "wm1z") == 0 || strcmp(v, "NW-WM1Z") == 0;
        } else if (strncmp(line, "board=", 6) == 0) {
            if (strstr(line + 6, "WM1Z") != NULL) board_wm1z = 1;
        }
    }
    fclose(f);
    return has_device ? device_wm1z : board_wm1z;
}

/* Changing the mode makes the library forget the sound so far, which would be
 * heard as a click.  So there are two copies.  The idle one gets the new mode,
 * runs along unheard for one block to fill its memory, and is faded in over the
 * next.  Only those two blocks cost double. */
typedef struct {
    StockEffect fx[2];
    DseeParam param[MODES];
    float *spare_out;
    int live;                       /* the copy that is heard */
    int mode, wanted;
    int phase;                      /* 0: one copy, 1: warming up, 2: fading */
    uint32_t latency;
} Dsee;

static StockFns fns;
static int (*get_delay)(void *handle, uint32_t frames);
static int32_t tuning[5];
static uint8_t modes[MODES][MODE_BYTES];

static int dsee_load(void) {
    const char *tuning_name = is_wm1z_model() ? TUNING_ICX1278 : TUNING_ICX1277;
    if (stock_lib_load() != 0 || stock_functions("DSX", &fns) != 0 ||
        stock_symbol("EffectGetDelaySizeDSX", &get_delay) != 0 ||
        stock_read_param(tuning_name, tuning, sizeof(tuning)) != 0)
        return -1;
    for (int i = 0; i < MODES; i++) {
        char name[40];
        snprintf(name, sizeof(name), "DseeHxCustom_Mode_%d.bin", i);
        if (stock_read_param(name, modes[i], MODE_BYTES) != 0) return -1;
    }
    return 0;
}

static void fill_param(DseeParam *p, int mode, uint32_t rate) {
    p->on = 3;
    p->channels = 2;
    p->in_rate = (int32_t)rate;
    p->out_rate = (int32_t)rate * 4;
    p->codec = 16;                  /* lossless; musicOS does not tell us */
    p->codec_rate = (int32_t)rate;
    p->variable_rate = -1;          /* unknown */
    p->bitrate = -1;                /* unknown */
    memcpy(p->tune_a, tuning, sizeof(p->tune_a));
    memcpy(p->tune_b, tuning + 3, sizeof(p->tune_b));
    memcpy(p->mode, modes[mode], MODE_BYTES);
}

static void set_mode(Dsee *d, StockEffect *e, int mode) {
    if (stock_failed(fns.set_param(e->handle, &d->param[mode], sizeof(DseeParam), 1)) ||
        stock_failed(fns.reset(e->handle)))
        e->broken = 1;
}

static void dsee_select(void *state, int mode) {
    if (mode >= 0 && mode < MODES) ((Dsee *)state)->wanted = mode;
}

static void dsee_reset(void *state) {
    Dsee *d = state;
    d->phase = 0;
    d->mode = d->wanted;
    set_mode(d, &d->fx[d->live], d->mode);
}

static void dsee_close(void *state) {
    Dsee *d = state;
    for (int i = 0; i < 2; i++) stock_effect_close(&d->fx[i]);
    free(d->spare_out);
    free(d);
}

static void *dsee_open(uint32_t rate, uint32_t frames, int mode) {
    Dsee *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    for (int i = 0; i < MODES; i++) fill_param(&d->param[i], i, rate);
    d->spare_out = malloc((size_t)frames * 4 * 2 * sizeof(float));
    int ok = d->spare_out != NULL;
    for (int i = 0; i < 2 && ok; i++) {
        ok = stock_effect_open(&d->fx[i], &fns, HANDLE_ID, WORK, SCRATCH, rate, frames, 4) == 0;
        if (ok) set_mode(d, &d->fx[i], mode);
        ok = ok && !d->fx[i].broken;
    }
    if (!ok) { dsee_close(d); return NULL; }
    d->mode = d->wanted = mode;
    int delay = get_delay(d->fx[0].handle, frames);
    d->latency = delay > 0 && delay < 65536 ? (uint32_t)delay : 0;
    return d;
}

static int dsee_process(void *state, const float *in, float *out, uint32_t frames) {
    Dsee *d = state;
    StockEffect *live = &d->fx[d->live], *spare = &d->fx[!d->live];
    if (d->phase == 0 && d->wanted != d->mode) {
        d->mode = d->wanted;
        set_mode(d, spare, d->mode);
        d->phase = 1;
    }
    if (stock_effect_process(live, in, out, frames) != 0) return -1;
    if (d->phase == 0) return 0;
    if (stock_effect_process(spare, in, d->spare_out, frames) != 0) return -1;
    if (d->phase++ == 1) return 0;
    uint32_t n = frames * 4;
    for (uint32_t f = 0; f < n; f++) {
        float w = (float)(f + 1) / (float)n;
        for (uint32_t c = 2 * f; c < 2 * f + 2; c++) out[c] += (d->spare_out[c] - out[c]) * w;
    }
    d->live = !d->live;
    d->phase = 0;
    return 0;
}

static uint32_t dsee_latency(const void *state) { return ((const Dsee *)state)->latency; }

const EffectBackend dsee_backend = {
    dsee_load, dsee_open, dsee_close, dsee_select, dsee_reset, dsee_process, dsee_latency,
};
