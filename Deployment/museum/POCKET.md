# Pocket Avatar in the museum

The opt-in Linux Development client puts a live 512 × 512 portrait inside the Unreal museum. JPEG decoding and updates to an Unreal texture happen locally. The Pocket Avatar bridge supplies the character list, image sequence, voice and answers. June's original museum, the Shipping build and ordinary Pixel Streaming launches retain their existing behavior.

**Talking avatar by Steve Darlow · [darlow.me](https://darlow.me)**

## Launch

Build the Linux Development game with the cooked Gallery map and room assets described in [museum setup](README.md). Start a trusted Pocket Avatar bridge on this same computer. Set `POCKET_PORT` to its decimal listening port and `GAME` to the full path of the Development executable. Launch from a desktop terminal.

```sh
MHLLM_COMPANION=0 MHLLM_MUSEUM_LIVE=0 MHLLM_OPENING_SHOT=0 \
  "$GAME" /Game/JuneMuseum/Gallery -JuneMuseum -PocketAvatar \
  "-PocketPort=$POCKET_PORT" -vulkan -sm6 -Windowed -ResX=1600 -ResY=900
```

Use **‹** and **›** to browse the cast, then **Select** to change the active character. The list comes from the bridge, including the 38-character collection. A switch affects all viewers of that bridge. Add `-PocketDisplayOnly` for a portrait-only viewer. It requests frames without submitting commands, fetching audio or enabling capture.

- **Play** reads the entered line in the character's voice. Use 320 characters or fewer.
- **Gallery still** takes one image of the rendered room without the control panel. Review its thumbnail, enter a question and click **Ask** to send that image once. **Discard** clears the preview.
- **Stop** interrupts local playback, clears the preview and asks the bridge to stop. Connecting skips previously played audio.
- Optional webcam input requires the separate `-PocketWebcam` switch, Linux camera permissions, a local V4L2 camera at `/dev/video0` and FFmpeg at `/usr/bin/ffmpeg`. **Take webcam still** starts one capture, bounded to four seconds. Check the preview before pressing **Ask**. Changing windows or closing the game clears the pending photo and releases the camera.

## Data boundary

The client only builds HTTP URLs on IPv4 loopback. It disables proxies and redirects, does not log command bodies, and keeps photos in memory. Each still is a JPEG no larger than 512 pixels on its longest side and 350 KiB. An uploaded question may be passed on by the bridge according to its inference configuration. Verify the bridge's privacy settings and operator before sending private material. There is no implicit camera or microphone access.

The client reads the following bridge routes.

| Route | Purpose |
| --- | --- |
| `GET /v1/frame.jpg?after=N` | Latest portrait and decimal `X-Sequence`. A 204 leaves the last good texture visible. |
| `GET /v1/characters` | A `characters` array of IDs, display names and voice information. |
| `GET /v1/state` | Phase, text and increasing audio ID. |
| `GET /v1/audio/N.wav` | 24 kHz mono PCM16 WAV for a new response. |
| `POST /v1/command` | JSON with `op` equal to `select`, `stop`, `speak` or `ask`. The selected ID, text or base64 JPEG accompanies its operation. |

## Verification

Run `Automation RunTests CI.Museum.Pocket` in the Linux editor or Development client to exercise input limits and response-slot reuse. For a visual check, change characters twice, ask about a gallery still and stop during playback. Reconnect and check that older speech stays silent. Test focus loss with a synthetic camera fixture before enabling a physical camera. Use a separate process with `-PocketDisplayOnly` to check multi-viewer playback.

For a qualified RTX 4080 Laptop GPU, the [local portrait launch notes](README.md#optional-linux-portrait-launch) describe process-local startup flags. Measure time to a decoded, visible portrait separately from bridge startup, audio and inference latency. Never apply a GPU queue profile system-wide.
