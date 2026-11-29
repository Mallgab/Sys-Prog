/* peers_api.h -- MY stand-in declarations for the four peers.h functions.
 *
 * The official peers.h declares an init, peers_add, peers_remove and
 * peers_poll, but I don't have it yet, so these signatures are my guess.
 * When the official header arrives: delete this file, include peers.h only,
 * and adjust peers.c and chat.c to the official signatures. */
#ifndef PEERS_API_H
#define PEERS_API_H

#include <poll.h>
#include <stddef.h>

#include "peers.h"

/* Empties the table; slot 0 watches listen_fd for POLLIN. */
void peers_init(struct peers *p, int listen_fd);

/* Appends fd as peer[count]. Returns its index, or -1 if the table is full
 * (then the caller still owns fd and must close it). */
int peers_add(struct peers *p, int fd);

/* Removes peer[i] by moving the LAST peer into the hole, so a loop that
 * removes while iterating must run downward. Does NOT close the fd. */
void peers_remove(struct peers *p, size_t i);

#define PEERS_EXTRA_MAX 4

/* poll()s slot 0, every peer and nextra extra descriptors (stdin, the UDP
 * beacon socket; an fd of -1 means "skip"). Copies revents back into
 * p->pfd[] and extra[]. nextra must be <= PEERS_EXTRA_MAX.
 * Returns poll()'s result; -1 with errno EINTR goes back to the caller. */
int peers_poll(struct peers *p, struct pollfd *extra, size_t nextra,
               int timeout_ms);

#endif
