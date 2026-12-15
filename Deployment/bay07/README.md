# June in the machine room

June is an opt-in Microsoft Rocketbox operator in the existing LONGVIEW stage. The mannequin remains the default. This path requires no private MetaHuman export.

The June variant adds a glazed tape library in the rear recess, aluminium drive fronts, vermilion access panels and an observation office. Each new drive copies the complete rotating assembly. Run `python3 Deployment/stage_layout.py --check` to check both layouts for overlaps and lighting.

For a complete room, make a separate copy of the existing prop directory. Run `blender -b -t 2 --python-exit-code 1 --python Deployment/blender/make_period_props.py -- --out /path/to/copy` on that copy. This supplies the original processor, terminals and disk cabinets. Point `MHLLM_GLB_DIR` at the copy for direct editor runs, or set `MHLLM_HOST_PROPS` to the absolute directory on the core2 authoring host. Check for 14 placed props, 36 reel actors, 108 attachments and zero refused slots in `AUTHOR_RESULT.txt`.

1. Prepare June.glb with Companion-Avatar's `scripts/bay07-operator.py` or use `Assets/Apps/Avatar/Bay07/June.glb` from the matching companion-unity scene.
2. Run `blender -b -t 2 --python Deployment/bay07/export_june.py -- /absolute/path/June.glb /absolute/path/june`. Keep NOTICE.txt with the exported FBX and three PNG textures.
3. Follow [stage authoring](../../Docs/BUILD-AND-DEPLOY.md) using `MHLLM_RESIDENT=june` and `MHLLM_JUNE_DIR` set to that absolute export directory on the authoring host. The core2 launcher mounts it read-only as /june. For direct editor calls set the directory inside the container. Use the legacy FBX importer with `-ExecCmds="Interchange.FeatureFlags.Import.FBX 0"`.
4. Inspect AUTHOR_RESULT.txt for JUNE placement, a breathing clip, jaw, smile and blink shapes and all three skinned materials. Cook the authored project with Deployment/Dockerfile and `--build-arg RESIDENT=june`. The cook rejects mixed resident content.
5. Start Companion-Avatar's private Hub launcher on the same host. For speech, set KOKORO_SERVER_URL to a compatible local service. Launch with `Deployment/bay07/run-june.sh /path/to/Linux/MetaHumanLocalLLM.sh -AudioMixer -PixelStreamingURL=ws://127.0.0.1:8888`. Set MHLLM_OPENING_SHOT=0 for a stationary test. For a container, use a private authenticated network and reachable service URLs. Loopback refers to the container itself.

Keep signalling and the stream private. A browser player, relay and application access controls are separate services. The published source kit does not contain these cooked assets. Keep the packaged Linux application private pending review.

For the matching player, pass `--build-arg MHLLM_RESIDENT=june` to Deployment/Dockerfile.signalling. This puts the controls on the right and labels the guide in the HTML disclosure.
