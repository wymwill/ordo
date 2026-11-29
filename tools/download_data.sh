#!/usr/bin/env bash
# Unpacks LOBSTER sample data into data/lobster/ (git-ignored). Market data is never committed.
#
# LOBSTER sample files sit behind a request form and terms of use on lobsterdata.com, so this
# script cannot fetch them. Request a sample there, download the zip by hand, then run:
#
#   tools/download_data.sh ~/Downloads/LOBSTER_SampleFile_AMZN_2012-06-21_10.zip [more.zip ...]
#
# Each sample day is a pair of CSV files:
#   <TICKER>_<DATE>_<START>_<END>_message_<LEVELS>.csv
#   <TICKER>_<DATE>_<START>_<END>_orderbook_<LEVELS>.csv
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="$ROOT/data/lobster"
mkdir -p "$DEST"

if [[ $# -eq 0 ]]; then
  echo "usage: $0 <LOBSTER sample zip>..." >&2
  echo "Request and download samples from https://lobsterdata.com (they are not fetched automatically)." >&2
  exit 2
fi

command -v unzip >/dev/null || { echo "unzip not found" >&2; exit 1; }

for zip in "$@"; do
  [[ -f "$zip" ]] || { echo "not a file: $zip" >&2; exit 1; }
  echo "unpacking $(basename "$zip")"
  # -j: flatten folders, -o: overwrite; only the CSV pairs are needed.
  unzip -j -o -q "$zip" '*.csv' -d "$DEST"
done

# Check that every message file has its orderbook partner with the same number of rows.
status=0
found=0
shopt -s nullglob
for msg in "$DEST"/*_message_*.csv; do
  found=1
  book="${msg/_message_/_orderbook_}"
  if [[ ! -f "$book" ]]; then
    echo "MISSING partner for $(basename "$msg")" >&2
    status=1
    continue
  fi
  m=$(wc -l <"$msg" | tr -d ' ')
  b=$(wc -l <"$book" | tr -d ' ')
  if [[ "$m" != "$b" ]]; then
    echo "ROW COUNT differs: $(basename "$msg") $m vs $b" >&2
    status=1
  else
    echo "ok  $(basename "${msg%_message_*}")  $m messages"
  fi
done
[[ $found -eq 1 ]] || { echo "no *_message_*.csv found in the zip(s)" >&2; status=1; }
exit $status
