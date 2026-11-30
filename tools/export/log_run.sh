#!/usr/bin/env bash
# Run a command and append its output to data/logs/run.log (watch with
# `Get-Content data\logs\run.log -Wait -Tail 30`). \r progress becomes one line each.
#   tools/export/log_run.sh "<label>" <command...>
# Each line gets "[tag] " (the label's first word) so parallel runs can be told apart.
label="$1"; shift
tag="${label%% *}"
root="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$root/data/logs"
log="$root/data/logs/run.log"
echo "=== $(date '+%Y-%m-%d %H:%M:%S') $label ===" >> "$log"
"$@" 2>&1 | stdbuf -o0 tr '\r' '\n' | stdbuf -o0 grep -av -i "warning" | stdbuf -o0 sed "s/^/[$tag] /" | tee -a "$log"
status=${PIPESTATUS[0]}
echo "=== $(date '+%Y-%m-%d %H:%M:%S') $label: exit $status ===" >> "$log"
exit $status
