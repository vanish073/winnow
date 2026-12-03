"""SPEC 8: split files may not change after they are frozen."""

import hashlib
from pathlib import Path

SPLITS = Path(__file__).resolve().parents[1] / "splits"


def test_every_split_file_matches_its_lock():
    lock = (SPLITS / "LOCK").read_text().split("\n")
    entries = [line.split() for line in lock if line.strip()]
    assert entries, "LOCK is empty"
    for digest, name in entries:
        actual = hashlib.sha256((SPLITS / name).read_bytes()).hexdigest()
        assert actual == digest, f"{name} changed after it was frozen"


def test_every_split_file_is_locked():
    locked = {line.split()[1] for line in (SPLITS / "LOCK").read_text().splitlines() if line.strip()}
    assert {p.name for p in SPLITS.glob("*.csv")} == locked
