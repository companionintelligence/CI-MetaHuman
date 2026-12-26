# June museum H.264 on Linux

[Start June’s private Shipping gallery](../museum/GALLERY.md) with the renderer and receiver in parallel, local voice and guided walking.

Unreal 5.8.4 Linux Development and Shipping games can opt in to CUDA staging with `-MuseumStageNVENC`. Only the process hosting this single-user stream should set it. The default encoder is unchanged when the flag is absent. Editor, server and non-Linux targets exclude this adapter.

## Failure and workaround

Direct registration of imported CUDA arrays can fail during a GPU read or bitstream lock. Use the adapter to isolate this interop path. Verify independent hardware encoding and inspect receiver frames before attributing a failure to the driver.

[JuneNvenc.cpp](../../Source/MetaHumanLocalLLM/Private/JuneNvenc.cpp) redirects CUDA array registration through a same-device pitched copy. NVENC receives a linear CUDA device allocation and its actual pitch. The allocation lives through unregistration. The frame stays on the GPU. The adapter supports 8-bit arrays whose row width in bytes matches the encoder pitch. Other layouts fail closed. For a 1920 × 1080 BGRA input, check for a 7680-byte pitch and H.264 output.

The installed engine exposes one SDK dispatch table per process. This adapter modifies two entries on startup after CUDA initializes. It assumes a standalone game with no encoder started before initialization completes. Keep it separate from other streaming or capture workloads. Re-evaluate this adapter after any driver or engine change. A native encoder module fix is preferable for production.

## Shipping scope

| Linux game | Activation | Museum behavior |
| --- | --- | --- |
| Standard Shipping | Cook the Gallery and trusted museum assets, then pass `/Game/JuneMuseum/Gallery -JuneMuseum -MuseumHair=waves -MuseumRoom=2` | Read-only camera and guide by default. |
| Standard Shipping, local producer | Also add `-MuseumLiveVoice -MuseumStride` | Local voice, mixer-driven mouth and a guided walk. Only one trusted Linux producer. No QA marker, file queue, HTTP handler or browser input required. |
| Private Shipping QA | Create an empty `Source/MetaHumanLocalLLM/PrivateMuseumQA.local` file in an isolated build copy **before** invoking UnrealBuildTool, then add `-MuseumHairStream -MuseumStride` at launch | The same Shipping configuration with opt-in test camera, movement, local PCM intake and fixed-format renderer telemetry. The live HTTP handler remains disabled. |
| Development | Use the [museum instructions](../museum/README.md) | Existing development controls and optional live tour. |

Use room indices 0–3 for the 1960s through 1990s. The gallery remains optional. Normal maps and launches without `-JuneMuseum` do not activate it. The stock Shipping test uses the prepared Gallery as the default map too, since some Shipping hosts restrict map overrides. A black video with an active hardware session can mean the scene was never initialized. Verify the received content as well as the codec.

Build the QA variant only in a private disposable project with the required assets staged. Do not distribute it or reuse its intermediate files for a release. The marker is an ignored build input. It is independent of the runtime encoder switch. Keep `USE_LOGGING_IN_SHIPPING=0` and protect the game’s saved directory. The private probe writes numerical diagnostics to stderr and frame timing CSVs to that directory. The operator supplies signed little-endian 16-bit mono 24 kHz samples over the private file queue. There is no embedded model bridge or account key. Only use this fixture on a trusted, isolated host with a unique owner-only user directory. Start ordinary release builds from a clean checkout with no marker.

For release checks, compare the UBT target configuration and the stripped Shipping executable checksum to the running Linux process. The standard binary must exclude the private probe. The QA variant must report `JUNE_MUSEUM_SHIPPING_QA=1` in the module definitions and include `JuneShipping` markers. The offline scope checks are part of `python3 -B -m unittest discover -s Deployment/museum`. These checks use a host C++ preprocessor when available. They do not replace a rendered frame or network check.

## Local voice in standard Shipping

On Linux, build a normal Game target without the QA marker. Cook the Gallery,
all four trusted room exports and the June scalp, animation and groom assets.
Use the standard Shipping options above, the validation arguments below, and
an isolated OS account. Omit `-MuseumLiveVoice` to disable all voice intake.
The game does not connect to a model or accept a microphone recording. Keep
inference, visitor audio, keys and synthesis on the trusted producer.

Run [live_feed.py](../museum/live_feed.py) on the game host as the same user.
Pass the PID of the running ELF game, rather than a shell launcher. The
optional default is an owner-only `active/running` beside the script. For
remote operation transport stdin and stdout over an existing private SSH
connection. The command below checks the protocol with 100 ms of silence.
Use a connection that stays open for the whole visit.

```sh
python3 -c '
import base64, json, time
print(json.dumps({"action":"start"}), flush=True)
print(json.dumps({"pcm":base64.b64encode(bytes(4800)).decode()}), flush=True)
time.sleep(10)
print(json.dumps({"action":"stop"}), flush=True)
' | python3 Deployment/museum/live_feed.py --pid "$GAME_PID" --era 60
```

The optional `--era` argument selects 60, 70, 80 or 90 before `READY`.
Omitting it retains the current gallery. The room can only change while idle,
at most once a second. Switching requires the complete cooked gallery and
simulated grooms. A change keeps the process, actor, audio and animation
clock alive. The app rebuilds the exhibit stand and uses bob, pony, waves
and pony respectively. Supply a matching starting groom for the initial room.
A failed room import preserves the previous stand. The game reports its
current era, groom and simulation state. Always check the response against
the requested room and verify a received frame before starting the recording.

Wait for `READY` in a real producer. Send one JSON object per line and wait
for a successful reply before sending another. Use raw signed little-endian
16-bit mono PCM at 24 kHz, without a WAV header. A line carries up to
480,000 decoded bytes in even lengths. Each 60,000-byte subpacket gets its
own game acknowledgment. Use small first chunks to reduce latency. The game
caps queued speech at 30 seconds. A rejected chunk can follow accepted
subpackets, so stop and start a new visit on failure. Let the final phrase
play through before stopping. Stop, producer disconnect and the five-minute
visit limit reset queued audio and mouth state. Stop leaves the game warm.

The transport is a nonblocking abstract Linux Unix-domain sequenced packet
socket named `@june-voice-v2-<pid>`. The game checks the peer UID. The relay
also checks the server PID, executable and launch options. **All processes
under the same OS user are trusted.** Do not share this account with other
tenants. The socket has no disk pathname. Neither endpoint writes PCM files.
After room selection the relay only accepts start, audio, and stop. There is no command to exit the
game. The relay's JSON receipts include process ID, room decade, local
acknowledgment time in milliseconds, jaw activity, pose evaluations, path
distance in millimetres and a groom simulation flag. These are game state
samples. Use receiver audio to measure audible latency and inspect images
for foot contact, hair clipping and framing.

## Private validation

Use an existing private, single-streamer signalling server bound to loopback. Start the selected game with its room and hair options plus the following arguments.

```
-RenderOffscreen -vulkan -sm6 -AudioMixer -Windowed -ForceRes -ResX=1920 -ResY=1080
-PixelStreamingConnectionURL=ws://127.0.0.1:8888 -PixelStreamingEncoderCodec=H264
-PixelStreamingWebRTCDisableReceiveAudio=true -PixelStreamingWebRTCFps=60
-PixelStreamingUseMediaCapture=false -MuseumStageNVENC
```

On a headless audio host use the dummy SDL audio device. Keep the game private. The engine can open a separate TCP trace control listener even with the signalling server restricted to localhost. A local Linux Landlock policy denying just TCP bind can confine this application without disabling driver Unix sockets or outbound WebRTC. Blocking every listen call can prevent CUDA initialization.

Verify all of the following before using a take.

- Development and private QA games log `JUNE_NVENC staging enabled` and then `JUNE_NVENC device staging frame=1`. Frame 120 should be logged for longer visits.
- The receiver's inbound video stats show `video/H264`, width 1920, height 1080 and increasing decoded frame counts. Audio should be Opus with increasing energy during speech.
- For both Shipping variants, sample `nvidia-smi encodersessions` and match the video codec, dimensions and process ID to the running executable. Collect `utilization.encoder` at the same time. This latter counter includes other applications. Use receiver and game frame counts for throughput since some drivers return zero for the per-session FPS estimate.
- Require two visibly rendered snapshots and advancing frames even in a display-only test. Reject a conversational recording with missing replies, detached hair or missing motion. Inspect the received waveform separately from the game mixer counters.
