// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Linux sendfile(out, in, offset, count) between two files, as a copy loop.
// Darwin's own sendfile only sends a file to a socket.
#pragma once
#include <sys/types.h>
#include <unistd.h>
static inline ssize_t pd_linux_sendfile(int out_fd, int in_fd, off_t* offset, size_t count) {
  char buf[16384];
  ssize_t total = 0;
  off_t pos = offset ? *offset : 0;
  while ((size_t)total < count) {
    size_t want = count - (size_t)total;
    if (want > sizeof(buf)) {
      want = sizeof(buf);
    }
    ssize_t got = offset ? pread(in_fd, buf, want, pos) : read(in_fd, buf, want);
    if (got <= 0) {
      break;
    }
    ssize_t put = write(out_fd, buf, (size_t)got);
    if (put != got) {
      return -1;
    }
    total += got;
    pos += got;
  }
  if (offset) {
    *offset = pos;
  }
  return total;
}
#define sendfile pd_linux_sendfile
