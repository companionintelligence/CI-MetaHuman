#pragma once

#include "CoreMinimal.h"

/**
 * One actor, one session. Call Accept on the game thread when the playback cursor
 * reaches the frame's 24 kHz sample offset. The receiver never waits for audio.
 */
class CICOMPANION_API FCompanionFaceFrames
{
public:
	bool Accept(const FString& Json);
	void Retire();
	void Reset() { *this = FCompanionFaceFrames(); }

	// Compose over a fresh native frame, never over the previous composite.
	void BlendInto(TMap<FName, float>& Curves, FName Profile, bool bSpeaking) const;
	const TMap<FName, float>& Weights() const { return Pose; }

private:
	TMap<FName, float> Pose;
	int32 Generation = 0;
	int32 Sample = 0;
	bool bRetired = false;
};
