// SPDX-License-Identifier: MIT
/* session.h - one open audio stream and the thread that processes it. */
#ifndef BRIDGE_SESSION_H
#define BRIDGE_SESSION_H

#include "plan.h"

typedef struct Session Session;

typedef struct {
    uint32_t id, in_rate, out_rate, max_frames;
} SessionSpec;

/* Starts the audio thread.  On success the session owns both descriptors; on
 * failure it returns NULL, sets *error and the caller still owns them. */
Session *session_open(const SessionSpec *spec, const Plan *plan, const Settings *s,
                      int shm_fd, int data_fd, const char **error);

/* Takes effect at the next block.  Only for a plan with the same ratio. */
void session_apply(Session *s, const Plan *plan, const Settings *settings);
void session_reset(Session *s);
uint32_t session_latency(const Session *s, const Plan *plan);
uint32_t session_ratio(const Session *s);
uint32_t session_id(const Session *s);
void session_close(Session *s);

#endif
