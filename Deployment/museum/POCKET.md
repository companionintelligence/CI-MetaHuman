# Pocket Avatar in the museum

For direct CPU inference and two local voices with the 3D June, use the separate [on-device Linux guide](NATIVE-POCKET.md). The rest of this page covers the browser bridge.

The opt-in Linux Development client puts a live 512 × 512 portrait inside the Unreal museum. JPEG decoding and updates to an Unreal texture happen locally. The Pocket Avatar bridge supplies the character list, image sequence, voice and answers. June's original museum, the Shipping build and ordinary Pixel Streaming launches retain their existing behavior.

**Talking avatar by Steve Darlow · [darlow.me](https://darlow.me)**

## Availability

| Unreal target | Build and launch requirements |
| --- | --- |
| Linux Development | The gallery client is built in. Both launch flags and a valid local port are required. |
| macOS and Win64 Development | Experimental. Before building, create an empty ignored file at `Source/MetaHumanLocalLLM/PocketDesktop.local` in a disposable source tree. Win64 requires UE libcurl with XCurl off. Use the target’s normal graphics backend and omit the Linux Vulkan options. Only the gallery provides stills on these targets. |
| Shipping, dedicated server, mobile and headsets | Excluded. Launch flags cannot enable this client. |

The marker affects compilation only. It does not install a bridge, model or runtime. Rebuild without it to remove the experimental module code. Start the trusted bridge on the same computer for each build. Ordinary gallery and Pixel Streaming launches keep the existing UI. Windows and Mac still need native build and playback validation.

## Start local chat

Run the Companion Avatar bridge on the same desktop. Prepare its dependencies and the private Pocket model mirror as described in that repository’s `scripts/pocket-bridge/README.md`. Include the optional vision-language model with `--with-vlm` even for text-only chat. No Hub grant is needed. These commands assume the mirror already exists and use the Companion Avatar repository root.

```sh
export MIRROR="$HOME/.local/share/companion/pocket-sdk"
node scripts/pocket-assets/prepare.mjs --verify "$MIRROR" --with-vlm
node scripts/pocket-bridge/serve.mjs --mirror "$MIRROR" --character mara --port 61773
```

Wait for the ready message. Keep this terminal open. The first question can take longer while the model loads. Use the interactive bridge without `--pool-port` because the recording mode disables commands. All viewers share the same session. Use a trusted workstation and leave the local port private.

## Launch

Build the Linux Development game with the cooked Gallery map and room assets described in [museum setup](README.md). Set `GAME` to the full path of the Development executable. Match `POCKET_PORT` to the bridge’s decimal listening port. Launch from a desktop terminal.

```sh
POCKET_PORT=61773
MHLLM_COMPANION=0 MHLLM_MUSEUM_LIVE=0 MHLLM_OPENING_SHOT=0 \
  "$GAME" /Game/JuneMuseum/Gallery -JuneMuseum -PocketAvatar \
  "-PocketPort=$POCKET_PORT" -vulkan -sm6 -Windowed -ResX=1600 -ResY=900
```

Use **‹** and **›** to browse the cast, then **Select** to change the active character. The list comes from the bridge, including the 38-character collection. A switch affects all viewers of that bridge. Add `-PocketDisplayOnly` for a portrait-only viewer. It requests frames without submitting commands, fetching audio or enabling capture.

- **Ask local** sends the text alone. Follow up in the same session to use up to four completed text exchanges. Switching characters clears this history. A reviewed still stays on screen and is never attached to this command.
- **Reset chat** interrupts an answer and clears the bridge’s shared conversation for all viewers. Wait for character loading to finish first. Closing a viewer or pressing **Stop** does not request a reset. Clear a pending photo separately with **Discard**.
- The two chat buttons appear only while the bridge advertises local chat. Use up to 320 characters per message. The bridge controls model selection, session lifetime and speech playback data.
- **Play** reads the entered line in the character's voice. Use 320 characters or fewer.
- **Gallery still** takes one image of the rendered room without the control panel. Review its thumbnail, enter a question and click **Ask about still** to send that image once. **Discard** clears the preview.
- **Stop** interrupts local playback, clears the preview and asks the bridge to stop. Connecting skips previously played audio.
- Optional webcam input requires the separate `-PocketWebcam` switch, Linux camera permissions, a local V4L2 camera at `/dev/video0` and FFmpeg at `/usr/bin/ffmpeg`. **Take webcam still** starts one capture, bounded to four seconds. Check the preview before pressing **Ask about still**. Changing windows or closing the game clears the pending photo and releases the camera.

## Data boundary

The client only builds HTTP URLs on IPv4 loopback. It disables proxies and redirects, does not log command bodies, and keeps photos in memory. Each still is a JPEG no larger than 512 pixels on its longest side and 350 KiB. An uploaded question may be passed on by the bridge according to its inference configuration. Verify the bridge's privacy settings and operator before sending private material. There is no implicit camera or microphone access.

The client reads the following bridge routes.

| Route | Purpose |
| --- | --- |
| `GET /v1/frame.jpg?after=N` | Latest portrait and decimal `X-Sequence`. A 204 leaves the last good texture visible. |
| `GET /v1/characters` | A `characters` array of IDs, display names and voice information. |
| `GET /v1/state` | Phase, text, increasing audio ID and optional boolean `localChat`. Only literal true enables chat. |
| `GET /v1/audio/N.wav` | 24 kHz mono PCM16 WAV for a new response. |
| `POST /v1/command` | JSON with `op` equal to `select`, `stop`, `speak`, `ask`, `chat` or `reset`. Chat sends only `{"op":"chat","text":"How did that work?"}`. Reset sends only `{"op":"reset"}`. Only the still question carries a base64 JPEG. |

## Verification

Run `Automation RunTests CI.Museum.Pocket` in the Linux editor or Development client to exercise chat capability typing, payload isolation, input limits and response-slot reuse. For a text-only check, use a fresh local session, ask the model to remember a made-up word, request the word in a follow-up, reset and verify that the history is clear. Disable the capability and check that both chat actions disappear while Play remains available. For a separate visual check, change characters twice, ask about a gallery still and stop during playback. Reconnect and check that older speech stays silent. Test focus loss with a synthetic camera fixture before enabling a physical camera. Use a separate process with `-PocketDisplayOnly` to check multi-viewer playback.

For a qualified RTX 4080 Laptop GPU, the [local portrait launch notes](README.md#optional-linux-portrait-launch) describe process-local startup flags. Measure time to a decoded, visible portrait separately from bridge startup, audio and inference latency. Never apply a GPU queue profile system-wide.
