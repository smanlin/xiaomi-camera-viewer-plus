package stream

import (
	"bytes"
	"encoding/binary"
	"testing"

	"github.com/spec8472/xiaomi-viewer/bridge/internal/crypto"
	"github.com/spec8472/xiaomi-viewer/bridge/internal/tutk"
)

func legacyKey(t *testing.T) []byte {
	t.Helper()
	key := bytes.Repeat([]byte{0x5a}, 32)
	return key
}

// legacyHeader builds the 24-byte TUTK frame header these cameras send.
func legacyHeader(codec byte, keyframe bool, ms uint32) []byte {
	hdr := make([]byte, 24)
	hdr[0] = codec
	if keyframe {
		hdr[2] = 1
	}
	binary.LittleEndian.PutUint16(hdr[8:], 1920)
	binary.LittleEndian.PutUint16(hdr[10:], 1080)
	binary.LittleEndian.PutUint32(hdr[12:], ms)
	return hdr
}

func TestLegacyVideoPartialDecryption(t *testing.T) {
	key := legacyKey(t)

	// An IDR access unit: SPS, PPS and a slice long enough to hold several
	// encrypted 16-byte blocks at 32, 192, 352...
	plain := []byte{0, 0, 0, 1, 0x67, 0x64, 0, 0x28, 0, 0, 0, 1, 0x68, 0xee, 0x3c, 0x80, 0, 0, 0, 1, 0x65}
	plain = append(plain, bytes.Repeat([]byte{0xab, 0xcd}, 300)...)

	nonce := []byte{1, 2, 3, 4, 5, 6, 7, 8}
	region := append([]byte(nil), plain...)
	for i := 32; i+16 < len(region); i += 160 {
		enc, err := crypto.DecodeNonce(region[i:i+16], nonce, key) // XOR stream: same op
		if err != nil {
			t.Fatal(err)
		}
		copy(region[i:], enc)
	}
	if bytes.Equal(region, plain) {
		t.Fatal("test setup: nothing was encrypted")
	}

	payload := append([]byte(nil), nonce...)
	payload = append(payload, 1)
	payload = binary.LittleEndian.AppendUint32(payload, 0)
	payload = binary.LittleEndian.AppendUint32(payload, uint32(len(region)))
	payload = append(payload, region...)

	f := legacyFrame(legacyHeader(tutk.CodecH264, true, 773924), payload, key)
	if f == nil {
		t.Fatal("no frame")
	}
	if f.Kind != KindVideo || f.Codec != CodecH264 || !f.Keyframe || f.PTS != 773924 {
		t.Fatalf("frame = kind %d codec %d key %v pts %d", f.Kind, f.Codec, f.Keyframe, f.PTS)
	}
	if !bytes.Equal(f.Data, plain) {
		t.Fatal("video was not decrypted back to the original access unit")
	}
}

func TestLegacyVideoPlainPassesThrough(t *testing.T) {
	plain := []byte{0, 0, 0, 1, 0x41, 1, 2, 3}
	f := legacyFrame(legacyHeader(tutk.CodecH264, false, 10), plain, legacyKey(t))
	if f == nil || !bytes.Equal(f.Data, plain) || f.Keyframe {
		t.Fatalf("plain P-frame not passed through: %+v", f)
	}
}

func TestLegacyAudioDecryption(t *testing.T) {
	key := legacyKey(t)
	silence := bytes.Repeat([]byte{0xd5}, 640)
	enc, err := crypto.Encode(silence, key)
	if err != nil {
		t.Fatal(err)
	}
	for _, codec := range []byte{codecLegacyPCMA, tutk.CodecPCMA} {
		f := legacyFrame(legacyHeader(codec, false, 80), enc, key)
		if f == nil || f.Kind != KindAudio || f.Codec != CodecPCMA || f.SampleRate != 8000 {
			t.Fatalf("codec %#x: frame = %+v", codec, f)
		}
		if !bytes.Equal(f.Data, silence) {
			t.Fatalf("codec %#x: audio not decrypted", codec)
		}
	}
}

func TestLegacyFrameIgnoresShortHeadersAndUnknownCodecs(t *testing.T) {
	key := legacyKey(t)
	if legacyFrame(make([]byte, 8), []byte{1}, key) != nil {
		t.Fatal("short header accepted")
	}
	if legacyFrame(legacyHeader(0x99, false, 0), []byte{1, 2, 3}, key) != nil {
		t.Fatal("unknown codec accepted")
	}
}

func TestLegacyQuality(t *testing.T) {
	cases := map[string]string{"": "3", "hd": "3", "sd": "1", "auto": "0", "2": "2"}
	for in, want := range cases {
		if got := legacyQuality(in); got != want {
			t.Errorf("legacyQuality(%q) = %q, want %q", in, got, want)
		}
	}
	if !LegacySupported("mijia.camera.v1") || LegacySupported("chuangmi.camera.021a04") {
		t.Error("LegacySupported")
	}
}

func TestLegacyClipsFillTheSpan(t *testing.T) {
	// Oldest at 12:20:48, newest at 12:54:48 on the same grid, now 12:56:10:
	// every minute from the oldest to the last finished one.
	oldest, newest, now := int64(1798258848), int64(1798260888), int64(1798260970)
	clips := legacyClips(oldest, newest, now)
	if len(clips) != 35 {
		t.Fatalf("got %d clips, want 35", len(clips))
	}
	if clips[0].Start != oldest || clips[len(clips)-1].Start != newest {
		t.Fatalf("span %d..%d", clips[0].Start, clips[len(clips)-1].Start)
	}
	for i, c := range clips {
		if c.Duration != legacyClipSeconds || (i > 0 && c.Start != clips[i-1].Start+legacyClipSeconds) {
			t.Fatalf("clip %d = %+v", i, c)
		}
	}
}

func TestLegacyClipsFollowTheNewestGrid(t *testing.T) {
	// After a format: the first clip 13:29:26 to 13:29:56, then every minute
	// from 13:29:56; newest 13:48:56, now 13:50:10.
	oldest, newest, now := int64(1798263566), int64(1798264736), int64(1798264810)
	clips := legacyClips(oldest, newest, now)
	if clips[0].Start != oldest || clips[0].Duration != 30 {
		t.Fatalf("first clip %+v, want %d for 30s", clips[0], oldest)
	}
	if clips[1].Start != oldest+30 || clips[len(clips)-1].Start != newest {
		t.Fatalf("grid %d..%d", clips[1].Start, clips[len(clips)-1].Start)
	}
	for i := 2; i < len(clips); i++ {
		if clips[i].Start != clips[i-1].Start+legacyClipSeconds {
			t.Fatalf("clip %d off the grid: %+v", i, clips[i])
		}
	}
}
