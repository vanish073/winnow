#!/data/data/com.termux/files/usr/bin/bash
# Mobile network logger for rides. Runs in Termux on the recording phone.
# Every INTERVAL seconds it uploads SIZE_KB of random bytes and logs throughput, or a failure
# (a dead zone). Optional: with the Termux:API app installed, it also logs network type.
#
# Usage: netlog.sh <ride_id>        (stop with Ctrl-C)
# Output: ~/winnow-netlog/<ride_id>.csv
#   unix_ms,ok,bytes,seconds,kbps,net_type
#
# Data use with the defaults (128 KB every 15 s) is about 30 MB per hour.
set -u
ride="${1:?usage: netlog.sh <ride_id>}"
INTERVAL="${INTERVAL:-15}"
SIZE_KB="${SIZE_KB:-128}"
URL="${URL:-https://speed.cloudflare.com/__up}"
TIMEOUT="${TIMEOUT:-10}"

out="$HOME/winnow-netlog/$ride.csv"
mkdir -p "$(dirname "$out")"
[ -f "$out" ] || echo "unix_ms,ok,bytes,seconds,kbps,net_type" > "$out"
payload="$(mktemp)"
head -c "$((SIZE_KB * 1024))" /dev/urandom > "$payload"
trap 'rm -f "$payload"; echo; echo "saved $out"; exit 0' INT TERM

command -v termux-wake-lock >/dev/null && termux-wake-lock
has_api=0; command -v termux-telephony-deviceinfo >/dev/null && has_api=1

while true; do
  start_ms=$(date +%s%3N)
  net="na"
  if [ "$has_api" = 1 ]; then
    net=$(termux-telephony-deviceinfo 2>/dev/null | grep -o '"network_type": *"[^"]*"' | cut -d'"' -f4)
    net="${net:-na}"
  fi
  res=$(curl -s -o /dev/null -w "%{http_code} %{size_upload} %{time_total}" \
        --max-time "$TIMEOUT" -X POST --data-binary @"$payload" "$URL")
  code=$(echo "$res" | cut -d' ' -f1); bytes=$(echo "$res" | cut -d' ' -f2); secs=$(echo "$res" | cut -d' ' -f3)
  if [ "$code" = "200" ]; then
    kbps=$(awk -v b="$bytes" -v s="$secs" 'BEGIN { if (s > 0) printf "%.1f", b * 8 / 1000 / s; else print 0 }')
    echo "$start_ms,1,$bytes,$secs,$kbps,$net" >> "$out"
  else
    echo "$start_ms,0,0,$secs,0,$net" >> "$out"
  fi
  sleep "$INTERVAL"
done
