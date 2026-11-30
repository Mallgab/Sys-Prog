/* peers.c -- the fixed-size table of TCP connections. No allocation. */
#include <string.h>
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

void peers_remove(struct peers *ps, struct peer *p)
{
    struct peer *last = &ps->list[ps->count - 1];

    close(p->fd);
    if (p != last)
        *p = *last;              /* the last entry fills the hole */
    ps->count--;
}
