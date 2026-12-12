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


# Sections 1-10 as frozen in 1.1. Version 1.2 only added sections 11-12, so 1.1 results carry over
# (SPEC changelog); this hash makes any edit to the old sections fail loudly.
SECTIONS_1_TO_10_SHA256 = "564813223c0c8aa189d11b118f5e45826c9e1105b94f56af49d889a551eae7e2"


def test_sections_1_to_10_unchanged_since_1_1():
    import hashlib
    a = SPEC_TEXT.index("## 1. Objects")
    b = SPEC_TEXT.index("## 11. Synthetic continuous drives")
    assert hashlib.sha256(SPEC_TEXT[a:b].encode()).hexdigest() == SECTIONS_1_TO_10_SHA256
    assert spec.COMPATIBLE_SPEC_VERSIONS == ("1.1", "1.2")


def test_section_11_constants_in_spec():
    assert f"r = {spec.CONT_RATES_PER_HOUR[0]} and r = {spec.CONT_RATES_PER_HOUR[1]} events per hour" in SPEC_TEXT
    assert f"seed `{spec.CONT_SEED}`" in SPEC_TEXT
    assert f"random.Random({spec.CONT_SEED})" in SPEC_TEXT
    assert f"extracted at {spec.DOTA_FPS} fps" in SPEC_TEXT
