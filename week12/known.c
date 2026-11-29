/* known.c -- lookups in the discovery peer list. See known.h. */
#include <string.h>

#include "known.h"

struct known *known_find_id(struct known_list *l, uint32_t id)
{
    for (int i = 0; i < KNOWN_MAX; i++)
        if (l->k[i].used && l->k[i].id == id)
            return &l->k[i];
    return NULL;
}

struct known *known_find_fd(struct known_list *l, int fd)
{
    if (fd < 0)
        return NULL;
    for (int i = 0; i < KNOWN_MAX; i++)
        if (l->k[i].used && l->k[i].fd == fd)
            return &l->k[i];
    return NULL;
}

struct known *known_add(struct known_list *l, const struct beacon *b,
                        struct in_addr ip, long now_ms)
{
    for (int i = 0; i < KNOWN_MAX; i++) {
        struct known *k = &l->k[i];
        if (k->used)
            continue;
        memset(k, 0, sizeof *k);
        k->used = 1;
        k->id = b->instance_id;
        k->ip = ip;
        k->port = b->tcp_port;
        memcpy(k->nick, b->nick, sizeof k->nick);
        k->last_heard_ms = now_ms;
        k->fd = -1;
        k->state = KNOWN_SEEN;
        return k;
    }
    return NULL;
}

void known_remove(struct known *k)
{
    memset(k, 0, sizeof *k);
    k->fd = -1;
}
