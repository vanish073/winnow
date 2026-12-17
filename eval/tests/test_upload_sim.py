import itertools

from winnow_eval.upload_sim import check_and_score, clips_of_video, knapsack, runs_of


def test_runs_of_splits_contiguous_segments():
    assert runs_of({3, 4, 5, 9, 10}) == [(3, 6), (9, 11)]
    assert runs_of(set()) == []


def test_clip_from_one_trigger_has_peak_and_size():
    times = [i * 0.2 for i in range(200)]  # 40 s
    risk = [0.0] * 200
    risk[100] = 0.5  # trigger at 20 s
    risk[101] = 0.7
    clips = clips_of_video(times, risk, 40, 0.39)
    assert len(clips) == 1
    c = clips[0]
    assert c["value"] == 0.7
    assert c["duration_s"] == 21.0  # segments 5..25 (20 s) + one GOP
    assert c["bytes"] == 21 * 4_000_000 // 8


def test_knapsack_is_exact_on_small_cases():
    unit = 1
    vals, wts = [6, 10, 12, 7], [1, 2, 3, 2]
    best = max(sum(v for v, k in zip(vals, pick) if k)
               for pick in itertools.product([0, 1], repeat=4) if sum(w for w, k in zip(wts, pick) if k) <= 5)
    assert knapsack(vals, wts, 5, unit) == best == 23


def offer(i, severe, admitted, committed=0, need=10, reason="threshold", committed_severe=0, reserve=12):
    return {"type": "offer", "id": i, "severe": severe, "admitted": admitted, "committed_before": committed,
            "committed_severe_before": committed_severe, "reserve": reserve, "need": need, "reason": reason}


def req(i, severe, sent, budget=100):
    return {"type": "request", "id": i, "severe": severe, "sent_today": sent, "budget": budget}


def test_gate_checks_catch_each_violation():
    clips = [(0, 0.0, 1, 0.5, 50, 0), (0, 1.0, 2, 0.9, 50, 0)]
    ok = [{"type": "day"}, offer(1, False, True), req(1, False, 10), offer(2, True, True), req(2, True, 20),
          {"type": "done", "id": 2, "arrival_day": 0, "day": 0, "t": 5, "arrival_t": 1, "severe": True},
          {"type": "day_end", "sent_today": 20, "queued": 1}]
    sc = check_and_score(ok, clips, 100)
    assert all(sc["gate"].values())
    assert sc["severe_upload_s"] == [4]
    bad = [{"type": "day"}, offer(1, False, True), offer(2, True, True), req(1, False, 120),
           offer(3, True, False, committed=10, need=10)]
    sc = check_and_score(bad, clips + [(0, 2.0, 3, 0.9, 5, 0)], 100)
    assert sc["violations"]["over_budget"] == 1
    assert sc["violations"]["severe_not_next"] == [2]
    assert sc["violations"]["severe_refused"] == [3]


def test_gate_2b_fails_only_when_normal_clips_took_the_severe_room():
    # docs/UPLOAD.md section 6. Budget 100 MiB, reserve 12 MiB. A severe clip needing 10 MiB is
    # refused at 95 MiB committed: if severe clips had used none of the reserve, normal clips took
    # its room.
    m = 1 << 20
    clips = [(0, 0.0, 1, 0.9, 10 * m, 0)]

    def refused(committed_severe, need=10 * m):
        return [{"type": "day"}, offer(1, True, False, committed=95 * m, committed_severe=committed_severe,
                                       need=need, reserve=12 * m, reason="no_room")]

    sc = check_and_score(refused(0), clips, 100 * m)
    assert sc["gate"]["severe_refused_only_when_full"]  # gate 2 alone does not see it
    assert not sc["gate"]["severe_refused_only_when_reserve_used"]
    assert sc["violations"]["severe_refused_reserve_unused"] == [1]
    # Severe clips used 5 MiB of the 12 already: 5 + 10 > 12, so the refusal is the reserve's own limit.
    assert check_and_score(refused(5 * m), clips, 100 * m)["gate"]["severe_refused_only_when_reserve_used"]
    # A clip bigger than the whole reserve may be refused too.
    assert check_and_score(refused(0, need=13 * m), clips, 100 * m)["gate"]["severe_refused_only_when_reserve_used"]


def test_gate_2b_sees_bug_61_a_reserve_smaller_than_one_clip():
    # Bug 87: the check must not excuse a refusal just because the scheduler's own reserve is small.
    # Old rule at 25 MiB: reserve 2.5 MiB; a 10 MiB severe clip refused with nothing severe committed.
    mib = 1 << 20
    clips = [(0, 0.0, 1, 0.9, 10 * mib, 0)]
    old_rule = [{"type": "day"}, offer(1, True, False, committed=20 * mib, committed_severe=0, need=10 * mib,
                                       reserve=int(2.5 * mib), reason="no_room")]
    sc = check_and_score(old_rule, clips, 25 * mib)
    assert sc["violations"]["severe_refused_reserve_unused"] == [1]
    # The same refusal with 12 MiB of severe clips already committed is the reserve's own limit.
    full = [{"type": "day"}, offer(1, True, False, committed=20 * mib, committed_severe=12 * mib, need=10 * mib,
                                   reserve=12 * mib, reason="no_room")]
    assert check_and_score(full, clips, 25 * mib)["gate"]["severe_refused_only_when_reserve_used"]
