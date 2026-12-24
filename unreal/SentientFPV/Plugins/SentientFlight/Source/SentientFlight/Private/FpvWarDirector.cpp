#include "FpvWarDirector.h"
#include "UObject/StrongObjectPtr.h"
#include "FpvWarBuilding.h"
#include "FpvDronePawn.h"
#include "FpvDisplaySubsystem.h"
#include "FpvDemoCapture.h"
#include "FpvSynth.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimSequence.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Volume.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstance.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/ConstructorHelpers.h"
#include "CollisionQueryParams.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/UObjectIterator.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "UnrealClient.h"
#include "Misc/ScopeExit.h"
#include "Camera/PlayerCameraManager.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"

namespace
{
	const TCHAR* FpvWarIniSection = TEXT("SentientFPV.War");

	FString WarIniKey(const FString& Map, const TCHAR* Field)
	{
		return FString::Printf(TEXT("%s_%s"), *Map, Field);
	}

	FLinearColor Srgb(int32 R, int32 G, int32 B)
	{
		return FLinearColor(FColor(static_cast<uint8>(R), static_cast<uint8>(G), static_cast<uint8>(B)));
	}

	// Civilian palettes (sRGB picks, converted to linear).
	const FLinearColor& Pick(FRandomStream& Rng, const TArray<FLinearColor>& From)
	{
		return From[Rng.RandRange(0, From.Num() - 1)];
	}

	const TArray<FLinearColor>& TopColors()
	{
		static const TArray<FLinearColor> C = {
			Srgb(178, 34, 34), Srgb(32, 72, 150), Srgb(225, 225, 220), Srgb(230, 190, 40), Srgb(40, 120, 70),
			Srgb(120, 120, 125), Srgb(30, 30, 34), Srgb(235, 120, 30), Srgb(30, 140, 150), Srgb(210, 110, 150),
			Srgb(95, 60, 130), Srgb(160, 130, 95), Srgb(200, 60, 60), Srgb(70, 110, 190)
		};
		return C;
	}

	const TArray<FLinearColor>& PantsColors()
	{
		static const TArray<FLinearColor> C = {
			Srgb(40, 60, 100), Srgb(28, 28, 32), Srgb(150, 130, 95), Srgb(90, 90, 95), Srgb(55, 75, 120), Srgb(70, 55, 45)
		};
		return C;
	}

	const TArray<FLinearColor>& SkinColors()
	{
		static const TArray<FLinearColor> C = {
			Srgb(240, 200, 170), Srgb(225, 175, 140), Srgb(190, 140, 100), Srgb(150, 100, 70), Srgb(110, 75, 50), Srgb(80, 55, 40)
		};
		return C;
	}

	const TArray<FLinearColor>& HairColors()
	{
		static const TArray<FLinearColor> C = {
			Srgb(20, 16, 14), Srgb(60, 40, 25), Srgb(110, 75, 40), Srgb(200, 170, 110), Srgb(150, 150, 150), Srgb(35, 28, 22)
		};
		return C;
	}

	const TArray<FLinearColor>& CarColors()
	{
		static const TArray<FLinearColor> C = {
			Srgb(235, 235, 235), Srgb(170, 172, 178), Srgb(25, 25, 28), Srgb(165, 20, 25), Srgb(30, 60, 140),
			Srgb(95, 98, 105), Srgb(240, 190, 20), Srgb(30, 75, 50), Srgb(120, 30, 40), Srgb(200, 200, 205)
		};
		return C;
	}

	const TArray<FLinearColor>& VanColors()
	{
		static const TArray<FLinearColor> C = {
			Srgb(240, 240, 238), Srgb(240, 240, 238), Srgb(240, 240, 238), Srgb(175, 178, 182), Srgb(30, 50, 100),
			Srgb(230, 200, 40), Srgb(150, 30, 30)
		};
		return C;
	}

	// Tactical target look.
	const FLinearColor TacBlack(0.016f, 0.017f, 0.016f, 1.0f);
	const FLinearColor TacOlive(0.030f, 0.036f, 0.022f, 1.0f);
	const FLinearColor TacRed(1.0f, 0.10f, 0.02f, 1.0f);
	const FLinearColor Charcoal(0.012f, 0.011f, 0.010f, 1.0f);
	const FLinearColor Tyre(0.018f, 0.018f, 0.019f, 1.0f);
	const FLinearColor Glass(0.010f, 0.013f, 0.020f, 1.0f);
	const FLinearColor TrimDark(0.03f, 0.03f, 0.032f, 1.0f);
	const FLinearColor HeadLight(1.0f, 0.90f, 0.70f, 1.0f);
	const FLinearColor TailLight(1.0f, 0.03f, 0.015f, 1.0f);
	const FLinearColor BeaconColor(1.0f, 0.16f, 0.02f, 1.0f);
}

// =============================================================================================
// Agent
// =============================================================================================

AFpvWarAgent::AFpvWarAgent()
{
	PrimaryActorTick.bCanEverTick = false;
	SetActorEnableCollision(false);
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	RootComponent = Root;
}

void AFpvWarAgent::SetMidColor(UMaterialInstanceDynamic* Mid, const FLinearColor& Color, bool bGlow, float Intensity)
{
	if (!Mid)
	{
		return;
	}
	if (bGlow && bGlowMaterial)
	{
		Mid->SetVectorParameterValue(TEXT("Color"), Color);
		Mid->SetScalarParameterValue(TEXT("Intensity"), Intensity);
		Mid->SetScalarParameterValue(TEXT("PulseSpeed"), 0.0f);
	}
	else
	{
		Mid->SetVectorParameterValue(TEXT("Color"), bGlow ? Color * FMath::Clamp(Intensity / 4.0f, 0.2f, 1.0f) : Color);
	}
}

UMaterialInstanceDynamic* AFpvWarAgent::MakeMid(UMaterialInterface* Base, const FLinearColor& Color, bool bGlow, float Intensity)
{
	if (!Base)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, this);
	SetMidColor(Mid, Color, bGlow, Intensity);
	return Mid;
}

USceneComponent* AFpvWarAgent::AddPivot(USceneComponent* Parent, const FVector& Loc)
{
	USceneComponent* C = NewObject<USceneComponent>(this);
	C->SetMobility(EComponentMobility::Movable);
	C->SetupAttachment(Parent);
	C->SetRelativeLocation(Loc);
	C->RegisterComponent();
	return C;
}

UStaticMeshComponent* AFpvWarAgent::AddPart(USceneComponent* Parent, UStaticMesh* Mesh, const FVector& Loc, const FVector& SizeCm,
	const FRotator& Rot, UMaterialInstanceDynamic* Mid, bool bShadow)
{
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetMobility(EComponentMobility::Movable);
	C->SetupAttachment(Parent);
	if (Mesh)
	{
		C->SetStaticMesh(Mesh);
	}
	C->SetRelativeLocation(Loc);
	C->SetRelativeRotation(Rot);
	C->SetRelativeScale3D(SizeCm / 100.0f);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCollisionResponseToAllChannels(ECR_Ignore);
	C->SetGenerateOverlapEvents(false);
	C->SetCastShadow(bShadow);
	C->bReceivesDecals = false;
	C->SetCanEverAffectNavigation(false);
	// Crowds of hundreds: people vanish past 260 m, vehicles past 500 m (the HUD marks the target anyway).
	C->SetCachedMaxDrawDistance(Kind == EFpvWarKind::Person ? 26000.0f : 50000.0f);
	if (Mid)
	{
		C->SetMaterial(0, Mid);
	}
	C->RegisterComponent();
	Parts.Add(C);
	return C;
}

void AFpvWarAgent::Build(EFpvWarKind InKind, const FFpvWarKit& Kit, int32 Seed)
{
	Kind = InKind;
	bGlowMaterial = Kit.Glow != nullptr;
	FRandomStream Rng(Seed);
	UMaterialInterface* GlowBase = Kit.Glow ? Kit.Glow : Kit.Lit;

	NpcModels = Kit.Npcs;
	KitCube = Kit.Cube;
	KitCyl = Kit.Cylinder;
	KitSphere = Kit.Sphere;
	KitLit = Kit.Lit;
	KitGlow = Kit.Glow;
	KitGlassMat = Kit.Glass;
	KitCylinder = Kit.Cylinder;
	if (Kind == EFpvWarKind::Person)
	{
		CivMain = Pick(Rng, TopColors());
		CivSecond = Pick(Rng, PantsColors());
		MidSkin = MakeMid(Kit.Lit, Pick(Rng, SkinColors()), false, 0.0f);
		MidHair = MakeMid(Kit.Lit, Pick(Rng, HairColors()), false, 0.0f);
		BodyScale = Rng.FRandRange(0.90f, 1.07f);
	}
	else
	{
		CivMain = Pick(Rng, Kind == EFpvWarKind::Car ? CarColors() : VanColors());
		CivSecond = TrimDark;
		BodyScale = Kind == EFpvWarKind::Car ? Rng.FRandRange(0.92f, 1.05f) : Rng.FRandRange(0.96f, 1.04f);
	}
	MidMain = MakeMid(Kit.Lit, CivMain, false, 0.0f);
	MidSecond = MakeMid(Kit.Lit, CivSecond, false, 0.0f);
	MidDark = MakeMid(Kit.Lit, Tyre, false, 0.0f);
	MidGlass = MakeMid(Kit.Lit, Glass, false, 0.0f);
	MidTrim = MakeMid(Kit.Lit, TacBlack, false, 0.0f);
	MidHead = MakeMid(GlowBase, HeadLight, true, 3.0f);
	MidTail = MakeMid(GlowBase, TailLight, true, 2.5f);
	MidRed = MakeMid(GlowBase, TacRed, true, 3.5f);

	Body = AddPivot(Root, FVector::ZeroVector);
	switch (Kind)
	{
	case EFpvWarKind::Person:
		if (NpcModels.Num() > 0)
		{
			BuildAnimePerson(Rng);
		}
		else
		{
			BuildPerson(Kit);
		}
		break;
	case EFpvWarKind::Car: BuildCar(Kit); break;
	default: BuildVan(Kit); break;
	}
	ResetPose();
	SetTargetLook(false, false);
}

void AFpvWarAgent::BuildPerson(const FFpvWarKit& Kit)
{
	Body->SetRelativeScale3D(FVector(BodyScale));
	UStaticMesh* Cube = Kit.Cube;
	UStaticMesh* Sphere = Kit.Sphere ? Kit.Sphere : Kit.Cube;
	// Legs (hip pivots), shoes.
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		USceneComponent* Hip = AddPivot(Body, FVector(0.0f, 10.0f * Side, 92.0f));
		AddPart(Hip, Cube, FVector(0.0f, 0.0f, -44.0f), FVector(15.0f, 14.0f, 88.0f), FRotator::ZeroRotator, MidSecond, true);
		AddPart(Hip, Cube, FVector(5.0f, 0.0f, -87.0f), FVector(27.0f, 13.0f, 9.0f), FRotator::ZeroRotator, MidDark, false);
		Limbs.Add(Hip);
	}
	Upper = AddPivot(Body, FVector(0.0f, 0.0f, 92.0f));
	AddPart(Upper, Cube, FVector(0.0f, 0.0f, 5.0f), FVector(22.0f, 34.0f, 18.0f), FRotator::ZeroRotator, MidSecond, true);
	AddPart(Upper, Cube, FVector(0.0f, 0.0f, 38.0f), FVector(24.0f, 40.0f, 52.0f), FRotator::ZeroRotator, MidMain, true);
	AddPart(Upper, Cube, FVector(0.0f, 0.0f, 68.0f), FVector(10.0f, 10.0f, 9.0f), FRotator::ZeroRotator, MidSkin, false);
	AddPart(Upper, Sphere, FVector(1.0f, 0.0f, 82.0f), FVector(22.0f, 20.0f, 25.0f), FRotator::ZeroRotator, MidSkin, true);
	CivilianParts.Add(AddPart(Upper, Sphere, FVector(-1.5f, 0.0f, 87.5f), FVector(23.5f, 21.5f, 16.0f), FRotator::ZeroRotator, MidHair, false));
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		USceneComponent* Shoulder = AddPivot(Upper, FVector(0.0f, 25.0f * Side, 61.0f));
		AddPart(Shoulder, Cube, FVector(0.0f, 0.0f, -28.0f), FVector(11.0f, 10.0f, 56.0f), FRotator::ZeroRotator, MidMain, false);
		AddPart(Shoulder, Sphere, FVector(0.0f, 0.0f, -59.0f), FVector(10.0f, 9.0f, 11.0f), FRotator::ZeroRotator, MidSkin, false);
		if (Side < 0)
		{
			// Target: red tactical armband.
			TargetParts.Add(AddPart(Shoulder, Cube, FVector(0.0f, 0.0f, -14.0f), FVector(12.5f, 11.5f, 6.0f), FRotator::ZeroRotator, MidRed, false));
		}
		Limbs.Add(Shoulder);
	}
	// Target: plate-carrier vest, helmet, red visor glint.
	TargetParts.Add(AddPart(Upper, Cube, FVector(0.0f, 0.0f, 40.0f), FVector(29.0f, 44.0f, 36.0f), FRotator::ZeroRotator, MidTrim, true));
	TargetParts.Add(AddPart(Upper, Cube, FVector(0.0f, 0.0f, 26.0f), FVector(30.0f, 45.0f, 7.0f), FRotator::ZeroRotator, MidRed, false));
	TargetParts.Add(AddPart(Upper, Sphere, FVector(-0.5f, 0.0f, 88.5f), FVector(25.5f, 23.5f, 17.0f), FRotator::ZeroRotator, MidTrim, false));
	TargetParts.Add(AddPart(Upper, Cube, FVector(11.0f, 0.0f, 84.0f), FVector(3.0f, 16.0f, 4.0f), FRotator::ZeroRotator, MidRed, false));
}

void AFpvWarAgent::BuildCar(const FFpvWarKit& Kit)
{
	Body->SetRelativeScale3D(FVector(BodyScale, 1.0f, 1.0f));
	UStaticMesh* Cube = Kit.Cube;
	UStaticMesh* Cyl = Kit.Cylinder ? Kit.Cylinder : Kit.Cube;
	AddPart(Body, Cube, FVector(0.0f, 0.0f, 56.0f), FVector(440.0f, 178.0f, 52.0f), FRotator::ZeroRotator, MidMain, true);       // chassis
	AddPart(Body, Cube, FVector(0.0f, 0.0f, 33.0f), FVector(400.0f, 170.0f, 10.0f), FRotator::ZeroRotator, MidSecond, false);    // sill
	AddPart(Body, Cube, FVector(224.0f, 0.0f, 44.0f), FVector(14.0f, 176.0f, 24.0f), FRotator::ZeroRotator, MidSecond, false);   // bumpers
	AddPart(Body, Cube, FVector(-224.0f, 0.0f, 46.0f), FVector(14.0f, 176.0f, 24.0f), FRotator::ZeroRotator, MidSecond, false);
	GlassParts.Add(AddPart(Body, Cube, FVector(-20.0f, 0.0f, 104.0f), FVector(210.0f, 158.0f, 46.0f), FRotator::ZeroRotator, MidGlass, true));   // cabin glass
	AddPart(Body, Cube, FVector(-30.0f, 0.0f, 129.0f), FVector(172.0f, 162.0f, 7.0f), FRotator::ZeroRotator, MidMain, true);     // roof
	AddPart(Body, Cube, FVector(-22.0f, 0.0f, 104.0f), FVector(14.0f, 162.0f, 46.0f), FRotator::ZeroRotator, MidMain, false);    // B pillar
	GlassParts.Add(AddPart(Body, Cube, FVector(86.0f, 0.0f, 104.0f), FVector(74.0f, 156.0f, 4.0f), FRotator(-33.0f, 0.0f, 0.0f), MidGlass, false)); // windshield
	GlassParts.Add(AddPart(Body, Cube, FVector(-122.0f, 0.0f, 104.0f), FVector(58.0f, 156.0f, 4.0f), FRotator(38.0f, 0.0f, 0.0f), MidGlass, false)); // rear window
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		AddPart(Body, Cube, FVector(58.0f, 93.0f * Side, 92.0f), FVector(10.0f, 14.0f, 8.0f), FRotator::ZeroRotator, MidMain, false);   // mirrors
		AddPart(Body, Cube, FVector(221.0f, 58.0f * Side, 66.0f), FVector(6.0f, 38.0f, 13.0f), FRotator::ZeroRotator, MidHead, false);  // headlights
		AddPart(Body, Cube, FVector(-221.0f, 60.0f * Side, 70.0f), FVector(6.0f, 40.0f, 12.0f), FRotator::ZeroRotator, MidTail, false); // taillights
	}
	for (int32 i = 0; i < 4; ++i)
	{
		const float X = (i < 2) ? 140.0f : -138.0f;
		const float Y = (i % 2 == 0) ? 84.0f : -84.0f;
		USceneComponent* W = AddPivot(Body, FVector(X, Y, 32.0f));
		AddPart(W, Cyl, FVector::ZeroVector, FVector(64.0f, 64.0f, 22.0f), FRotator(0.0f, 0.0f, 90.0f), MidDark, true);
		AddPart(W, Cube, FVector(0.0f, 0.0f, 0.0f), FVector(40.0f, 24.0f, 7.0f), FRotator::ZeroRotator, MidSecond, false);
		Wheels.Add(W);
	}
	// Target: bull bar, red hood / roof stripes.
	TargetParts.Add(AddPart(Body, Cube, FVector(234.0f, 0.0f, 50.0f), FVector(10.0f, 150.0f, 34.0f), FRotator::ZeroRotator, MidTrim, true));
	TargetParts.Add(AddPart(Body, Cube, FVector(165.0f, 0.0f, 83.0f), FVector(105.0f, 22.0f, 2.0f), FRotator::ZeroRotator, MidRed, false));
	TargetParts.Add(AddPart(Body, Cube, FVector(-30.0f, 0.0f, 133.0f), FVector(150.0f, 22.0f, 2.0f), FRotator::ZeroRotator, MidRed, false));
}

void AFpvWarAgent::BuildVan(const FFpvWarKit& Kit)
{
	Body->SetRelativeScale3D(FVector(BodyScale, 1.0f, 1.0f));
	UStaticMesh* Cube = Kit.Cube;
	UStaticMesh* Cyl = Kit.Cylinder ? Kit.Cylinder : Kit.Cube;
	AddPart(Body, Cube, FVector(-72.0f, 0.0f, 137.0f), FVector(366.0f, 200.0f, 194.0f), FRotator::ZeroRotator, MidMain, true);   // cargo box
	AddPart(Body, Cube, FVector(186.0f, 0.0f, 112.0f), FVector(150.0f, 196.0f, 144.0f), FRotator::ZeroRotator, MidMain, true);    // cab
	AddPart(Body, Cube, FVector(-8.0f, 0.0f, 50.0f), FVector(510.0f, 192.0f, 26.0f), FRotator::ZeroRotator, MidSecond, false);    // skirt
	AddPart(Body, Cube, FVector(258.0f, 0.0f, 54.0f), FVector(14.0f, 194.0f, 30.0f), FRotator::ZeroRotator, MidSecond, false);    // bumpers
	AddPart(Body, Cube, FVector(-258.0f, 0.0f, 56.0f), FVector(14.0f, 194.0f, 30.0f), FRotator::ZeroRotator, MidSecond, false);
	AddPart(Body, Cube, FVector(252.0f, 0.0f, 158.0f), FVector(58.0f, 184.0f, 4.0f), FRotator(-62.0f, 0.0f, 0.0f), MidGlass, false); // windshield
	AddPart(Body, Cube, FVector(196.0f, 0.0f, 160.0f), FVector(78.0f, 198.0f, 40.0f), FRotator::ZeroRotator, MidGlass, false);   // side windows
	AddPart(Body, Cube, FVector(40.0f, 0.0f, 132.0f), FVector(4.0f, 202.0f, 150.0f), FRotator::ZeroRotator, MidSecond, false);    // door seam
	AddPart(Body, Cube, FVector(-256.0f, 0.0f, 140.0f), FVector(4.0f, 2.0f, 160.0f), FRotator::ZeroRotator, MidSecond, false);    // rear door split
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		AddPart(Body, Cube, FVector(232.0f, 104.0f * Side, 150.0f), FVector(12.0f, 14.0f, 18.0f), FRotator::ZeroRotator, MidSecond, false); // mirrors
		AddPart(Body, Cube, FVector(262.0f, 70.0f * Side, 88.0f), FVector(6.0f, 36.0f, 16.0f), FRotator::ZeroRotator, MidHead, false);
		AddPart(Body, Cube, FVector(-257.0f, 88.0f * Side, 120.0f), FVector(6.0f, 16.0f, 52.0f), FRotator::ZeroRotator, MidTail, false);
	}
	for (int32 i = 0; i < 4; ++i)
	{
		const float X = (i < 2) ? 176.0f : -150.0f;
		const float Y = (i % 2 == 0) ? 90.0f : -90.0f;
		USceneComponent* W = AddPivot(Body, FVector(X, Y, 36.0f));
		AddPart(W, Cyl, FVector::ZeroVector, FVector(72.0f, 72.0f, 24.0f), FRotator(0.0f, 0.0f, 90.0f), MidDark, true);
		AddPart(W, Cube, FVector::ZeroVector, FVector(44.0f, 26.0f, 8.0f), FRotator::ZeroRotator, MidSecond, false);
		Wheels.Add(W);
	}
	// Target: dark armour plates on the cargo sides, roof rack, red stripe.
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		TargetParts.Add(AddPart(Body, Cube, FVector(-70.0f, 104.0f * Side, 128.0f), FVector(300.0f, 7.0f, 118.0f), FRotator::ZeroRotator, MidTrim, true));
		TargetParts.Add(AddPart(Body, Cube, FVector(-70.0f, 108.0f * Side, 196.0f), FVector(300.0f, 3.0f, 8.0f), FRotator::ZeroRotator, MidRed, false));
	}
	TargetParts.Add(AddPart(Body, Cube, FVector(-72.0f, 0.0f, 241.0f), FVector(220.0f, 160.0f, 12.0f), FRotator::ZeroRotator, MidTrim, true));
	TargetParts.Add(AddPart(Body, Cube, FVector(186.0f, 0.0f, 186.0f), FVector(120.0f, 26.0f, 2.0f), FRotator::ZeroRotator, MidRed, false));
}

namespace { int32 FindTargetPreset(const FString& Want); }

void AFpvWarAgent::SetTargetLook(bool bTargetLook, bool bAnime)
{
	if (Skel)
	{
		// Anime people: a named target character (model + colours + accessories), civilians back to their own look.
		if (bTargetLook)
		{
			if (TargetPreset < 0)
			{
				int32 Pick = FMath::RandRange(0, NumTargetPresets() - 1);
				FString Want;
				if (FParse::Value(FCommandLine::Get(), TEXT("FpvWarTarget="), Want) && !Want.IsEmpty())
				{
				const int32 Found = FindTargetPreset(Want);
				if (Found != INDEX_NONE)
				{
					Pick = Found;
				}
				}
				BuildPreset(Pick);
			}
		}
		else if (TargetPreset >= 0)
		{
			ClearPresetParts();
			TargetPreset = -1;
			TargetName.Reset();
			ApplyNpcModel(CivModel, 1.0f);
			ApplyNpcTints(CivHair, CivTop, CivBottom, CivSkin);
		}
		else
		{
			ApplyNpcTints(CivHair, CivTop, CivBottom, CivSkin);
		}
		if (MidNpc)
		{
			MidNpc->SetScalarParameterValue(TEXT("Burnt"), 0.0f);
		}
		bBurntLook = false;
		return;
	}
	const float RedK = bAnime ? 0.8f : 1.0f;
	if (bTargetLook)
	{
		if (Kind == EFpvWarKind::Person)
		{
			SetMidColor(MidMain, TacBlack, false, 0.0f);
			SetMidColor(MidSecond, TacOlive, false, 0.0f);
		}
		else
		{
			SetMidColor(MidMain, Kind == EFpvWarKind::Car ? TacBlack : TacOlive, false, 0.0f);
			SetMidColor(MidSecond, TacBlack, false, 0.0f);
		}
		SetMidColor(MidRed, TacRed, true, 4.0f * RedK);
	}
	else
	{
		SetMidColor(MidMain, CivMain, false, 0.0f);
		SetMidColor(MidSecond, CivSecond, false, 0.0f);
	}
	SetMidColor(MidGlass, Glass, false, 0.0f);
	SetMidColor(MidHead, HeadLight, true, 3.0f * RedK);
	SetMidColor(MidTail, TailLight, true, 2.5f * RedK);
	for (UStaticMeshComponent* C : TargetParts)
	{
		C->SetVisibility(bTargetLook);
	}
	for (UStaticMeshComponent* C : CivilianParts)
	{
		C->SetVisibility(!bTargetLook);
	}
	bBurntLook = false;
}

void AFpvWarAgent::SetWrecked(bool bBurnt)
{
	WreckFall = 0.0f;
	bBurntLook = bBurnt;
	if (Skel)
	{
		Skel->bPauseAnims = true;
		if (MidNpc)
		{
			MidNpc->SetScalarParameterValue(TEXT("Burnt"), bBurnt ? 0.8f : 0.0f);
		}
		return;
	}
	if (bBurnt)
	{
		SetMidColor(MidMain, Charcoal, false, 0.0f);
		SetMidColor(MidSecond, Charcoal, false, 0.0f);
		SetMidColor(MidGlass, Charcoal, false, 0.0f);
		SetMidColor(MidRed, FLinearColor(1.0f, 0.25f, 0.03f, 1.0f), true, 2.0f);
	}
	SetMidColor(MidHead, HeadLight, true, 0.0f);
	SetMidColor(MidTail, TailLight, true, bBurnt ? 0.0f : 6.0f);
}

void AFpvWarAgent::ResetPose()
{
	WreckFall = 0.0f;
	StridePhase = 0.0f;
	if (Skel)
	{
		Skel->bPauseAnims = false;
	}
	Body->SetRelativeLocation(FVector::ZeroVector);
	Body->SetRelativeRotation(FRotator::ZeroRotator);
	for (USceneComponent* L : Limbs)
	{
		L->SetRelativeRotation(FRotator::ZeroRotator);
	}
	if (Upper)
	{
		Upper->SetRelativeLocation(FVector(0.0f, 0.0f, 92.0f));
		Upper->SetRelativeRotation(FRotator::ZeroRotator);
	}
}

void AFpvWarAgent::Animate(float Dt, float SpeedCms)
{
	if (Skel)
	{
		AnimateNpc(SpeedCms);
		if (bLimbBase && !bRagdoll)
		{
			ApplyLimp(Dt, SpeedCms);
		}
		return;
	}
	if (Kind == EFpvWarKind::Person)
	{
		if (Limbs.Num() < 4 || !Upper)
		{
			return;
		}
		const bool bRun = SpeedCms > 300.0f;
		const float Stride = bRun ? 180.0f : 120.0f;
		StridePhase = FMath::Fmod(StridePhase + SpeedCms * Dt / (2.0f * Stride) * 2.0f * PI, 2.0f * PI);
		const float K = FMath::Clamp(SpeedCms / 140.0f, 0.0f, 1.0f);
		const float Amp = K * (bRun ? 42.0f : 25.0f);
		const float S = FMath::Sin(StridePhase);
		Limbs[0]->SetRelativeRotation(FRotator(S * Amp, 0.0f, 0.0f));
		Limbs[1]->SetRelativeRotation(FRotator(-S * Amp, 0.0f, 0.0f));
		const float ArmBend = bRun ? 8.0f : 3.0f;
		Limbs[2]->SetRelativeRotation(FRotator(-S * Amp * 0.8f - ArmBend, 0.0f, -4.0f));
		Limbs[3]->SetRelativeRotation(FRotator(S * Amp * 0.8f - ArmBend, 0.0f, 4.0f));
		const float Bob = FMath::Abs(FMath::Cos(StridePhase)) * (bRun ? 3.5f : 1.6f) * K;
		Upper->SetRelativeLocation(FVector(0.0f, 0.0f, 92.0f + Bob));
		Upper->SetRelativeRotation(FRotator(-(bRun ? 11.0f : 3.0f) * FMath::Clamp(SpeedCms / 300.0f, 0.0f, 1.0f), 0.0f, 0.0f));
		return;
	}
	const float Radius = Kind == EFpvWarKind::Car ? 32.0f : 36.0f;
	WheelAngle = FMath::Fmod(WheelAngle + FMath::RadiansToDegrees(SpeedCms * Dt / Radius), 360.0f);
	for (USceneComponent* W : Wheels)
	{
		W->SetRelativeRotation(FRotator(-WheelAngle, 0.0f, 0.0f));
	}
}

void AFpvWarAgent::AnimateWreck(float Dt)
{
	if (bRagdoll)
	{
		return;   // physics owns the body
	}
	WreckFall = FMath::Min(1.0f, WreckFall + Dt / 0.45f);
	const float E = 1.0f - FMath::Square(1.0f - WreckFall);
	if (Kind == EFpvWarKind::Person)
	{
		Body->SetRelativeRotation(FRotator(84.0f * E, 0.0f, 0.0f));
		Body->SetRelativeLocation(FVector(0.0f, 0.0f, 12.0f * E));
	}
	else
	{
		Body->SetRelativeRotation(FRotator(0.0f, 0.0f, (bBurntLook ? 4.0f : 0.0f) * E));
		Body->SetRelativeLocation(FVector(0.0f, 0.0f, (bBurntLook ? -7.0f : 0.0f) * E));
	}
}

void AFpvWarAgent::GetBodyBox(FVector& OutCenter, FVector& OutExtent, FQuat& OutRot) const
{
	OutRot = GetActorQuat();
	const FVector Loc = GetActorLocation();
	switch (Kind)
	{
	case EFpvWarKind::Person:
		OutExtent = FVector(18.0f, 27.0f, 90.0f) * BodyScale;
		OutCenter = Loc + FVector(0.0f, 0.0f, OutExtent.Z);
		break;
	case EFpvWarKind::Car:
		OutExtent = FVector(228.0f * BodyScale, 93.0f, 70.0f);
		OutCenter = Loc + OutRot.RotateVector(FVector(0.0f, 0.0f, 72.0f));
		break;
	default:
		OutExtent = FVector(264.0f * BodyScale, 103.0f, 118.0f);
		OutCenter = Loc + OutRot.RotateVector(FVector(0.0f, 0.0f, 118.0f));
		break;
	}
}

FVector AFpvWarAgent::GetBodyCenter() const
{
	FVector C, E;
	FQuat Q;
	GetBodyBox(C, E, Q);
	return C;
}

float AFpvWarAgent::GetRadius() const
{
	switch (Kind)
	{
	case EFpvWarKind::Person: return 35.0f;
	case EFpvWarKind::Car: return 240.0f;
	default: return 275.0f;
	}
}

float AFpvWarAgent::GetHeight() const
{
	switch (Kind)
	{
	case EFpvWarKind::Person: return 180.0f * BodyScale;
	case EFpvWarKind::Car: return 135.0f;
	default: return 236.0f;
	}
}

float AFpvWarAgent::DistanceTo(const FVector& P) const
{
	if (Kind == EFpvWarKind::Person && !bWreck)
	{
		// Capsule through the body (arms swing inside the radius).
		const FVector Loc = GetActorLocation();
		const FVector A = Loc + FVector(0.0f, 0.0f, 28.0f * BodyScale);
		const FVector B = Loc + FVector(0.0f, 0.0f, 158.0f * BodyScale);
		return static_cast<float>(FMath::PointDistToSegment(P, A, B)) - 30.0f * BodyScale;
	}
	FVector C, E;
	FQuat Q;
	GetBodyBox(C, E, Q);
	const FVector L = Q.UnrotateVector(P - C);
	const FVector D(FMath::Abs(L.X) - E.X, FMath::Abs(L.Y) - E.Y, FMath::Abs(L.Z) - E.Z);
	const FVector Outside(FMath::Max(D.X, 0.0), FMath::Max(D.Y, 0.0), FMath::Max(D.Z, 0.0));
	const float Inside = static_cast<float>(FMath::Min(FMath::Max3(D.X, D.Y, D.Z), 0.0));
	return static_cast<float>(Outside.Size()) + Inside;
}


// ---- physical contact, blade cuts, ragdolls -----------------------------------------------------------

namespace
{
	float BoxDistance(const FVector& P, const FVector& C, const FVector& E, const FQuat& Q)
	{
		const FVector L = Q.UnrotateVector(P - C);
		const FVector D(FMath::Abs(L.X) - E.X, FMath::Abs(L.Y) - E.Y, FMath::Abs(L.Z) - E.Z);
		const FVector Outside(FMath::Max(D.X, 0.0), FMath::Max(D.Y, 0.0), FMath::Max(D.Z, 0.0));
		const float Inside = static_cast<float>(FMath::Min(FMath::Max3(D.X, D.Y, D.Z), 0.0));
		return static_cast<float>(Outside.Size()) + Inside;
	}
}

float AFpvWarAgent::ContactDistance(const FVector& P) const
{
	if (!bHost || Kind != EFpvWarKind::Car || bWreck)
	{
		return DistanceTo(P);
	}
	// The target's car: the quad can go in through the (breakable) windows; chassis and roof still block.
	const FQuat Q = GetActorQuat();
	const FVector Loc = GetActorLocation();
	const float Chassis = BoxDistance(P, Loc + Q.RotateVector(FVector(0.0f, 0.0f, 42.0f)), FVector(228.0f * BodyScale, 93.0f, 40.0f), Q);
	const float Roof = BoxDistance(P, Loc + Q.RotateVector(FVector(-30.0f * BodyScale, 0.0f, 131.0f)), FVector(86.0f * BodyScale, 81.0f, 4.0f), Q);
	return FMath::Min(Chassis, Roof);
}

float AFpvWarAgent::DistanceToCabin(const FVector& P) const
{
	const FQuat Q = GetActorQuat();
	return BoxDistance(P, GetActorLocation() + Q.RotateVector(FVector(-20.0f * BodyScale, 0.0f, 104.0f)), FVector(105.0f * BodyScale, 79.0f, 23.0f), Q);
}

bool AFpvWarAgent::HasPhysicsAsset() const
{
	return Skel && Skel->GetSkeletalMeshAsset() && Skel->GetPhysicsAsset() != nullptr;
}

bool AFpvWarAgent::HasPhysicsBodies() const
{
	return Skel && bBodiesOn && !bRagdoll && Skel->Bodies.Num() > 0;
}

void AFpvWarAgent::SetContactBodies(bool bOn)
{
	if (!Skel || bRagdoll)
	{
		return;
	}
	if (bOn && !HasPhysicsAsset())
	{
		return;
	}
	const ECollisionEnabled::Type Cur = Skel->GetCollisionEnabled();
	if (bOn && bBodiesOn && Cur == ECollisionEnabled::QueryOnly && Skel->Bodies.Num() > 0)
	{
		return;
	}
	if (!bOn && !bBodiesOn && Cur == ECollisionEnabled::NoCollision && Skel->Bodies.Num() == 0)
	{
		return;
	}
	bBodiesOn = bOn;
	if (bOn)
	{
		// Query-only, every channel ignored: nothing else (drone sweeps, agent probes) sees these bodies; the director
		// sweeps them directly. They stay kinematic and follow the animated pose.
		SetPhysicsCollision(true);
		Skel->SetCollisionObjectType(ECC_PhysicsBody);
		Skel->SetCollisionResponseToAllChannels(ECR_Ignore);
		Skel->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		if (Skel->Bodies.Num() == 0)
		{
			Skel->RecreatePhysicsState();
		}
		if (Skel->Bodies.Num() == 0)
		{
			bBodiesOn = false;
			Skel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
	}
	else
	{
		Skel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		if (Skel->Bodies.Num() > 0)
		{
			Skel->RecreatePhysicsState();   // no collision = no physics state: drops the bodies
		}
		if (LimbChunks.Num() == 0)
		{
			SetPhysicsCollision(false);
		}
	}
}

bool AFpvWarAgent::SweepBodies(const FVector& From, const FVector& To, float Radius, FHitResult& OutHit, FName& OutBone, int32 IgnoreLimb) const
{
	if (!HasPhysicsBodies())
	{
		return false;
	}
	const FCollisionShape Shape = FCollisionShape::MakeSphere(FMath::Max(Radius, 0.5f));
	const bool bStatic = FVector::DistSquared(From, To) < 1.0;
	bool bAny = false;
	for (int32 i = 0; i < Skel->Bodies.Num(); ++i)
	{
		const FBodyInstance* B = Skel->Bodies[i];
		if (!B || !B->IsValidBodyInstance())
		{
			continue;
		}
		if (B->BodySetup.IsValid() && Skel->IsBoneHiddenByName(B->BodySetup->BoneName))
		{
			continue;   // a limb already cut off
		}
		if (IgnoreLimb >= 0 && B->BodySetup.IsValid() && LimbOf(B->BodySetup->BoneName) == IgnoreLimb)
		{
			continue;   // the limb the blade is cutting through right now
		}
		FHitResult H;
		bool bHit = false;
		if (bStatic)
		{
			bHit = B->OverlapTest(To, FQuat::Identity, Shape);
			if (bHit)
			{
				H.Time = 0.0f;
				H.ImpactPoint = To;
				H.Location = To;
			}
		}
		else
		{
			bHit = B->Sweep(H, From, To, FQuat::Identity, Shape, false);
		}
		if (bHit && (!bAny || H.Time < OutHit.Time))
		{
			OutHit = H;
			OutBone = B->BodySetup.IsValid() ? B->BodySetup->BoneName : NAME_None;
			bAny = true;
		}
	}
	return bAny;
}

bool AFpvWarAgent::OverlapBodies(const FVector& P, float Radius) const
{
	FHitResult H;
	FName Bone;
	return SweepBodies(P, P, Radius, H, Bone);
}

FName AFpvWarAgent::NearestBody(const FVector& P) const
{
	FName Best = NAME_None;
	float BestD = 1.0e12f;
	for (const FBodyInstance* B : Skel->Bodies)
	{
		if (!B || !B->BodySetup.IsValid())
		{
			continue;
		}
		const FName N = B->BodySetup->BoneName;
		const float D = static_cast<float>(FVector::DistSquared(Skel->GetBoneLocation(N), P));
		if (D < BestD)
		{
			BestD = D;
			Best = N;
		}
	}
	return Best;
}

FName AFpvWarAgent::UpperBody() const
{
	// Root body = the one no constraint has as its child; the spine is its highest child.
	const UPhysicsAsset* Pa = Skel ? Skel->GetPhysicsAsset() : nullptr;
	if (!Pa)
	{
		return NAME_None;
	}
	FName RootBone = NAME_None;
	for (const FBodyInstance* B : Skel->Bodies)
	{
		if (!B || !B->BodySetup.IsValid())
		{
			continue;
		}
		const FName N = B->BodySetup->BoneName;
		bool bChild = false;
		for (const FConstraintInstance* C : Skel->Constraints)
		{
			bChild |= C && C->ConstraintBone1 == N;
		}
		if (!bChild)
		{
			RootBone = N;
			break;
		}
	}
	FName Best = NAME_None;
	float BestZ = -1.0e12f;
	for (const FConstraintInstance* C : Skel->Constraints)
	{
		if (C && C->ConstraintBone2 == RootBone)
		{
			const float Z = static_cast<float>(Skel->GetBoneLocation(C->ConstraintBone1).Z);
			if (Z > BestZ)
			{
				BestZ = Z;
				Best = C->ConstraintBone1;
			}
		}
	}
	return Best;
}

bool AFpvWarAgent::StartRagdoll(bool bUpperOnly)
{
	if (!Skel || !HasPhysicsAsset())
	{
		return false;
	}
	if (bRagdoll)
	{
		return true;
	}
	SkelRel = bLimbBase ? LimbBaseRel : Skel->GetRelativeTransform();
	bBodiesOn = false;
	SetPhysicsCollision(true);
	Skel->bPauseAnims = true;
	Skel->SetCollisionObjectType(ECC_PhysicsBody);
	Skel->SetCollisionResponseToAllChannels(ECR_Ignore);
	Skel->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
	Skel->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
	// Physics only: the ragdoll lands on the world but never blocks the drone's or the agents' traces.
	Skel->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
	if (Skel->Bodies.Num() == 0)
	{
		Skel->RecreatePhysicsState();
	}
	if (Skel->Bodies.Num() == 0)
	{
		Skel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		return false;
	}
	Skel->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Skel->bComponentUseFixedSkelBounds = false;
	const FName UpperBone = bUpperOnly ? UpperBody() : NAME_None;
	if (UpperBone != NAME_None)
	{
		// Seated: slump from the waist up, legs stay in the car.
		Skel->SetAllBodiesBelowSimulatePhysics(UpperBone, true, true);
	}
	else
	{
		Skel->SetSimulatePhysics(true);
		Skel->SetAllBodiesSimulatePhysics(true);
	}
	Skel->WakeAllRigidBodies();
	Skel->bBlendPhysics = true;
	bRagdoll = true;
	// Limbs already cut off (hidden) come free instead of dangling.
	for (const FName& B : SeveredLimbBones)
	{
		if (Skel->FindConstraintIndex(B) != INDEX_NONE)
		{
			Skel->BreakConstraint(FVector::ZeroVector, Skel->GetBoneLocation(B), B);
		}
	}
	ApplyAnatomicalLimits();
	return true;
}

void AFpvWarAgent::TipOver(const FVector& Dir)
{
	// AnimateWreck pitches the body back (toward -X): face against the push so the fall goes along it.
	bFallFallback = true;
	const FVector D = Dir.GetSafeNormal2D();
	if (!D.IsNearlyZero())
	{
		SetActorRotation(FRotator(0.0f, static_cast<float>((-D).Rotation().Yaw), 0.0f));
	}
	WreckFall = 0.0f;
}

bool AFpvWarAgent::SliceAndRagdoll(FName Bone, const FVector& Point, const FVector& DroneVel)
{
	bFallFallback = false;
	SeveredJoint = NAME_None;
	if (!StartRagdoll(Vehicle.IsValid()))
	{
		static TSet<FString> Logged;
		const FString Who = Skel && Skel->GetSkeletalMeshAsset() ? Skel->GetSkeletalMeshAsset()->GetName() : FString(TEXT("primitive person"));
		if (!Logged.Contains(Who))
		{
			Logged.Add(Who);
			UE_LOG(LogTemp, Warning, TEXT("FPV war: %s has no physics asset: blade kill falls back to a tip-over (no ragdoll / sever)"), *Who);
		}
		TipOver(DroneVel);
		return false;
	}
	if (Bone == NAME_None || Skel->GetBoneIndex(Bone) == INDEX_NONE || !Skel->GetBodyInstance(Bone))
	{
		Bone = NearestBody(Point);
	}
	// Sever where it was hit: the hit bone's joint, else the nearest parent that has one, else (root body hit) the
	// root's child joint closest to the cut.
	FName Joint = NAME_None;
	for (FName B = Bone; B != NAME_None; B = Skel->GetParentBone(B))
	{
		if (Skel->FindConstraintIndex(B) != INDEX_NONE)
		{
			Joint = B;
			break;
		}
	}
	if (Joint == NAME_None)
	{
		float BestD = 1.0e12f;
		for (const FConstraintInstance* C : Skel->Constraints)
		{
			if (C && C->ConstraintBone2 == Bone)
			{
				const float D = static_cast<float>(FVector::DistSquared(Skel->GetBoneLocation(C->ConstraintBone1), Point));
				if (D < BestD)
				{
					BestD = D;
					Joint = C->JointName;
				}
			}
		}
	}
	const FVector RootLoc = Skel->GetBoneLocation(Skel->GetBoneName(0));
	// Whole body: shoved along the drone's line (about a tenth of its speed), so it falls / spins with the hit.
	Skel->AddImpulseToAllBodiesBelow(DroneVel * 0.10f, NAME_None, true, true);
	if (Joint != NAME_None)
	{
		const FBodyInstance* Limb = Skel->GetBodyInstance(Joint);
		const float Mass = Limb ? FMath::Clamp(Limb->GetBodyMass(), 0.5f, 40.0f) : 4.0f;
		// The cut piece takes ~35 % of the drone's velocity (kg cm/s), at the point of contact (spins it).
		Skel->BreakConstraint(DroneVel * 0.35f * Mass, Point, Joint);
		SeveredJoint = Joint;
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: blade cut %s at bone %s -> severed joint %s (%.0f km/h)%s"), *GetName(), *Bone.ToString(),
		*Joint.ToString(), DroneVel.Size() * 0.036f, Vehicle.IsValid() ? TEXT(", seated") : TEXT(""));
	(void)RootLoc;
	return Joint != NAME_None;
}

void AFpvWarAgent::BlastRagdoll(const FVector& Origin, float Radius, float Strength)
{
	bFallFallback = false;
	if (!StartRagdoll(Vehicle.IsValid()))
	{
		TipOver(GetActorLocation() - Origin);
		return;
	}
	// From slightly below the blast: thrown up and out.
	Skel->AddRadialImpulse(Origin - FVector(0.0f, 0.0f, 120.0f), Radius, Strength, RIF_Linear, true);
}

bool AFpvWarAgent::IsSeveredJointBroken() const
{
	if (!Skel || SeveredJoint == NAME_None)
	{
		return false;
	}
	const int32 I = Skel->FindConstraintIndex(SeveredJoint);
	return Skel->Constraints.IsValidIndex(I) && Skel->Constraints[I] && Skel->Constraints[I]->IsTerminated();
}

void AFpvWarAgent::ClearRagdoll()
{
	bFallFallback = false;
	bInjured = false;
	SeveredJoint = NAME_None;
	ClearLimbs();
	if (!Skel)
	{
		return;
	}
	if (bRagdoll)
	{
		Skel->SetAllBodiesSimulatePhysics(false);
		Skel->SetSimulatePhysics(false);
		Skel->bBlendPhysics = false;
		Skel->AttachToComponent(Body, FAttachmentTransformRules::KeepRelativeTransform);
		Skel->SetRelativeTransform(SkelRel);
		Skel->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
		Skel->bComponentUseFixedSkelBounds = true;
		Skel->bPauseAnims = false;
		bRagdoll = false;
	}
	if (Skel->GetCollisionEnabled() != ECollisionEnabled::NoCollision || Skel->Bodies.Num() > 0)
	{
		Skel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Skel->SetCollisionResponseToAllChannels(ECR_Ignore);
		Skel->RecreatePhysicsState();   // fresh bodies / constraints next time
	}
	bBodiesOn = false;
	SetPhysicsCollision(false);
}

void AFpvWarAgent::SetHostGlass(bool bHostCar)
{
	bGlassBroken = false;
	if (bHostCar && KitGlassMat && !MidHostGlass)
	{
		MidHostGlass = UMaterialInstanceDynamic::Create(KitGlassMat, this);
		MidHostGlass->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.42f, 0.52f, 0.58f, 1.0f));
		MidHostGlass->SetScalarParameterValue(TEXT("Opacity"), 0.28f);
	}
	for (UStaticMeshComponent* C : GlassParts)
	{
		if (C)
		{
			C->SetVisibility(true);
			C->SetMaterial(0, (bHostCar && MidHostGlass) ? static_cast<UMaterialInterface*>(MidHostGlass) : static_cast<UMaterialInterface*>(MidGlass));
		}
	}
}

void AFpvWarAgent::BreakGlass()
{
	bGlassBroken = true;
	for (UStaticMeshComponent* C : GlassParts)
	{
		if (C)
		{
			C->SetVisibility(false);
		}
	}
}

// =============================================================================================
// Anime-style people (skinned CC0 VRoid avatars, see Content/WarData/NPCs/LICENSE.txt)
// =============================================================================================

namespace
{
	FTransform NpcRefCS(const FReferenceSkeleton& RS, int32 Bone)
	{
		FTransform T = FTransform::Identity;
		const TArray<FTransform>& Pose = RS.GetRefBonePose();
		while (Bone != INDEX_NONE)
		{
			T = T * Pose[Bone];
			Bone = RS.GetParentIndex(Bone);
		}
		return T;
	}

	const TArray<FLinearColor>& AnimeHairColors()
	{
		static const TArray<FLinearColor> C = {
			Srgb(22, 20, 26), Srgb(22, 20, 26), Srgb(55, 38, 30), Srgb(55, 38, 30), Srgb(105, 62, 38), Srgb(150, 85, 45),
			Srgb(215, 175, 105), Srgb(185, 185, 198), Srgb(35, 45, 85), Srgb(225, 140, 165), Srgb(150, 130, 205), Srgb(55, 120, 130),
			Srgb(135, 40, 40)
		};
		return C;
	}

	/** One accessory of a target character: a basic shape on a bone (offset in cm in the character's frame: X forward,
	 *  Y right, Z up, at the bone's rest position). Along > 0: placed Along cm down the limb, Z axis along the limb. */
	struct FNpcPart
	{
		FString Bone;
		int32 Shape; // 0 cube, 1 cylinder, 2 sphere
		FVector Off;
		FVector Size;
		FRotator Rot;
		FLinearColor Color;
		float Glow;
		float Along;
	};

	/** Original War Mode target characters (no third-party characters): base model + recolour + accessories. */
	struct FNpcPreset
	{
		FString Name;
		FString Model;
		float Scale;
		FLinearColor Hair, Top, Bottom, Skin;
		TArray<FNpcPart> Parts;
		// Roster characters (Targets_Anime): the creator's own skeletal mesh / skeleton / materials + our Idle/Walk/Run on its bones.
		FString Key, Series, Credit;
		float HeightCm = 175.0f;
		float Yaw = 0.0f;
		TStrongObjectPtr<USkeletalMesh> Mesh;
		TStrongObjectPtr<UAnimSequence> Idle, Walk, Run;
	};

	FNpcPart Part(const TCHAR* Bone, int32 Shape, FVector Off, FVector Size, FLinearColor Color, float Glow = 0.0f, FRotator Rot = FRotator::ZeroRotator, float Along = 0.0f)
	{
		return FNpcPart{ Bone, Shape, Off, Size, Rot, Color, Glow, Along };
	}

	void Sleeves(TArray<FNpcPart>& P, const FLinearColor& Sleeve, const FLinearColor& Band, float Glow)
	{
		static const TCHAR* Upper[2] = { TEXT("J_Bip_L_UpperArm"), TEXT("J_Bip_R_UpperArm") };
		static const TCHAR* Lower[2] = { TEXT("J_Bip_L_LowerArm"), TEXT("J_Bip_R_LowerArm") };
		for (int32 k = 0; k < 2; ++k)
		{
			P.Add(Part(Upper[k], 1, FVector::ZeroVector, FVector(11.5f, 11.5f, 22.0f), Sleeve, 0.0f, FRotator::ZeroRotator, 12.0f));
			P.Add(Part(Lower[k], 1, FVector::ZeroVector, FVector(10.5f, 10.5f, 22.0f), Sleeve, 0.0f, FRotator::ZeroRotator, 12.0f));
			P.Add(Part(Lower[k], 1, FVector::ZeroVector, FVector(11.5f, 11.5f, 2.5f), Band, Glow, FRotator::ZeroRotator, 18.0f));
			P.Add(Part(Upper[k], 1, FVector::ZeroVector, FVector(12.5f, 12.5f, 2.5f), Band, Glow, FRotator::ZeroRotator, 6.0f));
		}
	}

	void Pauldrons(TArray<FNpcPart>& P, const FLinearColor& C, float Big)
	{
		P.Add(Part(TEXT("J_Bip_L_UpperArm"), 2, FVector(0.0f, 0.0f, 3.0f), FVector(17.0f, 17.0f, 11.0f) * Big, C, 0.0f, FRotator::ZeroRotator, 3.0f));
		P.Add(Part(TEXT("J_Bip_R_UpperArm"), 2, FVector(0.0f, 0.0f, 3.0f), FVector(17.0f, 17.0f, 11.0f) * Big, C, 0.0f, FRotator::ZeroRotator, 3.0f));
	}

	const TArray<FNpcPreset>& SafePresets()
	{
		static TArray<FNpcPreset> P;
		if (P.Num() > 0)
		{
			return P;
		}
		const FLinearColor White = FLinearColor::White;
		const FLinearColor Gold = Srgb(225, 175, 60);
		const FLinearColor Gunmetal = Srgb(48, 50, 56);
		const FLinearColor Black = Srgb(18, 18, 22);
		const FLinearColor Red = Srgb(200, 25, 30);
		const TCHAR* Head = TEXT("J_Bip_C_Head");
		const TCHAR* UpperChest = TEXT("J_Bip_C_UpperChest");
		const TCHAR* Chest = TEXT("J_Bip_C_Chest");
		const TCHAR* Spine = TEXT("J_Bip_C_Spine");
		{
			FNpcPreset X{ TEXT("RONIN VEX"), TEXT("HairSample_Male"), 1.0f, Srgb(160, 22, 34), Srgb(26, 26, 32), Srgb(40, 40, 46), White, {} };
			X.Parts.Add(Part(Head, 1, FVector(0.5f, 0.0f, 12.0f), FVector(20.5f, 19.0f, 3.5f), Red));
			X.Parts.Add(Part(Chest, 0, FVector(-13.0f, 0.0f, 4.0f), FVector(4.0f, 4.0f, 92.0f), Black, 0.0f, FRotator(0.0f, 0.0f, 32.0f)));
			X.Parts.Add(Part(Chest, 0, FVector(-13.0f, -12.0f, 32.0f), FVector(4.5f, 4.5f, 14.0f), Red, 0.0f, FRotator(0.0f, 0.0f, 32.0f)));
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("CAPTAIN TIDEMARROW"), TEXT("Sakurada_Fumiriya"), 1.03f, Srgb(42, 40, 52), Srgb(18, 105, 118), Srgb(30, 30, 40), White, {} };
			X.Parts.Add(Part(Head, 1, FVector(-1.0f, 0.0f, 23.0f), FVector(36.0f, 34.0f, 2.5f), Srgb(25, 35, 60)));
			X.Parts.Add(Part(Head, 1, FVector(-1.0f, 0.0f, 29.0f), FVector(23.0f, 22.0f, 11.0f), Srgb(25, 35, 60)));
			X.Parts.Add(Part(Head, 1, FVector(-1.0f, 0.0f, 25.5f), FVector(23.6f, 22.6f, 2.5f), Gold, 1.5f));
			X.Parts.Add(Part(UpperChest, 0, FVector(9.0f, 0.0f, -6.0f), FVector(2.0f, 18.0f, 3.0f), Gold, 1.5f));
			Pauldrons(X.Parts, Gold, 0.8f);
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("PROFESSOR HALLOWAY"), TEXT("Sakurada_Fumiriya"), 1.0f, Srgb(185, 185, 195), Srgb(62, 30, 84), Srgb(36, 30, 42), White, {} };
			X.Parts.Add(Part(Head, 1, FVector(-1.0f, 0.0f, 23.0f), FVector(32.0f, 31.0f, 2.0f), Black));
			X.Parts.Add(Part(Head, 1, FVector(-1.0f, 0.0f, 34.0f), FVector(20.0f, 19.0f, 22.0f), Black));
			X.Parts.Add(Part(Head, 1, FVector(-1.0f, 0.0f, 25.5f), FVector(20.6f, 19.6f, 3.0f), Srgb(120, 40, 160), 2.0f));
			X.Parts.Add(Part(Head, 2, FVector(10.0f, 4.0f, 9.0f), FVector(4.5f, 1.0f, 4.5f), Gold, 2.0f));
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("NEON KITSUNE"), TEXT("HairSample_Female"), 1.0f, Srgb(245, 120, 185), Srgb(240, 240, 245), Srgb(40, 40, 60), White, {} };
			X.Parts.Add(Part(Head, 0, FVector(-1.0f, -7.5f, 26.0f), FVector(5.0f, 7.0f, 11.0f), Srgb(245, 120, 185), 0.0f, FRotator(0.0f, 0.0f, -18.0f)));
			X.Parts.Add(Part(Head, 0, FVector(-1.0f, 7.5f, 26.0f), FVector(5.0f, 7.0f, 11.0f), Srgb(245, 120, 185), 0.0f, FRotator(0.0f, 0.0f, 18.0f)));
			X.Parts.Add(Part(Head, 0, FVector(10.0f, 0.0f, 10.0f), FVector(3.0f, 19.0f, 3.5f), Srgb(40, 230, 255), 4.0f));
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("IRONCLAD MK-IV"), TEXT("HairSample_Male"), 1.15f, Srgb(30, 30, 30), Srgb(22, 22, 24), Srgb(26, 26, 30), Srgb(200, 200, 205), {} };
			X.Parts.Add(Part(UpperChest, 0, FVector(7.0f, 0.0f, -4.0f), FVector(9.0f, 34.0f, 28.0f), Gunmetal));
			X.Parts.Add(Part(UpperChest, 0, FVector(-9.0f, 0.0f, -4.0f), FVector(8.0f, 34.0f, 28.0f), Gunmetal));
			X.Parts.Add(Part(Spine, 0, FVector(5.0f, 0.0f, 0.0f), FVector(8.0f, 30.0f, 12.0f), Black));
			X.Parts.Add(Part(Head, 0, FVector(9.5f, 0.0f, 10.0f), FVector(3.0f, 18.0f, 4.0f), Srgb(255, 150, 20), 5.0f));
			X.Parts.Add(Part(UpperChest, 0, FVector(11.8f, 0.0f, 0.0f), FVector(1.0f, 10.0f, 2.0f), Srgb(255, 150, 20), 3.0f));
			Pauldrons(X.Parts, Gunmetal, 1.25f);
			Sleeves(X.Parts, Gunmetal, Srgb(255, 150, 20), 3.0f);
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("VOLT ARMS"), TEXT("HairSample_Male"), 1.0f, Srgb(205, 210, 220), Srgb(30, 36, 48), Srgb(30, 30, 36), White, {} };
			Sleeves(X.Parts, Gunmetal, Srgb(40, 220, 255), 4.0f);
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("SABLE MONARCH"), TEXT("Victoria_Rubin"), 1.0f, Srgb(22, 18, 26), Srgb(72, 20, 95), Srgb(40, 20, 50), White, {} };
			X.Parts.Add(Part(Head, 1, FVector(-1.0f, 0.0f, 25.0f), FVector(18.0f, 17.0f, 6.0f), Gold, 1.5f));
			X.Parts.Add(Part(Head, 2, FVector(7.0f, 0.0f, 26.0f), FVector(4.0f, 4.0f, 4.0f), Srgb(220, 30, 60), 3.0f));
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("ORCHID SERPENT"), TEXT("Darkness_Shibu"), 1.0f, Srgb(40, 140, 92), Srgb(28, 118, 100), Srgb(30, 60, 50), White, {} };
			X.Parts.Add(Part(Spine, 1, FVector(0.0f, 0.0f, 2.0f), FVector(28.0f, 32.0f, 8.0f), Gold, 1.0f));
			X.Parts.Add(Part(Spine, 2, FVector(13.0f, 0.0f, 2.0f), FVector(6.0f, 6.0f, 6.0f), Srgb(160, 60, 200), 3.0f));
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("GLACIER WARDEN"), TEXT("Sakurada_Fumiriya"), 1.05f, Srgb(170, 222, 242), Srgb(236, 240, 246), Srgb(90, 130, 172), White, {} };
			Pauldrons(X.Parts, Srgb(150, 200, 235), 1.1f);
			X.Parts.Add(Part(UpperChest, 0, FVector(-12.0f, 0.0f, -40.0f), FVector(2.5f, 40.0f, 86.0f), Srgb(110, 165, 210)));
			X.Parts.Add(Part(Head, 0, FVector(9.5f, 0.0f, 13.0f), FVector(2.0f, 16.0f, 2.0f), Srgb(140, 230, 255), 3.0f));
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("EMBER ORACLE"), TEXT("HairSample_Female"), 1.0f, Srgb(245, 112, 30), Srgb(172, 26, 32), Srgb(60, 20, 20), White, {} };
			X.Parts.Add(Part(Head, 1, FVector(-2.0f, 0.0f, 36.0f), FVector(28.0f, 28.0f, 1.3f), Srgb(255, 190, 60), 6.0f));
			X.Parts.Add(Part(UpperChest, 2, FVector(10.0f, 0.0f, 2.0f), FVector(5.0f, 5.0f, 5.0f), Srgb(255, 120, 30), 4.0f));
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("PHANTOM COURIER"), TEXT("HairSample_Male"), 1.0f, Srgb(20, 20, 26), Srgb(20, 20, 24), Srgb(22, 22, 26), White, {} };
			X.Parts.Add(Part(Head, 0, FVector(10.5f, 0.0f, 8.0f), FVector(3.0f, 15.0f, 18.0f), Srgb(235, 235, 235)));
			X.Parts.Add(Part(Head, 0, FVector(12.2f, -3.5f, 10.0f), FVector(0.6f, 4.0f, 1.5f), Srgb(255, 40, 40), 4.0f));
			X.Parts.Add(Part(Head, 0, FVector(12.2f, 3.5f, 10.0f), FVector(0.6f, 4.0f, 1.5f), Srgb(255, 40, 40), 4.0f));
			X.Parts.Add(Part(Chest, 0, FVector(-13.0f, 0.0f, 0.0f), FVector(12.0f, 26.0f, 32.0f), Srgb(45, 45, 50)));
			P.Add(X);
		}
		{
			FNpcPreset X{ TEXT("STARFALL DUELIST"), TEXT("Darkness_Shibu"), 1.0f, Srgb(232, 232, 242), Srgb(26, 36, 92), Srgb(26, 30, 60), White, {} };
			X.Parts.Add(Part(UpperChest, 0, FVector(-12.0f, 0.0f, -38.0f), FVector(2.5f, 38.0f, 82.0f), Srgb(150, 22, 34)));
			X.Parts.Add(Part(UpperChest, 2, FVector(9.0f, 0.0f, 2.0f), FVector(5.0f, 5.0f, 5.0f), Srgb(120, 200, 255), 4.0f));
			Pauldrons(X.Parts, Srgb(200, 200, 215), 0.8f);
			P.Add(X);
		}
		return P;
	}
}

namespace
{
	// ---- optional external roster: Content/WarData/TargetRoster_Anime.json (fan characters; delete the file or pass
	// -FpvSafeTargets and the built-in original characters above are used instead).
	TArray<FNpcPreset> GAnimeRoster;
	FString GRosterStatus = TEXT("safe (built-in)");

	const TArray<FNpcPreset>& ActivePresets()
	{
		return GAnimeRoster.Num() > 0 ? GAnimeRoster : SafePresets();
	}

}

int32 AFpvWarAgent::LoadTargetRoster(bool bSafeOnly, FString& OutStatus)
{
	GAnimeRoster.Reset();
	const FString Path = FPaths::ProjectContentDir() / TEXT("WarData/TargetRoster_Anime.json");
	if (bSafeOnly)
	{
		GRosterStatus = TEXT("safe (-FpvSafeTargets)");
	}
	else if (!FPaths::FileExists(Path))
	{
		GRosterStatus = TEXT("safe (no TargetRoster_Anime.json)");
	}
	else
	{
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			GRosterStatus = TEXT("safe (TargetRoster_Anime.json unreadable)");
		}
		else
		{
			int32 Skipped = 0;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (Root->TryGetArrayField(TEXT("roster"), List) && List)
			{
				for (const TSharedPtr<FJsonValue>& V : *List)
				{
					const TSharedPtr<FJsonObject> O = V.IsValid() ? V->AsObject() : nullptr;
					FString Name, Key;
					if (!O.IsValid() || !O->TryGetStringField(TEXT("name"), Name) || Name.IsEmpty() || !O->TryGetStringField(TEXT("key"), Key) || Key.IsEmpty())
					{
						continue;
					}
					FNpcPreset X;
					X.Name = Name;
					X.Key = Key;
					O->TryGetStringField(TEXT("series"), X.Series);
					O->TryGetStringField(TEXT("credit"), X.Credit);
					double Hc = 175.0, Yw = 0.0;
					O->TryGetNumberField(TEXT("height_cm"), Hc);
					O->TryGetNumberField(TEXT("yaw"), Yw);
					X.HeightCm = FMath::Clamp(static_cast<float>(Hc), 90.0f, 260.0f);
					X.Yaw = static_cast<float>(Yw);
					const FString Dir = FString::Printf(TEXT("/Game/WarData/Targets_Anime/%s/"), *Key);
					auto Load = [&](const FString& Asset) -> UObject*
					{
						return StaticLoadObject(UObject::StaticClass(), nullptr, *(Dir + Asset + TEXT(".") + Asset), nullptr, LOAD_NoWarn | LOAD_Quiet);
					};
					X.Mesh.Reset(Cast<USkeletalMesh>(Load(FString::Printf(TEXT("SK_%s"), *Key))));
					X.Idle.Reset(Cast<UAnimSequence>(Load(FString::Printf(TEXT("A_%s_Idle"), *Key))));
					X.Walk.Reset(Cast<UAnimSequence>(Load(FString::Printf(TEXT("A_%s_Walk"), *Key))));
					X.Run.Reset(Cast<UAnimSequence>(Load(FString::Printf(TEXT("A_%s_Run"), *Key))));
					if (!X.Mesh.IsValid() || !X.Idle.IsValid() || !X.Walk.IsValid() || !X.Run.IsValid())
					{
						UE_LOG(LogTemp, Warning, TEXT("FPV war roster: '%s' skipped, assets missing under %s (run Tools/import_anime_targets.py)"), *Name, *Dir);
						++Skipped;
						continue;
					}
					GAnimeRoster.Add(MoveTemp(X));
				}
			}
			GRosterStatus = GAnimeRoster.Num() > 0 ? FString::Printf(TEXT("anime roster (%d characters from TargetRoster_Anime.json, %d skipped: assets missing)"), GAnimeRoster.Num(), Skipped) : FString(TEXT("safe (TargetRoster_Anime.json had no importable characters; run Tools/import_anime_targets.py)"));
		}
	}
	OutStatus = GRosterStatus;
	return GAnimeRoster.Num();
}

bool AFpvWarAgent::UsingAnimeRoster()
{
	return GAnimeRoster.Num() > 0;
}

FString AFpvWarAgent::GetPresetName(int32 Preset)
{
	const TArray<FNpcPreset>& All = ActivePresets();
	return All.IsValidIndex(Preset) ? All[Preset].Name : FString();
}


namespace
{
	int32 FindTargetPreset(const FString& Want)
	{
		const TArray<FNpcPreset>& All = ActivePresets();
		for (int32 p = 0; p < All.Num(); ++p)
		{
			if (All[p].Key.Equals(Want, ESearchCase::IgnoreCase) || All[p].Name.Equals(Want, ESearchCase::IgnoreCase))
			{
				return p;
			}
		}
		return INDEX_NONE;
	}
}

int32 AFpvWarAgent::NumTargetPresets()
{
	return ActivePresets().Num();
}

void AFpvWarAgent::BuildAnimePerson(FRandomStream& Rng)
{
	Body->SetRelativeScale3D(FVector(BodyScale));
	Skel = NewObject<USkeletalMeshComponent>(this);
	Skel->SetMobility(EComponentMobility::Movable);
	Skel->SetupAttachment(Body);
	Skel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Skel->SetCollisionResponseToAllChannels(ECR_Ignore);
	Skel->SetGenerateOverlapEvents(false);
	Skel->SetCanEverAffectNavigation(false);
	Skel->bReceivesDecals = false;
	Skel->SetCastShadow(true);
	Skel->SetCachedMaxDrawDistance(26000.0f);
	// Crowds of hundreds: no pose work off screen, URO throttles distant ones, fixed bounds.
	Skel->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	Skel->bEnableUpdateRateOptimizations = true;
	Skel->bComponentUseFixedSkelBounds = true;
	Skel->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	Skel->RegisterComponent();

	// Model: men / women about half-half.
	float WSum = 0.0f;
	TArray<float> W;
	int32 Men = 0;
	for (const FFpvWarNpcModel& M : NpcModels)
	{
		Men += M.bMale ? 1 : 0;
	}
	const int32 Women = NpcModels.Num() - Men;
	for (const FFpvWarNpcModel& M : NpcModels)
	{
		const float Wt = M.bMale ? (Men > 0 ? 1.0f / Men : 0.0f) : (Women > 0 ? 1.0f / Women : 0.0f);
		W.Add(Wt);
		WSum += Wt;
	}
	float Roll = Rng.FRandRange(0.0f, WSum);
	CivModel = 0;
	for (int32 i = 0; i < W.Num(); ++i)
	{
		if (Roll < W[i])
		{
			CivModel = i;
			break;
		}
		Roll -= W[i];
	}
	// Palette: most keep a natural look, some go full anime colour; outfits recoloured ~2 / 3 of the time.
	{
		const FLinearColor H = Pick(Rng, AnimeHairColors());
		CivHair = Rng.FRand() < 0.72f ? FLinearColor(H.R, H.G, H.B, 0.9f) : FLinearColor(1, 1, 1, 0.0f);
	}
	const FLinearColor T = Pick(Rng, TopColors());
	CivTop = Rng.FRand() < 0.65f ? FLinearColor(T.R, T.G, T.B, 0.85f) : FLinearColor(1, 1, 1, 0.0f);
	const FLinearColor B = Pick(Rng, PantsColors());
	CivBottom = Rng.FRand() < 0.6f ? FLinearColor(B.R, B.G, B.B, 0.85f) : FLinearColor(1, 1, 1, 0.0f);
	// VRoid skin is a pale reference tone; multiply toward the civilian skin palette.
	const FLinearColor Ref = Srgb(240, 205, 180);
	const FLinearColor S = Pick(Rng, SkinColors());
	CivSkin = FLinearColor(FMath::Min(1.0f, S.R / Ref.R), FMath::Min(1.0f, S.G / Ref.G), FMath::Min(1.0f, S.B / Ref.B), 1.0f);
	ApplyNpcModel(CivModel, 1.0f);
	ApplyNpcTints(CivHair, CivTop, CivBottom, CivSkin);
	if (NpcModels.IsValidIndex(CivModel) && NpcModels[CivModel].Idle)
	{
		Skel->SetPosition(Rng.FRandRange(0.0f, NpcModels[CivModel].Idle->GetPlayLength()), false);
	}
}

void AFpvWarAgent::ApplyNpcModel(int32 Index, float Scale)
{
	if (!Skel || !NpcModels.IsValidIndex(Index) || !NpcModels[Index].Mesh)
	{
		return;
	}
	const FFpvWarNpcModel& M = NpcModels[Index];
	NpcModel = Index;
	SeqIdle = M.Idle;
	SeqWalk = M.Walk;
	SeqRun = M.Run;
	Skel->EmptyOverrideMaterials();
	Skel->SetSkeletalMeshAsset(M.Mesh);
	UMaterialInterface* Base = M.Material;
	if (!Base && M.Mesh->GetMaterials().Num() > 0)
	{
		Base = M.Mesh->GetMaterials()[0].MaterialInterface;
	}
	MidNpc = Base ? UMaterialInstanceDynamic::Create(Base, this) : nullptr;
	if (MidNpc)
	{
		for (int32 i = 0; i < FMath::Max(1, M.Mesh->GetMaterials().Num()); ++i)
		{
			Skel->SetMaterial(i, MidNpc);
		}
	}
	// Orientation from the rest pose (toe ahead of the foot = forward), height normalised to ~1.72 m.
	const FReferenceSkeleton& RS = M.Mesh->GetRefSkeleton();
	FVector Fwd(0.0f, 1.0f, 0.0f);
	const int32 Foot = RS.FindBoneIndex(TEXT("J_Bip_L_Foot"));
	const int32 Toe = RS.FindBoneIndex(TEXT("J_Bip_L_ToeBase"));
	if (Foot != INDEX_NONE && Toe != INDEX_NONE)
	{
		FVector D = NpcRefCS(RS, Toe).GetLocation() - NpcRefCS(RS, Foot).GetLocation();
		D.Z = 0.0f;
		if (D.SizeSquared() > 1.0e-4f)
		{
			Fwd = D.GetSafeNormal();
		}
	}
	const float Yaw = -FMath::RadiansToDegrees(FMath::Atan2(Fwd.Y, Fwd.X));
	NpcFrame = FRotator(0.0f, Yaw, 0.0f).Quaternion().Inverse();
	const FBoxSphereBounds Bn = M.Mesh->GetImportedBounds();
	const float Height = FMath::Max(50.0f, static_cast<float>(Bn.BoxExtent.Z * 2.0));
	const float MinZ = static_cast<float>(Bn.Origin.Z - Bn.BoxExtent.Z);
	NpcScale = 172.0f / Height * Scale;
	Skel->SetRelativeScale3D(FVector(NpcScale));
	Skel->SetRelativeRotation(FRotator(0.0f, Yaw, 0.0f));
	Skel->SetRelativeLocation(FVector(0.0f, 0.0f, -MinZ * NpcScale));
	// Authored loops: walk ~1.22 m / cycle-second, run ~3.3 m/s at the source scale (metres -> cm via the import).
	const float K = NpcScale * BodyScale * (Height / 160.0f);
	NpcWalkCms = 122.0f * K;
	NpcRunCms = 330.0f * K;
	NpcAnim = -1;
	NpcRate = 1.0f;
	if (M.Idle)
	{
		Skel->PlayAnimation(M.Idle, true);
		NpcAnim = 0;
	}
	InstallRigFix();
}

void AFpvWarAgent::ApplyNpcTints(const FLinearColor& Hair, const FLinearColor& Top, const FLinearColor& Bottom, const FLinearColor& Skin)
{
	if (!MidNpc)
	{
		return;
	}
	MidNpc->SetVectorParameterValue(TEXT("HairTint"), Hair);
	MidNpc->SetVectorParameterValue(TEXT("TopTint"), Top);
	TopTint = Top;
	BottomTint = Bottom;
	MidNpc->SetVectorParameterValue(TEXT("BottomTint"), Bottom);
	MidNpc->SetVectorParameterValue(TEXT("SkinTint"), Skin);
	MidNpc->SetScalarParameterValue(TEXT("Burnt"), 0.0f);
}

void AFpvWarAgent::AnimateNpc(float SpeedCms)
{
	if (!Skel || !SeqIdle)
	{
		return;
	}
	int32 Want = 0;
	float Rate = 1.0f;
	if (SpeedCms > 270.0f && SeqRun)
	{
		Want = 2;
		Rate = FMath::Clamp(SpeedCms / NpcRunCms, 0.6f, 1.7f);
	}
	else if (SpeedCms > 18.0f && SeqWalk)
	{
		Want = 1;
		Rate = FMath::Clamp(SpeedCms / NpcWalkCms, 0.5f, 1.8f);
	}
	if (Want != NpcAnim)
	{
		UAnimSequence* Seq = Want == 2 ? SeqRun.Get() : (Want == 1 ? SeqWalk.Get() : SeqIdle.Get());
		if (!Seq)
		{
			return;
		}
		// Walk <-> run keep the stride phase (both loops start on the same foot).
		float Frac = 0.0f;
		const UAnimSequence* Cur = NpcAnim == 2 ? SeqRun.Get() : (NpcAnim == 1 ? SeqWalk.Get() : nullptr);
		if (Cur && Want != 0 && Cur->GetPlayLength() > 0.0f)
		{
			Frac = FMath::Fmod(Skel->GetPosition() / Cur->GetPlayLength(), 1.0f);
		}
		Skel->PlayAnimation(Seq, true);
		Skel->SetPosition(Frac * Seq->GetPlayLength(), false);
		NpcAnim = Want;
		NpcRate = -1.0f;
	}
	if (FMath::Abs(Rate - NpcRate) > 0.04f)
	{
		Skel->SetPlayRate(Rate);
		NpcRate = Rate;
	}
}

bool AFpvWarAgent::ApplyTargetPreset(int32 Preset)
{
	const TArray<FNpcPreset>& All = ActivePresets();
	if (!Skel || !All.IsValidIndex(Preset) || !All[Preset].Mesh.IsValid())
	{
		return false;
	}
	const FNpcPreset& X = All[Preset];
	USkeletalMesh* Mesh = X.Mesh.Get();
	NpcModel = -1;
	MidNpc = nullptr;
	SeqIdle = X.Idle.Get();
	SeqWalk = X.Walk.Get();
	SeqRun = X.Run.Get();
	Skel->EmptyOverrideMaterials();
	Skel->SetSkeletalMeshAsset(Mesh);   // creator's own materials stay on the mesh
	// Tools/make_anime_targets.py exports every model facing Blender -Y (UE +Y after import) and standing at the origin.
	const float Yaw = -90.0f + X.Yaw;
	NpcFrame = FRotator(0.0f, Yaw, 0.0f).Quaternion().Inverse();
	const FBoxSphereBounds Bn = Mesh->GetImportedBounds();
	const float Height = FMath::Max(20.0f, static_cast<float>(Bn.BoxExtent.Z * 2.0));
	const float MinZ = static_cast<float>(Bn.Origin.Z - Bn.BoxExtent.Z);
	NpcScale = X.HeightCm / Height;
	Skel->SetRelativeScale3D(FVector(NpcScale));
	Skel->SetRelativeRotation(FRotator(0.0f, Yaw, 0.0f));
	Skel->SetRelativeLocation(FVector(0.0f, 0.0f, -MinZ * NpcScale));
	// Procedural loops (Tools/make_anime_targets.py) cover ~1.5 m/s walking and ~4.0 m/s running at 175 cm.
	const float K = (X.HeightCm / 175.0f) * BodyScale;
	NpcWalkCms = 150.0f * K;
	NpcRunCms = 400.0f * K;
	NpcAnim = -1;
	NpcRate = 1.0f;
	Skel->PlayAnimation(X.Idle.Get(), true);
	NpcAnim = 0;
	InstallRigFix();
	return true;
}

void AFpvWarAgent::ClearPresetParts()
{
	for (UStaticMeshComponent* C : PresetParts)
	{
		if (C)
		{
			C->DestroyComponent();
		}
	}
	PresetParts.Reset();
}

int32 AFpvWarAgent::BuildPreset(int32 Preset)
{
	ClearPresetParts();
	const TArray<FNpcPreset>& All = ActivePresets();
	if (!Skel || !All.IsValidIndex(Preset))
	{
		return 0;
	}
	const FNpcPreset& X = All[Preset];
	if (X.Mesh.IsValid())
	{
		if (!ApplyTargetPreset(Preset))
		{
			return 0;
		}
		TargetPreset = Preset;
		TargetName = X.Name;
		return 1;
	}
	int32 Model = NpcModels.IndexOfByPredicate([&](const FFpvWarNpcModel& M) { return M.Name == FName(*X.Model); });
	if (Model == INDEX_NONE)
	{
		Model = FMath::Clamp(CivModel, 0, NpcModels.Num() - 1);
	}
	ApplyNpcModel(Model, X.Scale);
	ApplyNpcTints(FLinearColor(X.Hair.R, X.Hair.G, X.Hair.B, 1.0f), FLinearColor(X.Top.R, X.Top.G, X.Top.B, 1.0f),
		FLinearColor(X.Bottom.R, X.Bottom.G, X.Bottom.B, 1.0f), X.Skin);
	USkeletalMesh* Mesh = Skel->GetSkeletalMeshAsset();
	if (!Mesh)
	{
		return 0;
	}
	const FReferenceSkeleton& RS = Mesh->GetRefSkeleton();
	const float K = FMath::Max(0.01f, NpcScale * BodyScale);
	for (const FNpcPart& Pt : X.Parts)
	{
		const FName Bone(*Pt.Bone);
		const int32 Bi = RS.FindBoneIndex(Bone);
		if (Bi == INDEX_NONE)
		{
			continue;
		}
		const FTransform BoneCS = NpcRefCS(RS, Bi);
		FVector PosCS = BoneCS.GetLocation() + NpcFrame.RotateVector(Pt.Off / K);
		FQuat RotCS = NpcFrame * Pt.Rot.Quaternion();
		if (Pt.Along > 0.0f)
		{
			FString Child = Pt.Bone;
			if (Child.Contains(TEXT("UpperArm"))) { Child = Child.Replace(TEXT("UpperArm"), TEXT("LowerArm")); }
			else if (Child.Contains(TEXT("LowerArm"))) { Child = Child.Replace(TEXT("LowerArm"), TEXT("Hand")); }
			else if (Child.Contains(TEXT("UpperLeg"))) { Child = Child.Replace(TEXT("UpperLeg"), TEXT("LowerLeg")); }
			else { Child = Child.Replace(TEXT("LowerLeg"), TEXT("Foot")); }
			const int32 Ci = RS.FindBoneIndex(FName(*Child));
			if (Ci != INDEX_NONE)
			{
				const FVector Dir = (NpcRefCS(RS, Ci).GetLocation() - BoneCS.GetLocation()).GetSafeNormal();
				PosCS += Dir * (Pt.Along / K);
				RotCS = FQuat::FindBetweenNormals(FVector::UpVector, Dir) * Pt.Rot.Quaternion();
			}
		}
		const FTransform ChildCS(RotCS, PosCS, Pt.Size / (100.0f * K));
		const FTransform Rel = ChildCS.GetRelativeTransform(BoneCS);
		UStaticMesh* Mesh3 = Pt.Shape == 1 ? (KitCyl ? KitCyl : KitCube) : (Pt.Shape == 2 ? (KitSphere ? KitSphere : KitCube) : KitCube);
		UMaterialInstanceDynamic* Mid = Pt.Glow > 0.0f ? MakeMid(KitGlow ? KitGlow : KitLit, Pt.Color, true, Pt.Glow) : MakeMid(KitLit, Pt.Color, false, 0.0f);
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetMobility(EComponentMobility::Movable);
		C->SetupAttachment(Skel, Bone);
		C->SetStaticMesh(Mesh3);
		C->SetRelativeTransform(Rel);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCollisionResponseToAllChannels(ECR_Ignore);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(Pt.Size.GetMax() > 12.0f);
		C->bReceivesDecals = false;
		C->SetCanEverAffectNavigation(false);
		C->SetCachedMaxDrawDistance(40000.0f);
		if (Mid)
		{
			C->SetMaterial(0, Mid);
		}
		C->RegisterComponent();
		PresetParts.Add(C);
	}
	TargetPreset = Preset;
	TargetName = X.Name;
	return PresetParts.Num();
}

int32 AFpvWarAgent::DebugApplyPreset(int32 Preset)
{
	return BuildPreset(Preset);
}

// =============================================================================================
// Beacon
// =============================================================================================

AFpvWarBeacon::AFpvWarBeacon()
{
	PrimaryActorTick.bCanEverTick = false;
	SetActorEnableCollision(false);
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	RootComponent = Root;
}

void AFpvWarBeacon::Build(const FFpvWarKit& Kit)
{
	bGlowMaterial = Kit.Glow != nullptr;
	UMaterialInterface* Base = Kit.Glow ? Kit.Glow : Kit.Lit;
	if (Base)
	{
		RingMid = UMaterialInstanceDynamic::Create(Base, this);
		BeamMid = UMaterialInstanceDynamic::Create(Base, this);
	}
	auto Make = [this](USceneComponent* Parent, UStaticMesh* Mesh, UMaterialInstanceDynamic* Mid) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetMobility(EComponentMobility::Movable);
		C->SetupAttachment(Parent);
		if (Mesh)
		{
			C->SetStaticMesh(Mesh);
		}
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCollisionResponseToAllChannels(ECR_Ignore);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(false);
		C->bReceivesDecals = false;
		C->SetCanEverAffectNavigation(false);
		if (Mid)
		{
			C->SetMaterial(0, Mid);
		}
		C->RegisterComponent();
		return C;
	};
	for (int32 i = 0; i < 18; ++i)
	{
		Ring.Add(Make(Root, Kit.Cube, RingMid));
	}
	Beam = Make(Root, Kit.Cylinder ? Kit.Cylinder : Kit.Cube, BeamMid);
	ChevronRoot = NewObject<USceneComponent>(this);
	ChevronRoot->SetMobility(EComponentMobility::Movable);
	ChevronRoot->SetupAttachment(Root);
	ChevronRoot->RegisterComponent();
	for (int32 i = 0; i < 2; ++i)
	{
		UStaticMeshComponent* C = Make(ChevronRoot, Kit.Cube, RingMid);
		const float Sign = i == 0 ? 1.0f : -1.0f;
		// "V" pointing down at the target.
		C->SetRelativeLocation(FVector(0.0f, 26.0f * Sign, 30.0f));
		C->SetRelativeRotation(FRotator(0.0f, 0.0f, 40.0f * Sign));
		C->SetRelativeScale3D(FVector(0.16f, 0.16f, 0.85f));
		Chevron.Add(C);
	}
}

void AFpvWarBeacon::SetShown(bool bShown)
{
	bShownState = bShown;
	SetActorHiddenInGame(!bShown);
}

void AFpvWarBeacon::UpdateBeacon(const FVector& Ground, float Radius, float Height, float DistanceM, float Time, bool bAnime)
{
	if (!bShownState)
	{
		return;
	}
	SetActorLocationAndRotation(Ground, FRotator(0.0f, FMath::Fmod(Time * 40.0f, 360.0f), 0.0f));
	const int32 N = Ring.Num();
	const float Seg = 2.0f * PI * Radius / N * 0.58f;
	for (int32 i = 0; i < N; ++i)
	{
		const float A = 2.0f * PI * i / N;
		Ring[i]->SetRelativeLocation(FVector(FMath::Cos(A) * Radius, FMath::Sin(A) * Radius, 10.0f));
		Ring[i]->SetRelativeRotation(FRotator(0.0f, FMath::RadiansToDegrees(A) + 90.0f, 0.0f));
		Ring[i]->SetRelativeScale3D(FVector(Seg / 100.0f, 0.16f, 0.05f));
	}
	// Beam: a thin column into the sky, only from afar (it would just be in the way up close).
	const float BeamAlpha = FMath::Clamp((DistanceM - 45.0f) / 60.0f, 0.0f, 1.0f);
	Beam->SetVisibility(BeamAlpha > 0.02f);
	Beam->SetRelativeLocation(FVector(0.0f, 0.0f, Height + 3200.0f));
	Beam->SetRelativeScale3D(FVector(0.55f, 0.55f, 60.0f));
	const float Bob = FMath::Sin(Time * 3.2f) * 18.0f;
	ChevronRoot->SetRelativeLocation(FVector(0.0f, 0.0f, Height + 150.0f + Bob));
	const float ChevScale = FMath::Clamp(DistanceM / 60.0f, 1.0f, 3.5f);
	ChevronRoot->SetRelativeScale3D(FVector(ChevScale));

	const float K = bAnime ? 0.8f : 1.0f;
	const float RingI = FMath::Lerp(1.8f, 6.5f, FMath::Clamp(DistanceM / 80.0f, 0.0f, 1.0f)) * K;
	if (RingMid)
	{
		if (bGlowMaterial)
		{
			RingMid->SetVectorParameterValue(TEXT("Color"), BeaconColor);
			RingMid->SetScalarParameterValue(TEXT("Intensity"), RingI);
			RingMid->SetScalarParameterValue(TEXT("PulseSpeed"), 5.0f);
		}
		else
		{
			RingMid->SetVectorParameterValue(TEXT("Color"), BeaconColor);
		}
	}
	if (BeamMid)
	{
		if (bGlowMaterial)
		{
			BeamMid->SetVectorParameterValue(TEXT("Color"), BeaconColor);
			BeamMid->SetScalarParameterValue(TEXT("Intensity"), 4.0f * BeamAlpha * K);
			BeamMid->SetScalarParameterValue(TEXT("PulseSpeed"), 2.0f);
		}
		else
		{
			BeamMid->SetVectorParameterValue(TEXT("Color"), BeaconColor * BeamAlpha);
		}
	}
}

// =============================================================================================
// Impact effect
// =============================================================================================

AFpvWarFx::AFpvWarFx()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	SetActorEnableCollision(false);
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	RootComponent = Root;
}

void AFpvWarFx::Build(const FFpvWarKit& Kit)
{
	bGlowMaterial = Kit.Glow != nullptr;
	UMaterialInterface* GlowBase = Kit.Glow ? Kit.Glow : Kit.Lit;
	if (GlowBase)
	{
		FlashMid = UMaterialInstanceDynamic::Create(GlowBase, this);
		SparkMid = UMaterialInstanceDynamic::Create(GlowBase, this);
	}
	if (Kit.Lit)
	{
		DebrisMid = UMaterialInstanceDynamic::Create(Kit.Lit, this);
		DebrisMid->SetVectorParameterValue(TEXT("Color"), Charcoal);
		SmokeMid = UMaterialInstanceDynamic::Create(Kit.Lit, this);
		SmokeMid->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.035f, 0.033f, 0.032f, 1.0f));
	}
	auto Make = [this](UStaticMesh* Mesh, UMaterialInstanceDynamic* Mid) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetMobility(EComponentMobility::Movable);
		C->SetupAttachment(Root);
		C->SetUsingAbsoluteLocation(true);
		C->SetUsingAbsoluteRotation(true);
		C->SetUsingAbsoluteScale(true);
		if (Mesh)
		{
			C->SetStaticMesh(Mesh);
		}
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCollisionResponseToAllChannels(ECR_Ignore);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(false);
		C->bReceivesDecals = false;
		C->SetCanEverAffectNavigation(false);
		if (Mid)
		{
			C->SetMaterial(0, Mid);
		}
		C->SetVisibility(false);
		C->RegisterComponent();
		return C;
	};
	UStaticMesh* Sphere = Kit.Sphere ? Kit.Sphere : Kit.Cube;
	Flash = Make(Sphere, FlashMid);
	for (int32 i = 0; i < 16; ++i)
	{
		Debris.Add(Make(Kit.Cube, DebrisMid));
	}
	for (int32 i = 0; i < 24; ++i)
	{
		Sparks.Add(Make(Kit.Cube, SparkMid));
	}
	for (int32 i = 0; i < 8; ++i)
	{
		Smoke.Add(Make(Sphere, SmokeMid));
	}
}

void AFpvWarFx::Fire(const FVector& Location, EFpvWarFxStyle InStyle, int32 Seed)
{
	FRandomStream Rng(Seed);
	Style = InStyle;
	Origin = Location;
	Age = 0.0f;
	SetActorLocation(Location);
	const bool bBoom = Style == EFpvWarFxStyle::Explosion;
	const bool bSmall = Style == EFpvWarFxStyle::Cut || Style == EFpvWarFxStyle::Glass;
	const int32 NumDebris = bBoom ? Debris.Num() : (Style == EFpvWarFxStyle::Thud ? 8 : (Style == EFpvWarFxStyle::Glass ? 14 : (Style == EFpvWarFxStyle::Cut ? 10 : 6)));
	const int32 NumSparks = bBoom ? Sparks.Num() : (Style == EFpvWarFxStyle::Collateral ? 16 : (Style == EFpvWarFxStyle::Cut ? 10 : 8));
	const int32 NumSmoke = bBoom ? Smoke.Num() : (Style == EFpvWarFxStyle::Thud ? 2 : 0);
	Life = bBoom ? 3.0f : (bSmall ? 1.1f : 1.4f);
	if (DebrisMid)
	{
		DebrisMid->SetVectorParameterValue(TEXT("Color"), Style == EFpvWarFxStyle::Cut ? FLinearColor(0.16f, 0.006f, 0.004f, 1.0f)
			: (Style == EFpvWarFxStyle::Glass ? FLinearColor(0.55f, 0.65f, 0.72f, 1.0f) : Charcoal));
	}

	DebrisBits.Reset();
	SparkBits.Reset();
	SmokeBits.Reset();
	for (int32 i = 0; i < Debris.Num(); ++i)
	{
		FBit B;
		if (i < NumDebris)
		{
			const FVector Dir = (Rng.VRand() + FVector(0.0f, 0.0f, 0.9f)).GetSafeNormal();
			B.Pos = Location;
			B.Vel = Dir * Rng.FRandRange(bBoom ? 500.0f : 200.0f, bBoom ? 1700.0f : 600.0f) * (bSmall ? 0.75f : 1.0f);
			B.Size = FVector(Rng.FRandRange(5.0f, bBoom ? 24.0f : 9.0f), Rng.FRandRange(4.0f, bBoom ? 18.0f : 7.0f), Rng.FRandRange(2.0f, 8.0f)) * (bSmall ? 0.5f : 1.0f);
			B.Rot = FRotator(Rng.FRandRange(0.0f, 360.0f), Rng.FRandRange(0.0f, 360.0f), 0.0f);
			B.Spin = FRotator(Rng.FRandRange(-720.0f, 720.0f), Rng.FRandRange(-720.0f, 720.0f), Rng.FRandRange(-720.0f, 720.0f));
			B.Life = Rng.FRandRange(1.2f, Life);
			B.Drag = 0.4f;
		}
		else
		{
			B.Life = 0.0f;
		}
		DebrisBits.Add(B);
	}
	for (int32 i = 0; i < Sparks.Num(); ++i)
	{
		FBit B;
		if (i < NumSparks)
		{
			const FVector Dir = (Rng.VRand() + FVector(0.0f, 0.0f, 0.5f)).GetSafeNormal();
			B.Pos = Location;
			B.Vel = Dir * Rng.FRandRange(bBoom ? 1400.0f : 600.0f, bBoom ? 3600.0f : 1500.0f);
			B.Size = FVector(Rng.FRandRange(14.0f, 30.0f), 2.2f, 2.2f);
			B.Life = Rng.FRandRange(0.35f, bBoom ? 0.95f : 0.6f);
			B.Drag = 2.6f;
			B.Gravity = 420.0f;
		}
		else
		{
			B.Life = 0.0f;
		}
		SparkBits.Add(B);
	}
	for (int32 i = 0; i < Smoke.Num(); ++i)
	{
		FBit B;
		if (i < NumSmoke)
		{
			B.Pos = Location + Rng.VRand() * Rng.FRandRange(10.0f, 80.0f);
			B.Vel = FVector(Rng.FRandRange(-60.0f, 60.0f), Rng.FRandRange(-60.0f, 60.0f), Rng.FRandRange(120.0f, 300.0f));
			B.Size = FVector(bBoom ? Rng.FRandRange(120.0f, 200.0f) : 60.0f);
			B.Grow = bBoom ? Rng.FRandRange(150.0f, 260.0f) : 60.0f;
			B.Life = Rng.FRandRange(bBoom ? 2.0f : 0.8f, bBoom ? 3.0f : 1.2f);
			B.Drag = 0.8f;
			B.Gravity = 0.0f;
		}
		else
		{
			B.Life = 0.0f;
		}
		SmokeBits.Add(B);
	}
	if (SparkMid)
	{
		const FLinearColor SparkColor = Style == EFpvWarFxStyle::Collateral ? FLinearColor(1.0f, 0.05f, 0.03f, 1.0f)
			: (Style == EFpvWarFxStyle::Thud ? FLinearColor(1.0f, 0.55f, 0.2f, 1.0f)
			: (Style == EFpvWarFxStyle::Cut ? FLinearColor(0.55f, 0.02f, 0.01f, 1.0f)
			: (Style == EFpvWarFxStyle::Glass ? FLinearColor(0.8f, 0.9f, 1.0f, 1.0f) : FLinearColor(1.0f, 0.62f, 0.12f, 1.0f))));
		SparkMid->SetVectorParameterValue(TEXT("Color"), SparkColor);
		if (bGlowMaterial)
		{
			SparkMid->SetScalarParameterValue(TEXT("Intensity"), Style == EFpvWarFxStyle::Thud ? 4.0f : (Style == EFpvWarFxStyle::Cut ? 1.6f : (Style == EFpvWarFxStyle::Glass ? 3.0f : 12.0f)));
			SparkMid->SetScalarParameterValue(TEXT("PulseSpeed"), 0.0f);
		}
	}
	SetActorTickEnabled(true);
	Tick(0.0f);
}

void AFpvWarFx::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	// Hit-stop: the first instant of the blast plays slowed down.
	const float Dt = DeltaSeconds * (Age < 0.09f ? 0.22f : 1.0f);
	Age += Dt;
	if (Age >= Life)
	{
		Flash->SetVisibility(false);
		for (UStaticMeshComponent* C : Debris) { C->SetVisibility(false); }
		for (UStaticMeshComponent* C : Sparks) { C->SetVisibility(false); }
		for (UStaticMeshComponent* C : Smoke) { C->SetVisibility(false); }
		SetActorTickEnabled(false);
		return;
	}

	// Flash / fireball.
	const bool bBoom = Style == EFpvWarFxStyle::Explosion;
	const float FlashLife = bBoom ? 0.55f : 0.22f;
	const float FA = FMath::Clamp(1.0f - Age / FlashLife, 0.0f, 1.0f);
	Flash->SetVisibility(FA > 0.0f && Style != EFpvWarFxStyle::Thud && Style != EFpvWarFxStyle::Cut && Style != EFpvWarFxStyle::Glass);
	if (FA > 0.0f)
	{
		const float MaxSize = bBoom ? 620.0f : 190.0f;
		const float Size = MaxSize * (0.35f + 0.65f * FMath::Sqrt(1.0f - FA));
		Flash->SetWorldLocation(Origin + FVector(0.0f, 0.0f, bBoom ? Age * 160.0f : 0.0f));
		Flash->SetWorldScale3D(FVector(Size / 100.0f));
		if (FlashMid)
		{
			const FLinearColor Hot = bBoom ? FMath::Lerp(FLinearColor(0.9f, 0.18f, 0.02f, 1.0f), FLinearColor(1.0f, 0.75f, 0.35f, 1.0f), FA)
				: FLinearColor(1.0f, 0.06f, 0.03f, 1.0f);
			FlashMid->SetVectorParameterValue(TEXT("Color"), bGlowMaterial ? Hot : Hot * FA);
			if (bGlowMaterial)
			{
				FlashMid->SetScalarParameterValue(TEXT("Intensity"), (bBoom ? 26.0f : 10.0f) * FA * FA + 0.5f);
				FlashMid->SetScalarParameterValue(TEXT("PulseSpeed"), 0.0f);
			}
		}
	}

	auto Step = [Dt, this](TArray<FBit>& Bits, TArray<TObjectPtr<UStaticMeshComponent>>& Comps, bool bStretch, bool bGrow)
	{
		for (int32 i = 0; i < Bits.Num() && i < Comps.Num(); ++i)
		{
			FBit& B = Bits[i];
			UStaticMeshComponent* C = Comps[i];
			if (Age >= B.Life)
			{
				C->SetVisibility(false);
				continue;
			}
			B.Vel *= FMath::Max(0.0f, 1.0f - B.Drag * Dt);
			B.Vel.Z -= B.Gravity * Dt;
			B.Pos += B.Vel * Dt;
			B.Rot += B.Spin * Dt;
			const float T = Age / FMath::Max(B.Life, 0.01f);
			FVector Size = B.Size;
			FRotator Rot = B.Rot;
			if (bStretch)
			{
				Rot = B.Vel.Rotation();
				Size.X *= FMath::Clamp(static_cast<float>(B.Vel.Size()) / 1800.0f, 0.3f, 1.6f) * (1.0f - T * 0.6f);
			}
			if (bGrow)
			{
				Size += FVector(B.Grow * Age);
				Size *= (T > 0.75f) ? FMath::Max(0.05f, 1.0f - (T - 0.75f) * 4.0f) : 1.0f;
			}
			C->SetVisibility(true);
			C->SetWorldLocationAndRotation(B.Pos, Rot);
			C->SetWorldScale3D(Size / 100.0f);
		}
	};
	Step(DebrisBits, Debris, false, false);
	Step(SparkBits, Sparks, true, false);
	Step(SmokeBits, Smoke, false, true);
}

// =============================================================================================
// Director
// =============================================================================================

AFpvWarDirector::AFpvWarDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	// After the pawn (TG_PrePhysics): it has moved, armed or reset this frame.
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	SetActorEnableCollision(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> LitFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	CubeMesh = CubeFinder.Succeeded() ? CubeFinder.Object : nullptr;
	CylinderMesh = CylinderFinder.Succeeded() ? CylinderFinder.Object : nullptr;
	SphereMesh = SphereFinder.Succeeded() ? SphereFinder.Object : nullptr;
	LitMaterial = LitFinder.Succeeded() ? LitFinder.Object : nullptr;
}

void AFpvWarDirector::Bind(AFpvDronePawn* InPawn)
{
	Pawn = InPawn;
	if (InPawn)
	{
		InPawn->OnDroneReset.AddUObject(this, &AFpvWarDirector::HandleDroneReset);
	}
	if (!GlowMaterial)
	{
		GlowMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Environment/Materials/M_FpvGate.M_FpvGate"));
	}
	Kit.Cube = CubeMesh;
	Kit.Cylinder = CylinderMesh;
	Kit.Sphere = SphereMesh;
	Kit.Lit = LitMaterial;
	Kit.Glow = GlowMaterial;
	Kit.Glass = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/WarData/M_FpvWarGlass.M_FpvWarGlass"));
	bNpcShotMode = FParse::Param(FCommandLine::Get(), TEXT("FpvWarNpcShot"));
	bGlassShot = FParse::Param(FCommandLine::Get(), TEXT("FpvWarShotGlass"));
	bScaleShotMode = FParse::Param(FCommandLine::Get(), TEXT("FpvWarScaleShot"));
	bShotMode = FParse::Param(FCommandLine::Get(), TEXT("FpvWarShot")) || bNpcShotMode || bGlassShot || bScaleShotMode;
	bBench = FParse::Param(FCommandLine::Get(), TEXT("FpvBench"));
	bSliceCrowdFill = !(bShotMode || bBench || FParse::Param(FCommandLine::Get(), TEXT("FpvWarSelfTest")) || FParse::Param(FCommandLine::Get(), TEXT("FpvWarNpcRoster"))
		|| AFpvDemoCapture::IsRequested() || FParse::Param(FCommandLine::Get(), TEXT("FpvSyncBuild")));
	AFpvWarBuilding::bSyncRegister = bShotMode || FParse::Param(FCommandLine::Get(), TEXT("FpvWarSelfTest")) || FParse::Param(FCommandLine::Get(), TEXT("FpvSyncBuild"));
	{
		FString RosterStatus;
		AFpvWarAgent::LoadTargetRoster(FParse::Param(FCommandLine::Get(), TEXT("FpvSafeTargets")), RosterStatus);
		UE_LOG(LogTemp, Log, TEXT("FPV war: target roster: %s"), *RosterStatus);
	}
	bRosterShots = FParse::Param(FCommandLine::Get(), TEXT("FpvWarNpcRoster"));
	LoadNpcModels();
	CrowdSetting = LoadCrowdSetting();
	bPendingBuild = true;
}

void AFpvWarDirector::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (AFpvDronePawn* P = Pawn.Get())
	{
		P->OnDroneReset.RemoveAll(this);
		P->SetSimFrozen(false);
	}
	for (AFpvWarAgent* A : Pool)
	{
		if (IsValid(A))
		{
			A->Destroy();
		}
	}
	for (AFpvWarFx* Fx : FxPool)
	{
		if (IsValid(Fx))
		{
			Fx->Destroy();
		}
	}
	if (IsValid(Beacon))
	{
		Beacon->Destroy();
	}
	ClearBuildings(true);
	Pool.Reset();
	FxPool.Reset();
	Active.Reset();
	Beacon = nullptr;
	Super::EndPlay(EndPlayReason);
}

void AFpvWarDirector::HandleDroneReset()
{
	if (!bInternalReset)
	{
		RequestNewContract();
	}
}

void AFpvWarDirector::LoadNpcModels()
{
	Kit.Npcs.Reset();
	NpcAssetRefs.Reset();
	if (FParse::Param(FCommandLine::Get(), TEXT("FpvLegacyNpcs")))
	{
		return;
	}
	// Tools/import_anime_npcs.py: /Game/WarData/NPCs/<Name>/{SK_Npc_,A_Npc_<Name>_Idle|Walk|Run,MI_Npc_}<Name>
	static const TCHAR* Names[] = { TEXT("HairSample_Male"), TEXT("Sakurada_Fumiriya"), TEXT("HairSample_Female"), TEXT("Victoria_Rubin"), TEXT("Darkness_Shibu") };
	static const bool Male[] = { true, true, false, false, false };
	for (int32 i = 0; i < UE_ARRAY_COUNT(Names); ++i)
	{
		const FString N = Names[i];
		const FString Dir = FString::Printf(TEXT("/Game/WarData/NPCs/%s/"), *N);
		auto Load = [&](const FString& Asset) -> UObject*
		{
			return StaticLoadObject(UObject::StaticClass(), nullptr, *(Dir + Asset + TEXT(".") + Asset), nullptr, LOAD_NoWarn | LOAD_Quiet);
		};
		FFpvWarNpcModel M;
		M.Name = FName(*N);
		M.bMale = Male[i];
		M.Mesh = Cast<USkeletalMesh>(Load(TEXT("SK_Npc_") + N));
		M.Idle = Cast<UAnimSequence>(Load(FString::Printf(TEXT("A_Npc_%s_Idle"), *N)));
		M.Walk = Cast<UAnimSequence>(Load(FString::Printf(TEXT("A_Npc_%s_Walk"), *N)));
		M.Run = Cast<UAnimSequence>(Load(FString::Printf(TEXT("A_Npc_%s_Run"), *N)));
		M.Material = Cast<UMaterialInterface>(Load(TEXT("MI_Npc_") + N));
		if (!M.Mesh || !M.Idle || !M.Walk || !M.Run)
		{
			continue;
		}
		for (UObject* O : { static_cast<UObject*>(M.Mesh), static_cast<UObject*>(M.Idle), static_cast<UObject*>(M.Walk), static_cast<UObject*>(M.Run), static_cast<UObject*>(M.Material) })
		{
			if (O)
			{
				NpcAssetRefs.Add(O);
			}
		}
		Kit.Npcs.Add(M);
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: %d anime NPC models loaded%s"), Kit.Npcs.Num(), Kit.Npcs.Num() == 0 ? TEXT(" (run Tools/import_anime_npcs.py; using primitive people)") : TEXT(""));
}

FString AFpvWarDirector::GetTargetName() const
{
	const AFpvWarAgent* T = Target.Get();
	return (T && T->bTarget && T->GetKind() == EFpvWarKind::Person) ? T->GetTargetName() : FString();
}

FString AFpvWarDirector::GetTargetLabel() const
{
	const FString N = GetTargetName();
	return N.IsEmpty() ? FString(KindName(TargetKind)) : N;
}

const TCHAR* AFpvWarDirector::KindName(EFpvWarKind Kind)
{
	switch (Kind)
	{
	case EFpvWarKind::Person: return TEXT("PERSON");
	case EFpvWarKind::Car: return TEXT("CAR");
	default: return TEXT("VAN");
	}
}

float AFpvWarDirector::GetMultiplier() const
{
	return FMath::Clamp(1.0f + 0.25f * static_cast<float>(Streak - 1), 1.0f, 3.0f);
}

float AFpvWarDirector::Difficulty() const
{
	return FMath::Clamp(static_cast<float>(Kills) / 12.0f, 0.0f, 1.0f);
}

bool AFpvWarDirector::LoadBest(const FString& Map, int32& OutScore, int32& OutKills, int32& OutStreak)
{
	OutScore = 0;
	OutKills = 0;
	OutStreak = 0;
	if (!GConfig || Map.IsEmpty())
	{
		return false;
	}
	GConfig->GetInt(FpvWarIniSection, *WarIniKey(Map, TEXT("BestScore")), OutScore, GGameUserSettingsIni);
	GConfig->GetInt(FpvWarIniSection, *WarIniKey(Map, TEXT("BestKills")), OutKills, GGameUserSettingsIni);
	GConfig->GetInt(FpvWarIniSection, *WarIniKey(Map, TEXT("BestStreak")), OutStreak, GGameUserSettingsIni);
	return OutScore > 0 || OutKills > 0;
}

bool AFpvWarDirector::GetTarget(FVector& OutCenter, FVector& OutExtent, FQuat& OutRot, EFpvWarKind& OutKind) const
{
	const AFpvWarAgent* T = Target.Get();
	if (!T || !T->bActive || T->bWreck || bPendingBuild)
	{
		return false;
	}
	T->GetBodyBox(OutCenter, OutExtent, OutRot);
	OutKind = T->GetKind();
	return true;
}

void AFpvWarDirector::GetNearbyCivilians(float MaxDistCm, TArray<FVector>& Out) const
{
	Out.Reset();
	const AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return;
	}
	const FVector Loc = P->GetActorLocation();
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		const AFpvWarAgent* A = W.Get();
		if (A && A->bActive && !A->bTarget && !A->bWreck && FVector::DistSquared(A->GetActorLocation(), Loc) < FMath::Square(MaxDistCm))
		{
			Out.Add(A->GetBodyCenter());
		}
	}
}

void AFpvWarDirector::AddPopup(const FString& Text, const FLinearColor& Color, float Scale, float Life)
{
	int32 Row = 0;
	for (const FPopup& Existing : Popups)
	{
		if (Existing.Age < 0.15f)
		{
			Row = FMath::Max(Row, Existing.Row + 1);
		}
	}
	FPopup Pop;
	Pop.Text = Text;
	Pop.Color = Color;
	Pop.Scale = Scale;
	Pop.Life = Life;
	Pop.Row = Row;
	Popups.Add(Pop);
}

// ---- pool -----------------------------------------------------------------------------------

AFpvWarAgent* AFpvWarDirector::TakeAgent(EFpvWarKind Kind)
{
	for (AFpvWarAgent* A : Pool)
	{
		if (IsValid(A) && !A->bActive && A->GetKind() == Kind)
		{
			return A;
		}
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AFpvWarAgent* A = World->SpawnActor<AFpvWarAgent>(AFpvWarAgent::StaticClass(), FTransform::Identity, Params);
	if (A)
	{
		A->Build(Kind, Kit, Rng.RandRange(1, 1 << 30));
		A->SetActorHiddenInGame(true);
		Pool.Add(A);
	}
	return A;
}

void AFpvWarDirector::ReleaseAgent(AFpvWarAgent* Agent)
{
	if (!IsValid(Agent))
	{
		return;
	}
	Agent->bActive = false;
	Agent->bTarget = false;
	Agent->bWreck = false;
	Agent->bFleeing = false;
	Agent->bOnRoad = false;
	Agent->bIndoor = false;
	Agent->bIndoorHidden = false;
	Agent->Building.Reset();
	Agent->RoadPath.Reset();
	Agent->Waypoints.Reset();
	Agent->WaypointRooms.Reset();
	Agent->ClearRagdoll();
	if (Agent->bHost || Agent->Driver.IsValid())
	{
		Agent->SetHostGlass(false);
	}
	Agent->bHost = false;
	Agent->Vehicle.Reset();
	Agent->Driver.Reset();
	Agent->SetActorHiddenInGame(true);
	Active.Remove(Agent);
	if (Target.Get() == Agent)
	{
		Target.Reset();
	}
}

void AFpvWarDirector::ClearAgents()
{
	for (AFpvWarAgent* A : Pool)
	{
		if (IsValid(A) && A->bActive)
		{
			ReleaseAgent(A);
		}
	}
	Active.Reset();
	Target.Reset();
	if (Beacon)
	{
		Beacon->SetShown(false);
	}
}

// ---- world queries --------------------------------------------------------------------------

bool AFpvWarDirector::TopSurface(const FVector& P, FHitResult& OutHit) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarTop), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	const FVector Start(P.X, P.Y, RefGroundZ + 80000.0f);
	const FVector End(P.X, P.Y, RefGroundZ - 80000.0f);
	return World->LineTraceSingleByChannel(OutHit, Start, End, ECC_WorldStatic, Q);
}

bool AFpvWarDirector::GroundBelow(const FVector& P, float Up, float Down, FHitResult& OutHit) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarGround), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	return World->LineTraceSingleByChannel(OutHit, P + FVector(0.0f, 0.0f, Up), P - FVector(0.0f, 0.0f, Down), ECC_WorldStatic, Q);
}

bool AFpvWarDirector::IsWaterHit(const FHitResult& Hit) const
{
	const UPrimitiveComponent* C = Hit.GetComponent();
	if (!C)
	{
		return false;
	}
	// Water planes / river slabs use MI_<Map>_Water (or the anime water master, or a dynamic instance of either).
	const UMaterialInterface* M = C->GetMaterial(0);
	for (int32 Depth = 0; M && Depth < 6; ++Depth)
	{
		if (M->GetName().Contains(TEXT("Water")))
		{
			return true;
		}
		const UMaterialInstance* Mi = Cast<UMaterialInstance>(M);
		M = Mi ? Mi->Parent.Get() : nullptr;
	}
	return false;
}

bool AFpvWarDirector::IsGroundHit(const FHitResult& Hit, bool bStrict) const
{
	if (!Hit.bBlockingHit || Hit.ImpactNormal.Z < 0.82f || IsWaterHit(Hit) || IsBuildingHit(Hit))
	{
		return false;
	}
	FString Path;
	FString Asset;
	if (const UStaticMeshComponent* S = Cast<UStaticMeshComponent>(Hit.GetComponent()))
	{
		if (const UStaticMesh* Mesh = S->GetStaticMesh())
		{
			Path = Mesh->GetPathName();
			Asset = Mesh->GetName();
		}
	}
	// Map-build naming (Tools/fpvmaps): terrain tiles are /Terrain/<Map>/T_x_y, sidewalks / road fill are named so.
	// Structure tokens are matched case-sensitively on the asset name only (folder names like "Alpine" contain "pine").
	static const TCHAR* Bad[] = {
		TEXT("Build"), TEXT("Roof"), TEXT("Bldg"), TEXT("Tower"), TEXT("Landmark"), TEXT("Backdrop"), TEXT("BD_"), TEXT("Arch"),
		TEXT("Tree"), TEXT("Palm"), TEXT("Rock"), TEXT("Bridge"), TEXT("Deck"), TEXT("Pier"), TEXT("Wall"), TEXT("Bush"),
		TEXT("Foliage"), TEXT("Pine"), TEXT("Stair"), TEXT("Silo"), TEXT("Hall"), TEXT("Chimney"), TEXT("Container"), TEXT("Tank")
	};
	for (const TCHAR* Token : Bad)
	{
		if (Asset.Contains(Token, ESearchCase::CaseSensitive))
		{
			return false;
		}
	}
	if (Path.Contains(TEXT("/Terrain/"), ESearchCase::CaseSensitive))
	{
		return true;
	}
	static const TCHAR* Good[] = { TEXT("Sidewalk"), TEXT("RoadFill"), TEXT("Road"), TEXT("Street"), TEXT("Plaza") };
	for (const TCHAR* Token : Good)
	{
		if (Asset.Contains(Token, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	// Unnamed (procedural map ground plane, basic shapes): only flat surfaces at the spawn ground level.
	return FMath::Abs(static_cast<float>(Hit.ImpactPoint.Z) - RefGroundZ) < (bStrict ? 250.0f : 450.0f) && Hit.ImpactNormal.Z > 0.95f;
}

bool AFpvWarDirector::BodyClear(const FVector& Ground, float Yaw, EFpvWarKind Kind) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FVector Ext;
	switch (Kind)
	{
	case EFpvWarKind::Person: Ext = FVector(40.0f, 40.0f, 85.0f); break;
	case EFpvWarKind::Car: Ext = FVector(250.0f, 110.0f, 60.0f); break;
	default: Ext = FVector(285.0f, 120.0f, 105.0f); break;
	}
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarBody), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	const FVector Center = Ground + FVector(0.0f, 0.0f, Ext.Z + 45.0f);
	return !World->OverlapBlockingTestByChannel(Center, FRotator(0.0f, Yaw, 0.0f).Quaternion(), ECC_WorldStatic, FCollisionShape::MakeBox(Ext), Q);
}

float AFpvWarDirector::OpenDistance(const FVector& Ground, float Yaw, float Height, float MaxDist) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return 0.0f;
	}
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarOpen), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	const FVector From = Ground + FVector(0.0f, 0.0f, Height);
	FHitResult Hit;
	if (World->LineTraceSingleByChannel(Hit, From, From + FRotator(0.0f, Yaw, 0.0f).Vector() * MaxDist, ECC_WorldStatic, Q))
	{
		return static_cast<float>(Hit.Distance);
	}
	return MaxDist;
}

bool AFpvWarDirector::ProbeClear(const AFpvWarAgent* A, float Yaw, float Dist) const
{
	UWorld* World = GetWorld();
	if (!World || !A)
	{
		return false;
	}
	const bool bPerson = A->GetKind() == EFpvWarKind::Person;
	const FVector Dir = FRotator(0.0f, Yaw, 0.0f).Vector();
	const FVector Loc = A->GetActorLocation();
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarProbe), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& Ig : IgnoredActors)
	{
		Q.AddIgnoredActor(Ig.Get());
	}
	// Box sweep from knee height up (low props like benches / bins block, curbs don't).
	const FVector Ext = bPerson ? FVector(15.0f, 24.0f, 55.0f) : FVector(50.0f, 88.0f, 55.0f);
	const FVector From = Loc + FVector(0.0f, 0.0f, 35.0f + Ext.Z) + Dir * (bPerson ? 10.0f : A->GetRadius() * 0.5f);
	if (World->SweepTestByChannel(From, From + Dir * Dist, FRotator(0.0f, Yaw, 0.0f).Quaternion(), ECC_WorldStatic, FCollisionShape::MakeBox(Ext), Q))
	{
		return false;
	}
	// Ground continues (no drop off a ledge, no wall of terrain, no water).
	FHitResult G;
	const FVector Ahead = Loc + Dir * Dist;
	if (!GroundBelow(Ahead, 250.0f, 600.0f, G))
	{
		return false;
	}
	if (G.ImpactNormal.Z < 0.75f || IsWaterHit(G) || IsBuildingHit(G))
	{
		return false;
	}
	return FMath::Abs(static_cast<float>(G.ImpactPoint.Z - Loc.Z)) < FMath::Max(110.0f, Dist * 0.28f);
}

// ---- spawning -------------------------------------------------------------------------------

bool AFpvWarDirector::PlaceAgent(AFpvWarAgent* Agent, const FVector& Center, float MinR, float MaxR, float MinDroneDist)
{
	if (!Agent)
	{
		return false;
	}
	const AFpvDronePawn* P = Pawn.Get();
	const FVector DroneLoc = P ? P->GetActorLocation() : Center;
	const EFpvWarKind Kind = Agent->GetKind();
	const bool bPerson = Kind == EFpvWarKind::Person;
	for (int32 Try = 0; Try < 16; ++Try)
	{
		const float Angle = Rng.FRandRange(0.0f, 2.0f * PI);
		const float R = FMath::Sqrt(Rng.FRandRange(MinR * MinR, MaxR * MaxR));
		const FVector Probe = Center + FVector(FMath::Cos(Angle) * R, FMath::Sin(Angle) * R, 0.0f);
		FHitResult Hit;
		if (!TopSurface(Probe, Hit) || !IsGroundHit(Hit, false))
		{
			continue;
		}
		const FVector G = Hit.ImpactPoint;
		if (FVector::Dist2D(G, DroneLoc) < MinDroneDist)
		{
			continue;
		}
		if (bPerson && Roads.IsValid() && Roads.OnRoad(G, -80.0f))
		{
			// People spawn on sidewalks / plazas, not in traffic.
			continue;
		}
		bool bCrowded = false;
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
		{
			const AFpvWarAgent* O = W.Get();
			if (O && O != Agent && FVector::Dist2D(O->GetActorLocation(), G) < O->GetRadius() + Agent->GetRadius() + (bPerson ? 120.0f : 400.0f))
			{
				bCrowded = true;
				break;
			}
		}
		if (bCrowded)
		{
			continue;
		}
		// Face the most open way (vehicles need a real lane ahead of them).
		float BestYaw = Rng.FRandRange(-180.0f, 180.0f);
		float BestOpen = -1.0f;
		const float Base = BestYaw;
		for (int32 k = 0; k < 8; ++k)
		{
			const float Yaw = Base + 45.0f * k;
			const float Open = OpenDistance(G, Yaw, bPerson ? 100.0f : 85.0f, bPerson ? 800.0f : 2500.0f);
			if (Open > BestOpen)
			{
				BestOpen = Open;
				BestYaw = Yaw;
			}
		}
		if (BestOpen < (bPerson ? 250.0f : 1100.0f))
		{
			continue;
		}
		if (!BodyClear(G, BestYaw, Kind))
		{
			continue;
		}
		Agent->SetActorLocationAndRotation(G, FRotator(0.0f, BestYaw, 0.0f));
		Agent->SetActorHiddenInGame(false);
		Agent->ResetPose();
		Agent->SetTargetLook(false, bAnime);
		Agent->bActive = true;
		Agent->bTarget = false;
		Agent->bWreck = false;
		Agent->bFleeing = false;
		Agent->Heading = BestYaw;
		Agent->DesiredHeading = BestYaw;
		Agent->LastGroundZ = static_cast<float>(G.Z);
		Agent->GroundNormal = Hit.ImpactNormal;
		Agent->StuckTime = 0.0f;
		Agent->WreckAge = 0.0f;
		Agent->LodAccum = 0.0f;
		Agent->ProbeTimer = Rng.FRandRange(0.0f, 0.25f);
		Agent->WanderTimer = Rng.FRandRange(2.0f, 7.0f);
		Agent->WeavePhase = Rng.FRandRange(0.0f, 6.0f);
		switch (Kind)
		{
		case EFpvWarKind::Person: Agent->Cruise = Rng.FRand() < 0.15f ? Rng.FRandRange(270.0f, 330.0f) : Rng.FRandRange(105.0f, 165.0f); break;
		case EFpvWarKind::Car: Agent->Cruise = Rng.FRandRange(750.0f, 1300.0f); break;
		default: Agent->Cruise = Rng.FRandRange(650.0f, 1050.0f); break;
		}
		Agent->Speed = Agent->Cruise * Rng.FRandRange(0.3f, 1.0f);
		Active.AddUnique(Agent);
		return true;
	}
	return false;
}

bool AFpvWarDirector::SpawnTarget(const FVector& From, float MinR, float MaxR)
{
	if (TargetKind == EFpvWarKind::Person && Roads.IsValid() && !bNpcShotMode && (ForcedKind == 3 || (ForcedKind < 0 && Rng.FRand() < 0.3f))
		&& SpawnDriverTarget(From, MinR, MaxR))
	{
		return true;   // the target is sitting in a car
	}
	AFpvWarAgent* A = TakeAgent(TargetKind);
	if (!A)
	{
		return false;
	}
	const bool bRoad = Roads.IsValid() && TargetKind != EFpvWarKind::Person;
	const bool bPlaced = bRoad
		? (PlaceOnRoad(A, From, MinR, MaxR, MinR * 0.85f) || PlaceOnRoad(A, From, MinR * 0.5f, MaxR * 1.5f, MinR * 0.5f))
		: (PlaceAgent(A, From, MinR, MaxR, MinR * 0.85f) || PlaceAgent(A, From, MinR, MaxR, MinR * 0.85f));
	if (!bPlaced)
	{
		ReleaseAgent(A);
		return false;
	}
	A->bTarget = true;
	A->SetTargetLook(true, bAnime);
	switch (TargetKind)
	{
	case EFpvWarKind::Person: A->Cruise = Rng.FRandRange(150.0f, 200.0f); break;
	case EFpvWarKind::Car: A->Cruise = Rng.FRandRange(1000.0f, 1300.0f); break;
	default: A->Cruise = Rng.FRandRange(900.0f, 1150.0f); break;
	}
	Target = A;
	ZoneCenter = A->GetActorLocation();
	if (Beacon)
	{
		Beacon->SetShown(true);
	}
	return true;
}

void AFpvWarDirector::SpawnPopulation(bool bInitial)
{
	int32 People = 0;
	int32 Vehicles = 0;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		const AFpvWarAgent* A = W.Get();
		if (A && A->bActive && !A->bTarget && !A->bWreck && !A->bIndoor)
		{
			(A->GetKind() == EFpvWarKind::Person ? People : Vehicles) += 1;
		}
	}
	const FVector TargetLoc = Target.IsValid() ? Target->GetActorLocation() : ZoneCenter;
	const float NearShare = 0.25f + 0.2f * Difficulty();
	// Busy plazas: a share of the crowd gathers around a few hotspots, side streets stay quieter.
	const float HotShare = Hotspots.Num() == 0 ? 0.0f : (CrowdLevel == EFpvWarCrowd::Light ? 0.25f : (CrowdLevel == EFpvWarCrowd::Moderate ? 0.35f : (CrowdLevel == EFpvWarCrowd::Heavy ? 0.45f : 0.55f)));
	const float MinDrone = bInitial ? 2500.0f : 5500.0f;
	const bool bBig = CrowdLevel >= EFpvWarCrowd::Heavy;
	int32 Budget = bInitial ? 400 : (bBig ? 10 : 4);
	while (People < WantPeople && Budget-- > 0)
	{
		if (CrowdSliceEnd > 0.0 && FPlatformTime::Seconds() > CrowdSliceEnd)
		{
			bCrowdSliceCut = true;
			break;
		}
		AFpvWarAgent* A = TakeAgent(EFpvWarKind::Person);
		const float Roll = Rng.FRand();
		const bool bOk = Roll < HotShare ? PlaceAgent(A, Hotspots[Rng.RandRange(0, Hotspots.Num() - 1)], 0.0f, 1800.0f, MinDrone * 0.6f)
			: (Roll < HotShare + NearShare ? PlaceAgent(A, TargetLoc, 900.0f, 4500.0f, MinDrone) : PlaceAgent(A, ZoneCenter, 2000.0f, 17000.0f, MinDrone));
		if (!bOk)
		{
			ReleaseAgent(A);
			++SpawnFailures;
			if (!bInitial)
			{
				break;
			}
			continue;
		}
		++People;
	}
	Budget = bInitial ? 160 : (bBig ? 6 : 3);
	while (Vehicles < WantVehicles && Budget-- > 0)
	{
		if (CrowdSliceEnd > 0.0 && FPlatformTime::Seconds() > CrowdSliceEnd)
		{
			bCrowdSliceCut = true;
			break;
		}
		AFpvWarAgent* A = TakeAgent(Rng.FRand() < 0.62f ? EFpvWarKind::Car : EFpvWarKind::Van);
		const bool bNear = Rng.FRand() < NearShare + 0.1f;
		const bool bOk = Roads.IsValid()
			? (bNear ? PlaceOnRoad(A, TargetLoc, 1000.0f, 6000.0f, MinDrone) : PlaceOnRoad(A, ZoneCenter, 2000.0f, 18000.0f, MinDrone))
			: (bNear ? PlaceAgent(A, TargetLoc, 1500.0f, 6000.0f, MinDrone) : PlaceAgent(A, ZoneCenter, 2500.0f, 18000.0f, MinDrone));
		if (!bOk)
		{
			ReleaseAgent(A);
			++SpawnFailures;
			if (!bInitial)
			{
				break;
			}
			continue;
		}
		++Vehicles;
	}
}

// ---- contract lifecycle ---------------------------------------------------------------------

bool AFpvWarDirector::StepCrowdFill()
{
	if (CrowdFillPhase == 0)
	{
		return true;
	}
	const double Ts = FPlatformTime::Seconds();
	constexpr double SliceMs = 4.0;
	CrowdSliceEnd = Ts + SliceMs / 1000.0;
	bCrowdSliceCut = false;
	++CrowdFillFrames;
	if (CrowdFillPhase == 1)
	{
		SpawnPopulation(true);
		if (!bCrowdSliceCut)
		{
			CrowdFillPhase = bRealBuildings ? 2 : 0;
		}
	}
	// indoor crowd: same result as one RebalanceIndoor (buildings are visited in order, the budget scale only
		// depends on the wanted counts), spread over frames
	while (CrowdFillPhase == 2 && !bCrowdSliceCut)
	{
		if (CrowdFillIndoorIdx == 0)
		{
			BeginIndoorFill();
		}
		if (CrowdFillIndoorIdx >= Buildings.Num())
		{
			CrowdFillPhase = 0;
			break;
		}
		FillIndoorBuilding(Buildings[CrowdFillIndoorIdx++]);
		bCrowdSliceCut = FPlatformTime::Seconds() > CrowdSliceEnd;
	}
	CrowdSliceEnd = 0.0;
	CrowdFillMs += (FPlatformTime::Seconds() - Ts) * 1000.0;
	if (CrowdFillPhase == 0)
	{
		int32 People = 0, Vehicles = 0, Indoor = 0;
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
		{
			if (const AFpvWarAgent* A = W.Get())
			{
				if (!A->bTarget)
				{
					(A->bIndoor ? Indoor : (A->GetKind() == EFpvWarKind::Person ? People : Vehicles)) += 1;
				}
			}
		}
		UE_LOG(LogTemp, Log, TEXT("FPV war: contract crowd filled over %d frames, %.1f ms total (%.0f ms since contract start): %d civilians + %d vehicles + %d indoors"),
			CrowdFillFrames, CrowdFillMs, (FPlatformTime::Seconds() - CrowdFillT0) * 1000.0, People, Vehicles, Indoor);
	}
	return CrowdFillPhase == 0;
}

void AFpvWarDirector::BuildContract()
{
	bPendingBuild = false;
	AFpvDronePawn* P = Pawn.Get();
	UWorld* World = GetWorld();
	if (!P || !World)
	{
		return;
	}
	const double T0 = FPlatformTime::Seconds();
	Rng.Initialize(static_cast<int32>(FPlatformTime::Cycles() ^ static_cast<uint32>(GFrameCounter * 2654435761u)));

	if (!Beacon)
	{
		FActorSpawnParameters Params;
		Params.Owner = this;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Beacon = World->SpawnActor<AFpvWarBeacon>(AFpvWarBeacon::StaticClass(), FTransform::Identity, Params);
		if (Beacon)
		{
			Beacon->Build(Kit);
		}
		for (int32 i = 0; i < 3; ++i)
		{
			AFpvWarFx* Fx = World->SpawnActor<AFpvWarFx>(AFpvWarFx::StaticClass(), FTransform::Identity, Params);
			if (Fx)
			{
				Fx->Build(Kit);
				FxPool.Add(Fx);
			}
		}
	}

	ClearAgents();
	ClearBuildings();
	Popups.Reset();
	State = EFpvWarState::Ready;
	EndCause = EFpvWarEnd::None;
	TimeLeft = StartTime;
	RunSeconds = 0.0f;
	HuntSeconds = 0.0f;
	StrikeTimer = 0.0f;
	InvulnTimer = 0.0f;
	FailFlash = 0.0f;
	KillFlash = 0.0f;
	Score = 0;
	Injured = 0;
	Kills = 0;
	Streak = 0;
	BestStreak = 0;
	bNewBest = false;
	LastBeepSecond = -1;
	SpawnFailures = 0;
	Recycled = 0;
	bHavePrev = false;
	P->SetSimFrozen(false);

	if (const UFpvDisplaySubsystem* Display = World->GetSubsystem<UFpvDisplaySubsystem>())
	{
		bAnime = Display->GetRenderStyle() == 1;
	}

	MapName = UGameplayStatics::GetCurrentLevelName(this, true);
	LoadBest(MapName, BestScore, BestKillsSaved, BestStreakSaved);
	if (RoadsMap != MapName)
	{
		RoadsMap = MapName;
		EdgeDrive.Reset();
		EdgeLaneOk.Reset();
		const double TR = FPlatformTime::Seconds();
		if (Roads.Load(MapName))
		{
			UE_LOG(LogTemp, Log, TEXT("FPV war: road graph %s: %d nodes, %d edges, %s-hand traffic (%.0f ms)"), *MapName, Roads.Nodes.Num(), Roads.Edges.Num(),
				Roads.bLeftHand ? TEXT("left") : TEXT("right"), (FPlatformTime::Seconds() - TR) * 1000.0);
		}
		else
		{
			UE_LOG(LogTemp, Log, TEXT("FPV war: no road graph for %s, open-ground traffic"), *MapName);
		}
	}
	CrowdSetting = LoadCrowdSetting();
	IndoorTargets = 0;
	TargetsSpawned = 0;
	PrevBestScore = BestScore;

	IgnoredActors.Reset();
	for (TActorIterator<AVolume> It(World); It; ++It)
	{
		IgnoredActors.Add(*It);
	}

	SpawnPoint = P->GetSpawnLocation();
	FHitResult G;
	RefGroundZ = static_cast<float>(SpawnPoint.Z) - 500.0f;
	{
		FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarRef), false, P);
		if (World->LineTraceSingleByChannel(G, SpawnPoint + FVector(0.0f, 0.0f, 200.0f), SpawnPoint - FVector(0.0f, 0.0f, 100000.0f), ECC_WorldStatic, Q))
		{
			RefGroundZ = static_cast<float>(G.ImpactPoint.Z);
		}
	}
	ZoneCenter = SpawnPoint;
	ResolveCrowd(true);

	// Real maps: the city's own buildings become enterable in place (once per map, glass repaired per contract).
	// Open-ground maps: 2-3 enterable buildings on clear flat ground around the area.
	if (bRealBuildings && RealBuildingsMap == MapName && Buildings.Num() > 0)
	{
		for (AFpvWarBuilding* B : Buildings)
		{
			if (IsValid(B))
			{
				B->RepairGlass();
			}
		}
	}
	else if (!ConvertRealBuildings())
	{
		const double TB = FPlatformTime::Seconds();
		const int32 WantBuildings = Rng.RandRange(2, 3);
		for (int32 i = 0; i < WantBuildings; ++i)
		{
			if (!PlaceBuilding(SpawnPoint, 3500.0f, 20000.0f) && !PlaceBuilding(SpawnPoint, 2500.0f, 30000.0f, true) && !PlaceBuilding(SpawnPoint, 2500.0f, 50000.0f, true))
			{
				if (!PlaceBuilding(SpawnPoint, 2500.0f, 80000.0f, true))
				{
					// Hillside / dense fallback: allow a taller plinth.
					PlaceBuilding(SpawnPoint, 2500.0f, 80000.0f, true, 650.0f);
				}
			}
		}
		UE_LOG(LogTemp, Log, TEXT("FPV war: %d buildings placed in %.0f ms (rejects: spawn %d, apart %d, ground %d, road %d, slope %d, blocked %d)"), Buildings.Num(), (FPlatformTime::Seconds() - TB) * 1000.0,
			DbgBld[0], DbgBld[1], DbgBld[2], DbgBld[3], DbgBld[4], DbgBld[5]);
		FMemory::Memzero(DbgBld, sizeof(DbgBld));
	}

	ParseForcedKind();
	EndBlastCam();
	TargetKind = (bNpcShotMode || bScaleShotMode) ? EFpvWarKind::Person : PickKind(static_cast<EFpvWarKind>(Rng.RandRange(0, 2)));
	LastKind = TargetKind;
	if (!SpawnAnyTarget(SpawnPoint, 11000.0f, 23000.0f) && !SpawnTarget(SpawnPoint, 4000.0f, 42000.0f) && !SpawnTarget(SpawnPoint, 1500.0f, 60000.0f))
	{
		UE_LOG(LogTemp, Warning, TEXT("FPV war: no open ground found for a %s target on %s"), KindName(TargetKind), *MapName);
		for (int32 k = 0; k < 8; ++k)
		{
			const FVector Probe = SpawnPoint + FRotator(0.0f, 45.0f * k, 0.0f).Vector() * 8000.0f;
			FHitResult H;
			if (TopSurface(Probe, H))
			{
				const UStaticMeshComponent* SC = Cast<UStaticMeshComponent>(H.GetComponent());
				UE_LOG(LogTemp, Warning, TEXT("FPV war:   probe %d hit %s mesh %s nz %.2f dz %.0f"), k, H.GetComponent() ? *H.GetComponent()->GetPathName() : TEXT("-"),
					(SC && SC->GetStaticMesh()) ? *SC->GetStaticMesh()->GetPathName() : TEXT("-"), H.ImpactNormal.Z, H.ImpactPoint.Z - RefGroundZ);
			}
		}
	}
	if (const AFpvWarAgent* T = Target.Get())
	{
		const float Yaw = static_cast<float>((T->GetActorLocation() - SpawnPoint).Rotation().Yaw);
		P->SetSpawnYaw(Yaw);
		bInternalReset = true;
		P->ResetDrone();
		bInternalReset = false;
	}
	ChooseHotspots();
	CrowdFillPhase = 0;
	if (bSliceCrowdFill)
	{
		// Normal play: the crowd (up to a few hundred placements, each with ground traces) is filled over the next
		// frames within a small per-frame budget instead of one long hitch. Selftests / shots / bench stay synchronous.
		CrowdFillPhase = 1;
		CrowdFillT0 = T0;
		CrowdFillMs = 0.0;
		CrowdFillFrames = 0;
		StepCrowdFill();
	}
	else
	{
		SpawnPopulation(true);
	}

	int32 People = 0, Vehicles = 0, Indoor = 0;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		if (const AFpvWarAgent* A = W.Get())
		{
			if (!A->bTarget)
			{
				(A->bIndoor ? Indoor : (A->GetKind() == EFpvWarKind::Person ? People : Vehicles)) += 1;
			}
		}
	}
	const float TargetDistM = Target.IsValid() ? static_cast<float>(FVector::Dist(Target->GetActorLocation(), SpawnPoint)) / 100.0f : -1.0f;
	int32 TFloor = 0;
	const bool bTIndoor = IsTargetIndoor(TFloor);
	UE_LOG(LogTemp, Log, TEXT("FPV war: new contract on %s, target %s%s at %.0f m, crowd %s: %d civilians + %d vehicles + %d indoors placed in %.1f ms (best %d)"),
		*MapName, KindName(TargetKind), bTIndoor ? *FString::Printf(TEXT(" (indoor %dF)"), TFloor + 1) : TEXT(""), TargetDistM, CrowdName(CrowdLevel),
		People, Vehicles, Indoor, (FPlatformTime::Seconds() - T0) * 1000.0, BestScore);

	if (FParse::Param(FCommandLine::Get(), TEXT("FpvWarSelfTest")))
	{
		SelfTest();
	}
}

void AFpvWarDirector::FireFx(const FVector& Location, EFpvWarFxStyle Style)
{
	AFpvWarFx* Use = nullptr;
	for (AFpvWarFx* Fx : FxPool)
	{
		if (IsValid(Fx) && !Fx->IsBusy())
		{
			Use = Fx;
			break;
		}
	}
	if (!Use && FxPool.Num() > 0)
	{
		Use = FxPool[0];
	}
	if (Use)
	{
		Use->Fire(Location, Style, Rng.RandRange(1, 1 << 30));
	}
}

void AFpvWarDirector::OnKill(AFpvWarAgent* Agent, const FVector& Point, bool bBladeTip, bool bDetonation, FName Bone)
{
	bBladeTip = bBladeTip && !bDetonation;
	AFpvDronePawn* P = Pawn.Get();
	if (!P || !Agent)
	{
		return;
	}
	++Kills;
	Streak = (Streak == 0 || HuntSeconds < 30.0f) ? Streak + 1 : 1;
	BestStreak = FMath::Max(BestStreak, Streak);
	const float SpeedKmh = static_cast<float>(P->GetVelocityCms().Size()) * 0.036f;
	const float Mult = GetMultiplier();
	const float Base = 1000.0f + FMath::Max(0.0f, SpeedKmh - 30.0f) * 6.0f + FMath::Max(0.0f, 30.0f - HuntSeconds) * 40.0f + (bBladeTip ? 350.0f : 0.0f);
	const int32 Points = FMath::RoundToInt(Base * Mult);
	Score += Points;
	const float Bonus = FMath::Max(10.0f, 22.0f - 1.2f * static_cast<float>(Kills - 1));
	TimeLeft = FMath::Min(TimeLeft + Bonus, MaxTime);
	LastBeepSecond = -1;

	const bool bPerson = Agent->GetKind() == EFpvWarKind::Person;
	Agent->bWreck = true;
	Agent->bFleeing = false;
	Agent->Speed = 0.0f;
	Agent->WreckAge = 0.0f;
	if (!bDetonation)
	{
		// Blade: a person is cut where the blade met the body and goes limp along the hit (ragdoll + sever).
		Agent->SetWrecked(!bPerson);
		if (bPerson)
		{
			Agent->SliceAndRagdoll(Bone, Point, P->GetVelocityCms());
		}
	}
	if (AFpvWarAgent* Car = Agent->Vehicle.Get())
	{
		// Target seated in a car: the car stops (and is an ordinary wreck from now on).
		Car->bHost = false;
		if (!Car->bWreck)
		{
			Car->bWreck = true;
			Car->Speed = 0.0f;
			Car->WreckAge = 0.0f;
			Car->SetWrecked(false);
		}
	}
	Target.Reset();
	if (Beacon)
	{
		Beacon->SetShown(false);
	}
	if (!bDetonation)
	{
		FireFx(Point, bPerson ? EFpvWarFxStyle::Cut : EFpvWarFxStyle::Explosion);
		KillFlash = bPerson ? 0.55f : 1.0f;
		P->AddCameraKick(bPerson ? 0.6f : 1.0f);
	}
	P->SetSimFrozen(true);
	PlayKillCue();

	AddPopup(bDetonation ? TEXT("DETONATION KILL") : TEXT("TARGET ELIMINATED"), FLinearColor(1.0f, 0.32f, 0.08f, 1.0f), 2.6f, 1.7f);
	AddPopup(FString::Printf(TEXT("+%s"), *FText::AsNumber(Points).ToString()), FLinearColor(1.0f, 0.85f, 0.25f, 1.0f), 1.9f, 1.6f);
	AddPopup(FString::Printf(TEXT("+%.0fs"), Bonus), FLinearColor(0.35f, 1.0f, 0.5f, 1.0f), 1.4f, 1.6f);
	if (bBladeTip)
	{
		AddPopup(TEXT("PRECISION STRIKE"), FLinearColor(1.0f, 0.4f, 0.85f, 1.0f), 1.5f, 1.6f);
	}
	if (Streak > 1)
	{
		AddPopup(FString::Printf(TEXT("CHAIN %d   x%.2f"), Streak, GetMultiplier()), FLinearColor(0.4f, 0.85f, 1.0f, 1.0f), 1.5f, 1.7f);
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: KILL %d (%s, %s) +%d at %.0f km/h, hunt %.1f s%s, chain %d"),
		Kills, KindName(Agent->GetKind()), bDetonation ? TEXT("detonation") : TEXT("blade"), Points, SpeedKmh, HuntSeconds, bBladeTip ? TEXT(", precision") : TEXT(""), Streak);

	State = EFpvWarState::Strike;
	StrikeTimer = bDetonation ? 2.2f : 1.25f;
	KillPoint = Point;

	// Next, harder target: a different kind, somewhere new.
	const int32 Shift = Rng.RandRange(1, 2);
	TargetKind = bNpcShotMode ? EFpvWarKind::Person : PickKind(static_cast<EFpvWarKind>((static_cast<int32>(LastKind) + Shift) % 3));
	LastKind = TargetKind;
	// The streets change with the hunt: re-roll / escalate the crowd (Varying), new hotspots.
	ZoneCenter = Point;
	ResolveCrowd(false);
	ChooseHotspots();
	RebalanceIndoor();
	if (!SpawnAnyTarget(Point, 13000.0f, 24000.0f) && !SpawnTarget(Point, 5000.0f, 40000.0f) && !SpawnTarget(SpawnPoint, 2000.0f, 50000.0f))
	{
		UE_LOG(LogTemp, Warning, TEXT("FPV war: could not place the next %s target"), KindName(TargetKind));
	}
	const AFpvWarAgent* Next = Target.Get();
	const FVector NextLoc = Next ? Next->GetActorLocation() : SpawnPoint;
	FVector FromDir = (Point - NextLoc).GetSafeNormal2D();
	if (FromDir.IsNearlyZero())
	{
		FromDir = FVector::ForwardVector;
	}
	FindRelaunchPoint(NextLoc, FromDir, RelaunchLoc, RelaunchYaw);
}

void AFpvWarDirector::Relaunch()
{
	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return;
	}
	EndBlastCam();
	const FVector Fwd = FRotator(0.0f, RelaunchYaw, 0.0f).Vector();
	P->Relaunch(RelaunchLoc, RelaunchYaw, Fwd * 700.0f);
	P->SetSimFrozen(false);
	InvulnTimer = 1.6f;
	State = EFpvWarState::Hunting;
	HuntSeconds = 0.0f;
	bHavePrev = false;
	if (Target.IsValid())
	{
		const float DistM = static_cast<float>(FVector::Dist(Target->GetActorLocation(), RelaunchLoc)) / 100.0f;
		int32 TFloor = 0;
		const FString Where = IsTargetIndoor(TFloor) ? FString::Printf(TEXT(" (%s)"), *GetTargetBuildingLabel()) : FString();
		AddPopup(FString::Printf(TEXT("NEXT TARGET: %s%s   %.0f m"), *GetTargetLabel(), *Where, DistM), FLinearColor(1.0f, 0.55f, 0.12f, 1.0f), 1.6f, 2.0f);
		AddPopup(FString::Printf(TEXT("CROWD: %s"), CrowdName(CrowdLevel)), FLinearColor(0.75f, 0.85f, 0.9f, 1.0f), 1.1f, 2.0f);
	}
	PlayPing(true);
}


// ---- detonation, person-in-car targets, blast camera -------------------------------------------------

void AFpvWarDirector::ParseForcedKind()
{
	if (bForcedKindParsed)
	{
		return;
	}
	bForcedKindParsed = true;
	FString K;
	if (FParse::Value(FCommandLine::Get(), TEXT("-FpvWarKind="), K))
	{
		K = K.ToLower();
		ForcedKind = K == TEXT("person") ? 0 : (K == TEXT("car") ? 1 : (K == TEXT("van") ? 2 : (K == TEXT("incar") ? 3 : -1)));
		UE_LOG(LogTemp, Log, TEXT("FPV war: -FpvWarKind=%s (forced target kind %d)"), *K, ForcedKind);
	}
	float M = 0.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("-FpvBlastLethal="), M))
	{
		BlastLethalCm = FMath::Clamp(M, 1.0f, 60.0f) * 100.0f;
	}
	if (FParse::Value(FCommandLine::Get(), TEXT("-FpvBlastInjure="), M))
	{
		BlastInjureCm = FMath::Clamp(M, 1.0f, 100.0f) * 100.0f;
	}
	BlastInjureCm = FMath::Max(BlastInjureCm, BlastLethalCm);
}

EFpvWarKind AFpvWarDirector::PickKind(EFpvWarKind Rolled) const
{
	if (ForcedKind < 0)
	{
		return Rolled;
	}
	return ForcedKind == 1 ? EFpvWarKind::Car : (ForcedKind == 2 ? EFpvWarKind::Van : EFpvWarKind::Person);
}

bool AFpvWarDirector::IsTargetInVehicle() const
{
	const AFpvWarAgent* T = Target.Get();
	return T && T->bActive && !T->bWreck && T->Vehicle.IsValid();
}

bool AFpvWarDirector::GetTargetVehicle(FVector& OutLoc, FQuat& OutRot) const
{
	const AFpvWarAgent* T = Target.Get();
	const AFpvWarAgent* Car = (T && T->bActive && !T->bWreck) ? T->Vehicle.Get() : nullptr;
	if (!Car)
	{
		return false;
	}
	OutLoc = Car->GetActorLocation();
	OutRot = Car->GetActorQuat();
	return true;
}

FString AFpvWarDirector::GetTargetHint() const
{
	const AFpvWarAgent* T = Target.Get();
	if (!T || !T->bActive || T->bWreck)
	{
		return FString();
	}
	if (T->GetKind() != EFpvWarKind::Person)
	{
		return TEXT("VEHICLE: DETONATE ONLY");
	}
	if (T->Vehicle.IsValid())
	{
		return TEXT("PERSON IN CAR: BLADE IN THROUGH THE WINDOW, OR DETONATE");
	}
	return TEXT("PERSON: BLADE CONTACT OR DETONATE");
}

static int32 FpvLimbClass(FName Bone)
{
	// 0 head / neck / torso, 1 arm, 2 leg.
	FString N = Bone.ToString().ToLower();
	N = N.Replace(TEXT("armature"), TEXT(""));   // "pelvis_Armature" etc. must not read as "arm"
	static const TCHAR* Legs[] = { TEXT("leg"), TEXT("thigh"), TEXT("calf"), TEXT("knee"), TEXT("foot"), TEXT("toe"), TEXT("ankle"), TEXT("shin") };
	static const TCHAR* Arms[] = { TEXT("arm"), TEXT("hand"), TEXT("elbow"), TEXT("wrist"), TEXT("finger"), TEXT("thumb") };
	for (const TCHAR* K : Legs)
	{
		if (N.Contains(K))
		{
			return 2;
		}
	}
	for (const TCHAR* K : Arms)
	{
		if (N.Contains(K))
		{
			return 1;
		}
	}
	return 0;
}

static int32 FpvBoneSide(FName Bone)
{
	// -1 left, 1 right, 0 unknown, from the name: Left / Right words or an L / R token (J_Bip_L_, Bip01-R-, _l, .R).
	const FString N = Bone.ToString().ToLower();
	if (N.Contains(TEXT("left")))
	{
		return -1;
	}
	if (N.Contains(TEXT("right")))
	{
		return 1;
	}
	TArray<FString> Tok;
	FString Cur;
	for (TCHAR Ch : N)
	{
		if (FChar::IsAlnum(Ch))
		{
			Cur.AppendChar(Ch);
		}
		else if (!Cur.IsEmpty())
		{
			Tok.Add(Cur);
			Cur.Reset();
		}
	}
	if (!Cur.IsEmpty())
	{
		Tok.Add(Cur);
	}
	for (const FString& T : Tok)
	{
		if (T == TEXT("l"))
		{
			return -1;
		}
		if (T == TEXT("r"))
		{
			return 1;
		}
	}
	return 0;
}

int32 AFpvWarAgent::LimbOf(FName Bone) const
{
	const int32 Cls = Bone == NAME_None ? 0 : FpvLimbClass(Bone);
	if (Cls == 0)
	{
		return -1;
	}
	int32 Side = FpvBoneSide(Bone);
	if (Side == 0)
	{
		const FVector L = Skel ? Skel->GetBoneLocation(Bone) : GetActorLocation();
		Side = FVector::DotProduct(L - GetActorLocation(), GetActorRightVector()) < 0.0 ? -1 : 1;
	}
	return (Cls == 2 ? 2 : 0) + (Side < 0 ? 0 : 1);
}

bool AFpvWarAgent::IsBoneSevered(FName Bone) const
{
	return Skel && Bone != NAME_None && Skel->GetBoneIndex(Bone) != INDEX_NONE && Skel->IsBoneHiddenByName(Bone);
}

float AFpvWarAgent::GetMoveScale() const
{
	float K = (LimbMask & 12) != 0 ? 0.3f : 1.0f;
	if (StaggerTimer > 0.0f)
	{
		K *= 0.15f;
	}
	return K;
}

FName AFpvWarAgent::FindBodyBone(int32 WantLimb) const
{
	if (!Skel)
	{
		return NAME_None;
	}
	// WantLimb -1: head (else the highest torso body); 0..3: that limb's highest body (upper arm / thigh).
	FName Best = NAME_None;
	float BestZ = -1.0e9f;
	for (const FBodyInstance* B : Skel->Bodies)
	{
		if (!B || !B->BodySetup.IsValid())
		{
			continue;
		}
		const FName N = B->BodySetup->BoneName;
		if (Skel->IsBoneHiddenByName(N) || LimbOf(N) != WantLimb)
		{
			continue;
		}
		const float Z = static_cast<float>(Skel->GetBoneLocation(N).Z) + (WantLimb < 0 && N.ToString().ToLower().Contains(TEXT("head")) ? 1.0e6f : 0.0f);
		if (Z > BestZ)
		{
			BestZ = Z;
			Best = N;
		}
	}
	return Best;
}

bool AFpvWarAgent::SeverLimb(FName Bone, const FVector& Point, const FVector& DroneVel)
{
	const int32 Limb = LimbOf(Bone);
	if (!Skel || Limb < 0 || Skel->GetBoneIndex(Bone) == INDEX_NONE)
	{
		return true;
	}
	if (!bLimbBase)
	{
		LimbBaseRel = Skel->GetRelativeTransform();
		bLimbBase = true;
	}
	// The cut-off piece: from the hit bone to the far end of its chain (hand / toes).
	const FVector A = Skel->GetBoneLocation(Bone);
	FVector End = A;
	float Far = 0.0f;
	for (int32 i = 0; i < Skel->GetNumBones(); ++i)
	{
		const FName N = Skel->GetBoneName(i);
		if (N != Bone && Skel->BoneIsChildOf(N, Bone))
		{
			const FVector L = Skel->GetBoneLocation(N);
			const float D = static_cast<float>(FVector::Dist(L, A));
			if (D > Far)
			{
				Far = D;
				End = L;
			}
		}
	}
	if (Far < 8.0f)
	{
		const FName Parent = Skel->GetParentBone(Bone);
		const FVector Dir = Parent != NAME_None ? (A - Skel->GetBoneLocation(Parent)).GetSafeNormal() : FVector(0.0f, 0.0f, -1.0f);
		End = A + Dir * 14.0f;
	}
	const float Len = FMath::Clamp(static_cast<float>(FVector::Dist(A, End)), 8.0f, 120.0f);
	Skel->HideBoneByName(Bone, EPhysBodyOp::PBO_None);
	SeveredLimbBones.AddUnique(Bone);
	LimbMask |= static_cast<uint8>(1 << Limb);
	++LimbsLost;
	SpawnLimbChunk(A, A + (End - A).GetSafeNormal() * Len, Limb >= 2 ? BottomTint : TopTint, DroneVel, FMath::Clamp(Len * (Limb >= 2 ? 0.16f : 0.13f), 5.0f, 15.0f));
	// Hit reaction: stagger, flinch away from the hit.
	StaggerTimer = 0.7f;
	const FVector Push = DroneVel.GetSafeNormal2D();
	AddActorWorldOffset(Push * 20.0f);
	const bool bBothLegs = (LimbMask & 12) == 12;
	UE_LOG(LogTemp, Log, TEXT("FPV war: limb cut %s at bone %s (limb %d, %d/3%s)"), *GetName(), *Bone.ToString(), Limb, LimbsLost, bBothLegs ? TEXT(", both legs") : TEXT(""));
	(void)Point;
	return LimbsLost >= 3 || bBothLegs;
}

void AFpvWarAgent::SpawnLimbChunk(const FVector& From, const FVector& To, const FLinearColor& Color, const FVector& DroneVel, float Thick)
{
	if (!KitCylinder || !GetWorld())
	{
		return;
	}
	SetPhysicsCollision(true);
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetStaticMesh(KitCylinder);
	C->SetMobility(EComponentMobility::Movable);
	C->SetCastShadow(true);
	C->SetCanEverAffectNavigation(false);
	C->SetGenerateOverlapEvents(false);
	if (KitLit)
	{
		UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(KitLit, C);
		Mid->SetVectorParameterValue(TEXT("Color"), Color);
		C->SetMaterial(0, Mid);
	}
	C->SetCollisionObjectType(ECC_PhysicsBody);
	C->SetCollisionResponseToAllChannels(ECR_Ignore);
	C->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
	C->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
	C->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
	const FVector Axis = (To - From).GetSafeNormal();
	C->SetWorldLocationAndRotation((From + To) * 0.5f, FRotationMatrix::MakeFromZ(Axis.IsNearlyZero() ? FVector::UpVector : Axis).ToQuat());
	C->SetWorldScale3D(FVector(Thick / 100.0f, Thick / 100.0f, FVector::Dist(From, To) / 100.0f));
	C->RegisterComponent();
	C->SetSimulatePhysics(true);
	C->SetMassOverrideInKg(NAME_None, 4.0f, true);
	C->AddImpulse(DroneVel * 0.3f + FVector(0.0f, 0.0f, 220.0f), NAME_None, true);
	C->AddAngularImpulseInDegrees(FVector(FMath::FRandRange(-1.0f, 1.0f), FMath::FRandRange(-1.0f, 1.0f), FMath::FRandRange(-1.0f, 1.0f)) * 900.0f, NAME_None, true);
	LimbChunks.Add(C);
}

void AFpvWarAgent::ApplyLimp(float Dt, float SpeedCms)
{
	StaggerTimer = FMath::Max(0.0f, StaggerTimer - Dt);
	FRotator Add = FRotator::ZeroRotator;
	FVector Off = FVector::ZeroVector;
	if ((LimbMask & 12) != 0)
	{
		// One leg: a hard, uneven hop-limp that follows the (slowed) walk.
		LimpPhase = FMath::Fmod(LimpPhase + (1.5f + SpeedCms / 25.0f) * Dt, 2.0f * PI);
		const float S = FMath::Sin(LimpPhase);
		Add.Roll += ((LimbMask & 4) != 0 ? -1.0f : 1.0f) * (5.0f + 6.0f * FMath::Max(0.0f, S));
		Off.Z -= 8.0f * FMath::Max(0.0f, S);
	}
	if (StaggerTimer > 0.0f)
	{
		const float K = StaggerTimer / 0.7f;
		Add.Pitch += 16.0f * K * FMath::Sin(K * PI);
		Add.Roll += 7.0f * K * FMath::Sin(StaggerTimer * 30.0f);
	}
	const FQuat Q = Add.Quaternion() * LimbBaseRel.GetRotation();
	Skel->SetRelativeTransform(FTransform(Q, LimbBaseRel.GetLocation() + Off, LimbBaseRel.GetScale3D()));
}

void AFpvWarAgent::SetPhysicsCollision(bool bOn)
{
	if (bOn)
	{
		TInlineComponentArray<UPrimitiveComponent*> Prims(this);
		for (UPrimitiveComponent* Pc : Prims)
		{
			if (Pc && Pc != Skel && !LimbChunks.Contains(Pc) && Pc->BodyInstance.GetCollisionEnabled(false) != ECollisionEnabled::NoCollision)
			{
				Pc->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
		}
	}
	if (GetActorEnableCollision() != bOn)
	{
		SetActorEnableCollision(bOn);
	}
}

void AFpvWarAgent::ClearLimbs()
{
	for (UStaticMeshComponent* C : LimbChunks)
	{
		if (C)
		{
			C->DestroyComponent();
		}
	}
	LimbChunks.Reset();
	if (Skel)
	{
		for (const FName& B : SeveredLimbBones)
		{
			if (Skel->GetBoneIndex(B) != INDEX_NONE)
			{
				Skel->UnHideBoneByName(B);
			}
		}
		if (bLimbBase && !bRagdoll)
		{
			Skel->SetRelativeTransform(LimbBaseRel);
		}
	}
	SeveredLimbBones.Reset();
	LimbMask = 0;
	LimbsLost = 0;
	StaggerTimer = 0.0f;
	LimpPhase = 0.0f;
	bLimbBase = false;
}

bool AFpvWarAgent::IsRagdollSimulating() const
{
	if (!bRagdoll || !Skel || Skel->Bodies.Num() == 0)
	{
		return false;
	}
	for (const FBodyInstance* B : Skel->Bodies)
	{
		if (B && B->IsInstanceSimulatingPhysics())
		{
			return true;
		}
	}
	return false;
}

bool AFpvWarDirector::LimbHit(AFpvWarAgent* A, const FVector& Point, FName Bone, bool bCivilian)
{
	AFpvDronePawn* P = Pawn.Get();
	if (!A || !P || A->GetKind() != EFpvWarKind::Person || Bone == NAME_None || A->LimbOf(Bone) < 0)
	{
		return false;
	}
	const FVector V = P->GetVelocityCms();
	const int32 Limb = A->LimbOf(Bone);
	const bool bLethal = A->SeverLimb(Bone, Point, V);
	FireFx(Point, EFpvWarFxStyle::Cut);
	RecentSounds.Add(FpvSynth::Play(this, { FpvSynth::Noise(0.0f, 0.09f, 0.35f, 28.0f, 0.15f), FpvSynth::Sweep(420.0f, 140.0f, 0.0f, 0.12f, 0.18f, 18.0f) }, 0.7f));
	if (bLethal)
	{
		return false;   // third sever / both legs: the kill path ragdolls it
	}
	A->bFleeing = true;
	A->PanicTimer = 3.0f;
	if (!bCivilian)
	{
		Score += LimbScore;
		AddPopup(FString::Printf(TEXT("LIMB HIT %d/3  +%d"), A->GetLimbsLost(), LimbScore), FLinearColor(1.0f, 0.55f, 0.2f, 1.0f), 1.3f, 1.4f);
		// The blade cuts straight through: no collision response, the quad keeps its line and most of its speed, and
		// the rest of this limb is ignored until the quad is through it (no second cut, no bounce).
		P->BladePassThrough(LimbCutSpeedKeep);
		PassAgent = A;
		PassLimb = Limb;
		PassTimer = 0.5f;
	}
	return true;
}

void AFpvWarDirector::ResolveBladeHit(AFpvWarAgent* A, const FVector& Point, FName Bone, bool bTip)
{
	if (State == EFpvWarState::Ready)
	{
		State = EFpvWarState::Hunting;
	}
	if (LimbHit(A, Point, Bone, false))
	{
		return;
	}
	OnKill(A, Point, bTip, false, Bone);
}

FVector AFpvWarAgent::GetBonePoint(FName Bone) const
{
	return Skel && Bone != NAME_None ? Skel->GetBoneLocation(Bone) : GetBodyCenter();
}

bool AFpvWarDirector::GetTargetLimbPoint(int32 Limb, FVector& Out) const
{
	const AFpvWarAgent* T = Target.Get();
	if (!T || T->GetKind() != EFpvWarKind::Person || !T->HasPhysicsBodies())
	{
		return false;
	}
	const FName B = T->FindBodyBone(Limb);
	if (B == NAME_None)
	{
		return false;
	}
	Out = T->GetBonePoint(B);
	return true;
}

bool AFpvWarDirector::IsDetonatorLive() const
{
	const AFpvDronePawn* P = Pawn.Get();
	return P && !bPendingBuild && State == EFpvWarState::Hunting && HuntSeconds >= DetonateSafety && InvulnTimer <= 0.0f
		&& !P->IsSimFrozen() && (P->IsArmed() || P->HasDemoBlade());
}

void AFpvWarDirector::PlaceDriver(AFpvWarAgent* A)
{
	const AFpvWarAgent* Car = A ? A->Vehicle.Get() : nullptr;
	if (!Car)
	{
		return;
	}
	// Driver's seat (left, or right on left-hand-traffic maps), head just under the roof; the legs are inside the body.
	const FTransform Xf = Car->GetActorTransform();
	const float SeatY = Roads.bLeftHand ? 40.0f : -40.0f;
	const FVector Loc = Xf.TransformPosition(FVector(8.0f, SeatY, 124.0f - A->GetHeight()));
	A->SetActorLocationAndRotation(Loc, Car->GetActorRotation());
	A->Heading = static_cast<float>(Car->GetActorRotation().Yaw);
}

bool AFpvWarDirector::SpawnDriverTarget(const FVector& From, float MinR, float MaxR)
{
	AFpvWarAgent* Car = TakeAgent(EFpvWarKind::Car);
	if (!Car)
	{
		return false;
	}
	if (!PlaceOnRoad(Car, From, MinR, MaxR, MinR * 0.85f) && !PlaceOnRoad(Car, From, MinR * 0.5f, MaxR * 1.5f, MinR * 0.5f))
	{
		ReleaseAgent(Car);
		return false;
	}
	AFpvWarAgent* A = TakeAgent(EFpvWarKind::Person);
	if (!A)
	{
		ReleaseAgent(Car);
		return false;
	}
	InitAgentCommon(A, Car->GetActorLocation(), static_cast<float>(Car->GetActorRotation().Yaw), FVector::UpVector);
	A->Vehicle = Car;
	A->Speed = 0.0f;
	A->Cruise = 0.0f;
	A->bTarget = true;
	A->SetTargetLook(true, bAnime);
	Car->bHost = true;
	Car->Driver = A;
	Car->SetHostGlass(true);
	Car->Cruise = Rng.FRandRange(450.0f, 700.0f);
	Car->Speed = FMath::Min(Car->Speed, Car->Cruise);
	PlaceDriver(A);
	Target = A;
	ZoneCenter = A->GetActorLocation();
	if (Beacon)
	{
		Beacon->SetShown(true);
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: target %s seated in a car at %s"), *GetTargetLabel(), *Car->GetActorLocation().ToCompactString());
	return true;
}

void AFpvWarDirector::PlayBlastCue()
{
	using namespace FpvSynth;
	RecentSounds.Add(Play(this, {
		Noise(0.0f, 1.9f, 1.0f, 2.0f, 0.05f),
		Noise(0.0f, 0.35f, 0.9f, 10.0f, 1.0f),
		Sweep(70.0f, 22.0f, 0.0f, 1.5f, 1.0f, 2.2f),
		Sweep(150.0f, 40.0f, 0.0f, 0.5f, 0.6f, 5.0f)
	}, 1.0f));
}

void AFpvWarDirector::StartBlastCam(const FVector& At, const FVector& Dir)
{
	AFpvDronePawn* P = Pawn.Get();
	UWorld* World = GetWorld();
	APlayerController* PC = P ? Cast<APlayerController>(P->GetController()) : nullptr;
	if (!PC || !World)
	{
		return;
	}
	// Pull back behind and above the blast (the quad is gone), clear of walls.
	FVector Back = -Dir.GetSafeNormal2D();
	if (Back.IsNearlyZero())
	{
		Back = -P->GetActorForwardVector().GetSafeNormal2D();
	}
	if (Back.IsNearlyZero())
	{
		Back = FVector(-1.0f, 0.0f, 0.0f);
	}
	const FVector Side = FVector::CrossProduct(Back, FVector::UpVector);
	const FVector From = At + FVector(0.0f, 0.0f, 80.0f);
	FVector Want = At + Back * 1500.0f + Side * 450.0f + FVector(0.0f, 0.0f, 650.0f);
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvBlastCam), false, P);
	FHitResult H;
	if (World->SweepSingleByChannel(H, From, Want, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(30.0f), Q))
	{
		Want = From + (Want - From).GetSafeNormal() * FMath::Max(150.0f, H.Distance - 40.0f);
	}
	if (!BlastCam.IsValid())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		BlastCam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), Want, FRotator::ZeroRotator, Params);
		if (BlastCam.IsValid())
		{
			BlastCam->GetCameraComponent()->SetFieldOfView(80.0f);
			BlastCam->GetCameraComponent()->bConstrainAspectRatio = false;
		}
	}
	ACameraActor* Cam = BlastCam.Get();
	if (!Cam)
	{
		return;
	}
	BlastCamRot = (At - Want).Rotation();
	Cam->SetActorLocationAndRotation(Want, BlastCamRot);
	PC->SetViewTarget(Cam);
	bBlastCam = true;
	BlastCamAge = 0.0f;
	if (PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager->StartCameraFade(0.85f, 0.0f, 0.7f, FLinearColor(1.0f, 0.78f, 0.5f), false, false);
	}
}

void AFpvWarDirector::EndBlastCam()
{
	if (!bBlastCam)
	{
		return;
	}
	bBlastCam = false;
	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return;
	}
	P->SetDetonated(false);
	if (APlayerController* PC = Cast<APlayerController>(P->GetController()))
	{
		if (PC->GetViewTarget() == BlastCam.Get())
		{
			PC->SetViewTarget(P);
		}
	}
}

void AFpvWarDirector::Detonate(const FVector& At)
{
	AFpvDronePawn* P = Pawn.Get();
	UWorld* World = GetWorld();
	if (!P || !World)
	{
		return;
	}
	const FVector Vel = P->GetVelocityCms();
	if (State == EFpvWarState::Ready)
	{
		State = EFpvWarState::Hunting;
	}
	FireFx(At, EFpvWarFxStyle::Explosion);
	PlayBlastCue();
	KillFlash = 1.0f;
	P->AddCameraKick(1.0f);
	P->SetSimFrozen(true);
	P->SetDetonated(true);
	StartBlastCam(At, Vel);

	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarBlast), false, P);
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	AFpvWarAgent* KilledTarget = nullptr;
	AFpvWarAgent* FirstCiv = nullptr;
	int32 CivDead = 0, CivHurt = 0, VehDead = 0, PeopleDown = 0, FxLeft = 3;
	TArray<TWeakObjectPtr<AFpvWarAgent>> Snapshot = Active;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Snapshot)
	{
		AFpvWarAgent* A = W.Get();
		if (!A || !A->bActive || A->bWreck)
		{
			continue;
		}
		const bool bPerson = A->GetKind() == EFpvWarKind::Person;
		float D = FMath::Max(0.0f, bPerson ? static_cast<float>(FVector::Dist(A->GetBodyCenter(), At)) - 25.0f : A->DistanceTo(At));
		if (D > BlastInjureCm)
		{
			continue;
		}
		// Walls / floors in between soak up most of it (people on other floors, behind buildings).
		FHitResult Wall;
		if (D > 300.0f && World->LineTraceSingleByChannel(Wall, At, A->GetBodyCenter(), ECC_WorldStatic, Q))
		{
			D *= 2.0f;
		}
		if (D > BlastInjureCm)
		{
			continue;
		}
		const bool bLethal = D <= BlastLethalCm;
		if (bPerson)
		{
			if (!bLethal && A->bTarget)
			{
				continue;   // the target only dies inside the lethal radius
			}
			A->bWreck = true;
			A->bFleeing = false;
			A->Speed = 0.0f;
			A->WreckAge = 0.0f;
			A->SetWrecked(bLethal && D < BlastLethalCm * 0.4f);
			// Thrown out from the blast (velocity change at the centre, linear falloff).
			A->BlastRagdoll(At, BlastInjureCm + 200.0f, bLethal ? 2600.0f : 1200.0f);
			++PeopleDown;
			if (A->bTarget)
			{
				KilledTarget = A;
			}
			else if (bLethal)
			{
				++CivDead;
				FirstCiv = FirstCiv ? FirstCiv : A;
			}
			else
			{
				++CivHurt;
				A->bInjured = true;
			}
		}
		else if (bLethal)
		{
			A->bWreck = true;
			A->bFleeing = false;
			A->Speed = 0.0f;
			A->WreckAge = 0.0f;
			A->SetWrecked(true);
			if (A->bHost)
			{
				A->BreakGlass();
			}
			++VehDead;
			if (FxLeft > 0 && FVector::Dist(A->GetBodyCenter(), At) > 250.0f)
			{
				--FxLeft;
				FireFx(A->GetBodyCenter(), EFpvWarFxStyle::Explosion);
			}
			if (A->bTarget)
			{
				KilledTarget = A;
			}
			else if (!A->bHost)
			{
				++CivDead;   // occupied civilian vehicle
				FirstCiv = FirstCiv ? FirstCiv : A;
			}
		}
	}
	if (CivHurt > 0)
	{
		Injured += CivHurt;
		const int32 Pen = CivHurt * InjuryPenalty;
		Score = FMath::Max(0, Score - Pen);
		AddPopup(FString::Printf(TEXT("%d CIVILIAN%s INJURED   -%d"), CivHurt, CivHurt > 1 ? TEXT("S") : TEXT(""), Pen), FLinearColor(1.0f, 0.6f, 0.15f, 1.0f), 1.4f, 2.2f);
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: DETONATION at %s (%.0f km/h): target %s, %d civilians killed, %d injured, %d vehicles destroyed, %d people down (radii %.0f / %.0f m)"),
		*At.ToCompactString(), Vel.Size() * 0.036f, KilledTarget ? TEXT("KILLED") : TEXT("missed"), CivDead, CivHurt, VehDead, PeopleDown,
		BlastLethalCm / 100.0f, BlastInjureCm / 100.0f);
	if (CivDead > 0)
	{
		EndContract(EFpvWarEnd::Collateral, FirstCiv, FirstCiv->GetBodyCenter());
		return;
	}
	if (KilledTarget)
	{
		OnKill(KilledTarget, KilledTarget->GetBodyCenter(), false, true);
		return;
	}
	EndContract(EFpvWarEnd::Detonated, nullptr, At);
}

bool AFpvWarDirector::FindRelaunchPoint(const FVector& TargetLoc, const FVector& FromDir, FVector& OutLoc, float& OutYaw) const
{
	UWorld* World = GetWorld();
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarRelaunch), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	FRandomStream Local(static_cast<int32>(TargetLoc.X * 7.0 + TargetLoc.Y * 13.0) ^ Kills);
	bool bFound = false;
	float BestCost = 1.0e12f;
	FVector Best = TargetLoc + FromDir * 7000.0f + FVector(0.0f, 0.0f, 4500.0f);
	for (int32 i = 0; World && i < 18; ++i)
	{
		const float Off = i == 0 ? 0.0f : Local.FRandRange(-75.0f, 75.0f);
		const FVector Dir = FromDir.RotateAngleAxis(Off, FVector::UpVector);
		const float Dist = Local.FRandRange(7000.0f, 11500.0f);
		const FVector Probe = TargetLoc + Dir * Dist;
		FHitResult Top;
		if (!TopSurface(Probe, Top))
		{
			continue;
		}
		const float TopZ = static_cast<float>(Top.ImpactPoint.Z);
		const float Z = FMath::Max(static_cast<float>(TargetLoc.Z) + 2600.0f, TopZ + 1400.0f);
		if (Z - TargetLoc.Z > 9000.0f)
		{
			continue;
		}
		const FVector Cand(Probe.X, Probe.Y, Z);
		if (World->OverlapBlockingTestByChannel(Cand, FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(450.0f), Q))
		{
			continue;
		}
		FHitResult Los;
		const bool bLos = !World->LineTraceSingleByChannel(Los, Cand, TargetLoc + FVector(0.0f, 0.0f, 150.0f), ECC_WorldStatic, Q);
		const float Cost = static_cast<float>(Z - TargetLoc.Z) + (bLos ? 0.0f : 3500.0f) + FMath::Abs(Off) * 4.0f;
		if (Cost < BestCost)
		{
			BestCost = Cost;
			Best = Cand;
			bFound = true;
		}
	}
	OutLoc = Best;
	OutYaw = static_cast<float>((TargetLoc - Best).Rotation().Yaw);
	return bFound;
}

void AFpvWarDirector::EndContract(EFpvWarEnd Cause, AFpvWarAgent* Agent, const FVector& Point)
{
	AFpvDronePawn* P = Pawn.Get();
	State = EFpvWarState::Over;
	EndCause = Cause;
	TimeLeft = FMath::Max(TimeLeft, 0.0f);
	bNewBest = Score > BestScore && Score > 0;
	if (bNewBest)
	{
		BestScore = Score;
	}
	const bool bMoreKills = Kills > BestKillsSaved;
	const bool bBetterStreak = BestStreak > BestStreakSaved;
	BestKillsSaved = FMath::Max(BestKillsSaved, Kills);
	BestStreakSaved = FMath::Max(BestStreakSaved, BestStreak);
	if (GConfig && !MapName.IsEmpty() && (bNewBest || bMoreKills || bBetterStreak) && !AFpvDemoCapture::IsRequested())
	{
		GConfig->SetInt(FpvWarIniSection, *WarIniKey(MapName, TEXT("BestScore")), BestScore, GGameUserSettingsIni);
		GConfig->SetInt(FpvWarIniSection, *WarIniKey(MapName, TEXT("BestKills")), BestKillsSaved, GGameUserSettingsIni);
		GConfig->SetInt(FpvWarIniSection, *WarIniKey(MapName, TEXT("BestStreak")), BestStreakSaved, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	switch (Cause)
	{
	case EFpvWarEnd::Collateral:
		if (Agent && !Agent->bWreck && P && P->IsBladeDeployed() && LimbHit(Agent, Point, LastContactBone, true))
		{
			// A civilian lost a limb: alive and fleeing, still collateral.
		}
		else if (Agent)
		{
			const bool bWasDown = Agent->bWreck;
			Agent->bWreck = true;
			Agent->Speed = 0.0f;
			Agent->WreckAge = 0.0f;
			Agent->SetWrecked(false);
			if (!bWasDown && P && Agent->GetKind() == EFpvWarKind::Person && !Agent->IsRagdoll())
			{
				Agent->SliceAndRagdoll(NAME_None, Point, P->GetVelocityCms() * (P->IsBladeDeployed() ? 1.0f : 0.4f));
			}
		}
		FireFx(Point, EFpvWarFxStyle::Collateral);
		FailFlash = 1.0f;
		break;
	case EFpvWarEnd::Detonated:
		FailFlash = 0.3f;
		break;
	case EFpvWarEnd::NoBlade:
		FireFx(Point, EFpvWarFxStyle::Thud);
		FailFlash = 0.75f;
		break;
	case EFpvWarEnd::Crashed:
		FireFx(Point, EFpvWarFxStyle::Thud);
		FailFlash = 0.5f;
		break;
	default:
		break;
	}
	if (P)
	{
		P->SetSimFrozen(true);
		if (Cause != EFpvWarEnd::TimeExpired)
		{
			P->AddCameraKick(0.75f);
		}
	}
	Popups.Reset();
	PlayFailCue(Cause);
	static const TCHAR* Names[] = { TEXT("none"), TEXT("collateral"), TEXT("blade not deployed"), TEXT("crashed"), TEXT("time expired"), TEXT("detonated, no target in the blast") };
	UE_LOG(LogTemp, Log, TEXT("FPV war: contract over (%s) score %d, %d kills, best chain %d%s"),
		Names[static_cast<int32>(Cause)], Score, Kills, BestStreak, bNewBest ? TEXT(", NEW BEST") : TEXT(""));
}

// ---- per frame ------------------------------------------------------------------------------

EFpvWarContact AFpvWarDirector::ClassifyPoint(const FVector& P, bool bBlade, AFpvWarAgent** OutAgent) const
{
	AFpvWarAgent* HitTarget = nullptr;
	AFpvWarAgent* HitCar = nullptr;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		AFpvWarAgent* A = W.Get();
		if (!A || !A->bActive || A->bWreck)
		{
			continue;
		}
		const bool bPerson = A->GetKind() == EFpvWarKind::Person;
		// People with live physics-asset bodies: the drone sphere against the bodies; else the body volume.
		const bool bTouch = (bPerson && A->HasPhysicsBodies()) ? A->OverlapBodies(P, DroneRadius) : A->ContactDistance(P) <= DroneRadius;
		if (!bTouch)
		{
			continue;
		}
		if (!A->bTarget && !A->bHost)
		{
			// Zero tolerance: touching a civilian always wins.
			if (OutAgent)
			{
				*OutAgent = A;
			}
			return EFpvWarContact::Collateral;
		}
		(bPerson ? HitTarget : HitCar) = A;
	}
	if (HitTarget)
	{
		if (OutAgent)
		{
			*OutAgent = HitTarget;
		}
		return bBlade ? EFpvWarContact::Kill : EFpvWarContact::NoBlade;
	}
	if (HitCar)
	{
		if (OutAgent)
		{
			*OutAgent = HitCar;
		}
		return EFpvWarContact::Bounce;
	}
	return EFpvWarContact::None;
}

EFpvWarContact AFpvWarDirector::CheckContact(AFpvWarAgent*& OutAgent, FVector& OutPoint, bool& bOutBladeTip, FName* OutBone) const
{
	OutAgent = nullptr;
	bOutBladeTip = false;
	if (OutBone)
	{
		*OutBone = NAME_None;
	}
	const AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return EFpvWarContact::None;
	}
	const FVector Now = P->GetActorLocation();
	const FVector Prev = bHavePrev ? PrevLocation : Now;
	const float Travel = static_cast<float>(FVector::Dist(Prev, Now));
	if (Travel > 3000.0f)
	{
		// Teleport (reset / re-launch), not flight.
		return EFpvWarContact::None;
	}
	// Agents close enough to matter this frame.
	TArray<AFpvWarAgent*, TInlineAllocator<16>> Near;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		AFpvWarAgent* A = W.Get();
		if (A && A->bActive && !A->bWreck && FVector::Dist(A->GetBodyCenter(), Now) < Travel + A->GetRadius() + 400.0f)
		{
			Near.Add(A);
		}
	}
	if (Near.Num() == 0)
	{
		return EFpvWarContact::None;
	}
	const bool bBlade = P->IsBladeDeployed();
	FVector Base, Tip;
	P->GetBladeSegment(Base, Tip);
	const FVector TipPrev = Prev + (Tip - Now);
	const float BladeLen = static_cast<float>(FVector::Dist(Base, Tip));
	const int32 Steps = FMath::Clamp(FMath::CeilToInt(Travel / 12.0f), 1, 64);

	AFpvWarAgent* Civ = nullptr;
	AFpvWarAgent* Tgt = nullptr;
	AFpvWarAgent* Car = nullptr;
	FVector CivPt = Now, TgtPt = Now, CarPt = Now;
	FName TgtBone = NAME_None;
	FName CivBone = NAME_None;
	bool bTgtTip = false;
	for (AFpvWarAgent* A : Near)
	{
		bool bHit = false;
		bool bTip = false;
		FVector Pt = Now;
		FName Bone = NAME_None;
		if (A->GetKind() == EFpvWarKind::Person && A->HasPhysicsBodies())
		{
			// Real contact: the blade (its edge now, and its tip's path this frame) and the quad's swept body sphere
			// against the person's physics-asset bodies. No proximity radius. A limb just cut is passed through.
			const int32 Ign = (PassTimer > 0.0f && PassAgent.Get() == A) ? PassLimb : -1;
			FHitResult H;
			if (bBlade && A->SweepBodies(Base, Tip, 1.5f, H, Bone, Ign))
			{
				bHit = true;
				Pt = H.ImpactPoint.IsNearlyZero() ? H.Location : H.ImpactPoint;
				bTip = FVector::Dist(Pt, Base) > 0.6f * BladeLen;
			}
			else if (bBlade && A->SweepBodies(TipPrev, Tip, 1.5f, H, Bone, Ign))
			{
				bHit = true;
				Pt = H.ImpactPoint.IsNearlyZero() ? H.Location : H.ImpactPoint;
				bTip = true;
			}
			else if (A->SweepBodies(Prev, Now, DroneRadius, H, Bone, Ign))
			{
				bHit = true;
				Pt = H.ImpactPoint.IsNearlyZero() ? H.Location : H.ImpactPoint;
			}
		}
		else
		{
			// Vehicles (and people without a physics asset / far LOD): the body volume, blade samples + swept sphere.
			if (bBlade)
			{
				for (int32 k = 6; k >= 0 && !bHit; --k)
				{
					const FVector X = FMath::Lerp(Base, Tip, k / 6.0f);
					if (A->ContactDistance(X) <= 3.0f)
					{
						bHit = true;
						Pt = X;
						bTip = k >= 4;
					}
				}
			}
			for (int32 s = 1; s <= Steps && !bHit; ++s)
			{
				const FVector X = FMath::Lerp(Prev, Now, static_cast<float>(s) / Steps);
				if (A->ContactDistance(X) <= DroneRadius)
				{
					bHit = true;
					Pt = X;
				}
			}
		}
		if (!bHit)
		{
			continue;
		}
		if (!A->bTarget && !A->bHost)
		{
			if (!Civ)
			{
				Civ = A;
				CivPt = Pt;
				CivBone = bBlade ? Bone : NAME_None;
			}
		}
		else if (A->GetKind() == EFpvWarKind::Person)
		{
			Tgt = A;
			TgtPt = Pt;
			TgtBone = Bone;
			bTgtTip = bTip;
		}
		else
		{
			Car = A;
			CarPt = Pt;
		}
	}
	if (Civ)
	{
		// Zero tolerance: touching a civilian always wins.
		OutAgent = Civ;
		OutPoint = CivPt;
		if (OutBone)
		{
			*OutBone = CivBone;
		}
		return EFpvWarContact::Collateral;
	}
	if (Tgt)
	{
		OutAgent = Tgt;
		OutPoint = TgtPt;
		bOutBladeTip = bTgtTip;
		if (OutBone)
		{
			*OutBone = TgtBone;
		}
		if (!bBlade)
		{
			return EFpvWarContact::NoBlade;
		}
		return P->GetVelocityCms().Size() >= MinBladeCms ? EFpvWarContact::Kill : EFpvWarContact::TooSlow;
	}
	if (Car)
	{
		// Blades do nothing to a car: the quad just hits it.
		OutAgent = Car;
		OutPoint = CarPt;
		return EFpvWarContact::Bounce;
	}
	return EFpvWarContact::None;
}

void AFpvWarDirector::SteerAgent(AFpvWarAgent* A, const FVector& DroneLoc)
{
	const bool bPerson = A->GetKind() == EFpvWarKind::Person;
	const FVector Loc = A->GetActorLocation();
	const float Look = bPerson ? FMath::Max(260.0f, A->Speed * 1.4f) : FMath::Max(1000.0f, A->Speed * 1.6f);
	float Desired = A->DesiredHeading;

	if (!A->bTarget && FVector::Dist2D(Loc, ZoneCenter) > 19000.0f)
	{
		// Leash: drift back toward the area of the hunt.
		Desired = static_cast<float>((ZoneCenter - Loc).Rotation().Yaw) + Rng.FRandRange(-30.0f, 30.0f);
	}
	else if (A->bFleeing)
	{
		const float Away = static_cast<float>((Loc - DroneLoc).Rotation().Yaw);
		Desired = A->Heading + FMath::FindDeltaAngleDegrees(A->Heading, Away) * 0.55f;
	}
	else if (!A->bTarget && bPerson && FVector::Dist(Loc, DroneLoc) < 1500.0f)
	{
		// Pedestrians scatter from a drone buzzing them.
		const float Away = static_cast<float>((Loc - DroneLoc).Rotation().Yaw);
		Desired = A->Heading + FMath::FindDeltaAngleDegrees(A->Heading, Away) * 0.5f;
	}
	A->WanderTimer -= 0.25f;
	if (A->WanderTimer <= 0.0f)
	{
		A->WanderTimer = Rng.FRandRange(3.0f, 8.0f);
		Desired += bPerson ? Rng.FRandRange(-40.0f, 40.0f) : Rng.FRandRange(-12.0f, 12.0f);
	}

	if (!ProbeClear(A, Desired, Look))
	{
		static const float Offsets[] = { 35.0f, 70.0f, 110.0f, 150.0f };
		const float Sign = Rng.FRand() < 0.5f ? -1.0f : 1.0f;
		bool bFound = false;
		for (float O : Offsets)
		{
			for (int32 s = 0; s < 2 && !bFound; ++s)
			{
				const float Yaw = Desired + O * (s == 0 ? Sign : -Sign);
				if (ProbeClear(A, Yaw, O > 100.0f ? Look * 0.6f : Look))
				{
					Desired = Yaw;
					bFound = true;
				}
			}
			if (bFound)
			{
				break;
			}
		}
		++DbgDetours;
		if (!bFound)
		{
			++DbgReversals;
			Desired += 180.0f;
			A->Speed *= 0.25f;
			A->StuckTime += 0.25f;
		}
	}
	A->DesiredHeading = FRotator::NormalizeAxis(Desired);
}

void AFpvWarDirector::UpdateAgent(AFpvWarAgent* A, float Dt, const FVector& DroneLoc, bool bAnimate)
{
	if (A->bWreck)
	{
		A->WreckAge += Dt;
		A->AnimateWreck(Dt);
		return;
	}
	if (A->bIndoor)
	{
		UpdateIndoorAgent(A, Dt, DroneLoc, bAnimate);
		return;
	}
	if (A->bOnRoad)
	{
		UpdateRoadAgent(A, Dt, DroneLoc, bAnimate);
		return;
	}
	const bool bPerson = A->GetKind() == EFpvWarKind::Person;
	const FVector Loc = A->GetActorLocation();
	const float DroneDist = static_cast<float>(FVector::Dist(Loc, DroneLoc));
	if (A->bTarget)
	{
		A->bFleeing = State == EFpvWarState::Hunting && DroneDist < (bPerson ? 3200.0f : 4800.0f);
	}

	A->ProbeTimer -= Dt;
	if (A->ProbeTimer <= 0.0f)
	{
		A->ProbeTimer = (bPerson && !A->bFleeing && !A->bTarget) ? 0.32f + Rng.FRand() * 0.1f : 0.22f + Rng.FRand() * 0.08f;
		SteerAgent(A, DroneLoc);
	}

	// Turn toward the steering heading.
	float Turn = bPerson ? 260.0f : (A->GetKind() == EFpvWarKind::Car ? 58.0f : 46.0f);
	if (A->bFleeing)
	{
		Turn *= 1.5f;
	}
	float Goal = A->DesiredHeading;
	if (A->bFleeing && !bPerson)
	{
		// Evasive weave.
		A->WeavePhase += Dt * 1.6f;
		Goal += FMath::Sin(A->WeavePhase) * 14.0f;
	}
	const float Delta = FMath::FindDeltaAngleDegrees(A->Heading, Goal);
	A->Heading = FRotator::NormalizeAxis(A->Heading + FMath::Clamp(Delta, -Turn * Dt, Turn * Dt));

	// Speed.
	float Want = A->Cruise;
	if (A->bTarget)
	{
		Want *= 1.0f + 0.5f * Difficulty();
		if (A->bFleeing)
		{
			Want = bPerson ? FMath::Min(Want * 2.6f, 640.0f) : FMath::Min(Want * 1.6f, 2300.0f);
		}
	}
	else if (bPerson && DroneDist < 1500.0f)
	{
		Want = FMath::Max(Want, 320.0f);
	}
	const FVector Fwd = FRotator(0.0f, A->Heading, 0.0f).Vector();
	if (!bPerson)
	{
		Want *= FMath::Lerp(1.0f, 0.4f, FMath::Clamp(FMath::Abs(Delta) / 60.0f, 0.0f, 1.0f));
		// Keep a gap to whoever is in the lane ahead.
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
		{
			const AFpvWarAgent* O = W.Get();
			if (!O || O == A || !O->bActive)
			{
				continue;
			}
			const FVector D = O->GetActorLocation() - Loc;
			const float Along = static_cast<float>(FVector::DotProduct(D, Fwd));
			if (Along <= 0.0f || Along > 1400.0f)
			{
				continue;
			}
			const float Lateral = static_cast<float>((D - Fwd * Along).Size2D());
			if (Lateral < (O->GetKind() == EFpvWarKind::Person ? 170.0f : 250.0f))
			{
				Want = FMath::Min(Want, FMath::Max(0.0f, Along - 600.0f) * 1.3f);
			}
		}
	}
	if (bPerson)
	{
		Want *= A->GetMoveScale();
	}
	const float Rate = Want < A->Speed ? (bPerson ? 600.0f : 900.0f) : (bPerson ? 300.0f : 420.0f);
	A->Speed = FMath::FInterpConstantTo(A->Speed, Want, Dt, Rate);

	// Move and stay on the ground.
	FVector NewLoc = Loc + Fwd * A->Speed * Dt;
	A->GroundTimer -= Dt;
	if (bPerson && !A->bTarget && A->GroundTimer > 0.0f)
	{
		// Between ground traces: keep the last ground height (people move < 30 cm in 0.1 s).
		NewLoc.Z = A->LastGroundZ;
		A->SetActorLocationAndRotation(NewLoc, FRotator(0.0f, A->Heading, 0.0f));
		if (bAnimate)
		{
			A->Animate(Dt, A->Speed);
		}
		return;
	}
	A->GroundTimer = 0.1f;
	FHitResult G;
	const float MaxStep = FMath::Max(45.0f, A->Speed * Dt * 0.9f + 25.0f);
	const bool bGroundHit = GroundBelow(NewLoc, 160.0f, 500.0f, G);
	if (!bGroundHit) { ++DbgWhy[0]; }
	else if (G.ImpactNormal.Z <= 0.7f) { ++DbgWhy[1]; }
	else if (IsWaterHit(G)) { ++DbgWhy[2]; if (DbgWaterName.IsEmpty() && G.GetComponent()) { DbgWaterName = FString::Printf(TEXT("%s mat %s agentZ-hitZ %.0f"), *G.GetComponent()->GetPathName(), G.GetComponent()->GetMaterial(0) ? *G.GetComponent()->GetMaterial(0)->GetName() : TEXT("-"), A->LastGroundZ - G.ImpactPoint.Z); } }
	else if (static_cast<float>(G.ImpactPoint.Z) - A->LastGroundZ >= MaxStep) { ++DbgWhy[3]; if (DbgWhyName.IsEmpty() && G.GetComponent()) { DbgWhyName = G.GetComponent()->GetPathName(); } }
	else if (A->LastGroundZ - static_cast<float>(G.ImpactPoint.Z) >= MaxStep) { ++DbgWhy[4]; }
	if (bGroundHit && G.ImpactNormal.Z > 0.7f && !IsWaterHit(G) && !IsBuildingHit(G)
		&& FMath::Abs(static_cast<float>(G.ImpactPoint.Z) - A->LastGroundZ) < MaxStep)
	{
		NewLoc.Z = G.ImpactPoint.Z;
		A->LastGroundZ = static_cast<float>(G.ImpactPoint.Z);
		A->GroundNormal = FMath::Lerp(A->GroundNormal, FVector(G.ImpactNormal), FMath::Min(1.0f, Dt * 6.0f)).GetSafeNormal();
		A->StuckTime = FMath::Max(0.0f, A->StuckTime - Dt * 0.5f);
	}
	else
	{
		++DbgGroundRejects;
		NewLoc = Loc;
		A->Speed *= 0.3f;
		A->DesiredHeading = FRotator::NormalizeAxis(A->Heading + (Rng.FRand() < 0.5f ? 140.0f : -140.0f));
		A->ProbeTimer = 0.3f;
		A->StuckTime += Dt;
	}
	FRotator Rot(0.0f, A->Heading, 0.0f);
	if (!bPerson)
	{
		Rot = FRotationMatrix::MakeFromZX(A->GroundNormal, Fwd).Rotator();
	}
	A->SetActorLocationAndRotation(NewLoc, Rot);
	if (bAnimate)
	{
		A->Animate(Dt, A->Speed);
	}
}

void AFpvWarDirector::UpdateAgents(float Dt, bool bLod)
{
	const AFpvDronePawn* P = Pawn.Get();
	const FVector DroneLoc = P ? P->GetActorLocation() : SpawnPoint;
	TArray<TWeakObjectPtr<AFpvWarAgent>> Snapshot = Active;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Snapshot)
	{
		AFpvWarAgent* A = W.Get();
		if (!A || !A->bActive)
		{
			continue;
		}
		if (A->Vehicle.IsValid())
		{
			continue;   // seated: placed after the cars move (below)
		}
		const float Dist = static_cast<float>(FVector::Dist(A->GetActorLocation(), DroneLoc));
		if (A->bIndoor && !A->bTarget)
		{
			// Indoor crowds: hidden from far away (walls hide them anyway), low rate unless the drone is close.
			const bool bHide = bLod && Dist > 22000.0f;
			if (bHide != A->bIndoorHidden)
			{
				A->bIndoorHidden = bHide;
				A->SetActorHiddenInGame(bHide);
			}
			if (bLod && Dist > 9000.0f)
			{
				A->LodAccum += Dt;
				if (A->LodAccum >= 0.2f)
				{
					UpdateAgent(A, A->LodAccum, DroneLoc, false);
					A->LodAccum = 0.0f;
				}
				continue;
			}
			UpdateAgent(A, Dt, DroneLoc, true);
			continue;
		}
		if (bLod && Dist > 7000.0f && !A->bTarget)
		{
			// Mid range: 20 Hz (animated), far: ~8 Hz (no limb animation). Keeps PACKED crowds cheap.
			const float Interval = Dist > 25000.0f ? 0.12f : 0.05f;
			A->LodAccum += Dt;
			if (A->LodAccum < Interval)
			{
				continue;
			}
			UpdateAgent(A, A->LodAccum, DroneLoc, Dist < 15000.0f);
			A->LodAccum = 0.0f;
			continue;
		}
		UpdateAgent(A, Dt, DroneLoc, Dist < 15000.0f);
	}
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Snapshot)
	{
		AFpvWarAgent* A = W.Get();
		if (A && A->bActive && A->Vehicle.IsValid())
		{
			if (A->bWreck)
			{
				A->WreckAge += Dt;
				A->AnimateWreck(Dt);
				continue;
			}
			PlaceDriver(A);
			A->Animate(Dt, 0.0f);
		}
	}
}

void AFpvWarDirector::UpdateBeacon(float Time)
{
	const AFpvWarAgent* T = Target.Get();
	if (!Beacon)
	{
		return;
	}
	if (!T || !T->bActive || T->bWreck)
	{
		Beacon->SetShown(false);
		return;
	}
	const AFpvDronePawn* P = Pawn.Get();
	const float DistM = P ? static_cast<float>(FVector::Dist(P->GetActorLocation(), T->GetActorLocation())) / 100.0f : 100.0f;
	const float Radius = T->GetKind() == EFpvWarKind::Person ? 230.0f : (T->GetKind() == EFpvWarKind::Car ? 420.0f : 480.0f);
	Beacon->SetShown(true);
	// A seated target: ring on the road under its car.
	Beacon->UpdateBeacon(T->Vehicle.IsValid() ? T->Vehicle->GetActorLocation() : T->GetActorLocation(), Radius, T->GetHeight(), DistM, Time, bAnime);
}

void AFpvWarDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Dt = FMath::Min(DeltaSeconds, 0.1f);

	for (int32 i = Popups.Num() - 1; i >= 0; --i)
	{
		Popups[i].Age += Dt;
		if (Popups[i].Age >= Popups[i].Life)
		{
			Popups.RemoveAt(i);
		}
	}
	FailFlash = FMath::Max(0.0f, FailFlash - Dt * 1.3f);
	KillFlash = FMath::Max(0.0f, KillFlash - Dt * 2.2f);
	TooSlowTimer = FMath::Max(0.0f, TooSlowTimer - Dt);
	if (bBlastCam)
	{
		// Blast camera: decaying shake.
		BlastCamAge += Dt;
		if (ACameraActor* Cam = BlastCam.Get())
		{
			const float K = FMath::Square(FMath::Max(0.0f, 1.0f - BlastCamAge / 1.1f));
			const float F = BlastCamAge * 31.0f;
			Cam->SetActorRotation(BlastCamRot + FRotator(K * 3.0f * FMath::PerlinNoise1D(F + 3.1f), K * 3.0f * FMath::PerlinNoise1D(F + 17.7f),
				K * 2.0f * FMath::PerlinNoise1D(F + 41.3f)));
		}
	}

	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return;
	}
	DroneRadius = 15.0f * P->GetModelScale();
	PassTimer = FMath::Max(0.0f, PassTimer - Dt);
	if (bPendingBuild)
	{
		BuildContract();
		return;
	}
	if (CrowdFillPhase != 0)
	{
		StepCrowdFill();
	}
	const float Now = GetWorld() ? static_cast<float>(GetWorld()->GetTimeSeconds()) : 0.0f;
	if (bBench)
	{
		TickBench(Dt);
	}
	if (bRealBuildings)
	{
		IndoorLodTimer -= Dt;
		if (IndoorLodTimer <= 0.0f && CrowdFillPhase == 0)
		{
			IndoorLodTimer = 2.0f;
			RebalanceIndoor();
		}
	}
	// Stream enterable twins in / out around the drone: at most one swap per tick, a few per second.
	if (Dt > 1.0e-4f)
	{
		FpsAvg = FMath::Lerp(FpsAvg, FMath::Min(1.0f / Dt, 240.0f), FMath::Min(1.0f, Dt * 1.5f));
	}
	// Staged twins (collision still being built over frames, nearest first): whatever the quad can reach within
	// ~0.3 s gets its collision right now, every frame.
	if (bRealBuildings && Pawn.IsValid())
	{
		const FVector Pl = Pawn->GetActorLocation();
		AFpvWarBuilding::StageFocus = Pl;
		const float Near = StageNearRadius(Pawn->GetVelocityCms());
		for (int32 i : LiveRecs)
		{
			AFpvWarBuilding* Lb = RealRecs.IsValidIndex(i) ? RealRecs[i].Live.Get() : nullptr;
			if (Lb && Lb->HasDeferred())
			{
				const double Tn0 = FPlatformTime::Seconds();
				Lb->FinishNear(Pl, Near);
				BenchStreamAccum += (FPlatformTime::Seconds() - Tn0) * 1000.0;
			}
		}
	}
	if (bRealBuildings && RealRecs.Num() > 0 && Pawn.IsValid() && !bShotMode)
	{
		StreamTimer -= Dt;
		if (StreamTimer <= 0.0f)
		{
			const FVector V = Pawn->GetVelocityCms();
			const double Ts0 = FPlatformTime::Seconds();
			const int32 Swapped = bBench && FParse::Param(FCommandLine::Get(), TEXT("FpvBenchNoStream")) ? 0 : StreamRealBuildings(Pawn->GetActorLocation(), 1, V);
			BenchStreamAccum += (FPlatformTime::Seconds() - Ts0) * 1000.0;
			BenchSwaps += Swapped;
			StreamTimer = Swapped > 0 ? 0.08f : (V.Size2D() > 1500.0f ? 0.12f : 0.25f);
			if (Swapped == 0)
			{
				const double Tg0 = FPlatformTime::Seconds();
				FlushGraveyard(false);
				BenchStreamAccum += (FPlatformTime::Seconds() - Tg0) * 1000.0;
			}
		}
	}
	if (bShotMode)
	{
		TickShots(Dt);
	}
	LodTimer -= Dt;
	if (LodTimer <= 0.0f)
	{
		LodTimer = 0.5f;
		if (const UFpvDisplaySubsystem* Display = GetWorld() ? GetWorld()->GetSubsystem<UFpvDisplaySubsystem>() : nullptr)
		{
			const bool bNowAnime = Display->GetRenderStyle() == 1;
			if (bNowAnime != bAnime)
			{
				bAnime = bNowAnime;
				for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
				{
					if (AFpvWarAgent* A = W.Get())
					{
						if (!A->bWreck)
						{
							A->SetTargetLook(A->bTarget, bAnime);
						}
					}
				}
			}
		}
	}

	const FVector Loc = P->GetActorLocation();
	if (!bHavePrev)
	{
		PrevLocation = Loc;
		bHavePrev = true;
	}

	{
		const double Ta0 = FPlatformTime::Seconds();
		UpdateAgents(Dt, true);
		BenchAgentAccum += (FPlatformTime::Seconds() - Ta0) * 1000.0;
	}
	if (const AFpvWarAgent* T = Target.Get())
	{
		ZoneCenter = T->GetActorLocation();
	}
	UpdateBeacon(Now);

	RecycleTimer -= Dt;
	if (RecycleTimer <= 0.0f)
	{
		RecycleTimer = 0.5f;
		TArray<TWeakObjectPtr<AFpvWarAgent>> Snapshot = Active;
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Snapshot)
		{
			AFpvWarAgent* A = W.Get();
			if (!A || A->bTarget || A->bHost || (A->bIndoor && !A->bWreck))
			{
				continue;
			}
			const bool bFar = FVector::Dist2D(A->GetActorLocation(), ZoneCenter) > 26000.0f && FVector::Dist2D(A->GetActorLocation(), Loc) > 9000.0f;
			const bool bStuck = !A->bWreck && A->StuckTime > 3.0f && FVector::Dist2D(A->GetActorLocation(), Loc) > 4000.0f;
			const bool bOldWreck = A->bWreck && A->WreckAge > 25.0f && State != EFpvWarState::Over;
			if (bFar || bStuck || bOldWreck)
			{
				ReleaseAgent(A);
				++Recycled;
			}
		}
		if (State != EFpvWarState::Over)
		{
			TrimPopulation();
			SpawnPopulation(false);
		}
	}

	// Physics-asset bodies (precise blade / body contact) only for people near the quad; the target's car windows break
	// when the quad goes in.
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		AFpvWarAgent* A = W.Get();
		if (!A || !A->bActive)
		{
			continue;
		}
		if (A->GetKind() == EFpvWarKind::Person)
		{
			const double D2 = FVector::DistSquared(A->GetActorLocation(), Loc);
			if (!A->bWreck && D2 < FMath::Square(3500.0))
			{
				A->SetContactBodies(true);
			}
			else if (A->bWreck || D2 > FMath::Square(5000.0))
			{
				A->SetContactBodies(false);
			}
		}
		else if (A->bHost && !A->bWreck && !A->IsGlassBroken() && A->DistanceToCabin(Loc) < DroneRadius + 8.0f)
		{
			A->BreakGlass();
			FireFx(Loc, EFpvWarFxStyle::Glass);
			RecentSounds.Add(FpvSynth::Play(this, { FpvSynth::Noise(0.0f, 0.25f, 0.6f, 18.0f, 0.9f), FpvSynth::Tone(3900.0f, 0.0f, 0.12f, 0.12f, 14.0f),
				FpvSynth::Tone(5200.0f, 0.02f, 0.10f, 0.09f, 16.0f) }, 0.55f));
		}
	}
	const bool bDetonateReq = P->ConsumeDetonateRequest();

	// Nearest civilian (HUD caution).
	NearestCivilianM = 1000.0f;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		const AFpvWarAgent* A = W.Get();
		if (A && A->bActive && !A->bTarget && !A->bWreck && FVector::DistSquared(A->GetActorLocation(), Loc) < FMath::Square(3500.0f))
		{
			NearestCivilianM = FMath::Min(NearestCivilianM, FMath::Max(0.0f, A->DistanceTo(Loc)) / 100.0f);
		}
	}

	switch (State)
	{
	case EFpvWarState::Ready:
		if (P->IsArmed() && (P->GetVelocityCms().Size() > 150.0f || FVector::Dist(Loc, SpawnPoint) > 300.0f))
		{
			State = EFpvWarState::Hunting;
			HuntSeconds = 0.0f;
			AddPopup(TEXT("HUNT"), FLinearColor(1.0f, 0.3f, 0.1f, 1.0f), 2.4f, 1.0f);
			PlayPing(false);
		}
		break;
	case EFpvWarState::Hunting:
	{
		RunSeconds += Dt;
		HuntSeconds += Dt;
		TimeLeft -= Dt;
		if (TimeLeft > 0.0f && TimeLeft < 10.0f)
		{
			const int32 Sec = FMath::CeilToInt(TimeLeft);
			if (Sec != LastBeepSecond)
			{
				LastBeepSecond = Sec;
				PlayBeep(Sec <= 3);
			}
		}
		if (TimeLeft <= 0.0f)
		{
			TimeLeft = 0.0f;
			EndContract(EFpvWarEnd::TimeExpired, nullptr, Loc);
			PrevLocation = Loc;
			return;
		}
		if (P->IsCrashed())
		{
			EndContract(EFpvWarEnd::Crashed, nullptr, Loc);
			PrevLocation = Loc;
			return;
		}
		break;
	}
	case EFpvWarState::Strike:
		StrikeTimer -= Dt;
		if (StrikeTimer <= 0.0f)
		{
			Relaunch();
			PrevLocation = P->GetActorLocation();
			return;
		}
		break;
	case EFpvWarState::Over:
		if (APlayerController* PC = Cast<APlayerController>(P->GetController()))
		{
			if (PC->WasInputKeyJustPressed(EKeys::Enter) || PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom))
			{
				P->ResetDrone();
			}
		}
		PrevLocation = Loc;
		return;
	}

	InvulnTimer = FMath::Max(0.0f, InvulnTimer - Dt);
	if (bDetonateReq)
	{
		if (IsDetonatorLive())
		{
			Detonate(Loc);
			PrevLocation = Loc;
			return;
		}
		if (State == EFpvWarState::Hunting || State == EFpvWarState::Ready)
		{
			AddPopup(TEXT("DETONATOR SAFE"), FLinearColor(0.7f, 0.75f, 0.75f, 1.0f), 1.2f, 0.9f);
		}
	}
	const bool bLive = (State == EFpvWarState::Hunting || (State == EFpvWarState::Ready && P->IsArmed())) && !P->IsSimFrozen();
	if (bLive && InvulnTimer <= 0.0f && !bScaleShotMode)
	{
		AFpvWarAgent* Hit = nullptr;
		FVector Point = Loc;
		bool bTip = false;
		FName Bone = NAME_None;
		switch (CheckContact(Hit, Point, bTip, &Bone))
		{
		case EFpvWarContact::Kill:
			ResolveBladeHit(Hit, Point, Bone, bTip);
			break;
		case EFpvWarContact::TooSlow:
			if (TooSlowTimer <= 0.0f)
			{
				TooSlowTimer = 1.0f;
				AddPopup(FString::Printf(TEXT("TOO SLOW TO CUT  (> %.0f km/h)"), MinBladeCms * 0.036f), FLinearColor(1.0f, 0.75f, 0.3f, 1.0f), 1.2f, 1.0f);
			}
			break;
		case EFpvWarContact::Bounce:
			AddPopup(Hit && Hit->bHost ? TEXT("HIT THE CAR: GO IN THROUGH THE WINDOW") : TEXT("VEHICLE: DETONATE ONLY"), FLinearColor(1.0f, 0.6f, 0.15f, 1.0f), 1.4f, 2.0f);
			EndContract(EFpvWarEnd::Crashed, Hit, Point);
			break;
		case EFpvWarContact::NoBlade:
			EndContract(EFpvWarEnd::NoBlade, Hit, Point);
			break;
		case EFpvWarContact::Collateral:
			LastContactBone = Bone;
			EndContract(EFpvWarEnd::Collateral, Hit, Point);
			LastContactBone = NAME_None;
			break;
		default:
			break;
		}
	}
	if (State == EFpvWarState::Hunting && NearestCivilianM < 3.0f)
	{
		CautionTimer -= Dt;
		if (CautionTimer <= 0.0f)
		{
			CautionTimer = 0.18f + NearestCivilianM * 0.12f;
			RecentSounds.Add(FpvSynth::Play(this, { FpvSynth::Tone(1250.0f, 0.0f, 0.03f, 0.10f, 20.0f, FpvSynth::EWave::Square) }, 0.35f));
		}
	}
	PrevLocation = P->GetActorLocation();
	while (RecentSounds.Num() > 10)
	{
		RecentSounds.RemoveAt(0);
	}
}

// ---- audio ----------------------------------------------------------------------------------

void AFpvWarDirector::PlayKillCue()
{
	using namespace FpvSynth;
	RecentSounds.Add(Play(this, {
		Noise(0.0f, 1.2f, 0.95f, 3.0f, 0.10f),
		Noise(0.0f, 0.22f, 0.75f, 14.0f, 1.0f),
		Sweep(90.0f, 30.0f, 0.0f, 0.95f, 0.85f, 3.2f),
		Tone(988.0f, 0.34f, 0.07f, 0.26f, 8.0f),
		Tone(1319.0f, 0.42f, 0.07f, 0.26f, 8.0f),
		Tone(1760.0f, 0.50f, 0.24f, 0.30f, 6.0f)
	}, 0.85f));
}

void AFpvWarDirector::PlayFailCue(EFpvWarEnd Cause)
{
	using namespace FpvSynth;
	TArray<FVoice> V;
	switch (Cause)
	{
	case EFpvWarEnd::Collateral:
		V.Add(Noise(0.0f, 0.3f, 0.6f, 10.0f, 0.5f));
		V.Add(Sweep(320.0f, 90.0f, 0.0f, 0.4f, 0.5f, 6.0f));
		for (int32 k = 0; k < 6; ++k)
		{
			V.Add(Tone(k % 2 == 0 ? 880.0f : 622.0f, 0.06f + 0.17f * k, 0.15f, 0.30f, 1.0f, EWave::Square));
		}
		break;
	case EFpvWarEnd::NoBlade:
		V.Add(Sweep(115.0f, 52.0f, 0.0f, 0.32f, 0.95f, 11.0f));
		V.Add(Noise(0.0f, 0.15f, 0.55f, 24.0f, 0.35f));
		V.Add(Tone(420.0f, 0.0f, 0.26f, 0.28f, 16.0f));
		V.Add(Tone(633.0f, 0.0f, 0.22f, 0.18f, 20.0f));
		V.Add(Tone(330.0f, 0.38f, 0.15f, 0.28f, 6.0f));
		V.Add(Tone(220.0f, 0.55f, 0.35f, 0.28f, 5.0f));
		break;
	case EFpvWarEnd::Crashed:
		V.Add(Noise(0.0f, 0.5f, 0.8f, 8.0f, 0.4f));
		V.Add(Sweep(95.0f, 40.0f, 0.0f, 0.45f, 0.8f, 7.0f));
		V.Add(Tone(330.0f, 0.40f, 0.15f, 0.26f, 6.0f));
		V.Add(Tone(220.0f, 0.57f, 0.35f, 0.26f, 5.0f));
		break;
	default:
		V.Add(Tone(440.0f, 0.0f, 0.14f, 0.3f, 6.0f));
		V.Add(Tone(330.0f, 0.16f, 0.14f, 0.3f, 6.0f));
		V.Add(Tone(220.0f, 0.32f, 0.35f, 0.3f, 5.0f));
		break;
	}
	RecentSounds.Add(Play(this, V, 0.8f));
}

void AFpvWarDirector::PlayPing(bool bHigh)
{
	using namespace FpvSynth;
	const float K = bHigh ? 1.0f : 0.84f;
	RecentSounds.Add(Play(this, { Tone(1568.0f * K, 0.0f, 0.08f, 0.28f, 10.0f), Tone(2093.0f * K, 0.10f, 0.28f, 0.30f, 7.0f) }, 0.55f));
}

void AFpvWarDirector::PlayBeep(bool bUrgent)
{
	RecentSounds.Add(FpvSynth::Play(this, { FpvSynth::Tone(bUrgent ? 1046.0f : 880.0f, 0.0f, 0.07f, 0.3f, 4.0f) }, 0.4f));
}


// ---- crowd density --------------------------------------------------------------------------

const TCHAR* AFpvWarDirector::CrowdName(EFpvWarCrowd Crowd)
{
	switch (Crowd)
	{
	case EFpvWarCrowd::Light: return TEXT("LIGHT");
	case EFpvWarCrowd::Moderate: return TEXT("MODERATE");
	case EFpvWarCrowd::Heavy: return TEXT("HEAVY");
	case EFpvWarCrowd::Packed: return TEXT("PACKED");
	default: return TEXT("VARYING");
	}
}

EFpvWarCrowd AFpvWarDirector::LoadCrowdSetting()
{
	FString Value;
	if (GConfig && GConfig->GetString(FpvWarIniSection, TEXT("Crowd"), Value, GGameUserSettingsIni))
	{
		for (int32 i = 0; i < 5; ++i)
		{
			if (Value.Equals(CrowdName(static_cast<EFpvWarCrowd>(i)), ESearchCase::IgnoreCase))
			{
				return static_cast<EFpvWarCrowd>(i);
			}
		}
	}
	return EFpvWarCrowd::Varying;
}

void AFpvWarDirector::SaveCrowdSetting(EFpvWarCrowd Crowd)
{
	if (GConfig)
	{
		GConfig->SetString(FpvWarIniSection, TEXT("Crowd"), CrowdName(Crowd), GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
}

void AFpvWarDirector::SetCrowdSetting(EFpvWarCrowd Crowd)
{
	SaveCrowdSetting(Crowd);
	CrowdSetting = Crowd;
	ResolveCrowd(false);
	ChooseHotspots();
	RebalanceIndoor();
}

void AFpvWarDirector::ResolveCrowd(bool bFirst)
{
	if (CrowdSetting != EFpvWarCrowd::Varying)
	{
		CrowdLevel = CrowdSetting;
	}
	else if (bFirst)
	{
		const float R = Rng.FRand();
		CrowdLevel = R < 0.22f ? EFpvWarCrowd::Light : (R < 0.60f ? EFpvWarCrowd::Moderate : (R < 0.88f ? EFpvWarCrowd::Heavy : EFpvWarCrowd::Packed));
	}
	else
	{
		// Escalate as the hunt goes on, sometimes a fresh roll (quiet districts / rush hour).
		const float R = Rng.FRand();
		if (R < 0.45f)
		{
			CrowdLevel = CrowdLevel == EFpvWarCrowd::Packed ? EFpvWarCrowd::Moderate : static_cast<EFpvWarCrowd>(static_cast<int32>(CrowdLevel) + 1);
		}
		else if (R < 0.70f)
		{
			CrowdLevel = static_cast<EFpvWarCrowd>(Rng.RandRange(1, 4));
		}
	}
	switch (CrowdLevel)
	{
	case EFpvWarCrowd::Light:    WantPeople = Rng.RandRange(8, 12);  WantVehicles = Rng.RandRange(4, 6);   WantIndoorBase = Rng.RandRange(12, 16); break;
	case EFpvWarCrowd::Heavy:    WantPeople = Rng.RandRange(40, 55); WantVehicles = Rng.RandRange(16, 20); WantIndoorBase = Rng.RandRange(26, 34); break;
	case EFpvWarCrowd::Packed:   WantPeople = Rng.RandRange(70, 95); WantVehicles = Rng.RandRange(22, 28); WantIndoorBase = Rng.RandRange(36, 46); break;
	default:                     WantPeople = Rng.RandRange(22, 28); WantVehicles = Rng.RandRange(10, 12); WantIndoorBase = Rng.RandRange(18, 24); break;
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: crowd %s (%s): %d people, %d vehicles, ~%d indoor per building"),
		CrowdName(CrowdLevel), CrowdName(CrowdSetting), WantPeople, WantVehicles, WantIndoorBase);
}

void AFpvWarDirector::ChooseHotspots()
{
	Hotspots.Reset();
	const int32 Want = CrowdLevel >= EFpvWarCrowd::Heavy ? 3 : 2;
	for (int32 Try = 0; Try < 40 && Hotspots.Num() < Want; ++Try)
	{
		const float A = Rng.FRandRange(0.0f, 2.0f * PI);
		const float R = Rng.FRandRange(1500.0f, 9000.0f);
		const FVector P = ZoneCenter + FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, 0.0f);
		FHitResult Hit;
		if (!TopSurface(P, Hit) || !IsGroundHit(Hit, false))
		{
			continue;
		}
		if (Roads.IsValid() && Roads.OnRoad(Hit.ImpactPoint, 150.0f))
		{
			continue;
		}
		bool bOpen = true;
		for (int32 k = 0; k < 4 && bOpen; ++k)
		{
			bOpen = OpenDistance(Hit.ImpactPoint, 90.0f * k, 100.0f, 1200.0f) >= 1000.0f;
		}
		bool bApart = true;
		for (const FVector& H : Hotspots)
		{
			bApart &= FVector::Dist2D(H, Hit.ImpactPoint) > 3000.0f;
		}
		if (bOpen && bApart)
		{
			Hotspots.Add(Hit.ImpactPoint);
		}
	}
}

void AFpvWarDirector::TrimPopulation()
{
	// Crowd went down (setting or roll): drop extras the player can't see (far from the drone).
	const AFpvDronePawn* P = Pawn.Get();
	const FVector DroneLoc = P ? P->GetActorLocation() : SpawnPoint;
	int32 People = 0, Vehicles = 0;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		const AFpvWarAgent* A = W.Get();
		if (A && A->bActive && !A->bTarget && !A->bWreck && !A->bIndoor)
		{
			(A->GetKind() == EFpvWarKind::Person ? People : Vehicles) += 1;
		}
	}
	int32 Budget = 8;
	TArray<TWeakObjectPtr<AFpvWarAgent>> Snapshot = Active;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Snapshot)
	{
		AFpvWarAgent* A = W.Get();
		if (!A || A->bTarget || A->bHost || A->bWreck || A->bIndoor || Budget <= 0)
		{
			continue;
		}
		const bool bPerson = A->GetKind() == EFpvWarKind::Person;
		if ((bPerson ? People - WantPeople : Vehicles - WantVehicles) <= 2 || FVector::Dist(A->GetActorLocation(), DroneLoc) < 6000.0f)
		{
			continue;
		}
		ReleaseAgent(A);
		(bPerson ? People : Vehicles) -= 1;
		--Budget;
	}
}

// ---- targets --------------------------------------------------------------------------------

bool AFpvWarDirector::SpawnAnyTarget(const FVector& From, float MinR, float MaxR)
{
	++TargetsSpawned;
	if (ForcedKind < 0 && (Buildings.Num() > 0 || RealRecs.Num() > 0) && Rng.FRand() < (bRealBuildings ? 0.5f : 0.40f))
	{
		// Indoor person: a building in range, or move one there.
		TArray<AFpvWarBuilding*> InRange;
		for (AFpvWarBuilding* B : Buildings)
		{
			const float D = IsValid(B) ? static_cast<float>(FVector::Dist2D(B->GetActorLocation(), From)) : 0.0f;
			if (IsValid(B) && D > MinR * 0.3f && D < MaxR * 1.4f)
			{
				InRange.Add(B);
			}
		}
		AFpvWarBuilding* Use = nullptr;
		if (bRealBuildings)
		{
			// Real buildings: any of the city's listed buildings within ~1.5 km, nearer ones likelier; it is streamed in
			// (and pinned while the target lives). Never a new fake lot.
			float Total = 0.0f;
			TArray<TPair<int32, float>> W;
			for (int32 i = 0; i < RealRecs.Num(); ++i)
			{
				const FRealRec& Rr = RealRecs[i];
				if (Rr.bBad && !Rr.Live.IsValid())
				{
					continue;
				}
				const float D = static_cast<float>(FVector::Dist2D(Rr.C, From));
				if (D < 150000.0f && D > MinR * 0.2f)
				{
					const float Wt = 1.0f / FMath::Max(D, 5000.0f);
					W.Add(TPair<int32, float>(i, Wt));
					Total += Wt;
				}
			}
			float Pick = Rng.FRand() * Total;
			int32 Sel = W.Num() > 0 ? W.Last().Key : INDEX_NONE;
			for (const TPair<int32, float>& KV : W)
			{
				Pick -= KV.Value;
				if (Pick <= 0.0f)
				{
					Sel = KV.Key;
					break;
				}
			}
			Use = Sel != INDEX_NONE ? ActivateReal(Sel) : nullptr;
		}
		else
		{
			Use = InRange.Num() > 0 ? InRange[Rng.RandRange(0, InRange.Num() - 1)] : PlaceBuilding(From, MinR * 0.6f, MaxR);
		}
		if (Use)
		{
			TargetKind = EFpvWarKind::Person;
			if (SpawnIndoorTarget(Use, -1))
			{
				++IndoorTargets;
				return true;
			}
		}
	}
	return SpawnTarget(From, MinR, MaxR);
}

bool AFpvWarDirector::IsTargetIndoor(int32& OutFloor) const
{
	const AFpvWarAgent* T = Target.Get();
	if (!T || !T->bIndoor || T->bWreck)
	{
		return false;
	}
	OutFloor = T->Floor;
	return true;
}

bool AFpvWarDirector::GetEntryHint(FVector& OutPoint, FString& OutLabel) const
{
	const AFpvWarAgent* T = Target.Get();
	const AFpvDronePawn* P = Pawn.Get();
	if (!T || !P || !T->bIndoor || T->bWreck)
	{
		return false;
	}
	const AFpvWarBuilding* B = T->Building.Get();
	if (!B)
	{
		return false;
	}
	const FVector Drone = P->GetActorLocation();
	if (B->IsInside(Drone, -60.0f))
	{
		return false;
	}
	float Best = 1.0e12f;
	for (const FFpvWarOpening& O : B->GetOpenings())
	{
		const FVector W = B->LocalToWorld3(O.Center) + B->DirToWorld(O.Normal) * 80.0f;
		const float Cost = static_cast<float>(FVector::Dist(W, Drone)) + 900.0f * FMath::Abs(O.Floor - T->Floor)
			// Only openings that face the drone (no "fly through the wall" hints).
			+ (FVector::DotProduct(B->DirToWorld(O.Normal), (Drone - W).GetSafeNormal()) < -0.2f ? 2500.0f : 0.0f);
		if (Cost < Best)
		{
			Best = Cost;
			OutPoint = W;
			OutLabel = O.Kind == EFpvWarOpeningKind::Entrance ? TEXT("ENTRY") : (O.Kind == EFpvWarOpeningKind::Window
				? (O.bGlazed && !O.bBroken ? TEXT("ENTRY  WINDOW (BLADE)") : TEXT("ENTRY  WINDOW")) : TEXT("ENTRY  SKYLIGHT"));
		}
	}
	return Best < 1.0e11f;
}

bool AFpvWarDirector::GetTargetWindow(FVector& OutPoint, FVector& OutNormal) const
{
	const AFpvWarAgent* T = Target.Get();
	const AFpvWarBuilding* B = T && T->bIndoor && !T->bWreck ? T->Building.Get() : nullptr;
	if (!B)
	{
		return false;
	}
	const FVector Body = T->GetBodyCenter();
	float Best = 1.0e12f;
	for (const FFpvWarOpening& O : B->GetOpenings())
	{
		if (O.Kind != EFpvWarOpeningKind::Window)
		{
			continue;
		}
		const FVector C = B->LocalToWorld3(O.Center);
		const float Cost = static_cast<float>(FVector::Dist(C, Body)) + 1.0e6f * FMath::Abs(O.Floor - T->Floor) - (O.bGlazed && !O.bBroken ? 300.0f : 0.0f);
		if (Cost < Best)
		{
			Best = Cost;
			OutNormal = B->DirToWorld(O.Normal);
			OutPoint = C + OutNormal * 80.0f;
		}
	}
	return Best < 1.0e11f;
}

// ---- roads ----------------------------------------------------------------------------------

FVector AFpvWarDirector::LaneSide(const FVector& Dir) const
{
	// UE is left-handed (X fwd, Y right): the right of (x, y) is (-y, x).
	return Roads.bLeftHand ? FVector(Dir.Y, -Dir.X, 0.0f) : FVector(-Dir.Y, Dir.X, 0.0f);
}

bool AFpvWarDirector::EdgeDrivable(int32 E)
{
	if (const bool* Known = EdgeDrive.Find(E))
	{
		return *Known;
	}
	// Sample both lanes along the edge: every sample must land on carriageway (not park/plaza/sidewalk/water/buildings).
	const FFpvRoadGraph::FEdge& Ed = Roads.Edges[E];
	const FVector NA = Roads.Nodes[Ed.A];
	const FVector NB = Roads.Nodes[Ed.B];
	const FVector Side = LaneSide(Roads.EdgeDir(E, Ed.A)) * Roads.LaneOffset(E);
	const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Ed.Length / 200.0f), 1, 80);
	bool bOk = false;
	for (int32 Sgn = -1; Sgn <= 1; Sgn += 2)   // both lanes: LaneDrivable reads each one
	{
		bool bLane = true;
		for (int32 i = 0; i <= Steps && bLane; ++i)
		{
			const FVector C = FMath::Lerp(NA, NB, 0.03f + 0.94f * static_cast<float>(i) / static_cast<float>(Steps));
			bLane = SurfaceDrivable(C + Side * static_cast<float>(Sgn));
		}
		EdgeLaneOk.Add(E * 2 + (Sgn > 0 ? 1 : 0), bLane);
		bOk = bOk || bLane;
	}
	EdgeDrive.Add(E, bOk);
	return bOk;
}

bool AFpvWarDirector::LaneDrivable(int32 E, int32 From)
{
	EdgeDrivable(E);
	const FFpvRoadGraph::FEdge& Ed = Roads.Edges[E];
	const FVector Side = LaneSide(Roads.EdgeDir(E, From)) * Roads.LaneOffset(E);
	const FVector SideA = LaneSide(Roads.EdgeDir(E, Ed.A)) * Roads.LaneOffset(E);
	const bool bPlus = FVector::DotProduct(Side, SideA) > 0.0;
	if (const bool* Known = EdgeLaneOk.Find(E * 2 + (bPlus ? 1 : 0)))
	{
		return *Known;
	}
	return false;
}

bool AFpvWarDirector::CarriagewayPoint(const FVector& Pos, FVector& Out) const
{
	Out = Pos;
	if (SurfaceDrivable(Pos))
	{
		return true;
	}
	float Dist = 0.0f, T = 0.0f;
	const int32 E = Roads.Nearest(Pos, 1500.0f, Dist, T);
	if (E < 0)
	{
		return false;
	}
	const FFpvRoadGraph::FEdge& Ed = Roads.Edges[E];
	const FVector C = FMath::Lerp(Roads.Nodes[Ed.A], Roads.Nodes[Ed.B], T);
	FVector ToC(C.X - Pos.X, C.Y - Pos.Y, 0.0);
	const float Len = static_cast<float>(ToC.Size2D());
	FVector Dir;
	if (Len > 5.0f)
	{
		Dir = ToC / Len;
	}
	else
	{
		const FVector D = Roads.EdgeDir(E, Ed.A);
		Dir = FVector(-D.Y, D.X, 0.0);
	}
	const float MaxS = Len > 5.0f ? Len + Ed.HalfWidth * 0.5f : Ed.HalfWidth * 0.5f;
	for (float S = 20.0f; S <= MaxS; S += 20.0f)
	{
		for (int32 K = 0; K < 2; ++K)
		{
			if (Len <= 5.0f || K == 0)
			{
				FVector Q = Pos + Dir * (K == 0 ? S : -S);
				Q.Z = Pos.Z;
				if (Roads.OnRoad(Q, 0.0f) && SurfaceDrivable(Q))
				{
					Out = Q;
					return true;
				}
			}
			if (Len > 5.0f)
			{
				break;
			}
		}
	}
	return false;
}

bool AFpvWarDirector::SurfaceDrivable(const FVector& At) const
{
	FHitResult G;
	return GroundBelow(At, 150.0f, 300.0f, G) && IsRoadHit(G, At);
}

bool AFpvWarDirector::IsRoadHit(const FHitResult& Hit, const FVector& At) const
{
	if (!Hit.bBlockingHit || IsWaterHit(Hit) || IsBuildingHit(Hit))
	{
		return false;
	}
	if (const UStaticMeshComponent* S = Cast<UStaticMeshComponent>(Hit.GetComponent()))
	{
		if (const UStaticMesh* Mesh = S->GetStaticMesh())
		{
			static const TCHAR* Off[] = { TEXT("Sidewalk"), TEXT("Plaza"), TEXT("Park"), TEXT("Grass"), TEXT("Curb"), TEXT("Lawn") };
			const FString Asset = Mesh->GetName();
			for (const TCHAR* Token : Off)
			{
				if (Asset.Contains(Token, ESearchCase::CaseSensitive))
				{
					return false;
				}
			}
		}
	}
	return Roads.OnRoad(At, 40.0f);
}

float AFpvWarDirector::RoadRemaining(const AFpvWarAgent* A) const
{
	float Sum = -A->RoadFrac;
	for (int32 i = A->RoadSeg; i + 1 < A->RoadPath.Num(); ++i)
	{
		Sum += static_cast<float>(FVector::Dist(A->RoadPath[i], A->RoadPath[i + 1]));
	}
	return Sum;
}

FVector AFpvWarDirector::RoadPointAhead(const AFpvWarAgent* A, float Ahead) const
{
	const TArray<FVector>& Path = A->RoadPath;
	if (Path.Num() < 2)
	{
		return A->GetActorLocation();
	}
	int32 Seg = FMath::Min(A->RoadSeg, Path.Num() - 2);
	float Frac = A->RoadFrac + Ahead;
	while (Seg < Path.Num() - 1)
	{
		const float L = static_cast<float>(FVector::Dist(Path[Seg], Path[Seg + 1]));
		if (Frac <= L || Seg == Path.Num() - 2)
		{
			return FMath::Lerp(Path[Seg], Path[Seg + 1], L > 1.0f ? FMath::Clamp(Frac / L, 0.0f, 1.0f) : 1.0f);
		}
		Frac -= L;
		++Seg;
	}
	return Path.Last();
}

void AFpvWarDirector::ExtendRoadPath(AFpvWarAgent* A, const FVector& DroneLoc)
{
	for (int32 Guard = 0; Guard < 6 && A->RoadNode >= 0 && RoadRemaining(A) < 5000.0f; ++Guard)
	{
		const int32 N = A->RoadNode;
		const int32 Prev = A->RoadEdge;
		const int32 PrevFrom = Roads.Other(Prev, N);
		const FVector D1 = (Roads.Nodes[N] - Roads.Nodes[PrevFrom]).GetSafeNormal2D();
		// Candidate exits (no U-turn unless it is a dead end).
		TArray<int32, TInlineAllocator<8>> Exits;
		TArray<int32, TInlineAllocator<8>> Blocked;
		for (int32 E : Roads.NodeEdges[N])
		{
			if (E != Prev && Roads.CanLeave(E, N))
			{
				(EdgeDrivable(E) && LaneDrivable(E, N) ? Exits : Blocked).Add(E);
			}
		}
		// Never turn into a park / plaza / sidewalk path: U-turn instead when possible.
		if (Exits.Num() == 0 && !Roads.CanLeave(Prev, N))
		{
			Exits = Blocked;
		}
		int32 Next = -1;
		if (Exits.Num() == 0)
		{
			if (!Roads.CanLeave(Prev, N))
			{
				A->RoadNode = -1; // one-way dead end: the path ends here
				return;
			}
			Next = Prev;
		}
		else if (A->bTarget && A->bFleeing)
		{
			float BestValue = -1.0e12f;
			for (int32 E : Exits)
			{
				const float Away = static_cast<float>(FVector::Dist2D(Roads.Nodes[Roads.Other(E, N)], DroneLoc));
				const float Value = Away + 600.0f * static_cast<float>(FVector::DotProduct(D1, Roads.EdgeDir(E, N)));
				if (Value > BestValue)
				{
					BestValue = Value;
					Next = E;
				}
			}
		}
		else if (!A->bTarget && FVector::Dist2D(Roads.Nodes[N], ZoneCenter) > 16000.0f && Rng.FRand() < 0.75f)
		{
			// Leash: head back toward the hunt.
			float BestD = 1.0e12f;
			for (int32 E : Exits)
			{
				const float Dd = static_cast<float>(FVector::Dist2D(Roads.Nodes[Roads.Other(E, N)], ZoneCenter));
				if (Dd < BestD)
				{
					BestD = Dd;
					Next = E;
				}
			}
		}
		else
		{
			float Total = 0.0f;
			TArray<float, TInlineAllocator<8>> W;
			for (int32 E : Exits)
			{
				const float Dot = static_cast<float>(FVector::DotProduct(D1, Roads.EdgeDir(E, N)));
				const float Wt = 0.3f + 2.4f * FMath::Square(FMath::Max(0.0f, Dot)) + (Roads.Edges[E].Length < 400.0f ? 0.6f : 0.0f);
				W.Add(Wt);
				Total += Wt;
			}
			float Pick = Rng.FRand() * Total;
			Next = Exits.Last();
			for (int32 i = 0; i < Exits.Num(); ++i)
			{
				Pick -= W[i];
				if (Pick <= 0.0f)
				{
					Next = Exits[i];
					break;
				}
			}
		}

		const int32 M = Roads.Other(Next, N);
		const FVector D2 = Roads.EdgeDir(Next, N);
		const FVector S1 = LaneSide(D1) * Roads.LaneOffset(Prev);
		const FVector S2 = LaneSide(D2) * Roads.LaneOffset(Next);
		const FVector NodeP = Roads.Nodes[N];
		const FVector L1 = NodeP + S1;
		const FVector L2 = NodeP + S2;
		// Smooth corner: quadratic Bezier from r before the node on the old lane to r after it on the new lane.
		const float LastLen = A->RoadPath.Num() >= 2 ? static_cast<float>(FVector::Dist2D(A->RoadPath.Last(), A->RoadPath[A->RoadPath.Num() - 2])) : 0.0f;
		const float OnLast = (A->RoadSeg >= A->RoadPath.Num() - 2) ? A->RoadFrac : 0.0f;
		float Rr = FMath::Min3(650.0f, Roads.Edges[Prev].Length * 0.4f, Roads.Edges[Next].Length * 0.4f);
		Rr = FMath::Max(0.0f, FMath::Min(Rr, LastLen - OnLast - 60.0f));
		const float Cross = static_cast<float>(D1.X * D2.Y - D1.Y * D2.X);
		FVector Pin, Pout, Ctrl;
		auto Corner = [&](float Radius)
		{
			Pin = L1 - D1 * Radius;
			Pout = L2 + D2 * Radius;
			Ctrl = (L1 + L2) * 0.5f;
			if (FMath::Abs(Cross) > 0.15f)
			{
				const FVector Dl = L2 - L1;
				float T = static_cast<float>(Dl.X * D2.Y - Dl.Y * D2.X) / Cross;
				T = FMath::Clamp(T, -Radius, Radius);
				Ctrl = L1 + D1 * T;
			}
		};
		// Tighten the corner until its apex stays on carriageway (never shortcut across a sidewalk corner).
		Corner(Rr);
		for (int32 Tight = 0; Tight < 2 && Rr > 50.0f && FMath::Abs(Cross) > 0.15f; ++Tight)
		{
			const FVector Apex = 0.25f * Pin + 0.5f * Ctrl + 0.25f * Pout;
			const FVector Mid1 = 0.5625f * Pin + 0.375f * Ctrl + 0.0625f * Pout;
			const FVector Mid2 = 0.0625f * Pin + 0.375f * Ctrl + 0.5625f * Pout;
			if (SurfaceDrivable(FVector(Apex.X, Apex.Y, NodeP.Z)) && SurfaceDrivable(FVector(Mid1.X, Mid1.Y, NodeP.Z)) && SurfaceDrivable(FVector(Mid2.X, Mid2.Y, NodeP.Z)))
			{
				break;
			}
			Rr *= 0.4f;
			Corner(Rr);
		}
		auto Snap = [this](FVector& P)
		{
			FVector Fixed;
			if (CarriagewayPoint(P, Fixed))
			{
				P.X = Fixed.X;
				P.Y = Fixed.Y;
			}
		};
		Snap(Pin);
		Snap(Pout);
		const float Zn = static_cast<float>(NodeP.Z);
		const float Zm = static_cast<float>(Roads.Nodes[M].Z);
		if (A->RoadPath.Num() > 0)
		{
			A->RoadPath.Last() = FVector(Pin.X, Pin.Y, A->RoadPath.Last().Z);
		}
		for (int32 k = 1; k <= 3; ++k)
		{
			const float T = k / 4.0f;
			FVector Q = (1 - T) * (1 - T) * Pin + 2 * (1 - T) * T * Ctrl + T * T * Pout;
			Q.Z = Zn;
			Snap(Q);
			A->RoadPath.Add(FVector(Q.X, Q.Y, Zn));
		}
		const float L2Len = FMath::Max(1.0f, Roads.Edges[Next].Length);
		A->RoadPath.Add(FVector(Pout.X, Pout.Y, FMath::Lerp(Zn, Zm, FMath::Clamp(Rr / L2Len, 0.0f, 1.0f))));
		// Lane interior points: a long edge can have sidewalk / water / plaza over part of its lane.
		const float OutLen = FMath::Max(1.0f, Roads.Edges[Next].Length - Rr);
		const int32 Pieces = FMath::Clamp(FMath::CeilToInt32(OutLen / 300.0f), 1, 60);
		const FVector LaneEnd(Roads.Nodes[M].X + S2.X, Roads.Nodes[M].Y + S2.Y, Zm);
		for (int32 k = 1; k < Pieces; ++k)
		{
			FVector Q = FMath::Lerp(Pout, LaneEnd, static_cast<float>(k) / static_cast<float>(Pieces));
			Snap(Q);
			A->RoadPath.Add(Q);
		}
		{
			FVector Q = LaneEnd;
			Snap(Q);
			A->RoadPath.Add(Q);
		}
		A->RoadEdge = Next;
		A->RoadNode = M;
	}
	// Drop consumed points.
	if (A->RoadSeg > 6)
	{
		const int32 Drop = A->RoadSeg - 1;
		A->RoadPath.RemoveAt(0, Drop);
		A->RoadSeg -= Drop;
	}
}

bool AFpvWarDirector::PlaceOnRoad(AFpvWarAgent* Agent, const FVector& Center, float MinR, float MaxR, float MinDroneDist)
{
	if (!Agent || !Roads.IsValid())
	{
		return false;
	}
	const AFpvDronePawn* P = Pawn.Get();
	const FVector DroneLoc = P ? P->GetActorLocation() : Center;
	TArray<int32> Cand;
	Roads.EdgesInRing(Center, MinR, MaxR, Cand, 400);
	// Sparse network around the hunt: widen the ring until there is enough road to spread traffic over.
	float RingR = MaxR;
	for (int32 Widen = 0; Widen < 3 && Cand.Num() < 40; ++Widen)
	{
		RingR *= 1.8f;
		Cand.Reset();
		Roads.EdgesInRing(Center, MinR, RingR, Cand, 400);
	}
	if (Cand.Num() == 0)
	{
		++DbgPlace[0];
		return false;
	}
	for (int32 Try = 0; Try < 18; ++Try)
	{
		const int32 E = Cand[Rng.RandRange(0, Cand.Num() - 1)];
		const FFpvRoadGraph::FEdge& Ed = Roads.Edges[E];
		if (Ed.Length < 900.0f || !EdgeDrivable(E))
		{
			++DbgPlace[1];
			continue;
		}
		int32 From = Ed.A;
		if (!Ed.bOneWay && Rng.FRand() < 0.5f)
		{
			From = Ed.B;
		}
		if (!LaneDrivable(E, From))
		{
			if (Ed.bOneWay || !LaneDrivable(E, Roads.Other(E, From)))
			{
				++DbgPlace[1];
				continue;
			}
			From = Roads.Other(E, From);
		}
		const int32 To = Roads.Other(E, From);
		const FVector Dir = Roads.EdgeDir(E, From);
		const FVector Side = LaneSide(Dir) * Roads.LaneOffset(E);
		const FVector P0 = Roads.Nodes[From] + Side;
		const FVector P1 = Roads.Nodes[To] + Side;
		const float S = Rng.FRandRange(250.0f, Ed.Length - 250.0f);
		FVector Pos = FMath::Lerp(P0, P1, S / Ed.Length);
		{
			FVector Fixed;
			if (!CarriagewayPoint(Pos, Fixed))
			{
				++DbgPlace[1];
				continue;
			}
			Pos = Fixed;
		}
		if (FVector::Dist2D(Pos, DroneLoc) < MinDroneDist)
		{
			++DbgPlace[2];
			continue;
		}
		bool bCrowded = false;
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
		{
			const AFpvWarAgent* O = W.Get();
			if (O && O != Agent && FVector::Dist2D(O->GetActorLocation(), Pos) < O->GetRadius() + Agent->GetRadius() + 700.0f)
			{
				bCrowded = true;
				break;
			}
		}
		if (bCrowded)
		{
			++DbgPlace[3];
			continue;
		}
		FHitResult G;
		FVector Normal = FVector::UpVector;
		if (GroundBelow(Pos, 250.0f, 450.0f, G) && !IsBuildingHit(G) && G.ImpactNormal.Z > 0.7f && FMath::Abs(G.ImpactPoint.Z - Pos.Z) < 200.0f)
		{
			Pos.Z = G.ImpactPoint.Z;
			Normal = G.ImpactNormal;
		}
		const float Yaw = static_cast<float>(Dir.Rotation().Yaw);
		if (!BodyClear(Pos, Yaw, Agent->GetKind()))
		{
			++DbgPlace[4];
			continue;
		}
		InitAgentCommon(Agent, Pos, Yaw, Normal);
		Agent->bOnRoad = true;
		Agent->RoadPath.Reset();
		{
			FVector Q0 = P0, Q1 = P1, Fixed;
			if (CarriagewayPoint(Q0, Fixed)) { Q0.X = Fixed.X; Q0.Y = Fixed.Y; }
			if (CarriagewayPoint(Q1, Fixed)) { Q1.X = Fixed.X; Q1.Y = Fixed.Y; }
			Agent->RoadPath.Add(Q0);
			const int32 Pieces = FMath::Clamp(FMath::CeilToInt32(Ed.Length / 300.0f), 1, 60);
			for (int32 k = 1; k < Pieces; ++k)
			{
				FVector Q = FMath::Lerp(Q0, Q1, static_cast<float>(k) / static_cast<float>(Pieces));
				if (CarriagewayPoint(Q, Fixed))
				{
					Q.X = Fixed.X;
					Q.Y = Fixed.Y;
				}
				Agent->RoadPath.Add(Q);
			}
			Agent->RoadPath.Add(Q1);
		}
		// Start S cm along the (subdivided) lane polyline.
		Agent->RoadSeg = 0;
		Agent->RoadFrac = 0.0f;
		{
			float Left = S;
			while (Agent->RoadSeg < Agent->RoadPath.Num() - 2)
			{
				const float L = static_cast<float>(FVector::Dist(Agent->RoadPath[Agent->RoadSeg], Agent->RoadPath[Agent->RoadSeg + 1]));
				if (Left <= L)
				{
					break;
				}
				Left -= L;
				++Agent->RoadSeg;
			}
			Agent->RoadFrac = Left;
		}
		Agent->RoadEdge = E;
		Agent->RoadNode = To;
		ExtendRoadPath(Agent, DroneLoc);
		return true;
	}
	return false;
}

void AFpvWarDirector::UpdateRoadAgent(AFpvWarAgent* A, float Dt, const FVector& DroneLoc, bool bAnimate)
{
	const FVector Loc = A->GetActorLocation();
	const float DroneDist = static_cast<float>(FVector::Dist(Loc, DroneLoc));
	if (A->bTarget)
	{
		A->bFleeing = State == EFpvWarState::Hunting && DroneDist < 4800.0f;
	}
	ExtendRoadPath(A, DroneLoc);

	const FVector Fwd = FRotator(0.0f, A->Heading, 0.0f).Vector();
	float Want = A->Cruise;
	if (A->bTarget)
	{
		Want *= 1.0f + 0.5f * Difficulty();
		if (A->bFleeing)
		{
			Want = FMath::Min(Want * 1.6f, 2300.0f);
		}
	}
	// Slow for the bend ahead.
	const FVector Ahead = RoadPointAhead(A, FMath::Max(1200.0f, A->Speed * 1.1f));
	const float Bend = FMath::Abs(FMath::FindDeltaAngleDegrees(A->Heading, static_cast<float>((Ahead - Loc).Rotation().Yaw)));
	Want *= FMath::Lerp(1.0f, 0.32f, FMath::Clamp(Bend / 75.0f, 0.0f, 1.0f));
	// Keep a gap to whoever is in the lane ahead (incl. wrecks and people on the road).
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		const AFpvWarAgent* O = W.Get();
		if (!O || O == A || !O->bActive || O->bIndoor)
		{
			continue;
		}
		const FVector D = O->GetActorLocation() - Loc;
		const float Along = static_cast<float>(FVector::DotProduct(D, Fwd));
		if (Along <= 0.0f || Along > 1400.0f)
		{
			continue;
		}
		const float Lateral = static_cast<float>((D - Fwd * Along).Size2D());
		if (Lateral < (O->GetKind() == EFpvWarKind::Person ? 170.0f : 230.0f))
		{
			Want = FMath::Min(Want, FMath::Max(0.0f, Along - 600.0f) * 1.3f);
		}
	}
	if (A->RoadNode < 0 && RoadRemaining(A) < 800.0f)
	{
		Want = 0.0f;
	}
	const float Rate = Want < A->Speed ? 900.0f : 420.0f;
	A->Speed = FMath::FInterpConstantTo(A->Speed, Want, Dt, Rate);

	// Advance along the lane path.
	float Step = A->Speed * Dt;
	while (Step > 0.0f && A->RoadSeg < A->RoadPath.Num() - 1)
	{
		const float L = static_cast<float>(FVector::Dist(A->RoadPath[A->RoadSeg], A->RoadPath[A->RoadSeg + 1]));
		if (A->RoadFrac + Step <= L)
		{
			A->RoadFrac += Step;
			Step = 0.0f;
		}
		else
		{
			Step -= L - A->RoadFrac;
			A->RoadFrac = 0.0f;
			if (A->RoadSeg + 2 >= A->RoadPath.Num())
			{
				A->RoadFrac = L;
				break;
			}
			++A->RoadSeg;
		}
	}
	FVector Pos = RoadPointAhead(A, 0.0f);
	{
		// Chords between snapped path points can still graze a sidewalk corner / water edge: stay on carriageway.
		FVector Fixed;
		if (CarriagewayPoint(Pos, Fixed))
			{
			Pos.X = Fixed.X;
			Pos.Y = Fixed.Y;
			}
		}
	const FVector Look = RoadPointAhead(A, 380.0f);
	if (FVector::Dist2D(Look, Pos) > 20.0f)
	{
		const float Goal = static_cast<float>((Look - Pos).Rotation().Yaw);
		const float Delta = FMath::FindDeltaAngleDegrees(A->Heading, Goal);
		A->Heading = FRotator::NormalizeAxis(A->Heading + FMath::Clamp(Delta, -200.0f * Dt, 200.0f * Dt));
	}
	// Height: the graph's ground, refined by the carriageway under the wheels (never a deck above or a prop on top).
	FHitResult G;
	if (GroundBelow(Pos, 150.0f, 350.0f, G) && !IsBuildingHit(G) && G.ImpactNormal.Z > 0.7f && FMath::Abs(G.ImpactPoint.Z - Pos.Z) < 150.0f)
	{
		Pos.Z = G.ImpactPoint.Z;
		A->GroundNormal = FMath::Lerp(A->GroundNormal, FVector(G.ImpactNormal), FMath::Min(1.0f, Dt * 6.0f)).GetSafeNormal();
	}
	else
	{
		++DbgGroundRejects;
	}
	A->LastGroundZ = static_cast<float>(Pos.Z);
	A->StuckTime = (A->Speed < 60.0f) ? A->StuckTime + Dt : FMath::Max(0.0f, A->StuckTime - Dt);
	const FVector NewFwd = FRotator(0.0f, A->Heading, 0.0f).Vector();
	A->SetActorLocationAndRotation(Pos, FRotationMatrix::MakeFromZX(A->GroundNormal, NewFwd).Rotator());
	if (bAnimate)
	{
		A->Animate(Dt, A->Speed);
	}
}

// ---- buildings / indoors --------------------------------------------------------------------

bool AFpvWarDirector::IsBuildingHit(const FHitResult& Hit) const
{
	const AActor* Act = Hit.GetActor();
	return Act && Act->IsA<AFpvWarBuilding>();
}

void AFpvWarDirector::ClearBuildings(bool bForce)
{
	if (bRealBuildings && !bForce)
	{
		for (AFpvWarBuilding* B : Buildings)
		{
			if (IsValid(B))
			{
				B->RepairGlass();
			}
		}
		return;
	}
	RestoreRealInstances();
	FlushGraveyard(true);
	bRealBuildings = false;
	RealBuildingsMap.Reset();
	for (AFpvWarBuilding* B : Buildings)
	{
		if (IsValid(B))
		{
			B->Destroy();
		}
	}
	Buildings.Reset();
}

// ---- real buildings converted in place -------------------------------------------------------

// Facade "Kind" of a map material, as the anime surface master sees it (FpvDisplayAnime AnimeKindFor).
static float AnimeKindOfMat(const UMaterialInterface* M)
{
	if (!M)
	{
		return 0.0f;
	}
	float K = 0.0f;
	if (M->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("Kind"))), K))
	{
		return K;
	}
	const FString L = M->GetPathName().ToLower();
	auto Any = [&](std::initializer_list<const TCHAR*> Keys) { for (const TCHAR* Kk : Keys) { if (L.Contains(Kk)) { return true; } } return false; };
	if (L.Contains(TEXT("sidewalk"))) return 8.0f;
	if (Any({ TEXT("fac_glass"), TEXT("fac_black"), TEXT("_glass"), TEXT("curtain") })) return 5.0f;
	if (L.Contains(TEXT("roof"))) return 3.0f;
	if (Any({ TEXT("road"), TEXT("asphalt"), TEXT("fwy"), TEXT("_deck"), TEXT("street") })) return 2.0f;
	if (Any({ TEXT("fac_"), TEXT("stucco"), TEXT("beige_wall"), TEXT("concrete_panels"), TEXT("brick"), TEXT("facade"), TEXT("stone_white"), TEXT("granite"), TEXT("building") })) return 1.0f;
	return 0.0f;
}

static bool IsFacadeKind(float K)
{
	return (K > 0.5f && K < 1.5f) || (K > 4.5f && K < 5.5f);
}

// The painted window grid of a map block (mirrors Tools/fpvmaps/anime.py SURFACE_HLSL v8 exactly: same per-block hash
// from the instance position, storey height, bay pitch, window size, shop band and wall colour).
static bool AnimeWindowGrid(float Kind, float Ox, float Oy, float OSz, FFpvWarBuildingSpec& S)
{
	if (!IsFacadeKind(Kind) || OSz < 300.0f)
	{
		return false;
	}
	const float Hx = FMath::FloorToFloat(Ox * 0.1f + 0.05f), Hy = FMath::FloorToFloat(Oy * 0.1f + 0.05f);
	const float Ha = FMath::Fmod(FMath::Abs(Hx * 7.0f + Hy * 13.0f), 4093.0f);
	const float Rr = FMath::Frac(Ha / 4093.0f + 0.5f);
	const float H1 = FMath::Frac(Rr * 13.137f + 0.171f), H2 = FMath::Frac(Rr * 71.93f + 0.413f);
	const float H3 = FMath::Frac(Rr * 191.71f + 0.737f), H4 = FMath::Frac(Rr * 457.3f + 0.291f);
	auto Lin = [](float R, float G, float B) { return FLinearColor(FMath::Pow(R, 2.2f), FMath::Pow(G, 2.2f), FMath::Pow(B, 2.2f), 1.0f); };
	S.bWinGrid = true;
	if (Kind > 4.5f)
	{
		S.bWinCurtain = true;
		S.WinFloorH = 380.0f;
		S.WinBay = 150.0f;
		S.WinHalfW = 72.0f;
		S.WinHalfH = 165.0f;
		S.WinGround = 0.0f;
		S.WallColor = Lin(0.14f, 0.21f, 0.30f);   // spandrel / blank glass-tower walls (dark glazing)
		return true;
	}
	const bool bTall = OSz > 4500.0f;
	const float FloorH = bTall ? 370.0f : FMath::Lerp(330.0f, 360.0f, H2);
	const float Bay = bTall ? FMath::Lerp(320.0f, 380.0f, H3) : FMath::Lerp(300.0f, 400.0f, H3);
	float Style = FMath::FloorToFloat(FMath::Frac(Rr * 5.17f + 0.3f) * 4.0f);
	if (bTall && Style > 2.5f)
	{
		Style = 0.0f;
	}
	const bool bRibbon = Style > 1.5f && Style < 2.5f;
	S.bWinCurtain = false;
	S.WinFloorH = FloorH;
	S.WinBay = Bay;
	S.WinHalfW = bRibbon ? Bay * 0.5f - 14.0f : Bay * FMath::Lerp(0.26f, 0.33f, H2);
	S.WinHalfH = bRibbon ? FloorH * 0.22f : FloorH * FMath::Lerp(0.26f, 0.30f, H4);
	// Every window is a real opening the quad flies through: at least 1.9 m x 1.9 m clear (12 cm quad radius).
	S.WinHalfW = FMath::Max(S.WinHalfW, 95.0f);
	S.WinHalfH = FMath::Max(S.WinHalfH, 95.0f);
	S.WinGround = OSz > 800.0f ? FloorH : 0.0f;
	static const float Pal[11][3] = { { 0.95f, 0.91f, 0.82f }, { 0.87f, 0.84f, 0.93f }, { 0.95f, 0.85f, 0.85f }, { 0.85f, 0.92f, 0.86f },
		{ 0.84f, 0.88f, 0.93f }, { 0.93f, 0.92f, 0.89f }, { 0.94f, 0.83f, 0.76f }, { 0.95f, 0.92f, 0.78f }, { 0.81f, 0.78f, 0.73f },
		{ 0.80f, 0.63f, 0.56f }, { 0.70f, 0.60f, 0.51f } };
	const int32 Pk = FMath::Clamp(FMath::FloorToInt(H1 * 11.0f), 0, 10);
	const float M = 0.96f + 0.06f * H4;
	S.WallColor = Lin(FMath::Min(Pal[Pk][0] * M, 1.0f), FMath::Min(Pal[Pk][1] * M, 1.0f), FMath::Min(Pal[Pk][2] * M, 1.0f));
	return true;
}

static bool ObbOverlap(const FVector& Lc, const FVector& Ax, const FVector& Ay, const FVector& He, float Hx, float Hy, float Zlo, float Zhi, float Ground, float Top)
{
	auto Hits = [&](float Bx0, float By0)
	{
		auto Sep = [&](const FVector2D& N) -> bool
		{
			const double Pc = FMath::Abs(Lc.X * N.X + Lc.Y * N.Y);
			const double Ra = Bx0 * FMath::Abs(N.X) + By0 * FMath::Abs(N.Y);
			const double Rb = He.X * FMath::Abs(Ax.X * N.X + Ax.Y * N.Y) + He.Y * FMath::Abs(Ay.X * N.X + Ay.Y * N.Y);
			return Pc > Ra + Rb;
		};
		return !Sep(FVector2D(1, 0)) && !Sep(FVector2D(0, 1)) && !Sep(FVector2D(Ax.X, Ax.Y).GetSafeNormal()) && !Sep(FVector2D(Ay.X, Ay.Y).GetSafeNormal());
	};
	const bool bSmall = FMath::Max(He.X, He.Y) < FMath::Max(Hx, Hy) * 0.8f;
	if (Zlo > Top - 100.0f)
	{
		return bSmall && FMath::Abs(Lc.X) < Hx + 100.0f && FMath::Abs(Lc.Y) < Hy + 100.0f;
	}
	if (Zhi > Ground + 100.0f && Hits(Hx - 60.0f, Hy - 60.0f))
	{
		return true;
	}
	return bSmall && Zlo > Ground + 250.0f && Hits(Hx + 150.0f, Hy + 150.0f) && FMath::Abs(Lc.X) < Hx + 300.0f && FMath::Abs(Lc.Y) < Hy + 300.0f;
}

bool AFpvWarDirector::LoadRealRecords()
{
	if (RealRecsMap == MapName && RealRecs.Num() > 0)
	{
		return true;
	}
	RealRecs.Reset();
	RecGrid.Reset();
	LiveRecs.Reset();
	RealRecsMap = MapName;
	UWorld* World = GetWorld();
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("WarData"), FString::Printf(TEXT("Buildings_%s.txt"), *MapName));
	FString Text;
	if (!World || !FPaths::FileExists(Path) || !FFileHelper::LoadFileToString(Text, *Path))
	{
		return false;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines, true);
	if (Lines.Num() < 2 || !Lines[0].StartsWith(TEXT("FPVBUILDINGS")))
	{
		return false;
	}
	auto Hex = [](const FString& S) { return FLinearColor::FromSRGBColor(FColor::FromHex(S)); };
	auto Tok = [&](int32 L) { TArray<FString> T; if (Lines.IsValidIndex(L)) { Lines[L].ParseIntoArrayWS(T); } return T; };
	int32 Li = 1;
	TArray<FString> Hd = Tok(Li++);
	const int32 Count = Hd.Num() >= 2 && Hd[0] == TEXT("B") ? FCString::Atoi(*Hd[1]) : 0;
	for (int32 k = 0; k < Count && Li < Lines.Num(); ++k)
	{
		TArray<FString> T = Tok(Li++);
		FRealRec Rec;
		Rec.S = MakeShared<FFpvWarBuildingSpec>();
		TArray<FString> Rh = Tok(Li++);
		const int32 NR = Rh.Num() >= 2 && Rh[0] == TEXT("R") ? FCString::Atoi(*Rh[1]) : 0;
		for (int32 i = 0; i < NR; ++i)
		{
			TArray<FString> P = Tok(Li++);
			if (P.Num() >= 3)
			{
				Rec.Centers.Add(FVector(FCString::Atof(*P[0]), FCString::Atof(*P[1]), FCString::Atof(*P[2])));
			}
		}
		while (Lines.IsValidIndex(Li) && (Lines[Li].StartsWith(TEXT("E ")) || Lines[Li].StartsWith(TEXT("I "))))
		{
			TArray<FString> X = Tok(Li++);
			if (X[0] == TEXT("E"))
			{
				for (int32 i = 2; i < X.Num(); ++i) { Rec.RealEnt.Add(FCString::Atof(*X[i])); }
			}
			else
			{
				const int32 N = X.Num() >= 2 ? FCString::Atoi(*X[1]) : 0;
				for (int32 i = 0; i < N; ++i)
				{
					TArray<FString> P = Tok(Li++);
					if (P.Num() >= 6)
					{
						Rec.S->RealRoomLevel.Add(FCString::Atoi(*P[0]));
						Rec.S->RealRooms.Add(FBox2D(FVector2D(FCString::Atof(*P[2]), FCString::Atof(*P[3])), FVector2D(FCString::Atof(*P[4]), FCString::Atof(*P[5]))));
					}
				}
			}
		}
		if (T.Num() < 15 || !AFpvWarBuilding::ParseType(T[0], Rec.S->Type))
		{
			continue;
		}
		Rec.C = FVector(FCString::Atof(*T[1]), FCString::Atof(*T[2]), 0.0f);
		Rec.Yaw = FCString::Atof(*T[3]);
		Rec.Hx = FCString::Atof(*T[4]);
		Rec.Hy = FCString::Atof(*T[5]);
		Rec.Ground = FCString::Atof(*T[6]);
		Rec.Top = FCString::Atof(*T[7]);
		FFpvWarBuildingSpec& S = *Rec.S;
		S.OpenMask = FCString::Atoi(*T[8]);
		S.OsmTag = T[9];
		S.Name = T[10] == TEXT("-") ? FString() : T[10].Replace(TEXT("_"), TEXT(" "));
		S.Theme = T[11];
		S.Primary = Hex(T[12]);
		S.Secondary = Hex(T[13]);
		S.Accent = Hex(T[14]);
		S.Half = FVector2D(Rec.Hx, Rec.Hy);
		S.bReal = true;
		S.Seed = static_cast<int32>(GetTypeHash(MapName) ^ (k * 7919 + 17)) & 0x3fffffff;
		Rec.Glo = Rec.Ground;
		if (T.Num() >= 20)
		{
			Rec.Glo = FCString::Atof(*T[15]);
			Rec.Ox = FCString::Atof(*T[16]);
			Rec.Oy = FCString::Atof(*T[17]);
			Rec.OBot = FCString::Atof(*T[18]);
			Rec.OSz = FCString::Atof(*T[19]);
		}
		RealRecs.Add(MoveTemp(Rec));
		GridAdd(RealRecs.Num() - 1);
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: %d real buildings listed for %s (streamed in around the drone)"), RealRecs.Num(), *MapName);
	return RealRecs.Num() > 0;
}

AFpvWarBuilding* AFpvWarDirector::ActivateReal(int32 Idx)
{
	UWorld* World = GetWorld();
	if (!World || !RealRecs.IsValidIndex(Idx))
	{
		return nullptr;
	}
	const int32 SelfIdx = Idx;
	FRealRec& Rec = RealRecs[Idx];
	if (AFpvWarBuilding* Live = Rec.Live.Get())
	{
		return Live;
	}
	if (Rec.Removed.Num() > 0 || Rec.Hidden.Num() > 0)
	{
		DeactivateReal(Idx);   // stale state from a building destroyed elsewhere
	}
	if (Rec.bBad)
	{
		return nullptr;
	}
	const double T0 = FPlatformTime::Seconds();
	double TRemoveMs = 0.0, TPrepMs = 0.0, TBuildMs = 0.0;
	// The map's instanced meshes (layout boxes / cylinders / scatter), not ours.
	TArray<UInstancedStaticMeshComponent*> MapIsms = CachedMapIsms();
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarRealBuilding), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	for (AFpvWarBuilding* Other : Buildings)
	{
		Q.AddIgnoredActor(Other);
	}
	for (AFpvWarBuilding* Other : Graveyard)
	{
		Q.AddIgnoredActor(Other);
	}
	const FVector C = Rec.C;
	const float Yaw = Rec.Yaw, Hx = Rec.Hx, Hy = Rec.Hy, Ground = Rec.Ground, Top = Rec.Top;
	const TArray<FVector>& Centers = Rec.Centers;
	const TArray<float>& RealEnt = Rec.RealEnt;
	const TArray<FBox2D>& RealRooms = Rec.S->RealRooms;
	FFpvWarBuildingSpec S = *Rec.S;
	int32 Removed = 0, Props = 0, Moved = 0, Blocked = 0;
	Rec.bBad = true;   // cleared once it spawns
		const FQuat Rot = FRotator(0.0f, Yaw, 0.0f).Quaternion();

		// Skip blocks under a large loose structure (elevated road / bridge deck / canopy crossing the footprint).
		{
			TArray<FOverlapResult> Ov;
			const float Zb = Ground + 250.0f;
			const float Zt = FMath::Max(Top - 50.0f, Zb + 100.0f);
			World->OverlapMultiByChannel(Ov, FVector(C.X, C.Y, (Zb + Zt) * 0.5f), Rot, ECC_WorldStatic,
				FCollisionShape::MakeBox(FVector(FMath::Max(Hx - 40.0f, 50.0f), FMath::Max(Hy - 40.0f, 50.0f), (Zt - Zb) * 0.5f)), Q);
			const float MaxExt = FMath::Max(Hx, Hy) * 1.3f + 500.0f;
			bool bUnder = false;
			for (const FOverlapResult& O : Ov)
			{
				const UStaticMeshComponent* Sm = Cast<UStaticMeshComponent>(O.GetComponent());
				if (Sm && !Sm->IsA<UInstancedStaticMeshComponent>() && Sm->GetOwner() && !Sm->GetOwner()->IsA<AFpvWarBuilding>()
					&& FMath::Max(Sm->Bounds.BoxExtent.X, Sm->Bounds.BoxExtent.Y) > MaxExt)
				{
					bUnder = true;
					UE_LOG(LogTemp, Log, TEXT("FPV war: skipped real building '%s' (crossed by %s)"), *S.Name, *Sm->GetOwner()->GetName());
					break;
				}
			}
			if (bUnder)
			{
				return nullptr;
			}
		}

		// Remove the block's own instances (exact layout centres), remember them for restore.
		const float Rr = FMath::Sqrt(Hx * Hx + Hy * Hy) + 300.0f;
		const FBox Bx(FVector(C.X - Rr, C.Y - Rr, Ground - 600.0f), FVector(C.X + Rr, C.Y + Rr, Top + 3000.0f));
		float BestFacade = 1.0e12f;
		int32 Here = 0;
		for (UInstancedStaticMeshComponent* Ism : MapIsms)
		{
			if (!Ism->Bounds.GetBox().Intersect(Bx))
			{
				continue;
			}
			TArray<int32> Idx = Ism->GetInstancesOverlappingBox(Bx, true);
			TArray<int32> Kill;
			TArray<FTransform> KillXf;
			const FBox MeshBox = Ism->GetStaticMesh() ? Ism->GetStaticMesh()->GetBounds().GetBox() : FBox(FVector(-50.0), FVector(50.0));
			for (int32 i : Idx)
			{
				FTransform Xf;
				if (!Ism->GetInstanceTransform(i, Xf, true) || Xf.GetScale3D().IsNearlyZero())
				{
					continue;
				}
				const FVector L = Xf.GetLocation();
				if (!Centers.ContainsByPredicate([&](const FVector& Cc) { return FVector::DistSquared(L, Cc) < 36.0; }))
				{
					// Anything else (trees, neighbour parts) reaching into the interior volume goes too: 2D OBB test.
					const FVector Wc = Xf.TransformPosition(MeshBox.GetCenter());
					const FVector He = MeshBox.GetExtent() * Xf.GetScale3D().GetAbs();
					const float Zlo = static_cast<float>(Wc.Z - He.Z), Zhi = static_cast<float>(Wc.Z + He.Z);
					if (Zhi < Ground + 100.0f || Zlo > Top + 3000.0f)
					{
						continue;
					}
					const FVector Lc = Rot.UnrotateVector(Wc - C);
					const FVector Ax = Rot.UnrotateVector(Xf.GetRotation().GetAxisX()), Ay = Rot.UnrotateVector(Xf.GetRotation().GetAxisY());
					if (ObbOverlap(Lc, Ax, Ay, He, Hx, Hy, Zlo, Zhi, Ground, Top) && !IsStackedMain(SelfIdx, L))
					{
						Kill.Add(i);
						KillXf.Add(Xf);
					}
					continue;
				}
				for (const FVector& Cc : Centers)
				{
					if (FVector::DistSquared(L, Cc) < 36.0)
					{
						Kill.Add(i);
						KillXf.Add(Xf);
						const float D = static_cast<float>(FVector::Dist2D(L, C));
						if (Xf.GetScale3D().Z * 100.0 > 300.0 && D < BestFacade)
						{
							BestFacade = D;
							S.Facade = Ism->GetMaterial(0);
						}
						break;
					}
				}
			}
			TArray<int32> Order;
			for (int32 i = 0; i < Kill.Num(); ++i) { Order.Add(i); }
			Order.Sort([&](int32 A, int32 B) { return Kill[A] > Kill[B]; });
			for (int32 o : Order)
			{
				HideInst(Ism, Kill[o], KillXf[o], Rec.Removed);
				++Here;
			}
		}
		Removed += Here;
		const double TRemoved = FPlatformTime::Seconds();

		// Loose map meshes (not instanced) poking into the footprint: building-sized parts are hidden too.
		{
			TArray<FOverlapResult> Ov;
			const FVector Mid = FVector(C.X, C.Y, (Ground + Top) * 0.5f + 40.0f);
			const FVector Ext(FMath::Max(Hx - 40.0f, 50.0f), FMath::Max(Hy - 40.0f, 50.0f), FMath::Max((Top - Ground) * 0.5f - 30.0f, 50.0f));
			World->OverlapMultiByChannel(Ov, Mid, Rot, ECC_WorldStatic, FCollisionShape::MakeBox(Ext), Q);
			const float MaxExt = FMath::Max(Hx, Hy) * 1.3f + 500.0f;
			for (const FOverlapResult& O : Ov)
			{
				UStaticMeshComponent* Sm = Cast<UStaticMeshComponent>(O.GetComponent());
				if (!Sm || Sm->IsA<UInstancedStaticMeshComponent>() || !Sm->GetOwner() || Sm->GetOwner()->IsA<AFpvWarBuilding>()
					|| Sm->GetOwner()->IsA<AFpvWarAgent>() || Sm->GetOwner()->IsA<APawn>())
				{
					continue;
				}
				const FVector Be = Sm->Bounds.BoxExtent;
				if (FMath::Max(Be.X, Be.Y) > MaxExt)
				{
					continue;
				}
				FHiddenMesh Hm;
				Hm.Comp = Sm;
				Hm.Collision = Sm->GetCollisionEnabled();
				Hm.bVisible = Sm->IsVisible();
				Rec.Hidden.Add(Hm);
				Sm->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Sm->SetVisibility(false);
				++Removed;
			}
		}

		// Ground under the (now removed) block.
		// Floor at the highest ground inside the footprint (terrain never pokes through the ground-floor slab).
		float Gz = -1.0e9f, Gmin = 1.0e9f;
		const float GzLo = FMath::Min(Rec.Glo, Ground) - 300.0f;
		for (int32 i = 0; i < 7; ++i)
		{
			for (int32 j = 0; j < 7; ++j)
			{
				const FVector Pt = FVector(C.X, C.Y, 0.0f) + Rot.RotateVector(FVector((i - 3) / 3.0f * (Hx - 40.0f), (j - 3) / 3.0f * (Hy - 40.0f), 0.0f));
				FHitResult G;
				if (World->LineTraceSingleByChannel(G, FVector(Pt.X, Pt.Y, Top + 200.0f), FVector(Pt.X, Pt.Y, Ground - 2000.0f), ECC_WorldStatic, Q)
					&& G.ImpactPoint.Z > GzLo && G.ImpactPoint.Z < Ground + 300.0f)
				{
					Gz = FMath::Max(Gz, static_cast<float>(G.ImpactPoint.Z));
					Gmin = FMath::Min(Gmin, static_cast<float>(G.ImpactPoint.Z));
				}
			}
		}
		Gz = Gz < -1.0e8f ? Ground : Gz + 2.0f;
		S.Height = FMath::Max(Top - Gz, 500.0f);
		// Sloped lot: a plinth down to the lowest ground under the footprint (never a gap under the walls).
		S.Foundation = Gmin < 1.0e8f ? FMath::Clamp(Gz - Gmin + 200.0f, 150.0f, 4000.0f) : 150.0f;
		// Real windows exactly where the map block's painted ones were.
		if (Rec.OSz > 0.0f && AnimeWindowGrid(AnimeKindOfMat(S.Facade), Rec.Ox, Rec.Oy, Rec.OSz, S))
		{
			S.WinZ0 = Rec.OBot - Gz;
		}
		const FVector Origin(C.X, C.Y, Gz);
		auto ToW = [&](const FVector& L) { return Origin + Rot.RotateVector(L); };

		// Street entrance: real OSM entrance first, else the clearest spot along the facade; small street props in
		// the doorway approach are cleared away.
		const float EntW = AFpvWarBuilding::EntranceWidth(S.Type);
		const float Lim = FMath::Max(0.0f, Hx - EntW * 0.5f - 160.0f);
		TArray<float> Cand = RealEnt;
		for (float F : { 0.0f, -0.3f, 0.3f, -0.6f, 0.6f, -0.85f, 0.85f })
		{
			Cand.Add(F * Lim);
		}
		auto ApproachBlocked = [&](float X)
		{
			return World->OverlapBlockingTestByChannel(ToW(FVector(X, -Hy - 270.0f, 180.0f)), Rot, ECC_WorldStatic,
				FCollisionShape::MakeBox(FVector(EntW * 0.5f, 230.0f, 130.0f)), Q);
		};
		float EX = FMath::Clamp(Cand[0], -Lim, Lim);
		bool bClear = false;
		for (float X : Cand)
		{
			X = FMath::Clamp(X, -Lim, Lim);
			if (!ApproachBlocked(X))
			{
				EX = X;
				bClear = true;
				break;
			}
		}
		if (!bClear)
		{
			// Remove small props (benches, poles, bins, kiosks) in front of the main candidate.
			const FVector Pc = ToW(FVector(EX, -Hy - 270.0f, 180.0f));
			const FBox Pb = FBox(Pc - FVector(EntW * 0.5f + 240.0f), Pc + FVector(EntW * 0.5f + 240.0f));
			for (UInstancedStaticMeshComponent* Ism : MapIsms)
			{
				if (!Ism->Bounds.GetBox().Intersect(Pb) || !Ism->GetStaticMesh())
				{
					continue;
				}
				const FVector Ext = Ism->GetStaticMesh()->GetBounds().BoxExtent;
				TArray<int32> Idx = Ism->GetInstancesOverlappingBox(Pb, true);
				Idx.Sort([](int32 A, int32 B) { return A > B; });
				for (int32 i : Idx)
				{
					FTransform Xf;
					Ism->GetInstanceTransform(i, Xf, true);
					const FVector Sz = Ext * Xf.GetScale3D().GetAbs() * 2.0;
					if (!Xf.GetScale3D().IsNearlyZero() && Sz.GetMax() < 450.0 && Sz.Z < 600.0)
					{
						HideInst(Ism, i, Xf, Rec.Removed);
						++Props;
					}
				}
			}
			bClear = !ApproachBlocked(EX);
		}
		Moved += (RealEnt.Num() == 0 && FMath::Abs(EX) > 1.0f) ? 1 : 0;
		Blocked += bClear ? 0 : 1;
		S.EntranceX = { EX };
		S.bRealEntrances = RealEnt.Num() > 0;
		for (int32 i = 1; i < RealEnt.Num() && i < 3; ++i)
		{
			S.EntranceX.Add(FMath::Clamp(RealEnt[i], -Lim, Lim));
		}
		// No windows on a side whose outside is built up (party walls, close neighbours).
		const float Hz = FMath::Max(S.Height - 450.0f, 100.0f);
		auto SideBlocked = [&](const FVector& L, const FVector& Ext)
		{
			const bool bHit = World->OverlapBlockingTestByChannel(ToW(L), Rot, ECC_WorldStatic, FCollisionShape::MakeBox(Ext), Q);
			if (bHit && bGlassShot)
			{
				TArray<FOverlapResult> Ov;
				World->OverlapMultiByChannel(Ov, ToW(L), Rot, ECC_WorldStatic, FCollisionShape::MakeBox(Ext), Q);
				FString Who;
				for (int32 i = 0; i < Ov.Num() && i < 4; ++i)
				{
					if (const UPrimitiveComponent* Pc = Ov[i].GetComponent())
					{
						Who += FString::Printf(TEXT(" %s/%s[%.0f..%.0f]"), Pc->GetOwner() ? *Pc->GetOwner()->GetName() : TEXT("?"), *Pc->GetName(), Pc->Bounds.GetBox().Min.Z - Gz, Pc->Bounds.GetBox().Max.Z - Gz);
					}
				}
				UE_LOG(LogTemp, Log, TEXT("FPV war glass shot: side blocked at local (%.0f,%.0f) H %.0f m by%s"), L.X, L.Y, Ext.Z * 0.02f, *Who);
			}
			return bHit;
		};
		// A tower side blocked only low down (tree, kiosk, podium) still gets windows above the obstruction.
		auto ResolveSide = [&](int32 Bit, int32 Idx, const FVector& Ctr, const FVector& Ext, bool bAlongX)
		{
			if (!(S.OpenMask & Bit) || !SideBlocked(FVector(Ctr.X, Ctr.Y, 350.0f + Hz * 0.5f), FVector(Ext.X, Ext.Y, Hz * 0.5f)))
			{
				return;
			}
			constexpr float Slice = 1000.0f;
			float FreeFrom = 350.0f + Hz;
			if (S.bWinGrid && Hz > 2 * Slice)
			{
				for (float Z1 = 350.0f + Hz; Z1 > 350.0f + 0.5f * Slice; Z1 -= Slice)
				{
					const float Z0s = FMath::Max(350.0f, Z1 - Slice);
					if (SideBlocked(FVector(Ctr.X, Ctr.Y, (Z0s + Z1) * 0.5f), FVector(Ext.X, Ext.Y, (Z1 - Z0s) * 0.5f)))
					{
						break;
					}
					FreeFrom = Z0s;
				}
			}
			if (FreeFrom < 350.0f + Hz - Slice * 0.5f)
			{
				S.SideMinZ[Idx] = FreeFrom;
				UE_LOG(LogTemp, Log, TEXT("FPV war: '%s' side %d windows only above %.0f m (blocked below)"), *S.Name, Idx, FreeFrom * 0.01f);
			}
			else
			{
				S.OpenMask &= ~Bit;
			}
		};
		ResolveSide(2, 1, FVector(0, Hy + 160.0f, 0), FVector(Hx - 50.0f, 60.0f, 0), true);
		ResolveSide(4, 2, FVector(-Hx - 160.0f, 0, 0), FVector(60.0f, Hy - 50.0f, 0), false);
		ResolveSide(8, 3, FVector(Hx + 160.0f, 0, 0), FVector(60.0f, Hy - 50.0f, 0), false);
		ResolveSide(1, 0, FVector(0, -Hy - 160.0f, 0), FVector(Hx - 50.0f, 60.0f, 0), true);

		FActorSpawnParameters Params;
		Params.Owner = this;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AFpvWarBuilding* B = World->SpawnActor<AFpvWarBuilding>(AFpvWarBuilding::StaticClass(), FTransform(Rot, Origin), Params);
		if (!B)
		{
			return nullptr;
		}
		const double TPreBuild = FPlatformTime::Seconds();
		B->BuildSpec(Kit, S);
		TBuildMs = (FPlatformTime::Seconds() - TPreBuild) * 1000.0;
		TPrepMs = (TPreBuild - TRemoved) * 1000.0;
		TRemoveMs = (TRemoved - T0) * 1000.0;
		if (const AFpvDronePawn* Pw = Pawn.Get())
		{
			B->FinishNear(Pw->GetActorLocation(), StageNearRadius(Pw->GetVelocityCms()));
		}
		B->bHotspot = Rng.FRand() < 0.35f;
		Buildings.Add(B);
		Rec.Live = B;
		TArray<TWeakObjectPtr<AFpvWarAgent>> Snapshot = Active;
		for (const TWeakObjectPtr<AFpvWarAgent>& Wk : Snapshot)
		{
			AFpvWarAgent* Ag = Wk.Get();
			if (Ag && !Ag->bIndoor && !Ag->bTarget && B->IsInside(Ag->GetActorLocation() + FVector(0, 0, 50.0f), -350.0f))
			{
				ReleaseAgent(Ag);
			}
		}
		UE_LOG(LogTemp, Log, TEXT("FPV war: real building %d %s '%s' (%s, %s) %.0f x %.0f m, %d floors (%d furnished), %d map parts removed, entrance %+.0f m%s%s, open %d, %d instances, %d lights%s"),
			Idx, AFpvWarBuilding::TypeName(S.Type), *S.Name, *S.OsmTag, *S.Theme, Hx * 0.02f, Hy * 0.02f, B->GetFloors(), B->GetDetailFloorCount(), Here,
			EX / 100.0f, S.bRealEntrances ? TEXT(" (OSM)") : TEXT(""), bClear ? TEXT("") : TEXT(" (approach blocked)"), S.OpenMask, B->GetInstanceCount(), B->GetLightCount(),
			RealRooms.Num() > 0 ? *FString::Printf(TEXT(", %d OSM indoor rooms"), RealRooms.Num()) : TEXT(""));
	Rec.Live = B;
	LiveRecs.Add(Idx);
	Removed += ReKillReal(Idx);   // anything still reaching into the spawned volume (audit frame)
	Rec.bBad = false;
	AFpvWarBuilding::MarkFrameBusy();
	UE_LOG(LogTemp, Log, TEXT("FPV war: stream timing in %d: remove %.1f prep %.1f build %.1f (flush %.1f) total %.1f ms, instances %d -> %d merged"), Idx, TRemoveMs, TPrepMs, TBuildMs, AFpvWarBuilding::LastFlushMs, (FPlatformTime::Seconds() - T0) * 1000.0,
		B->MergedFrom, B->MergedTo);
	UE_LOG(LogTemp, Log, TEXT("FPV war: streamed in real building %d in %.0f ms (%d parts removed, %d props cleared%s%s)"), Idx, (FPlatformTime::Seconds() - T0) * 1000.0,
		Removed, Props, Moved ? TEXT(", entrance moved") : TEXT(""), Blocked ? TEXT(", approach blocked") : TEXT(""));
	return B;
}

void AFpvWarDirector::DeactivateReal(int32 Idx)
{
	if (!RealRecs.IsValidIndex(Idx))
	{
		return;
	}
	FRealRec& Rec = RealRecs[Idx];
	const double TD0 = FPlatformTime::Seconds();
	double TDestroyMs = 0.0, TRestoreMs = 0.0;
	const bool bHadLive = Rec.Live.IsValid();
	if (AFpvWarBuilding* B = Rec.Live.Get())
	{
		TArray<TWeakObjectPtr<AFpvWarAgent>> Snapshot = Active;
		for (const TWeakObjectPtr<AFpvWarAgent>& Wk : Snapshot)
		{
			AFpvWarAgent* Ag = Wk.Get();
			if (Ag && Ag->Building.Get() == B)
			{
				ReleaseAgent(Ag);
			}
		}
		Buildings.Remove(B);
		// Hidden now (render side), destroyed on a later quiet frame (physics teardown) - see FlushGraveyard.
		B->SetActorHiddenInGame(true);
		B->CancelStaging();
		Graveyard.Add(B);
	}
	TDestroyMs = (FPlatformTime::Seconds() - TD0) * 1000.0;
	Rec.Live = nullptr;
	LiveRecs.Remove(Idx);
	TSet<UInstancedStaticMeshComponent*> Touched;
	for (int32 i = Rec.Removed.Num() - 1; i >= 0; --i)
	{
		UInstancedStaticMeshComponent* Ic = Rec.Removed[i].Comp.Get();
		if (!Ic)
		{
			continue;
		}
		RestoreInst(Rec.Removed[i]);
		if (Rec.Removed[i].Item == INDEX_NONE)
		{
			Touched.Add(Ic);
		}
	}
	for (UInstancedStaticMeshComponent* Ic : Touched)
	{
		Ic->UpdateBounds();   // the re-kill of live neighbours tests component bounds first
	}
	Rec.Removed.Reset();
	for (const FHiddenMesh& H : Rec.Hidden)
	{
		if (UStaticMeshComponent* Sm = H.Comp.Get())
		{
			Sm->SetCollisionEnabled(H.Collision);
			Sm->SetVisibility(H.bVisible);
		}
	}
	Rec.Hidden.Reset();
	TRestoreMs = (FPlatformTime::Seconds() - TD0) * 1000.0 - TDestroyMs;
	ON_SCOPE_EXIT { if (bHadLive) UE_LOG(LogTemp, Log, TEXT("FPV war: stream timing out %d: destroy %.1f restore %.1f total %.1f ms"), Idx, TDestroyMs, TRestoreMs, (FPlatformTime::Seconds() - TD0) * 1000.0); };
	// Restored parts that reach into a still-live neighbour go again (keeps the result order-independent).
	const float Ri = FMath::Sqrt(Rec.Hx * Rec.Hx + Rec.Hy * Rec.Hy);
	const FVector RecC = Rec.C;
	TArray<int32> LiveNow = LiveRecs.Array();
	for (int32 j : LiveNow)
	{
		const FRealRec& O = RealRecs[j];
		if (j != Idx && O.Live.IsValid() && FVector::Dist2D(O.C, RecC) < Ri + FMath::Sqrt(O.Hx * O.Hx + O.Hy * O.Hy) + 1200.0f)
		{
			ReKillReal(j);
		}
	}
}

void AFpvWarDirector::HideInst(UInstancedStaticMeshComponent* Ism, int32 Item, const FTransform& Xf, TArray<FRemovedInst>& Into)
{
	if (!Ism || !Ism->IsValidInstance(Item))
	{
		return;
	}
	FRemovedInst R;
	R.Comp = Ism;
	R.Xf = Xf;
	R.Item = Item;
	Into.Add(R);
	FTransform Z = Xf;
	Z.SetScale3D(FVector::ZeroVector);
	Ism->UpdateInstanceTransform(Item, Z, true, false, true);
}

void AFpvWarDirector::RestoreInst(const FRemovedInst& R)
{
	UInstancedStaticMeshComponent* Ic = R.Comp.Get();
	if (!Ic)
	{
		return;
	}
	if (R.Item != INDEX_NONE && Ic->IsValidInstance(R.Item))
	{
		Ic->UpdateInstanceTransform(R.Item, R.Xf, true, false, true);
	}
	else
	{
		Ic->AddInstance(R.Xf, true);
	}
}

void AFpvWarDirector::FlushGraveyard(bool bAll)
{
	for (int32 i = Graveyard.Num() - 1; i >= 0; --i)
	{
		AFpvWarBuilding* B = Graveyard[i];
		Graveyard.RemoveAt(i);
		if (IsValid(B))
		{
			B->Destroy();
			if (!bAll)
			{
				return;
			}
		}
	}
}

float AFpvWarDirector::StageNearRadius(const FVector& Vel)
{
	return FMath::Max(1200.0f, static_cast<float>(Vel.Size()) * 0.3f + 300.0f);
}

TArray<UInstancedStaticMeshComponent*> AFpvWarDirector::CachedMapIsms()
{
	UWorld* World = GetWorld();
	const double Now = FPlatformTime::Seconds();
	if (MapIsmCache.Num() == 0 || Now - MapIsmCacheTime > 3.0)
	{
		MapIsmCache.Reset();
		MapIsmCacheTime = Now;
		for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
		{
			UInstancedStaticMeshComponent* Ic = *It;
			if (!IsValid(Ic) || Ic->GetWorld() != World || !Ic->IsRegistered())
			{
				continue;
			}
			const AActor* O = Ic->GetOwner();
			if (O && (O == this || O->IsA<AFpvWarBuilding>() || O->IsA<AFpvWarAgent>() || O->IsA<AFpvWarFx>() || O->IsA<AFpvWarBeacon>() || O->IsA<AFpvDronePawn>()))
			{
				continue;
			}
			MapIsmCache.Add(Ic);
		}
	}
	TArray<UInstancedStaticMeshComponent*> Out;
	Out.Reserve(MapIsmCache.Num());
	for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& W : MapIsmCache)
	{
		UInstancedStaticMeshComponent* Ic = W.Get();
		if (IsValid(Ic) && Ic->IsRegistered() && Ic->GetInstanceCount() > 0)
		{
			Out.Add(Ic);
		}
	}
	return Out;
}

int32 AFpvWarDirector::ReKillReal(int32 Idx)
{
	UWorld* World = GetWorld();
	if (!World || !RealRecs.IsValidIndex(Idx))
	{
		return 0;
	}
	FRealRec& Rec = RealRecs[Idx];
	const FVector C = Rec.C;
	const float Hx = Rec.Hx, Hy = Rec.Hy;
	float Ground = Rec.Ground, Top = Rec.Top;
	FQuat Rot = FRotator(0.0f, Rec.Yaw, 0.0f).Quaternion();
	if (const AFpvWarBuilding* LiveB = Rec.Live.Get())
	{
		// Same frame the audit uses: the spawned building's actual base and height.
		Ground = static_cast<float>(LiveB->GetActorLocation().Z);
		Top = FMath::Max(Top, Ground + LiveB->GetSpec().Height);
		Rot = LiveB->GetActorQuat();
	}
	const float Rr = FMath::Sqrt(Hx * Hx + Hy * Hy) + 400.0f;
	const FBox Bx(FVector(C.X - Rr, C.Y - Rr, Ground - 600.0f), FVector(C.X + Rr, C.Y + Rr, Top + 3000.0f));
	const FVector Cz(C.X, C.Y, 0.0f);
	int32 N = 0;
	for (UInstancedStaticMeshComponent* Ism : CachedMapIsms())
	{
		if (!Ism->Bounds.GetBox().Intersect(Bx))
		{
			continue;
		}
		TArray<int32> Idx2 = Ism->GetInstancesOverlappingBox(Bx, true);
		// Instances re-added this frame (a neighbour swapped out) sit at the end and may not be in a hierarchical
		// component's cluster tree yet: always test the tail too.
		for (int32 t = FMath::Max(0, Ism->GetInstanceCount() - 64); t < Ism->GetInstanceCount(); ++t)
		{
			Idx2.AddUnique(t);
		}
		const FBox MeshBox = Ism->GetStaticMesh() ? Ism->GetStaticMesh()->GetBounds().GetBox() : FBox(FVector(-50.0), FVector(50.0));
		TArray<int32> Kill;
		TArray<FTransform> KillXf;
		for (int32 i : Idx2)
		{
			FTransform Xf;
			if (!Ism->GetInstanceTransform(i, Xf, true) || Xf.GetScale3D().IsNearlyZero())
			{
				continue;
			}
			const FVector L = Xf.GetLocation();
			bool bKill = Rec.Centers.ContainsByPredicate([&](const FVector& Cc) { return FVector::DistSquared(L, Cc) < 36.0; });
			if (!bKill)
			{
				const FVector Wc = Xf.TransformPosition(MeshBox.GetCenter());
				const FVector He = MeshBox.GetExtent() * Xf.GetScale3D().GetAbs();
				const float Zlo = static_cast<float>(Wc.Z - He.Z), Zhi = static_cast<float>(Wc.Z + He.Z);
				if (Zhi < Ground + 100.0f || Zlo > Top + 3000.0f)
				{
					continue;
				}
				const FVector Lc = Rot.UnrotateVector(Wc - Cz);
				const FVector Ax = Rot.UnrotateVector(Xf.GetRotation().GetAxisX()), Ay = Rot.UnrotateVector(Xf.GetRotation().GetAxisY());
				bKill = ObbOverlap(Lc, Ax, Ay, He, Hx, Hy, Zlo, Zhi, Ground, Top) && !IsStackedMain(Idx, L);
			}
			if (bKill)
			{
				Kill.Add(i);
				KillXf.Add(Xf);
			}
		}
		TArray<int32> Order;
		for (int32 i = 0; i < Kill.Num(); ++i) { Order.Add(i); }
		Order.Sort([&](int32 A, int32 B) { return Kill[A] > Kill[B]; });
		for (int32 o : Order)
		{
			HideInst(Ism, Kill[o], KillXf[o], Rec.Removed);
			++N;
		}
	}
	return N;
}

int32 AFpvWarDirector::RealRecordOf(const AFpvWarBuilding* B) const
{
	for (int32 i = 0; B && i < RealRecs.Num(); ++i)
	{
		if (RealRecs[i].Live.Get() == B)
		{
			return i;
		}
	}
	return INDEX_NONE;
}

int32 AFpvWarDirector::LiveRealCount() const
{
	int32 N = 0;
	for (const FRealRec& R : RealRecs)
	{
		N += R.Live.IsValid() ? 1 : 0;
	}
	return N;
}

bool AFpvWarDirector::IsStackedMain(int32 Idx, const FVector& L) const
{
	// The main block of another enterable building standing on this one's roof (tower on a podium): never cut away.
	if (!RealRecs.IsValidIndex(Idx))
	{
		return false;
	}
	const float MyTop = RealRecs[Idx].Top;
	TArray<int32> Near;
	GatherRecs(L, 2000.0f, Near);
	for (int32 j : Near)
	{
		const FRealRec& O = RealRecs[j];
		if (j != Idx && O.OSz > 0.0f && O.OBot >= MyTop - 300.0f && FMath::Abs(O.Ox - L.X) < 6.0 && FMath::Abs(O.Oy - L.Y) < 6.0
			&& FMath::Abs(O.OBot + O.OSz * 0.5f - L.Z) < 10.0)
		{
			return true;
		}
	}
	return false;
}

void AFpvWarDirector::GridAdd(int32 Idx)
{
	const FVector& P = RealRecs[Idx].C;
	RecGrid.FindOrAdd(FIntPoint(FMath::FloorToInt(P.X / 10000.0), FMath::FloorToInt(P.Y / 10000.0))).Add(Idx);
}

void AFpvWarDirector::GatherRecs(const FVector& P, float R, TArray<int32>& Out) const
{
	const int32 X0 = FMath::FloorToInt((P.X - R) / 10000.0), X1 = FMath::FloorToInt((P.X + R) / 10000.0);
	const int32 Y0 = FMath::FloorToInt((P.Y - R) / 10000.0), Y1 = FMath::FloorToInt((P.Y + R) / 10000.0);
	for (int32 X = X0; X <= X1; ++X)
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			if (const TArray<int32>* L = RecGrid.Find(FIntPoint(X, Y)))
			{
				for (int32 i : *L)
				{
					if (FVector::Dist2D(RealRecs[i].C, P) < R + FMath::Max(RealRecs[i].Hx, RealRecs[i].Hy))
					{
						Out.Add(i);
					}
				}
			}
		}
	}
}

bool AFpvWarDirector::IsMapIsm(const UInstancedStaticMeshComponent* Ic) const
{
	const AActor* O = Ic ? Ic->GetOwner() : nullptr;
	return IsValid(Ic) && Ic->GetWorld() == GetWorld() && Ic->IsRegistered() && Ic->GetInstanceCount() > 0
		&& !(O && (O == this || O->IsA<AFpvWarBuilding>() || O->IsA<AFpvWarAgent>() || O->IsA<AFpvWarFx>() || O->IsA<AFpvWarBeacon>() || O->IsA<APawn>()));
}

void AFpvWarDirector::ApplyMapFixups()
{
	UWorld* World = GetWorld();
	if (!World || FixupsMap == MapName)
	{
		return;
	}
	FixupsMap = MapName;
	FixupsListed = FixupsApplied = 0;
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("WarData"), FString::Printf(TEXT("Fixups_%s.txt"), *MapName));
	TArray<FString> Lines;
	if (!FPaths::FileExists(Path) || !FFileHelper::LoadFileToStringArray(Lines, *Path) || Lines.Num() < 2 || !Lines[0].StartsWith(TEXT("FPVFIXUPS")))
	{
		return;
	}
	struct FFix { FVector P; float Nz; float Nsz; bool bRemove; bool bDone; };
	TArray<FFix> Fix;
	TMap<FIntPoint, TArray<int32>> Grid;
	for (int32 l = 2; l < Lines.Num(); ++l)
	{
		TArray<FString> T;
		Lines[l].ParseIntoArrayWS(T);
		if (T.Num() < 6)
		{
			continue;
		}
		FFix F{ FVector(FCString::Atof(*T[1]), FCString::Atof(*T[2]), FCString::Atof(*T[3])), FCString::Atof(*T[4]), FCString::Atof(*T[5]), T[0] == TEXT("X"), false };
		Grid.FindOrAdd(FIntPoint(FMath::FloorToInt(F.P.X / 1000.0), FMath::FloorToInt(F.P.Y / 1000.0))).Add(Fix.Num());
		Fix.Add(F);
	}
	FixupsListed = Fix.Num();
	const double T0 = FPlatformTime::Seconds();
	int32 Ext = 0, Rem = 0;
	for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
	{
		UInstancedStaticMeshComponent* Ism = *It;
		if (!IsMapIsm(Ism))
		{
			continue;
		}
		const FBox MeshBox = Ism->GetStaticMesh() ? Ism->GetStaticMesh()->GetBounds().GetBox() : FBox(FVector(-50.0), FVector(50.0));
		TArray<int32> Kill;
		for (int32 i = 0; i < Ism->GetInstanceCount(); ++i)
		{
			FTransform Xf;
			if (!Ism->GetInstanceTransform(i, Xf, true))
			{
				continue;
			}
			const FVector L = Xf.GetLocation();
			const TArray<int32>* Cell = Grid.Find(FIntPoint(FMath::FloorToInt(L.X / 1000.0), FMath::FloorToInt(L.Y / 1000.0)));
			if (!Cell)
			{
				continue;
			}
			for (int32 f : *Cell)
			{
				FFix& F = Fix[f];
				if (F.bDone || FVector::DistSquared(F.P, L) > 36.0)
				{
					continue;
				}
				F.bDone = true;
				++FixupsApplied;
				if (F.bRemove)
				{
					Kill.Add(i);
					++Rem;
				}
				else
				{
					FVector S3 = Xf.GetScale3D();
					const double Mz = FMath::Max(MeshBox.GetSize().Z, 1.0);
					S3.Z = F.Nsz / Mz;
					Xf.SetScale3D(S3);
					Xf.SetLocation(FVector(L.X, L.Y, F.Nz - MeshBox.GetCenter().Z * S3.Z));
					Ism->UpdateInstanceTransform(i, Xf, true, false, true);
					++Ext;
				}
				break;
			}
		}
		Kill.Sort([](int32 A, int32 B) { return A > B; });
		for (int32 i : Kill)
		{
			Ism->RemoveInstance(i);
		}
		if (Kill.Num() > 0 || Ext > 0)
		{
			Ism->MarkRenderStateDirty();
		}
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: map fixups on %s: %d of %d floating building parts fixed (%d extended down to their support, %d removed) in %.0f ms"),
		*MapName, FixupsApplied, FixupsListed, Ext, Rem, (FPlatformTime::Seconds() - T0) * 1000.0);
}

int32 AFpvWarDirector::RecordForInstance(UInstancedStaticMeshComponent* Ism, int32 Item, bool bMakeDynamic)
{
	UWorld* World = GetWorld();
	FTransform Xf;
	if (!World || !Ism || !Ism->GetInstanceTransform(Item, Xf, true))
	{
		return INDEX_NONE;
	}
	const FVector L = Xf.GetLocation();
	TArray<int32> Near;
	GatherRecs(L, 3000.0f, Near);
	for (int32 i : Near)
	{
		for (const FVector& Cc : RealRecs[i].Centers)
		{
			if (FVector::DistSquared(Cc, L) < 36.0)
			{
				return i;
			}
		}
	}
	for (int32 i : Near)
	{
		const FRealRec& R = RealRecs[i];
		const FVector Lc = FRotator(0.0f, R.Yaw, 0.0f).Quaternion().UnrotateVector(FVector(L.X - R.C.X, L.Y - R.C.Y, 0.0));
		if (FMath::Abs(Lc.X) < R.Hx + 50.0f && FMath::Abs(Lc.Y) < R.Hy + 50.0f && L.Z < R.Top + 100.0f && L.Z > R.Glo - 300.0f)
		{
			return i;
		}
	}
	if (!bMakeDynamic)
	{
		return INDEX_NONE;
	}
	// Not listed by the exporter: make an enterable twin for this block right now (ground-standing facade boxes only).
	const UStaticMesh* Mesh = Ism->GetStaticMesh();
	const FBox MeshBox = Mesh ? Mesh->GetBounds().GetBox() : FBox(FVector(0.0), FVector(0.0));
	if (!Mesh || !MeshBox.GetExtent().Equals(FVector(50.0), 3.0) || !MeshBox.GetCenter().Equals(FVector::ZeroVector, 3.0) || !IsFacadeKind(AnimeKindOfMat(Ism->GetMaterial(0))))
	{
		return INDEX_NONE;
	}
	const FRotator Rr = Xf.Rotator();
	const FVector He = MeshBox.GetExtent() * Xf.GetScale3D().GetAbs();
	if (FMath::Abs(Rr.Pitch) > 2.0f || FMath::Abs(Rr.Roll) > 2.0f || FMath::Min(He.X, He.Y) < 250.0f || FMath::Max(He.X, He.Y) > 13000.0f || He.Z < 150.0f || He.Z > 35000.0f)
	{
		return INDEX_NONE;
	}
	const float Bot = static_cast<float>(L.Z - He.Z);
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarDynRec), false, Pawn.Get());
	Q.AddIgnoredComponent(Ism);
	FHitResult G;
	if (!World->LineTraceSingleByChannel(G, FVector(L.X, L.Y, Bot + 300.0f), FVector(L.X, L.Y, Bot - 600.0f), ECC_WorldStatic, Q))
	{
		return INDEX_NONE;   // nothing under it: an elevated part, not a building
	}
	// Never a twin inside / through another one: the footprint must stay clear of listed buildings...
	const FQuat Qr = FRotator(0.0f, Rr.Yaw, 0.0f).Quaternion();
	for (int32 a = -2; a <= 2; ++a)
	{
		for (int32 b = -2; b <= 2; ++b)
		{
			const FVector Pt = L + Qr.RotateVector(FVector(a * 0.5 * (He.X - 40.0), b * 0.5 * (He.Y - 40.0), 0.0));
			for (int32 i : Near)
			{
				const FRealRec& R = RealRecs[i];
				const FVector Lc = FRotator(0.0f, R.Yaw, 0.0f).Quaternion().UnrotateVector(FVector(Pt.X - R.C.X, Pt.Y - R.C.Y, 0.0));
				if (FMath::Abs(Lc.X) < R.Hx - 30.0f && FMath::Abs(Lc.Y) < R.Hy - 30.0f)
				{
					return INDEX_NONE;
				}
			}
		}
	}
	// ...and of neighbouring map blocks reaching into it (those would be cut away when the twin spawns).
	{
		TArray<FOverlapResult> Ov;
		FCollisionQueryParams Qo(SCENE_QUERY_STAT(FpvWarDynOverlap), false, Pawn.Get());
		World->OverlapMultiByChannel(Ov, L, Qr, ECC_WorldStatic, FCollisionShape::MakeBox(FVector(FMath::Max(He.X - 80.0, 50.0), FMath::Max(He.Y - 80.0, 50.0), FMath::Max(He.Z - 150.0, 50.0))), Qo);
		for (const FOverlapResult& O : Ov)
		{
			UInstancedStaticMeshComponent* Oi = Cast<UInstancedStaticMeshComponent>(O.GetComponent());
			if (!Oi || !IsMapIsm(Oi) || (Oi == Ism && O.ItemIndex == Item) || O.ItemIndex == INDEX_NONE)
			{
				continue;
			}
			FTransform Ox;
			if (Oi->GetInstanceTransform(O.ItemIndex, Ox, true))
			{
				const FVector Lc = Qr.UnrotateVector(Ox.GetLocation() - L);
				const FVector Oe = FVector(50.0) * Ox.GetScale3D().GetAbs();
				if ((FMath::Abs(Lc.X) > He.X || FMath::Abs(Lc.Y) > He.Y) && FMath::Min(Oe.X, Oe.Y) > 150.0 && Oe.Z > 200.0)
				{
					return INDEX_NONE;
				}
			}
		}
	}
	FRealRec Rec;
	Rec.S = MakeShared<FFpvWarBuildingSpec>();
	FFpvWarBuildingSpec& S = *Rec.S;
	const float Hgt = static_cast<float>(2.0 * He.Z);
	S.Type = Hgt > 2600.0f ? EFpvWarBuildingType::Office : (Hgt > 900.0f ? EFpvWarBuildingType::Apartment : EFpvWarBuildingType::Shop);
	S.OsmTag = TEXT("map_block");
	S.Theme = TEXT("generic");
	S.Primary = FLinearColor(0.6f, 0.6f, 0.6f);
	S.Secondary = FLinearColor(0.3f, 0.3f, 0.3f);
	S.Accent = FLinearColor(0.8f, 0.5f, 0.2f);
	if (Near.Num() > 0)
	{
		const FFpvWarBuildingSpec& N = *RealRecs[Near[0]].S;
		S.Theme = N.Theme;
		S.Primary = N.Primary;
		S.Secondary = N.Secondary;
		S.Accent = N.Accent;
	}
	S.OpenMask = 15;
	S.Half = FVector2D(He.X, He.Y);
	S.bReal = true;
	S.Seed = static_cast<int32>(GetTypeHash(MapName) ^ (RealRecs.Num() * 7919 + 17)) & 0x3fffffff;
	Rec.C = FVector(L.X, L.Y, 0.0);
	Rec.Yaw = Rr.Yaw;
	Rec.Hx = He.X;
	Rec.Hy = He.Y;
	Rec.Ground = FMath::Max(static_cast<float>(G.ImpactPoint.Z), Bot);
	Rec.Glo = static_cast<float>(G.ImpactPoint.Z);
	Rec.Top = static_cast<float>(L.Z + He.Z);
	Rec.Centers.Add(L);
	Rec.Ox = L.X;
	Rec.Oy = L.Y;
	Rec.OBot = Bot;
	Rec.OSz = Hgt;
	Rec.bDynamic = true;
	const int32 Idx = RealRecs.Add(MoveTemp(Rec));
	GridAdd(Idx);
	++DynamicMade;
	UE_LOG(LogTemp, Log, TEXT("FPV war: dynamic real building %d for unlisted map block %s/%d (%.0f x %.0f x %.0f m)"), Idx, *Ism->GetName(), Item, He.X * 0.02, He.Y * 0.02, Hgt * 0.01);
	return Idx;
}

bool AFpvWarDirector::ConvertAtHit(const FHitResult& Hit)
{
	UInstancedStaticMeshComponent* Ism = Cast<UInstancedStaticMeshComponent>(Hit.GetComponent());
	if (!bRealBuildings || RealRecs.Num() == 0 || !Ism || Hit.Item == INDEX_NONE || !IsMapIsm(Ism) || LastConvertFrame == GFrameCounter)
	{
		return false;
	}
	LastConvertFrame = GFrameCounter;
	const int32 Idx = RecordForInstance(Ism, Hit.Item, true);
	if (Idx == INDEX_NONE || RealRecs[Idx].bBad || RealRecs[Idx].Live.IsValid())
	{
		return false;
	}
	const double T0 = FPlatformTime::Seconds();
	if (!ActivateReal(Idx))
	{
		return false;
	}
	++HitConverts;
	UE_LOG(LogTemp, Log, TEXT("FPV war: blade hit converted map block into real building %d in %.0f ms"), Idx, (FPlatformTime::Seconds() - T0) * 1000.0);
	return true;
}

int32 AFpvWarDirector::StreamRealBuildings(const FVector& Around, int32 MaxSwaps, const FVector& Vel)
{
	LastStreamCenter = Around;
	if (RealRecs.Num() == 0)
	{
		return 0;
	}
	AFpvWarBuilding::StageFocus = Around;
	// Pinned: the building holding the live indoor target.
	int32 Pinned = INDEX_NONE;
	if (const AFpvWarAgent* T = Target.Get())
	{
		if (T->bIndoor && !T->bWreck)
		{
			Pinned = RealRecordOf(T->Building.Get());
		}
	}
	// Velocity lookahead: rank by where the quad will be in the next few seconds, not where it is.
	const FVector V2(Vel.X, Vel.Y, 0.0);
	const float Speed = static_cast<float>(V2.Size());
	const FVector Dir = Speed > 1.0f ? V2 / Speed : FVector::ZeroVector;
	const float Reach = FMath::Min(Speed * 3.0f, 25000.0f);
	TArray<int32> Cand;
	GatherRecs(Around + Dir * Reach * 0.5f, StreamOut * 1.5f + Reach * 0.5f, Cand);
	TSet<int32> Seen;
	Seen.Append(Cand);
	for (int32 i : LiveRecs)
	{
		if (!Seen.Contains(i)) { Cand.Add(i); Seen.Add(i); }
	}
	// The block straight ahead (about to be hit / flown into) is a must-have, listed or not.
	int32 Ahead = INDEX_NONE;
	if (Speed > 500.0f && GetWorld())
	{
		FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarAhead), false, Pawn.Get());
		FHitResult H;
		const FVector To = Around + Dir * FMath::Clamp(Speed * 2.5f, 3000.0f, 20000.0f) + FVector(0, 0, Vel.Z * 1.5f);
		if (GetWorld()->SweepSingleByChannel(H, Around, To, FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(150.0f), Q))
		{
			UInstancedStaticMeshComponent* Hi = Cast<UInstancedStaticMeshComponent>(H.GetComponent());
			if (Hi && H.Item != INDEX_NONE && IsMapIsm(Hi))
			{
				Ahead = RecordForInstance(Hi, H.Item, true);
				if (Ahead != INDEX_NONE && !Seen.Contains(Ahead))
				{
					Cand.Add(Ahead);
					Seen.Add(Ahead);
				}
			}
		}
	}
	static const float Ts[] = { 0.6f, 1.2f, 2.0f, 3.0f };
	TArray<TPair<float, int32>> Order;
	Order.Reserve(Cand.Num());
	for (int32 i : Cand)
	{
		const FRealRec& R = RealRecs[i];
		if (R.bBad && !R.Live.IsValid())
		{
			continue;
		}
		const float Rad = FMath::Max(R.Hx, R.Hy);
		float D = static_cast<float>(FVector::Dist2D(R.C, Around)) - Rad;
		for (float T : Ts)
		{
			if (Speed * T > 200.0f)
			{
				D = FMath::Min(D, static_cast<float>(FVector::Dist2D(R.C, Around + V2 * T)) - Rad + T * 1500.0f);
			}
		}
		if (D < StreamOut * 1.5f || R.Live.IsValid())
		{
			Order.Add(TPair<float, int32>(D, i));
		}
	}
	Order.Sort([](const TPair<float, int32>& A, const TPair<float, int32>& B) { return A.Key < B.Key || (A.Key == B.Key && A.Value < B.Value); });
	const int32 K = StreamCap();
	StreamK = K;
	const bool bFull = MaxSwaps >= 1000;
	// Nearest K inside the radius; live ones stay until they leave the (larger) hysteresis radius / rank.
	TSet<int32> Want;
	TArray<int32> WantOrder;
	for (int32 r = 0; r < Order.Num(); ++r)
	{
		const FRealRec& R = RealRecs[Order[r].Value];
		const bool bLive = R.Live.IsValid();
		// (a full rebuild - teleport / restart - takes exactly the nearest K, no hysteresis: same place, same set)
		if ((Order[r].Key < StreamIn && WantOrder.Num() < K) || (bLive && !bFull && Order[r].Key < StreamOut && r < K + 2))
		{
			Want.Add(Order[r].Value);
			WantOrder.Add(Order[r].Value);
		}
	}
	for (int32 Must : { Ahead, Pinned })
	{
		if (Must != INDEX_NONE && !Want.Contains(Must))
		{
			Want.Add(Must);
			WantOrder.Insert(Must, 0);
		}
		else if (Must != INDEX_NONE)
		{
			WantOrder.Remove(Must);
			WantOrder.Insert(Must, 0);
		}
	}
	int32 Swaps = 0;
	// The must-have first (it may be seconds away), then make room, then the rest.
	if (Ahead != INDEX_NONE && !RealRecs[Ahead].Live.IsValid() && !RealRecs[Ahead].bBad && MaxSwaps > 0)
	{
		ActivateReal(Ahead);
		++Swaps;
	}
	TArray<int32> LiveNow = LiveRecs.Array();
	bool bDeact = false;
	for (int32 i : LiveNow)
	{
		if (Swaps >= MaxSwaps)
		{
			break;
		}
		if (RealRecs[i].Live.IsValid() && !Want.Contains(i))
		{
			DeactivateReal(i);
			bDeact = true;
			++Swaps;
		}
	}
	if (bDeact && bFull)
	{
		// anything a removed twin put back (map parts, scatter, moved props) that reaches into a live one goes again
		// (streaming: DeactivateReal already re-kills the neighbours its restored parts can reach; in-place restore keeps
		// indices, so only a full rebuild needs the sweep over every live twin)
		for (int32 i : LiveRecs.Array())
		{
			ReKillReal(i);
		}
	}
	for (int32 i : WantOrder)
	{
		if (Swaps >= MaxSwaps)
		{
			break;
		}
		if (!RealRecs[i].Live.IsValid() && !RealRecs[i].bBad)
		{
			ActivateReal(i);
			++Swaps;
		}
	}
	bRealBuildings = RealRecs.Num() > 0;
	return Swaps;
}

bool AFpvWarDirector::ConvertRealBuildings()
{
	if (!LoadRealRecords())
	{
		return false;
	}
	ApplyMapFixups();
	const double T0 = FPlatformTime::Seconds();
	FVector Around = Pawn.IsValid() ? Pawn->GetActorLocation() : ZoneCenter;
	FString ShotAt;
	if (bShotMode && FParse::Value(FCommandLine::Get(), TEXT("FpvWarShotAt="), ShotAt))
	{
		// -FpvWarShotAt=X,Y (metres, map coordinates = UE cm / 100): screenshot tour around that spot.
		FString Sx, Sy;
		if (ShotAt.Split(TEXT(","), &Sx, &Sy))
		{
			Around = FVector(FCString::Atof(*Sx) * 100.0, FCString::Atof(*Sy) * 100.0, Around.Z);
			ShotCenter = Around;
			bShotAt = true;
		}
	}
	if (bGlassShot)
	{
		// -FpvWarShotGlass: screenshot tour of the tallest glass curtain-wall towers near the spawn.
		struct FGlassCand { UInstancedStaticMeshComponent* Ism; int32 Item; FVector L; float Score; };
		TArray<FGlassCand> Cands;
		for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
		{
			UInstancedStaticMeshComponent* Ism = *It;
			const UStaticMesh* Mesh = Ism ? Ism->GetStaticMesh() : nullptr;
			if (!IsMapIsm(Ism) || !Ism->IsVisible() || !Mesh || !Mesh->GetBounds().GetBox().GetExtent().Equals(FVector(50.0), 3.0)
				|| AnimeKindOfMat(Ism->GetMaterial(0)) < 4.5f || AnimeKindOfMat(Ism->GetMaterial(0)) > 5.5f)
			{
				continue;
			}
			for (int32 i = 0; i < Ism->GetInstanceCount(); ++i)
			{
				FTransform Xf;
				if (!Ism->GetInstanceTransform(i, Xf, true) || Xf.GetScale3D().IsNearlyZero())
				{
					continue;
				}
				const FVector He = FVector(50.0) * Xf.GetScale3D().GetAbs();
				if (He.Z < 2500.0 || FMath::Min(He.X, He.Y) < 500.0 || FMath::Max(He.X, He.Y) > 6000.0)
				{
					continue;
				}
				Cands.Add({ Ism, i, Xf.GetLocation(), static_cast<float>(FVector::Dist2D(Xf.GetLocation(), Around)) - static_cast<float>(He.Z) * 4.0f });
			}
		}
		Cands.Sort([](const FGlassCand& A, const FGlassCand& B) { return A.Score < B.Score; });
		int32 Made = 0;
		for (const FGlassCand& Cd : Cands)
		{
			if (Made >= 4)
			{
				break;
			}
			if (Made == 0)
			{
				Around = Cd.L;
				ShotCenter = Around;
			}
			if (FVector::Dist2D(Cd.L, Around) > 60000.0f)
			{
				continue;
			}
			const int32 Ri = RecordForInstance(Cd.Ism, Cd.Item, true);
			if (Ri != INDEX_NONE && !RealRecs[Ri].bBad && !RealRecs[Ri].Live.IsValid() && ActivateReal(Ri))
			{
				++Made;
			}
		}
		UE_LOG(LogTemp, Log, TEXT("FPV war glass shot: %d glass tower candidates, %d twins made"), Cands.Num(), Made);
	}
	else
	{
		StreamRealBuildings(Around, 1000);
	}
	// Selftest / screenshot tour: start in the nearest built-up block (the spawn can be in a park).
	if ((bShotMode || FParse::Param(FCommandLine::Get(), TEXT("FpvWarSelfTest"))) && LiveRealCount() < StreamK && !bShotAt && !bGlassShot)
	{
		int32 Best = INDEX_NONE;
		float DenseBest = 1.0e12f;
		TArray<int32> Pool0;
		GatherRecs(Around, 200000.0f, Pool0);
		for (int32 i : Pool0)
		{
			const float D = static_cast<float>(FVector::Dist2D(RealRecs[i].C, Around));
			if (D > 200000.0f || (i % FMath::Max(1, Pool0.Num() / 3000)) != 0)
			{
				continue;
			}
			TArray<int32> Nb;
			GatherRecs(RealRecs[i].C, StreamIn, Nb);
			const int32 N = Nb.Num();
			const float DScore = D - N * 4000.0f;
			if (N >= StreamK && DScore < DenseBest)
			{
				DenseBest = DScore;
				Best = i;
			}
		}
		if (Best != INDEX_NONE)
		{
			StreamRealBuildings(RealRecs[Best].C, 1000);
		}
	}
	bRealBuildings = true;
	RealBuildingsMap = MapName;
	int32 Inst = 0, Lights = 0;
	for (AFpvWarBuilding* B : Buildings)
	{
		Inst += IsValid(B) ? B->GetInstanceCount() : 0;
		Lights += IsValid(B) ? B->GetLightCount() : 0;
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: %d of %d real buildings live around the drone on %s in %.0f ms (%d instances, %d lights)"),
		Buildings.Num(), RealRecs.Num(), *MapName, (FPlatformTime::Seconds() - T0) * 1000.0, Inst, Lights);
	return true;
}

void AFpvWarDirector::AuditRealBuildings(int32& OutOverlap, int32& OutFloating, int32 MaxLog)
{
	OutOverlap = OutFloating = 0;
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	TArray<UInstancedStaticMeshComponent*> MapIsms;
	for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
	{
		UInstancedStaticMeshComponent* Ic = *It;
		const AActor* O = Ic ? Ic->GetOwner() : nullptr;
		if (!IsValid(Ic) || Ic->GetWorld() != World || !Ic->IsRegistered() || Ic->GetInstanceCount() == 0 || !Ic->IsVisible()
			|| (O && (O == this || O->IsA<AFpvWarBuilding>() || O->IsA<AFpvWarAgent>() || O->IsA<AFpvWarFx>() || O->IsA<AFpvWarBeacon>() || O->IsA<AFpvDronePawn>())))
		{
			continue;
		}
		MapIsms.Add(Ic);
	}
	int32 Logged = 0;
	for (const FRealRec& R : RealRecs)
	{
		const AFpvWarBuilding* B = R.Live.Get();
		if (!B)
		{
			continue;
		}
		const FQuat Rot = B->GetActorQuat();
		const FVector C(R.C.X, R.C.Y, 0.0f);
		const float Gz = static_cast<float>(B->GetActorLocation().Z);
		const float Top = Gz + B->GetSpec().Height;
		const float Rr = FMath::Sqrt(R.Hx * R.Hx + R.Hy * R.Hy) + 400.0f;
		const FBox Bx(FVector(C.X - Rr, C.Y - Rr, Gz - 300.0f), FVector(C.X + Rr, C.Y + Rr, Top + 3000.0f));
		for (UInstancedStaticMeshComponent* Ism : MapIsms)
		{
			if (!Ism->Bounds.GetBox().Intersect(Bx))
			{
				continue;
			}
			const FBox MeshBox = Ism->GetStaticMesh() ? Ism->GetStaticMesh()->GetBounds().GetBox() : FBox(FVector(-50.0), FVector(50.0));
			for (int32 i : Ism->GetInstancesOverlappingBox(Bx, true))
			{
				FTransform Xf;
				if (!Ism->GetInstanceTransform(i, Xf, true) || Xf.GetScale3D().IsNearlyZero())
				{
					continue;
				}
				const FVector Wc = Xf.TransformPosition(MeshBox.GetCenter());
				const FVector He = MeshBox.GetExtent() * Xf.GetScale3D().GetAbs();
				const float Zlo = static_cast<float>(Wc.Z - He.Z), Zhi = static_cast<float>(Wc.Z + He.Z);
				if (Zhi < Gz + 100.0f || Zlo > Top + 3000.0f)
				{
					continue;
				}
				const FVector Lc = Rot.UnrotateVector(Wc - C);
				const FVector Ax = Rot.UnrotateVector(Xf.GetRotation().GetAxisX()), Ay = Rot.UnrotateVector(Xf.GetRotation().GetAxisY());
				// Skip ground-level street furniture outside the walls (benches, lamp bases, kerbs).
				if (!ObbOverlap(Lc, Ax, Ay, He, R.Hx, R.Hy, Zlo, Zhi, Gz, Top) || IsStackedMain(static_cast<int32>(&R - RealRecs.GetData()), Xf.GetLocation()))
				{
					continue;
				}
				const bool bInside = Zlo < Top - 100.0f && Zhi > Gz + 100.0f && FMath::Abs(Lc.X) < R.Hx && FMath::Abs(Lc.Y) < R.Hy;
				(bInside ? OutOverlap : OutFloating) += 1;
				if (Logged++ < MaxLog)
				{
					UE_LOG(LogTemp, Warning, TEXT("FPV war audit: %s '%s' %s by %s/%s inst %d (local %.0f,%.0f z %.0f..%.0f, half %.0f x %.0f)"),
						AFpvWarBuilding::TypeName(B->GetType()), *B->GetSpec().Name, bInside ? TEXT("overlapped") : TEXT("leftover fragment"),
						Ism->GetOwner() ? *Ism->GetOwner()->GetName() : TEXT("?"), *Ism->GetName(), i, Lc.X, Lc.Y, Zlo - Gz, Zhi - Gz, He.X, He.Y);
				}
			}
		}
		// Loose meshes (landmark models, street layer) through the volume.
		TArray<FOverlapResult> Ov;
		FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarAudit), false, Pawn.Get());
		Q.AddIgnoredActor(B);
		World->OverlapMultiByChannel(Ov, FVector(C.X, C.Y, (Gz + Top) * 0.5f + 50.0f), Rot, ECC_WorldStatic,
			FCollisionShape::MakeBox(FVector(FMath::Max(R.Hx - 60.0f, 50.0f), FMath::Max(R.Hy - 60.0f, 50.0f), FMath::Max((Top - Gz) * 0.5f - 100.0f, 50.0f))), Q);
		for (const FOverlapResult& O : Ov)
		{
			const UPrimitiveComponent* Pc = O.GetComponent();
			const AActor* Ow = Pc ? Pc->GetOwner() : nullptr;
			if (!Pc || Pc->IsA<UInstancedStaticMeshComponent>() || !Ow || Ow->IsA<AFpvWarBuilding>() || Ow->IsA<AFpvWarAgent>() || Ow->IsA<APawn>()
				|| Ow->IsA<AFpvWarFx>() || Ow->IsA<AFpvWarBeacon>())
			{
				continue;
			}
			++OutOverlap;
			if (Logged++ < MaxLog)
			{
				UE_LOG(LogTemp, Warning, TEXT("FPV war audit: %s '%s' overlapped by loose %s/%s"), AFpvWarBuilding::TypeName(B->GetType()), *B->GetSpec().Name, *Ow->GetName(), *Pc->GetName());
			}
		}
	}
}

void AFpvWarDirector::RestoreRealInstances()
{
	for (int32 i = 0; i < RealRecs.Num(); ++i)
	{
		DeactivateReal(i);
	}
	for (const FRemovedInst& R : RemovedInstances)
	{
		if (UInstancedStaticMeshComponent* Ic = R.Comp.Get())
		{
			Ic->AddInstance(R.Xf, true);
		}
	}
	RemovedInstances.Reset();
	for (const FHiddenMesh& H : HiddenMeshes)
	{
		if (UStaticMeshComponent* Sm = H.Comp.Get())
		{
			Sm->SetCollisionEnabled(H.Collision);
			Sm->SetVisibility(H.bVisible);
		}
	}
	HiddenMeshes.Reset();
}

void AFpvWarDirector::TickScaleShots(float Dt)
{
	// -FpvWarScaleShot: Standard 5" and Micro hovering beside the same person at chest height, from the same side camera
	// and from the drone's own FPV camera, on the street and indoors. Both drones are shot in one run, so the person, the
	// light and the camera are identical; the person's animation is frozen while they are shot.
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	AFpvDronePawn* P = Pawn.Get();
	if (!PC || !P || bPendingBuild)
	{
		return;
	}
	if (!ShotCam.IsValid())
	{
		FActorSpawnParameters Sp;
		Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ShotCam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, Sp);
		if (ShotCam.IsValid())
		{
			ShotCam->GetCameraComponent()->SetFieldOfView(50.0f);
			ShotCam->GetCameraComponent()->bConstrainAspectRatio = false;
		}
		ShotTimer = 8.0f;
		return;
	}
	ShotTimer -= Dt;
	static const TCHAR* Labels[] = { TEXT("street"), TEXT("indoor") };
	constexpr int32 Steps = 7;   // pick, standard, std side, std fpv, micro, micro side, micro fpv
	const int32 Shot = ShotStep / Steps;
	const int32 Phase = ShotStep % Steps;
	if (Shot >= UE_ARRAY_COUNT(Labels))
	{
		const int32 Saved = P->GetDroneChoice();
		P->ApplyDroneScale(Saved == 1);
		FPlatformMisc::RequestExit(false);
		return;
	}
	if (Phase == 0 && !ShotAgent.IsValid())
	{
		if (ShotTimer > 0.0f)
		{
			return;
		}
		const bool bIndoorShot = Shot == 1;
		AFpvWarAgent* Best = nullptr;
		float BestD = 1.0e18f;
		const FVector Ref = Target.IsValid() ? Target->GetActorLocation() : ZoneCenter;
		for (const TWeakObjectPtr<AFpvWarAgent>& Wk : Active)
		{
			AFpvWarAgent* A = Wk.Get();
			if (A && A->bActive && !A->bWreck && !A->bTarget && A->GetKind() == EFpvWarKind::Person && A->bIndoor == bIndoorShot && !A->bIndoorHidden)
			{
				const float D = static_cast<float>(FVector::DistSquared(A->GetActorLocation(), Ref));
				if (D < BestD)
				{
					BestD = D;
					Best = A;
				}
			}
		}
		if (!Best)
		{
			UE_LOG(LogTemp, Warning, TEXT("FPV scale shot: no %s person"), Labels[Shot]);
			ShotStep += Steps;
			return;
		}
		ShotAgent = Best;
		Best->CustomTimeDilation = 0.0f;
		ScalePinLoc = Best->GetActorLocation();
		ScalePinRot = Best->GetActorRotation();
		ShotTimer = 1.5f;
	}
	AFpvWarAgent* A = ShotAgent.Get();
	if (!A)
	{
		ShotStep = (Shot + 1) * Steps;
		return;
	}
	// Hold the person where they were picked, so both drones are shot against the same pose and camera.
	A->SetActorLocationAndRotation(ScalePinLoc, ScalePinRot);
	// Drone 80 cm to the person's right at chest height, facing them; side camera in front of the pair.
	const float Yaw = A->GetActorRotation().Yaw;
	const FQuat Q = FRotator(0.0f, Yaw, 0.0f).Quaternion();
	const float Ht = FMath::Max(A->GetHeight(), 120.0f);
	const FVector Chest = A->GetActorLocation() + FVector(0.0f, 0.0f, 0.72f * Ht);
	const FVector DronePos = Chest + Q.RotateVector(FVector(0.0f, 80.0f, 0.0f));
	P->SetBenchPose(DronePos, FRotator(-26.0f, Yaw - 90.0f, 0.0f), FVector::ZeroVector, Dt);
	const FVector Look = Chest + Q.RotateVector(FVector(0.0f, 40.0f, -0.1f * Ht));
	FVector CamLoc = Look + Q.RotateVector(FVector(250.0f, 70.0f, 15.0f));
	{
		FCollisionQueryParams Qp(SCENE_QUERY_STAT(FpvScaleShot), false, P);
		Qp.AddIgnoredActor(A);
		FHitResult Hh;
		if (World->LineTraceSingleByChannel(Hh, Look, CamLoc, ECC_Visibility, Qp))
		{
			CamLoc = Hh.ImpactPoint + (Look - CamLoc).GetSafeNormal() * 25.0f;
		}
	}
	ShotCam->SetActorLocationAndRotation(CamLoc, (Look - CamLoc).Rotation());
	const bool bFpv = Phase == 3 || Phase == 6;
	P->SetDemoSpectator(!bFpv);
	PC->SetViewTarget(bFpv ? static_cast<AActor*>(P) : static_cast<AActor*>(ShotCam.Get()));
	if (ShotTimer > 0.0f)
	{
		return;
	}
	if (Phase == 1 || Phase == 4)
	{
		P->ApplyDroneScale(Phase == 4);
	}
	else if (Phase != 0)
	{
		const FString Name = FString::Printf(TEXT("FpvScale_%s_%s_%s_%s.png"), *MapName, P->IsMicroDrone() ? TEXT("micro") : TEXT("standard"), Labels[Shot], bFpv ? TEXT("fpv") : TEXT("side"));
		FScreenshotRequest::RequestScreenshot(Name, false, false);
		UE_LOG(LogTemp, Log, TEXT("FPV scale shot: %s (drone %s, model scale %.2f, %.0f cm beside a %.0f cm person)"), *Name, *P->GetDroneName(), P->GetModelScale(),
			FVector::Dist(DronePos, Chest), Ht);
	}
	ShotTimer = (Phase == 1 || Phase == 4) ? 0.6f : 0.5f;
	++ShotStep;
	if (ShotStep % Steps == 0)
	{
		A->CustomTimeDilation = 1.0f;
		ShotAgent.Reset();
		ShotTimer = 0.5f;
	}
}

void AFpvWarDirector::TickShots(float Dt)
{
	if (bScaleShotMode)
	{
		TickScaleShots(Dt);
		return;
	}
	if (bNpcShotMode)
	{
		TickNpcShots(Dt);
		return;
	}
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC || bPendingBuild || Buildings.Num() == 0)
	{
		return;
	}
	ShotTimer -= Dt;
	if (ShotTimer > 0.0f)
	{
		return;
	}
	if (!ShotCam.IsValid())
	{
		FActorSpawnParameters Sp;
		Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ShotCam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, Sp);
		if (ShotCam.IsValid())
		{
			ShotCam->GetCameraComponent()->SetFieldOfView(75.0f);
			ShotCam->GetCameraComponent()->bConstrainAspectRatio = false;
		}
		ShotTimer = 3.0f;
		return;
	}
	TArray<AFpvWarBuilding*> Tour;
	for (AFpvWarBuilding* Tb : Buildings)
	{
		if (IsValid(Tb) && (!bGlassShot || (Tb->GetSpec().bWinCurtain && Tb->GetSpec().Height > 3000.0f)))
		{
			Tour.Add(Tb);
		}
	}
	if (bGlassShot)
	{
		Tour.Sort([](const AFpvWarBuilding& A, const AFpvWarBuilding& B) { return A.GetSpec().Height > B.GetSpec().Height; });
	}
	const int32 PerB = 3;
	const int32 Extra = bShotAt ? 4 : 0;
	const int32 Total = Extra + FMath::Min(Tour.Num(), bGlassShot ? 3 : 6) * PerB;
	const int32 Shot = ShotStep / 2;
	if (Shot >= Total)
	{
		FPlatformMisc::RequestExit(false);
		return;
	}
	if (Shot < Extra)
	{
		// -FpvWarShotAt overview: drone height above the spot, looking around the skyline (NE first).
		if (ShotStep % 2 == 0)
		{
			FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarShotGround), false, Pawn.Get());
			FHitResult G;
			double Gz = ShotCenter.Z;
			if (World->LineTraceSingleByChannel(G, FVector(ShotCenter.X, ShotCenter.Y, 100000.0), FVector(ShotCenter.X, ShotCenter.Y, -100000.0), ECC_WorldStatic, Q))
			{
				Gz = G.ImpactPoint.Z;
			}
			static const float Yaws[] = { 45.0f, 75.0f, 15.0f, 110.0f };
			const FVector Loc(ShotCenter.X, ShotCenter.Y, Gz + (Shot == 3 ? 900.0 : 2500.0));
			ShotCam->SetActorLocationAndRotation(Loc, FRotator(Shot == 3 ? 6.0f : 10.0f, Yaws[Shot], 0.0f));
			PC->SetViewTarget(ShotCam.Get());
			ShotTimer = 3.0f;
		}
		else
		{
			const FString Name = FString::Printf(TEXT("FpvShot_%s_view_%d.png"), *MapName, Shot);
			FScreenshotRequest::RequestScreenshot(Name, false, false);
			UE_LOG(LogTemp, Log, TEXT("FPV war shot: %s (%.1f fps)"), *Name, FpsAvg);
			ShotTimer = 0.8f;
		}
		++ShotStep;
		return;
	}
	const int32 Bi = (Shot - Extra) / PerB;
	AFpvWarBuilding* B = Tour.IsValidIndex(Bi) ? Tour[Bi] : nullptr;
	if (ShotStep % 2 == 0)
	{
		if (!IsValid(B))
		{
			ShotStep += 2;
			return;
		}
		const FTransform Xf = B->GetActorTransform();
		const FVector2D H = B->GetHalfSize();
		const int32 Kind = (Shot - Extra) % PerB;
		FVector Loc = Xf.TransformPosition(FVector(0.0f, -H.Y - 3500.0f, 1100.0f));
		FVector Look = Xf.TransformPosition(FVector(0.0f, 0.0f, FMath::Min(B->GetSpec().Height * 0.35f, 1500.0f)));
		const int32 WantFloor = bGlassShot ? FMath::Max(1, B->GetFloors() / 3) : FMath::Min(1, B->GetFloors() - 1);
		FVector Ns(0, -1, 0);
		if (bGlassShot)
		{
			int32 Cnt[4] = { 0, 0, 0, 0 };
			for (const FFpvWarOpening& O : B->GetOpenings())
			{
				if (O.Kind == EFpvWarOpeningKind::Window && FMath::Abs(O.Normal.Z) < 0.5f)
				{
					++Cnt[FMath::Abs(O.Normal.Y) > 0.5f ? (O.Normal.Y < 0.0f ? 0 : 1) : (O.Normal.X < 0.0f ? 2 : 3)];
				}
			}
			int32 Bs = 0;
			for (int32 i = 1; i < 4; ++i) { Bs = Cnt[i] > Cnt[Bs] ? i : Bs; }
			static const FVector Ds[4] = { FVector(0, -1, 0), FVector(0, 1, 0), FVector(-1, 0, 0), FVector(1, 0, 0) };
			Ns = Ds[Bs];
			const FVector Tg(-Ns.Y, Ns.X, 0.0f);
			const float Ht = B->GetSpec().Height;
			const float D = FMath::Clamp(Ht * 1.15f, 4000.0f, 30000.0f);
			const float Ext = FMath::Abs(Ns.X) * H.X + FMath::Abs(Ns.Y) * H.Y;
			if (Kind == 0 || Kind == 2)
			{
				// first side / height with a clear line of sight to the tower (other buildings, trees and bridges get in the way)
				FCollisionQueryParams Qs(SCENE_QUERY_STAT(FpvWarGlassShotLos), false, Pawn.Get());
				Qs.AddIgnoredActor(B);
				float GlassBest = -1.0f;
				for (int32 Si = 0; Si < 4; ++Si)
				{
					const FVector Nc = Ds[(Bs + Si) % 4];
					const FVector Tc(-Nc.Y, Nc.X, 0.0f);
					const float Ex = FMath::Abs(Nc.X) * H.X + FMath::Abs(Nc.Y) * H.Y;
					for (float Zf : { 0.5f, 0.75f, 1.0f })
					{
						for (float Dm : { 1.0f, 1.5f, 2.2f })
						{
							const FVector Lc = Kind == 0 ? Nc * (Ex + D * Dm) + FVector(0, 0, Ht * Zf) : Nc * (Ex + D * Dm * 0.6f) - Tc * D * Dm * 0.7f + FVector(0, 0, Ht * Zf);
							const FVector Lk = Kind == 0 ? Nc * Ex + FVector(0, 0, Ht * 0.45f) : FVector(0.0f, 0.0f, Ht * 0.45f);
							const FVector Pw = Xf.TransformPosition(Lc), Kw = Xf.TransformPosition(Lk);
							FHitResult Hh;
							const bool bBlocked = World->LineTraceSingleByChannel(Hh, Pw, Kw, ECC_WorldStatic, Qs);
							// also the line to a point 25% / 75% up the facade
							const FVector Kw2 = Xf.TransformPosition(Lk + FVector(0, 0, Ht * 0.3f)), Kw3 = Xf.TransformPosition(Lk - FVector(0, 0, Ht * 0.3f));
							FHitResult H2, H3;
							const bool bB2 = World->LineTraceSingleByChannel(H2, Pw, Kw2, ECC_WorldStatic, Qs);
							const bool bB3 = World->LineTraceSingleByChannel(H3, Pw, Kw3, ECC_WorldStatic, Qs);
							const float Sc = (bBlocked ? 0.0f : 2.0f) + (bB2 ? 0.0f : 1.0f) + (bB3 ? 0.0f : 1.0f) - Dm * 0.05f;
							if (Sc > GlassBest)
							{
								GlassBest = Sc;
								Loc = Pw;
								Look = Kw;
							}
						}
					}
				}
			}
		}
		for (const FFpvWarOpening& O : B->GetOpenings())
		{
			if (bGlassShot && Kind != 1)
			{
				break;
			}
			const bool bWant = Kind == 1 ? (O.Kind == EFpvWarOpeningKind::Window && O.bGlazed && O.Floor == WantFloor && (!bGlassShot || FVector::DotProduct(O.Normal, Ns) > 0.9f)) : (Kind == 2 && O.Kind == EFpvWarOpeningKind::Entrance);
			if (bWant && FMath::Abs(O.Normal.Z) < 0.5f)
			{
				const float Back = Kind == 1 ? (bGlassShot ? 1100.0f : 320.0f) : 900.0f;
				Loc = Xf.TransformPosition(O.Center + O.Normal * Back + FVector(0, 0, Kind == 1 ? 10.0f : 60.0f));
				Look = Xf.TransformPosition(O.Center - O.Normal * 800.0f);
				break;
			}
		}
		ShotCam->SetActorLocationAndRotation(Loc, (Look - Loc).Rotation());
		PC->SetViewTarget(ShotCam.Get());
		ShotTimer = 2.5f;
	}
	else
	{
		const FString Name = FString::Printf(TEXT("FpvShot_%s_%02d_%s_%d.png"), *MapName, Bi, IsValid(B) ? AFpvWarBuilding::TypeLabel(B->GetType()) : TEXT("x"), (Shot - Extra) % PerB);
		FScreenshotRequest::RequestScreenshot(Name, false, false);
		UE_LOG(LogTemp, Log, TEXT("FPV war shot: %s ('%s') %.0fx%.0fx%.0f m, %d floors, floorH %.0f, %d openings, curtain %d bay %.0f halfW %.0f"), *Name, IsValid(B) ? *B->GetSpec().Name : TEXT(""),
			IsValid(B) ? B->GetHalfSize().X * 0.02f : 0.0f, IsValid(B) ? B->GetHalfSize().Y * 0.02f : 0.0f, IsValid(B) ? B->GetSpec().Height * 0.01f : 0.0f, IsValid(B) ? B->GetFloors() : 0,
			IsValid(B) ? B->GetSpec().WinFloorH : 0.0f, IsValid(B) ? B->GetOpenings().Num() : 0, IsValid(B) && B->GetSpec().bWinCurtain ? 1 : 0, IsValid(B) ? B->GetSpec().WinBay : 0.0f, IsValid(B) ? B->GetSpec().WinHalfW : 0.0f);
		ShotTimer = 0.8f;
	}
	++ShotStep;
}

void AFpvWarDirector::TickNpcShots(float Dt)
{
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC || bPendingBuild)
	{
		return;
	}
	if (!ShotCam.IsValid())
	{
		FActorSpawnParameters Sp;
		Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ShotCam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, Sp);
		if (ShotCam.IsValid())
		{
			ShotCam->GetCameraComponent()->SetFieldOfView(55.0f);
			ShotCam->GetCameraComponent()->bConstrainAspectRatio = false;
		}
		ShotTimer = 6.0f;
		return;
	}
	// Follow the subject every frame so it stays framed while it walks.
	auto Frame = [&]()
	{
		const AFpvWarAgent* A = ShotAgent.Get();
		if (!A)
		{
			return;
		}
		const FQuat Q = FRotator(0.0f, A->GetActorRotation().Yaw, 0.0f).Quaternion();
		const FVector Base = A->GetActorLocation();
		const FVector Look = Base + ShotLookOffset;
		FVector Loc = Base + Q.RotateVector(ShotOffset);
		FCollisionQueryParams Qp(SCENE_QUERY_STAT(FpvNpcShot), false, Pawn.Get());
		Qp.AddIgnoredActor(A);
		FHitResult H;
		if (World->LineTraceSingleByChannel(H, Look, Loc, ECC_Visibility, Qp))
		{
			Loc = H.ImpactPoint + (Look - Loc).GetSafeNormal() * 30.0f;
		}
		ShotCam->SetActorLocationAndRotation(Loc, (Look - Loc).Rotation());
		PC->SetViewTarget(ShotCam.Get());
	};
	Frame();
	ShotTimer -= Dt;
	if (ShotTimer > 0.0f)
	{
		return;
	}
	// 0 named target, 1-3 street close-ups, 4 street crowd, 5-6 indoor close-ups.
	static const TCHAR* Labels[] = { TEXT("target"), TEXT("street_front"), TEXT("street_side"), TEXT("street_walk"), TEXT("crowd"), TEXT("indoor_a"), TEXT("indoor_b") };
	const int32 Total = bRosterShots ? AFpvWarAgent::NumTargetPresets() : UE_ARRAY_COUNT(Labels);
	const int32 Shot = ShotStep / 2;
	if (Shot >= Total)
	{
		FPlatformMisc::RequestExit(false);
		return;
	}
	if (bRosterShots)
	{
		// Roster tour: dress the nearest street civilian as each target character in turn, full-body close-up.
		if (ShotStep % 2 == 0)
		{
			AFpvWarAgent* Best = nullptr;
			float BestD = 1.0e18f;
			const FVector Ref = Pawn.IsValid() ? Pawn->GetActorLocation() : ZoneCenter;
			for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
			{
				AFpvWarAgent* A = W.Get();
				if (A && A->bActive && !A->bWreck && !A->bTarget && !A->bIndoor && A->IsAnimeNpc() && A->GetKind() == EFpvWarKind::Person)
				{
					const float D = static_cast<float>(FVector::DistSquared(A->GetActorLocation(), Ref));
					if (D < BestD)
					{
						BestD = D;
						Best = A;
					}
				}
			}
			if (!Best)
			{
				ShotStep += 2;
				return;
			}
			ShotAgent = Best;
			Best->DebugApplyPreset(Shot);
			ShotOffset = FVector(400.0f, 30.0f, 105.0f);
			ShotLookOffset = FVector(0.0f, 0.0f, 185.0f);   // look above the head: keeps it below the centre HUD panel
			Frame();
			ShotTimer = 1.0f;
		}
		else
		{
			FString N = AFpvWarAgent::GetPresetName(Shot);
			N = N.Replace(TEXT(" "), TEXT("_")).Replace(TEXT("("), TEXT("")).Replace(TEXT(")"), TEXT("")).Replace(TEXT("."), TEXT(""));
			FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("FpvNpcRoster_%s_%02d_%s.png"), *MapName, Shot, *N), false, false);
			UE_LOG(LogTemp, Log, TEXT("FPV npc roster shot %d: %s (%.1f fps)"), Shot, *AFpvWarAgent::GetPresetName(Shot), FpsAvg);
			ShotTimer = 0.6f;
		}
		++ShotStep;
		return;
	}
	if (ShotStep % 2 == 0)
	{
		const bool bIndoorShot = Shot >= 5;
		TArray<AFpvWarAgent*> Cand;
		const FVector Ref = Target.IsValid() ? Target->GetActorLocation() : (Pawn.IsValid() ? Pawn->GetActorLocation() : ZoneCenter);
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
		{
			AFpvWarAgent* A = W.Get();
			if (A && A->bActive && !A->bWreck && A->GetKind() == EFpvWarKind::Person && A->bIndoor == bIndoorShot && !A->bIndoorHidden && (Shot == 0) == A->bTarget)
			{
				Cand.Add(A);
			}
		}
		Cand.Sort([&](const AFpvWarAgent& X, const AFpvWarAgent& Y) { return FVector::DistSquared(X.GetActorLocation(), Ref) < FVector::DistSquared(Y.GetActorLocation(), Ref); });
		if (Cand.Num() == 0 && Shot == 0 && Target.IsValid())
		{
			Cand.Add(Target.Get());
		}
		if (Cand.Num() == 0)
		{
			UE_LOG(LogTemp, Warning, TEXT("FPV npc shot %s: no subject"), Labels[Shot]);
			ShotStep += 2;
			return;
		}
		const int32 PickIdx = Shot >= 1 && Shot <= 3 ? FMath::Min(Shot - 1, Cand.Num() - 1) : (Shot == 6 ? FMath::Min(1, Cand.Num() - 1) : 0);
		ShotAgent = Cand[PickIdx];
		switch (Shot)
		{
		case 0: ShotOffset = FVector(300.0f, 120.0f, 150.0f); ShotLookOffset = FVector(0.0f, 0.0f, 110.0f); break;
		case 1: ShotOffset = FVector(220.0f, 40.0f, 150.0f); ShotLookOffset = FVector(0.0f, 0.0f, 120.0f); break;
		case 2: ShotOffset = FVector(120.0f, 220.0f, 140.0f); ShotLookOffset = FVector(0.0f, 0.0f, 105.0f); break;
		case 3: ShotOffset = FVector(380.0f, -160.0f, 170.0f); ShotLookOffset = FVector(0.0f, 0.0f, 95.0f); break;
		case 4: ShotOffset = FVector(1100.0f, 350.0f, 330.0f); ShotLookOffset = FVector(0.0f, 0.0f, 90.0f); break;
		default: ShotOffset = FVector(230.0f, 60.0f, 150.0f); ShotLookOffset = FVector(0.0f, 0.0f, 115.0f); break;
		}
		Frame();
		ShotTimer = 1.4f;
	}
	else
	{
		const AFpvWarAgent* A = ShotAgent.Get();
		const FString Name = FString::Printf(TEXT("FpvNpcShot_%s_%d_%s.png"), *MapName, Shot, Labels[Shot]);
		FScreenshotRequest::RequestScreenshot(Name, false, false);
		UE_LOG(LogTemp, Log, TEXT("FPV npc shot: %s (%.1f fps)%s%s"), *Name, FpsAvg, A && A->bTarget ? TEXT(" target ") : TEXT(""), A ? *A->GetTargetName() : TEXT(""));
		ShotTimer = 0.7f;
	}
	++ShotStep;
}

FString AFpvWarDirector::GetTargetBuildingLabel() const
{
	const AFpvWarAgent* T = Target.Get();
	const AFpvWarBuilding* B = T ? T->Building.Get() : nullptr;
	if (!T || !T->bIndoor || T->bWreck || !B)
	{
		return FString();
	}
	const FString Type = AFpvWarBuilding::TypeLabel(B->GetType());
	FString Name = B->GetSpec().Name.ToUpper();
	if (Name.Len() > 16)
	{
		Name = Name.Left(15).TrimEnd() + TEXT(".");
	}
	const FString Fl = B->GetFloors() <= 1 ? FString() : FString::Printf(TEXT(" · %dF"), T->Floor + 1);
	return Name.IsEmpty() ? Type + Fl : FString::Printf(TEXT("%s · %s%s"), *Name, *Type, *Fl);
}

AFpvWarBuilding* AFpvWarDirector::PlaceBuilding(const FVector& Center, float MinR, float MaxR, bool bCompact, float MaxSlope)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarBuilding), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	for (int32 Try = 0; Try < 70; ++Try)
	{
		const float Ang = Rng.FRandRange(0.0f, 2.0f * PI);
		const float R = FMath::Sqrt(Rng.FRandRange(MinR * MinR, MaxR * MaxR));
		const FVector P = Center + FVector(FMath::Cos(Ang) * R, FMath::Sin(Ang) * R, 0.0f);
		// Compact footprint for dense cities (small lots / plazas between towers).
		const float SizeX = bCompact ? Rng.FRandRange(2000.0f, 2300.0f) : Rng.FRandRange(2400.0f, 3100.0f);
		const float SizeY = bCompact ? Rng.FRandRange(1700.0f, 1900.0f) : Rng.FRandRange(2000.0f, 2400.0f);
		const int32 Floors = Rng.RandRange(2, 4);
		const float FloorH = Rng.FRandRange(380.0f, 420.0f);
		const float Hx = SizeX * 0.5f, Hy = SizeY * 0.5f;
		const float Rad = FMath::Sqrt(Hx * Hx + Hy * Hy);
		if (FVector::Dist2D(P, SpawnPoint) < Rad + 2500.0f)
		{
			++DbgBld[0];
			continue;
		}
		bool bApart = true;
		for (const AFpvWarBuilding* O : Buildings)
		{
			bApart &= !IsValid(O) || FVector::Dist2D(O->GetActorLocation(), P) > Rad + O->GetRadius() + 1500.0f;
		}
		if (!bApart)
		{
			++DbgBld[1];
			continue;
		}
		// Face the nearest road (or any way on open maps).
		float Yaw = Rng.FRandRange(0.0f, 180.0f);
		if (Roads.IsValid())
		{
			float Dd, Tt;
			const int32 E = Roads.Nearest(P, 8000.0f, Dd, Tt);
			if (E >= 0)
			{
				Yaw = static_cast<float>((Roads.Nodes[Roads.Edges[E].B] - Roads.Nodes[Roads.Edges[E].A]).Rotation().Yaw);
			}
		}
		const FQuat Rot = FRotator(0.0f, Yaw, 0.0f).Quaternion();
		// Flat, open ground under the whole footprint (+3 m apron), no road, no water, no buildings.
		float MinZ = 1.0e9f, MaxZ = -1.0e9f;
		bool bOk = true;
		for (int32 i = 0; i < 5 && bOk; ++i)
		{
			for (int32 j = 0; j < 5 && bOk; ++j)
			{
				const FVector L(-(Hx + 300.0f) + i * (2.0f * Hx + 600.0f) / 4.0f, -(Hy + 300.0f) + j * (2.0f * Hy + 600.0f) / 4.0f, 0.0f);
				const FVector W = P + Rot.RotateVector(L);
				FHitResult Hit;
				if (!TopSurface(W, Hit) || !IsGroundHit(Hit, false))
				{
					++DbgBld[2];
					bOk = false;
					break;
				}
				if (Roads.IsValid() && Roads.OnRoad(Hit.ImpactPoint, 120.0f))
				{
					++DbgBld[3];
					bOk = false;
					break;
				}
				MinZ = FMath::Min(MinZ, static_cast<float>(Hit.ImpactPoint.Z));
				MaxZ = FMath::Max(MaxZ, static_cast<float>(Hit.ImpactPoint.Z));
			}
		}
		if (!bOk)
		{
			continue;
		}
		if (MaxZ - MinZ > MaxSlope)
		{
			++DbgBld[4];
			continue;
		}
		const float H = Floors * FloorH + 120.0f;
		const FVector BoxC(P.X, P.Y, MaxZ + 40.0f + H * 0.5f);
		if (World->OverlapBlockingTestByChannel(BoxC, Rot, ECC_WorldStatic, FCollisionShape::MakeBox(FVector(Hx + 150.0f, Hy + 150.0f, H * 0.5f)), Q))
		{
			++DbgBld[5];
			continue;
		}
		FActorSpawnParameters Params;
		Params.Owner = this;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		const FVector Origin(P.X, P.Y, MaxZ + 12.0f);
		AFpvWarBuilding* B = World->SpawnActor<AFpvWarBuilding>(AFpvWarBuilding::StaticClass(), FTransform(Rot, Origin), Params);
		if (!B)
		{
			return nullptr;
		}
		B->Build(Kit, Rng.RandRange(1, 1 << 30), SizeX, SizeY, Floors, FloorH, MaxZ - MinZ + 150.0f);
		B->bHotspot = Buildings.Num() == 0 || Rng.FRand() < 0.3f;
		Buildings.Add(B);
		// Anyone outside standing where the building now is goes elsewhere.
		TArray<TWeakObjectPtr<AFpvWarAgent>> Snapshot = Active;
		for (const TWeakObjectPtr<AFpvWarAgent>& Wk : Snapshot)
		{
			AFpvWarAgent* Ag = Wk.Get();
			if (Ag && !Ag->bIndoor && !Ag->bTarget && B->IsInside(Ag->GetActorLocation() + FVector(0, 0, 50.0f), -350.0f))
			{
				ReleaseAgent(Ag);
			}
		}
		UE_LOG(LogTemp, Log, TEXT("FPV war: building %d (%s, %d floors x %.1f m, %.0f x %.0f m) at %.0f m from the hunt, %d instances, %d lights"),
			Buildings.Num(), B->GetStyleName(), Floors, FloorH / 100.0f, SizeX / 100.0f, SizeY / 100.0f, R / 100.0f, B->GetInstanceCount(), B->GetLightCount());
		const int32 Want = FMath::RoundToInt(WantIndoorBase * (B->bHotspot ? 1.3f : 1.0f));
		B->WantIndoor = Want;
		SpawnIndoorPopulation(B, Want);
		return B;
	}
	return nullptr;
}

void AFpvWarDirector::InitAgentCommon(AFpvWarAgent* A, const FVector& Loc, float Yaw, const FVector& Normal)
{
	A->SetActorLocationAndRotation(Loc, FRotator(0.0f, Yaw, 0.0f));
	A->SetActorHiddenInGame(false);
	A->ResetPose();
	A->SetTargetLook(false, bAnime);
	A->bActive = true;
	A->bTarget = false;
	A->bWreck = false;
	A->bFleeing = false;
	A->bOnRoad = false;
	A->bIndoor = false;
	A->bIndoorHidden = false;
	A->Building.Reset();
	A->Waypoints.Reset();
	A->WaypointRooms.Reset();
	A->IdleTimer = 0.0f;
	A->PanicTimer = 0.0f;
	A->Heading = Yaw;
	A->DesiredHeading = Yaw;
	A->LastGroundZ = static_cast<float>(Loc.Z);
	A->GroundNormal = Normal;
	A->StuckTime = 0.0f;
	A->WreckAge = 0.0f;
	A->LodAccum = 0.0f;
	A->ProbeTimer = Rng.FRandRange(0.0f, 0.25f);
	A->WanderTimer = Rng.FRandRange(2.0f, 7.0f);
	A->WeavePhase = Rng.FRandRange(0.0f, 6.0f);
	switch (A->GetKind())
	{
	case EFpvWarKind::Person: A->Cruise = Rng.FRand() < 0.15f ? Rng.FRandRange(270.0f, 330.0f) : Rng.FRandRange(105.0f, 165.0f); break;
	case EFpvWarKind::Car: A->Cruise = Rng.FRandRange(750.0f, 1300.0f); break;
	default: A->Cruise = Rng.FRandRange(650.0f, 1050.0f); break;
	}
	A->Speed = A->Cruise * Rng.FRandRange(0.3f, 1.0f);
	Active.AddUnique(A);
}

void AFpvWarDirector::InitIndoorAgent(AFpvWarAgent* A, AFpvWarBuilding* B, int32 Room, const FVector2D& Local)
{
	const int32 Floor = B->GetRooms()[Room].Floor;
	const float Yaw = Rng.FRandRange(-180.0f, 180.0f);
	InitAgentCommon(A, B->LocalToWorld(Local, Floor), Yaw, FVector::UpVector);
	A->bIndoor = true;
	A->Building = B;
	A->Floor = Floor;
	A->Room = Room;
	A->Cruise = Rng.FRandRange(75.0f, 140.0f);
	A->Speed = 0.0f;
	A->IdleTimer = Rng.FRand() < 0.55f ? Rng.FRandRange(0.5f, 6.0f) : 0.0f;
}

void AFpvWarDirector::SpawnIndoorPopulation(AFpvWarBuilding* B, int32 Count)
{
	if (!B)
	{
		return;
	}
	const TArray<FFpvWarRoom>& Rooms = B->GetRooms();
	TArray<float> Weight;
	float Total = 0.0f;
	for (const FFpvWarRoom& Rm : Rooms)
	{
		const FVector2D S = Rm.Walk.GetSize();
		const float W = FMath::Max(0.0f, static_cast<float>(S.X * S.Y)) * (Rm.bLobby ? 2.2f : 1.0f);
		Weight.Add(W);
		Total += W;
	}
	if (Total <= 0.0f)
	{
		return;
	}
	TArray<FVector> Taken;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		if (const AFpvWarAgent* A = W.Get())
		{
			if (A->bIndoor && A->Building.Get() == B)
			{
				Taken.Add(A->GetActorLocation());
			}
		}
	}
	int32 Placed = 0;
	for (int32 n = 0; n < Count; ++n)
	{
		float Pick = Rng.FRand() * Total;
		int32 Room = Rooms.Num() - 1;
		for (int32 i = 0; i < Rooms.Num(); ++i)
		{
			Pick -= Weight[i];
			if (Pick <= 0.0f)
			{
				Room = i;
				break;
			}
		}
		for (int32 Try = 0; Try < 8; ++Try)
		{
			const FVector2D L = B->RandomWalkPoint(Room, Rng);
			const FVector Wp = B->LocalToWorld(L, Rooms[Room].Floor);
			bool bFree = true;
			for (const FVector& T : Taken)
			{
				if (FVector::DistSquared(T, Wp) < FMath::Square(85.0f))
				{
					bFree = false;
					break;
				}
			}
			if (!bFree)
			{
				continue;
			}
			AFpvWarAgent* A = TakeAgent(EFpvWarKind::Person);
			if (!A)
			{
				return;
			}
			InitIndoorAgent(A, B, Room, L);
			Taken.Add(Wp);
			++Placed;
			break;
		}
	}
}

void AFpvWarDirector::RebalanceIndoor()
{
	if (CrowdFillPhase != 0)
	{
		// finish a sliced contract fill first so this pass sees the full crowd
		const double Saved = CrowdSliceEnd;
		CrowdSliceEnd = 0.0;
		if (CrowdFillPhase == 1)
		{
			SpawnPopulation(true);
			CrowdFillPhase = bRealBuildings ? 2 : 0;
		}
		if (CrowdFillPhase == 2)
		{
			if (CrowdFillIndoorIdx == 0) { BeginIndoorFill(); }
			while (CrowdFillIndoorIdx < Buildings.Num()) { FillIndoorBuilding(Buildings[CrowdFillIndoorIdx++]); }
			CrowdFillPhase = 0;
		}
		CrowdSliceEnd = Saved;
	}
	BeginIndoorFill();
	for (AFpvWarBuilding* B : Buildings)
	{
		FillIndoorBuilding(B);
	}
}

void AFpvWarDirector::BeginIndoorFill()
{
	for (AFpvWarBuilding* B : Buildings)
	{
		if (!IsValid(B))
		{
			continue;
		}
		B->WantIndoor = FMath::RoundToInt(WantIndoorBase * (B->bHotspot ? 1.3f : 1.0f) * FMath::Clamp(B->GetDetailFloorCount() / 3.0f, 1.0f, 1.8f));
		if (bRealBuildings)
		{
			const AFpvDronePawn* Pw = Pawn.Get();
			const AFpvWarAgent* Tg = Target.Get();
			float D = static_cast<float>(FVector::Dist2D(B->GetActorLocation(), ZoneCenter));
			if (Pw) { D = FMath::Min(D, static_cast<float>(FVector::Dist2D(B->GetActorLocation(), Pw->GetActorLocation()))); }
			if (Tg) { D = FMath::Min(D, static_cast<float>(FVector::Dist2D(B->GetActorLocation(), Tg->GetActorLocation()))); }
			if (!bIndoorLodAll && D > 35000.0f + B->GetRadius())
			{
				B->WantIndoor = 0;
			}
		}
	}
	{
		int32 Sum = 0;
		for (AFpvWarBuilding* B : Buildings) { Sum += IsValid(B) ? B->WantIndoor : 0; }
		const int32 Budget = FMath::RoundToInt(WantIndoorBase * 7.0f);
		if (Sum > Budget && Sum > 0)
		{
			const float Sc = static_cast<float>(Budget) / Sum;
			for (AFpvWarBuilding* B : Buildings)
			{
				if (IsValid(B) && B->WantIndoor > 0) { B->WantIndoor = FMath::Max(1, FMath::FloorToInt(B->WantIndoor * Sc)); }
			}
		}
	}
	CrowdFillIndoorIdx = 0;
}

void AFpvWarDirector::FillIndoorBuilding(AFpvWarBuilding* B)
{
	{
		if (!IsValid(B))
		{
			return;
		}
		int32 Have = 0;
		TArray<AFpvWarAgent*> Mine;
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
		{
			AFpvWarAgent* A = W.Get();
			if (A && A->bIndoor && !A->bTarget && !A->bWreck && A->Building.Get() == B)
			{
				Mine.Add(A);
			}
		}
		Have = Mine.Num();
		if (Have < B->WantIndoor)
		{
			SpawnIndoorPopulation(B, B->WantIndoor - Have);
		}
		else
		{
			for (int32 i = 0; i < Have - B->WantIndoor; ++i)
			{
				ReleaseAgent(Mine[i]);
			}
		}
	}
}

bool AFpvWarDirector::SpawnIndoorTarget(AFpvWarBuilding* B, int32 ForceFloor)
{
	if (!B)
	{
		return false;
	}
	const int32 Floors = B->GetFloors();
	// Floors with a fit-out (towers furnish only some storeys): prefer the upper ones.
	TArray<int32> Detail;
	for (int32 f = 0; f < Floors; ++f)
	{
		if (B->IsDetailFloor(f))
		{
			Detail.Add(f);
		}
	}
	int32 Floor = 0;
	if (ForceFloor >= 0)
	{
		Floor = FMath::Min(ForceFloor, Floors - 1);
	}
	else if (Detail.Num() > 0)
	{
		Floor = (Detail.Num() > 1 && Rng.FRand() < 0.7f) ? Detail[Rng.RandRange(1, Detail.Num() - 1)] : Detail[0];
	}
	TArray<int32> Rooms;
	for (int32 i = 0; i < B->GetRooms().Num(); ++i)
	{
		const FFpvWarRoom& Rm = B->GetRooms()[i];
		if (Rm.Floor == Floor && Rm.Walk.GetSize().X > 150.0f && Rm.Walk.GetSize().Y > 150.0f)
		{
			Rooms.Add(i);
		}
	}
	if (Rooms.Num() == 0)
	{
		return false;
	}
	AFpvWarAgent* A = TakeAgent(EFpvWarKind::Person);
	if (!A)
	{
		return false;
	}
	for (int32 Try = 0; Try < 12; ++Try)
	{
		const int32 Room = Rooms[Rng.RandRange(0, Rooms.Num() - 1)];
		const FVector2D L = B->RandomWalkPoint(Room, Rng);
		const FVector Wp = B->LocalToWorld(L, Floor);
		bool bFree = true;
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
		{
			const AFpvWarAgent* O = W.Get();
			if (O && O != A && FVector::DistSquared(O->GetActorLocation(), Wp) < FMath::Square(160.0f))
			{
				bFree = false;
				break;
			}
		}
		if (!bFree && Try < 11)
		{
			continue;
		}
		TargetKind = EFpvWarKind::Person;
		InitIndoorAgent(A, B, Room, L);
		A->bTarget = true;
		A->SetTargetLook(true, bAnime);
		A->Cruise = Rng.FRandRange(120.0f, 165.0f);
		A->IdleTimer = Rng.FRandRange(0.0f, 2.0f);
		Target = A;
		ZoneCenter = Wp;
		if (Beacon)
		{
			Beacon->SetShown(true);
		}
		UE_LOG(LogTemp, Log, TEXT("FPV war: indoor target on floor %dF of a %d-floor %s building"), Floor + 1, Floors, B->GetStyleName());
		return true;
	}
	ReleaseAgent(A);
	return false;
}

void AFpvWarDirector::PlanIndoor(AFpvWarAgent* A, AFpvWarBuilding* B, const FVector& DroneLoc)
{
	const TArray<FFpvWarRoom>& Rooms = B->GetRooms();
	if (!Rooms.IsValidIndex(A->Room))
	{
		A->Room = B->RoomAt(B->WorldToLocal(A->GetActorLocation()), A->Floor, 60.0f);
		if (!Rooms.IsValidIndex(A->Room))
		{
			return;
		}
	}
	const FVector2D DroneL = B->WorldToLocal(DroneLoc);
	TArray<int32, TInlineAllocator<6>> MyDoors;
	for (int32 i = 0; i < B->GetDoors().Num(); ++i)
	{
		const FFpvWarDoor& D = B->GetDoors()[i];
		if (D.A == A->Room || D.B == A->Room)
		{
			MyDoors.Add(i);
		}
	}
	const bool bMove = MyDoors.Num() > 0 && (A->bFleeing || Rng.FRand() < 0.45f);
	if (!bMove)
	{
		FVector2D Best = B->RandomWalkPoint(A->Room, Rng);
		if (A->PanicTimer > 0.0f)
		{
			// Run to the far side of the room from the drone.
			for (int32 k = 0; k < 4; ++k)
			{
				const FVector2D C = B->RandomWalkPoint(A->Room, Rng);
				if (FVector2D::DistSquared(C, DroneL) > FVector2D::DistSquared(Best, DroneL))
				{
					Best = C;
				}
			}
		}
		A->Waypoints.Add(Best);
		A->WaypointRooms.Add(A->Room);
		return;
	}
	int32 DoorIdx = MyDoors[Rng.RandRange(0, MyDoors.Num() - 1)];
	if (A->bFleeing)
	{
		float BestD = -1.0f;
		for (int32 i : MyDoors)
		{
			const FFpvWarDoor& D = B->GetDoors()[i];
			const int32 Other = D.A == A->Room ? D.B : D.A;
			const float Dd = static_cast<float>(FVector2D::Distance(Rooms[Other].Walk.GetCenter(), DroneL)) + Rng.FRandRange(0.0f, 300.0f);
			if (Dd > BestD)
			{
				BestD = Dd;
				DoorIdx = i;
			}
		}
	}
	const FFpvWarDoor& D = B->GetDoors()[DoorIdx];
	const int32 Other = D.A == A->Room ? D.B : D.A;
	auto ClampTo = [](const FVector2D& P, const FBox2D& Bx)
	{
		return FVector2D(FMath::Clamp(P.X, Bx.Min.X, Bx.Max.X), FMath::Clamp(P.Y, Bx.Min.Y, Bx.Max.Y));
	};
	// Straight through the middle of the doorway: walk-rect edge -> door centre -> walk-rect edge -> somewhere inside.
	A->Waypoints.Add(ClampTo(D.P, Rooms[A->Room].Walk));
	A->WaypointRooms.Add(A->Room);
	A->Waypoints.Add(D.P);
	A->WaypointRooms.Add(Other);
	A->Waypoints.Add(ClampTo(D.P, Rooms[Other].Walk));
	A->WaypointRooms.Add(Other);
	A->Waypoints.Add(B->RandomWalkPoint(Other, Rng));
	A->WaypointRooms.Add(Other);
}

void AFpvWarDirector::UpdateIndoorAgent(AFpvWarAgent* A, float Dt, const FVector& DroneLoc, bool bAnimate)
{
	AFpvWarBuilding* B = A->Building.Get();
	if (!B)
	{
		ReleaseAgent(A);
		return;
	}
	const FVector Loc = A->GetActorLocation();
	const float DroneDist = static_cast<float>(FVector::Dist(Loc, DroneLoc));
	if (A->bTarget)
	{
		const bool bWasFleeing = A->bFleeing;
		A->bFleeing = State == EFpvWarState::Hunting && DroneDist < 3000.0f;
		if (A->bFleeing && !bWasFleeing)
		{
			A->Waypoints.Reset();
			A->WaypointRooms.Reset();
			A->IdleTimer = 0.0f;
		}
	}
	else if (DroneDist < 700.0f && A->PanicTimer <= 0.0f)
	{
		A->PanicTimer = 3.0f;
		A->IdleTimer = 0.0f;
		// Keep only a pending doorway crossing, otherwise replan away from the drone.
		if (A->WaypointRooms.Num() == 0 || A->WaypointRooms[0] == A->Room)
		{
			A->Waypoints.Reset();
			A->WaypointRooms.Reset();
		}
	}
	A->PanicTimer = FMath::Max(0.0f, A->PanicTimer - Dt);
	if (A->IdleTimer > 0.0f && !A->bFleeing && A->PanicTimer <= 0.0f)
	{
		A->IdleTimer -= Dt;
		A->Speed = FMath::FInterpConstantTo(A->Speed, 0.0f, Dt, 400.0f);
		if (bAnimate)
		{
			A->Animate(Dt, A->Speed);
		}
		return;
	}
	if (A->Waypoints.Num() == 0)
	{
		PlanIndoor(A, B, DroneLoc);
	}
	float Want = A->Cruise;
	if (A->bFleeing)
	{
		Want = FMath::Min(A->Cruise * 2.6f * (1.0f + 0.3f * Difficulty()), 520.0f);
	}
	else if (A->PanicTimer > 0.0f)
	{
		Want = 300.0f;
	}
	Want *= A->GetMoveScale();
	A->Speed = FMath::FInterpConstantTo(A->Speed, Want, Dt, Want < A->Speed ? 600.0f : 350.0f);
	FVector2D L = B->WorldToLocal(Loc);
	float Step = A->Speed * Dt;
	FVector2D Dir = FVector2D::ZeroVector;
	while (Step > 0.0f && A->Waypoints.Num() > 0)
	{
		const FVector2D Delta = A->Waypoints[0] - L;
		const float D = static_cast<float>(Delta.Size());
		if (D > 1.0f)
		{
			Dir = Delta / D;
		}
		if (D <= Step)
		{
			L = A->Waypoints[0];
			Step -= D;
			A->Room = A->WaypointRooms[0];
			A->Waypoints.RemoveAt(0);
			A->WaypointRooms.RemoveAt(0);
			if (A->Waypoints.Num() == 0)
			{
				if (!A->bFleeing && A->PanicTimer <= 0.0f && Rng.FRand() < 0.5f)
				{
					A->IdleTimer = Rng.FRandRange(1.0f, 5.0f);
				}
				break;
			}
		}
		else
		{
			L += Dir * Step;
			Step = 0.0f;
		}
	}
	if (!Dir.IsNearlyZero())
	{
		const float Goal = static_cast<float>(B->GetActorRotation().Yaw) + FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X));
		const float Delta = FMath::FindDeltaAngleDegrees(A->Heading, Goal);
		A->Heading = FRotator::NormalizeAxis(A->Heading + FMath::Clamp(Delta, -480.0f * Dt, 480.0f * Dt));
	}
	const FVector Pos = B->LocalToWorld(L, A->Floor);
	A->LastGroundZ = static_cast<float>(Pos.Z);
	A->SetActorLocationAndRotation(Pos, FRotator(0.0f, A->Heading, 0.0f));
	if (bAnimate)
	{
		A->Animate(Dt, A->Speed);
	}
}

// ---- self-test ------------------------------------------------------------------------------

void AFpvWarDirector::SelfTestCombat(FString& Out, int32& Pass, int32& Total)
{
	auto Check = [&](const TCHAR* Name, bool bOk)
	{
		++Total;
		Pass += bOk ? 1 : 0;
		Out += FString::Printf(TEXT("%s%s=%s"), Out.IsEmpty() ? TEXT("") : TEXT(" "), Name, bOk ? TEXT("ok") : TEXT("FAIL"));
	};
	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		Check(TEXT("combat-pawn"), false);
		return;
	}

	auto ClearAround = [this](const FVector& C, float R, const AFpvWarAgent* Keep)
	{
		TArray<TWeakObjectPtr<AFpvWarAgent>> Snap = Active;
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Snap)
		{
			AFpvWarAgent* A = W.Get();
			if (A && A != Keep && A != Keep->Driver.Get() && A != Keep->Vehicle.Get() && FVector::Dist2D(A->GetActorLocation(), C) < R)
			{
				ReleaseAgent(A);
			}
		}
	};
	auto FreshTarget = [&](EFpvWarKind Kind) -> AFpvWarAgent*
	{
		EndBlastCam();
		P->SetSimFrozen(false);
		if (AFpvWarAgent* Old = Target.Get())
		{
			ReleaseAgent(Old);
		}
		Target = nullptr;
		TargetKind = Kind;
		const int32 SavedForced = ForcedKind;
		ForcedKind = Kind == EFpvWarKind::Person ? 0 : static_cast<int32>(Kind);   // plain person, never in a car
		const FVector Centers[3] = { SpawnPoint, ZoneCenter, P->GetActorLocation() };
		bool bOk = false;
		for (int32 Try = 0; Try < 6 && !bOk; ++Try)
		{
			const FVector& Cn = Centers[Try % 3];
			bOk = Try < 3 ? SpawnTarget(Cn, 1500.0f, 6000.0f) : SpawnTarget(Cn, 600.0f, 20000.0f);
		}
		ForcedKind = SavedForced;
		State = EFpvWarState::Hunting;
		HuntSeconds = 5.0f;
		InvulnTimer = 0.0f;
		return bOk ? Target.Get() : nullptr;
	};
	FString Info;

	// 0) Airframe: every mode, War included, flies the pilot's profile airframe with the profile's rate curves.
	// The drone selection is shared: Standard 5" is the profile airframe untouched; Micro is the same airframe and thrust at
	// MicroScale size, with a small airframe's extra drag (lower top speed).
	{
		const int32 SavedChoice = P->GetDroneChoice();
		P->ApplyDroneScale(false);
		float M = 0.0f, Twr = 0.0f;
		const bool bStats = P->GetAirframeStats(M, Twr);
		FpvQuadStats Ps;
		const bool bPs = fpv_quad_setup_stats(&P->GetProfile().quad, &Ps);
		Check(TEXT("war-airframe"), bStats && bPs && !P->IsMicroDrone() && P->GetModelScale() == 1.0f && P->GetExtraDrag() == 0.0f && P->GetCollisionRadius() > 11.0f
			&& DroneRadius > 14.0f && FMath::Abs(M - Ps.mass_kg) < 1.0e-3f && FMath::Abs(Twr - Ps.thrust_to_weight) < 1.0e-2f);
		Check(TEXT("war-rates-unchanged"), P->RatesMatchProfile());
		P->ApplyDroneScale(true);
		float M2 = 0.0f, Twr2 = 0.0f;
		P->GetAirframeStats(M2, Twr2);
		const bool bMicro = P->IsMicroDrone() && P->GetModelScale() < 1.0f && P->GetExtraDrag() > 0.0f
			&& FMath::Abs(M2 - M) < 1.0e-3f && FMath::Abs(Twr2 - Twr) < 1.0e-2f && P->RatesMatchProfile();
		const float MicroScaleNow = P->GetModelScale();
		P->ApplyDroneScale(SavedChoice == 1);
		DroneRadius = 15.0f * P->GetModelScale();
		Check(TEXT("other-modes-airframe"), bMicro);
		Info += FString::Printf(TEXT("airframe: %.0f g T/W %.2f (profile), standard r %.0f cm, micro scale %.2f; "),
			M * 1000.0f, Twr, P->GetCollisionRadius(), MicroScaleNow);
	}

	// 1) Blade contact against the physics-asset bodies: hit / miss / too slow, then sever + ragdoll.
	if (AFpvWarAgent* T1 = FreshTarget(EFpvWarKind::Person))
	{
		ClearAround(T1->GetActorLocation(), 2500.0f, T1);
		T1->Speed = 0.0f;
		T1->SetContactBodies(true);
		const bool bBodies = T1->HasPhysicsBodies();
		const FVector Chest = T1->GetBodyCenter() + FVector(0.0f, 0.0f, 25.0f * T1->GetActorScale3D().Z);
		const FVector Dir = T1->GetActorForwardVector().GetSafeNormal2D().IsNearlyZero() ? FVector::ForwardVector : -T1->GetActorForwardVector().GetSafeNormal2D();
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Dir);
		const float Yaw = static_cast<float>(Dir.Rotation().Yaw);
		auto Probe = [&](const FVector& Now, float SpeedCms, FName* Bone, FVector* Pt, AFpvWarAgent** HitOut) -> EFpvWarContact
		{
			P->Relaunch(Now, Yaw, Dir * SpeedCms);
			P->SetBladeExtensionForTest(1.0f);
			PrevLocation = Now - Dir * FMath::Max(SpeedCms / 30.0f, 8.0f);
			bHavePrev = true;
			AFpvWarAgent* H = nullptr;
			FVector Pp = Now;
			bool bTip = false;
			const EFpvWarContact C = CheckContact(H, Pp, bTip, Bone);
			if (Pt) { *Pt = Pp; }
			if (HitOut) { *HitOut = H; }
			return C;
		};
		FName Bone = NAME_None;
		FVector Pt = Chest;
		AFpvWarAgent* Hit = nullptr;
		const EFpvWarContact Ct = Probe(Chest - Dir * 5.0f, 2500.0f, &Bone, &Pt, &Hit);
		const EFpvWarContact Miss = Probe(Chest - Dir * 5.0f + Side * 220.0f, 2500.0f, nullptr, nullptr, nullptr);
		const EFpvWarContact Slow = Probe(Chest - Dir * 5.0f, 200.0f, nullptr, nullptr, nullptr);
		Check(TEXT("blade-contact"), bBodies && Ct == EFpvWarContact::Kill && Hit == T1 && Bone != NAME_None);
		Check(TEXT("blade-miss"), Miss == EFpvWarContact::None);
		Check(TEXT("blade-too-slow"), Slow == EFpvWarContact::TooSlow);
		P->Relaunch(Chest - Dir * 5.0f, Yaw, Dir * 2500.0f);
		const int32 K0 = Kills;
		OnKill(T1, Pt, true, false, Bone != NAME_None ? Bone : FName(TEXT("spine_02")));
		const bool bRag = T1->IsRagdollSimulating();
		const bool bSever = T1->IsSeveredJointBroken();
		Check(TEXT("blade-sever-ragdoll"), bRag && bSever && T1->bWreck && Kills == K0 + 1);
		Info += FString::Printf(TEXT("blade: bodies %d, hit %s, severed %s (%s), ragdoll %s; "), bBodies ? 1 : 0, *Bone.ToString(),
			*T1->GetSeveredJoint().ToString(), bSever ? TEXT("broken") : TEXT("intact"), bRag ? TEXT("simulating") : TEXT("NO"));
	}
	else
	{
		Check(TEXT("blade-contact"), false);
	}

	// 1b) Limb hits: the target lives (bone hidden, limping, still moving); the third sever kills. A head hit kills.
	if (AFpvWarAgent* T4 = FreshTarget(EFpvWarKind::Person))
	{
		ClearAround(T4->GetActorLocation(), 2500.0f, T4);
		T4->SetContactBodies(true);
		FName Leg = T4->FindBodyBone(2);
		if (Leg == NAME_None)
		{
			Leg = T4->FindBodyBone(3);
		}
		const FVector Fwd = T4->GetActorForwardVector().GetSafeNormal2D();
		P->Relaunch(T4->GetBodyCenter() - Fwd * 250.0f, static_cast<float>(Fwd.Rotation().Yaw), Fwd * 2000.0f);
		const int32 S0 = Score;
		ResolveBladeHit(T4, T4->GetBodyCenter(), Leg, false);
		const bool bAlive1 = Leg != NAME_None && !T4->bWreck && !T4->IsRagdoll() && T4->GetLimbsLost() == 1 && T4->IsBoneSevered(Leg)
			&& Target.Get() == T4 && State == EFpvWarState::Hunting && Score == S0 + LimbScore;
		Check(TEXT("limb-hit-alive"), bAlive1);
		// Blade pass-through: no bounce, same line, at most a few % of speed lost, and the cut limb is not hit again.
		const FVector VCut = P->GetVelocityCms();
		const bool bThrough = !P->IsCrashed() && FVector::DotProduct(VCut.GetSafeNormal(), Fwd) > 0.995f
			&& VCut.Size() >= 0.9f * 2000.0f && VCut.Size() <= 2000.5f;
		Check(TEXT("limb-pass-through"), bThrough);
		bool bNoRehit = PassAgent.Get() == T4 && PassTimer > 0.0f && PassLimb >= 0 && PassLimb == T4->LimbOf(Leg);
		{
			FHitResult H;
			FName B = NAME_None;
			const FVector At = T4->GetBonePoint(Leg);
			if (T4->SweepBodies(At - Fwd * 20.0f, At + Fwd * 20.0f, DroneRadius, H, B, PassLimb) && T4->LimbOf(B) == PassLimb)
			{
				bNoRehit = false;
			}
		}
		Check(TEXT("limb-no-rehit"), bNoRehit);
		Info += FString::Printf(TEXT("pass-through %.0f -> %.0f cm/s (dot %.3f); "), 2000.0f, VCut.Size(), FVector::DotProduct(VCut.GetSafeNormal(), Fwd));
		// Drone hovering 8 m above: the target limps away from it.
		P->Relaunch(T4->GetActorLocation() + FVector(0.0f, 0.0f, 800.0f), 0.0f, FVector::ZeroVector);
		PrevLocation = P->GetActorLocation();
		const FVector L0 = T4->GetActorLocation();
		for (int32 i = 0; i < 80; ++i)
		{
			UpdateAgents(0.05f, false);
		}
		const float MovedCm = static_cast<float>(FVector::Dist2D(L0, T4->GetActorLocation()));
		Check(TEXT("limb-hit-moving"), bAlive1 && !T4->bWreck && T4->bActive && MovedCm > 20.0f && T4->GetMoveScale() < 1.0f);
		const FName ArmA = T4->FindBodyBone(0);
		const FName ArmB = T4->FindBodyBone(1);
		InvulnTimer = 0.0f;
		ResolveBladeHit(T4, T4->GetBodyCenter(), ArmA, false);
		const bool bAlive2 = ArmA != NAME_None && !T4->bWreck && T4->GetLimbsLost() == 2;
		const int32 K0 = Kills;
		InvulnTimer = 0.0f;
		ResolveBladeHit(T4, T4->GetBodyCenter(), ArmB, false);
		Check(TEXT("limb-third-kills"), bAlive2 && ArmB != NAME_None && T4->bWreck && Kills == K0 + 1 && (T4->IsRagdoll() || T4->UsedFallFallback()));
		Info += FString::Printf(TEXT("limbs: leg %s (hidden %d), moved %.0f cm in 4 s (x%.2f), arms %s / %s, kill after %d; "), *Leg.ToString(),
			T4->IsBoneSevered(Leg) ? 1 : 0, MovedCm, T4->GetMoveScale(), *ArmA.ToString(), *ArmB.ToString(), T4->GetLimbsLost());
	}
	else
	{
		Check(TEXT("limb-hit-alive"), false);
	}
	if (AFpvWarAgent* T5 = FreshTarget(EFpvWarKind::Person))
	{
		ClearAround(T5->GetActorLocation(), 2500.0f, T5);
		T5->SetContactBodies(true);
		const FName Head = T5->FindBodyBone(-1);
		P->Relaunch(T5->GetBodyCenter() - FVector(250.0f, 0.0f, 0.0f), 0.0f, FVector(2000.0f, 0.0f, 0.0f));
		const int32 K0 = Kills;
		ResolveBladeHit(T5, T5->GetBodyCenter(), Head, false);
		Check(TEXT("head-kills"), Head != NAME_None && T5->bWreck && Kills == K0 + 1 && T5->IsRagdollSimulating());
		Info += FString::Printf(TEXT("head %s; "), *Head.ToString());
	}
	else
	{
		Check(TEXT("head-kills"), false);
	}

	// 2) Detonation on a vehicle target: destroyed, counts as the kill, no civilians in range.
	const bool bSafeEarly = [&]() { const float H = HuntSeconds; HuntSeconds = 0.2f; const bool b = !IsDetonatorLive(); HuntSeconds = H; return b; }();
	Check(TEXT("detonate-safety"), bSafeEarly);
	if (AFpvWarAgent* T2 = FreshTarget(EFpvWarKind::Car))
	{
		ClearAround(T2->GetActorLocation(), BlastInjureCm + 2000.0f, T2);
		const FVector At = T2->GetBodyCenter() + FVector(0.0f, 0.0f, 250.0f);
		P->Relaunch(At, 0.0f, FVector(0.0f, 0.0f, -1500.0f));
		const int32 K0 = Kills;
		Detonate(At);
		const bool bOk = T2->bWreck && Kills == K0 + 1 && State == EFpvWarState::Strike && P->IsDetonated() && bBlastCam;
		Check(TEXT("detonate-vehicle"), bOk);
		Info += FString::Printf(TEXT("detonate car: wreck %d, kills +%d, state %d, blast cam %d; "), T2->bWreck ? 1 : 0, Kills - K0, static_cast<int32>(State), bBlastCam ? 1 : 0);
	}
	else
	{
		Check(TEXT("detonate-vehicle"), false);
	}

	// 3) AOE collateral: a civilian 2 m from the blast fails the contract.
	if (AFpvWarAgent* T3 = FreshTarget(EFpvWarKind::Person))
	{
		AFpvWarAgent* Civ = nullptr;
		bool bPlaced = false;
		for (int32 Try = 0; Try < 6 && !bPlaced; ++Try)
		{
			Civ = TakeAgent(EFpvWarKind::Person);
			if (!Civ)
			{
				break;
			}
			bPlaced = PlaceAgent(Civ, Try < 3 ? SpawnPoint : T3->GetActorLocation(), 300.0f, 6000.0f, 0.0f);
			if (!bPlaced)
			{
				ReleaseAgent(Civ);
				Civ = nullptr;
			}
		}
		if (bPlaced && Civ && Civ->bActive)
		{
			const FVector At = Civ->GetBodyCenter() + FVector(150.0f, 0.0f, 60.0f);
			P->Relaunch(At, 0.0f, FVector(1000.0f, 0.0f, 0.0f));
			Detonate(At);
			const bool bOk = State == EFpvWarState::Over && EndCause == EFpvWarEnd::Collateral && Civ->bWreck;
			Check(TEXT("detonate-collateral"), bOk);
			Info += FString::Printf(TEXT("aoe: civ wreck %d ragdoll %d fallback %d, state %d, cause %d"), Civ->bWreck ? 1 : 0, Civ->IsRagdoll() ? 1 : 0,
				Civ->UsedFallFallback() ? 1 : 0, static_cast<int32>(State), static_cast<int32>(EndCause));
		}
		else
		{
			Check(TEXT("detonate-collateral"), false);
		}
		(void)T3;
	}
	else
	{
		Check(TEXT("detonate-collateral"), false);
	}
	EndBlastCam();
	P->SetSimFrozen(false);
	Score = 0;
	Kills = 0;
	Streak = 0;
	BestStreak = 0;
	Injured = 0;
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s combat: %s"), *MapName, *Info);
}

void AFpvWarDirector::SelfTestWorld(FString& Out, int32& Pass, int32& Total)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	auto Check = [&](const TCHAR* Name, bool bOk)
	{
		++Total;
		Pass += bOk ? 1 : 0;
		Out += FString::Printf(TEXT("%s%s=%s"), Out.IsEmpty() ? TEXT("") : TEXT(" "), Name, bOk ? TEXT("ok") : TEXT("FAIL"));
	};
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvWarSelfTestWorld), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}

	// ---- buildings: every opening is completely empty, shafts are open floor to roof.
	int32 OpenOk = 0, OpenTotal = 0, ShaftOk = 0, ShaftTotal = 0, Instances = 0, Lights = 0;
	FString FirstBlocked;
	for (const AFpvWarBuilding* B : Buildings)
	{
		if (!IsValid(B))
		{
			continue;
		}
		Instances += B->GetInstanceCount();
		Lights += B->GetLightCount();
		for (const FFpvWarOpening& O : B->GetOpenings())
		{
			if (O.Kind != EFpvWarOpeningKind::Entrance && !(O.Kind == EFpvWarOpeningKind::Window && !O.bGlazed))
			{
				continue;
			}
			const FVector C = B->LocalToWorld3(O.Center);
			const FVector N = B->DirToWorld(O.Normal);
			++OpenTotal;
			FHitResult H;
			const bool bBlocked = World->SweepSingleByChannel(H, C + N * 250.0f, C - N * 250.0f, FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(25.0f), Q);
			OpenOk += bBlocked ? 0 : 1;
			if (bBlocked && FirstBlocked.IsEmpty())
			{
				FirstBlocked = FString::Printf(TEXT("%s floor %d by %s"), O.Kind == EFpvWarOpeningKind::Entrance ? TEXT("entrance") : TEXT("window"), O.Floor + 1,
					H.GetComponent() ? *H.GetComponent()->GetName() : TEXT("?"));
			}
		}
		const FVector2D Sc = B->GetShaftFlightCenter();
		++ShaftTotal;
		FHitResult Sh;
		if (!World->SweepSingleByChannel(Sh, B->LocalToWorld(Sc, B->GetFloors(), 300.0f), B->LocalToWorld(Sc, 0, 100.0f), FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(30.0f), Q))
		{
			++ShaftOk;
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("FPV war selftest: shaft drop blocked in %s %.0f x %.0f m %dF by %s at z %.0f"), AFpvWarBuilding::TypeName(B->GetType()),
				B->GetHalfSize().X * 0.02f, B->GetHalfSize().Y * 0.02f, B->GetFloors(), Sh.GetComponent() ? *Sh.GetComponent()->GetName() : TEXT("?"), Sh.ImpactPoint.Z - B->GetActorLocation().Z);
		}
		for (int32 F = 1; F < B->GetFloors(); ++F)
		{
			// From the east corridor over the railing into the shaft (only where the floor plate has that corridor).
			const FVector2D From(B->GetShaft().Max.X + 140.0f, Sc.Y);
			if (From.X > B->GetHalfSize().X - 60.0f)
			{
				continue;
			}
			++ShaftTotal;
			if (!World->SweepSingleByChannel(Sh, B->LocalToWorld(From, F, 220.0f), B->LocalToWorld(Sc, F, 220.0f), FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(25.0f), Q))
			{
				++ShaftOk;
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("FPV war selftest: shaft corridor blocked in %s %.0f x %.0f m floor %d by %s"), AFpvWarBuilding::TypeName(B->GetType()),
					B->GetHalfSize().X * 0.02f, B->GetHalfSize().Y * 0.02f, F + 1, Sh.GetComponent() ? *Sh.GetComponent()->GetName() : TEXT("?"));
			}
		}
	}
	// Real maps: every enterable building is one of the city's own (0 fake lots), several archetypes.
	const bool bRealMap = FPaths::FileExists(FPaths::Combine(FPaths::ProjectContentDir(), TEXT("WarData"), FString::Printf(TEXT("Buildings_%s.txt"), *MapName)));
	int32 RealN = 0, FakeN = 0, TallFloors = 0;
	TSet<int32> TypesSeen;
	FString TypeList;
	for (const AFpvWarBuilding* B : Buildings)
	{
		if (IsValid(B))
		{
			(B->GetSpec().bReal ? RealN : FakeN) += 1;
			TypesSeen.Add(static_cast<int32>(B->GetType()));
			TallFloors = FMath::Max(TallFloors, B->GetFloors());
			TypeList += FString::Printf(TEXT("%s%s/%dF"), TypeList.IsEmpty() ? TEXT("") : TEXT(" "), AFpvWarBuilding::TypeLabel(B->GetType()), B->GetFloors());
		}
	}
	if (bRealMap)
	{
		TSet<int32> AllTypes;
		for (const FRealRec& Rr : RealRecs)
		{
			if (Rr.S.IsValid())
			{
				AllTypes.Add(static_cast<int32>(Rr.S->Type));
			}
		}
		Check(TEXT("real-buildings"), RealN >= 3 && FakeN == 0 && RealRecs.Num() >= 50);
		Check(TEXT("archetypes"), AllTypes.Num() >= 3);
		int32 Over = 0, Flo = 0;
		AuditRealBuildings(Over, Flo, 12);
		Check(TEXT("no-overlap"), Over == 0);
		Check(TEXT("no-floating"), Flo == 0);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s real buildings: %d listed (%d archetypes), %d live around the drone; audit: %d overlapping map parts, %d floating fragments"),
			*MapName, RealRecs.Num(), AllTypes.Num(), RealN, Over, Flo);
	}
	else
	{
		Check(TEXT("buildings"), Buildings.Num() >= 2);
	}
	Check(TEXT("doorways"), OpenTotal > 0 && OpenOk == OpenTotal);
	Check(TEXT("shafts"), ShaftTotal > 0 && ShaftOk == ShaftTotal);
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s enterable buildings: %d real, %d fake, %d archetypes, tallest %d floors: %s"),
		*MapName, RealN, FakeN, TypesSeen.Num(), TallFloors, *TypeList);

	// ---- lobby -> shaft -> top floor flight path, every building.
	int32 PathOk = 0, PathTotal = 0;
	FString PathFail;
	for (const AFpvWarBuilding* B : Buildings)
	{
		if (!IsValid(B))
		{
			continue;
		}
		const TArray<FVector>& LP = B->GetLobbyToTopPath();
		bool bOk = LP.Num() >= 4;
		for (int32 i = 0; i + 1 < LP.Num() && bOk; ++i)
		{
			FHitResult H;
			if (World->SweepSingleByChannel(H, B->LocalToWorld3(LP[i]), B->LocalToWorld3(LP[i + 1]), FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(22.0f), Q))
			{
				bOk = false;
				if (PathFail.IsEmpty())
				{
					PathFail = FString::Printf(TEXT("%s seg %d by %s"), AFpvWarBuilding::TypeName(B->GetType()), i, H.GetComponent() ? *H.GetComponent()->GetName() : TEXT("?"));
				}
			}
		}
		++PathTotal;
		PathOk += bOk ? 1 : 0;
	}
	Check(TEXT("lobby-to-top"), PathTotal > 0 && PathOk == PathTotal);
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s lobby->shaft->top sweeps clear %d/%d (tallest %d floors)%s"), *MapName, PathOk, PathTotal, TallFloors,
		PathFail.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (blocked: %s)"), *PathFail));

	// ---- glass: without the blade a pane stops the drone and stays; with the blade it shatters, no crash.
	if (AFpvDronePawn* P = Pawn.Get())
	{
		int32 BlockOk = 0, BreakOk = 0, Tried = 0;
		FString GlassLog;
		TArray<TPair<AFpvWarBuilding*, int32>> Picks;
		AFpvWarBuilding* TallB = nullptr;
		for (AFpvWarBuilding* B : Buildings)
		{
			if (IsValid(B) && (!TallB || B->GetFloors() > TallB->GetFloors()))
			{
				TallB = B;
			}
		}
		// Highest pane of the tallest building first, then one upper-floor pane per building.
		if (TallB)
		{
			int32 Best = -1;
			for (int32 i = 0; i < TallB->GetOpenings().Num(); ++i)
			{
				const FFpvWarOpening& O = TallB->GetOpenings()[i];
				if (O.Kind == EFpvWarOpeningKind::Window && O.bGlazed && !O.bBroken && (Best < 0 || O.Center.Z > TallB->GetOpenings()[Best].Center.Z))
				{
					Best = i;
				}
			}
			if (Best >= 0) { Picks.Add(TPair<AFpvWarBuilding*, int32>(TallB, Best)); }
		}
		for (AFpvWarBuilding* B : Buildings)
		{
			if (!IsValid(B))
			{
				continue;
			}
			for (int32 i = 0; i < B->GetOpenings().Num(); ++i)
			{
				const FFpvWarOpening& O = B->GetOpenings()[i];
				if (O.Kind == EFpvWarOpeningKind::Window && O.bGlazed && O.Floor >= 1 && (B != TallB || O.Floor < B->GetFloors() - 1))
				{
					Picks.Add(TPair<AFpvWarBuilding*, int32>(B, i));
					break;
				}
			}
		}
		for (const TPair<AFpvWarBuilding*, int32>& Pk : Picks)
		{
			AFpvWarBuilding* B = Pk.Key;
			const FFpvWarOpening O = B->GetOpenings()[Pk.Value];
			const FVector C = B->LocalToWorld3(O.Center);
			const FVector N = B->DirToWorld(O.Normal);
			const FVector From = C + N * 200.0f, To = C - N * 250.0f;
			const int32 Glass0 = B->GetGlassCount();
			FVector V = -N * 1500.0f;
			FHitResult H;
			int32 Sh = 0;
			const bool bHitA = P->SweepWithGlass(From, To, V, H, false, &Sh);
			if (!bHitA || !AFpvWarBuilding::IsGlassHit(H) || H.GetActor() != B)
			{
				continue; // something else outside (neighbour, tree): not a pane test
			}
			++Tried;
			const bool bA = Sh == 0 && B->GetGlassCount() == Glass0;
			V = -N * 1500.0f;
			const bool bHitB = P->SweepWithGlass(From, To, V, H, true, &Sh);
			const bool bB = !bHitB && Sh >= 1 && B->GetGlassCount() == Glass0 - Sh && V.Size() > 1500.0f * 0.8f;
			BlockOk += bA ? 1 : 0;
			BreakOk += bB ? 1 : 0;
			if (GlassLog.Len() < 400)
			{
				GlassLog += FString::Printf(TEXT(" %s/%dF:%s%s"), AFpvWarBuilding::TypeLabel(B->GetType()), O.Floor + 1, bA ? TEXT("block") : TEXT("BLOCK-FAIL"),
					bB ? TEXT("+shatter") : *FString::Printf(TEXT("+SHATTER-FAIL(%s)"), bHitB && H.GetComponent() ? *H.GetComponent()->GetName() : TEXT("-")));
			}
			B->RepairGlass();
		}
		Check(TEXT("glass-no-blade"), Tried > 0 && BlockOk == Tried);
		Check(TEXT("glass-blade"), Tried > 0 && BreakOk == Tried);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s glass panes tested %d: no-blade blocked %d, blade shattered (no crash) %d;%s"), *MapName, Tried, BlockOk, BreakOk, *GlassLog);
	}
	// ---- live flight: the real quad sim + collision flying into a window at 20 m/s (centred and 10 cm off the
	// frame): every window is enterable - blade stowed or out, the pane shatters on contact, no crash, inside.
	if (AFpvDronePawn* Pw = Pawn.Get())
	{
		const FVector SavedLoc = Pw->GetActorLocation();
		const float SavedYaw = static_cast<float>(Pw->GetActorRotation().Yaw);
		int32 FlyTried = 0, FlyStowOk = 0, FlyBladeOk = 0;
		FString FlyLog;
		for (AFpvWarBuilding* B : Buildings)
		{
			if (!IsValid(B) || FlyTried >= 6)
			{
				continue;
			}
			const TArray<FFpvWarOpening>& Ops = B->GetOpenings();
			int32 Pick = INDEX_NONE;
			for (int32 o = 0; o < Ops.Num(); ++o)
			{
				const FFpvWarOpening& O = Ops[o];
				if (O.Kind == EFpvWarOpeningKind::Window && O.bGlazed && !O.bBroken && O.Floor >= 1 && FMath::Abs(O.Normal.Z) < 0.5f && B->IsDetailFloor(O.Floor))
				{
					Pick = o;
					break;
				}
			}
			if (Pick == INDEX_NONE)
			{
				continue;
			}
			for (int32 Variant = 0; Variant < 2 && FlyTried < 6; ++Variant)
			{
				const FFpvWarOpening O = Ops[Pick];
				const FTransform Xf = B->GetActorTransform();
				const FVector Along = FMath::Abs(O.Normal.Y) > 0.5f ? FVector(1, 0, 0) : FVector(0, 1, 0);
				const FVector Aim = O.Center + Along * (Variant == 0 ? 0.0f : O.Width * 0.5f - 10.0f);
				const FVector Nw = Xf.TransformVectorNoScale(O.Normal);
				const FVector Start = Xf.TransformPosition(Aim + O.Normal * 250.0f);
				const FVector PaneW = Xf.TransformPosition(Aim);
				const FVector Vel = -Nw * 2000.0f;
				const float Yaw = static_cast<float>((-Nw).Rotation().Yaw);
				++FlyTried;
				const int32 P0 = B->GetGlassCount();
				FVector End;
				const bool bCrashStow = Pw->RunFlightTest(Start, Yaw, Vel, false, 0.2f, End);
				const float DepthStow = -static_cast<float>(FVector::DotProduct(End - PaneW, Nw));
				const bool bStowOk = !bCrashStow && DepthStow > 60.0f && B->GetGlassCount() < P0;
				B->RepairGlass();
				const bool bCrashBlade = Pw->RunFlightTest(Start, Yaw, Vel, true, 0.2f, End);
				const float Depth = -static_cast<float>(FVector::DotProduct(End - PaneW, Nw));
				const bool bBladeOk = !bCrashBlade && Depth > 60.0f && B->GetGlassCount() < P0;
				B->RepairGlass();
				FlyStowOk += bStowOk ? 1 : 0;
				FlyBladeOk += bBladeOk ? 1 : 0;
				FlyLog += FString::Printf(TEXT(" %s/%s:%s%s+%s(%.0fcm in)"), AFpvWarBuilding::TypeLabel(B->GetType()), Variant ? TEXT("edge") : TEXT("mid"),
					bStowOk ? TEXT("in") : (bCrashStow ? TEXT("CRASH") : TEXT("FAIL")), TEXT(""), bBladeOk ? TEXT("in") : (bCrashBlade ? TEXT("CRASH") : TEXT("FAIL")), Depth);
			}
		}
		Pw->Relaunch(SavedLoc, SavedYaw, FVector::ZeroVector);
		Check(TEXT("fly-stowed-through"), FlyTried > 0 && FlyStowOk == FlyTried);
		Check(TEXT("fly-blade-through"), FlyTried > 0 && FlyBladeOk == FlyTried);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s live flight into windows at 20 m/s: %d runs, stowed through %d, blade through %d;%s"), *MapName, FlyTried, FlyStowOk, FlyBladeOk, *FlyLog);
	}
	// ---- every window of every live twin is enterable: a drone-sized opening (>= 1.8 x 1.8 m), the quad's own
	// sweep from 1.5 m outside goes through the pane (shatter) at least 0.6 m into the room, and there is a floor
	// right under it (the interior is hollow, not a solid block).
	if (AFpvDronePawn* Pw = Pawn.Get())
	{
		int32 WinTotal = 0, WinSize = 0, WinPass = 0, WinFloor = 0;
		FString WinFail;
		FCollisionQueryParams Qf(SCENE_QUERY_STAT(FpvWarWinFloor), false, Pw);
		for (AFpvWarBuilding* B : Buildings)
		{
			if (!IsValid(B))
			{
				continue;
			}
			B->FinishDeferred();
			const TArray<FFpvWarOpening> Ops = B->GetOpenings();
			for (const FFpvWarOpening& O : Ops)
			{
				if (O.Kind != EFpvWarOpeningKind::Window || FMath::Abs(O.Normal.Z) > 0.5f)
				{
					continue;
				}
				++WinTotal;
				const bool bSize = O.Width >= 180.0f && O.Height >= 180.0f;
				const FVector C = B->LocalToWorld3(O.Center);
				const FVector N = B->DirToWorld(O.Normal);
				FVector V = -N * 1500.0f;
				FHitResult H;
				int32 Sh = 0;
				const bool bHit = Pw->SweepWithGlass(C + N * 150.0f, C - N * 150.0f, V, H, true, &Sh);
				const float Depth = bHit ? -static_cast<float>(FVector::DotProduct(H.Location - C, N)) : 150.0f;
				const bool bPass = !bHit || Depth > 60.0f;
				const FVector In = C - N * 100.0f;
				FHitResult G;
				// a floor of this building under the sill, at most one storey down (a room behind the glass, not a void)
				// (shop counters / displays right behind the glass are looked past)
				FCollisionQueryParams Qg = Qf;
				bool bFloorHit = false, bFloor = false;
				float Drop = 9999.0f;
				for (int32 Try = 0; Try < 4 && !bFloor; ++Try)
				{
					bFloorHit = GetWorld()->LineTraceSingleByChannel(G, In, In - FVector(0, 0, 650.0f), ECC_WorldStatic, Qg);
					Drop = bFloorHit ? static_cast<float>(In.Z - G.ImpactPoint.Z) : 9999.0f;
					bFloor = bFloorHit && G.GetActor() == B && Drop >= O.Height * 0.5f - 15.0f && Drop <= O.Height * 0.5f + 330.0f;
					if (!bFloorHit || G.GetActor() != B || Drop >= O.Height * 0.5f - 15.0f)
					{
						break;
					}
					Qg.AddIgnoredComponent(G.GetComponent());
				}
				WinSize += bSize ? 1 : 0;
				WinPass += bPass ? 1 : 0;
				WinFloor += bFloor ? 1 : 0;
				if ((!bSize || !bPass || !bFloor) && WinFail.Len() < 400)
				{
					WinFail += FString::Printf(TEXT(" %s/%dF %.0fx%.0f%s%s%s"), AFpvWarBuilding::TypeLabel(B->GetType()), O.Floor + 1, O.Width, O.Height,
						bSize ? TEXT("") : TEXT(" SMALL"), bPass ? TEXT("") : *FString::Printf(TEXT(" BLOCKED(%s %.0fcm)"), H.GetComponent() ? *H.GetComponent()->GetName() : TEXT("-"), Depth),
						bFloor ? TEXT("") : *FString::Printf(TEXT(" NO-FLOOR(%s %.0fcm)"), bFloorHit && G.GetComponent() ? *G.GetComponent()->GetName() : TEXT("-"), Drop));
				}
			}
			B->RepairGlass();
		}
		Check(TEXT("window-entry"), WinTotal > 0 && WinSize == WinTotal && WinPass == WinTotal && WinFloor == WinTotal);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s windows %d: drone-sized %d, flown through %d, floor inside %d;%s"), *MapName, WinTotal, WinSize, WinPass, WinFloor, *WinFail);
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s buildings %d (%d instances, %d lights): openings clear %d/%d%s, shaft sweeps clear %d/%d"),
		*MapName, Buildings.Num(), Instances, Lights, OpenOk, OpenTotal, FirstBlocked.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (blocked: %s)"), *FirstBlocked), ShaftOk, ShaftTotal);

	// ---- indoor civilians: 8 s of walking room to room, then floors / walls / bounds (every building populated).
	bIndoorLodAll = true;
	RebalanceIndoor();
	for (int32 i = 0; i < 160; ++i)
	{
		UpdateAgents(0.05f, false);
	}
	int32 IndoorN = 0, Clip = 0, OutOfBounds = 0, MaxFloors = 0, Moving = 0;
	float MaxFloorErr = 0.0f;
	TMap<const AFpvWarBuilding*, int64> FloorMask;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		const AFpvWarAgent* A = W.Get();
		const AFpvWarBuilding* B = A ? A->Building.Get() : nullptr;
		if (!A || !A->bIndoor || !B || A->bWreck)
		{
			continue;
		}
		++IndoorN;
		FloorMask.FindOrAdd(B) |= int64(1) << FMath::Min(A->Floor, 62);
		Moving += A->Speed > 20.0f ? 1 : 0;
		const FVector L = A->GetActorLocation();
		FHitResult G;
		const float Err = GroundBelow(L, 120.0f, 300.0f, G) ? FMath::Abs(static_cast<float>(G.ImpactPoint.Z - L.Z)) : 999.0f;
		MaxFloorErr = FMath::Max(MaxFloorErr, Err);
		const FVector2D Dl = B->WorldToLocal(L);
		if (Err >= 1.0f && Err < 999.0f)
		{
			UE_LOG(LogTemp, Warning, TEXT("FPV war selftest: floor err %.1f cm in %s F%d at local (%.0f, %.0f) on %s"), Err, *B->GetName(), A->Floor, Dl.X, Dl.Y,
				G.GetComponent() ? *G.GetComponent()->GetName() : TEXT("?"));
		}
		TArray<FOverlapResult> Ov;
		if (World->OverlapMultiByChannel(Ov, L + FVector(0.0f, 0.0f, 100.0f), FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeCapsule(26.0f, 76.0f), Q))
		{
			++Clip;
			const UPrimitiveComponent* Oc = nullptr;
			for (const FOverlapResult& O : Ov) { if (O.bBlockingHit) { Oc = O.GetComponent(); break; } }
			UE_LOG(LogTemp, Warning, TEXT("FPV war selftest: clip in %s (%s) F%d at local (%.0f, %.0f) z %.0f on %s/%s mat %s"), *B->GetName(), AFpvWarBuilding::TypeLabel(B->GetType()), A->Floor, Dl.X, Dl.Y, L.Z - B->GetActorLocation().Z,
				Oc && Oc->GetOwner() ? *Oc->GetOwner()->GetName() : TEXT("?"), Oc ? *Oc->GetName() : TEXT("?"), Oc && Oc->GetMaterial(0) ? *Oc->GetMaterial(0)->GetName() : TEXT("?"));
		}
		// Inside a walk rect, or on the straight line through a doorway of this floor.
		const FVector2D Lp = B->WorldToLocal(L);
		bool bIn = B->RoomAt(Lp, A->Floor, 3.0f) >= 0;
		for (const FFpvWarDoor& D : B->GetDoors())
		{
			if (!bIn && B->GetRooms()[D.A].Floor == A->Floor)
			{
				const FVector2D T(-D.N.Y, D.N.X);
				bIn = FMath::Abs(FVector2D::DotProduct(Lp - D.P, T)) < 5.0f && FMath::Abs(FVector2D::DotProduct(Lp - D.P, D.N)) < 260.0f;
			}
		}
		OutOfBounds += bIn ? 0 : 1;
	}
	for (const TPair<const AFpvWarBuilding*, int64>& KV : FloorMask)
	{
		MaxFloors = FMath::Max(MaxFloors, FMath::CountBits64((KV.Value)));
	}
	Check(TEXT("indoor-crowd"), IndoorN >= 10 && MaxFloors >= 2);
	Check(TEXT("indoor-floor"), MaxFloorErr < 1.0f);
	Check(TEXT("indoor-walls"), Clip == 0 && OutOfBounds == 0);
	bIndoorLodAll = false;
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s indoor civilians %d (%d walking) on up to %d floors per building, floor error max %.1f cm, wall clipping %d, out of bounds %d"),
		*MapName, IndoorN, Moving, MaxFloors, MaxFloorErr, Clip, OutOfBounds);

	// ---- indoor target on the top floor: label, entry hint, flee within the floor, blade rules.
	AFpvWarBuilding* Tall = nullptr;
	for (AFpvWarBuilding* B : Buildings)
	{
		if (IsValid(B) && (!Tall || B->GetFloors() > Tall->GetFloors()))
		{
			Tall = B;
		}
	}
	FString TargetInfo = TEXT("n/a");
	if (Tall)
	{
		if (AFpvWarAgent* Old = Target.Get())
		{
			if (!Old->bWreck)
			{
				ReleaseAgent(Old);
			}
		}
		const EFpvWarState SavedState = State;
		State = EFpvWarState::Hunting;
		int32 TopDetail = Tall->GetFloors() - 1;
		while (TopDetail > 0 && !Tall->IsDetailFloor(TopDetail))
		{
			--TopDetail;
		}
		const bool bSpawned = SpawnIndoorTarget(Tall, TopDetail);
		AFpvWarAgent* T = Target.Get();
		int32 Fl = -1;
		const bool bIndoor = bSpawned && T && IsTargetIndoor(Fl) && Fl == TopDetail;
		Check(TEXT("indoor-target"), bIndoor);
		if (bIndoor)
		{
			const AFpvDronePawn* P = Pawn.Get();
			const float DistM = P ? static_cast<float>(FVector::Dist(P->GetActorLocation(), T->GetActorLocation())) / 100.0f : 0.0f;
			FVector EP;
			FString EL;
			const bool bEntry = GetEntryHint(EP, EL);
			Check(TEXT("entry-hint"), bEntry);
			Check(TEXT("indoor-kill"), ClassifyPoint(T->GetBodyCenter(), true) == EFpvWarContact::Kill);
			Check(TEXT("indoor-no-blade"), ClassifyPoint(T->GetBodyCenter(), false) == EFpvWarContact::NoBlade);
			AFpvWarAgent* Civ = nullptr;
			for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
			{
				AFpvWarAgent* A = W.Get();
				if (A && A->bIndoor && !A->bTarget && !A->bWreck)
				{
					Civ = A;
					break;
				}
			}
			Check(TEXT("indoor-collateral"), Civ && ClassifyPoint(Civ->GetBodyCenter(), true) == EFpvWarContact::Collateral);
			// Flee: the drone "appears" 1.5 m away; the target runs room to room but stays on its floor, inside.
			const FVector Start = T->GetActorLocation();
			// Drone on the outer side (it came in from the facade), so the target runs into the floor plate.
			FVector Out = (Start - Tall->GetActorLocation()) * FVector(1.0f, 1.0f, 0.0f);
			Out = Out.SizeSquared() > 1.0 ? Out.GetSafeNormal() : FVector(1.0f, 0.0f, 0.0f);
			const FVector FakeDrone = Start + Out * 150.0f + FVector(0.0f, 0.0f, 50.0f);
			for (int32 i = 0; i < 100; ++i)
			{
				UpdateIndoorAgent(T, 0.05f, FakeDrone, false);
			}
			const float Fled = static_cast<float>(FVector::Dist2D(T->GetActorLocation(), Start)) / 100.0f;
			const bool bSameFloor = T->Floor == Fl && FMath::Abs(T->GetActorLocation().Z - Tall->FloorWorldZ(Fl)) < 1.0f && Tall->IsInside(T->GetActorLocation(), 20.0f);
			// (a small shop floor can corner it quickly: then it must at least have opened the gap to the drone)
			const bool bAway = Fled > 2.0f || FVector::Dist2D(T->GetActorLocation(), FakeDrone) > FVector::Dist2D(Start, FakeDrone) + 80.0f;
			Check(TEXT("indoor-flee"), bAway && bSameFloor && T->bFleeing);
			TargetInfo = FString::Printf(TEXT("TARGET: PERSON (%s)  %.0f m, entry %s %.0f m, fled %.1f m on its floor %s"), *GetTargetBuildingLabel(), DistM,
				bEntry ? *EL : TEXT("-"), bEntry && P ? FVector::Dist(EP, P->GetActorLocation()) / 100.0f : 0.0f, Fled, bSameFloor ? TEXT("ok") : TEXT("FAIL"));
		}
		State = SavedState;
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s indoor target: %s (indoor share so far %d/%d contracts)"), *MapName, *TargetInfo, IndoorTargets, TargetsSpawned);

	// ---- crowd tiers.
	const EFpvWarCrowd SavedSetting = CrowdSetting;
	const EFpvWarCrowd SavedLevel = CrowdLevel;
	bool bTiers = true;
	FString Tiers;
	static const int32 Lo[5][2] = { { 0, 0 }, { 8, 4 }, { 22, 10 }, { 40, 16 }, { 70, 22 } };
	static const int32 Hi[5][2] = { { 0, 0 }, { 12, 6 }, { 28, 12 }, { 55, 20 }, { 95, 28 } };
	for (int32 t = 1; t < 5; ++t)
	{
		CrowdSetting = static_cast<EFpvWarCrowd>(t);
		ResolveCrowd(false);
		const bool bOk = CrowdLevel == CrowdSetting && WantPeople >= Lo[t][0] && WantPeople <= Hi[t][0] && WantVehicles >= Lo[t][1] && WantVehicles <= Hi[t][1];
		bTiers &= bOk;
		Tiers += FString::Printf(TEXT("%s %d+%d+%d/bldg%s  "), CrowdName(CrowdLevel), WantPeople, WantVehicles, WantIndoorBase, bOk ? TEXT("") : TEXT("(FAIL)"));
	}
	CrowdSetting = EFpvWarCrowd::Varying;
	CrowdLevel = EFpvWarCrowd::Moderate;
	uint32 Seen = 0;
	for (int32 k = 0; k < 16; ++k)
	{
		ResolveCrowd(false);
		Seen |= 1u << static_cast<uint32>(CrowdLevel);
	}
	Check(TEXT("crowd-tiers"), bTiers);
	Check(TEXT("crowd-varying"), FMath::CountBits64((Seen)) >= 3);

	// PACKED for real: populate and time the per-frame crowd update.
	CrowdSetting = EFpvWarCrowd::Packed;
	ResolveCrowd(false);
	ChooseHotspots();
	SpawnPopulation(true);
	RebalanceIndoor();
	int32 People = 0, Vehicles = 0, Indoor = 0;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		const AFpvWarAgent* A = W.Get();
		if (A && A->bActive && !A->bTarget && !A->bWreck)
		{
			(A->bIndoor ? Indoor : (A->GetKind() == EFpvWarKind::Person ? People : Vehicles)) += 1;
		}
	}
	// median of three 20-frame batches (one GC / OS hitch must not decide it)
	float Batch[3];
	for (int32 b = 0; b < 3; ++b)
	{
		const double TP = FPlatformTime::Seconds();
		for (int32 i = 0; i < 20; ++i)
		{
			UpdateAgents(1.0f / 60.0f, true);
		}
		Batch[b] = static_cast<float>((FPlatformTime::Seconds() - TP) * 1000.0 / 20.0);
	}
	const float FrameMs = FMath::Max(FMath::Min(Batch[0], Batch[1]), FMath::Min(FMath::Max(Batch[0], Batch[1]), Batch[2]));
	Check(TEXT("packed-perf"), FrameMs < 6.0f && People >= 50);
	{
		// Anime people: every live person is a skinned anime NPC, and every named target character builds.
		int32 AnimePeople = 0, AllPeople = 0, PresetsOk = 0;
		AFpvWarAgent* Probe = nullptr;
		for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
		{
			AFpvWarAgent* A = W.Get();
			if (A && A->bActive && A->GetKind() == EFpvWarKind::Person)
			{
				++AllPeople;
				AnimePeople += A->IsAnimeNpc() ? 1 : 0;
				if (!Probe && A->IsAnimeNpc() && !A->bTarget)
				{
					Probe = A;
				}
			}
		}
		if (Probe)
		{
			for (int32 p = 0; p < AFpvWarAgent::NumTargetPresets(); ++p)
			{
				PresetsOk += Probe->DebugApplyPreset(p) > 0 && !Probe->GetTargetName().IsEmpty() ? 1 : 0;
			}
			Probe->SetTargetLook(false, bAnime);
		}
		const bool bRosterFile = FPaths::FileExists(FPaths::ProjectContentDir() / TEXT("WarData/TargetRoster_Anime.json"));
		const bool bSafeArg = FParse::Param(FCommandLine::Get(), TEXT("FpvSafeTargets"));
		const bool bRosterOk = (bRosterFile && !bSafeArg) ? (AFpvWarAgent::UsingAnimeRoster() && AFpvWarAgent::NumTargetPresets() >= 10) : (!AFpvWarAgent::UsingAnimeRoster() && AFpvWarAgent::NumTargetPresets() == 12);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: anime npcs %d models, %d/%d people skinned, %d/%d target characters (%s%s), target '%s'"),
			Kit.Npcs.Num(), AnimePeople, AllPeople, PresetsOk, AFpvWarAgent::NumTargetPresets(), AFpvWarAgent::UsingAnimeRoster() ? TEXT("ANIME ROSTER") : TEXT("SAFE ROSTER"), bRosterOk ? TEXT("") : TEXT(" MISMATCH"), *GetTargetName());
		Check(TEXT("npc-anime"), Kit.Npcs.Num() >= 3 && AllPeople > 0 && AnimePeople == AllPeople && PresetsOk == AFpvWarAgent::NumTargetPresets() && bRosterOk);
	}
	// ---- streaming: fly the stream centre ~1 km away and back; the far side's buildings stream in, the old ones are
	// restored, the live set stays lean and the map's instance counts come back exactly.
	if (RealRecs.Num() > 0)
	{
		auto MapInstances = [&](TMap<const UInstancedStaticMeshComponent*, int32>* Snap)
		{
			int64 N = 0;
			for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
			{
				const UInstancedStaticMeshComponent* Ic = *It;
				const AActor* O = Ic ? Ic->GetOwner() : nullptr;
				if (IsValid(Ic) && Ic->GetWorld() == World && O && !O->IsA<AFpvWarBuilding>() && !O->IsA<AFpvWarAgent>() && O != this
					&& !O->IsA<AFpvWarFx>() && !O->IsA<AFpvWarBeacon>() && !O->IsA<APawn>())
				{
					int32 Vis = 0;
					for (const FInstancedStaticMeshInstanceData& Id : Ic->PerInstanceSMData)
					{
						Vis += Id.Transform.GetScaleVector().IsNearlyZero() ? 0 : 1;
					}
					N += Vis;
					if (Snap) { Snap->Add(Ic, Vis); }
				}
			}
			return N;
		};
		const FVector Home = LastStreamCenter;
		StreamRealBuildings(Home, 1000);
		TSet<int32> Before;
		for (int32 i = 0; i < RealRecs.Num(); ++i)
		{
			if (RealRecs[i].Live.IsValid()) { Before.Add(i); }
		}
		TMap<const UInstancedStaticMeshComponent*, int32> Snap0;
		const int64 Inst0 = MapInstances(&Snap0);
		auto RemovedTotal = [&]() { int64 N = 0; for (const FRealRec& Rr : RealRecs) { N += Rr.Removed.Num(); } return N + RemovedInstances.Num(); };
		const int64 Rem0 = RemovedTotal();
		int32 FarIdx = INDEX_NONE;
		int32 BestN = 0;
		for (int32 i = 0; i < RealRecs.Num(); ++i)
		{
			const float D = static_cast<float>(FVector::Dist2D(RealRecs[i].C, Home));
			if (D > StreamOut * 1.6f && D < 250000.0f && !RealRecs[i].bBad)
			{
				if ((i % FMath::Max(1, RealRecs.Num() / 4000)) != 0)
				{
					continue;
				}
				TArray<int32> Nb;
				GatherRecs(RealRecs[i].C, StreamIn, Nb);
				const int32 N = Nb.Num();
				if (N > BestN) { BestN = N; FarIdx = i; }
			}
		}
		int32 FarLive = 0, MaxLive = 0, MaxLights = 0, MaxInst = 0, Swaps = 0, Over2 = 0, Flo2 = 0;
		bool bOldGone = true;
		double SwapMs = 0.0;
		if (FarIdx != INDEX_NONE)
		{
			const FVector FarC = RealRecs[FarIdx].C;
			// Fly there in 100 m hops, one swap per hop-tick like the live game.
			for (int32 h = 1; h <= 40; ++h)
			{
				const FVector P = FMath::Lerp(Home, FarC, FMath::Min(1.0f, h / 20.0f));
				for (int32 t = 0; t < 3; ++t)
				{
					const double T0 = FPlatformTime::Seconds();
					const int32 S = StreamRealBuildings(P, 1);
					SwapMs = FMath::Max(SwapMs, (FPlatformTime::Seconds() - T0) * 1000.0);
					Swaps += S;
				}
				int32 HopLights = 0, HopInst = 0;
				for (AFpvWarBuilding* Hb : Buildings) { if (IsValid(Hb)) { HopLights += Hb->GetLightCount(); HopInst += Hb->GetInstanceCount(); } }
				MaxLive = FMath::Max(MaxLive, LiveRealCount());
				MaxLights = FMath::Max(MaxLights, HopLights);
				MaxInst = FMath::Max(MaxInst, HopInst);
			}
			StreamRealBuildings(FarC, 1000);
			for (int32 i = 0; i < RealRecs.Num(); ++i)
			{
				if (RealRecs[i].Live.IsValid())
				{
					FarLive += FVector::Dist2D(RealRecs[i].C, FarC) < StreamOut + FMath::Max(RealRecs[i].Hx, RealRecs[i].Hy) ? 1 : 0;
					bOldGone &= !Before.Contains(i) || RealRecordOf(Target.IsValid() ? Target->Building.Get() : nullptr) == i;
				}
			}
			AuditRealBuildings(Over2, Flo2, 6);
			StreamRealBuildings(Home, 1000);
		}
		bool bSame = true;
		FString SetDiff;
		for (int32 i = 0; i < RealRecs.Num(); ++i)
		{
			const bool bS = RealRecs[i].Live.IsValid() == Before.Contains(i);
			bSame &= bS;
			if (!bS && SetDiff.Len() < 300)
			{
				SetDiff += FString::Printf(TEXT(" %d%s(%s, %.0f m%s)"), i, Before.Contains(i) ? TEXT("-") : TEXT("+"), RealRecs[i].bBad ? TEXT("bad") : TEXT("ok"),
					FVector::Dist2D(RealRecs[i].C, Home) / 100.0f, RealRecs[i].bDynamic ? TEXT(", dyn") : TEXT(""));
			}
		}
		if (!bSame)
		{
			UE_LOG(LogTemp, Warning, TEXT("FPV war selftest: %s home set differs:%s"), *MapName, *SetDiff);
		}
		TMap<const UInstancedStaticMeshComponent*, int32> Snap1;
		const int64 Inst1 = MapInstances(&Snap1);
		const int64 Rem1 = RemovedTotal();
		int32 HomeOver = 0, HomeFlo = 0;
		AuditRealBuildings(HomeOver, HomeFlo, 6);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: streaming conservation: map+removed %lld -> %lld (removed %lld -> %lld), home audit %d/%d"), Inst0 + Rem0, Inst1 + Rem1, Rem0, Rem1, HomeOver, HomeFlo);
		int32 Diffs = 0;
		for (const TPair<const UInstancedStaticMeshComponent*, int32>& KV : Snap1)
		{
			const int32* B0 = Snap0.Find(KV.Key);
			if ((!B0 || *B0 != KV.Value) && Diffs++ < 6)
			{
				UE_LOG(LogTemp, Log, TEXT("FPV war selftest: streaming instance shift %s.%s (%s): %d -> %d"), *GetNameSafe(KV.Key->GetOwner()),
					*KV.Key->GetName(), *GetNameSafe(KV.Key->GetOwner() ? KV.Key->GetOwner()->GetClass() : nullptr), B0 ? *B0 : -1, KV.Value);
			}
		}
		Check(TEXT("streaming"), FarIdx != INDEX_NONE && FarLive >= 1 && bOldGone && bSame && Inst0 + Rem0 == Inst1 + Rem1 && HomeOver == 0 && HomeFlo == 0 && MaxLive <= StreamCap() + 3 && Over2 == 0 && Flo2 == 0);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s streaming: ~%.0f m trip, %d swaps (worst %.0f ms), far side %d live, old restored %s, back home same set %s, map instances %lld -> %lld, peak %d live / %d instances / %d lights, far audit %d/%d"),
			*MapName, FarIdx != INDEX_NONE ? FVector::Dist2D(RealRecs[FarIdx].C, Home) / 100.0f : 0.0f, Swaps, SwapMs, FarLive, bOldGone ? TEXT("yes") : TEXT("NO"), bSame ? TEXT("yes") : TEXT("NO"),
			Inst0, Inst1, MaxLive, MaxInst, MaxLights, Over2, Flo2);

		// Floating building:part boxes of the base map: every listed one found and fixed (extended / removed).
		Check(TEXT("floaters"), FixupsApplied == FixupsListed);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s floaters: %d of %d fixed"), *MapName, FixupsApplied, FixupsListed);

		// Coverage: ground-standing facade blocks (>= 6 x 6 m, >= 6 m tall) within 300 m that have an enterable twin.
		int32 Blocks = 0, Covered = 0;
		FString Miss;
		UInstancedStaticMeshComponent* ListedIsm = nullptr;
		UInstancedStaticMeshComponent* UnlistedIsm = nullptr;
		int32 ListedItem = INDEX_NONE, UnlistedItem = INDEX_NONE, ListedRec = INDEX_NONE;
		{
			const FBox Area(Home - FVector(30000.0, 30000.0, 100000.0), Home + FVector(30000.0, 30000.0, 100000.0));
			for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
			{
				UInstancedStaticMeshComponent* Ism = *It;
				if (!IsMapIsm(Ism) || !Ism->IsVisible() || !Ism->Bounds.GetBox().Intersect(Area) || !IsFacadeKind(AnimeKindOfMat(Ism->GetMaterial(0))))
				{
					continue;
				}
				const UStaticMesh* Mesh = Ism->GetStaticMesh();
				if (!Mesh || !Mesh->GetBounds().GetBox().GetExtent().Equals(FVector(50.0), 3.0))
				{
					continue;
				}
				FCollisionQueryParams Qg(SCENE_QUERY_STAT(FpvWarCoverage), false, Pawn.Get());
				Qg.AddIgnoredComponent(Ism);
				for (int32 i : Ism->GetInstancesOverlappingBox(Area, true))
				{
					FTransform Xf;
					if (!Ism->GetInstanceTransform(i, Xf, true) || Xf.GetScale3D().IsNearlyZero())
					{
						continue;
					}
					const FVector He = FVector(50.0) * Xf.GetScale3D().GetAbs();
					const FVector L = Xf.GetLocation();
					if (FMath::Min(He.X, He.Y) < 300.0 || He.Z < 300.0 || FVector::Dist2D(L, Home) > 30000.0)
					{
						continue;
					}
					FHitResult G;
					if (!GetWorld()->LineTraceSingleByChannel(G, FVector(L.X, L.Y, L.Z - He.Z + 300.0), FVector(L.X, L.Y, L.Z - He.Z - 600.0), ECC_WorldStatic, Qg))
					{
						continue;   // elevated tier / part, not a building of its own
					}
					++Blocks;
					const int32 Ri = RecordForInstance(Ism, i, false);
					if (Ri != INDEX_NONE)
					{
						++Covered;
						if (!ListedIsm && !RealRecs[Ri].Live.IsValid() && !RealRecs[Ri].bBad && FVector::Dist2D(L, Home) > 8000.0)
						{
							ListedIsm = Ism; ListedItem = i; ListedRec = Ri;
						}
					}
					else
					{
						if (!UnlistedIsm && FMath::Min(He.X, He.Y) >= 300.0) { UnlistedIsm = Ism; UnlistedItem = i; }
						if (Miss.Len() < 400) { Miss += FString::Printf(TEXT(" (%.0f,%.0f %.0fx%.0fx%.0fm)"), L.X / 100.0, L.Y / 100.0, He.X * 0.02, He.Y * 0.02, He.Z * 0.02); }
					}
				}
			}
		}
		const float CovPct = Blocks > 0 ? 100.0f * Covered / Blocks : 100.0f;
		Check(TEXT("coverage"), CovPct >= 85.0f);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s coverage: %d of %d ground-standing blocks within 300 m enterable (%.1f%%), %d records listed; unlisted e.g.%s"),
			*MapName, Covered, Blocks, CovPct, RealRecs.Num(), *Miss);

		// Blade hit on a block that is not live yet -> converted on the spot (listed record, and a dynamic one).
		{
			bool bListedOk = ListedIsm == nullptr, bDynOk = UnlistedIsm == nullptr;
			if (ListedIsm)
			{
				FHitResult Hh;
				Hh.Component = ListedIsm;
				Hh.Item = ListedItem;
				Hh.bBlockingHit = true;
				LastConvertFrame = 0;
				bListedOk = ConvertAtHit(Hh) && RealRecs[ListedRec].Live.IsValid();
			}
			if (UnlistedIsm)
			{
				FHitResult Hh;
				Hh.Component = UnlistedIsm;
				Hh.Item = UnlistedItem;
				Hh.bBlockingHit = true;
				LastConvertFrame = 0;
				const int32 Before0 = DynamicMade;
				const bool bConv = ConvertAtHit(Hh);
				// elevated / non-building blocks (or ones under a bridge deck) are refused on purpose; an accepted one must
				// come up live, and a refusal must leave nothing half-built behind
				bDynOk = bConv ? (DynamicMade > Before0 && RealRecs.Last().Live.IsValid()) : (DynamicMade == Before0 || !RealRecs.Last().Live.IsValid());
			}
			Check(TEXT("convert-on-hit"), bListedOk && bDynOk);
			UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s convert-on-hit: listed %s, unlisted %s (%d dynamic records)"), *MapName,
				ListedIsm ? (bListedOk ? TEXT("ok") : TEXT("FAIL")) : TEXT("n/a"), UnlistedIsm ? (bDynOk ? TEXT("ok") : TEXT("FAIL")) : TEXT("n/a"), DynamicMade);
			StreamRealBuildings(Home, 1000);
		}

		// Velocity lookahead: flying at 35 m/s toward a block 450-700 m away, its twin is live before arrival.
		{
			int32 Tgt = INDEX_NONE;
			TArray<int32> Ring;
			GatherRecs(Home, 70000.0f, Ring);
			for (int32 i : Ring)
			{
				const float D = static_cast<float>(FVector::Dist2D(RealRecs[i].C, Home));
				if (D > 45000.0f && D < 70000.0f && !RealRecs[i].Live.IsValid() && !RealRecs[i].bBad && !RealRecs[i].bDynamic)
				{
					Tgt = i;
					break;
				}
			}
			bool bReady = false;
			float AtDist = 0.0f;
			if (Tgt != INDEX_NONE)
			{
				const FVector Goal(RealRecs[Tgt].C.X, RealRecs[Tgt].C.Y, Home.Z);
				const FVector V = (Goal - Home).GetSafeNormal2D() * 3500.0f;
				FVector Pp = Home;
				for (int32 s = 0; s < 400; ++s)
				{
					Pp += V * 0.12f;
					StreamRealBuildings(Pp, 1, V);
					const float D = static_cast<float>(FVector::Dist2D(Goal, Pp)) - FMath::Max(RealRecs[Tgt].Hx, RealRecs[Tgt].Hy);
					if (RealRecs[Tgt].Live.IsValid())
					{
						bReady = true;
						AtDist = D;
						break;
					}
					if (D < 0.0f)
					{
						break;
					}
				}
				StreamRealBuildings(Home, 1000);
			}
			Check(TEXT("lookahead"), Tgt == INDEX_NONE || (bReady && AtDist > 1500.0f));
			UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s lookahead: target %d live %s %.0f m (%.1f s) before reaching it, stream cap %d (%.0f fps)"), *MapName, Tgt,
				bReady ? TEXT("yes") : TEXT("NO"), AtDist / 100.0f, AtDist / 3500.0f, StreamCap(), FpsAvg);
		}

		// Real panes sit exactly on the painted window grid (world-aligned bay phase) of the block they replace.
		{
			int32 GridB = 0, Panes = 0, Bad = 0;
			for (AFpvWarBuilding* Gb : Buildings)
			{
				if (!IsValid(Gb) || !Gb->GetSpec().bWinGrid)
				{
					continue;
				}
				++GridB;
				const FFpvWarBuildingSpec& Gs = Gb->GetSpec();
				const FTransform Gx = Gb->GetActorTransform();
				for (const FFpvWarOpening& O : Gb->GetOpenings())
				{
					if (O.Kind != EFpvWarOpeningKind::Window || !O.bGlazed || FMath::Abs(O.Normal.Z) > 0.5f)
					{
						continue;
					}
					if (Gs.bWinCurtain && FMath::Abs(O.Width - (Gs.WinBay * 3.0f - 12.0f)) > 2.0f)
					{
						continue;   // corner-filling curtain panes are wider / narrower than a painted bay triple
					}
					const FVector Pw = Gx.TransformPosition(O.Center);
					const FVector Nw = Gx.TransformVectorNoScale(O.Normal);
					const FVector2D Tw = FVector2D(-Nw.Y, Nw.X).GetSafeNormal();
					const float U = static_cast<float>(Pw.X * Tw.X + Pw.Y * Tw.Y);
					const float Pitch = (O.Floor == 0 && Gs.WinGround > 0.0f && !Gs.bWinCurtain) ? Gs.WinBay * 1.5f : Gs.WinBay;
					const float Err = FMath::Abs(FMath::Frac(U / Pitch) - 0.5f) * Pitch;
					++Panes;
					Bad += Err > 3.0f ? 1 : 0;
				}
			}
			Check(TEXT("window-grid"), GridB > 0 && Panes > 0 && Bad == 0);
			UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s window-grid: %d live buildings on the painted grid, %d panes, %d off-grid"), *MapName, GridB, Panes, Bad);
		}
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s crowd tiers: %s| varying saw %d tiers | PACKED placed %d people + %d vehicles + %d indoors, crowd update %.2f ms/frame"),
		*MapName, *Tiers, FMath::CountBits64((Seen)), People, Vehicles, Indoor, FrameMs);
	CrowdSetting = SavedSetting;
	CrowdLevel = SavedLevel;
}


void AFpvWarDirector::SelfTest()
{
	const double T0 = FPlatformTime::Seconds();
	AFpvWarAgent* T = Target.Get();
	int32 People = 0, Vehicles = 0;
	auto GroundError = [this](const AFpvWarAgent* A) -> float
	{
		FHitResult G;
		if (!GroundBelow(A->GetActorLocation(), 160.0f, 500.0f, G))
		{
			return 9999.0f;
		}
		return FMath::Abs(static_cast<float>(G.ImpactPoint.Z - A->GetActorLocation().Z));
	};
	float MaxErr0 = 0.0f;
	TMap<AFpvWarAgent*, FVector> Start;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		AFpvWarAgent* A = W.Get();
		if (!A)
		{
			continue;
		}
		if (!A->bTarget)
		{
			(A->GetKind() == EFpvWarKind::Person ? People : Vehicles) += 1;
		}
		MaxErr0 = FMath::Max(MaxErr0, GroundError(A));
		Start.Add(A, A->GetActorLocation());
	}

	// 20 s of crowd / traffic simulation at 20 Hz (the drone parked at the spawn).
	const int32 RecycledBefore = Recycled;
	DbgReversals = DbgGroundRejects = DbgDetours = 0;
	DbgRoadSamples = DbgRoadOff = DbgRoadSurface = 0;
	DbgRoadWorst = -1.0e9f;
	DbgRoadSurfaceName.Reset();
	int32 OffGraphVehicles = 0;
	int32 VehicleSamples = 0;
	for (int32 i = 0; i < 400; ++i)
	{
		UpdateAgents(0.05f, false);
		if (Roads.IsValid() && i % 10 == 9)
		{
			// Every vehicle position must be on a carriageway (graph lane within the road's half width, road surface below).
			for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
			{
				const AFpvWarAgent* A = W.Get();
				if (!A || !A->bActive || A->bWreck || A->bIndoor || A->GetKind() == EFpvWarKind::Person)
				{
					continue;
				}
				++VehicleSamples;
				if (!A->bOnRoad)
				{
					++OffGraphVehicles;
					continue;
				}
				++DbgRoadSamples;
				const FVector L = A->GetActorLocation();
				float Excess = 0.0f;
				Roads.OnRoad(L, 0.0f, &Excess);
				DbgRoadWorst = FMath::Max(DbgRoadWorst, Excess);
				if (Excess > 40.0f)
				{
					++DbgRoadOff;
					continue;
				}
				FHitResult G;
				if (GroundBelow(L, 100.0f, 300.0f, G) && !IsRoadHit(G, L))
				{
					++DbgRoadSurface;
					if (DbgRoadSurfaceName.IsEmpty() && G.GetComponent())
					{
						const UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(G.GetComponent());
				DbgRoadSurfaceName = G.GetComponent()->GetPathName() + TEXT(" [") + ((SMC && SMC->GetStaticMesh()) ? SMC->GetStaticMesh()->GetName() : FString(TEXT("?"))) + TEXT("]");
					}
				}
			}
		}
	}
	float MaxErr = 0.0f;
	float Moved = 0.0f;
	int32 Counted = 0;
	int32 Stuck = 0;
	float TargetMoved = 0.0f;
	float KindMoved[3] = { 0.0f, 0.0f, 0.0f };
	int32 KindCount[3] = { 0, 0, 0 };
	for (const TPair<AFpvWarAgent*, FVector>& KV : Start)
	{
		AFpvWarAgent* A = KV.Key;
		if (!IsValid(A) || !A->bActive)
		{
			continue;
		}
		const float Err = GroundError(A);
		if (Err > MaxErr && Err > 50.0f)
		{
			UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s ground error %.0f cm on a %s%s%s at %s (path z %.0f)"), *MapName, Err, KindName(A->GetKind()),
				A->bOnRoad ? TEXT(" (road)") : TEXT(""), A->bIndoor ? TEXT(" (indoor)") : TEXT(""), *A->GetActorLocation().ToCompactString(), A->LastGroundZ);
		}
		MaxErr = FMath::Max(MaxErr, Err);
		const float M = static_cast<float>(FVector::Dist2D(A->GetActorLocation(), KV.Value)) / 100.0f;
		Moved += M;
		++Counted;
		const int32 Ki = static_cast<int32>(A->GetKind());
		KindMoved[Ki] += M;
		KindCount[Ki] += 1;
		Stuck += (M < 2.0f || A->StuckTime > 1.5f) ? 1 : 0;
		if (A == T)
		{
			TargetMoved = M;
		}
	}

	// Contact rules.
	FString Logic;
	int32 Pass = 0, Total = 0;
	auto Check = [&](const TCHAR* Name, bool bOk)
	{
		++Total;
		Pass += bOk ? 1 : 0;
		Logic += FString::Printf(TEXT("%s%s=%s"), Logic.IsEmpty() ? TEXT("") : TEXT(" "), Name, bOk ? TEXT("ok") : TEXT("FAIL"));
	};
	AFpvWarAgent* Civ = nullptr;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		AFpvWarAgent* A = W.Get();
		if (A && !A->bTarget && !A->bWreck && (!Civ || A->GetKind() != EFpvWarKind::Person))
		{
			// Prefer a vehicle (box graze test), any civilian otherwise.
			Civ = A;
			if (A->GetKind() != EFpvWarKind::Person)
			{
				break;
			}
		}
	}
	if (T)
	{
		// Make sure no civilian overlaps the probe points.
		// Person targets die to blade contact; vehicle targets only bounce the blade (detonate only).
		const EFpvWarContact Want = T->GetKind() == EFpvWarKind::Person ? EFpvWarContact::Kill : EFpvWarContact::Bounce;
		Check(TEXT("blade-kill"), ClassifyPoint(T->GetBodyCenter(), true) == Want
			|| ClassifyPoint(T->GetBodyCenter(), true) == EFpvWarContact::Collateral);
		Check(TEXT("no-blade"), ClassifyPoint(T->GetBodyCenter(), false) != EFpvWarContact::Kill);
		Check(TEXT("miss"), ClassifyPoint(T->GetBodyCenter() + FVector(0.0f, 0.0f, T->GetHeight() + 400.0f), true) == EFpvWarContact::None);
	}
	if (Civ)
	{
		Check(TEXT("collateral"), ClassifyPoint(Civ->GetBodyCenter(), false) == EFpvWarContact::Collateral);
		Check(TEXT("collateral-blade"), ClassifyPoint(Civ->GetBodyCenter(), true) == EFpvWarContact::Collateral);
		FVector C, E;
		FQuat Q;
		Civ->GetBodyBox(C, E, Q);
		const FVector Side = Q.RotateVector(FVector(0.0f, 1.0f, 0.0f));
		const float Half = Civ->GetKind() == EFpvWarKind::Person ? 30.0f : static_cast<float>(E.Y);
		Check(TEXT("graze"), ClassifyPoint(C + Side * (Half + DroneRadius - 3.0f), false) == EFpvWarContact::Collateral);
		Check(TEXT("clear"), ClassifyPoint(C + Side * (Half + DroneRadius + 60.0f), false) == EFpvWarContact::None
			|| ClassifyPoint(C + Side * (Half + DroneRadius + 60.0f), false) == EFpvWarContact::Collateral);
	}

	// Re-launch vantage point for this target.
	FString RelaunchInfo = TEXT("n/a");
	if (T)
	{
		FVector RL;
		float Yaw = 0.0f;
		const FVector From = (SpawnPoint - T->GetActorLocation()).GetSafeNormal2D();
		const bool bFound = FindRelaunchPoint(T->GetActorLocation(), From.IsNearlyZero() ? FVector::ForwardVector : From, RL, Yaw);
		RelaunchInfo = FString::Printf(TEXT("%s %.0f m up, %.0f m out"), bFound ? TEXT("ok") : TEXT("fallback"),
			(RL.Z - T->GetActorLocation().Z) / 100.0f, FVector::Dist2D(RL, T->GetActorLocation()) / 100.0f);
	}

	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s target %s %s, %d civilians + %d vehicles, ground err start %.0f cm / after 20 s %.0f cm, moved avg %.1f m (target %.1f m), %d slow/stuck, %d recycled, %d spawn misses, logic %d/%d [%s], relaunch %s, %.0f ms"),
		*MapName, KindName(TargetKind), T ? TEXT("placed") : TEXT("MISSING"), People, Vehicles, MaxErr0, MaxErr,
		Counted > 0 ? Moved / Counted : 0.0f, TargetMoved, Stuck, Recycled - RecycledBefore, SpawnFailures, Pass, Total, *Logic, *RelaunchInfo,
		(FPlatformTime::Seconds() - T0) * 1000.0);
	// Full kill flow: kill -> hitstop -> next target -> re-launch above it.
	FString Flow = TEXT("n/a");
	if (T && Pawn.IsValid())
	{
		AFpvDronePawn* P = Pawn.Get();
		State = EFpvWarState::Hunting;
		const int32 ScoreBefore = Score;
		OnKill(T, T->GetBodyCenter(), true);
		const bool bStrike = State == EFpvWarState::Strike && P->IsSimFrozen() && Score > ScoreBefore && T->bWreck;
		AFpvWarAgent* Next = Target.Get();
		const bool bNext = Next && Next != T && Next->bTarget;
		Relaunch();
		const bool bFlying = State == EFpvWarState::Hunting && !P->IsSimFrozen() && FVector::Dist(P->GetActorLocation(), RelaunchLoc) < 5.0f;
		const float NextDistM = Next ? static_cast<float>(FVector::Dist(P->GetActorLocation(), Next->GetActorLocation())) / 100.0f : -1.0f;
		Check(TEXT("kill-flow"), bStrike && bNext && bFlying);
		Flow = FString::Printf(TEXT("strike %s, next %s %s at %.0f m, relaunch %s, +%d"), bStrike ? TEXT("ok") : TEXT("FAIL"),
			Next ? KindName(Next->GetKind()) : TEXT("-"), bNext ? TEXT("ok") : TEXT("FAIL"), NextDistM, bFlying ? TEXT("ok") : TEXT("FAIL"), Score - ScoreBefore);
		Score = 0;
		Kills = 0;
		Streak = 0;
		BestStreak = 0;
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s kill flow: %s"), *MapName, *Flow);
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s movement avg person %.1f m / car %.1f m / van %.1f m in 20 s; detours %d, reversals %d, ground rejects %d"),
		*MapName, KindCount[0] ? KindMoved[0] / KindCount[0] : 0.0f, KindCount[1] ? KindMoved[1] / KindCount[1] : 0.0f, KindCount[2] ? KindMoved[2] / KindCount[2] : 0.0f,
		DbgDetours, DbgReversals, DbgGroundRejects);
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: ground rejects nohit %d slope %d water %d up %d down %d (first up: %s) (first water: %s)"), DbgWhy[0], DbgWhy[1], DbgWhy[2], DbgWhy[3], DbgWhy[4], *DbgWhyName, *DbgWaterName);
	if (Roads.IsValid())
	{
		const int32 OnRoad = DbgRoadSamples - DbgRoadOff - DbgRoadSurface;
		const float Ratio = VehicleSamples > 0 ? 100.0f * OnRoad / VehicleSamples : 0.0f;
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s road placement misses: no-candidates %d, short/undrivable %d, near-drone %d, crowded %d, body-blocked %d; %d edges surveyed (%d undrivable)"), *MapName,
			DbgPlace[0], DbgPlace[1], DbgPlace[2], DbgPlace[3], DbgPlace[4], EdgeDrive.Num(), [this]() { int32 Bad = 0; for (const TPair<int32, bool>& Kv : EdgeDrive) { Bad += Kv.Value ? 0 : 1; } return Bad; }());
		Check(TEXT("roads"), VehicleSamples > 0 && OffGraphVehicles == 0 && DbgRoadOff == 0 && DbgRoadSurface == 0);
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s roads: graph %d nodes / %d edges (%s-hand), road ratio %.1f%% (%d of %d vehicle samples on carriageway; %d off-graph, %d off-road, %d park/grass/sidewalk intrusions%s), worst lateral excess %.0f cm"),
			*MapName, Roads.Nodes.Num(), Roads.Edges.Num(), Roads.bLeftHand ? TEXT("left") : TEXT("right"), Ratio, OnRoad, VehicleSamples, OffGraphVehicles, DbgRoadOff, DbgRoadSurface,
			DbgRoadSurfaceName.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", first %s"), *DbgRoadSurfaceName), DbgRoadWorst);
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s roads: no road graph (open-ground routing)"), *MapName);
	}
	{
		FString World;
		SelfTestWorld(World, Pass, Total);
		Logic += TEXT(" ") + World;
	}
	{
		FString Combat;
		SelfTestCombat(Combat, Pass, Total);
		Logic += TEXT(" ") + Combat;
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest: %s checks %d/%d [%s]"), *MapName, Pass, Total, *Logic);
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest done: %s %s"), *MapName, (T && Pass == Total) ? TEXT("PASS") : TEXT("CHECK"));
}
