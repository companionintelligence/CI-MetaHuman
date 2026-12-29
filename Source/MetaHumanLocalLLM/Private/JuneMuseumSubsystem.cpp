#include "JuneMuseumSubsystem.h"
#include "JuneProbe.h"
#if UE_BUILD_SHIPPING && !JUNE_MUSEUM_SHIPPING_QA && defined(JUNE_NVENC_STAGE) && JUNE_NVENC_STAGE
#define JUNE_LOCAL_VOICE 1
#include "JuneLocalVoice.h"
#else
#define JUNE_LOCAL_VOICE 0
#endif
#include "Audio.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "DrawDebugHelpers.h"
#include "GroomAsset.h"
#include "GPUProfiler.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "GroomComponent.h"
#include "Misc/App.h"
#include "HAL/IConsoleManager.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "HttpModule.h"
#include "ImageUtils.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"
#include "Sound/SoundWaveProcedural.h"
#include "UnrealClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
const FVector HairTestCenter(.2, 10, 3);
constexpr float HairTestRadius = 3.6f;
#if !UE_BUILD_SHIPPING
enum class EJuneSource { Reject, LocalHelp, Qwen };

EJuneSource ClassifyJuneReply(const TSharedPtr<FJsonObject>& Reply)
{
    if (!Reply || !Reply->HasTypedField<EJson::Boolean>(TEXT("live")) ||
        !Reply->HasTypedField<EJson::String>(TEXT("model")) ||
        !Reply->HasTypedField<EJson::String>(TEXT("served")) ||
        !Reply->HasTypedField<EJson::String>(TEXT("answer")) ||
        Reply->GetStringField(TEXT("answer")).TrimStartAndEnd().IsEmpty()) return EJuneSource::Reject;
    const FString Model=Reply->GetStringField(TEXT("model"));
    const FString Host=Reply->GetStringField(TEXT("served"));
    if (!Reply->GetBoolField(TEXT("live")))
        return Model.IsEmpty() && Host==TEXT("local-safety") ? EJuneSource::LocalHelp : EJuneSource::Reject;
    return Model==TEXT("qwen4:35b-a3b") && Host==TEXT("beta-max") ? EJuneSource::Qwen : EJuneSource::Reject;
}
#endif

FString DataPath(const FString& Filename)
{
    return FPaths::ProjectContentDir() / TEXT("MuseumData") / Filename;
}

FVector VectorField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key)
{
    const auto& V = Object->GetArrayField(Key);
    return FVector(V[0]->AsNumber(), V[1]->AsNumber(), V[2]->AsNumber());
}
}

#if !UE_BUILD_SHIPPING || JUNE_MUSEUM_SHIPPING_QA
// The offline reel fixes the timestep and reads back every frame. For performance
// measurements keep the game clock running and defer file I/O until after the turn.
struct FJuneHairBenchmark
{
    FRHIGPUFrameTimeHistory::FState GpuHistory;
    TArray<double> Times, Gpu;
    double Start = 0.0, Last = 0.0;
    int32 Seconds = 16, Pictures = 0, Missed = 0;

    FJuneHairBenchmark()
    {
        FParse::Value(FCommandLine::Get(), TEXT("MuseumHairSeconds="), Seconds);
        Seconds = FMath::Clamp(Seconds, 8, 120);
        Times.Reserve(Seconds * 300);
        Gpu.Reserve(Seconds * 300);
    }

    void DrainGpu(bool Record)
    {
        using EResult = FRHIGPUFrameTimeHistory::EResult;
        uint64 Cycles = 0;
        for (;;)
        {
            const EResult Result = GpuHistory.PopFrameCycles(Cycles);
            if (Result == EResult::Empty) return;
            if (Record)
            {
                if (Result == EResult::Disjoint) ++Missed;
                Gpu.Add(Cycles * FPlatformTime::GetSecondsPerCycle64() * 1000.0);
            }
        }
    }

    void Write(const FString& NameOfFolder = TEXT("Hair"))
    {
        const FString Folder = FPaths::ProjectSavedDir() / NameOfFolder;
        IFileManager::Get().MakeDirectory(*Folder, true);
        auto Save = [&Folder](const TCHAR* Name, const TArray<double>& Data)
        {
            FString Csv(TEXT("milliseconds\n"));
            for (double Ms : Data) Csv += FString::Printf(TEXT("%.6f\n"), Ms);
            return FFileHelper::SaveStringToFile(Csv, *(Folder / Name), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        };
        const bool Saved = Save(TEXT("frame.csv"), Times) && Save(TEXT("gpu.csv"), Gpu);
        JUNE_PROBE(Display, TEXT("MUSEUM_BENCH frames=%d seconds=%.6f gpu=%d disjoint=%d saved=%d"),
            Times.Num(), Last - Start, Gpu.Num(), Missed, Saved);
    }
};
#endif

#if !UE_BUILD_SHIPPING || JUNE_MUSEUM_SHIPPING_QA || JUNE_LOCAL_VOICE
// Level-floor choreography for the museum aisle. The gait clock is driven by
// the recording window, independently of frame rate and incoming speech.
struct FJuneStride
{
    static constexpr double Step = 36.;
    static constexpr int32 Count = 10;
    double Time = 0., Phase = 0., Travel = 0., Weight = 0., Support = 0.;
    int32 Evaluations = 0;
    int32 Steps = Count;
    double Reach = 0.;
    FVector Key = FVector::ZeroVector;
    bool bReported = false;
    bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("MuseumStride"));

    // The floor is an unlit museum texture. Project a soft, footprint-sized
    // contact patch under each boot, reducing its area with foot clearance.
    TWeakObjectPtr<UProceduralMeshComponent> Contact[2];
    void AddContacts(AActor& Stage)
    {
        auto* Mat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/JuneMuseum/M_Overlay.M_Overlay"));
        if (!Mat) return;
        constexpr int32 Size = 64;
        TArray64<uint8> Pixels;
        Pixels.SetNumZeroed(Size * Size * 4);
        for (int32 Y = 0; Y < Size; ++Y)
            for (int32 X = 0; X < Size; ++X)
            {
                const float R2 = FMath::Square((X + .5f) / 32 - 1) + FMath::Square((Y + .5f) / 32 - 1);
                Pixels[(Y * Size + X) * 4 + 3] = uint8(132 * FMath::Square(FMath::Max(0.f, 1.f - R2)));
            }
        auto* Falloff = UTexture2D::CreateTransient(Size, Size, PF_B8G8R8A8, NAME_None, Pixels);
        if (!Falloff) return;
        Falloff->UpdateResource();
        for (auto& Patch : Contact)
        {
            auto* Plane = NewObject<UProceduralMeshComponent>(&Stage);
            Plane->SetupAttachment(Stage.GetRootComponent());
            Plane->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Plane->SetCastShadow(false);
            Plane->RegisterComponent();
            Plane->CreateMeshSection(0, {FVector(-14,-26,0), FVector(-14,26,0), FVector(14,26,0), FVector(14,-26,0)},
                {0,1,2,0,2,3}, {}, {FVector2D(0,0), FVector2D(0,1), FVector2D(1,1), FVector2D(1,0)}, {}, {}, false);
            Plane->CreateDynamicMaterialInstance(0, Mat)->SetTextureParameterValue(TEXT("Image"), Falloff);
            Patch = Plane;
        }
    }

    void ProjectFeet(USkeletalMeshComponent& Mesh)
    {
        for (int32 I = 0; I < 2; ++I)
        {
            if (!Contact[I].IsValid()) continue;
            const FVector Ankle = Mesh.GetSocketLocation(I ? TEXT("RightFoot") : TEXT("LeftFoot"));
            const FVector Toe = Mesh.GetSocketLocation(I ? TEXT("RightToe0") : TEXT("LeftToe0"));
            FVector Point = (Ankle + Toe) * .5;
            Point.Z = -.04;
            Contact[I]->SetWorldLocationAndRotation(Point, FRotator(0., (Toe - Ankle).Rotation().Yaw - 90., 0.));
            Contact[I]->SetWorldScale3D(FVector(1. - .05 * FMath::Clamp(Toe.Z - .5, 0., 9.)));
        }
    }

    static double Ease(double X)
    {
        X = FMath::Clamp(X, 0., 1.);
        return X * X * (3. - 2. * X);
    }

    void Follow(double Clock, AActor& Owner, ACameraActor& Lens)
    {
        Steps = Count;
        Reach = 0.;
        Time = Clock;
        Phase = FMath::Clamp((Clock - 1.15) / .64, 0., double(Count));
        const double Left = Count - Phase;
        Travel = Step * (Phase < 1 ? .5 * Phase * Phase :
            Left < 1 ? Count - 1 - .5 * Left * Left : Phase - .5);
        Weight = Ease(Phase) * Ease(Left);
        Support = FMath::Sin(PI * Phase);
        const double Yaw = 63.;
        const FVector Axis = FRotator(0, Yaw, 0).RotateVector(FVector::RightVector);
        const FVector Origin = FVector(146., -79., .15) + Axis * Travel;
        Owner.SetActorLocationAndRotation(Origin, FRotator(0, Yaw, 0));

        // Steady three-quarter tracking, then approach at eye level once
        // both shoes are planted. Keep the camera inside the 10 m gallery.
        const double Close = Ease((Clock - 7.65) / 3.7);
        const double Orbit = .15 * FMath::Cos(Clock * .47) - .35 * Close;
        const FVector View(-FMath::Cos(Orbit), -FMath::Sin(Orbit), 0);
        const FVector Target = Origin + FVector(0., 13. - 9. * Close, 87. + 52. * Close);
        const double Radius = 322. - 161. * Close + 6. * FMath::Sin(Clock * .5);
        const FVector Eye = Target + View * Radius + FVector(0., 0., 40. - 24. * Close);
        Lens.GetCameraComponent()->SetFieldOfView(63.f - 15.f * float(Close));
        Lens.SetActorLocationAndRotation(Eye, (Target - Eye).Rotation());
    }

    // One foot swings while the other stays at a fixed world station. Lead
    // and closing steps are half strides. Leave a double-support interval.
    double FootStation(int32 Side, double& Swing) const
    {
        const int32 Beat = FMath::Min(Steps - 1, FMath::FloorToInt(Phase));
        Swing = 0;
        if (Beat % 2 != Side) return Beat * Step;
        Swing = FMath::Clamp((Phase - Beat - .063) / .874, 0., 1.);
        return Step * FMath::Lerp(double(FMath::Max(Beat - 1, 0)),
            double(FMath::Min(Beat + 1, Steps - 1)), Ease(Swing));
    }

    // Work in the June mesh's component axes (+Y forward) after the source
    // breathing animation evaluates, before child sockets and skinning.
    void Pose(USkeletalMeshComponent& Mesh)
    {
        auto& Bones = Mesh.GetEditableComponentSpaceTransforms();
        if (Bones.IsEmpty() || Bones.GetData() != Mesh.GetComponentSpaceTransforms().GetData()) return;
        const auto& Ref = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        const int32 Pelvis = Mesh.GetBoneIndex(TEXT("Pelvis"));
        if (!Bones.IsValidIndex(Pelvis)) return;
        const double Scale = Mesh.GetComponentScale().Z;
        const double Height = Bones[Pelvis].GetLocation().Z * Scale;
        if (Height < 80. || Height > 110.) return;
        for (FName Bone : {FName(TEXT("LeftThigh")), FName(TEXT("LeftCalf")), FName(TEXT("LeftFoot")),
                           FName(TEXT("RightThigh")), FName(TEXT("RightCalf")), FName(TEXT("RightFoot"))})
            if (!Bones.IsValidIndex(Mesh.GetBoneIndex(Bone))) return;
        if (++Evaluations == 1 || Evaluations == 60)
            JUNE_PROBE(Display, TEXT("MUSEUM_STRIDE eval=%d n=%d editable=%d pelvis=%d head=%d scale=%.3f"),
                Evaluations, Bones.Num(), Bones.GetData() == Mesh.GetComponentSpaceTransforms().GetData(),
                Mesh.GetBoneIndex(TEXT("Pelvis")), Mesh.GetBoneIndex(TEXT("Head")), Mesh.GetComponentScale().Z);
        if (Evaluations == 1 || Evaluations == 60)
            JUNE_PROBE(Display, TEXT("MUSEUM_STRIDE hip=%s"), *Bones[Pelvis].GetLocation().ToString());
        const FVector Up = FVector::UpVector, Ahead = FVector::RightVector, Across = FVector::ForwardVector;
        const double Wave = FMath::Cos(PI * Phase) * Weight;
        const double Drop = Weight * (3.7 - 2.5 * Support * Support);
        const FVector Shift = (-Up * Drop - Across * (2.1 * Support)) / Scale;
        auto Rotate = [&](int32 Joint, const FQuat& Q)
        {
            if (!Bones.IsValidIndex(Joint)) return;
            const FVector Pivot = Bones[Joint].GetLocation();
            for (int32 I = Joint; I < Bones.Num(); ++I)
            {
                if (I != Joint && !Ref.BoneIsChildOf(I, Joint)) continue;
                auto& B = Bones[I];
                B.SetLocation(Pivot + Q.RotateVector(B.GetLocation() - Pivot));
                B.SetRotation((Q * B.GetRotation()).GetNormalized());
            }
        };
        for (int32 I = Pelvis; I < Bones.Num(); ++I)
            if (I == Pelvis || Ref.BoneIsChildOf(I, Pelvis)) Bones[I].AddToTranslation(Shift);
        const double Look = .27 - .16 * Ease((Time - 7.) / 4.);
        Rotate(Mesh.GetBoneIndex(TEXT("Spine1")), FQuat(Up, .05 * Wave + .27 * Look));
        Rotate(Mesh.GetBoneIndex(TEXT("Neck")), FQuat(Up, .73 * Look + .048 * FMath::Sin(Time * 1.39)));
        Rotate(Mesh.GetBoneIndex(TEXT("Head")), FQuat(Across, .026 * FMath::Sin(Time * 2.32)));
        for (int32 Side = 0; Side < 2; ++Side)
        {
            const int32 A = Mesh.GetBoneIndex(Side ? TEXT("RightThigh") : TEXT("LeftThigh"));
            const int32 B = Mesh.GetBoneIndex(Side ? TEXT("RightCalf") : TEXT("LeftCalf"));
            const int32 C = Mesh.GetBoneIndex(Side ? TEXT("RightFoot") : TEXT("LeftFoot"));
            if (!Bones.IsValidIndex(A) || !Bones.IsValidIndex(B) || !Bones.IsValidIndex(C)) continue;
            const FVector Hip = Bones[A].GetLocation(), Knee = Bones[B].GetLocation(), Foot = Bones[C].GetLocation();
            const FQuat Flat = Bones[C].GetRotation();
            double Swing;
            const double Station = FootStation(Side, Swing);
            const double Lift = FMath::Square(FMath::Sin(PI * Swing));
            // Move the heel four centimetres forward from June's display
            // pose so the rear knee retains a small bend through toe-off.
            const double Stride = Station - Travel + 4.;
            const FVector Destination = Foot - Shift + (Ahead * Stride + Up * (7.2 * Lift)) / Scale;
            const double L1 = (Knee - Hip).Size(), L2 = (Foot - Knee).Size();
            const FVector Dir = (Destination - Hip).GetSafeNormal();
            const double D = FMath::Clamp((Destination - Hip).Size(), FMath::Abs(L1 - L2) + .001 / Scale, L1 + L2 - .001 / Scale);
            const double Along = (L1*L1 - L2*L2 + D*D)/(2. * D);
            const FVector Forward = FVector::VectorPlaneProject(Ahead, Dir).GetSafeNormal();
            const FVector Bend = Hip + Dir * Along + Forward * FMath::Sqrt(FMath::Max(0., L1*L1 - Along*Along));
            Rotate(A, FQuat::FindBetweenVectors(Knee - Hip, Bend - Hip));
            Rotate(B, FQuat::FindBetweenVectors(Bones[C].GetLocation() - Bend, Hip + Dir * D - Bend));
            Rotate(C, FQuat(Across, Lift * (.38 * Swing - .24)) * Flat * Bones[C].GetRotation().Inverse());
            const double Arm = (Side ? -1. : 1.) * Wave;
            Rotate(Mesh.GetBoneIndex(Side ? TEXT("RightArm") : TEXT("LeftArm")),
                FQuat(Across, Arm * .24 + .025 * FMath::Sin(Time * 1.74)));
            Rotate(Mesh.GetBoneIndex(Side ? TEXT("RightForearm") : TEXT("LeftForearm")),
                FQuat(Across, .075 + .085 * FMath::Max(0., Arm)));
        }
        // Rotate the nearer arm in component space toward the authored key.
        // The contact check below still requires the wrist to actually arrive.
        if (Reach > 0.)
        {
            // Desk keyboards sit well below June’s shoulder. Hinge the spine
            // forward before solving the arm, keeping both feet planted.
            const double Lean = (Key.Z < 100. ? .56 : .17) * Reach;
            Rotate(Mesh.GetBoneIndex(TEXT("Spine")), FQuat(Across, -Lean));
            Rotate(Mesh.GetBoneIndex(TEXT("Neck")), FQuat(Across, .31 * Lean));
            const FVector To = Mesh.GetComponentTransform().InverseTransformPosition(Key);
            const int32 Left = Mesh.GetBoneIndex(TEXT("LeftArm"));
            const int32 Right = Mesh.GetBoneIndex(TEXT("RightArm"));
            if (!Bones.IsValidIndex(Left) || !Bones.IsValidIndex(Right)) return;
            const bool UseLeft = FVector::DistSquared(Bones[Left].GetLocation(), To) <
                FVector::DistSquared(Bones[Right].GetLocation(), To);
            const int32 Arm = UseLeft ? Left : Right;
            const int32 Elbow = Mesh.GetBoneIndex(UseLeft ? TEXT("LeftForearm") : TEXT("RightForearm"));
            const int32 Wrist = Mesh.GetBoneIndex(UseLeft ? TEXT("LeftHand") : TEXT("RightHand"));
            if (!Bones.IsValidIndex(Elbow) || !Bones.IsValidIndex(Wrist)) return;
            const FVector Shoulder = Bones[Arm].GetLocation();
            const FVector Joint = Bones[Elbow].GetLocation();
            const FVector Hand = Bones[Wrist].GetLocation();
            const double Upper = (Joint - Shoulder).Size(), Lower = (Hand - Joint).Size();
            const FVector Tip = FMath::Lerp(Hand, To, Reach);
            const FVector Axis = (Tip - Shoulder).GetSafeNormal();
            const double D = FMath::Clamp((Tip - Shoulder).Size(), FMath::Abs(Upper - Lower) + .001 / Scale,
                Upper + Lower - .001 / Scale);
            const double Along = (Upper * Upper - Lower * Lower + D * D) / (2. * D);
            const FVector Bend = FVector::VectorPlaneProject(-Up - Ahead * .3, Axis).GetSafeNormal();
            const FVector Mid = Shoulder + Along * Axis + Bend * FMath::Sqrt(FMath::Max(0., Upper * Upper - Along * Along));
            Rotate(Arm, FQuat::FindBetweenVectors(Joint - Shoulder, Mid - Shoulder));
            Rotate(Elbow, FQuat::FindBetweenVectors(Bones[Wrist].GetLocation() - Mid, Shoulder + Axis * D - Mid));
        }
        if (!bReported)
        {
            JUNE_PROBE(Display, TEXT("MUSEUM_STRIDE enabled pelvis_cm=%.2f distance_cm=324"), Height);
            bReported = true;
        }
    }
};

// Shared mixer and animation clock. Only QA/Development can read files.
struct FJuneStream
{
#if JUNE_LOCAL_VOICE
    FJuneLocalVoice Voice;
    JuneVisit::Session Visit;
    double WalkTime = 0., FinishTime = 0.;
    int32 WalkRequest = 0, LastStop = 0;
    FVector LastStation = FVector::ZeroVector, LastKey = FVector::ZeroVector;
    bool bArrived = false;
    bool bPlaying = false;
    double SwitchAfter = 0.;
#else
    FString Root = FPaths::ProjectSavedDir() / TEXT("Stream");
    int32 Next = 1, Window = 0;
#endif
    TWeakObjectPtr<USoundWaveProcedural> Wave;
    int32 Total = 0, Onset = -1;
    double Origin = 0, DrainedAt = 0;
    FJuneStride Stride;
    int32 JawFrames = 0;

    bool Feed(TConstArrayView<uint8> Data, TArray<float>& Jaw)
    {
        if (!Wave.IsValid() || !Data.Num() || Data.Num() > 480000 || Data.Num() % 2) return false;
        const int32 Used = Total - Wave->GetAvailableAudioByteCount() / 2;
        if (Total && Used != Total && (Total > 24000 * 600 || Total - Used + Data.Num()/2 > 24000 * 30))
            return false;
        if (Used == Total)
        {
            Jaw.Reset();
            Total = 0;
            DrainedAt = 0;
        }
        // Consecutive fragments may end anywhere inside a 20 ms window.
        constexpr int32 Hop = 480;
        for (int32 I = 0; I < Data.Num(); I += 2)
        {
            int16 V;
            FMemory::Memcpy(&V, Data.GetData() + I, 2);
            if (!(Total % Hop)) Jaw.Add(0);
            Jaw.Last() += FMath::Abs(float(V)) / (Hop * 4200.f);
            ++Total;
        }
        Wave->QueueAudio(Data.GetData(), Data.Num());
        if (Onset < 0) Onset = Total - Data.Num() / 2;
#if !JUNE_LOCAL_VOICE
        JUNE_PROBE(Display, TEXT("MUSEUM_PCM id=%d count=%d queued=%d time=%.6f"),
            Next, Data.Num()/2, Wave->GetAvailableAudioByteCount()/2, FDateTime::UtcNow().ToUnixTimestampDecimal());
#endif
        return true;
    }

    float JawAtMixer(const TArray<float>& Jaw)
    {
        if (!Total || !Wave.IsValid()) return 0.f;
        const int32 Used = Total - Wave->GetAvailableAudioByteCount() / 2;
        if (Onset >= 0 && Used > Onset)
        {
            JUNE_PROBE(Display, TEXT("MUSEUM_MIX consumed=%d time=%.6f"), Used, FDateTime::UtcNow().ToUnixTimestampDecimal());
            Onset = -1;
        }
        // Procedural generation runs ahead of the master submix. Follow its
        // sample clock, not the moment an HTTP or SSH message arrived.
        // When the last chunk drains the decoder stops advancing. Coast
        // through the 64 ms already in the mixer, then close the mouth.
        int32 Played = Used - 1536;
        if (Used >= Total)
        {
            const double Now = FPlatformTime::Seconds();
            if (!DrainedAt) DrainedAt = Now;
            if (Now - DrainedAt >= 0.064) return 0.f;
            Played += FMath::FloorToInt((Now - DrainedAt) * 24000.);
        }
        const int32 Frame = Played / 480;
        if (!Jaw.IsValidIndex(Frame) || Played < 0) return 0.f;
        const float Strength = Jaw[Frame] * .62f +
            (Frame > 0 ? Jaw[Frame-1] : 0.f) * .19f +
            (Jaw.IsValidIndex(Frame+1) ? Jaw[Frame+1] : 0.f) * .19f;
        if (Strength > .045f) ++JawFrames;
        return FMath::Clamp(Strength, 0.f, .78f);
    }
};
#endif

#if JUNE_LOCAL_VOICE
namespace
{
const TCHAR* WorkingId(int32 Room)
{
    static constexpr const TCHAR* Ids[] = {TEXT("tape"), TEXT("altair"), TEXT("amiga"), TEXT("imac")};
    return Ids[Room];
}

// Gallery pack v1 stores at in centimetres but stand and use.hand retain
// authored metres. Convert these two exactly once and bind to the room.
bool StationFor(const TSharedPtr<FJsonObject>& Room, int32 Era, FVector& Mark, FVector& Key)
{
    if (!Room || Era < 0 || Era > 3 ||
        Room->GetStringField(TEXT("id")) != FString::Printf(TEXT("museum-%ds"), 1960 + 10 * Era)) return false;
    for (const auto& Value : Room->GetArrayField(TEXT("things")))
    {
        const auto Object = Value->AsObject();
        if (Object->GetStringField(TEXT("id")) != WorkingId(Era)) continue;
        const TSharedPtr<FJsonObject>* Stand = nullptr;
        const TSharedPtr<FJsonObject>* Use = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Hand = nullptr;
        if (!Object->TryGetObjectField(TEXT("stand"), Stand) || !Object->TryGetObjectField(TEXT("use"), Use) ||
            !(*Use)->TryGetArrayField(TEXT("hand"), Hand) || Hand->Num() != 3) return false;
        const FVector V = VectorField(*Use, TEXT("hand"));
        Key = FVector(-V.Z, V.X, V.Y) * 100.;
        Mark = FVector(-100. * (*Stand)->GetNumberField(TEXT("z")), 100. * (*Stand)->GetNumberField(TEXT("x")), .15);
        // Advance half a shoe on the aisle side of a desk. The keyboard
        // is farther back than a front-panel switch.
        if (Key.Z < 100.) Mark += (Key - Mark).GetSafeNormal2D() * 12.;
        const double Gap = FVector::Dist2D(Mark, Key);
        return !Key.ContainsNaN() && !Mark.ContainsNaN() && FMath::IsWithinInclusive(Gap, 35., 75.) &&
            FMath::IsWithinInclusive(Key.Z, 75., 140.) && Mark.Size2D() < 300.;
    }
    return false;
}
}

bool UJuneMuseumSubsystem::CanDemonstrate() const
{
    FVector Mark, Key;
    if (!Guide.IsValid() || !Stand.IsValid() || !StationFor(Current, Era, Mark, Key)) return false;
    bool Guest = false, Display = false;
    for (const auto& Part : Parts)
    {
        if (!Part.Mesh.IsValid()) return false;
        Guest |= Part.Kind == TEXT("guest");
        Display |= Part.Drive == WorkingId(Era) && Part.Kind == TEXT("on");
    }
    return Guest && Display;
}

void UJuneMuseumSubsystem::ApproachExhibit()
{
    auto& S = *Stream;
    auto& Walk = S.Stride;
    const int32 Request = S.Visit.Pending();
    FVector Mark, Key;
    if (!StationFor(Current, Era, Mark, Key) || S.Visit.Room != Era ||
        (Request && S.WalkTime > 0 && (!Mark.Equals(S.LastStation, .1) || !Key.Equals(S.LastKey, .1))))
    {
        S.Visit.Contact(S.Visit.Visit, Request, false, false, false);
        Walk.Reach = 0.;
        return;
    }
    S.LastStation = Mark;
    S.LastKey = Key;
    Walk.Key = Key;
    // Each case faces an open aisle. Stand to one side, with the guest
    // opposite and a clear path between the visitor and the switch.
    const FVector Forward = Era == 3 ? FVector(FMath::Cos(.74), -FMath::Sin(.74), 0.) : FVector::ForwardVector;
    const FVector Side(-Forward.Y, Forward.X, 0.);
    // The VAX is taller than the line of sight from the aisle. Keep
    // Vern at the end of the Altair desk and the lens clear of the cabinet.
    const FVector Seat = Mark + Side * (Era == 1 ? 118. : 145.) - Forward * (Era == 1 ? 8. : 24.);
    for (auto& Part : Parts)
    {
        if (Part.Kind != TEXT("guest") || !Part.Mesh.IsValid()) continue;
        Part.Mesh->SetVisibility(S.Visit.Invited);
        const FVector Look = FMath::Lerp(Mark, Key, S.bArrived ? .55 : .15);
        const double Yaw = (Look - Seat).Rotation().Yaw + 180. + FMath::Sin(Age * 1.13) * 1.8;
        Part.Mesh->SetWorldLocationAndRotation(Seat, FRotator(0., Yaw, 0.));
        Part.Mesh->SetWorldScale3D(FVector(1., 1., 1. + .0015 * FMath::Sin(Age * 1.74)));
    }
    const double Dt = FMath::Clamp(double(GetWorld()->GetDeltaSeconds()), 0., .1);
    if (Request) S.WalkTime += Dt;
    if (S.bArrived) S.FinishTime += Dt;
    Walk.Time = Age;
    Walk.Steps = 5;
    constexpr double Beat = .58;
    const double Go = Beat * Walk.Steps;
    Walk.Phase = FMath::Clamp(S.WalkTime / Beat, 0., double(Walk.Steps));
    const double Remaining = Walk.Steps - Walk.Phase;
    const double Full = Walk.Step * (Walk.Steps - 1);
    Walk.Travel = Walk.Step * (Walk.Phase < 1 ? .5 * Walk.Phase * Walk.Phase :
        Remaining < 1 ? Walk.Steps - 1 - .5 * Remaining * Remaining : Walk.Phase - .5);
    Walk.Support = Request ? FMath::Sin(PI * Walk.Phase) : 0.;
    Walk.Weight = Request ? Walk.Ease(Walk.Phase) * Walk.Ease(Remaining) : 0.;
    Walk.Reach = Request ? Walk.Ease((S.WalkTime - Go + .05) / .52) :
        S.bArrived ? 1. - Walk.Ease(S.FinishTime / .55) : 0.;
    const FVector Origin = Mark - Forward * (Full - Walk.Travel);
    const double Facing = Forward.Rotation().Yaw - 90. + 118. * Walk.Ease(S.FinishTime / 1.1);
    Guide->GetOwner()->SetActorLocationAndRotation(Origin, FRotator(0., Facing, 0.));
    const FVector Focus = Mark + Side * 67. + FVector(0., 0., 100.);
    // Keep the lens over the central aisle, clear of the neighbouring printer.
    const FVector Eye = Focus - Forward * (324. + (Full - Walk.Travel) * .64)
        - Side * (Era == 3 ? 15. : Era == 1 ? 147. : 74.) + FVector(0.,0.,43.);
    Camera->GetCameraComponent()->SetFieldOfView(68.f);
    Camera->SetActorLocationAndRotation(Eye, (Focus - Eye).Rotation());
}

void UJuneMuseumSubsystem::VerifyExhibit()
{
    auto& S = *Stream;
    FVector Mark, Key;
    const bool Same = S.Visit.Room == Era && S.Visit.Invited && !bRunning && CanDemonstrate() &&
        StationFor(Current, Era, Mark, Key) && Mark.Equals(S.LastStation, .1) && Key.Equals(S.LastKey, .1);
    bool Applied = false, Seen = false;
    if (Same && FVector::Dist2D(Guide->GetComponentLocation(), Mark) <= 4.)
    {
        const double Hand = FMath::Min(FVector::Dist(Guide->GetSocketLocation(TEXT("LeftHand")), Key),
            FVector::Dist(Guide->GetSocketLocation(TEXT("RightHand")), Key));
        // Wrist-to-contact allowance includes the length of June's fingers.
        FCollisionQueryParams Params;
        Params.AddIgnoredActor(Guide->GetOwner());
        Params.AddIgnoredActor(Stand.Get());
        const FVector Chest = Mark + FVector(0., 0., 128.);
        if (Hand <= 24. && !GetWorld()->LineTraceTestByChannel(Chest, Key, ECC_Visibility, Params))
        {
            for (auto& Part : Parts)
            {
                if (Part.Kind == TEXT("guest") && Part.Mesh->IsVisible())
                {
                    const FVector Eyes = Part.Mesh->GetComponentLocation() + FVector(0., 0., 155.);
                    Seen |= FVector::Dist(Eyes, Chest) <= 400. &&
                        !GetWorld()->LineTraceTestByChannel(Eyes, Key, ECC_Visibility, Params);
                }
                if (Part.Drive != WorkingId(Era)) continue;
                if (Part.Kind == TEXT("off")) Part.Mesh->SetVisibility(false);
                if (Part.Kind == TEXT("on"))
                {
                    Part.Mesh->SetVisibility(true);
                    Applied |= Part.Mesh->IsVisible() && Part.Mesh->IsRegistered();
                }
            }
        }
    }
    S.Visit.Contact(S.Visit.Visit, S.WalkRequest, Same, Applied, Seen);
    bRunning = S.Visit.Running;
    S.bArrived = bRunning;
}

bool UJuneMuseumSubsystem::SwitchLiveRoom(int32 Index)
{
    if (Index < 0 || Index > 3 || !Stand.IsValid()) return false;
    if (Index == Era) return true;
    if (!Hair.IsValid() || bSpringFallback || !Hair->IsSimulationEnable(0, 0)) return false;

    // All three cooked grooms share one scalp, tint and seven-sphere rig.
    // Keep the existing anchor, solver component, sound wave and pose delegate.
    const FString Style = Index == 0 ? TEXT("bob") : Index == 2 ? TEXT("waves") : TEXT("pony");
    UGroomAsset* NewHair = nullptr;
    if (Style != HairStyle)
    {
        NewHair = LoadObject<UGroomAsset>(nullptr, *(TEXT("/Game/JuneMuseum/Hair/") + Style + TEXT(".") + Style));
        if (!NewHair || !NewHair->IsValid()) return false;
        const auto& Groups = NewHair->GetHairGroupsPhysics();
        if (Groups.Num() != 1 || !Groups[0].SolverSettings.EnableSimulation ||
            Groups[0].SolverSettings.NiagaraSolver != EGroomNiagaraSolvers::CosseratRods) return false;
    }

    // Enter() cancels audio and replaces the camera. Build a new stand first,
    // then retire the old one only if the complete trusted export succeeds.
    auto* NextStand = GetWorld()->SpawnActor<AActor>();
    if (!NextStand) return false;
    auto* Root = NewObject<USceneComponent>(NextStand);
    NextStand->SetRootComponent(Root);
    Root->RegisterComponent();
    const auto PreviousRoom = Current;
    const auto PreviousStand = Stand;
    auto PreviousParts = MoveTemp(Parts);
    Stand = NextStand;
    Current = Catalogue->GetArrayField(TEXT("rooms"))[Index]->AsObject();
    if (!Build())
    {
        NextStand->Destroy();
        Stand = PreviousStand;
        Current = PreviousRoom;
        Parts = MoveTemp(PreviousParts);
        return false;
    }
    PreviousStand->Destroy();
    if (NewHair)
    {
        Hair->SetGroomAsset(NewHair);
        Hair->SetHairWidth(.021f);
        HairStyle = Style;
    }
    if (Stream->Stride.bEnabled) Stream->Stride.AddContacts(*NextStand);
    Era = Index;
    Stream->Visit.Enter(Index);
    Stream->LastStop = 0;
    Stream->WalkRequest = 0;
    Stream->bArrived = false;
    Stream->WalkTime = 0.;
    bRunning = !CanDemonstrate();
    Age = 0;
    return true;
}
#endif

void UJuneMuseumSubsystem::StreamHair()
{
#if !UE_BUILD_SHIPPING || JUNE_MUSEUM_SHIPPING_QA || JUNE_LOCAL_VOICE
    auto* Player = GetWorld()->GetFirstPlayerController();
    if (!Player || !Guide.IsValid() || !Stream) return;
    auto& S = *Stream;
    const double Now = FPlatformTime::Seconds();
    if (!S.Origin)
    {
        Player->bAutoManageActiveCameraTarget = false;
        Player->SetViewTarget(Camera.Get());
        Player->bShowMouseCursor = false;
        auto* Wave = NewObject<USoundWaveProcedural>(this);
        Wave->SetSampleRate(24000);
        Wave->NumChannels = 1;
        Wave->Duration = INDEFINITELY_LOOPING_DURATION;
        Wave->bLooping = false;
        S.Wave = Wave;
        Speech = UGameplayStatics::SpawnSound2D(this, Wave);
#if JUNE_LOCAL_VOICE
        if (!Speech.IsValid() || !S.Wave.IsValid() || !S.Voice.Open())
        {
            if (Speech.IsValid()) Speech->Stop();
            Speech.Reset();
            Stream.Reset();
            return;
        }
#endif
        S.Origin = Now;
#if JUNE_LOCAL_VOICE
        S.Visit.Enter(Era);
        S.LastStop = 0;
#endif
        if (S.Stride.bEnabled && Stand.IsValid())
        {
            S.Stride.AddContacts(*Stand.Get());
            // PlayAnimation re-enables automatic ticking. Stop that tick and
            // join any in-flight parallel evaluation before switching to one
            // buffer. The engine always selects buffer 0 on this transition.
            Guide->SetComponentTickEnabled(false);
            (void)Guide->GetBoneSpaceTransformsView();
            const TArray<FTransform> InitialPose = Guide->GetComponentSpaceTransforms();
            Guide->SetComponentSpaceTransformsDoubleBuffering(false);
            Guide->GetEditableComponentSpaceTransforms() = InitialPose;
        }
#if JUNE_LOCAL_VOICE
        bRunning = !CanDemonstrate();
#else
        bRunning = true;
#endif
        JUNE_PROBE(Display, TEXT("MUSEUM_STREAM ready audio=%d fixed=%d"), Speech.IsValid(), FApp::UseFixedTimeStep());
    }
#if JUNE_LOCAL_VOICE
    if (!Speech.IsValid() || !S.Wave.IsValid())
    {
        Guide->SetComponentTickEnabled(true);
        Guide->SetComponentSpaceTransformsDoubleBuffering(true);
        Stream.Reset();
        Envelope.Reset();
        return;
    }
    auto Stop = [&]()
    {
        S.Visit.Interrupt();
        if (!S.bPlaying) return;
        S.bPlaying = false;
        S.Wave->ResetAudio();
        S.Total = 0;
        S.Onset = -1;
        S.DrainedAt = 0;
        Envelope.Reset();
    };
    if (S.bPlaying && Now - S.Origin >= 300.) Stop();
    const auto Event = S.Voice.Poll();
    auto Leave = [&]()
    {
        Stop();
        S.Visit.Enter(Era);
        S.LastStop = 0;
        S.WalkRequest = 0;
        S.bArrived = false;
        S.WalkTime = 0.;
        bRunning = !CanDemonstrate();
        for (auto& Part : Parts)
            if (Part.Kind == TEXT("guest") && Part.Mesh.IsValid()) Part.Mesh->SetVisibility(false);
    };
    if (Event == FJuneLocalVoice::EMessage::Disconnected) Leave();
    else if (Event == FJuneLocalVoice::EMessage::Visit)
    {
        const auto C = S.Voice.Command();
        const int32 Before = S.Visit.Pending();
        const int32 PriorRevision = S.Visit.Revision;
        const auto Result = S.Visit.Perform(C, S.Stride.bEnabled && CanDemonstrate());
        if (C.Action == JuneVisit::Op::Stop && Result.Outcome == JuneVisit::State::Completed &&
            C.Request > S.LastStop)
        {
            S.LastStop = C.Request;
            Stop();
        }
        if (C.Action == JuneVisit::Op::Invite && PriorRevision != S.Visit.Revision && S.Visit.Invited)
            bRunning = S.Visit.Running;
        if (!Before && S.Visit.Pending())
        {
            S.WalkRequest = S.Visit.Pending();
            S.WalkTime = S.FinishTime = 0.;
            S.bArrived = false;
        }
        if (!S.Voice.ReplyVisit(S.Visit, Result)) Leave();
    }
    else if (Event != FJuneLocalVoice::EMessage::None)
    {
        bool Accepted = true;
        switch (Event)
        {
        case FJuneLocalVoice::EMessage::Room:
            Accepted = !S.bPlaying && (S.Voice.Room() == Era || Now >= S.SwitchAfter);
            if (Accepted && S.Voice.Room() != Era)
            {
                S.SwitchAfter = Now + 1.;
                Accepted = SwitchLiveRoom(S.Voice.Room());
            }
            break;
        case FJuneLocalVoice::EMessage::Start:
            if (S.bPlaying) Accepted = false;
            else
            {
                S.Origin = Now;
                S.JawFrames = S.Stride.Evaluations = 0;
                S.bPlaying = true;
            }
            break;
        case FJuneLocalVoice::EMessage::Audio:
            Accepted = S.bPlaying && S.Feed(MakeArrayView(S.Voice.Data(), S.Voice.Size()), Envelope);
            break;
        case FJuneLocalVoice::EMessage::Stop:
            Accepted = S.bPlaying || S.Visit.Pending() != 0;
            Stop();
            break;
        default: break; // Initial handshake.
        }
        if (!S.Voice.Reply(Accepted, S.JawFrames, S.Stride.Evaluations, FMath::RoundToInt(S.Stride.Travel * 10.),
                Hair.IsValid() && Hair->IsSimulationEnable(0, 0), Era,
                !Hair.IsValid() ? 0 : HairStyle == TEXT("bob") ? 1 : HairStyle == TEXT("pony") ? 2 : 3))
            Leave();
    }
    const bool Playing = S.bPlaying;
#else
    auto& B = *HairBenchmark;
    B.DrainGpu(B.Start > 0);
    if (B.Start > 0)
    {
        B.Times.Add((Now - B.Last) * 1000.);
        B.Last = Now;
    }
    auto Finish = [&]()
    {
        if (B.Start <= 0) return;
        JUNE_PROBE(Display, TEXT("MUSEUM_STREAM end=%d time=%.6f jaw_frames=%d"),
            S.Window, FDateTime::UtcNow().ToUnixTimestampDecimal(), S.JawFrames);
        B.Write(FString::Printf(TEXT("Window-%02d"), S.Window));
        B.Start = 0;
    };
    const FString File = S.Root / FString::Printf(TEXT("%08d.bin"), S.Next);
    const int64 Length = IFileManager::Get().FileSize(*File);
    if (Length > 0)
    {
        TArray<uint8> Data;
        if (Length <= 480000 && FFileHelper::LoadFileToArray(Data, *File))
        {
            if (Length == 1)
            {
                if (Data[0] == 1 && B.Start <= 0)
                {
                    B.Times.Reset();
                    B.Gpu.Reset();
                    B.Missed = S.JawFrames = 0;
                    B.Start = B.Last = Now;
                    S.Origin = Now;
                    const FIntPoint Size = GetWorld()->GetGameViewport()->Viewport->GetSizeXY();
                    JUNE_PROBE(Display, TEXT("MUSEUM_STREAM start=%d size=%dx%d time=%.6f"),
                        ++S.Window, Size.X, Size.Y, FDateTime::UtcNow().ToUnixTimestampDecimal());
                }
                else if (Data[0] == 2) Finish();
                else if (Data[0] == 3)
                {
                    Finish();
                    JUNE_PROBE(Display, TEXT("MUSEUM_STREAM exit requested"));
                    FPlatformMisc::RequestExit(false);
                }
            }
            else S.Feed(Data, Envelope);
        }
        IFileManager::Get().Delete(*File);
        ++S.Next;
    }
    if (B.Start > 0 && Now - B.Start >= 120.) Finish();
    const bool Playing = B.Start > 0;
#endif
    const float Mouth = S.JawAtMixer(Envelope);
    Guide->SetMorphTarget(TEXT("jawOpen"), Mouth);
    if (S.Stride.bEnabled)
    {
#if JUNE_LOCAL_VOICE
        if (S.Visit.Directed) ApproachExhibit();
        else
#endif
        S.Stride.Follow(Playing && S.Stride.Evaluations > 0 ? Now - S.Origin : 0., *Guide->GetOwner(), *Camera.Get());
        // The subsystem ticks outside the normal skeletal tick group. Evaluate
        // synchronously before any socket, camera or Niagara reads this frame.
        Guide->SetComponentTickEnabled(false);
        Guide->TickAnimation(FMath::Clamp(GetWorld()->GetDeltaSeconds(), 0.f, .1f), false);
        Guide->RefreshBoneTransforms(nullptr);
        const double HeadCm = Guide->GetSocketLocation(TEXT("Head")).Z - Guide->GetComponentLocation().Z;
        if (HeadCm > 1.3 && HeadCm < 1.7) Guide->SetWorldScale3D(FVector(100.));
        S.Stride.ProjectFeet(*Guide.Get());
#if JUNE_LOCAL_VOICE
        if (S.Visit.Pending() && S.Stride.Reach >= .999) VerifyExhibit();
#endif
#if !JUNE_LOCAL_VOICE
        if (B.Start && B.Times.Num() % 60 == 0)
            JUNE_PROBE(Display, TEXT("MUSEUM_STRIDE t=%.3f eval=%d tick=%d mesh=%s head=%s foot=%s hair=%s n=%d"),
                Now - S.Origin, S.Stride.Evaluations, Guide->IsComponentTickEnabled(),
                *Guide->GetComponentLocation().ToString(), *Guide->GetSocketLocation(TEXT("Head")).ToString(),
                *Guide->GetSocketLocation(TEXT("LeftFoot")).ToString(),
                Hair.IsValid() ? *Hair->GetComponentLocation().ToString() : TEXT("none"), Guide->GetNumComponentSpaceTransforms());
#endif
        return;
    }
    // Follow the guide's turn with a slow dolly in. Keep her in a wide
    // three-quarter portrait and allow the machine bank to stay in view.
    const float T = float(Now - S.Origin);
    const float Turn = FMath::Sin(T * .71f);
    const float Arc = FMath::DegreesToRadians(19.f * Turn);
    const float Distance = 168.f + 41.f * FMath::Cos(T * .43f);
    Guide->GetOwner()->SetActorRotation(FRotator(0, 90 - 15 * Turn, 0));
    const FVector Target(-24, 8.0, 136.f - 7.f * FMath::Cos(T * .43f));
    const FVector Eye = Target + FVector(-Distance * FMath::Cos(Arc), -Distance * FMath::Sin(Arc), 16);
    Camera->GetCameraComponent()->SetFieldOfView(49.f);
    Camera->SetActorLocationAndRotation(Eye, (Target - Eye).Rotation());
#endif
}

void UJuneMuseumSubsystem::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
#if !UE_BUILD_SHIPPING || (defined(JUNE_NVENC_STAGE) && JUNE_NVENC_STAGE)
#if JUNE_MUSEUM_SHIPPING_QA
    if (!FParse::Param(FCommandLine::Get(), TEXT("MuseumHairStream"))) return;
#endif
    if (!World.IsGameWorld() || !World.GetMapName().EndsWith(TEXT("Gallery")) ||
        !FParse::Param(FCommandLine::Get(), TEXT("JuneMuseum"))) return;
    FString Text;
    if (!FFileHelper::LoadFileToString(Text, *DataPath(TEXT("museum.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Catalogue) ||
        Catalogue->GetArrayField(TEXT("rooms")).Num() != 4)
    {
        JUNE_PROBE(Error, TEXT("Museum export missing or invalid. Run Deployment/museum/pack.py."));
        return;
    }
#if !UE_BUILD_SHIPPING
    bLive = FPlatformMisc::GetEnvironmentVariable(TEXT("MHLLM_MUSEUM_LIVE")) == TEXT("1");
    bStill = FParse::Param(FCommandLine::Get(), TEXT("MuseumStill"));
#endif
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        if (It->ActorHasTag(TEXT("MuseumGuide"))) Guide = It->FindComponentByClass<USkeletalMeshComponent>();
    }
    if (Guide.IsValid())
    {
        Guide->GetOwner()->SetActorHiddenInGame(false);
        Guide->SetHiddenInGame(false);
        Guide->SetVisibility(true);
        Guide->SetMobility(EComponentMobility::Movable);
        Guide->SetWorldLocation(FVector(-28,0,1));
        Guide->GetOwner()->SetActorRotation(FRotator(0,90,0));
    }
#if !UE_BUILD_SHIPPING || JUNE_MUSEUM_SHIPPING_QA
    if (FParse::Param(FCommandLine::Get(), TEXT("MuseumHairStream")))
        Stream = MakeShared<FJuneStream>();
    if (Stream || FParse::Param(FCommandLine::Get(), TEXT("MuseumHairBenchmark")))
        HairBenchmark = MakeShared<FJuneHairBenchmark>();
    bHairReel = HairBenchmark.IsValid() || FParse::Param(FCommandLine::Get(), TEXT("MuseumHairReel"));
#elif JUNE_LOCAL_VOICE
    if (Guide.IsValid() && FParse::Param(FCommandLine::Get(), TEXT("MuseumLiveVoice")))
        Stream = MakeShared<FJuneStream>();
#endif
    FParse::Value(FCommandLine::Get(), TEXT("MuseumHair="), HairStyle);
#if JUNE_LOCAL_VOICE
    if (Stream && HairStyle.IsEmpty()) HairStyle = TEXT("bob");
#endif
    if (Guide.IsValid() && !HairStyle.IsEmpty() && HairStyle != TEXT("stock")) ApplyHair();
#if !UE_BUILD_SHIPPING || JUNE_MUSEUM_SHIPPING_QA || JUNE_LOCAL_VOICE
    if (Stream && Stream->Stride.bEnabled)
    {
        Guide->bPauseAnims = false;
        Guide->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Guide->RegisterOnBoneTransformsFinalizedDelegate(FOnBoneTransformsFinalizedMultiCast::FDelegate::CreateWeakLambda(this, [this]()
        {
            if (Stream && Guide.IsValid()) Stream->Stride.Pose(*Guide.Get());
        }));
    }
#endif
    Camera = World.SpawnActor<ACameraActor>();
    Camera->GetCameraComponent()->bConstrainAspectRatio = false;
    {
        auto* Light = World.SpawnActor<ADirectionalLight>();
        auto* Lamp = Light->GetLightComponent();
        Lamp->SetMobility(EComponentMobility::Movable);
        Light->SetActorRotation(FRotator(-35, -18, 0));
        Lamp->SetIntensity(bHairReel ? 3.5f : 5.1f);
        Lamp->SetCastShadows(false);
    }
    int32 Start = 0;
    FParse::Value(FCommandLine::Get(), TEXT("MuseumRoom="), Start);
    Enter(FMath::Clamp(Start, 0, 3));
#if UE_BUILD_SHIPPING && !JUNE_MUSEUM_SHIPPING_QA
    // The Shipping gallery never reads input files or displays a chat panel.
    bRunning = !Stream || !CanDemonstrate();
#endif
    if (bHairReel || Stream)
    {
        auto* Rim = World.SpawnActor<ADirectionalLight>();
        Rim->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        Rim->SetActorRotation(FRotator(-28, 142, 0));
        Rim->GetLightComponent()->SetCastShadows(false);
        Rim->GetLightComponent()->SetIntensity(2.3f);
        auto* Fill = World.SpawnActor<ADirectionalLight>();
        Fill->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        Fill->SetActorRotation(FRotator(12, 23, 0));
        Fill->GetLightComponent()->SetCastShadows(false);
        Fill->GetLightComponent()->SetIntensity(.48f);
        if (Stream) return; // Keep the real clock for live audio.
        // A fixed simulation clock can finish the warmup before the GPU
        // pipelines are ready on a cold launch. Allow wall clock time too.
        const auto* PSO = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PSOPrecaching"));
        ReelReadyAt = FPlatformTime::Seconds() + ((PSO && PSO->GetInt() == 0) ? 0.0 : 2.0);
        if (!HairBenchmark)
        {
            FApp::SetFixedDeltaTime(1.0 / 30.0);
            FApp::SetUseFixedTimeStep(true);
        }
    }
#endif
}

void UJuneMuseumSubsystem::Enter(int32 Index)
{
    Cancel();
    Era = Index;
    Item = -1;
    bRunning = false;
    Session = TEXT("ue") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(14);
    if (Stand.IsValid()) Stand->Destroy();
    Parts.Reset();
    Current = Catalogue->GetArrayField(TEXT("rooms"))[Era]->AsObject();
    Stand = GetWorld()->SpawnActor<AActor>();
    auto* Root = NewObject<USceneComponent>(Stand.Get());
    Stand->SetRootComponent(Root);
    Root->RegisterComponent();
    const bool Ready = Build();
    UE_LOG(LogTemp, Display, TEXT("MUSEUM_ROOM %d parts=%d guide=%d complete=%d"), Era, Parts.Num(), Guide.IsValid(), Ready);
    Inspect(-1);
    if (!Ready) Status = TEXT("Incomplete gallery. Check local export.");
}

bool UJuneMuseumSubsystem::Build()
{
    const FString Id = Current->GetStringField(TEXT("id"));
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *DataPath(Id + TEXT(".bin")))) return false;
    FMemoryReader Reader(Bytes);
    for (const auto& Value : Current->GetArrayField(TEXT("display")))
    {
        auto Obj = Value->AsObject();
        int32 N=0, M=0;
        Reader << N << M;
        if (N<=0 || N>1000000 || M<=0 || M>3000000 || M%3 || Reader.Tell()+24LL*N+4LL*M > Bytes.Num()) return false;
        TArray<FVector> Positions;
        TArray<FVector2D> UV;
        TArray<FColor> Colors;
        TArray<int32> Indices;
        Positions.Reserve(N);
        Colors.Reserve(N);
        UV.Reserve(N);
        for (int32 I=0; I<N; ++I)
        {
            float X,Y,Z,U,V;
            uint8 R,G,B,A;
            Reader << X << Y << Z << R << G << B << A << U << V;
            Positions.Emplace(X,Y,Z);
            Colors.Emplace(R,G,B,A);
            UV.Emplace(U,V);
        }
        Indices.SetNumUninitialized(M);
        Reader.Serialize(Indices.GetData(), 4LL*M);
        for (auto I : Indices) if (I<0 || I>=N) return false;
        auto* Mesh = NewObject<UProceduralMeshComponent>(Stand.Get());
        Mesh->SetupAttachment(Stand->GetRootComponent());
        Mesh->SetRelativeLocation(VectorField(Obj, TEXT("pivot")));
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCastShadow(false);
        Mesh->RegisterComponent();
        Mesh->CreateMeshSection(0, Positions, Indices, {}, UV, Colors, {}, false);
        const FString Texture = Obj->GetStringField(TEXT("texture"));
        const TCHAR* Asset = Texture.IsEmpty() ? TEXT("M_Vertex") :
            (Obj->GetBoolField(TEXT("transparent")) ? TEXT("M_Overlay") : TEXT("M_Display"));
        auto* Material = LoadObject<UMaterialInterface>(nullptr, *(FString::Printf(TEXT("/Game/JuneMuseum/%s.%s"), Asset, Asset)));
        if (!Material) return false;
        Mesh->SetMaterial(0, Material);
        if (!Texture.IsEmpty())
        {
            if (FPaths::GetCleanFilename(Texture)!=Texture || !Texture.StartsWith(Id+TEXT("-")) || !Texture.EndsWith(TEXT(".png"))) return false;
            UTexture2D* Image = FImageUtils::ImportFileAsTexture2D(DataPath(Texture));
            if (!Image) return false;
            Mesh->CreateDynamicMaterialInstance(0)->SetTextureParameterValue(TEXT("Image"), Image);
        }
        if (Obj->GetStringField(TEXT("kind")) == TEXT("guest")) Mesh->SetVisibility(false);
        Parts.Add(FPart{Mesh, Obj->GetStringField(TEXT("kind")), Obj->GetStringField(TEXT("drive")), VectorField(Obj, TEXT("axis")).GetSafeNormal()});
    }
    return Reader.AtEnd() && !Reader.IsError();
}

void UJuneMuseumSubsystem::Inspect(int32 Index)
{
    Cancel();
    Item = Index;
    Status = TEXT("Exhibit notes");
    const auto& Things = Current->GetArrayField(TEXT("things"));
    FVector Eye(-295,0,142), Target(115,0,90);
    if (Item>=0)
    {
        auto Object = Things[Item]->AsObject();
        Target = VectorField(Object,TEXT("at"));
        const bool Cabinet = Era==0 || (Era==1 && (Item==0 || Item==3));
        const float Away = Cabinet ? 310.f : (Item==2 && Era<3 ? 182.f : 115.f);
        const float Angle = Item<2 ? 0.f : (Item==2 ? .74f : -.74f);
        Eye = Target + FVector(-Away*FMath::Cos(Angle), Away*FMath::Sin(Angle), Cabinet ? 35.f : 28.f);
        Answer = Object->GetStringField(TEXT("name")) + TEXT("   /   ") + Object->GetStringField(TEXT("line"));
    }
    else Answer = Current->GetObjectField(TEXT("guide"))->GetStringField(TEXT("hello")).Replace(TEXT("{name}"),TEXT("June"));
    // Do not recursively force the debug renderers of the Niagara guides visible.
    if (Guide.IsValid()) Guide->SetVisibility(Item<0);
    if (Hair.IsValid()) Hair->SetVisibility(Item<0);
    Camera->GetCameraComponent()->SetFieldOfView(Item<0 ? 76.f : 79.f);
    Camera->SetActorLocationAndRotation(Eye, (Target-Eye).Rotation());
    for (const auto& Thing : Things)
    {
        if (Thing->AsObject()->HasField(TEXT("use")))
            Action = Thing->AsObject()->GetObjectField(TEXT("use"))->GetStringField(bRunning ? TEXT("off") : TEXT("on"));
    }
}

void UJuneMuseumSubsystem::Toggle()
{
    const auto& Things = Current->GetArrayField(TEXT("things"));
    for (int32 I=0; I<Things.Num(); I++)
    {
        if (!Things[I]->AsObject()->HasField(TEXT("use"))) continue;
        bRunning = !bRunning;
        Inspect(I);
        if (bRunning) Answer = Things[I]->AsObject()->GetObjectField(TEXT("use"))->GetStringField(TEXT("line"));
        UE_LOG(LogTemp, Display, TEXT("MUSEUM_ACTION %d running=%d"), Era, bRunning);
        break;
    }
}

void UJuneMuseumSubsystem::Cancel()
{
    ++Serial;
    if (Pending)
    {
        Pending->OnProcessRequestComplete().Unbind();
        Pending->CancelRequest();
        Pending.Reset();
    }
    if (Speech.IsValid()) Speech->Stop();
    Speech.Reset();
    Envelope.Reset();
}

bool UJuneMuseumSubsystem::Play(const FString& Wave)
{
    TArray<uint8> Bytes;
    FWaveModInfo Wav;
    if (Wave.Len()>8000000 || !FBase64::Decode(Wave, Bytes) || !Wav.ReadWaveInfo(Bytes.GetData(),Bytes.Num()) ||
        *Wav.pFormatTag!=1 || *Wav.pChannels!=1 || *Wav.pBitsPerSample!=16 ||
        *Wav.pSamplesPerSec<8000 || *Wav.pSamplesPerSec>96000 || !Wav.SampleDataSize) return false;
#if !UE_BUILD_SHIPPING
    if (FParse::Param(FCommandLine::Get(), TEXT("MuseumWalkthrough")))
    {
        const auto Name=FString::Printf(TEXT("voice-%08d-%d.wav"),FMath::RoundToInt(Age*1000),Era);
        FFileHelper::SaveArrayToFile(Bytes,*(FPaths::ProjectSavedDir()/TEXT("Museum")/Name));
    }
#endif
    auto* Sound = NewObject<USoundWaveProcedural>(this);
    const int32 Rate = *Wav.pSamplesPerSec;
    Sound->SetSampleRate(Rate);
    Sound->NumChannels = 1;
    Sound->Duration = float(Wav.SampleDataSize) / (2.f*Rate);
    Sound->QueueAudio(Wav.SampleDataStart,Wav.SampleDataSize);
    const int32 Count = Wav.SampleDataSize/2;
    const int32 Hop = Rate/50;
    for (int32 I=0; I<Count; I+=Hop)
    {
        float Energy = 0;
        for (int32 J=I; J<FMath::Min(I+Hop,Count); ++J)
        {
            int16 Sample;
            FMemory::Memcpy(&Sample, Wav.SampleDataStart+2*J, 2);
            Energy += FMath::Abs(float(Sample));
        }
        Envelope.Add(FMath::Clamp(Energy/(Hop*4100.f),0.f,0.84f));
    }
    SpeechTime=0;
    Speech = UGameplayStatics::SpawnSound2D(this,Sound);
    return true;
}

void UJuneMuseumSubsystem::Ask(FString Question)
{
#if !UE_BUILD_SHIPPING
    Question.TrimStartAndEndInline();
    if (Question.IsEmpty()) return;
    Cancel();
    if (!bLive)
    {
        const auto& Things=Current->GetArrayField(TEXT("things"));
        for (int32 I=0; I<Things.Num(); I++)
        {
            for (const auto& Word: Things[I]->AsObject()->GetArrayField(TEXT("words")))
                if (Question.Contains(Word->AsString())) { Inspect(I); return; }
        }
        Status=TEXT("Offline · Select an exhibit for its notes");
        return;
    }
    const int32 Ticket = Serial;
    auto Payload=MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("question"), Question.Left(600));
    Payload->SetStringField(TEXT("session"), Session);
    Payload->SetStringField(TEXT("room"), Current->GetStringField(TEXT("id")));
    FString Body;
    FJsonSerializer::Serialize(Payload,TJsonWriterFactory<>::Create(&Body));
    Pending = FHttpModule::Get().CreateRequest();
    Pending->SetURL(TEXT("http://127.0.0.1:53967/museum"));
    Pending->SetHeader(TEXT("Content-Type"),TEXT("application/json"));
    Pending->SetVerb(TEXT("POST"));
    Pending->SetContentAsString(Body);
    Pending->SetTimeout(45.f);
    Pending->OnProcessRequestComplete().BindWeakLambda(this,
        [this,Ticket](FHttpRequestPtr, FHttpResponsePtr Response,bool bOK)
        {
            if (Ticket!=Serial) return;
            Pending.Reset();
            TSharedPtr<FJsonObject> Reply;
            FString Audio;
            if (bOK && Response && Response->GetResponseCode()==200 && Response->GetContent().Num()<=8200000)
            {
                if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()),Reply))
                    Reply.Reset();
            }
            const EJuneSource Source = ClassifyJuneReply(Reply);
            if (Source==EJuneSource::Reject)
            {
                Status=TEXT("Live guide unavailable · Try again");
                UE_LOG(LogTemp, Warning, TEXT("MUSEUM_LIVE_UNAVAILABLE %d"),Era);
                return;
            }
            Answer=Reply->GetStringField(TEXT("answer"));
            if (Source==EJuneSource::LocalHelp)
            {
                Status=TEXT("Local support information");
                return;
            }
            const bool Voice = Reply->TryGetStringField(TEXT("audio"),Audio) && Play(Audio);
            Status=Voice ? TEXT("June · Qwen4 on beta-max") : TEXT("June · Qwen4 on beta-max · Text only");
            UE_LOG(LogTemp, Display, TEXT("MUSEUM_LIVE %d voice=%d"),Era, Voice);
        });
    Status = TEXT("Waiting for June…");
    if (!Pending->ProcessRequest())
    {
        Status=TEXT("Live guide unavailable · Try again");
        Pending.Reset();
    }
#endif
}

void UJuneMuseumSubsystem::Attach()
{
    auto* Viewport = GetWorld()->GetGameViewport();
    auto* Player = GetWorld()->GetFirstPlayerController();
    if (!Viewport || !Player) return;
    Player->bAutoManageActiveCameraTarget=false;
    Player->SetViewTarget(Camera.Get());
    Player->bShowMouseCursor=true;
    auto Row=SNew(SHorizontalBox);
    auto Add=[&](TAttribute<FText> Title,TFunction<void()> Func)
    {
        Row->AddSlot().AutoWidth().Padding(2)
        [ SNew(SButton).ContentPadding(FMargin(13,9)).Text(Title)
          .OnClicked_Lambda([Func](){Func();return FReply::Handled();}) ];
    };
    for(int32 I=0;I<4;++I)
        Add(FText::FromString(FString::Printf(TEXT("%ds"),1960+10*I)),[this,I](){Enter(I);});
    Add(FText::FromString(TEXT("Room")),[this](){Inspect(-1);});
    Add(FText::FromString(TEXT("Previous")),[this](){Inspect(Item<=0?3:Item-1);});
    Add(FText::FromString(TEXT("Next exhibit")),[this](){Inspect((Item+1)%4);});
    Add(TAttribute<FText>::CreateLambda([this](){return FText::FromString(Action);}),[this](){Toggle();});
    auto Send=[this](){Ask(Input->GetText().ToString());Input->SetText(FText::GetEmpty());};
    Panel=SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,12)
        [ SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.01,.04,.06,.96))
          [SNew(SVerticalBox)
           +SVerticalBox::Slot().AutoHeight().Padding(8,4)
           [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",13)).Text_Lambda([this](){
                return FText::FromString(Current->GetStringField(TEXT("label"))+TEXT("    /    ")+Status);
           })]
           +SVerticalBox::Slot().AutoHeight()[Row]] ]
        +SVerticalBox::Slot().FillHeight(1)[SNullWidget::NullWidget]
        +SVerticalBox::Slot().AutoHeight().Padding(72,0,72,18)
        [ SNew(SBorder).Padding(14).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.01,.04,.06,.96))
          [SNew(SVerticalBox)
           +SVerticalBox::Slot().AutoHeight().Padding(4,4,4,11)
           [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",15)).AutoWrapText(true).Text_Lambda([this](){return FText::FromString(Answer);})]
           +SVerticalBox::Slot().AutoHeight()
           [SNew(SHorizontalBox)
            +SHorizontalBox::Slot().FillWidth(1)
            [SAssignNew(Input,SEditableTextBox).Font(FCoreStyle::GetDefaultFontStyle("Regular",13)).HintText(FText::FromString(bLive?TEXT("Ask June about this decade…"):TEXT("Offline · Find a machine by name")))
             .OnTextCommitted_Lambda([Send](const FText&,ETextCommit::Type Type){if(Type==ETextCommit::OnEnter)Send();})]
            +SHorizontalBox::Slot().AutoWidth()
            [SNew(SButton).ContentPadding(FMargin(16,9)).Text(FText::FromString(bLive?TEXT("Ask June"):TEXT("Find")))
             .OnClicked_Lambda([Send](){Send();return FReply::Handled();})]] ] ];
    Viewport->AddViewportWidgetContent(Panel.ToSharedRef());
    Player->SetInputMode(FInputModeUIOnly().SetWidgetToFocus(Input));
}

void UJuneMuseumSubsystem::Tick(float DeltaTime)
{
    if (!Stand.IsValid()) return;
#if UE_BUILD_SHIPPING && !JUNE_MUSEUM_SHIPPING_QA
    if (auto* Player = GetWorld()->GetFirstPlayerController(); Player && Player->GetViewTarget() != Camera.Get())
    {
        Player->bAutoManageActiveCameraTarget = false;
        Player->SetViewTarget(Camera.Get());
        Player->bShowMouseCursor = false;
    }
#else
    if (!Panel && !bHairReel) Attach();
#endif
    Age += DeltaTime;
    for (auto& Part : Parts)
    {
        if (Part.Kind.IsEmpty() || Part.Kind == TEXT("guest") || !Part.Mesh.IsValid()) continue;
        const bool Spin=Part.Kind==TEXT("spin");
        bool Show=bRunning;
        if (Part.Kind==TEXT("off")) Show=!bRunning;
        if (Part.Kind==TEXT("blink")) Show=bRunning && (bStill || FMath::Sin(Age*5)>-.15f);
        if (Spin && Part.Drive==TEXT("tape")) Show=true;
        Part.Mesh->SetVisibility(Show);
        if (Spin && bRunning && !bStill) Part.Mesh->AddLocalRotation(FQuat(Part.Axis,DeltaTime*3.4));
    }
    SpeechTime+=DeltaTime;
    if (Guide.IsValid())
    {
        // Blender's metre-based FBX may keep a 0.01 animation root while
        // Unreal converts the mesh bind pose to cm. Check the evaluated pose.
        const double EyeHeight = Guide->GetSocketLocation(TEXT("Head")).Z - Guide->GetComponentLocation().Z;
        if (!bRigAdjusted && EyeHeight > 1.3 && EyeHeight < 1.7)
        {
            Guide->SetWorldScale3D(FVector(100));
            bRigAdjusted = true;
        }
        const int32 I=FMath::FloorToInt(SpeechTime*50);
        if (!Stream) Guide->SetMorphTarget(TEXT("jawOpen"),Envelope.IsValidIndex(I)?Envelope[I]:0.f);
        const float Blink=bStill?0.f:FMath::Max(0.f,1.f-FMath::Abs(FMath::Fmod(Age,4.8f)-2.8f)*11);
        Guide->SetMorphTarget(TEXT("eyeBlinkLeft"),Blink);
        Guide->SetMorphTarget(TEXT("eyeBlinkRight"),Blink);
        if (!Stream && I>=Envelope.Num() && Speech.IsValid()) { Speech->Stop(); Speech.Reset(); }
    }
#if !UE_BUILD_SHIPPING || JUNE_MUSEUM_SHIPPING_QA || JUNE_LOCAL_VOICE
    if (Hair.IsValid() && bSpringFallback) UpdateHair(DeltaTime);
#endif
    if (Stream) StreamHair();
#if !UE_BUILD_SHIPPING || JUNE_MUSEUM_SHIPPING_QA
    else if (bHairReel) CaptureHair();
    else if (FParse::Param(FCommandLine::Get(),TEXT("MuseumWalkthrough"))) Walkthrough();
#endif
}

void UJuneMuseumSubsystem::ApplyHair()
{
    if ((HairStyle != TEXT("bob") && HairStyle != TEXT("pony") && HairStyle != TEXT("waves")) ||
        GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM6)
    {
        JUNE_PROBE(Warning, TEXT("MUSEUM_HAIR using stock hair (unsupported style or renderer)"));
        return;
    }
    const FString Folder = TEXT("/Game/JuneMuseum/Hair/");
    auto* Strands = LoadObject<UGroomAsset>(nullptr, *(Folder + HairStyle + TEXT(".") + HairStyle));
    auto* Scalp = LoadObject<USkeletalMesh>(nullptr, *(Folder + TEXT("JuneScalp.JuneScalp")));
    auto* Anim = LoadObject<UAnimSequence>(nullptr, *(Folder + TEXT("JuneScalp_Anim.JuneScalp_Anim")));
    auto* Tint = LoadObject<UMaterialInterface>(nullptr, *(Folder + TEXT("M_JuneHair.M_JuneHair")));
    if (!Strands || !Scalp || !Anim || !Tint || Guide->GetBoneIndex(TEXT("Head")) == INDEX_NONE)
    {
        JUNE_PROBE(Warning, TEXT("MUSEUM_HAIR incomplete assets, leaving stock hair"));
        return;
    }
    for (FName Bone : { FName(TEXT("Head")), FName(TEXT("Neck")), FName(TEXT("Spine2")) })
    {
        if (Scalp->GetRefSkeleton().FindBoneIndex(Bone) == INDEX_NONE)
        {
            JUNE_PROBE(Warning, TEXT("MUSEUM_HAIR missing %s, leaving stock hair"), *Bone.ToString());
            return;
        }
    }
    TMap<FName, UMaterialInterface*> Materials;
    for (const FName& Slot : Guide->GetMaterialSlotNames())
        Materials.Add(Slot, Guide->GetMaterial(Guide->GetMaterialIndex(Slot)));
    Guide->SetSkeletalMesh(Scalp);
    for (const auto& Entry : Materials) Guide->SetMaterialByName(Entry.Key, Entry.Value);
    Guide->PlayAnimation(Anim, true);

    // The curves are in centimetres relative to the Head joint. Keep the
    // groom independent of the FBX's metre conversion and skin scale.
    auto* Anchor = NewObject<USceneComponent>(Guide->GetOwner());
    Anchor->SetupAttachment(Guide.Get(), TEXT("Head"));
    Anchor->SetAbsolute(false, false, true);
    Anchor->SetRelativeRotation(Guide->GetSocketQuaternion(TEXT("Head")).Inverse());
    Anchor->RegisterComponent();
    auto* Groom = NewObject<UGroomComponent>(Guide->GetOwner());
    Groom->SetupAttachment(Anchor);
    // The animated FBX compensates a metre conversion at the component.
    // World-space bone scale can be 100 even at the correct rendered height.
    // Build a dedicated, transient contact asset from the reference skeleton.
    // The reference transform must include its scale for centers AND radii.
    const FTransform Facing(FRotator(0, 90, 0));
    auto Rest = [Scalp, &Facing](FName Bone)
    {
        const int32 Index = Scalp->GetRefSkeleton().FindBoneIndex(Bone);
        return FTransform(Scalp->GetComposedRefPoseMatrix(Index)) * Facing;
    };
    const FVector HeadCenter = Rest(TEXT("Head")).GetLocation();
    auto* Bodies = NewObject<UPhysicsAsset>(Groom);
    int32 SphereCount = 0;
    auto AddSphere = [&](FName Bone, FVector Offset, float RadiusCm)
    {
        const FTransform BoneToGallery = Rest(Bone);
        const int32 Index = Bodies->FindBodyIndex(Bone);
        auto* Body = Index != INDEX_NONE ? Bodies->SkeletalBodySetups[Index].Get() : NewObject<USkeletalBodySetup>(Bodies);
        if (Index == INDEX_NONE)
        {
            Body->BoneName = Bone;
            Bodies->SkeletalBodySetups.Add(Body);
            Bodies->UpdateBodySetupIndexMap();
        }
        FKSphereElem Sphere(RadiusCm / BoneToGallery.GetMaximumAxisScale());
        Sphere.Center = BoneToGallery.InverseTransformPosition(HeadCenter + Offset);
        Body->AggGeom.SphereElems.Add(Sphere);
        ++SphereCount;
    };
    // An empty override is important for the control run. Leaving this null
    // lets Niagara silently inherit the full skeletal ragdoll instead.
    const bool NoContact = bHairReel && FParse::Param(FCommandLine::Get(), TEXT("MuseumHairNoContact"));
    const bool Rigid = bHairReel && FParse::Param(FCommandLine::Get(), TEXT("MuseumHairRigid"));
    const auto& Groups = Strands->GetHairGroupsPhysics();
    const bool Rods = Groups.Num() == 1 && Groups[0].SolverSettings.EnableSimulation &&
        Groups[0].SolverSettings.NiagaraSolver == EGroomNiagaraSolvers::CosseratRods;
    if (Rods && !NoContact && !Rigid)
    {
        AddSphere(TEXT("Head"), FVector(.7, 0, 9.7), 7.6f);
        AddSphere(TEXT("Head"), FVector(2.8, 0, 7.5), 6.35f);
        AddSphere(TEXT("Head"), FVector(-3.8, 0, 5.1), 5.5f);
        AddSphere(TEXT("Neck"), FVector(1.6, 0, -1), 4.5f);
        AddSphere(TEXT("Spine2"), FVector(1, 0, -10), 7.6f);
        AddSphere(TEXT("Spine2"), FVector(-.5, 10.8, -10.3), 5.9f);
        AddSphere(TEXT("Spine2"), FVector(-.5, -10.8, -10.3), 5.9f);
        // Development-only contact witness beside June's left ear.
        if (bHairReel && FParse::Param(FCommandLine::Get(), TEXT("MuseumHairProbe")) &&
            !FParse::Param(FCommandLine::Get(), TEXT("MuseumHairGhost")))
            AddSphere(TEXT("Head"), HairTestCenter, HairTestRadius);
    }
    Groom->SimulationSettings.SimulationSetup.LocalBone.Reset();
    // Only the legacy fallback and rigid control force simulation off.
    // In normal operation use the solver authored on the groom asset.
    Groom->SimulationSettings.bOverrideSettings = !Rods || Rigid;
    Groom->SimulationSettings.SolverSettings.bEnableSimulation = false;
    Groom->SetGroomAsset(Strands);
    Groom->SetMaterial(0, Tint);
    Groom->SetPhysicsAsset(Bodies);
    LastHead = Anchor->GetComponentQuat();
    Groom->RegisterComponent();
    Groom->SetHairWidth(.021f);
    Hair = Groom;
    bSpringFallback = !Rods && !Rigid;
    JUNE_PROBE(Display, TEXT("MUSEUM_HAIR %s rods=%d simulation=%d spheres=%d bind_scale=%.3f spring=%d"),
        *HairStyle, Rods, Groom->IsSimulationEnable(0, 0), SphereCount,
        Rest(TEXT("Head")).GetMaximumAxisScale(), bSpringFallback);

}

void UJuneMuseumSubsystem::UpdateHair(float DeltaTime)
{
    if (!Hair->GetAttachParent()) return;
    const FQuat Head = Hair->GetAttachParent()->GetComponentQuat();
    const float Turn = (Head * LastHead.Inverse()).Rotator().Yaw;
    LastHead = Head;
    // A damped angular spring tips the ends away from head acceleration.
    // Pivot near the crown to keep root travel under a few millimetres.
    const float Strength = HairStyle == TEXT("bob") ? .52f : (HairStyle == TEXT("pony") ? 1.f : .76f);
    if (DeltaTime <= 0 || DeltaTime > .15f || FMath::Abs(Turn) > 25.f)
    {
        HairSway = HairSpeed = 0;
        Hair->SetRelativeTransform(FTransform::Identity);
        return;
    }
    const float Breeze = .39f * FMath::Sin(Age * 2.3f) + .23f * FMath::Sin(Age * 3.7f);
    const float Goal = Strength * (Breeze + FMath::Clamp(Turn / DeltaTime * .061f, -3.6f, 3.6f));
    const float Frequency = 14.f - 6.f * Strength;
    const int32 Steps = FMath::CeilToInt(DeltaTime * 120.f);
    const float Dt = DeltaTime / Steps;
    for (int32 I = 0; I < Steps; ++I)
    {
        HairSpeed += (Frequency * Frequency * (Goal - HairSway) - Frequency * 1.31f * HairSpeed) * Dt;
        HairSway = FMath::Clamp(HairSway + HairSpeed * Dt, -3.8f, 3.8f);
    }
    const FQuat Tilt = FRotator(.18f * HairSway, -.64f * HairSway, HairSway).Quaternion();
    const FVector Pivot(0, 0, 15);
    Hair->SetRelativeTransform(FTransform(Tilt, Pivot - Tilt.RotateVector(Pivot)));
}

void UJuneMuseumSubsystem::PoseHair(float T, bool Probe)
{
    const float Angle = Probe ? -.23f - .18f * FMath::Sin(2 * PI * T) : FMath::Sin(2 * PI * T);
    const float Arc = FMath::DegreesToRadians(46.f * Angle);
    Guide->GetOwner()->SetActorRotation(FRotator(0, 90 - 40 * Angle, 0));
    const FVector Target = Probe ? FVector(-23, 7, 156) : FVector(-24, 0, 155);
    const FVector Eye = Target + FVector(-104 * FMath::Cos(Arc), -104 * FMath::Sin(Arc), 8);
    Camera->GetCameraComponent()->SetFieldOfView(Probe ? 31.f : 49.f + 11.f * Angle * Angle);
    Camera->SetActorLocationAndRotation(Eye, (Target - Eye).Rotation());
    if (Probe && Hair.IsValid())
    {
        const FVector Center = Hair->GetComponentTransform().TransformPosition(HairTestCenter);
        DrawDebugSphere(GetWorld(), Center, HairTestRadius, 10, FColor(23, 234, 207), false, -1.f, 0, .04f);
    }
}

void UJuneMuseumSubsystem::CaptureHair()
{
    auto* Player = GetWorld()->GetFirstPlayerController();
    if (!Player || !Guide.IsValid() || GUsingNullRHI) return;
#if !UE_BUILD_SHIPPING
    if (HairBenchmark)
    {
        if (ReelFrame == -90)
        {
            Player->bAutoManageActiveCameraTarget = false;
            Player->SetViewTarget(Camera.Get());
            Player->bShowMouseCursor = false;
            ReelReadyAt = FPlatformTime::Seconds() + 8.0;
            ReelFrame = 0;
        }
        FJuneHairBenchmark& Bench = *HairBenchmark;
        const double Now = FPlatformTime::Seconds();
        Bench.DrainGpu(Bench.Start > 0);
        if (Now < ReelReadyAt || FScreenshotRequest::IsScreenshotRequested())
        {
            const float Warm = float(Now - ReelReadyAt + 8.0);
            PoseHair(Warm / 8.f, false);
            // Only capture verification stills in the first half of the warmup.
            if (Bench.Pictures < 2 && Warm >= 2.f + Bench.Pictures * 2.f &&
                !FScreenshotRequest::IsScreenshotRequested())
            {
                const FString File = FPaths::ProjectSavedDir() / TEXT("Hair") /
                    FString::Printf(TEXT("warm-%d.png"), Bench.Pictures++);
                FScreenshotRequest::RequestScreenshot(File, false, false);
            }
            return;
        }
        if (Bench.Start == 0)
        {
            const FIntPoint Size = GetWorld()->GetGameViewport()->Viewport->GetSizeXY();
            JUNE_PROBE(Display, TEXT("MUSEUM_BENCH start=%dx%d fixed=%d pictures=%d time=%.3f"),
                Size.X, Size.Y, FApp::UseFixedTimeStep(), Bench.Pictures, FDateTime::UtcNow().ToUnixTimestampDecimal());
            Bench.Start = Now;
        }
        else Bench.Times.Add(1000.0 * (Now - Bench.Last));
        Bench.Last = Now;
        const double Elapsed = Now - Bench.Start;
        PoseHair(float(Elapsed / 8.0), false);
        if (Elapsed >= Bench.Seconds)
        {
            Bench.Write();
            FPlatformMisc::RequestExit(false);
        }
        return;
    }
#endif
    if (ReelFrame < 0)
    {
        Player->bAutoManageActiveCameraTarget = false;
        Player->SetViewTarget(Camera.Get());
        Player->bShowMouseCursor = false;
        if (ReelFrame == -1 && FPlatformTime::Seconds() < ReelReadyAt) return;
    }
    if (FScreenshotRequest::IsScreenshotRequested()) return;
    const int32 FrameCount = FParse::Param(FCommandLine::Get(), TEXT("MuseumHairShort")) ? 120 : 240;
    if (ReelFrame >= FrameCount)
    {
        FPlatformMisc::RequestExit(false);
        return;
    }
    const float T = FMath::Max(ReelFrame, 0) / float(FrameCount);
    const bool Probe = FParse::Param(FCommandLine::Get(), TEXT("MuseumHairProbe"));
    PoseHair(T, Probe);
    if (ReelFrame >= 0)
    {
        if (ReelFrame % 60 == 0)
            UE_LOG(LogTemp, Display, TEXT("MUSEUM_REEL f=%d head=%s hair=%s bounds=%s rendered=%d"),
                ReelFrame, *Guide->GetSocketLocation(TEXT("Head")).ToString(),
                Hair.IsValid() ? *Hair->GetComponentTransform().ToString() : TEXT("stock"),
                Hair.IsValid() ? *Hair->Bounds.ToString() : TEXT("stock"),
                Hair.IsValid() && Hair->WasRecentlyRendered());
        const FString File = FPaths::ProjectSavedDir() / TEXT("Hair") / FString::Printf(TEXT("frame-%04d.png"), ReelFrame);
        FScreenshotRequest::RequestScreenshot(File, false, false);
    }
    ++ReelFrame;
}

void UJuneMuseumSubsystem::Deinitialize()
{
    Stream.Reset();
    Cancel();
    if (Panel && GetWorld()->GetGameViewport()) GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Panel.ToSharedRef());
    Panel.Reset();
    Input.Reset();
    Super::Deinitialize();
}

void UJuneMuseumSubsystem::Walkthrough()
{
    static const TCHAR* Prompts[]={
        TEXT("Why did payroll use punched cards?"),
        TEXT("What made the Cray's shape useful?"),
        TEXT("Why was the Amiga fun to create with?"),
        TEXT("How did a web page get from CERN to my computer?")};
    if (Age<3 || !Panel) return;
    if (Phase==0)
    {
        if (Guide.IsValid())
        {
            UE_LOG(LogTemp,Display,TEXT("MUSEUM_GUIDE transform=%s bounds=%s head=%s visible=%d rendered=%d"),
                *Guide->GetComponentTransform().ToString(), *Guide->Bounds.ToString(),
                *Guide->GetSocketLocation(TEXT("Head")).ToString(), Guide->IsVisible(), Guide->WasRecentlyRendered());
        }
        Input->SetText(FText::FromString(Prompts[Era]));
        Ask(Prompts[Era]); Phase=1; Moment=Age;
    }
    if (Phase==1 && !Pending && Age-Moment>3 && SpeechTime*50>Envelope.Num())
    { Input->SetText(FText::GetEmpty()); Inspect(0); Phase=2;Moment=Age; }
    if (Phase==2 && Age-Moment>2) { Toggle();Phase=3;Moment=Age; }
    if (Phase==3 && Age-Moment>3)
    {
        if (Era==3) { FPlatformMisc::RequestExit(false);return; }
        Enter(Era+1); Phase=0;
    }
    if (!GUsingNullRHI && Age>NextFrame && !FScreenshotRequest::IsScreenshotRequested())
    {
        NextFrame=Age+.065f;
        const FString File=FPaths::ProjectSavedDir()/TEXT("Museum")/FString::Printf(TEXT("gallery-%08d.png"),FMath::RoundToInt(Age*1000));
        FScreenshotRequest::RequestScreenshot(File,true,false);
    }
}

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJuneMuseumRoutingTest, "Companion.Museum.GuideRouting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJuneMuseumRoutingTest::RunTest(const FString& Parameters)
{
    TSharedPtr<FJsonObject> Reply=MakeShared<FJsonObject>();
    Reply->SetStringField(TEXT("answer"),TEXT("Fixture"));
    Reply->SetStringField(TEXT("model"),TEXT(""));
    Reply->SetStringField(TEXT("served"),TEXT("local-safety"));
    Reply->SetBoolField(TEXT("live"),false);
    TestTrue(TEXT("Local help requires no audio or model"),ClassifyJuneReply(Reply)==EJuneSource::LocalHelp);
    Reply->SetStringField(TEXT("live"),TEXT("false"));
    TestTrue(TEXT("String is not a real Boolean"),ClassifyJuneReply(Reply)==EJuneSource::Reject);
    Reply->SetBoolField(TEXT("live"),true);
    TestTrue(TEXT("Local help cannot be marked live"),ClassifyJuneReply(Reply)==EJuneSource::Reject);
    Reply->SetStringField(TEXT("served"),TEXT("beta-max"));
    TestTrue(TEXT("Unknown model"),ClassifyJuneReply(Reply)==EJuneSource::Reject);
    Reply->SetStringField(TEXT("model"),TEXT("qwen4:35b-a3b"));
    TestTrue(TEXT("Verified model and host"),ClassifyJuneReply(Reply)==EJuneSource::Qwen);
    Reply->SetStringField(TEXT("served"),TEXT("other"));
    TestTrue(TEXT("Wrong host"),ClassifyJuneReply(Reply)==EJuneSource::Reject);
    Reply->SetStringField(TEXT("served"),TEXT("local-safety"));
    Reply->SetBoolField(TEXT("live"),false);
    TestTrue(TEXT("Model output cannot masquerade as local help"),ClassifyJuneReply(Reply)==EJuneSource::Reject);
    return true;
}
#endif
