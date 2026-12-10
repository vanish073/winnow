package verify

import (
	"bufio"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"math/rand/v2"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"

	"winnow/ingest/internal/testenv"
	"winnow/ingest/internal/upload"
)

type fixture struct {
	t     *testing.T
	env   *testenv.Env
	cloud *upload.Cloud
	s     *Store
	seed  uint64
}

func newFixture(t *testing.T) *fixture {
	e := testenv.New(t)
	c, err := upload.NewCloud(context.Background(), e.Pool, e.S3, e.Bucket)
	if err != nil {
		t.Fatal(err)
	}
	return &fixture{t: t, env: e, cloud: c, s: NewStore(e.Pool)}
}

// addClip uploads a small random clip with v1 meta and returns its id.
func (f *fixture) addClip(value float64, button bool, config int) string {
	f.t.Helper()
	f.seed++
	r := rand.New(rand.NewPCG(f.seed, 99))
	data := make([]byte, 2000)
	for i := range data {
		data[i] = byte(r.Uint32())
	}
	sum := sha256.Sum256(data)
	id := hex.EncodeToString(sum[:])
	meta := fmt.Sprintf(`{"v":1,"vehicle":"car-1","drive":"d","config":%d,"clip":{"start":0,"end":20,"triggers":[15],"value":%g,"button":%t},"events":[],"tracks":[]}`,
		config, value, button)
	ctx := context.Background()
	if _, _, err := f.cloud.Create(ctx, id, int64(len(data)), json.RawMessage(meta)); err != nil {
		f.t.Fatal(err)
	}
	if st, err := f.cloud.Append(ctx, id, 0, data); err != nil || !st.Complete {
		f.t.Fatalf("append: %+v %v", st, err)
	}
	return id
}

func (f *fixture) count(sql string, args ...any) int {
	f.t.Helper()
	var n int
	if err := f.env.Pool.QueryRow(context.Background(), sql, args...).Scan(&n); err != nil {
		f.t.Fatal(err)
	}
	return n
}

func result(score float64) Result {
	return Result{ModelSHA256: "abc", DetectFPS: 5, Frames: 100, Score: score, RunMs: 10, LabelsKey: "hard/x.jsonl"}
}

func TestVerdictConfirmsAboveTheThresholdAndNamesHardExamples(t *testing.T) {
	for _, c := range []struct {
		score   float64
		button  bool
		verdict string
		hard    string
	}{{0.5, false, "confirmed", ""}, {0.4, false, "rejected", "rejected"}, {0.39, true, "rejected", "driver_unconfirmed"},
		{0.9, true, "confirmed", ""}} {
		v, h := Verdict(c.score, 0.4, c.button)
		if v != c.verdict || h != c.hard {
			t.Errorf("Verdict(%v, 0.4, %v) = %s %s", c.score, c.button, v, h)
		}
	}
}

func TestRecordingAClipQueuesOneJobAndOneDriverAlert(t *testing.T) {
	f := newFixture(t)
	ctx := context.Background()
	btn := f.addClip(0.1, true, 1)
	plain := f.addClip(0.6, false, 1)
	if _, err := f.cloud.Get(ctx, btn); err != nil { // finishing again changes nothing
		t.Fatal(err)
	}
	if n := f.count(`SELECT count(*) FROM verify_jobs WHERE state = 'queued'`); n != 2 {
		t.Fatalf("jobs = %d", n)
	}
	if n := f.count(`SELECT count(*) FROM alerts WHERE kind = 'driver' AND clip_id = $1`, btn); n != 1 {
		t.Fatalf("driver alerts = %d", n)
	}
	if n := f.count(`SELECT count(*) FROM alerts WHERE clip_id = $1`, plain); n != 0 {
		t.Fatal("alert for a clip nobody verified")
	}
	if n := f.count(`SELECT count(*) FROM clips WHERE config_version = 1`); n != 2 {
		t.Fatalf("clips with config 1 = %d", n)
	}
}

func TestUnknownConfigVersionIsStoredAsNull(t *testing.T) {
	f := newFixture(t)
	id := f.addClip(0.5, false, 77)
	if n := f.count(`SELECT count(*) FROM clips WHERE id = $1 AND config_version IS NULL`, id); n != 1 {
		t.Fatal("unknown config version not stored as NULL")
	}
	// Its job falls back to the latest config's threshold.
	j, err := f.s.Claim(context.Background(), time.Minute)
	if err != nil || j == nil || j.ConfigVersion != 1 || j.Threshold != 0.393624 {
		t.Fatalf("claim: %+v %v", j, err)
	}
}

func TestClaimTakesButtonClipsFirstThenByValue(t *testing.T) {
	f := newFixture(t)
	low := f.addClip(0.45, false, 1)
	high := f.addClip(0.9, false, 1)
	btn := f.addClip(0.0, true, 1)
	var got []string
	for i := 0; i < 4; i++ {
		j, err := f.s.Claim(context.Background(), time.Minute)
		if err != nil {
			t.Fatal(err)
		}
		if j == nil {
			break
		}
		got = append(got, j.ClipID)
	}
	if want := []string{btn, high, low}; fmt.Sprint(got) != fmt.Sprint(want) {
		t.Fatalf("order %v, want %v", got, want)
	}
}

func TestTwoWorkersNeverClaimTheSameJob(t *testing.T) {
	f := newFixture(t)
	for i := 0; i < 5; i++ {
		f.addClip(0.5+float64(i)/100, false, 1)
	}
	var mu sync.Mutex
	seen := map[string]int{}
	var wg sync.WaitGroup
	for w := 0; w < 4; w++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for {
				j, err := f.s.Claim(context.Background(), time.Minute)
				if err != nil {
					t.Error(err)
					return
				}
				if j == nil {
					return
				}
				mu.Lock()
				seen[j.ClipID]++
				mu.Unlock()
			}
		}()
	}
	wg.Wait()
	if len(seen) != 5 {
		t.Fatalf("claimed %d of 5 jobs", len(seen))
	}
	for id, n := range seen {
		if n != 1 {
			t.Fatalf("job %s claimed %d times", id[:8], n)
		}
	}
}

func TestAWorkerThatDiesLeavesNoResultAndTheJobIsTakenAgain(t *testing.T) {
	f := newFixture(t)
	ctx := context.Background()
	id := f.addClip(0.7, false, 1)
	// A 1 s lease: a much shorter one can run out before the next line under a loaded test run (bug 72).
	j, err := f.s.Claim(ctx, time.Second)
	if err != nil || j == nil {
		t.Fatal(j, err)
	}
	// The worker dies here: no Complete, no Fail.
	if again, _ := f.s.Claim(ctx, time.Minute); again != nil {
		t.Fatal("a leased job was claimed before its lease ran out")
	}
	time.Sleep(2100 * time.Millisecond) // the lease is rounded to Postgres time; leave margin
	j2, err := f.s.Claim(ctx, time.Minute)
	if err != nil || j2 == nil || j2.ClipID != id || j2.Attempts != 2 {
		t.Fatalf("retake: %+v %v", j2, err)
	}
	if n := f.count(`SELECT count(*) FROM alerts`); n != 0 {
		t.Fatal("alert without a result")
	}
	if v, err := f.s.Complete(ctx, j2, result(0.8)); err != nil || v != "confirmed" {
		t.Fatal(v, err)
	}
	// The first worker comes back and completes too: nothing doubles.
	if _, err := f.s.Complete(ctx, j, result(0.8)); err != nil {
		t.Fatal(err)
	}
	if n := f.count(`SELECT count(*) FROM alerts WHERE kind = 'confirmed'`); n != 1 {
		t.Fatalf("confirmed alerts = %d", n)
	}
	if n := f.count(`SELECT count(*) FROM verifications`); n != 1 {
		t.Fatalf("verifications = %d", n)
	}
}

func TestThreeFailuresMarkTheJobFailed(t *testing.T) {
	f := newFixture(t)
	ctx := context.Background()
	id := f.addClip(0.7, false, 1)
	for i := 1; i <= MaxAttempts; i++ {
		j, err := f.s.Claim(ctx, time.Minute)
		if err != nil || j == nil || j.Attempts != i {
			t.Fatalf("attempt %d: %+v %v", i, j, err)
		}
		if err := f.s.Fail(ctx, j, fmt.Errorf("boom %d", i)); err != nil {
			t.Fatal(err)
		}
	}
	if j, _ := f.s.Claim(ctx, time.Minute); j != nil {
		t.Fatal("a failed job was claimed again")
	}
	var state, last string
	f.env.Pool.QueryRow(ctx, `SELECT state, last_error FROM verify_jobs WHERE clip_id = $1`, id).Scan(&state, &last)
	if state != "failed" || last != "boom 3" {
		t.Fatalf("state %s, last error %q", state, last)
	}
}

func TestAnExpiredLeaseAfterTheLastAttemptFailsTheJob(t *testing.T) {
	f := newFixture(t)
	ctx := context.Background()
	f.addClip(0.7, false, 1)
	for i := 1; i <= MaxAttempts; i++ {
		if j, err := f.s.Claim(ctx, 10*time.Millisecond); err != nil || j == nil {
			t.Fatalf("attempt %d: %v", i, err)
		}
		time.Sleep(1100 * time.Millisecond)
	}
	if j, _ := f.s.Claim(ctx, time.Minute); j != nil {
		t.Fatal("claimed after the last attempt")
	}
	if n := f.count(`SELECT count(*) FROM verify_jobs WHERE state = 'failed'`); n != 1 {
		t.Fatal("job not marked failed")
	}
}

func TestCompleteRecordsAlertsAndHardExamples(t *testing.T) {
	f := newFixture(t)
	ctx := context.Background()
	ok := f.addClip(0.9, false, 1)
	bad := f.addClip(0.5, false, 1)
	btn := f.addClip(0.0, true, 1)
	scores := map[string]float64{ok: 0.7, bad: 0.1, btn: 0.0}
	for {
		j, err := f.s.Claim(ctx, time.Minute)
		if err != nil {
			t.Fatal(err)
		}
		if j == nil {
			break
		}
		r := result(scores[j.ClipID])
		r.LabelsKey = "hard/" + j.ClipID + ".jsonl"
		if _, err := f.s.Complete(ctx, j, r); err != nil {
			t.Fatal(err)
		}
	}
	if n := f.count(`SELECT count(*) FROM alerts WHERE kind = 'confirmed' AND clip_id = $1`, ok); n != 1 {
		t.Fatal("no confirmed alert")
	}
	for id, reason := range map[string]string{bad: "rejected", btn: "driver_unconfirmed"} {
		if n := f.count(`SELECT count(*) FROM hard_examples WHERE clip_id = $1 AND reason = $2`, id, reason); n != 1 {
			t.Fatalf("hard example %s missing", reason)
		}
	}
	if n := f.count(`SELECT count(*) FROM verify_jobs WHERE state = 'done'`); n != 3 {
		t.Fatalf("done jobs = %d", n)
	}
	list, err := f.s.Alerts(ctx, 0, 10)
	if err != nil || len(list) != 2 || list[0].Kind != "driver" || list[1].Kind != "confirmed" || *list[1].Score != 0.7 {
		t.Fatalf("alerts %+v %v", list, err)
	}
	// A hard example must come with its labels.
	j := &Job{ClipID: bad, Threshold: 0.4}
	if _, err := f.s.Complete(ctx, j, Result{Score: 0.1}); err == nil {
		t.Fatal("hard example accepted without labels")
	}
}

func TestPublishedConfigVersionsAreDenseAndOrdered(t *testing.T) {
	f := newFixture(t)
	ctx := context.Background()
	var wg sync.WaitGroup
	got := make(chan int, 8)
	for i := 0; i < 8; i++ {
		wg.Add(1)
		go func(i int) {
			defer wg.Done()
			v, err := f.s.PublishConfig(ctx, json.RawMessage(fmt.Sprintf(`{"clip_threshold":0.%d5}`, i+1)), "test")
			if err != nil {
				t.Error(err)
			}
			got <- v
		}(i)
	}
	wg.Wait()
	close(got)
	seen := map[int]bool{}
	for v := range got {
		seen[v] = true
	}
	for v := 2; v <= 9; v++ {
		if !seen[v] {
			t.Fatalf("versions %v, want 2..9", seen)
		}
	}
	if c, _ := f.s.LatestConfig(ctx); c.Version != 9 {
		t.Fatalf("latest %d", c.Version)
	}
	for _, bad := range []string{`{}`, `{"clip_threshold":1.5}`, `{"clip_threshold":"x"}`, `not json`} {
		if _, err := f.s.PublishConfig(ctx, json.RawMessage(bad), "bad"); err == nil {
			t.Errorf("published %s", bad)
		}
	}
}

func TestHTTPConfigAlertsAndStream(t *testing.T) {
	f := newFixture(t)
	ctx := context.Background()
	old := PollEvery
	PollEvery = 20 * time.Millisecond
	defer func() { PollEvery = old }()
	mux := http.NewServeMux()
	Register(mux, f.s)
	srv := httptest.NewServer(mux)
	defer srv.Close()

	resp, err := http.Get(srv.URL + "/v1/config")
	if err != nil {
		t.Fatal(err)
	}
	var cfg map[string]any
	json.NewDecoder(resp.Body).Decode(&cfg)
	resp.Body.Close()
	if cfg["version"] != float64(1) || cfg["clip_threshold"] != 0.393624 || resp.Header.Get("ETag") != `"1"` {
		t.Fatalf("config %v %s", cfg, resp.Header.Get("ETag"))
	}
	req, _ := http.NewRequest("GET", srv.URL+"/v1/config", nil)
	req.Header.Set("If-None-Match", `"1"`)
	if r, err := http.DefaultClient.Do(req); err != nil || r.StatusCode != http.StatusNotModified {
		t.Fatalf("conditional get: %v %v", r.StatusCode, err)
	}

	first := f.addClip(0.1, true, 1) // driver alert 1, before the stream opens
	sctx, cancel := context.WithCancel(ctx)
	defer cancel()
	sreq, _ := http.NewRequestWithContext(sctx, "GET", srv.URL+"/v1/alerts/stream", nil)
	sresp, err := http.DefaultClient.Do(sreq)
	if err != nil {
		t.Fatal(err)
	}
	defer sresp.Body.Close()
	second := f.addClip(0.2, true, 1)
	rd := bufio.NewReader(sresp.Body)
	var data string
	deadline := time.Now().Add(5 * time.Second)
	for time.Now().Before(deadline) && data == "" {
		line, err := rd.ReadString('\n')
		if err != nil {
			t.Fatal(err)
		}
		if strings.HasPrefix(line, "data: ") {
			data = strings.TrimPrefix(strings.TrimSpace(line), "data: ")
		}
	}
	var a Alert
	if err := json.Unmarshal([]byte(data), &a); err != nil || a.ClipID != second || a.Kind != "driver" {
		t.Fatalf("stream sent %q (want only the new alert, for %s)", data, second[:8])
	}
	resp, err = http.Get(srv.URL + "/v1/alerts?after=0")
	if err != nil {
		t.Fatal(err)
	}
	var list []Alert
	json.NewDecoder(resp.Body).Decode(&list)
	resp.Body.Close()
	if len(list) != 2 || list[0].ClipID != first || list[1].ClipID != second {
		t.Fatalf("list %+v", list)
	}
}

func TestFeedbackOnVerdictsPublishesOnlyWhenTheThresholdMoves(t *testing.T) {
	f := newFixture(t)
	ctx := context.Background()
	// Six clips cut under config 1; the verifier confirms only the two highest: precision 2/6. The
	// smallest value with precision >= 0.5 over >= 3 clips is 0.5 (2 of 4).
	vals := []float64{0.40, 0.45, 0.50, 0.60, 0.70, 0.80}
	conf := map[float64]bool{0.70: true, 0.80: true}
	byID := map[string]float64{}
	for _, v := range vals {
		byID[f.addClip(v, false, 1)] = v
	}
	f.addClip(0.1, true, 1) // a button-only clip below the threshold doesn't count
	for {
		j, err := f.s.Claim(ctx, time.Minute)
		if err != nil {
			t.Fatal(err)
		}
		if j == nil {
			break
		}
		score := 0.0
		if conf[byID[j.ClipID]] {
			score = 0.9
		}
		if _, err := f.s.Complete(ctx, j, result(score)); err != nil {
			t.Fatal(err)
		}
	}
	d, v, err := f.s.Feedback(ctx, 0.5, 3, false)
	if err != nil || !d.Changed || d.New != 0.5 || v != 1 || d.Clips != 6 || d.NewClips != 4 {
		t.Fatalf("dry run: %+v version %d %v", d, v, err)
	}
	d, v, err = f.s.Feedback(ctx, 0.5, 3, true)
	if err != nil || v != 2 {
		t.Fatalf("publish: %+v %d %v", d, v, err)
	}
	c, _ := f.s.LatestConfig(ctx)
	if !strings.Contains(string(c.Body), `"clip_threshold": 0.5`) || !strings.Contains(c.Reason, "feedback on config 1") {
		t.Fatalf("config 2: %s %s", c.Body, c.Reason)
	}
	// Config 2 has no verified clips yet: nothing changes.
	if d, v, _ := f.s.Feedback(ctx, 0.5, 3, true); d.Changed || v != 2 {
		t.Fatalf("second feedback: %+v %d", d, v)
	}
}
