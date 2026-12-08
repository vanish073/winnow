// Package netem replays a network trace on TCP connections (docs/UPLOAD.md section 3).
//
// A Proxy forwards connections to an upstream server. Bytes from client to server (the uplink) pass
// at the trace's rate, shared by all connections like one radio link; replies pass unshaped. While
// the trace is at zero (a dead zone) nothing passes, and once a dead zone has lasted CutAfter,
// open connections are closed and new ones refused until the link is back.
package netem

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"net"
	"os"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

// Trace is a piecewise-constant uplink rate: Kbps[i] holds from T[i] to T[i+1] (seconds). After the
// last point the trace starts again from the beginning.
type Trace struct {
	T    []float64
	Kbps []float64
	End  float64 // length of one pass
}

// ReadTrace reads a CSV with a header and columns t_s,kbps (eval/winnow_eval/nettrace.py writes it).
func ReadTrace(path string) (*Trace, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	return parseTrace(f)
}

func parseTrace(r io.Reader) (*Trace, error) {
	sc := bufio.NewScanner(r)
	tr := &Trace{}
	line := 0
	for sc.Scan() {
		line++
		text := strings.TrimSpace(sc.Text())
		if line == 1 || text == "" {
			continue
		}
		a, b, ok := strings.Cut(text, ",")
		if !ok {
			return nil, fmt.Errorf("line %d: want t_s,kbps", line)
		}
		t, err1 := strconv.ParseFloat(a, 64)
		k, err2 := strconv.ParseFloat(b, 64)
		if err1 != nil || err2 != nil || k < 0 {
			return nil, fmt.Errorf("line %d: bad numbers", line)
		}
		if n := len(tr.T); n > 0 && t <= tr.T[n-1] {
			return nil, fmt.Errorf("line %d: times must increase", line)
		}
		tr.T = append(tr.T, t)
		tr.Kbps = append(tr.Kbps, k)
	}
	if err := sc.Err(); err != nil {
		return nil, err
	}
	if len(tr.T) < 2 || tr.T[0] != 0 {
		return nil, errors.New("trace needs at least two points, the first at t = 0")
	}
	n := len(tr.T)
	tr.End = tr.T[n-1] + (tr.T[n-1] - tr.T[n-2]) // the last point lasts one step
	return tr, nil
}

// At returns the rate at trace time t (wrapping around).
func (tr *Trace) At(t float64) float64 {
	for t >= tr.End {
		t -= tr.End
	}
	i := sort.SearchFloat64s(tr.T, t)
	if i == len(tr.T) || tr.T[i] > t {
		i--
	}
	return tr.Kbps[i]
}

// Proxy replays a trace between clients and Upstream.
type Proxy struct {
	Upstream string
	Trace    *Trace
	Speed    float64       // trace seconds per real second; rates scale with it
	CutAfter time.Duration // in trace time; 0 = never cut
	Tick     time.Duration // token refill period (real time)

	start time.Time
	mu    sync.Mutex
	cond  *sync.Cond
	avail float64               // bytes that may pass now
	dead  bool                  // in a dead zone longer than CutAfter
	conns map[net.Conn]net.Conn // client side -> upstream side

	passed, cuts, refused int64
}

// Stats returns bytes passed upstream, connections cut in dead zones and connections refused.
func (p *Proxy) Stats() (passed, cuts, refused int64) {
	p.mu.Lock()
	defer p.mu.Unlock()
	return p.passed, p.cuts, p.refused
}

// TraceTime is the current trace time.
func (p *Proxy) TraceTime() float64 { return time.Since(p.start).Seconds() * p.Speed }

// Serve accepts on l until it is closed.
func (p *Proxy) Serve(l net.Listener) error {
	if p.Speed <= 0 {
		p.Speed = 1
	}
	if p.Tick <= 0 {
		p.Tick = 10 * time.Millisecond
	}
	p.start = time.Now()
	p.cond = sync.NewCond(&p.mu)
	p.conns = map[net.Conn]net.Conn{}
	done := make(chan struct{})
	defer close(done)
	go p.refill(done)
	for {
		c, err := l.Accept()
		if err != nil {
			return err
		}
		p.mu.Lock()
		dead := p.dead
		if dead {
			p.refused++
		}
		p.mu.Unlock()
		if dead {
			c.Close()
			continue
		}
		go p.handle(c)
	}
}

func (p *Proxy) refill(done <-chan struct{}) {
	tk := time.NewTicker(p.Tick)
	defer tk.Stop()
	last := time.Now()
	var deadSince float64 = -1
	for {
		select {
		case <-done:
			return
		case now := <-tk.C:
			dt := now.Sub(last).Seconds()
			last = now
			t := p.TraceTime()
			kbps := p.Trace.At(t)
			p.mu.Lock()
			// At most one tick of bytes may wait, so an idle link can't save up a burst.
			p.avail = min(p.avail+kbps*1000/8*dt*p.Speed, kbps*1000/8*p.Tick.Seconds()*p.Speed)
			if kbps > 0 {
				deadSince = -1
				p.dead = false
			} else if deadSince < 0 {
				deadSince = t
			}
			if p.CutAfter > 0 && deadSince >= 0 && t-deadSince >= p.CutAfter.Seconds() && !p.dead {
				p.dead = true
				for c, up := range p.conns {
					c.Close()
					up.Close()
					delete(p.conns, c)
					p.cuts++
				}
			}
			p.cond.Broadcast()
			p.mu.Unlock()
		}
	}
}

// take blocks until n > 0 bytes (at most max) may pass; 0 if the connection was cut meanwhile.
func (p *Proxy) take(c net.Conn, max int) int {
	p.mu.Lock()
	defer p.mu.Unlock()
	for p.avail < 1 {
		if _, open := p.conns[c]; !open {
			return 0
		}
		p.cond.Wait()
	}
	if _, open := p.conns[c]; !open {
		return 0
	}
	n := min(max, int(p.avail))
	p.avail -= float64(n)
	p.passed += int64(n)
	return n
}

func (p *Proxy) handle(c net.Conn) {
	up, err := net.Dial("tcp", p.Upstream)
	if err != nil {
		slog.Error("netem: dial upstream", "err", err)
		c.Close()
		return
	}
	p.mu.Lock()
	p.conns[c] = up
	p.mu.Unlock()
	closeBoth := func() {
		p.mu.Lock()
		delete(p.conns, c)
		p.cond.Broadcast()
		p.mu.Unlock()
		c.Close()
		up.Close()
	}
	go func() { // replies: unshaped
		io.Copy(c, up)
		closeBoth()
	}()
	// Small reads and a small receive buffer: bytes the client wrote stay on its side until the link
	// can carry them, as on a radio link, so a client that dies mid-request really cuts the request.
	if tc, ok := c.(*net.TCPConn); ok {
		tc.SetReadBuffer(16 << 10)
	}
	buf := make([]byte, 4<<10)
	for {
		n, err := c.Read(buf)
		for off := 0; off < n; {
			k := p.take(c, n-off)
			if k == 0 {
				closeBoth()
				return
			}
			if _, werr := up.Write(buf[off : off+k]); werr != nil {
				closeBoth()
				return
			}
			off += k
		}
		if err != nil {
			closeBoth()
			return
		}
	}
}
