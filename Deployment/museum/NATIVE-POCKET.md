# June's on-device museum guide

Use this private Linux x86-64 build to talk to the articulated June in any of the four museum rooms. It runs Liquid AI's LFM2.5-VL-450M text model on the CPU in the game process. Flite produces the voice in memory. Unreal plays the PCM through June's existing mouth and expression mixer. No account, browser, GPU inference service, HTTP listener or local model daemon is needed. The rendered museum still requires a suitable graphics device.

## Start a prepared game

Run the launcher from this repository. Pass the absolute path to the game's executable under `MetaHumanLocalLLM/Binaries/Linux`.

```sh
python3 Deployment/museum/launch_native.py --game "$GAME" --room 2 --voice slt
```

Use room 0 for the 1960s, 1 for the 1970s, 2 for the 1980s or 3 for the 1990s. Try `--voice rms` for a second speaker. The launcher checks the local receipt and disables the normal Companion and Hub agents. It selects `-JuneMuseum -PocketNative` and adds `-PocketVoiceRMS` for RMS. Never enable a second chat provider in this profile.

1. Pick an exhibit and read its notes. Type a short question and press **Ask June**. Return to **Room** to watch June speak.
2. Ask a follow-up. The model retains up to four exchanges in memory. Changing decades or pressing **Reset chat** clears local history. The input limit is 320 characters.
3. **Stop** cuts off playback and discards any pending response. Interrupting generation resets the model history. An unavailable voice leaves captions usable. An unavailable model displays an error and does not send the question elsewhere.

This version supports typed questions and spoken responses. It has no microphone, portrait synthesis, camera or vision model. For the separate animated portrait and still-image client see [Pocket gallery](POCKET.md). Exhibit notes ground a small generative model. It can still misstate facts. The short English support check is not equivalent to the full Companion crisis-response system. Leave this build private pending safety and release review.

## Prepare a private package

Use a fresh [museum staging project](README.md#create-a-private-staging-copy) with its Gallery assets. Keep these third-party files outside source control. Use a trusted build of the corresponding Companion Avatar `packages/pocket-native` C interface. Select a Linux toolchain compatible with the game distribution.

| Input | Expected version |
| --- | --- |
| Language model | [LFM2.5-VL-450M-Q4_K_M.gguf](https://huggingface.co/LiquidAI/LFM2.5-VL-450M-GGUF/tree/1abed04b6fe71314d8c446a1371c03d7c332266d) and its unmodified [LFM Open License](https://huggingface.co/LiquidAI/LFM2.5-VL-450M-GGUF/blob/1abed04b6fe71314d8c446a1371c03d7c332266d/LICENSE) |
| Text runtime | [llama.cpp](https://github.com/ggml-org/llama.cpp/tree/1579b02545274244eb159d204218d8dfab37baf0) with its [MIT license](https://github.com/ggml-org/llama.cpp/blob/1579b02545274244eb159d204218d8dfab37baf0/LICENSE) |
| Speech | [Debian libflite1 2.2-5 amd64](https://packages.debian.org/bookworm/libflite1) and [notices](https://metadata.ftp-master.debian.org/changelogs/main/f/flite/flite_2.2-5_copyright) inside the package. The target needs the ALSA runtime. |

Build the C interface and extract the verified Debian package into your work directory. The scripts have no download step.

```sh
cmake -S "$AVATAR/packages/pocket-native" -B "$WORK/build" \
  -DCMAKE_BUILD_TYPE=Release -DLLAMA_CPP_DIR="$LLAMA"
cmake --build "$WORK/build" --target pocket_native -j 8
echo "bfa8c591f1b47730b30b372ec38e02918a1c9795eada67684e1746390ad2f061  $FLITE_DEB" | sha256sum -c -
dpkg-deb -x "$FLITE_DEB" "$WORK/flite"
sha256sum "$WORK/build/libpocket_native.so"
```

Use the SHA-256 from your trusted runtime build receipt as `RUNTIME_SHA`. The packer pins the other files independently and rejects occupied destinations.

```sh
python3 Deployment/museum/pack_native.py --project "$PROJECT" \
  --model "$MODEL" --license-file "$LIQUID_LICENSE" --llama "$LLAMA" \
  --flite "$WORK/flite" --runtime "$WORK/build/libpocket_native.so" \
  --runtime-sha "$RUNTIME_SHA"
```

Build and cook after staging. The packer creates an ignored `Source/MetaHumanLocalLLM/PocketNative.local` marker last. It opts a Linux Game target into staging eleven loose files, including the model, the manifests and notices, the inference library and both voices. The ordinary Shipping build excludes the native model code. This package selection never enables the development HTTP or webcam client in Shipping. Retain the existing project notices too. Review the LFM commercial terms, including the revenue threshold, and the distribution terms of every component before public release.

## Verify a model build

Run `python3 -m unittest discover -s Deployment/museum` from the repository root. For a real inference test in a prepared Linux editor project, run the following in a private copy. If using a game instance for editor QA, ensure that the project's GameFeatureData scan rule is active in game mode. Use `bIsEditorOnly=False` for that rule in the disposable QA configuration.

```sh
MHLLM_COMPANION=0 MHLLM_MUSEUM_LIVE=0 MHLLM_OPENING_SHOT=0 \
  "$EDITOR" "$PROJECT/MetaHumanLocalLLM.uproject" /Engine/Maps/Entry \
  -game -NullRHI -NoSound -DisablePython -NoHMD -NoAnalytics -Unattended \
  -ExecCmds="Automation RunTests CI.Museum.Pocket+CI.Museum.OnDevice; SoftQuit"
```

`CI.Museum.OnDevice.Model` needs the real model and both voices. It checks two turns per voice, cancellation, support handling and actual non-silent PCM. The separate `-PocketNativeQAExport` flag writes those synthetic fixtures to `Saved/PocketQA`. The test records `ready_ms` from model creation or question submission to generated PCM. Add `first_sound_ms` for the lead-in to the first non-silent sample. This measures neither full game startup nor physical speaker latency. Verify the cooked Gallery, visible UI, lip sync, volume, interruption and headset behavior separately.
