#pragma once
#include "CoreMinimal.h"

#if defined(CI_POCKET_DESKTOP) && CI_POCKET_DESKTOP && !UE_BUILD_SHIPPING
class ACameraActor;
class FJunePocket
{
public:
    virtual ~FJunePocket() = default;
    virtual void Tick() = 0;
    virtual void Close() = 0;
    static TSharedPtr<FJunePocket> Open(UWorld* World, ACameraActor* Camera);
};
#endif
