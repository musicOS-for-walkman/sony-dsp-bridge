// SPDX-License-Identifier: MIT
/* effect_run.c - runs one effect on a raw float stereo file, without musicOS.
 *
 *   effect_run dsee|vinyl CHOICE RATE IN OUT [REPEATS [SWITCH_BLOCK CHOICE reset|keep]]
 */
#include "effect.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double ms(clockid_t c) {
    struct timespec t;
    clock_gettime(c, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

int main(int argc, char **argv) {
    if (argc < 6) return 2;
    int which = !strcmp(argv[1], "vinyl") ? FX_VINYL : FX_DSEE_HX;
    uint32_t rate = (uint32_t)atoi(argv[3]), frames = block_frames(rate), ratio = fx_info[which].ratio;
    int repeats = argc > 6 ? atoi(argv[6]) : 1;
    long at = argc > 9 ? atol(argv[7]) : -1;
    const EffectBackend *fx = fx_backend(which);
    double t0 = ms(CLOCK_MONOTONIC);
    if (fx->load() != 0) { puts("unavailable"); return 3; }
    double t1 = ms(CLOCK_MONOTONIC);
    void *s = fx->open(rate, frames, atoi(argv[2]));
    if (!s) { puts("open failed"); return 4; }
    static float in[4096], out[4096];
    FILE *f = fopen(argv[4], "rb"), *o = fopen(argv[5], "wb");
    if (!f || !o) return 5;
    double cpu = 0, worst = 0, switch_ms = 0;
    long n = 0;
    while (repeats > 0) {
        size_t got = fread(in, 8, frames, f);
        if (!got) { rewind(f); repeats--; continue; }
        memset(in + got * 2, 0, (frames - got) * 8);
        if (n == at) {
            double a = ms(CLOCK_THREAD_CPUTIME_ID);
            fx->select(s, atoi(argv[8]));
            if (!strcmp(argv[9], "reset")) fx->reset(s);
            switch_ms = ms(CLOCK_THREAD_CPUTIME_ID) - a;
        }
        double a = ms(CLOCK_THREAD_CPUTIME_ID);
        if (fx->process(s, in, out, frames) != 0) { puts("process failed"); return 6; }
        a = ms(CLOCK_THREAD_CPUTIME_ID) - a;
        cpu += a;
        if (n++ && a > worst) worst = a;
        fwrite(out, 8, got * ratio, o);
    }
    fclose(o);
    printf("load %.0f ms, latency %u, %ld blocks, %.1f%% of a core, worst %.2f ms, switch %.2f ms\n",
           t1 - t0, fx->latency(s), n, 100.0 * cpu * rate / 1000.0 / (double)(n * frames), worst, switch_ms);
    fx->close(s);
    return 0;
}
