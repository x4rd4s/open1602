#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs every fuzzer for a while: run.sh <folder of the fuzzers> <corpus folder> <seconds each>
# Inputs that crash one, hang it or eat the memory land in findings/; exit code 1 if there are any.
set -u
programs=$1 corpus=$2 seconds=$3
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p findings
status=0
for program in "$programs"/fuzz_*; do
    [ -f "$program" ] && [ -x "$program" ] || continue
    name=${program##*/fuzz_}
    mkdir -p "$corpus/$name"
    seeds=()
    [ "$name" = save ] && seeds=("$here/../unit/saves")
    echo "== $name"
    "$program" -max_total_time="$seconds" -max_len=200000 -timeout=20 -rss_limit_mb=3000 -print_final_stats=1 \
        -artifact_prefix="findings/$name-" "$corpus/$name" "${seeds[@]}" || status=1
done
exit $status
