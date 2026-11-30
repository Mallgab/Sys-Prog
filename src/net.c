/* net.c -- reliable I/O, TCP sockets, and whole frames on a socket. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "crypto.h"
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
    if (fcntl(fd, F_SETFL, flags) < 0)   /* blocking again (reads come after poll) */
        goto fail;
    return fd;
fail:
    err = errno;
    close(fd);
    errno = err;
    return -1;
}

/* The key from --key, or none with --plain. Owner: net.c; wiped by
 * net_set_key(NULL) at shutdown. */
static uint8_t g_key[CRYPTO_KEY_LEN];
static int g_have_key = 0;

void net_set_key(const uint8_t *key)
{
    if (key != NULL) {
        memcpy(g_key, key, sizeof g_key);
        g_have_key = 1;
    } else {
        chat_wipe(g_key, sizeof g_key);
        g_have_key = 0;
    }
}

/* Header + payload are built here first, then copied to a peer's output
 * buffer. Owner: net.c (static storage; one thread, so one buffer is enough). */
static uint8_t g_out[FRAME_HEADER_LEN + FRAME_MAX_PAYLOAD];

const uint8_t *frame_build(uint8_t type, const uint8_t *payload, uint32_t len,
                           size_t *total)
{
    size_t wire_len = (size_t)len + (g_have_key ? CRYPTO_OVERHEAD : 0);

    if (wire_len > FRAME_MAX_PAYLOAD)
        return NULL;                     /* never send what we would refuse */
    frame_header_encode(g_out, type, (uint32_t)wire_len);
    if (g_have_key) {
        /* The header is the associated data: authenticated, not encrypted. */
        if (chat_seal(g_key, g_out, FRAME_HEADER_LEN, payload, len,
                      g_out + FRAME_HEADER_LEN) != 0)
            return NULL;
    } else if (len > 0) {
        memcpy(g_out + FRAME_HEADER_LEN, payload, len);
    }
    *total = FRAME_HEADER_LEN + wire_len;
    return g_out;
}

/* Copies or (with a key) opens the payload of one complete frame.
 * wire points into the caller's buffer (borrowed). On RECV_OK *payload is a
 * malloc'd copy of the plaintext, owned by the caller (NULL when empty). */
static int take_payload(const uint8_t hdr[FRAME_HEADER_LEN], const uint8_t *wire,
                        uint8_t **payload, uint32_t *len, int *why)
{
    uint32_t plain_len = *len;
    uint8_t empty[1];                    /* target for an empty plaintext */
    uint8_t *plain;

    if (g_have_key) {
        if (*len < CRYPTO_OVERHEAD) {    /* no room for nonce + MAC */
            *why = FRAME_BAD_MAC;
            return RECV_BAD;
        }
        plain_len = *len - CRYPTO_OVERHEAD;
    }
    plain = plain_len > 0 ? malloc(plain_len) : NULL;
    if (plain_len > 0 && plain == NULL)
        return RECV_ERROR;
    if (g_have_key) {
        if (chat_open(g_key, hdr, FRAME_HEADER_LEN, wire, *len,
                      plain != NULL ? plain : empty) != 0) {
            free(plain);
            *why = FRAME_BAD_MAC;
            return RECV_BAD;
        }
    } else if (plain_len > 0) {
        memcpy(plain, wire, plain_len);
    }
    *payload = plain;                    /* ownership moves to the caller */
    *len = plain_len;
    return RECV_OK;
}

int frame_parse(const uint8_t *buf, size_t avail, uint8_t *type, uint8_t **payload,
                uint32_t *len, size_t *used, int *why)
{
    int rc;

    *payload = NULL;
    *len = 0;
    *used = 0;

    /* 1. The 12-byte header. */
    if (avail < FRAME_HEADER_LEN)
        return RECV_MORE;

    /* 2. Magic, version and length limit, as soon as the header is there:
     *    a frame claiming 0xFFFFFFFF bytes is refused before we wait for it
     *    or allocate anything. */
    rc = frame_header_decode(buf, type, len);
    if (rc != FRAME_OK) {
        *why = rc;
        *len = 0;
        return RECV_BAD;
    }

    /* 3. The payload: wait until all of it is in the buffer. */
    if (avail - FRAME_HEADER_LEN < *len)
        return RECV_MORE;
    *used = FRAME_HEADER_LEN + (size_t)*len;
    rc = take_payload(buf, buf + FRAME_HEADER_LEN, payload, len, why);
    if (rc != RECV_OK) {
        *len = 0;
        *used = 0;
    }
    return rc;
}
