# SPDX-License-Identifier: GPL-2.0-or-later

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
CPPFLAGS:=$(CPPFLAGS) -Iinclude -Ictlincl

NAME=pint
SRCS:=$(wildcard src/*.c)
OBJS:=$(SRCS:.c=.o)
DEPS:=$(OBJS:.o=.d)

BINARY=$(NAME)

CTLNAME=pintctl
CTLSRCS:=$(wildcard ctl/*.c)
CTLOBJS:=$(CTLSRCS:.c=.o)
CTLDEPS:=$(CTLOBJS:.o=.d)

CTLBINARY=$(CTLNAME)

.PHONY: all clean install install-pint install-pintctl

all: $(BINARY) $(CTLBINARY)

src/%.o: src/%.c
	$(CC) -MD -std=gnu23 $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BINARY): $(OBJS)
	$(CC) -o $@ $(LDFLAGS) $(OBJS)

ctl/%.o: ctl/%.c
	$(CC) -MD -std=gnu23 $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(CTLBINARY): $(CTLOBJS)
	$(CC) -o $@ $(LDFLAGS) $(CTLOBJS)

clean:
	rm -f $(BINARY) $(CTLBINARY) $(OBJS) $(DEPS) $(CTLOBJS) $(CTLDEPS)

install: install-pint install-pintctl

install-pint: $(BINARY)
	mkdir -p $(DESTDIR)$(BOOTDIR)
	cp $(BINARY) $(DESTDIR)$(BOOTDIR)/$(NAME)

install-pintctl: $(CTLBINARY)
	mkdir -p $(DESTDIR)$(BINDIR)
	cp $(CTLBINARY) $(DESTDIR)$(BINDIR)/$(CTLNAME)

-include $(DEPS)
-include $(CTLDEPS)

package: $(BINARY) $(CTLBINARY)
	rm -rf pkgstage $(NAME).embrpkg
	mkdir -p pkgstage
	$(MAKE) install DESTDIR=$(CURDIR)/pkgstage PREFIX=/usr EXEC_PREFIX=/usr BOOTDIR=/boot
	$(MKEMBRPKG) embrpkg.json
