package verify

import (
	"context"
	"encoding/json"
	"fmt"
	"sort"
)

// Point is one verified clip cut by the edge's risk: its edge value (peak frame risk) and whether the
// verifier confirmed it.
type Point struct {
	Value     float64
	Confirmed bool
}

// Decision is the feedback rule's outcome (docs/VERIFIER.md section 5).
type Decision struct {
	Current   float64 `json:"current"`
	New       float64 `json:"new"`
	Changed   bool    `json:"changed"`
	Clips     int     `json:"clips"`
	Precision float64 `json:"precision_at_current"`
	NewClips  int     `json:"clips_at_new"`
	NewPrec   float64 `json:"precision_at_new"`
	Reason    string  `json:"reason"`
}

// ChooseThreshold applies the feedback rule. Only clips with value >= current count (they are what
// the current threshold uploads). Candidates are the current threshold and every clip value above it;
// the new threshold is the smallest candidate whose precision reaches target over at least minClips
// clips. It never lowers the threshold: below it nothing was uploaded, so nothing is known.
func ChooseThreshold(current float64, pts []Point, target float64, minClips int) Decision {
	var kept []Point
	for _, p := range pts {
		if p.Value >= current {
			kept = append(kept, p)
		}
	}
	sort.Slice(kept, func(i, j int) bool { return kept[i].Value < kept[j].Value })
	prec := func(t float64) (int, float64) {
		n, ok := 0, 0
		for _, p := range kept {
			if p.Value >= t {
				n++
				if p.Confirmed {
					ok++
				}
			}
		}
		if n == 0 {
			return 0, 0
		}
		return n, float64(ok) / float64(n)
	}
	d := Decision{Current: current, New: current}
	d.Clips, d.Precision = prec(current)
	d.NewClips, d.NewPrec = d.Clips, d.Precision
	if d.Clips < minClips {
		d.Reason = fmt.Sprintf("only %d verified clips at the current threshold (need %d): unchanged", d.Clips, minClips)
		return d
	}
	if d.Precision >= target {
		d.Reason = fmt.Sprintf("precision %.3f over %d clips already reaches %.2f: unchanged", d.Precision, d.Clips, target)
		return d
	}
	for _, p := range kept {
		if p.Value <= current {
			continue
		}
		n, pr := prec(p.Value)
		if n < minClips {
			break // higher candidates only have fewer clips
		}
		if pr >= target {
			d.New, d.Changed, d.NewClips, d.NewPrec = p.Value, true, n, pr
			d.Reason = fmt.Sprintf("precision %.3f over %d clips at %.6f is below %.2f; at %.6f it is %.3f over %d clips",
				d.Precision, d.Clips, current, target, p.Value, pr, n)
			return d
		}
	}
	d.Reason = fmt.Sprintf("precision %.3f over %d clips is below %.2f and no higher threshold with at least %d clips reaches it: unchanged",
		d.Precision, d.Clips, target, minClips)
	return d
}

// Feedback runs the rule on the verdicts of clips cut under the latest config and, if the threshold
// changes, publishes it as the next version. Returns the decision and the version now in force.
func (s *Store) Feedback(ctx context.Context, target float64, minClips int, publish bool) (Decision, int, error) {
	cfg, err := s.LatestConfig(ctx)
	if err != nil {
		return Decision{}, 0, err
	}
	var body map[string]any
	if err := json.Unmarshal(cfg.Body, &body); err != nil {
		return Decision{}, 0, err
	}
	current, _ := body["clip_threshold"].(float64)
	rows, err := s.pool.Query(ctx, `SELECT c.value, v.verdict = 'confirmed' FROM clips c JOIN verifications v ON v.clip_id = c.id
		WHERE c.config_version = $1 AND c.value IS NOT NULL`, cfg.Version)
	if err != nil {
		return Decision{}, 0, err
	}
	var pts []Point
	for rows.Next() {
		var p Point
		if err := rows.Scan(&p.Value, &p.Confirmed); err != nil {
			return Decision{}, 0, err
		}
		pts = append(pts, p)
	}
	if err := rows.Err(); err != nil {
		return Decision{}, 0, err
	}
	d := ChooseThreshold(current, pts, target, minClips)
	if !d.Changed || !publish {
		return d, cfg.Version, nil
	}
	body["clip_threshold"] = d.New
	nb, _ := json.Marshal(body)
	v, err := s.PublishConfig(ctx, nb, fmt.Sprintf("feedback on config %d: %s", cfg.Version, d.Reason))
	return d, v, err
}
