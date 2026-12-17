package clips

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net/url"
	"os"
	"path/filepath"
	"sort"

	"github.com/minio/minio-go/v7"
)

// Export writes a demo snapshot (docs/SEARCH.md section 6) of the newest limit clips (0 = all) to dir,
// in the dashboard's SnapshotSource layout:
//
//	clips.json                   the list, as GET /v1/clips
//	clips/<id>.json              detail, as GET /v1/clips/{id}
//	clips/<id>.report.json       report, as GET /v1/clips/{id}/report
//	clips/<id>.mp4               the blurred clip
//	clips/<id>.dets.jsonl        the verifier's detections, when stored
//	search.json                  every clip's search values, for the in-browser search
//	search-check.json            the API's results for a fixed grid of queries over the exported clips
//
// Nothing in it is made by hand: it is all read back from the store.
func (a *API) Export(ctx context.Context, dir string, limit int) error {
	if a.s3 == nil {
		return fmt.Errorf("export reads the clip files from S3, and this store has none")
	}
	if err := os.MkdirAll(filepath.Join(dir, "clips"), 0o755); err != nil {
		return err
	}
	var list []Summary
	cursor := ""
	for {
		page, next, err := a.List(ctx, "all", cursor, 200)
		if err != nil {
			return err
		}
		list = append(list, page...)
		if next == "" || (limit > 0 && len(list) >= limit) {
			break
		}
		cursor = next
	}
	if limit > 0 && len(list) > limit {
		list = list[:limit]
	}
	keep := map[string]bool{}
	for _, s := range list {
		keep[s.ID] = true
	}
	if err := writeJSONFile(filepath.Join(dir, "clips.json"), map[string]any{"clips": list, "next": ""}); err != nil {
		return err
	}
	for _, s := range list {
		d, err := a.Get(ctx, s.ID)
		if err != nil {
			return fmt.Errorf("clip %s: %w", s.ID, err)
		}
		base := filepath.Join(dir, "clips", s.ID)
		if err := writeJSONFile(base+".json", d); err != nil {
			return err
		}
		if err := writeJSONFile(base+".report.json", BuildReport(d)); err != nil {
			return err
		}
		var objectKey string
		var detsKey *string
		if err := a.pool.QueryRow(ctx, `SELECT c.object_key, v.dets_key FROM clips c LEFT JOIN verifications v ON v.clip_id = c.id
			WHERE c.id = $1`, s.ID).Scan(&objectKey, &detsKey); err != nil {
			return err
		}
		if err := a.copyObject(ctx, objectKey, base+".mp4"); err != nil {
			return err
		}
		if detsKey != nil {
			if err := a.copyObject(ctx, *detsKey, base+".dets.jsonl"); err != nil {
				return err
			}
		}
	}

	all, err := a.SearchRows(ctx)
	if err != nil {
		return err
	}
	var rows []SearchRow
	for _, r := range all {
		if keep[r.ID] {
			rows = append(rows, r)
		}
	}
	if rows == nil {
		rows = []SearchRow{}
	}
	if err := writeJSONFile(filepath.Join(dir, "search.json"), map[string]any{"rows": rows}); err != nil {
		return err
	}
	if limit > 0 && len(all) > len(rows) {
		// The check compares against the API over the same clips; with a limit the API sees more.
		return writeJSONFile(filepath.Join(dir, "search-check.json"), map[string]any{"skipped": "export limited to the newest clips", "checks": []any{}})
	}
	type check struct {
		Query  string                    `json:"query"`
		IDs    []string                  `json:"ids"`
		Facets map[string]map[string]int `json:"facets"`
		Points []string                  `json:"points"`
	}
	checks := []check{}
	for _, raw := range CheckQueries(rows) {
		vals, _ := url.ParseQuery(raw)
		q, err := ParseQuery(vals)
		if err != nil {
			return fmt.Errorf("check query %q: %w", raw, err)
		}
		q.Limit = 200
		res, err := a.Search(ctx, q)
		if err != nil {
			return err
		}
		c := check{Query: raw, IDs: []string{}, Facets: res.Facets, Points: []string{}}
		for _, s := range res.Clips {
			c.IDs = append(c.IDs, s.ID)
		}
		for _, p := range res.Points {
			c.Points = append(c.Points, p.ID)
		}
		checks = append(checks, c)
	}
	return writeJSONFile(filepath.Join(dir, "search-check.json"), map[string]any{"checks": checks})
}

// CheckQueries is the fixed grid of the equivalence check (docs/SEARCH.md section 6), from the values
// present in the rows: no filter; each value of each facet alone; each event with each class; pairs
// of times of day; each status with each event; a small box around each located clip; and the box
// holding the southern half of the points.
func CheckQueries(rows []SearchRow) []string {
	set := func() map[string]bool { return map[string]bool{} }
	ev, cl, tod, st := set(), set(), set(), set()
	var lats []float64
	for _, r := range rows {
		for _, e := range r.Events {
			ev[e] = true
		}
		for _, c := range r.Classes {
			cl[c] = true
		}
		if r.Tod != nil {
			tod[*r.Tod] = true
		}
		st[r.Status] = true
		if r.Lat != nil {
			lats = append(lats, *r.Lat)
		}
	}
	keys := func(m map[string]bool) []string {
		out := make([]string, 0, len(m))
		for k := range m {
			out = append(out, k)
		}
		sort.Strings(out)
		return out
	}
	evs, cls, tods, sts := keys(ev), keys(cl), keys(tod), keys(st)
	q := []string{""}
	for _, v := range evs {
		q = append(q, "event="+v)
	}
	for _, v := range cls {
		q = append(q, "class="+v)
	}
	for _, v := range tods {
		q = append(q, "tod="+v)
	}
	for _, v := range sts {
		q = append(q, "status="+v)
	}
	for _, e := range evs {
		for _, c := range cls {
			q = append(q, "event="+e+"&class="+c)
		}
		for _, s := range sts {
			q = append(q, "event="+e+"&status="+s)
		}
	}
	for i := 0; i < len(tods); i++ {
		for j := i + 1; j < len(tods); j++ {
			q = append(q, "tod="+tods[i]+","+tods[j])
		}
	}
	if len(evs) >= 2 {
		q = append(q, "event="+evs[0]+","+evs[1])
	}
	for _, r := range rows {
		if r.Lat != nil {
			q = append(q, fmt.Sprintf("bbox=%v,%v,%v,%v", *r.Lon-0.001, *r.Lat-0.001, *r.Lon+0.001, *r.Lat+0.001))
		}
	}
	if len(lats) > 0 {
		sort.Float64s(lats)
		mid := lats[len(lats)/2]
		q = append(q, fmt.Sprintf("bbox=-180,-90,180,%v", mid))
		if len(evs) > 0 {
			q = append(q, fmt.Sprintf("bbox=-180,-90,180,%v&event=%s", mid, evs[0]))
		}
	}
	return q
}

func (a *API) copyObject(ctx context.Context, key, path string) error {
	obj, err := a.s3.GetObject(ctx, a.bucket, key, minio.GetObjectOptions{})
	if err != nil {
		return err
	}
	defer obj.Close()
	f, err := os.Create(path + ".tmp")
	if err != nil {
		return err
	}
	if _, err := io.Copy(f, obj); err != nil {
		f.Close()
		os.Remove(path + ".tmp")
		return fmt.Errorf("object %s: %w", key, err)
	}
	if err := f.Close(); err != nil {
		return err
	}
	return os.Rename(path+".tmp", path)
}

func writeJSONFile(path string, v any) error {
	b, err := json.MarshalIndent(v, "", " ")
	if err != nil {
		return err
	}
	return os.WriteFile(path, append(b, '\n'), 0o644)
}
