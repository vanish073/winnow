"""Ground-truth events (SPEC section 1)."""

from dataclasses import dataclass


@dataclass(frozen=True)
class Event:
    dataset: str
    video_id: str
    type: str
    t_start: float
    t_end: float
    certainty: str = "sure"

    def __post_init__(self) -> None:
        if self.t_start < 0 or self.t_end < self.t_start:
            raise ValueError(f"bad window [{self.t_start}, {self.t_end}] for {self.video_id}")
        if self.certainty not in ("sure", "unsure"):
            raise ValueError(f"bad certainty {self.certainty!r}")
