"""Deterministic tune/test assignment (SPEC section 8)."""

import hashlib

from winnow_eval.spec import TUNE_PERCENT


def split_of(dataset: str, group_id: str) -> str:
    """Return "tune" or "test" for a group (video id, or ride id for own footage)."""
    if not dataset or not group_id:
        raise ValueError("dataset and group_id must be non-empty")
    digest = hashlib.sha256(f"{dataset}:{group_id}".encode("utf-8")).hexdigest()
    return "tune" if int(digest[:8], 16) % 100 < TUNE_PERCENT else "test"


def write_split_file(dataset: str, group_ids: list[str], path) -> str:
    """Write `group_id,split` rows sorted by id; return the file's sha256."""
    from pathlib import Path

    rows = sorted(set(group_ids))
    text = "group_id,split\n" + "".join(f"{g},{split_of(dataset, g)}\n" for g in rows)
    Path(path).write_text(text, encoding="utf-8")
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def read_split_file(path) -> dict[str, str]:
    from pathlib import Path

    lines = Path(path).read_text(encoding="utf-8").splitlines()
    if lines[0] != "group_id,split":
        raise ValueError(f"{path}: bad header")
    return dict(line.split(",") for line in lines[1:])
