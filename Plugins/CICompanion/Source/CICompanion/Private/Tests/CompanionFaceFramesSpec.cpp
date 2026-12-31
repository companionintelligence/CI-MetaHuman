#include "Avatar/CompanionFaceFrames.h"
#include "Avatar/CompanionFaceComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Voice/CIVisemeInterop.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
BEGIN_DEFINE_SPEC(FCompanionFaceFramesSpec, "CICompanion.FaceFrames", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
END_DEFINE_SPEC(FCompanionFaceFramesSpec)

void FCompanionFaceFramesSpec::Define()
{
	It("replays the cross-engine fixture and preserves state on every rejection", [this]()
	{
		const FString Path = FPaths::ProjectPluginsDir() /
			TEXT("CICompanion/Source/CICompanion/Private/Tests/FaceFrameConformance.json");
		FString Body;
		TSharedPtr<FJsonObject> Root;
		if (!TestTrue(TEXT("fixture"), FFileHelper::LoadFileToString(Body, *Path) &&
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Root))) return;
		const auto& Channels = Root->GetArrayField(TEXT("channels"));
		TestEqual(TEXT("count"), Channels.Num(), 52);
		for (const auto& Channel : Channels)
		{
			const FString Name = Channel->AsString();
			TestTrue(Name, CIArkit::WireNames52().ContainsByPredicate([&Name](const FString& Candidate)
			{
				return Name.Equals(Candidate, ESearchCase::CaseSensitive);
			}));
		}

		FCompanionFaceFrames Receiver;
		TMap<FName, float> Expected;
		for (const auto& Entry : Root->GetArrayField(TEXT("cases")))
		{
			const auto& Row = Entry->AsObject();
			const FString Label = Row->GetStringField(TEXT("name"));
			const bool bAccept = Row->GetBoolField(TEXT("accept"));
			const auto& Frame = Row->GetObjectField(TEXT("frame"));
			FString Payload;
			FJsonSerializer::Serialize(Frame.ToSharedRef(), TJsonWriterFactory<>::Create(&Payload));
			TestEqual(Label, Receiver.Accept(Payload), bAccept);
			if (bAccept)
			{
				Expected.Reset();
				for (const auto& Weight : Frame->GetObjectField(TEXT("weights"))->Values)
					Expected.Add(FName(*FString(Weight.Key)), static_cast<float>(Weight.Value->AsNumber()));
			}
			TestTrue(Label + TEXT(" snapshot"), Receiver.Weights().OrderIndependentCompareEqual(Expected));
			TMap<FName, float> Rendered;
			Receiver.BlendInto(Rendered, TEXT("ARKit"), false);
			TestEqual(Label + TEXT(" rendered count"), Rendered.Num(), Expected.Num());
			for (const auto& Pair : Expected)
			{
				float Value = Pair.Value;
				if (Pair.Key == TEXT("eyeWideLeft")) Value *= 1.f - Expected.FindRef(TEXT("eyeBlinkLeft"));
				if (Pair.Key == TEXT("eyeWideRight")) Value *= 1.f - Expected.FindRef(TEXT("eyeBlinkRight"));
				TestEqual(Label + TEXT(" / ") + Pair.Key.ToString(), Rendered.FindRef(Pair.Key), Value);
			}
		}
	});

	It("rejects wrong JSON types and case before consuming a generation", [this]()
	{
		FCompanionFaceFrames Receiver;
		const FString Header = TEXT(R"({"schema":"ci.face.v1","generation":1,"sample":0,"state":"pose","weights":)");
		for (const TCHAR* Invalid : {TEXT("[]}"), TEXT("null}"), TEXT("false}"), TEXT("1}"), TEXT(R"({"browInnerUp":-0.01}})")})
			TestFalse(Invalid, Receiver.Accept(Header + Invalid));
		const FString Valid = Header + TEXT("{}}");
		TestFalse(TEXT("uppercase state"), Receiver.Accept(Valid.Replace(TEXT("pose"), TEXT("POSE"))));
		TestFalse(TEXT("uppercase schema"), Receiver.Accept(Valid.Replace(TEXT("ci.face.v1"), TEXT("CI.FACE.V1"))));
		TestFalse(TEXT("overflow"), Receiver.Accept(Valid.Replace(TEXT("1,"), TEXT("2147483648,"))));
		TestFalse(TEXT("string offset"), Receiver.Accept(Valid.Replace(TEXT(":0,"), TEXT(R"(:"0",)"))));
		TestTrue(TEXT("valid sample remains available"), Receiver.Accept(Valid));
	});

	It("keeps articulation and involuntary closure on both named profiles", [this]()
	{
		FCompanionFaceFrames Receiver;
		const FString Data = TEXT(R"({"schema":"ci.face.v1","generation":1,"sample":0,"state":"pose","weights":{"jawOpen":1,"browInnerUp":0.6,"eyeWideLeft":0.9,"eyeBlinkLeft":0,"eyeLookInRight":0.2,"mouthClose":1}})");
		TestTrue(TEXT("pose"), Receiver.Accept(Data));
		TMap<FName, float> CC = {{TEXT("Eye_Blink_L"),1.f}, {TEXT("Jaw_Open"),.3f}, {TEXT("unrelated"),.5f}};
		Receiver.BlendInto(CC, TEXT("CC"), true);
		TestEqual(TEXT("blink"), CC.FindRef(TEXT("Eye_Blink_L")), 1.f);
		TestEqual(TEXT("widen"), CC.FindRef(TEXT("Eye_Wide_L")), 0.f);
		TestEqual(TEXT("jaw"), CC.FindRef(TEXT("Jaw_Open")), .3f);
		TestEqual(TEXT("gaze"), CC.FindRef(TEXT("Eye_R_Look_L")), .2f);
		TestEqual(TEXT("left"), CC.FindRef(TEXT("Brow_Raise_Inner_L")), .6f);
		TestEqual(TEXT("right"), CC.FindRef(TEXT("Brow_Raise_Inner_R")), .6f);
		TestEqual(TEXT("other"), CC.FindRef(TEXT("unrelated")), .5f);
		TMap<FName, float> MH;
		Receiver.BlendInto(MH, TEXT("ARKitMH"), false);
		TestFalse(TEXT("unsupported"), MH.Contains(TEXT("mouthClose")));
		TestEqual(TEXT("jaw when silent"), MH.FindRef(TEXT("jawOpen")), 1.f);
		Receiver.Retire();
		TestTrue(TEXT("interrupt clears"), Receiver.Weights().IsEmpty());
		TestFalse(TEXT("late"), Receiver.Accept(Data));
		Receiver.Reset();
		TestTrue(TEXT("new session"), Receiver.Accept(Data));
	});

	It("updates a mesh immediately and restores the native frame and borrowed targets", [this]()
	{
		auto* Driver = NewObject<UCompanionFaceComponent>();
		Driver->SetProfile(FFaceProfile::ARKitMH());
		TestFalse(TEXT("MH excludes mouthClose"), Driver->LiveLinkChannels().Contains(TEXT("mouthClose")));
		TestTrue(TEXT("MH additional channels"), Driver->LiveLinkChannels().Contains(TEXT("noseSneerRight")));
		Driver->SetProfile(FFaceProfile::ARKit());
		auto* Mesh = NewObject<USkeletalMeshComponent>();
		Driver->SetTargetMesh(Mesh);
		Driver->ApplyCurves({{TEXT("browInnerUp"), .25f}});
		TestFalse(TEXT("borrowed channel is outside the native set"), Driver->GetProfileCurves().Contains(TEXT("noseSneerRight")));
		Mesh->SetMorphTarget(TEXT("noseSneerRight"), .2f);
		TestTrue(TEXT("pose"), Driver->ApplyFaceFrame(TEXT(R"({"schema":"ci.face.v1","generation":1,"sample":0,"state":"pose","weights":{"noseSneerRight":0.8,"browInnerUp":0.9}})")));
		TestEqual(TEXT("borrowed"), Mesh->GetMorphTarget(TEXT("noseSneerRight")), .8f);
		TestEqual(TEXT("brow"), Mesh->GetMorphTarget(TEXT("browInnerUp")), .9f);
		TestTrue(TEXT("sparse"), Driver->ApplyFaceFrame(TEXT(R"({"schema":"ci.face.v1","generation":1,"sample":1,"state":"pose","weights":{"browInnerUp":0.7}})")));
		TestEqual(TEXT("restore borrowed"), Mesh->GetMorphTarget(TEXT("noseSneerRight")), .2f);
		TestTrue(TEXT("stop"), Driver->ApplyFaceFrame(TEXT(R"({"schema":"ci.face.v1","generation":1,"sample":1,"state":"stop","weights":{}})")));
		TestEqual(TEXT("restore native"), Mesh->GetMorphTarget(TEXT("browInnerUp")), .25f);
		Driver->ApplyCurves({{TEXT("jawOpen"), .42f}, {TEXT("mouthSmileLeft"), .19f}}, true);
		TestTrue(TEXT("speech"), Driver->ApplyFaceFrame(TEXT(R"({"schema":"ci.face.v1","generation":2,"sample":0,"state":"pose","weights":{"jawOpen":1,"mouthSmileLeft":1,"browInnerUp":0.9}})")));
		TestEqual(TEXT("protect external speech"), Mesh->GetMorphTarget(TEXT("jawOpen")), .42f);
		TestEqual(TEXT("protect vowel"), Mesh->GetMorphTarget(TEXT("mouthSmileLeft")), .19f);
		TestEqual(TEXT("brow during speech"), Mesh->GetMorphTarget(TEXT("browInnerUp")), .9f);
		Driver->StopSpeaking();
		TestEqual(TEXT("interrupt"), Mesh->GetMorphTarget(TEXT("browInnerUp")), 0.f);
		TestFalse(TEXT("do not revive"), Driver->ApplyFaceFrame(TEXT(R"({"schema":"ci.face.v1","generation":2,"sample":1,"state":"pose","weights":{"jawOpen":1}})")));
	});
}
#endif
