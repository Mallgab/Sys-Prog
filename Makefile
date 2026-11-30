# Makefile -- builds ./chat from src/.
#   make         build ./chat (zero warnings expected)
#   make debug   rebuild with AddressSanitizer + UndefinedBehaviorSanitizer
#   make test    unit tests, then tests/smoke.sh (2 chats), tests/group.sh (3 chats)
#   make clean   remove everything make built
#
# Needs only a C compiler and make (Ubuntu: build-essential). No libraries.

CC       = gcc
CFLAGS   = -Wall -Wextra -std=c17 -O2 -g
# -std=c17 alone hides POSIX functions in glibc (sigaction, getifaddrs, ...);
# _DEFAULT_SOURCE turns them back on. macOS ignores it.
CPPFLAGS = -D_DEFAULT_SOURCE -Isrc
LDFLAGS  =

SRCS    = src/main.c src/net.c src/frame.c src/discovery.c src/peers.c src/ui.c
OBJS    = $(SRCS:.c=.o)
HEADERS = $(wildcard src/*.h)

.PHONY: all debug test clean

all: chat

chat: $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS)

src/%.o: src/%.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

tests/unit_tests: tests/test_frame.c src/frame.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_frame.c src/frame.c

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="-Wall -Wextra -std=c17 -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
	        LDFLAGS="-fsanitize=address,undefined"

test: chat tests/unit_tests
	./tests/unit_tests
	bash tests/smoke.sh
	bash tests/group.sh

clean:
	rm -f chat $(OBJS) tests/unit_tests
	rm -rf tests/out chat.dSYM tests/unit_tests.dSYM
