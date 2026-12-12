using UnrealBuildTool;

public class SentientFPV : ModuleRules
{
	public SentientFPV(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { 
			"Core", 
			"CoreUObject", 
			"Engine", 
			"InputCore",
			"EnhancedInput",
			"SentientFlight"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { });
	}
}
