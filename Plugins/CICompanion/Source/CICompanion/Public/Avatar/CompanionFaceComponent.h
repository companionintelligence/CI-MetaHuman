#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Avatar/CompanionEmotionState.h"
#include "Avatar/CompanionGazeState.h"
#include "Avatar/FaceProfile.h"
#include "Avatar/CompanionFaceFrames.h"
#include "Voice/VisemePlanner.h"
#include "CompanionFaceComponent.generated.h"

class FCompanionLiveLinkFaceSource;

class USkeletalMeshComponent;

// Drives a character's face by writing morph-target weights directly.
//
// Why direct morph targets rather than the existing OnSetVisemeWeights Blueprint event:
// AMetaHumanCompanionCharacter only fires BlueprintImplementableEvents, which do nothing unless
// a hand-authored BP_CompanionCharacter subclass wires them to a rig. The diorama map is authored
// headlessly by Python in a CONTENT-ONLY project (HANDOFF.md Lesson 6) that cannot reference
// plugin C++ or carry a Blueprint at all. Since the resident's 15 visemes are real morph targets
// (not merely PoseAsset entries), a plain C++ component can move the face with no Blueprint, no
// AnimBP node and no Control Rig — which is the only route that survives that constraint.
UCLASS(ClassGroup = (MetaHumanLLM), meta = (BlueprintSpawnableComponent))
class CICOMPANION_API UCompanionFaceComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UCompanionFaceComponent();

	// The mesh whose morph targets are driven. Safe to pass null; the component simply idles.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void SetTargetMesh(USkeletalMeshComponent* InMesh);

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	USkeletalMeshComponent* GetTargetMesh() const { return TargetMesh; }

	void SetProfile(const FFaceProfile& InProfile);
	const FFaceProfile& GetProfile() const { return Profile; }

	// Applies a set of simultaneously-active visemes (coarticulation: overlapping shapes sum).
	// Every curve the profile knows about is zeroed first, so a shape can never stick on when
	// the next frame stops mentioning it.
	void ApplyVisemes(const TMap<EViseme, float>& Weights);

	// Escape hatch for callers that already speak the rig's own curve names (e.g. emotion poses).
	void ApplyCurves(const TMap<FName, float>& Curves, bool bExternalSpeech = false);

	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void ClearFace();

	// Deliver a ci.face.v1 snapshot at the audio playback cursor. A stop frame
	// removes the overlay without stopping ordinary speech or animation.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	bool ApplyFaceFrame(const FString& Json);

	// Call only when changing sessions. Stops within a session must retire their generation.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void ResetFaceFrames();

	// Static subject properties include ARKit channels absent in the native viseme set.
	TArray<FName> LiveLinkChannels() const;

	// How many of this profile's curves actually exist on the bound mesh. This is deliberately
	// exposed rather than assumed: a rig that has these names in the editor can still ship
	// without them if morph targets are stripped at import/cook, and the failure is silent —
	// SetMorphTarget on an unknown name is a no-op, so the face just never moves.
	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	int32 GetResolvedCurveCount() const { return ResolvedCurveCount; }

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	int32 GetProfileCurveCount() const { return CachedAllCurves.Num(); }

	// Native profile curves cleared each frame. Live Link also publishes additional wire channels.
	const TArray<FName>& GetProfileCurves() const { return CachedAllCurves; }

	// Viseme-layer gain and pose cap (see FaceGain / VisemePoseCap below). The constructor reads
	// MHLLM_FACE_GAIN / MHLLM_FACE_POSE_CAP with the 3.0 / 2.0 defaults tuned for Nia's subtle CC
	// morphs; UCompanionFaceSubsystem overrides them from the resident's FaceGain= / FacePoseCap=
	// tags when the env var is not set, because full-range ARKit shapes at 3.0 double the jaw.
	// Non-positive values are ignored rather than zeroing the mouth.
	void SetFaceGain(float InGain) { if (InGain > 0.0f) { FaceGain = InGain; } }
	void SetVisemePoseCap(float InCap) { if (InCap > 0.0f) { VisemePoseCap = InCap; } }
	float GetFaceGain() const { return FaceGain; }
	float GetVisemePoseCap() const { return VisemePoseCap; }

	// THE SINK. By default the composed face is written as morph-target weights on the target mesh
	// (CC and MPFB faces). A MetaHuman face (Eliza, Phase M) is moved by RigLogic instead, so for her
	// the frame is published as a Live Link subject that the face's ABP_MH_LiveLink remaps through
	// PA_MetaHuman_ARKit_Mapping (see FCompanionLiveLinkFaceSource). FaceMesh is the MetaHuman's
	// "Face" component: resolution is checked against the mapping's poses, and survival against the
	// CTRL_expressions_* curves its anim instance produces. Call after SetProfile.
	void SetLiveLinkSink(TSharedPtr<FCompanionLiveLinkFaceSource> InSink, USkeletalMeshComponent* InFaceMesh,
		const FString& InPoseAssetPath);
	bool IsLiveLinkSink() const { return LiveLinkSink.IsValid(); }
	const FString& GetLiveLinkPoseAssetName() const { return LiveLinkPoseAssetName; }

	// Cycles every viseme in turn, holding each for SecondsPerViseme. This is the milestone-1
	// proof that the whole face path works end-to-end in a COOKED Linux build, before any TTS
	// exists: cook it, capture frames, and look at the mouth.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void StartSelfTest(float SecondsPerViseme = 0.4f);

	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void StopSelfTest();

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	bool IsSelfTesting() const { return bSelfTesting; }

	// Speaks a planned viseme track (see FVisemePlanner). Replaces any track already playing, so a
	// new reply interrupts the old one rather than the two summing into mush.
	//
	// StartOffsetSeconds enters the track partway through, for the case where the AUDIO began
	// before the track was ready — waiting on the phoneme aligner, typically. Without it the whole
	// mouth would run late by exactly however long the wait was, which is the drift the alignment
	// was fetched to remove.
	void PlayVisemeTrack(const TArray<struct FVisemeSpan>& Track, float StartOffsetSeconds = 0.0f);

	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void StopSpeaking();

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	bool IsSpeaking() const { return bSpeaking; }

	// Involuntary blinking. Cheap, and its absence is precisely what makes an otherwise good
	// render read as a mannequin — a still face with open eyes looks dead in a way a viewer
	// notices immediately even when they cannot say why.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void SetBlinkEnabled(bool bEnabled);

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	bool IsBlinkEnabled() const { return bBlinkEnabled; }

	// Sets the sustained emotional bias, blended in over ~0.4s and held for the utterance.
	//
	// This is NOT one of the shapes speech selects between: it is composited ON TOP of the visemes,
	// on curves the profile deliberately keeps disjoint from them (brow, cheek, eye). An emotion
	// that competed with speech for the same curves would smear every word she said, and swapping
	// wholesale between "talking" and "feeling" is what makes a driven face read as a puppet.
	// Ignored entirely when emotion is disabled — see SetEmotionEnabled.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void SetEmotion(EEmotionType Emotion, float Intensity = 1.0f);

	// Begins letting go: holds the expression for HoldSeconds, then blends back to neutral. Called
	// automatically when an utterance ends, so an expression cannot latch on for the session.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void ReleaseEmotion(float HoldSeconds = 1.2f);

	// Drops the expression immediately, with no blend.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void ResetEmotion();

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	EEmotionType GetEmotion() const { return Emotion.GetEmotion(); }

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	float GetEmotionWeight() const { return Emotion.GetWeight(); }

	// Kill switch, resolved from MHLLM_EMOTION at construction and overridable at runtime. Turning
	// it off also drops whatever is currently on the face, since a disabled subsystem that leaves
	// its last frame latched on the mesh is indistinguishable from one that is still running.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void SetEmotionEnabled(bool bEnabled);

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	bool IsEmotionEnabled() const { return bEmotionEnabled; }

	// Where the eyes point. Until this landed, FFaceProfile::GazeCurves were declared on both rigs,
	// zeroed every single frame by the driver, and written by nothing — so the face could talk and
	// emote while staring straight through the viewer. See FCompanionGazeState for why that is the
	// most visible defect a video-call framing can have.
	//
	// Plain C++ rather than a UFUNCTION: EGazeMode is a nested enum class, which UHT cannot reflect,
	// and this project has no Blueprints to call it from in any case (ARCHITECTURE.md §3).
	void SetGazeMode(FCompanionGazeState::EGazeMode InMode);

	FCompanionGazeState::EGazeMode GetGazeMode() const { return Gaze.GetMode(); }

	// Current aim in normalised eye-space, X = her right, Y = up. Exposed for specs and the
	// diagnostics line rather than for gameplay.
	FVector2D GetGazeAim() const { return Gaze.GetAim(); }

	// Pins the gaze RNG so a spec can assert on a real sequence instead of only on bounds.
	void SetGazeSeed(int32 Seed) { Gaze.SetSeed(Seed); }

	// Kill switch, resolved from MHLLM_GAZE at construction. Turning it off recentres the eyes
	// rather than leaving them latched wherever the last saccade happened to land.
	UFUNCTION(BlueprintCallable, Category = "MetaHumanLLM|Face")
	void SetGazeEnabled(bool bEnabled);

	UFUNCTION(BlueprintPure, Category = "MetaHumanLLM|Face")
	bool IsGazeEnabled() const { return bGazeEnabled; }

	// Advances every channel by one frame and returns the curve set they compose to: speech (or the
	// self-test) underneath, blink and the emotional bias on top.
	//
	// Public and separate from TickComponent purely so the COMPOSITING ORDER is testable — it
	// touches no mesh, no world and no tick group, which is what lets the whole face pipeline be
	// exercised headlessly in CI rather than only by looking at a cooked build.
	TMap<FName, float> ComposeFrame(float DeltaTime);

	// Snapshot for ClearFace. Preserve the eyelids, gaze and expression without advancing time.
	TMap<FName, float> ComposeWithoutSpeech() const;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	FCompanionFaceFrames FaceFrames;
	TMap<FName, float> SavedExtraTargets;
	TMap<FName, float> NativeCurves;
	bool bPreserveArticulation = false;
	void PublishFrame();
	void WriteCurves(const TMap<FName, float>& Curves);

	// Counts how many profile curves the bound mesh actually provides, and logs the missing ones
	// once. Called on bind rather than per frame.
	void ResolveCurvesAgainstMesh();

	// Advances the blink clock and returns the current eyelid closure, 0..1.
	void TickBlink(float DeltaTime);
	float BlinkWeight() const;
	void AddExpressionAndEyes(TMap<FName, float>& Curves) const;

	// Tears down the speech state WITHOUT touching the mesh, and starts the emotion decay. Split
	// out of StopSpeaking so the end-of-track case inside ComposeFrame does not write the face
	// mid-composition and then have the caller write it again on the same frame.
	void EndSpeech();

	UPROPERTY(Transient)
	TObjectPtr<USkeletalMeshComponent> TargetMesh;

	FFaceProfile Profile;

	// Profile.AllCurves() computed ONCE per profile rather than per frame.
	//
	// AllCurves builds a TSet and then flattens it to a TArray, and ApplyCurves calls it to zero the
	// face on every write. That was tolerable while the idle path skipped the write entirely, but
	// gaze moves the eyes continuously — so from now on there is essentially always something on the
	// face and the write happens every single frame, forever. Rebuilding the set 60 times a second
	// to produce a value that only changes when the profile does is pure waste on the game thread.
	TArray<FName> CachedAllCurves;

	int32 ResolvedCurveCount = 0;

	bool bSelfTesting = false;

	// Survival instrumentation: what ApplyCurves last wrote, checked a frame later by
	// SampleSurvival() to see whether the mesh still holds it after its own animation ran.
	void SampleSurvival();
	// Gain applied to the VISEME layer only (see ComposeFrame). Env-tunable via MHLLM_FACE_GAIN so
	// a rig with subtler or stronger morphs can be dialled without a rebuild. Deliberately not
	// applied to blink, gaze or emotion, whose weights are authored in their own ranges.
	float FaceGain = 1.0f;

	// Ceiling on the STRONGEST curve of a composed viseme pose, after gain. Overlapping visemes
	// each clamp to 1.0 independently, so without this a two-viseme frame asks the rig for gain x
	// two full shapes at once and tears. Tunable via MHLLM_FACE_POSE_CAP.
	float VisemePoseCap = 2.0f;

	// Live Link sink state (Phase M). Empty for the morph sink.
	TSharedPtr<FCompanionLiveLinkFaceSource> LiveLinkSink;
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMeshComponent> LiveLinkFaceMesh;
	FString LiveLinkPoseAssetName;
	// Last jawOpen pushed, for the FACESURVIVE check on the next tick.
	float LastPushedJawOpen = 0.0f;
	bool bLiveLinkSurvivalLogged = false;
	double LastLiveLinkSurvivalLog = 0.0;

	FName LastWrittenCurve;
	float LastWrittenWeight = 0.0f;
	float SelfTestSecondsPerViseme = 0.4f;
	float SelfTestElapsed = 0.0f;

	TArray<FVisemeSpan> SpeechTrack;
	bool bSpeaking = false;
	float SpeechElapsed = 0.0f;

	bool bBlinkEnabled = true;
	float BlinkTimer = 0.0f;
	float NextBlinkIn = 3.0f;
	float BlinkProgress = -1.0f;	// <0 == eyes open

	FCompanionEmotionState Emotion;
	bool bEmotionEnabled = true;

	FCompanionGazeState Gaze;
	bool bGazeEnabled = true;

	// Whether the last frame actually wrote curves. The idle path deliberately does not touch the
	// mesh when there is nothing to show, so this exists to guarantee ONE final zeroing pass on the
	// way into idle — without it the last expression would stay latched on the mesh forever, which
	// is the same trap FFaceProfile::AllCurves() documents for blink.
	bool bFaceWritten = false;
};
