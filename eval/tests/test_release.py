import csv

from winnow_eval import release


def test_event_rows_are_the_scorers_windows(tmp_path):
    for label, rows in (("positive", [("00002.mp4", "19.5", "18.6"), ("00001.mp4", "10.0", "")]),
                        ("negative", [("00003.mp4", "", "")])):
        d = tmp_path / "train" / label
        d.mkdir(parents=True)
        with (d / "metadata.csv").open("w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["file_name", "time_of_event", "time_of_alert"])
            w.writerows(rows)
    rows = release.event_rows(tmp_path, {"00001": "tune", "00002": "test", "00003": "test"})
    # Sorted by clip; a missing alert time falls back to 2 s before the event (SPEC section 2).
    assert rows == [
        {"clip": "00001", "split": "tune", "t_start": 8.0, "t_end": 10.0},
        {"clip": "00002", "split": "test", "t_start": 18.6, "t_end": 19.5},
    ]


def test_drive_file_keeps_the_construction():
    meta = {"dataset": "nexar-cont4", "split": "test", "spec_version": "1.2", "drives": {
        "rate_per_hour": 4, "positives_per_drive": 22, "negative_hours": 5.42, "positives_left_out": 19,
        "achieved_events_per_hour": 3.89, "clips": [["a", "b"], ["b", "a"]], "count": 2}}
    d = release.drive_file({"meta": meta})
    assert d["synthetic"] and d["seed"] == 14 and d["drives"] == [["a", "b"], ["b", "a"]]
    assert d["positives_left_out"] == 19


def test_card_metadata_links_are_https():
    # The Hub refuses a card whose license_link is not a full https URL (docs/BUGS.md 86).
    text = (release.ROOT / "eval" / "release" / "CARD.md").read_text()
    header = text.split("---")[1]
    links = [line.split(":", 1)[1].strip() for line in header.splitlines() if line.startswith("license_link:")]
    assert links and all(link.startswith("https://") for link in links)

