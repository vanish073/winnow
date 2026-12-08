package verify

import "testing"

func pts(vals []float64, confirmed ...float64) []Point {
	ok := map[float64]bool{}
	for _, c := range confirmed {
		ok[c] = true
	}
	var out []Point
	for _, v := range vals {
		out = append(out, Point{Value: v, Confirmed: ok[v]})
	}
	return out
}

func TestChooseThreshold(t *testing.T) {
	vals := []float64{0.40, 0.45, 0.50, 0.60, 0.70, 0.80}
	for _, c := range []struct {
		name      string
		current   float64
		pts       []Point
		min       int
		changed   bool
		want      float64
		wantClips int
	}{
		// 3 of 6 confirmed = 0.5 already reaches the target.
		{"already precise", 0.4, pts(vals, 0.6, 0.7, 0.8), 5, false, 0.4, 6},
		// 2 of 6: raise to the smallest value where precision >= 0.5 over >= 3 clips. At 0.45: 2 of 5;
		// at 0.5: 2 of 4 (0.5, 0.6, 0.7, 0.8 with 0.7 and 0.8 confirmed).
		{"raise", 0.4, pts(vals, 0.7, 0.8), 3, true, 0.5, 6},
		// Same verdicts but at least 5 clips needed: 0.45 has 2 of 5 (0.4), and every higher value has
		// fewer than 5 clips, so none qualifies.
		{"no qualifying threshold", 0.4, pts(vals, 0.7, 0.8), 5, false, 0.4, 6},
		{"too few clips", 0.4, pts(vals[:3]), 5, false, 0.4, 3},
		// Clips below the current threshold are ignored: 4 at or above 0.5, none of them confirmed, and
		// no higher value reaches 0.5 either.
		{"below current ignored", 0.5, pts(vals, 0.4, 0.45), 3, false, 0.5, 4},
	} {
		d := ChooseThreshold(c.current, c.pts, 0.5, c.min)
		if d.Changed != c.changed || d.New != c.want || d.Clips != c.wantClips {
			t.Errorf("%s: %+v", c.name, d)
		}
		if d.New < c.current {
			t.Errorf("%s: lowered the threshold", c.name)
		}
		if d.Reason == "" {
			t.Errorf("%s: no reason", c.name)
		}
	}
}
