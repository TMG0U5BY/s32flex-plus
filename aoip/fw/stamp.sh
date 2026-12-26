#!/bin/sh
# Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
# Writes build.h for version.h: which sources a program is built from. usage: stamp.sh <build.h>
#
# FW_DATE is the date of the git commit and FW_COMMIT its short name, with a + behind it if a file of this folder or tools/firmware
# differs from that commit or is new. No clock is read: the same sources give the same program. Without git both say that they
# are unknown. The file is only touched when its content changes, so nothing is built again for the same sources.
set -e
out=$1
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel 2>/dev/null) || root=
date=0000-00-00
name=unknown
if test "$root"; then
    date=$(git -C "$root" log -1 --format=%cs)
    name=$(git -C "$root" log -1 --format=%H | cut -c1-7)
    test -z "$(git -C "$root" status --porcelain -- boxes/behringer-sd16/aoip tools/firmware)" || name="$name+"
fi
mkdir -p "$(dirname "$out")"
printf '/* Written by fw/stamp.sh. */\n#define FW_DATE   "%s"\n#define FW_COMMIT "%s"\n' "$date" "$name" > "$out.new"
if cmp -s "$out.new" "$out"; then rm "$out.new"; else mv "$out.new" "$out"; fi
