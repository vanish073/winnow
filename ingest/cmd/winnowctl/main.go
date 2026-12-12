// Command winnowctl inspects the ingest service's storage.
//
//	winnowctl objects [-prefix clips/]   one JSON line per object: key, size, sha256
//	winnowctl rows                       one JSON document: uploads, clips, events, track summaries
//	winnowctl sql STATEMENT              runs one statement (the gate creates and drops its schema)
//	winnowctl rmbucket                   deletes every object and the bucket (the gate's own bucket)
//	winnowctl feedback [-target 0.5] [-min-clips 5] [-publish]   the feedback rule (docs/VERIFIER.md 5)
//	winnowctl config-publish -threshold X -reason R              publish an edge config by hand
//	winnowctl export-snapshot -out DIR [-limit N]   the dashboard's demo snapshot (docs/SEARCH.md 6)
//	winnowctl import-snapshot -dir DIR [-skip-if-loaded]   load a snapshot into an empty database (docs/RELEASE.md 3);
//	                                     its files go to S3 when WINNOW_S3_ENDPOINT is set
//
// It reads the same WINNOW_S3_* and WINNOW_DATABASE_URL environment as the service (docs/INGEST.md).
package main

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"os"

	"github.com/jackc/pgx/v5"
	"github.com/minio/minio-go/v7"

	"winnow/ingest/internal/clips"
	"winnow/ingest/internal/db"
	"winnow/ingest/internal/s3env"
	"winnow/ingest/internal/verify"
)

func main() {
	if len(os.Args) >= 2 && os.Args[1] == "rows" {
		if err := rows(context.Background(), os.Getenv("WINNOW_DATABASE_URL")); err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		return
	}
	if len(os.Args) >= 2 && (os.Args[1] == "feedback" || os.Args[1] == "config-publish") {
		if err := configCmd(context.Background(), os.Args[1], os.Args[2:]); err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		return
	}
	if len(os.Args) >= 2 && os.Args[1] == "import-snapshot" {
		if err := importSnapshot(context.Background(), os.Args[2:]); err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		return
	}
	if len(os.Args) >= 2 && os.Args[1] == "export-snapshot" {
		if err := exportSnapshot(context.Background(), os.Args[2:]); err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		return
	}
	if len(os.Args) == 3 && os.Args[1] == "sql" {
		ctx := context.Background()
		conn, err := pgx.Connect(ctx, os.Getenv("WINNOW_DATABASE_URL"))
		if err == nil {
			_, err = conn.Exec(ctx, os.Args[2])
			conn.Close(ctx)
		}
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		return
	}
	if len(os.Args) < 2 || (os.Args[1] != "objects" && os.Args[1] != "rmbucket") {
		fmt.Fprintln(os.Stderr, "usage: winnowctl objects [-prefix P] | rows | sql STATEMENT | rmbucket | feedback | config-publish | export-snapshot | import-snapshot")
		os.Exit(2)
	}
	fs := flag.NewFlagSet("objects", flag.ExitOnError)
	prefix := fs.String("prefix", "", "only keys starting with this")
	fs.Parse(os.Args[2:])
	s3, bucket, _, err := s3env.FromEnv()
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	ctx := context.Background()
	if os.Args[1] == "rmbucket" {
		for o := range s3.ListObjects(ctx, bucket, minio.ListObjectsOptions{Recursive: true}) {
			if o.Err == nil {
				o.Err = s3.RemoveObject(ctx, bucket, o.Key, minio.RemoveObjectOptions{})
			}
			if o.Err != nil {
				fmt.Fprintln(os.Stderr, o.Err)
				os.Exit(1)
			}
		}
		if err := s3.RemoveBucket(ctx, bucket); err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		return
	}
	enc := json.NewEncoder(os.Stdout)
	for o := range s3.ListObjects(ctx, bucket, minio.ListObjectsOptions{Prefix: *prefix, Recursive: true}) {
		if o.Err != nil {
			fmt.Fprintln(os.Stderr, o.Err)
			os.Exit(1)
		}
		obj, err := s3.GetObject(ctx, bucket, o.Key, minio.GetObjectOptions{})
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		h := sha256.New()
		n, err := io.Copy(h, obj)
		obj.Close()
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		enc.Encode(map[string]any{"key": o.Key, "size": n, "sha256": hex.EncodeToString(h.Sum(nil))})
	}
}

// rows prints every row of the tables the gate checks, each table as a list of objects in key order.
func rows(ctx context.Context, url string) error {
	conn, err := pgx.Connect(ctx, url)
	if err != nil {
		return err
	}
	defer conn.Close(ctx)
	out := map[string]any{}
	for _, q := range []struct{ name, sql string }{
		{"uploads", `SELECT id, length, "offset", complete FROM uploads ORDER BY id`},
		{"upload_chunks", `SELECT upload_id, "offset", length FROM upload_chunks ORDER BY upload_id, "offset"`},
		{"clips", `SELECT id, vehicle, drive, object_key, bytes, media_start, media_end, triggers, value, button, config_version, created_at FROM clips ORDER BY id`},
		{"events", `SELECT clip_id, idx, type, track, class, t_start, t_end, peak_t, peak FROM events ORDER BY clip_id, idx`},
		{"track_summaries", `SELECT clip_id, track, class, first_t, last_t, frames, max_risk FROM track_summaries ORDER BY clip_id, track`},
		{"verify_jobs", `SELECT clip_id, state, attempts, last_error FROM verify_jobs ORDER BY clip_id`},
		{"verifications", `SELECT clip_id, model_sha256, detect_fps, frames, score, threshold, config_version, verdict, run_ms, verified_at FROM verifications ORDER BY clip_id`},
		{"alerts", `SELECT id, clip_id, kind, vehicle, created_at FROM alerts ORDER BY id`},
		{"hard_examples", `SELECT clip_id, reason, labels_key FROM hard_examples ORDER BY clip_id`},
		{"edge_configs", `SELECT version, body, reason FROM edge_configs ORDER BY version`},
	} {
		r, err := conn.Query(ctx, q.sql)
		if err != nil {
			return fmt.Errorf("%s: %w", q.name, err)
		}
		list, err := pgx.CollectRows(r, pgx.RowToMap)
		if err != nil {
			return fmt.Errorf("%s: %w", q.name, err)
		}
		if list == nil {
			list = []map[string]any{}
		}
		out[q.name] = list
	}
	return json.NewEncoder(os.Stdout).Encode(out)
}

func configCmd(ctx context.Context, cmd string, args []string) error {
	fs := flag.NewFlagSet(cmd, flag.ExitOnError)
	target := fs.Float64("target", 0.5, "feedback: precision the threshold must reach")
	minClips := fs.Int("min-clips", 5, "feedback: fewest verified clips a threshold is judged on")
	publish := fs.Bool("publish", false, "feedback: publish the new threshold if it changes")
	threshold := fs.Float64("threshold", 0, "config-publish: clip threshold")
	reason := fs.String("reason", "", "config-publish: why")
	fs.Parse(args)
	pool, err := db.Open(ctx, os.Getenv("WINNOW_DATABASE_URL"))
	if err != nil {
		return err
	}
	defer pool.Close()
	s := verify.NewStore(pool)
	enc := json.NewEncoder(os.Stdout)
	if cmd == "feedback" {
		d, v, err := s.Feedback(ctx, *target, *minClips, *publish)
		if err != nil {
			return err
		}
		return enc.Encode(map[string]any{"decision": d, "version_in_force": v, "published": d.Changed && *publish})
	}
	if *reason == "" {
		return fmt.Errorf("config-publish needs -reason")
	}
	body, _ := json.Marshal(map[string]float64{"clip_threshold": *threshold})
	v, err := s.PublishConfig(ctx, body, *reason)
	if err != nil {
		return err
	}
	return enc.Encode(map[string]any{"version": v, "clip_threshold": *threshold})
}

func exportSnapshot(ctx context.Context, args []string) error {
	fs := flag.NewFlagSet("export-snapshot", flag.ExitOnError)
	out := fs.String("out", "", "directory to write the snapshot to")
	limit := fs.Int("limit", 0, "only the newest N clips (0 = all)")
	fs.Parse(args)
	if *out == "" {
		return fmt.Errorf("-out is required")
	}
	pool, err := db.Open(ctx, os.Getenv("WINNOW_DATABASE_URL"))
	if err != nil {
		return err
	}
	defer pool.Close()
	s3, bucket, _, err := s3env.FromEnv()
	if err != nil {
		return err
	}
	return clips.New(pool, s3, bucket).Export(ctx, *out, *limit)
}

func importSnapshot(ctx context.Context, args []string) error {
	fs := flag.NewFlagSet("import-snapshot", flag.ExitOnError)
	dir := fs.String("dir", "", "snapshot directory (export-snapshot's layout)")
	skip := fs.Bool("skip-if-loaded", false, "exit 0 when the database already holds clips (an import is one transaction, so it was complete)")
	fs.Parse(args)
	if *dir == "" {
		return fmt.Errorf("-dir is required")
	}
	pool, err := db.Open(ctx, os.Getenv("WINNOW_DATABASE_URL"))
	if err != nil {
		return err
	}
	defer pool.Close()
	if *skip {
		var n int
		if err := pool.QueryRow(ctx, `SELECT count(*) FROM uploads`).Scan(&n); err != nil {
			return err
		}
		if n > 0 {
			fmt.Printf("already loaded: %d uploads, nothing imported\n", n)
			return nil
		}
	}
	api := clips.NewStatic(pool, "")
	where := "rows only (files served from the object base URL)"
	if os.Getenv("WINNOW_S3_ENDPOINT") != "" {
		s3, bucket, endpoint, err := s3env.FromEnv()
		if err != nil {
			return err
		}
		api = clips.New(pool, s3, bucket)
		where = "rows + files in s3:" + endpoint + "/" + bucket
	}
	n, err := api.Import(ctx, *dir)
	if err != nil {
		return err
	}
	fmt.Printf("imported %d clips: %s\n", n, where)
	return nil
}
