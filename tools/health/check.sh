#!/usr/bin/env bash
# Health check of the public deployment (PLAN section 3: "an hourly CI health check opens an issue if
# the API is down"; docs/RELEASE.md section 8). Run by .github/workflows/health.yml, and by hand:
#
#   tools/health/check.sh https://winnow-kohl.vercel.app
#
# Checks, through the public origin (Vercel, which rewrites /v1 and /healthz to the API on Render):
#   1. the dashboard page is served;
#   2. /healthz answers {"status":"ok"} (the API is up);
#   3. /v1/clips lists at least one clip (the API reaches the database on Neon).
# The free API sleeps after idle and takes about a minute to wake, so each check gets 3 attempts of
# up to 90 s, 20 s apart. Prints one line per check; exits 1 if any check fails.
set -uo pipefail

base="${1:?usage: check.sh BASE_URL}"
base="${base%/}"
fail=0
attempts="${HEALTH_ATTEMPTS:-3}"  # overridable for tests only
wait_s="${HEALTH_WAIT_S:-20}"

tmp="$(mktemp)"
trap 'rm -f "$tmp"' EXIT
code=""
body=""

fetch() {  # fetch URL -> $body and $code (HTTP status); retries for the cold start
  local url="$1" attempt
  for ((attempt = 1; attempt <= attempts; attempt++)); do
    code="$(curl -sS -o "$tmp" -w '%{http_code}' --max-time 90 "$url" 2>/dev/null)" || code="000"
    [ "$code" = "200" ] && break
    [ "$attempt" -lt "$attempts" ] && sleep "$wait_s"
  done
  body="$(cat "$tmp")"
}

report() {  # report NAME OK DETAIL
  if [ "$2" = "1" ]; then echo "ok    $1: $3"; else echo "FAIL  $1: $3"; fail=1; fi
}

fetch "$base/"
ok=0; [ "$code" = "200" ] && grep -qi '<html' <<<"$body" && ok=1
report "dashboard $base/" "$ok" "HTTP $code"

fetch "$base/healthz"
status="$(python3 -c 'import json,sys; print(json.load(sys.stdin).get("status",""))' <<<"$body" 2>/dev/null)"
ok=0; [ "$code" = "200" ] && [ "$status" = "ok" ] && ok=1
report "api $base/healthz" "$ok" "HTTP $code, status ${status:-none}"

fetch "$base/v1/clips"
n="$(python3 -c '
import json, sys
d = json.load(sys.stdin)
items = d if isinstance(d, list) else next((v for v in d.values() if isinstance(v, list)), [])
print(len(items))' <<<"$body" 2>/dev/null)"
ok=0; [ "$code" = "200" ] && [ "${n:-0}" -ge 1 ] 2>/dev/null && ok=1
report "database $base/v1/clips" "$ok" "HTTP $code, ${n:-no} clips"

exit "$fail"
