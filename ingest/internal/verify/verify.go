// Package verify holds the cloud side of verification (docs/VERIFIER.md): the job queue, results,
// alerts, hard examples, versioned edge configs and the feedback rule.
package verify

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"time"

	"github.com/jackc/pgx/v5"
	"github.com/jackc/pgx/v5/pgxpool"
)

// MaxAttempts is how many times a job is tried before it is marked failed.
const MaxAttempts = 3

// Store reads and writes the verifier's tables.
type Store struct{ pool *pgxpool.Pool }

func NewStore(pool *pgxpool.Pool) *Store { return &Store{pool: pool} }

// Job is a claimed verification job and what the worker needs to know about its clip.
type Job struct {
	ClipID    string
	Attempts  int
	ObjectKey string
	Vehicle   string
	Button    bool
	Value     *float64
	// Threshold and ConfigVersion: the clip threshold the clip was cut under, or the latest
	// config's if the clip has none (an edge from before S11).
	Threshold     float64
	ConfigVersion int
}

// Claim takes the next job (button clips first, then by edge value, then oldest) with a lease. A
// running job whose lease ran out is taken again; one that has used all its attempts is marked
// failed instead. Returns nil when there is nothing to do.
func (s *Store) Claim(ctx context.Context, lease time.Duration) (*Job, error) {
	if _, err := s.pool.Exec(ctx, `UPDATE verify_jobs SET state = 'failed', finished_at = now(),
		last_error = coalesce(last_error, 'lease expired') || ' (gave up after ' || attempts || ' attempts)'
		WHERE state = 'running' AND locked_until < now() AND attempts >= $1`, MaxAttempts); err != nil {
		return nil, err
	}
	var j Job
	err := s.pool.QueryRow(ctx, `
		WITH next AS (
			SELECT v.clip_id FROM verify_jobs v JOIN clips c ON c.id = v.clip_id
			WHERE v.attempts < $2 AND (v.state = 'queued' OR (v.state = 'running' AND v.locked_until < now()))
			ORDER BY c.button DESC, c.value DESC NULLS LAST, v.created_at, v.clip_id
			FOR UPDATE OF v SKIP LOCKED LIMIT 1)
		UPDATE verify_jobs j SET state = 'running', attempts = j.attempts + 1,
			locked_until = now() + make_interval(secs => $1)
		FROM next, clips c, edge_configs e
		WHERE j.clip_id = next.clip_id AND c.id = j.clip_id
		  AND e.version = coalesce(c.config_version, (SELECT max(version) FROM edge_configs))
		RETURNING j.clip_id, j.attempts, c.object_key, c.vehicle, c.button, c.value,
			(e.body ->> 'clip_threshold')::double precision, e.version`,
		lease.Seconds(), MaxAttempts).Scan(&j.ClipID, &j.Attempts, &j.ObjectKey, &j.Vehicle, &j.Button, &j.Value,
		&j.Threshold, &j.ConfigVersion)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	return &j, nil
}

// Verdict decides a clip: confirmed when the verifier's score is above the clip's threshold. A
// disagreement is a hard example: "rejected" for a clip the edge's risk cut, "driver_unconfirmed" for
// a button clip the verifier saw no risk in.
func Verdict(score, threshold float64, button bool) (verdict, hard string) {
	if score > threshold {
		return "confirmed", ""
	}
	if button {
		return "rejected", "driver_unconfirmed"
	}
	return "rejected", "rejected"
}

// Result is what the worker found.
type Result struct {
	ModelSHA256 string
	DetectFPS   float64
	Frames      int
	Score       float64
	Events      json.RawMessage // the verifier's risk events in the clip
	RunMs       int
	LabelsKey   string // S3 key of the verifier's detections, set when the clip is a hard example
	DetsKey     string // S3 key of the verifier's detections for the dashboard (S12); empty before S12
}

// Complete records a job's result in one transaction: the verification, a confirmed alert or a hard
// example, and the job done. Repeating it (two workers after an expired lease) changes nothing.
func (s *Store) Complete(ctx context.Context, j *Job, r Result) (verdict string, err error) {
	verdict, hard := Verdict(r.Score, j.Threshold, j.Button)
	if hard != "" && r.LabelsKey == "" {
		return "", fmt.Errorf("clip %s is a hard example (%s) but has no labels", j.ClipID, hard)
	}
	events := r.Events
	if len(events) == 0 {
		events = json.RawMessage("[]")
	}
	tx, err := s.pool.Begin(ctx)
	if err != nil {
		return "", err
	}
	defer tx.Rollback(ctx)
	if _, err := tx.Exec(ctx, `INSERT INTO verifications (clip_id, model_sha256, detect_fps, frames, score, threshold,
		config_version, verdict, events, run_ms, dets_key) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, NULLIF($11, ''))
		ON CONFLICT DO NOTHING`,
		j.ClipID, r.ModelSHA256, r.DetectFPS, r.Frames, r.Score, j.Threshold, j.ConfigVersion, verdict, []byte(events), r.RunMs,
		r.DetsKey); err != nil {
		return "", err
	}
	if verdict == "confirmed" {
		if _, err := tx.Exec(ctx, `INSERT INTO alerts (clip_id, kind, vehicle) VALUES ($1, 'confirmed', $2) ON CONFLICT DO NOTHING`,
			j.ClipID, j.Vehicle); err != nil {
			return "", err
		}
	} else {
		if _, err := tx.Exec(ctx, `INSERT INTO hard_examples (clip_id, reason, labels_key) VALUES ($1, $2, $3) ON CONFLICT DO NOTHING`,
			j.ClipID, hard, r.LabelsKey); err != nil {
			return "", err
		}
	}
	if _, err := tx.Exec(ctx, `UPDATE verify_jobs SET state = 'done', finished_at = now(), locked_until = NULL WHERE clip_id = $1`,
		j.ClipID); err != nil {
		return "", err
	}
	return verdict, tx.Commit(ctx)
}

// Fail records a failed attempt: the job is queued again, or marked failed after MaxAttempts.
func (s *Store) Fail(ctx context.Context, j *Job, cause error) error {
	_, err := s.pool.Exec(ctx, `UPDATE verify_jobs SET last_error = $2, locked_until = NULL,
		state = CASE WHEN attempts >= $3 THEN 'failed' ELSE 'queued' END,
		finished_at = CASE WHEN attempts >= $3 THEN now() END
		WHERE clip_id = $1 AND state = 'running'`, j.ClipID, cause.Error(), MaxAttempts)
	return err
}

// Alert is an alert with the clip fields a client needs to show it.
type Alert struct {
	ID         int64     `json:"id"`
	ClipID     string    `json:"clip_id"`
	Kind       string    `json:"kind"`
	Vehicle    string    `json:"vehicle"`
	Drive      string    `json:"drive"`
	MediaStart *float64  `json:"media_start"`
	MediaEnd   *float64  `json:"media_end"`
	Triggers   []float64 `json:"triggers"`
	Value      *float64  `json:"value"`
	Score      *float64  `json:"score"` // the verifier's, for confirmed alerts
	CreatedAt  time.Time `json:"created_at"`
}

// Alerts returns up to limit alerts with id > after, in id order.
func (s *Store) Alerts(ctx context.Context, after int64, limit int) ([]Alert, error) {
	rows, err := s.pool.Query(ctx, `SELECT a.id, a.clip_id, a.kind, a.vehicle, c.drive, c.media_start, c.media_end,
		c.triggers, c.value, CASE WHEN a.kind = 'confirmed' THEN v.score END, a.created_at
		FROM alerts a JOIN clips c ON c.id = a.clip_id LEFT JOIN verifications v ON v.clip_id = a.clip_id
		WHERE a.id > $1 ORDER BY a.id LIMIT $2`, after, limit)
	if err != nil {
		return nil, err
	}
	out, err := pgx.CollectRows(rows, func(r pgx.CollectableRow) (Alert, error) {
		var a Alert
		err := r.Scan(&a.ID, &a.ClipID, &a.Kind, &a.Vehicle, &a.Drive, &a.MediaStart, &a.MediaEnd, &a.Triggers,
			&a.Value, &a.Score, &a.CreatedAt)
		return a, err
	})
	if out == nil {
		out = []Alert{}
	}
	return out, err
}

// LastAlertID is the newest alert's id (0 if none).
func (s *Store) LastAlertID(ctx context.Context) (int64, error) {
	var id int64
	err := s.pool.QueryRow(ctx, `SELECT coalesce(max(id), 0) FROM alerts`).Scan(&id)
	return id, err
}

// Config is one version of the edge config.
type Config struct {
	Version   int             `json:"version"`
	Body      json.RawMessage `json:"body"`
	Reason    string          `json:"reason"`
	CreatedAt time.Time       `json:"created_at"`
}

// LatestConfig returns the newest config version.
func (s *Store) LatestConfig(ctx context.Context) (Config, error) {
	var c Config
	err := s.pool.QueryRow(ctx, `SELECT version, body, reason, created_at FROM edge_configs ORDER BY version DESC LIMIT 1`).
		Scan(&c.Version, &c.Body, &c.Reason, &c.CreatedAt)
	return c, err
}

// PublishConfig stores body as the next version. Versions are dense and ordered: the table is
// locked for the insert, so two publishers can't take the same number.
func (s *Store) PublishConfig(ctx context.Context, body json.RawMessage, reason string) (int, error) {
	var probe struct {
		ClipThreshold *float64 `json:"clip_threshold"`
	}
	if err := json.Unmarshal(body, &probe); err != nil || probe.ClipThreshold == nil || *probe.ClipThreshold <= 0 || *probe.ClipThreshold >= 1 {
		return 0, fmt.Errorf("config needs a clip_threshold in (0, 1): %s", body)
	}
	tx, err := s.pool.Begin(ctx)
	if err != nil {
		return 0, err
	}
	defer tx.Rollback(ctx)
	if _, err := tx.Exec(ctx, `LOCK TABLE edge_configs IN EXCLUSIVE MODE`); err != nil {
		return 0, err
	}
	var v int
	if err := tx.QueryRow(ctx, `INSERT INTO edge_configs (version, body, reason)
		SELECT coalesce(max(version), 0) + 1, $1, $2 FROM edge_configs RETURNING version`, []byte(body), reason).Scan(&v); err != nil {
		return 0, err
	}
	return v, tx.Commit(ctx)
}
