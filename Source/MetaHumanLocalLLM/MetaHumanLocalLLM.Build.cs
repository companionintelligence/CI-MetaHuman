using UnrealBuildTool;

// The primary game hosts the optional museum. Other projects can still use CICompanion on its own.
public class MetaHumanLocalLLM : ModuleRules
{
	public MetaHumanLocalLLM(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[] { "HairStrandsCore", "PhysicsCore" });
		if (Target.Platform == UnrealTargetPlatform.Linux && Target.Type == TargetType.Game &&
            (Target.Configuration == UnrealTargetConfiguration.Development || Target.Configuration == UnrealTargetConfiguration.Shipping))
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "AVCodecsCore", "NVENC", "CUDA" });
			PrivateDefinitions.Add("JUNE_NVENC_STAGE=1");
			// A private, disposable QA build can exercise a real Shipping renderer.
			// No PCM file reader, camera tests, or telemetry in regular Shipping packages.
			if (Target.Configuration == UnrealTargetConfiguration.Shipping)
			{
				string OptIn = System.IO.Path.Combine(ModuleDirectory, "PrivateMuseumQA.local");
				ExternalDependencies.Add(OptIn);
				if (System.IO.File.Exists(OptIn))
					PrivateDefinitions.Add("JUNE_MUSEUM_SHIPPING_QA=1");
			}
		}
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"CICompanion", "HTTP", "Json", "Slate", "SlateCore", "InputCore", "RHI", "ProceduralMeshComponent"
		});

		// The licence and attributions travel with every package, staged as loose (NonUFS) files
		// beside the paks: <archive>/MetaHumanLocalLLM/LICENSE, NOTICE.md and CREDITS.md. The cooked
		// machine room contains eight CC BY 4.0 Sketchfab models, and CC BY requires their attribution
		// wherever the set is shared (NOTICE.md, "3D models under CC BY 4.0"). PolyForm Noncommercial
		// requires its terms and Required Notice to go with every copy. Staged here rather than copied
		// by each build script, so every packaging path gets them: Scripts/BuildNative.ps1 and both
		// Dockerfiles only check that the package came out with all three.
		foreach (string LegalFile in new string[] { "LICENSE", "NOTICE.md", "CREDITS.md" })
		{
			RuntimeDependencies.Add("$(ProjectDir)/" + LegalFile, StagedFileType.NonUFS);
		}

		// Keep the portrait data and upstream notice alongside the cooked game.
		foreach (string Portrait in new[] { "jack", "jane", "john", "sasha" })
		{
			RuntimeDependencies.Add("$(ProjectDir)/Content/Neural/" + Portrait + ".splat", StagedFileType.NonUFS);
			RuntimeDependencies.Add("$(ProjectDir)/Content/Neural/" + Portrait + ".face", StagedFileType.NonUFS);
		}
		RuntimeDependencies.Add("$(ProjectDir)/Content/Neural/gsplat-talkinghead.txt", StagedFileType.NonUFS);

		// The Montserrat font faces ship too (Config/DefaultGame.ini always-cooks /Game/Fonts), and
		// the SIL Open Font License wants its text with every copy of the fonts, so NOTICE.md asks
		// every packaged build to carry it: <archive>/MetaHumanLocalLLM/Content/Fonts/OFL-Montserrat.txt.
		RuntimeDependencies.Add("$(ProjectDir)/Content/Fonts/OFL-Montserrat.txt", StagedFileType.NonUFS);
	}
}
