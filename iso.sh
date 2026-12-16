#!/bin/sh
set -e
. ./build.sh
./package.sh

mkdir -p isodir
mkdir -p isodir/boot
mkdir -p isodir/boot/grub
mkdir -p isodir/usr/bin
mkdir -p isodir/pda/pint/targets
mkdir -p isodir/install
mkdir -p isodir/pkg

cat > isodir/pda/pint/targets/default.target << EOF
kind=group
requires=pur logd crond dnsd
EOF

cat > isodir/pda/pint/targets/pur.target << EOF
kind=service
exec=/dkr/usr/bin/pur
restart=always
EOF

cat > isodir/pda/pint/targets/logd.target << EOF
kind=service
exec=/dkr/usr/bin/logd
restart=always
EOF

cat > isodir/pda/pint/targets/dnsd.target << EOF
kind=service
exec=/dkr/usr/bin/dnsd
restart=always
requires=logd
EOF

cat > isodir/pda/pint/targets/crond.target << EOF
kind=service
exec=/dkr/usr/bin/crond
restart=always
requires=logd
EOF

touch isodir/pda/crontab

rm -f isodir/pkg/*.embrpkg
for PROJECT in $PROJECTS; do
	for PKG in $PROJECT/*.embrpkg; do
		if [ -f "$PKG" ]; then
			cp "$PKG" isodir/pkg/
		fi
	done
done

cp sysroot/boot/panuti_kern isodir/boot/panuti_kern
cp sysroot/boot/pint isodir/boot/pint
rm -f isodir/usr/bin/*
cp sysroot/usr/bin/* isodir/usr/bin/
cp pinstall/assets/grubboot.bin isodir/install/grubboot.bin
mkdir -p isodir/boot/grub/fonts
cp pinstall/assets/grubfont.pf2 isodir/boot/grub/fonts/unicode.pf2
cat > isodir/boot/grub/grub.cfg << EOF
set timeout=5
set default=0

insmod all_video
insmod gfxterm

if [ -f (memdisk)/boot/grub/fonts/unicode.pf2 ]; then
	loadfont (memdisk)/boot/grub/fonts/unicode.pf2
fi
if [ -f /boot/grub/fonts/unicode.pf2 ]; then
	loadfont /boot/grub/fonts/unicode.pf2
fi

set gfxmode=auto
set gfxpayload=keep
terminal_output gfxterm

set menu_color_normal=white/black
set menu_color_highlight=black/white

menuentry "Panuti" {
	multiboot2 /boot/panuti_kern
	module2 /boot/pint
}
EOF
grub-mkrescue -o panuti.iso isodir
