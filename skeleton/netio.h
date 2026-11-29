/* STAND-IN: replace with the official handed-out header */
#ifndef NETIO_H
#define NETIO_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "frame.h"

#define FRAME_OK   0     /* one whole frame moved */
#define FRAME_EOF  1     /* the peer closed at a frame boundary */
#define FRAME_ERR (-1)   /* a system call failed, errno is set */
#define FRAME_BAD (-2)   /* protocol violation; close the connection */

ssize_t read_all(int fd, void *buf, size_t n);
ssize_t write_all(int fd, const void *buf, size_t n);
int frame_read(int fd, struct frame *out, uint8_t *payload_buf, size_t buf_len);
int frame_write(int fd, const struct frame *f);

#endif
