# Third-party code vendored into the bridge

The Xiaomi protocol implementation under `internal/` is derived from
[go2rtc](https://github.com/AlexxIT/go2rtc) by Alexey Khit, used under the MIT
license. A copy of that license is in `internal/LICENSE.go2rtc`.

Upstream revision: `v1.9.14` (commit `b5948cfb25404cc5cb37b166ecaa2dca20b11d4b`).

Selected CS2 fixes were also ported from later upstream commits:

- [UDP keepalives](https://github.com/AlexxIT/go2rtc/commit/3c64e94ec9517f0952a5756c9e61b4aecc16ffbc),
  using this bridge's existing timer-driven keepalive loop for both transports.
- [Session-close notification](https://github.com/AlexxIT/go2rtc/commit/41ce11e4c0bfedd87824f1464b541845611856cf),
  made idempotent and retaining notification/socket errors while always closing
  the local socket.
- [IPv4 sockets](https://github.com/AlexxIT/go2rtc/commit/2bbebc2c7e9ac5292f0709147569f5c6d1b137e1)
  and [handshake retransmission](https://github.com/AlexxIT/go2rtc/commit/2b2e02a5c9de2991c4f230677dc410fcc890da38).
  The retry loop retains directed-broadcast probes and waits for its sender to
  stop before changing the peer port.

## What was taken

| Bridge file | Upstream origin |
| --- | --- |
| `internal/crypto/crypto.go` | `pkg/xiaomi/crypto/crypto.go` |
| `internal/cloud/cloud.go` | `pkg/xiaomi/cloud.go` |
| `internal/cloud/api.go` | `internal/xiaomi/xiaomi.go` (cloud request helpers) |
| `internal/miss/client.go` | `pkg/xiaomi/miss/client.go` |
| `internal/miss/cs2/conn.go` | `pkg/xiaomi/miss/cs2/conn.go` |
| `internal/tutk/*.go` | `pkg/tutk/` at `v1.11.0`, without `frame.go` and `dtls/` (local build only); `rdt.go` is not from go2rtc, see below |
| `internal/stream/legacy.go` | `pkg/xiaomi/legacy/client.go` (signed login, JSON commands, `DecodeVideo`) (local build only) |

## What was changed

- `core.RandString` was inlined so the bridge does not pull in `pkg/core`.
- The TUTK and legacy-protocol paths were dropped. They serve pre-2020 cameras;
  the CW400 and CW500 both negotiate the CS2 transport.
  (Local build only: TUTK and the legacy live view are back for
  `mijia.camera.v1` on pre-MISS firmware. `pkg/tutk` is taken without
  `frame.go` and `dtls/`, which only Wyze and TUTK 25 DTLS sessions use, so the
  bridge gains no new module dependency. The v1 uses the `chuangmi.camera.v2`
  JSON command set with the Aqara G2's partial video encryption, and 8 kHz PCMA
  audio under codec byte 1. `internal/tutk/rdt.go` is written for this bridge:
  a minimal TUTK RDT client, worked out from a trace of Mi Home reading the
  v1's SD index and from libRDTAPIs.so, used for the recording index;
  `conn.go` routes the RDT channel to it and reads datagrams of any size,
  where go2rtc's 1200-byte buffer fails on Windows.)
- The Dafang/Xiaofang special cases were dropped with TUTK, since their video
  commands are encoded as TUTK ICAM payloads.
- Pan and tilt were added to the MISS client. Upstream declares the command IDs
  `0x112`/`0x113` but never wires them up, because go2rtc has no concept of PTZ
  (see [go2rtc#2162](https://github.com/AlexxIT/go2rtc/issues/2162)), so there
  was no payload to copy and none is published. The accepted payload is
  `{"operation":N}` with 1 and 2 panning and 3 and 4 tilting; each command moves
  a fixed step and stops by itself, so there is no stop command. The
  `{"direction":"left","speed":5}` shape that third-party forks use is silently
  ignored by both the CW400 and the CW500. Found by sending candidates and
  watching the position readback, which `scripts/probe-ptz.ps1` still does.
- The command channel is now drained for as long as a session lives. Upstream
  reads it only during authentication, which is safe there because it never
  sends anything else that the camera answers. Every motor command draws a
  reply, and the channel holds ten messages before the transport treats it as a
  fatal error, so without this the stream dies after about ten button presses.
- `ReadCommand` decodes the command id big-endian, matching `marshalCmd` on the
  way out. Upstream reads it little-endian, which turns the `0x1001` envelope
  every reply arrives in into `0x01100000`. Nothing upstream notices, because the
  only reply it reads is the authentication result and that is recognised by
  searching the body rather than by its command id.
- go2rtc's `core.Producer` pipeline was replaced with a frame queue, since this
  bridge hands access units to a local decoder rather than restreaming RTSP.
- The CS2 LAN search is additionally sent to the directed broadcast of the local
  subnet. Upstream only unicasts it to the camera, which the CW400 family
  ignores completely: those cameras answer the broadcast and nothing else, so
  under upstream they time out with no reply at all. Replies are still accepted
  only from the requested camera.
- A camera with no saved address is located by broadcasting the same discovery
  packet and recognising itself among the replies, either by the address the
  cloud currently holds or by the MAC from the device list matched against the
  neighbour table. Upstream has nowhere to put this, since a go2rtc stream URL
  always carries an address.
- Quality profile 3 was mapped for `isa.camera.hlc8`, `isa.camera.hlc8a`,
  `isa.camera.500dh` and `mxiang.camera.mod11`. Measured against the CW400 and
  CW500: profile 2 makes the CW400 accept the start command and then send
  nothing, and gives the CW500 only its 640x360 substream, while profile 3 gives
  both 2560x1440. The CW400 half matches
  [go2rtc#2074](https://github.com/AlexxIT/go2rtc/issues/2074) and
  [go2rtc#2313](https://github.com/AlexxIT/go2rtc/pull/2313).
- Provisional CW300 handling recognises the Chinese `mxiang.camera.moc001` and
  global/EU `mxiang.camera.moc006` model ids. Profile 2 is retained explicitly:
  current go2rtc resolves unknown models to 2, and a
  [working CW300 deployment](https://github.com/justi/xiaomi-cw300-unifi) uses
  that default without an override. This is external evidence rather than a
  local hardware measurement, so the numbered quality override and probe
  scripts remain the fallback.
- C301 handling recognises `mxiang.camera.c301`. Measured on one camera: the
  catalogue arrives over RDT transport channel 1 in the same four-byte header
  and eight-byte records as the CW400 family (3,971 clips in 31,776 bytes, no
  duplicate starts, only the 0x100 event bit above the duration), and the
  request's storage channel is 0. Storage channel 10 answers empty because this
  single-lens model does not record there. MISS `0x10D` with the exact
  catalogue start answers `filefound` and streams at real-time rate. RDT
  command 1 returns the original fragmented MP4 (HEVC 2304x1296, Opus 48 kHz
  mono) at about 1.5 MB/s. Its final `mdat` consistently declares four bytes
  more than the transfer carries, although the files decode completely; C701
  has no such shortfall.
- C701 handling recognises `chuangmi.camera.079ae2`. Measured on one camera:
  the same index layout on storage channel 0 over RDT transport channel 1
  (10,460 clips, seven days continuous, 60-second files), the same `0x10D`
  answer, and the same RDT command 1 file path. Its files are 3840x2160 HEVC
  with Opus, 2.5-11 MB for a minute, and transfer at 2.4-3.7 MB/s with no
  final-box shortfall. It is a separate id rather than a `chuangmi` prefix
  match because `chuangmi.camera.039a04` is the C400 and the prefix is not a
  protocol guarantee.
- CW700S handling recognises `isa.camera.700sa`, which go2rtc's
  [camera list](https://github.com/AlexxIT/go2rtc/issues/1982) identifies as a
  CS2 model. It asks for profile 5 (1440p), as Mi Home's camera plugin for it
  does (1021735, where it is the CW400 Pro overseas model). A capture from a
  CW700S (upstream issue #19) shows one video stream, also while zoomed onto the
  telephoto, so it stays out of the CW500's pooled two-picture path. Its zoom
  is MISS command 0x212 with `{"value":n}` in tenths (10 to 90), answered 0x213;
  the camera moves to its telephoto sensor inside the same picture at 28. Two
  owners confirmed the zoom, including the move to the telephoto and the return
  to 1x on close, and SD playback (upstream issues #17 and #19). Its MIoT
  controls come from the public
  [700sa specification](https://home.miot-spec.com/spec/isa.camera.700sa).
- The IMILAB EC6 Dual Pro (`chuangmi.camera.068ac1`) is handled from Mi Home's
  plugin for it (1018838, the 2K Pro PTZ's family): its pan-tilt lens is channel
  0 and its fixed lens channel 10, the pan-tilt lens turns with `0x112`
  `{"operation":n}`, one lens plays from the card with the 2K Pro's request, and
  profile 3 is the top quality (2880x1620). An owner confirmed pan and tilt, the
  resolution, the settings and SD playback of the pan-tilt lens (upstream issue
  #19). The fixed lens is offered as a second tile the CW500's way: one
  video-start command with `videoquality` and `videoquality2`, as the plugin
  sends it, and SD playback that downloads its clips from channel 10, confirmed
  by the same owner. On the shared connection a paused recording is held in the
  bridge, since stopping the camera's media would stop the other lens too.
- The IMILAB EC3 (`chuangmi.camera.025b02`) is a fixed single-lens camera whose
  card catalogue read in full over UDP in upstream issue #19's diagnostics. Mi
  Home's plugin for it (1002859) plays the card with the 2K Pro's request and
  takes event kinds from the cloud, so it gets the 2K Pro's playback without
  the RDT event index. Its MIoT controls come from the public
  [025b02 specification](https://home.miot-spec.com/spec/chuangmi.camera.025b02).
  An owner confirmed its SD playback and settings (upstream issue #19). It
  pans left and right only: the plugin sends it MISS 0x112 with operations 1
  and 2 and shows no up or down arrows for it.
- For the mijia.camera.v1, the EC3 and the EC6 Dual Pro, detections come from
  the cloud's alarm event list (`/common/app/get/eventlist` on the
  business.smartcamera host), as their Mi Home plugins read it. `CarDetected`
  and `NonmotorDetected`, which only the cloud names, are kept as codes 100 and
  101, and each event's `channel` says which lens of a two-lens camera it came
  from. For the EC3 the plugin first reads the camera's `upgradeTime` from
  `/miot/camera/app/v2/get/alarmSwitch` and takes the days before it from the
  account's device data (`/user/get_user_device_data`, type `event`, key
  `motion`) instead; those events say only that something moved.
- Dual-lens CW500 sessions are pooled by device. When both logical lenses are
  open, one video-start command enables `videoquality` and `videoquality2`, and
  the two interleaved pictures are demultiplexed into the two existing frame
  queues. This uses one camera connection instead of two, leaving the model's
  other live-view slot available to Xiaomi Home. Measured with
  `scripts/probe-dual-session.ps1` and checked end to end with
  `scripts/verify-lenses.ps1`.
- Which lens sent a media packet is read from the flags word in its header,
  which upstream parses for an audio sample rate and otherwise leaves alone.
  Measured on a CW500 with `scripts/probe-lens-id.ps1`, capturing each lens on
  its own at every quality profile: the top half reads 0x000E or 0x0006 for the
  primary lens and 0x014E or 0x0146 for the secondary, so mask 0x0140 is the
  part that identifies the lens and 0x0008 follows the encoding instead. The
  bridge anchors the masked tag of the lens that is streaming before the
  combined command goes out and compares against it; the bits are never
  interpreted.
- The handshake reports what it saw when it times out, and compares peer
  addresses with `net.IP.Equal` rather than comparing the raw bytes, which
  differ between the 4-byte and 16-byte forms of the same address.
- Data arriving on a channel the transport does not open is counted, kept
  verbatim and acknowledged, instead of reaching a nil channel. Upstream
  dereferences the channel without checking and indexes a four-element array with
  a byte from the wire, so a data message on channel 1 or 3 panics its worker and
  an unexpected channel byte is out of range. The acknowledgement matters beyond
  not crashing: a sender that is never acknowledged retries and gives up, which
  makes a channel that is working look like one that sent a single message and
  stopped.
- Sequence numbers are counted per channel, and `WriteChannel` sends on one that
  is not the command channel. Upstream keeps a counter for channel 0 and another
  for the channel 3 backchannel; a third channel would need a third. This exists
  for the SD card investigation described in the README, which used it to
  establish that channels 1 and 3 answer nothing at all, and that a data message
  of four bytes ends the session on every channel including the command channel.

## When updating go2rtc

Diff the upstream files above against their vendored copies. The parts most
likely to move are the cloud login flow in `cloud.go`, which tracks changes to
Xiaomi's account service, and the model quirk tables in `client.go`.
