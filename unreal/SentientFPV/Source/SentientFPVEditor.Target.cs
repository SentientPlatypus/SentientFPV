using UnrealBuildTool;
using System.Collections.Generic;

public class SentientFPVEditorTarget : TargetRules
{
	public SentientFPVEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		ExtraModuleNames.Add("SentientFPV");
	}
}
