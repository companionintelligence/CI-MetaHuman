# June in the machine room

June is an opt-in Microsoft Rocketbox operator in the existing LONGVIEW stage. The mannequin remains the default. This path requires no private MetaHuman export.

The June variant adds a glazed tape library in the rear recess, aluminium drive fronts, vermilion access panels and an observation office. Each new drive copies the complete rotating assembly. Run `python3 Deployment/stage_layout.py --check` to check both layouts for overlaps and lighting.

For a complete room, make a separate copy of the existing prop directory. Run `blender -b -t 2 --python-exit-code 1 --python Deployment/blender/make_period_props.py -- --out /path/to/copy` on that copy. This supplies the original processor, terminals and disk cabinets. Point `MHLLM_GLB_DIR` at the copy for direct editor runs, or set `MHLLM_HOST_PROPS` to the absolute directory on the core2 authoring host. Check for 14 placed props, 36 reel actors, 108 attachments and zero refused slots in `AUTHOR_RESULT.txt`.

1. Prepare June.glb with Companion-Avatar's `scripts/bay07-operator.py` or use `Assets/Apps/Avatar/Bay07/June.glb` from the matching companion-unity scene.
2. Run `blender -b -t 2 --python Deployment/bay07/export_june.py -- /absolute/path/June.glb /absolute/path/june`. Keep NOTICE.txt with the exported FBX and three PNG textures.
3. Follow [stage authoring](../../Docs/BUILD-AND-DEPLOY.md) using `MHLLM_RESIDENT=june` and `MHLLM_JUNE_DIR` set to that absolute export directory on the authoring host. The core2 launcher mounts it read-only as /june. For direct editor calls set the directory inside the container. Use the legacy FBX importer with `-ExecCmds="Interchange.FeatureFlags.Import.FBX 0"`.
4. Inspect AUTHOR_RESULT.txt for JUNE placement, the 16-second June_Anim clip, FaceProfile=June, native visemes, smile and blink shapes and all three skinned materials. Cook the authored project with Deployment/Dockerfile and `--build-arg RESIDENT=june`. The cook rejects mixed resident content.
5. Start Companion-Avatar's private Hub launcher or the June guide on the same host. The launcher defaults to qwen4:35b-a3b on the loopback pool. Set OLLAMA_MODEL for a different provisioned model. Configure speech as described below. Launch with `Deployment/bay07/run-june.sh /path/to/Linux/MetaHumanLocalLLM.sh -AudioMixer -PixelStreamingURL=ws://127.0.0.1:8888`. Set MHLLM_OPENING_SHOT=0 for a stationary test. For a container, use a private authenticated network and reachable service URLs. Loopback refers to the container itself.

Keep signalling and the stream private. A browser player, relay and application access controls are separate services. The published source kit does not contain these cooked assets. Keep the packaged Linux application private pending review.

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
