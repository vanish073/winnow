package main

import "testing"

func TestCrashHookParsesOnlyKnownStagesAndProbabilities(t *testing.T) {
	for _, bad := range []string{"x:0.5", "chunk_put", "chunk_put:2", "chunk_put:-0.1", "final_put:abc", "chunk_put:0.1,"} {
		if _, err := crashHook(bad); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
	h, err := crashHook("chunk_put:0,final_put:0")
	if err != nil {
		t.Fatal(err)
	}
	// Probability 0 never fires (a firing hook would kill the test process).
	for i := 0; i < 1000; i++ {
		if h("chunk_put") != nil || h("final_put") != nil || h("other") != nil {
			t.Fatal("hook returned an error")
		}
	}
}
