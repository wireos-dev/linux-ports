# The ViewWire front end of libghostty-vt, built by the port's recipe:
#
#   make VT=DIR VIEWWIRE=DIR WIREOS=DIR [all|check]
#
# VT is where libghostty-vt is installed, with include/ and lib/; the
# library is linked statically. VIEWWIRE is lib/viewwire-c of
# linux-ports, built: the ViewWire protocol in C. WIREOS is
# lib/wireos-c, built: WireOS's system channel in C.
.POSIX:

VT = ../vt
VIEWWIRE = ../viewwire-c
WIREOS = ../wireos-c
NANOPB_INC = /usr/include/nanopb

VWCFLAGS = -std=c99 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -DGHOSTTY_STATIC \
	-I$(VT)/include -I$(VIEWWIRE) -I$(WIREOS) -I$(NANOPB_INC) $(CPPFLAGS) $(CFLAGS)
LIBS = $(VIEWWIRE)/libviewwire.a $(WIREOS)/libwireos.a -lprotobuf-nanopb $(VT)/lib/libghostty-vt.a -lm

OBJ = main.o screen.o keys.o settings.o theme.o mouse.o keybar.o

all: ghostty-vw

main.o: main.c ghostty-vw.h
	$(CC) $(VWCFLAGS) -c main.c
screen.o: screen.c ghostty-vw.h
	$(CC) $(VWCFLAGS) -c screen.c
keys.o: keys.c ghostty-vw.h
	$(CC) $(VWCFLAGS) -c keys.c
settings.o: settings.c ghostty-vw.h
	$(CC) $(VWCFLAGS) -c settings.c
theme.o: theme.c ghostty-vw.h
	$(CC) $(VWCFLAGS) -c theme.c
mouse.o: mouse.c ghostty-vw.h input.h
	$(CC) $(VWCFLAGS) -c mouse.c
keybar.o: keybar.c ghostty-vw.h input.h
	$(CC) $(VWCFLAGS) -c keybar.c

ghostty-vw: $(OBJ)
	$(CC) -o $@ $(OBJ) $(LIBS) $(LDFLAGS)

test: test.c input.h keys.o screen.o settings.o theme.o mouse.o keybar.o
	$(CC) $(VWCFLAGS) -o $@ test.c keys.o screen.o settings.o theme.o mouse.o keybar.o $(LIBS) $(LDFLAGS)

check: ghostty-vw test
	./test

clean:
	rm -f ghostty-vw test $(OBJ)

.PHONY: all check clean
