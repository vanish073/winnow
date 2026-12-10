import csv

import pytest

from winnow_eval.demo_route import SPEED_MPS, WAYPOINTS, fixes, main, metres, position, route_length


def test_haversine_matches_a_known_distance():
    # One degree of latitude is about 111.2 km.
    assert metres((12.0, 77.0), (13.0, 77.0)) == pytest.approx(111_195, rel=1e-3)


def test_positions_move_at_thirty_kmh_and_stay_on_the_route():
    rows = fixes(120)
    assert rows[0][0] == 0.0 and rows[-1][0] == 120.0 and len(rows) == 121
    assert rows[0][1:] == pytest.approx(WAYPOINTS[0])
    for (_, a1, o1), (_, a2, o2) in zip(rows, rows[1:]):
        # Straight-line steps along a polyline are at most the distance driven.
        assert metres((a1, o1), (a2, o2)) <= SPEED_MPS + 1e-6
    lats = [w[0] for w in WAYPOINTS]
    lons = [w[1] for w in WAYPOINTS]
    for _, lat, lon in fixes(3 * route_length() / SPEED_MPS):
        assert min(lats) - 1e-9 <= lat <= max(lats) + 1e-9 and min(lons) - 1e-9 <= lon <= max(lons) + 1e-9


def test_turns_back_at_the_end_and_continues_a_trip():
    total = route_length()
    assert position(total) == pytest.approx(WAYPOINTS[-1])
    assert position(2 * total) == pytest.approx(WAYPOINTS[0])
    assert position(total + 10) == pytest.approx(position(total - 10))
    later = fixes(10, start_s=100)
    assert later[0][1:] == pytest.approx(position(100 * SPEED_MPS))
    assert later[0][0] == 0.0


def test_writes_the_edge_csv(tmp_path):
    out = tmp_path / "route.csv"
    assert main(["--seconds", "5.5", "--out", str(out)]) == 0
    rows = list(csv.reader(out.open()))
    assert rows[0] == ["t", "lat", "lon"]
    assert [r[0] for r in rows[1:]] == ["0.0", "1.0", "2.0", "3.0", "4.0", "5.0", "6.0"]
