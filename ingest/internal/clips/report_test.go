package clips

import (
	"regexp"
	"strings"
	"testing"
	"time"
)

var number = regexp.MustCompile(`\d+(\.\d+)?`)

// The section-3 rules: every number in a sentence is in one of its facts, and no banned word appears.
func checkReport(t *testing.T, name string, r Report) {
	t.Helper()
	banned := []string{"collision", "crash", "accident", "fault", "injur", "speeding", "km/h", "mph"}
	for _, s := range r.Sentences {
		if s.Source == "" || s.Text == "" {
			t.Errorf("%s: empty sentence or source: %+v", name, s)
		}
		for _, n := range number.FindAllString(s.Text, -1) {
			found := false
			for _, v := range s.Facts {
				if str, ok := v.(string); ok && strings.Contains(str, n) {
					found = true
				}
			}
			if !found {
				t.Errorf("%s: %q: %s is in no fact %v", name, s.Text, n, s.Facts)
			}
		}
	}
	lower := strings.ToLower(r.Markdown)
	for _, b := range banned {
		// "no finding of cause or fault" in the closing line is the one allowed use.
		if strings.Contains(strings.ReplaceAll(lower, "no finding of cause or fault", ""), b) {
			t.Errorf("%s: banned word %q in %q", name, b, r.Markdown)
		}
	}
}

func f64(v float64) *float64 { return &v }
func str(v string) *string   { return &v }

func fullDetail() *Detail {
	d := &Detail{
		Summary: Summary{ID: "x", Vehicle: "van-7", Drive: "route-2", MediaStart: f64(100), MediaEnd: f64(121.03),
			Status: "confirmed", RecordedAt: str("2026-11-20T08:16:40.5+05:30"), Lat: f64(12.971234), Lon: f64(77.594567),
			LocationIllustrative: true, Button: true},
		Events: []Event{{Type: "closing_fast", Track: 24, Class: "car", TStart: 112.6, TEnd: 112.8, PeakT: 112.6, Peak: 0.5982},
			{Type: "two_wheeler_weave", Track: 3, Class: "two_wheeler", TStart: 105, TEnd: 107.25, PeakT: 106, Peak: 0.41}},
		Tracks: []Track{{Track: 3, Class: "two_wheeler", FirstT: 101, LastT: 110, Frames: 46, MaxRisk: 0.41},
			{Track: 9, Class: "bus", FirstT: 100, LastT: 120, Frames: 100, MaxRisk: 0},
			{Track: 24, Class: "car", FirstT: 108.2, LastT: 121, Frames: 64, MaxRisk: 0.5982}},
		Verification: &Verification{Verdict: "confirmed", Score: 0.5982, Threshold: 0.393624, Frames: 105},
		AlertList: []AlertRef{{ID: 4, Kind: "driver", CreatedAt: time.Date(2026, 11, 20, 3, 0, 1, 0, time.UTC)},
			{ID: 5, Kind: "confirmed", CreatedAt: time.Date(2026, 11, 20, 3, 4, 0, 0, time.UTC)}},
	}
	return d
}

func TestReportStatesTheRowsAndOnlyThem(t *testing.T) {
	r := BuildReport(fullDetail())
	checkReport(t, "full", r)
	want := []string{
		"Vehicle van-7, drive route-2: this clip covers drive time 100.0 s to 121.0 s.",
		"Recorded 20 November 2026, 08:16:40 +05:30 (local time).",
		"Position 12.97123, 77.59457. This position is illustrative: the footage has no GPS, and a demo route was assigned.",
		"The driver marked this clip with the clip button.",
		"The edge flagged closing fast: a car (track 24), from drive time 112.6 s to 112.8 s, highest risk 0.60 at 112.6 s.",
		"The edge flagged two-wheeler weaving: a two-wheeler (track 3), from drive time 105.0 s to 107.2 s, highest risk 0.41 at 106.0 s.",
		"Track 3 (two-wheeler) was detected in 46 frames from drive time 101.0 s to 110.0 s.",
		"Track 24 (car) was detected in 64 frames from drive time 108.2 s to 121.0 s.",
		"The cloud verifier confirmed the clip: score 0.60 against threshold 0.39, from 105 frames.",
		"An alert was raised for a driver report at 20 November 2026, 03:00:01 UTC.",
		"An alert was raised for a confirmed event at 20 November 2026, 03:04:00 UTC.",
	}
	if len(r.Sentences) != len(want) {
		t.Fatalf("%d sentences, want %d: %+v", len(r.Sentences), len(want), r.Sentences)
	}
	for i, w := range want {
		if r.Sentences[i].Text != w {
			t.Errorf("sentence %d\n have %q\n want %q", i, r.Sentences[i].Text, w)
		}
	}
	// Each event sentence names its own row.
	if r.Sentences[4].Source != "event:0" || r.Sentences[5].Source != "event:1" || r.Sentences[7].Source != "track:24" {
		t.Errorf("sources: %q %q %q", r.Sentences[4].Source, r.Sentences[5].Source, r.Sentences[7].Source)
	}
	if !strings.Contains(r.Markdown, "no finding of cause or fault") {
		t.Error("closing line missing")
	}
}

func TestReportForSparseClips(t *testing.T) {
	cases := map[string]*Detail{
		"bare":    {Summary: Summary{Vehicle: "v", Drive: "d", Status: "pending"}},
		"failed":  {Summary: Summary{Vehicle: "v", Drive: "d", Status: "failed", MediaStart: f64(0), MediaEnd: f64(20)}},
		"gps":     {Summary: Summary{Vehicle: "v", Drive: "d", Status: "pending", Lat: f64(-33.5), Lon: f64(-70.25)}},
		"utc":     {Summary: Summary{Vehicle: "v", Drive: "d", Status: "pending", RecordedAt: str("2026-01-02T03:04:05Z")}},
		"no time": {Summary: Summary{Vehicle: "v", Drive: "d", Status: "pending", RecordedAt: str("not a time")}},
	}
	for name, d := range cases {
		r := BuildReport(d)
		checkReport(t, name, r)
		text := r.Markdown
		switch name {
		case "bare":
			for _, w := range []string{"Vehicle v, drive d.", "no risk events", "has not checked this clip yet"} {
				if !strings.Contains(text, w) {
					t.Errorf("bare: missing %q in %q", w, text)
				}
			}
		case "failed":
			if !strings.Contains(text, "could not check this clip") {
				t.Errorf("failed: %q", text)
			}
		case "gps":
			if !strings.Contains(text, "Position -33.50000, -70.25000, from the vehicle's GPS.") || strings.Contains(text, "illustrative") {
				t.Errorf("gps: %q", text)
			}
		case "utc":
			if !strings.Contains(text, "Recorded 2 January 2026, 03:04:05 UTC (local time).") {
				t.Errorf("utc: %q", text)
			}
		case "no time":
			if strings.Contains(text, "Recorded") {
				t.Errorf("no time: %q", text)
			}
		}
	}
}
