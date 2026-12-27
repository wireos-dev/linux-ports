# WireOS's system channel in C: see README.md.
#
#   make [all|check]
.POSIX:

WSCFLAGS = -std=c99 -pedantic -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -I. $(CPPFLAGS) $(CFLAGS)

all: libwireos.a

wireos.o: wireos.c wireos.h
	$(CC) $(WSCFLAGS) -c wireos.c

libwireos.a: wireos.o
	rm -f $@
	$(AR) rc $@ wireos.o

test: test.c wireos.h libwireos.a
	$(CC) $(WSCFLAGS) -o $@ test.c libwireos.a $(LDFLAGS)

check: test
	./test

clean:
	rm -f libwireos.a wireos.o test

.PHONY: all check clean
