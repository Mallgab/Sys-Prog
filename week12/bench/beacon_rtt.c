/* beacon_rtt.c -- PERFORMANCE.md measurement 1: beacon round trip over
 * loopback. A child process echoes beacons; the parent sends one, waits for
 * it to come back, and repeats. Both sides run beacon_parse, like chat does.
 *
 * usage: beacon_rtt [ROUNDS]     prints: rtt_us=<mean microseconds>
 *
 * No allocation: the two 80-byte buffers live on the stack. */
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>

#include "discovery.h"

/* UDP socket bound to 127.0.0.1 on a port the kernel picks. */
static int udp_loopback(struct sockaddr_in *bound)
{
    socklen_t len = sizeof *bound;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0)
        return -1;
    memset(bound, 0, sizeof *bound);
    bound->sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &bound->sin_addr);  /* no INADDR_LOOPBACK in strict POSIX */
    bound->sin_port = 0;
    if (bind(fd, (struct sockaddr *)bound, sizeof *bound) < 0 ||
        getsockname(fd, (struct sockaddr *)bound, &len) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Child: receive a beacon, check it, send it back. ROUNDS times. */
static int echo_loop(int fd, long rounds)
{
    uint8_t buf[BEACON_LEN + 1];          /* +1: a longer datagram is visible */
    struct sockaddr_in from;
    struct beacon b;

    for (long i = 0; i < rounds; i++) {
        socklen_t from_len = sizeof from;
        ssize_t r = recvfrom(fd, buf, sizeof buf, 0,
                             (struct sockaddr *)&from, &from_len);
        if (r < 0) {
            if (errno == EINTR) { i--; continue; }
            return 1;
        }
        if (beacon_parse(buf, (size_t)r, &b) != 0)
            return 1;
        if (sendto(fd, buf, (size_t)r, 0, (struct sockaddr *)&from,
                   from_len) != r)
            return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    long rounds = argc > 1 ? strtol(argv[1], NULL, 10) : 10000;
    struct sockaddr_in a_addr, b_addr;
    uint8_t out[BEACON_LEN], in[BEACON_LEN + 1];
    struct beacon me, got;
    struct timespec t0, t1;
    int a, b, status;
    pid_t pid;

    if (rounds <= 0)
        return 2;
    a = udp_loopback(&a_addr);
    b = udp_loopback(&b_addr);
    if (a < 0 || b < 0) {
        perror("beacon_rtt: socket");
        return 1;
    }

    pid = fork();
    if (pid < 0) {
        perror("beacon_rtt: fork");
        return 1;
    }
    if (pid == 0) {
        close(a);
        _exit(echo_loop(b, rounds));
    }
    close(b);

    memset(&me, 0, sizeof me);
    me.tcp_port = 47475;
    strcpy(me.nick, "bench");

    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (long i = 0; i < rounds; i++) {
        ssize_t r;
        me.instance_id = (uint32_t)i;     /* each round is a different beacon */
        beacon_build(out, &me);
        if (sendto(a, out, sizeof out, 0, (struct sockaddr *)&b_addr,
                   sizeof b_addr) != (ssize_t)sizeof out) {
            perror("beacon_rtt: sendto");
            return 1;
        }
        do {
            r = recv(a, in, sizeof in, 0);
        } while (r < 0 && errno == EINTR);
        if (r < 0 || beacon_parse(in, (size_t)r, &got) != 0 ||
            got.instance_id != (uint32_t)i) {
            fprintf(stderr, "beacon_rtt: bad echo in round %ld\n", i);
            return 1;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);

    waitpid(pid, &status, 0);
    close(a);
    {
        double us = (double)(t1.tv_sec - t0.tv_sec) * 1e6 +
                    (double)(t1.tv_nsec - t0.tv_nsec) / 1e3;
        printf("rtt_us=%.2f\n", us / (double)rounds);
    }
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : 1;
}
