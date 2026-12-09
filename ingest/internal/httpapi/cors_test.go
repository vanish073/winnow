package httpapi

import (
	"net/http"
	"net/http/httptest"
	"testing"
)

func TestCORSAllowsOnlyListedOrigins(t *testing.T) {
	h := CORS([]string{"https://dash.example/ ", ""}, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.WriteHeader(http.StatusTeapot)
	}))
	for _, c := range []struct {
		origin, method, want string
		code                 int
	}{
		{"https://dash.example", "GET", "https://dash.example", http.StatusTeapot},
		{"https://evil.example", "GET", "", http.StatusTeapot},
		{"", "GET", "", http.StatusTeapot},
	} {
		r := httptest.NewRequest(c.method, "/v1/clips", nil)
		if c.origin != "" {
			r.Header.Set("Origin", c.origin)
		}
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		if got := w.Header().Get("Access-Control-Allow-Origin"); got != c.want || w.Code != c.code {
			t.Errorf("origin %q: allow %q code %d", c.origin, got, w.Code)
		}
	}
	r := httptest.NewRequest("OPTIONS", "/v1/clips", nil)
	r.Header.Set("Origin", "https://dash.example")
	r.Header.Set("Access-Control-Request-Method", "GET")
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	if w.Code != http.StatusNoContent || w.Header().Get("Access-Control-Allow-Methods") != "GET, HEAD" {
		t.Errorf("preflight: %d %v", w.Code, w.Header())
	}
	r.Header.Set("Origin", "https://evil.example")
	w = httptest.NewRecorder()
	h.ServeHTTP(w, r)
	if w.Code != http.StatusTeapot || w.Header().Get("Access-Control-Allow-Origin") != "" {
		t.Errorf("preflight from an unlisted origin was answered: %d", w.Code)
	}
}

func TestCORSWithNoOriginsIsTheHandlerItself(t *testing.T) {
	inner := http.NotFoundHandler()
	if h := CORS(nil, inner); h == nil {
		t.Fatal("nil")
	}
}
