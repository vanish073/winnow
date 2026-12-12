package upload

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"errors"
	"io"
	"log/slog"
	"net/http"
	"strconv"
	"strings"
)

// StatusChecksumMismatch is tus's status for a chunk whose checksum doesn't match its body.
const StatusChecksumMismatch = 460

// Backend stores uploads: Store (local filesystem) or Cloud (S3 + Postgres).
type Backend interface {
	Get(ctx context.Context, id string) (State, error)
	Create(ctx context.Context, id string, length int64, meta json.RawMessage) (State, bool, error)
	Append(ctx context.Context, id string, offset int64, chunk []byte) (State, error)
}

// Register adds the upload endpoints to mux.
func Register(mux *http.ServeMux, s Backend) {
	h := &handler{s: s}
	mux.HandleFunc("POST /v1/uploads", h.create)
	mux.HandleFunc("HEAD /v1/uploads/{id}", h.head)
	mux.HandleFunc("PATCH /v1/uploads/{id}", h.patch)
}

// RegisterDisabled answers every upload request with 503 and the reason: the deployed read-only
// service has no clip store (docs/RELEASE.md section 2).
func RegisterDisabled(mux *http.ServeMux, reason string) {
	h := func(w http.ResponseWriter, _ *http.Request) {
		w.Header().Set("Retry-After", "86400")
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{"error": reason})
	}
	mux.HandleFunc("POST /v1/uploads", h)
	mux.HandleFunc("HEAD /v1/uploads/{id}", h)
	mux.HandleFunc("PATCH /v1/uploads/{id}", h)
}

type handler struct{ s Backend }

type createReq struct {
	ID     string          `json:"id"`
	Length int64           `json:"length"`
	Meta   json.RawMessage `json:"meta"`
}

type stateResp struct {
	Offset   int64 `json:"offset"`
	Length   int64 `json:"length"`
	Complete bool  `json:"complete"`
}

func writeJSON(w http.ResponseWriter, code int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(v)
}

func setOffsets(w http.ResponseWriter, st State) {
	w.Header().Set("Upload-Offset", strconv.FormatInt(st.Offset, 10))
	w.Header().Set("Upload-Length", strconv.FormatInt(st.Length, 10))
	if st.Complete {
		w.Header().Set("Upload-Complete", "1")
	}
}

func (h *handler) create(w http.ResponseWriter, r *http.Request) {
	var req createReq
	if err := json.NewDecoder(io.LimitReader(r.Body, 1<<20)).Decode(&req); err != nil {
		http.Error(w, "bad json", http.StatusBadRequest)
		return
	}
	if !ValidID(req.ID) || req.Length <= 0 {
		http.Error(w, "id must be a lowercase hex sha256 and length > 0", http.StatusBadRequest)
		return
	}
	st, created, err := h.s.Create(r.Context(), req.ID, req.Length, req.Meta)
	switch {
	case errors.Is(err, ErrLengthConflict):
		http.Error(w, err.Error(), http.StatusConflict)
		return
	case err != nil:
		slog.Error("create", "id", req.ID, "err", err)
		http.Error(w, "storage error", http.StatusInternalServerError)
		return
	}
	code := http.StatusOK
	if created {
		code = http.StatusCreated
	}
	setOffsets(w, st)
	writeJSON(w, code, stateResp{st.Offset, st.Length, st.Complete})
}

func (h *handler) head(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")
	if !ValidID(id) {
		w.WriteHeader(http.StatusBadRequest)
		return
	}
	st, err := h.s.Get(r.Context(), id)
	switch {
	case errors.Is(err, ErrNotFound):
		w.WriteHeader(http.StatusNotFound)
		return
	case err != nil:
		slog.Error("head", "id", id, "err", err)
		w.WriteHeader(http.StatusInternalServerError)
		return
	}
	w.Header().Set("Cache-Control", "no-store")
	setOffsets(w, st)
	w.WriteHeader(http.StatusOK)
}

// parseChecksum reads "sha256 <base64>".
func parseChecksum(v string) ([]byte, bool) {
	algo, b64, ok := strings.Cut(v, " ")
	if !ok || algo != "sha256" {
		return nil, false
	}
	sum, err := base64.StdEncoding.DecodeString(b64)
	return sum, err == nil && len(sum) == sha256.Size
}

func (h *handler) patch(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")
	if !ValidID(id) {
		http.Error(w, "bad id", http.StatusBadRequest)
		return
	}
	if r.Header.Get("Content-Type") != "application/offset+octet-stream" {
		http.Error(w, "content type must be application/offset+octet-stream", http.StatusUnsupportedMediaType)
		return
	}
	offset, err := strconv.ParseInt(r.Header.Get("Upload-Offset"), 10, 64)
	if err != nil || offset < 0 {
		http.Error(w, "bad Upload-Offset", http.StatusBadRequest)
		return
	}
	want, ok := parseChecksum(r.Header.Get("Upload-Checksum"))
	if !ok {
		http.Error(w, "Upload-Checksum must be 'sha256 <base64>'", http.StatusBadRequest)
		return
	}
	if r.ContentLength <= 0 || r.ContentLength > MaxChunk {
		http.Error(w, "Content-Length must be 1.."+strconv.Itoa(MaxChunk), http.StatusRequestEntityTooLarge)
		return
	}
	// Read the whole chunk before touching the store: a body cut short by the network is dropped.
	chunk := make([]byte, r.ContentLength)
	if _, err := io.ReadFull(r.Body, chunk); err != nil {
		slog.Info("chunk cut short", "id", id, "offset", offset, "err", err)
		http.Error(w, "incomplete body", http.StatusBadRequest)
		return
	}
	if got := sha256.Sum256(chunk); !bytes.Equal(got[:], want) {
		http.Error(w, "checksum mismatch", StatusChecksumMismatch)
		return
	}
	st, err := h.s.Append(r.Context(), id, offset, chunk)
	switch {
	case errors.Is(err, ErrNotFound):
		http.Error(w, "unknown upload", http.StatusNotFound)
	case errors.Is(err, ErrOffsetMismatch):
		setOffsets(w, st)
		http.Error(w, "offset mismatch", http.StatusConflict)
	case errors.Is(err, ErrTooLong):
		setOffsets(w, st)
		http.Error(w, err.Error(), http.StatusRequestEntityTooLarge)
	case errors.Is(err, ErrHashMismatch):
		http.Error(w, err.Error(), http.StatusUnprocessableEntity)
	case err != nil:
		slog.Error("append", "id", id, "err", err)
		http.Error(w, "storage error", http.StatusInternalServerError)
	default:
		setOffsets(w, st)
		w.WriteHeader(http.StatusNoContent)
	}
}
