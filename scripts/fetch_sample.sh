#!/usr/bin/env bash
# Downloads and decompresses one full day of NASDAQ TotalView-ITCH 5.0 (~4.8 GB gz, ~12 GB raw).
# Usage: scripts/fetch_sample.sh [FILENAME] [DIR]
#   e.g. scripts/fetch_sample.sh 01302019.NASDAQ_ITCH50.gz data
# Browse https://emi.nasdaq.com/ITCH/ for other days (Nasdaq BX ITCH days are smaller).
set -euo pipefail
FILE="${1:-01302019.NASDAQ_ITCH50.gz}"
DIR="${2:-data}"
BASE="https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH"
mkdir -p "$DIR"
if [[ ! -f "$DIR/$FILE" ]]; then
  curl -fL --retry 3 -o "$DIR/$FILE.part" "$BASE/$FILE"
  mv "$DIR/$FILE.part" "$DIR/$FILE"
fi
gunzip -kf "$DIR/$FILE"
echo "ready: $DIR/${FILE%.gz}"
echo "run:   ./build/release/lob_replay $DIR/${FILE%.gz} --latency"
