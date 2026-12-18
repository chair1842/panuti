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

CFLAGS:=$(CFLAGS) -ffreestanding -Wall -Wextra
CPPFLAGS:=$(CPPFLAGS) -D__is_libc -Iinclude
LIBK_CFLAGS:=$(CFLAGS)
LIBK_CPPFLAGS:=$(CPPFLAGS) -D__is_libk

ARCHDIR=arch/$(HOSTARCH)

include $(ARCHDIR)/make.config

CFLAGS:=$(CFLAGS) $(ARCH_CFLAGS)
CPPFLAGS:=$(CPPFLAGS) $(ARCH_CPPFLAGS)
LIBK_CFLAGS:=$(LIBK_CFLAGS) $(KERNEL_ARCH_CFLAGS)
LIBK_CPPFLAGS:=$(LIBK_CPPFLAGS) $(KERNEL_ARCH_CPPFLAGS)

FREEOBJS=\
$(ARCH_FREEOBJS) \
stdio/printf.o \
stdio/putchar.o \
stdio/puts.o \
string/memchr.o \
string/memcmp.o \
string/memcpy.o \
string/memmove.o \
string/mempcpy.o \
string/memset.o \
string/stpcpy.o \
string/stpncpy.o \
strings/strcasecmp.o \
string/strcat.o \
string/strchr.o \
string/strcmp.o \
string/strcpy.o \
string/strcspn.o \
string/strlen.o \
strings/strncasecmp.o \
string/strncat.o \
string/strncmp.o \
string/strncpy.o \
string/strnlen.o \
string/strpbrk.o \
string/strrchr.o \
string/strspn.o \
string/strstr.o \
string/strtok.o \
string/strtok_r.o \
stdio/putchar_.o \
stdio/printf_.o \
stdio/vprintf.o \
stdlib/errno.o \
panuti/kbd/kpktasc.o \
stdio/sprintf.o 

HOSTEDOBJS=\
$(ARCH_HOSTEDOBJS) \
stdlib/malloc.o \
stdlib/calloc.o \
stdlib/free.o \
stdlib/realloc.o \
stdlib/malloc_util.o \
string/strdup.o \
panuti/process/procreate.o \
panuti/mount/mount.o \
panuti/registry/mkdir.o \
panuti/mount/unmount.o \
panuti/process/wait.o \
panuti/process/waitp.o \
panuti/handle/write.o \
panuti/handle/read.o \
panuti/handle/close.o \
panuti/handle/open.o \
panuti/handle/activate.o \
panuti/handle/hwait.o \
panuti/stat/stat.o \
panuti/stat/nexist.o \
panuti/stat/readdir.o \
panuti/stat/settmsp.o \
panuti/stream/stream_write.o \
panuti/stream/stream_read.o \
panuti/stream/nstream.o \
panuti/mmap/mmapan.o \
panuti/mmap/munmap.o \
panuti/registry/mkfile.o \
panuti/handle/seek.o \
panuti/process/sleep.o \
panuti/process/kill.o \
stdlib/abort.o \
panuti/process/wait_many.o \
panuti/process/waitp_many.o \
panuti/event/ev_add.o \
panuti/event/ev_del.o \
panuti/event/ev_loop.o \
panuti/pwerop/reboot.o \
panuti/pwerop/shutdown.o \
panuti/handle/hpath.o \
panuti/stream/spath.o \
panuti/mmap/mmapf.o \
panuti/net/tcp_clone.o \
panuti/net/udp_clone.o \
panuti/net/ip_clone.o \
panuti/net/tcp_no.o \
panuti/net/connect.o \
panuti/net/ip_connect.o \
panuti/net/announce.o \
panuti/net/listen.o \
panuti/net/read.o \
panuti/net/write.o \
panuti/net/hangup.o \
panuti/net/internal.o \
stdio/fflush.o \
stdio/fprintf.o \
stdio/vfprintf.o \
stdio/fputs.o \
stdio/fputc.o \
stdio/fopen.o \
stdio/fdopen.o \
stdio/fclose.o \
stdio/feof.o \
stdio/fread.o \
stdio/fwrite.o \
stdio/fseek.o \
stdio/ftell.o \
stdio/setbuf.o \
stdio/streams.o \
stdio/internal.o \
stdio/ferror.o \
stdio/clearerr.o \

OBJS=\
$(FREEOBJS) \
$(HOSTEDOBJS) \

LIBK_OBJS=$(FREEOBJS:.o=.libk.o)

BINARIES=libk.a libc.a

CRT0_SRC=$(ARCHDIR)/panuti/crt0.S
CRT0_OBJ=$(ARCHDIR)/panuti/crt0.o
LDSCRIPT=$(ARCHDIR)/panuti/panuti.ld

.PHONY: all clean install install-headers install-libs
.SUFFIXES: .o .libk.o .c .S

all: $(BINARIES) $(CRT0_OBJ)

libc.a: $(OBJS)
	$(AR) rcs $@ $(OBJS)

libk.a: $(LIBK_OBJS)
	$(AR) rcs $@ $(LIBK_OBJS)

$(CRT0_OBJ): $(CRT0_SRC)
	$(CC) -c $< -o $@ $(CFLAGS) $(CPPFLAGS)

.c.o:
	$(CC) -MD -c $< -o $@ -std=gnu23 $(CFLAGS) $(CPPFLAGS)

.S.o:
	$(CC) -MD -c $< -o $@ $(CFLAGS) $(CPPFLAGS)

.c.libk.o:
	$(CC) -MD -c $< -o $@ -std=gnu23 $(LIBK_CFLAGS) $(LIBK_CPPFLAGS)

.S.libk.o:
	$(CC) -MD -c $< -o $@ $(LIBK_CFLAGS) $(LIBK_CPPFLAGS)

clean:
	rm -f $(BINARIES) *.a
	rm -f $(OBJS) $(LIBK_OBJS) *.o */*.o */*/*.o
	rm -f $(OBJS:.o=.d) $(LIBK_OBJS:.o=.d) *.d */*.d */*/*.d
	rm -f $(CRT0_OBJ)

install: install-headers install-libs

install-headers:
	mkdir -p $(DESTDIR)$(INCLUDEDIR)
	cp -R --preserve=timestamps include/. $(DESTDIR)$(INCLUDEDIR)/.

install-libs: $(BINARIES) $(CRT0_OBJ)
	mkdir -p $(DESTDIR)$(LIBDIR)
	cp $(BINARIES) $(DESTDIR)$(LIBDIR)
	cp $(CRT0_OBJ) $(DESTDIR)$(LIBDIR)/crt0.o
	cp $(LDSCRIPT) $(DESTDIR)$(LIBDIR)/panuti.ld

-include $(OBJS:.o=.d)
-include $(LIBK_OBJS:.o=.d)
