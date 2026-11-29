/* framedump -- reads frames from stdin until EOF, prints one line per frame
 * and then "rejected: <n>". Stops after the first REJECT.
 * Exit status: 0 if nothing was rejected, 2 otherwise, 1 on a read error. */
#include <stdio.h>
#include <unistd.h>

#include "netio.h"
#include "proto.h"

/* The payload buffer. Owner: this file (static storage, 64 KiB, allocated
 * once by the loader). The decoder never calls malloc, so a hostile length
 * cannot make this program ask for memory. */
static uint8_t g_payload[FRAME_MAX_PAYLOAD];

int main(void)
{
    long rejected = 0;

    for (;;) {
        struct frame f;
        char line[REPORT_LINE_MAX];
        int rc = frame_read_report(STDIN_FILENO, &f, g_payload,
                                   sizeof g_payload, line, sizeof line);
        if (rc == FRAME_EOF)
            break;
        if (rc == FRAME_ERR) {
            perror("framedump: read");
            printf("rejected: %ld\n", rejected);
            return 1;
        }
        printf("%s\n", line);
        if (rc == FRAME_BAD) {
            rejected++;
            break;      /* after a REJECT the stream position is unknown */
        }
    }
    printf("rejected: %ld\n", rejected);
    return rejected > 0 ? 2 : 0;
}
