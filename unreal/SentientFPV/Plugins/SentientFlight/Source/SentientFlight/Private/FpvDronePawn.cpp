#include "FpvDronePawn.h"
#include "FpvInputManager.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "DrawDebugHelpers.h"
#include "CollisionQueryParams.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "FpvConfigMenu.h"
#include "FpvMenuScreens.h"
#include "FpvSessionSubsystem.h"
#include "Engine/GameInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ConfigCacheIni.h"
#include "FpvRunDirector.h"
#include "FpvWarDirector.h"
#include "FpvDemoCapture.h"
#include "FpvWarBuilding.h"
#include "FpvSynth.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Components/PointLightComponent.h"
#include "Math/RotationMatrix.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	// War quad model: built as an X-frame 5" (motor-to-motor ~250 mm), all matte black carbon; the Micro drone draws it
	// at MicroScale.
	const FLinearColor QuadCarbon(0.010f, 0.010f, 0.011f);
	const FLinearColor QuadMatte(0.018f, 0.018f, 0.020f);
	const FLinearColor QuadBell(0.032f, 0.032f, 0.036f);
	const FLinearColor QuadProp(0.007f, 0.007f, 0.008f);
	const FLinearColor QuadGlass(0.004f, 0.005f, 0.008f);
	const FLinearColor QuadStrap(0.10f, 0.008f, 0.008f);
	// Red lining: the dark-red strap colour on the front-facing chamfer strips (prow, keel leading edge) and the spine side edges.
	const FLinearColor QuadLining = QuadStrap;
	const FLinearColor QuadXt60(0.55f, 0.40f, 0.02f);
	const FLinearColor QuadTrim(0.050f, 0.054f, 0.062f);    // dark gunmetal chamfer / trim
	const FLinearColor QuadCable(0.006f, 0.006f, 0.007f);
	const FLinearColor BladeBevel(0.17f, 0.18f, 0.20f);     // dark-steel honed bevel
	const FLinearColor BladeGlint(1.0f, 0.42f, 0.08f);      // subtle amber edge glint (strike only)
	const FLinearColor HingeLed(1.0f, 0.14f, 0.02f);        // crimson hinge micro-LED (strike only)
	const FVector BladeMount(7.5f, 0.0f, -2.2f);
	constexpr float BladeLength = 34.0f;
	constexpr float ViewBladeModel = 42.0f;

	// Drone selection (every mode). Micro: same airframe, thrust, rates and tune, drawn and collided at MicroScale of the
	// size. It flies in the same world under the same gravity, so its full-throttle punch is the 5"'s; what shrinks with
	// size is top speed: drag per kilogram grows as 1/size (square-cube), so top speed goes as sqrt(size), like a real
	// micro. MicroDragRef sets the extra quadratic drag (1/m) per unit of (1/size - 1); tuned with -FpvFlightBench so a
	// 0.35 Micro tops out near sqrt(0.35) of the 5"'s level top speed.
	constexpr float MicroScaleDefault = 0.35f;
	constexpr float MicroDragRef = 0.0377f;
	// Micro hugs walls and people closer than the engine's 10 cm near plane: pull the near plane in while it flies.
	constexpr float MicroNearClip = 2.0f;
	const TCHAR* DroneIniSection = TEXT("SentientFPV.Drone");
}

AFpvDronePawn::AFpvDronePawn()
{
	PrimaryActorTick.bCanEverTick = true;

	DroneMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("DroneMesh"));
	RootComponent = DroneMesh;
	DroneMesh->SetSimulatePhysics(false);
	DroneMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	DroneMesh->SetCollisionResponseToAllChannels(ECR_Block);

	FpvCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FpvCamera"));
	FpvCamera->SetupAttachment(DroneMesh);
	FpvCamera->SetRelativeLocation(FVector(10.0f, 0.0f, 5.0f));
	FpvCamera->bUsePawnControlRotation = false;

	InputManager = CreateDefaultSubobject<UFpvInputManager>(TEXT("InputManager"));

	// ---- War Mode visuals: black quad model + attack blade (PiP only), FPV view-model blade, PiP capture ----
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> BasicFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	CubeMesh = CubeFinder.Succeeded() ? CubeFinder.Object : nullptr;
	CylinderMesh = CylinderFinder.Succeeded() ? CylinderFinder.Object : nullptr;
	SphereMesh = SphereFinder.Succeeded() ? SphereFinder.Object : nullptr;
	BasicMaterial = BasicFinder.Succeeded() ? BasicFinder.Object : nullptr;

	ModelRoot = CreateDefaultSubobject<USceneComponent>(TEXT("WarModelRoot"));
	ModelRoot->SetupAttachment(DroneMesh);
	int32 PartIndex = 0;
	auto MakePart = [this, &PartIndex](UStaticMesh* Mesh, USceneComponent* Parent, const FVector& Loc, const FRotator& Rot,
		const FVector& SizeCm, const FLinearColor& Color, float Glow, int32 Group) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* P = CreateDefaultSubobject<UStaticMeshComponent>(FName(*FString::Printf(TEXT("WarPart%d"), PartIndex++)));
		P->SetupAttachment(Parent);
		P->SetStaticMesh(Mesh);
		P->SetRelativeLocation(Loc);
		P->SetRelativeRotation(Rot);
		P->SetRelativeScale3D(SizeCm / 100.0f);
		P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		P->SetGenerateOverlapEvents(false);
		P->SetCastShadow(false);
		P->CanCharacterStepUpOn = ECB_No;
		P->SetLightingChannels(true, Group != 2, false);
		P->PrimaryComponentTick.bCanEverTick = false;
		if (Group == 2)
		{
			// FPV view model: goggles only.
			P->SetHiddenInSceneCapture(true);
			ViewBladeParts.Add(P);
			ViewBladeColors.Add(TPair<FLinearColor, float>(Color, Glow));
		}
		else
		{
			// Third-person model: never drawn in the FPV view.
			P->SetVisibleInSceneCaptureOnly(true);
			(Group == 1 ? BladeParts : ModelParts).Add(P);
			(Group == 1 ? BladeColors : ModelColors).Add(TPair<FLinearColor, float>(Color, Glow));
		}
		return P;
	};
	UStaticMesh* Cube = CubeMesh;
	UStaticMesh* Cyl = CylinderMesh;
	USceneComponent* M = ModelRoot;
	const FRotator R0 = FRotator::ZeroRotator;
	// ---- Matte-black 6-blade spider interceptor ----
	// Arched dorsal spine (rear -> front, then a steep chamfered prow), avionics pack + cable loop on top,
	// belly camera turret, long raked keel, six hinged forearm pods with tanto blades, four low-profile rotors.
	struct FSpinePt { float X, Z, W; };
	const FSpinePt Spine[] = {
		{ -16.0f, 2.6f, 5.0f }, { -10.0f, 4.8f, 5.2f }, { -3.0f, 6.2f, 5.0f }, { 4.0f, 6.2f, 4.6f },
		{ 10.0f, 5.0f, 4.0f }, { 14.0f, 2.5f, 3.6f }, { 16.2f, -1.5f, 3.2f }, { 16.8f, -5.5f, 3.0f } };
	constexpr int32 SpineN = UE_ARRAY_COUNT(Spine);
	auto SpineZ = [&Spine](float X) -> float
	{
		for (int32 i = 0; i + 1 < SpineN; ++i)
		{
			if (X <= Spine[i + 1].X)
			{
				return FMath::Lerp(Spine[i].Z, Spine[i + 1].Z, FMath::Clamp((X - Spine[i].X) / (Spine[i + 1].X - Spine[i].X), 0.0f, 1.0f));
			}
		}
		return Spine[SpineN - 1].Z;
	};
	auto Seg = [&](USceneComponent* Parent, const FVector& A, const FVector& B, float WidthY, float ThickZ,
		const FLinearColor& Color, float Glow, int32 Group, float Extra)
	{
		const FVector D = B - A;
		MakePart(Cube, Parent, (A + B) * 0.5f, D.Rotation(), FVector(D.Size() + Extra, WidthY, ThickZ), Color, Glow, Group);
	};
	auto Beam = [&](USceneComponent* Parent, const FVector& A, const FVector& B, float Diam, const FLinearColor& Color)
	{
		const FVector D = B - A;
		MakePart(Cyl, Parent, (A + B) * 0.5f, FRotationMatrix::MakeFromZ(D).Rotator(), FVector(Diam, Diam, D.Size() + Diam * 0.3f), Color, 0.0f, 0);
	};

	// Dorsal spine: carbon body, gunmetal top-edge chamfer strips and centre ridge.
	for (int32 i = 0; i + 1 < SpineN; ++i)
	{
		const FVector A(Spine[i].X, 0.0f, Spine[i].Z);
		const FVector B(Spine[i + 1].X, 0.0f, Spine[i + 1].Z);
		const float W = 0.5f * (Spine[i].W + Spine[i + 1].W);
		Seg(M, A, B, W, 2.0f, QuadCarbon, 0.0f, 0, 0.8f);
		for (float S : { -1.0f, 1.0f })
		{
			Seg(M, A + FVector(0.0f, S * (W * 0.5f - 0.2f), 0.9f), B + FVector(0.0f, S * (W * 0.5f - 0.2f), 0.9f), 0.4f, 0.5f, QuadLining, 0.0f, 0, 0.8f);
		}
		Seg(M, A + FVector(0.0f, 0.0f, 1.02f), B + FVector(0.0f, 0.0f, 1.02f), 0.9f, 0.22f, QuadTrim, 0.0f, 0, 0.8f);
		if (i >= 5)
		{
			// Steep prow: angular front chamfer plate.
			const FVector D = (B - A).GetSafeNormal();
			const FVector Front(-D.Z, 0.0f, D.X);
			Seg(M, A + Front * 1.05f, B + Front * 1.05f, 1.8f, 0.35f, QuadLining, 0.0f, 0, 0.6f);
		}
	}
	MakePart(Cube, M, FVector(-16.3f, 0, 2.6f), R0, FVector(0.8f, 5.0f, 2.0f), QuadCarbon, 0, 0);
	LedPart = MakePart(Cube, M, FVector(-16.9f, 0, 2.4f), R0, FVector(0.6f, 2.6f, 0.6f), FLinearColor(0.1f, 1.0f, 0.3f), 4.0f, 0);

	// Keel / stabilizer fin: long, raked down and back from the front-bottom of the prow.
	{
		const FVector A(16.2f, 0.0f, -5.0f);
		const FVector B(10.8f, 0.0f, -22.0f);
		const FVector D = (B - A).GetSafeNormal();
		const FVector Front(-D.Z, 0.0f, D.X);
		Seg(M, A, B, 0.8f, 3.4f, QuadCarbon, 0.0f, 0, 0.6f);
		Seg(M, A + Front * 1.75f, B + Front * 1.75f, 0.95f, 0.35f, QuadLining, 0.0f, 0, 0.6f);
		Seg(M, A - Front * 1.7f, B - Front * 1.7f, 0.95f, 0.3f, QuadTrim, 0.0f, 0, 0.6f);
		MakePart(Cube, M, B + FVector(0.2f, 0, -0.6f), FRotator(0, 0, 0), FVector(1.4f, 1.0f, 1.2f), QuadTrim, 0, 0);
	}

	// Avionics / battery pack on the rear-top of the spine, seated on its slope, with a strap.
	{
		const float PackX = -8.5f;
		const float Slope = FMath::RadiansToDegrees(FMath::Atan2(SpineZ(PackX + 3.0f) - SpineZ(PackX - 3.0f), 6.0f));
		const FVector PackC(PackX, 0.0f, SpineZ(PackX) + 2.2f);
		MakePart(Cube, M, PackC, FRotator(Slope, 0, 0), FVector(12.0f, 5.4f, 2.2f), QuadMatte, 0, 0);
		MakePart(Cube, M, PackC + FVector(0, 0, 0.05f), FRotator(Slope, 0, 0), FVector(1.2f, 5.6f, 2.4f), QuadTrim, 0, 0);
		MakePart(Cube, M, PackC + FVector(0, 0, 1.15f), FRotator(Slope, 0, 0), FVector(11.0f, 1.0f, 0.2f), QuadTrim, 0, 0);
	}
	// Looped cable: pack front -> arch above the spine -> back down to the spine.
	{
		const FVector P0(-2.6f, 1.3f, 8.4f);
		const FVector P1(5.2f, 1.3f, SpineZ(5.2f) + 1.1f);
		const int32 CableN = 10;
		FVector Prev = P0;
		for (int32 i = 1; i <= CableN; ++i)
		{
			const float T = static_cast<float>(i) / CableN;
			const FVector Cur(FMath::Lerp(P0.X, P1.X, T), P0.Y, FMath::Lerp(P0.Z, P1.Z, T) + 5.4f * 4.0f * T * (1.0f - T));
			Beam(M, Prev, Cur, 0.7f, QuadCable);
			Prev = Cur;
		}
		MakePart(Cube, M, P0 + FVector(0, 0, -0.2f), R0, FVector(1.2f, 1.4f, 1.0f), QuadTrim, 0, 0);
		MakePart(Cube, M, P1, R0, FVector(1.2f, 1.4f, 0.9f), QuadTrim, 0, 0);
	}

	// Rear belly optical turret: stub, Y-axis cylinder body, gunmetal band, angled lens barrel.
	{
		const float TX = -8.5f;
		const float Under = SpineZ(TX) - 1.0f;
		MakePart(Cyl, M, FVector(TX, 0, Under - 0.6f), R0, FVector(3.4f, 3.4f, 1.4f), QuadMatte, 0, 0);
		MakePart(Cyl, M, FVector(TX, 0, Under - 2.8f), FRotator(0, 0, 90), FVector(4.4f, 4.4f, 5.2f), QuadCarbon, 0, 0);
		MakePart(Cyl, M, FVector(TX, 0, Under - 2.8f), FRotator(0, 0, 90), FVector(4.6f, 4.6f, 0.6f), QuadTrim, 0, 0);
		const FVector Lens0(TX + 1.5f, 0, Under - 3.5f);
		const FVector Lens1(TX + 3.3f, 0, Under - 5.3f);
		Beam(M, Lens0, Lens1, 2.4f, QuadMatte);
		Beam(M, Lens1, Lens1 + (Lens1 - Lens0).GetSafeNormal() * 0.5f, 1.8f, QuadGlass);
	}

	// Low-profile rotors on slim booms off the spine (a real quad, but they never fight the silhouette).
	for (int32 k = 0; k < 4; ++k)
	{
		const float X = (k == 0 || k == 3) ? 4.5f : -4.5f;
		const float Y = (k == 0 || k == 1) ? 12.0f : -12.0f;
		const float S = Y > 0.0f ? 1.0f : -1.0f;
		const float BoomZ = SpineZ(X) - 0.9f;
		Seg(M, FVector(X, S * 2.0f, BoomZ), FVector(X, Y, BoomZ), 1.6f, 0.8f, QuadCarbon, 0.0f, 0, 0.6f);
		MakePart(Cyl, M, FVector(X, Y, BoomZ + 0.1f), R0, FVector(3.0f, 3.0f, 1.2f), QuadMatte, 0, 0);
		MakePart(Cyl, M, FVector(X, Y, BoomZ + 1.0f), R0, FVector(2.2f, 2.2f, 1.0f), QuadBell, 0, 0);
		USceneComponent* Pivot = CreateDefaultSubobject<USceneComponent>(FName(*FString::Printf(TEXT("WarProp%d"), k)));
		Pivot->SetupAttachment(M);
		Pivot->SetRelativeLocation(FVector(X, Y, BoomZ + 1.7f));
		PropPivots.Add(Pivot);
		MakePart(Cyl, Pivot, FVector::ZeroVector, R0, FVector(0.9f, 0.9f, 0.5f), QuadProp, 0, 0);
		for (int32 b = 0; b < 3; ++b)
		{
			const float Yaw = 120.0f * b;
			MakePart(Cube, Pivot, FRotator(0, Yaw, 0).RotateVector(FVector(2.8f, 0, 0)), FRotator(0, Yaw, (k % 2) ? 12.0f : -12.0f),
				FVector(5.0f, 1.1f, 0.12f), QuadProp, 0, 0);
		}
	}

	// Six articulated blade arms (3 per flank: front / middle / rear). Each hinges on a bracket on the spine;
	// the pivot swings the forearm pod + tanto blade between the stowed down-swept stance and the strike flare.
	BladeRoot = CreateDefaultSubobject<USceneComponent>(TEXT("WarBladeRoot"));
	BladeRoot->SetupAttachment(M);
	struct FArmDef { float X, Len, WMax; FVector Stow, Strike; };
	const FArmDef Arms[3] = {
		{ 8.0f, 21.0f, 2.8f, FVector(0.34f, 0.16f, -0.93f), FVector(0.93f, 0.20f, -0.30f) },
		{ 0.0f, 19.0f, 2.6f, FVector(0.26f, 0.22f, -0.94f), FVector(0.90f, 0.30f, -0.34f) },
		{ -8.0f, 17.0f, 2.4f, FVector(0.16f, 0.28f, -0.94f), FVector(0.86f, 0.38f, -0.34f) } };
	int32 ArmIndex = 0;
	for (const FArmDef& Arm : Arms)
	{
		for (float S : { -1.0f, 1.0f })
		{
			const FVector PV(Arm.X, S * 4.4f, SpineZ(Arm.X) - 0.9f);
			// Fixed shoulder bracket, hinge pin cap, hinge micro-LED (lit while the blades are out).
			MakePart(Cube, M, FVector(Arm.X, S * 3.4f, SpineZ(Arm.X) - 0.2f), R0, FVector(3.8f, 2.2f, 3.0f), QuadCarbon, 0, 0);
			MakePart(Cube, M, FVector(Arm.X, S * 3.4f, SpineZ(Arm.X) + 1.35f), R0, FVector(3.9f, 2.3f, 0.3f), QuadTrim, 0, 0);
			MakePart(Cyl, M, PV + FVector(0.0f, S * 0.8f, 0.0f), FRotator(0, 0, 90), FVector(2.4f, 2.4f, 1.0f), QuadTrim, 0, 0);
			MakePart(Cube, M, PV + FVector(0.0f, S * 1.5f, 0.0f), R0, FVector(0.8f, 0.5f, 0.8f), HingeLed, 5.0f, 1);

			USceneComponent* Pivot = CreateDefaultSubobject<USceneComponent>(FName(*FString::Printf(TEXT("WarArm%d"), ArmIndex++)));
			Pivot->SetupAttachment(BladeRoot);
			Pivot->SetRelativeLocation(PV);
			ArmPivots.Add(Pivot);
			const FVector Down(0.0f, 0.0f, -1.0f);
			ArmStowQ.Add(FQuat::FindBetweenNormals(Down, FVector(Arm.Stow.X, S * Arm.Stow.Y, Arm.Stow.Z).GetSafeNormal()));
			ArmStrikeQ.Add(FQuat::FindBetweenNormals(Down, FVector(Arm.Strike.X, S * Arm.Strike.Y, Arm.Strike.Z).GetSafeNormal()));
			Pivot->SetRelativeRotation(ArmStowQ.Last());

			// Shoulder knuckle + angled rectangular forearm pod with gunmetal trim.
			const float YO = S * 0.9f;
			MakePart(Cube, Pivot, FVector(0.0f, S * 0.3f, -1.0f), R0, FVector(3.0f, 2.4f, 2.4f), QuadMatte, 0, 0);
			MakePart(Cube, Pivot, FVector(0.2f, YO, -4.6f), R0, FVector(3.4f, 2.6f, 6.4f), QuadCarbon, 0, 0);
			MakePart(Cube, Pivot, FVector(1.8f, YO, -4.6f), R0, FVector(0.3f, 2.7f, 5.8f), QuadTrim, 0, 0);
			MakePart(Cube, Pivot, FVector(0.2f, YO, -7.8f), R0, FVector(3.0f, 2.2f, 0.5f), QuadTrim, 0, 0);

			// Tanto / clip-point blade: matte carbon body, straight honed edge on the -X (lower in strike) side,
			// tapering back-edge clip to a needle point.
			const float Z0 = -7.9f;
			const int32 N = 9;
			const float Ls = Arm.Len / N;
			for (int32 i = 0; i < N; ++i)
			{
				const float T = (i + 0.5f) / N;
				const float W = T < 0.6f ? Arm.WMax * (1.0f - 0.15f * T / 0.6f) : Arm.WMax * 0.85f * (1.0f - (T - 0.6f) / 0.4f) + 0.2f;
				MakePart(Cube, Pivot, FVector(-Arm.WMax * 0.5f + W * 0.5f, YO, Z0 - (i + 0.5f) * Ls), R0, FVector(W, 0.5f, Ls * 1.2f), QuadCarbon, 0, 0);
			}
			MakePart(Cube, Pivot, FVector(-Arm.WMax * 0.5f + 0.17f, YO, Z0 - Arm.Len * 0.49f), R0, FVector(0.34f, 0.66f, Arm.Len * 0.98f), BladeBevel, 0, 0);
			MakePart(Cube, Pivot, FVector(-Arm.WMax * 0.5f + 0.9f, YO, Z0 - Arm.Len * 0.4f), R0, FVector(0.22f, 0.56f, Arm.Len * 0.6f), QuadTrim, 0, 0);
			MakePart(Cube, Pivot, FVector(-Arm.WMax * 0.5f + 0.06f, YO, Z0 - Arm.Len * 0.47f), R0, FVector(0.14f, 0.7f, Arm.Len * 0.9f), BladeGlint, 1.4f, 1);
		}
	}
	for (UStaticMeshComponent* P : BladeParts)
	{
		P->SetVisibility(false);
	}

	// FPV view-model: the forward-flared tips of the lower-left / lower-right blades frame the bottom corners.
	ViewBladeRoot = CreateDefaultSubobject<USceneComponent>(TEXT("WarViewBladeRoot"));
	ViewBladeRoot->SetupAttachment(FpvCamera);
	ViewBladeRootL = CreateDefaultSubobject<USceneComponent>(TEXT("WarViewBladeL"));
	ViewBladeRootL->SetupAttachment(ViewBladeRoot);
	ViewBladeRootR = CreateDefaultSubobject<USceneComponent>(TEXT("WarViewBladeR"));
	ViewBladeRootR->SetupAttachment(ViewBladeRoot);
	auto MakeViewBlade = [&](USceneComponent* Root, float Len, float Inner)
	{
		const int32 N = 6;
		const float Wm = 3.6f;
		const float Ls = Len / N;
		for (int32 i = 0; i < N; ++i)
		{
			const float T = (i + 0.5f) / N;
			const float W = T < 0.6f ? Wm * (1.0f - 0.12f * T / 0.6f) : Wm * 0.88f * (1.0f - (T - 0.6f) / 0.4f) + 0.3f;
			MakePart(Cube, Root, FVector(Ls * (i + 0.5f), Inner * (Wm * 0.5f - W * 0.5f), 0.0f), R0, FVector(Ls * 1.15f, W, 0.3f), QuadCarbon, 0, 2);
		}
		MakePart(Cube, Root, FVector(Len * 0.5f, Inner * (Wm * 0.5f - 0.2f), 0.0f), R0, FVector(Len, 0.4f, 0.34f), BladeBevel, 0, 2);
		MakePart(Cube, Root, FVector(Len * 0.5f, Inner * (Wm * 0.5f - 0.07f), 0.0f), R0, FVector(Len * 0.96f, 0.14f, 0.36f), BladeGlint, 1.5f, 2);
	};
	MakeViewBlade(ViewBladeRootL, ViewBladeModel, 1.0f);
	MakeViewBlade(ViewBladeRootR, ViewBladeModel, -1.0f);
	for (UStaticMeshComponent* P : ViewBladeParts)
	{
		P->SetVisibility(false);
	}

	// PiP studio lights: lighting channel 1 only, so they light the black quad model and nothing in the world.
	{
		auto MakeLight = [this](const TCHAR* Name, const FVector& Loc, const FLinearColor& Color, float Candela)
		{
			UPointLightComponent* L = CreateDefaultSubobject<UPointLightComponent>(Name);
			L->SetupAttachment(ModelRoot);
			L->SetMobility(EComponentMobility::Movable);
			L->SetRelativeLocation(Loc);
			L->SetLightColor(Color);
			L->SetIntensityUnits(ELightUnits::Candelas);
			L->SetIntensity(Candela);
			L->SetAttenuationRadius(220.0f);
			L->SetSourceRadius(6.0f);
			L->SetCastShadows(false);
			L->SetLightingChannels(false, true, false);
			L->SetVisibility(false);
			PipLights.Add(L);
		};
		MakeLight(TEXT("WarPipKey"), FVector(46.0f, -38.0f, 44.0f), FLinearColor(1.0f, 0.93f, 0.82f), 900.0f);
		MakeLight(TEXT("WarPipRim"), FVector(-46.0f, 36.0f, 20.0f), FLinearColor(0.55f, 0.72f, 1.0f), 600.0f);
	}

	PipCapture = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("WarPipCapture"));
	PipCapture->SetupAttachment(DroneMesh);
	PipCapture->SetUsingAbsoluteLocation(true);
	PipCapture->SetUsingAbsoluteRotation(true);
	PipCapture->SetUsingAbsoluteScale(true);
	PipCapture->bCaptureEveryFrame = false;
	PipCapture->bCaptureOnMovement = false;
	PipCapture->bAlwaysPersistRenderingState = true;
	PipCapture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
	PipCapture->FOVAngle = 66.0f;
	// Close chase of the quad: the city behind it only needs to read as backdrop (250 m), not the full 800 m.
	PipCapture->MaxViewDistanceOverride = 25000.0f;
	PipCapture->LODDistanceFactor = 1.5f;
	{
		TArray<FEngineShowFlagsSetting> Flags;
		for (const TCHAR* Name : { TEXT("MotionBlur"), TEXT("DepthOfField"), TEXT("VolumetricFog"), TEXT("ScreenSpaceReflections"),
			TEXT("LumenReflections"), TEXT("ContactShadows"), TEXT("DistanceFieldAO"), TEXT("AmbientOcclusion"), TEXT("LensFlares"),
			TEXT("Particles"), TEXT("Decals"),
			// The 320x320 / 30 Hz inset does not need Lumen GI or dynamic shadows: skip that whole second view cost.
			TEXT("GlobalIllumination"), TEXT("LumenGlobalIllumination"), TEXT("DynamicShadows") })
		{
			FEngineShowFlagsSetting S;
			S.ShowFlagName = Name;
			S.Enabled = false;
			Flags.Add(S);
		}
		PipCapture->SetShowFlagSettings(Flags);
	}
	MapCycle = {
		TEXT("/Game/Maps/Alpine"),
		TEXT("/Game/Maps/Canyon"),
		TEXT("/Game/Maps/Bando"),
		TEXT("/Game/Maps/FreeFly"),
		TEXT("/Game/Maps/Coast"),
		TEXT("/Game/Maps/Autumn"),
		TEXT("/Game/Maps/Snow"),
		TEXT("/Game/Maps/City"),
		TEXT("/Game/Maps/LosAngeles"),
		TEXT("/Game/Maps/NewYork"),
		TEXT("/Game/Maps/Manhattan"),
		TEXT("/Game/Maps/Seattle"),
		TEXT("/Game/Maps/Jakarta"),
		TEXT("/Game/Maps/Singapore"),
		TEXT("/Game/Maps/Tokyo"),
		TEXT("/Game/Maps/Cornell")
	};
	AutoPossessPlayer = EAutoReceiveInput::Player0;

	PrimaryActorTick.TickGroup = TG_PrePhysics;
	if (InputManager)
	{
		InputManager->PrimaryComponentTick.bCanEverTick = true;
		InputManager->PrimaryComponentTick.TickGroup = TG_PrePhysics;
		AddTickPrerequisiteComponent(InputManager);
	}
}

void AFpvDronePawn::BeginPlay()
{
	Super::BeginPlay();

	// Start level, SpawnHeight above the ground below the spawn point, facing spawn yaw.
	SpawnRotation = FRotator(0.0f, GetActorRotation().Yaw, 0.0f);
	SpawnLocation = GetActorLocation();
	if (UWorld* World = GetWorld())
	{
		FHitResult GroundHit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(FpvSpawnTrace), false, this);
		const FVector Start = SpawnLocation + FVector(0.0f, 0.0f, 200.0f);
		const FVector End = SpawnLocation - FVector(0.0f, 0.0f, 100000.0f);
		if (World->LineTraceSingleByChannel(GroundHit, Start, End, ECC_WorldStatic, Params))
		{
			GroundZ = GroundHit.ImpactPoint.Z;
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("FPV: no ground found below spawn; using Z=%.0f as the floor"), GroundZ);
		}
		SpawnLocation.Z = GroundZ + SpawnHeight;

		// Authored maps go below the spawn ground (lakes, valleys): they mark their real floor.
		HardFloorZ = GroundZ;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(FName(TEXT("FpvHardFloor"))))
			{
				HardFloorZ = FMath::Min(HardFloorZ, static_cast<float>(It->GetActorLocation().Z));
			}
		}
	}
	SetActorLocationAndRotation(SpawnLocation, SpawnRotation);
	SnapSimPose(SpawnLocation, SpawnRotation.Quaternion());

	LoadProfile();
	InitializeRustSimulation();
	UpdateCameraOrientation();

	if (FpvCamera)
	{
		FpvCamera->SetFieldOfView(CameraFOV);
	}

	// PIE / standalone: take game input so the Xbox pad reaches this PlayerController.
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		FInputModeGameOnly InputMode;
		PC->SetInputMode(InputMode);
		PC->SetShowMouseCursor(false);
	}

	// Boot into the main menu: the first pawn of a session opens it over this map. Opening is deferred
	// to the first tick so the viewport and player controller are fully set up.
	UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr;
	if (FParse::Param(FCommandLine::Get(), TEXT("FpvNoMenu")))
	{
		if (Session)
		{
			Session->bFlightStarted = true;
		}
	}
	else if (Session && !Session->bFlightStarted)
	{
		bOpenMainMenuPending = true;
	}
	// -FpvSeed=N: seed the global RNG so test captures (contracts, targets) repeat run to run.
	{
		int32 Seed = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("FpvSeed="), Seed))
		{
			FMath::RandInit(Seed);
		}
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("FpvRun")) && Session)
	{
		Session->bRunMode = true;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("FpvWar")) && Session)
	{
		Session->bWarMode = true;
	}
	InitWarVisuals();
	SyncModeDirectors();

	FString DemoMode;
	if (FParse::Value(FCommandLine::Get(), TEXT("FpvDemoCapture="), DemoMode))
	{
		FActorSpawnParameters Params;
		Params.Owner = this;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (AFpvDemoCapture* Demo = GetWorld()->SpawnActor<AFpvDemoCapture>(AFpvDemoCapture::StaticClass(), FTransform::Identity, Params))
		{
			Demo->Bind(this, DemoMode);
		}
	}
}

bool AFpvDronePawn::IsRunMode() const
{
	const UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr;
	return Session && Session->bRunMode && !Session->bWarMode;
}

bool AFpvDronePawn::IsWarMode() const
{
	const UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr;
	return Session && Session->bWarMode;
}

EFpvPlayMode AFpvDronePawn::GetPlayMode() const
{
	return IsWarMode() ? EFpvPlayMode::War : (IsRunMode() ? EFpvPlayMode::Run : EFpvPlayMode::FreeFly);
}

void AFpvDronePawn::SyncRunDirector()
{
	const bool bWant = IsRunMode() && IsFlightSessionStarted();
	AFpvRunDirector* Director = RunDirector.Get();
	if (bWant && !Director)
	{
		if (UWorld* World = GetWorld())
		{
			FActorSpawnParameters Params;
			Params.Owner = this;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Director = World->SpawnActor<AFpvRunDirector>(AFpvRunDirector::StaticClass(), FTransform::Identity, Params);
			if (Director)
			{
				Director->Bind(this);
				RunDirector = Director;
				UE_LOG(LogTemp, Log, TEXT("FPV: Run Mode on"));
			}
		}
	}
	else if (!bWant && Director)
	{
		Director->Destroy();
		RunDirector.Reset();
		UE_LOG(LogTemp, Log, TEXT("FPV: Run Mode off"));
	}
}

void AFpvDronePawn::SyncWarDirector()
{
	const bool bWant = IsWarMode() && IsFlightSessionStarted();
	AFpvWarDirector* Director = WarDirector.Get();
	if (bWant && !Director)
	{
		if (UWorld* World = GetWorld())
		{
			FActorSpawnParameters Params;
			Params.Owner = this;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Director = World->SpawnActor<AFpvWarDirector>(AFpvWarDirector::StaticClass(), FTransform::Identity, Params);
			if (Director)
			{
				Director->Bind(this);
				WarDirector = Director;
				UE_LOG(LogTemp, Log, TEXT("FPV: War Mode on"));
			}
		}
	}
	else if (!bWant && Director)
	{
		Director->Destroy();
		WarDirector.Reset();
		SetSimFrozen(false);
		UE_LOG(LogTemp, Log, TEXT("FPV: War Mode off"));
	}
	RefreshAirframe();
}

void AFpvDronePawn::SetRunMode(bool bRun)
{
	SetPlayMode(bRun ? EFpvPlayMode::Run : EFpvPlayMode::FreeFly);
}

void AFpvDronePawn::SetPlayMode(EFpvPlayMode Mode)
{
	if (UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr)
	{
		Session->bRunMode = Mode == EFpvPlayMode::Run;
		Session->bWarMode = Mode == EFpvPlayMode::War;
		Session->bFlightStarted = true;
	}
	SyncModeDirectors();
	SetSimFrozen(false);
	ResetDrone();
	CloseConfigMenu();
}

void AFpvDronePawn::SetSimFrozen(bool bFrozen)
{
	if (bSimFrozen == bFrozen)
	{
		return;
	}
	bSimFrozen = bFrozen;
	if (bFrozen)
	{
		ThrottleInput = RollInput = PitchInput = YawInput = 0.0f;
		for (float& Out : MotorOutputs)
		{
			Out = 0.0f;
		}
	}
	else
	{
		// Don't feed the frozen time into the physics accumulator.
		PhysicsAccumulator = 0.0f;
		SimPrevLocation = SimLocation;
		SimPrevRotation = SimRotation;
	}
}

void AFpvDronePawn::Relaunch(const FVector& Location, float Yaw, const FVector& Velocity)
{
	if (!QuadHandle)
	{
		return;
	}
	const FQuat Rot = FRotator(0.0f, Yaw, 0.0f).Quaternion();
	SetActorLocationAndRotation(Location, Rot, false, nullptr, ETeleportType::TeleportPhysics);
	SnapSimPose(Location, Rot);
	fpv_quad_teleport(QuadHandle, UnrealToRustVector(Location), UnrealToRustQuaternion(Rot));
	FpvVector3 NoSpin;
	NoSpin.x = 0.0f;
	NoSpin.y = 0.0f;
	NoSpin.z = 0.0f;
	fpv_quad_set_kinematics(QuadHandle, UnrealToRustVector(Location), UnrealToRustVector(Velocity), NoSpin);
	CurrentVelocity = Velocity;
	bInContact = false;
	CrashTimer = 0.0f;
	bPipSnap = true;
}

void AFpvDronePawn::BladePassThrough(float SpeedKeep)
{
	if (!QuadHandle)
	{
		return;
	}
	// Everything in the sim's own frame: same position, attitude and body rates, velocity scaled along its line.
	FpvState St;
	if (!fpv_quad_get_state(QuadHandle, &St))
	{
		return;
	}
	const float K = FMath::Clamp(SpeedKeep, 0.0f, 1.0f);
	St.velocity.x *= K;
	St.velocity.y *= K;
	St.velocity.z *= K;
	fpv_quad_set_kinematics(QuadHandle, St.position, St.velocity, St.angular_velocity);
	CurrentVelocity *= K;
	AddCameraKick(0.15f);
}

void AFpvDronePawn::LoadDroneChoice() const
{
	if (bDroneChoiceLoaded)
	{
		return;
	}
	bDroneChoiceLoaded = true;
	if (GConfig)
	{
		int32 Saved = 0;
		GConfig->GetInt(DroneIniSection, TEXT("Drone"), Saved, GGameUserSettingsIni);
		DroneChoice = Saved == 1 ? 1 : 0;
		float SavedScale = MicroScaleDefault;
		if (GConfig->GetFloat(DroneIniSection, TEXT("MicroScale"), SavedScale, GGameUserSettingsIni))
		{
			MicroScale = FMath::Clamp(SavedScale, 0.2f, 1.0f);
		}
	}
	// -FpvDrone=standard|micro (or 5inch) overrides the saved choice for this session only.
	FString Flag;
	if (FParse::Value(FCommandLine::Get(), TEXT("FpvDrone="), Flag))
	{
		Flag = Flag.ToLower();
		if (Flag == TEXT("micro"))
		{
			DroneChoice = 1;
		}
		else if (Flag == TEXT("standard") || Flag == TEXT("5inch") || Flag == TEXT("5"))
		{
			DroneChoice = 0;
		}
	}
	float FlagScale = 0.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("FpvMicroScale="), FlagScale) && FlagScale > 0.0f)
	{
		MicroScale = FMath::Clamp(FlagScale, 0.2f, 1.0f);
	}
}

void AFpvDronePawn::SetDroneChoice(int32 Choice, bool bSave)
{
	bDroneChoiceLoaded = true;
	DroneChoice = Choice == 1 ? 1 : 0;
	if (bSave && GConfig)
	{
		GConfig->SetInt(DroneIniSection, TEXT("Drone"), DroneChoice, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	bAirframeSet = false;
	RefreshAirframe();
	UE_LOG(LogTemp, Log, TEXT("FPV drone: %s (scale %.2f)"), *GetDroneName(), ModelScale);
}

int32 AFpvDronePawn::GetDroneChoice() const
{
	LoadDroneChoice();
	return DroneChoice;
}

FString AFpvDronePawn::GetDroneName() const
{
	LoadDroneChoice();
	return DroneChoice == 1 ? TEXT("Micro") : TEXT("Standard 5\"");
}

void AFpvDronePawn::RefreshAirframe()
{
	LoadDroneChoice();
	const bool bMicro = DroneChoice == 1;
	if (!bAirframeSet || bMicro != bMicroDrone)
	{
		ApplyDroneScale(bMicro);
	}
}

void AFpvDronePawn::ApplyDroneScale(bool bMicro)
{
	if (BaseCollisionRadius < 0.0f)
	{
		BaseCollisionRadius = CollisionRadius;
	}
	bAirframeSet = true;
	bMicroDrone = bMicro;
	ModelScale = bMicro ? MicroScale : 1.0f;
	// Standard: no extra drag, exactly the profile airframe. Micro: extra drag only (no change to thrust, mass, rates).
	ExtraDragK = bMicro ? MicroDragRef * (1.0f / ModelScale - 1.0f) : 0.0f;
	{
		float FlagK = -1.0f;
		if (bMicro && FParse::Value(FCommandLine::Get(), TEXT("FpvMicroDrag="), FlagK) && FlagK >= 0.0f)
		{
			ExtraDragK = FlagK;
		}
	}
	CollisionRadius = BaseCollisionRadius * ModelScale;
	if (StandardNearClip < 0.0f)
	{
		StandardNearClip = GNearClippingPlane;
	}
	GNearClippingPlane = bMicro ? FMath::Min(StandardNearClip, MicroNearClip) : StandardNearClip;
	if (ModelRoot)
	{
		ModelRoot->SetRelativeScale3D(FVector(ModelScale));
	}
	// FPV camera sits closer to the quad's centre on the smaller drone, so eye height matches the size.
	if (FpvCamera)
	{
		FpvCamera->SetRelativeLocation(FVector(10.0f, 0.0f, 5.0f) * ModelScale);
	}
	// The first-person blade tips scale with the drone too.
	if (ViewBladeRoot)
	{
		ViewBladeRoot->SetRelativeScale3D(FVector(ModelScale));
	}
	if (QuadHandle)
	{
		// Always the pilot's profile airframe in every mode. Rates are never touched here.
		fpv_quad_set_config(QuadHandle, &Profile.quad);
	}
}

bool AFpvDronePawn::GetAirframeStats(float& OutMassKg, float& OutTwr) const
{
	OutMassKg = OutTwr = 0.0f;
	return QuadHandle && fpv_quad_get_mass_twr(QuadHandle, &OutMassKg, &OutTwr);
}

bool AFpvDronePawn::RatesMatchProfile() const
{
	FpvRates R;
	if (!QuadHandle || !fpv_quad_get_rates(QuadHandle, &R) || R.rates_type != Profile.rates.rates_type)
	{
		return false;
	}
	for (int32 i = 0; i <= 16; ++i)
	{
		const float S = -1.0f + i / 8.0f;
		for (uint32 Axis = 0; Axis < 3; ++Axis)
		{
			if (FMath::Abs(fpv_rates_eval(&R, Axis, S) - fpv_rates_eval(&Profile.rates, Axis, S)) > 1.0e-3f)
			{
				return false;
			}
		}
		const float T = i / 16.0f;
		if (FMath::Abs(fpv_rates_eval_throttle(&R, T) - fpv_rates_eval_throttle(&Profile.rates, T)) > 1.0e-5f)
		{
			return false;
		}
	}
	return true;
}

void AFpvDronePawn::SetBenchPose(const FVector& Location, const FRotator& Rotation, const FVector& Velocity, float DeltaTime)
{
	bBenchDrive = true;
	bSimFrozen = false;
	if (DroneState != EFpvDroneState::Armed)
	{
		DroneState = EFpvDroneState::Armed;
		ArmSource = TEXT("BENCH");
	}
	const FVector From = GetActorLocation();
	const int32 Steps = FMath::Clamp(FMath::RoundToInt(FMath::Min(DeltaTime, MaxPhysicsFrameSeconds) / FixedPhysicsTimestep), 1, 60);
	FVector V = Velocity;
	FHitResult Hit;
	for (int32 i = 0; i < Steps; ++i)
	{
		// the demo autopilot (blade out) breaks the panes it flies through, like a pilot would
		SweepWithGlass(FMath::Lerp(From, Location, static_cast<float>(i) / Steps), FMath::Lerp(From, Location, static_cast<float>(i + 1) / Steps), V, Hit, bDemoBlade);
	}
	SetActorLocationAndRotation(Location, Rotation.Quaternion(), false, nullptr, ETeleportType::TeleportPhysics);
	SnapSimPose(Location, Rotation.Quaternion());
	CurrentVelocity = Velocity;
	ThrottleInput = 0.55f;
}

void AFpvDronePawn::SetDemoSpectator(bool bOn)
{
	bDemoSpectator = bOn;
	for (UStaticMeshComponent* P : ViewBladeParts)
	{
		P->SetVisibility(!bOn && BladeExtension > 0.03f && IsWarMode());
	}
	// The third-person model (and its blades) is normally drawn only in the PiP capture: show it in the main view.
	for (UStaticMeshComponent* P : ModelParts)
	{
		P->SetVisibleInSceneCaptureOnly(!bOn);
	}
	for (UStaticMeshComponent* P : BladeParts)
	{
		P->SetVisibleInSceneCaptureOnly(!bOn);
	}
	// The PiP studio lights (channel 1, parented to the quad) would blow the model out from a close spectator view.
	for (UPointLightComponent* L : PipLights)
	{
		L->SetVisibility(!bOn && IsWarMode());
	}
}

void AFpvDronePawn::SetDetonated(bool bGone)
{
	bDetonated = bGone;
	for (UStaticMeshComponent* P : ViewBladeParts)
	{
		P->SetVisibility(!bGone && !bDemoSpectator && BladeExtension > 0.03f && IsWarMode());
	}
}

void AFpvDronePawn::GetBladeSegment(FVector& OutBase, FVector& OutTip) const
{
	const FTransform& T = GetActorTransform();
	// The mount sits on the (scaled) model's nose; the blade reach is the same for every airframe.
	OutBase = T.TransformPosition(BladeMount * ModelScale);
	OutTip = T.TransformPosition((BladeMount + FVector(BladeLength * BladeExtension + 1.2f, 0.0f, 0.0f)) * ModelScale);
}

UMaterialInstanceDynamic* AFpvDronePawn::MakeModelMid(UStaticMeshComponent* Part, const FLinearColor& Color, bool bGlow, float Intensity)
{
	static UMaterialInterface* Glow = nullptr;
	static bool bGlowTried = false;
	if (!bGlowTried)
	{
		bGlowTried = true;
		Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Environment/Materials/M_FpvGate.M_FpvGate"));
		if (Glow)
		{
			Glow->AddToRoot();
		}
	}
	UMaterialInterface* Base = (bGlow && Glow) ? Glow : BasicMaterial.Get();
	if (!Part || !Base)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, this);
	Mid->SetVectorParameterValue(TEXT("Color"), Color);
	if (bGlow && Glow)
	{
		Mid->SetScalarParameterValue(TEXT("Intensity"), Intensity);
		Mid->SetScalarParameterValue(TEXT("PulseSpeed"), 0.0f);
	}
	Part->SetMaterial(0, Mid);
	return Mid;
}

void AFpvDronePawn::InitWarVisuals()
{
	auto Paint = [this](const TArray<TObjectPtr<UStaticMeshComponent>>& Parts, const TArray<TPair<FLinearColor, float>>& Colors)
	{
		for (int32 i = 0; i < Parts.Num() && i < Colors.Num(); ++i)
		{
			UMaterialInstanceDynamic* Mid = MakeModelMid(Parts[i], Colors[i].Key, Colors[i].Value > 0.0f, Colors[i].Value);
			if (Parts[i] == LedPart)
			{
				LedMid = Mid;
			}
		}
	};
	Paint(ModelParts, ModelColors);
	Paint(BladeParts, BladeColors);
	Paint(ViewBladeParts, ViewBladeColors);

	if (!PipTarget)
	{
		PipTarget = NewObject<UTextureRenderTarget2D>(this, TEXT("WarPipTarget"));
		PipTarget->RenderTargetFormat = ETextureRenderTargetFormat::RTF_RGBA8_SRGB;
		PipTarget->ClearColor = FLinearColor::Black;
		PipTarget->InitAutoFormat(320, 320);
		PipTarget->UpdateResourceImmediate(true);
	}
	if (PipCapture)
	{
		PipCapture->TextureTarget = PipTarget;
		PipCapture->SetVisibility(false);
	}
	UpdateArms();
	UpdateViewBlade();
}

void AFpvDronePawn::UpdateArms()
{
	// Ease-out snap: the hinges whip to the strike flare fast, then settle.
	const float E = 1.0f - FMath::Square(1.0f - FMath::Clamp(BladeExtension, 0.0f, 1.0f));
	for (int32 i = 0; i < ArmPivots.Num() && i < ArmStowQ.Num() && i < ArmStrikeQ.Num(); ++i)
	{
		ArmPivots[i]->SetRelativeRotation(FQuat::Slerp(ArmStowQ[i], ArmStrikeQ[i], E));
	}
}

void AFpvDronePawn::UpdateViewBlade()
{
	if (!ViewBladeRootL || !ViewBladeRootR)
	{
		return;
	}
	// Lower-left / lower-right corners of the goggles view: each blade starts past the frame corner and its
	// tip stops well outside the centre reticle (about half way to the corner, never above ~60% of the lower half).
	const float HalfW = CameraFOV * 0.5f;
	const float HalfH = FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(HalfW)) / (16.0f / 9.0f)));
	const float BaseW = FMath::Min(HalfW * 1.10f, 78.0f);
	const float BaseH = FMath::Min(HalfH * 1.20f, 75.0f);
	const float TipW = HalfW * 0.52f;
	const float TipH = HalfH * 0.62f;
	for (int32 k = 0; k < 2; ++k)
	{
		const float S = k == 0 ? -1.0f : 1.0f;
		USceneComponent* Root = k == 0 ? ViewBladeRootL : ViewBladeRootR;
		const FVector Base(20.0f, S * 20.0f * FMath::Tan(FMath::DegreesToRadians(BaseW)), -20.0f * FMath::Tan(FMath::DegreesToRadians(BaseH)));
		const FVector Tip(62.0f, S * 62.0f * FMath::Tan(FMath::DegreesToRadians(TipW)), -62.0f * FMath::Tan(FMath::DegreesToRadians(TipH)));
		ViewBladeLength = static_cast<float>(FVector::Dist(Base, Tip));
		FRotator Rot = (Tip - Base).Rotation();
		Rot.Roll = -S * 28.0f;
		Root->SetRelativeLocationAndRotation(Base, Rot);
		Root->SetRelativeScale3D(FVector(FMath::Max(BladeExtension, 0.02f) * ViewBladeLength / ViewBladeModel, 1.0f, 1.0f));
	}
}

void AFpvDronePawn::TickWarVisuals(float DeltaTime)
{
	const float Dt = FMath::Min(DeltaTime, 0.1f);
	AFpvWarDirector* War = WarDirector.Get();
	const bool bWar = War != nullptr && IsWarMode() && IsFlightSessionStarted();

	// Camera shake (kills / impacts).
	ShakeTime += Dt;
	if (CameraTrauma > 0.0f && FpvCamera)
	{
		CameraTrauma = FMath::Max(0.0f, CameraTrauma - 1.4f * Dt);
		const float S = CameraTrauma * CameraTrauma;
		const float F = ShakeTime * 23.0f;
		FpvCamera->SetRelativeRotation(FRotator(CameraUptiltDegrees + S * 7.0f * FMath::PerlinNoise1D(F + 1.7f),
			S * 5.0f * FMath::PerlinNoise1D(F + 31.3f), S * 10.0f * FMath::PerlinNoise1D(F + 77.1f)));
		if (CameraTrauma <= 0.0f)
		{
			UpdateCameraOrientation();
		}
	}

	// Detonator: rising edge only, armed only.
	{
		static const bool bNoRadioDet = FParse::Param(FCommandLine::Get(), TEXT("FpvWarScaleShot"));
		const bool bDet = bWar && !bNoRadioDet && InputManager && InputManager->IsDetonateHeld();
		if (bDet && !bDetonateHeldPrev && DroneState == EFpvDroneState::Armed && !bSimFrozen)
		{
			bDetonateRequest = true;
		}
		bDetonateHeldPrev = bDet;
	}

	// Attack blade.
	static const bool bNoRadioBlade = FParse::Param(FCommandLine::Get(), TEXT("FpvWarScaleShot"));   // scale shots: blades stowed
	const bool bWant = bWar && DroneState != EFpvDroneState::Crashed && (bDemoBlade || (!bNoRadioBlade && InputManager && InputManager->IsAttackHeld()));
	if (bWant != bBladeWanted)
	{
		using namespace FpvSynth;
		if (bWant)
		{
			RecentSounds.Add(Play(this, { Noise(0.0f, 0.22f, 0.45f, 12.0f, 0.85f), Sweep(2400.0f, 6800.0f, 0.0f, 0.16f, 0.22f, 9.0f),
				Tone(3150.0f, 0.05f, 0.45f, 0.12f, 6.0f), Tone(4730.0f, 0.05f, 0.40f, 0.08f, 7.0f), Tone(180.0f, 0.0f, 0.03f, 0.35f, 40.0f, EWave::Square) }, 0.6f));
		}
		else if (BladeExtension > 0.2f)
		{
			RecentSounds.Add(Play(this, { Tone(900.0f, 0.0f, 0.025f, 0.25f, 40.0f, EWave::Square), Tone(600.0f, 0.06f, 0.03f, 0.22f, 40.0f, EWave::Square),
				Noise(0.0f, 0.08f, 0.15f, 30.0f, 0.6f) }, 0.5f));
		}
		bBladeWanted = bWant;
		while (RecentSounds.Num() > 6)
		{
			RecentSounds.RemoveAt(0);
		}
	}
	const float PrevExt = BladeExtension;
	BladeExtension = FMath::FInterpConstantTo(BladeExtension, bWant ? 1.0f : 0.0f, Dt, bWant ? 9.0f : 6.0f);
	if (BladeExtension != PrevExt || (BladeExtension > 0.0f && !bWar))
	{
		const bool bShow = BladeExtension > 0.03f;
		UpdateArms();
		for (UStaticMeshComponent* P : BladeParts)
		{
			P->SetVisibility(bShow);
		}
		for (UStaticMeshComponent* P : ViewBladeParts)
		{
			P->SetVisibility(bShow && bWar && !bDemoSpectator && !bDetonated);
		}
		UpdateViewBlade();
	}

	// PiP on / off.
	if (bWar != bPipActive)
	{
		bPipActive = bWar;
		bPipSnap = true;
		if (PipCapture)
		{
			PipCapture->SetVisibility(bWar);
		}
		for (UPointLightComponent* L : PipLights)
		{
			L->SetVisibility(bWar);
		}
	}
	if (!bWar || !PipCapture || !PipTarget)
	{
		return;
	}

	// Props + LED (only the PiP sees them).
	const bool bArmed = DroneState == EFpvDroneState::Armed && !bSimFrozen;
	const float RevPerSec = bArmed ? 7.0f + 15.0f * FMath::Clamp(ThrottleInput, 0.0f, 1.0f) : 0.0f;
	for (int32 k = 0; k < PropPivots.Num() && k < 4; ++k)
	{
		PropAngle[k] = FMath::Fmod(PropAngle[k] + ((k % 2) ? -1.0f : 1.0f) * RevPerSec * 360.0f * Dt * (1.0f + 0.07f * k), 360.0f);
		PropPivots[k]->SetRelativeRotation(FRotator(0.0f, PropAngle[k], 0.0f));
	}
	if (LedMid)
	{
		const float State = BladeExtension > 0.5f ? 2.0f : (bArmed ? 1.0f : 0.0f);
		const float Pulse = State == 2.0f ? 0.55f + 0.45f * FMath::Sin(ShakeTime * 14.0f) : 1.0f;
		if (State != LedState || State == 2.0f)
		{
			LedState = State;
			const FLinearColor Color = State == 2.0f ? FLinearColor(1.0f, 0.03f, 0.02f) : (State == 1.0f ? FLinearColor(0.3f, 0.8f, 1.0f) : FLinearColor(0.1f, 1.0f, 0.3f));
			LedMid->SetVectorParameterValue(TEXT("Color"), Color);
			LedMid->SetScalarParameterValue(TEXT("Intensity"), (State == 2.0f ? 10.0f : 4.0f) * Pulse);
		}
	}

	// Chase boom: behind the direction of travel (or the nose when slow), damped, pulled in by walls.
	const FVector Loc = GetActorLocation();
	const float Speed = static_cast<float>(CurrentVelocity.Size2D());
	const float BodyYaw = static_cast<float>(GetActorRotation().Yaw);
	const float TravelYaw = Speed > 600.0f ? static_cast<float>(CurrentVelocity.Rotation().Yaw) : BodyYaw;
	if (bPipSnap)
	{
		PipYaw = TravelYaw;
	}
	else
	{
		PipYaw = FRotator::NormalizeAxis(PipYaw + FMath::FindDeltaAngleDegrees(PipYaw, TravelYaw) * (1.0f - FMath::Exp(-3.5f * Dt)));
	}
	// Side 3/4 chase (behind-right of the travel heading), close enough that the arched spine, cable loop,
	// keel and all six blades fill the 320x320 frame; pulled slightly wider while the blades are flared.
	// The boom is the 5"'s for every drone, so the Micro shows up small in the frame against the people and street around it.
	const float PipDist = 64.0f + 14.0f * BladeExtension;
	FVector Desired = Loc + FRotator(0.0f, PipYaw + 140.0f, 0.0f).Vector() * PipDist + FVector(0.0f, 0.0f, 24.0f + 6.0f * BladeExtension);
	bool bBlocked = false;
	if (UWorld* World = GetWorld())
	{
		FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvPipBoom), false, this);
		FHitResult Hit;
		if (World->SweepSingleByChannel(Hit, Loc, Desired, FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(10.0f), Q))
		{
			Desired = Hit.Location;
			bBlocked = true;
		}
	}
	PipLocation = (bPipSnap || bBlocked) ? Desired : FMath::Lerp(PipLocation, Desired, 1.0f - FMath::Exp(-12.0f * Dt));
	bPipSnap = false;
	PipCapture->SetWorldLocationAndRotation(PipLocation, (Loc + GetActorForwardVector() * (4.0f + 8.0f * BladeExtension) * ModelScale + FVector(0.0f, 0.0f, -3.0f * ModelScale) - PipLocation).Rotation());

	static const bool bNoPip = FParse::Param(FCommandLine::Get(), TEXT("FpvNoPip"));
	PipTimer -= Dt;
	if (PipTimer <= 0.0f && !bNoPip)
	{
		PipTimer = 1.0f / 30.0f;
		PipCapture->CaptureSceneDeferred();
	}
}

void AFpvDronePawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Leaving the level with the menu open (map change / end of PIE): drop the widget and save.
	if (ConfigMenu.IsValid())
	{
		const TSharedRef<SWidget> Menu = ConfigMenu.ToSharedRef();
		ConfigMenu.Reset();
		if (UWorld* World = GetWorld())
		{
			if (UGameViewportClient* Viewport = World->GetGameViewport())
			{
				Viewport->RemoveViewportWidgetContent(Menu);
			}
		}
		SaveProfile();
		if (InputManager)
		{
			InputManager->SetUiMode(false);
		}
	}

	if (QuadHandle)
	{
		fpv_quad_destroy(QuadHandle);
		QuadHandle = nullptr;
	}

	Super::EndPlay(EndPlayReason);
}

void AFpvDronePawn::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// -FpvFlightBench: one measurement pass a few frames in, then exit.
	{
		static const bool bFlightBench = FParse::Param(FCommandLine::Get(), TEXT("FpvFlightBench"));
		static int32 BenchFrames = 0;
		if (bFlightBench && QuadHandle && ++BenchFrames == 30)
		{
			RunFlightBench();
			return;
		}
	}

	if (bOpenMainMenuPending)
	{
		bOpenMainMenuPending = false;
		OpenMenu(EFpvMenuScreen::Main);
	}

	PollMenuInput();
	if (ConfigMenu.IsValid())
	{
		return;
	}

	PollMapInput();
	if (bMapTravelPending)
	{
		return;
	}

	TickWarVisuals(DeltaTime);

	if (bBenchDrive)
	{
		return;   // -FpvBench: the War director drives the pose (SetBenchPose)
	}

	if (bSimFrozen)
	{
		// War hitstop / contract over: hold the pose; only reset is live.
		bool bReset = false;
		if (InputManager)
		{
			InputManager->ConsumeArmRequest();
			InputManager->ConsumeRadioArmCommand();
			bReset = InputManager->ConsumeResetRequest();
			InputManager->NotifyArmed(IsArmed());
		}
		if (APlayerController* PC = Cast<APlayerController>(GetController()))
		{
			bReset |= PC->WasInputKeyJustPressed(EKeys::R);
		}
		if (bReset)
		{
			ResetDrone();
		}
		return;
	}

	if (DroneState == EFpvDroneState::Crashed)
	{
		bool bPadReset = false;
		if (InputManager)
		{
			InputManager->ConsumeArmRequest(); // arming is ignored while crashed; don't let it fire later
			InputManager->ConsumeRadioArmCommand();
			InputManager->NotifyArmed(false); // the arm switch must be cycled after a crash
			bPadReset = InputManager->ConsumeResetRequest();
		}
		if (bPadReset)
		{
			ResetDrone();
			return;
		}
		if (APlayerController* PC = Cast<APlayerController>(GetController()))
		{
			if (PC->WasInputKeyJustPressed(EKeys::R)) { ResetDrone(); return; }
		}
		CrashTimer -= DeltaTime;
		if (CrashTimer <= 0.0f)
		{
			DroneState = EFpvDroneState::Disarmed;
		}
		return;
	}

	PollInput();
	StepPhysicsSimulation(DeltaTime);
}

void AFpvDronePawn::PollInput()
{
	if (InputManager)
	{
		InputManager->GetStickInputs(ThrottleInput, RollInput, PitchInput, YawInput);
		// Gamepad A / Start toggles arm (the radio uses its arm switch instead).
		if (InputManager->ConsumeArmRequest())
		{
			SetArmed(!IsArmed(), InputManager->GetActiveDeviceName());
		}
		// Radio arm switch (Betaflight-style AUX range, with the throttle-low guard): level based.
		const int32 RadioArm = InputManager->ConsumeRadioArmCommand();
		if (RadioArm != 0)
		{
			SetArmed(RadioArm > 0, FString::Printf(TEXT("RADIO %s"), *InputManager->GetArmSwitchLabel()));
		}
		if (InputManager->ConsumeResetRequest())
		{
			ResetDrone();
		}
	}

	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		if (PC->WasInputKeyJustPressed(EKeys::Enter))
		{
			SetArmed(!IsArmed(), TEXT("KEYBOARD"));
		}
		if (PC->WasInputKeyJustPressed(EKeys::R))
		{
			ResetDrone();
		}
	}

	// Commands applied: tell the arm-switch logic where the quad really stands.
	if (InputManager)
	{
		InputManager->NotifyArmed(IsArmed());
	}
}

void AFpvDronePawn::PollMapInput()
{
	// Gamepad D-pad/Y and keyboard M/Tab/N feed the same +1/-1 request; 1-9 jump straight to a map, 0 to the tenth.
	int32 Request = InputManager ? InputManager->ConsumeMapCycleRequest() : 0;
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (PC)
	{
		if (PC->WasInputKeyJustPressed(EKeys::M) || PC->WasInputKeyJustPressed(EKeys::Tab))
		{
			Request += 1;
		}
		if (PC->WasInputKeyJustPressed(EKeys::N))
		{
			Request -= 1;
		}
		static const FKey NumberKeys[] = {
			EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five,
			EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine
		};
		const int32 NumKeys = static_cast<int32>(UE_ARRAY_COUNT(NumberKeys));
		for (int32 i = 0; i < NumKeys && i < MapCycle.Num(); ++i)
		{
			if (PC->WasInputKeyJustPressed(NumberKeys[i]))
			{
				OpenMapByIndex(i);
				return;
			}
		}
		// 0 = the first map after the nine number keys (NewYork); the rest are reached with M/N/D-pad
		if (MapCycle.Num() > NumKeys && PC->WasInputKeyJustPressed(EKeys::Zero))
		{
			OpenMapByIndex(NumKeys);
			return;
		}
	}
	if (Request != 0)
	{
		CycleMap(Request > 0 ? 1 : -1);
	}
}

int32 AFpvDronePawn::GetCurrentMapIndex() const
{
	const FString Current = UGameplayStatics::GetCurrentLevelName(this, true);
	for (int32 i = 0; i < MapCycle.Num(); ++i)
	{
		if (FPackageName::GetShortName(MapCycle[i]) == Current)
		{
			return i;
		}
	}
	return INDEX_NONE;
}

void AFpvDronePawn::CycleMap(int32 Direction)
{
	const int32 Num = MapCycle.Num();
	if (Num == 0 || bMapTravelPending)
	{
		return;
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	int32 Index = GetCurrentMapIndex();
	if (Index == INDEX_NONE)
	{
		Index = Step > 0 ? -1 : 0;
	}
	for (int32 Tries = 0; Tries < Num; ++Tries)
	{
		Index = (Index + Step + Num) % Num;
		if (FPackageName::DoesPackageExist(MapCycle[Index]))
		{
			OpenMapByIndex(Index);
			return;
		}
	}
}

void AFpvDronePawn::OpenMapByIndex(int32 Index)
{
	if (bMapTravelPending || !MapCycle.IsValidIndex(Index) || Index == GetCurrentMapIndex())
	{
		return;
	}
	const FString& Map = MapCycle[Index];
	if (!FPackageName::DoesPackageExist(Map))
	{
		UE_LOG(LogTemp, Warning, TEXT("FPV: map %s has not been built (run Tools/build_maps.py)"), *Map);
		return;
	}
	UE_LOG(LogTemp, Log, TEXT("FPV: opening map %s"), *Map);
	bMapTravelPending = true;
	UGameplayStatics::OpenLevel(this, FName(*Map));
}

FString AFpvDronePawn::GetMapLabel() const
{
	const int32 Index = GetCurrentMapIndex();
	const FString Name = Index != INDEX_NONE
		? FPackageName::GetShortName(MapCycle[Index])
		: UGameplayStatics::GetCurrentLevelName(this, true);
	return FString::Printf(TEXT("MAP %d/%d %s   [1-%d%s / M next / N prev]   P / Esc: pause menu"),
		Index + 1, MapCycle.Num(), *Name, FMath::Min(MapCycle.Num(), 9), MapCycle.Num() > 9 ? TEXT(",0") : TEXT(""));
}

void AFpvDronePawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);


}

void AFpvDronePawn::InitializeRustSimulation()
{
	QuadHandle = fpv_quad_create_preset("freestyle_5inch");
	
	if (!QuadHandle)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to create Rust quad simulation"));
		return;
	}

	FpvVector3 StartPos = UnrealToRustVector(SpawnLocation);
	FpvQuaternion StartRot = UnrealToRustQuaternion(SpawnRotation.Quaternion());
	
	fpv_quad_teleport(QuadHandle, StartPos, StartRot);

	// Saved rates / airframe (quad_profile.toml) replace the preset defaults.
	ApplyProfile(Profile);
	
	UE_LOG(LogTemp, Log, TEXT("Rust simulation initialized at (%f, %f, %f)"),
		SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z);
}

void AFpvDronePawn::StepPhysicsSimulation(float DeltaTime)
{
	if (!QuadHandle)
	{
		return;
	}

	PhysicsAccumulator += FMath::Min(DeltaTime, MaxPhysicsFrameSeconds);

	while (PhysicsAccumulator >= FixedPhysicsTimestep && DroneState != EFpvDroneState::Crashed)
	{
		SimPrevLocation = SimLocation;
		SimPrevRotation = SimRotation;

		float Sticks[4] = { ThrottleInput, RollInput, PitchInput, YawInput };
		bool bArmed = (DroneState == EFpvDroneState::Armed);

		FpvStepResult Result;
		if (fpv_quad_step(QuadHandle, FixedPhysicsTimestep, Sticks, bArmed, &Result))
		{
			if (ExtraDragK > 0.0f)
			{
				// Micro: the extra drag of a small airframe (implicit, so it is stable at any speed). Position, attitude,
				// spin, motors and PID state are left as the sim has them.
				FpvVector3& V = Result.state.velocity;
				const float Speed = FMath::Sqrt(V.x * V.x + V.y * V.y + V.z * V.z);
				const float Keep = 1.0f / (1.0f + ExtraDragK * Speed * FixedPhysicsTimestep);
				V.x *= Keep;
				V.y *= Keep;
				V.z *= Keep;
				fpv_quad_set_kinematics(QuadHandle, Result.state.position, V, Result.state.angular_velocity);
			}
			ApplySimulationToActor(Result.state);
			
			for (int i = 0; i < 4; ++i)
			{
				MotorOutputs[i] = Result.motor_outputs[i];
			}
		}

		PhysicsAccumulator -= FixedPhysicsTimestep;
	}

	// Move the actor once per frame, between the last two physics poses by the leftover fraction of a
	// step. Without this the drawn pose is quantised to 2 ms steps (8 or 9 per frame), which reads as
	// jitter at speed. Costs at most one physics step (2 ms) of visual latency.
	const bool bBlend = bInterpolateRender && DroneState != EFpvDroneState::Crashed;
	const float Alpha = bBlend ? FMath::Clamp(PhysicsAccumulator / FixedPhysicsTimestep, 0.0f, 1.0f) : 1.0f;
	SetActorLocationAndRotation(FMath::Lerp(SimPrevLocation, SimLocation, Alpha),
		FQuat::Slerp(SimPrevRotation, SimRotation, Alpha), false, nullptr, ETeleportType::TeleportPhysics);
}

void AFpvDronePawn::SnapSimPose(const FVector& Location, const FQuat& Rotation)
{
	SimPrevLocation = SimLocation = Location;
	SimPrevRotation = SimRotation = Rotation;
	PhysicsAccumulator = 0.0f;
}

void AFpvDronePawn::ApplySimulationToActor(const FpvState& State)
{
	const FVector From = SimLocation;
	FVector To = RustToUnrealPosition(State.position);
	FVector Velocity(State.velocity.x * 100.0f, -State.velocity.y * 100.0f, State.velocity.z * 100.0f);
	const FQuat NewRotation = RustToUnrealRotation(State.orientation);

	FHitResult Hit;
	// War Mode: every window is enterable - a pane breaks on contact (blade out or not), a clip on a window frame counts
	// as the opening, and a map block that is not an enterable twin yet converts on the spot.
	const bool bShatter = IsWarMode() && DroneState == EFpvDroneState::Armed;
	const bool bHit = SweepWithGlass(From, To, Velocity, Hit, bShatter);

	// A sweep that starts touching a surface reports a hit even when moving away from it; let those through.
	const bool bLeavingContact = bHit && Hit.bStartPenetrating && Hit.PenetrationDepth < 1.0f
		&& FVector::DotProduct(To - From, Hit.Normal) > 0.0f;
	const bool bSweepContact = bHit && Hit.bBlockingHit && !bLeavingContact;

	// Hard floor: never let the quad go below the ground, even if the sweep misses it.
	const float MinZ = HardFloorZ + CollisionRadius;
	const bool bFloorContact = !bSweepContact && To.Z < MinZ;

	bInContact = bSweepContact || bFloorContact;

	if (bInContact)
	{
		FVector N = FVector::UpVector;
		FVector Resolved(To.X, To.Y, MinZ + 0.5f);
		if (bSweepContact)
		{
			N = (Hit.bStartPenetrating ? Hit.Normal : Hit.ImpactNormal).GetSafeNormal();
			// Stop at the contact, nudged out so the next sweep doesn't start inside.
			Resolved = Hit.bStartPenetrating
				? From + N * (FMath::Max(Hit.PenetrationDepth, 0.0f) + 0.5f)
				: Hit.Location + N * 0.5f;
			Resolved.Z = FMath::Max(Resolved.Z, MinZ + 0.5f);
		}
		const float Vn = FVector::DotProduct(Velocity, N); // < 0: moving into the surface

		if (Vn < 0.0f)
		{
			if (-Vn > CrashImpactThreshold && DroneState == EFpvDroneState::Armed)
			{
				UE_LOG(LogTemp, Warning, TEXT("CRASH! Normal impact speed: %.1f cm/s"), -Vn);
				DroneState = EFpvDroneState::Crashed;
				CrashTimer = CrashRecoveryTime;
				Velocity = FVector::ZeroVector;
			}
			else
			{
				// Bounce the normal component, scrub the tangential one (ground/prop friction).
				const FVector VNormal = N * Vn;
				const FVector VTangent = Velocity - VNormal;
				Velocity = VTangent * CollisionFriction - VNormal * CollisionRestitution;
			}
		}

		// Feed the resolved state back so the Rust sim never tunnels through geometry.
		const float AngularDamping = (DroneState == EFpvDroneState::Crashed) ? 0.0f : 0.6f;
		FpvVector3 AngVel;
		AngVel.x = State.angular_velocity.x * AngularDamping;
		AngVel.y = State.angular_velocity.y * AngularDamping;
		AngVel.z = State.angular_velocity.z * AngularDamping;
		fpv_quad_set_kinematics(QuadHandle, UnrealToRustVector(Resolved), UnrealToRustVector(Velocity), AngVel);

		To = Resolved;
	}

	SimLocation = To;
	SimRotation = NewRotation;
	CurrentVelocity = Velocity;
}

bool AFpvDronePawn::SweepWithGlass(const FVector& From, const FVector& To, FVector& InOutVelocity, FHitResult& OutHit, bool bShatter, int32* OutShattered)
{
	UWorld* World = GetWorld();
	if (OutShattered)
	{
		*OutShattered = 0;
	}
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(FpvDroneSweep), false, this);
	const FCollisionShape Shape = FCollisionShape::MakeSphere(CollisionRadius);
	bool bConverted = false;
	for (int32 Pass = 0; Pass < 5; ++Pass)
	{
		OutHit = FHitResult();
		if (!World->SweepSingleByChannel(OutHit, From, To, FQuat::Identity, ECC_WorldStatic, Shape, QueryParams))
		{
			return false;
		}
		// Blade out: the pane breaks instead of stopping the quad, then sweep again past it. A clip on the frame /
		// wall edge of a window bay (or a doorway) counts as the opening, so a few cm off-centre never kills the quad.
		if (bShatter && Pass < 4)
		{
			if (AFpvWarBuilding::IsGlassHit(OutHit) && AFpvWarBuilding::TryShatter(OutHit, InOutVelocity))
			{
				InOutVelocity *= 0.93f;
				AddCameraKick(0.3f);
				if (OutShattered)
				{
					++*OutShattered;
				}
				continue;
			}
			bool bBroke = false;
			if (AFpvWarBuilding::BladeWindowAssist(OutHit, InOutVelocity, CollisionRadius + 35.0f, bBroke))
			{
				if (bBroke)
				{
					InOutVelocity *= 0.93f;
					AddCameraKick(0.3f);
					if (OutShattered)
					{
						++*OutShattered;
					}
				}
				QueryParams.AddIgnoredComponent(OutHit.GetComponent());
				continue;
			}
			// A map building that is not an enterable twin yet (painted windows): convert it on the spot and sweep
			// again against the real walls / panes.
			if (!bConverted)
			{
				if (AFpvWarDirector* Dir = WarDirector.Get())
				{
					if (Dir->ConvertAtHit(OutHit))
					{
						bConverted = true;
						continue;
					}
				}
			}
		}
		return OutHit.bBlockingHit;
	}
	return OutHit.bBlockingHit;
}

void AFpvDronePawn::RunFlightBench()
{
	// -FpvFlightBench: measure the flight model through the same Unreal step path the pilot flies
	// (StepPhysicsSimulation -> ApplySimulationToActor), log it, and exit. 2 km above the spawn: nothing to hit.
	if (!QuadHandle)
	{
		return;
	}
	const FVector Base = GetActorLocation() + FVector(0.0f, 0.0f, 200000.0f);
	const float Dt = FixedPhysicsTimestep;
	auto Start = [&](float NoseDownDeg)
	{
		Relaunch(Base, 0.0f, FVector::ZeroVector);
		const FQuat Q = FRotator(-NoseDownDeg, 0.0f, 0.0f).Quaternion();
		fpv_quad_teleport(QuadHandle, UnrealToRustVector(Base), UnrealToRustQuaternion(Q));
		SetActorLocationAndRotation(Base, Q, false, nullptr, ETeleportType::TeleportPhysics);
		SnapSimPose(Base, Q);
		DroneState = EFpvDroneState::Armed;
		bSimFrozen = false;
		ThrottleInput = 1.0f;
		RollInput = PitchInput = YawInput = 0.0f;
	};
	// World-space velocity (m/s) over the last 20 ms.
	auto Fly = [&](float Seconds, FVector& OutVel)
	{
		const int32 N = FMath::RoundToInt(Seconds / Dt);
		FVector Prev = SimLocation;
		for (int32 i = 0; i < N; ++i)
		{
			if (i == N - 10)
			{
				Prev = SimLocation;
			}
			StepPhysicsSimulation(Dt);
		}
		OutVel = (SimLocation - Prev) / (10.0f * Dt) / 100.0f;
	};
	auto Measure = [&](const TCHAR* Name)
	{
		FString S = FString::Printf(TEXT("FPV flight bench [%s]: "), Name);
		// Full-throttle punch from a level hover attitude.
		FVector V;
		Start(0.0f);
		Fly(0.25f, V); const float Vz25 = V.Z;
		Fly(0.25f, V); const float Vz50 = V.Z;
		Fly(0.5f, V); const float Vz100 = V.Z;
		const float Climb1s = (SimLocation.Z - Base.Z) / 100.0f;
		S += FString::Printf(TEXT("punch vz 0.25s %.2f / 0.5s %.2f / 1.0s %.2f m/s, avg net accel 0-0.5s %.2f m/s2, climb 1s %.2f m; "),
			Vz25, Vz50, Vz100, Vz50 / 0.5f, Climb1s);
		// Forward acceleration at 45 deg nose-down, full throttle.
		Start(45.0f);
		Fly(0.5f, V); const float H05 = FVector(V.X, V.Y, 0.0f).Size();
		Fly(0.5f, V); const float H10 = FVector(V.X, V.Y, 0.0f).Size();
		S += FString::Printf(TEXT("45deg horiz 0.5s %.2f / 1.0s %.2f m/s; "), H05, H10);
		// Level-flight top speed: hold a nose-down attitude (sticks centred, acro holds it), full throttle, 10 s.
		float Best = 0.0f; int32 BestDeg = 0;
		for (int32 Deg = 20; Deg <= 85; Deg += 5)
		{
			Start((float)Deg);
			Fly(10.0f, V);
			const float H = FVector(V.X, V.Y, 0.0f).Size();
			if (V.Z > -0.5f && H > Best)
			{
				Best = H; BestDeg = Deg;
			}
		}
		S += FString::Printf(TEXT("level top speed %.1f m/s (%.0f km/h) at %d deg; "), Best, Best * 3.6f, BestDeg);
		// Rates: body roll rate after 0.4 s of full right roll stick (from the profile's rate curve).
		Start(0.0f);
		ThrottleInput = 0.5f;
		RollInput = 1.0f;
		for (int32 i = 0; i < 200; ++i)
		{
			StepPhysicsSimulation(Dt);
		}
		FpvState St;
		fpv_quad_get_state(QuadHandle, &St);
		S += FString::Printf(TEXT("full-stick roll rate %.0f deg/s"), FMath::RadiansToDegrees(FVector(St.angular_velocity.x, St.angular_velocity.y, St.angular_velocity.z).Size()));
		UE_LOG(LogTemp, Display, TEXT("%s"), *S);
	};
	const int32 Saved = GetDroneChoice();
	UE_LOG(LogTemp, Display, TEXT("FPV flight bench: saved drone choice %d (%s), model scale %.2f, extra drag %.4f /m"), Saved, *GetDroneName(), GetModelScale(), ExtraDragK);
	ApplyDroneScale(false);
	Measure(TEXT("Standard 5in"));
	ApplyDroneScale(true);
	Measure(*FString::Printf(TEXT("Micro, scale %.2f, extra drag %.4f /m"), GetModelScale(), ExtraDragK));
	ApplyDroneScale(Saved == 1);
	ThrottleInput = RollInput = PitchInput = YawInput = 0.0f;
	DroneState = EFpvDroneState::Disarmed;
	UE_LOG(LogTemp, Display, TEXT("FPV flight bench done"));
	FPlatformMisc::RequestExit(false);
}

bool AFpvDronePawn::RunFlightTest(const FVector& Start, float Yaw, const FVector& Velocity, bool bBlade, float Seconds, FVector& OutEnd)
{
	if (!QuadHandle)
	{
		return false;
	}
	const EFpvDroneState SavedState = DroneState;
	const float SavedBlade = BladeExtension;
	const bool SavedWanted = bBladeWanted;
	const bool SavedFrozen = bSimFrozen;
	const float Sticks[4] = { ThrottleInput, RollInput, PitchInput, YawInput };
	bSimFrozen = false;
	Relaunch(Start, Yaw, Velocity);
	DroneState = EFpvDroneState::Armed;
	BladeExtension = bBlade ? 1.0f : 0.0f;
	bBladeWanted = bBlade;
	ThrottleInput = 0.5f;
	RollInput = PitchInput = YawInput = 0.0f;
	const int32 Steps = FMath::CeilToInt(Seconds / FixedPhysicsTimestep);
	for (int32 i = 0; i < Steps && DroneState != EFpvDroneState::Crashed; ++i)
	{
		StepPhysicsSimulation(FixedPhysicsTimestep);
	}
	OutEnd = SimLocation;
	const bool bCrashed = DroneState == EFpvDroneState::Crashed;
	ThrottleInput = Sticks[0]; RollInput = Sticks[1]; PitchInput = Sticks[2]; YawInput = Sticks[3];
	DroneState = SavedState;
	CrashTimer = 0.0f;
	BladeExtension = SavedBlade;
	bBladeWanted = SavedWanted;
	bSimFrozen = SavedFrozen;
	return bCrashed;
}

void AFpvDronePawn::UpdateCameraOrientation()
{
	if (!FpvCamera)
	{
		return;
	}

	FRotator CameraRotation(CameraUptiltDegrees, 0.0f, 0.0f);
	FpvCamera->SetRelativeRotation(CameraRotation);
	UpdateViewBlade();
}

FVector AFpvDronePawn::RustToUnrealPosition(const FpvVector3& RustPos) const
{
	return FVector(
		RustPos.x * 100.0f,
		-RustPos.y * 100.0f,
		RustPos.z * 100.0f
	);
}

FQuat AFpvDronePawn::RustToUnrealRotation(const FpvQuaternion& RustQuat) const
{
	// Mirror across Y (right-handed Y-left -> left-handed Y-right): (x, y, z) -> (-x, y, -z)
	return FQuat(
		-RustQuat.x,
		RustQuat.y,
		-RustQuat.z,
		RustQuat.w
	);
}

FpvVector3 AFpvDronePawn::UnrealToRustVector(const FVector& UnrealVec) const
{
	FpvVector3 Result;
	Result.x = UnrealVec.X / 100.0f;
	Result.y = -UnrealVec.Y / 100.0f;
	Result.z = UnrealVec.Z / 100.0f;
	return Result;
}

FpvQuaternion AFpvDronePawn::UnrealToRustQuaternion(const FQuat& UnrealQuat) const
{
	FpvQuaternion Result;
	Result.w = UnrealQuat.W;
	Result.x = -UnrealQuat.X;
	Result.y = UnrealQuat.Y;
	Result.z = -UnrealQuat.Z;
	return Result;
}

void AFpvDronePawn::ResetDrone()
{
	if (!QuadHandle)
	{
		return;
	}

	DroneState = EFpvDroneState::Disarmed;
	CrashTimer = 0.0f;
	SetSimFrozen(false);
	bPipSnap = true;
	bDetonateRequest = false;
	bDetonateHeldPrev = true;
	if (bDetonated)
	{
		SetDetonated(false);
	}

	SetActorLocationAndRotation(SpawnLocation, SpawnRotation);
	SnapSimPose(SpawnLocation, SpawnRotation.Quaternion());

	FpvVector3 StartPos = UnrealToRustVector(SpawnLocation);
	FpvQuaternion StartRot = UnrealToRustQuaternion(SpawnRotation.Quaternion());
	
	fpv_quad_teleport(QuadHandle, StartPos, StartRot);

	if (InputManager)
	{
		InputManager->ResetKeyboard();
	}
	ThrottleInput = 0.0f;
	RollInput = 0.0f;
	PitchInput = 0.0f;
	YawInput = 0.0f;
	CurrentVelocity = FVector::ZeroVector;
	bInContact = false;

	UE_LOG(LogTemp, Log, TEXT("Drone reset to spawn location"));
	OnDroneReset.Broadcast();
}

void AFpvDronePawn::ToggleArm()
{
	SetArmed(DroneState == EFpvDroneState::Disarmed, TEXT("BLUEPRINT"));
}

void AFpvDronePawn::SetArmed(bool bArm, const FString& Source)
{
	if (DroneState == EFpvDroneState::Crashed)
	{
		return;
	}

	if (bArm && DroneState == EFpvDroneState::Disarmed)
	{
		DroneState = EFpvDroneState::Armed;
		ArmSource = Source;
		UE_LOG(LogTemp, Log, TEXT("Drone ARMED (%s)"), *Source);
	}
	else if (!bArm && DroneState == EFpvDroneState::Armed)
	{
		DroneState = EFpvDroneState::Disarmed;
		UE_LOG(LogTemp, Log, TEXT("Drone DISARMED (%s)"), *Source);
	}
}

FString AFpvDronePawn::GetArmBlockText() const
{
	if (DroneState != EFpvDroneState::Disarmed || !InputManager)
	{
		return FString();
	}
	return InputManager->GetArmBlockText();
}

bool AFpvDronePawn::IsMapBuilt(int32 Index) const
{
	return MapCycle.IsValidIndex(Index) && FPackageName::DoesPackageExist(MapCycle[Index]);
}

bool AFpvDronePawn::IsFlightSessionStarted() const
{
	const UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr;
	return Session && Session->bFlightStarted;
}

void AFpvDronePawn::GetMotorOutputs(float& Motor1, float& Motor2, float& Motor3, float& Motor4) const
{
	Motor1 = MotorOutputs[0];
	Motor2 = MotorOutputs[1];
	Motor3 = MotorOutputs[2];
	Motor4 = MotorOutputs[3];
}

void AFpvDronePawn::InputThrottle(float Value)
{
	ThrottleInput = FMath::Clamp(Value, 0.0f, 1.0f);
}

void AFpvDronePawn::InputRoll(float Value)
{
	RollInput = FMath::Clamp(Value, -1.0f, 1.0f);
}

void AFpvDronePawn::InputPitch(float Value)
{
	PitchInput = FMath::Clamp(Value, -1.0f, 1.0f);
}

void AFpvDronePawn::InputYaw(float Value)
{
	YawInput = FMath::Clamp(Value, -1.0f, 1.0f);
}

FString AFpvDronePawn::GetInputDeviceName() const
{
	return InputManager ? InputManager->GetActiveDeviceName() : FString(TEXT("NO INPUT"));
}

// ---- Setup menu / profile ------------------------------------------------------------------

FString AFpvDronePawn::GetProfilePath() const
{
	return FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config"), TEXT("SentientFPV"), TEXT("quad_profile.toml")));
}

void AFpvDronePawn::LoadProfile()
{
	fpv_profile_default(&Profile);

	const FString Path = GetProfilePath();
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogTemp, Log, TEXT("FPV profile: %s not found, using defaults (%.0f g, %.0f g/motor)"),
			*Path, Profile.quad.auw_g, Profile.quad.motor_thrust_g);
		return;
	}
	if (fpv_profile_from_toml(TCHAR_TO_UTF8(*Text), &Profile))
	{
		UE_LOG(LogTemp, Log, TEXT("FPV profile: loaded %s (%.0f g, %.0f g/motor, rates type %u)"),
			*Path, Profile.quad.auw_g, Profile.quad.motor_thrust_g, Profile.rates.rates_type);
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("FPV profile: %s is not valid TOML, using defaults"), *Path);
	}
}

bool AFpvDronePawn::SaveProfile() const
{
	char* Toml = fpv_profile_to_toml(&Profile);
	if (!Toml)
	{
		return false;
	}
	const FString Text(UTF8_TO_TCHAR(Toml));
	fpv_free_string(Toml);

	const FString Path = GetProfilePath();
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	const bool bSaved = FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UE_LOG(LogTemp, Log, TEXT("FPV profile: %s %s"), bSaved ? TEXT("saved") : TEXT("FAILED to save"), *Path);
	return bSaved;
}

void AFpvDronePawn::ApplyProfile(const FpvProfile& NewProfile)
{
	Profile = NewProfile;

	if (QuadHandle)
	{
		// Neither call moves the quad: position, attitude, motors and PID state are kept.
		bAirframeSet = false;
		RefreshAirframe();
		fpv_quad_set_rates(QuadHandle, &Profile.rates);
	}

	CameraUptiltDegrees = FMath::Clamp(Profile.quad.camera_tilt_deg, 0.0f, 80.0f);
	CameraFOV = FMath::Clamp(Profile.quad.fov_deg, 60.0f, 160.0f);
	UpdateCameraOrientation();
	if (FpvCamera)
	{
		FpvCamera->SetFieldOfView(CameraFOV);
	}
}

void AFpvDronePawn::PollMenuInput()
{
	if (ConfigMenu.IsValid() || bMapTravelPending)
	{
		return;
	}
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC)
	{
		return;
	}
	// Esc works in a standalone/packaged game; in Play-In-Editor the editor takes Esc (stop PIE), so use P.
	if (PC->WasInputKeyJustPressed(EKeys::P) || PC->WasInputKeyJustPressed(EKeys::Escape)
		|| PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Up))
	{
		OpenConfigMenu();
	}
}

void AFpvDronePawn::OpenConfigMenu()
{
	OpenMenu(EFpvMenuScreen::Pause);
}

void AFpvDronePawn::OpenMenu(EFpvMenuScreen Screen)
{
	if (bMapTravelPending)
	{
		return;
	}
	if (ConfigMenu.IsValid())
	{
		StaticCastSharedPtr<SFpvMenuRoot>(ConfigMenu)->GoTo(Screen, false);
		return;
	}
	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!Viewport || !PC)
	{
		return;
	}

	TSharedRef<SFpvMenuRoot> Menu = SNew(SFpvMenuRoot).Pawn(TWeakObjectPtr<AFpvDronePawn>(this)).Screen(Screen);
	ConfigMenu = Menu;
	Viewport->AddViewportWidgetContent(Menu, 50);

	FInputModeUIOnly InputMode;
	InputMode.SetWidgetToFocus(Menu->GetInitialFocus());
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PC->SetInputMode(InputMode);
	PC->SetShowMouseCursor(true);

	if (InputManager)
	{
		InputManager->SetUiMode(true);
	}

	// Pausing stops this actor's tick, so neither the sim nor its render-interpolation accumulator
	// advances while the menu is open; the first frame after resume steps a normal frame delta.
	UGameplayStatics::SetGamePaused(this, true);
	UE_LOG(LogTemp, Log, TEXT("FPV: menu opened"));
}

void AFpvDronePawn::ReturnToMainMenu()
{
	if (UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr)
	{
		Session->bFlightStarted = false;
	}
	SyncModeDirectors();
	OpenMenu(EFpvMenuScreen::Main);
}

void AFpvDronePawn::StartFlightOnMap(int32 Index, bool bRun)
{
	StartFlightOnMap(Index, bRun ? EFpvPlayMode::Run : EFpvPlayMode::FreeFly);
}

void AFpvDronePawn::StartFlightOnMap(int32 Index, EFpvPlayMode Mode)
{
	if (bMapTravelPending)
	{
		return;
	}
	if (UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr)
	{
		Session->bFlightStarted = true;
		Session->bRunMode = Mode == EFpvPlayMode::Run;
		Session->bWarMode = Mode == EFpvPlayMode::War;
	}
	if (Index == GetCurrentMapIndex() || !MapCycle.IsValidIndex(Index))
	{
		SyncModeDirectors();
		SetSimFrozen(false);
		ResetDrone();
		CloseConfigMenu();
		return;
	}
	// Keep the menu up while the level loads; EndPlay of this pawn removes it.
	OpenMapByIndex(Index);
}

void AFpvDronePawn::TickMenuBackdrop(float DeltaSeconds)
{
	if (!bMapTravelPending)
	{
		AddActorWorldRotation(FRotator(0.0f, 4.0f * DeltaSeconds, 0.0f));
	}
}

void AFpvDronePawn::CloseConfigMenu()
{
	if (!ConfigMenu.IsValid())
	{
		return;
	}
	const TSharedRef<SWidget> Menu = ConfigMenu.ToSharedRef();
	ConfigMenu.Reset();

	if (UWorld* World = GetWorld())
	{
		if (UGameViewportClient* Viewport = World->GetGameViewport())
		{
			Viewport->RemoveViewportWidgetContent(Menu);
		}
	}

	SaveProfile();

	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		FInputModeGameOnly InputMode;
		PC->SetInputMode(InputMode);
		PC->SetShowMouseCursor(false);
	}
	UGameplayStatics::SetGamePaused(this, false);

	// Buttons pressed in the menu (B / Start / A) must not arm, reset or switch maps on resume.
	if (InputManager)
	{
		InputManager->SetUiMode(false);
		InputManager->FlushPendingEvents();
	}
	UE_LOG(LogTemp, Log, TEXT("FPV: menu closed"));
}
