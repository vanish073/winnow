#!/usr/bin/env bash
# Fetch the demo snapshot for `make demo` into OUT_DIR and check every file against
# data/demo/SHA256SUMS (docs/RELEASE.md section 4). A file already present with the right hash is
# kept; anything else is downloaded to a temporary name, checked, then moved into place.
# With WINNOW_DEMO_FROM=<dir>, files are copied from a local directory instead (same checks).
set -euo pipefail
out=${1:?usage: fetch.sh OUT_DIR}
here=$(cd "$(dirname "$0")/../.." && pwd)
sums="$here/data/demo/SHA256SUMS"
REPO=$(sed -n 's/^REPO=//p' "$here/data/demo/SOURCE")
REVISION=$(sed -n 's/^REVISION=//p' "$here/data/demo/SOURCE")
PREFIX=$(sed -n 's/^PREFIX=//p' "$here/data/demo/SOURCE")

if [ -z "${WINNOW_DEMO_FROM:-}" ] && [ "$REVISION" = unpublished ]; then
  echo "the demo snapshot is not published yet (data/demo/SOURCE); set WINNOW_DEMO_FROM=<snapshot dir>" >&2
  exit 1
fi
base="https://huggingface.co/datasets/$REPO/resolve/$REVISION/$PREFIX"
mkdir -p "$out/clips"
got=0 kept=0
while read -r want f; do
  if [ -f "$out/$f" ] && [ "$(sha256sum "$out/$f" | cut -d' ' -f1)" = "$want" ]; then
    kept=$((kept + 1))
    continue
  fi
  if [ -n "${WINNOW_DEMO_FROM:-}" ]; then
    cp "$WINNOW_DEMO_FROM/$f" "$out/$f.part"
  else
    curl -fsSL --retry 3 -o "$out/$f.part" "$base/$f"
  fi
  have=$(sha256sum "$out/$f.part" | cut -d' ' -f1)
  if [ "$have" != "$want" ]; then
    echo "demo snapshot: $f has the wrong hash ($have); left as $out/$f.part" >&2
    exit 1
  fi
  mv -f "$out/$f.part" "$out/$f"
  got=$((got + 1))
done < "$sums"
echo "demo snapshot: $out ($got fetched, $kept already there, all hashes match)"
