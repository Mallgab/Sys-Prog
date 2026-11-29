/* mesh.h -- rung 2: turning heard beacons into connections.
 *
 * mesh.c decides; chat.c acts. mesh.c owns the discovery state (the UDP
 * socket, our id and beacon, the known-instance list) and decides who
 * connects, which connection belongs to which instance (dedup), and when an
 * instance has expired. chat.c owns every TCP socket and the peer table;
 * mesh.c asks it to connect, add or drop a connection through the four
 * chat.c functions declared at the bottom. */
#ifndef MESH_H
#define MESH_H

#include <netinet/in.h>
#include <stddef.h>

#include "peers.h"

/* ---- provided by mesh.c, called from chat.c's main loop ---- */

/* Picks a random instance id, opens UDP 47474 and builds our beacon.
 * override: NULL (broadcast on every interface) or an address that must
 * stay valid for the whole run (chat.c passes &options.broadcast on main's
 * stack). If anything fails, discovery is off and mesh_fd() returns -1;
 * the chat still works with --connect. */
void mesh_start(const char *nick, int port, const struct in_addr *override);

int  mesh_fd(void);              /* the UDP socket for poll(), or -1 */
long mesh_next_beacon_ms(void);  /* when the next beacon is due */

/* Once per loop pass: send a beacon if one is due, expire instances not
 * heard for 10 s (closing their connection). */
void mesh_tick(struct peers *p);

/* The UDP socket is readable: take one datagram, and link or connect. */
void mesh_handle_beacon(struct peers *p);

/* chat.c is closing fd: print the one loss line (why = "closed", "bye",
 * "reject"; NULL = our own shutdown, no line) and never reconnect to that
 * instance. Does nothing if fd belongs to no instance. */
void mesh_forget_fd(int fd, const char *why);

void mesh_stop(void);            /* closes the UDP socket */

/* ---- provided by chat.c, called from mesh.c ---- */

long now_ms(void);                                 /* monotonic clock */
int  connect_peer(const struct sockaddr_in *sa);   /* fd (caller owns) or -1 */
int  add_connection(struct peers *p, int fd);      /* takes fd; 0 or -1 */
void drop_peer(struct peers *p, size_t i, const char *why);  /* closes it */

#endif
