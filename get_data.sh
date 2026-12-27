#!/bin/bash
# Download one full Nasdaq day (3.5 GB) in 8 parts. Safe to stop and run again: it continues.
set -u
url="https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz"
size=3524013057
parts=8
mkdir -p "$(dirname "$0")/data" && cd "$(dirname "$0")/data" || exit 1
file=12302019.NASDAQ_ITCH50.gz
[ -f "$file" ] && [ "$(stat -L -f %z "$file")" = $size ] && { echo "already here"; exit 0; }
step=$(( (size + parts - 1) / parts ))

part() {  # part number: keep asking for the missing end until it is complete
  local from=$(( $1 * step )) to=$(( ($1 + 1) * step - 1 )) name="$file.part$1" have
  [ $to -ge $size ] && to=$(( size - 1 ))
  touch "$name"
  for try in $(seq 1 500); do
    have=$(stat -f %z "$name")
    [ "$have" -ge $(( to - from + 1 )) ] && return 0
    # -f: an error page must never end up in the file. Give up on a stalled connection and retry.
    curl -sf -A "Mozilla/5.0" --speed-limit 1000 --speed-time 60 -r $(( from + have ))-$to "$url" >> "$name" || sleep 5
  done
  return 1
}
for i in $(seq 0 $((parts - 1))); do part "$i" & done
wait
cat $(for i in $(seq 0 $((parts - 1))); do echo "$file.part$i"; done) > "$file.joined"
[ "$(stat -f %z "$file.joined")" = $size ] || { echo "wrong size"; exit 1; }
gzip -t "$file.joined" || { echo "damaged file"; exit 1; }   # gzip has its own checksum
mv "$file.joined" "$file" && rm -f "$file".part*
echo "complete and checked: $file"
