// SPDX-License-Identifier: MIT
/* host_test.c - plays the part of musicOS and checks the provider's answers.
 *
 *   host_test PROGRAM UNTESTED_LIBRARY_PROGRAM NO_LIBRARY_PROGRAM WM1Z_PROGRAM
 *
 * All four are the real bridge.  The first uses tests/fake_stock_lib.c in
 * place of the player's library.  The second finds that library but does not
 * know its checksum.  The third finds no library.  The fourth mimics a WM1Z
 * /etc/musicos-release to check ICX1278 tuning selection.
 *
 *   host_test --play PROGRAM RATE dsee|vinyl|both MODE TYPE INPUT OUTPUT [REPEATS [MODE2 TYPE2]]
 *
 * Streams a raw 32-bit integer stereo file through any build of the bridge,
 * such as the installed one on a player, and reports the time each block took.
 * MODE2 and TYPE2 are switched to halfway.
 */
#include <wire/dsp_proto.h>
#include <wire/dsp_shm.h>
#include <wire/json.h>

#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static const char *fake, *untested, *missing, *fake_wm1z;

/* ---- a minimal host ------------------------------------------------------ */

typedef struct {
    pid_t pid;
    int fd;
    DspCtrlConn conn;
    JsonVal nodes[1024];
    char text[65536];
    const JsonVal *reply;
    /* open session */
    DspShmRegion shm;
    int data;
    uint32_t sid, seq, ratio, fixed;
} Host;

static Host h;
static uint32_t next_sid = 1;

static void start(const char *program) {
    char path[64];
    struct sockaddr_un sa = { .sun_family = AF_UNIX };
    snprintf(path, sizeof(path), "/tmp/bridge-test-%d.sock", (int)getpid());
    strcpy(sa.sun_path, path);
    unlink(path);
    int l = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    CHECK(l >= 0 && bind(l, (struct sockaddr *)&sa, sizeof(sa)) == 0 && listen(l, 1) == 0);
    h.pid = fork();
    if (h.pid == 0) {
        struct rlimit rl = { 64, 64 };      /* as in musicosd */
        setrlimit(RLIMIT_NOFILE, &rl);
        execl(program, program, "--ctrl-sock", path, (char *)NULL);
        _exit(127);
    }
    h.fd = accept4(l, NULL, NULL, SOCK_CLOEXEC);
    CHECK(h.fd >= 0);
    close(l);
    unlink(path);
    dsp_ctrl_init(&h.conn, h.fd);
    h.data = -1;
    h.shm.fd = -1;
}

/* Sends one request and returns whether the answer says ok. */
static int call_fds(const char *json, const int *fds, size_t nfds) {
    CHECK(dsp_ctrl_send_line(h.fd, json, strlen(json), fds, nfds, 1000) == 0);
    int n = dsp_ctrl_recv_line(&h.conn, h.text, sizeof(h.text), NULL, 0, NULL, 1000);
    CHECK(n > 0);
    h.reply = json_parse(h.text, (size_t)n, h.nodes, 1024);
    CHECK(h.reply);
    const JsonVal *ok = json_get(h.reply, "ok");
    CHECK(ok && ok->type == JSON_BOOL);
    return ok->bval;
}
static int call(const char *json) { return call_fds(json, NULL, 0); }

static int is(const JsonVal *v, const char *want) {
    char s[80];
    return json_str_to(v, s, sizeof(s)) && !strcmp(s, want);
}
static long long num(const char *key) { return json_int_or(json_get(h.reply, key), -1); }

static const JsonVal *item(const char *list, int i) {
    const JsonVal *v = json_get(h.reply, list);
    CHECK(v && v->type == JSON_ARR);
    for (v = v->child; v && i > 0; i--) v = v->next;
    CHECK(v);
    return v;
}
static void state(int i, const char *want, const char *reason) {
    CHECK(is(json_get(item("effect_states", i), "effective_state"), want));
    CHECK(is(json_get(item("effect_states", i), "bypass_reason"), reason));
}

static const char *effects(int dsee, const char *mode, int vinyl, const char *type) {
    static char s[320];
    snprintf(s, sizeof(s), "\"effects\":[{\"id\":\"dsee_hx\",\"enabled\":%s,\"params\":{\"mode\":\"%s\"}},"
             "{\"id\":\"vinyl\",\"enabled\":%s,\"params\":{\"type\":\"%s\"}}]",
             dsee ? "true" : "false", mode, vinyl ? "true" : "false", type);
    return s;
}

static void drop_session(void) {
    if (h.data >= 0) close(h.data);
    dsp_shm_unmap(&h.shm);
    h.data = -1;
    h.shm.fd = -1;
}

static int open_as(uint32_t rate, uint32_t ratio, const char *format, const char *route, const char *fx) {
    char req[900];
    int sv[2];
    drop_session();
    h.sid = next_sid++;
    h.seq = 0;
    CHECK(dsp_shm_create_unlinked(h.sid, DSP_FMT_S32_LE, rate, rate * ratio, 2, 2048, &h.shm) == 0);
    CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sv) == 0);
    snprintf(req, sizeof(req), "{\"id\":2,\"method\":\"dsp.session_open\",\"params\":{\"session_id\":%u,"
             "\"format\":\"%s\",\"in_rate\":%u,\"expected_out_rate\":%u,\"channels\":2,\"route\":\"%s\","
             "\"max_block_frames\":2048,\"shm_bytes\":65600,%s}}", h.sid, format, rate, rate * ratio, route, fx);
    int fds[2] = { h.shm.fd, sv[1] };
    int ok = call_fds(req, fds, 2);
    close(sv[1]);
    h.data = sv[0];
    if (!ok) { drop_session(); return 0; }
    CHECK(num("out_rate") == rate * ratio && num("rate_ratio") == ratio && num("out_channels") == 2);
    CHECK(is(json_get(h.reply, "out_format"), "s32le"));
    h.ratio = ratio;
    h.fixed = (uint32_t)num("fixed_block_frames");
    return 1;
}
static int open_session(uint32_t rate, uint32_t ratio, const char *fx) {
    return open_as(rate, ratio, "s32le", "wired", fx);
}

static int set_config(const char *fx) {
    char req[600];
    snprintf(req, sizeof(req), "{\"id\":3,\"method\":\"dsp.set_config\",\"params\":{\"param_gen\":7,%s}}", fx);
    return call(req);
}

static int simple(const char *method, uint32_t sid) {
    char req[160];
    snprintf(req, sizeof(req), "{\"id\":4,\"method\":\"%s\",\"params\":{\"session_id\":%u}}", method, sid);
    return call(req);
}

/* Runs one block and returns the response; the input stays in shared memory. */
static DspBlockRsp block(uint32_t frames, uint32_t flags) {
    DspBlockReq q = { h.sid, ++h.seq, frames, flags, 1 };
    DspBlockRsp r;
    CHECK(dsp_doorbell_send_req(h.data, &q) == 0);
    CHECK(dsp_doorbell_recv_rsp(h.data, &r, 1000) == 0);
    CHECK(r.session_id == h.sid && r.seq == h.seq);
    if (r.status == 0) CHECK(dsp_rsp_validate(&q, &r, h.ratio, 2048) == 0);
    return r;
}
static int32_t *in(void) { return dsp_shm_in_buf(&h.shm); }
static int32_t *out(void) { return dsp_shm_out_buf(&h.shm); }

static void fill(int32_t v) { for (int i = 0; i < 4096; i++) in()[i] = v; }
static void noise(void) {
    for (int i = 0; i < 4096; i++) in()[i] = (int32_t)((uint32_t)rand() << 1 ^ (uint32_t)rand());
    in()[0] = INT32_MIN;
    in()[1] = INT32_MAX;
}
static int same(uint32_t frames) { return !memcmp(in(), out(), (size_t)frames * 8); }
static double level(uint32_t i) { return out()[i] / 2147483648.0; }
static int near(double a, double b) { return fabs(a - b) < 1e-5; }
static double db(double v) { return pow(10.0, v / 20.0); }

static int wait_exit(void) {
    int st = 0;
    for (int i = 0; i < 300; i++) {
        if (waitpid(h.pid, &st, WNOHANG) == h.pid)
            return WIFEXITED(st) ? WEXITSTATUS(st) : 1000 + WTERMSIG(st);
        usleep(10000);
    }
    kill(h.pid, SIGKILL);
    waitpid(h.pid, &st, 0);
    return -1;
}
static void stop(void) {
    drop_session();
    CHECK(simple("dsp.shutdown", 0));
    CHECK(wait_exit() == 0);            /* also catches sanitizer reports */
    close(h.fd);
}

#define HELLO "{\"id\":1,\"method\":\"dsp.hello\",\"params\":{\"protocol_version\":1}}"
#define OFF  effects(0, "standard", 0, "standard")
static const uint32_t rates[] = { 44100, 48000, 88200, 96000, 176400, 192000 };

/* ---- tests --------------------------------------------------------------- */

static void test_hello(const char *program, int available) {
    start(program);
    CHECK(!call("{\"id\":1,\"method\":\"dsp.hello\",\"params\":{\"protocol_version\":2}}"));
    CHECK(call(HELLO));
    CHECK(num("id") == 1 && num("protocol_version") == 1);
    CHECK(is(json_get(h.reply, "provider_id"), "stock-dsp"));
    for (int i = 0; i < 2; i++) {
        const JsonVal *e = item("effects", i);
        CHECK(is(json_get(e, "id"), i ? "vinyl" : "dsee_hx"));
        CHECK(!json_get(e, "default_enabled")->bval);
        int raises = json_get(e, "changes_output_rate")->bval;
        CHECK(raises == (available && i == 0));     /* never promise what cannot run */
        CHECK(json_int_or(json_get(json_get(e, "rate_ratios"), "44100"), 0) == (raises ? 4 : 0));
    }
    stop();
}

static void test_unavailable(const char *program) {
    start(program);
    for (size_t r = 0; r < 6; r++) {
        CHECK(open_session(rates[r], 1, effects(1, "standard", 1, "standard")));
        CHECK(h.fixed == 0);
        state(0, "bypassed", "unavailable");
        state(1, "bypassed", "unavailable");
        for (uint32_t f = 1; f <= 2048; f = f * 3 + 1) {
            noise();
            DspBlockRsp b = block(f, 0);
            CHECK(b.status == 0 && (b.flags & DSP_RSP_FLAG_BYPASSED) && same(f));
        }
    }
    CHECK(open_session(22050, 1, OFF));
    state(0, "off", "");
    stop();
}

static void test_all_off(void) {
    start(fake);
    for (size_t r = 0; r < 6; r++) {
        CHECK(open_session(rates[r], 1, OFF));
        CHECK(h.fixed == (rates[r] <= 48000 ? 512u : rates[r] <= 96000 ? 1024u : 2048u));
        noise();
        CHECK(block(h.fixed, 0).status == 0 && same(h.fixed));
    }
    stop();
}

static void test_upsampling_and_order(void) {
    start(fake);
    for (int r = 0; r < 2; r++) {
        CHECK(open_session(rates[r], 4, effects(1, "female", 0, "standard")));
        state(0, "active", "");
        state(1, "off", "");
        CHECK(h.fixed == 512 && num("latency_frames") == 156);
        fill(1 << 30);
        DspBlockRsp b = block(512, 0);
        CHECK(b.status == 0 && b.out_frames == 2048 && b.latency_frames == 156);
        CHECK(near(level(2), 0.5 * db(-2) * 0.9) && near(level(4095), 0.5 * db(-2) * 0.9));

        CHECK(open_session(rates[r], 4, effects(1, "female", 1, "turntable")));
        fill(1 << 30);
        CHECK(block(512, 0).out_frames == 2048);
        CHECK(near(level(4095), 0.5 * db(-2.5) * 0.9 * 0.8));
    }
    for (size_t r = 2; r < 6; r++) {        /* too high for DSEE HX, fine for Vinyl */
        CHECK(open_session(rates[r], 1, effects(1, "standard", 1, "standard")));
        state(0, "bypassed", "unsupported_format");
        state(1, "active", "");
        fill(1 << 30);
        CHECK(block(h.fixed, 0).status == 0 && near(level(9), 0.5 * db(-0.5)));
    }
    stop();
}

static void test_other_outputs(void) {
    start(fake);
    CHECK(open_as(44100, 1, "s32le", "bt", effects(1, "standard", 1, "standard")));
    state(0, "bypassed", "route_unsupported");
    state(1, "bypassed", "route_unsupported");
    noise();
    CHECK(block(100, 0).status == 0 && same(100));
    stop();
}

static void test_refusals(void) {
    start(fake);
    CHECK(!open_session(44100, 1, effects(1, "standard", 0, "standard")));  /* needs 4x */
    CHECK(!open_session(44100, 4, OFF));
    CHECK(!open_as(44100, 1, "f32le", "wired", OFF));
    CHECK(!open_session(44100, 1, effects(0, "nonsense", 0, "standard")));
    CHECK(!set_config(effects(0, "standard", 1, "nonsense")));
    CHECK(!call("{\"id\":9,\"method\":\"dsp.session_open\",\"params\":{\"session_id\":1}}"));
    CHECK(!call("{\"id\":9,\"method\":\"dsp.nonsense\",\"params\":{}}"));
    CHECK(num("id") == 9);
    CHECK(!call("not json") && !call("[1,2]") && !call("{}"));
    CHECK(!simple("dsp.session_reset", 77));
    CHECK(simple("dsp.ping", 0));
    CHECK(set_config("\"effects\":[{\"id\":\"future\",\"enabled\":true,\"params\":{\"x\":1}}]"));
    CHECK(open_session(44100, 1, OFF));     /* still working after all that */
    noise();
    CHECK(block(512, 0).status == 0 && same(512));
    CHECK(block(511, 0).status < 0 && block(0, 0).status < 0 && block(4096, 0).status < 0);
    stop();
}

static void test_rate_change_needs_reopen(void) {
    start(fake);
    CHECK(open_session(44100, 1, OFF));
    CHECK(set_config(effects(1, "standard", 1, "standard")));
    CHECK(json_get(h.reply, "needs_reopen")->bval && num("next_out_rate") == 176400 && num("param_gen") == 7);
    noise();
    CHECK(block(512, 0).status == 0 && same(512));      /* running session is untouched */
    CHECK(open_session(44100, 4, effects(1, "standard", 1, "standard")));
    CHECK(set_config(OFF) && json_get(h.reply, "needs_reopen")->bval && num("next_out_rate") == 44100);
    fill(1 << 30);
    CHECK(block(512, 0).out_frames == 2048);
    CHECK(near(level(4095), 0.5 * db(-2.5)));
    stop();
}

static void test_live_switching(void) {
    start(fake);
    CHECK(open_session(44100, 1, OFF));
    fill(1 << 30);
    CHECK(block(512, 0).status == 0);

    CHECK(set_config(effects(0, "standard", 1, "turntable")));
    CHECK(!json_get(h.reply, "needs_reopen")->bval);
    state(1, "active", "");
    double wet = 0.5 * db(-0.5) * 0.8;
    CHECK(block(512, 0).status == 0);                   /* fades in, no jump */
    CHECK(fabs(level(2) - 0.5) < 0.001 && near(level(1023), wet));
    for (uint32_t i = 2; i < 511; i++) CHECK(level(2 * i + 2) <= level(2 * i) + 1e-6);
    CHECK(block(512, 0).status == 0 && near(level(2), wet));

    CHECK(set_config(effects(0, "standard", 1, "arm")));
    CHECK(block(512, 0).status == 0 && near(level(2), 0.5 * db(-0.5) * 0.9));

    CHECK(set_config(OFF));
    CHECK(block(512, 0).status == 0 && near(level(1023), 0.5));
    noise();
    CHECK(block(512, 0).status == 0 && same(512));      /* bit-exact again */
    stop();
}

/* The fake library, like the real one, starts anew when the mode changes. */
static void test_mode_change(void) {
    start(fake);
    CHECK(open_session(44100, 4, effects(1, "standard", 0, "standard")));
    double full = 0.5 * db(-2);
    fill(1 << 30);
    CHECK(block(512, 0).status == 0);
    CHECK(set_config(effects(1, "percussion", 0, "standard")));
    CHECK(!json_get(h.reply, "needs_reopen")->bval);
    CHECK(block(512, 0).status == 0);                   /* the new mode warms up */
    for (uint32_t i = 0; i < 4096; i++) CHECK(near(level(i), full));
    CHECK(set_config(effects(1, "strings", 0, "standard")));    /* must wait its turn */
    CHECK(block(512, 0).status == 0);                   /* and fades in */
    CHECK(fabs(level(0) - full) < 0.001 && near(level(4095), full * 0.7));
    for (uint32_t i = 2; i < 4096; i++) CHECK(fabs(level(i) - level(i - 2)) < 0.001);
    CHECK(block(512, 0).status == 0 && near(level(4095), full * 0.7));
    CHECK(block(512, 0).status == 0 && near(level(4095), full * 0.6));
    /* A jump in the song ends a change that is under way. */
    CHECK(set_config(effects(1, "female", 0, "standard")));
    CHECK(block(512, 0).status == 0 && block(512, DSP_BLOCK_FLAG_RESET).status == 0);
    CHECK(near(level(4095), full * 0.9));
    CHECK(block(512, 0).status == 0 && near(level(0), full * 0.9));
    stop();
}

static void test_reset_bypass_clip(void) {
    start(fake);
    CHECK(open_session(44100, 1, effects(0, "standard", 1, "standard")));
    fill(1 << 28);
    CHECK(block(512, 0).status == 0 && block(512, 0).status == 0 && !near(level(0), 0.5));
    CHECK(block(512, DSP_BLOCK_FLAG_RESET).status == 0 && near(level(0), 0.5));
    CHECK(block(512, 0).status == 0 && !near(level(0), 0.5));
    CHECK(simple("dsp.session_reset", h.sid));
    CHECK(block(512, 0).status == 0 && near(level(0), 0.5));
    noise();
    DspBlockRsp b = block(512, DSP_BLOCK_FLAG_BYPASS);
    CHECK((b.flags & DSP_RSP_FLAG_BYPASSED) && same(512));
    CHECK(set_config(effects(0, "standard", 1, "surface")));
    fill(INT32_MAX);
    b = block(512, 0);
    CHECK((b.flags & DSP_RSP_FLAG_CLIPPED) && out()[5] == INT32_MAX);
    stop();
}

static void test_wm1z_tuning(void) {
    /* WM1Z must load ICX1278, so the default ICX1277 check rejects it. */
    start(fake_wm1z);
    CHECK(!open_session(44100, 4, effects(1, "standard", 0, "standard")));
    stop();

    setenv("FAKE_EXPECT_ICX1278", "1", 1);
    start(fake_wm1z);
    unsetenv("FAKE_EXPECT_ICX1278");
    CHECK(open_session(44100, 4, effects(1, "standard", 0, "standard")));
    state(0, "active", "");
    fill(1 << 30);
    CHECK(block(512, 0).status == 0);
    stop();
}

static void test_effect_failure(void) {
    setenv("FAKE_FAIL_AFTER", "2", 1);
    start(fake);
    unsetenv("FAKE_FAIL_AFTER");
    CHECK(open_session(44100, 4, effects(1, "standard", 0, "standard")));
    CHECK(block(512, 0).status == 0 && block(512, 0).status == 0);
    CHECK(block(512, 0).status < 0);
    CHECK(simple("dsp.ping", 0));
    stop();
}

/* Settings change on one thread while blocks run on another. */
static double worst_ms;
static volatile int streaming;
static void *stream_main(void *arg) {
    (void)arg;
    while (streaming) {
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        CHECK(block(512, 0).status == 0);
        clock_gettime(CLOCK_MONOTONIC, &b);
        double ms = (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6;
        if (ms > worst_ms) worst_ms = ms;
    }
    return NULL;
}
static void test_settings_while_playing(void) {
    static const char *types[] = { "standard", "arm", "turntable", "surface" };
    pthread_t t;
    start(fake);
    CHECK(open_session(44100, 1, OFF));
    noise();
    streaming = 1;
    CHECK(pthread_create(&t, NULL, stream_main, NULL) == 0);
    for (int i = 0; i < 2000; i++) CHECK(set_config(effects(0, "standard", i & 1, types[(i >> 1) & 3])));
    streaming = 0;
    pthread_join(t, NULL);
    printf("   worst block while changing settings: %.2f ms\n", worst_ms);
    CHECK(worst_ms < DSP_BLOCK_WATCHDOG_MS);
    stop();
}

static void test_many_sessions(void) {
    start(fake);
    for (int i = 0; i < 300; i++) {         /* more than the 64 descriptors allowed */
        int up = i & 1;
        CHECK(open_session(44100, up ? 4 : 1, effects(up, "standard", 1, "standard")));
        CHECK(block(512, 0).status == 0);
        if (i % 3 == 0) { CHECK(simple("dsp.session_close", h.sid)); CHECK(simple("dsp.session_close", h.sid)); }
        if (i % 5 == 0) CHECK(!open_session(44100, 2, OFF));
    }
    stop();
}

static void test_host_disappears(void) {
    start(fake);
    CHECK(open_session(44100, 1, OFF));
    close(h.fd);                            /* as if musicosd was killed */
    drop_session();
    CHECK(wait_exit() == 1);
}

static int play(int argc, char **argv) {
    CHECK(argc >= 9);
    uint32_t rate = (uint32_t)atoi(argv[3]);
    int dsee = strcmp(argv[4], "vinyl") != 0, vinyl = strcmp(argv[4], "dsee") != 0;
    long repeats = argc > 9 ? atol(argv[9]) : 1, n = 0;
    FILE *f = fopen(argv[7], "rb"), *o = fopen(argv[8], "wb");
    CHECK(f && o);
    start(argv[2]);
    CHECK(call(HELLO));
    CHECK(open_session(rate, dsee ? 4 : 1, effects(dsee, argv[5], vinyl, argv[6])));
    if (dsee) state(0, "active", "");
    if (vinyl) state(1, "active", "");
    fseek(f, 0, SEEK_END);
    long total = (ftell(f) / 8 + h.fixed - 1) / h.fixed * repeats;
    rewind(f);
    double sum = 0, worst = 0;
    while (n < total) {
        if (argc > 11 && n == total / 2) CHECK(set_config(effects(dsee, argv[10], vinyl, argv[11])));
        size_t got = fread(in(), 8, h.fixed, f);
        if (!got) { rewind(f); continue; }
        memset(in() + got * 2, 0, (h.fixed - got) * 8);
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        CHECK(block(h.fixed, 0).status == 0);
        clock_gettime(CLOCK_MONOTONIC, &b);
        double ms = (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6;
        sum += ms;
        if (ms > worst) worst = ms;
        fwrite(out(), 8, got * h.ratio, o);
        n++;
    }
    fclose(o);
    double each = 1e3 * h.fixed / rate;
    printf("%ld blocks of %.1f ms: average %.2f ms, worst %.2f ms\n", n, each, sum / (double)n, worst);
    stop();
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--play")) return play(argc, argv);
    CHECK(argc == 5);
    fake = argv[1];
    untested = argv[2];
    missing = argv[3];
    fake_wm1z = argv[4];
    signal(SIGPIPE, SIG_IGN);
    alarm(100);
#define RUN(name, call) do { printf("-- %s\n", name); fflush(stdout); call; } while (0)
    RUN("hello", test_hello(fake, 1));
    RUN("hello, no library", test_hello(missing, 0));
    RUN("library missing", test_unavailable(missing));
    RUN("library untested", test_unavailable(untested));
    RUN("all effects off is bit-exact", test_all_off());
    RUN("upsampling, order and headroom", test_upsampling_and_order());
    RUN("other outputs", test_other_outputs());
    RUN("refusals", test_refusals());
    RUN("rate change needs a reopen", test_rate_change_needs_reopen());
    RUN("live switching", test_live_switching());
    RUN("mode change without a click", test_mode_change());
    RUN("reset, bypass, clipping", test_reset_bypass_clip());
    RUN("wm1z tuning selection", test_wm1z_tuning());
    RUN("failing effect", test_effect_failure());
    RUN("settings while playing", test_settings_while_playing());
    RUN("many sessions", test_many_sessions());
    RUN("host disappears", test_host_disappears());
    puts("all tests passed");
    return 0;
}
