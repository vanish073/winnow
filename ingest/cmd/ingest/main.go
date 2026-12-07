// Command ingest receives chunked, resumable clip uploads from vehicles.
package main

import (
	"context"
	"errors"
	"log/slog"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"winnow/ingest/internal/httpapi"
	"winnow/ingest/internal/upload"
)

func main() {
	addr := os.Getenv("WINNOW_INGEST_ADDR")
	if addr == "" {
		addr = ":8080"
	}
	// Uploads are stored on the local filesystem until S10 moves them to S3 and Postgres.
	dataDir := os.Getenv("WINNOW_INGEST_DATA")
	if dataDir == "" {
		dataDir = "data"
	}
	store, err := upload.NewStore(dataDir)
	if err != nil {
		slog.Error("open store", "dir", dataDir, "err", err)
		os.Exit(1)
	}
	mux := httpapi.NewMux()
	upload.Register(mux, store)
	srv := &http.Server{
		Addr:              addr,
		Handler:           mux,
		ReadHeaderTimeout: 10 * time.Second,
	}

	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()

	go func() {
		slog.Info("ingest listening", "addr", addr, "data", dataDir, "version", httpapi.Version)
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
