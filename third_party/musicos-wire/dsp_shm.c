// SPDX-License-Identifier: MIT
/* wire/dsp_shm.c - shared-memory & doorbell data plane for external DSP providers. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "dsp_shm.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(__EMSCRIPTEN__)
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

/* Compile-time ABI size assertions. */
typedef char dsp_assert_hdr_64[(sizeof(MusicosDspShmHeader) == MUSICOS_DSP_HDR_BYTES) ? 1 : -1];
typedef char dsp_assert_req_24[(sizeof(DspBlockReq) == 24u) ? 1 : -1];
typedef char dsp_assert_rsp_24[(sizeof(DspBlockRsp) == 24u) ? 1 : -1];

size_t dsp_pcm_bytes_per_sample(DspPcmFormat fmt) {
    switch (fmt) {
    case DSP_FMT_S32_LE: return 4u;
    case DSP_FMT_F32_LE: return 4u;
    case DSP_FMT_S16_LE: return 2u;
    default: return 0u;
    }
}

int dsp_shm_validate_header(const MusicosDspShmHeader *hdr, size_t mapped_size) {
    if (!hdr || mapped_size < MUSICOS_DSP_HDR_BYTES) return -1;
    if (hdr->magic != MUSICOS_DSP_SHM_MAGIC) return -1;
    if (hdr->version != MUSICOS_DSP_SHM_VERSION) return -1;
    if (hdr->session_id == 0u) return -1;
    if (dsp_pcm_bytes_per_sample((DspPcmFormat)hdr->format) == 0u) return -1;
    if (hdr->in_rate < 8000u || hdr->in_rate > 192000u) return -1;
    if (hdr->out_rate < hdr->in_rate || hdr->out_rate > 192000u) return -1;
    if ((hdr->out_rate % hdr->in_rate) != 0u) return -1;
    uint32_t ratio = hdr->out_rate / hdr->in_rate;
    if (ratio != 1u && ratio != 2u && ratio != 4u) return -1;
    if (hdr->channels == 0u || hdr->channels > MUSICOS_DSP_MAX_CHANNELS) return -1;
    if (hdr->max_frames == 0u || hdr->max_frames > MUSICOS_DSP_MAX_FRAMES) return -1;
    if (hdr->in_offset < MUSICOS_DSP_HDR_BYTES || (hdr->in_offset % 64u) != 0u) return -1;
    if (hdr->out_offset < MUSICOS_DSP_HDR_BYTES || (hdr->out_offset % 64u) != 0u) return -1;

    size_t buf_need = (size_t)hdr->max_frames * (size_t)hdr->channels * 4u;
    if (buf_need > MUSICOS_DSP_BUF_BYTES) return -1;
    if ((size_t)hdr->in_offset > mapped_size || buf_need > mapped_size - (size_t)hdr->in_offset)
        return -1;
    if ((size_t)hdr->out_offset > mapped_size || buf_need > mapped_size - (size_t)hdr->out_offset)
        return -1;

    /* Input and output buffers must be disjoint. */
    size_t in_start = hdr->in_offset, in_end = in_start + buf_need;
    size_t out_start = hdr->out_offset, out_end = out_start + buf_need;
    if (!(in_end <= out_start || out_end <= in_start)) return -1;
    return 0;
}

MusicosDspShmHeader *dsp_shm_header(const DspShmRegion *r) {
    if (!r || !r->map) return NULL;
    return (MusicosDspShmHeader *)r->map;
}

void *dsp_shm_in_buf(const DspShmRegion *r) {
    const MusicosDspShmHeader *hdr = dsp_shm_header(r);
    if (!hdr) return NULL;
    return (uint8_t *)r->map + hdr->in_offset;
}

void *dsp_shm_out_buf(const DspShmRegion *r) {
    const MusicosDspShmHeader *hdr = dsp_shm_header(r);
    if (!hdr) return NULL;
    return (uint8_t *)r->map + hdr->out_offset;
}

#if defined(__EMSCRIPTEN__)

int dsp_shm_create_unlinked(uint32_t session_id, uint32_t format,
                            uint32_t in_rate, uint32_t out_rate,
                            uint32_t channels, uint32_t max_frames,
                            DspShmRegion *out) {
    (void)session_id; (void)format; (void)in_rate; (void)out_rate;
    (void)channels; (void)max_frames;
    if (out) { out->map = NULL; out->size = 0; out->fd = -1; }
    errno = ENOSYS;
    return -1;
}

int dsp_shm_map_fd(int fd, size_t expected_size, DspShmRegion *out) {
    (void)fd; (void)expected_size;
    if (out) { out->map = NULL; out->size = 0; out->fd = -1; }
    errno = ENOSYS;
    return -1;
}

void dsp_shm_unmap(DspShmRegion *r) {
    if (!r) return;
    r->map = NULL;
    r->size = 0;
    r->fd = -1;
}

int dsp_scm_send_fds(int sock_fd, const void *buf, size_t len,
                     const int *fds, size_t nfds) {
    (void)sock_fd; (void)buf; (void)len; (void)fds; (void)nfds;
    errno = ENOSYS;
    return -1;
}

int dsp_scm_recv_fds(int sock_fd, void *buf, size_t cap,
                     int *fds, size_t max_fds, size_t *out_nfds) {
    (void)sock_fd; (void)buf; (void)cap; (void)fds; (void)max_fds;
    if (out_nfds) *out_nfds = 0;
    errno = ENOSYS;
    return -1;
}

int dsp_doorbell_send_req(int fd, const DspBlockReq *req) {
    (void)fd; (void)req;
    return -ENOSYS;
}

int dsp_doorbell_recv_req(int fd, DspBlockReq *req, int timeout_ms) {
    (void)fd; (void)req; (void)timeout_ms;
    return -ENOSYS;
}

int dsp_doorbell_send_rsp(int fd, const DspBlockRsp *rsp) {
    (void)fd; (void)rsp;
    return -ENOSYS;
}

int dsp_doorbell_recv_rsp(int fd, DspBlockRsp *rsp, int timeout_ms) {
    (void)fd; (void)rsp; (void)timeout_ms;
    return -ENOSYS;
}

#else

static uint64_t shm_mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000L);
}

static unsigned g_shm_seq = 0u;

int dsp_shm_create_unlinked(uint32_t session_id,
                            uint32_t format,
                            uint32_t in_rate,
                            uint32_t out_rate,
                            uint32_t channels,
                            uint32_t max_frames,
                            DspShmRegion *out) {
    if (!out) {
        errno = EINVAL;
        return -1;
    }
    out->map = NULL;
    out->size = 0;
    out->fd = -1;

    MusicosDspShmHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = MUSICOS_DSP_SHM_MAGIC;
    hdr.version = MUSICOS_DSP_SHM_VERSION;
    hdr.session_id = session_id;
    hdr.format = format;
    hdr.in_rate = in_rate;
    hdr.out_rate = out_rate;
    hdr.channels = channels;
    hdr.max_frames = max_frames;
    hdr.in_offset = MUSICOS_DSP_HDR_BYTES;
    hdr.out_offset = MUSICOS_DSP_HDR_BYTES + MUSICOS_DSP_BUF_BYTES;

    if (dsp_shm_validate_header(&hdr, MUSICOS_DSP_SHM_TOTAL_BYTES) != 0) {
        errno = EINVAL;
        return -1;
    }

    int fd = -1;
    char name[96];
    unsigned pid = (unsigned)getpid();
    for (int attempt = 0; attempt < 32; attempt++) {
        unsigned seq = __sync_add_and_fetch(&g_shm_seq, 1u);
        snprintf(name, sizeof(name), "/musicos-dsp-%u-%u-%u",
                 pid, (unsigned)session_id, seq);
        fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
        if (fd >= 0) {
            /* Unlink immediately so /dev/shm never leaks on SIGKILL. */
            shm_unlink(name);
            break;
        }
        if (errno != EEXIST) return -1;
    }
    if (fd < 0) return -1;

    if (ftruncate(fd, (off_t)MUSICOS_DSP_SHM_TOTAL_BYTES) != 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }

    void *map = mmap(NULL, MUSICOS_DSP_SHM_TOTAL_BYTES,
                     PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }

    memset(map, 0, MUSICOS_DSP_SHM_TOTAL_BYTES);
    memcpy(map, &hdr, sizeof(hdr));
    out->map = map;
    out->size = MUSICOS_DSP_SHM_TOTAL_BYTES;
    out->fd = fd;
    return 0;
}

int dsp_shm_map_fd(int fd, size_t expected_size, DspShmRegion *out) {
    if (fd < 0 || !out) {
        errno = EINVAL;
        return -1;
    }
    out->map = NULL;
    out->size = 0;
    out->fd = -1;

    struct stat st;
    if (fstat(fd, &st) != 0) return -1;
    size_t sz = (size_t)st.st_size;
    if (sz < MUSICOS_DSP_SHM_TOTAL_BYTES) {
        errno = EINVAL;
        return -1;
    }
    if (expected_size != 0 && sz < expected_size) {
        errno = EINVAL;
        return -1;
    }
    size_t map_len = expected_size ? expected_size : sz;
    void *map = mmap(NULL, map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) return -1;

    if (dsp_shm_validate_header((const MusicosDspShmHeader *)map, map_len) != 0) {
        munmap(map, map_len);
        errno = EINVAL;
        return -1;
    }

    out->map = map;
    out->size = map_len;
    out->fd = fd;
    return 0;
}

void dsp_shm_unmap(DspShmRegion *r) {
    if (!r) return;
    if (r->map && r->size > 0) munmap(r->map, r->size);
    if (r->fd >= 0) close(r->fd);
    r->map = NULL;
    r->size = 0;
    r->fd = -1;
}

int dsp_scm_send_fds(int sock_fd, const void *buf, size_t len,
                     const int *fds, size_t nfds) {
    if (sock_fd < 0 || !buf || len == 0 || nfds > 4u || (nfds > 0 && !fds)) {
        errno = EINVAL;
        return -1;
    }
    struct iovec iov;
    iov.iov_base = (void *)buf;
    iov.iov_len = len;

    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;

    union {
        char buf[CMSG_SPACE(sizeof(int) * 4u)];
        struct cmsghdr align;
    } cbuf;

    if (nfds > 0) {
        memset(&cbuf, 0, sizeof(cbuf));
        msg.msg_control = cbuf.buf;
        msg.msg_controllen = CMSG_SPACE(sizeof(int) * nfds);
        struct cmsghdr *cm = CMSG_FIRSTHDR(&msg);
        cm->cmsg_level = SOL_SOCKET;
        cm->cmsg_type = SCM_RIGHTS;
        cm->cmsg_len = CMSG_LEN(sizeof(int) * nfds);
        memcpy(CMSG_DATA(cm), fds, sizeof(int) * nfds);
    }

    ssize_t n;
    do {
        n = sendmsg(sock_fd, &msg, MSG_NOSIGNAL);
    } while (n < 0 && errno == EINTR);
    return (int)n;
}

int dsp_scm_recv_fds(int sock_fd, void *buf, size_t cap,
                     int *fds, size_t max_fds, size_t *out_nfds) {
    if (out_nfds) *out_nfds = 0;
    if (sock_fd < 0 || !buf || cap == 0) {
        errno = EINVAL;
        return -1;
    }
    struct iovec iov;
    iov.iov_base = buf;
    iov.iov_len = cap;

    union {
        char buf[CMSG_SPACE(sizeof(int) * 8u)];
        struct cmsghdr align;
    } cbuf;
    memset(&cbuf, 0, sizeof(cbuf));

    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf.buf;
    msg.msg_controllen = sizeof(cbuf.buf);

    int flags = 0;
#ifdef MSG_CMSG_CLOEXEC
    flags |= MSG_CMSG_CLOEXEC;
#endif
    ssize_t n;
    do {
        n = recvmsg(sock_fd, &msg, flags);
    } while (n < 0 && errno == EINTR);
    if (n <= 0) return (int)n;

    size_t got = 0;
    for (struct cmsghdr *cm = CMSG_FIRSTHDR(&msg); cm; cm = CMSG_NXTHDR(&msg, cm)) {
        if (cm->cmsg_level != SOL_SOCKET || cm->cmsg_type != SCM_RIGHTS) continue;
        if (cm->cmsg_len < CMSG_LEN(0)) continue;
        size_t bytes = cm->cmsg_len - CMSG_LEN(0);
        size_t count = bytes / sizeof(int);
        const int *src = (const int *)CMSG_DATA(cm);
        for (size_t i = 0; i < count; i++) {
            int rfd = src[i];
#ifndef MSG_CMSG_CLOEXEC
            if (rfd >= 0) fcntl(rfd, F_SETFD, FD_CLOEXEC);
#endif
            if (fds && got < max_fds) {
                fds[got++] = rfd;
            } else if (rfd >= 0) {
                close(rfd);
            }
        }
    }
    if (out_nfds) *out_nfds = got;
    return (int)n;
}

static int doorbell_send_pkt(int fd, const void *pkt, size_t len) {
    if (fd < 0 || !pkt || len == 0) return -EINVAL;
    ssize_t n;
    do {
        n = send(fd, pkt, len, MSG_NOSIGNAL);
    } while (n < 0 && errno == EINTR);
    if (n < 0) {
        if (errno == EPIPE || errno == ECONNRESET) return -EPIPE;
        return -errno;
    }
    return ((size_t)n == len) ? 0 : -EPROTO;
}

static int doorbell_recv_pkt(int fd, void *pkt, size_t len, int timeout_ms) {
    if (fd < 0 || !pkt || len == 0) return -EINVAL;
    uint64_t deadline = (timeout_ms >= 0) ? (shm_mono_ms() + (uint64_t)timeout_ms) : 0u;
    int first = 1;

    for (;;) {
        int wait_ms = -1;
        if (timeout_ms >= 0) {
            uint64_t now = shm_mono_ms();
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
        pfd.events = POLLIN;
        pfd.revents = 0;
        int rc = poll(&pfd, 1, wait_ms);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return -errno;
        }
        if (rc == 0) return -ETIMEDOUT;
        if (pfd.revents & (POLLERR | POLLNVAL)) return -EPIPE;
        if ((pfd.revents & POLLHUP) && !(pfd.revents & POLLIN)) return -EPIPE;

        ssize_t n;
        do {
            n = recv(fd, pkt, len, 0);
        } while (n < 0 && errno == EINTR);
        if (n == 0) return -EPIPE;
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            if (errno == ECONNRESET) return -EPIPE;
            return -errno;
        }
        return ((size_t)n == len) ? 0 : -EPROTO;
    }
}

int dsp_doorbell_send_req(int fd, const DspBlockReq *req) {
    return doorbell_send_pkt(fd, req, sizeof(*req));
}

int dsp_doorbell_recv_req(int fd, DspBlockReq *req, int timeout_ms) {
    return doorbell_recv_pkt(fd, req, sizeof(*req), timeout_ms);
}

int dsp_doorbell_send_rsp(int fd, const DspBlockRsp *rsp) {
    return doorbell_send_pkt(fd, rsp, sizeof(*rsp));
}

int dsp_doorbell_recv_rsp(int fd, DspBlockRsp *rsp, int timeout_ms) {
    return doorbell_recv_pkt(fd, rsp, sizeof(*rsp), timeout_ms);
}

#endif /* !__EMSCRIPTEN__ */

static inline int32_t clamp_s32_double(double v, int *clipped) {
    if (v >= 2147483647.0) {
        if (clipped && v > 2147483647.5) *clipped = 1;
        return INT32_MAX;
    }
    if (v <= -2147483648.0) {
        if (clipped && v < -2147483648.5) *clipped = 1;
        return INT32_MIN;
    }
    return (int32_t)llround(v);
}

void dsp_pcm_s32_to_wire(const int32_t *src, void *dst, size_t frames,
                         uint32_t channels, DspPcmFormat fmt, float gain_linear) {
    if (!src || !dst || frames == 0 || channels == 0) return;
    size_t samples = frames * (size_t)channels;
    int apply_gain = (gain_linear > 0.0f && fabsf(gain_linear - 1.0f) > 1e-6f);
    double g = apply_gain ? (double)gain_linear : 1.0;

    if (fmt == DSP_FMT_S32_LE) {
        if (!apply_gain) {
            memcpy(dst, src, samples * sizeof(int32_t));
            return;
        }
        int32_t *out = (int32_t *)dst;
        for (size_t i = 0; i < samples; i++)
            out[i] = clamp_s32_double((double)src[i] * g, NULL);
    } else if (fmt == DSP_FMT_F32_LE) {
        float *out = (float *)dst;
        const double inv = g / 2147483648.0;
        for (size_t i = 0; i < samples; i++) {
            double v = (double)src[i] * inv;
            if (v > 1.0) v = 1.0;
            else if (v < -1.0) v = -1.0;
            out[i] = (float)v;
        }
    } else if (fmt == DSP_FMT_S16_LE) {
        int16_t *out = (int16_t *)dst;
        for (size_t i = 0; i < samples; i++) {
            int32_t s = apply_gain ? clamp_s32_double((double)src[i] * g, NULL) : src[i];
            out[i] = (int16_t)(s >> 16);
        }
    }
}

void dsp_pcm_wire_to_s32(const void *src, int32_t *dst, size_t frames,
                         uint32_t channels, DspPcmFormat fmt, int *clipped_out) {
    if (!src || !dst || frames == 0 || channels == 0) return;
    size_t samples = frames * (size_t)channels;
    int clipped = 0;

    if (fmt == DSP_FMT_S32_LE) {
        memcpy(dst, src, samples * sizeof(int32_t));
    } else if (fmt == DSP_FMT_F32_LE) {
        const float *in = (const float *)src;
        for (size_t i = 0; i < samples; i++) {
            float f = in[i];
            if (!isfinite(f)) {
                dst[i] = 0;
                clipped = 1;
                continue;
            }
            if (f >= 1.0f) {
                if (f > 1.0f) clipped = 1;
                dst[i] = INT32_MAX;
            } else if (f <= -1.0f) {
                if (f < -1.0f) clipped = 1;
                dst[i] = INT32_MIN;
            } else {
                dst[i] = (int32_t)llround((double)f * 2147483648.0);
            }
        }
    } else if (fmt == DSP_FMT_S16_LE) {
        const int16_t *in = (const int16_t *)src;
        for (size_t i = 0; i < samples; i++)
            dst[i] = (int32_t)((uint32_t)(int32_t)in[i] << 16);
    }

    if (clipped_out && clipped) *clipped_out = 1;
}
