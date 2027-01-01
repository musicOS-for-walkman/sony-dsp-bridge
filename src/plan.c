// SPDX-License-Identifier: MIT
#include "plan.h"

#include <string.h>

void settings_defaults(Settings *s) {
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < FX_COUNT; i++) s->choice[i] = fx_info[i].default_choice;
}

void plan_make(const Stream *st, const Settings *s, Plan *out) {
    memset(out, 0, sizeof(*out));
    out->ratio = 1;
    for (int i = 0; i < FX_COUNT; i++) {
        const char *why = "";
        if (!st->available[i])                     why = "unavailable";
        else if (!st->route_ok)                    why = "route_unsupported";
        else if (!fx_supports_rate(i, st->in_rate)) why = "unsupported_format";

        int usable = !why[0];
        out->active[i] = usable && s->enabled[i];
        out->state[i] = !s->enabled[i] ? "off" : usable ? "active" : "bypassed";
        out->reason[i] = s->enabled[i] ? why : "";
        /* An effect that changes the output rate cannot be switched on in a
         * running session, so it is only possible when it is active already. */
        out->possible[i] = usable && (fx_info[i].ratio == 1 || out->active[i]);
        if (out->possible[i]) out->block = block_frames(st->in_rate);
        if (out->active[i]) {
            out->ratio *= fx_info[i].ratio;
            out->headroom_db += fx_info[i].headroom_db;
        }
    }
}
