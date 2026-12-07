import pytest

from winnow_eval.nettrace import netlog_trace, ucc5g_trace


def row(state, dl):
    return {"State": state, "DL_bitrate": dl}


def test_ucc5g_scales_download_median_and_carries_idle_forward():
    rows = [row("I", "5"), row("D", "1000"), row("D", "3000"), row("I", "7"), row("D", "0"), row("D", "2000")]
    pts = ucc5g_trace(rows, uplink_kbps=500)
    # median of download seconds (1000, 3000, 0, 2000) = 1500 -> scale 1/3
    assert [k for _, k in pts] == [0.0, 333.333, 1000.0, 1000.0, 0.0, 666.667]
    assert [t for t, _ in pts] == [0, 1, 2, 3, 4, 5]


def test_ucc5g_needs_download_seconds():
    with pytest.raises(ValueError):
        ucc5g_trace([row("I", "5"), row("D", "-")], 500)


def test_netlog_holds_each_result_and_failures_are_dead():
    rows = [{"unix_ms": "1000", "ok": "1", "kbps": "900.5"}, {"unix_ms": "16000", "ok": "0", "kbps": "0"},
            {"unix_ms": "31000", "ok": "1", "kbps": "1200"}]
    assert netlog_trace(rows) == [(0.0, 900.5), (15.0, 0.0), (30.0, 1200.0)]


def test_netlog_times_must_increase():
    with pytest.raises(ValueError):
        netlog_trace([{"unix_ms": "1000", "ok": "1", "kbps": "1"}, {"unix_ms": "1000", "ok": "1", "kbps": "1"}])
