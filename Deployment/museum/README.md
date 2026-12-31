# June's computer museum for Unreal

[Open Pocket Avatar](POCKET.md) in a local Linux Development gallery with a selectable live portrait, multi-turn local text chat, voice playback and one-shot image questions. The linked guide also covers experimental macOS and Win64 Development builds.

[Start June’s private Shipping gallery](GALLERY.md) with the renderer and receiver in parallel, local voice and guided walking.

Run an optional private desktop tour in Unreal Editor game mode. The four decades share Companion Avatar's geometry, textures, object coordinates and exhibit notes. The regular resident and map remain independent. The museum uses a prepared June rig. Its presentation uses display materials with baked vertex shading and dynamic signs. Speech drives the jaw, brows and cheeks alongside blinking and a short breathing loop. [Play timed expressions](../../Docs/FACE-FRAMES.md) from a Blueprint or C++ host.

| Room | Exhibits | Action |
| --- | --- | --- |
| 1960s | IBM 1401, 2401, 1402 and 1403 | Wind and stop the tape reels |
| 1970s | Cray-1, Altair 8800, Apple II with IBM 5110, VAX-11/780 | Start and stop the Altair program |
| 1980s | Commodore 64, Amiga 500, MicroVAX II and Macintosh | Start and stop the Amiga demo |
| 1990s | NeXT, Pentium PC, iMac G3 and ThinkPad | Simulate connecting and disconnecting |

Use **Room** to return to June. **Next exhibit** and **Previous** focus the camera and display the exhibit notes. Select a decade to start a fresh conversation. The action button switches to that room's interactive machine. In offline mode, type a machine name and press Enter to jump to it.

See [Linux NVENC and Shipping scope](../pixelstreaming/JUNE-NVENC.md) for the standard Linux Shipping gallery, its optional local voice and walking bridge, and the separate private QA instrumentation.

## Optional Linux portrait launch

For a local close-up of June, rebuild the Linux Development gallery with the
waves groom and the portrait camera. On a desktop with one RTX 4080 Laptop GPU,
at least 3800 MiB of available VRAM and the NVIDIA Vulkan driver, run this from
the repository root with the absolute path to your trusted packaged game.

```sh
python3 Deployment/museum/launch_portrait.py --game "$PACKAGE/MetaHumanLocalLLM/Binaries/Linux/MetaHumanLocalLLM"
```

Select **Room** to restore the portrait after inspecting an exhibit. This local
profile keeps the normal Vulkan device checks, requests up to 640 MiB of
read-ahead while launching, loads textures up front, and uses one graphics
queue family for both drawing and compute. It disables ray tracing and PSO
pre-caching for this process. Other scenes may use more memory or hitch on
first use. Normal launches, Shipping, XR and Pixel Streaming retain their
existing settings. The helper neither clears caches nor records output.

In a separate two-actor Development benchmark the same queue optimization
reached first textured frame readback in 1.67–1.95 seconds across eight
app-cold runs on this GPU. Four overlapped CPU encoding. That benchmark used
a headless viewport and host-specific CPU affinity. Measure the windowed
launcher independently. These numbers exclude system boot, voice and network
startup.

## Create a private staging copy

Use a clean checkout. The steps below use UE 5.8 on Linux, Blender 5 and Python 3. Set `UE` to the engine root and `WORK` to a new directory outside the checkout. Set `AVATAR` to the Companion Avatar checkout with the museum export tools and `JUNE` to the prepared June.glb for which you have rights. Start the Avatar development server on loopback and install its Playwright Chromium dependency first.

```sh
set -eu
mkdir -p "$WORK/project" "$WORK/author/Content"
(cd "$AVATAR" && node scripts/rooms/export-museum.mjs "$WORK/export" http://127.0.0.1:5173)
rsync -a --exclude=.git --exclude=Binaries --exclude=Saved --exclude=Intermediate \
  --exclude=EngineWire --exclude=VibeUE --exclude=VibeMetaHumans --exclude='*.uproject' ./ "$WORK/project/"
P="$WORK/project/MetaHumanLocalLLM.uproject"
python3 Deployment/museum/stage_editor.py MetaHumanLocalLLM.uproject "$P"
python3 Deployment/museum/pack.py "$WORK/export" "$WORK/project/Content/MuseumData"
blender --background --python Deployment/bay07/export_june.py -- "$JUNE" "$WORK/june"
export MHLLM_JUNE_DIR="$WORK/june"
printf '%s\n' '{"FileVersion":3,"Plugins":[{"Name":"PythonScriptPlugin","Enabled":true}]}' > "$WORK/author/Author.uproject"
EDITOR="$UE/Engine/Binaries/Linux/UnrealEditor-Cmd"
"$EDITOR" "$WORK/author/Author.uproject" -nullrhi -unattended -nosound \
  -ExecCmds="Interchange.FeatureFlags.Import.FBX 0" -ExecutePythonScript="$PWD/Deployment/museum/author.py"
cp -R "$WORK/author/Content/JuneMuseum" "$WORK/project/Content/"
"$UE/Engine/Build/BatchFiles/Linux/Build.sh" MetaHumanLocalLLMEditor Linux Development -Project="$P" -NoHotReload
export MHLLM_COMPANION=0 MHLLM_OPENING_SHOT=0
"$EDITOR" "$P" /Game/JuneMuseum/Gallery -game -JuneMuseum -Windowed -ResX=1280 -ResY=800
```

On a headless Linux Vulkan SM5 development image with an older Mesa driver, a crash in `FVulkanCommandBuffer::BeginDynamicRendering` can occur before the map opens. This per-launch option selects traditional render passes for that simulation.

```sh
-ini:Engine:[SystemSettings]:r.Vulkan.AllowDynamicRendering=0,[SystemSettings]:r.Vulkan.AllowSynchronization2=0
```

The scratch project avoids optional EngineWire and Vibe editor dependencies. The authoring pass verifies the guide's speech and blink targets and saves its skeleton and animation with the map. The packed data uses centimetres. A vertex has three little-endian floats, four linear RGBA bytes and two UV floats. Each section starts with signed 32-bit counts of vertices and indices, followed by vertices and signed 32-bit triangle indices.

## Ask June

The tour is offline by default. Start Companion Avatar's `scripts/rooms/guide-server.mjs` with its authorized inference session and speech worker. Check `http://127.0.0.1:53967/health`. Enable `MHLLM_MUSEUM_LIVE=1` on the game process to send typed questions, the room and a random conversation ID to that local bridge. The client accepts live answers only with `live=true`, `model=qwen4:35b-a3b` and `served=beta-max`. It supports mono 16-bit PCM WAVs and identifies text-only replies. A local help response has a separate path. Only the exact tuple `live=false`, `model=`, `served=local-safety` with nonempty text qualifies. The app shows the text without a model label or audio. When a call fails, browse the exhibit notes or ask again. Changing the exhibit cancels pending speech and rejects late responses. Keep credentials in the bridge. Do not expose the loopback listener to a network.

## Private simulator walkthrough

Start with an empty `Saved/Museum` directory. Add `-MuseumWalkthrough` to the launch command in live mode to run one prepared question, an exhibit close-up and an action per decade. The game exits after the last room. Use `-RenderOffscreen` for a GPU capture or `-nullrhi` for logic and voice only. The latter cannot produce pictures. The walkthrough flag saves private PNG frames and original reply WAVs with game-clock timestamps. No microphone is used. Live, focus, and toggle operations run on the same code paths as the controls.

```sh
python3 -B -m unittest discover -s Deployment/museum
"$EDITOR" "$P" /Game/JuneMuseum/Gallery -nullrhi -unattended -nosound \
  -ExecCmds="Automation RunTests Companion.Museum.GuideRouting; Quit" -TestExit="Automation Test Queue Empty"
python3 Deployment/museum/assemble.py "$WORK/project/Saved/Museum" "$WORK/Unreal-tour.mp4"
```

The FFmpeg helper aligns audio with each reply, requires four complete takes and refuses to replace an existing movie. Check the images, audio and answers before sharing any footage. Treat the generated map, room data, June assets and captured audio as private. This workflow excludes cooked builds, device and headset validation, redistribution and any release licence determination.

## Optional native strand preview

Use an isolated SM6 desktop build and the gallery described above. June's three styles need original, compatible Alembic curves provided separately. The guide remains unchanged when no style is selected. Unsupported styles, a missing asset or a renderer below SM6 keep the original mesh. The three keys are `bob`, `pony` and `waves`.

The exporter checks the known June topology before trimming the rear hair islands on a separate copy. It retains the lashes and expression shapes. Each groom uses centimetres, with its origin at June's Head joint. In the Alembic file X points toward June's face, Y follows the GLB's X and Z points up. Import reflects X for this gallery. Keep the groom at unit scale even when June's animated FBX requires metre compensation.

Run in a new staging directory with `HAIR` pointing at the three validated Alembic files. The normal guide and gallery should already exist.

```sh
mkdir -p "$WORK/hair-author/Content"
blender --background --factory-startup --disable-autoexec --python-exit-code 1 \
  --python Deployment/bay07/export_june.py -- "$JUNE" "$WORK/hair" --groom
cp "$HAIR/bob.abc" "$HAIR/pony.abc" "$HAIR/waves.abc" "$WORK/hair/"
printf '%s\n' '{"FileVersion":3,"Plugins":[{"Name":"PythonScriptPlugin","Enabled":true},{"Name":"HairStrands","Enabled":true},{"Name":"AlembicHairImporter","Enabled":true}]}' > "$WORK/hair-author/Author.uproject"
MHLLM_JUNE_DIR="$WORK/hair" "$EDITOR" "$WORK/hair-author/Author.uproject" \
  -nullrhi -unattended -nosound -ExecCmds="Interchange.FeatureFlags.Import.FBX 0" \
  -ExecutePythonScript="$PWD/Deployment/museum/author_hair.py"
cp -R "$WORK/hair-author/Content/JuneMuseum/Hair" "$WORK/project/Content/JuneMuseum/"
```

For a private Linux Development cook, use `SF_VULKAN_SM6` instead of `SF_VULKAN_SM5` only in the scratch project's Linux settings. Enable `r.SkinCache.CompileShaders=True` and `r.HairStrands.Strands=True`. Add the following packaging entries in the scratch project's existing `[/Script/UnrealEd.ProjectPackagingSettings]` section. Import everything before the cook starts so the asset registry contains the style packages.

```ini
+DirectoriesToAlwaysCook=(Path="/Game/JuneMuseum")
+DirectoriesToAlwaysCook=(Path="/HairStrands/Emitters")
+DirectoriesToAlwaysStageAsNonUFS=(Path="MuseumData")
```

Reimport the grooms in a clean staging project with the current `author_hair.py` and recook. The museum attaches a unit-scale GroomComponent at the Head socket. The attachment uses no skinned GroomBindingAsset. The updated single-group grooms use Niagara Cosserat rods with five substeps, eight iterations, zero guide smoothing, bend stiffness 0.3 and a collision radius parameter of 0.001. The forces are tuned to retain the silhouette of the pre-shaped guides, with reduced gravity (−70 cm/s²), a 95 cm/s lateral breeze and no strand viscosity.

A separate, transient physics asset uses seven spheres attached to Head, Neck and Spine2. Both center and radius are converted through the reference pose so a 100× FBX scale cannot inflate the collider. A null physics asset can cause Niagara to inherit the full skeletal ragdoll. For a contact-free control we explicitly supply an empty asset. Older non-rod assets use the previous whole-groom spring until reimported. Look for `rods=1 simulation=1 spheres=7` and `spring=0` on the MUSEUM_HAIR log line for the new path.

### Matching before and after takes

Run the following in a separate development process per style and decade. Set `GAME` to the staged game executable. Use a fresh, private output directory for each take. The reel disables the museum panel, uses a fixed 30 Hz clock and exits after 240 frames. The PSO setting helps on cold starts where the first frames might otherwise render before June's body material is ready.

```sh
for pair in 0-stock 0-bob 1-stock 1-pony 2-stock 2-waves; do
  folder="$WORK/takes/$pair"
  mkdir -p "$folder"
  MHLLM_COMPANION=0 MHLLM_MUSEUM_LIVE=0 MHLLM_OPENING_SHOT=0 \
    "$GAME" /Game/JuneMuseum/Gallery -JuneMuseum -MuseumHairReel \
      -MuseumRoom="${pair%-*}" -MuseumHair="${pair#*-}" -UserDir="$folder" -SaveToUserDir \
      -RenderOffscreen -vulkan -sm6 -NoHMD -NoSound -unattended -DisableAllScreenMessages \
      -Windowed -ForceRes -ResX=960 -ResY=960 -NoVSync "-ini:Engine:[SystemSettings]:r.PSOPrecaching=0" \
      -ExecCmds="r.SetRes 960x960w,r.MotionBlurQuality 0,r.ScreenPercentage 100,r.HairStrands.LODMode 0,r.AntiAliasingMethod 2"
  mkdir -p "$WORK/pairs"
  ln -s "$folder/Saved/Hair" "$WORK/pairs/$pair"
done
python3 Deployment/museum/compare_hair.py "$WORK/pairs" "$WORK/June-comparison.mp4"
```

Inspect the first frame and both profiles of each take. Assembly requires FFmpeg with drawtext and libx264, rejects missing frames, and leaves existing output files intact. The preview adds no recorded speech or music. Keep the source models, generated assets, binaries and captures private.

### Isolating strand physics and contact

Use the same Development command, including `-MuseumHairReel`, with each row below. Give the left and right takes separate user directories. Append the common flags to both takes and the last column to the left take alone. The short take saves 120 frames. The cyan sphere is a development-only witness with a 3.6 cm radius beside the left ear.

| Pair | Room | Hair | Common flags | Left only |
| --- | --- | --- | --- | --- |
| bob | 0 | bob | | `-MuseumHairRigid` |
| pony | 1 | pony | | `-MuseumHairRigid` |
| waves | 2 | waves | | `-MuseumHairRigid` |
| contacts | 3 | waves | `-MuseumHairShort` | `-MuseumHairNoContact` |
| probe | 3 | bob | `-MuseumHairShort -MuseumHairProbe` | `-MuseumHairGhost` |

Link each take's `Saved/Hair` to its pair name suffixed with `-L` or `-R` in a fresh directory, for example `bob-L`. Run `python3 Deployment/museum/compare_hair.py --physics "$WORK/physics-pairs" "$WORK/physics.mp4"`. Check matching MUSEUM_REEL head positions every 60 frames before interpreting the results. Expect matching camera turns in the style pairs, a change at the shoulders with body contacts enabled, then hair deflection around the marker. In the probe pair both sides draw the marker, but only the right adds its collider to the seven body volumes. These controls show visible contact response. They cannot rule out clipping in every pose.

### Measure a real-time turn

A Development build accepts `-MuseumHairBenchmark -MuseumHairSeconds=16` instead of
`-MuseumHairReel`. Use the same hair name, room and resolution for both passes and
add `-MuseumHairRigid` only to the control. Supply separate user directories and use
`-NoVSync -ExecCmds="t.MaxFPS 0,r.VSync 0,r.ScreenPercentage 100"`. Disable frame
smoothing. The camera and guide repeat the same eight-second turn using elapsed time.

The first eight seconds include a profile and a forward still. After that warm-up
the game buffers wall intervals and UE GPU frame timings independently. Only after
the run ends does it write `Saved/Hair/frame.csv` and `Saved/Hair/gpu.csv`.
GPU interval counts can differ slightly at the sample boundaries. A disjoint
GPU history, fixed-step clock or missing timing data invalidates the result.

For a Linux NVIDIA host, the following commands run both passes serially and
summarize the measured windows. Use a packaged Development executable with
all three prepared grooms. Set the time zone to the one used by nvidia-smi.

```sh
bash Deployment/museum/benchmark_hair.sh "$BIN" "$WORK/waves-rigid" waves rigid 16 1280x720
bash Deployment/museum/benchmark_hair.sh "$BIN" "$WORK/waves-rods" waves rods 16 1280x720
python3 Deployment/museum/benchmark_hair.py --timezone "$TZ" "$WORK/waves-rigid" "$WORK/waves-rods"
```

This measures the offscreen scene without audio, encoder, readbacks or a headset in the timed window.
The device counters include memory used by other processes. Keep the raw captures private.

### Live speech and Pixel Streaming profiling

The optional `-MuseumHairStream` mode runs the Development museum in real time with
a moving camera, guide turns and a private procedural audio source. Add
`-MuseumStride` to enable the [aisle walk](#aisle-walk). The host supplies only
synthesized guide speech. Keep the visitor and their credentials on the
client. Use a private signalling deployment, a private ICE path and a fresh
application-owned directory per process.

Launch the staged build with a cooked gallery and hair. Keep the control and
simulation runs at the same frame cap, resolution and room. Add
`-MuseumHairRigid` to the control command only.

```sh
umask 077
RUN=$(mktemp -d)
echo "$RUN"
SDL_AUDIODRIVER=dummy "$BIN" /Game/JuneMuseum/Gallery -JuneMuseum \
  -MuseumRoom=2 -MuseumHair=waves -MuseumHairStream -UserDir="$RUN" -SaveToUserDir \
  -RenderOffscreen -vulkan -sm6 -AudioMixer -NoHMD -noxr -Unattended -NoVSync \
  -NoSplash -ForceRes -ResX=1920 -ResY=1080 -Windowed -DisableAllScreenMessages \
  -PixelStreamingConnectionURL=ws://127.0.0.1:8888 -PixelStreamingEncoderCodec=VP8 \
  -PixelStreamingWebRTCDisableReceiveAudio=true -PixelStreamingWebRTCFps=30 \
  -ExecCmds="r.ScreenPercentage 100,r.HairStrands.LODMode 0,t.MaxFPS 60"
```

Connect a player with VP8 preferred and confirm decoded video size, video RTP and
Opus audio. The receiving browser's measured frame rate is separate from the
renderer cap. With the game running, pass its private `-UserDir` to the local
[POSIX speech feeder](feed_hair.py). Run this from a second shell on the renderer,
or stream lines to its standard input over SSH. The helper opens no network port.

```sh
python3 -u Deployment/museum/feed_hair.py "$RUN"
```

- Write one JSON object per line. Send `{"action":"start"}` to start a measurement
  after the player connects. Wait for shader compilation and stream warm-up first.
- Send `{"pcm":"…"}` with base64 of actual mono 24 kHz signed little-endian 16-bit
  PCM, without a WAV header. Each decoded chunk must be at most ten seconds long.
  Send phrases as they arrive and keep less than 30 seconds queued. The reply
  acknowledges publication in the inbox. Confirm consumption through the game
  log and independently measure audible onset on the receiving client.
- Send `{"action":"stop"}` after speech finishes. Each window saves wall and GPU
  timings under `Saved/Window-NN`. The window automatically ends after 120 seconds.
  Send `{"action":"quit"}` after the last recording to shut the renderer down.
  Check `MUSEUM_STREAM`, `MUSEUM_PCM`, `MUSEUM_MIX` and `MUSEUM_BENCH` logs for
  markers, observed mixer progress, dropped GPU timing samples and save results.
- The jaw follows speech amplitude with a short allowance for mixer buffering.
  The jaw count measures active game frames, not phoneme alignment. Consumed
  fragments are removed. If interrupted, protect the run directory as private
  until any remaining audio fragments have been removed.

### Aisle walk

Use `-MuseumStride` together with `-MuseumHairStream` and one cooked June
groom (`-MuseumHair=bob`, `-MuseumHair=pony` or `-MuseumHair=waves`). This is
a choreographed walk on the level floor of the four galleries. It assumes
June’s bone names, bind scale and the clear central aisle.

The start marker resets the movement clock. June listens for 1.15 seconds,
takes ten alternating steps over 3.24 metres and stops at 7.55 seconds.
The camera moves from a full figure to a conversational view between 7.65
and 11.35 seconds. Send voice as soon as phrases are ready. The step clock
continues independently of speech. Let the last phrase finish before stopping.

The game evaluates June’s source pose, solves thigh and calf rotation against
fixed foot stations and projects a soft contact patch under each boot. The
groom follows the resulting head socket. Each `MUSEUM_STRIDE t=` line samples
the actual root, head, left ankle and groom anchor every 60 game frames.
Retain the entire line when collecting a log. For a complete visit, run

```sh
python3 Deployment/museum/check_stride.py take.log --window 1
```

Check the sampled root travel, ankle excursion relative to the body and
distance between head and groom anchor. Sparse samples cannot establish foot
lock throughout a stance or detect individual strand intersections. Review
the received video at half speed as well, especially the steps, stop and
transition to close framing. This diagnostic reads game logs only.
