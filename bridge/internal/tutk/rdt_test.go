package tutk

import (
	"encoding/binary"
	"net"
	"testing"
	"time"
)

// rdtTestConn is a Conn on a TUTK 16 session whose peer is a local socket
// standing in for the camera.
func rdtTestConn(t *testing.T) (*Conn, *net.UDPConn) {
	t.Helper()
	camera, err := net.ListenUDP("udp", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	local, err := net.ListenUDP("udp", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	c := &Conn{UDPConn: local, addr: camera.LocalAddr().(*net.UDPAddr), ver: []byte{18}}
	c.session = NewSession16(c, make([]byte, 8))
	t.Cleanup(func() { _ = camera.Close(); _ = local.Close() })
	return c, camera
}

// rdtPacket builds an RDT packet as the camera sends it.
func rdtPacket(typ, seq, id byte, payload []byte) []byte {
	p := make([]byte, rdtHeader+len(payload))
	copy(p, rdtMagic)
	p[4], p[5] = typ, 5
	binary.LittleEndian.PutUint16(p[6:], uint16(len(payload)))
	p[16], p[17] = seq, id
	copy(p[rdtHeader:], payload)
	return p
}

// sent reads the RDT packets the client wrote, keyed by type.
func sent(t *testing.T, camera *net.UDPConn, n int) [][]byte {
	t.Helper()
	var out [][]byte
	buf := make([]byte, 2048)
	_ = camera.SetReadDeadline(time.Now().Add(2 * time.Second))
	for len(out) < n {
		m, _, err := camera.ReadFromUDP(buf)
		if err != nil {
			t.Fatalf("after %d packets: %v", len(out), err)
		}
		msg := ReverseTransCodePartial(nil, buf[:m]) // as the camera decodes it
		if len(msg) < msgHhrSize+rdtHeader || msg[14] != 2 {
			t.Fatalf("not an rdt message on channel 2: %x", msg)
		}
		out = append(out, append([]byte(nil), msg[msgHhrSize:]...))
	}
	return out
}

func TestRDTAnswersPingsAndAddressesTheCamera(t *testing.T) {
	c, camera := rdtTestConn(t)
	r := &RDT{conn: c, ch: 2, self: 9, acks: make(chan byte, 4), pongs: make(chan struct{}, 4),
		chunks: make(chan []byte, 8), pending: map[byte][]byte{}, done: make(chan struct{}), closed: make(chan struct{}, 1)}

	r.onPacket(rdtPacket(rdtPing, 0, 5, nil)) // the camera's ping, its id 5
	got := sent(t, camera, 1)[0]
	if got[4] != rdtPong || got[17] != 5 {
		t.Fatalf("ping answered with %x, want a 0x41 to id 5", got)
	}
	if r.peer.Load() != 5 {
		t.Fatalf("peer id %d, want 5", r.peer.Load())
	}
}

func TestRDTDeliversDataInOrderAndAcksEachPacket(t *testing.T) {
	c, camera := rdtTestConn(t)
	r := &RDT{conn: c, ch: 2, self: 1, acks: make(chan byte, 4), pongs: make(chan struct{}, 4),
		chunks: make(chan []byte, 8), pending: map[byte][]byte{}, done: make(chan struct{}), closed: make(chan struct{}, 1)}
	r.peer.Store(3)

	r.onPacket(rdtPacket(rdtData, 1, 1, []byte("world")))
	r.onPacket(rdtPacket(rdtData, 0, 1, []byte("hello ")))
	r.onPacket(rdtPacket(rdtData, 0, 1, []byte("hello "))) // a resend

	acks := sent(t, camera, 3)
	for i, want := range []byte{1, 0, 0} {
		if acks[i][4] != rdtAck || acks[i][16] != want || acks[i][17] != 3 {
			t.Fatalf("ack %d = %x, want seq %d to id 3", i, acks[i][:20], want)
		}
	}
	var text string
	for i := 0; i < 2; i++ {
		b, err := r.Read(time.Second)
		if err != nil {
			t.Fatal(err)
		}
		text += string(b)
	}
	if text != "hello world" {
		t.Fatalf("read %q", text)
	}
	select {
	case b := <-r.chunks:
		t.Fatalf("the resend was delivered again: %q", b)
	default:
	}
}
