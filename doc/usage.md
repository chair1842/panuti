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
ffs-ext2 /dvc/ide/0
```

and then after formatting, you can mount.

```
mkdir /mnt
mount /mnt ext2 /dvc/ide/0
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

I reccomend that you should use `-enable-kvm`, and `-cpu host`  for speed.
for speed with the video display (for lag in framebuffer), use `-vga none -device virtio-vga`

### PC Speaker

```
-audiodev pipewire,id=spk0 -machine pcspk-audiodev=spk0
```

### SATA/AHCI

in `pc` machine in qemu (the default qemu machine):

```
-device ahci,id=ahci0
```

then apply this for a disk image:

```
-drive id=disk0,file=disk.img,format=raw,if=none -device ide-hd,drive=disk0,bus=ahci0.0
```

for the panuti iso:

```
-drive id=cd0,file=panuti.iso,media=cdrom,readonly=on,if=none -device ide-cd,drive=cd0,bus=ahci0.1
```

in `q35` machine, sata/ahci is the default so you can use the default intructions (`q35` doesn't work well unfortunately)

### Internet

Panuti supports the Realtek RTL8139 network card  
to use it:

```
-netdev user,id=net0 -device rtl8139,netdev=net0
```

`/net` will not exist without this