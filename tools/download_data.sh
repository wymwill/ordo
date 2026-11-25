#!/usr/bin/env bash
# Fetches market data into data/ (git-ignored). Market data is never committed.
# M4 will fill in: LOBSTER sample files and one NASDAQ ITCH 5.0 day.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DATA="$ROOT/data"
mkdir -p "$DATA"

echo "download_data.sh: nothing to download yet (M4). Data dir: $DATA"
