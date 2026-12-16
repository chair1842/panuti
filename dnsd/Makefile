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
LIBDIR?=$(EXEC_PREFIX)/lib

CFLAGS:=$(CFLAGS) -Wall -Wextra -Wa,--noexecstack

BUILDDIR=build
LIBBUILDDIR=$(BUILDDIR)/lib
LIBINCDIR=libincl

CPPFLAGS:=$(CPPFLAGS) -Iinclude -I$(LIBINCDIR)

LIBS:=-llogd $(LIBS)

NAME=dnsd
BINARY=$(NAME)
LIB=$(LIBBUILDDIR)/lib$(NAME).a

SRCS:=$(wildcard src/*.c)
OBJS:=$(SRCS:.c=.o)
DEPS:=$(OBJS:.o=.d)

LIBSRCS:=$(wildcard lib/*.c)
LIBOBJS:=$(LIBSRCS:lib/%.c=$(LIBBUILDDIR)/%.o)
LIBDEPS:=$(LIBOBJS:.o=.d)

.PHONY: all clean install install-dnsd install-lib install-headers

all: $(BINARY) $(LIB)

src/%.o: src/%.c
	$(CC) -MD -std=gnu23 $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BINARY): $(OBJS)
	$(CC) -o $@ $(LDFLAGS) $(OBJS) $(LIBS)

$(LIBBUILDDIR)/%.o: lib/%.c
	@mkdir -p $(LIBBUILDDIR)
	$(CC) -MD -std=gnu23 $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(LIB): $(LIBOBJS)
	@mkdir -p $(LIBBUILDDIR)
	$(AR) rcs $@ $(LIBOBJS)

clean:
	rm -rf $(BUILDDIR)
	rm -f $(BINARY) $(OBJS) $(DEPS)

install: install-dnsd install-lib install-headers

install-dnsd: $(BINARY)
	mkdir -p $(DESTDIR)$(BINDIR)
	cp $(BINARY) $(DESTDIR)$(BINDIR)/$(NAME)

install-lib: $(LIB)
	mkdir -p $(DESTDIR)$(LIBDIR)
	cp $(LIB) $(DESTDIR)$(LIBDIR)/

install-headers:
	mkdir -p $(DESTDIR)$(INCLUDEDIR)/dnsd
	cp $(LIBINCDIR)/dnsd/*.h $(DESTDIR)$(INCLUDEDIR)/dnsd/

-include $(DEPS)
-include $(LIBDEPS)

package: $(BINARY) targets/$(NAME).target
	rm -rf pkgstage $(NAME).embrpkg
	mkdir -p pkgstage
	$(MAKE) install-dnsd DESTDIR=$(CURDIR)/pkgstage PREFIX=/usr EXEC_PREFIX=/usr
	mkdir -p pkgstage/pda/pint/targets
	cp targets/$(NAME).target pkgstage/pda/pint/targets/$(NAME).target
	$(MKEMBRPKG) embrpkg.json
