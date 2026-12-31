#pragma once
#include "CoreMinimal.h"

// Separate from the development gallery's HTTP bridge. Packaging the runtime
// is an explicit decision, even for a local Development build.
#if PLATFORM_LINUX && (!UE_BUILD_SHIPPING || defined(CI_POCKET_NATIVE_PACK))
#define JUNE_POCKET_NATIVE 1
#else
#define JUNE_POCKET_NATIVE 0
#endif

#if JUNE_POCKET_NATIVE
struct FJuneNativeReply
{
    FString Text;
    TArray<int16> Pcm;
    int32 Rate = 0;
    bool bSupport = false;
};

// Game-thread facade. Only a single background task at a time owns the model.
class FJunePocketNative final
{
public:
    explicit FJunePocketNative(bool bAlternateVoice);
    ~FJunePocketNative();
    void Ask(FString Notes, FString Question);
    void Cancel(bool bReset);
    bool Poll(FJuneNativeReply& Reply);
    bool Busy() const;
private:
    struct FState;
    TUniquePtr<FState> State;
};
#endif
