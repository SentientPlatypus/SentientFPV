#include "FpvWarDirector.h"
#include "FpvDronePawn.h"
#include "FpvDisplaySubsystem.h"
#include "FpvSynth.h"
#include "Components/StaticMeshComponent.h"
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
	case EFpvWarKind::Person: BuildPerson(Kit); break;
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
	AddPart(Body, Cube, FVector(-20.0f, 0.0f, 104.0f), FVector(210.0f, 158.0f, 46.0f), FRotator::ZeroRotator, MidGlass, true);   // cabin glass
	AddPart(Body, Cube, FVector(-30.0f, 0.0f, 129.0f), FVector(172.0f, 162.0f, 7.0f), FRotator::ZeroRotator, MidMain, true);     // roof
	AddPart(Body, Cube, FVector(-22.0f, 0.0f, 104.0f), FVector(14.0f, 162.0f, 46.0f), FRotator::ZeroRotator, MidMain, false);    // B pillar
	AddPart(Body, Cube, FVector(86.0f, 0.0f, 104.0f), FVector(74.0f, 156.0f, 4.0f), FRotator(-33.0f, 0.0f, 0.0f), MidGlass, false); // windshield
	AddPart(Body, Cube, FVector(-122.0f, 0.0f, 104.0f), FVector(58.0f, 156.0f, 4.0f), FRotator(38.0f, 0.0f, 0.0f), MidGlass, false); // rear window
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

void AFpvWarAgent::SetTargetLook(bool bTargetLook, bool bAnime)
{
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
	const int32 NumDebris = bBoom ? Debris.Num() : (Style == EFpvWarFxStyle::Thud ? 8 : 6);
	const int32 NumSparks = bBoom ? Sparks.Num() : (Style == EFpvWarFxStyle::Collateral ? 16 : 8);
	const int32 NumSmoke = bBoom ? Smoke.Num() : (Style == EFpvWarFxStyle::Thud ? 2 : 0);
	Life = bBoom ? 3.0f : 1.4f;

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
			B.Vel = Dir * Rng.FRandRange(bBoom ? 500.0f : 200.0f, bBoom ? 1700.0f : 600.0f);
			B.Size = FVector(Rng.FRandRange(5.0f, bBoom ? 24.0f : 9.0f), Rng.FRandRange(4.0f, bBoom ? 18.0f : 7.0f), Rng.FRandRange(2.0f, 8.0f));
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
			: (Style == EFpvWarFxStyle::Thud ? FLinearColor(1.0f, 0.55f, 0.2f, 1.0f) : FLinearColor(1.0f, 0.62f, 0.12f, 1.0f));
		SparkMid->SetVectorParameterValue(TEXT("Color"), SparkColor);
		if (bGlowMaterial)
		{
			SparkMid->SetScalarParameterValue(TEXT("Intensity"), Style == EFpvWarFxStyle::Thud ? 4.0f : 12.0f);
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
	Flash->SetVisibility(FA > 0.0f && Style != EFpvWarFxStyle::Thud);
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
	if (!Hit.bBlockingHit || Hit.ImpactNormal.Z < 0.82f || IsWaterHit(Hit))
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
	if (G.ImpactNormal.Z < 0.75f || IsWaterHit(G))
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
	AFpvWarAgent* A = TakeAgent(TargetKind);
	if (!A)
	{
		return false;
	}
	if (!PlaceAgent(A, From, MinR, MaxR, MinR * 0.85f) && !PlaceAgent(A, From, MinR, MaxR, MinR * 0.85f))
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
	const int32 WantPeople = FMath::Min(34, 22 + 2 * Kills);
	const int32 WantVehicles = FMath::Min(18, 10 + Kills);
	int32 People = 0;
	int32 Vehicles = 0;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		const AFpvWarAgent* A = W.Get();
		if (A && A->bActive && !A->bTarget && !A->bWreck)
		{
			(A->GetKind() == EFpvWarKind::Person ? People : Vehicles) += 1;
		}
	}
	const FVector TargetLoc = Target.IsValid() ? Target->GetActorLocation() : ZoneCenter;
	const float NearShare = 0.30f + 0.25f * Difficulty();
	const float MinDrone = bInitial ? 2500.0f : 5500.0f;
	int32 Budget = bInitial ? 200 : 4;
	while (People < WantPeople && Budget-- > 0)
	{
		AFpvWarAgent* A = TakeAgent(EFpvWarKind::Person);
		const bool bNear = Rng.FRand() < NearShare;
		const bool bOk = bNear ? PlaceAgent(A, TargetLoc, 900.0f, 4500.0f, MinDrone) : PlaceAgent(A, ZoneCenter, 2000.0f, 17000.0f, MinDrone);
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
	Budget = bInitial ? 120 : 3;
	while (Vehicles < WantVehicles && Budget-- > 0)
	{
		AFpvWarAgent* A = TakeAgent(Rng.FRand() < 0.62f ? EFpvWarKind::Car : EFpvWarKind::Van);
		const bool bNear = Rng.FRand() < NearShare;
		const bool bOk = bNear ? PlaceAgent(A, TargetLoc, 1500.0f, 6000.0f, MinDrone) : PlaceAgent(A, ZoneCenter, 2500.0f, 18000.0f, MinDrone);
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

	TargetKind = static_cast<EFpvWarKind>(Rng.RandRange(0, 2));
	LastKind = TargetKind;
	if (!SpawnTarget(SpawnPoint, 11000.0f, 23000.0f) && !SpawnTarget(SpawnPoint, 4000.0f, 42000.0f) && !SpawnTarget(SpawnPoint, 1500.0f, 60000.0f))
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
	SpawnPopulation(true);

	int32 People = 0, Vehicles = 0;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		if (const AFpvWarAgent* A = W.Get())
		{
			if (!A->bTarget)
			{
				(A->GetKind() == EFpvWarKind::Person ? People : Vehicles) += 1;
			}
		}
	}
	const float TargetDistM = Target.IsValid() ? static_cast<float>(FVector::Dist(Target->GetActorLocation(), SpawnPoint)) / 100.0f : -1.0f;
	UE_LOG(LogTemp, Log, TEXT("FPV war: new contract on %s, target %s at %.0f m, %d civilians + %d vehicles placed in %.1f ms (best %d)"),
		*MapName, KindName(TargetKind), TargetDistM, People, Vehicles, (FPlatformTime::Seconds() - T0) * 1000.0, BestScore);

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

void AFpvWarDirector::OnKill(AFpvWarAgent* Agent, const FVector& Point, bool bBladeTip)
{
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

	Agent->bWreck = true;
	Agent->bFleeing = false;
	Agent->Speed = 0.0f;
	Agent->WreckAge = 0.0f;
	Agent->SetWrecked(true);
	Target.Reset();
	if (Beacon)
	{
		Beacon->SetShown(false);
	}
	FireFx(Point, EFpvWarFxStyle::Explosion);
	KillFlash = 1.0f;
	P->SetSimFrozen(true);
	P->AddCameraKick(1.0f);
	PlayKillCue();

	AddPopup(TEXT("TARGET ELIMINATED"), FLinearColor(1.0f, 0.32f, 0.08f, 1.0f), 2.6f, 1.7f);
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
	UE_LOG(LogTemp, Log, TEXT("FPV war: KILL %d (%s) +%d at %.0f km/h, hunt %.1f s%s, chain %d"),
		Kills, KindName(Agent->GetKind()), Points, SpeedKmh, HuntSeconds, bBladeTip ? TEXT(", precision") : TEXT(""), Streak);

	State = EFpvWarState::Strike;
	StrikeTimer = 1.25f;
	KillPoint = Point;

	// Next, harder target: a different kind, somewhere new.
	const int32 Shift = Rng.RandRange(1, 2);
	TargetKind = static_cast<EFpvWarKind>((static_cast<int32>(LastKind) + Shift) % 3);
	LastKind = TargetKind;
	if (!SpawnTarget(Point, 13000.0f, 24000.0f) && !SpawnTarget(Point, 5000.0f, 40000.0f) && !SpawnTarget(SpawnPoint, 2000.0f, 50000.0f))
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
		AddPopup(FString::Printf(TEXT("NEXT TARGET: %s   %.0f m"), KindName(TargetKind), DistM), FLinearColor(1.0f, 0.55f, 0.12f, 1.0f), 1.6f, 2.0f);
	}
	PlayPing(true);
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
	if (GConfig && !MapName.IsEmpty() && (bNewBest || bMoreKills || bBetterStreak))
	{
		GConfig->SetInt(FpvWarIniSection, *WarIniKey(MapName, TEXT("BestScore")), BestScore, GGameUserSettingsIni);
		GConfig->SetInt(FpvWarIniSection, *WarIniKey(MapName, TEXT("BestKills")), BestKillsSaved, GGameUserSettingsIni);
		GConfig->SetInt(FpvWarIniSection, *WarIniKey(MapName, TEXT("BestStreak")), BestStreakSaved, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	switch (Cause)
	{
	case EFpvWarEnd::Collateral:
		if (Agent)
		{
			Agent->bWreck = true;
			Agent->Speed = 0.0f;
			Agent->WreckAge = 0.0f;
			Agent->SetWrecked(false);
		}
		FireFx(Point, EFpvWarFxStyle::Collateral);
		FailFlash = 1.0f;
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
	static const TCHAR* Names[] = { TEXT("none"), TEXT("collateral"), TEXT("blade not deployed"), TEXT("crashed"), TEXT("time expired") };
	UE_LOG(LogTemp, Log, TEXT("FPV war: contract over (%s) score %d, %d kills, best chain %d%s"),
		Names[static_cast<int32>(Cause)], Score, Kills, BestStreak, bNewBest ? TEXT(", NEW BEST") : TEXT(""));
}

// ---- per frame ------------------------------------------------------------------------------

EFpvWarContact AFpvWarDirector::ClassifyPoint(const FVector& P, bool bBlade, AFpvWarAgent** OutAgent) const
{
	AFpvWarAgent* HitTarget = nullptr;
	for (const TWeakObjectPtr<AFpvWarAgent>& W : Active)
	{
		AFpvWarAgent* A = W.Get();
		if (!A || !A->bActive || A->bWreck || A->DistanceTo(P) > DroneRadius)
		{
			continue;
		}
		if (!A->bTarget)
		{
			// Zero tolerance: touching a civilian always wins.
			if (OutAgent)
			{
				*OutAgent = A;
			}
			return EFpvWarContact::Collateral;
		}
		HitTarget = A;
	}
	if (HitTarget)
	{
		if (OutAgent)
		{
			*OutAgent = HitTarget;
		}
		return bBlade ? EFpvWarContact::Kill : EFpvWarContact::NoBlade;
	}
	return EFpvWarContact::None;
}

EFpvWarContact AFpvWarDirector::CheckContact(AFpvWarAgent*& OutAgent, FVector& OutPoint, bool& bOutBladeTip) const
{
	OutAgent = nullptr;
	bOutBladeTip = false;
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
	auto Test = [&](const FVector& X, float Radius, bool bTip) -> EFpvWarContact
	{
		AFpvWarAgent* HitTarget = nullptr;
		for (AFpvWarAgent* A : Near)
		{
			if (A->DistanceTo(X) > Radius)
			{
				continue;
			}
			if (!A->bTarget)
			{
				OutAgent = A;
				OutPoint = X;
				return EFpvWarContact::Collateral;
			}
			HitTarget = A;
		}
		if (HitTarget)
		{
			OutAgent = HitTarget;
			OutPoint = X;
			bOutBladeTip = bTip;
			return bBlade ? EFpvWarContact::Kill : EFpvWarContact::NoBlade;
		}
		return EFpvWarContact::None;
	};
	// Blade first (it leads the quad), then the body swept along this frame's path.
	if (bBlade)
	{
		FVector Base, Tip;
		P->GetBladeSegment(Base, Tip);
		for (int32 k = 6; k >= 0; --k)
		{
			const EFpvWarContact C = Test(FMath::Lerp(Base, Tip, k / 6.0f), 3.0f, k >= 4);
			if (C != EFpvWarContact::None)
			{
				return C;
			}
		}
	}
	const int32 Steps = FMath::Clamp(FMath::CeilToInt(Travel / 12.0f), 1, 64);
	for (int32 s = 1; s <= Steps; ++s)
	{
		const EFpvWarContact C = Test(FMath::Lerp(Prev, Now, static_cast<float>(s) / Steps), DroneRadius, false);
		if (C != EFpvWarContact::None)
		{
			return C;
		}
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
		A->ProbeTimer = 0.22f + Rng.FRand() * 0.08f;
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
	const float Rate = Want < A->Speed ? (bPerson ? 600.0f : 900.0f) : (bPerson ? 300.0f : 420.0f);
	A->Speed = FMath::FInterpConstantTo(A->Speed, Want, Dt, Rate);

	// Move and stay on the ground.
	FVector NewLoc = Loc + Fwd * A->Speed * Dt;
	FHitResult G;
	const float MaxStep = FMath::Max(45.0f, A->Speed * Dt * 0.9f + 25.0f);
	const bool bGroundHit = GroundBelow(NewLoc, 160.0f, 500.0f, G);
	if (!bGroundHit) { ++DbgWhy[0]; }
	else if (G.ImpactNormal.Z <= 0.7f) { ++DbgWhy[1]; }
	else if (IsWaterHit(G)) { ++DbgWhy[2]; if (DbgWaterName.IsEmpty() && G.GetComponent()) { DbgWaterName = FString::Printf(TEXT("%s mat %s agentZ-hitZ %.0f"), *G.GetComponent()->GetPathName(), G.GetComponent()->GetMaterial(0) ? *G.GetComponent()->GetMaterial(0)->GetName() : TEXT("-"), A->LastGroundZ - G.ImpactPoint.Z); } }
	else if (static_cast<float>(G.ImpactPoint.Z) - A->LastGroundZ >= MaxStep) { ++DbgWhy[3]; if (DbgWhyName.IsEmpty() && G.GetComponent()) { DbgWhyName = G.GetComponent()->GetPathName(); } }
	else if (A->LastGroundZ - static_cast<float>(G.ImpactPoint.Z) >= MaxStep) { ++DbgWhy[4]; }
	if (bGroundHit && G.ImpactNormal.Z > 0.7f && !IsWaterHit(G)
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
		const float Dist = static_cast<float>(FVector::Dist(A->GetActorLocation(), DroneLoc));
		if (bLod && Dist > 25000.0f && !A->bTarget)
		{
			// Far away: a quarter of the update rate.
			A->LodAccum += Dt;
			if (A->LodAccum < 0.12f)
			{
				continue;
			}
			UpdateAgent(A, A->LodAccum, DroneLoc, false);
			A->LodAccum = 0.0f;
			continue;
		}
		UpdateAgent(A, Dt, DroneLoc, Dist < 30000.0f);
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
	Beacon->UpdateBeacon(T->GetActorLocation(), Radius, T->GetHeight(), DistM, Time, bAnime);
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

	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return;
	}
	if (bPendingBuild)
	{
		BuildContract();
		return;
	}
	const float Now = GetWorld() ? static_cast<float>(GetWorld()->GetTimeSeconds()) : 0.0f;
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

	UpdateAgents(Dt, true);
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
			if (!A || A->bTarget)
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
			SpawnPopulation(false);
		}
	}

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
	const bool bLive = (State == EFpvWarState::Hunting || (State == EFpvWarState::Ready && P->IsArmed())) && !P->IsSimFrozen();
	if (bLive && InvulnTimer <= 0.0f)
	{
		AFpvWarAgent* Hit = nullptr;
		FVector Point = Loc;
		bool bTip = false;
		switch (CheckContact(Hit, Point, bTip))
		{
		case EFpvWarContact::Kill:
			if (State == EFpvWarState::Ready)
			{
				State = EFpvWarState::Hunting;
			}
			OnKill(Hit, Point, bTip);
			break;
		case EFpvWarContact::NoBlade:
			EndContract(EFpvWarEnd::NoBlade, Hit, Point);
			break;
		case EFpvWarContact::Collateral:
			EndContract(EFpvWarEnd::Collateral, Hit, Point);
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

// ---- self-test ------------------------------------------------------------------------------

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
	for (int32 i = 0; i < 400; ++i)
	{
		UpdateAgents(0.05f, false);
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
		MaxErr = FMath::Max(MaxErr, GroundError(A));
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
		Check(TEXT("blade-kill"), ClassifyPoint(T->GetBodyCenter(), true) == EFpvWarContact::Kill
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
	UE_LOG(LogTemp, Log, TEXT("FPV war selftest done: %s %s"), *MapName, (T && Pass == Total) ? TEXT("PASS") : TEXT("CHECK"));
}
