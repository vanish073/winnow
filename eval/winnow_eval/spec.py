"""Constants fixed by eval/SPEC.md. A test checks this file against the spec text."""

SPEC_VERSION = "1.2"

# Versions whose results carry over unchanged: 1.2 only added sections 11-12 (SPEC changelog).
COMPATIBLE_SPEC_VERSIONS = ("1.1", "1.2")

# Section 1: reference encoding
SEGMENT_SECONDS = 1.0

# Section 3: capture
LEAD_UP_SECONDS = 5.0
PARTIAL_CAPTURE_FRACTION = 0.5

# Section 5: common clip shape
PRE_ROLL_SECONDS = 15.0
POST_ROLL_SECONDS = 5.0
MIN_TRIGGER_GAP_SECONDS = 5.0
RANDOM_BASELINE_SEEDS = 100

# Section 6: taxonomy
EVENT_TYPES = (
    "collision",
    "near_miss",
    "closing_fast",
    "cut_in",
    "pedestrian_in_path",
    "wrong_side",
    "animal_on_road",
    "two_wheeler_weave",
)
INDIA_EVENT_TYPES = ("wrong_side", "animal_on_road", "two_wheeler_weave")

# Section 8: splits
TUNE_PERCENT = 30

# Section 9: reported numbers
BUDGETS = (0.01, 0.02, 0.05, 0.10)
AUC_MAX_BYTES_FRACTION = 0.10
BOOTSTRAP_RESAMPLES = 1000
FA_LIMITS_PER_VEHICLE_DAY = (1, 3, 5)
VEHICLE_DAY_HOURS = 8.0

# Section 11: synthetic continuous drives
CONT_RATES_PER_HOUR = (1, 4)
CONT_SEED = 14

# Section 12: DoTA
DOTA_FPS = 10
