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
func rdtPacket(typ byte, seq uint32, tries, id byte, payload []byte) []byte {
	p := make([]byte, rdtHeader+len(payload))
	copy(p, rdtMagic)
	p[4], p[5] = typ, 5
	binary.LittleEndian.PutUint16(p[6:], uint16(len(payload)))
	binary.LittleEndian.PutUint32(p[8:], seq)
	p[16], p[17] = tries, id
	copy(p[rdtHeader:], payload)
	return p
}

// sent reads the RDT packets the client wrote.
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
	r := newRDT(c, 2, 9)

	r.onPacket(rdtPacket(rdtPing, 0, 0, 5, nil)) // the camera's ping, its id 5
	got := sent(t, camera, 1)[0]
	if got[4] != rdtPong || got[17] != 5 {
		t.Fatalf("ping answered with %x, want a 0x41 to id 5", got)
	}
	if r.peer.Load() != 5 {
		t.Fatalf("peer id %d, want 5", r.peer.Load())
	}
	if r.answered.Load() {
		t.Fatal("the link counted as ready before the camera answered a ping")
	}
	r.onPacket(rdtPacket(rdtPong, 0, 0, 9, nil))
	if !r.answered.Load() {
		t.Fatal("the camera's answer to our ping was not noted")
	}
}

// The camera's index reply measured on a v1 came as three packets, seq 0, 1
// and 2 at offset 8 with a try count of 0 at offset 16; each must be acked
// with its own seq or the camera resends it forever.
func TestRDTDeliversDataInOrderAndAcksEachPacket(t *testing.T) {
	c, camera := rdtTestConn(t)
	r := newRDT(c, 2, 1)
	r.peer.Store(3)

	r.onPacket(rdtPacket(rdtData, 1, 0, 1, []byte("big ")))
	r.onPacket(rdtPacket(rdtData, 0, 0, 1, []byte("hello ")))
	r.onPacket(rdtPacket(rdtData, 2, 0, 1, []byte("world")))
	r.onPacket(rdtPacket(rdtData, 0, 2, 1, []byte("hello "))) // a resend

	acks := sent(t, camera, 4)
	for i, want := range []struct {
		seq   uint32
		tries byte
	}{{1, 0}, {0, 0}, {2, 0}, {0, 2}} {
		a := acks[i]
		if a[4] != rdtAck || binary.LittleEndian.Uint32(a[8:]) != want.seq || a[16] != want.tries || a[17] != 3 {
			t.Fatalf("ack %d = %x, want seq %d try %d to id 3", i, a[:20], want.seq, want.tries)
		}
	}
	var text string
	for i := 0; i < 3; i++ {
		b, err := r.Read(time.Second)
		if err != nil {
			t.Fatal(err)
		}
		text += string(b)
	}
	if text != "hello big world" {
		t.Fatalf("read %q", text)
	}
	select {
	case b := <-r.chunks:
		t.Fatalf("the resend was delivered again: %q", b)
	default:
	}
}

// Each message gets the next seq, and a refused message is sent again with
// the same seq and a higher try count.
func TestRDTWriteNumbersMessagesAndRetriesRefusals(t *testing.T) {
	c, camera := rdtTestConn(t)
	r := newRDT(c, 2, 1)
	r.peer.Store(7)

	result := make(chan error, 1)
	go func() { result <- r.Write([]byte("first")) }()
	p := sent(t, camera, 1)[0]
	if p[4] != rdtData || binary.LittleEndian.Uint32(p[8:]) != 0 || p[16] != 1 || p[17] != 7 {
		t.Fatalf("first message %x, want data seq 0 try 1 to id 7", p[:20])
	}
	r.onPacket(rdtPacket(rdtRefused, 0, 1, 0, nil))
	p = sent(t, camera, 1)[0]
	if binary.LittleEndian.Uint32(p[8:]) != 0 || p[16] != 2 {
		t.Fatalf("after a refusal %x, want seq 0 try 2", p[:20])
	}
	r.onPacket(rdtPacket(rdtAck, 0, 2, 1, nil))
	if err := <-result; err != nil {
		t.Fatal(err)
	}

	go func() { result <- r.Write([]byte("second")) }()
	p = sent(t, camera, 1)[0]
	if binary.LittleEndian.Uint32(p[8:]) != 1 || p[16] != 1 {
		t.Fatalf("second message %x, want seq 1 try 1", p[:20])
	}
	r.onPacket(rdtPacket(rdtAck, 1, 1, 1, nil))
	if err := <-result; err != nil {
		t.Fatal(err)
	}
}
