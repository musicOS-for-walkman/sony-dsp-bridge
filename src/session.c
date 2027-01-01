// SPDX-License-Identifier: MIT
/* session.c - the audio thread.
 *
 * It waits for a block, runs the active effects and answers.  Nothing in the
 * block path allocates, reads a file or talks to the control thread; new
 * settings are handed over through a short copy under `mu`.
 */
#include "session.h"

#include <wire/dsp_proto.h>
#include <wire/dsp_shm.h>

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_SAMPLES (MUSICOS_DSP_MAX_FRAMES * 2u)

typedef struct {
    int on[FX_COUNT];
    int choice[FX_COUNT];
} Mix;

struct Session {
    SessionSpec spec;
    uint32_t ratio, block;
    int data_fd;
    DspShmRegion shm;
    pthread_t thread;

    void *fx[FX_COUNT];             /* opened effects, NULL if not possible */
    float gain[FX_COUNT];

    pthread_mutex_t mu;             /* guards the next three */
    Mix wanted;
    int changed, reset_wanted;

    Mix now;                        /* audio thread only from here on */
    float buf_a[MAX_SAMPLES], buf_b[MAX_SAMPLES], scaled[MAX_SAMPLES];
};

static void reset_effects(Session *s) {
    for (int i = 0; i < FX_COUNT; i++)
        if (s->fx[i]) fx_backend(i)->reset(s->fx[i]);
}

/* Runs one effect from `in` to `out`.  When it was just switched on or off,
 * the block fades between the unprocessed and the processed sound. */
static int run_effect(Session *s, int i, const float *in, float *out,
                      uint32_t frames, int was_on, int is_on) {
    uint32_t out_frames = frames * fx_info[i].ratio;
    for (uint32_t k = 0; k < frames * 2; k++) s->scaled[k] = in[k] * s->gain[i];
    if (fx_backend(i)->process(s->fx[i], s->scaled, out, frames) != 0) return -1;
    if (was_on != is_on && fx_info[i].ratio == 1) {
        for (uint32_t f = 0; f < out_frames; f++) {
            float w = (float)(f + 1) / (float)out_frames;
            if (!is_on) w = 1.0f - w;
            for (int c = 0; c < 2; c++)
                out[2 * f + c] = out[2 * f + c] * w + in[2 * f + c] * (1.0f - w);
        }
    }
    return 0;
}

static int process_block(Session *s, const DspBlockReq *req, DspBlockRsp *rsp) {
    uint32_t frames = req->frames;
    if (req->session_id != s->spec.id || frames == 0 ||
        frames > s->spec.max_frames / s->ratio || (s->block && frames != s->block))
        return -EINVAL;
    const int32_t *in = dsp_shm_in_buf(&s->shm);
    int32_t *out = dsp_shm_out_buf(&s->shm);

    Mix before = s->now;
    pthread_mutex_lock(&s->mu);
    int reset = s->reset_wanted || (req->flags & DSP_BLOCK_FLAG_RESET);
    s->reset_wanted = 0;
    if (s->changed) { s->now = s->wanted; s->changed = 0; }
    pthread_mutex_unlock(&s->mu);

    for (int i = 0; i < FX_COUNT; i++) {
        if (!s->fx[i]) continue;
        if (s->now.choice[i] != before.choice[i])
            fx_backend(i)->select(s->fx[i], s->now.choice[i]);
        /* Do not replay what it remembered from before it was switched off. */
        if (s->now.on[i] && !before.on[i]) fx_backend(i)->reset(s->fx[i]);
    }
    if (reset) {
        reset_effects(s);
        before = s->now;            /* after a jump there is nothing to fade */
    }

    int any = 0;
    for (int i = 0; i < FX_COUNT; i++) any |= s->now.on[i] || before.on[i];
    rsp->out_frames = frames * s->ratio;
    if (!any) {
        memcpy(out, in, (size_t)frames * 2 * sizeof(*out));     /* bit-exact */
        rsp->flags |= DSP_RSP_FLAG_BYPASSED;
        return 0;
    }

    float *src = s->buf_a, *dst = s->buf_b;
    for (uint32_t k = 0; k < frames * 2; k++) src[k] = (float)in[k] / 2147483648.0f;
    for (int i = 0; i < FX_COUNT; i++) {
        if (!s->now.on[i] && !before.on[i]) continue;
        if (run_effect(s, i, src, dst, frames, before.on[i], s->now.on[i]) != 0) return -EIO;
        frames *= fx_info[i].ratio;
        float *t = src; src = dst; dst = t;
    }
    /* A bypass request still runs the effects, so that they stay in step, but
     * at the original rate it returns the untouched input. */
    if ((req->flags & DSP_BLOCK_FLAG_BYPASS) && s->ratio == 1) {
        memcpy(out, in, (size_t)frames * 2 * sizeof(*out));
        rsp->flags |= DSP_RSP_FLAG_BYPASSED;
        return 0;
    }
    int clipped = 0;
    dsp_pcm_wire_to_s32(src, out, frames, 2, DSP_FMT_F32_LE, &clipped);
    if (clipped) rsp->flags |= DSP_RSP_FLAG_CLIPPED;
    return 0;
}

static uint32_t latency_of(const Session *s, const int *on) {
    uint32_t total = 0;
    for (int i = 0; i < FX_COUNT; i++)
        if (on[i] && s->fx[i]) total += fx_backend(i)->latency(s->fx[i]);
    return total;
}

static void *audio_main(void *arg) {
    Session *s = arg;
    for (;;) {
        DspBlockReq req;
        /* Ends when musicOS closes its side or session_close() shuts ours. */
        if (dsp_doorbell_recv_req(s->data_fd, &req, -1) != 0) break;
        DspBlockRsp rsp;
        memset(&rsp, 0, sizeof(rsp));
        rsp.session_id = req.session_id;
        rsp.seq = req.seq;
        rsp.status = process_block(s, &req, &rsp);
        if (rsp.status != 0) rsp.out_frames = 0;
        rsp.latency_frames = latency_of(s, s->now.on);
        if (dsp_doorbell_send_rsp(s->data_fd, &rsp) != 0) break;
    }
    return NULL;
}

static void mix_from(Mix *m, const Session *s, const Plan *plan, const Settings *set) {
    for (int i = 0; i < FX_COUNT; i++) {
        m->on[i] = plan->active[i] && s->fx[i];
        m->choice[i] = set->choice[i];
    }
}

static void free_session(Session *s) {
    for (int i = 0; i < FX_COUNT; i++)
        if (s->fx[i]) fx_backend(i)->close(s->fx[i]);
    pthread_mutex_destroy(&s->mu);
    free(s);
}

Session *session_open(const SessionSpec *spec, const Plan *plan, const Settings *set,
                      int shm_fd, int data_fd, const char **error) {
    Session *s = calloc(1, sizeof(*s));
    if (!s) { *error = "out of memory"; return NULL; }
    s->spec = *spec;
    s->ratio = plan->ratio;
    s->block = plan->block;
    s->data_fd = data_fd;
    pthread_mutex_init(&s->mu, NULL);

    uint32_t rate = spec->in_rate;
    for (int i = 0; i < FX_COUNT; i++) {
        s->gain[i] = powf(10.0f, fx_info[i].headroom_db / 20.0f);
        if (!plan->possible[i]) continue;
        s->fx[i] = fx_backend(i)->open(rate, block_frames(rate), set->choice[i]);
        if (!s->fx[i]) { *error = "effect failed to start"; free_session(s); return NULL; }
        if (plan->active[i]) rate *= fx_info[i].ratio;
    }
    mix_from(&s->now, s, plan, set);
    s->wanted = s->now;

    if (dsp_shm_map_fd(shm_fd, MUSICOS_DSP_SHM_TOTAL_BYTES, &s->shm) != 0) {
        *error = "bad shared memory";
        free_session(s);
        return NULL;
    }
    const MusicosDspShmHeader *h = dsp_shm_header(&s->shm);
    int match = h->session_id == spec->id && h->format == DSP_FMT_S32_LE &&
                h->in_rate == spec->in_rate && h->out_rate == spec->out_rate &&
                h->channels == 2 && h->max_frames == spec->max_frames;
    if (!match || pthread_create(&s->thread, NULL, audio_main, s) != 0) {
        *error = match ? "no audio thread" : "shared memory does not match the session";
        s->shm.fd = -1;             /* the caller keeps the descriptor */
        dsp_shm_unmap(&s->shm);
        free_session(s);
        return NULL;
    }
    return s;
}

void session_apply(Session *s, const Plan *plan, const Settings *set) {
    Mix m;
    mix_from(&m, s, plan, set);
    pthread_mutex_lock(&s->mu);
    s->wanted = m;
    s->changed = 1;
    pthread_mutex_unlock(&s->mu);
}

void session_reset(Session *s) {
    pthread_mutex_lock(&s->mu);
    s->reset_wanted = 1;
    pthread_mutex_unlock(&s->mu);
}

uint32_t session_latency(const Session *s, const Plan *plan) { return latency_of(s, plan->active); }
uint32_t session_ratio(const Session *s) { return s->ratio; }
uint32_t session_id(const Session *s) { return s->spec.id; }

void session_close(Session *s) {
    if (!s) return;
    shutdown(s->data_fd, SHUT_RDWR);
    pthread_join(s->thread, NULL);
    close(s->data_fd);
    dsp_shm_unmap(&s->shm);
    free_session(s);
}
