/* STAND-IN: replace with the official handed-out header */
#ifndef PEERS_H
#define PEERS_H

#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define PEERS_MAX 16

struct peer { int fd; char nick[32]; uint8_t key[32]; time_t last_seen; };
struct peers { int listen_fd; size_t count; struct pollfd pfd[PEERS_MAX + 1]; struct peer peer[PEERS_MAX]; };

/* TODO(official header): four functions go here -- an init, peers_add,
   peers_remove and peers_poll. Their exact signatures come from the
   handed-out peers.h; they are deliberately NOT guessed here.
   Rules: slot 0 = listening socket, slot 1+i = peer[i]; peers_remove moves
   the last slot into the hole, so removal loops run downward; peers_remove
   does not close the fd; a full table makes peers_add fail and the caller
   still owns the fd; an EINTR from poll is returned to the caller. */

#endif
