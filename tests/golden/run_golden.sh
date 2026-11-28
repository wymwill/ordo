#!/usr/bin/env bash
# Replays every LOBSTER sample day in a data directory with apps/replay.
#   run_golden.sh <path/to/replay> <data/lobster>
# Exit 0 = every day matched 100%, 1 = a day failed, 77 = no data (ctest reports "skipped").
set -uo pipefail

REPLAY="$1"
DATA="$2"

shopt -s nullglob
messages=("$DATA"/*_message_*.csv)
if [[ ${#messages[@]} -eq 0 ]]; then
  echo "no LOBSTER data in $DATA (see tools/download_data.sh); skipping"
  exit 77
fi

status=0
for msg in "${messages[@]}"; do
  book="${msg/_message_/_orderbook_}"
  echo "== $(basename "${msg%_message_*}")"
  "$REPLAY" "$msg" "$book" || status=1
done
exit $status
