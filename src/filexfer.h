/* filexfer.h -- sending and receiving files (/file PATH).
 *
 * The sender keeps one struct xfer_out per peer and makes one frame at a
 * time: FILE_BEGIN, then one FILE_DATA of at most 32 KiB per loop pass,
 * then FILE_END with the BLAKE2b-256 hash of everything it read. So a big
 * file never stops the chat: other frames go out between the chunks.
 *
 * The receiver keeps one struct xfer_in per peer, writes downloads/<name>
 * (never overwriting: an existing name gets "-1", "-2", ... before its
 * extension), and checks size and hash at FILE_END. A file that fails, or
 * whose sender disconnects, is deleted again.
 *
 * This file knows nothing about sockets; main.c sends what it produces. */
#ifndef FILEXFER_H
#define FILEXFER_H

#include <stddef.h>
#include <stdint.h>

#include "frame.h"
#include "monocypher.h"

#define DOWNLOAD_DIR "downloads"
#define XFER_PATH_MAX (sizeof DOWNLOAD_DIR + FILE_NAME_MAX + 8)   /* + "/" + "-999" */

enum xfer_out_step { XO_BEGIN, XO_DATA, XO_END };

/* A file going to one peer. active == 0: nothing to send. */
struct xfer_out {
    int active;
    int fd;                        /* the open file; owned here, closed by xfer_out_stop */
    uint32_t id;
    char name[FILE_NAME_MAX + 1];  /* the base name the receiver sees */
    uint64_t size;                 /* announced in FILE_BEGIN */
    uint64_t sent;                 /* data bytes made into frames so far */
    enum xfer_out_step step;
    int failed;                    /* a read failed: END goes out with a zero hash */
    crypto_blake2b_ctx hash;
};

/* A file coming from one peer. active == 0: none. */
struct xfer_in {
    int active;
    int fd;                        /* downloads/<name>; owned here */
    uint32_t id;
    char path[XFER_PATH_MAX];      /* where it is written */
    uint64_t size;                 /* announced */
    uint64_t got;                  /* written so far */
    crypto_blake2b_ctx hash;
};

/* Largest payload xfer_out_next produces (a FILE_DATA frame). */
#define XFER_PAYLOAD_MAX (FILE_DATA_HEAD_LEN + FILE_CHUNK_MAX)

/* Opens path for sending with this file id. Returns 0, or -1 with *why set
 * (cannot open, not a regular file, name not allowed). */
int  xfer_out_start(struct xfer_out *x, const char *path, uint32_t id, const char **why);

/* Makes the next frame: *type and payload (room for XFER_PAYLOAD_MAX bytes).
 * Returns the payload length. *done is set after FILE_END: then call
 * xfer_out_stop. */
size_t xfer_out_next(struct xfer_out *x, uint8_t *type, uint8_t *payload, int *done);

void xfer_out_stop(struct xfer_out *x);

/* FILE_BEGIN arrived: creates a new file under downloads/. Returns 0, or -1
 * with *why set. */
int  xfer_in_begin(struct xfer_in *x, uint32_t id, uint64_t size, const char *name,
                   const char **why);

/* FILE_DATA for this transfer: appends it. Returns 0, or -1 with *why set
 * (more data than announced, or a disk error); then call xfer_in_abort. */
int  xfer_in_data(struct xfer_in *x, const uint8_t *data, size_t n, const char **why);

/* FILE_END: returns 0 if size and hash match (the file is complete and kept),
 * or -1 with *why set; the file is then deleted. Either way x is inactive. */
int  xfer_in_end(struct xfer_in *x, const uint8_t hash[FILE_HASH_LEN], const char **why);

/* Stops a transfer that did not finish and deletes the partial file. */
void xfer_in_abort(struct xfer_in *x);

#endif
