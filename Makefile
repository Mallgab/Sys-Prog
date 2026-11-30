# Makefile -- builds ./chat from src/.
#   make         build ./chat (zero warnings expected)
#   make debug   rebuild with AddressSanitizer + UndefinedBehaviorSanitizer
#   make test    build and run the tests
#   make clean   remove everything make built
#
# Needs only a C compiler and make (Ubuntu: build-essential). No libraries.

CC      = gcc
CFLAGS  = -Wall -Wextra -std=c17 -O2 -g
LDFLAGS =

# One .c per module. Phase 1 adds net, frame, discovery, peers, ui;
# later phases add crypto and filexfer.
SRCS    = src/main.c
OBJS    = $(SRCS:.c=.o)
HEADERS = $(wildcard src/*.h)

.PHONY: all debug test clean

all: chat

chat: $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS)

src/%.o: src/%.c $(HEADERS)
	$(CC) $(CFLAGS) -c -o $@ $<

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="-Wall -Wextra -std=c17 -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
	        LDFLAGS="-fsanitize=address,undefined"

# Phase 1 replaces this with the frame unit tests and tests/smoke.sh.
test: chat
	@echo "test: no tests yet (Phase 1 adds them)"

clean:
	rm -f chat $(OBJS) tests/unit_tests
	rm -rf tests/out chat.dSYM
