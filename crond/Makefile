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
BINDIR?=$(EXEC_PREFIX)/bin
INCLUDEDIR?=$(PREFIX)/include

CFLAGS:=$(CFLAGS) -Wall -Wextra -Wa,--noexecstack
CPPFLAGS:=$(CPPFLAGS) -Iinclude
LIBS:=-llogd $(LIBS)

NAME=crond
SRCS:=$(wildcard src/*.c)
OBJS:=$(SRCS:.c=.o)
DEPS:=$(OBJS:.o=.d)

BINARY=$(NAME)

.PHONY: all clean install install-crond

all: $(BINARY)

src/%.o: src/%.c
	$(CC) -MD -std=gnu23 $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BINARY): $(OBJS)
	$(CC) -o $@ $(LDFLAGS) $(OBJS) $(LIBS)

clean:
	rm -f $(BINARY) $(OBJS) $(DEPS)

install: install-crond

install-crond: $(BINARY)
	mkdir -p $(DESTDIR)$(BINDIR)
	cp $(BINARY) $(DESTDIR)$(BINDIR)/$(NAME)

-include $(DEPS)

package: $(BINARY) targets/$(NAME).target
	rm -rf pkgstage $(NAME).embrpkg
	mkdir -p pkgstage
	$(MAKE) install DESTDIR=$(CURDIR)/pkgstage PREFIX=/usr EXEC_PREFIX=/usr
	mkdir -p pkgstage/pda/pint/targets
	cp targets/$(NAME).target pkgstage/pda/pint/targets/$(NAME).target
	$(MKEMBRPKG) embrpkg.json
