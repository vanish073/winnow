package verify

import (
	"encoding/json"
	"fmt"
	"log/slog"
	"net/http"
	"strconv"
	"time"
)

// PollEvery is how often the alert stream checks for new alerts.
var PollEvery = 500 * time.Millisecond

// Register adds the config and alert endpoints (docs/VERIFIER.md sections 2 and 4).
func Register(mux *http.ServeMux, s *Store) {
	mux.HandleFunc("GET /v1/config", s.getConfig)
	mux.HandleFunc("GET /v1/alerts", s.listAlerts)
	mux.HandleFunc("GET /v1/alerts/stream", s.streamAlerts)
}

func (s *Store) getConfig(w http.ResponseWriter, r *http.Request) {
	c, err := s.LatestConfig(r.Context())
	if err != nil {
		slog.Error("config", "err", err)
		http.Error(w, "storage error", http.StatusInternalServerError)
		return
	}
	var body map[string]any
	if err := json.Unmarshal(c.Body, &body); err != nil {
		http.Error(w, "bad stored config", http.StatusInternalServerError)
		return
	}
	body["version"] = c.Version
	etag := fmt.Sprintf(`"%d"`, c.Version)
	w.Header().Set("ETag", etag)
	w.Header().Set("Cache-Control", "no-cache")
	if r.Header.Get("If-None-Match") == etag {
		w.WriteHeader(http.StatusNotModified)
		return
	}
	w.Header().Set("Content-Type", "application/json")
	_ = json.NewEncoder(w).Encode(body)
}

func afterParam(r *http.Request) (int64, bool) {
	v := r.URL.Query().Get("after")
	if v == "" {
		v = r.Header.Get("Last-Event-ID")
	}
	if v == "" {
		return 0, false
	}
	n, err := strconv.ParseInt(v, 10, 64)
	return n, err == nil && n >= 0
}

func (s *Store) listAlerts(w http.ResponseWriter, r *http.Request) {
	after, _ := afterParam(r)
	list, err := s.Alerts(r.Context(), after, 500)
	if err != nil {
		slog.Error("alerts", "err", err)
		http.Error(w, "storage error", http.StatusInternalServerError)
		return
	}
	w.Header().Set("Content-Type", "application/json")
	_ = json.NewEncoder(w).Encode(list)
}

// streamAlerts sends alerts as Server-Sent Events: those after ?after= (or Last-Event-ID, so a
// reconnecting client misses nothing), or only new ones if neither is given.
func (s *Store) streamAlerts(w http.ResponseWriter, r *http.Request) {
	fl, ok := w.(http.Flusher)
	if !ok {
		http.Error(w, "streaming unsupported", http.StatusInternalServerError)
		return
	}
	ctx := r.Context()
	after, given := afterParam(r)
	if !given {
		var err error
		if after, err = s.LastAlertID(ctx); err != nil {
			http.Error(w, "storage error", http.StatusInternalServerError)
			return
		}
	}
	w.Header().Set("Content-Type", "text/event-stream")
	w.Header().Set("Cache-Control", "no-cache")
	w.Header().Set("X-Accel-Buffering", "no")
	w.WriteHeader(http.StatusOK)
	fmt.Fprint(w, ": stream open\n\n")
	fl.Flush()
	tick := time.NewTicker(PollEvery)
	defer tick.Stop()
	lastWrite := time.Now()
	for {
		list, err := s.Alerts(ctx, after, 100)
		if err != nil {
			if ctx.Err() == nil {
				slog.Warn("alert stream", "err", err)
			}
			return
		}
		for _, a := range list {
			b, _ := json.Marshal(a)
			fmt.Fprintf(w, "id: %d\nevent: alert\ndata: %s\n\n", a.ID, b)
			after = a.ID
		}
		if len(list) > 0 || time.Since(lastWrite) > 15*time.Second {
			if len(list) == 0 {
				fmt.Fprint(w, ": keep-alive\n\n") // proxies close idle streams
			}
			fl.Flush()
			lastWrite = time.Now()
		}
		if len(list) == 100 {
			continue // more waiting
		}
		select {
		case <-ctx.Done():
			return
		case <-tick.C:
		}
	}
}
