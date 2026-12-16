#!/bin/sh

# usage: mkembrpkg.sh <stage> <name> <version> <pkgver> <description> [pre.run] [post.run]

set -e
stage=$1; name=$2; ver=$3; pkgver=$4; desc=$5; pre=$6; post=$7
out=$PWD/$name.embrpkg

if find "$stage" -name '* *' | grep -q .; then
	echo "mkembrpkg: file names with spaces are not supported" >&2
	exit 1
fi

printf 'name=%s\nversion=%s\npkgver=%s\ndescription=%s\n' \
	"$name" "$ver" "$pkgver" "$desc" > "$stage/.embrpkg.info"

{
	if [ -n "$pre" ]; then sed 's/^/run /' "$pre"; fi
	(cd "$stage" && find . -mindepth 1 -type d | sed 's|^\.||' | sort) | sed 's/^/mkdir /'
	(cd "$stage" && find . -type f ! -name '.embrpkg.*' | sed 's|^\./||' | sort) |
		while read -r f; do echo "file $f /$f"; done
	if [ -n "$post" ]; then sed 's/^/run /' "$post"; fi
} > "$stage/.embrpkg.pkg"

tar --format=ustar --owner=0 --group=0 --numeric-owner -C "$stage" \
	-cf "$out" .embrpkg.info .embrpkg.pkg $(ls "$stage")
echo "built $out"