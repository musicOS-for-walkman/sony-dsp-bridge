// SPDX-License-Identifier: MIT
/* stock_lib.c - loads the original firmware's sound library and runs its effects. */
#include "stock_lib.h"

#include "sha256.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Tests replace these three. */
#ifndef STOCK_LIB_PATH
#define STOCK_LIB_PATH "/system/vendor/sony/lib/libSoundServiceFw.so"
#endif
#ifndef STOCK_PARAM_DIR
#define STOCK_PARAM_DIR "/system/vendor/sony/etc/effector_params"
#endif
/* The structures in this program match these builds of the library.  With any
 * other build they could crash it or produce loud noise, so add a build only
 * after testing it. */
#ifndef STOCK_LIB_SHA256
#define STOCK_LIB_SHA256 \
    "0ad23b67b38b6766c846485d3783650405ab87c6704a1af2951dc04d707d6bfc",  /* NW-ZX300A 2.02 */ \
    "6cfb1d17860f7657fc5e19ddf41b03f98b33b16d230e0d15e591ade15e021d83"   /* NW-WM1A / NW-WM1Z 3.02 */
#endif

/* Some functions write past the size they are given.  The original program has
 * other buffers behind it; here there is unused memory. */
#define SLACK (128u * 1024u)

static void *lib;

_Static_assert(sizeof(void *) != 4 || sizeof(StockIo) == 100, "block layout");

int stock_lib_load(void) {
    static const char *const known[] = { STOCK_LIB_SHA256 };
    static int tried;
    if (tried) return lib ? 0 : -1;
    tried = 1;
    char hash[65];
    if (sha256_file(STOCK_LIB_PATH, hash) != 0) {
        fprintf(stderr, "stock-dsp: no stock sound library\n");
        return -1;
    }
    for (size_t i = 0; i < sizeof(known) / sizeof(*known); i++) {
        if (strcmp(hash, known[i]) != 0) continue;
        lib = dlopen(STOCK_LIB_PATH, RTLD_NOW | RTLD_LOCAL);
        if (!lib) fprintf(stderr, "stock-dsp: %s\n", dlerror());
        return lib ? 0 : -1;
    }
    fprintf(stderr, "stock-dsp: untested library build %s\n", hash);
    return -1;
}

int stock_symbol(const char *name, void *fn) {
    void *p = lib ? dlsym(lib, name) : NULL;
    memcpy(fn, &p, sizeof(p));
    return p ? 0 : -1;
}

int stock_functions(const char *suffix, StockFns *fns) {
    static const char *const verb[] = { "Init", "SetParam", "Reset", "Execute", "Finalize" };
    void *const slot[] = { &fns->init, &fns->set_param, &fns->reset, &fns->execute, &fns->finalize };
    for (int i = 0; i < 5; i++) {
        char name[64];
        snprintf(name, sizeof(name), "Effect%s%s", verb[i], suffix);
        if (stock_symbol(name, slot[i]) != 0) return -1;
    }
    return 0;
}

void stock_param_path(const char *name, char *path, size_t cap) {
    snprintf(path, cap, "%s/%s", STOCK_PARAM_DIR, name);
}

int stock_read_param(const char *name, void *dst, size_t size) {
    char path[256];
    stock_param_path(name, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t got = fread(dst, 1, size, f);
    fclose(f);
    return got == size ? 0 : -1;
}

static void *zalloc(size_t size) {
    void *p = NULL;
    if (posix_memalign(&p, 64, size + SLACK) != 0) return NULL;
    return memset(p, 0, size + SLACK);
}

int stock_effect_open(StockEffect *e, const StockFns *fns, uint16_t id, uint32_t work,
                      uint32_t scratch, uint32_t rate, uint32_t frames, uint32_t ratio) {
    e->fns = fns;
    e->rate = rate;
    e->frames = frames;
    e->ratio = ratio;
    e->handle = zalloc(sizeof(*e->handle));
    e->work = zalloc(work);
    e->scratch = zalloc(scratch);
    e->in = zalloc((size_t)frames * 2 * sizeof(float));
    e->out = zalloc((size_t)frames * ratio * 2 * sizeof(float));
    if (!e->handle || !e->work || !e->scratch || !e->in || !e->out) return -1;
    e->handle->id = id;
    return stock_failed(fns->init(e->handle, e->work, work, e->scratch, scratch)) ? -1 : 0;
}

void stock_effect_close(StockEffect *e) {
    if (e->handle && e->handle->work) e->fns->finalize(e->handle);
    free(e->handle);
    free(e->work);
    free(e->scratch);
    free(e->in);
    free(e->out);
}

int stock_effect_process(StockEffect *e, const float *in, float *out, uint32_t frames) {
    if (e->broken || frames != e->frames) return -1;
    memcpy(e->in, in, (size_t)frames * 2 * sizeof(float));
    StockIo io;
    memset(&io, 0, sizeof(io));
    io.in[0] = e->in;
    io.out[0] = e->out;
    io.channels = 2;
    io.in_stride = (uint16_t)(frames * 4);
    io.frames = (uint16_t)frames;
    io.in_bits = io.out_bits = 32;
    io.out_format = 1;              /* 32-bit float */
    io.interleaved = 1;
    io.rate = e->rate;
    if (stock_failed(e->fns->execute(e->handle, &io))) return -1;
    memcpy(out, e->out, (size_t)frames * e->ratio * 2 * sizeof(float));
    return 0;
}
