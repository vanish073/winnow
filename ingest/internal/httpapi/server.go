// Package httpapi exposes the ingest service's HTTP endpoints.
package httpapi

import (
	"encoding/json"
	"net/http"
)

// Version is set at build time with -ldflags "-X winnow/ingest/internal/httpapi.Version=...".
var Version = "dev"

// NewMux returns the service's router.
func NewMux() *http.ServeMux {
	mux := http.NewServeMux()
	mux.HandleFunc("GET /healthz", healthz)
	return mux
}

func healthz(w http.ResponseWriter, _ *http.Request) {
	w.Header().Set("Content-Type", "application/json")
	_ = json.NewEncoder(w).Encode(map[string]string{"status": "ok", "version": Version})
}
