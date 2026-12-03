import pytest

from winnow_eval.splits import split_of


def test_deterministic():
    assert split_of("nexar", "00001") == split_of("nexar", "00001")


def test_known_values_are_frozen():
    # Freezes the rule: if these change, every split changes, which needs a spec version bump.
    assert [split_of("nexar", str(i)) for i in range(10)] == FROZEN


def test_tune_share_close_to_30_percent():
    n = 20_000
    tune = sum(split_of("dota", f"v{i}") == "tune" for i in range(n))
    assert abs(tune / n - 0.30) < 0.01


def test_dataset_is_part_of_the_key():
    a = [split_of("nexar", f"v{i}") for i in range(200)]
    b = [split_of("dota", f"v{i}") for i in range(200)]
    assert a != b


@pytest.mark.parametrize("dataset,group", [("", "x"), ("nexar", "")])
def test_rejects_empty(dataset, group):
    with pytest.raises(ValueError):
        split_of(dataset, group)


FROZEN = ["tune", "tune", "test", "test", "tune", "tune", "test", "tune", "test", "test"]
