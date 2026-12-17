package httpapi

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"testing"
)

func TestHealthz(t *testing.T) {
	srv := httptest.NewServer(NewMux())
	defer srv.Close()

	resp, err := http.Get(srv.URL + "/healthz")
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		t.Fatalf("status = %d, want 200", resp.StatusCode)
	}
	var body map[string]string
	if err := json.NewDecoder(resp.Body).Decode(&body); err != nil {
		t.Fatal(err)
	}
	if body["status"] != "ok" {
		t.Fatalf("status field = %q, want ok", body["status"])
	}
}

func TestHealthzRejectsPost(t *testing.T) {
	srv := httptest.NewServer(NewMux())
	defer srv.Close()

	resp, err := http.Post(srv.URL+"/healthz", "text/plain", nil)
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusMethodNotAllowed {
		t.Fatalf("status = %d, want 405", resp.StatusCode)
	}
}

func healthzVersion(t *testing.T) string {
	t.Helper()
	srv := httptest.NewServer(NewMux())
	defer srv.Close()
	resp, err := http.Get(srv.URL + "/healthz")
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	var body map[string]string
	if err := json.NewDecoder(resp.Body).Decode(&body); err != nil {
		t.Fatal(err)
	}
	return body["version"]
}

func TestHealthzVersion(t *testing.T) {
	old := Version
	defer func() { Version = old }()

	Version = "dev"
	t.Setenv("RENDER_GIT_COMMIT", "")
	if v := healthzVersion(t); v != "dev" {
		t.Fatalf("nothing stamped: version = %q, want dev", v)
	}
	t.Setenv("RENDER_GIT_COMMIT", "5b040a3e9c1f0d2a7b6c5d4e3f2a1b0c9d8e7f6a")
	if v := healthzVersion(t); v != "5b040a3" {
		t.Fatalf("on Render: version = %q, want the short commit 5b040a3", v)
	}
	Version = "b08b04e"
	if v := healthzVersion(t); v != "b08b04e" {
		t.Fatalf("stamped build: version = %q, want b08b04e (the stamp wins)", v)
	}
}
