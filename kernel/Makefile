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
INCLUDEDIR?=$(PREFIX)/include

CFLAGS:=$(CFLAGS) -ffreestanding -Wall -Wextra
CPPFLAGS:=$(CPPFLAGS) -D__is_kernel -Iinclude -Ithird_party/uacpi/include -Ithird_party/ssfn/include -Ithird_party/lwip/include -DUACPI_PHYS_ADDR_IS_32BITS
LDFLAGS:=$(LDFLAGS)
LIBS:=$(LIBS) -nostdlib -lk -lgcc

ARCHDIR=arch/$(HOSTARCH)

include $(ARCHDIR)/make.config

CFLAGS:=$(CFLAGS) $(KERNEL_ARCH_CFLAGS)
CPPFLAGS:=$(CPPFLAGS) $(KERNEL_ARCH_CPPFLAGS)
LDFLAGS:=$(LDFLAGS) $(KERNEL_ARCH_LDFLAGS)
LIBS:=$(LIBS) $(KERNEL_ARCH_LIBS)

UACPI_OBJS=\
third_party/uacpi/source/default_handlers.o \
third_party/uacpi/source/event.o \
third_party/uacpi/source/interpreter.o \
third_party/uacpi/source/io.o \
third_party/uacpi/source/mutex.o \
third_party/uacpi/source/namespace.o \
third_party/uacpi/source/notify.o \
third_party/uacpi/source/opcodes.o \
third_party/uacpi/source/opregion.o \
third_party/uacpi/source/osi.o \
third_party/uacpi/source/registers.o \
third_party/uacpi/source/resources.o \
third_party/uacpi/source/sleep.o \
third_party/uacpi/source/stdlib.o \
third_party/uacpi/source/tables.o \
third_party/uacpi/source/types.o \
third_party/uacpi/source/uacpi.o \
third_party/uacpi/source/utilities.o

LWIP_OBJS=\
third_party/lwip/core/init.o \
third_party/lwip/core/def.o \
third_party/lwip/core/dns.o \
third_party/lwip/core/inet_chksum.o \
third_party/lwip/core/ip.o \
third_party/lwip/core/mem.o \
third_party/lwip/core/memp.o \
third_party/lwip/core/netif.o \
third_party/lwip/core/pbuf.o \
third_party/lwip/core/raw.o \
third_party/lwip/core/stats.o \
third_party/lwip/core/sys.o \
third_party/lwip/core/altcp.o \
third_party/lwip/core/altcp_alloc.o \
third_party/lwip/core/altcp_tcp.o \
third_party/lwip/core/tcp.o \
third_party/lwip/core/tcp_in.o \
third_party/lwip/core/tcp_out.o \
third_party/lwip/core/timeouts.o \
third_party/lwip/core/udp.o \
third_party/lwip/core/ipv4/acd.o \
third_party/lwip/core/ipv4/autoip.o \
third_party/lwip/core/ipv4/dhcp.o \
third_party/lwip/core/ipv4/etharp.o \
third_party/lwip/core/ipv4/icmp.o \
third_party/lwip/core/ipv4/igmp.o \
third_party/lwip/core/ipv4/ip4_frag.o \
third_party/lwip/core/ipv4/ip4.o \
third_party/lwip/core/ipv4/ip4_addr.o \
third_party/lwip/netif/ethernet.o

FONT_OBJS=\
fonts/Hack.o

KERNEL_OBJS=\
$(KERNEL_ARCH_OBJS) \
$(UACPI_OBJS) \
$(LWIP_OBJS) \
$(FONT_OBJS) \
kernel/kernel.o \
kernel/pardet.o \
kernel/memman/info.o \
kernel/proc/info.o \
kernel/memman/slab/slab.o \
kernel/memman/vmalloc/vmalloc.o \
kernel/log/klog.o \
kernel/log/kpanic.o \
kernel/sched/task.o \
kernel/sched/sched.o \
kernel/elf/elf32.o \
kernel/elf/elf.o \
kernel/memman/tempmap.o \
kernel/handle/handle.o \
kernel/handle/registry.o \
kernel/handle/mount.o \
kernel/drivers/ramblock/ramblock.o \
kernel/drivers/kdev/null.o \
kernel/drivers/kdev/zero.o \
kernel/drivers/kdev/random.o \
kernel/drivers/kdev/beepr.o \
kernel/drivers/time/uptime.o \
kernel/handle/fs.o \
kernel/block/block.o \
kernel/syscall/syscall.o \
kernel/syscall/handlers/exit.o \
kernel/syscall/handlers/open.o \
kernel/syscall/handlers/write.o \
kernel/syscall/handlers/read.o \
kernel/syscall/handlers/activate.o \
kernel/syscall/handlers/close.o \
kernel/syscall/handlers/mkdir.o \
kernel/syscall/handlers/chdir.o \
kernel/syscall/handlers/unlink.o \
kernel/fs/fatfs/fatfs.o \
kernel/fs/isofs/isofs.o \
kernel/block/utils.o \
kernel/syscall/handlers/getpid.o \
kernel/syscall/handlers/getcwd.o \
kernel/syscall/handlers/yield.o \
kernel/syscall/handlers/rename.o \
kernel/syscall/handlers/link.o \
kernel/syscall/handlers/mount.o \
kernel/syscall/handlers/unmount.o \
kernel/handle/pipe.o \
kernel/syscall/handlers/pipe_create.o \
kernel/syscall/handlers/nstream.o \
kernel/syscall/handlers/stream_read.o \
kernel/syscall/handlers/stream_write.o \
kernel/syscall/handlers/procreate.o \
kernel/syscall/handlers/wait.o \
kernel/drivers/kbd/core.o \
kernel/drivers/kbd/raw.o \
kernel/drivers/mouse/core.o \
kernel/drivers/mouse/dvc.o \
kernel/drivers/serial/serial.o \
kernel/handle/dir.o \
kernel/syscall/handlers/readdir.o \
kernel/syscall/handlers/stat.o \
kernel/syscall/handlers/nexist.o \
kernel/syscall/handlers/mmapan.o \
kernel/syscall/handlers/munmap.o \
kernel/fs/ext2/ext2.o \
kernel/fs/ext2/helpers.o \
kernel/syscall/handlers/resize.o \
kernel/syscall/handlers/mkfile.o \
kernel/syscall/handlers/seek.o \
kernel/log/kmsg.o \
kernel/drivers/time/coord.o \
kernel/drivers/time/boot.o \
kernel/drivers/time/clock.o \
kernel/ksleep.o \
kernel/syscall/handlers/sleep.o \
kernel/syscall/handlers/settmsp.o \
kernel/syscall/handlers/sync.o \
kernel/syscall/handlers/kill.o \
kernel/drivers/pci/pci.o \
kernel/syscall/handlers/waitp.o \
kernel/syscall/handlers/pwerop.o \
kernel/syscall/handlers/mkpipe.o \
kernel/handle/point.o \
kernel/syscall/handlers/hwait.o \
kernel/syscall/handlers/mkpoint.o \
kernel/syscall/leaf.o \
kernel/syscall/handlers/blkinfo.o \
kernel/tty/main.o \
kernel/tty/dvc.o \
kernel/tty/thread.o \
kernel/tty/cooked.o \
kernel/syscall/handlers/path_common.o \
kernel/syscall/handlers/hpath.o \
kernel/syscall/handlers/spath.o \
kernel/fbcon/font.o \
kernel/fbcon/ssfnw.o \
kernel/fbcon/fbcon.o \
kernel/fbcon/dvc.o \
kernel/log/kpanic_fb.o \
kernel/syscall/handlers/mmapf.o \
kernel/memman/filemap.o \
kernel/drivers/net/nic.o \
kernel/net/lwip_port.o \
kernel/net/net.o \
kernel/net/netfs.o \
kernel/net/tcp.o \
kernel/net/udp.o \
kernel/net/ip.o 

OBJS=\
$(ARCHDIR)/crti.o \
$(ARCHDIR)/crtbegin.o \
$(KERNEL_OBJS) \
$(ARCHDIR)/crtend.o \
$(ARCHDIR)/crtn.o \

LINK_LIST=\
$(LDFLAGS) \
$(ARCHDIR)/crti.o \
$(ARCHDIR)/crtbegin.o \
$(KERNEL_OBJS) \
$(LIBS) \
$(ARCHDIR)/crtend.o \
$(ARCHDIR)/crtn.o \

.PHONY: all clean install install-headers install-kernel
.SUFFIXES: .o .c .S

all: panuti_kern

panuti_kern: $(OBJS) $(ARCHDIR)/linker.ld
	$(CC) -T $(ARCHDIR)/linker.ld -o $@ $(CFLAGS) $(LINK_LIST) -Wl,-Map=kernel.map
	grub-file --is-x86-multiboot2 panuti_kern

$(ARCHDIR)/crtbegin.o $(ARCHDIR)/crtend.o:
	OBJ=`$(CC) $(CFLAGS) $(LDFLAGS) -print-file-name=$(@F)` && cp "$$OBJ" $@

.c.o:
	$(CC) -MD -c $< -o $@ -std=gnu23 $(CFLAGS) $(CPPFLAGS)

.S.o:
	$(CC) -MD -c $< -o $@ $(CFLAGS) $(CPPFLAGS)

fonts/Hack.o: fonts/Hack.sfn
	${HOST}-objcopy -I binary -O elf32-i386 -B i386 $< $@

clean:
	rm -f panuti_kern
	rm -f $(OBJS) $(UACPI_OBJS) $(FONT_OBJS) *.o */*.o */*/*.o
	rm -f $(OBJS:.o=.d) $(UACPI_OBJS:.o=.d) *.d */*.d */*/*.d

install: install-headers install-kernel

install-headers:
	mkdir -p $(DESTDIR)$(INCLUDEDIR)
	cp -R --preserve=timestamps include/. $(DESTDIR)$(INCLUDEDIR)/.

install-kernel: panuti_kern
	mkdir -p $(DESTDIR)$(BOOTDIR)
	cp panuti_kern $(DESTDIR)$(BOOTDIR)

-include $(OBJS:.o=.d)

VERSION?=0.5
PKGVER?=1

package: panuti_kern
	rm -rf pkgstage panuti-kernel.embrpkg
	mkdir -p pkgstage
	$(MAKE) install-kernel DESTDIR=$(CURDIR)/pkgstage PREFIX=/usr EXEC_PREFIX=/usr BOOTDIR=/boot
	$(MKEMBRPKG) pkgstage panuti-kernel $(VERSION) $(PKGVER) "Panuti kernel"
