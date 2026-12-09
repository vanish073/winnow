package clips

import (
	"context"
	"errors"
	"fmt"
	"math"
	"net/http"
	"net/url"
	"sort"
	"strconv"
	"strings"
	"time"
)

// Search (docs/SEARCH.md section 2): values of one facet are ORed, facets are ANDed; each facet's
// counts are taken under every other filter but its own.

// The facets with counts, in the order the dashboard shows them.
var Facets = []string{"event", "class", "tod", "status"}

var (
	todValues    = map[string]bool{"night": true, "morning": true, "afternoon": true, "evening": true}
	statusValues = map[string]bool{"confirmed": true, "rejected": true, "pending": true, "failed": true}
)

// Query is a parsed search.
type Query struct {
	Event, Class, Tod, Status []string
	Vehicle                   string
	BBox                      *[4]float64 // w, s, e, n: an inclusive latitude/longitude rectangle
	Before                    string
	Limit                     int
}

func splitList(v string) []string {
	if v == "" {
		return nil
	}
	var out []string
	for _, s := range strings.Split(v, ",") {
		if s = strings.TrimSpace(s); s != "" {
			out = append(out, s)
		}
	}
	return out
}

// ParseQuery reads and checks a search's URL parameters.
func ParseQuery(q url.Values) (Query, error) {
	s := Query{
		Event: splitList(q.Get("event")), Class: splitList(q.Get("class")),
		Tod: splitList(q.Get("tod")), Status: splitList(q.Get("status")),
		Vehicle: q.Get("vehicle"), Before: q.Get("before"), Limit: 50,
	}
	for _, v := range s.Tod {
		if !todValues[v] {
			return s, fmt.Errorf("unknown time of day %q", v)
		}
	}
	for _, v := range s.Status {
		if !statusValues[v] {
			return s, fmt.Errorf("unknown status %q", v)
		}
	}
	if v := q.Get("bbox"); v != "" {
		parts := strings.Split(v, ",")
		if len(parts) != 4 {
			return s, errors.New("bbox must be w,s,e,n")
		}
		var b [4]float64
		for i, p := range parts {
			f, err := strconv.ParseFloat(strings.TrimSpace(p), 64)
			if err != nil || math.IsNaN(f) || math.IsInf(f, 0) {
				return s, errors.New("bbox must be four numbers")
			}
			b[i] = f
		}
		if b[0] < -180 || b[2] > 180 || b[1] < -90 || b[3] > 90 || b[0] > b[2] || b[1] > b[3] {
			return s, errors.New("bbox must be w,s,e,n in degrees with w <= e and s <= n")
		}
		s.BBox = &b
	}
	if v := q.Get("limit"); v != "" {
		n, err := strconv.Atoi(v)
		if err != nil || n < 1 || n > 200 {
			return s, errors.New("limit must be 1-200")
		}
		s.Limit = n
	}
	if s.Before != "" {
		if _, _, err := parseCursor(s.Before); err != nil {
			return s, errors.New("bad cursor")
		}
	}
	return s, nil
}

// searchBase has one row per clip with the values every filter and facet reads.
const searchBase = `WITH base AS (
	SELECT c.id, c.created_at, c.vehicle, c.location_illustrative AS illustrative,
		public.ST_Y(c.location::public.geometry) AS lat, public.ST_X(c.location::public.geometry) AS lon,
		CASE WHEN v.verdict IS NOT NULL THEN v.verdict WHEN j.state = 'failed' THEN 'failed' ELSE 'pending' END AS status,
		ARRAY(SELECT DISTINCT e.type FROM events e WHERE e.clip_id = c.id ORDER BY 1) AS ev,
		ARRAY(SELECT DISTINCT t.class FROM track_summaries t WHERE t.clip_id = c.id ORDER BY 1) AS cls,
		CASE WHEN c.local_hour IS NULL THEN NULL
			WHEN c.local_hour >= 21 OR c.local_hour < 5 THEN 'night'
			WHEN c.local_hour < 12 THEN 'morning'
			WHEN c.local_hour < 17 THEN 'afternoon'
			ELSE 'evening' END AS tod
	FROM clips c LEFT JOIN verifications v ON v.clip_id = c.id LEFT JOIN verify_jobs j ON j.clip_id = c.id)
`

// where builds the filter for every facet except skip ("" = none; "bbox" leaves out the box).
func (q Query) where(skip string, args *[]any) string {
	arg := func(v any) string {
		*args = append(*args, v)
		return fmt.Sprintf("$%d", len(*args))
	}
	conds := []string{"TRUE"}
	if skip != "event" && len(q.Event) > 0 {
		conds = append(conds, "ev && "+arg(q.Event)+"::text[]")
	}
	if skip != "class" && len(q.Class) > 0 {
		conds = append(conds, "cls && "+arg(q.Class)+"::text[]")
	}
	if skip != "tod" && len(q.Tod) > 0 {
		conds = append(conds, "tod = ANY("+arg(q.Tod)+"::text[])")
	}
	if skip != "status" && len(q.Status) > 0 {
		conds = append(conds, "status = ANY("+arg(q.Status)+"::text[])")
	}
	if q.Vehicle != "" {
		conds = append(conds, "vehicle = "+arg(q.Vehicle))
	}
	if skip != "bbox" && q.BBox != nil {
		b := q.BBox
		conds = append(conds, fmt.Sprintf("lon BETWEEN %s AND %s AND lat BETWEEN %s AND %s", arg(b[0]), arg(b[2]), arg(b[1]), arg(b[3])))
	}
	return strings.Join(conds, " AND ")
}

// Point is a clip on the map.
type Point struct {
	ID           string  `json:"id"`
	Lat          float64 `json:"lat"`
	Lon          float64 `json:"lon"`
	Status       string  `json:"status"`
	Illustrative bool    `json:"illustrative"`
}

// Result is one page of a search.
type Result struct {
	Clips  []Summary                 `json:"clips"`
	Next   string                    `json:"next"`
	Facets map[string]map[string]int `json:"facets"`
	Points []Point                   `json:"points"`
}

// MaxPoints caps the map's points.
const MaxPoints = 2000

// Search runs q.
func (a *API) Search(ctx context.Context, q Query) (*Result, error) {
	res := &Result{Clips: []Summary{}, Facets: map[string]map[string]int{}, Points: []Point{}}

	// The page: ids in order, then their summaries.
	args := []any{}
	where := q.where("", &args)
	if q.Before != "" {
		t, id, err := parseCursor(q.Before)
		if err != nil {
			return nil, err
		}
		args = append(args, t, id)
		where += fmt.Sprintf(" AND (created_at, id) < ($%d, $%d)", len(args)-1, len(args))
	}
	args = append(args, q.Limit+1)
	rows, err := a.pool.Query(ctx, searchBase+"SELECT id FROM base WHERE "+where+
		fmt.Sprintf(" ORDER BY created_at DESC, id DESC LIMIT $%d", len(args)), args...)
	if err != nil {
		return nil, err
	}
	var ids []string
	for rows.Next() {
		var id string
		if err := rows.Scan(&id); err != nil {
			rows.Close()
			return nil, err
		}
		ids = append(ids, id)
	}
	rows.Close()
	if err := rows.Err(); err != nil {
		return nil, err
	}
	more := len(ids) > q.Limit
	if more {
		ids = ids[:q.Limit]
	}
	if len(ids) > 0 {
		rows, err := a.pool.Query(ctx, summarySelect+" WHERE c.id = ANY($1)", ids)
		if err != nil {
			return nil, err
		}
		byID := map[string]Summary{}
		for rows.Next() {
			s, err := scanSummary(rows)
			if err != nil {
				rows.Close()
				return nil, err
			}
			byID[s.ID] = s
		}
		rows.Close()
		if err := rows.Err(); err != nil {
			return nil, err
		}
		for _, id := range ids {
			res.Clips = append(res.Clips, byID[id])
		}
		if more {
			last := res.Clips[len(res.Clips)-1]
			res.Next = last.CreatedAt.UTC().Format(time.RFC3339Nano) + "~" + last.ID
		}
	}

	// Facet counts, each under the other filters.
	for _, f := range Facets {
		args := []any{}
		where := q.where(f, &args)
		var sql string
		switch f {
		case "event":
			sql = "SELECT x, count(*) FROM base, unnest(ev) x WHERE " + where + " GROUP BY x"
		case "class":
			sql = "SELECT x, count(*) FROM base, unnest(cls) x WHERE " + where + " GROUP BY x"
		default: // tod, status: one value per clip
			sql = fmt.Sprintf("SELECT %s, count(*) FROM base WHERE %s AND %s IS NOT NULL GROUP BY %s", f, where, f, f)
		}
		rows, err := a.pool.Query(ctx, searchBase+sql, args...)
		if err != nil {
			return nil, err
		}
		counts := map[string]int{}
		for rows.Next() {
			var v string
			var n int
			if err := rows.Scan(&v, &n); err != nil {
				rows.Close()
				return nil, err
			}
			counts[v] = n
		}
		rows.Close()
		if err := rows.Err(); err != nil {
			return nil, err
		}
		res.Facets[f] = counts
	}

	// The map's points: every filter but the box.
	args = []any{}
	where = q.where("bbox", &args)
	args = append(args, MaxPoints)
	rows, err = a.pool.Query(ctx, searchBase+"SELECT id, lat, lon, status, illustrative FROM base WHERE "+where+
		fmt.Sprintf(" AND lat IS NOT NULL ORDER BY created_at DESC, id DESC LIMIT $%d", len(args)), args...)
	if err != nil {
		return nil, err
	}
	for rows.Next() {
		var p Point
		if err := rows.Scan(&p.ID, &p.Lat, &p.Lon, &p.Status, &p.Illustrative); err != nil {
			rows.Close()
			return nil, err
		}
		res.Points = append(res.Points, p)
	}
	rows.Close()
	return res, rows.Err()
}

func (a *API) search(w http.ResponseWriter, r *http.Request) {
	q, err := ParseQuery(r.URL.Query())
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	res, err := a.Search(r.Context(), q)
	if err != nil {
		serverError(w, "search", err)
		return
	}
	writeJSON(w, res)
}

// SearchRow is one clip's search values, as written to a snapshot's search index (docs/SEARCH.md
// section 6) for the dashboard's in-browser search.
type SearchRow struct {
	ID           string    `json:"id"`
	CreatedAt    time.Time `json:"created_at"`
	Vehicle      string    `json:"vehicle"`
	Status       string    `json:"status"`
	Events       []string  `json:"events"`
	Classes      []string  `json:"classes"`
	Tod          *string   `json:"tod"`
	Lat          *float64  `json:"lat"`
	Lon          *float64  `json:"lon"`
	Illustrative bool      `json:"illustrative"`
}

// SearchRows returns every clip's search values, newest first.
func (a *API) SearchRows(ctx context.Context) ([]SearchRow, error) {
	rows, err := a.pool.Query(ctx, searchBase+`SELECT id, created_at, vehicle, status, ev, cls, tod, lat, lon, illustrative
		FROM base ORDER BY created_at DESC, id DESC`)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	out := []SearchRow{}
	for rows.Next() {
		var s SearchRow
		if err := rows.Scan(&s.ID, &s.CreatedAt, &s.Vehicle, &s.Status, &s.Events, &s.Classes, &s.Tod, &s.Lat, &s.Lon, &s.Illustrative); err != nil {
			return nil, err
		}
		sort.Strings(s.Events)
		sort.Strings(s.Classes)
		out = append(out, s)
	}
	return out, rows.Err()
}
