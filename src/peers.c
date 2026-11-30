/* peers.c -- the fixed-size table of TCP connections and their output. */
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

struct peer *peers_add(struct peers *ps, int fd, uint32_t id)
{
    struct peer *p;

    if (ps->count >= PEERS_MAX)
        return NULL;
    p = &ps->list[ps->count++];
    memset(p, 0, sizeof *p);     /* out = NULL, no transfers */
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

ssize_t peer_read(struct peer *p)
{
    ssize_t r;

    if (p->in == NULL) {
        p->in = malloc(PEER_IN_SIZE);       /* the entry owns it from now on */
        if (p->in == NULL)
            return -1;
    }
    /* The buffer always has room: frame_parse refuses a header that claims
     * more than one frame can hold, and complete frames are consumed. */
    r = read(p->fd, p->in + p->in_len, PEER_IN_SIZE - p->in_len);
    if (r < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
        return 1;                           /* nothing now: not an error */
    if (r > 0)
        p->in_len += (size_t)r;
    return r;
}

void peer_consume(struct peer *p, size_t n)
{
    memmove(p->in, p->in + n, p->in_len - n);
    p->in_len -= n;
}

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
        bigger = realloc(p->out, cap);      /* the entry keeps owning it */
        if (bigger == NULL)
            return -1;
        p->out = bigger;
        p->out_cap = cap;
    }
    memcpy(p->out + p->out_len, bytes, n);
    p->out_len += n;
    return 0;
}

int peer_flush(struct peer *p)
{
    size_t done = 0;

    while (done < p->out_len) {
        ssize_t w = send(p->fd, p->out + done, p->out_len - done, MSG_DONTWAIT);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;                       /* the socket is full: later */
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

void peers_remove(struct peers *ps, struct peer *p)
{
    struct peer *last = &ps->list[ps->count - 1];

    xfer_out_stop(&p->send);
    xfer_in_abort(&p->recv);
    free(p->out);
    free(p->in);
    close(p->fd);
    if (p != last)
        *p = *last;              /* the last entry fills the hole */
    ps->count--;
}
