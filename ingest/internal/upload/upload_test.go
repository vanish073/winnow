package upload

import (
	"bytes"
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strconv"
	"testing"
)

func newServer(t *testing.T) (*httptest.Server, *Store) {
	t.Helper()
	s, err := NewStore(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	mux := http.NewServeMux()
	Register(mux, s)
	srv := httptest.NewServer(mux)
	t.Cleanup(srv.Close)
	return srv, s
}

func clip(n int, seed byte) ([]byte, string) {
	b := make([]byte, n)
	for i := range b {
		b[i] = byte(i*31) ^ seed
	}
	sum := sha256.Sum256(b)
	return b, hex.EncodeToString(sum[:])
}

func create(t *testing.T, url, id string, length int) (int, stateResp) {
	t.Helper()
	body, _ := json.Marshal(map[string]any{"id": id, "length": length, "meta": map[string]any{"clip": 7}})
	resp, err := http.Post(url+"/v1/uploads", "application/json", bytes.NewReader(body))
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	var st stateResp
	if resp.StatusCode < 300 {
		if err := json.NewDecoder(resp.Body).Decode(&st); err != nil {
			t.Fatal(err)
		}
	}
	return resp.StatusCode, st
}

func patch(t *testing.T, url, id string, offset int, chunk []byte, checksumOf []byte) (*http.Response, int64) {
	t.Helper()
	req, _ := http.NewRequest(http.MethodPatch, url+"/v1/uploads/"+id, bytes.NewReader(chunk))
	req.Header.Set("Content-Type", "application/offset+octet-stream")
	req.Header.Set("Upload-Offset", strconv.Itoa(offset))
	sum := sha256.Sum256(checksumOf)
	req.Header.Set("Upload-Checksum", "sha256 "+base64.StdEncoding.EncodeToString(sum[:]))
	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	off, _ := strconv.ParseInt(resp.Header.Get("Upload-Offset"), 10, 64)
	return resp, off
}

func head(t *testing.T, url, id string) (int, int64) {
	t.Helper()
	resp, err := http.Head(url + "/v1/uploads/" + id)
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	off, _ := strconv.ParseInt(resp.Header.Get("Upload-Offset"), 10, 64)
	return resp.StatusCode, off
}

func TestUploadInChunksStoresTheClipOnce(t *testing.T) {
	srv, s := newServer(t)
	data, id := clip(10_000, 1)
	if code, st := create(t, srv.URL, id, len(data)); code != 201 || st.Offset != 0 {
		t.Fatalf("create = %d %+v", code, st)
	}
	if code, _ := create(t, srv.URL, id, len(data)); code != 200 {
		t.Fatalf("second create = %d, want 200", code)
	}
	for off := 0; off < len(data); off += 3000 {
		end := min(off+3000, len(data))
		resp, got := patch(t, srv.URL, id, off, data[off:end], data[off:end])
		if resp.StatusCode != 204 || got != int64(end) {
			t.Fatalf("patch at %d = %d, offset %d", off, resp.StatusCode, got)
		}
	}
	b, err := os.ReadFile(s.ObjectPath(id))
	if err != nil || !bytes.Equal(b, data) {
		t.Fatalf("stored object differs (err %v)", err)
	}
	code, st := create(t, srv.URL, id, len(data))
	if code != 200 || !st.Complete || st.Offset != int64(len(data)) {
		t.Fatalf("create after complete = %d %+v", code, st)
	}
	if c, p, _ := s.Counts(); c != 1 || p != 0 {
		t.Fatalf("counts = %d complete, %d partial", c, p)
	}
}

func TestWrongOffsetIsRefusedWithTheServersOffset(t *testing.T) {
	srv, _ := newServer(t)
	data, id := clip(5000, 2)
	create(t, srv.URL, id, len(data))
	patch(t, srv.URL, id, 0, data[:2000], data[:2000])
	// A retry of the same chunk after its response was lost.
	resp, off := patch(t, srv.URL, id, 0, data[:2000], data[:2000])
	if resp.StatusCode != http.StatusConflict || off != 2000 {
		t.Fatalf("replayed chunk = %d, offset %d; want 409, 2000", resp.StatusCode, off)
	}
	if code, off := head(t, srv.URL, id); code != 200 || off != 2000 {
		t.Fatalf("head = %d %d", code, off)
	}
}

func TestBadChecksumWritesNothing(t *testing.T) {
	srv, _ := newServer(t)
	data, id := clip(5000, 3)
	create(t, srv.URL, id, len(data))
	resp, _ := patch(t, srv.URL, id, 0, data[:2000], data[1:2001])
	if resp.StatusCode != StatusChecksumMismatch {
		t.Fatalf("status = %d, want 460", resp.StatusCode)
	}
	if _, off := head(t, srv.URL, id); off != 0 {
		t.Fatalf("offset = %d after a bad chunk", off)
	}
}

func TestBodyCutShortWritesNothing(t *testing.T) {
	srv, _ := newServer(t)
	data, id := clip(5000, 4)
	create(t, srv.URL, id, len(data))
	sum := sha256.Sum256(data[:4000])
	conn, err := net.Dial("tcp", srv.Listener.Addr().String())
	if err != nil {
		t.Fatal(err)
	}
	hdr := "PATCH /v1/uploads/" + id + " HTTP/1.1\r\nHost: x\r\nContent-Type: application/offset+octet-stream\r\n" +
		"Upload-Offset: 0\r\nUpload-Checksum: sha256 " + base64.StdEncoding.EncodeToString(sum[:]) +
		"\r\nContent-Length: 4000\r\n\r\n"
	if _, err := io.WriteString(conn, hdr); err != nil {
		t.Fatal(err)
	}
	conn.Write(data[:1500]) // then the network dies
	conn.Close()
	// The handler finishes asynchronously; HEAD is served after it under the same lock.
	for i := 0; i < 100; i++ {
		if _, off := head(t, srv.URL, id); off != 0 {
			t.Fatalf("offset = %d after a cut chunk", off)
		}
	}
	resp, off := patch(t, srv.URL, id, 0, data[:4000], data[:4000])
	if resp.StatusCode != 204 || off != 4000 {
		t.Fatalf("resend = %d %d", resp.StatusCode, off)
	}
}

func TestContentNotMatchingTheIdIsDiscarded(t *testing.T) {
	srv, s := newServer(t)
	data, _ := clip(3000, 5)
	_, other := clip(3000, 6)
	create(t, srv.URL, other, len(data))
	resp, _ := patch(t, srv.URL, other, 0, data, data)
	if resp.StatusCode != http.StatusUnprocessableEntity {
		t.Fatalf("status = %d, want 422", resp.StatusCode)
	}
	if code, _ := head(t, srv.URL, other); code != 404 {
		t.Fatalf("head after discard = %d, want 404", code)
	}
	if c, p, _ := s.Counts(); c != 0 || p != 0 {
		t.Fatalf("counts = %d, %d", c, p)
	}
}

func TestTornWriteAfterACrashIsDropped(t *testing.T) {
	srv, s := newServer(t)
	data, id := clip(6000, 7)
	create(t, srv.URL, id, len(data))
	patch(t, srv.URL, id, 0, data[:2000], data[:2000])
	// Simulate a crash after bytes hit the file but before the offset was recorded.
	f, _ := os.OpenFile(filepath.Join(s.dir, "partial", id+".part"), os.O_WRONLY|os.O_APPEND, 0)
	f.Write([]byte("garbage that was never acknowledged"))
	f.Close()
	patch(t, srv.URL, id, 2000, data[2000:], data[2000:])
	b, err := os.ReadFile(s.ObjectPath(id))
	if err != nil || !bytes.Equal(b, data) {
		t.Fatalf("object differs after a torn write (err %v)", err)
	}
}

func TestLengthConflictAndBadRequests(t *testing.T) {
	srv, _ := newServer(t)
	data, id := clip(1000, 8)
	create(t, srv.URL, id, len(data))
	if code, _ := create(t, srv.URL, id, 999); code != http.StatusConflict {
		t.Fatalf("create with another length = %d", code)
	}
	if code, _ := create(t, srv.URL, "NOTAHASH", 10); code != http.StatusBadRequest {
		t.Fatalf("bad id = %d", code)
	}
	long := append(append([]byte{}, data...), 0)
	if resp, _ := patch(t, srv.URL, id, 0, long, long); resp.StatusCode != http.StatusRequestEntityTooLarge {
		t.Fatalf("chunk past the end = %d", resp.StatusCode)
	}
	if code, _ := head(t, srv.URL, "0000000000000000000000000000000000000000000000000000000000000000"); code != 404 {
		t.Fatalf("unknown = %d", code)
	}
}
