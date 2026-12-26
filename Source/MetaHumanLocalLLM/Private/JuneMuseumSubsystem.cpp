#include "JuneMuseumSubsystem.h"
#include "Audio.h"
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

void UJuneMuseumSubsystem::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
#if !UE_BUILD_SHIPPING
    if (!World.IsGameWorld() || !World.GetMapName().EndsWith(TEXT("Gallery")) ||
        !FParse::Param(FCommandLine::Get(), TEXT("JuneMuseum"))) return;
    FString Text;
    if (!FFileHelper::LoadFileToString(Text, *DataPath(TEXT("museum.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Catalogue) ||
        Catalogue->GetArrayField(TEXT("rooms")).Num() != 4)
    {
        UE_LOG(LogTemp, Error, TEXT("Museum export missing or invalid. Run Deployment/museum/pack.py."));
        return;
    }
    bLive = FPlatformMisc::GetEnvironmentVariable(TEXT("MHLLM_MUSEUM_LIVE")) == TEXT("1");
    bStill = FParse::Param(FCommandLine::Get(), TEXT("MuseumStill"));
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
    Camera = World.SpawnActor<ACameraActor>();
    Camera->GetCameraComponent()->bConstrainAspectRatio = false;
    {
        auto* Light = World.SpawnActor<ADirectionalLight>();
        auto* Lamp = Light->GetLightComponent();
        Lamp->SetMobility(EComponentMobility::Movable);
        Light->SetActorRotation(FRotator(-35, -18, 0));
        Lamp->SetIntensity(5.1f);
        Lamp->SetCastShadows(false);
    }
    int32 Start = 0;
    FParse::Value(FCommandLine::Get(), TEXT("MuseumRoom="), Start);
    Enter(FMath::Clamp(Start, 0, 3));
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
    if (Guide.IsValid()) Guide->SetVisibility(Item<0, true);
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
    if (!Panel) Attach();
    Age += DeltaTime;
    for (auto& Part : Parts)
    {
        if (Part.Kind.IsEmpty() || !Part.Mesh.IsValid()) continue;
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
        Guide->SetMorphTarget(TEXT("jawOpen"),Envelope.IsValidIndex(I)?Envelope[I]:0.f);
        const float Blink=bStill?0.f:FMath::Max(0.f,1.f-FMath::Abs(FMath::Fmod(Age,4.8f)-2.8f)*11);
        Guide->SetMorphTarget(TEXT("eyeBlinkLeft"),Blink);
        Guide->SetMorphTarget(TEXT("eyeBlinkRight"),Blink);
        if (I>=Envelope.Num() && Speech.IsValid()) { Speech->Stop(); Speech.Reset(); }
    }
#if !UE_BUILD_SHIPPING
    if (FParse::Param(FCommandLine::Get(),TEXT("MuseumWalkthrough"))) Walkthrough();
#endif
}

void UJuneMuseumSubsystem::Deinitialize()
{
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
