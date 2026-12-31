#include "JunePocket.h"

#if defined(CI_POCKET_DESKTOP) && CI_POCKET_DESKTOP && !UE_BUILD_SHIPPING
#include "Async/Async.h"
#include "Audio.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Base64.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
THIRD_PARTY_INCLUDES_START
#include "curl/curl.h"
THIRD_PARTY_INCLUDES_END

namespace JunePocket
{
// A typed flag is required. Older bridges omit the field.
bool HasLocalChat(const TSharedPtr<FJsonObject>& State)
{
    return State && State->HasTypedField<EJson::Boolean>(TEXT("localChat")) &&
        State->GetBoolField(TEXT("localChat"));
}

bool AllowedDuring(const FString& Phase, bool bReset)
{
    return Phase==TEXT("idle") || Phase==TEXT("error") ||
        (bReset && (Phase==TEXT("thinking") || Phase==TEXT("speaking")));
}

// JavaScript limits message length in UTF-16 code units. Linux TCHAR is wider.
bool TooLong(const FString& Text)
{
    return Text.Len()>320 || StringCast<UTF16CHAR>(*Text,Text.Len()).Length()>320;
}

// This builder cannot see any pending camera or scene image.
TSharedPtr<FJsonObject> LocalCommand(bool bAvailable, const FString& Op, const FString& Line)
{
    if (!bAvailable || (Op!=TEXT("chat") && Op!=TEXT("reset"))) return nullptr;
    auto Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("op"),Op);
    if (Op==TEXT("chat"))
    {
        const FString Text = Line.TrimStartAndEnd();
        if (Text.IsEmpty() || TooLong(Text)) return nullptr;
        Request->SetStringField(TEXT("text"),Text);
    }
    return Request;
}

struct FPacket
{
    int32 Status = 0;
    int64 Sequence = 0;
    int32 Limit = 0;
    TArray<uint8> Data;

    static size_t Write(char* Src, size_t Size, size_t Count, void* Context)
    {
        auto& Self = *static_cast<FPacket*>(Context);
        const size_t Bytes = Size*Count;
        if (Bytes > size_t(Self.Limit - Self.Data.Num())) return 0;
        Self.Data.Append(reinterpret_cast<uint8*>(Src), int32(Bytes));
        return Bytes;
    }

    static size_t Header(char* Src, size_t Size, size_t Count, void* Context)
    {
        const size_t Bytes = Size*Count;
        if (Bytes > 1024) return 0;
        const FUTF8ToTCHAR Chars(Src,int32(Bytes));
        const FString Line(Chars.Length(),Chars.Get());
        if (Line.StartsWith(TEXT("X-Sequence:")))
            static_cast<FPacket*>(Context)->Sequence = FCString::Atoi64(*Line.Mid(11));
        return Bytes;
    }

    TSharedPtr<FJsonObject> Json() const
    {
        TSharedPtr<FJsonObject> Result;
        if (Status == 200 && !Data.IsEmpty())
        {
            const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Data.GetData()), Data.Num());
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(),Text.Get())), Result);
        }
        return Result;
    }
};

// No arbitrary hostname, redirects, inherited proxies, cookies or request logging.
// A future owns its response bytes. Workers never retain a world, texture or widget.
// Apple builds may use native HTTP elsewhere. Hold our own libcurl reference
// until the last in-flight worker releases it, even if the visitor closes.
struct FCurlScope
{
    const bool Ready = curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK;
    ~FCurlScope() { if (Ready) curl_global_cleanup(); }
};

struct FChannel
{
    TSharedPtr<FCurlScope, ESPMode::ThreadSafe> Curl;
    TFuture<FPacket> Job;
    bool Busy() const { return Job.IsValid(); }
    bool Ready() const { return Busy() && Job.IsReady(); }
    FPacket Take()
    {
        // TFuture::Get leaves the slot valid in Unreal. Reset it after each reply
        // so a 204, transport failure or complete frame always permits the next poll.
        FPacket Result = Job.Get();
        Job.Reset();
        return Result;
    }

    void Start(int32 Port, FString Route, int32 Limit, FString Body = FString())
    {
        check(!Busy());
        if (!Curl) Curl = MakeShared<FCurlScope, ESPMode::ThreadSafe>();
        const FString URL = FString::Printf(TEXT("http://127.0.0.1:%d/v1/%s"), Port, *Route);
        Job = Async(EAsyncExecution::ThreadPool, [URL, Limit, Scope=Curl, Payload=MoveTemp(Body)]()
        {
            FPacket Out;
            if (!Scope->Ready) return Out;
            Out.Limit = Limit;
            CURL* Easy = curl_easy_init();
            if (!Easy) return Out;
            FTCHARToUTF8 Address(*URL), Encoded(*Payload);
            curl_easy_setopt(Easy, CURLOPT_URL, Address.Get());
            curl_easy_setopt(Easy, CURLOPT_PROXY, "");
            curl_easy_setopt(Easy, CURLOPT_FOLLOWLOCATION, 0L);
            curl_easy_setopt(Easy, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(Easy, CURLOPT_CONNECTTIMEOUT_MS, 500L);
            curl_easy_setopt(Easy, CURLOPT_TIMEOUT_MS, 1800L);
            curl_easy_setopt(Easy, CURLOPT_HEADERFUNCTION, &FPacket::Header);
            curl_easy_setopt(Easy, CURLOPT_HEADERDATA, &Out);
            curl_easy_setopt(Easy, CURLOPT_WRITEFUNCTION, &FPacket::Write);
            curl_easy_setopt(Easy, CURLOPT_WRITEDATA, &Out);
            curl_slist* Headers = nullptr;
            if (!Payload.IsEmpty())
            {
                Headers = curl_slist_append(nullptr, "Content-Type: application/json");
                Headers = curl_slist_append(Headers, "Expect:");
                curl_easy_setopt(Easy, CURLOPT_HTTPHEADER, Headers);
                curl_easy_setopt(Easy, CURLOPT_POSTFIELDS, Encoded.Get());
                curl_easy_setopt(Easy, CURLOPT_POSTFIELDSIZE, long(Encoded.Length()));
            }
            long Code = 0;
            if (curl_easy_perform(Easy) == CURLE_OK) curl_easy_getinfo(Easy, CURLINFO_RESPONSE_CODE, &Code);
            curl_easy_cleanup(Easy);
            curl_slist_free_all(Headers);
            Out.Status = int32(Code);
            return Out;
        });
    }
};

struct FPortrait
{
    TStrongObjectPtr<UTexture2D> Texture;
    FSlateBrush Brush;

    bool Update(const TArray<uint8>& Jpeg, bool bSquare)
    {
        auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
        const auto Decoder = Module.CreateImageWrapper(EImageFormat::JPEG);
        if (!Decoder || !Decoder->SetCompressed(Jpeg.GetData(),Jpeg.Num())) return false;
        const int32 W = Decoder->GetWidth(), H = Decoder->GetHeight();
        if (W<1 || H<1 || W>512 || H>512 || (bSquare && (W!=512 || H!=512))) return false;
        FImage Image;
        // The editor links ImageWrapper as a separate module and does not
        // export the nonvirtual IImageWrapper::GetRawImage overload. Use
        // the module API after bounding JPEG dimensions above.
        if (!Module.DecompressImage(Jpeg.GetData(), Jpeg.Num(), Image) ||
            Image.SizeX!=W || Image.SizeY!=H || Image.NumSlices!=1) return false;
        Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
        if (Image.RawData.Num()!=W*H*4) return false;
        if (!Texture.IsValid() || Texture->GetSizeX()!=W || Texture->GetSizeY()!=H)
        {
            Texture.Reset(UTexture2D::CreateTransientFromImage(&Image));
            if (!Texture.IsValid()) return false;
            Texture->NeverStream = true;
            Texture->UpdateResource();
            Brush.SetResourceObject(Texture.Get());
            Brush.ImageSize = FVector2D(W,H);
            Brush.DrawAs = ESlateBrushDrawType::Image;
        }
        else
        {
            auto* Pixels = new TArray64<uint8>(MoveTemp(Image.RawData));
            auto* Region = new FUpdateTextureRegion2D(0,0,0,0,W,H);
            Texture->UpdateTextureRegions(0, 1, Region, 4*W, 4, Pixels->GetData(),
                [Pixels](uint8*, const FUpdateTextureRegion2D* R) { delete R; delete Pixels; });
        }
        return true;
    }
};

struct FCharacter
{
    FString Id, Name;
};

class FVisitor final : public FJunePocket, public TSharedFromThis<FVisitor>
{
public:
    int32 Port = 0;
    bool bViewOnly = false;
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ACameraActor> Camera;
    TSharedPtr<SWidget> Panel;
    TSharedPtr<SEditableTextBox> Input;
    TWeakObjectPtr<UAudioComponent> Sound;
    FPortrait Face, Still;
    TArray<uint8> Photo;
    TArray<FCharacter> Cast;
    FChannel Frames, State, People, Audio, Commands;
    int64 Sequence = 0;
    int32 Selected = 0, Heard = -1, Wanted = -1, RequestedAudio = -1;
    double NextFrame = 0, NextState = 0, NextCast = 0, LastPortrait = 0;
    FString Caption, Phase, Notice;
    bool bPaused = false, bMuted = false, bStopQueued = false;
    bool bLocalChat = false, bDiscardState = false;
    FString PendingOp, PendingLine;
#if PLATFORM_LINUX
    FProcHandle Webcam;
    void* Read = nullptr;
    void* Write = nullptr;
    double Deadline = 0;
    TArray<uint8> Snapshot;
#endif
    FDelegateHandle ActivationHandle;

    void Forget()
    {
#if PLATFORM_LINUX
        if (Webcam.IsValid())
        {
            if (FPlatformProcess::IsProcRunning(Webcam)) FPlatformProcess::TerminateProc(Webcam);
            FPlatformProcess::CloseProc(Webcam);
        }
        if (Read || Write) FPlatformProcess::ClosePipe(Read, Write);
        Read = Write = nullptr;
        Snapshot.Empty();
#endif
        Photo.Empty();
        Still.Brush.SetResourceObject(nullptr);
        Still.Texture.Reset();
    }

    void Suspend(bool bActive)
    {
        if (bActive || bViewOnly || bPaused) return;
        Forget();
        if (Sound.IsValid()) Sound->Stop();
        RequestedAudio = Heard = Wanted = -1;
        bLocalChat = false;
        bPaused = true;
    }

    void Close() override
    {
        if (ActivationHandle.IsValid() && FSlateApplication::IsInitialized())
            FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(ActivationHandle);
        Forget();
        if (Sound.IsValid()) Sound->Stop();
        if (Panel && World.IsValid() && World->GetGameViewport())
            World->GetGameViewport()->RemoveViewportWidgetContent(Panel.ToSharedRef());
        Panel.Reset();
        Input.Reset();
    }

    void Show(TArray<uint8> Jpeg)
    {
        Forget();
        if (Jpeg.IsEmpty() || Jpeg.Num()>350*1024 || !Still.Update(Jpeg,false))
        {
            Notice = TEXT("No still available. Try the gallery view.");
            return;
        }
        Photo = MoveTemp(Jpeg);
        Notice = TEXT("Review the preview. Only Ask about still sends this image.");
    }

    void Gallery()
    {
        Forget();
        if (!World.IsValid() || !Camera.IsValid()) return;
        auto* Capture = NewObject<USceneCaptureComponent2D>(Camera.Get());
        auto* Target = NewObject<UTextureRenderTarget2D>(Capture);
        Target->InitCustomFormat(512, 288, PF_B8G8R8A8, false);
        Target->UpdateResourceImmediate(true);
        Capture->TextureTarget = Target;
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->FOVAngle = Camera->GetCameraComponent()->FieldOfView;
        Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
        Capture->SetWorldTransform(Camera->GetActorTransform());
        Capture->RegisterComponentWithWorld(World.Get());
        Capture->CaptureScene();
        FImage Image;
        TArray64<uint8> Jpeg;
        if (FImageUtils::GetRenderTargetImage(Target,Image))
            FImageUtils::CompressImage(Jpeg,TEXT("jpg"),Image,82);
        Capture->TextureTarget = nullptr;
        Capture->DestroyComponent();
        Target->ReleaseResource();
        Show(TArray<uint8>(Jpeg.GetData(),int32(Jpeg.Num())));
    }

#if PLATFORM_LINUX
    // Explicit one-shot local camera. Only a still is held for review.
    void CameraStill()
    {
        Forget();
        Notice = TEXT("Camera unavailable. Check /dev/video0 and local FFmpeg.");
        if (!FPlatformProcess::CreatePipe(Read, Write)) return;
        Webcam = FPlatformProcess::CreateProc(TEXT("/usr/bin/ffmpeg"),
            TEXT("-nostdin -loglevel quiet -f v4l2 -i /dev/video0 -frames:v 1 -vf scale=512:512:force_original_aspect_ratio=decrease -f image2pipe -vcodec mjpeg pipe:1"),
            false,true,true,nullptr,0,nullptr,Write);
        if (!Webcam.IsValid()) { Forget(); return; }
        Deadline = FPlatformTime::Seconds()+4.;
        Notice = TEXT("Taking one camera still…");
    }

    void ReadCamera(double Now)
    {
        if (!Webcam.IsValid()) return;
        TArray<uint8> Chunk;
        if (FPlatformProcess::ReadPipeToArray(Read,Chunk)) Snapshot.Append(Chunk);
        if (Snapshot.Num()>350*1024 || Now>Deadline)
        {
            Forget();
            Notice = TEXT("Camera timed out. No image sent.");
        }
        else if (!FPlatformProcess::IsProcRunning(Webcam))
        {
            if (FPlatformProcess::ReadPipeToArray(Read,Chunk)) Snapshot.Append(Chunk);
            Show(MoveTemp(Snapshot));
        }
    }

#endif

    void Send(const FString& Op)
    {
        if (bViewOnly || bPaused) return;
        if (Op==TEXT("stop"))
        {
            if (Sound.IsValid()) Sound->Stop();
            bMuted = true;
            RequestedAudio = Heard = Wanted = -1;
            Forget();
        }
        if (Commands.Busy())
        {
            if (Op==TEXT("stop")) bStopQueued = true;
            Notice = TEXT("Command pending. Try again shortly.");
            return;
        }
        TSharedPtr<FJsonObject> Json;
        if (Op==TEXT("chat") || Op==TEXT("reset"))
        {
            if (!bLocalChat) { Notice = TEXT("Local chat unavailable."); return; }
            const FString Line = Op==TEXT("chat") ? Input->GetText().ToString() : FString();
            Json = LocalCommand(bLocalChat, Op, Line);
            if (!Json) { Notice = TEXT("Enter a question of 1 to 320 characters."); return; }
            PendingLine = Line;
            if (Op==TEXT("chat")) bMuted = false;
        }
        else
        {
            Json = MakeShared<FJsonObject>();
            Json->SetStringField(TEXT("op"),Op);
        }
        if (Op==TEXT("select"))
        {
            if (!Cast.IsValidIndex(Selected)) return;
            Json->SetStringField(TEXT("id"),Cast[Selected].Id);
        }
        if (Op==TEXT("ask") || Op==TEXT("speak"))
        {
            const FString Text = Input->GetText().ToString().TrimStartAndEnd();
            if (TooLong(Text)) { Notice = TEXT("Use 320 characters or fewer."); return; }
            if (Text.IsEmpty()) { Notice = TEXT("Enter a question or a line to play."); return; }
            if (Op==TEXT("ask"))
            {
                if (Photo.IsEmpty()) { Notice = TEXT("Choose a still to review before asking."); return; }
                Json->SetStringField(TEXT("jpeg"), FBase64::Encode(Photo));
                Forget();
            }
            Json->SetStringField(TEXT("text"),Text);
            bMuted = false;
        }
        PendingOp = Op;
        FString Body;
        FJsonSerializer::Serialize(Json.ToSharedRef(),TJsonWriterFactory<>::Create(&Body));
        Commands.Start(Port,TEXT("command"),65536, MoveTemp(Body));
        Notice = TEXT("Sending…");
    }

    void ReceiveState()
    {
        if (!State.Ready()) return;
        auto Json = State.Take().Json();
        if (bDiscardState) { bDiscardState = false; return; }
        int32 Id = 0;
        bLocalChat = false;
        if (!Json || !Json->TryGetNumberField(TEXT("audio"),Id) || Id<0) return;
        bLocalChat = HasLocalChat(Json);
        Json->TryGetStringField(TEXT("phase"),Phase);
        Json->TryGetStringField(TEXT("text"),Caption);
        Caption = Caption.Left(320);
        if (Heard<0 || Id<Heard || bMuted) Heard = Id;
        Wanted = Id;
    }

    void ReceivePeople()
    {
        if (!People.Ready()) return;
        auto Json = People.Take().Json();
        const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
        if (!Json || !Json->TryGetArrayField(TEXT("characters"),Rows)) return;
        for (const auto& Row : *Rows)
        {
            const TSharedPtr<FJsonObject>* Obj = nullptr;
            FCharacter Entry;
            if (Row->TryGetObject(Obj) && (*Obj)->TryGetStringField(TEXT("id"),Entry.Id) &&
                (*Obj)->TryGetStringField(TEXT("name"),Entry.Name) && !Entry.Id.IsEmpty() &&
                Entry.Id.Len()<=80 && Entry.Name.Len()<=80) Cast.Add(MoveTemp(Entry));
            if (Cast.Num()==256) break;
        }
    }

    void ReceiveAudio()
    {
        if (Audio.Ready())
        {
            FPacket P = Audio.Take();
            // Mono PCM at 24 kHz. Bound the RIFF data slice before queuing.
            FWaveModInfo Wav;
            if (!bMuted && P.Status==200 && RequestedAudio>0 && RequestedAudio==Wanted && World.IsValid() &&
                Wav.ReadWaveInfo(P.Data.GetData(),P.Data.Num()) &&
                *Wav.pSamplesPerSec==24000 && *Wav.pChannels==1 && *Wav.pBitsPerSample==16 &&
                *Wav.pFormatTag==1 && Wav.SampleDataSize>0 && !(Wav.SampleDataSize%2))
            {
                auto* Wave = NewObject<USoundWaveProcedural>();
                Wave->SetSampleRate(24000);
                Wave->NumChannels = 1;
                Wave->Duration = Wav.SampleDataSize/48000.f;
                Wave->QueueAudio(Wav.SampleDataStart,Wav.SampleDataSize);
                if (Sound.IsValid()) Sound->Stop();
                Sound = UGameplayStatics::SpawnSound2D(World.Get(),Wave);
            }
        }
        if (!bMuted && !Audio.Busy() && Heard>=0 && Wanted>Heard)
        {
            RequestedAudio = Heard = Wanted;
            Audio.Start(Port,FString::Printf(TEXT("audio/%d.wav"),Heard),4*1024*1024);
        }
    }

    void Tick() override
    {
        const double Now = FPlatformTime::Seconds();
        if (!bViewOnly && (!FSlateApplication::Get().IsActive() ||
            !World.IsValid() || !World->GetGameViewport() || !World->GetGameViewport()->Viewport ||
            !World->GetGameViewport()->Viewport->IsForegroundWindow()))
        {
            Suspend(false);
            return;
        }
        if (bPaused)
        {
            if (State.Ready()) { State.Take(); bDiscardState = false; }
            if (Audio.Ready()) Audio.Take();
            if (Audio.Busy() || State.Busy()) return;
            bPaused = false;
            Notice = TEXT("Still cleared on pause.");
        }
        if (Frames.Ready())
        {
            FPacket P = Frames.Take();
            if (P.Status==200 && P.Sequence>Sequence && Face.Update(P.Data,true))
            {
                LastPortrait = Now;
                Sequence = P.Sequence;
                Panel->Invalidate(EInvalidateWidgetReason::Paint);
            }
            else if (P.Status!=204 && P.Status!=200) NextFrame = Now+.5;
        }
        if (!Frames.Busy() && Now>=NextFrame)
        {
            // A restarted bridge may have a smaller sequence counter.
            if (Now-LastPortrait>2.) Sequence = 0;
            Frames.Start(Port,FString::Printf(TEXT("frame.jpg?after=%lld"),static_cast<long long>(Sequence)),512*1024);
            NextFrame = FMath::Max(NextFrame+.04, Now+.032);
        }
        if (bViewOnly) return;
#if PLATFORM_LINUX
        ReadCamera(Now);
#endif
        ReceiveState();
        ReceivePeople();
        ReceiveAudio();
        if (Commands.Ready())
        {
            const int32 Result = Commands.Take().Status;
            if (Result==202 && PendingOp==TEXT("chat") && Input->GetText().ToString()==PendingLine)
                Input->SetText(FText::GetEmpty());
            if (Result==202 && PendingOp==TEXT("reset"))
            {
                if (Sound.IsValid()) Sound->Stop();
                bMuted = true;
                RequestedAudio = Heard = Wanted = -1;
                bDiscardState = State.Busy(); // Do not revive a pre-reset response.
                Caption.Empty();
                Phase.Empty();
            }
            PendingOp.Empty();
            PendingLine.Empty();
            if (bStopQueued)
            {
                bStopQueued = false;
                Send(TEXT("stop"));
                return;
            }
            Notice = Result==202 ? TEXT("") : Result==409 ? TEXT("Busy. Stop the current answer first.") : TEXT("Bridge declined the request.");
        }
        if (!State.Busy() && Now>=NextState)
        {
            State.Start(Port,TEXT("state"),65536);
            NextState = Now+.165;
        }
        if (Cast.IsEmpty() && !People.Busy() && Now>=NextCast)
        {
            People.Start(Port,TEXT("characters"),131072);
            NextCast = Now+2;
        }
    }

    void Mount()
    {
        const auto Ink = FLinearColor(.009,.025,.035,.98);
        const auto Teal = FLinearColor(.21,.87,.77,1);
        TSharedRef<SVerticalBox> Layout = SNew(SVerticalBox);
        Layout->AddSlot().FillHeight(1).Padding(bViewOnly ? 16 : 10)
        [SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
         [SNew(SBox).WidthOverride(530).HeightOverride(530)
          [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Ink).Padding(7)
           [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Teal).Padding(1)
            [SNew(SImage).Image(&Face.Brush)]]]]];
        if (!bViewOnly)
        {
            ActivationHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddSP(
                AsShared(), &FVisitor::Suspend);
            auto Row = SNew(SHorizontalBox);
            auto Add = [&Row](const TCHAR* Label, TFunction<void()> Act)
            {
                Row->AddSlot().AutoWidth().Padding(2)
                [SNew(SButton).ContentPadding(FMargin(10,8)).Text(FText::FromString(Label))
                 .OnClicked_Lambda([Act](){ Act(); return FReply::Handled(); })];
            };
            auto Cycle = [this](int32 Delta)
            {
                if (!Cast.IsEmpty()) Selected = (Selected+Cast.Num()+Delta)%Cast.Num();
            };
            Add(TEXT("‹"),[Cycle](){Cycle(-1);});
            Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(9,0)
            [SNew(STextBlock).ColorAndOpacity(Teal).Text_Lambda([this](){
                return FText::FromString(Cast.IsValidIndex(Selected)?
                    FString::Printf(TEXT("%s   %d / %d"),*Cast[Selected].Name,Selected+1,Cast.Num()):TEXT("Connecting"));
            })];
            Add(TEXT("›"),[Cycle](){Cycle(1);});
            Add(TEXT("Select"),[this](){Send(TEXT("select"));});
            Add(TEXT("Gallery still"),[this](){Gallery();});
#if PLATFORM_LINUX
            if (FParse::Param(FCommandLine::Get(),TEXT("PocketWebcam")))
                Add(TEXT("Take webcam still"),[this](){CameraStill();});
#endif
            Add(TEXT("Discard"),[this](){Forget();Notice.Empty();});
            Add(TEXT("Ask about still"),[this](){Send(TEXT("ask"));});
            Add(TEXT("Play"),[this](){Send(TEXT("speak"));});
            Add(TEXT("Stop"),[this](){Send(TEXT("stop"));});
            Layout->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(14,0,14,16)
            [SNew(SBorder).Padding(14).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Ink)
             [SNew(SVerticalBox)
              +SVerticalBox::Slot().AutoHeight().Padding(4)
              [SNew(STextBlock).WrapTextAt(720).Text_Lambda([this](){
                  return FText::FromString(Notice.IsEmpty()?Phase+TEXT("   ")+Caption:Notice);
              })]
              +SVerticalBox::Slot().AutoHeight().Padding(2)
              [SNew(SHorizontalBox)
               +SHorizontalBox::Slot().AutoWidth().Padding(0,0,6,0)
               [SNew(SBox).WidthOverride(90).HeightOverride(54)
                .Visibility_Lambda([this](){return Photo.IsEmpty()?EVisibility::Collapsed:EVisibility::Visible;})
                [SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SImage).Image(&Still.Brush)]]]
               +SHorizontalBox::Slot().FillWidth(1)
               [SAssignNew(Input,SEditableTextBox)
                .HintText_Lambda([this](){return FText::FromString(bLocalChat ?
                    TEXT("Ask a question or enter a line to play") : TEXT("Ask about a reviewed still or play a line"));})]
               +SHorizontalBox::Slot().AutoWidth().Padding(2,0)
               [SNew(SButton).ContentPadding(FMargin(10,8)).Text(FText::FromString(TEXT("Ask local")))
                .Visibility_Lambda([this](){return bLocalChat ? EVisibility::Visible : EVisibility::Collapsed;})
                .IsEnabled_Lambda([this](){return !Commands.Busy() && AllowedDuring(Phase,false);})
                .ToolTipText(FText::FromString(TEXT("Send only your text to the local chat model.")))
                .OnClicked_Lambda([this](){Send(TEXT("chat"));return FReply::Handled();})]
               +SHorizontalBox::Slot().AutoWidth().Padding(2,0)
               [SNew(SButton).ContentPadding(FMargin(10,8)).Text(FText::FromString(TEXT("Reset chat")))
                .Visibility_Lambda([this](){return bLocalChat ? EVisibility::Visible : EVisibility::Collapsed;})
                .IsEnabled_Lambda([this](){return !Commands.Busy() && AllowedDuring(Phase,true);})
                .ToolTipText(FText::FromString(TEXT("Stop the reply and clear this bridge’s conversation for all viewers.")))
                .OnClicked_Lambda([this](){Send(TEXT("reset"));return FReply::Handled();})]]
              +SVerticalBox::Slot().AutoHeight()[Row]]];
        }
        Layout->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0,0,0,10)
        [SNew(SBorder).Padding(FMargin(12,5))
         .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Ink)
         [SNew(STextBlock).ColorAndOpacity(FLinearColor::White)
          .Font(FCoreStyle::GetDefaultFontStyle("Regular",11))
          .Text(FText::FromString(TEXT("Talking avatar by Steve Darlow · darlow.me")))]];
        Panel = Layout;
        World->GetGameViewport()->AddViewportWidgetContent(Layout,20);
        auto* Player = World->GetFirstPlayerController();
        Player->bShowMouseCursor = !bViewOnly;
        if (Input) Player->SetInputMode(FInputModeUIOnly().SetWidgetToFocus(Input));
        const FVector Lens(-245,0,147), Aim(114,0,125);
        Camera->GetCameraComponent()->SetFieldOfView(70);
        Camera->SetActorLocationAndRotation(Lens,(Aim-Lens).Rotation());
    }
};
int32 ParsePort(const FString& Value)
{
    if (Value.IsEmpty() || Value.Len()>5 || !Value.IsNumeric()) return 0;
    const int32 Port = FCString::Atoi(*Value);
    return Port>=1 && Port<=65535 && FString::FromInt(Port)==Value ? Port : 0;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPocketLimits, "CI.Museum.Pocket.Limits",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FPocketLimits::RunTest(const FString&)
{
    TestEqual(TEXT("valid loopback port"),ParsePort(TEXT("41000")),41000);
    for (const TCHAR* Invalid : {TEXT(""),TEXT("0"),TEXT("-1"),TEXT("41000/"),TEXT("8.9"),TEXT("65536"),TEXT("01")})
        TestEqual(TEXT("reject malformed destination"),ParsePort(Invalid),0);
    FPacket P;
    P.Limit = 3;
    char Data[] = "img";
    TestTrue(TEXT("bounded read"), FPacket::Write(Data,1,3,&P)==3);
    TestTrue(TEXT("reject overflow"),FPacket::Write(Data,1,1,&P)==0 && P.Data.Num()==3);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPocketChat, "CI.Museum.Pocket.Chat",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FPocketChat::RunTest(const FString&)
{
    auto State = MakeShared<FJsonObject>();
    TestFalse(TEXT("missing capability"), HasLocalChat(State));
    State->SetStringField(TEXT("localChat"),TEXT("true"));
    TestFalse(TEXT("string is not an opt-in"), HasLocalChat(State));
    State->SetBoolField(TEXT("localChat"),false);
    TestFalse(TEXT("disabled capability"), HasLocalChat(State));
    State->SetBoolField(TEXT("localChat"),true);
    TestTrue(TEXT("available capability"), HasLocalChat(State));
    TestTrue(TEXT("chat enabled at rest"), AllowedDuring(TEXT("idle"),false));
    TestTrue(TEXT("can retry after failure"), AllowedDuring(TEXT("error"),false));
    for (const TCHAR* Busy : {TEXT("thinking"),TEXT("speaking")})
    {
        TestTrue(TEXT("reset may interrupt"), AllowedDuring(Busy,true));
        TestFalse(TEXT("wait before asking"), AllowedDuring(Busy,false));
    }
    TestFalse(TEXT("reset waits for character loading"), AllowedDuring(TEXT("loading"),true));
    TestTrue(TEXT("counts surrogate pairs"),TooLong(FString::ChrN(319,TCHAR('x')) + TEXT("🗄")));
    const FString Line = FString::ChrN(320,TCHAR('x'));
    TestFalse(TEXT("chat unavailable"), LocalCommand(false,TEXT("chat"),Line).IsValid());
    TestFalse(TEXT("reset unavailable"), LocalCommand(false,TEXT("reset"),Line).IsValid());
    TestFalse(TEXT("still is a separate action"), LocalCommand(true,TEXT("ask"),Line).IsValid());
    TestFalse(TEXT("reject blank"), LocalCommand(true,TEXT("chat"),TEXT("  ")).IsValid());
    TestFalse(TEXT("reject over limit"), LocalCommand(true,TEXT("chat"),Line+TEXT("x")).IsValid());
    const auto Chat = LocalCommand(true,TEXT("chat"),Line+TEXT(" "));
    TestTrue(TEXT("chat contains only op and trimmed text"), Chat && Chat->Values.Num()==2 &&
        Chat->GetStringField(TEXT("op"))==TEXT("chat") && Chat->GetStringField(TEXT("text"))==Line);
    const auto Reset = LocalCommand(true,TEXT("reset"),Line);
    TestTrue(TEXT("reset sends no text or image"), Reset && Reset->Values.Num()==1 &&
        Reset->GetStringField(TEXT("op"))==TEXT("reset"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPocketPolling, "CI.Museum.Pocket.Polling",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FPocketPolling::RunTest(const FString&)
{
    FChannel Ch;
    for (int32 Status : {204, 200, 500, 200})
    {
        TPromise<FPacket> Result;
        Ch.Job = Result.GetFuture();
        FPacket P;
        P.Status = Status;
        Result.SetValue(MoveTemp(P));
        TestTrue(TEXT("completed request ready"),Ch.Ready());
        TestEqual(TEXT("consume response once"),Ch.Take().Status,Status);
        TestFalse(TEXT("next poll permitted"),Ch.Busy());
    }
    return true;
}
#endif

} // namespace JunePocket

TSharedPtr<FJunePocket> FJunePocket::Open(UWorld* World, ACameraActor* Camera)
{
    FString Value;
    if (!World || !Camera || !World->GetGameViewport() || !World->GetFirstPlayerController() ||
        !FParse::Value(FCommandLine::Get(),TEXT("PocketPort="),Value)) return nullptr;
    const int32 Port = JunePocket::ParsePort(Value);
    if (!Port) return nullptr;
    auto Instance = MakeShared<JunePocket::FVisitor>();
    Instance->Port = Port;
    Instance->World = World;
    Instance->Camera = Camera;
    Instance->bViewOnly = FParse::Param(FCommandLine::Get(),TEXT("PocketDisplayOnly"));
    Instance->Mount();
    return Instance;
}
#endif
