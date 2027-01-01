// SPDX-License-Identifier: MIT
/* effect.h - what an effect is, and what its implementation must provide.
 *
 * EffectInfo is the fixed description shown to musicOS.  EffectBackend is the
 * code behind it.  The two are separate so that the bridge can describe an
 * effect it cannot run: that effect is then reported as "unavailable" and the
 * music passes through.
 */
#ifndef BRIDGE_EFFECT_H
#define BRIDGE_EFFECT_H

#include <stdint.h>

/* Effects run in this order. */
enum { FX_DSEE_HX = 0, FX_VINYL = 1, FX_COUNT = 2 };

#define FX_MAX_CHOICES 8
#define FX_MAX_RATES   6

typedef struct {
    const char *id, *title, *description;
    /* Every effect has exactly one setting, a list of choices. */
    const char *param_key, *param_title;
    const char *values[FX_MAX_CHOICES], *labels[FX_MAX_CHOICES];
    int choices, default_choice;
    uint32_t rates[FX_MAX_RATES];   /* input rates, 0-terminated if shorter */
    uint32_t ratio;                 /* output rate / input rate */
    float headroom_db;              /* applied to this effect's input */
} EffectInfo;

/* All audio is interleaved stereo float.  `frames` is always the block size
 * that block_frames() gives for the rate the effect was opened at. */
typedef struct {
    /* Loads everything slow.  Called once, before the bridge connects to
     * musicOS.  Returns 0 if the effect can be used. */
    int (*load)(void);
    /* Control thread; may allocate. */
    void *(*open)(uint32_t rate, uint32_t frames, int choice);
    void (*close)(void *state);
    /* Audio thread: must not allocate, block or read files. */
    void (*select)(void *state, int choice);
    void (*reset)(void *state);
    int (*process)(void *state, const float *in, float *out, uint32_t frames);
    uint32_t (*latency)(const void *state);   /* in output frames */
} EffectBackend;

extern const EffectInfo fx_info[FX_COUNT];

/* The implementation of an effect. */
const EffectBackend *fx_backend(int effect);

/* Fixed block size for a sample rate; 0 when the rate is not supported. */
uint32_t block_frames(uint32_t rate);

int fx_supports_rate(int effect, uint32_t rate);

#endif
