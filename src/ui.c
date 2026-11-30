/* ui.c -- output lines and command parsing. All output goes to stdout. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ui.h"

/* 1 if line is exactly the command word (nothing after it). */
static int is_cmd(const char *line, size_t len, const char *word)
{
    size_t n = strlen(word);
    return len == n && memcmp(line, word, n) == 0;
}

enum command ui_parse(const char *line, size_t len)
{
    if (len == 0)
        return CMD_EMPTY;
    if (line[0] != '/')
        return CMD_TEXT;
    if (is_cmd(line, len, "/peers"))
        return CMD_PEERS;
    if (is_cmd(line, len, "/help"))
        return CMD_HELP;
    if (is_cmd(line, len, "/quit"))
        return CMD_QUIT;
    if (len > 6 && memcmp(line, "/file ", 6) == 0)
        return CMD_FILE;
    return CMD_UNKNOWN;
}

void ui_message(const char *nick, uint64_t timestamp, const char *text, size_t len)
{
    time_t t = (time_t)timestamp;
    struct tm tm;

    if (localtime_r(&t, &tm) == NULL)
        memset(&tm, 0, sizeof tm);
    printf("[%02d:%02d:%02d] <%s>: ", tm.tm_hour, tm.tm_min, tm.tm_sec, nick);
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)text[i];
        putchar((c < 0x20 && c != '\t') || c == 0x7f ? '?' : c);
    }
    putchar('\n');
}

void ui_status(const char *fmt, ...)
{
    va_list ap;

    fputs("* ", stdout);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}

void ui_help(void)
{
    ui_status("type a line and press Enter to send it to everyone");
    ui_status("/file PATH   send a file to everyone (saved in their downloads/)");
    ui_status("/peers       list connected peers (nick, id, IP:port)");
    ui_status("/help        this text");
    ui_status("/quit        leave (Ctrl-C and Ctrl-D also work)");
}
