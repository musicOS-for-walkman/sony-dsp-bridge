// SPDX-License-Identifier: MIT
/* plan.h - decides what runs for a stream.  Pure logic, no state. */
#ifndef BRIDGE_PLAN_H
#define BRIDGE_PLAN_H

#include "effect.h"

typedef struct {
    int enabled[FX_COUNT];
    int choice[FX_COUNT];
} Settings;

typedef struct {
    uint32_t in_rate;
    int route_ok;               /* an output the effects are meant for */
    int available[FX_COUNT];    /* loaded successfully */
} Stream;

typedef struct {
    int active[FX_COUNT];
    const char *state[FX_COUNT];    /* protocol word: active, off, bypassed */
    const char *reason[FX_COUNT];   /* protocol word, "" unless bypassed */
    int possible[FX_COUNT];         /* could be switched on in this session */
    uint32_t ratio;                 /* output rate / input rate */
    uint32_t block;                 /* fixed input frames; 0 = any size */
    float headroom_db;
} Plan;

void settings_defaults(Settings *s);
void plan_make(const Stream *stream, const Settings *s, Plan *out);

#endif
