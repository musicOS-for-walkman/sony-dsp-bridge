// SPDX-License-Identifier: MIT
/* backend_stock.c - the effects of this build. */
#include "effect.h"

extern const EffectBackend dsee_backend, vinyl_backend;

const EffectBackend *fx_backend(int effect) {
    return effect == FX_DSEE_HX ? &dsee_backend : &vinyl_backend;
}
