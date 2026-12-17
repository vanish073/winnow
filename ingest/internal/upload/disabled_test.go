package upload

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestDisabledUploadsAnswer503WithTheReason(t *testing.T) {
	mux := http.NewServeMux()
	RegisterDisabled(mux, "read-only demo")
	srv := httptest.NewServer(mux)
	defer srv.Close()
	id := strings.Repeat("a", 64)
	for _, c := range []struct{ method, path string }{
		{"POST", "/v1/uploads"}, {"HEAD", "/v1/uploads/" + id}, {"PATCH", "/v1/uploads/" + id},
	} {
		req, _ := http.NewRequest(c.method, srv.URL+c.path, strings.NewReader(`{}`))
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		var body map[string]string
		if c.method != "HEAD" {
			json.NewDecoder(resp.Body).Decode(&body)
		}
		resp.Body.Close()
		if resp.StatusCode != http.StatusServiceUnavailable || (c.method != "HEAD" && body["error"] != "read-only demo") {
			t.Errorf("%s %s: %d %v", c.method, c.path, resp.StatusCode, body)
		}
	}
}
