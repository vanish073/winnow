package main

import (
	"strings"
	"testing"
)

func TestParseLogKeepsTheVideoLineFirstThenEveryDetLine(t *testing.T) {
	log := strings.Join([]string{
		`{"type":"video","width":1280,"height":720,"fps":30,"names":["car"]}`,
		`{"type":"config","version":1,"clip_threshold":0.39}`,
		`{"type":"det","t":0,"boxes":[],"tracks":[],"risk":0.1}`,
		`{"type":"event","t_start":0.2,"t_end":0.4}`,
		`{"type":"det","t":0.2,"boxes":[],"tracks":[],"risk":0.7}`,
	}, "\n")
	rr, err := parseLog(strings.NewReader(log))
	if err != nil {
		t.Fatal(err)
	}
	if rr.frames != 2 || rr.score != 0.7 || len(rr.events) != 1 {
		t.Fatalf("frames %d score %v events %d", rr.frames, rr.score, len(rr.events))
	}
	lines := strings.Split(strings.TrimSpace(string(rr.dets)), "\n")
	if len(lines) != 3 || !strings.Contains(lines[0], `"video"`) || !strings.Contains(lines[2], `"t":0.2`) {
		t.Fatalf("dets %q", lines)
	}
}

func TestParseLogRefusesADetLineWithoutRisk(t *testing.T) {
	if _, err := parseLog(strings.NewReader(`{"type":"det","t":0}`)); err == nil {
		t.Fatal("accepted")
	}
}
