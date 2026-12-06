#include "FpvGameMode.h"
#include "FpvDronePawn.h"
#include "FpvHUD.h"
#include "FreeFlyMapGenerator.h"
#include "EngineUtils.h"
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

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	World->SpawnActor<AFreeFlyMapGenerator>(AFreeFlyMapGenerator::StaticClass(), FTransform::Identity, Params);
}

APawn* AFpvGameMode::SpawnDefaultPawnAtTransform_Implementation(AController* NewPlayer, const FTransform& SpawnTransform)
{
	// Empty levels have no PlayerStart, so the default spawn is the world origin. Lift the quad 3 m above the ground.
	FTransform T = SpawnTransform;
	if (T.GetLocation().Z < 100.f)
	{
		T.SetLocation(T.GetLocation() + FVector(0.f, 0.f, 300.f));
	}
	return Super::SpawnDefaultPawnAtTransform_Implementation(NewPlayer, T);
}
