#include "FpvScatterActor.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"

AFpvScatterActor::AFpvScatterActor()
{
	PrimaryActorTick.bCanEverTick = false;

	Instances = CreateDefaultSubobject<UHierarchicalInstancedStaticMeshComponent>(TEXT("Instances"));
	RootComponent = Instances;
	Instances->SetMobility(EComponentMobility::Static);
	Instances->SetCollisionObjectType(ECC_WorldStatic);
	Instances->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Instances->SetCollisionResponseToAllChannels(ECR_Block);
}
