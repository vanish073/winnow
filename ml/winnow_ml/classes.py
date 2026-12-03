"""Load ml/classes.yaml (the single source of class names and mappings)."""

from pathlib import Path

import yaml

CLASSES_YAML = Path(__file__).resolve().parents[1] / "classes.yaml"


class UnknownLabel(ValueError):
    pass


class ClassMap:
    def __init__(self, source: str, path: Path = CLASSES_YAML):
        spec = yaml.safe_load(Path(path).read_text(encoding="utf-8"))
        self.names = [spec["winnow"][i] for i in sorted(spec["winnow"])]
        self.index = {n: i for i, n in enumerate(self.names)}
        src = spec[source]
        self.map = {str(k): v for k, v in src["map"].items()}
        self.drop = {str(x) for x in src.get("drop", [])}
        bad = {v for v in self.map.values() if v not in self.index}
        if bad:
            raise ValueError(f"{source}: maps to unknown winnow classes {sorted(bad)}")
        overlap = set(self.map) & self.drop
        if overlap:
            raise ValueError(f"{source}: labels both mapped and dropped: {sorted(overlap)}")

    def lookup(self, label) -> int | None:
        """Winnow class id, None for a dropped label; raises UnknownLabel otherwise."""
        key = str(label)
        if key in self.map:
            return self.index[self.map[key]]
        if key in self.drop:
            return None
        raise UnknownLabel(f"label {key!r} is neither mapped nor dropped in classes.yaml")
