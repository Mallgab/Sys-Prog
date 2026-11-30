/* net.c -- reliable I/O, TCP sockets, and whole frames on a socket. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "frame.h"
#include "net.h"

ssize_t read_all(int fd, void *buf, size_t n)
{
    uint8_t *p = buf;
    size_t done = 0;

    while (done < n) {
        ssize_t r = read(fd, p + done, n - done);
        if (r < 0) {
            if (errno == EINTR)
                continue;            /* a signal interrupted us: try again */
            return -1;
        }
        if (r == 0)
            break;                   /* the peer closed */
        done += (size_t)r;           /* a short read is normal on TCP */
    }
    return (ssize_t)done;
}

ssize_t write_all(int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    size_t done = 0;

    while (done < n) {
        ssize_t w = write(fd, p + done, n - done);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        done += (size_t)w;
    }
    return (ssize_t)done;
}

int net_listen(uint16_t port, uint16_t *actual_port)
{
    struct sockaddr_in sa;
    socklen_t len = sizeof sa;
    int one = 1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    /* A restarted chat can bind the port again at once. */
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons(port);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0 ||
        listen(fd, 16) < 0 ||
        getsockname(fd, (struct sockaddr *)&sa, &len) < 0) {
        close(fd);
        return -1;
    }
    *actual_port = ntohs(sa.sin_port);   /* the real port, also when port was 0 */
    return fd;
}

int net_connect(struct in_addr ip, uint16_t port, int timeout_ms)
{
    struct sockaddr_in sa;
    struct pollfd w;
    int err = 0;
    socklen_t elen = sizeof err;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int flags;

    if (fd < 0)
        return -1;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr = ip;
    sa.sin_port = htons(port);

    /* Non-blocking only while connecting, so we can stop after timeout_ms. */
    flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
        goto fail;
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        if (errno != EINPROGRESS)
            goto fail;
        w.fd = fd;
        w.events = POLLOUT;
        w.revents = 0;
        if (poll(&w, 1, timeout_ms) != 1) {
            errno = ETIMEDOUT;
            goto fail;
        }
        /* Writable means "finished": SO_ERROR tells success or failure. */
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0)
            goto fail;
        if (err != 0) {
            errno = err;
            goto fail;
        }
    }
    if (fcntl(fd, F_SETFL, flags) < 0)   /* blocking again for read_all/write_all */
        goto fail;
    return fd;
fail:
    err = errno;
    close(fd);
    errno = err;
    return -1;
}

/* Header + payload are built here first so a frame costs one write().
 * Owner: net.c (static storage; one thread, so one buffer is enough). */
static uint8_t g_out[FRAME_HEADER_LEN + FRAME_MAX_PAYLOAD];

int frame_send(int fd, uint8_t type, const uint8_t *payload, uint32_t len)
{
    size_t total = FRAME_HEADER_LEN + (size_t)len;

    if (len > FRAME_MAX_PAYLOAD)
        return -1;                       /* never send what we would refuse */
    frame_header_encode(g_out, type, len);
    if (len > 0)
        memcpy(g_out + FRAME_HEADER_LEN, payload, len);
    return write_all(fd, g_out, total) == (ssize_t)total ? 0 : -1;
}

int frame_recv(int fd, uint8_t *type, uint8_t **payload, uint32_t *len, int *why)
{
    uint8_t hdr[FRAME_HEADER_LEN];
    uint8_t *buf;
    ssize_t r;
    int rc;

    *payload = NULL;
    *len = 0;

    /* 1. The 12-byte header. */
    r = read_all(fd, hdr, sizeof hdr);
    if (r < 0)
        return RECV_ERROR;
    if (r < (ssize_t)sizeof hdr)
        return RECV_CLOSED;             /* closed before or inside the header */

    /* 2. Magic, version and length limit, BEFORE allocating anything. */
    rc = frame_header_decode(hdr, type, len);
    if (rc != FRAME_OK) {
        *why = rc;
        *len = 0;
        return RECV_BAD;
    }
    if (*len == 0)
        return RECV_OK;

    /* 3. The payload, into a buffer the caller will own. At most 64 KiB. */
    buf = malloc(*len);
    if (buf == NULL)
        return RECV_ERROR;
    r = read_all(fd, buf, *len);
    if (r != (ssize_t)*len) {
        free(buf);                      /* not handed out: freed here */
        *len = 0;
        return r < 0 ? RECV_ERROR : RECV_CLOSED;
    }
    *payload = buf;                     /* ownership moves to the caller */
    return RECV_OK;
}
