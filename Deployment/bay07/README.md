# June in the machine room

June is an opt-in Microsoft Rocketbox operator in the existing LONGVIEW stage. The mannequin remains the default. This path requires no private MetaHuman export.

The June variant adds a glazed tape library in the rear recess, aluminium drive fronts, vermilion access panels and an observation office. Each new drive copies the complete rotating assembly. Run `python3 Deployment/stage_layout.py --check` to check both layouts for overlaps and lighting.

For a complete room, make a separate copy of the existing prop directory. Run `blender -b -t 2 --python-exit-code 1 --python Deployment/blender/make_period_props.py -- --out /path/to/copy` on that copy. This supplies the original processor, terminals and disk cabinets. Point `MHLLM_GLB_DIR` at the copy for direct editor runs, or set `MHLLM_HOST_PROPS` to the absolute directory on the core2 authoring host. Check for 14 placed props, 36 reel actors, 108 attachments and zero refused slots in `AUTHOR_RESULT.txt`.

1. Prepare June.glb with Companion-Avatar's `scripts/bay07-operator.py` or use `Assets/Apps/Avatar/Bay07/June.glb` from the matching companion-unity scene.
2. Run `blender -b -t 2 --python Deployment/bay07/export_june.py -- /absolute/path/June.glb /absolute/path/june`. Keep NOTICE.txt with the exported FBX and three PNG textures.
3. Follow [stage authoring](../../Docs/BUILD-AND-DEPLOY.md) using `MHLLM_RESIDENT=june` and `MHLLM_JUNE_DIR` set to that absolute export directory on the authoring host. The core2 launcher mounts it read-only as /june. For direct editor calls set the directory inside the container. Use the legacy FBX importer with `-ExecCmds="Interchange.FeatureFlags.Import.FBX 0"`.
4. Inspect AUTHOR_RESULT.txt for JUNE placement, the 16-second June_Anim clip, FaceProfile=June, native visemes, smile and blink shapes and all three skinned materials. Cook the authored project with Deployment/Dockerfile and `--build-arg RESIDENT=june`. The cook rejects mixed resident content.
5. Start Companion-Avatar's private Hub launcher or the June guide on the same host. The launcher defaults to qwen4:35b-a3b on the loopback pool. Set OLLAMA_MODEL for a different provisioned model. Configure speech as described below. Launch with `Deployment/bay07/run-june.sh /path/to/Linux/MetaHumanLocalLLM.sh -AudioMixer -PixelStreamingURL=ws://127.0.0.1:8888`. Set MHLLM_OPENING_SHOT=0 for a stationary test. For a container, use a private authenticated network and reachable service URLs. Loopback refers to the container itself.

Keep signalling and the stream private. A browser player, relay and application access controls are separate services. The source overlay contains no cooked assets. Keep the packaged Linux application private pending review.

For the matching player, pass `--build-arg MHLLM_RESIDENT=june` to Deployment/Dockerfile.signalling. This puts the controls on the right and labels the guide in the HTML disclosure.


## Timing June’s performance

Re-export the FBX and rebuild the level together. June’s profile uses the 14 native speech shapes. Her brows lift as a reply begins and the smile softens on closed and rounded sounds. The first four seconds of June_Anim loop while listening. Three four-second gesture sections alternate while talking. She finishes the current gesture before returning to the listening pose. Existing shorter breathing clips retain their own playback.

For paired speech and timing, run the service in `Deployment/kokoro-align` with its locked dependencies and model files available. Use a single worker so requests share one in-memory cache. The example assumes the service and game run on the same private machine.

```sh
# From Deployment/kokoro-align
KOKORO_THREADS=8 uvicorn app:app --workers 1 --host 127.0.0.1 --port 13400
```

Set `JUNE_VOICE_URL=http://127.0.0.1:13400` when launching the game. This sets both `KOKORO_SERVER_URL` and `KOKORO_ALIGNER_URL`. Leave it unset to keep separate endpoints. For a remote service, use a private tunnel. Warm the selected voice before measuring interactive latency. The health check alone does not load the model.

The WAV and alignment endpoints reuse a single synthesis when text, voice and speed match and the second endpoint arrives within three seconds of synthesis. The service drops the pair after one match and prunes expired entries on the next request. It holds at most four unpaired results. Run `HF_HUB_OFFLINE=1 python -m unittest test_app` in the service directory for the pairing tests.

## Spoken turns from a Pixel Streaming visitor

The game host's capture device and the visitor's microphone can be on different machines. To pass final speech recognition results into the running game, set `MHLLM_TRANSCRIPT_DIR` to an absolute, fresh, private directory before launching the renderer. Start one bridge and one game per directory. This option is disabled by default. An absent directory or a pending visitor.utf8 at startup also disables it. On Linux a directory created with `mktemp -d /dev/shm/june.XXXXXXXX` keeps the handoff in memory.

The trusted speech bridge must publish one nonempty UTF-8 transcript at a time with a maximum size of 2048 bytes. Write a temporary file in the same directory, close it and rename it to `visitor.utf8` atomically. Only the bridge and game account should be able to write to this directory. Never allow a remote client to choose a filesystem path. Do not send partial transcripts. Wait until the game consumes the pending file before publishing the next utterance.

The renderer checks every 20 ms on the game thread, removes the file before delivery and calls `SubmitTranscribedText`. The usual silence checks, opening sequence and conversation handling still apply. A deleted file signals consumption only. Check the actual model response and audible output separately. Clean up the private directory when both processes exit.

For latency testing, record both directions in the same audio stream. Measure the gap from the visitor's last voiced sound to the first audible sound from June. Include recognition, the model, synthesis and playback. Warm up the model and speech services before the session and report cold starts separately. Keep the voice prompt short and preserve the previous topic for follow-up questions. Do not infer interactive latency from the WAV request alone.

### Private hold-to-talk player

For a private session, run the game and the Python bridge as the same Linux user. Each game instance needs its own inbox and ports. Keep signalling, speech and chat on loopback. Set `JUNE_BRIDGE_TOKEN` in the bridge environment to the transcription worker's bearer credential. The default worker accepts a mono 16 kHz PCM16 WAV at `http://127.0.0.1:15880/transcribe` and returns JSON with a `text` field. The older unauthenticated test recognizer is separate. Chat and synthesized speech still use the game's own configuration.

Start the June signalling service with the player on 18090 and the streamer's WebSocket on 18091. Set the existing authenticated speech and chat relay URLs for the game. In a shell with the credential available, launch the renderer and the wrapper with the same inbox. For example, from the repository root or a private stage containing these files, use the following commands with the path to your private package.

~~~sh
export MHLLM_TRANSCRIPT_DIR="$(mktemp -d /dev/shm/june.XXXXXXXX)"
env -u JUNE_BRIDGE_TOKEN bash Deployment/bay07/run-june.sh /path/to/Linux/MetaHumanLocalLLM.sh \
  -RenderOffscreen -Unattended -NoSplash -nohmd -AudioMixer \
  -PixelStreamingURL=ws://127.0.0.1:18091 -PixelStreamingEncoderCodec=VP8 &
game=$!
python3 Deployment/bay07/june_mic.py
~~~

For a remote visitor, forward ports 18090 and 18092 on a private SSH connection and establish the WebRTC media path separately. Keep the same local port numbers. Open the printed private link, including the fragment. The wrapper loads the existing player in a frame, with microphone access confined to the wrapper. The session link authorizes one renderer until this process stops. Keep it private. Refreshing the page clears access. Reopen the original link to reconnect.

Select **Enable voice** and grant microphone permission. This opens and immediately closes a test track. Hold the button, or focus it and hold Space or Enter. Speak when the status changes to Listening. Release to send. Escape or Cancel discards the turn before delivery, including during transcription. Audio between 0.2 and 15 seconds goes to the worker only on release. Switching tabs cancels recording. **Voice off** closes the audio context. The status “Sent” confirms that a transcript entered the inbox. Verify the game consumes it and answers before ending the session.

At the end, stop the bridge and game, check the child game process has exited and remove the empty inbox. Shut down the dedicated signalling service and forwards. This wrapper is for one trusted visitor. Use a separately authenticated service for public or multi-tenant use.

### Optional voice error reports

The private Pixel Streaming wrapper can offer a one-time report for microphone setup or speech handoff failures. Reporting stays off when the operator omits either `JUNE_OFFER_REPORTS=1` or the public Avatar project address in `AVATAR_SENTRY_DSN` from the bridge process. Keep both out of the player page. A repository variable must be mapped into the private bridge runtime separately. Never put a Sentry authentication token here.

Only **Share once** sends that specific code. **Dismiss** sends nothing. Each code has at most one attempt per bridge session, without retries or redirects. Sentry sees the server address and receives a fixed category, time, random event ID, error level and platform. The report excludes raw errors, speech, transcripts, game frames, addresses supplied by the browser and account data. This feature covers the private microphone wrapper only. Native Unreal crash collection and the standalone game remain off. Check disclosures before enabling the offer.

### Repeatable checks

Run `python3 -m unittest discover -s Deployment/bay07 -p 'test_june_mic.py'` for offline HTTP tests. For a browser and real recognition test, use Chrome, Node.js and Playwright on a machine with access to the loopback worker. Choose a short mono 16-bit WAV that you have permission to transcribe.

~~~sh
NODE_PATH=/path/to/Companion-Avatar/node_modules \
  node Deployment/bay07/verify_mic.cjs /path/to/question.wav /path/to/follow-up.wav
~~~

The browser uses each file as a simulated microphone, never the hardware input. It loads an isolated wrapper on port 18952, blocks the player and confirms that tracks close and each transcript reaches a temporary inbox. `JUNE_TEST_PORT` and `JUNE_STT_PORT` override the wrapper and recognizer ports for this check. Output includes transcripts. Keep it private. The release-to-inbox time excludes game, model, synthesis and playback latency.


## June 1.2 source review and release hold

June 1.2 labels this Avatar experience. CI-MetaHuman still declares project version 0.1.1 for its existing marketplace entry and Unreal Engine 5.8. No change to the repository license or marketplace listing is implied. Keep Linux and Windows packages, cooked content, containers and Pixel Streaming endpoints private until distribution and end-user terms receive separate review.

Run these commands from the project root on a clean local checkout with the June changes applied.

```bash
python3 Scripts/june_source.py
node --test Deployment/bay07/test_june_reports.cjs
python3 -m unittest discover -s Scripts -p test_june_source.py
python3 -m unittest discover -s Deployment -p test_june_player.py
python3 -m unittest discover -s Deployment/bay07 -p test_june_mic.py
python3 Deployment/stage_layout.py --check
```

The first command validates the allowlisted source overlay in memory. For a private handoff, use `umask 077` and explicitly add `--output /private/path/june-1.2-source.zip` to that command. It refuses to replace an existing file. Inspect the archive before sharing. Start with a separate clean checkout at the commit identified in JUNE-REVIEW.txt, extract into that checkout and verify SHA256SUMS before building. The overlay omits the engine, assets and application packages. Obtain the base project, licensed build inputs and June model separately. Review the repository notices and Bay 07 credit.

For a private Pixel Streaming smoke test, match the game resident and signalling build argument to June. Rebuild the signalling player from its original page whenever changing the resident or privacy URL. The patcher refuses an already patched page with a stale disclosure. Verify the notice and privacy link, connect one visitor over an authenticated route, test denied microphone access and cancellation, then confirm a single committed turn reaches the intended renderer. Test interruption, reconnect and session teardown. Capture first-turn and subsequent end-of-speech to audible-response times separately. A passing source check provides no measured latency or GPU compatibility result.
