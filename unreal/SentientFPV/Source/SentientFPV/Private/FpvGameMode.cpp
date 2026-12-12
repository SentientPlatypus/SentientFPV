#include "FpvGameMode.h"
#include "FpvDronePawn.h"
#include "FpvHUD.h"
#include "FreeFlyMapGenerator.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "Engine/World.h"

AFpvGameMode::AFpvGameMode()
{
	DefaultPawnClass = AFpvDronePawn::StaticClass();
	HUDClass = AFpvHUD::StaticClass();
}

void AFpvGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// Spawn the procedural FreeFly map if the level doesn't already contain one.
	for (TActorIterator<AFreeFlyMapGenerator> It(World); It; ++It)
	{
		return;
	}

	// Authored maps (built by Tools/build_maps.py) tag an actor; they bring their own terrain.
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->ActorHasTag(FName(TEXT("FpvAuthoredMap"))))
		{
			return;
		}
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	World->SpawnActor<AFreeFlyMapGenerator>(AFreeFlyMapGenerator::StaticClass(), FTransform::Identity, Params);
}

APawn* AFpvGameMode::SpawnDefaultPawnAtTransform_Implementation(AController* NewPlayer, const FTransform& SpawnTransform)
{
	// Without a PlayerStart, Play-in-Editor spawns at the editor camera, which can be far off the map.
	// Always start at the FreeFly map center (the pawn then places itself SpawnHeight above the ground).
	FTransform T = SpawnTransform;
	bool bHasPlayerStart = false;
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<APlayerStart> It(World); It; ++It)
		{
			// Skip the temporary start the editor drops at the camera for "Play from here".
			if (It->HasAnyFlags(RF_Transient) || It->GetClass()->GetName().Contains(TEXT("PlayerStartPIE")))
			{
				continue;
			}
			bHasPlayerStart = true;
			T = It->GetActorTransform();
			break;
		}
		if (!bHasPlayerStart)
		{
			FVector Center = FVector::ZeroVector;
			for (TActorIterator<AFreeFlyMapGenerator> It(World); It; ++It)
			{
				Center = It->GetActorLocation();
				break;
			}
			T = FTransform(FRotator::ZeroRotator, Center);
		}
	}
	UE_LOG(LogTemp, Log, TEXT("FPV spawn at %s (PlayerStart: %s)"), *T.GetLocation().ToString(), bHasPlayerStart ? TEXT("yes") : TEXT("no, map center"));
	return Super::SpawnDefaultPawnAtTransform_Implementation(NewPlayer, T);
}
