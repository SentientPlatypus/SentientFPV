#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "FpvGameMode.generated.h"

UCLASS()
class SENTIENTFPV_API AFpvGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AFpvGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual APawn* SpawnDefaultPawnAtTransform_Implementation(AController* NewPlayer, const FTransform& SpawnTransform) override;
};
