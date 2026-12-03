"""Deterministic tune/test assignment (SPEC section 8)."""

import hashlib

from winnow_eval.spec import TUNE_PERCENT


def split_of(dataset: str, group_id: str) -> str:
    """Return "tune" or "test" for a group (video id, or ride id for own footage)."""
    if not dataset or not group_id:
        raise ValueError("dataset and group_id must be non-empty")
    digest = hashlib.sha256(f"{dataset}:{group_id}".encode("utf-8")).hexdigest()
    return "tune" if int(digest[:8], 16) % 100 < TUNE_PERCENT else "test"
