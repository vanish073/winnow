package upload

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"time"

	"github.com/jackc/pgx/v5"
	"github.com/jackc/pgx/v5/pgxpool"
	"github.com/minio/minio-go/v7"
)

// Cloud keeps uploads in S3 (chunks and finished clips) and Postgres (offsets, clips, events),
// with nothing on the local disk (docs/INGEST.md section 1).
type Cloud struct {
	pool   *pgxpool.Pool
	s3     *minio.Client
	bucket string
	// Hook, if set, is called after each step that a crash could interrupt ("chunk_put",
	// "final_put"); an error stops the request there, as a crash would. Tests only.
	Hook func(stage string) error
}

// NewCloud returns a Cloud store; the bucket is created if missing.
func NewCloud(ctx context.Context, pool *pgxpool.Pool, s3 *minio.Client, bucket string) (*Cloud, error) {
	ok, err := s3.BucketExists(ctx, bucket)
	if err != nil {
		return nil, fmt.Errorf("s3 bucket %s: %w", bucket, err)
	}
	if !ok {
		if err := s3.MakeBucket(ctx, bucket, minio.MakeBucketOptions{}); err != nil {
			return nil, fmt.Errorf("s3 make bucket %s: %w", bucket, err)
		}
	}
	return &Cloud{pool: pool, s3: s3, bucket: bucket}, nil
}

// ChunkKey and ClipKey are the S3 keys of a chunk and of a finished clip.
func ChunkKey(id string, offset int64) string { return fmt.Sprintf("chunks/%s/%016d", id, offset) }
func ClipKey(id string) string                { return "clips/" + id + ".mp4" }

func (c *Cloud) hook(stage string) error {
	if c.Hook == nil {
		return nil
	}
	return c.Hook(stage)
}

type querier interface {
	QueryRow(ctx context.Context, sql string, args ...any) pgx.Row
}

func readUpload(ctx context.Context, q querier, id string, forUpdate bool) (State, error) {
	sql := `SELECT id, length, "offset", complete, meta FROM uploads WHERE id = $1`
	if forUpdate {
		sql += ` FOR UPDATE`
	}
	var st State
	var meta []byte
	err := q.QueryRow(ctx, sql, id).Scan(&st.ID, &st.Length, &st.Offset, &st.Complete, &meta)
	if errors.Is(err, pgx.ErrNoRows) {
		return State{}, ErrNotFound
	}
	st.Meta = meta
	return st, err
}

// Get returns an upload's state, finishing it first if all its bytes arrived but finishing was cut short.
func (c *Cloud) Get(ctx context.Context, id string) (State, error) {
	st, err := readUpload(ctx, c.pool, id, false)
	if err != nil {
		return st, err
	}
	if !st.Complete && st.Offset == st.Length {
		return c.finish(ctx, st)
	}
	return st, nil
}

// Create starts an upload, or returns the existing one (created = false).
func (c *Cloud) Create(ctx context.Context, id string, length int64, meta json.RawMessage) (State, bool, error) {
	if length <= 0 {
		return State{}, false, fmt.Errorf("length %d", length)
	}
	var m any
	if len(meta) > 0 {
		m = []byte(meta)
	}
	tag, err := c.pool.Exec(ctx, `INSERT INTO uploads (id, length, meta) VALUES ($1, $2, $3) ON CONFLICT (id) DO NOTHING`,
		id, length, m)
	if err != nil {
		return State{}, false, err
	}
	created := tag.RowsAffected() == 1
	st, err := c.Get(ctx, id)
	if err != nil {
		return st, false, err
	}
	if st.Length != length {
		return st, false, ErrLengthConflict
	}
	return st, created, nil
}

// Append stores a chunk the handler has already read and checked: S3 first, then the offset, under
// the upload's row lock, so two requests for one offset can't both succeed.
func (c *Cloud) Append(ctx context.Context, id string, offset int64, chunk []byte) (State, error) {
	tx, err := c.pool.Begin(ctx)
	if err != nil {
		return State{}, err
	}
	defer tx.Rollback(ctx) // no-op after Commit
	st, err := readUpload(ctx, tx, id, true)
	if err != nil {
		return st, err
	}
	if st.Complete || offset != st.Offset {
		return st, ErrOffsetMismatch
	}
	if offset+int64(len(chunk)) > st.Length {
		return st, ErrTooLong
	}
	if _, err := c.s3.PutObject(ctx, c.bucket, ChunkKey(id, offset), bytes.NewReader(chunk), int64(len(chunk)),
		minio.PutObjectOptions{ContentType: "application/octet-stream"}); err != nil {
		return st, fmt.Errorf("s3 put chunk: %w", err)
	}
	if err := c.hook("chunk_put"); err != nil {
		return st, err
	}
	if _, err := tx.Exec(ctx, `INSERT INTO upload_chunks (upload_id, "offset", length) VALUES ($1, $2, $3)`,
		id, offset, len(chunk)); err != nil {
		return st, err
	}
	if _, err := tx.Exec(ctx, `UPDATE uploads SET "offset" = "offset" + $2 WHERE id = $1`, id, len(chunk)); err != nil {
		return st, err
	}
	if err := tx.Commit(ctx); err != nil {
		return st, err
	}
	st.Offset += int64(len(chunk))
	if st.Offset < st.Length {
		return st, nil
	}
	return c.finish(ctx, st)
}

type chunkRow struct{ offset, length int64 }

// finish joins the chunks into the clip object, checks its hash against the id, and records the clip.
// Every step can be repeated: the key is fixed and the inserts are idempotent.
func (c *Cloud) finish(ctx context.Context, st State) (State, error) {
	rows, err := c.pool.Query(ctx, `SELECT "offset", length FROM upload_chunks WHERE upload_id = $1 ORDER BY "offset"`, st.ID)
	if err != nil {
		return st, err
	}
	chunks, err := pgx.CollectRows(rows, func(r pgx.CollectableRow) (chunkRow, error) {
		var x chunkRow
		err := r.Scan(&x.offset, &x.length)
		return x, err
	})
	if err != nil {
		return st, err
	}
	var next int64
	for _, ch := range chunks {
		if ch.offset != next {
			return st, fmt.Errorf("upload %s: chunk at %d, expected %d", st.ID, ch.offset, next)
		}
		next += ch.length
	}
	if next != st.Length {
		return st, fmt.Errorf("upload %s: chunks cover %d of %d bytes", st.ID, next, st.Length)
	}

	h := sha256.New()
	pr, pw := io.Pipe()
	go func() {
		for _, ch := range chunks {
			obj, err := c.s3.GetObject(ctx, c.bucket, ChunkKey(st.ID, ch.offset), minio.GetObjectOptions{})
			if err != nil {
				pw.CloseWithError(err)
				return
			}
			n, err := io.Copy(io.MultiWriter(pw, h), obj)
			obj.Close()
			if err == nil && n != ch.length {
				err = fmt.Errorf("chunk %d: %d bytes in S3, %d recorded", ch.offset, n, ch.length)
			}
			if err != nil {
				pw.CloseWithError(err)
				return
			}
		}
		pw.Close()
	}()
	if _, err := c.s3.PutObject(ctx, c.bucket, ClipKey(st.ID), pr, st.Length,
		minio.PutObjectOptions{ContentType: "video/mp4", PartSize: 8 << 20}); err != nil {
		pr.CloseWithError(err)
		return st, fmt.Errorf("s3 put clip: %w", err)
	}
	if err := c.hook("final_put"); err != nil {
		return st, err
	}
	if hex.EncodeToString(h.Sum(nil)) != st.ID {
		// Bytes that don't hash to their id can't be resumed into a good clip: start again.
		c.s3.RemoveObject(ctx, c.bucket, ClipKey(st.ID), minio.RemoveObjectOptions{})
		if _, err := c.pool.Exec(ctx, `DELETE FROM uploads WHERE id = $1 AND NOT complete`, st.ID); err != nil {
			return st, err
		}
		c.removeChunks(ctx, st.ID, chunks)
		return State{}, ErrHashMismatch
	}
	if err := c.record(ctx, st); err != nil {
		return st, err
	}
	c.removeChunks(ctx, st.ID, chunks)
	st.Complete = true
	return st, nil
}

func (c *Cloud) removeChunks(ctx context.Context, id string, chunks []chunkRow) {
	for _, ch := range chunks {
		if err := c.s3.RemoveObject(ctx, c.bucket, ChunkKey(id, ch.offset), minio.RemoveObjectOptions{}); err != nil {
			slog.Warn("remove chunk", "id", id, "offset", ch.offset, "err", err)
		}
	}
}

// MetaV1 is the clip metadata the edge sends with create (docs/INGEST.md section 2).
type MetaV1 struct {
	V       int    `json:"v"`
	Vehicle string `json:"vehicle"`
	Drive   string `json:"drive"`
	Config  *int   `json:"config"` // edge config version the clip was cut under (S11)
	// Where and when (S13, docs/SEARCH.md section 1); all optional.
	RecordedAt     string                      `json:"recorded_at"`
	Location       *struct{ Lat, Lon float64 } `json:"location"`
	LocationSource string                      `json:"location_source"`
	Clip           struct {
		Start    *float64  `json:"start"`
		End      *float64  `json:"end"`
		Triggers []float64 `json:"triggers"`
		Value    *float64  `json:"value"`
		Button   bool      `json:"button"`
	} `json:"clip"`
	Events []struct {
		Type  string  `json:"type"`
		Track int     `json:"track"`
		Class string  `json:"class"`
		Start float64 `json:"start"`
		End   float64 `json:"end"`
		PeakT float64 `json:"peak_t"`
		Peak  float64 `json:"peak"`
	} `json:"events"`
	Tracks []struct {
		Track   int     `json:"track"`
		Class   string  `json:"class"`
		First   float64 `json:"first"`
		Last    float64 `json:"last"`
		Frames  int     `json:"frames"`
		MaxRisk float64 `json:"max_risk"`
	} `json:"tracks"`
}

// ParseMeta reads version-1 metadata; anything else is kept in uploads.meta but gives an empty MetaV1.
func ParseMeta(raw []byte) MetaV1 {
	var m MetaV1
	if len(raw) == 0 || json.Unmarshal(raw, &m) != nil || m.V != 1 {
		m = MetaV1{}
	}
	if m.Vehicle == "" {
		m.Vehicle = "unknown"
	}
	if m.Clip.Triggers == nil {
		m.Clip.Triggers = []float64{}
	}
	return m
}

// place is the clip's recording time, local hour and position from its meta. Values that can't be
// read are left out (NULL) rather than failing the upload.
type place struct {
	recordedAt   *time.Time
	offsetMin    *int
	localHour    *int
	lat, lon     *float64
	illustrative bool
}

func metaPlace(m MetaV1) place {
	var p place
	if t, err := time.Parse(time.RFC3339Nano, m.RecordedAt); err == nil {
		h := t.Hour() // in the offset it was written in: the driver's local time
		_, off := t.Zone()
		o := off / 60
		p.recordedAt, p.offsetMin, p.localHour = &t, &o, &h
	}
	if l := m.Location; l != nil && l.Lat >= -90 && l.Lat <= 90 && l.Lon >= -180 && l.Lon <= 180 &&
		(m.LocationSource == "gps" || m.LocationSource == "illustrative") {
		p.lat, p.lon = &l.Lat, &l.Lon
		p.illustrative = m.LocationSource == "illustrative"
	}
	return p
}

// record marks the upload complete and inserts the clip, its events and track summaries, its
// verification job and, for a button clip, the driver alert: all once (docs/VERIFIER.md).
func (c *Cloud) record(ctx context.Context, st State) error {
	m := ParseMeta(st.Meta)
	tx, err := c.pool.Begin(ctx)
	if err != nil {
		return err
	}
	defer tx.Rollback(ctx)
	if _, err := tx.Exec(ctx, `UPDATE uploads SET complete = true, completed_at = now() WHERE id = $1 AND NOT complete`, st.ID); err != nil {
		return err
	}
	// An unknown config version is stored as NULL rather than failing the upload forever.
	p := metaPlace(m)
	if _, err := tx.Exec(ctx, `INSERT INTO clips (id, vehicle, drive, object_key, bytes, media_start, media_end, triggers, value, button, config_version,
		recorded_at, recorded_offset_min, local_hour, location, location_illustrative)
		VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, (SELECT version FROM edge_configs WHERE version = $11),
		$12, $13, $14, CASE WHEN $15::float8 IS NULL THEN NULL ELSE public.ST_SetSRID(public.ST_MakePoint($16::float8, $15::float8), 4326)::public.geography END, $17)
		ON CONFLICT (id) DO NOTHING`,
		st.ID, m.Vehicle, m.Drive, ClipKey(st.ID), st.Length, m.Clip.Start, m.Clip.End, m.Clip.Triggers, m.Clip.Value, m.Clip.Button, m.Config,
		p.recordedAt, p.offsetMin, p.localHour, p.lat, p.lon, p.illustrative); err != nil {
		return err
	}
	if _, err := tx.Exec(ctx, `INSERT INTO verify_jobs (clip_id) VALUES ($1) ON CONFLICT DO NOTHING`, st.ID); err != nil {
		return err
	}
	if m.Clip.Button {
		if _, err := tx.Exec(ctx, `INSERT INTO alerts (clip_id, kind, vehicle) VALUES ($1, 'driver', $2) ON CONFLICT DO NOTHING`,
			st.ID, m.Vehicle); err != nil {
			return err
		}
	}
	for i, e := range m.Events {
		if _, err := tx.Exec(ctx, `INSERT INTO events (clip_id, idx, type, track, class, t_start, t_end, peak_t, peak)
			VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9) ON CONFLICT DO NOTHING`,
			st.ID, i, e.Type, e.Track, e.Class, e.Start, e.End, e.PeakT, e.Peak); err != nil {
			return err
		}
	}
	for _, t := range m.Tracks {
		if _, err := tx.Exec(ctx, `INSERT INTO track_summaries (clip_id, track, class, first_t, last_t, frames, max_risk)
			VALUES ($1, $2, $3, $4, $5, $6, $7) ON CONFLICT DO NOTHING`,
			st.ID, t.Track, t.Class, t.First, t.Last, t.Frames, t.MaxRisk); err != nil {
			return err
		}
	}
	return tx.Commit(ctx)
}
