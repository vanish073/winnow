#!/usr/bin/env bash
# Reference encoding (SPEC section 1). Part of the spec: changing it bumps the spec version.
# Usage: eval/reencode.sh <input video> <output.mp4>
set -euo pipefail
in="$1"; out="$2"

# Source frame rate as a fraction, e.g. 30000/1001.
src_fps=$(ffprobe -v error -select_streams v:0 -show_entries stream=avg_frame_rate -of csv=p=0 "$in")
fps=$(python3 -c "from fractions import Fraction as F; f=F('$src_fps'); print(min(f, F(30)))")
gop=$(python3 -c "import math; from fractions import Fraction as F; print(math.ceil(F('$fps')) * 2)")

ffmpeg -nostdin -hide_banner -loglevel error -y -i "$in" \
  -map 0:v:0 -an -sn -dn \
  -vf "fps=${fps},scale='min(1920,iw)':'min(1080,ih)':force_original_aspect_ratio=decrease:force_divisible_by=2" \
  -c:v libx264 -profile:v high -pix_fmt yuv420p -preset superfast \
  -b:v 4M -maxrate 4M -bufsize 8M \
  -bf 0 -g "$gop" -sc_threshold 0 -x264-params "scenecut=0:open_gop=0" \
  -force_key_frames "expr:gte(t,n_forced*1)" \
  -movflags +faststart "$out"
