package clips

import (
	"fmt"
	"net/http"
	"strconv"
	"strings"
	"time"
)

// Incident reports (docs/SEARCH.md section 3): template sentences, each made from one row (the clip,
// an event, a track summary, the verification or an alert), saying only what that row holds.

// Sentence is one line of a report. Facts are the row values the text was made from, so a test can
// check them against the row and the text against them.
type Sentence struct {
	Text   string         `json:"text"`
	Source string         `json:"source"` // clip, event:<i>, track:<id>, verification, alert:<id>
	Facts  map[string]any `json:"facts"`
}

// Report is a clip's incident report.
type Report struct {
	Sentences []Sentence `json:"sentences"`
	Markdown  string     `json:"markdown"`
}

// EventLabels name the edge's risk event types (edge/src/risk.cpp).
var EventLabels = map[string]string{
	"closing_fast":       "closing fast",
	"cut_in":             "cut-in",
	"pedestrian_in_path": "pedestrian in path",
	"animal_on_road":     "animal on the road",
	"wrong_side":         "vehicle on the wrong side",
	"two_wheeler_weave":  "two-wheeler weaving",
}

var classLabels = map[string]string{"two_wheeler": "two-wheeler"}

func eventLabel(t string) string {
	if l, ok := EventLabels[t]; ok {
		return l
	}
	return strings.ReplaceAll(t, "_", " ")
}

func classLabel(c string) string {
	if l, ok := classLabels[c]; ok {
		return l
	}
	return strings.ReplaceAll(c, "_", " ")
}

// sec writes a time in seconds with one decimal.
func sec(v float64) string { return strconv.FormatFloat(v, 'f', 1, 64) }

// score writes a score with two decimals.
func score(v float64) string { return strconv.FormatFloat(v, 'f', 2, 64) }

func article(word string) string {
	if word != "" && strings.ContainsRune("aeiou", rune(word[0])) {
		return "an " + word
	}
	return "a " + word
}

// BuildReport writes the report for a clip's detail.
func BuildReport(d *Detail) Report {
	var out []Sentence
	add := func(source string, facts map[string]any, format string, a ...any) {
		out = append(out, Sentence{Text: fmt.Sprintf(format, a...), Source: source, Facts: facts})
	}

	// The clip.
	if d.MediaStart != nil && d.MediaEnd != nil {
		add("clip", map[string]any{"vehicle": d.Vehicle, "drive": d.Drive, "media_start": sec(*d.MediaStart), "media_end": sec(*d.MediaEnd)},
			"Vehicle %s, drive %s: this clip covers drive time %s s to %s s.", d.Vehicle, d.Drive, sec(*d.MediaStart), sec(*d.MediaEnd))
	} else {
		add("clip", map[string]any{"vehicle": d.Vehicle, "drive": d.Drive}, "Vehicle %s, drive %s.", d.Vehicle, d.Drive)
	}
	if d.RecordedAt != nil {
		if t, err := time.Parse(time.RFC3339Nano, *d.RecordedAt); err == nil {
			when := t.Format("2 January 2006, 15:04:05 -07:00")
			if _, off := t.Zone(); off == 0 {
				when = t.Format("2 January 2006, 15:04:05") + " UTC"
			}
			add("clip", map[string]any{"recorded_at": *d.RecordedAt}, "Recorded %s (local time).", when)
		}
	}
	if d.Lat != nil && d.Lon != nil {
		lat, lon := strconv.FormatFloat(*d.Lat, 'f', 5, 64), strconv.FormatFloat(*d.Lon, 'f', 5, 64)
		if d.LocationIllustrative {
			add("clip", map[string]any{"lat": lat, "lon": lon, "illustrative": true},
				"Position %s, %s. This position is illustrative: the footage has no GPS, and a demo route was assigned.", lat, lon)
		} else {
			add("clip", map[string]any{"lat": lat, "lon": lon, "illustrative": false}, "Position %s, %s, from the vehicle's GPS.", lat, lon)
		}
	}
	if d.Button {
		add("clip", map[string]any{"button": true}, "The driver marked this clip with the clip button.")
	}

	// The edge's events, and the tracks they involve.
	involved := map[int]bool{}
	for i, e := range d.Events {
		involved[e.Track] = true
		add(fmt.Sprintf("event:%d", i),
			map[string]any{"type": e.Type, "class": e.Class, "track": strconv.Itoa(e.Track), "t_start": sec(e.TStart), "t_end": sec(e.TEnd), "peak_t": sec(e.PeakT), "peak": score(e.Peak)},
			"The edge flagged %s: %s (track %d), from drive time %s s to %s s, highest risk %s at %s s.",
			eventLabel(e.Type), article(classLabel(e.Class)), e.Track, sec(e.TStart), sec(e.TEnd), score(e.Peak), sec(e.PeakT))
	}
	if len(d.Events) == 0 {
		add("clip", map[string]any{"events": "0"}, "The edge flagged no risk events in this clip.")
	}
	for _, t := range d.Tracks {
		if !involved[t.Track] {
			continue
		}
		add(fmt.Sprintf("track:%d", t.Track),
			map[string]any{"track": strconv.Itoa(t.Track), "class": t.Class, "frames": strconv.Itoa(t.Frames), "first_t": sec(t.FirstT), "last_t": sec(t.LastT)},
			"Track %d (%s) was detected in %d frames from drive time %s s to %s s.",
			t.Track, classLabel(t.Class), t.Frames, sec(t.FirstT), sec(t.LastT))
	}

	// The cloud verifier.
	switch v := d.Verification; {
	case v != nil:
		facts := map[string]any{"verdict": v.Verdict, "score": score(v.Score), "threshold": score(v.Threshold), "frames": strconv.Itoa(v.Frames)}
		add("verification", facts, "The cloud verifier %s the clip: score %s against threshold %s, from %d frames.",
			v.Verdict, score(v.Score), score(v.Threshold), v.Frames)
	case d.Status == "failed":
		add("verification", map[string]any{"status": "failed"}, "The cloud verifier could not check this clip.")
	default:
		add("verification", map[string]any{"status": "pending"}, "The cloud verifier has not checked this clip yet.")
	}

	// Alerts.
	for _, a := range d.AlertList {
		what := map[string]string{"driver": "a driver report", "confirmed": "a confirmed event"}[a.Kind]
		if what == "" {
			what = a.Kind
		}
		at := a.CreatedAt.UTC().Format("2 January 2006, 15:04:05") + " UTC"
		add(fmt.Sprintf("alert:%d", a.ID), map[string]any{"kind": a.Kind, "created_at": a.CreatedAt.UTC().Format(time.RFC3339)},
			"An alert was raised for %s at %s.", what, at)
	}

	var md strings.Builder
	md.WriteString("# Incident report\n\n")
	for _, s := range out {
		md.WriteString("- " + s.Text + "\n")
	}
	md.WriteString("\nThis report only restates what the edge and the cloud verifier recorded. It makes no finding of cause or fault.\n")
	return Report{Sentences: out, Markdown: md.String()}
}

func (a *API) report(w http.ResponseWriter, r *http.Request) {
	d, err := a.Get(r.Context(), r.PathValue("id"))
	if err == errNotFound {
		http.NotFound(w, r)
		return
	}
	if err != nil {
		serverError(w, "report", err)
		return
	}
	writeJSON(w, BuildReport(d))
}
