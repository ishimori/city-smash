using UnrealBuildTool;

public class CitySmashTarget : TargetRules
{
	public CitySmashTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.V8;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
		ExtraModuleNames.Add("CitySmash");
	}
}
