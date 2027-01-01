// SPDX-License-Identifier: MIT
/* wire/dsp_shm.h - shared-memory & doorbell data plane for external DSP providers (RFC-0004).
 *
 * Pure ISO C99 public header (zero daemon, ALSA, FFmpeg, or LVGL dependencies).
 * Designed for Linux 3.10.26+: uses unlinked POSIX shm_open() + ftruncate() +
 * shm_unlink() passed over AF_UNIX via SCM_RIGHTS, paired with a SOCK_SEQPACKET
 * lock-step doorbell.
 */
#ifndef PLAYER_WIRE_DSP_SHM_H
#define PLAYER_WIRE_DSP_SHM_H

#include <stddef.h>
#include <stdint.h>

#define MUSICOS_DSP_SHM_MAGIC       0x4D445350u /* "MDSP" */
#define MUSICOS_DSP_SHM_VERSION     1u
#define MUSICOS_DSP_MAX_FRAMES      4096u       /* covers 2048 @ 192 kHz & 512x4 upsampling */
#define MUSICOS_DSP_MAX_CHANNELS    2u
#define MUSICOS_DSP_BUF_BYTES       (MUSICOS_DSP_MAX_FRAMES * MUSICOS_DSP_MAX_CHANNELS * 4u)
#define MUSICOS_DSP_HDR_BYTES       64u
#define MUSICOS_DSP_SHM_TOTAL_BYTES (MUSICOS_DSP_HDR_BYTES + 2u * MUSICOS_DSP_BUF_BYTES)

typedef enum {
    DSP_FMT_S32_LE = 1, /* interleaved full-scale int32_t (mandatory baseline) */
    DSP_FMT_F32_LE = 2, /* interleaved IEEE-754 float32 in [-1.0, +1.0] */
    DSP_FMT_S16_LE = 3  /* interleaved int16_t */
} DspPcmFormat;

typedef struct {
    uint32_t magic;       /* MUSICOS_DSP_SHM_MAGIC */
    uint32_t version;     /* MUSICOS_DSP_SHM_VERSION */
    uint32_t session_id;  /* matches dsp.session_open */
    uint32_t format;      /* DspPcmFormat */
    uint32_t in_rate;     /* input sample rate (Hz) */
    uint32_t out_rate;    /* output sample rate (Hz), in_rate * rate_ratio */
    uint32_t channels;    /* 2 */
    uint32_t max_frames;  /* <= MUSICOS_DSP_MAX_FRAMES (per direction) */
    uint32_t in_offset;   /* byte offset to input PCM buffer (64-byte aligned) */
    uint32_t out_offset;  /* byte offset to output PCM buffer (64-byte aligned) */
    uint32_t reserved[6];
} MusicosDspShmHeader;

#define DSP_BLOCK_FLAG_RESET   (1u << 0) /* flush internal filter/delay state before processing */
#define DSP_BLOCK_FLAG_DRAIN   (1u << 1) /* zero-padded EOF tail drain */
#define DSP_BLOCK_FLAG_BYPASS  (1u << 2) /* pass input cleanly while keeping state warm */

#define DSP_RSP_FLAG_BYPASSED  (1u << 0) /* provider passed audio unmodified */
#define DSP_RSP_FLAG_CLIPPED   (1u << 1) /* provider clamped output peaks */

typedef struct {
    uint32_t session_id;
    uint32_t seq;
    uint32_t frames;      /* 1..max_frames (exact fixed_block_frames when fixed mode) */
    uint32_t flags;
    uint64_t param_gen;   /* latest committed control-plane config generation */
} DspBlockReq;

typedef struct {
    uint32_t session_id;
    uint32_t seq;
    uint32_t out_frames;     /* in_frames * rate_ratio (<= max_frames) */
    uint32_t latency_frames; /* current algorithmic delay in out_rate frames */
    int32_t  status;         /* 0 = OK, <0 = provider error (host falls back) */
    uint32_t flags;
} DspBlockRsp;

typedef struct {
    void *map;
    size_t size;
    int fd;
} DspShmRegion;

/* Validate header invariants and buffer bounds against mapped_size.
 * Returns 0 if valid, -1 otherwise. */
int dsp_shm_validate_header(const MusicosDspShmHeader *hdr, size_t mapped_size);

/* Host side: create an unlinked POSIX SHM region, populate MusicosDspShmHeader,
 * and mmap it read-write.  On success, out->fd is valid for SCM_RIGHTS transfer
 * and out->map is mapped.  Returns 0 on success, -1 on error (errno set). */
int dsp_shm_create_unlinked(uint32_t session_id,
                            uint32_t format,
                            uint32_t in_rate,
                            uint32_t out_rate,
                            uint32_t channels,
                            uint32_t max_frames,
                            DspShmRegion *out);

/* Provider side: validate fstat size, mmap an fd received via SCM_RIGHTS, and
 * validate MusicosDspShmHeader.  On success, out takes ownership of fd (closed
 * by dsp_shm_unmap).  On failure, caller retains fd ownership. */
int dsp_shm_map_fd(int fd, size_t expected_size, DspShmRegion *out);

/* Unmap and close fd. Safe to call on zeroed or already-unmapped regions. */
void dsp_shm_unmap(DspShmRegion *r);

/* Accessors into a validated DspShmRegion (NULL if r->map is NULL). */
MusicosDspShmHeader *dsp_shm_header(const DspShmRegion *r);
void *dsp_shm_in_buf(const DspShmRegion *r);
void *dsp_shm_out_buf(const DspShmRegion *r);

/* SCM_RIGHTS helpers over AF_UNIX sockets.
 * dsp_scm_send_fds sends >= 1 payload byte plus optional fds (nfds <= 4).
 * Returns bytes sent (>0) or -1 on error (errno set). */
int dsp_scm_send_fds(int sock_fd, const void *buf, size_t len,
                     const int *fds, size_t nfds);

/* Receive payload bytes and optional SCM_RIGHTS fds (marked FD_CLOEXEC).
 * Returns >0 bytes read, 0 on EOF, or -1 on error (errno set). */
int dsp_scm_recv_fds(int sock_fd, void *buf, size_t cap,
                     int *fds, size_t max_fds, size_t *out_nfds);

/* Lock-step SOCK_SEQPACKET doorbell helpers.
 * Return 0 on success, -ETIMEDOUT on timeout, -EPIPE on peer hangup/EOF,
 * -EPROTO on malformed packet size, or -errno. */
int dsp_doorbell_send_req(int fd, const DspBlockReq *req);
int dsp_doorbell_recv_req(int fd, DspBlockReq *req, int timeout_ms);
int dsp_doorbell_send_rsp(int fd, const DspBlockRsp *rsp);
int dsp_doorbell_recv_rsp(int fd, DspBlockRsp *rsp, int timeout_ms);

/* PCM wire conversion helpers. */
size_t dsp_pcm_bytes_per_sample(DspPcmFormat fmt);

/* Convert interleaved S32_LE frames into wire format with optional linear gain
 * (pass 1.0f for unity; <= 0.0f treated as unity). */
void dsp_pcm_s32_to_wire(const int32_t *src, void *dst, size_t frames,
                         uint32_t channels, DspPcmFormat fmt, float gain_linear);

/* Convert wire format back to interleaved S32_LE.
 * For DSP_FMT_F32_LE, NaN/Inf are sanitized to 0 and samples outside [-1,+1]
 * are clamped; if clipped_out != NULL it is set to 1 when clamping or non-finite
 * sanitization occurred. */
void dsp_pcm_wire_to_s32(const void *src, int32_t *dst, size_t frames,
                         uint32_t channels, DspPcmFormat fmt, int *clipped_out);

#endif /* PLAYER_WIRE_DSP_SHM_H */
