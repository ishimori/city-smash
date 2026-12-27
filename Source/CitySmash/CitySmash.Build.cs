using UnrealBuildTool;

public class CitySmash : ModuleRules
{
	public CitySmash(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "InputCore", "PhysicsCore", "Chaos",
			"GeometryCollectionEngine", "Slate", "SlateCore", "RHI", "RenderCore", "MeshDescription", "StaticMeshDescription", "AudioMixer" });
	}
}
