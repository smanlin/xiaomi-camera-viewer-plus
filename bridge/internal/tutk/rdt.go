package tutk

import (
	"encoding/binary"
	"errors"
	"fmt"
	"sync"
	"sync/atomic"
	"time"
)

// RDT is a minimal client for TUTK's reliable data transport, the channel a
// legacy (pre-MISS) Xiaomi camera answers SD index requests on. Not part of
// go2rtc: written for this bridge from a trace of Mi Home reading a
// mijia.camera.v1 (firmware 3.5.8_0188) and from libRDTAPIs.so.
//
// Every RDT packet rides in an IOTC session message on the RDT channel and
// starts with a 20-byte header:
//
//	0   5a97c2f1  magic
//	4   type      0x01 ping, 0x41 keepalive, 0x02 data, 0x46 ack
//	5   05        version
//	6   length    of the data after the header, little-endian
//	8   zero
//	16  seq       of a data packet, and of the data an ack is for
//	17  id        the sender's link id in a ping, the receiver's in the rest
//
// The camera is asked to open the channel with IOCtrl 0x200 {"channel":N}.
// Each side then pings with its own link id about once a second, and the
// other answers with 0x41 addressed to that id. The camera picks a new id for
// every link (2, 3, 5 were seen), so data and acks are addressed to the id
// its pings carry. Data is acknowledged packet by packet. Congestion control and the selective acks
// of the real library (type 0x45) are not needed on a LAN and not used.
type RDT struct {
	conn *Conn
	ch   byte
	self byte // this end's link id

	writeMu  sync.Mutex
	iotcSeq  uint16
	dataSeq  byte
	peer     atomic.Uint32 // the camera's link id, once its ping arrives
	acks     chan byte
	pongs    chan struct{}
	chunks   chan []byte
	recvNext byte
	pending  map[byte][]byte
	done     chan struct{}
	once     sync.Once
	closed   chan struct{} // the camera answered our close
}

const (
	rdtMagic     = "\x5a\x97\xc2\xf1"
	rdtHeader    = 20
	rdtPing  = 0x01
	rdtData  = 0x02
	rdtClose = 0x04
	rdtPong  = 0x41
	rdtAck   = 0x46
)

// rdtLinks numbers this end's links. Mi Home counts its own the same way, 1
// to 253 and round again, and the camera does not answer a second request on
// a link, so every request gets a link of its own.
var rdtLinks atomic.Uint32

// ErrRDTClosed is returned once the RDT channel or its connection has gone.
var ErrRDTClosed = errors.New("tutk: rdt closed")

// OpenRDT starts RDT on channel ch, which the camera must already have been
// asked to open (IOCtrl 0x200). Only TUTK 16/18 sessions are supported.
func (c *Conn) OpenRDT(ch byte) (*RDT, error) {
	if _, ok := c.session.(*Session16); !ok {
		return nil, fmt.Errorf("tutk: rdt is not supported on TUTK %d", c.ver[0])
	}
	r := &RDT{
		conn:    c,
		ch:      ch,
		self:    byte(rdtLinks.Add(1)%253 + 1),
		acks:    make(chan byte, 16),
		pongs:   make(chan struct{}, 4),
		chunks:  make(chan []byte, 256),
		pending: map[byte][]byte{},
		done:    make(chan struct{}),
		closed:  make(chan struct{}, 1),
	}
	c.rdt.Store(r)

	for try := 0; ; try++ {
		if err := r.send(rdtPing, 0, r.self, nil); err != nil {
			r.Close()
			return nil, err
		}
		select {
		case <-r.pongs:
			if r.peer.Load() == 0 {
				continue // answered, but the camera's own ping has not come yet
			}
			go r.keepalive()
			return r, nil
		case <-time.After(500 * time.Millisecond):
			if try == 5 {
				r.Close()
				return nil, errors.New("tutk: the camera did not answer on the rdt channel")
			}
		}
	}
}

// Write sends one message, resending until the camera acknowledges it.
func (r *RDT) Write(payload []byte) error {
	r.writeMu.Lock()
	r.dataSeq++
	seq := r.dataSeq
	r.writeMu.Unlock()

	for try := 0; try < 6; try++ {
		if err := r.send(rdtData, seq, byte(r.peer.Load()), payload); err != nil {
			return err
		}
		deadline := time.After(700 * time.Millisecond)
	wait:
		for {
			select {
			case acked := <-r.acks:
				if acked == seq {
					return nil
				}
			case <-deadline:
				break wait
			case <-r.done:
				return ErrRDTClosed
			}
		}
	}
	return errors.New("tutk: the camera did not acknowledge an rdt message")
}

// Read returns the next piece of the camera's data, in order.
func (r *RDT) Read(timeout time.Duration) ([]byte, error) {
	select {
	case b := <-r.chunks:
		return b, nil
	case <-time.After(timeout):
		return nil, errors.New("tutk: rdt read timed out")
	case <-r.done:
		return nil, ErrRDTClosed
	}
}

// Close tells the camera the link is done, as RDT_Destroy does, and waits a
// little for the camera's close in return: a camera whose close goes
// unanswered keeps resending it and does not take a new link meanwhile.
func (r *RDT) Close() {
	r.once.Do(func() {
		if peer := r.peer.Load(); peer != 0 {
			_ = r.send(rdtClose, 0, byte(peer), nil)
			select {
			case <-r.closed:
			case <-time.After(1500 * time.Millisecond):
			}
		}
		close(r.done)
		r.conn.rdt.CompareAndSwap(r, nil)
	})
}

func (r *RDT) keepalive() {
	tick := time.NewTicker(time.Second)
	defer tick.Stop()
	for {
		select {
		case <-tick.C:
			if r.send(rdtPing, 0, r.self, nil) != nil {
				r.Close()
				return
			}
		case <-r.done:
			return
		}
	}
}

// send wraps one RDT packet in an IOTC session message on the RDT channel.
func (r *RDT) send(typ, seq, id byte, payload []byte) error {
	select {
	case <-r.done:
		return ErrRDTClosed
	default:
	}
	return r.write(typ, seq, id, payload)
}

// sendFinal sends even while the link is closing.
func (r *RDT) sendFinal(typ, id byte) error {
	return r.write(typ, 0, id, nil)
}

func (r *RDT) write(typ, seq, id byte, payload []byte) error {
	s16, ok := r.conn.session.(*Session16)
	if !ok {
		return ErrRDTClosed
	}

	r.writeMu.Lock()
	defer r.writeMu.Unlock()

	msg := s16.Msg(uint16(msgHhrSize + rdtHeader + len(payload)))
	binary.LittleEndian.PutUint16(msg[6:], r.iotcSeq)
	r.iotcSeq++
	msg[14] = r.ch

	pkt := msg[msgHhrSize:]
	copy(pkt, rdtMagic)
	pkt[4] = typ
	pkt[5] = 5
	binary.LittleEndian.PutUint16(pkt[6:], uint16(len(payload)))
	pkt[16] = seq
	pkt[17] = id
	copy(pkt[rdtHeader:], payload)

	_, err := r.conn.Write(msg)
	return err
}

// onPacket handles one RDT packet from the camera, on the connection's
// reader goroutine.
func (r *RDT) onPacket(pkt []byte) {
	if len(pkt) < rdtHeader || string(pkt[:4]) != rdtMagic {
		return
	}
	seq, id := pkt[16], pkt[17]
	switch pkt[4] {
	case rdtPing:
		// The camera's ping carries its link id: answer it, and address
		// everything else to it from now on.
		r.peer.Store(uint32(id))
		_ = r.send(rdtPong, 0, id, nil)
		select {
		case r.pongs <- struct{}{}:
		default:
		}
	case rdtPong:
		if id == r.self {
			select {
			case r.pongs <- struct{}{}:
			default:
			}
		}
	case rdtAck:
		select {
		case r.acks <- seq:
		default:
		}
	case rdtClose:
		// Answer the camera's close with ours, which is how libRDTAPIs ends a
		// link from either side.
		_ = r.sendFinal(rdtClose, id)
		select {
		case r.closed <- struct{}{}:
		default:
		}
	case rdtData:
		size := int(binary.LittleEndian.Uint16(pkt[6:]))
		if rdtHeader+size > len(pkt) {
			return
		}
		_ = r.send(rdtAck, seq, byte(r.peer.Load()), nil)
		// Ahead of what is expected is kept until the gap fills; behind it
		// is a resend of something already delivered, acknowledged again.
		if ahead := seq - r.recvNext; ahead >= 128 {
			return
		}
		r.pending[seq] = append([]byte(nil), pkt[rdtHeader:rdtHeader+size]...)
		for {
			b, ok := r.pending[r.recvNext]
			if !ok {
				break
			}
			delete(r.pending, r.recvNext)
			r.recvNext++
			select {
			case r.chunks <- b:
			case <-r.done:
				return
			}
		}
	}
}
