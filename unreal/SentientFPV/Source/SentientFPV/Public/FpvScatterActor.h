#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FpvScatterActor.generated.h"

class UHierarchicalInstancedStaticMeshComponent;

/**
 * One hierarchical instanced mesh (trees, rocks, grass, building blocks).
 * Filled in by Tools/build_maps.py; instances are saved with the level.
 */
UCLASS()
class SENTIENTFPV_API AFpvScatterActor : public AActor
{
	GENERATED_BODY()

public:
	AFpvScatterActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Scatter")
	TObjectPtr<UHierarchicalInstancedStaticMeshComponent> Instances;
};
