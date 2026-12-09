package clips

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"math/rand/v2"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"

	"github.com/minio/minio-go/v7"

	"winnow/ingest/internal/testenv"
	"winnow/ingest/internal/upload"
	"winnow/ingest/internal/verify"
)

type fixture struct {
	t     *testing.T
	env   *testenv.Env
	cloud *upload.Cloud
	vs    *verify.Store
	srv   *httptest.Server
	data  map[string][]byte
}

func newFixture(t *testing.T) *fixture {
	e := testenv.New(t)
	c, err := upload.NewCloud(context.Background(), e.Pool, e.S3, e.Bucket)
	if err != nil {
		t.Fatal(err)
	}
	mux := http.NewServeMux()
	Register(mux, New(e.Pool, e.S3, e.Bucket))
	srv := httptest.NewServer(mux)
	t.Cleanup(srv.Close)
	return &fixture{t: t, env: e, cloud: c, vs: verify.NewStore(e.Pool), srv: srv, data: map[string][]byte{}}
}

// addClip uploads a clip whose meta has one event and one track; returns its id.
func (f *fixture) addClip(seed uint64, value float64, button bool) string {
	f.t.Helper()
	r := rand.New(rand.NewPCG(seed, 7))
	data := make([]byte, 3000)
	for i := range data {
		data[i] = byte(r.Uint32())
	}
	sum := sha256.Sum256(data)
	id := hex.EncodeToString(sum[:])
	meta := fmt.Sprintf(`{"v":1,"vehicle":"car-%d","drive":"d","config":1,"clip":{"start":100,"end":121,"triggers":[115],`+
		`"value":%g,"button":%t},"events":[{"type":"cut_in","track":4,"class":"car","start":110,"end":112,"peak_t":111,`+
		`"peak":0.7}],"tracks":[{"track":4,"class":"car","first":105,"last":118,"frames":60,"max_risk":0.7}]}`,
		seed, value, button)
	ctx := context.Background()
	if _, _, err := f.cloud.Create(ctx, id, int64(len(data)), json.RawMessage(meta)); err != nil {
		f.t.Fatal(err)
	}
	if st, err := f.cloud.Append(ctx, id, 0, data); err != nil || !st.Complete {
		f.t.Fatalf("append: %+v %v", st, err)
	}
	f.data[id] = data
	time.Sleep(2 * time.Millisecond) // distinct created_at, so the order is known
	return id
}

// verifyNext claims the next job and completes it with the score, storing detections when dets is set.
func (f *fixture) verifyNext(score float64, dets []byte) string {
	f.t.Helper()
	ctx := context.Background()
	j, err := f.vs.Claim(ctx, time.Minute)
	if err != nil || j == nil {
		f.t.Fatalf("claim: %v %v", j, err)
	}
	res := verify.Result{ModelSHA256: "m", DetectFPS: 5, Frames: 105, Score: score, RunMs: 1, LabelsKey: "hard/" + j.ClipID + ".jsonl"}
	if dets != nil {
		res.DetsKey = "dets/" + j.ClipID + ".jsonl"
		if _, err := f.env.S3.PutObject(ctx, f.env.Bucket, res.DetsKey, bytes.NewReader(dets), int64(len(dets)),
			minio.PutObjectOptions{}); err != nil {
			f.t.Fatal(err)
		}
	}
	if _, err := f.vs.Complete(ctx, j, res); err != nil {
		f.t.Fatal(err)
	}
	return j.ClipID
}

func (f *fixture) get(path string, out any) int {
	f.t.Helper()
	resp, err := http.Get(f.srv.URL + path)
	if err != nil {
		f.t.Fatal(err)
	}
	defer resp.Body.Close()
	if out != nil && resp.StatusCode == http.StatusOK {
		if err := json.NewDecoder(resp.Body).Decode(out); err != nil {
			f.t.Fatal(err)
		}
	}
	return resp.StatusCode
}

type page struct {
	Clips []Summary `json:"clips"`
	Next  string    `json:"next"`
}

func TestListPagesNewestFirstAndFilters(t *testing.T) {
	f := newFixture(t)
	var ids []string
	for i, c := range []struct {
		value  float64
		button bool
	}{{0.9, false}, {0.5, true}, {0.45, false}, {0.95, false}, {0.6, false}} {
		ids = append(ids, f.addClip(uint64(i+1), c.value, c.button))
	}
	// Button first, then by value: 0.5 button (rejected), 0.95 (confirmed), 0.9 (confirmed); two stay pending.
	f.verifyNext(0.1, nil)
	f.verifyNext(0.8, []byte("x\n"))
	f.verifyNext(0.7, nil)

	var got []string
	before := ""
	for range 10 {
		var p page
		path := "/v1/clips?limit=2"
		if before != "" {
			path += "&before=" + before
		}
		if code := f.get(path, &p); code != http.StatusOK {
			t.Fatalf("list: %d", code)
		}
		for _, c := range p.Clips {
			got = append(got, c.ID)
		}
		if p.Next == "" {
			break
		}
		before = p.Next
	}
	if len(got) != 5 {
		t.Fatalf("paged %d clips", len(got))
	}
	for i := range got {
		if got[i] != ids[len(ids)-1-i] {
			t.Fatalf("order %v, want newest first of %v", got, ids)
		}
	}
	count := map[string]int{}
	for _, flt := range []string{"all", "confirmed", "rejected", "driver", "pending"} {
		var p page
		if code := f.get("/v1/clips?filter="+flt, &p); code != http.StatusOK {
			t.Fatalf("%s: %d", flt, code)
		}
		count[flt] = len(p.Clips)
		for _, c := range p.Clips {
			if flt == "confirmed" && c.Status != "confirmed" || flt == "pending" && c.Status != "pending" {
				t.Errorf("%s row has status %s", flt, c.Status)
			}
		}
	}
	want := map[string]int{"all": 5, "confirmed": 2, "rejected": 1, "driver": 1, "pending": 2}
	for k, v := range want {
		if count[k] != v {
			t.Errorf("filter %s: %d clips, want %d", k, count[k], v)
		}
	}
	for _, bad := range []string{"/v1/clips?filter=nope", "/v1/clips?limit=0", "/v1/clips?limit=x", "/v1/clips?before=junk"} {
		if code := f.get(bad, nil); code != http.StatusBadRequest {
			t.Errorf("%s: %d", bad, code)
		}
	}
}

func TestDetailVideoAndDets(t *testing.T) {
	f := newFixture(t)
	a := f.addClip(1, 0.9, true)
	b := f.addClip(2, 0.4, false)
	dets := []byte(`{"type":"video","width":1280,"height":720,"fps":30,"names":["car"]}` + "\n" +
		`{"type":"det","t":0,"boxes":[],"tracks":[],"risk":0.9}` + "\n")
	if got := f.verifyNext(0.9, dets); got != a {
		t.Fatalf("verified %s, want the button clip first", got)
	}

	var d Detail
	if code := f.get("/v1/clips/"+a, &d); code != http.StatusOK {
		t.Fatalf("detail: %d", code)
	}
	if d.Status != "confirmed" || !d.HasDets || d.Verification == nil || d.Verification.Score != 0.9 ||
		len(d.Events) != 1 || d.Events[0].Type != "cut_in" || len(d.Tracks) != 1 || d.Tracks[0].Frames != 60 ||
		len(d.AlertList) != 2 || d.Alerts[0] != "confirmed" || d.Alerts[1] != "driver" || len(d.EventTypes) != 1 {
		t.Fatalf("detail %+v", d)
	}
	var db Detail
	if code := f.get("/v1/clips/"+b, &db); code != http.StatusOK || db.Status != "pending" || db.Verification != nil || db.HasDets {
		t.Fatalf("pending detail: %d %+v", code, db)
	}
	if code := f.get("/v1/clips/"+fmt.Sprintf("%064d", 0), nil); code != http.StatusNotFound {
		t.Errorf("unknown clip: %d", code)
	}

	// The video redirects to a presigned URL that serves the clip's bytes, with ranges.
	noFollow := &http.Client{CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	resp, err := noFollow.Get(f.srv.URL + "/v1/clips/" + a + "/video")
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	loc := resp.Header.Get("Location")
	if resp.StatusCode != http.StatusFound || loc == "" {
		t.Fatalf("video: %d %q", resp.StatusCode, loc)
	}
	req, _ := http.NewRequest("GET", loc, nil)
	req.Header.Set("Range", "bytes=100-199")
	resp, err = http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	part, _ := io.ReadAll(resp.Body)
	resp.Body.Close()
	if resp.StatusCode != http.StatusPartialContent || !bytes.Equal(part, f.data[a][100:200]) {
		t.Fatalf("presigned range: %d, %d bytes", resp.StatusCode, len(part))
	}
	if code := f.get("/v1/clips/"+fmt.Sprintf("%064d", 0)+"/video", nil); code != http.StatusNotFound {
		t.Errorf("unknown video: %d", code)
	}

	resp, err = http.Get(f.srv.URL + "/v1/clips/" + a + "/dets")
	if err != nil {
		t.Fatal(err)
	}
	body, _ := io.ReadAll(resp.Body)
	resp.Body.Close()
	if resp.StatusCode != http.StatusOK || !bytes.Equal(body, dets) || resp.Header.Get("Content-Type") != "application/x-ndjson" {
		t.Fatalf("dets: %d %q", resp.StatusCode, body)
	}
	if code := f.get("/v1/clips/"+b+"/dets", nil); code != http.StatusNotFound {
		t.Errorf("dets of an unverified clip: %d", code)
	}
	// Verified before S12 (no dets key): 404 too.
	f.verifyNext(0.1, nil)
	if code := f.get("/v1/clips/"+b+"/dets", nil); code != http.StatusNotFound {
		t.Errorf("dets of a clip verified without them: %d", code)
	}
}
