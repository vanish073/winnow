// Package upload implements Winnow's resumable, tus-style clip uploads (docs/UPLOAD.md section 1).
//
// An upload's id is the SHA-256 of the whole clip, so one clip can only ever be stored once. Chunks
// are appended whole or not at all, and the offset only advances after the chunk is on disk.
package upload

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"sync"
)

// MaxChunk is the largest chunk a PATCH may carry.
const MaxChunk = 8 << 20

var idPattern = regexp.MustCompile(`^[0-9a-f]{64}$`)

// ValidID reports whether id looks like a lowercase hex SHA-256.
func ValidID(id string) bool { return idPattern.MatchString(id) }

var (
	ErrNotFound       = errors.New("upload not found")
	ErrOffsetMismatch = errors.New("offset does not match the server's")
	ErrTooLong        = errors.New("chunk goes past the upload's length")
	ErrHashMismatch   = errors.New("complete upload does not hash to its id")
	ErrLengthConflict = errors.New("upload exists with a different length")
)

// State is what the server knows about one upload.
type State struct {
	ID       string          `json:"id"`
	Length   int64           `json:"length"`
	Offset   int64           `json:"offset"`
	Complete bool            `json:"complete"`
	Meta     json.RawMessage `json:"meta,omitempty"`
}

// Store keeps uploads on the local filesystem:
//
//	dir/partial/<id>.part   bytes received so far (may hold a torn write past the offset)
//	dir/partial/<id>.json   State, replaced atomically; its Offset is the truth
//	dir/objects/<id>        complete, verified clips
//	dir/objects/<id>.json   their State
type Store struct {
	dir   string
	mu    sync.Mutex
	locks map[string]*sync.Mutex
}

// NewStore opens (and creates) a store in dir.
func NewStore(dir string) (*Store, error) {
	for _, d := range []string{"partial", "objects"} {
		if err := os.MkdirAll(filepath.Join(dir, d), 0o750); err != nil {
			return nil, err
		}
	}
	return &Store{dir: dir, locks: map[string]*sync.Mutex{}}, nil
}

func (s *Store) lock(id string) func() {
	s.mu.Lock()
	l, ok := s.locks[id]
	if !ok {
		l = &sync.Mutex{}
		s.locks[id] = l
	}
	s.mu.Unlock()
	l.Lock()
	return l.Unlock
}

func (s *Store) partPath(id string) string   { return filepath.Join(s.dir, "partial", id+".part") }
func (s *Store) statePath(id string) string  { return filepath.Join(s.dir, "partial", id+".json") }
func (s *Store) objectPath(id string) string { return filepath.Join(s.dir, "objects", id) }

// ObjectPath is where a complete upload's bytes are.
func (s *Store) ObjectPath(id string) string { return s.objectPath(id) }

func readState(path string) (State, error) {
	b, err := os.ReadFile(path)
	if errors.Is(err, os.ErrNotExist) {
		return State{}, ErrNotFound
	}
	if err != nil {
		return State{}, err
	}
	var st State
	if err := json.Unmarshal(b, &st); err != nil {
		return State{}, fmt.Errorf("state %s: %w", path, err)
	}
	return st, nil
}

// writeState replaces path with st atomically and durably.
func writeState(path string, st State) error {
	b, err := json.Marshal(st)
	if err != nil {
		return err
	}
	tmp := path + ".tmp"
	f, err := os.OpenFile(tmp, os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0o640)
	if err != nil {
		return err
	}
	if _, err := f.Write(b); err != nil {
		f.Close()
		return err
	}
	if err := f.Sync(); err != nil {
		f.Close()
		return err
	}
	if err := f.Close(); err != nil {
		return err
	}
	if err := os.Rename(tmp, path); err != nil {
		return err
	}
	return syncDir(filepath.Dir(path))
}

func syncDir(dir string) error {
	d, err := os.Open(dir)
	if err != nil {
		return err
	}
	defer d.Close()
	return d.Sync()
}

func (s *Store) get(id string) (State, error) {
	st, err := readState(filepath.Join(s.dir, "objects", id+".json"))
	if err == nil {
		return st, nil
	}
	if !errors.Is(err, ErrNotFound) {
		return State{}, err
	}
	st, err = readState(s.statePath(id))
	if err != nil || st.Offset < st.Length {
		return st, err
	}
	// All bytes were recorded but the server stopped before the upload was finished (moved to
	// objects/): finish it now. If the part file is already in objects/, only the states are left.
	if _, perr := os.Stat(s.partPath(id)); errors.Is(perr, os.ErrNotExist) {
		if err := os.Rename(s.objectPath(id), s.partPath(id)); err != nil {
			return st, err
		}
	}
	return s.finish(st)
}

// Get returns an upload's state.
func (s *Store) Get(_ context.Context, id string) (State, error) {
	defer s.lock(id)()
	return s.get(id)
}

// Create starts an upload, or returns the existing one (created = false). Creating twice is harmless.
func (s *Store) Create(_ context.Context, id string, length int64, meta json.RawMessage) (State, bool, error) {
	if length <= 0 {
		return State{}, false, fmt.Errorf("length %d", length)
	}
	defer s.lock(id)()
	st, err := s.get(id)
	if err == nil {
		if st.Length != length {
			return st, false, ErrLengthConflict
		}
		return st, false, nil
	}
	if !errors.Is(err, ErrNotFound) {
		return State{}, false, err
	}
	f, err := os.OpenFile(s.partPath(id), os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0o640)
	if err != nil {
		return State{}, false, err
	}
	if err := f.Close(); err != nil {
		return State{}, false, err
	}
	st = State{ID: id, Length: length, Meta: meta}
	if err := writeState(s.statePath(id), st); err != nil {
		return State{}, false, err
	}
	return st, true, nil
}

// Append stores a chunk that the caller has already read in full and checked against its checksum.
// It is written only if offset equals the server's offset; the offset advances after the bytes are
// synced. When the upload becomes complete, the whole file must hash to the id.
func (s *Store) Append(_ context.Context, id string, offset int64, chunk []byte) (State, error) {
	defer s.lock(id)()
	st, err := s.get(id)
	if err != nil {
		return st, err
	}
	if st.Complete || offset != st.Offset {
		return st, ErrOffsetMismatch
	}
	if offset+int64(len(chunk)) > st.Length {
		return st, ErrTooLong
	}
	f, err := os.OpenFile(s.partPath(id), os.O_WRONLY, 0)
	if err != nil {
		return st, err
	}
	// A crash between writing and recording the offset leaves bytes past the offset: drop them.
	if err := f.Truncate(st.Offset); err != nil {
		f.Close()
		return st, err
	}
	if _, err := f.WriteAt(chunk, st.Offset); err != nil {
		f.Close()
		return st, err
	}
	if err := f.Sync(); err != nil {
		f.Close()
		return st, err
	}
	if err := f.Close(); err != nil {
		return st, err
	}
	st.Offset += int64(len(chunk))
	if st.Offset < st.Length {
		return st, writeState(s.statePath(id), st)
	}
	return s.finish(st)
}

func (s *Store) finish(st State) (State, error) {
	sum, err := fileSHA256(s.partPath(st.ID))
	if err != nil {
		return st, err
	}
	if sum != st.ID {
		// Bytes that don't match their id can't be resumed into a good file: start again.
		os.Remove(s.partPath(st.ID))
		os.Remove(s.statePath(st.ID))
		return State{}, ErrHashMismatch
	}
	if err := os.Rename(s.partPath(st.ID), s.objectPath(st.ID)); err != nil {
		return st, err
	}
	st.Complete = true
	if err := writeState(filepath.Join(s.dir, "objects", st.ID+".json"), st); err != nil {
		return st, err
	}
	if err := os.Remove(s.statePath(st.ID)); err != nil {
		return st, err
	}
	return st, syncDir(filepath.Join(s.dir, "partial"))
}

func fileSHA256(path string) (string, error) {
	f, err := os.Open(path)
	if err != nil {
		return "", err
	}
	defer f.Close()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return "", err
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

// Counts returns how many complete and partial uploads the store holds.
func (s *Store) Counts() (complete, partial int, err error) {
	objs, err := filepath.Glob(filepath.Join(s.dir, "objects", "*.json"))
	if err != nil {
		return 0, 0, err
	}
	parts, err := filepath.Glob(filepath.Join(s.dir, "partial", "*.json"))
	if err != nil {
		return 0, 0, err
	}
	return len(objs), len(parts), nil
}
