/* netio.c -- everything that moves bytes through a file descriptor:
 * read_all, write_all, the seven-step decoder (frame_read_report and
 * frame_read) and frame_write. */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <unistd.h>

#include "netio.h"
#include "proto.h"

/* Reads exactly n bytes unless the peer closes first.
 * Returns n on success; the short count (0..n-1) if the peer closed
 * (0 = clean end before the first byte); -1 on error with errno set.
 * Retries on EINTR. Blocks: only call it on a descriptor that poll()
 * reported readable, and accept that it waits for the rest of the bytes. */
ssize_t read_all(int fd, void *buf, size_t n)
{
    unsigned char *p = buf;
    size_t got = 0;

    while (got < n) {
        ssize_t r = read(fd, p + got, n - got);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (r == 0)
            break;              /* peer closed: return what we have */
        got += (size_t)r;
    }
    return (ssize_t)got;
}

/* Writes all n bytes. Returns n, or -1 on error with errno set
 * (EPIPE when the peer is gone; SIGPIPE is ignored at start-up).
 * Retries on EINTR and after short writes. */
ssize_t write_all(int fd, const void *buf, size_t n)
{
    const unsigned char *p = buf;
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

/* The decoder. See proto.h for the contract. */
int frame_read_report(int fd, struct frame *out, uint8_t *buf, size_t buf_len,
                      char *line, size_t line_len)
{
    uint8_t hdr[FRAME_HEADER_LEN];
    ssize_t got;

    line[0] = '\0';

    /* Step 1: the 12-byte header. 0 bytes is a clean end, not a reject. */
    got = read_all(fd, hdr, FRAME_HEADER_LEN);
    if (got < 0)
        return FRAME_ERR;
    if (got == 0)
        return FRAME_EOF;
    if (got < FRAME_HEADER_LEN) {
        snprintf(line, line_len, "REJECT reason=truncated want=%d got=%zd",
                 FRAME_HEADER_LEN, got);
        return FRAME_BAD;
    }

    /* Steps 2-5: magic, version, assemble payload_len, length limit.
     * Nothing has been allocated and no payload byte has been read yet. */
    if (frame_header_check(hdr, out, line, line_len) != 0)
        return FRAME_BAD;
    if (out->payload_len > buf_len) {
        /* Only reachable if a caller passes a buffer smaller than the
         * protocol maximum; refuse rather than overflow it. */
        snprintf(line, line_len, "REJECT reason=payload_len got=%" PRIu32
                 " max=%zu", out->payload_len, buf_len);
        return FRAME_BAD;
    }

    /* Step 6: the payload, into the caller's fixed buffer. */
    got = read_all(fd, buf, out->payload_len);
    if (got < 0)
        return FRAME_ERR;
    if ((size_t)got < out->payload_len) {
        snprintf(line, line_len, "REJECT reason=truncated want=%" PRIu32
                 " got=%zd", out->payload_len, got);
        return FRAME_BAD;
    }
    out->payload = buf;

    /* Step 7: an unknown type is ignored, and the connection stays open. */
    if (!frame_type_known(out->type))
        snprintf(line, line_len, "IGNORE type=0x%02x payload_len=%" PRIu32,
                 (unsigned)out->type, out->payload_len);
    else
        snprintf(line, line_len, "OK type=0x%02x payload_len=%" PRIu32,
                 (unsigned)out->type, out->payload_len);
    return FRAME_OK;
}

/* netio.h contract: the same decoder without the printable line. */
int frame_read(int fd, struct frame *out, uint8_t *payload_buf, size_t buf_len)
{
    char line[REPORT_LINE_MAX];
    return frame_read_report(fd, out, payload_buf, buf_len, line, sizeof line);
}

/* Encoding buffer for outgoing frames. Owner: this file (static storage,
 * never allocated or freed). One thread, so one buffer is enough. Encoding
 * header and payload together means ONE write() per frame instead of two
 * small ones (see notes.md, tcp-two-writes). */
static uint8_t g_wire[FRAME_HEADER_LEN + FRAME_MAX_PAYLOAD];

int frame_write(int fd, const struct frame *f)
{
    int n = frame_encode(f, g_wire, sizeof g_wire);
    if (n < 0) {
        errno = EINVAL;
        return FRAME_ERR;
    }
    if (write_all(fd, g_wire, (size_t)n) != n)
        return FRAME_ERR;
    return FRAME_OK;
}
