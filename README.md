# Panuti

a unix-inspired hobbyist OS

## Gifs

<img width="49%" alt="conway of life running on panuti" src="https://github.com/user-attachments/assets/8bc1d011-ece4-4487-a12a-779d88c42489" /> <img width="49%" alt="really slow editing on nib" src="https://github.com/user-attachments/assets/7fc04482-d8b3-457b-930c-872cb8978654" />

*the provided gifs are in vga text mode, and are outdated, so i'll change them later*

## Features

- Multitasking I386 kernel (no multiprocessing (SMP) yet)
- Multiple arbitrary standard streams
- Unix-inspired and some rethinking of how Unix does stuff
- Framebuffer graphics, PC Speaker, Serial UART supported
- IDE, SATA/AHCI, and CD-ROMs supported
- Shutdown and reboot using ACPI
- ISO9660 and Ext2 filesystems
- Has it's very own coreutils, vi/vim clone, and shell
- Rename `/dev` to `/dvc` because why not

## How to try out

[Usage doc](doc/usage.md)

## Current limitations

- mounting at places that alr have registry nodes (such as root) will hide those registry nodes
- mounting at root will hide `/dvc` and `/sys` which,,, yk.
- mounting on a subdir of a mount is not allowed. so no `/mnt1/mnt2`

so moral of the story is to not mount at foot.

## 0.5 Progress

- ~~tty subsystem~~
- ~~framebuffer~~
- ~~framebuffer console~~
- ~~realtek RTL8139 driver~~
- ~~internet (so fucking vague)~~
- ~~SATA/AHCI~~

the roadmap's done, but I wanna work on more stuff

## Projects

- [kernel](kernel/README.md)

    the core of the OS

- [libc](libc/README.md)

    the panuti libc (yes let's assume you know about a libc, if you know Unix you know libc)

- [pint](pint/README.md)

    an init system inspired by systemd (just the service supervising and init part, no bloat)

- [pur](pur/README.md)

    the panuti shell

- [pcrutils](pcrutils/README.md)

    a group of basic small and composable tools

- [nib](nib/README.md)

    a vim/vi clone

- [calc](calc/README.md)

    a console calculator

- [conway](conway/README.md)

    conway's game of life

- [fstools](fstools/README.md)

    tools for maintaining filesystems

- [crond](crond/README.md)

    cron service

- [logd](logd/README.md)

    log service for programs

- [pinstall](pinstall/README.md)

    program for installing panuti to a disk

- [dnsd](dnsd/README.md)

    DNS resolver service

- [libhttp](libhttp/README.md)

    HTTP client and server library

- [ttys](ttys/README.md)

    run tty on serial

- [embryo](embryo/README.md)

	the panuti package manager

## Building

go to the build instructions over here:  
👇

[building.md](doc/building.md)

## Making programs

[link here](doc/mkapps.md)
