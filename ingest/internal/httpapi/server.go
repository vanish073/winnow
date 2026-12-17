// Package httpapi exposes the ingest service's HTTP endpoints.
package httpapi

import (
	"encoding/json"
	"net/http"
	"os"
)

// Version is set at build time with -ldflags "-X winnow/ingest/internal/httpapi.Version=..." (the
// Dockerfile's VERSION build arg).
var Version = "dev"

// CurrentVersion is what /healthz reports: the build's Version, or when none was stamped, the commit Render
// deployed (RENDER_GIT_COMMIT, one of Render's default environment variables), shortened like git.
func CurrentVersion() string {
	if Version != "dev" {
		return Version
	}
	if c := os.Getenv("RENDER_GIT_COMMIT"); c != "" {
		if len(c) > 7 {
			c = c[:7]
		}
		return c
	}
	return Version
}

// NewMux returns the service's router.
func NewMux() *http.ServeMux {
	mux := http.NewServeMux()
	mux.HandleFunc("GET /healthz", healthz)
	return mux
}

func healthz(w http.ResponseWriter, _ *http.Request) {
	w.Header().Set("Content-Type", "application/json")
	_ = json.NewEncoder(w).Encode(map[string]string{"status": "ok", "version": CurrentVersion()})
}
