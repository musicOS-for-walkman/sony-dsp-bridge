// SPDX-License-Identifier: MIT
#ifndef BRIDGE_SHA256_H
#define BRIDGE_SHA256_H

/* Writes the file's SHA-256 as 64 hex digits plus a NUL.  0 on success. */
int sha256_file(const char *path, char hex[65]);

#endif
