"""Kaggle job (CPU): pack the converted IDD dataset into one zip, so a Colab notebook can fetch it in
one download (listing the 42k-file kernel output hits the API rate limit, docs/BUGS.md #19).

Input (kernel source): the IDD conversion kernel. Output: /kaggle/working/idd640.zip (stored, not
compressed: JPEGs don't shrink) and its SHA-256 in the log.
"""

import hashlib
import os
import sys
import zipfile
from pathlib import Path

from common import find_dataset, log

OUT = Path(os.environ.get("WINNOW_OUT", "/kaggle/working"))


def main() -> int:
    ds = find_dataset()
    out = OUT / "idd640.zip"
    n = 0
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_STORED, allowZip64=True) as z:
        for p in sorted(ds.rglob("*")):
            if p.is_file():
                z.write(p, Path("idd640") / p.relative_to(ds))
                n += 1
    h = hashlib.sha256()
    with out.open("rb") as f:
        for b in iter(lambda: f.read(1 << 22), b""):
            h.update(b)
    log(f"SUMMARY files {n} bytes {out.stat().st_size} sha256 {h.hexdigest()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
