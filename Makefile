# Top-level Makefile: "make" in a fresh clone builds the course-work chat.
# All real rules live in week12/Makefile; this file only delegates.

.PHONY: all test debug clean

all:
	$(MAKE) -C week12

test:
	$(MAKE) -C week12 test

debug:
	$(MAKE) -C week12 debug

clean:
	$(MAKE) -C week12 clean
