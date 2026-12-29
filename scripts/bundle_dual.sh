#!/bin/sh
# Joins Kern and Goldfish into one bundle for a web flasher or esptool.
#
#   scripts/bundle_dual.sh part <kern build> <part>        what is needed of a Kern build
#   scripts/bundle_dual.sh join <part> <goldfish.bin> <out>
#
# The Kern build is one with sdkconfig.dual; goldfish.bin comes from a Goldfish
# build with its own sdkconfig.dual. Kern hands over only to an app signed by its
# own key, so joining signs both with a new one. That key is thrown away: the
# signature makes them a pair, it doesn't say who built them.
set -eu
slot=0x820000 size=4194304   # `goldfish` in partitions_dual.csv, its size and that of Kern's

part() {
    build=$1 out=$2
    grep -q '^CONFIG_KERN_DUAL_BOOT=y' "$build/sdkconfig" ||
        { echo "error: $build is not a build with sdkconfig.dual" >&2; exit 1; }
    mkdir -p "$out"
    cp "$build/bootloader/bootloader.bin" "$build/partition_table/partition-table.bin" \
       "$build/ota_data_initial.bin" "$build/kern-unsigned.bin" "$out/"
    # Under another name, so that no flasher takes the part for a whole firmware.
    cp "$build/flasher_args.json" "$out/part.json"
}

join() {
    part=$1 goldfish=$2 out=$3
    mkdir -p "$out"
    cp "$part/bootloader.bin" "$part/partition-table.bin" "$part/ota_data_initial.bin" "$out/"
    keys=$(mktemp -d)
    trap 'rm -rf "$keys"' EXIT
    python3 -m espsecure generate-signing-key --version 2 --scheme rsa3072 "$keys/key.pem"
    python3 -m espsecure sign-data --version 2 --keyfile "$keys/key.pem" --output "$out/kern.bin" "$part/kern-unsigned.bin"
    python3 -m espsecure sign-data --version 2 --keyfile "$keys/key.pem" --output "$out/goldfish.bin" "$goldfish"
    for app in kern goldfish; do
        python3 -m espsecure verify-signature --version 2 --keyfile "$keys/key.pem" "$out/$app.bin"
        [ "$(wc -c < "$out/$app.bin")" -le $size ] || { echo "error: $app.bin is larger than its slot" >&2; exit 1; }
    done
    python3 - "$part/part.json" "$out" $slot <<'PY'
import json, sys
part, out, slot = sys.argv[1:]
args = json.load(open(part))
files = {offset: name.split("/")[-1] for offset, name in args["flash_files"].items()}   # the folder is flat
files[slot] = "goldfish.bin"
args = {"write_flash_args": args["write_flash_args"], "flash_settings": args["flash_settings"],
        "flash_files": files, "extra_esptool_args": args["extra_esptool_args"]}
json.dump(args, open(out + "/flasher_args.json", "w"), indent=4)
with open(out + "/flash_args", "w") as f:
    print(*args["write_flash_args"], file=f)
    for offset, name in sorted(files.items(), key=lambda x: int(x[0], 16)):
        print(offset, name, file=f)
PY
    (cd "$out" && sha256sum -- *.bin > SHA256SUMS && cat flash_args SHA256SUMS)
}

case "${1:-}" in
    part) part "$2" "$3" ;;
    join) join "$2" "$3" "$4" ;;
    *) sed -n '2,6p' "$0" >&2; exit 2 ;;
esac
