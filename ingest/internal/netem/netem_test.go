package netem

import (
	"io"
	"net"
	"strings"
	"testing"
	"time"
)

func mustTrace(t *testing.T, csv string) *Trace {
	t.Helper()
	tr, err := parseTrace(strings.NewReader(csv))
	if err != nil {
		t.Fatal(err)
	}
	return tr
}

func TestTraceLookupWrapsAround(t *testing.T) {
	tr := mustTrace(t, "t_s,kbps\n0,100\n1,0\n2,300\n")
	if tr.End != 3 {
		t.Fatalf("end = %v", tr.End)
	}
	for _, c := range []struct{ t, want float64 }{{0, 100}, {0.99, 100}, {1, 0}, {2.5, 300}, {3, 100}, {4.2, 0}} {
		if got := tr.At(c.t); got != c.want {
			t.Errorf("At(%v) = %v, want %v", c.t, got, c.want)
		}
	}
}

func TestTraceRejectsBadInput(t *testing.T) {
	for _, csv := range []string{"t_s,kbps\n0,1\n", "t_s,kbps\n1,1\n2,1\n", "t_s,kbps\n0,1\n0,2\n", "t_s,kbps\n0,-1\n1,1\n", "t_s,kbps\n0 1\n1,1\n"} {
		if _, err := parseTrace(strings.NewReader(csv)); err == nil {
			t.Errorf("accepted %q", csv)
		}
	}
}

// sink counts bytes received by a fake upstream.
func sink(t *testing.T) (string, chan int64) {
	t.Helper()
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { l.Close() })
	got := make(chan int64, 16)
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				return
			}
			go func() {
				n, _ := io.Copy(io.Discard, c)
				got <- n
				c.Close()
			}()
		}
	}()
	return l.Addr().String(), got
}

func startProxy(t *testing.T, p *Proxy) string {
	t.Helper()
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { l.Close() })
	go p.Serve(l)
	return l.Addr().String()
}

func TestUplinkPassesAtTheTraceRate(t *testing.T) {
	up, got := sink(t)
	// 800 kbps = 100 kB/s in trace time, at 2x speed = 200 kB/s.
	p := &Proxy{Upstream: up, Trace: mustTrace(t, "t_s,kbps\n0,800\n1,800\n"), Speed: 2}
	addr := startProxy(t, p)
	c, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatal(err)
	}
	payload := make([]byte, 100_000)
	start := time.Now()
	if _, err := c.Write(payload); err != nil {
		t.Fatal(err)
	}
	c.(*net.TCPConn).CloseWrite()
	n := <-got
	el := time.Since(start).Seconds()
	c.Close()
	if n != int64(len(payload)) {
		t.Fatalf("upstream got %d bytes", n)
	}
	// 100 kB at 200 kB/s = 0.5 s; allow scheduling slack.
	if el < 0.4 || el > 0.9 {
		t.Fatalf("took %.2f s, want about 0.5 s", el)
	}
}

func TestDeadZoneCutsAndRefusesConnections(t *testing.T) {
	up, got := sink(t)
	// Up for 0.2 s, then dead for 10 s (trace time, 1x speed); cut after 0.3 s of dead.
	p := &Proxy{Upstream: up, Trace: mustTrace(t, "t_s,kbps\n0,8000\n0.2,0\n10,8000\n"), Speed: 1,
		CutAfter: 300 * time.Millisecond}
	addr := startProxy(t, p)
	c, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatal(err)
	}
	go c.Write(make([]byte, 10_000_000)) // far more than 0.2 s at 1 MB/s
	select {
	case n := <-got:
		if n >= 10_000_000 {
			t.Fatalf("everything passed through a dead zone")
		}
	case <-time.After(3 * time.Second):
		t.Fatal("connection was not cut")
	}
	c.Close()
	// While dead, a new connection is accepted and closed at once.
	c2, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatal(err)
	}
	c2.SetReadDeadline(time.Now().Add(2 * time.Second))
	if _, err := c2.Read(make([]byte, 1)); err == nil {
		t.Fatal("read from a refused connection succeeded")
	}
	c2.Close()
	if _, cuts, refused := p.Stats(); cuts < 1 || refused < 1 {
		t.Fatalf("cuts %d refused %d", cuts, refused)
	}
}
