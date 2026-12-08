// Command winnowctl inspects the ingest service's storage.
//
//	winnowctl objects [-prefix clips/]   one JSON line per object: key, size, sha256
//	winnowctl rows                       one JSON document: uploads, clips, events, track summaries
//	winnowctl sql STATEMENT              runs one statement (the gate creates and drops its schema)
//	winnowctl rmbucket                   deletes every object and the bucket (the gate's own bucket)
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
	"github.com/minio/minio-go/v7/pkg/credentials"
)

func main() {
	if len(os.Args) >= 2 && os.Args[1] == "rows" {
		if err := rows(context.Background(), os.Getenv("WINNOW_DATABASE_URL")); err != nil {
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
		fmt.Fprintln(os.Stderr, "usage: winnowctl objects [-prefix P] | rows | sql STATEMENT | rmbucket")
		os.Exit(2)
	}
	fs := flag.NewFlagSet("objects", flag.ExitOnError)
	prefix := fs.String("prefix", "", "only keys starting with this")
	fs.Parse(os.Args[2:])
	bucket := os.Getenv("WINNOW_S3_BUCKET")
	if bucket == "" {
		bucket = "winnow-clips"
	}
	s3, err := minio.New(os.Getenv("WINNOW_S3_ENDPOINT"), &minio.Options{
		Creds:  credentials.NewStaticV4(os.Getenv("WINNOW_S3_ACCESS_KEY"), os.Getenv("WINNOW_S3_SECRET_KEY"), ""),
		Secure: os.Getenv("WINNOW_S3_SECURE") == "1",
		Region: os.Getenv("WINNOW_S3_REGION"),
	})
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
		{"clips", `SELECT id, vehicle, drive, object_key, bytes, media_start, media_end, triggers, value, button FROM clips ORDER BY id`},
		{"events", `SELECT clip_id, idx, type, track, class, t_start, t_end, peak_t, peak FROM events ORDER BY clip_id, idx`},
		{"track_summaries", `SELECT clip_id, track, class, first_t, last_t, frames, max_risk FROM track_summaries ORDER BY clip_id, track`},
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
