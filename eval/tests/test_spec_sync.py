"""The code's constants must match the spec text."""

import re
from pathlib import Path

from winnow_eval import spec

SPEC_TEXT = (Path(__file__).resolve().parents[1] / "SPEC.md").read_text(encoding="utf-8")


def test_version_matches_spec_header():
    m = re.search(r"\*\*Spec version: ([0-9.]+)\*\*", SPEC_TEXT)
    assert m, "SPEC.md has no version header"
    assert m.group(1) == spec.SPEC_VERSION


def test_clip_shape_in_spec():
    assert f"[t - {spec.PRE_ROLL_SECONDS:g} s, t + {spec.POST_ROLL_SECONDS:g} s]" in SPEC_TEXT


def test_every_event_type_in_spec():
    for t in spec.EVENT_TYPES:
        assert f"`{t}`" in SPEC_TEXT, t
    assert set(spec.INDIA_EVENT_TYPES) <= set(spec.EVENT_TYPES)


def test_split_rule_in_spec():
    assert f"% 100 < {spec.TUNE_PERCENT}` → `tune`" in SPEC_TEXT


def test_budgets_in_spec():
    pct = ", ".join(f"{b * 100:g}%" for b in spec.BUDGETS)
    assert "{" + pct + "}" in SPEC_TEXT


def test_taxonomy_targets_are_known_types():
    rows = (Path(__file__).resolve().parents[1] / "taxonomy.csv").read_text().splitlines()[1:]
    for row in rows:
        assert row.split(",")[2] in spec.EVENT_TYPES, row
