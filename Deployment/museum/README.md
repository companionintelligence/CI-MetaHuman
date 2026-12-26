# June's computer museum for Unreal

Run an optional private desktop tour in Unreal Editor game mode. The four decades share Companion Avatar's geometry, textures, object coordinates and exhibit notes. The regular resident and map remain independent. The museum uses a prepared June rig. Its presentation uses display materials with baked vertex shading and dynamic signs. Guide speech drives jaw movement, with blinking and a short breathing loop.

| Room | Exhibits | Action |
| --- | --- | --- |
| 1960s | IBM 1401, 2401, 1402 and 1403 | Wind and stop the tape reels |
| 1970s | Cray-1, Altair 8800, Apple II with IBM 5110, VAX-11/780 | Start and stop the Altair program |
| 1980s | Commodore 64, Amiga 500, MicroVAX II and Macintosh | Start and stop the Amiga demo |
| 1990s | NeXT, Pentium PC, iMac G3 and ThinkPad | Simulate connecting and disconnecting |

Use **Room** to return to June. **Next exhibit** and **Previous** focus the camera and display the exhibit notes. Select a decade to start a fresh conversation. The action button switches to that room's interactive machine. In offline mode, type a machine name and press Enter to jump to it.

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
