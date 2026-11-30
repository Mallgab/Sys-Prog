/* filexfer.c -- the file transfer state of one peer, both directions. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "filexfer.h"
#include "net.h"

/* ---------- sending ---------- */

int xfer_out_start(struct xfer_out *x, const char *path, uint32_t id, const char **why)
{
    const char *base = strrchr(path, '/');
    struct stat st;

    base = base != NULL ? base + 1 : path;
    if (!file_name_valid(base, strlen(base))) {
        *why = "the file name is not allowed (empty, '..', '\\' or control characters)";
        return -1;
    }
    x->fd = open(path, O_RDONLY);
    if (x->fd < 0) {
        *why = strerror(errno);
        return -1;
    }
    if (fstat(x->fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(x->fd);
        *why = "not a regular file";
        return -1;
    }
    x->active = 1;
    x->id = id;
    snprintf(x->name, sizeof x->name, "%s", base);
    x->size = (uint64_t)st.st_size;
    x->sent = 0;
    x->step = XO_BEGIN;
    x->failed = 0;
    crypto_blake2b_init(&x->hash, FILE_HASH_LEN);
    return 0;
}

size_t xfer_out_next(struct xfer_out *x, uint8_t *type, uint8_t *payload, int *done)
{
    uint8_t hash[FILE_HASH_LEN];
    size_t want;
    ssize_t r;

    *done = 0;
    switch (x->step) {
    case XO_BEGIN:
        *type = FT_FILE_BEGIN;
        x->step = x->size > 0 ? XO_DATA : XO_END;      /* an empty file: no DATA */
        return file_begin_encode(payload, x->id, x->size, x->name);

    case XO_DATA:
        want = x->size - x->sent < FILE_CHUNK_MAX ? (size_t)(x->size - x->sent)
                                                  : FILE_CHUNK_MAX;
        do {
            r = read(x->fd, payload + FILE_DATA_HEAD_LEN, want);
        } while (r < 0 && errno == EINTR);
        if (r > 0) {
            *type = FT_FILE_DATA;
            crypto_blake2b_update(&x->hash, payload + FILE_DATA_HEAD_LEN, (size_t)r);
            x->sent += (uint64_t)r;
            if (x->sent == x->size)
                x->step = XO_END;
            return file_data_encode_head(payload, x->id) + (size_t)r;
        }
        /* An error, or the file got shorter while we sent it: finish now.
         * The receiver sees too few bytes and a wrong hash, and deletes it. */
        x->failed = 1;
        x->step = XO_END;
        /* fall through */

    case XO_END:
    default:
        if (x->failed)
            memset(hash, 0, sizeof hash);
        else
            crypto_blake2b_final(&x->hash, hash);
        *type = FT_FILE_END;
        *done = 1;
        return file_end_encode(payload, x->id, hash);
    }
}

void xfer_out_stop(struct xfer_out *x)
{
    if (x->active)
        close(x->fd);
    x->active = 0;
}

/* ---------- receiving ---------- */

/* Creates downloads/<name>, or downloads/<stem>-<k><ext> if that exists.
 * O_EXCL makes "check, then create" one step: nothing is ever overwritten,
 * not even through a symbolic link. Returns the fd or -1. */
static int create_unique(const char *name, char *path, size_t path_size)
{
    const char *dot = strrchr(name, '.');
    int stem = (dot != NULL && dot != name) ? (int)(dot - name) : (int)strlen(name);
    const char *ext = name + stem;              /* "" or ".png" */

    for (int k = 0; k < 1000; k++) {
        int fd;
        if (k == 0)
            snprintf(path, path_size, "%s/%s", DOWNLOAD_DIR, name);
        else
            snprintf(path, path_size, "%s/%.*s-%d%s", DOWNLOAD_DIR, stem, name, k, ext);
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd >= 0 || errno != EEXIST)
            return fd;
    }
    errno = EEXIST;
    return -1;
}

int xfer_in_begin(struct xfer_in *x, uint32_t id, uint64_t size, const char *name,
                  const char **why)
{
    if (mkdir(DOWNLOAD_DIR, 0755) != 0 && errno != EEXIST) {
        *why = strerror(errno);
        return -1;
    }
    x->fd = create_unique(name, x->path, sizeof x->path);
    if (x->fd < 0) {
        *why = strerror(errno);
        return -1;
    }
    x->active = 1;
    x->id = id;
    x->size = size;
    x->got = 0;
    crypto_blake2b_init(&x->hash, FILE_HASH_LEN);
    return 0;
}

int xfer_in_data(struct xfer_in *x, const uint8_t *data, size_t n, const char **why)
{
    if (n > x->size - x->got) {                 /* x->got <= x->size always */
        *why = "more data than its announced size";
        return -1;
    }
    if (write_all(x->fd, data, n) != (ssize_t)n) {
        *why = strerror(errno);
        return -1;
    }
    crypto_blake2b_update(&x->hash, data, n);
    x->got += n;
    return 0;
}

int xfer_in_end(struct xfer_in *x, const uint8_t hash[FILE_HASH_LEN], const char **why)
{
    uint8_t mine[FILE_HASH_LEN];

    crypto_blake2b_final(&x->hash, mine);
    if (x->got != x->size)
        *why = "incomplete (fewer bytes than announced)";
    else if (crypto_verify32(mine, hash) != 0)
        *why = "hash MISMATCH";
    else if (close(x->fd) != 0) {
        x->fd = -1;
        *why = strerror(errno);
    } else {
        x->active = 0;                          /* complete: keep the file */
        return 0;
    }
    xfer_in_abort(x);
    return -1;
}

void xfer_in_abort(struct xfer_in *x)
{
    if (!x->active)
        return;
    if (x->fd >= 0)
        close(x->fd);
    unlink(x->path);                            /* never leave half a file */
    x->active = 0;
}
