using UnrealBuildTool;

public class FCAnimTools : ModuleRules
{
	public FCAnimTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;   // the shared engine PCH would be built without the definition below
		bUseUnity = false;
		// Unreal 5.3's headers misdetect the ASan header that newer MSVC toolsets ship (__has_feature on MSVC).
		PublicDefinitions.Add("PLATFORM_HAS_ASAN_INCLUDE=0");
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new string[] {
			"UnrealEd", "AnimGraph", "AnimGraphRuntime", "BlueprintGraph", "AssetTools", "Kismet",
			"IKRig", "IKRigEditor", "IKRigDeveloper", "PBIK" });
	}
}
