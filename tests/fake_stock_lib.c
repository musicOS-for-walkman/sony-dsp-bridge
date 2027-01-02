// SPDX-License-Identifier: MIT
/* fake_stock_lib.c - a stand-in for the player's sound library.
 *
 * It has the functions the bridge calls, checks what it is given, and returns
 * sound a test can predict.  It contains nothing of the original.
 *
 * "DSX" repeats each sample four times and multiplies by 1 - mode/10.
 * "RealVinyl" multiplies by 1 - (type - 1)/10, and for type 4 by 4 more to
 * force clipping.  The first sample after a reset is 0.5, so tests can see it.
 * FAKE_FAIL_AFTER=<blocks> makes processing fail.
 */
#include "stock_lib.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BAD 30
#define CHECK(c) do { if (!(c)) return BAD; } while (0)

typedef struct { uint32_t ratio; float gain; int ready, fresh, blocks; int32_t rate; } Fake;
typedef struct { size_t capacity, size; char *text; } LibcxxString;

static int init(StockHandle *h, void *work, uint32_t size, void *scratch, uint32_t scratch_size,
                uint32_t want, uint32_t want_scratch, uint32_t ratio) {
    CHECK(work && scratch && size == want && scratch_size == want_scratch);
    CHECK(((uintptr_t)work & 63) == 0);
    memset((char *)work + size, 0x55, 4096);        /* the original does this too */
    h->work = work;
    h->scratch = scratch;
    ((Fake *)work)->ratio = ratio;
    return 0;
}

static int reset(StockHandle *h) {
    Fake *f = h->work;
    CHECK(f->ready);
    f->fresh = 1;
    return 0;
}

static int execute(StockHandle *h, const StockIo *io) {
    Fake *f = h->work;
    uint32_t want = io->rate <= 48000 ? 512 : io->rate <= 96000 ? 1024 : 2048;
    CHECK(f->ready && io->frames == want && io->in_stride == want * 4 && io->channels == 2);
    CHECK(io->in_bits == 32 && io->out_bits == 32 && io->in_format == 0 && io->out_format == 1);
    CHECK(io->interleaved == 1 && (f->rate == 0 || f->rate == (int32_t)io->rate));
    const char *fail = getenv("FAKE_FAIL_AFTER");
    CHECK(!fail || ++f->blocks <= atoi(fail));
    const float *in = io->in[0];
    float *out = io->out[0];
    for (uint32_t i = 0; i < want; i++)
        for (uint32_t r = 0; r < f->ratio; r++)
            for (uint32_t c = 0; c < 2; c++)
                out[(i * f->ratio + r) * 2 + c] = in[i * 2 + c] * f->gain;
    if (f->fresh) { out[0] = 0.5f; f->fresh = 0; }
    return 0x10000;                                 /* success: only the low half counts */
}

static int finalize(StockHandle *h) { memset(h->work, 0, sizeof(Fake)); return 0; }

int EffectInitDSX(StockHandle *h, void *w, uint32_t n, void *s, uint32_t m);
int EffectInitDSX(StockHandle *h, void *w, uint32_t n, void *s, uint32_t m) {
    CHECK(h->id == 6000);
    return init(h, w, n, s, m, 0x56cc, 0x4000, 4);
}
int EffectSetParamDSX(StockHandle *h, const int32_t *p, uint32_t size, uint32_t apply);
int EffectSetParamDSX(StockHandle *h, const int32_t *p, uint32_t size, uint32_t apply) {
    int32_t tail[6] = { 11, 12, 13, 0, 14, getenv("FAKE_EXPECT_ICX1278") ? 16 : 15 };
    Fake *f = h->work;
    CHECK(size == 0x648 && apply == 1 && p[0] == 3 && p[1] == 2);
    CHECK((p[2] == 44100 || p[2] == 48000) && p[3] == p[2] * 4 && p[4] == 16 && p[5] == p[2]);
    CHECK(p[6] == -1 && p[7] == -1 && !memcmp(p + 8, tail, sizeof(tail)));
    int mode = ((const char *)(p + 18))[0] - '0';
    CHECK(mode >= 0 && mode <= 4);
    f->gain = 1.0f - (float)mode / 10.0f;
    f->rate = p[2];
    f->ready = f->fresh = 1;
    return 0;
}
int EffectResetDSX(StockHandle *h);
int EffectResetDSX(StockHandle *h) { return reset(h); }
int EffectExecuteDSX(StockHandle *h, StockIo *io);
int EffectExecuteDSX(StockHandle *h, StockIo *io) { return execute(h, io); }
int EffectFinalizeDSX(StockHandle *h);
int EffectFinalizeDSX(StockHandle *h) { return finalize(h); }
int EffectGetDelaySizeDSX(StockHandle *h, uint32_t frames);
int EffectGetDelaySizeDSX(StockHandle *h, uint32_t frames) { return h && frames == 512 ? 156 : 0; }

int EffectInitRealVinyl(StockHandle *h, void *w, uint32_t n, void *s, uint32_t m);
int EffectInitRealVinyl(StockHandle *h, void *w, uint32_t n, void *s, uint32_t m) {
    return init(h, w, n, s, m, 0xc340, 0x14010, 1);
}
int EffectSetParamRealVinyl(StockHandle *h, const int32_t *p, uint32_t size, uint32_t apply);
int EffectSetParamRealVinyl(StockHandle *h, const int32_t *p, uint32_t size, uint32_t apply) {
    Fake *f = h->work;
    CHECK(size == 0x1048 && apply == 1 && p[0] >= 1 && p[0] <= 4);
    f->gain = (1.0f - (float)(p[0] - 1) / 10.0f) * (p[0] == 4 ? 4.0f : 1.0f);
    f->ready = 1;
    return 0;
}
int EffectResetRealVinyl(StockHandle *h);
int EffectResetRealVinyl(StockHandle *h) { return reset(h); }
int EffectExecuteRealVinyl(StockHandle *h, StockIo *io);
int EffectExecuteRealVinyl(StockHandle *h, StockIo *io) { return execute(h, io); }
int EffectFinalizeRealVinyl(StockHandle *h);
int EffectFinalizeRealVinyl(StockHandle *h) { return finalize(h); }

void fake_construct(uint32_t *reader) __asm__("_ZN3pst8services5sound6mobile16VinylParamReaderC1Ev");
void fake_construct(uint32_t *reader) { reader[0] = 0x1234; }
int fake_read(uint32_t *reader, const LibcxxString *file, const LibcxxString *row, int32_t *param,
              const uint8_t *debug)
    __asm__("_ZN3pst8services5sound6mobile16VinylParamReader15LoadEffectParam"
            "ERKNSt3__112basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEE"
            "SC_R25ST_EFFECT_REALVINYL_PARAMRKb");
int fake_read(uint32_t *reader, const LibcxxString *file, const LibcxxString *row, int32_t *param,
              const uint8_t *debug) {
    CHECK(reader[0] == 0x1234 && *debug == 0 && (file->capacity & 1) && (row->capacity & 1));
    CHECK(file->size == strlen(file->text) && access(file->text, R_OK) == 0);
    CHECK(row->size == 1 && row->text[0] >= '1' && row->text[0] <= '4');
    param[0] = row->text[0] - '0';
    return 0;
}
