/* peers.c -- the fixed peer table: slot 0 = listening socket,
 * slot 1+i = peer[i]. No allocation: the table lives wherever the caller
 * put struct peers (chat.c keeps it on main's stack). */
#include <poll.h>
#include <string.h>
#include <time.h>

#include "peers_api.h"

void peers_init(struct peers *p, int listen_fd)
{
    memset(p, 0, sizeof *p);
    p->listen_fd = listen_fd;
    p->count = 0;
    p->pfd[0].fd = listen_fd;
    p->pfd[0].events = POLLIN;
    for (size_t i = 1; i <= PEERS_MAX; i++)
        p->pfd[i].fd = -1;
}

int peers_add(struct peers *p, int fd)
{
    size_t i;

    if (p->count >= PEERS_MAX)
        return -1;
    i = p->count;
    memset(&p->peer[i], 0, sizeof p->peer[i]);   /* nick "" = no HELLO yet */
    p->peer[i].fd = fd;
    p->peer[i].last_seen = time(NULL);
    p->pfd[1 + i].fd = fd;
    p->pfd[1 + i].events = POLLIN;
    p->pfd[1 + i].revents = 0;
    p->count++;
    return (int)i;
}

void peers_remove(struct peers *p, size_t i)
{
    size_t last = p->count - 1;

    if (i != last) {
        p->peer[i] = p->peer[last];       /* the last peer fills the hole */
        p->pfd[1 + i] = p->pfd[1 + last];
    }
    memset(&p->peer[last], 0, sizeof p->peer[last]);
    p->pfd[1 + last].fd = -1;
    p->pfd[1 + last].events = 0;
    p->pfd[1 + last].revents = 0;
    p->count--;
}

int peers_poll(struct peers *p, struct pollfd *extra, int timeout_ms)
{
    struct pollfd fds[PEERS_MAX + 2];
    nfds_t n = 0;
    int r;

    for (size_t i = 0; i <= p->count; i++)
        fds[n++] = p->pfd[i];
    if (extra != NULL)
        fds[n++] = *extra;          /* poll() skips it when extra->fd < 0 */

    r = poll(fds, n, timeout_ms);
    if (r < 0)
        return -1;                  /* EINTR: the caller checks its flag */

    for (size_t i = 0; i <= p->count; i++)
        p->pfd[i].revents = fds[i].revents;
    if (extra != NULL)
        extra->revents = fds[n - 1].revents;
    return r;
}
