# Launch a private Shipping visit

For a single trusted, authorized visitor, the gallery launcher starts the game and
opens the receiver while Unreal initializes. It accepts the same voice protocol as
[live_feed.py](live_feed.py). It never starts an inference service or requests
microphone access. Keep speech recognition, inference, synthesis and failover on
the producer. The original Bay 07 command without `--gallery` stays available.

## Prepare the Linux renderer

1. Use a dedicated unprivileged account and one visible NVIDIA GPU. Prepare and
   verify the [standard Shipping package](../pixelstreaming/JUNE-NVENC.md#shipping-scope)
   including the default Gallery map and all four cooked rooms. Verify the binary
   checksum and absence of private QA instrumentation before rollout. The launcher
   checks process identity but cannot attest a build by filename.
2. Start the private [June signalling image](../pixelstreaming/JUNE.md) separately
   with one empty streamer slot. Keep the HTTP and streamer ports private and
   bind to loopback. Use an existing authenticated transport for remote viewing.
   The viewer needs a working private WebRTC media route too.
3. From the repository root, install the TCP bind guard. It requires Linux headers
   and a kernel with Landlock network support. It prevents explicit TCP binds by
   the game, including the trace control port. It leaves UDP, outbound connections
   and local Unix sockets available. Unsupported kernels refuse launch.

```sh
umask 077
STATE="$HOME/.local/state/june-gallery"
mkdir -p "$STATE"
cc -O2 -Wall -Wextra -Werror Deployment/museum/no-tcp-listeners.c -o "$STATE/no-tcp-listeners"
```

Use absolute paths to trusted, non-group-writable executables. Set `GAME` to the
actual `MetaHumanLocalLLM-Linux-Shipping` executable. For a desktop with a local
browser, adapt both example port numbers to match the private service.

```sh
Deployment/bay07/run-june.sh --gallery --game "$GAME" --state "$STATE" \
  --streamer-port 8888 --viewer-port 8090 --era 60
```

Choose 60, 70, 80 or 90. Omit `--viewer-port` on headless hosts. To attach from
a separate browser, open
`/june-receiver.html?RequireCodec=H264&FastStart=1&VerifyMedia=1` on the private
viewer origin. Allow sound when prompted. The launcher's optional browser opener
targets only HTTP on 127.0.0.1 and cannot determine whether the page opened.
Keep the producer open until the session ends.

## Paired Mac or Linux producer

Install an executable wrapper named `$HOME/.local/bin/june-gallery` in the
renderer account. Edit the two installation paths before using this example.

```sh
#!/bin/sh
set -eu
exec /opt/june/source/Deployment/bay07/run-june.sh --gallery \
  --game /opt/june/package/MetaHumanLocalLLM/Binaries/Linux/MetaHumanLocalLLM-Linux-Shipping \
  --state "$HOME/.local/state/june-gallery" --streamer-port 8888 "$@"
```

On the producer, set `RENDER_ALIAS` to a trusted, host-key-verified SSH config
alias. Set `VIEWER_PORT` to an **existing** local forward for the authenticated
viewer. This command opens no tunnels and forwards no SSH agent.

```sh
Deployment/bay07/run-june.sh --gallery --via "$RENDER_ALIAS" \
  --viewer-port "$VIEWER_PORT" --era 70
```

## Know when to speak

- `READY` on stdout means the game has acknowledged the requested room on the
  verified local voice socket. The stderr timing starts immediately before
  spawning the local renderer. It excludes SSH and GPU preflight.
- Wait separately for [receiver readiness](../pixelstreaming/JUNE.md) and
  verify the exhibit visually. For end-to-end startup measure from **before**
  launching the supervisor. A displayed frame alone says nothing about voice.
- Feed [one JSON line at a time](../pixelstreaming/JUNE-NVENC.md#local-voice-in-standard-shipping)
  on stdin. Confirm each reply, including its era and groom. For a walk send
  `{"action":"start"}`, stream short PCM fragments, let playback drain and send
  `{"action":"stop"}`. Keep stdin open between visits to retain the renderer.
  After any rejected fragment, stop and restart the visit.
- Closing stdin or interrupting the launcher ends this managed game. Close the
  browser separately. For an independently managed warm game, keep using
  `live_feed.py --pid "$GAME_PID" --era 80` instead of starting another copy.

An exclusive lock allows one launch per state directory. The renderer needs at
least 2190 MiB free before startup. The supervisor stops its own game if monitoring
fails, free memory falls below 192 MiB or seven consecutive samples fall below
375 MiB. The temporary settings directory is removed on normal shutdown. A GPU
headroom check does not reserve memory. Verify hardware encoding, playback and
audible latency separately before a deployment.

## Add a neural guest

Use the updated launcher at both ends. Add one of `--portrait jack`, `--portrait jane`,
`--portrait john` or `--portrait sasha` to a gallery command. For example,

```sh
Deployment/bay07/run-june.sh --gallery --via "$RENDER_ALIAS" \
  --viewer-port "$VIEWER_PORT" --era 70 --portrait jane
```

The optional Slate panel shows a second, animated head beside June. It follows
the same playback envelope and blink clock. The guest has no separate chat
history. The room, walking rig and object interaction still belong to June.
Omit the option for the original gallery. This works with the local Shipping
voice socket. It needs neither browser camera access nor a portrait service.

Keep all eight files and the MIT notice in `Content/Neural` in the staged game.
The game accepts only these four IDs. A missing or malformed asset leaves
the original gallery running. Validate copies against the source before
deployment. The two formats have matching row counts across identities,
so a structural check alone cannot detect swapped files.

The CPU renderer projects the oriented splats into a 320 × 352 texture.
It allows a single background render per viewport and skips new work if
that worker is busy. The streamed Linux launcher skips OpenXR discovery
in portrait mode. On hybrid CPUs it uses at least eight available performance
threads if the kernel exposes them. It never changes other processes' affinity.

Run the offline checks from the project root.

```sh
c++ -std=c++17 -Wall -Wextra -Werror -O3 Deployment/museum/test_portrait.cpp -o /tmp/june-portrait-test
/tmp/june-portrait-test Content/Neural
python3 -B -m unittest discover -s Deployment/museum
node --test Deployment/pixelstreaming/test_june_receiver.mjs
```

For an end-to-end check, start a fresh game process and use the strict
receiver. Record time to the local socket and to `window.juneTiming.ready`
separately. Verify the face in a decoded frame, feed an approved 24 kHz
speech clip and confirm the jaw counter increases. Neither timer measures
the model's time to answer.
