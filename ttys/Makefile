# SPDX-License-Identifier: BSD-3-Clause

DEFAULT_HOST!=../default-host.sh
HOST?=DEFAULT_HOST
HOSTARCH!=../target-triplet-to-arch.sh $(HOST)

CFLAGS?=-O2 -g
CPPFLAGS?=
LDFLAGS?=
LIBS?=

DESTDIR?=
PREFIX?=/usr/local
EXEC_PREFIX?=$(PREFIX)
BOOTDIR?=$(EXEC_PREFIX)/boot
BINDIR?=$(EXEC_PREFIX)/bin
INCLUDEDIR?=$(PREFIX)/include

CFLAGS:=$(CFLAGS) -Wall -Wextra -Wa,--noexecstack

VERSION?=0.1
PKGVER?=1
NAME=ttys
SRCS:=$(wildcard src/*.c)
OBJS:=$(SRCS:.c=.o)
DEPS:=$(OBJS:.o=.d)

BINARY=$(NAME)

.PHONY: all clean install install-ttys

all: $(BINARY)

src/%.o: src/%.c
	$(CC) -MD -std=gnu23 $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BINARY): $(OBJS)
	$(CC) -o $@ $(LDFLAGS) $(OBJS)

clean:
	rm -f $(BINARY) $(OBJS) $(DEPS)

install: install-ttys

install-ttys: $(BINARY)
	mkdir -p $(DESTDIR)$(BINDIR)
	cp $(BINARY) $(DESTDIR)$(BINDIR)/$(NAME)

-include $(DEPS)

package: $(BINARY)
	rm -rf pkgstage $(NAME).embrpkg
	mkdir -p pkgstage
	$(MAKE) install DESTDIR=$(CURDIR)/pkgstage PREFIX=/usr EXEC_PREFIX=/usr
	$(MKEMBRPKG) pkgstage $(NAME) $(VERSION) $(PKGVER) "$(NAME)"
