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
        // Keep Linux opt-in at launch. Other desktop clients require a private
        // Development build too. UE's XCurl Windows target lacks native libcurl.
        bool bPocket = Target.Platform == UnrealTargetPlatform.Linux;
        if (Target.Configuration == UnrealTargetConfiguration.Development &&
            (Target.Platform == UnrealTargetPlatform.Mac ||
             (Target.Platform == UnrealTargetPlatform.Win64 && !Target.WindowsPlatform.bUseXCurl)))
        {
            string DesktopMarker = System.IO.Path.Combine(ModuleDirectory, "PocketDesktop.local");
            ExternalDependencies.Add(DesktopMarker);
            bPocket = System.IO.File.Exists(DesktopMarker);
        }
        if (bPocket && Target.Configuration != UnrealTargetConfiguration.Shipping && Target.Type != TargetType.Server)
        {
            PrivateDefinitions.Add("CI_POCKET_DESKTOP=1");
            PrivateDependencyModuleNames.AddRange(new string[] { "ImageWrapper", "ImageCore", "RenderCore" });
            AddEngineThirdPartyPrivateStaticDependencies(Target, "libcurl");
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

		// The Montserrat font faces ship too (Config/DefaultGame.ini always-cooks /Game/Fonts), and
		// the SIL Open Font License wants its text with every copy of the fonts, so NOTICE.md asks
		// every packaged build to carry it: <archive>/MetaHumanLocalLLM/Content/Fonts/OFL-Montserrat.txt.
		RuntimeDependencies.Add("$(ProjectDir)/Content/Fonts/OFL-Montserrat.txt", StagedFileType.NonUFS);
	}
}
