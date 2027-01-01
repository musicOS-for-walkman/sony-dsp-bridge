// SPDX-License-Identifier: MIT
/* wire/dsp_proto.h - control-plane framing & validation for external DSP providers (RFC-0004).
 *
 * Pure ISO C99 public header (zero daemon, ALSA, FFmpeg, or LVGL dependencies).
 */
#ifndef PLAYER_WIRE_DSP_PROTO_H
#define PLAYER_WIRE_DSP_PROTO_H

#include <stddef.h>
#include <stdint.h>

#include "dsp_shm.h"

#define DSP_PROTO_VERSION       1
#define DSP_MAX_PROVIDERS       8
#define DSP_MAX_EFFECTS         8
#define DSP_MAX_PARAMS          16
#define DSP_MAX_ENUM            8
#define DSP_CTRL_MAX_LINE       65536u
#define DSP_CTRL_MAX_FDS        4u

#define DSP_BLOCK_WATCHDOG_MS   50
#define DSP_START_TIMEOUT_MS    4000
#define DSP_CTRL_TIMEOUT_MS     1000

/* Monotonic clock in milliseconds (CLOCK_MONOTONIC; 0 on WASM). */
uint64_t dsp_monotonic_ms(void);

/* Identifier validation per RFC-0004 §5.3 & §8:
 *   dsp_id_valid:  ^[a-z0-9][a-z0-9_-]{0,31}$
 *   dsp_key_valid: ^[a-zA-Z0-9][a-zA-Z0-9._-]{0,47}$ */
int dsp_id_valid(const char *s);
int dsp_key_valid(const char *s);

/* Format string conversion ("s32le", "f32le", "s16le").
 * dsp_format_parse returns 0 on unknown format. */
const char *dsp_format_name(DspPcmFormat fmt);
DspPcmFormat dsp_format_parse(const char *name);

/* Route token validation ("wired", "bt", "airplay", "sim"). */
int dsp_route_valid(const char *route);

/* Validate frozen session contract bounds (returns 0 if valid, -1 otherwise). */
int dsp_spec_validate(uint32_t in_rate, uint32_t out_rate,
                      uint32_t channels, DspPcmFormat fmt,
                      uint32_t fixed_block_frames, uint32_t max_frames);

/* Validate a data-plane DspBlockRsp against the in-flight request and frozen
 * session contract. Returns 0 if valid, -1 on any violation or provider error. */
int dsp_rsp_validate(const DspBlockReq *req, const DspBlockRsp *rsp,
                     uint32_t rate_ratio, uint32_t max_frames);

/* Buffered NDJSON control-plane connection (supports SCM_RIGHTS alongside lines). */
typedef struct {
    int fd;
    char rx_buf[DSP_CTRL_MAX_LINE];
    size_t rx_len;
    int pending_fds[DSP_CTRL_MAX_FDS];
    size_t pending_nfds;
} DspCtrlConn;

void dsp_ctrl_init(DspCtrlConn *c, int fd);
void dsp_ctrl_close_pending_fds(DspCtrlConn *c);

/* Send one NDJSON line (appends '\n' if absent), optionally attaching fds via
 * SCM_RIGHTS on the first chunk. Returns 0 on success, -ETIMEDOUT, -EPIPE, or -errno. */
int dsp_ctrl_send_line(int fd, const char *json, size_t len,
                       const int *fds, size_t nfds, int timeout_ms);

/* Receive one '\n'-delimited NDJSON line (stripped of '\r'/'\n', NUL-terminated).
 * Transfers any SCM_RIGHTS fds queued for the connection into out_fds (or closes
 * them if out_fds == NULL / max_fds == 0).
 * Returns line length (>= 0) on success, -ETIMEDOUT, -EPIPE (EOF), -EMSGSIZE, or -errno. */
int dsp_ctrl_recv_line(DspCtrlConn *c, char *out, size_t out_cap,
                       int *out_fds, size_t max_fds, size_t *out_nfds,
                       int timeout_ms);

#endif /* PLAYER_WIRE_DSP_PROTO_H */
