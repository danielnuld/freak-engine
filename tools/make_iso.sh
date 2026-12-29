#!/bin/bash
# make_iso.sh game.elf game.iso XXXX_000.01 [VOLUME] [folder]: a disc image that boots the ELF. Files of folder go to
# its root. The boot name is up to you, but do not use Sony's prefixes (SLUS, SLES...): loaders would take the game for
# a real one and pick up its cover, its settings and its saves.
set -e
[ $# -ge 3 ] || { sed -n 2,4p "$0"; exit 1; }
elf=$1 iso=$2 boot=$3 volume=${4:-FREAK} folder=$5
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/disc"
[ -z "$folder" ] || cp -r "$folder"/. "$work/disc/"
cp "$elf" "$work/disc/$boot"
printf 'BOOT2 = cdrom0:\\%s;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n' "$boot" >"$work/disc/SYSTEM.CNF"
printf '%s 300\n%s 200\n' "$work/disc/SYSTEM.CNF" "$work/disc/$boot" >"$work/order"
mkisofs -quiet -iso-level 1 -sysid PLAYSTATION -V "$volume" -sort "$work/order" -o "$work/out.iso" "$work/disc"
isoinfo -i "$work/out.iso" -x "/$boot;1" | cmp - "$elf"
cp "$work/out.iso" "$iso"
echo "$iso"
