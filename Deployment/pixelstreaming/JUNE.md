# June’s single-stream receiver

For a private preview, build the signalling image with the build argument `MHLLM_RESIDENT=june`.
The root URL still serves the interactive frontend. Use `/june-receiver.html` on the same
authenticated origin for a read-only live view. Keep the signalling server and the streamer
behind the existing private boundary. The viewer has no authentication logic of its own.

The page discovers a single Unreal publisher, answers its WebRTC offer and adds incoming
audio and video to one stream. It requests no camera, microphone, public ICE servers or
input controls. Use a direct private network between viewer and game. NAT traversal,
SFU sessions and multiple publishers are outside this viewer's scope. A browser may
require a tap on Play with sound.

- `?RequireCodec=H264` restricts negotiation to H.264 plus retransmission support.
- `?PreferredCodec=VP8` permits a negotiated fallback. H.264 is preferred by default.
- For benchmarks, verify actual inbound codecs and decoded frames with WebRTC stats
  and check NVENC activity independently on the GPU. The local recorder codec cannot identify the network codec.

The first video frame callback sets `window.juneTiming.frame` on the browser’s performance
time origin in epoch milliseconds. Subtract `performance.timeOrigin` for a page-load measurement.
Measure a fresh browser from immediately before launch. Opening another page, restarting the
game, and timing an answer after speech are separate measurements.

Run the offline signalling tests with `node --test Deployment/pixelstreaming/test_june_receiver.mjs`
from the repository root. Live WebRTC and hardware encoding require a separate integration run.
