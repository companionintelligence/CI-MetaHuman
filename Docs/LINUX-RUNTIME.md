# Linux runtime build

On Linux, an editor build of the full authoring checkout can fail in EngineWire under UE 5.8.4 Clang. The packaged project only uses CICompanion. To stage it without the optional Vibe and EngineWire editor extensions, run the following from the repository root with Python 3.9 or later.

```sh
python3 Scripts/test_stage_runtime.py
python3 Scripts/stage_runtime.py ../runtime --content /path/to/authored/Content
cd ../runtime
docker build -f Deployment/Dockerfile --build-arg RELEASE=5.8 --build-arg RESIDENT=mannequin -t ci/companion-runtime:5.8 .
```

The destination must be new and outside the checkout. Use the output of [stage authoring](BUILD-AND-DEPLOY.md) with its original map and AUTHOR_RESULT.txt. The Dockerfile verifies the map hash, resident and asset provenance before cooking. Staging copies content into a private build directory. Keep that directory out of source distributions. Build the signalling image from the original checkout as described in [Deployment](../Deployment/README.md).

For Linux automation on the same staged tree, set UE_ROOT to an installed engine directory. Run the editor build and tests before the cook.

```sh
project="$PWD/MetaHumanLocalLLM.uproject"
"$UE_ROOT/Engine/Build/BatchFiles/Linux/Build.sh" MetaHumanLocalLLMEditor Linux Development -Project="$project" -NoHotReload
"$UE_ROOT/Engine/Binaries/Linux/UnrealEditor-Cmd" "$project" \
  -ExecCmds="Automation RunTests MetaHumanLocalLLM;Quit" -nullrhi -unattended -nopause \
  -ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocolEngine.ModelContextProtocolSettings]:bAutoStartServer=False \
  -abslog="$PWD/Automation.log"
```

Require a zero exit, nonzero and equal started and completed counts, and a success for every result. The test named “keeps a blink and gaze intact when the mouth clears mid-frame” covers the new facial behavior without a mesh. The default mannequin has no morph targets. A render test of the face needs separately staged, authorized character content.
