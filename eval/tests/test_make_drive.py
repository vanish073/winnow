from winnow_eval.make_drive import order_ids

IDS = ["01", "02", "03", "04", "05", "06"]
POS = {"01", "02", "03"}  # like Nexar: every positive id before every negative


def test_mixed_alternates_positives_and_negatives():
    assert order_ids(IDS, POS, "mixed") == ["01", "04", "02", "05", "03", "06"]


def test_any_keeps_id_order_and_kinds_filter():
    assert order_ids(IDS, POS, "any") == IDS
    assert order_ids(IDS, POS, "positive") == ["01", "02", "03"]
    assert order_ids(IDS, POS, "negative") == ["04", "05", "06"]
