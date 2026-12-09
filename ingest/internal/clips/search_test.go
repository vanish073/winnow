package clips

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"math/rand/v2"
	"net/url"
	"os"
	"path/filepath"
	"reflect"
	"slices"
	"strings"
	"testing"
	"time"
)

// One clip as the test made it: the truth the search is checked against.
type modelClip struct {
	id      string
	vehicle string
	events  []string
	classes []string
	tod     string // "" when the clip has no recorded_at
	lat     *float64
	lon     *float64
	illus   bool
	status  string
}

var (
	allEvents  = []string{"closing_fast", "cut_in", "pedestrian_in_path", "wrong_side"}
	allClasses = []string{"car", "bus", "two_wheeler", "pedestrian", "autorickshaw"}
)

func todOf(h int) string {
	switch {
	case h >= 21 || h < 5:
		return "night"
	case h < 12:
		return "morning"
	case h < 17:
		return "afternoon"
	}
	return "evening"
}

// addSearchClip uploads a clip with random events, tracks, time and place.
func (f *fixture) addSearchClip(r *rand.Rand, seed uint64) modelClip {
	f.t.Helper()
	m := modelClip{vehicle: fmt.Sprintf("v%d", r.IntN(3)), status: "pending"}
	var evs, trs []string
	track := 1
	for _, c := range allClasses {
		if r.IntN(3) == 0 {
			trs = append(trs, fmt.Sprintf(`{"track":%d,"class":%q,"first":101,"last":119,"frames":40,"max_risk":0.5}`, track, c))
			m.classes = append(m.classes, c)
			if r.IntN(2) == 0 {
				e := allEvents[r.IntN(len(allEvents))]
				evs = append(evs, fmt.Sprintf(`{"type":%q,"track":%d,"class":%q,"start":110,"end":112,"peak_t":111,"peak":0.6}`, e, track, c))
				if !slices.Contains(m.events, e) {
					m.events = append(m.events, e)
				}
			}
			track++
		}
	}
	place := ""
	if r.IntN(5) != 0 {
		// Offsets that are not whole hours too; the hour is local to the offset.
		offs := []string{"+05:30", "+00:00", "-04:00", "+05:45"}
		h := r.IntN(24)
		place += fmt.Sprintf(`,"recorded_at":"2026-11-%02dT%02d:%02d:07.5%s"`, 1+r.IntN(28), h, r.IntN(60), offs[r.IntN(len(offs))])
		m.tod = todOf(h)
	}
	if r.IntN(4) != 0 {
		lat, lon := 12.8+r.Float64()*0.4, 77.4+r.Float64()*0.4
		lat, lon = float64(int(lat*1e6))/1e6, float64(int(lon*1e6))/1e6
		m.lat, m.lon = &lat, &lon
		m.illus = r.IntN(2) == 0
		src := map[bool]string{true: "illustrative", false: "gps"}[m.illus]
		place += fmt.Sprintf(`,"location":{"lat":%v,"lon":%v},"location_source":%q`, lat, lon, src)
	}
	data := make([]byte, 2000+r.IntN(1000))
	for i := range data {
		data[i] = byte(r.Uint32())
	}
	sum := sha256.Sum256(data)
	m.id = hex.EncodeToString(sum[:])
	meta := fmt.Sprintf(`{"v":1,"vehicle":%q,"drive":"d","config":1%s,"clip":{"start":100,"end":121,"triggers":[115],"value":0.5,"button":false},`+
		`"events":[%s],"tracks":[%s]}`, m.vehicle, place, strings.Join(evs, ","), strings.Join(trs, ","))
	ctx := context.Background()
	if _, _, err := f.cloud.Create(ctx, m.id, int64(len(data)), json.RawMessage(meta)); err != nil {
		f.t.Fatal(err)
	}
	if st, err := f.cloud.Append(ctx, m.id, 0, data); err != nil || !st.Complete {
		f.t.Fatalf("append: %+v %v", st, err)
	}
	f.data[m.id] = data
	time.Sleep(2 * time.Millisecond)
	return m
}

// matches is the brute-force search: the spec's semantics over the test's own records.
func (m modelClip) matches(q Query, skip string) bool {
	anyOf := func(have, want []string) bool {
		if len(want) == 0 {
			return true
		}
		for _, w := range want {
			if slices.Contains(have, w) {
				return true
			}
		}
		return false
	}
	if skip != "event" && !anyOf(m.events, q.Event) {
		return false
	}
	if skip != "class" && !anyOf(m.classes, q.Class) {
		return false
	}
	if skip != "tod" && len(q.Tod) > 0 && !slices.Contains(q.Tod, m.tod) {
		return false
	}
	if skip != "status" && len(q.Status) > 0 && !slices.Contains(q.Status, m.status) {
		return false
	}
	if q.Vehicle != "" && m.vehicle != q.Vehicle {
		return false
	}
	if skip != "bbox" && q.BBox != nil {
		b := q.BBox
		if m.lat == nil || *m.lon < b[0] || *m.lon > b[2] || *m.lat < b[1] || *m.lat > b[3] {
			return false
		}
	}
	return true
}

func TestSearchMatchesABruteForceOverAGridOfQueries(t *testing.T) {
	f := newFixture(t)
	r := rand.New(rand.NewPCG(13, 13))
	var clips []modelClip // in upload order: oldest first
	for i := 0; i < 40; i++ {
		clips = append(clips, f.addSearchClip(r, uint64(i)))
	}
	// Verify some: high scores confirm, zero rejects.
	byID := map[string]*modelClip{}
	for i := range clips {
		byID[clips[i].id] = &clips[i]
	}
	for i := 0; i < 24; i++ {
		score := 0.0
		if i%2 == 0 {
			score = 0.99
		}
		id := f.verifyNext(score, nil)
		byID[id].status = map[bool]string{true: "confirmed", false: "rejected"}[score > 0]
	}
	// A job that fails three times marks its clip failed.
	ctx := context.Background()
	for k := 0; k < 3; k++ {
		j, err := f.vs.Claim(ctx, time.Minute)
		if err != nil || j == nil {
			t.Fatalf("claim: %v %v", j, err)
		}
		if err := f.vs.Fail(ctx, j, fmt.Errorf("test")); err != nil {
			t.Fatal(err)
		}
		if k == 2 {
			byID[j.ClipID].status = "failed"
		}
	}

	queries := []string{
		"", "event=cut_in", "event=cut_in,wrong_side", "class=bus", "class=bus,two_wheeler&event=closing_fast",
		"tod=night", "tod=morning,evening&class=car", "status=confirmed", "status=pending,failed",
		"vehicle=v1&status=rejected", "bbox=77.4,12.8,77.6,13.0", "bbox=77.5,12.9,77.8,13.2&event=pedestrian_in_path",
		"bbox=77.45,12.85,77.45,12.85", "event=closing_fast&class=pedestrian&tod=afternoon&status=confirmed",
		"tod=night,morning,afternoon,evening", "event=no_such_event",
	}
	for _, raw := range queries {
		vals, _ := url.ParseQuery(raw)
		q, err := ParseQuery(vals)
		if err != nil {
			t.Fatalf("%q: %v", raw, err)
		}
		q.Limit = 200
		got, err := f.apiSearch(raw + "&limit=200")
		if err != nil {
			t.Fatal(err)
		}
		// Results: newest first.
		var want []string
		for i := len(clips) - 1; i >= 0; i-- {
			if clips[i].matches(q, "") {
				want = append(want, clips[i].id)
			}
		}
		var have []string
		for _, c := range got.Clips {
			have = append(have, c.ID)
		}
		if !slices.Equal(have, want) {
			t.Errorf("%q: ids\n have %v\n want %v", raw, have, want)
		}
		// Facet counts, each under the other filters.
		for _, facet := range Facets {
			wantCounts := map[string]int{}
			for _, c := range clips {
				if !c.matches(q, facet) {
					continue
				}
				switch facet {
				case "event":
					for _, e := range c.events {
						wantCounts[e]++
					}
				case "class":
					for _, k := range c.classes {
						wantCounts[k]++
					}
				case "tod":
					if c.tod != "" {
						wantCounts[c.tod]++
					}
				case "status":
					wantCounts[c.status]++
				}
			}
			if !reflect.DeepEqual(got.Facets[facet], wantCounts) {
				t.Errorf("%q: facet %s\n have %v\n want %v", raw, facet, got.Facets[facet], wantCounts)
			}
		}
		// Points: every filter but the box, with a location.
		var wantPts []string
		for i := len(clips) - 1; i >= 0; i-- {
			if clips[i].matches(q, "bbox") && clips[i].lat != nil {
				wantPts = append(wantPts, clips[i].id)
			}
		}
		var havePts []string
		for _, p := range got.Points {
			havePts = append(havePts, p.ID)
			c := byID[p.ID]
			if c.lat == nil || p.Lat != *c.lat || p.Lon != *c.lon || p.Illustrative != c.illus || p.Status != c.status {
				t.Errorf("%q: point %s = %+v, clip %+v", raw, p.ID, p, *c)
			}
		}
		if !slices.Equal(havePts, wantPts) {
			t.Errorf("%q: points\n have %v\n want %v", raw, havePts, wantPts)
		}
	}
}

func (f *fixture) apiSearch(raw string) (*Result, error) {
	var res Result
	if code := f.get("/v1/search?"+raw, &res); code != 200 {
		return nil, fmt.Errorf("status %d", code)
	}
	return &res, nil
}

func TestSearchPagesAndRefusesBadQueries(t *testing.T) {
	f := newFixture(t)
	r := rand.New(rand.NewPCG(5, 5))
	for i := 0; i < 7; i++ {
		f.addSearchClip(r, uint64(i))
	}
	var all []string
	cursor := ""
	for pages := 0; pages < 10; pages++ {
		res, err := f.apiSearch("limit=3&before=" + url.QueryEscape(cursor))
		if err != nil {
			t.Fatal(err)
		}
		for _, c := range res.Clips {
			all = append(all, c.ID)
		}
		if res.Next == "" {
			break
		}
		cursor = res.Next
	}
	if len(all) != 7 {
		t.Fatalf("paged %d clips, want 7", len(all))
	}
	for _, bad := range []string{"tod=noon", "status=done", "bbox=1,2,3", "bbox=10,0,5,1", "bbox=0,0,1,91", "limit=0", "before=x"} {
		if code := f.get("/v1/search?"+bad, nil); code != 400 {
			t.Errorf("%q: status %d, want 400", bad, code)
		}
	}
}

func TestRecordedAtKeepsItsOffsetAndLocationItsSource(t *testing.T) {
	f := newFixture(t)
	data := []byte("a clip with a place and a time, padded to be a clip of some length")
	sum := sha256.Sum256(data)
	id := hex.EncodeToString(sum[:])
	meta := `{"v":1,"vehicle":"x","drive":"d","recorded_at":"2026-11-20T23:59:58.250+05:30",` +
		`"location":{"lat":12.97,"lon":77.59},"location_source":"illustrative","clip":{"start":1,"end":2,"triggers":[],"value":0,"button":false},"events":[],"tracks":[]}`
	ctx := context.Background()
	if _, _, err := f.cloud.Create(ctx, id, int64(len(data)), json.RawMessage(meta)); err != nil {
		t.Fatal(err)
	}
	if _, err := f.cloud.Append(ctx, id, 0, data); err != nil {
		t.Fatal(err)
	}
	var d Detail
	if code := f.get("/v1/clips/"+id, &d); code != 200 {
		t.Fatalf("status %d", code)
	}
	if d.RecordedAt == nil || *d.RecordedAt != "2026-11-20T23:59:58.25+05:30" {
		t.Errorf("recorded_at %v", d.RecordedAt)
	}
	if d.Lat == nil || *d.Lat != 12.97 || *d.Lon != 77.59 || !d.LocationIllustrative {
		t.Errorf("location %v %v %v", d.Lat, d.Lon, d.LocationIllustrative)
	}
	var local int
	if err := f.env.Pool.QueryRow(ctx, "SELECT local_hour FROM clips WHERE id = $1", id).Scan(&local); err != nil || local != 23 {
		t.Errorf("local_hour %d %v", local, err)
	}
	// A location with no valid source is not stored.
	data2 := append([]byte(nil), data...)
	data2[0] = 'b'
	sum = sha256.Sum256(data2)
	id2 := hex.EncodeToString(sum[:])
	meta2 := strings.Replace(meta, `"illustrative"`, `"guess"`, 1)
	if _, _, err := f.cloud.Create(ctx, id2, int64(len(data2)), json.RawMessage(meta2)); err != nil {
		t.Fatal(err)
	}
	if _, err := f.cloud.Append(ctx, id2, 0, data2); err != nil {
		t.Fatal(err)
	}
	var d2 Detail
	f.get("/v1/clips/"+id2, &d2)
	if d2.Lat != nil {
		t.Errorf("location stored without a valid source: %v", *d2.Lat)
	}
}

func TestExportWritesTheSnapshotFromTheStore(t *testing.T) {
	f := newFixture(t)
	r := rand.New(rand.NewPCG(21, 21))
	var clips []modelClip
	for i := 0; i < 8; i++ {
		clips = append(clips, f.addSearchClip(r, uint64(i)))
	}
	dets := []byte(`{"type":"video","width":1280,"height":720,"fps":30,"names":["car"]}` + "\n")
	verified := f.verifyNext(0.99, dets)
	dir := t.TempDir()
	api := New(f.env.Pool, f.env.S3, f.env.Bucket)
	if err := api.Export(context.Background(), dir, 0); err != nil {
		t.Fatal(err)
	}
	var list page
	readJSON(t, filepath.Join(dir, "clips.json"), &list)
	if len(list.Clips) != 8 || list.Clips[0].ID != clips[7].id {
		t.Fatalf("clips.json: %d clips, first %s", len(list.Clips), list.Clips[0].ID)
	}
	for _, c := range clips {
		base := filepath.Join(dir, "clips", c.id)
		video, err := os.ReadFile(base + ".mp4")
		if err != nil || !bytes.Equal(video, f.data[c.id]) {
			t.Errorf("%s.mp4 differs from the upload (%v)", c.id[:8], err)
		}
		var d Detail
		readJSON(t, base+".json", &d)
		var rep Report
		readJSON(t, base+".report.json", &rep)
		if d.ID != c.id || len(rep.Sentences) == 0 {
			t.Errorf("%s: detail %q, %d report sentences", c.id[:8], d.ID, len(rep.Sentences))
		}
		_, err = os.Stat(base + ".dets.jsonl")
		if (c.id == verified) != (err == nil) {
			t.Errorf("%s: dets file present = %v", c.id[:8], err == nil)
		}
	}
	got, _ := os.ReadFile(filepath.Join(dir, "clips", verified+".dets.jsonl"))
	if !bytes.Equal(got, dets) {
		t.Errorf("dets differ: %q", got)
	}
	var idx struct{ Rows []SearchRow }
	readJSON(t, filepath.Join(dir, "search.json"), &idx)
	if len(idx.Rows) != 8 {
		t.Fatalf("search.json: %d rows", len(idx.Rows))
	}
	var chk struct {
		Checks []struct {
			Query  string
			IDs    []string
			Facets map[string]map[string]int
		}
	}
	readJSON(t, filepath.Join(dir, "search-check.json"), &chk)
	if len(chk.Checks) < 10 || chk.Checks[0].Query != "" || len(chk.Checks[0].IDs) != 8 {
		t.Fatalf("search-check.json: %d checks, first %+v", len(chk.Checks), chk.Checks[0])
	}
	// Each check is the API's answer to its query.
	for _, c := range chk.Checks {
		res, err := f.apiSearch(c.Query + "&limit=200")
		if err != nil {
			t.Fatal(err)
		}
		var ids []string
		for _, s := range res.Clips {
			ids = append(ids, s.ID)
		}
		if !slices.Equal(ids, c.IDs) && !(len(ids) == 0 && len(c.IDs) == 0) {
			t.Errorf("check %q: ids differ from the API", c.Query)
		}
	}
}

func readJSON(t *testing.T, path string, v any) {
	t.Helper()
	b, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	if err := json.Unmarshal(b, v); err != nil {
		t.Fatalf("%s: %v", path, err)
	}
}
