using System.IO;
using UnrealBuildTool;

public class SentientFlight : ModuleRules
{
	public SentientFlight(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { "Projects", "Slate", "SlateCore", "Json", "RenderCore", "RHI", "PhysicsCore", "AssetRegistry",
			"HTTP", "MeshDescription", "StaticMeshDescription", "ProceduralMeshComponent", "GeometryCore", "GeometryAlgorithms", "ImageCore" });
		
		string ThirdPartyPath = Path.Combine(ModuleDirectory, "../ThirdParty");
		string FpvFfiPath = Path.Combine(ThirdPartyPath, "fpv-ffi");
		
		PublicIncludePaths.Add(Path.Combine(FpvFfiPath, "include"));
		
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			string LibPath = Path.Combine(FpvFfiPath, "lib/Win64");
			
			PublicAdditionalLibraries.Add(Path.Combine(LibPath, "fpv_ffi.lib"));
			
			string DllPath = Path.Combine(LibPath, "fpv_ffi.dll");
			if (File.Exists(DllPath))
			{
				RuntimeDependencies.Add("$(PluginDir)/Source/ThirdParty/fpv-ffi/lib/Win64/fpv_ffi.dll");
			}
			
			PublicDelayLoadDLLs.Add("fpv_ffi.dll");
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			string LibPath = Path.Combine(FpvFfiPath, "lib/Linux");
			PublicAdditionalLibraries.Add(Path.Combine(LibPath, "libfpv_ffi.a"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			string LibPath = Path.Combine(FpvFfiPath, "lib/Mac");
			PublicAdditionalLibraries.Add(Path.Combine(LibPath, "libfpv_ffi.a"));
		}
	}
}
