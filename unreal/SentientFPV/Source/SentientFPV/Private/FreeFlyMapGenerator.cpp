#include "FreeFlyMapGenerator.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/World.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"

AFreeFlyMapGenerator::AFreeFlyMapGenerator()
{
	PrimaryActorTick.bCanEverTick = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
}

void AFreeFlyMapGenerator::BeginPlay()
{
	Super::BeginPlay();

	if (bAutoGenerateOnBeginPlay)
	{
		GenerateMap();
	}
}

void AFreeFlyMapGenerator::GenerateMap()
{
	UE_LOG(LogTemp, Log, TEXT("Generating FreeFly map..."));

	CreateGround();
	SetupLighting();
	CreateSkyAtmosphere();

	FRandomStream RandomStream(42);

	for (int32 i = 0; i < NumGates; ++i)
	{
		float Angle = (float)i / (float)NumGates * 2.0f * PI;
		float Distance = RandomStream.FRandRange(MapRadius * 0.3f, MapRadius * 0.8f);
		float X = FMath::Cos(Angle) * Distance;
		float Y = FMath::Sin(Angle) * Distance;
		float Z = RandomStream.FRandRange(200.0f, 800.0f);

		FVector Location(X, Y, Z);
		FRotator Rotation(0.0f, FMath::RadiansToDegrees(Angle) + 90.0f, 0.0f);

		CreateGate(Location, Rotation);
	}

	for (int32 i = 0; i < NumPillars; ++i)
	{
		float Angle = RandomStream.FRandRange(0.0f, 2.0f * PI);
		float Distance = RandomStream.FRandRange(MapRadius * 0.2f, MapRadius);
		float X = FMath::Cos(Angle) * Distance;
		float Y = FMath::Sin(Angle) * Distance;
		float Height = RandomStream.FRandRange(PillarHeightMin, PillarHeightMax);

		FVector Location(X, Y, 0.0f);
		CreatePillar(Location, Height);
	}

	CreateBandoStructure();

	UE_LOG(LogTemp, Log, TEXT("FreeFly map generation complete"));
}

void AFreeFlyMapGenerator::CreateGround()
{
	UStaticMeshComponent* GroundPlane = NewObject<UStaticMeshComponent>(this);
	GroundPlane->RegisterComponent();
	GroundPlane->AttachToComponent(RootComponent, FAttachmentTransformRules::KeepRelativeTransform);

	UStaticMesh* PlaneMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (PlaneMesh)
	{
		GroundPlane->SetStaticMesh(PlaneMesh);
		GroundPlane->SetWorldScale3D(FVector(500.0f, 500.0f, 1.0f));
		GroundPlane->SetWorldLocation(FVector(0.0f, 0.0f, 0.0f));
		GroundPlane->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		GroundPlane->SetCollisionResponseToAllChannels(ECR_Block);
	}
}

void AFreeFlyMapGenerator::CreateSkyAtmosphere()
{
}

void AFreeFlyMapGenerator::CreateGate(FVector Location, FRotator Rotation)
{
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!CubeMesh)
	{
		return;
	}

	auto CreateBeam = [&](FVector LocalOffset, FVector Scale) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Beam = NewObject<UStaticMeshComponent>(this);
		Beam->RegisterComponent();
		Beam->AttachToComponent(RootComponent, FAttachmentTransformRules::KeepRelativeTransform);
		Beam->SetStaticMesh(CubeMesh);
		
		FTransform BeamTransform;
		BeamTransform.SetLocation(Location + Rotation.RotateVector(LocalOffset));
		BeamTransform.SetRotation(Rotation.Quaternion());
		BeamTransform.SetScale3D(Scale);
		
		Beam->SetWorldTransform(BeamTransform);
		Beam->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Beam->SetCollisionResponseToAllChannels(ECR_Block);
		
		return Beam;
	};

	float HalfWidth = GateWidth * 0.5f;
	float HalfHeight = GateHeight * 0.5f;
	float BeamWidth = GateThickness;

	CreateBeam(FVector(0.0f, -HalfWidth, HalfHeight), FVector(BeamWidth / 100.0f, BeamWidth / 100.0f, GateHeight / 100.0f));
	CreateBeam(FVector(0.0f, HalfWidth, HalfHeight), FVector(BeamWidth / 100.0f, BeamWidth / 100.0f, GateHeight / 100.0f));
	CreateBeam(FVector(0.0f, 0.0f, GateHeight), FVector(BeamWidth / 100.0f, GateWidth / 100.0f, BeamWidth / 100.0f));
}

void AFreeFlyMapGenerator::CreatePillar(FVector Location, float Height)
{
	UStaticMesh* CylinderMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (!CylinderMesh)
	{
		return;
	}

	UStaticMeshComponent* Pillar = NewObject<UStaticMeshComponent>(this);
	Pillar->RegisterComponent();
	Pillar->AttachToComponent(RootComponent, FAttachmentTransformRules::KeepRelativeTransform);
	Pillar->SetStaticMesh(CylinderMesh);
	
	float ScaleXY = PillarRadius / 50.0f;
	float ScaleZ = Height / 100.0f;
	
	Pillar->SetWorldLocation(Location + FVector(0.0f, 0.0f, Height * 0.5f));
	Pillar->SetWorldScale3D(FVector(ScaleXY, ScaleXY, ScaleZ));
	Pillar->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Pillar->SetCollisionResponseToAllChannels(ECR_Block);
}

void AFreeFlyMapGenerator::CreateBandoStructure()
{
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!CubeMesh)
	{
		return;
	}

	FVector BandoCenter(3000.0f, 3000.0f, 0.0f);

	auto CreateWall = [&](FVector LocalOffset, FVector Scale)
	{
		UStaticMeshComponent* Wall = NewObject<UStaticMeshComponent>(this);
		Wall->RegisterComponent();
		Wall->AttachToComponent(RootComponent, FAttachmentTransformRules::KeepRelativeTransform);
		Wall->SetStaticMesh(CubeMesh);
		Wall->SetWorldLocation(BandoCenter + LocalOffset);
		Wall->SetWorldScale3D(Scale);
		Wall->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Wall->SetCollisionResponseToAllChannels(ECR_Block);
	};

	CreateWall(FVector(0.0f, -500.0f, 300.0f), FVector(10.0f, 1.0f, 6.0f));
	CreateWall(FVector(0.0f, 500.0f, 300.0f), FVector(10.0f, 1.0f, 6.0f));
	CreateWall(FVector(-500.0f, 0.0f, 300.0f), FVector(1.0f, 10.0f, 6.0f));
	CreateWall(FVector(500.0f, 0.0f, 300.0f), FVector(1.0f, 10.0f, 6.0f));

	CreateWall(FVector(0.0f, 0.0f, 0.0f), FVector(10.0f, 10.0f, 0.1f));

	CreateWall(FVector(-200.0f, 0.0f, 150.0f), FVector(2.0f, 2.0f, 3.0f));
	CreateWall(FVector(200.0f, 0.0f, 150.0f), FVector(2.0f, 2.0f, 3.0f));
	CreateWall(FVector(0.0f, -200.0f, 150.0f), FVector(2.0f, 2.0f, 3.0f));
	CreateWall(FVector(0.0f, 200.0f, 150.0f), FVector(2.0f, 2.0f, 3.0f));
}

void AFreeFlyMapGenerator::SetupLighting()
{
}
