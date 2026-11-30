# Makefile -- builds ./chat from src/.
#   make         build ./chat (zero warnings expected)
#   make debug   rebuild with AddressSanitizer + UndefinedBehaviorSanitizer
#   make test    unit tests, then tests/smoke.sh (2 chats, encrypted and --plain),
#                tests/group.sh (3 chats), tests/crypto.sh (mismatched keys),
#                tests/file.sh (file transfer), tests/fallback.sh (NAT peer),
#                tests/hostile.sh (hostile input)
#   make clean   remove everything make built
#
# Needs only a C compiler and make (Ubuntu: build-essential). No libraries:
# Monocypher (encryption) is vendored as source in third_party/.

CC       = gcc
CFLAGS   = -Wall -Wextra -std=c17 -O2 -g
# -std=c17 alone hides POSIX functions in glibc (sigaction, getifaddrs, ...);
# _DEFAULT_SOURCE turns them back on. macOS ignores it.
CPPFLAGS = -D_DEFAULT_SOURCE -Isrc -Ithird_party
LDFLAGS  =

SRCS    = src/main.c src/net.c src/frame.c src/discovery.c src/peers.c src/ui.c \
          src/crypto.c src/filexfer.c third_party/monocypher.c
OBJS    = $(SRCS:.c=.o)
HEADERS = $(wildcard src/*.h) third_party/monocypher.h

.PHONY: all debug test clean

all: chat

chat: $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS)

%.o: %.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

tests/unit_tests: tests/test_frame.c src/frame.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_frame.c src/frame.c

tests/crypto_tests: tests/test_crypto.c src/crypto.c third_party/monocypher.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_crypto.c src/crypto.c third_party/monocypher.c

debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="-Wall -Wextra -std=c17 -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
	        LDFLAGS="-fsanitize=address,undefined"

test: chat tests/unit_tests tests/crypto_tests
	./tests/unit_tests
	./tests/crypto_tests
	bash tests/smoke.sh
	ARGS=--plain bash tests/smoke.sh
	bash tests/group.sh
	bash tests/crypto.sh
	bash tests/file.sh
	bash tests/fallback.sh
	bash tests/hostile.sh

clean:
	rm -f chat $(OBJS) tests/unit_tests tests/crypto_tests
	rm -rf tests/out chat.dSYM tests/unit_tests.dSYM tests/crypto_tests.dSYM
