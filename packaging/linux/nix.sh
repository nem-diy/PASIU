#!/bin/sh
set -eu
source_dir=$1
work=$2
dest=$3
version=$4
mkdir -p "$work" "$dest"
nix --extra-experimental-features 'nix-command flakes' build --no-write-lock-file --print-build-logs --out-link "$work/result" "path:$source_dir#pasiu"
entry=$(readlink -f "$work/result")
QT_QPA_PLATFORM=offscreen "$entry/bin/pasiu" --version
closure=$(nix-store --query --requisites "$entry")
temp=$(mktemp -d "$work/export.XXXXXX")
trap 'rm -rf -- "$temp"' EXIT
nix-store --export $closure > "$temp/closure"
file="PASIU-$version-$(uname -m)-linux.nix-export.gz"
gzip -1c "$temp/closure" > "$temp/$file"
gzip -t "$temp/$file"
cp "$temp/$file" "$dest/$file"
