// Package clips serves the dashboard's read API: clip lists, clip details, the clip video and the
// verifier's detections (docs/DASHBOARD.md section 3). Objects come from S3, or, on the deployed
// read-only service, from a static base URL (docs/RELEASE.md section 2).
package clips

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"time"

	"github.com/jackc/pgx/v5"
	"github.com/jackc/pgx/v5/pgxpool"
	"github.com/minio/minio-go/v7"
)

// API reads clips from Postgres and their objects from S3 or, with no S3 client, from objectBase.
type API struct {
	pool       *pgxpool.Pool
	s3         *minio.Client
	bucket     string
	objectBase string        // with no S3: objects are at objectBase + key
	Presign    time.Duration // lifetime of a video URL
	// PresignWith, when set, signs video URLs for the address browsers use (s3env.PublicFromEnv).
	PresignWith *minio.Client
}

func New(pool *pgxpool.Pool, s3 *minio.Client, bucket string) *API {
	return &API{pool: pool, s3: s3, bucket: bucket, Presign: 10 * time.Minute}
}

// NewStatic serves objects from base + key instead of S3: the clip video and detections routes
// redirect there. base is a URL or a path on the dashboard's own origin, ending in "/".
func NewStatic(pool *pgxpool.Pool, base string) *API {
	return &API{pool: pool, objectBase: base}
}

// staticRedirect sends the client to the object's static URL; it reports whether it did.
func (a *API) staticRedirect(w http.ResponseWriter, r *http.Request, key string) bool {
	if a.s3 != nil {
		return false
	}
	w.Header().Set("Cache-Control", "public, max-age=3600") // objects never change under their key
	http.Redirect(w, r, a.objectBase+key, http.StatusFound)
	return true
}

// Register adds the read endpoints.
func Register(mux *http.ServeMux, a *API) {
	mux.HandleFunc("GET /v1/clips", a.list)
	mux.HandleFunc("GET /v1/clips/{id}", a.detail)
	mux.HandleFunc("GET /v1/clips/{id}/video", a.video)
	mux.HandleFunc("GET /v1/clips/{id}/dets", a.dets)
	mux.HandleFunc("GET /v1/clips/{id}/report", a.report)
	mux.HandleFunc("GET /v1/search", a.search)
}

// Summary is one row of the inbox.
type Summary struct {
	ID            string    `json:"id"`
	Vehicle       string    `json:"vehicle"`
	Drive         string    `json:"drive"`
	CreatedAt     time.Time `json:"created_at"`
	Bytes         int64     `json:"bytes"`
	MediaStart    *float64  `json:"media_start"`
	MediaEnd      *float64  `json:"media_end"`
	Triggers      []float64 `json:"triggers"`
	Value         *float64  `json:"value"`
	Button        bool      `json:"button"`
	ConfigVersion *int      `json:"config_version"`
	Status        string    `json:"status"` // confirmed, rejected, pending or failed
	Score         *float64  `json:"score"`
	Threshold     *float64  `json:"threshold"`
	HasDets       bool      `json:"has_dets"`
	Alerts        []string  `json:"alerts"`      // alert kinds raised for the clip
	EventTypes    []string  `json:"event_types"` // the edge's risk event types in the clip
	// Where and when (docs/SEARCH.md section 2); null when the edge sent none.
	RecordedAt           *string  `json:"recorded_at"` // RFC 3339 in the recording's own offset
	Lat                  *float64 `json:"lat"`
	Lon                  *float64 `json:"lon"`
	LocationIllustrative bool     `json:"location_illustrative"`
}

// Filters of the inbox.
var filters = map[string]string{
	"":          "TRUE",
	"all":       "TRUE",
	"confirmed": "v.verdict = 'confirmed'",
	"rejected":  "v.verdict = 'rejected'",
	"driver":    "c.button",
	"pending":   "v.clip_id IS NULL",
}

const summarySelect = `SELECT c.id, c.vehicle, c.drive, c.created_at, c.bytes, c.media_start, c.media_end, c.triggers,
	c.value, c.button, c.config_version, v.verdict, v.score, v.threshold, v.dets_key IS NOT NULL, j.state,
	COALESCE((SELECT array_agg(a.kind ORDER BY a.kind) FROM alerts a WHERE a.clip_id = c.id), '{}'),
	COALESCE((SELECT array_agg(DISTINCT e.type ORDER BY e.type) FROM events e WHERE e.clip_id = c.id), '{}'),
	c.recorded_at, c.recorded_offset_min, public.ST_Y(c.location::public.geometry), public.ST_X(c.location::public.geometry),
	c.location_illustrative
	FROM clips c LEFT JOIN verifications v ON v.clip_id = c.id LEFT JOIN verify_jobs j ON j.clip_id = c.id`

func scanSummary(row pgx.Row) (Summary, error) {
	var s Summary
	var verdict, job *string
	var recorded *time.Time
	var offsetMin *int16
	err := row.Scan(&s.ID, &s.Vehicle, &s.Drive, &s.CreatedAt, &s.Bytes, &s.MediaStart, &s.MediaEnd, &s.Triggers,
		&s.Value, &s.Button, &s.ConfigVersion, &verdict, &s.Score, &s.Threshold, &s.HasDets, &job, &s.Alerts, &s.EventTypes,
		&recorded, &offsetMin, &s.Lat, &s.Lon, &s.LocationIllustrative)
	if recorded != nil && offsetMin != nil {
		s.RecordedAt = recordedAt(*recorded, int(*offsetMin))
	}
	switch {
	case verdict != nil:
		s.Status = *verdict
	case job != nil && *job == "failed":
		s.Status = "failed"
	default:
		s.Status = "pending"
	}
	return s, err
}

// cursor is "<created_at RFC 3339>~<id>", the last row of the previous page.
func parseCursor(v string) (time.Time, string, error) {
	ts, id, ok := strings.Cut(v, "~")
	if !ok || id == "" {
		return time.Time{}, "", errors.New("bad cursor")
	}
	t, err := time.Parse(time.RFC3339Nano, ts)
	return t, id, err
}

// List returns up to limit clips older than the cursor (newest first) and the next cursor.
func (a *API) List(ctx context.Context, filter, before string, limit int) ([]Summary, string, error) {
	where, ok := filters[filter]
	if !ok {
		return nil, "", fmt.Errorf("unknown filter %q", filter)
	}
	args := []any{limit + 1}
	if before != "" {
		t, id, err := parseCursor(before)
		if err != nil {
			return nil, "", err
		}
		where += " AND (c.created_at, c.id) < ($2, $3)"
		args = append(args, t, id)
	}
	rows, err := a.pool.Query(ctx, summarySelect+" WHERE "+where+" ORDER BY c.created_at DESC, c.id DESC LIMIT $1", args...)
	if err != nil {
		return nil, "", err
	}
	defer rows.Close()
	out := []Summary{}
	for rows.Next() {
		s, err := scanSummary(rows)
		if err != nil {
			return nil, "", err
		}
		out = append(out, s)
	}
	if err := rows.Err(); err != nil {
		return nil, "", err
	}
	next := ""
	if len(out) > limit {
		out = out[:limit]
		last := out[limit-1]
		next = last.CreatedAt.UTC().Format(time.RFC3339Nano) + "~" + last.ID
	}
	return out, next, nil
}

func (a *API) list(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()
	limit := 50
	if v := q.Get("limit"); v != "" {
		n, err := strconv.Atoi(v)
		if err != nil || n < 1 || n > 200 {
			http.Error(w, "limit must be 1-200", http.StatusBadRequest)
			return
		}
		limit = n
	}
	if _, ok := filters[q.Get("filter")]; !ok {
		http.Error(w, "unknown filter", http.StatusBadRequest)
		return
	}
	if v := q.Get("before"); v != "" {
		if _, _, err := parseCursor(v); err != nil {
			http.Error(w, "bad cursor", http.StatusBadRequest)
			return
		}
	}
	list, next, err := a.List(r.Context(), q.Get("filter"), q.Get("before"), limit)
	if err != nil {
		serverError(w, "list clips", err)
		return
	}
	writeJSON(w, map[string]any{"clips": list, "next": next})
}

// Event is one of the edge's risk events in a clip.
type Event struct {
	Type   string  `json:"type"`
	Track  int     `json:"track"`
	Class  string  `json:"class"`
	TStart float64 `json:"t_start"`
	TEnd   float64 `json:"t_end"`
	PeakT  float64 `json:"peak_t"`
	Peak   float64 `json:"peak"`
}

// Track is the edge's summary of one track in a clip.
type Track struct {
	Track   int     `json:"track"`
	Class   string  `json:"class"`
	FirstT  float64 `json:"first_t"`
	LastT   float64 `json:"last_t"`
	Frames  int     `json:"frames"`
	MaxRisk float64 `json:"max_risk"`
}

// Verification is the verifier's result.
type Verification struct {
	ModelSHA256   string          `json:"model_sha256"`
	DetectFPS     float64         `json:"detect_fps"`
	Frames        int             `json:"frames"`
	Score         float64         `json:"score"`
	Threshold     float64         `json:"threshold"`
	ConfigVersion int             `json:"config_version"`
	Verdict       string          `json:"verdict"`
	Events        json.RawMessage `json:"events"`
	RunMs         int             `json:"run_ms"`
	VerifiedAt    time.Time       `json:"verified_at"`
}

// AlertRef is an alert raised for the clip.
type AlertRef struct {
	ID        int64     `json:"id"`
	Kind      string    `json:"kind"`
	CreatedAt time.Time `json:"created_at"`
}

// Detail is the clip page.
type Detail struct {
	Summary
	Events       []Event       `json:"events"`
	Tracks       []Track       `json:"tracks"`
	Verification *Verification `json:"verification"`
	AlertList    []AlertRef    `json:"alert_list"`
}

var errNotFound = errors.New("not found")

// Get returns one clip's detail, or errNotFound.
func (a *API) Get(ctx context.Context, id string) (*Detail, error) {
	s, err := scanSummary(a.pool.QueryRow(ctx, summarySelect+" WHERE c.id = $1", id))
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, errNotFound
	}
	if err != nil {
		return nil, err
	}
	d := &Detail{Summary: s, Events: []Event{}, Tracks: []Track{}, AlertList: []AlertRef{}}
	rows, err := a.pool.Query(ctx, `SELECT type, track, class, t_start, t_end, peak_t, peak FROM events
		WHERE clip_id = $1 ORDER BY idx`, id)
	if err != nil {
		return nil, err
	}
	for rows.Next() {
		var e Event
		if err := rows.Scan(&e.Type, &e.Track, &e.Class, &e.TStart, &e.TEnd, &e.PeakT, &e.Peak); err != nil {
			rows.Close()
			return nil, err
		}
		d.Events = append(d.Events, e)
	}
	rows.Close()
	rows, err = a.pool.Query(ctx, `SELECT track, class, first_t, last_t, frames, max_risk FROM track_summaries
		WHERE clip_id = $1 ORDER BY first_t, track`, id)
	if err != nil {
		return nil, err
	}
	for rows.Next() {
		var t Track
		if err := rows.Scan(&t.Track, &t.Class, &t.FirstT, &t.LastT, &t.Frames, &t.MaxRisk); err != nil {
			rows.Close()
			return nil, err
		}
		d.Tracks = append(d.Tracks, t)
	}
	rows.Close()
	rows, err = a.pool.Query(ctx, `SELECT id, kind, created_at FROM alerts WHERE clip_id = $1 ORDER BY id`, id)
	if err != nil {
		return nil, err
	}
	for rows.Next() {
		var al AlertRef
		if err := rows.Scan(&al.ID, &al.Kind, &al.CreatedAt); err != nil {
			rows.Close()
			return nil, err
		}
		d.AlertList = append(d.AlertList, al)
	}
	rows.Close()
	var v Verification
	err = a.pool.QueryRow(ctx, `SELECT model_sha256, detect_fps, frames, score, threshold, config_version, verdict,
		events, run_ms, verified_at FROM verifications WHERE clip_id = $1`, id).Scan(&v.ModelSHA256, &v.DetectFPS,
		&v.Frames, &v.Score, &v.Threshold, &v.ConfigVersion, &v.Verdict, &v.Events, &v.RunMs, &v.VerifiedAt)
	switch {
	case err == nil:
		d.Verification = &v
	case !errors.Is(err, pgx.ErrNoRows):
		return nil, err
	}
	return d, nil
}

func (a *API) detail(w http.ResponseWriter, r *http.Request) {
	d, err := a.Get(r.Context(), r.PathValue("id"))
	if errors.Is(err, errNotFound) {
		http.Error(w, "no such clip", http.StatusNotFound)
		return
	}
	if err != nil {
		serverError(w, "clip detail", err)
		return
	}
	writeJSON(w, d)
}

func (a *API) video(w http.ResponseWriter, r *http.Request) {
	var key string
	err := a.pool.QueryRow(r.Context(), `SELECT object_key FROM clips WHERE id = $1`, r.PathValue("id")).Scan(&key)
	if errors.Is(err, pgx.ErrNoRows) {
		http.Error(w, "no such clip", http.StatusNotFound)
		return
	}
	if err != nil {
		serverError(w, "clip video", err)
		return
	}
	if a.staticRedirect(w, r, key) {
		return
	}
	signer := a.s3
	if a.PresignWith != nil {
		signer = a.PresignWith
	}
	u, err := signer.PresignedGetObject(r.Context(), a.bucket, key, a.Presign, url.Values{})
	if err != nil {
		serverError(w, "presign", err)
		return
	}
	w.Header().Set("Cache-Control", "no-store")
	http.Redirect(w, r, u.String(), http.StatusFound)
}

func (a *API) dets(w http.ResponseWriter, r *http.Request) {
	var key *string
	err := a.pool.QueryRow(r.Context(), `SELECT dets_key FROM verifications WHERE clip_id = $1`,
		r.PathValue("id")).Scan(&key)
	if errors.Is(err, pgx.ErrNoRows) || (err == nil && key == nil) {
		http.Error(w, "no detections for this clip", http.StatusNotFound)
		return
	}
	if err != nil {
		serverError(w, "dets", err)
		return
	}
	if a.staticRedirect(w, r, *key) {
		return
	}
	obj, err := a.s3.GetObject(r.Context(), a.bucket, *key, minio.GetObjectOptions{})
	if err != nil {
		serverError(w, "get dets", err)
		return
	}
	defer obj.Close()
	st, err := obj.Stat()
	if err != nil {
		serverError(w, "stat dets", err)
		return
	}
	w.Header().Set("Content-Type", "application/x-ndjson")
	w.Header().Set("Content-Length", strconv.FormatInt(st.Size, 10))
	w.Header().Set("Cache-Control", "private, max-age=3600") // a clip's detections never change
	if _, err := io.Copy(w, obj); err != nil {
		slog.Warn("dets copy", "err", err)
	}
}

func writeJSON(w http.ResponseWriter, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("Cache-Control", "no-cache")
	_ = json.NewEncoder(w).Encode(v)
}

func serverError(w http.ResponseWriter, what string, err error) {
	slog.Error(what, "err", err)
	http.Error(w, "storage error", http.StatusInternalServerError)
}

// recordedAt writes t in the UTC offset it was recorded in (Postgres keeps the instant, not the offset).
func recordedAt(t time.Time, offsetMin int) *string {
	v := t.In(time.FixedZone("", offsetMin*60)).Format(time.RFC3339Nano)
	return &v
}
