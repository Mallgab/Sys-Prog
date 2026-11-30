/* ui.h -- everything the user sees, and parsing what the user types. */
#ifndef UI_H
#define UI_H

#include <stddef.h>
#include <stdint.h>

enum command {
    CMD_TEXT,      /* a normal line: send it */
    CMD_EMPTY,     /* nothing to do */
    CMD_PEERS,     /* /peers */
    CMD_HELP,      /* /help */
    CMD_QUIT,      /* /quit */
    CMD_FILE,      /* /file PATH: the path starts at line + 6 */
    CMD_UNKNOWN    /* another "/..." */
};

enum command ui_parse(const char *line, size_t len);

/* "[HH:MM:SS] <nick>: text". Control characters in text are shown as '?',
 * so a peer cannot send terminal escape sequences. */
void ui_message(const char *nick, uint64_t timestamp, const char *text, size_t len);

/* "* <text>" status lines (printf format). */
void ui_status(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

void ui_help(void);

#endif
