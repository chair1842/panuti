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
INCLUDEDIR?=$(PREFIX)/include
LIBDIR?=$(EXEC_PREFIX)/lib

CFLAGS:=$(CFLAGS) -Wall -Wextra -Wa,--noexecstack

BUILDDIR=build
LIBBUILDDIR=$(BUILDDIR)/lib
LIBINCDIR=libincl

CPPFLAGS:=$(CPPFLAGS) -I$(LIBINCDIR)

LIB=$(LIBBUILDDIR)/libhttp.a

LIBSRCS:=$(wildcard lib/*.c)
LIBOBJS:=$(LIBSRCS:lib/%.c=$(LIBBUILDDIR)/%.o)
LIBDEPS:=$(LIBOBJS:.o=.d)

.PHONY: all clean install install-lib install-headers

all: $(LIB)

$(LIBBUILDDIR)/%.o: lib/%.c
	@mkdir -p $(LIBBUILDDIR)
	$(CC) -MD -std=gnu23 $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(LIB): $(LIBOBJS)
	@mkdir -p $(LIBBUILDDIR)
	$(AR) rcs $@ $(LIBOBJS)

clean:
	rm -rf $(BUILDDIR)

install: install-lib install-headers

install-lib: $(LIB)
	mkdir -p $(DESTDIR)$(LIBDIR)
	cp $(LIB) $(DESTDIR)$(LIBDIR)/

install-headers:
	mkdir -p $(DESTDIR)$(INCLUDEDIR)/libhttp
	cp $(LIBINCDIR)/libhttp/*.h $(DESTDIR)$(INCLUDEDIR)/libhttp/

-include $(LIBDEPS)
