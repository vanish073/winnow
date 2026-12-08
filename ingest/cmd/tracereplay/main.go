// Command tracereplay replays a network trace between an upload client and a server.
//
//	tracereplay -listen 127.0.0.1:9090 -upstream 127.0.0.1:8080 -trace trace.csv [-speed 1] [-cut-after 5s]
//
// The trace is a CSV t_s,kbps (eval/winnow_eval/nettrace.py). See internal/netem and docs/UPLOAD.md.
package main

import (
	"context"
	"flag"
	"log/slog"
	"net"
	"os"
	"os/signal"
	"syscall"
	"time"

	"winnow/ingest/internal/netem"
)

func main() {
	listen := flag.String("listen", "127.0.0.1:9090", "address for clients")
	upstream := flag.String("upstream", "127.0.0.1:8080", "server address")
	tracePath := flag.String("trace", "", "trace CSV (t_s,kbps)")
	speed := flag.Float64("speed", 1, "trace seconds per real second; rates scale with it")
	cutAfter := flag.Duration("cut-after", 5*time.Second, "cut connections after this long in a dead zone (trace time; 0 = never)")
	flag.Parse()
	if *tracePath == "" {
		slog.Error("-trace is required")
		os.Exit(2)
	}
	tr, err := netem.ReadTrace(*tracePath)
	if err != nil {
		slog.Error("read trace", "err", err)
		os.Exit(1)
	}
	l, err := net.Listen("tcp", *listen)
	if err != nil {
		slog.Error("listen", "err", err)
		os.Exit(1)
	}
	p := &netem.Proxy{Upstream: *upstream, Trace: tr, Speed: *speed, CutAfter: *cutAfter}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	go func() {
		<-ctx.Done()
		l.Close()
	}()
	slog.Info("tracereplay", "listen", *listen, "upstream", *upstream, "trace_s", tr.End, "speed", *speed)
	err = p.Serve(l)
	passed, cuts, refused := p.Stats()
	slog.Info("tracereplay stopped", "bytes_passed", passed, "cuts", cuts, "refused", refused, "trace_t", p.TraceTime())
	if ctx.Err() == nil && err != nil {
		slog.Error("serve", "err", err)
		os.Exit(1)
	}
}
