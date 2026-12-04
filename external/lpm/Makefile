CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
CPPFLAGS += -D_GNU_SOURCE
CURL_CFLAGS := $(shell pkg-config --cflags libcurl 2>/dev/null)
CURL_LIBS := $(shell pkg-config --libs libcurl 2>/dev/null || echo -lcurl)
CPPFLAGS += $(CURL_CFLAGS)
LDFLAGS ?=
LDLIBS += $(CURL_LIBS)
BINDIR ?= /bin

SRC = src/main.c src/util.c src/repo.c src/pkg.c
OBJ = $(SRC:.c=.o)

all: lpm

lpm: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

%.o: %.c src/lpm.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

clean:
	rm -f lpm $(OBJ)

install: lpm
	mkdir -p $(DESTDIR)$(BINDIR)
	install -m 755 lpm $(DESTDIR)$(BINDIR)/lpm

.PHONY: all clean install
