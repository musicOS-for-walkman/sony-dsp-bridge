// SPDX-License-Identifier: MIT
/* catalog.c - descriptions of the effects, and nothing else.
 *
 * This project is unofficial: see NOTICE.  The names only say which effect of
 * the original firmware is meant, and every one must stay marked as unofficial.
 */
#include "effect.h"

const EffectInfo fx_info[FX_COUNT] = {
    [FX_DSEE_HX] = {
        .id = "dsee_hx",
        .title = "DSEE HX (unofficial)",
        .description = "Uses the Sony library on this player. Not affiliated with or endorsed by Sony.",
        .param_key = "mode",
        .param_title = "Mode",
        .values = { "standard", "female", "male", "percussion", "strings" },
        .labels = { "Standard", "Female Vocal", "Male Vocal", "Percussion", "Strings" },
        .choices = 5,
        .rates = { 44100, 48000 },
        .ratio = 4,
        .headroom_db = -2.0f,
    },
    [FX_VINYL] = {
        .id = "vinyl",
        .title = "Vinyl Processor (unofficial)",
        .description = "Uses the Sony library on this player. Not affiliated with or endorsed by Sony.",
        .param_key = "type",
        .param_title = "Type",
        .values = { "standard", "arm", "turntable", "surface" },
        .labels = { "Standard", "Arm Resonance", "Turntable", "Surface Noise" },
        .choices = 4,
        .rates = { 44100, 48000, 88200, 96000, 176400, 192000 },
        .ratio = 1,
        .headroom_db = -0.5f,
    },
};

uint32_t block_frames(uint32_t rate) {
    switch (rate) {
    case 44100: case 48000:   return 512;
    case 88200: case 96000:   return 1024;
    case 176400: case 192000: return 2048;
    default:                  return 0;
    }
}

int fx_supports_rate(int effect, uint32_t rate) {
    for (int i = 0; i < FX_MAX_RATES && fx_info[effect].rates[i]; i++)
        if (fx_info[effect].rates[i] == rate) return 1;
    return 0;
}
