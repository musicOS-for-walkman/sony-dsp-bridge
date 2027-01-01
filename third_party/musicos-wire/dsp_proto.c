// SPDX-License-Identifier: MIT
/* wire/dsp_proto.c - control-plane framing & validation for external DSP providers. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "dsp_proto.h"

#include <errno.h>
#include <string.h>

#if !defined(__EMSCRIPTEN__)
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#endif

uint64_t dsp_monotonic_ms(void) {
#if defined(__EMSCRIPTEN__)
    return 0u;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000L);
#endif
}

static int is_lower_alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

static int is_alnum(char c) {
    return is_lower_alnum(c) || (c >= 'A' && c <= 'Z');
}

int dsp_id_valid(const char *s) {
    if (!s || !is_lower_alnum(s[0])) return 0;
    size_t len = 0;
    for (; s[len]; len++) {
        char c = s[len];
        if (len >= 32u) return 0;
        if (!is_lower_alnum(c) && c != '_' && c != '-') return 0;
    }
    return len >= 1u && len <= 32u;
}

int dsp_key_valid(const char *s) {
    if (!s || !is_alnum(s[0])) return 0;
    size_t len = 0;
    for (; s[len]; len++) {
        char c = s[len];
        if (len >= 48u) return 0;
        if (!is_alnum(c) && c != '.' && c != '_' && c != '-') return 0;
    }
    return len >= 1u && len <= 48u;
}

const char *dsp_format_name(DspPcmFormat fmt) {
    switch (fmt) {
    case DSP_FMT_S32_LE: return "s32le";
    case DSP_FMT_F32_LE: return "f32le";
    case DSP_FMT_S16_LE: return "s16le";
    default: return "";
    }
}

DspPcmFormat dsp_format_parse(const char *name) {
    if (!name) return (DspPcmFormat)0;
    if (strcmp(name, "s32le") == 0) return DSP_FMT_S32_LE;
    if (strcmp(name, "f32le") == 0) return DSP_FMT_F32_LE;
    if (strcmp(name, "s16le") == 0) return DSP_FMT_S16_LE;
    return (DspPcmFormat)0;
}

int dsp_route_valid(const char *route) {
    if (!route) return 0;
    return strcmp(route, "wired") == 0 || strcmp(route, "bt") == 0 ||
           strcmp(route, "airplay") == 0 || strcmp(route, "sim") == 0 ||
           strcmp(route, "mix") == 0 || strcmp(route, "usbdac") == 0 ||
           strcmp(route, "btsink") == 0;
}

int dsp_spec_validate(uint32_t in_rate, uint32_t out_rate,
                      uint32_t channels, DspPcmFormat fmt,
                      uint32_t fixed_block_frames, uint32_t max_frames) {
    if (in_rate < 8000u || in_rate > 192000u) return -1;
    if (out_rate < in_rate || out_rate > 192000u) return -1;
    if ((out_rate % in_rate) != 0u) return -1;
    uint32_t ratio = out_rate / in_rate;
    if (ratio != 1u && ratio != 2u && ratio != 4u) return -1;
    if (channels != 2u) return -1;
    if (dsp_pcm_bytes_per_sample(fmt) == 0u) return -1;
    if (max_frames == 0u || max_frames > MUSICOS_DSP_MAX_FRAMES) return -1;
    if (fixed_block_frames > max_frames) return -1;
    if (fixed_block_frames > 0u &&
        (uint64_t)fixed_block_frames * (uint64_t)ratio > (uint64_t)max_frames)
        return -1;
    return 0;
}

int dsp_rsp_validate(const DspBlockReq *req, const DspBlockRsp *rsp,
                     uint32_t rate_ratio, uint32_t max_frames) {
    if (!req || !rsp) return -1;
    if (rate_ratio != 1u && rate_ratio != 2u && rate_ratio != 4u) return -1;
    if (max_frames == 0u || max_frames > MUSICOS_DSP_MAX_FRAMES) return -1;
    if (rsp->session_id != req->session_id) return -1;
    if (rsp->seq != req->seq) return -1;
    if (rsp->status != 0) return -1;
    uint64_t expected = (uint64_t)req->frames * (uint64_t)rate_ratio;
    if ((uint64_t)rsp->out_frames != expected) return -1;
    if (rsp->out_frames > max_frames) return -1;
    return 0;
}

void dsp_ctrl_init(DspCtrlConn *c, int fd) {
    if (!c) return;
    memset(c, 0, sizeof(*c));
    c->fd = fd;
    for (size_t i = 0; i < DSP_CTRL_MAX_FDS; i++) c->pending_fds[i] = -1;
}

void dsp_ctrl_close_pending_fds(DspCtrlConn *c) {
    if (!c) return;
#if !defined(__EMSCRIPTEN__)
    for (size_t i = 0; i < c->pending_nfds && i < DSP_CTRL_MAX_FDS; i++) {
        if (c->pending_fds[i] >= 0) close(c->pending_fds[i]);
        c->pending_fds[i] = -1;
    }
#endif
    c->pending_nfds = 0;
}

#if defined(__EMSCRIPTEN__)

int dsp_ctrl_send_line(int fd, const char *json, size_t len,
                       const int *fds, size_t nfds, int timeout_ms) {
    (void)fd; (void)json; (void)len; (void)fds; (void)nfds; (void)timeout_ms;
    return -ENOSYS;
}

int dsp_ctrl_recv_line(DspCtrlConn *c, char *out, size_t out_cap,
                       int *out_fds, size_t max_fds, size_t *out_nfds,
                       int timeout_ms) {
    (void)c; (void)out; (void)out_cap; (void)out_fds; (void)max_fds;
    if (out_nfds) *out_nfds = 0;
    (void)timeout_ms;
    return -ENOSYS;
}

#else

static int wait_fd(int fd, short events, uint64_t deadline, int has_deadline) {
    int first = 1;
    for (;;) {
        int wait_ms = -1;
        if (has_deadline) {
            uint64_t now = dsp_monotonic_ms();
            if (now >= deadline) {
                if (!first) return -ETIMEDOUT;
                wait_ms = 0;
            } else {
                wait_ms = (int)(deadline - now);
            }
        }
        first = 0;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = events;
        pfd.revents = 0;
        int rc = poll(&pfd, 1, wait_ms);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return -errno;
        }
        if (rc == 0) return -ETIMEDOUT;
        if (pfd.revents & (POLLERR | POLLNVAL)) return -EPIPE;
        if ((pfd.revents & POLLHUP) && !(pfd.revents & events)) return -EPIPE;
        return 0;
    }
}

int dsp_ctrl_send_line(int fd, const char *json, size_t len,
                       const int *fds, size_t nfds, int timeout_ms) {
    if (fd < 0 || !json || len == 0 || nfds > DSP_CTRL_MAX_FDS) return -EINVAL;
    int need_nl = (json[len - 1u] != '\n');
    if (len + (size_t)need_nl > DSP_CTRL_MAX_LINE) return -EMSGSIZE;

    int has_deadline = (timeout_ms >= 0);
    uint64_t deadline = has_deadline ? (dsp_monotonic_ms() + (uint64_t)timeout_ms) : 0u;

    size_t sent = 0;
    int fds_sent = (nfds == 0);
    while (sent < len) {
        int w = wait_fd(fd, POLLOUT, deadline, has_deadline);
        if (w < 0) return w;

        int n;
        if (!fds_sent) {
            n = dsp_scm_send_fds(fd, json + sent, len - sent, fds, nfds);
        } else {
            ssize_t r;
            do {
                r = send(fd, json + sent, len - sent, MSG_NOSIGNAL);
            } while (r < 0 && errno == EINTR);
            n = (int)r;
        }
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            if (errno == EPIPE || errno == ECONNRESET) return -EPIPE;
            return -errno;
        }
        if (n == 0) return -EPIPE;
        fds_sent = 1;
        sent += (size_t)n;
    }

    if (need_nl) {
        int w = wait_fd(fd, POLLOUT, deadline, has_deadline);
        if (w < 0) return w;
        char nl = '\n';
        ssize_t r;
        do {
            r = send(fd, &nl, 1, MSG_NOSIGNAL);
        } while (r < 0 && errno == EINTR);
        if (r != 1) {
            if (r < 0 && errno != EPIPE && errno != ECONNRESET) return -errno;
            return -EPIPE;
        }
    }
    return 0;
}

static void drain_pending_fds(DspCtrlConn *c, int *out_fds, size_t max_fds,
                              size_t *out_nfds) {
    size_t delivered = 0;
    for (size_t i = 0; i < c->pending_nfds && i < DSP_CTRL_MAX_FDS; i++) {
        int fd = c->pending_fds[i];
        c->pending_fds[i] = -1;
        if (out_fds && delivered < max_fds) {
            out_fds[delivered++] = fd;
        } else if (fd >= 0) {
            close(fd);
        }
    }
    c->pending_nfds = 0;
    if (out_nfds) *out_nfds = delivered;
}

int dsp_ctrl_recv_line(DspCtrlConn *c, char *out, size_t out_cap,
                       int *out_fds, size_t max_fds, size_t *out_nfds,
                       int timeout_ms) {
    if (out_nfds) *out_nfds = 0;
    if (!c || c->fd < 0 || !out || out_cap < 2u) return -EINVAL;

    int has_deadline = (timeout_ms >= 0);
    uint64_t deadline = has_deadline ? (dsp_monotonic_ms() + (uint64_t)timeout_ms) : 0u;

    for (;;) {
        char *nl = memchr(c->rx_buf, '\n', c->rx_len);
        if (nl) {
            size_t line_len = (size_t)(nl - c->rx_buf);
            size_t copy_len = line_len;
            if (copy_len > 0 && c->rx_buf[copy_len - 1u] == '\r') copy_len--;

            size_t remain = c->rx_len - (line_len + 1u);
            if (copy_len >= out_cap) {
                if (remain > 0) memmove(c->rx_buf, nl + 1, remain);
                c->rx_len = remain;
                dsp_ctrl_close_pending_fds(c);
                return -EMSGSIZE;
            }

            memcpy(out, c->rx_buf, copy_len);
            out[copy_len] = '\0';
            if (remain > 0) memmove(c->rx_buf, nl + 1, remain);
            c->rx_len = remain;
            drain_pending_fds(c, out_fds, max_fds, out_nfds);
            return (int)copy_len;
        }

        if (c->rx_len >= sizeof(c->rx_buf)) {
            c->rx_len = 0;
            dsp_ctrl_close_pending_fds(c);
            return -EMSGSIZE;
        }

        int w = wait_fd(c->fd, POLLIN, deadline, has_deadline);
        if (w < 0) return w;

        int rx_fds[DSP_CTRL_MAX_FDS];
        size_t rx_nfds = 0;
        int n = dsp_scm_recv_fds(c->fd, c->rx_buf + c->rx_len,
                                 sizeof(c->rx_buf) - c->rx_len,
                                 rx_fds, DSP_CTRL_MAX_FDS, &rx_nfds);
        if (n == 0) return -EPIPE;
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            if (errno == ECONNRESET) return -EPIPE;
            return -errno;
        }
        c->rx_len += (size_t)n;
        for (size_t i = 0; i < rx_nfds; i++) {
            if (c->pending_nfds < DSP_CTRL_MAX_FDS) {
                c->pending_fds[c->pending_nfds++] = rx_fds[i];
            } else if (rx_fds[i] >= 0) {
                close(rx_fds[i]);
            }
        }
    }
}

#endif /* !__EMSCRIPTEN__ */
