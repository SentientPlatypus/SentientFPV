#include "SentientFlight.h"
#include "Interfaces/IPluginManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "FSentientFlightModule"

void FSentientFlightModule::StartupModule()
{
#if PLATFORM_WINDOWS
	const FString BaseDir = IPluginManager::Get().FindPlugin(TEXT("SentientFlight"))->GetBaseDir();
	const FString DllPath = FPaths::Combine(BaseDir, TEXT("Source/ThirdParty/fpv-ffi/lib/Win64/fpv_ffi.dll"));
	FfiHandle = FPlatformProcess::GetDllHandle(*DllPath);
	if (!FfiHandle)
	{
		UE_LOG(LogTemp, Error, TEXT("SentientFlight: failed to load %s. Run scripts/build_ffi.ps1."), *DllPath);
	}
#endif
	UE_LOG(LogTemp, Log, TEXT("SentientFlight module started"));
}

void FSentientFlightModule::ShutdownModule()
{
	if (FfiHandle)
	{
		FPlatformProcess::FreeDllHandle(FfiHandle);
		FfiHandle = nullptr;
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FSentientFlightModule, SentientFlight)
