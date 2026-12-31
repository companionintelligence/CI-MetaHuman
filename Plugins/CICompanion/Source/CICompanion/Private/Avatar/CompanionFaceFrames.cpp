#include "Avatar/CompanionFaceFrames.h"
#include "Voice/CIVisemeInterop.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace CIFaceWire
{
	static bool Integer(const FJsonObject& Object, const TCHAR* Key, int32 Min, int32& Out)
	{
		const auto Value = Object.TryGetField(Key);
		if (!Value || Value->Type != EJson::Number) return false;
		const double N = Value->AsNumber();
		if (!FMath::IsFinite(N) || N < Min || N > MAX_int32 || N != static_cast<int32>(N)) return false;
		Out = static_cast<int32>(N);
		return true;
	}

	// Only target shapes declared by the shipped CC profile. No ordinal writes,
	// and no fabricated aliases for ARKit channels this rig cannot express.
	static const TMap<FName, FName>& CharacterCreator()
	{
		static const TMap<FName, FName> Map = {
			{TEXT("eyeBlinkLeft"), TEXT("Eye_Blink_L")}, {TEXT("eyeBlinkRight"), TEXT("Eye_Blink_R")},
			{TEXT("eyeWideLeft"), TEXT("Eye_Wide_L")}, {TEXT("eyeWideRight"), TEXT("Eye_Wide_R")},
			{TEXT("eyeSquintLeft"), TEXT("Eye_Squint_L")}, {TEXT("eyeSquintRight"), TEXT("Eye_Squint_R")},
			{TEXT("eyeLookOutLeft"), TEXT("Eye_L_Look_L")}, {TEXT("eyeLookInRight"), TEXT("Eye_R_Look_L")},
			{TEXT("eyeLookInLeft"), TEXT("Eye_L_Look_R")}, {TEXT("eyeLookOutRight"), TEXT("Eye_R_Look_R")},
			{TEXT("eyeLookUpLeft"), TEXT("Eye_L_Look_Up")}, {TEXT("eyeLookUpRight"), TEXT("Eye_R_Look_Up")},
			{TEXT("eyeLookDownLeft"), TEXT("Eye_L_Look_Down")}, {TEXT("eyeLookDownRight"), TEXT("Eye_R_Look_Down")},
			{TEXT("browDownLeft"), TEXT("Brow_Drop_L")}, {TEXT("browDownRight"), TEXT("Brow_Drop_R")},
			{TEXT("browOuterUpLeft"), TEXT("Brow_Raise_Outer_L")}, {TEXT("browOuterUpRight"), TEXT("Brow_Raise_Outer_R")},
			{TEXT("cheekSquintLeft"), TEXT("Cheek_Raise_L")}, {TEXT("cheekSquintRight"), TEXT("Cheek_Raise_R")},
			{TEXT("mouthSmileLeft"), TEXT("Mouth_Smile_L")}, {TEXT("mouthSmileRight"), TEXT("Mouth_Smile_R")},
			{TEXT("mouthFrownLeft"), TEXT("Mouth_Frown_L")}, {TEXT("mouthFrownRight"), TEXT("Mouth_Frown_R")},
			{TEXT("jawOpen"), TEXT("Jaw_Open")}, {TEXT("mouthClose"), TEXT("Mouth_Close")},
			{TEXT("tongueOut"), TEXT("V_Tongue_Out")}
		};
		return Map;
	}
}

bool FCompanionFaceFrames::Accept(const FString& Json)
{
	TSharedPtr<FJsonObject> Object;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) ||
		!Object || Object->Values.Num() != 5) return false;

	int32 NextGeneration, NextSample;
	FString Schema, State;
	const TSharedPtr<FJsonObject>* WeightsObject = nullptr;
	if (!Object->HasTypedField<EJson::String>(TEXT("schema")) ||
		!Object->TryGetStringField(TEXT("schema"), Schema) || !Schema.Equals(TEXT("ci.face.v1"), ESearchCase::CaseSensitive) ||
		!Object->HasTypedField<EJson::String>(TEXT("state")) ||
		!Object->TryGetStringField(TEXT("state"), State) ||
		!CIFaceWire::Integer(*Object, TEXT("generation"), 1, NextGeneration) ||
		!CIFaceWire::Integer(*Object, TEXT("sample"), 0, NextSample) ||
		!Object->TryGetObjectField(TEXT("weights"), WeightsObject) || !WeightsObject || !WeightsObject->IsValid()) return false;

	const bool bStop = State.Equals(TEXT("stop"), ESearchCase::CaseSensitive);
	if (bStop ? !(*WeightsObject)->Values.IsEmpty() : !State.Equals(TEXT("pose"), ESearchCase::CaseSensitive)) return false;
	if (NextGeneration < Generation || (NextGeneration == Generation &&
		(bRetired || NextSample < Sample || (NextSample == Sample && !bStop)))) return false;

	TMap<FName, float> NextPose;
	for (const auto& Entry : (*WeightsObject)->Values)
	{
		const FString Key(Entry.Key);
		if (!Entry.Value || Entry.Value->Type != EJson::Number ||
			!CIArkit::WireNames52().ContainsByPredicate([&Key](const FString& Name)
			{
				return Name.Equals(Key, ESearchCase::CaseSensitive);
			})) return false;
		const double Value = Entry.Value->AsNumber();
		if (!FMath::IsFinite(Value) || Value < 0. || Value > 1.) return false;
		NextPose.Emplace(FName(*Key), static_cast<float>(Value));
	}

	Generation = NextGeneration;
	Sample = NextSample;
	bRetired = bStop;
	Pose = MoveTemp(NextPose);
	return true;
}

void FCompanionFaceFrames::Retire()
{
	Pose.Reset();
	bRetired = true;
}

void FCompanionFaceFrames::BlendInto(TMap<FName, float>& Curves, FName Profile, bool bSpeaking) const
{
	if (Pose.IsEmpty()) return;
	const bool bCC = Profile == TEXT("CC");
	const bool bMH = Profile == TEXT("ARKitMH");
	if (!bCC && !bMH && Profile != TEXT("ARKit")) return;
	for (const auto& Pair : Pose)
	{
		const FName Key = Pair.Key;
		const float Weight = Pair.Value;
		if (bSpeaking)
		{
			// Keep active articulation (including silent closures) on the native
			// audio clock. The corners can still lift independently.
			const FString Name = Key.ToString();
			if (Name.StartsWith(TEXT("jaw")) || Key == TEXT("tongueOut") ||
				(Name.StartsWith(TEXT("mouth")) && !Name.StartsWith(TEXT("mouthSmile")) &&
				!Name.StartsWith(TEXT("mouthFrown")) && !Name.StartsWith(TEXT("mouthDimple")))) continue;
		}
		if (bMH && Key == TEXT("mouthClose")) continue; // absent in PA_MetaHuman_ARKit_Mapping
		if (bCC && Key == TEXT("browInnerUp"))
		{
			Curves.Add(TEXT("Brow_Raise_Inner_L"), Weight);
			Curves.Add(TEXT("Brow_Raise_Inner_R"), Weight);
			continue;
		}
		const FName Target = bCC ? CIFaceWire::CharacterCreator().FindRef(Key) : Key;
		if (Target.IsNone()) continue;
		// E and IH use a smile for articulation on the ARKit profile.
		if (bSpeaking && Curves.Contains(Target) &&
			(Key == TEXT("mouthSmileLeft") || Key == TEXT("mouthSmileRight"))) continue;
		const bool bLid = Key == TEXT("eyeBlinkLeft") || Key == TEXT("eyeBlinkRight");
		Curves.Add(Target, bLid ? FMath::Max(Weight, Curves.FindRef(Target)) : Weight);
	}

	// Resolve widening last so packet order cannot change whether an eye closes.
	auto Resolve = [&](FName Blink, FName Wide)
	{
		if (!Pose.Contains(Blink) && !Pose.Contains(Wide)) return;
		const FName LidKey = bCC ? CIFaceWire::CharacterCreator().FindRef(Blink) : Blink;
		const FName WideKey = bCC ? CIFaceWire::CharacterCreator().FindRef(Wide) : Wide;
		if (float* Open = Curves.Find(WideKey))
			*Open *= 1.f - FMath::Clamp(Curves.FindRef(LidKey), 0.f, 1.f);
	};
	Resolve(TEXT("eyeBlinkLeft"), TEXT("eyeWideLeft"));
	Resolve(TEXT("eyeBlinkRight"), TEXT("eyeWideRight"));
}
