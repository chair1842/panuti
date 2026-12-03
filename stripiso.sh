#!/usr/bin/env bash
set -euo pipefail
. ./iso.sh

IN="panuti.iso"
OUT="panuti-stripped.iso"
STRIP="${STRIP:-strip}"

[[ -f "$IN" ]] || { echo "error: '$IN' not found" >&2; exit 1; }
[[ "$(realpath "$IN")" != "$(realpath -m "$OUT")" ]] || { echo "error: output must differ from input" >&2; exit 1; }

for tool in xorriso readelf "$STRIP"; do
    command -v "$tool" >/dev/null 2>&1 || { echo "error: '$tool' not installed" >&2; exit 1; }
done

WORK="$(mktemp -d)"
SRC="$WORK/src"
NEW="$WORK/stripped"
mkdir -p "$SRC" "$NEW"

cleanup() { chmod -R u+rwX "$WORK" 2>/dev/null || true; rm -rf "$WORK"; }
trap cleanup EXIT

echo "==> Extracting $IN"
xorriso -osirrox on:auto_chmod_on -indev "$IN" -extract / "$SRC" >/dev/null 2>&1

echo "==> Scanning for ELF files"
map_args=()
total=0 changed=0 saved=0

while IFS= read -r -d '' f; do
    [[ "$(head -c4 "$f" | od -An -tx1 | tr -d ' \n')" == "7f454c46" ]] || continue
    total=$((total + 1))

    rel="${f#"$SRC"}"
    etype="$(readelf -h "$f" 2>/dev/null | awk '/Type:/ {print $2}')" || true

    case "$etype" in
        EXEC|DYN) flags=(--strip-all) ;;
        REL)      flags=(--strip-debug) ;;
        *)        continue ;;
    esac

    out="$NEW$rel"
    mkdir -p "$(dirname "$out")"
    if ! "$STRIP" "${flags[@]}" -o "$out" "$f" 2>/dev/null; then
        echo "   skip (strip failed): $rel"
        rm -f "$out"
        continue
    fi
    chmod --reference="$f" "$out"

    before=$(stat -c %s "$f")
    after=$(stat -c %s "$out")
    if (( after < before )); then
        changed=$((changed + 1))
        saved=$((saved + before - after))
        map_args+=(-map "$out" "$rel")
        printf '   %-50s %d -> %d bytes\n' "$rel" "$before" "$after"
    else
        rm -f "$out"
    fi
done < <(find "$SRC" -type f -size +64c -print0)

echo "==> Found $total ELF file(s), stripped $changed, saved $saved bytes"

if (( changed == 0 )); then
    echo "Nothing to change; not writing an output ISO."
    exit 0
fi

echo "==> Writing $OUT"
rm -f "$OUT"
xorriso -indev "$IN" -outdev "$OUT" \
        -boot_image any replay \
        "${map_args[@]}" \
        -commit >/dev/null 2>&1

echo "Done: $OUT"