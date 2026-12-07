#include "FpvDisplaySubsystem.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/ConfigCacheIni.h"
#include "Scalability.h"

namespace
{
	const TCHAR* FpvDisplayIniSection = TEXT("SentientFPV.Display");
	const TCHAR* FpvQualityNames[] = { TEXT("LOW"), TEXT("MEDIUM"), TEXT("HIGH"), TEXT("EPIC") };
	// Render resolution per preset (TSR upsamples to the window). 75% of 2560x1600 is ~1920x1200.
	const float FpvScreenPercentages[] = { 50.0f, 67.0f, 75.0f, 100.0f };
	const TCHAR* FpvStatsNames[] = { TEXT("OFF"), TEXT("FPS"), TEXT("UNIT"), TEXT("GRAPH") };

	// Stat overlays belong to the game viewport and survive map changes, so track them per viewport.
	int32 FpvStatsMode = 0;
	TWeakObjectPtr<UGameViewportClient> FpvStatsViewport;
}

bool UFpvDisplaySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UFpvDisplaySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFpvDisplaySubsystem, STATGROUP_Tickables);
}

void UFpvDisplaySubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	int32 Saved = 2;
	if (GConfig)
	{
		GConfig->GetInt(FpvDisplayIniSection, TEXT("QualityLevel"), Saved, GGameUserSettingsIni);
	}
	ApplyQuality(Saved);
}

void UFpvDisplaySubsystem::ApplyQuality(int32 Level)
{
	QualityLevel = FMath::Clamp(Level, 0, 3);

	const Scalability::FQualityLevels Current = Scalability::GetQualityLevels();
	Scalability::FQualityLevels Wanted = Current;
	Wanted.SetFromSingleQualityLevel(QualityLevel);
	Wanted.ResolutionQuality = FpvScreenPercentages[QualityLevel];
	if (!(Wanted == Current))
	{
		Scalability::SetQualityLevels(Wanted);
	}
	UE_LOG(LogTemp, Log, TEXT("FPV display: graphics %s (screen %.0f%%)"),
		FpvQualityNames[QualityLevel], FpvScreenPercentages[QualityLevel]);
}

void UFpvDisplaySubsystem::SetQualityLevel(int32 Level)
{
	ApplyQuality(Level);
	if (GConfig)
	{
		GConfig->SetInt(FpvDisplayIniSection, TEXT("QualityLevel"), QualityLevel, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
}

void UFpvDisplaySubsystem::CycleStats()
{
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC)
	{
		return;
	}
	UGameViewportClient* Viewport = World->GetGameViewport();
	if (FpvStatsViewport.Get() != Viewport)
	{
		FpvStatsViewport = Viewport;
		FpvStatsMode = 0;
	}

	// "stat X" toggles, so walk a fixed sequence and clear everything at the end.
	switch (FpvStatsMode)
	{
	case 0: PC->ConsoleCommand(TEXT("stat none"), false); PC->ConsoleCommand(TEXT("stat fps"), false); break;
	case 1: PC->ConsoleCommand(TEXT("stat unit"), false); break;
	case 2: PC->ConsoleCommand(TEXT("stat unitgraph"), false); break;
	default: PC->ConsoleCommand(TEXT("stat none"), false); break;
	}
	FpvStatsMode = (FpvStatsMode + 1) % 4;
}

void UFpvDisplaySubsystem::Tick(float DeltaTime)
{
	// Measured frame time (exponential average, ~0.5 s), independent of the stat overlays.
	if (DeltaTime > 0.0f)
	{
		SmoothedFrameSeconds = FMath::Lerp(SmoothedFrameSeconds, DeltaTime, FMath::Min(1.0f, DeltaTime * 2.0f));
	}

	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC)
	{
		return;
	}
	if (PC->WasInputKeyJustPressed(EKeys::F6))
	{
		SetQualityLevel((QualityLevel + 1) % 4);
	}
	if (PC->WasInputKeyJustPressed(EKeys::F7))
	{
		CycleStats();
	}
}

FString UFpvDisplaySubsystem::GetStatusLine() const
{
	const UWorld* World = GetWorld();
	const int32 Stats = (World && FpvStatsViewport.Get() == World->GetGameViewport()) ? FpvStatsMode : 0;
	const float Ms = SmoothedFrameSeconds * 1000.0f;
	return FString::Printf(TEXT("GFX %s [F6]   %.0f FPS  %.1f ms   STATS %s [F7]"),
		FpvQualityNames[QualityLevel], Ms > 0.0f ? 1000.0f / Ms : 0.0f, Ms, FpvStatsNames[Stats]);
}
