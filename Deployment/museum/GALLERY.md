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

## Invite a museum guest

The optional [guest export](README.md#pack-the-four-visitors) gives the operator one local visitor per room. Start the standard Linux gallery as above. For an independently managed game, connect [live_feed.py](live_feed.py) with the correct PID and era. Keep one connection open for the entire visit. The visitor stays local and does not require a second model.

| Era | Guest | Target | Machine |
| --- | --- | --- | --- |
| 60 | Alma | `tape` | IBM 2401 |
| 70 | Vern | `altair` | Altair 8800 |
| 80 | Des | `amiga` | Amiga 500 |
| 90 | Pia | `imac` | iMac G3 |

**Producer workflow.** Wait for `READY` and send `{"museum":"observe"}`. Read `visit`, `revision`, `guest` and `target` from the current response. Only the operator or a final, unambiguous visitor command should select an action. Never pass model text, interim recognition or a saved command from another connection to the control channel. Machine names, guest identity and coordinates come from the selected room. The relay binds requests to June and validates the guest and target pair.

For a fresh 1960s visit at revision 1, use the following messages. Send them individually, using the revision returned by the previous operation. Poll `result` on the show request while the status is `approaching`. Polling at 5–10 Hz leaves room for sound packets. A request for a result can also recover a missed reply.

```jsonl
{"museum":"observe"}
{"museum":"invite","visit":1,"revision":1,"request":1,"turn":1,"guest":"Alma","target":"tape"}
{"museum":"show","visit":1,"revision":2,"request":2,"turn":2,"guest":"Alma","target":"tape"}
{"museum":"result","visit":1,"request":2}
{"museum":"ask","visit":1,"revision":4,"request":3,"turn":3,"guest":"Alma","target":"tape"}
```

The game sends `completed` only after verification of the requested operation. During a demonstration it checks the room, marker, guide, guest, hand reach, visibility trace and machine display on the game thread. A successful show includes the invited witness only if the visitor was visible and within four metres with a clear trace. This is a simulation of visibility. It does not measure eye gaze, and the trace only sees collision-enabled geometry.

- Use the producer's reply UI for `speaker` and `line`. The receiver remains a video and audio viewer. The guide's speech channel accepts authorized 24 kHz PCM independently. A guest is a posed mesh with a breathing motion and a small turn, without facial animation. Do not send guest speech to June's mouth.
- `show` can also finish as `failed`, `refused` or `cancelled`. Do not credit those results. A retry with identical fields returns the prior result and cannot operate the machine twice. Play a line only once per visit and request. Use positive, increasing 32-bit signed request IDs and a positive turn ID. The 128-entry reply cache protects the pending action. Retired IDs remain stale.
- Test interruption by sending `{"action":"stop"}` before the guide touches the switch. This stops speech and cancels the walk. Query request 2 again, then ask the guest using the latest revision. The guest should report no demonstration. Stopping after contact preserves the verified change. `{"museum":"stop",...}` also accepts the full action fields and allows a stale revision in the current visit.
- Use `dismiss` in place of `invite` to remove the guest. Reinviting during this visit preserves their witnessed fact. A room change or connection loss clears that knowledge. An older room pack without visitors refuses invitations. The original voice commands still work.

Run `python3 -B -m unittest discover -s Deployment/museum` for the [host contract](visit_test.cpp), [producer checks](test_visit.py) and [pack tests](test_pack.py). Test the game and the visible stream separately.
