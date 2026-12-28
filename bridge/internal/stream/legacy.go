package stream

import (
	"encoding/binary"
	"errors"
	"fmt"
	"time"

	"github.com/spec8472/xiaomi-viewer/bridge/internal/crypto"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/recordings"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/tutk"
)

// Legacy (pre-MISS) cameras speak TUTK directly. This is the live-view subset
// of go2rtc's pkg/xiaomi/legacy, trimmed to the signed login and the JSON
// command set that chuangmi.camera.v2 uses, which mijia.camera.v1 on firmware
// 3.5.8_0188 was measured to accept: TUTK/18, SDK 3.0.1.50, H.264 1920x1080 at
// about 20 fps with the video partly encrypted, and 8 kHz PCMA audio.
//
// Live video and audio are offered, and SD playback with the recording index
// read over TUTK RDT (see legacyRecordings). A legacy session has no MISS
// client, so pan and tilt and the raw MISS commands are refused at the API.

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
	legacyAudioStop     = 0x0301
	legacyStreamCtrlReq = 0x0320

	// SD playback: the MISS 0x10D request body, carried as a TUTK IOCtrl, and
	// its answer, the same JSON as 0x10E ({"status":"filefound",...}).
	// Measured on mijia.camera.v1 firmware 3.5.8_0188.
	legacyPlaybackReq = 0xF001
	legacyPlaybackRes = 0xF002
)

// legacyClipSeconds is the length of every recording on a legacy card. The v1
// answers each playback request with "duration":60.
const legacyClipSeconds = 60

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
		rdtFeed:    make(chan rdtMessage, rdtFeedDepth),
		replyFeed:  make(chan reply, feedDepth),
		Protocol:   conn.Protocol(),
		RemoteAddr: conn.RemoteAddr().String(),
	}

	go s.legacyReader()
	go s.legacyCommandReader()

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
			// The packet queue only says EOF; the connection knows why it
			// ended (a read error, the media-idle deadline).
			s.setErr(s.legacy.Error())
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

// legacyCommandReader drains IOCtrl answers into the reply feed, where a
// playback request waits for its 0xF002.
func (s *Session) legacyCommandReader() {
	for {
		ctrlType, data, err := s.legacy.ReadCommand()
		if err != nil {
			return
		}
		s.replyCount.Add(1)
		s.logReply(reply{cmd: ctrlType, body: append([]byte(nil), data...)})
	}
}

// legacyPlayback sends one playback request and waits for its answer.
func (s *Session) legacyPlayback(body string) (recordings.Status, error) {
	drain(s.replyFeed)

	if err := s.legacy.WriteCommand(legacyPlaybackReq, []byte(body)); err != nil {
		return recordings.Status{}, fmt.Errorf("stream: ask for playback: %w", err)
	}

	deadline := time.After(legacyPlaybackTimeout)
	for {
		select {
		case r := <-s.replyFeed:
			if r.cmd != legacyPlaybackRes {
				continue
			}
			return recordings.ParseStatus(r.body)
		case <-deadline:
			return recordings.Status{}, fmt.Errorf(
				"stream: no answer to the playback request after %s", legacyPlaybackTimeout)
		case <-s.done:
			return recordings.Status{}, ErrClosed
		}
	}
}

// legacyPlaybackTimeout is longer than MISS's: the v1 was seen taking over five
// seconds to answer for a recording from many hours back.
const legacyPlaybackTimeout = 15 * time.Second

// legacyPlay plays from start+offset. The camera only seeks (honours offset)
// when the request names a clip by its exact start, and answers any other
// start with the next clip at or after it from that clip's beginning. Since
// legacyCatalogue's starts are estimates, this asks first for the clip that
// covers the wanted moment, then plays that clip from the right offset. The
// answer carries the clip's real start and length, for the caller to place the
// picture on its timeline.
func (s *Session) legacyPlay(start, end int64, opt recordings.PlaybackOptions) (recordings.Status, error) {
	// The live picture stops the moment playback is asked for, and no recorded
	// frame arrives until the camera answers, which it was seen to take over
	// five seconds to do. Hold off the media-idle deadline across the request
	// so the reader does not tear the connection down in that gap.
	s.legacySettle(true)
	defer s.legacySettle(false)

	target := start + max(opt.Offset, 0)
	request := func(at, offset int64) string {
		o := opt
		o.Offset = offset
		return recordings.PlaybackRequestWith(s.nextPlaybackID(), at, end, nil, o)
	}

	// Clips run 60 to 62 seconds, so the next clip at or after this point is
	// the one that covers target, unless target is in a gap.
	covering, err := s.legacyPlayback(request(target-legacyClipSeconds-1, 0))
	if err != nil || !covering.Found() || covering.Start <= 0 {
		return covering, err
	}
	// The clip before the one that covers target, as when target is a clip's
	// own start: ask for target itself, which answers the next clip.
	if target-covering.Start >= int64(covering.Duration) {
		covering, err = s.legacyPlayback(request(target, 0))
		if err != nil || !covering.Found() || covering.Start <= 0 {
			return covering, err
		}
	}
	offset := target - covering.Start
	if offset <= legacySeekSlack || offset >= int64(covering.Duration) {
		return covering, nil // already at (or past, after a gap) the moment
	}
	return s.legacyPlayback(request(covering.Start, offset))
}

// legacySeekSlack is how close to the clip's start a play may begin without a
// second request to seek.
const legacySeekSlack = 2

// legacyPause stops the flow the way Mi Home pauses a legacy camera.
func (s *Session) legacyPause() error {
	s.setPaused(true)
	if err := s.legacy.WriteCommand(legacyVideoStop, []byte(`{}`)); err != nil {
		return fmt.Errorf("stream: pause the recording: %w", err)
	}
	if s.wantAudio {
		_ = s.legacy.WriteCommand(legacyAudioStop, []byte(`{}`))
	}
	return nil
}

// legacyResumeLive leaves playback by starting live media again.
func (s *Session) legacyResumeLive() error {
	s.setPaused(false)
	if err := startLegacyMedia(s.legacy, s.quality, s.wantAudio); err != nil {
		return fmt.Errorf("stream: ask for the live picture again: %w", err)
	}
	return nil
}

// legacyCatalogue stands in for the recording index, which a legacy camera
// keeps behind TUTK RDT (not implemented). The camera answers a playback
// request for any instant with the first clip at or after it, giving that
// clip's real start, so the run of recordings that ends now can be found by
// asking: an answer close after the instant asked means there was recording
// there, one far after it means a gap. Starting from the newest clip, the
// probe steps back in doubling strides until it lands in a gap, then halves
// the interval to the run's first clip. Only the latest continuous run is
// listed: older recordings sit behind a gap (a power cut, the card out), and
// asking for clips there is also what wedged a v1 whose card held damaged
// recordings from before. The run is filled with clips of legacyClipSeconds.
// The flow is put back to live afterwards.
func (s *Session) legacyCatalogue() ([]recordings.Clip, error) {
	defer func() { _ = s.legacyResumeLive() }()

	// One retry: a single lost answer would otherwise cut the run short.
	ask := func(at int64) (recordings.Status, error) {
		opt := recordings.PlaybackOptions{NoAutoSwitch: true}
		st, err := s.legacyPlayback(recordings.PlaybackRequestWith(s.nextPlaybackID(), at, 0, nil, opt))
		if err != nil && !errors.Is(err, ErrClosed) {
			st, err = s.legacyPlayback(recordings.PlaybackRequestWith(s.nextPlaybackID(), at, 0, nil, opt))
		}
		return st, err
	}
	// Whether the answer for at shows recording at at: a clip found that
	// starts no later than one clip length after it.
	recorded := func(at int64, st recordings.Status) bool {
		return st.Found() && st.Start >= at && st.Start-at <= legacyClipSeconds+legacyClipSlack
	}

	now := time.Now().Unix()
	newest, err := ask(now - 2*legacyClipSeconds)
	if err != nil {
		return nil, err
	}
	if !newest.Found() || newest.Start <= 0 {
		return nil, nil
	}

	// good is the earliest start known to be part of the run.
	good := newest.Start
	gap := int64(0) // an instant known to be before the run, once found
	for stride, i := int64(legacyClipSeconds), 0; i < legacyProbeSteps; stride, i = stride*2, i+1 {
		at := good - stride
		st, err := ask(at)
		if err != nil {
			return legacyClips(good, newest.Start, now), nil
		}
		if !recorded(at, st) {
			gap = at
			break
		}
		good = st.Start
	}
	// Halve [gap, hi]: the run starts somewhere after gap and its first clip
	// is at most one clip length after hi.
	hi := good
	for steps := 0; gap != 0 && hi-gap > legacyClipSeconds && steps < legacyProbeSteps; steps++ {
		at := gap + (hi-gap)/2
		st, err := ask(at)
		if err != nil {
			break
		}
		if recorded(at, st) {
			good, hi = min(good, st.Start), at
		} else {
			gap = at
		}
	}

	return legacyClips(good, newest.Start, now), nil
}

// legacyClipSlack allows for clips a little longer than legacyClipSeconds;
// the v1 writes some of 62 and 63 seconds.
const legacyClipSlack = 4

// legacyProbeSteps bounds each phase of legacyCatalogue's search.
const legacyProbeSteps = 16

// legacyClips lays clips of legacyClipSeconds on the grid of newest, the
// start known best, back to oldest and on to the last one that has finished
// by now. A run's first clip is often shorter (the camera started recording
// mid-minute, after a restart or a format), so oldest keeps its own start and
// runs up to the grid.
func legacyClips(oldest, newest, now int64) []recordings.Clip {
	if oldest > newest {
		oldest = newest
	}
	first := newest
	for first-legacyClipSeconds > oldest+legacyClipSlack {
		first -= legacyClipSeconds
	}
	var clips []recordings.Clip
	if first-oldest > legacyClipSlack {
		clips = append(clips, recordings.Clip{Start: oldest, Duration: int32(first - oldest)})
	}
	for start := first; start+legacyClipSeconds <= now; start += legacyClipSeconds {
		clips = append(clips, recordings.Clip{Start: start, Duration: legacyClipSeconds})
	}
	return clips
}

// legacyRDTChannel is the IOTC channel the RDT link is opened on. Mi Home asks
// for a free one and gets 2: 0 carries media and 1 is kept for talking back.
const legacyRDTChannel = 2

// legacyOpenRDT is IOCtrl 0x200, which asks the camera to open RDT on a
// channel; the body is {"channel":N}.
const legacyOpenRDT = 0x200

// legacyRecordings reads the real recording index over RDT, as Mi Home does,
// and falls back to the estimate of legacyCatalogue when RDT fails.
//
// The link is opened once and kept until the session closes; every call reads
// the index again on it, which takes about a tenth of a second once the link
// is up (a new link takes one to five). If a read fails after an earlier one
// worked, that index is returned with the clips recorded since then estimated
// on its grid.
func (s *Session) legacyRecordings(channel uint32) ([]recordings.Clip, error) {
	// The catalogue probes send no media and take far longer than the
	// media-idle deadline, so hold that deadline off here or the reader tears
	// the connection down mid-read.
	s.legacySettle(true)
	defer s.legacySettle(false)

	clips, err := s.legacyIndex(channel)
	if err == nil && len(clips) > 0 {
		s.rdtMu.Lock()
		s.rdtIndex = clips
		s.rdtMu.Unlock()
		return clips, nil
	}
	s.legacyNote("legacy index over rdt failed: %v", err)

	s.rdtMu.Lock()
	cached := s.rdtIndex
	s.rdtMu.Unlock()
	if len(cached) > 0 {
		last := cached[len(cached)-1]
		return append(append([]recordings.Clip(nil), cached...),
			legacyClips(last.End(), last.End(), time.Now().Unix())...), nil
	}
	return s.legacyCatalogue()
}

// legacyNote leaves a line for Tap, where probes read what happened.
func (s *Session) legacyNote(format string, args ...any) {
	s.tapMu.Lock()
	defer s.tapMu.Unlock()
	s.tapLog = append(s.tapLog, fmt.Sprintf(format, args...))
}

// legacyIndex asks for the recording index (command 6) over RDT. The answer is
// the same as a MISS camera's: [command][length][index], little-endian.
func (s *Session) legacyIndex(channel uint32) ([]recordings.Clip, error) {
	r, err := s.legacyRDT()
	if err != nil {
		return nil, err
	}

	// Mi Home sends 24 bytes: the command, a zero length and 16 bytes of the
	// request, which for channel 0 are zero.
	request := make([]byte, 24)
	binary.LittleEndian.PutUint32(request, recordings.IndexCommand)
	copy(request[8:], recordings.IndexRequest(channel))
	if err = r.Write(request); err != nil {
		s.dropRDT()
		return nil, err
	}
	s.legacyNote("rdt: index requested")

	var reply []byte
	for {
		chunk, err := r.Read(indexTimeout)
		if err != nil {
			s.dropRDT()
			return nil, err
		}
		reply = append(reply, chunk...)
		s.legacyNote("rdt: %d bytes, %d so far", len(chunk), len(reply))
		if len(reply) < 8 {
			continue
		}
		cmd := binary.LittleEndian.Uint32(reply)
		size := int(binary.LittleEndian.Uint32(reply[4:]))
		if cmd != recordings.IndexCommand || size <= 0 || size > maxRDTMessage {
			s.dropRDT()
			return nil, fmt.Errorf("stream: unexpected rdt answer, command %d, %d bytes", cmd, size)
		}
		if len(reply) >= 8+size {
			return recordings.ParseIndex(reply[8 : 8+size])
		}
	}
}

// legacyRDT opens the RDT link once and keeps it for later requests.
func (s *Session) legacyRDT() (*tutk.RDT, error) {
	s.rdtMu.Lock()
	defer s.rdtMu.Unlock()
	if s.rdt != nil {
		return s.rdt, nil
	}
	body := fmt.Sprintf(`{"channel":%d}`, legacyRDTChannel)
	if err := s.legacy.WriteCommand(legacyOpenRDT, []byte(body)); err != nil {
		return nil, fmt.Errorf("stream: ask the camera to open rdt: %w", err)
	}
	r, err := s.legacy.OpenRDT(legacyRDTChannel)
	if err != nil {
		return nil, err
	}
	s.legacyNote("rdt: open on channel %d", legacyRDTChannel)
	s.rdt = r
	return r, nil
}

// dropRDT forgets a link that failed, so the next request opens a new one.
func (s *Session) dropRDT() {
	s.rdtMu.Lock()
	defer s.rdtMu.Unlock()
	if s.rdt != nil {
		s.rdt.Close()
		s.rdt = nil
	}
}

// closeLegacy stops the media flow and drops the connection.
func (s *Session) closeLegacy() {
	s.dropRDT()
	_ = s.legacy.WriteCommand(legacyVideoStop, []byte(`{}`))
	_ = s.legacy.Close()
}

// legacyDeadline is the time.Time setter the shared deadline code drives.
func (s *Session) legacyDeadline(t time.Time) {
	_ = s.legacy.SetDeadline(t)
}
