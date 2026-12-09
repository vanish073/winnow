// Command verifier checks uploaded clips again with a larger detector (docs/VERIFIER.md section 1).
//
//	verifier -edge winnow_edge -model verifier.onnx [-detect-fps 5] [-threads N] [-once]
//
// It claims jobs from Postgres, downloads each clip from S3, runs `winnow_edge replay` on it with
// the verifier model (the edge's own tracking and risk rules), and records the verdict, a confirmed
// alert or a hard example. WINNOW_DATABASE_URL and WINNOW_S3_* as for the ingest service. One JSON
// line per job on stdout.
package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"log/slog"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"strconv"
	"syscall"
	"time"

	"github.com/minio/minio-go/v7"

	"winnow/ingest/internal/db"
	"winnow/ingest/internal/s3env"
	"winnow/ingest/internal/verify"
)

type worker struct {
	edge, model, modelSHA, work string
	fps                         float64
	threads                     int
	s3                          *minio.Client
	bucket                      string
	store                       *verify.Store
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

// replayResult is what the verifier takes from the replay log.
type replayResult struct {
	frames int
	score  float64
	events []json.RawMessage
	dets   []byte // the video line, then the det lines: the verifier's detections per sampled frame
}

// parseLog reads a `winnow_edge replay` log: frame risks from det lines, and the risk events. (The
// replay's summary goes to stdout; run checks it.)
func parseLog(r io.Reader) (replayResult, error) {
	var out replayResult
	sc := bufio.NewScanner(r)
	sc.Buffer(make([]byte, 1<<20), 16<<20)
	for sc.Scan() {
		line := sc.Bytes()
		var head struct {
			Type string   `json:"type"`
			Risk *float64 `json:"risk"`
		}
		if err := json.Unmarshal(line, &head); err != nil {
			return out, fmt.Errorf("bad log line: %w", err)
		}
		switch head.Type {
		case "video": // frame size, frame rate and class names, for the dashboard's overlays
			out.dets = append(append(out.dets, line...), '\n')
		case "det":
			if head.Risk == nil {
				return out, errors.New("det line without risk")
			}
			out.frames++
			out.score = max(out.score, *head.Risk)
			out.dets = append(append(out.dets, line...), '\n')
		case "event":
			out.events = append(out.events, json.RawMessage(append([]byte(nil), line...)))
		}
	}
	if err := sc.Err(); err != nil {
		return out, err
	}
	if out.frames == 0 {
		return out, errors.New("replay detected no frames")
	}
	return out, nil
}

func (w *worker) run(ctx context.Context, j *verify.Job) (string, verify.Result, error) {
	t0 := time.Now()
	clip := filepath.Join(w.work, j.ClipID+".mp4")
	logPath := filepath.Join(w.work, j.ClipID+".jsonl")
	defer os.Remove(clip)
	defer os.Remove(logPath)
	if err := w.s3.FGetObject(ctx, w.bucket, j.ObjectKey, clip, minio.GetObjectOptions{}); err != nil {
		return "", verify.Result{}, fmt.Errorf("download %s: %w", j.ObjectKey, err)
	}
	args := []string{"replay", "--video", clip, "--model", w.model, "--speed", "0",
		"--detect-fps", strconv.FormatFloat(w.fps, 'f', -1, 64), "--log", logPath}
	if w.threads > 0 {
		args = append(args, "--threads", strconv.Itoa(w.threads))
	}
	cmd := exec.CommandContext(ctx, w.edge, args...)
	cmd.Env = append(os.Environ(), "ORT_DISABLE_TELEMETRY=1")
	var stdout, stderr bytes.Buffer
	cmd.Stdout, cmd.Stderr = &stdout, &stderr
	if err := cmd.Run(); err != nil {
		return "", verify.Result{}, fmt.Errorf("replay: %w: %s", err, bytes.TrimSpace(stderr.Bytes()))
	}
	var summary struct {
		Type           string `json:"type"`
		FramesDetected int    `json:"frames_detected"`
	}
	if json.Unmarshal(stdout.Bytes(), &summary) != nil || summary.Type != "summary" {
		return "", verify.Result{}, fmt.Errorf("replay printed no summary: %q", stdout.String())
	}
	f, err := os.Open(logPath)
	if err != nil {
		return "", verify.Result{}, err
	}
	rr, err := parseLog(f)
	f.Close()
	if err != nil {
		return "", verify.Result{}, err
	}
	if rr.frames != summary.FramesDetected {
		return "", verify.Result{}, fmt.Errorf("log has %d frames, summary %d", rr.frames, summary.FramesDetected)
	}
	events, _ := json.Marshal(rr.events)
	if rr.events == nil {
		events = []byte("[]")
	}
	res := verify.Result{ModelSHA256: w.modelSHA, DetectFPS: w.fps, Frames: rr.frames, Score: rr.score, Events: events}
	verdict, hard := verify.Verdict(rr.score, j.Threshold, j.Button)
	// Every clip's detections, for the dashboard's overlays (docs/DASHBOARD.md 3).
	res.DetsKey = "dets/" + j.ClipID + ".jsonl"
	if _, err := w.s3.PutObject(ctx, w.bucket, res.DetsKey, bytes.NewReader(rr.dets), int64(len(rr.dets)),
		minio.PutObjectOptions{ContentType: "application/x-ndjson"}); err != nil {
		return "", res, fmt.Errorf("put dets: %w", err)
	}
	if hard != "" {
		res.LabelsKey = "hard/" + j.ClipID + ".jsonl"
		if _, err := w.s3.PutObject(ctx, w.bucket, res.LabelsKey, bytes.NewReader(rr.dets), int64(len(rr.dets)),
			minio.PutObjectOptions{ContentType: "application/x-ndjson"}); err != nil {
			return "", res, fmt.Errorf("put labels: %w", err)
		}
	}
	res.RunMs = int(time.Since(t0).Milliseconds())
	return verdict, res, nil
}

func main() {
	edge := flag.String("edge", "winnow_edge", "winnow_edge binary")
	model := flag.String("model", "", "verifier ONNX model")
	fps := flag.Float64("detect-fps", 5, "frames per second to detect (the edge's rate)")
	threads := flag.Int("threads", 0, "detector threads (0 = winnow_edge default)")
	lease := flag.Duration("lease", 10*time.Minute, "job lease")
	poll := flag.Duration("poll", time.Second, "wait between empty polls")
	once := flag.Bool("once", false, "exit when no job is waiting")
	work := flag.String("work", os.TempDir(), "scratch directory for clips and logs")
	flag.Parse()
	if *model == "" {
		fmt.Fprintln(os.Stderr, "verifier: -model is required")
		os.Exit(2)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	sha, err := fileSHA256(*model)
	if err != nil {
		slog.Error("model", "err", err)
		os.Exit(1)
	}
	pool, err := db.Open(ctx, os.Getenv("WINNOW_DATABASE_URL"))
	if err != nil {
		slog.Error("database", "err", err)
		os.Exit(1)
	}
	s3, bucket, _, err := s3env.FromEnv()
	if err != nil {
		slog.Error("s3", "err", err)
		os.Exit(1)
	}
	w := &worker{edge: *edge, model: *model, modelSHA: sha, work: *work, fps: *fps, threads: *threads,
		s3: s3, bucket: bucket, store: verify.NewStore(pool)}
	slog.Info("verifier started", "model", *model, "sha256", sha[:12], "detect_fps", *fps)
	enc := json.NewEncoder(os.Stdout)
	for ctx.Err() == nil {
		j, err := w.store.Claim(ctx, *lease)
		if err != nil {
			slog.Error("claim", "err", err)
			time.Sleep(*poll)
			continue
		}
		if j == nil {
			if *once {
				return
			}
			select {
			case <-ctx.Done():
			case <-time.After(*poll):
			}
			continue
		}
		started := time.Now()
		verdict, res, err := w.run(ctx, j)
		if err == nil {
			verdict, err = w.store.Complete(ctx, j, res)
		}
		if err != nil {
			if ctx.Err() != nil {
				return // stopping: the lease runs out and the job is taken again
			}
			slog.Error("verify", "clip", j.ClipID, "attempt", j.Attempts, "err", err)
			if ferr := w.store.Fail(context.Background(), j, err); ferr != nil {
				slog.Error("record failure", "clip", j.ClipID, "err", ferr)
			}
			continue
		}
		enc.Encode(map[string]any{"clip": j.ClipID, "verdict": verdict, "score": res.Score, "threshold": j.Threshold,
			"config": j.ConfigVersion, "frames": res.Frames, "run_ms": res.RunMs, "attempt": j.Attempts,
			"started": started.UTC().Format(time.RFC3339Nano), "done": time.Now().UTC().Format(time.RFC3339Nano)})
	}
}
