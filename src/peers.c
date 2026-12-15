/* peers.c -- the fixed-size table of TCP connections and their buffers. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "peers.h"

void peers_init(struct peers *ps)
{
    memset(ps, 0, sizeof *ps);
}

/* A new entry starts with no buffers (in = out = NULL). */
struct peer *peers_add(struct peers *ps, int fd, uint32_t id)
{
    struct peer *p;

    if (ps->count >= PEERS_MAX)
        return NULL;
    p = &ps->list[ps->count++];
    memset(p, 0, sizeof *p);
    p->fd = fd;
    p->id = id;
    return p;
}

struct peer *peers_find_fd(struct peers *ps, int fd)
{
    for (int i = 0; i < ps->count; i++)
        if (ps->list[i].fd == fd)
            return &ps->list[i];
    return NULL;
}

struct peer *peers_find_id(struct peers *ps, uint32_t id)
{
    for (int i = 0; i < ps->count; i++)
        if (ps->list[i].id == id)
            return &ps->list[i];
    return NULL;
}

/* The input buffer is allocated on the first read. It always has room:
 * frame_parse refuses headers longer than one frame, and whole frames are
 * consumed. EINTR or EAGAIN means "nothing now", not an error. */
ssize_t peer_read(struct peer *p)
{
    ssize_t r;

    if (p->in == NULL) {
        p->in = malloc(PEER_IN_SIZE);
        if (p->in == NULL)
            return -1;
    }
    r = read(p->fd, p->in + p->in_len, PEER_IN_SIZE - p->in_len);
    if (r < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
        return 1;
    if (r > 0)
        p->in_len += (size_t)r;
    return r;
}

void peer_consume(struct peer *p, size_t n)
{
    memmove(p->in, p->in + n, p->in_len - n);
    p->in_len -= n;
}

/* The buffer doubles as needed, up to PEER_OUT_MAX. */
int peer_queue(struct peer *p, const uint8_t *bytes, size_t n)
{
    if (n == 0)
        return 0;
    if (n > PEER_OUT_MAX - p->out_len)
        return -1;
    if (p->out_len + n > p->out_cap) {
        size_t cap = p->out_cap ? p->out_cap : 4096;
        uint8_t *bigger;
        while (cap < p->out_len + n)
            cap *= 2;
        bigger = realloc(p->out, cap);
        if (bigger == NULL)
            return -1;
        p->out = bigger;
        p->out_cap = cap;
    }
    memcpy(p->out + p->out_len, bytes, n);
    p->out_len += n;
    return 0;
}

/* MSG_DONTWAIT: send what fits now; EAGAIN means the socket is full, so
 * the rest stays buffered until POLLOUT. */
int peer_flush(struct peer *p)
{
    size_t done = 0;

    while (done < p->out_len) {
        ssize_t w = send(p->fd, p->out + done, p->out_len - done, MSG_DONTWAIT);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            return -1;
        }
        done += (size_t)w;
    }
    if (done > 0) {
        memmove(p->out, p->out + done, p->out_len - done);
        p->out_len -= done;
    }
    return 0;
}

/* The last entry fills the hole, so the table has no gaps. */
void peers_remove(struct peers *ps, struct peer *p)
{
    struct peer *last = &ps->list[ps->count - 1];

    free(p->out);
    free(p->in);
    close(p->fd);
    if (p != last)
        *p = *last;
    ps->count--;
}
