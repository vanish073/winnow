package clips

import (
	"bytes"
	"context"
	"encoding/json"
	"math/rand/v2"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"reflect"
	"slices"
	"strings"
	"testing"

	"winnow/ingest/internal/testenv"
)

// snapshotFromPipeline exports a snapshot of clips that went through the real upload and verify path:
// places and times, a button clip with its driver alert, confirmed and rejected verdicts with and
// without detections, and clips still pending.
func snapshotFromPipeline(t *testing.T) string {
	f := newFixture(t)
	r := rand.New(rand.NewPCG(15, 15))
	for i := 0; i < 7; i++ {
		f.addSearchClip(r, uint64(i))
	}
	f.addClip(99, 0.4, true) // a driver report
	dets := []byte(`{"type":"video","width":1280,"height":720,"fps":30,"names":["car"]}` + "\n" + `{"t":0.2,"boxes":[]}` + "\n")
	f.verifyNext(0.99, dets) // the button clip goes first: confirmed, with detections
	f.verifyNext(0.10, nil)  // rejected, no detections
	f.verifyNext(0.95, dets) // confirmed
	dir := t.TempDir()
	if err := New(f.env.Pool, f.env.S3, f.env.Bucket).Export(context.Background(), dir, 0); err != nil {
		t.Fatal(err)
	}
	return dir
}

// sameSnapshot fails unless both directories hold the same files: JSON equal after parsing, the
// rest byte for byte.
func sameSnapshot(t *testing.T, a, b string) {
	t.Helper()
	files := func(dir string) []string {
		var out []string
		filepath.WalkDir(dir, func(p string, d os.DirEntry, err error) error {
			if err == nil && !d.IsDir() {
				rel, _ := filepath.Rel(dir, p)
				out = append(out, rel)
			}
			return err
		})
		slices.Sort(out)
		return out
	}
	fa, fb := files(a), files(b)
	if !slices.Equal(fa, fb) {
		t.Fatalf("file lists differ:\n%v\n%v", fa, fb)
	}
	for _, rel := range fa {
		x, _ := os.ReadFile(filepath.Join(a, rel))
		y, _ := os.ReadFile(filepath.Join(b, rel))
		if strings.HasSuffix(rel, ".json") {
			var vx, vy any
			if err := json.Unmarshal(x, &vx); err != nil {
				t.Fatal(rel, err)
			}
			if err := json.Unmarshal(y, &vy); err != nil {
				t.Fatal(rel, err)
			}
			if !reflect.DeepEqual(vx, vy) {
				t.Errorf("%s differs after the round trip:\n%s\n%s", rel, x, y)
			}
		} else if !bytes.Equal(x, y) {
			t.Errorf("%s differs after the round trip", rel)
		}
	}
}

func TestImportThenExportReproducesTheSnapshot(t *testing.T) {
	src := snapshotFromPipeline(t)
	e := testenv.New(t)
	api := New(e.Pool, e.S3, e.Bucket)
	n, err := api.Import(context.Background(), src)
	if err != nil {
		t.Fatal(err)
	}
	if n != 8 {
		t.Fatalf("imported %d clips, want 8", n)
	}
	again := t.TempDir()
	if err := api.Export(context.Background(), again, 0); err != nil {
		t.Fatal(err)
	}
	sameSnapshot(t, src, again)

	// A second import is refused rather than doubling anything.
	if _, err := api.Import(context.Background(), src); err == nil || !strings.Contains(err.Error(), "empty") {
		t.Errorf("second import: %v", err)
	}
	// New alerts continue after the imported ids.
	var next int64
	if err := e.Pool.QueryRow(context.Background(), `SELECT nextval(pg_get_serial_sequence('alerts', 'id'))`).Scan(&next); err != nil {
		t.Fatal(err)
	}
	var top int64
	e.Pool.QueryRow(context.Background(), `SELECT max(id) FROM alerts`).Scan(&top)
	if next <= top {
		t.Errorf("alert sequence at %d, max id %d", next, top)
	}
}

func TestImportRefusesAFileThatDoesNotMatchItsID(t *testing.T) {
	src := snapshotFromPipeline(t)
	var list page
	readJSON(t, filepath.Join(src, "clips.json"), &list)
	video := filepath.Join(src, "clips", list.Clips[3].ID+".mp4")
	b, _ := os.ReadFile(video)
	b[10] ^= 1
	os.WriteFile(video, b, 0o644)
	e := testenv.New(t)
	_, err := New(e.Pool, e.S3, e.Bucket).Import(context.Background(), src)
	if err == nil || !strings.Contains(err.Error(), "hash") {
		t.Fatalf("tampered clip imported: %v", err)
	}
	var n int
	e.Pool.QueryRow(context.Background(), `SELECT count(*) FROM clips`).Scan(&n)
	if n != 0 {
		t.Errorf("%d rows left after a refused import", n)
	}
}

// The deployed read-only service: rows from the snapshot, objects at a static base URL.
func TestStaticObjectsRedirectToTheSnapshotLayout(t *testing.T) {
	src := snapshotFromPipeline(t)
	e := testenv.New(t)
	api := NewStatic(e.Pool, "/demo/")
	if _, err := api.Import(context.Background(), src); err != nil {
		t.Fatal(err)
	}
	mux := http.NewServeMux()
	Register(mux, api)
	srv := httptest.NewServer(mux)
	defer srv.Close()
	client := &http.Client{CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}

	var list page
	readJSON(t, filepath.Join(src, "clips.json"), &list)
	withDets, without := "", ""
	for _, c := range list.Clips {
		if c.HasDets && withDets == "" {
			withDets = c.ID
		}
		if !c.HasDets && without == "" {
			without = c.ID
		}
	}
	for _, c := range []struct{ path, want string }{
		{"/v1/clips/" + withDets + "/video", "/demo/clips/" + withDets + ".mp4"},
		{"/v1/clips/" + withDets + "/dets", "/demo/clips/" + withDets + ".dets.jsonl"},
	} {
		resp, err := client.Get(srv.URL + c.path)
		if err != nil {
			t.Fatal(err)
		}
		resp.Body.Close()
		if resp.StatusCode != http.StatusFound || resp.Header.Get("Location") != c.want {
			t.Errorf("%s: %d -> %q, want 302 -> %q", c.path, resp.StatusCode, resp.Header.Get("Location"), c.want)
		}
		if _, err := os.Stat(filepath.Join(src, strings.TrimPrefix(c.want, "/demo/"))); err != nil {
			t.Errorf("%s points at a file the snapshot lacks: %v", c.path, err)
		}
	}
	resp, err := client.Get(srv.URL + "/v1/clips/" + without + "/dets")
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusNotFound {
		t.Errorf("dets of a clip without detections: %d", resp.StatusCode)
	}
	// The list and detail come from Postgres alone and equal the snapshot.
	var got page
	r2, err := http.Get(srv.URL + "/v1/clips?limit=200")
	if err != nil {
		t.Fatal(err)
	}
	json.NewDecoder(r2.Body).Decode(&got)
	r2.Body.Close()
	if len(got.Clips) != len(list.Clips) || got.Clips[0].ID != list.Clips[0].ID {
		t.Errorf("list: %d clips, first %s", len(got.Clips), got.Clips[0].ID)
	}
	if err := api.Export(context.Background(), t.TempDir(), 0); err == nil {
		t.Error("export without S3 should refuse")
	}
}
