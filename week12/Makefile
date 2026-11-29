# week12/Makefile -- builds framedump and chat.
#   make              both programs
#   make test         the 8 framedump cases
#   make acceptance   the grader-style checks (tests/acceptance.sh)
#   make bench        the PERFORMANCE.md measurements (bench/perf.sh)
#   make debug        rebuild with AddressSanitizer + UBSan
#   make clean

CC       = cc
CFLAGS   = -Wall -Wextra -std=c17 -D_POSIX_C_SOURCE=200809L
OPT      = -O2
CPPFLAGS = -I../skeleton -I.
LDFLAGS  =

HEADERS  = ../skeleton/frame.h ../skeleton/netio.h ../skeleton/peers.h \
           proto.h peers_api.h classkey.h discovery.h known.h mesh.h

# Objects shared by both programs.
COMMON   = frame.o netio.o payload.o

.PHONY: all test acceptance bench debug clean

all: framedump chat

framedump: framedump.o $(COMMON)
	$(CC) $(OPT) $(LDFLAGS) -o $@ framedump.o $(COMMON)

CHAT_OBJS = chat.o mesh.o peers.o discovery.o known.o

chat: $(CHAT_OBJS) $(COMMON)
	$(CC) $(OPT) $(LDFLAGS) -o $@ $(CHAT_OBJS) $(COMMON)

%.o: %.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(OPT) -c -o $@ $<

test: framedump
	bash tests/run_tests.sh

acceptance:
	bash tests/acceptance.sh

bench/beacon_rtt: bench/beacon_rtt.c discovery.o frame.o netio.o $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(OPT) $(LDFLAGS) -o $@ bench/beacon_rtt.c discovery.o frame.o netio.o

bench: chat framedump bench/beacon_rtt
	bash bench/perf.sh

debug:
	$(MAKE) clean
	$(MAKE) OPT="-O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
	        LDFLAGS="-fsanitize=address,undefined"

clean:
	rm -f framedump chat *.o bench/beacon_rtt
	rm -rf tests/out bench/out *.dSYM bench/*.dSYM
