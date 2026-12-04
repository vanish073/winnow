#!/usr/bin/env bash
# Usage: ml/bench/run.sh <models_dir> <frames_dir> <out.jsonl> [rounds=3]
# Times every *.onnx in models_dir at 1 and 2 CPUs, with and without ORT thread spinning.
# Rounds are interleaved so slow drift (thermal, background load) hits every configuration alike.
# Each container is pinned to fixed CPUs (--cpuset-cpus) so threads don't migrate between cores.
# Summarise with: python -m winnow_ml.bench_summary out.jsonl
set -euo pipefail
models=$(realpath "$1"); frames=$(realpath "$2"); out=$3; rounds=${4:-3}
here=$(cd "$(dirname "$0")/.." && pwd)
docker build -q -t winnow-bench -f "$here/bench/Dockerfile" "$here" >/dev/null
args=()
for m in "$models"/*.onnx; do args+=(--model "/models/$(basename "$m")"); done
: > "$out"
for r in $(seq 1 "$rounds"); do
  for c in 1 2; do
    cpuset=$([ "$c" = 1 ] && echo 2 || echo 2-3)
    for spin in "" "--no-spin"; do
      load=$(cut -d' ' -f1 /proc/loadavg)
      docker run --rm --cpus="$c" --cpuset-cpus="$cpuset" -v "$models:/models:ro" -v "$frames:/frames:ro" \
        winnow-bench --threads "$c" --frames 200 --images /frames $spin "${args[@]}" \
        | sed "s/^{/{\"round\": $r, \"cpus\": $c, \"cpuset\": \"$cpuset\", \"load_before\": $load, /" | tee -a "$out"
    done
  done
done
