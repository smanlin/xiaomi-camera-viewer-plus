package stream

import (
	"encoding/binary"
	"errors"
	"fmt"
	"time"

	"github.com/spec8472/xiaomi-viewer/bridge/internal/crypto"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/tutk"
)

// Legacy (pre-MISS) cameras speak TUTK directly. This is the live-view subset
// of go2rtc's pkg/xiaomi/legacy, trimmed to the signed login and the JSON
// command set that chuangmi.camera.v2 uses, which mijia.camera.v1 on firmware
// 3.5.8_0188 was measured to accept: TUTK/18, SDK 3.0.1.50, H.264 1920x1080 at
// about 20 fps with the video partly encrypted, and 8 kHz PCMA audio.
//
// Only live video and audio are offered. A legacy session has no MISS client,
// so SD playback, pan and tilt and the raw MISS commands are refused at the API.

// ErrLegacyUnsupported is returned for a MISS feature asked of a legacy session.
var ErrLegacyUnsupported = errors.New("stream: not supported on a legacy (TUTK) camera")

// LegacyConfig describes one legacy session.
type LegacyConfig struct {
	Host    string
	UID     string
	Model   string
	Quality string
	Audio   bool

	DevicePublic  string
	ClientPublic  string
	ClientPrivate string
	Sign          string
}

const (
	legacyVideoStart    = 0x01ff
	legacyVideoStop     = 0x02ff
	legacyAudioStart    = 0x0300
	legacyStreamCtrlReq = 0x0320
)

// codecLegacyPCMA is the audio codec byte these cameras send instead of TUTK's
// own 0x8A; go2rtc calls it codecXiaobaiPCMA.
const codecLegacyPCMA = 0x01

// legacyAudioRate is fixed: the header carries no rate, and Mi Home's plugin
// declares 8 kHz for mijia.camera.v1.
const legacyAudioRate = 8000

// LegacySupported reports whether a model is known to stream over this path.
func LegacySupported(model string) bool {
	return model == "mijia.camera.v1"
}

// OpenLegacy connects to a pre-MISS camera over TUTK and starts live media.
func OpenLegacy(cfg LegacyConfig) (*Session, error) {
	key, err := crypto.CalcSharedKey(cfg.DevicePublic, cfg.ClientPrivate)
	if err != nil {
		return nil, fmt.Errorf("stream: legacy key: %w", err)
	}

	username := fmt.Sprintf(`{"public_key":"%s","sign":"%s","account":"admin"}`,
		cfg.ClientPublic, cfg.Sign)
	conn, err := tutk.Dial(cfg.Host, cfg.UID, username, "")
	if err != nil {
		return nil, fmt.Errorf("stream: tutk: %w", err)
	}

	if err = startLegacyMedia(conn, cfg.Quality, cfg.Audio); err != nil {
		_ = conn.Close()
		return nil, fmt.Errorf("stream: start media: %w", err)
	}

	s := &Session{
		legacy:     conn,
		legacyKey:  key,
		wantAudio:  cfg.Audio,
		quality:    cfg.Quality,
		frames:     make(chan *Frame, queueDepth),
		done:       make(chan struct{}),
		rdtFeed:    make(chan rdtMessage, feedDepth),
		replyFeed:  make(chan reply, feedDepth),
		Protocol:   conn.Protocol(),
		RemoteAddr: conn.RemoteAddr().String(),
	}

	go s.legacyReader()

	return s, nil
}

// startLegacyMedia sends the chuangmi.camera.v2 start sequence: audio, video,
// then the quality, which these cameras only take once video is running.
func startLegacyMedia(conn *tutk.Conn, quality string, audio bool) error {
	if audio {
		if err := conn.WriteCommand(legacyAudioStart, []byte(`{}`)); err != nil {
			return err
		}
	}
	if err := conn.WriteCommand(legacyVideoStart, []byte(`{}`)); err != nil {
		return err
	}
	body := fmt.Sprintf(`{"videoquality":%s}`, legacyQuality(quality))
	return conn.WriteCommand(legacyStreamCtrlReq, []byte(body))
}

// legacyQuality maps the viewer's quality names onto these cameras' profiles:
// 0 auto, 1 low (640x360), 3 high (1920x1080). A number is passed through.
func legacyQuality(quality string) string {
	switch quality {
	case "", "hd":
		return "3"
	case "sd":
		return "1"
	case "auto":
		return "0"
	}
	return quality
}

// IsLegacy reports whether the session is a pre-MISS TUTK session.
func (s *Session) IsLegacy() bool {
	return s.legacy != nil
}

func (s *Session) legacyReader() {
	defer s.end(nil)

	for {
		s.armDeadline()

		hdr, payload, err := s.legacy.ReadPacket()
		if err != nil {
			s.setErr(err)
			return
		}

		frame := legacyFrame(hdr, payload, s.legacyKey)
		if frame == nil {
			continue
		}
		if !s.enqueue(frame) {
			return
		}
	}
}

// legacyFrame turns one TUTK packet into a frame. The header is 24 bytes:
// codec at 0, a keyframe flag at 2, width and height at 8 and 10 (video), and
// a millisecond clock at 12, all little-endian.
func legacyFrame(hdr, payload, key []byte) *Frame {
	if len(hdr) < 16 {
		return nil
	}
	f := &Frame{PTS: int64(binary.LittleEndian.Uint32(hdr[12:16]))}

	switch codec := hdr[0]; codec {
	case tutk.CodecH264, tutk.CodecH265:
		data, err := decodeLegacyVideo(payload, key)
		if err != nil || len(data) == 0 {
			return nil
		}
		f.Kind, f.Data = KindVideo, data
		if codec == tutk.CodecH264 {
			f.Codec, f.Keyframe = CodecH264, isKeyframeH264(data)
		} else {
			f.Codec, f.Keyframe = CodecH265, isKeyframeH265(data)
		}
	case tutk.CodecPCMA, codecLegacyPCMA:
		data, err := crypto.Decode(payload, key)
		if err != nil || len(data) == 0 {
			return nil
		}
		f.Kind, f.Codec, f.SampleRate, f.Data = KindAudio, CodecPCMA, legacyAudioRate, data
	default:
		return nil
	}
	return f
}

// decodeLegacyVideo undoes the partial encryption of a legacy video frame:
// an 8-byte nonce, a flag, then the offset and length of the region in which
// 16 bytes are encrypted every 160. Taken from go2rtc's legacy.DecodeVideo,
// which uses it for the Aqara G2; mijia.camera.v1 sends the same layout.
func decodeLegacyVideo(data, key []byte) ([]byte, error) {
	if len(data) >= 4 && string(data[:4]) == "\x00\x00\x00\x01" {
		return data, nil
	}
	if len(data) < 9 {
		return nil, nil
	}
	if data[8] == 0 {
		return data, nil
	}
	if data[8] != 1 {
		return nil, fmt.Errorf("stream: unsupported legacy encryption %d", data[8])
	}
	if len(data) < 17 {
		return nil, nil
	}

	nonce8 := data[:8]
	i1 := uint64(binary.LittleEndian.Uint32(data[9:]))
	i2 := uint64(binary.LittleEndian.Uint32(data[13:]))
	data = data[17:]
	if i1+i2 > uint64(len(data)) {
		return nil, nil
	}
	src := data[i1 : i1+i2]

	for i := 32; i+16 < len(src); i += 160 {
		dst, err := crypto.DecodeNonce(src[i:i+16], nonce8, key)
		if err != nil {
			return nil, err
		}
		copy(src[i:], dst)
	}
	return data, nil
}

// closeLegacy stops the media flow and drops the connection.
func (s *Session) closeLegacy() {
	_ = s.legacy.WriteCommand(legacyVideoStop, []byte(`{}`))
	_ = s.legacy.Close()
}

// legacyDeadline is the time.Time setter the shared deadline code drives.
func (s *Session) legacyDeadline(t time.Time) {
	_ = s.legacy.SetDeadline(t)
}
