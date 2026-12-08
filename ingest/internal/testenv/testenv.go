// Package testenv gives a test its own Postgres schema (migrated) and S3 bucket on the local stack
// (infra/docker-compose.yml). Tests that need it skip unless both are set:
//
//	WINNOW_TEST_PG=postgres://winnow:winnow-dev@127.0.0.1:5432/winnow
//	WINNOW_TEST_S3=127.0.0.1:8333  (access winnow-dev / winnow-dev-secret)
package testenv

import (
	"context"
	"fmt"
	"math/rand/v2"
	"os"
	"testing"

	"github.com/jackc/pgx/v5/pgxpool"
	"github.com/minio/minio-go/v7"
	"github.com/minio/minio-go/v7/pkg/credentials"

	"winnow/ingest/internal/db"
)

// Env is one test's schema and bucket.
type Env struct {
	Pool   *pgxpool.Pool
	S3     *minio.Client
	Bucket string // also the schema name
}

// New creates them and removes both when the test ends.
func New(t *testing.T) *Env {
	t.Helper()
	pgURL, s3Addr := os.Getenv("WINNOW_TEST_PG"), os.Getenv("WINNOW_TEST_S3")
	if pgURL == "" || s3Addr == "" {
		t.Skip("WINNOW_TEST_PG and WINNOW_TEST_S3 not set (needs the local stack)")
	}
	ctx := context.Background()
	name := fmt.Sprintf("t%08x", rand.Uint32())
	admin, err := pgxpool.New(ctx, pgURL)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := admin.Exec(ctx, "CREATE SCHEMA "+name); err != nil {
		t.Fatal(err)
	}
	cfg, err := pgxpool.ParseConfig(pgURL)
	if err != nil {
		t.Fatal(err)
	}
	cfg.ConnConfig.RuntimeParams["search_path"] = name
	pool, err := pgxpool.NewWithConfig(ctx, cfg)
	if err != nil {
		t.Fatal(err)
	}
	if err := db.Migrate(ctx, pool); err != nil {
		t.Fatal(err)
	}
	s3, err := minio.New(s3Addr, &minio.Options{Creds: credentials.NewStaticV4("winnow-dev", "winnow-dev-secret", "")})
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		pool.Close()
		admin.Exec(context.Background(), "DROP SCHEMA "+name+" CASCADE")
		admin.Close()
		for o := range s3.ListObjects(context.Background(), name, minio.ListObjectsOptions{Recursive: true}) {
			s3.RemoveObject(context.Background(), name, o.Key, minio.RemoveObjectOptions{})
		}
		s3.RemoveBucket(context.Background(), name)
	})
	return &Env{Pool: pool, S3: s3, Bucket: name}
}
