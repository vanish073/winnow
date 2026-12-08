package upload

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math/rand/v2"
	"os"
	"sync"
	"testing"

	"github.com/jackc/pgx/v5/pgxpool"
	"github.com/minio/minio-go/v7"
	"github.com/minio/minio-go/v7/pkg/credentials"

	"winnow/ingest/internal/db"
)

// newCloud needs the local stack (infra/docker-compose.yml):
//
//	WINNOW_TEST_PG=postgres://winnow:winnow-dev@127.0.0.1:5432/winnow
//	WINNOW_TEST_S3=127.0.0.1:8333  (access winnow-dev / winnow-dev-secret)
//
// Each test gets its own Postgres schema and S3 bucket.
func newCloud(t *testing.T) (*Cloud, *pgxpool.Pool) {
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
	c, err := NewCloud(ctx, pool, s3, name)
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
	return c, pool
}

const metaJSON = `{"v":1,"vehicle":"car-7","drive":"d1","clip":{"start":10,"end":31,"triggers":[25.5],"value":0.62,"button":false},
 "events":[{"type":"closing_fast","track":3,"class":"car","start":24,"end":27,"peak_t":25.6,"peak":0.62},
           {"type":"cut_in","track":5,"class":"two_wheeler","start":20,"end":21,"peak_t":20.5,"peak":0}],
 "tracks":[{"track":3,"class":"car","first":12,"last":30,"frames":90,"max_risk":0.62}]}`

func count(t *testing.T, pool *pgxpool.Pool, sql string, args ...any) int {
	t.Helper()
	var n int
	if err := pool.QueryRow(context.Background(), sql, args...).Scan(&n); err != nil {
		t.Fatal(err)
	}
	return n
}

func objects(t *testing.T, c *Cloud) []string {
	t.Helper()
	var keys []string
	for o := range c.s3.ListObjects(context.Background(), c.bucket, minio.ListObjectsOptions{Recursive: true}) {
		if o.Err != nil {
			t.Fatal(o.Err)
		}
		keys = append(keys, o.Key)
	}
	return keys
}

func appendAll(t *testing.T, c *Cloud, id string, data []byte, chunk int) State {
	t.Helper()
	var st State
	var err error
	for off := 0; off < len(data); off += chunk {
		end := min(off+chunk, len(data))
		if st, err = c.Append(context.Background(), id, int64(off), data[off:end]); err != nil {
			t.Fatalf("append at %d: %v", off, err)
		}
	}
	return st
}

func TestCloudUploadRecordsClipEventsAndTracksOnce(t *testing.T) {
	c, pool := newCloud(t)
	ctx := context.Background()
	data, id := clip(20_000, 11)
	if _, created, err := c.Create(ctx, id, int64(len(data)), json.RawMessage(metaJSON)); err != nil || !created {
		t.Fatalf("create: %v %v", created, err)
	}
	st := appendAll(t, c, id, data, 7000)
	if !st.Complete {
		t.Fatalf("not complete: %+v", st)
	}
	obj, err := c.s3.GetObject(ctx, c.bucket, ClipKey(id), minio.GetObjectOptions{})
	if err != nil {
		t.Fatal(err)
	}
	got, _ := io.ReadAll(obj)
	if !bytes.Equal(got, data) {
		t.Fatal("clip object differs")
	}
	if keys := objects(t, c); len(keys) != 1 || keys[0] != ClipKey(id) {
		t.Fatalf("objects = %v, want only the clip", keys)
	}
	var vehicle string
	var value float64
	if err := pool.QueryRow(ctx, `SELECT vehicle, value FROM clips WHERE id = $1`, id).Scan(&vehicle, &value); err != nil {
		t.Fatal(err)
	}
	if vehicle != "car-7" || value != 0.62 {
		t.Fatalf("clip row: %s %v", vehicle, value)
	}
	if n := count(t, pool, `SELECT count(*) FROM events WHERE clip_id = $1`, id); n != 2 {
		t.Fatalf("events = %d", n)
	}
	if n := count(t, pool, `SELECT count(*) FROM track_summaries WHERE clip_id = $1`, id); n != 1 {
		t.Fatalf("tracks = %d", n)
	}
	// Repeats change nothing.
	st2, created, err := c.Create(ctx, id, int64(len(data)), json.RawMessage(metaJSON))
	if err != nil || created || !st2.Complete {
		t.Fatalf("second create: %+v %v %v", st2, created, err)
	}
	if _, err := c.Append(ctx, id, 0, data[:100]); !errors.Is(err, ErrOffsetMismatch) {
		t.Fatalf("append after complete: %v", err)
	}
	if n := count(t, pool, `SELECT count(*) FROM clips`); n != 1 {
		t.Fatalf("clips = %d", n)
	}
	if n := count(t, pool, `SELECT count(*) FROM events`); n != 2 {
		t.Fatalf("events after repeats = %d", n)
	}
}

func TestCloudSameChunkTwiceIsRefused(t *testing.T) {
	c, pool := newCloud(t)
	ctx := context.Background()
	data, id := clip(10_000, 12)
	c.Create(ctx, id, int64(len(data)), nil)
	if _, err := c.Append(ctx, id, 0, data[:4000]); err != nil {
		t.Fatal(err)
	}
	st, err := c.Append(ctx, id, 0, data[:4000])
	if !errors.Is(err, ErrOffsetMismatch) || st.Offset != 4000 {
		t.Fatalf("replay: %v offset %d", err, st.Offset)
	}
	if n := count(t, pool, `SELECT count(*) FROM upload_chunks`); n != 1 {
		t.Fatalf("chunk rows = %d", n)
	}
}

func TestCloudConcurrentRequestsForOneOffsetOnlyOneWins(t *testing.T) {
	c, pool := newCloud(t)
	ctx := context.Background()
	data, id := clip(10_000, 13)
	c.Create(ctx, id, int64(len(data)), nil)
	var wg sync.WaitGroup
	var mu sync.Mutex
	wins := 0
	for i := 0; i < 8; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			if _, err := c.Append(ctx, id, 0, data[:5000]); err == nil {
				mu.Lock()
				wins++
				mu.Unlock()
			} else if !errors.Is(err, ErrOffsetMismatch) {
				t.Error(err)
			}
		}()
	}
	wg.Wait()
	if wins != 1 {
		t.Fatalf("%d requests succeeded for one offset", wins)
	}
	if n := count(t, pool, `SELECT "offset" FROM uploads WHERE id = $1`, id); n != 5000 {
		t.Fatalf("offset = %d", n)
	}
}

var errCrash = errors.New("simulated crash")

func TestCloudCrashAfterChunkWriteLeavesTheOffset(t *testing.T) {
	c, pool := newCloud(t)
	ctx := context.Background()
	data, id := clip(9000, 14)
	c.Create(ctx, id, int64(len(data)), nil)
	appendAll(t, c, id, data[:3000], 3000)
	c.Hook = func(stage string) error {
		if stage == "chunk_put" {
			return errCrash
		}
		return nil
	}
	if _, err := c.Append(ctx, id, 3000, data[3000:6000]); !errors.Is(err, errCrash) {
		t.Fatalf("err = %v", err)
	}
	if n := count(t, pool, `SELECT "offset" FROM uploads WHERE id = $1`, id); n != 3000 {
		t.Fatalf("offset after crash = %d", n)
	}
	c.Hook = nil
	if _, err := c.Append(ctx, id, 3000, data[3000:6000]); err != nil {
		t.Fatal(err)
	}
	st, err := c.Append(ctx, id, 6000, data[6000:])
	if err != nil || !st.Complete {
		t.Fatalf("finish: %+v %v", st, err)
	}
}

func TestCloudCrashWhileFinishingIsFinishedLater(t *testing.T) {
	c, pool := newCloud(t)
	ctx := context.Background()
	data, id := clip(9000, 15)
	c.Create(ctx, id, int64(len(data)), json.RawMessage(metaJSON))
	c.Hook = func(stage string) error {
		if stage == "final_put" {
			return errCrash
		}
		return nil
	}
	if _, err := c.Append(ctx, id, 0, data); !errors.Is(err, errCrash) {
		t.Fatalf("err = %v", err)
	}
	if n := count(t, pool, `SELECT count(*) FROM clips`); n != 0 {
		t.Fatalf("clip recorded before finishing")
	}
	c.Hook = nil
	st, err := c.Get(ctx, id) // the next HEAD finishes it
	if err != nil || !st.Complete {
		t.Fatalf("get: %+v %v", st, err)
	}
	if _, err := c.Get(ctx, id); err != nil {
		t.Fatal(err)
	}
	if n := count(t, pool, `SELECT count(*) FROM clips`); n != 1 {
		t.Fatalf("clips = %d", n)
	}
	if n := count(t, pool, `SELECT count(*) FROM events`); n != 2 {
		t.Fatalf("events = %d", n)
	}
}

func TestCloudContentNotMatchingTheIdIsDiscarded(t *testing.T) {
	c, pool := newCloud(t)
	ctx := context.Background()
	data, _ := clip(5000, 16)
	_, other := clip(5000, 17)
	c.Create(ctx, other, int64(len(data)), nil)
	if _, err := c.Append(ctx, other, 0, data); !errors.Is(err, ErrHashMismatch) {
		t.Fatalf("err = %v", err)
	}
	if _, err := c.Get(ctx, other); !errors.Is(err, ErrNotFound) {
		t.Fatalf("get after discard: %v", err)
	}
	if n := count(t, pool, `SELECT count(*) FROM clips`); n != 0 {
		t.Fatal("clip recorded")
	}
	if keys := objects(t, c); len(keys) != 0 {
		t.Fatalf("objects left: %v", keys)
	}
}

func TestCloudOldMetaIsKeptButNotParsed(t *testing.T) {
	c, pool := newCloud(t)
	ctx := context.Background()
	data, id := clip(3000, 18)
	c.Create(ctx, id, int64(len(data)), json.RawMessage(`{"clip":4,"value":0.5}`))
	appendAll(t, c, id, data, 3000)
	var vehicle string
	pool.QueryRow(ctx, `SELECT vehicle FROM clips WHERE id = $1`, id).Scan(&vehicle)
	if vehicle != "unknown" {
		t.Fatalf("vehicle = %q", vehicle)
	}
	if n := count(t, pool, `SELECT count(*) FROM uploads WHERE meta->>'clip' = '4'`); n != 1 {
		t.Fatal("original meta not kept")
	}
}

func TestParseMetaReadsVersion1AndDefaultsTheRest(t *testing.T) {
	m := ParseMeta([]byte(metaJSON))
	if m.Vehicle != "car-7" || m.Drive != "d1" || len(m.Events) != 2 || len(m.Tracks) != 1 ||
		m.Clip.Value == nil || *m.Clip.Value != 0.62 || m.Events[1].Class != "two_wheeler" || m.Tracks[0].Frames != 90 {
		t.Fatalf("parsed %+v", m)
	}
	for _, raw := range []string{"", "not json", `{"v":2,"vehicle":"x","events":[{"type":"a"}]}`, `{"clip":4}`} {
		m := ParseMeta([]byte(raw))
		if m.Vehicle != "unknown" || m.Clip.Triggers == nil || len(m.Events) != 0 || m.Clip.Value != nil {
			t.Errorf("%q gave %+v", raw, m)
		}
	}
}
