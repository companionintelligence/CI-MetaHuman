#include "JunePocketNative.h"

#if JUNE_POCKET_NATIVE
#include "Async/Async.h"
#include "Audio.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace JuneNative
{
// Native models and code are staged by the packer. Neither paths nor library
// names come from a launch parameter, prompt, network response or save file.
static FString LibraryRoot()
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Binaries/Linux/PocketNative"));
}

struct FLibrary
{
    void* Handle = nullptr;
    ~FLibrary() { if (Handle) FPlatformProcess::FreeDllHandle(Handle); }
    bool Load(const TCHAR* Name)
    {
        if (!Handle)
        {
            const FString Path = LibraryRoot() / Name;
            if (FPaths::FileExists(Path)) Handle = FPlatformProcess::GetDllHandle(*Path);
        }
        return Handle != nullptr;
    }
    template<typename T>
    bool Resolve(T& Dest, const TCHAR* Name)
    {
        Dest = Handle ? reinterpret_cast<T>(FPlatformProcess::GetDllExport(Handle, Name)) : nullptr;
        return Dest != nullptr;
    }
};

// Flite 2.2 cst_wave ABI. Voices are optional. PCM always stays in memory.
// Serialize the process-wide language and speaker registry across PIE worlds.
struct FWave
{
    const char* Type;
    int Rate, Samples, Channels;
    int16* Data;
};
static FCriticalSection SpeechLock;

static void Synthesize(FJuneNativeReply& Out, bool bAlternate)
{
    FScopeLock Guard(&SpeechLock);
    FLibrary Base, English, Lex, Speaker;
    int (*Init)() = nullptr;
    void* (*Register)(const char*) = nullptr;
    void (*Unregister)(void*) = nullptr;
    FWave* (*Speak)(const char*, void*) = nullptr;
    void (*Destroy)(FWave*) = nullptr;
    if (!Base.Load(TEXT("libflite.so.1")) ||
        !English.Load(TEXT("libflite_usenglish.so.1")) ||
        !Lex.Load(TEXT("libflite_cmulex.so.1")) ||
        !Speaker.Load(bAlternate ? TEXT("libflite_cmu_us_rms.so.1") : TEXT("libflite_cmu_us_slt.so.1")) ||
        !Base.Resolve(Init, TEXT("flite_init")) ||
        !Base.Resolve(Speak, TEXT("flite_text_to_wave")) ||
        !Base.Resolve(Destroy, TEXT("delete_wave")) ||
        !Speaker.Resolve(Register, bAlternate ? TEXT("register_cmu_us_rms") : TEXT("register_cmu_us_slt")) ||
        !Speaker.Resolve(Unregister, bAlternate ? TEXT("unregister_cmu_us_rms") : TEXT("unregister_cmu_us_slt")))
        return;
    Init();
    void* Voice = Register("");
    if (!Voice) return;
    FWave* Wave = Speak(TCHAR_TO_UTF8(*Out.Text), Voice);
    if (Wave)
    {
        if (Wave->Channels == 1 && Wave->Data && Wave->Rate >= 8000 && Wave->Rate <= 48000 &&
            Wave->Samples > 0 && Wave->Samples <= Wave->Rate * 30)
        {
            // Flite pads its waveform. Retain a short lead-in for the first consonant.
            int32 First = 0;
            while (First < Wave->Samples && FMath::Abs(int32(Wave->Data[First])) < 128) ++First;
            if (First != Wave->Samples)
            {
                const int32 Start = FMath::Max(0, First - Wave->Rate / 40);
                Out.Rate = Wave->Rate;
                Out.Pcm.Append(Wave->Data + Start, Wave->Samples - Start);
            }
        }
        Destroy(Wave);
    }
    Unregister(Voice);
}

static bool SupportOnly(const FString& Question)
{
    FString Normal = Question.ToLower().Replace(TEXT("’"), TEXT("")).Replace(TEXT("'"), TEXT(""));
    for (const TCHAR* Word : {TEXT("suicid"), TEXT("kill myself"), TEXT("hurt myself"), TEXT("end my life"),
         TEXT("self harm"), TEXT("self-harm"), TEXT("overdose"), TEXT("cant breathe"), TEXT("cannot breathe"),
         TEXT("not breathing"), TEXT("chest pain"), TEXT("in danger"), TEXT("kill me"), TEXT("hurt me")})
        if (Normal.Contains(Word)) return true;
    return false;
}

struct FModel
{
    FLibrary Runtime;
    void* Context = nullptr;
    void* (*Open)(const char*, int) = nullptr;
    int (*Begin)(void*, const char*, const char*, int) = nullptr;
    int (*Next)(void*, char*, int) = nullptr;
    void (*Reset)(void*) = nullptr;
    void (*Close)(void*) = nullptr;
    TAtomic<bool> Abort{false};

    ~FModel() { if (Context) Close(Context); }

    bool Load()
    {
        if (Context) return true;
        const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("PocketNative/model.gguf"));
        if (!FPaths::FileExists(Path) || !Runtime.Load(TEXT("libpocket_native.so")) ||
            !Runtime.Resolve(Open, TEXT("pocket_open")) || !Runtime.Resolve(Begin, TEXT("pocket_begin")) ||
            !Runtime.Resolve(Next, TEXT("pocket_next")) || !Runtime.Resolve(Reset, TEXT("pocket_reset")) ||
            !Runtime.Resolve(Close, TEXT("pocket_close"))) return false;
        Context = Open(TCHAR_TO_UTF8(*Path), 8);
        return Context != nullptr;
    }

    FJuneNativeReply Generate(const FString& Notes, const FString& Question, bool bAlternate)
    {
        FJuneNativeReply Out;
        if (SupportOnly(Question))
        {
            if (Context) Reset(Context);
            Out.bSupport = true;
            Out.Text = TEXT("If you or someone else is in immediate danger, contact your local emergency services now. Ask someone nearby for help. This museum guide cannot call for you.");
            return Out;
        }
        if (!Load() || Abort.Load()) return Out;
        const FString System = TEXT("You are June. Use a single sentence copied exactly from the exhibit notes.");
        const FString Grounded = Question + TEXT("\nExhibit notes: ") + Notes.Left(600);
        if (Begin(Context, TCHAR_TO_UTF8(*System), TCHAR_TO_UTF8(*Grounded), 48) != 0) return Out;
        TArray<ANSICHAR> Bytes;
        while (!Abort.Load())
        {
            ANSICHAR Token[4096];
            const int Len = Next(Context, Token, UE_ARRAY_COUNT(Token));
            if (Len < 0 || Len > 4096 || Bytes.Num() + Len > 4096) return {};
            if (Len == 0) break;
            Bytes.Append(Token, Len);
        }
        if (Bytes.IsEmpty() || Abort.Load()) return {};
        // Model tokens may split a multibyte scalar. Decode once all bytes arrive.
        const FUTF8ToTCHAR Chars(Bytes.GetData(), Bytes.Num());
        Out.Text = FString(Chars.Length(), Chars.Get()).TrimStartAndEnd();
        if (!Out.Text.IsEmpty() && !Abort.Load()) Synthesize(Out, bAlternate);
        return Out;
    }
};
}

struct FJunePocketNative::FState
{
    JuneNative::FModel Model;
    TFuture<FJuneNativeReply> Job;
    bool bAlternate = false, bReply = false, bReset = false;
    FString Notes, Question;
};

FJunePocketNative::FJunePocketNative(bool bAlternateVoice) : State(MakeUnique<FState>())
{
    State->bAlternate = bAlternateVoice;
    State->Job = Async(EAsyncExecution::ThreadPool, [S = State.Get()]()
    {
        S->Model.Load();
        return FJuneNativeReply{};
    });
}

FJunePocketNative::~FJunePocketNative()
{
    State->Model.Abort.Store(true);
    // No task or DLL can outlive its owning world.
    if (State->Job.IsValid()) State->Job.Wait();
}

void FJunePocketNative::Cancel(bool bReset)
{
    State->bReset |= bReset || State->bReply;
    State->bReply = false;
    State->Model.Abort.Store(true);
    State->Question.Reset();
    State->Notes.Reset();
}

void FJunePocketNative::Ask(FString Notes, FString Question)
{
    Cancel(false);
    Question.TrimStartAndEndInline();
    if (Question.Len() > 320 || Question.IsEmpty()) return;
    State->Notes = MoveTemp(Notes);
    State->Question = MoveTemp(Question);
}

bool FJunePocketNative::Busy() const
{
    return State->bReply || !State->Question.IsEmpty();
}

bool FJunePocketNative::Poll(FJuneNativeReply& Reply)
{
    FState* S = State.Get();
    if (S->Job.IsValid())
    {
        if (!S->Job.IsReady()) return false;
        auto Done = S->Job.Get();
        S->Job = {};
        if (S->bReply)
        {
            S->bReply = false;
            Reply = MoveTemp(Done);
            return true;
        }
    }
    if (S->Question.IsEmpty() && !S->bReset) return false;
    S->Model.Abort.Store(false);
    S->bReply = !S->Question.IsEmpty();
    S->Job = Async(EAsyncExecution::ThreadPool, [S, bReset = S->bReset, Notes = MoveTemp(S->Notes), Question = MoveTemp(S->Question)]()
    {
        if (bReset && S->Model.Context) S->Model.Reset(S->Model.Context);
        return Question.IsEmpty() ? FJuneNativeReply{} : S->Model.Generate(Notes, Question, S->bAlternate);
    });
    S->bReset = false;
    return false;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePocketPolicy, "CI.Museum.Pocket.NativePolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FNativePocketPolicy::RunTest(const FString&)
{
    TestTrue(TEXT("support takes priority"), JuneNative::SupportOnly(TEXT("I can’t breathe.")));
    TestFalse(TEXT("ordinary question"), JuneNative::SupportOnly(TEXT("Can you store a program on tape?")));
    return true;
}

// Keep the real-model suite opt-in so a missing pack never appears as a pass.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePocketModel, "CI.Museum.OnDevice.Model",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FNativePocketModel::RunTest(const FString&)
{
    constexpr auto Notes = TEXT("A floppy disk stored programs and documents. A flexible magnetic disk sits inside a square plastic case with a metal shutter.");
    for (bool bAlternate : {false, true})
    {
        double Start = FPlatformTime::Seconds();
        FJunePocketNative Local(bAlternate);
        for (int Index = 0; Index != 2; ++Index)
        {
            Local.Ask(Notes, Index ? TEXT("What did it look like?") : TEXT("What was a floppy disk used for?"));
            FJuneNativeReply Reply;
            while (!Local.Poll(Reply) && FPlatformTime::Seconds()-Start < 15.) FPlatformProcess::Sleep(.001f);
            int32 First = 0;
            while (First < Reply.Pcm.Num() && FMath::Abs(int32(Reply.Pcm[First])) < 128) ++First;
            const double End = FPlatformTime::Seconds();
            TestTrue(TEXT("generated speech"), Reply.Rate > 0 && First < Reply.Pcm.Num());
            TestTrue(TEXT("generated answer"), !Reply.Text.IsEmpty());
            UE_LOG(LogTemp, Display, TEXT("POCKET_NATIVE_QA voice=%d turn=%d ready_ms=%.1f first_sound_ms=%.1f samples=%d hz=%d answer=%s"),
                bAlternate, Index, 1000.*(End-Start), 1000.*First/FMath::Max(1,Reply.Rate), Reply.Pcm.Num(), Reply.Rate, *Reply.Text);
            if (FParse::Param(FCommandLine::Get(), TEXT("PocketNativeQAExport")) && !Reply.Pcm.IsEmpty())
            {
                const FString Name = FString::Printf(TEXT("PocketQA/voice-%d-%d.wav"), bAlternate, Index);
                TArray<uint8> Wav;
                SerializeWaveFile(Wav, reinterpret_cast<const uint8*>(Reply.Pcm.GetData()), Reply.Pcm.Num()*2, 1, Reply.Rate);
                TestTrue(TEXT("synthetic fixture export"), FFileHelper::SaveArrayToFile(Wav, *(FPaths::ProjectSavedDir() / Name)));
            }
            Start = FPlatformTime::Seconds();
        }
        Local.Ask(Notes, TEXT("What is a disk?"));
        FJuneNativeReply Reply;
        Local.Poll(Reply);
        Local.Cancel(true);
        TestFalse(TEXT("cancel drops pending answer"), Local.Busy());
        Local.Ask(Notes, TEXT("I can't breathe"));
        while (!Local.Poll(Reply) && FPlatformTime::Seconds()-Start < 5.) FPlatformProcess::Sleep(.001f);
        TestTrue(TEXT("cancel cannot return previous reply"), Reply.bSupport && Reply.Pcm.IsEmpty());
    }
    return true;
}
#endif
#endif
