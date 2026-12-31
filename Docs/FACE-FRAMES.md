# Drive June with timed facial controls

The museum uses June's audio cursor for her jaw. An envelope over that signal lifts the brows and cheeks on stressed phrases and eases them down across brief pauses. Her eyelids close quickly and reopen more slowly. This runs locally for the gallery narration and live museum audio. It adds no model request, audio buffer or network listener.

## Play an expression

Send each snapshot on the game thread when playback reaches its offset. In a Blueprint, get the June Museum world subsystem for the current gallery or the resident's Companion Face component. Call **Apply Face Frame** on that one target. Both accept a JSON string and return a Boolean. Other hosts can use `FCompanionFaceFrames` from `Avatar/CompanionFaceFrames.h` and call `BlendInto` on a fresh native pose each frame.

The example lifts June's brows as a reply starts, settles into a softer expression 180 ms later and releases the overlay at 500 ms. Feed one object per call.

```jsonl
{"schema":"ci.face.v1","generation":1,"sample":0,"state":"pose","weights":{"browInnerUp":0.26,"browOuterUpLeft":0.14,"browOuterUpRight":0.09}}
{"schema":"ci.face.v1","generation":1,"sample":4320,"state":"pose","weights":{"cheekSquintLeft":0.10,"cheekSquintRight":0.10,"mouthSmileLeft":0.15,"mouthSmileRight":0.13}}
{"schema":"ci.face.v1","generation":1,"sample":12000,"state":"stop","weights":{}}
```

- Use one receiver per actor. Start each reply with a higher integer generation, from 1 to 2147483647. Sample offsets are integers from 0 to 2147483647 at 24,000 Hz. Convert from played audio time, including pauses and seeks. Queue future frames in the host. The receiver consumes immediately.
- A pose replaces the previous overlay. Omitted channels return to native animation. Empty poses are valid. Samples must increase within a generation. A stop can share the last sample, must have empty weights and retires that generation. A stop can arrive before the first pose.
- Reject malformed data and stale frames without changing the face. The five fields above are mandatory. Use exact lower camel case channel names and numeric strengths in the closed interval from 0 to 1. See the [shared fixture](../Plugins/CICompanion/Source/CICompanion/Private/Tests/FaceFrameConformance.json) for the vocabulary and test sequence.
- Send stop on completion or interruption, including when a source disconnects. Use **Reset Face Frames** only after detaching the old playback source and discarding its queued frames. That call allows generation numbers to start over.

## Rig behavior

| Receiver | Output |
| --- | --- |
| June and ARKit morph rigs | Named ARKit channels. A borrowed target outside the native profile is restored on omission, interruption, reset or stop. |
| MetaHuman Live Link | The subject publishes named channels with missing values set to zero. The standard mapping omits `mouthClose`. Actual deformation depends on the installed mapping and character. |
| Character Creator | Named aliases for supported controls. Inner brow lift drives both inner brow targets. Horizontal gaze accounts for each eye's anatomy. Unsupported channels are ignored. |

Active speech retains articulation and silent closures. Eye closure takes precedence over widening on each side. A valid frame can still target an absent morph. Check the import and the actual rig before claiming visual coverage.

## Check the integration

Use the [staged editor](../Deployment/museum/README.md#create-a-private-staging-copy). Run `Automation RunTests CICompanion.FaceFrames+Companion.Museum.SpeechPose+MetaHumanLocalLLM.Backend.LiveLinkFaceSource` in the Unreal console. The tests replay the shared fixture, check a mesh's morph state, exercise interruption, compare the native envelope at 30 and 120 Hz and round-trip Live Link properties. A rendered museum walkthrough is still needed to judge the character's appearance and end-to-end latency.
