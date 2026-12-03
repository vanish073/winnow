"""Nexar collision prediction: ground truth per SPEC section 2."""

import csv
from pathlib import Path

from winnow_eval.events import Event

DATASET = "nexar"
REQUIRED_COLUMNS = {"file_name", "time_of_event", "time_of_alert"}
FALLBACK_WINDOW_SECONDS = 2.0


def video_id(file_name: str) -> str:
    if not file_name.endswith(".mp4"):
        raise ValueError(f"unexpected file name {file_name!r}")
    return file_name[: -len(".mp4")]


def load_train(meta_dir: Path) -> tuple[list[str], list[Event]]:
    """Return (all video ids, events) from train/{positive,negative}/metadata.csv."""
    ids: list[str] = []
    events: list[Event] = []
    for label in ("positive", "negative"):
        path = Path(meta_dir) / "train" / label / "metadata.csv"
        with path.open(newline="", encoding="utf-8") as f:
            reader = csv.DictReader(f)
            missing = REQUIRED_COLUMNS - set(reader.fieldnames or ())
            if missing:
                raise ValueError(f"{path}: missing columns {sorted(missing)} (SPEC section 2)")
            for row in reader:
                vid = video_id(row["file_name"])
                ids.append(vid)
                if label == "negative":
                    if row["time_of_event"]:
                        raise ValueError(f"negative clip {vid} has an event time")
                    continue
                t_event = float(row["time_of_event"])
                t_alert = float(row["time_of_alert"]) if row["time_of_alert"] else None
                if t_alert is None:
                    t_alert = max(0.0, t_event - FALLBACK_WINDOW_SECONDS)
                if t_alert > t_event:
                    raise ValueError(f"{vid}: alert {t_alert} after event {t_event}")
                # Nexar treats collisions and near-misses alike; the taxonomy maps it.
                events.append(Event(DATASET, vid, "collision_or_near_miss", t_alert, t_event))
    if len(set(ids)) != len(ids):
        raise ValueError("duplicate video ids in Nexar metadata")
    return ids, events
