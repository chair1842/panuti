#!/usr/bin/env bash
set -euo pipefail
. ./iso.sh

IN="panuti.iso"
OUT="panuti-stripped.iso"
STRIP="${STRIP:-strip}"

[[ -f "$IN" ]] || { echo "error: '$IN' not found" >&2; exit 1; }
[[ "$(realpath "$IN")" != "$(realpath -m "$OUT")" ]] || { echo "error: output must differ from input" >&2; exit 1; }
[[ -d "$(dirname "$OUT")" ]] || { echo "error: output directory '$(dirname "$OUT")' does not exist" >&2; exit 1; }

for tool in xorriso readelf "$STRIP"; do
    command -v "$tool" >/dev/null 2>&1 || { echo "error: '$tool' not installed" >&2; exit 1; }
done

WORK="$(mktemp -d)"
SRC="$WORK/src"
NEW="$WORK/stripped"
LOG="$WORK/xorriso.log"
mkdir -p "$SRC" "$NEW"

cleanup() { chmod -R u+rwX "$WORK" 2>/dev/null || true; rm -rf "$WORK"; }
trap cleanup EXIT

fail() {
    echo "error: $1" >&2
    if [[ -s "$LOG" ]]; then
        echo "---- xorriso output ----" >&2
        tail -n 30 "$LOG" >&2
    fi
    exit 1
}

count_files() {
    xorriso -indev "$1" -find / -type f 2>/dev/null | grep -c "^'" || true
}

echo "==> Extracting $IN"
xorriso -osirrox on:auto_chmod_on -indev "$IN" -extract / "$SRC" >"$LOG" 2>&1 \
    || fail "extraction failed"

if [[ -z "$(find "$SRC" -type f -print -quit)" ]]; then
    fail "no files were extracted; is '$IN' a valid ISO 9660 image?"
fi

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
TMP_OUT="$OUT.partial"
rm -f "$TMP_OUT"
: >"$LOG"
if ! xorriso -indev "$IN" -outdev "$TMP_OUT" \
        -boot_image any replay \
        "${map_args[@]}" \
        -commit >"$LOG" 2>&1; then
    echo "   boot record replay failed, rebuilding boot records without HFS+/APM"
    rm -f "$TMP_OUT"
    BOOTCMD="$WORK/boot.cmd"
    xorriso -indev "$IN" -report_system_area cmd 2>/dev/null | grep -v '^-hfsplus' >"$BOOTCMD" || true
    : >"$LOG"
    if ! xorriso -indev "$IN" -outdev "$TMP_OUT" \
            -boot_image any discard \
            -options_from_file "$BOOTCMD" \
            "${map_args[@]}" \
            -commit >"$LOG" 2>&1; then
        rm -f "$TMP_OUT"
        fail "xorriso failed to write the new ISO"
    fi
fi

[[ -s "$TMP_OUT" ]] || { rm -f "$TMP_OUT"; fail "output ISO is empty"; }

orig_count="$(count_files "$IN")"
new_count="$(count_files "$TMP_OUT")"
if [[ "$orig_count" != "$new_count" ]]; then
    rm -f "$TMP_OUT"
    fail "file count mismatch (original: $orig_count, new: $new_count)"
fi

mv -f "$TMP_OUT" "$OUT"
echo "Done: $OUT ($new_count files, $(stat -c %s "$OUT") bytes)"