#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "JuneMuseumSubsystem.generated.h"

class ACameraActor;
class UCompanionFaceComponent;
class UGroomComponent;
class UProceduralMeshComponent;
class SEditableTextBox;
class FJsonObject;
class IHttpRequest;

/** Optional local development tour. No museum dependencies in the regular stage's gameplay. */
UCLASS(BlueprintType)
class UJuneMuseumSubsystem final : public UTickableWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UJuneMuseumSubsystem, STATGROUP_Tickables); }

    // Call on the playback cursor from a Blueprint or a game-thread audio host.
    UFUNCTION(BlueprintCallable, Category = "June|Face")
    bool ApplyFaceFrame(const FString& Json);
    UFUNCTION(BlueprintCallable, Category = "June|Face")
    void ResetFaceFrames();
private:
    UPROPERTY(Transient)
    TObjectPtr<UCompanionFaceComponent> GuideFace;
    float SpeechAccent = 0;
    void UpdateFace(float Mouth, bool bPlaying, float DeltaTime);
    struct FPart
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        FString Kind, Drive;
        FVector Axis;
    };
    TArray<FPart> Parts;
    TSharedPtr<FJsonObject> Catalogue;
    TSharedPtr<FJsonObject> Current;
    TWeakObjectPtr<ACameraActor> Camera;
    TWeakObjectPtr<USkeletalMeshComponent> Guide;
    TWeakObjectPtr<UAudioComponent> Speech;
    TWeakObjectPtr<AActor> Stand;
    TSharedPtr<class FJunePocket> Pocket;
    TSharedPtr<class FJunePocketNative> NativePocket;
    TSharedPtr<SWidget> Panel;
    TSharedPtr<SEditableTextBox> Input;
    TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> Pending;
    TArray<float> Envelope;
    FString Answer, Status, Session, Action;
    int32 Era = -1, Item = -1, Serial = 0;
    float Age = 0, Moment = 0, NextFrame = 0, SpeechTime = 0;
    int32 Phase = 0;
    void Walkthrough();
    TWeakObjectPtr<UGroomComponent> Hair;
    FString HairStyle;
    bool bHairReel = false;
    bool bSpringFallback = false;
    int32 ReelFrame = -90;
    double ReelReadyAt = 0;
    float HairSway = 0, HairSpeed = 0;
    FQuat LastHead = FQuat::Identity;
    void ApplyHair();
    void UpdateHair(float DeltaTime);
    void CaptureHair();
    void StreamHair();
    bool SwitchLiveRoom(int32 Index);
    TSharedPtr<struct FJuneStream> Stream;
    void PoseHair(float T, bool Probe);
    TSharedPtr<struct FJuneHairBenchmark> HairBenchmark;
    bool bRunning = false;
    bool bLive = false;
    bool bStill = false;
    bool bRigAdjusted = false;

    void Attach();
    void Enter(int32 Index);
    bool Build();
    void Inspect(int32 Index);
    void Toggle();
    void Ask(FString Question);
    void Cancel();
    bool Play(const FString& Wave);
    bool PlaySamples(const uint8* Data, int32 Bytes, int32 Rate);
};
