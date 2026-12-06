#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FreeFlyMapGenerator.generated.h"

UCLASS()
class SENTIENTFPV_API AFreeFlyMapGenerator : public AActor
{
	GENERATED_BODY()
	
public:	
	AFreeFlyMapGenerator();

protected:
	virtual void BeginPlay() override;

public:	
	UFUNCTION(BlueprintCallable, Category = "Map Generation")
	void GenerateMap();

protected:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	int32 NumGates = 8;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	int32 NumPillars = 15;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	float MapRadius = 10000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	float GateWidth = 400.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	float GateHeight = 400.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	float GateThickness = 20.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	float PillarRadius = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	float PillarHeightMin = 500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	float PillarHeightMax = 1500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map Generation")
	bool bAutoGenerateOnBeginPlay = true;

private:
	void CreateGround();
	void CreateSkyAtmosphere();
	void CreateGate(FVector Location, FRotator Rotation);
	void CreatePillar(FVector Location, float Height);
	void CreateBandoStructure();
	void SetupLighting();
};
