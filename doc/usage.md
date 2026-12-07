# Usage

**These instructions will use qemu and assume you are running in a linux system**

There are 3 options:
- Basic (CD-ROM environment)
- CD environment w/ hard disks
- Disk environment

just use anything that works.

## Basic (CD-ROM environment):

```
qemu-system-i386 -cdrom panuti.iso
```

## CD environment w/ hard disks

to make a 64MiB disk image (raw)  

```
dd if=/dev/zero of=disk.img bs=64K count=1024
```

then run qemu:

```
qemu-system-i386 -cdrom panuti/panuti.iso -drive file=disk.img,format=raw,index=0,media=disk
```

to format the disk to ext2, use this command in the guest os (panuti)  


```
ffs-ext2 /dvc/pata/0
```

and then after formatting, you can mount.

```
mkdir /mnt
mount /mnt ext2 /dvc/pata/0
```

## Disk environment

### Installation

to make a 64MiB disk image (raw)  
```
dd if=/dev/zero of=disk.img bs=64K count=1024
```

putting the disk image in `/tmp` makes pinstall really fast

then run qemu:

```
qemu-system-i386 -cdrom panuti/panuti.iso -drive file=disk.img,format=raw,index=0,media=disk
```

to start the installation process, use this command:

```
pinstall
```

pinstall will make a new partition in your disk image, install grub, then format the newly created partition.  
it will also copy the cd environment `/usr`, `/pda`, and `/boot` to the disk environment.  
while installing, you should do something else. it takes a really long time.

after that, to go into the disk environment, just remove the `-cdrom` argument.

```
qemu-system-i386 -drive file=disk.img,format=raw,index=0,media=disk
```

### Usage

```
qemu-system-i386 -drive file=disk.img,format=raw,index=0,media=disk
```

## QEMU options

you can use `-enable-kvm`, and `-cpu host` for speed.  
for speed with the video display (for lag in framebuffer), use `-vga none -device virtio-vga`

### PC Speaker

```
-audiodev pipewire,id=spk0 -machine pcspk-audiodev=spk0
```