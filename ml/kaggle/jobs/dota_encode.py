"""Kaggle job (CPU): DoTA frames -> reference-encoded MP4s (eval/SPEC.md section 12).

DoTA is released as 10 fps JPEG frames on the authors' Google Drive, split into archive parts. One
kernel handles one part (env DOTA_PART, 1-based, parts in name order), so each output stays well under
Kaggle's 20 GB working-directory limit. For every clip: mux its frames in order into a 10 fps video
without re-compression (MJPEG stream copy), then run eval/reencode.sh unchanged.

Output (/kaggle/working): dota-ref-part<N>.zip (stored: MP4s don't shrink) holding <clip>.mp4 files and
manifest.json, plus the same manifest.json beside it. The log ends with a SUMMARY line. DoTA may not be
redistributed (docs/DATA_LICENCES.md): the kernel and its output stay private.
"""

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

FOLDER = "https://drive.google.com/drive/folders/1_WzhwZC2NIpzZIpX7YCvapq66rtBc67n"
FPS = 10  # SPEC 12: the authors extracted frames at 10 fps
WORK = Path(os.environ.get("WINNOW_WORK", "/tmp/dota"))
OUT = Path(os.environ.get("WINNOW_OUT", "/kaggle/working"))
FRAME_RE = re.compile(r"^(\d+)\.jpg$")


def log(msg: str) -> None:
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def reencode_script() -> Path:
    here = Path(__file__).resolve()
    for p in (here.parents[2] / "reencode.sh", here.parents[3] / "eval" / "reencode.sh"):
        if p.exists():
            return p
    raise SystemExit("eval/reencode.sh not found next to the job")


def clip_dirs(root: Path) -> dict[str, Path]:
    """{clip id: folder of its frames}. Frames sit in <clip>/images/*.jpg or directly in <clip>/."""
    out: dict[str, Path] = {}
    for d in sorted({p.parent for p in root.rglob("*.jpg")}):
        clip = d.parent.name if d.name == "images" else d.name
        if clip in out:
            raise ValueError(f"two frame folders for clip {clip}: {out[clip]} and {d}")
        out[clip] = d
    return out


def frame_pattern(d: Path) -> tuple[str, int, int]:
    """(ffmpeg input pattern, first number, frame count); frames must be numbered without gaps."""
    names = [p.name for p in d.iterdir() if p.suffix == ".jpg"]
    nums = []
    width = None
    for n in names:
        m = FRAME_RE.match(n)
        if not m:
            raise ValueError(f"{d}: unexpected frame name {n}")
        if width is None:
            width = len(m.group(1))
        elif len(m.group(1)) != width:
            raise ValueError(f"{d}: frame names of different widths")
        nums.append(int(m.group(1)))
    if not nums:
        raise ValueError(f"{d}: no frames")
    nums.sort()
    if nums != list(range(nums[0], nums[0] + len(nums))):
        raise ValueError(f"{d}: frame numbers have gaps ({nums[0]}..{nums[-1]}, {len(nums)} frames)")
    return str(d / f"%0{width}d.jpg"), nums[0], len(nums)


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for b in iter(lambda: f.read(1 << 22), b""):
            h.update(b)
    return h.hexdigest()


def encode_clip(clip: str, d: Path, out_dir: Path, tmp_dir: Path) -> dict:
    pattern, start, n = frame_pattern(d)
    mjpeg = tmp_dir / f"{clip}.mkv"
    out = out_dir / f"{clip}.mp4"
    subprocess.run(["ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-y",
                    "-framerate", str(FPS), "-start_number", str(start), "-i", pattern,
                    "-c:v", "copy", str(mjpeg)], check=True)
    try:
        subprocess.run(["bash", str(reencode_script()), str(mjpeg), str(out)], check=True)
    finally:
        mjpeg.unlink(missing_ok=True)
    return {"clip": clip, "frames": n, "bytes": out.stat().st_size, "sha256": sha256(out)}


def encode_all(dirs: dict[str, Path], out_dir: Path, tmp_dir: Path, workers: int) -> tuple[list[dict], list[dict]]:
    out_dir.mkdir(parents=True, exist_ok=True)
    tmp_dir.mkdir(parents=True, exist_ok=True)
    done, failed = [], []
    with ProcessPoolExecutor(max_workers=workers) as pool:
        futs = {pool.submit(encode_clip, c, d, out_dir, tmp_dir): c for c, d in dirs.items()}
        for i, fut in enumerate(as_completed(futs), 1):
            try:
                done.append(fut.result())
            except Exception as exc:  # listed in the manifest; the summary reports the count
                failed.append({"clip": futs[fut], "error": str(exc)[:500]})
            if i % 200 == 0 or i == len(futs):
                log(f"encoded {i}/{len(futs)} ({len(failed)} failed)")
    return sorted(done, key=lambda r: r["clip"]), sorted(failed, key=lambda r: r["clip"])


def tool_versions() -> dict:
    v = subprocess.run(["ffmpeg", "-version"], capture_output=True, text=True, check=True).stdout.splitlines()
    enc = subprocess.run(["ffmpeg", "-hide_banner", "-h", "encoder=libx264"], capture_output=True, text=True).stdout
    return {"ffmpeg": v[0], "configuration": next((ln for ln in v if ln.startswith("configuration:")), ""),
            "libx264_available": "libx264" in enc}


def list_parts() -> list[tuple[str, str]]:
    import gdown
    files = gdown.download_folder(url=FOLDER, skip_download=True, quiet=True)
    parts = sorted((Path(f.path).name, f.id) for f in files)
    if not parts:
        raise SystemExit("the DoTA folder listed no files")
    return parts


def main() -> int:
    part = int(os.environ["DOTA_PART"])
    if shutil.which("ffmpeg") is None:
        subprocess.run(["apt-get", "install", "-y", "-qq", "ffmpeg"], check=True)
    versions = tool_versions()
    log(f"tools: {versions}")
    if not versions["libx264_available"]:
        raise SystemExit("this ffmpeg has no libx264")

    parts = list_parts()
    log(f"folder parts: {[name for name, _ in parts]}")
    if not 1 <= part <= len(parts):
        raise SystemExit(f"DOTA_PART {part} not in 1..{len(parts)}")
    name, fid = parts[part - 1]
    WORK.mkdir(parents=True, exist_ok=True)
    archive = WORK / name
    import gdown
    log(f"downloading part {part}: {name}")
    t0 = time.time()
    if gdown.download(id=fid, output=str(archive), quiet=True, resume=True) is None:
        raise SystemExit(f"download of {name} failed")
    log(f"downloaded {archive.stat().st_size / 1e9:.2f} GB in {time.time() - t0:.0f} s")

    frames = WORK / "frames"
    with zipfile.ZipFile(archive) as z:
        names = z.namelist()
        log(f"{len(names)} entries; first: {names[:5]}")
        z.extractall(frames)
    archive.unlink()
    dirs = clip_dirs(frames)
    log(f"{len(dirs)} clips in part {part}")

    mp4 = WORK / "mp4"
    t0 = time.time()
    done, failed = encode_all(dirs, mp4, WORK / "tmp", workers=os.cpu_count() or 4)
    log(f"encoded {len(done)} clips in {time.time() - t0:.0f} s; {len(failed)} failed: {failed[:5]}")

    manifest = {"part": part, "archive": name, "spec_section": 12, "fps": FPS, "tools": versions,
                "clips": done, "failed": failed}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "manifest.json").write_text(json.dumps(manifest, indent=1))
    out_zip = OUT / f"dota-ref-part{part}.zip"
    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_STORED, allowZip64=True) as z:
        z.write(OUT / "manifest.json", "manifest.json")
        for r in done:
            z.write(mp4 / f"{r['clip']}.mp4", f"{r['clip']}.mp4")
    log(f"SUMMARY part {part} archive {name} clips {len(done)} failed {len(failed)} "
        f"frames {sum(r['frames'] for r in done)} mp4_bytes {sum(r['bytes'] for r in done)} "
        f"zip_bytes {out_zip.stat().st_size} zip_sha256 {sha256(out_zip)}")
    return 0  # failures are in the manifest and the summary; the output must still be saved


if __name__ == "__main__":
    sys.exit(main())
