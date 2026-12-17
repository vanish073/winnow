// Command ingest receives chunked, resumable clip uploads from vehicles.
package main

import (
	"context"
	"errors"
	"fmt"
	"log/slog"
	"math/rand/v2"
	"net"
	"net/http"
	"os"
	"os/signal"
	"strconv"
	"strings"
	"syscall"
	"time"

	"github.com/jackc/pgx/v5/pgxpool"

	"winnow/ingest/internal/clips"
	"winnow/ingest/internal/db"
	"winnow/ingest/internal/httpapi"
	"winnow/ingest/internal/s3env"
	"winnow/ingest/internal/upload"
	"winnow/ingest/internal/verify"
)

func main() {
	addr := os.Getenv("WINNOW_INGEST_ADDR")
	if addr == "" {
		addr = ":8080"
	}
	store, pool, where, err := openBackend(context.Background())
	if err != nil {
		slog.Error("open store", "err", err)
		os.Exit(1)
	}
	if spec := os.Getenv("WINNOW_INGEST_CRASH"); spec != "" {
		c, ok := store.(*upload.Cloud)
		hook, err := crashHook(spec)
		if !ok || err != nil {
			slog.Error("WINNOW_INGEST_CRASH", "spec", spec, "cloud_store", ok, "err", err)
			os.Exit(1)
		}
		slog.Warn("crash hook armed: this process will kill itself (tests only)", "spec", spec)
		c.Hook = hook
	}
	mux := httpapi.NewMux()
	switch {
	case store == nil: // read-only: Postgres, and objects at a static base URL
		upload.RegisterDisabled(mux, "this is the read-only public demo: uploads need the full stack (make demo)")
		verify.Register(mux, verify.NewStore(pool))
		clips.Register(mux, clips.NewStatic(pool, os.Getenv("WINNOW_OBJECT_BASE_URL")))
	case pool != nil:
		upload.Register(mux, store)
		verify.Register(mux, verify.NewStore(pool)) // config and alerts need Postgres
		s3, bucket, _, err := s3env.FromEnv()
		if err != nil {
			slog.Error("s3", "err", err)
			os.Exit(1)
		}
		api := clips.New(pool, s3, bucket) // the dashboard's read API
		if api.PresignWith, err = s3env.PublicFromEnv(); err != nil {
			slog.Error("s3 public endpoint", "err", err)
			os.Exit(1)
		}
		clips.Register(mux, api)
	default:
		upload.Register(mux, store)
	}
	// Handlers' contexts end when shutdown starts, so open alert streams don't hold it up.
	base, cancelBase := context.WithCancel(context.Background())
	srv := &http.Server{
		Addr:              addr,
		Handler:           httpapi.CORS(strings.Split(os.Getenv("WINNOW_CORS_ORIGINS"), ","), mux),
		ReadHeaderTimeout: 10 * time.Second,
		BaseContext:       func(net.Listener) context.Context { return base },
	}
	srv.RegisterOnShutdown(cancelBase)

	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	go func() {
		slog.Info("ingest listening", "addr", addr, "store", where, "version", httpapi.CurrentVersion())
		if err := srv.ListenAndServe(); err != nil && !errors.Is(err, http.ErrServerClosed) {
			slog.Error("server failed", "err", err)
			os.Exit(1)
		}
	}()

	<-ctx.Done()
	shutdownCtx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	if err := srv.Shutdown(shutdownCtx); err != nil {
		slog.Error("shutdown failed", "err", err)
	}
}

// openBackend picks the upload store from the environment (docs/INGEST.md):
//
//	WINNOW_DATABASE_URL set: S3 + Postgres. WINNOW_S3_ENDPOINT (host:port), WINNOW_S3_ACCESS_KEY,
//	  WINNOW_S3_SECRET_KEY, WINNOW_S3_BUCKET (default winnow-clips), WINNOW_S3_SECURE (1 = https),
//	  WINNOW_S3_REGION (R2: auto).
//	  With WINNOW_OBJECT_BASE_URL set and no WINNOW_S3_ENDPOINT: read-only (docs/RELEASE.md section 2).
//	  No upload store; clip videos and detections redirect to the base URL + object key.
//	otherwise: the local filesystem in WINNOW_INGEST_DATA (default data/), for tests and quick runs.
func openBackend(ctx context.Context) (upload.Backend, *pgxpool.Pool, string, error) {
	dbURL := os.Getenv("WINNOW_DATABASE_URL")
	if dbURL == "" {
		dir := os.Getenv("WINNOW_INGEST_DATA")
		if dir == "" {
			dir = "data"
		}
		s, err := upload.NewStore(dir)
		return s, nil, "fs:" + dir, err
	}
	pool, err := db.Open(ctx, dbURL)
	if err != nil {
		return nil, nil, "", err
	}
	if base := os.Getenv("WINNOW_OBJECT_BASE_URL"); base != "" {
		if os.Getenv("WINNOW_S3_ENDPOINT") != "" {
			pool.Close()
			return nil, nil, "", errors.New("set WINNOW_S3_ENDPOINT or WINNOW_OBJECT_BASE_URL, not both")
		}
		if !strings.HasSuffix(base, "/") {
			pool.Close()
			return nil, nil, "", errors.New("WINNOW_OBJECT_BASE_URL must end in /")
		}
		return nil, pool, "read-only: postgres + objects at " + base, nil
	}
	s3, bucket, endpoint, err := s3env.FromEnv()
	if err != nil {
		return nil, nil, "", err
	}
	c, err := upload.NewCloud(ctx, pool, s3, bucket)
	return c, pool, "s3:" + endpoint + "/" + bucket + " + postgres", err
}

// crashHook parses WINNOW_INGEST_CRASH, "stage:probability,..." (stages "chunk_put", "final_put"),
// and returns a store hook that SIGKILLs this process at a stage with that probability. It lets the
// S10 gate kill the service inside the windows a random kill almost never hits. Tests only.
func crashHook(spec string) (func(string) error, error) {
	p := map[string]float64{}
	for _, part := range strings.Split(spec, ",") {
		stage, prob, ok := strings.Cut(part, ":")
		v, err := strconv.ParseFloat(prob, 64)
		if !ok || err != nil || v < 0 || v > 1 || (stage != "chunk_put" && stage != "final_put") {
			return nil, fmt.Errorf("bad entry %q", part)
		}
		p[stage] = v
	}
	return func(stage string) error {
		if rand.Float64() < p[stage] {
			slog.Warn("crash hook", "stage", stage)
			syscall.Kill(os.Getpid(), syscall.SIGKILL)
			select {} // the signal is on its way; never return
		}
		return nil
	}, nil
}
