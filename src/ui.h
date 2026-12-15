/* ui.h -- everything printed to the user, and parsing typed commands. */
#ifndef UI_H
#define UI_H

#include <stddef.h>
#include <stdint.h>

/* What a typed line is: text to send, or one of the commands. */
enum command {
    CMD_TEXT,
    CMD_EMPTY,
    CMD_PEERS,
    CMD_HELP,
    CMD_QUIT,
    CMD_UNKNOWN
};

enum command ui_parse(const char *line, size_t len);

/* Prints "[HH:MM:SS] <nick>: text"; control characters become '?'. */
void ui_message(const char *nick, uint64_t timestamp, const char *text, size_t len);

/* Prints a "* ..." status line (printf format). */
void ui_status(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

void ui_help(void);

#endif
