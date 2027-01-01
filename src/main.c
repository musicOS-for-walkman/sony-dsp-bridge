// SPDX-License-Identifier: MIT
/* main.c - the control side of the bridge: musicOS DSP Provider Protocol v1.
 *
 *   stock-dsp --ctrl-sock PATH
 *
 * musicOS starts this program, and it exits when the socket closes.
 */
#include "effect.h"
#include "plan.h"
#include "session.h"

#include <wire/dsp_proto.h>
#include <wire/dsp_shm.h>
#include <wire/json.h>

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#ifndef BRIDGE_VERSION
#define BRIDGE_VERSION "0.0.0-dev"
#endif
#define PROVIDER_ID   "stock-dsp"
#define PROVIDER_NAME "Stock DSP Bridge (unofficial)"

static const uint32_t all_rates[] = { 44100, 48000, 88200, 96000, 176400, 192000 };
#define RATE_COUNT (sizeof(all_rates) / sizeof(all_rates[0]))

typedef struct {
    Settings settings;          /* what the user wants */
    int available[FX_COUNT];
    Session *session;
    Stream stream;              /* of the open session */
    Plan plan;                  /* what the open session is running */
    int quit;
} Bridge;

/* ---- replies ------------------------------------------------------------ */

static char g_line[DSP_CTRL_MAX_LINE], g_reply[16384];

static void reply_begin(JsonWriter *w, long long id, int ok) {
    json_init(w, g_reply, sizeof(g_reply));
    json_obj_open(w, NULL);
    json_int(w, "id", id);
    json_bool(w, "ok", ok);
}

static int reply_send(JsonWriter *w, int fd) {
    json_obj_close(w);
    const char *doc = json_done(w);
    return doc ? dsp_ctrl_send_line(fd, doc, strlen(doc), NULL, 0, DSP_CTRL_TIMEOUT_MS) : -1;
}

static int reply_ok(int fd, long long id) {
    JsonWriter w;
    reply_begin(&w, id, 1);
    return reply_send(&w, fd);
}

static int reply_error(int fd, long long id, const char *why) {
    JsonWriter w;
    reply_begin(&w, id, 0);
    json_str(&w, "error", why);
    return reply_send(&w, fd);
}

static void write_states(JsonWriter *w, const Plan *p) {
    json_arr_open(w, "effect_states");
    for (int i = 0; i < FX_COUNT; i++) {
        json_obj_open(w, NULL);
        json_str(w, "id", fx_info[i].id);
        json_str(w, "effective_state", p->state[i]);
        json_str(w, "bypass_reason", p->reason[i]);
        json_obj_close(w);
    }
    json_arr_close(w);
}

static void write_rates(JsonWriter *w, const char *key, const uint32_t *r, size_t n) {
    json_arr_open(w, key);
    for (size_t i = 0; i < n && r[i]; i++) json_int(w, NULL, r[i]);
    json_arr_close(w);
}

static void write_effect(JsonWriter *w, int i, int available) {
    const EffectInfo *e = &fx_info[i];
    char key[16];
    json_obj_open(w, NULL);
    json_str(w, "id", e->id);
    json_str(w, "title", e->title);
    json_str(w, "description", e->description);
    json_bool(w, "default_enabled", 0);
    write_rates(w, "supported_sample_rates", e->rates, FX_MAX_RATES);
    json_arr_open(w, "supported_routes");
    json_str(w, NULL, "wired");
    json_str(w, NULL, "sim");
    json_arr_close(w);
    /* musicOS opens the output at the rate promised here, so an effect that
     * cannot run must not promise a higher one. */
    int raises = available && e->ratio > 1;
    json_bool(w, "changes_output_rate", raises);
    json_obj_open(w, "rate_ratios");
    for (int r = 0; raises && r < FX_MAX_RATES && e->rates[r]; r++) {
        snprintf(key, sizeof(key), "%u", e->rates[r]);
        json_int(w, key, e->ratio);
    }
    json_obj_close(w);
    json_num(w, "headroom_db", e->headroom_db);
    json_bool(w, "host_apply_headroom", 0);
    json_arr_open(w, "params");
    json_obj_open(w, NULL);
    json_str(w, "key", e->param_key);
    json_str(w, "title", e->param_title);
    json_str(w, "type", "enum");
    json_str(w, "default", e->values[e->default_choice]);
    json_arr_open(w, "values");
    for (int c = 0; c < e->choices; c++) json_str(w, NULL, e->values[c]);
    json_arr_close(w);
    json_arr_open(w, "labels");
    for (int c = 0; c < e->choices; c++) json_str(w, NULL, e->labels[c]);
    json_arr_close(w);
    json_obj_close(w);
    json_arr_close(w);
    json_obj_close(w);
}

/* ---- requests ----------------------------------------------------------- */

static int on_hello(Bridge *b, int fd, long long id, const JsonVal *params) {
    if (json_int_or(json_get(params, "protocol_version"), 0) != DSP_PROTO_VERSION)
        return reply_error(fd, id, "unsupported protocol version");
    JsonWriter w;
    char key[16];
    reply_begin(&w, id, 1);
    json_int(&w, "protocol_version", DSP_PROTO_VERSION);
    json_str(&w, "provider_id", PROVIDER_ID);
    json_str(&w, "name", PROVIDER_NAME);
    json_str(&w, "version", BRIDGE_VERSION);
    json_str(&w, "vendor", "musicOS contributors");
    json_obj_open(&w, "capabilities");
    json_arr_open(&w, "formats");
    json_str(&w, NULL, "s32le");
    json_arr_close(&w);
    write_rates(&w, "sample_rates", all_rates, RATE_COUNT);
    json_arr_open(&w, "channels");
    json_int(&w, NULL, 2);
    json_arr_close(&w);
    json_str(&w, "block_mode", "fixed");
    json_int(&w, "min_block_frames", 512);
    json_int(&w, "max_block_frames", 2048);
    json_int(&w, "preferred_block_frames", 512);
    json_obj_open(&w, "block_frames_by_rate");
    for (size_t i = 0; i < RATE_COUNT; i++) {
        snprintf(key, sizeof(key), "%u", all_rates[i]);
        json_int(&w, key, block_frames(all_rates[i]));
    }
    json_obj_close(&w);
    json_bool(&w, "supports_drain", 0);
    json_bool(&w, "realtime_safe_params", 1);
    json_obj_close(&w);
    json_arr_open(&w, "effects");
    for (int i = 0; i < FX_COUNT; i++) write_effect(&w, i, b->available[i]);
    json_arr_close(&w);
    return reply_send(&w, fd);
}

/* Reads "effects" into *s.  Unknown effects and keys are ignored, so a newer
 * saved configuration does no harm; a wrong value for a known key is an error. */
static int read_settings(const JsonVal *params, Settings *s) {
    const JsonVal *arr = json_get(params, "effects");
    if (!arr) return 0;
    if (arr->type != JSON_ARR) return -1;
    for (const JsonVal *e = arr->child; e; e = e->next) {
        char text[48];
        int i = 0;
        if (!json_str_to(json_get(e, "id"), text, sizeof(text))) return -1;
        while (i < FX_COUNT && strcmp(fx_info[i].id, text) != 0) i++;
        if (i == FX_COUNT) continue;
        const JsonVal *on = json_get(e, "enabled");
        if (on) {
            if (on->type != JSON_BOOL) return -1;
            s->enabled[i] = on->bval != 0;
        }
        const JsonVal *v = json_get(json_get(e, "params"), fx_info[i].param_key);
        if (!v) continue;
        int c = 0;
        if (!json_str_to(v, text, sizeof(text))) return -1;
        while (c < fx_info[i].choices && strcmp(fx_info[i].values[c], text) != 0) c++;
        if (c == fx_info[i].choices) return -1;
        s->choice[i] = c;
    }
    return 0;
}

static void end_session(Bridge *b) {
    session_close(b->session);
    b->session = NULL;
}

static int on_session_open(Bridge *b, int fd, long long id, const JsonVal *params,
                           int *fds, size_t nfds) {
    if (nfds != 2) return reply_error(fd, id, "expected two descriptors");
    long long sid = json_int_or(json_get(params, "session_id"), 0);
    long long in_rate = json_int_or(json_get(params, "in_rate"), 0);
    long long expected = json_int_or(json_get(params, "expected_out_rate"), 0);
    long long max_frames = json_int_or(json_get(params, "max_block_frames"), 0);
    char format[16] = "", route[16] = "";
    (void)json_str_to(json_get(params, "format"), format, sizeof(format));
    (void)json_str_to(json_get(params, "route"), route, sizeof(route));
    Settings set = b->settings;
    if (sid <= 0 || sid > UINT32_MAX) return reply_error(fd, id, "bad session id");
    if (strcmp(format, "s32le") != 0) return reply_error(fd, id, "unsupported format");
    if (json_int_or(json_get(params, "channels"), 0) != 2)
        return reply_error(fd, id, "unsupported channel count");
    if (in_rate < 8000 || in_rate > 192000 ||
        max_frames < 1 || max_frames > MUSICOS_DSP_MAX_FRAMES)
        return reply_error(fd, id, "bad stream parameters");
    if (read_settings(params, &set) != 0) return reply_error(fd, id, "bad effect settings");

    Stream st = { .in_rate = (uint32_t)in_rate,
                  .route_ok = !strcmp(route, "wired") || !strcmp(route, "sim") };
    memcpy(st.available, b->available, sizeof(st.available));
    Plan plan;
    plan_make(&st, &set, &plan);
    SessionSpec spec = { (uint32_t)sid, st.in_rate, st.in_rate * plan.ratio, (uint32_t)max_frames };
    if (expected != (long long)spec.out_rate) return reply_error(fd, id, "output rate mismatch");
    if (dsp_spec_validate(spec.in_rate, spec.out_rate, 2, DSP_FMT_S32_LE,
                          plan.block, spec.max_frames) != 0)
        return reply_error(fd, id, "stream not possible");

    end_session(b);
    const char *why = "";
    b->session = session_open(&spec, &plan, &set, fds[0], fds[1], &why);
    if (!b->session) return reply_error(fd, id, why);
    fds[0] = fds[1] = -1;           /* owned by the session now */
    b->settings = set;
    b->stream = st;
    b->plan = plan;

    JsonWriter w;
    reply_begin(&w, id, 1);
    json_int(&w, "out_rate", spec.out_rate);
    json_int(&w, "rate_ratio", plan.ratio);
    json_str(&w, "out_format", "s32le");
    json_int(&w, "out_channels", 2);
    json_int(&w, "fixed_block_frames", plan.block);
    json_int(&w, "latency_frames", session_latency(b->session, &plan));
    json_num(&w, "headroom_db", plan.headroom_db);
    write_states(&w, &plan);
    return reply_send(&w, fd);
}

static int on_set_config(Bridge *b, int fd, long long id, const JsonVal *params) {
    Settings set = b->settings;
    if (read_settings(params, &set) != 0) return reply_error(fd, id, "bad effect settings");
    b->settings = set;

    int reopen = 0;
    Plan next;
    if (b->session) {
        plan_make(&b->stream, &set, &next);
        /* The output rate of a running session is fixed.  Keep it running as
         * it is; musicOS opens a new one with the new settings. */
        reopen = next.ratio != session_ratio(b->session);
        if (!reopen) {
            session_apply(b->session, &next, &set);
            b->plan = next;
        }
    } else {
        Stream idle = { .in_rate = 44100, .route_ok = 1 };
        memcpy(idle.available, b->available, sizeof(idle.available));
        plan_make(&idle, &set, &b->plan);
    }

    JsonWriter w;
    reply_begin(&w, id, 1);
    json_int(&w, "param_gen", json_int_or(json_get(params, "param_gen"), 0));
    json_bool(&w, "needs_reopen", reopen);
    if (reopen) {
        json_int(&w, "next_out_rate", b->stream.in_rate * next.ratio);
        json_int(&w, "next_fixed_block_frames", next.block);
    }
    json_int(&w, "latency_frames", b->session ? session_latency(b->session, &b->plan) : 0);
    json_num(&w, "headroom_db", b->plan.headroom_db);
    write_states(&w, &b->plan);
    return reply_send(&w, fd);
}

static int handle(Bridge *b, int fd, const char *line, size_t len, int *fds, size_t nfds) {
    static JsonVal arena[512];
    const JsonVal *root = json_parse(line, len, arena, sizeof(arena) / sizeof(arena[0]));
    char method[40] = "";
    if (!root || root->type != JSON_OBJ) return reply_error(fd, 0, "not a JSON object");
    long long id = json_int_or(json_get(root, "id"), 0);
    const JsonVal *params = json_get(root, "params");
    (void)json_str_to(json_get(root, "method"), method, sizeof(method));
    long long sid = json_int_or(json_get(params, "session_id"), 0);
    int ours = b->session && sid == (long long)session_id(b->session);

    if (!strcmp(method, "dsp.hello")) return on_hello(b, fd, id, params);
    if (!strcmp(method, "dsp.session_open")) return on_session_open(b, fd, id, params, fds, nfds);
    if (!strcmp(method, "dsp.set_config")) return on_set_config(b, fd, id, params);
    if (!strcmp(method, "dsp.ping")) return reply_ok(fd, id);
    if (!strcmp(method, "dsp.session_reset")) {
        if (!ours) return reply_error(fd, id, "no such session");
        session_reset(b->session);
        return reply_ok(fd, id);
    }
    if (!strcmp(method, "dsp.session_close")) {
        if (ours) end_session(b);   /* closing twice is harmless */
        return reply_ok(fd, id);
    }
    if (!strcmp(method, "dsp.shutdown")) {
        b->quit = 1;
        return reply_ok(fd, id);
    }
    return reply_error(fd, id, "unknown method");
}

static int connect_to(const char *path) {
    struct sockaddr_un sa = { .sun_family = AF_UNIX };
    if (strlen(path) >= sizeof(sa.sun_path)) return -1;
    strcpy(sa.sun_path, path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(fd);
        fd = -1;
    }
    return fd;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        puts(PROVIDER_ID " " BRIDGE_VERSION);
        return 0;
    }
    if (argc != 3 || strcmp(argv[1], "--ctrl-sock") != 0) {
        fprintf(stderr, "usage: %s --ctrl-sock PATH\n", argv[0]);
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);

    static Bridge b;
    settings_defaults(&b.settings);
    /* Before connecting: musicOS waits 4 s for the connection, but only 1 s
     * for the answer to dsp.hello. */
    for (int i = 0; i < FX_COUNT; i++) {
        b.available[i] = fx_backend(i)->load() == 0;
    }

    int fd = connect_to(argv[2]);
    if (fd < 0) return 1;
    static DspCtrlConn conn;
    dsp_ctrl_init(&conn, fd);
    while (!b.quit) {
        int fds[DSP_CTRL_MAX_FDS];
        size_t nfds = 0;
        int n = dsp_ctrl_recv_line(&conn, g_line, sizeof(g_line), fds, DSP_CTRL_MAX_FDS, &nfds, -1);
        if (n < 0) break;
        int rc = handle(&b, fd, g_line, (size_t)n, fds, nfds);
        for (size_t i = 0; i < nfds; i++) if (fds[i] >= 0) close(fds[i]);
        if (rc != 0) break;
    }
    end_session(&b);
    dsp_ctrl_close_pending_fds(&conn);
    close(fd);
    return b.quit ? 0 : 1;
}
