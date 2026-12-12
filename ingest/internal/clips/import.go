package clips

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"time"

	"github.com/minio/minio-go/v7"
)

// Object keys written by Import. They are the snapshot's own layout, so a store without S3 can serve
// the snapshot directory itself as its objects (WINNOW_OBJECT_BASE_URL, docs/RELEASE.md section 2).
func importClipKey(id string) string { return "clips/" + id + ".mp4" }
func importDetsKey(id string) string { return "clips/" + id + ".dets.jsonl" }

var clipID = regexp.MustCompile(`^[0-9a-f]{64}$`)

// Import loads a demo snapshot written by Export (docs/RELEASE.md section 3) into an empty database:
// the upload and clip rows, events, track summaries, the verification job and result, and the alerts.
// With an S3 client, the clip and detection files are stored under importClipKey and importDetsKey;
// without one, only the rows are written and the files are expected at the object base URL.
//
// Every clip file must hash to its id. Exporting the result reproduces the snapshot (the round-trip
// check in import_test.go). The hard-example store is not part of a snapshot and stays empty.
func (a *API) Import(ctx context.Context, dir string) (int, error) {
	var list struct {
		Clips []Summary `json:"clips"`
		Next  string    `json:"next"`
	}
	if err := readJSONFile(filepath.Join(dir, "clips.json"), &list); err != nil {
		return 0, err
	}
	details := make([]*Detail, 0, len(list.Clips))
	for _, s := range list.Clips {
		if !clipID.MatchString(s.ID) {
			return 0, fmt.Errorf("clip id %q is not a SHA-256", s.ID)
		}
		var d Detail
		if err := readJSONFile(filepath.Join(dir, "clips", s.ID+".json"), &d); err != nil {
			return 0, err
		}
		if d.ID != s.ID {
			return 0, fmt.Errorf("clips/%s.json holds clip %s", s.ID, d.ID)
		}
		if err := checkFile(filepath.Join(dir, "clips", s.ID+".mp4"), s.ID, d.Bytes); err != nil {
			return 0, err
		}
		if d.HasDets {
			if _, err := os.Stat(filepath.Join(dir, "clips", s.ID+".dets.jsonl")); err != nil {
				return 0, fmt.Errorf("clip %s has detections but its file is missing: %w", s.ID, err)
			}
		}
		details = append(details, &d)
	}

	tx, err := a.pool.Begin(ctx)
	if err != nil {
		return 0, err
	}
	defer tx.Rollback(ctx)
	var n int
	if err := tx.QueryRow(ctx, `SELECT count(*) FROM uploads`).Scan(&n); err != nil {
		return 0, err
	}
	if n > 0 {
		return 0, fmt.Errorf("the database already holds %d uploads; import needs an empty one", n)
	}
	var maxAlert int64
	for _, d := range details {
		var recordedAt *time.Time
		var offsetMin, localHour *int
		if d.RecordedAt != nil {
			t, err := time.Parse(time.RFC3339Nano, *d.RecordedAt)
			if err != nil {
				return 0, fmt.Errorf("clip %s recorded_at: %w", d.ID, err)
			}
			_, off := t.Zone()
			o, h := off/60, t.Hour()
			recordedAt, offsetMin, localHour = &t, &o, &h
		}
		if _, err := tx.Exec(ctx, `INSERT INTO uploads (id, length, "offset", complete, created_at, completed_at)
			VALUES ($1, $2, $2, true, $3, $3)`, d.ID, d.Bytes, d.CreatedAt); err != nil {
			return 0, fmt.Errorf("clip %s upload: %w", d.ID, err)
		}
		var cfg int
		if d.ConfigVersion != nil {
			if err := tx.QueryRow(ctx, `SELECT version FROM edge_configs WHERE version = $1`, *d.ConfigVersion).Scan(&cfg); err != nil {
				return 0, fmt.Errorf("clip %s: edge config %d is not in the database: %w", d.ID, *d.ConfigVersion, err)
			}
		}
		if _, err := tx.Exec(ctx, `INSERT INTO clips (id, vehicle, drive, object_key, bytes, media_start, media_end, triggers,
			value, button, config_version, created_at, recorded_at, recorded_offset_min, local_hour, location, location_illustrative)
			VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12, $13, $14, $15,
			CASE WHEN $16::float8 IS NULL THEN NULL ELSE public.ST_SetSRID(public.ST_MakePoint($17::float8, $16::float8), 4326)::public.geography END, $18)`,
			d.ID, d.Vehicle, d.Drive, importClipKey(d.ID), d.Bytes, d.MediaStart, d.MediaEnd, nonNil(d.Triggers), d.Value, d.Button,
			d.ConfigVersion, d.CreatedAt, recordedAt, offsetMin, localHour, d.Lat, d.Lon, d.LocationIllustrative); err != nil {
			return 0, fmt.Errorf("clip %s: %w", d.ID, err)
		}
		for i, e := range d.Events {
			if _, err := tx.Exec(ctx, `INSERT INTO events (clip_id, idx, type, track, class, t_start, t_end, peak_t, peak)
				VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9)`, d.ID, i, e.Type, e.Track, e.Class, e.TStart, e.TEnd, e.PeakT, e.Peak); err != nil {
				return 0, fmt.Errorf("clip %s event %d: %w", d.ID, i, err)
			}
		}
		for _, t := range d.Tracks {
			if _, err := tx.Exec(ctx, `INSERT INTO track_summaries (clip_id, track, class, first_t, last_t, frames, max_risk)
				VALUES ($1, $2, $3, $4, $5, $6, $7)`, d.ID, t.Track, t.Class, t.FirstT, t.LastT, t.Frames, t.MaxRisk); err != nil {
				return 0, fmt.Errorf("clip %s track %d: %w", d.ID, t.Track, err)
			}
		}
		// The job's state is what the status was derived from (clips.go scanSummary).
		state, finished := "queued", (*time.Time)(nil)
		switch {
		case d.Verification != nil:
			state, finished = "done", &d.Verification.VerifiedAt
		case d.Status == "failed":
			state = "failed"
		}
		if _, err := tx.Exec(ctx, `INSERT INTO verify_jobs (clip_id, state, created_at, finished_at) VALUES ($1, $2, $3, $4)`,
			d.ID, state, d.CreatedAt, finished); err != nil {
			return 0, fmt.Errorf("clip %s job: %w", d.ID, err)
		}
		if v := d.Verification; v != nil {
			var dets *string
			if d.HasDets {
				k := importDetsKey(d.ID)
				dets = &k
			}
			events := v.Events
			if len(events) == 0 {
				events = json.RawMessage("[]")
			}
			if _, err := tx.Exec(ctx, `INSERT INTO verifications (clip_id, model_sha256, detect_fps, frames, score, threshold,
				config_version, verdict, events, run_ms, verified_at, dets_key) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12)`,
				d.ID, v.ModelSHA256, v.DetectFPS, v.Frames, v.Score, v.Threshold, v.ConfigVersion, v.Verdict, events, v.RunMs,
				v.VerifiedAt, dets); err != nil {
				return 0, fmt.Errorf("clip %s verification: %w", d.ID, err)
			}
		}
		for _, al := range d.AlertList {
			if _, err := tx.Exec(ctx, `INSERT INTO alerts (id, clip_id, kind, vehicle, created_at) VALUES ($1, $2, $3, $4, $5)`,
				al.ID, d.ID, al.Kind, d.Vehicle, al.CreatedAt); err != nil {
				return 0, fmt.Errorf("clip %s alert %d: %w", d.ID, al.ID, err)
			}
			maxAlert = max(maxAlert, al.ID)
		}
	}
	if maxAlert > 0 {
		// Alert ids were given explicitly, so the sequence must continue after them.
		if _, err := tx.Exec(ctx, `SELECT setval(pg_get_serial_sequence('alerts', 'id'), $1)`, maxAlert); err != nil {
			return 0, err
		}
	}

	// Objects before the commit: a failed copy leaves no rows that point at nothing.
	if a.s3 != nil {
		if err := a.ensureBucket(ctx); err != nil {
			return 0, err
		}
		for _, d := range details {
			base := filepath.Join(dir, "clips", d.ID)
			if err := a.putFile(ctx, importClipKey(d.ID), base+".mp4", "video/mp4"); err != nil {
				return 0, err
			}
			if d.HasDets {
				if err := a.putFile(ctx, importDetsKey(d.ID), base+".dets.jsonl", "application/x-ndjson"); err != nil {
					return 0, err
				}
			}
		}
	}
	if err := tx.Commit(ctx); err != nil {
		return 0, err
	}
	return len(details), nil
}

func (a *API) ensureBucket(ctx context.Context) error {
	ok, err := a.s3.BucketExists(ctx, a.bucket)
	if err != nil || ok {
		return err
	}
	return a.s3.MakeBucket(ctx, a.bucket, minio.MakeBucketOptions{})
}

func (a *API) putFile(ctx context.Context, key, path, contentType string) error {
	_, err := a.s3.FPutObject(ctx, a.bucket, key, path, minio.PutObjectOptions{ContentType: contentType})
	if err != nil {
		return fmt.Errorf("store %s: %w", key, err)
	}
	return nil
}

// checkFile fails unless the file at path has the given size and hashes to id.
func checkFile(path, id string, size int64) error {
	b, err := os.ReadFile(path)
	if err != nil {
		return err
	}
	if int64(len(b)) != size {
		return fmt.Errorf("%s: %d bytes, the clip says %d", path, len(b), size)
	}
	sum := sha256.Sum256(b)
	if hex.EncodeToString(sum[:]) != id {
		return fmt.Errorf("%s does not hash to its id", path)
	}
	return nil
}

func readJSONFile(path string, v any) error {
	b, err := os.ReadFile(path)
	if err != nil {
		return err
	}
	dec := json.NewDecoder(bytes.NewReader(b))
	dec.DisallowUnknownFields() // a field the importer doesn't know would be lost silently
	if err := dec.Decode(v); err != nil {
		return fmt.Errorf("%s: %w", path, err)
	}
	return nil
}

func nonNil(v []float64) []float64 {
	if v == nil {
		return []float64{}
	}
	return v
}
