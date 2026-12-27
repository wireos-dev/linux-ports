# The ViewWire protocol in C: see README.md.
#
#   make PROTO=DIR [all|check]
#
# PROTO is the proto/ directory of ViewWire, which holds
# viewwire/v1/viewwire.proto. The C code of the messages is generated
# from it by nanopb, and never kept: a port is built with the protocol
# of the ViewWire it is built for.
.POSIX:

PROTO = ../../../viewwire/proto
NANOPB = nanopb_generator
NANOPB_INC = /usr/include/nanopb
NANOPB_LIB = -lprotobuf-nanopb

VWCFLAGS = -std=c99 -pedantic -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
	-I. -I$(NANOPB_INC) $(CPPFLAGS) $(CFLAGS)

all: libviewwire.a

viewwire.pb.c viewwire.pb.h: $(PROTO)/viewwire/v1/viewwire.proto viewwire.options
	$(NANOPB) -q -I $(PROTO)/viewwire/v1 -I . -f viewwire.options -D . viewwire.proto

viewwire.pb.o: viewwire.pb.c viewwire.pb.h
	$(CC) $(VWCFLAGS) -c viewwire.pb.c

viewwire.o: viewwire.c viewwire.h viewwire.pb.h
	$(CC) $(VWCFLAGS) -c viewwire.c

libviewwire.a: viewwire.o viewwire.pb.o
	rm -f $@
	$(AR) rc $@ viewwire.o viewwire.pb.o

test: test.c viewwire.h libviewwire.a
	$(CC) $(VWCFLAGS) -o $@ test.c libviewwire.a $(NANOPB_LIB) -lm $(LDFLAGS)

check: test
	./test

clean:
	rm -f libviewwire.a viewwire.o viewwire.pb.o viewwire.pb.c viewwire.pb.h test

.PHONY: all check clean
