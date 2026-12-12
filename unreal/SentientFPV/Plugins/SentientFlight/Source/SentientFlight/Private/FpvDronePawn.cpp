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
#include "FpvRunDirector.h"
#include "FpvWarDirector.h"
#include "FpvSynth.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	// War quad model: X-frame 5" (motor-to-motor ~250 mm), all matte black carbon.
	const FLinearColor QuadCarbon(0.010f, 0.010f, 0.011f);
	const FLinearColor QuadMatte(0.018f, 0.018f, 0.020f);
	const FLinearColor QuadBell(0.032f, 0.032f, 0.036f);
	const FLinearColor QuadProp(0.007f, 0.007f, 0.008f);
	const FLinearColor QuadGlass(0.004f, 0.005f, 0.008f);
	const FLinearColor QuadStrap(0.10f, 0.008f, 0.008f);
	const FLinearColor QuadXt60(0.55f, 0.40f, 0.02f);
	const FLinearColor BladeSteel(0.52f, 0.54f, 0.57f);
	const FLinearColor BladeEdge(1.0f, 0.04f, 0.015f);
	const FVector BladeMount(7.5f, 0.0f, -2.2f);
	constexpr float BladeLength = 34.0f;
	constexpr float ViewBladeModel = 42.0f;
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
	// Frame
	MakePart(Cube, M, FVector(0, 0, -1.0f), R0, FVector(15.0f, 4.6f, 0.4f), QuadCarbon, 0, 0);
	MakePart(Cube, M, FVector(0, 0, -0.95f), FRotator(0, 45, 0), FVector(25.0f, 1.6f, 0.5f), QuadCarbon, 0, 0);
	MakePart(Cube, M, FVector(0, 0, -0.95f), FRotator(0, -45, 0), FVector(25.0f, 1.6f, 0.5f), QuadCarbon, 0, 0);
	MakePart(Cube, M, FVector(-0.4f, 0, 2.6f), R0, FVector(9.0f, 4.0f, 0.3f), QuadCarbon, 0, 0);
	for (int32 k = 0; k < 4; ++k)
	{
		MakePart(Cyl, M, FVector(k < 2 ? 3.6f : -4.2f, (k % 2) ? 1.6f : -1.6f, 0.8f), R0, FVector(0.5f, 0.5f, 3.2f), QuadBell, 0, 0);
	}
	MakePart(Cube, M, FVector(-0.6f, 0, 0.5f), R0, FVector(3.6f, 3.6f, 1.8f), QuadMatte, 0, 0);
	// Camera cage + camera (30 deg uptilt) + lens
	MakePart(Cube, M, FVector(5.6f, 1.9f, 1.0f), R0, FVector(2.8f, 0.25f, 3.2f), QuadCarbon, 0, 0);
	MakePart(Cube, M, FVector(5.6f, -1.9f, 1.0f), R0, FVector(2.8f, 0.25f, 3.2f), QuadCarbon, 0, 0);
	MakePart(Cube, M, FVector(5.7f, 0, 1.0f), FRotator(30, 0, 0), FVector(2.0f, 1.9f, 1.9f), QuadMatte, 0, 0);
	MakePart(Cyl, M, FVector(6.9f, 0, 1.65f), FRotator(-60, 0, 0), FVector(1.4f, 1.4f, 0.9f), QuadGlass, 0, 0);
	// LiPo + strap + XT60 lead
	MakePart(Cube, M, FVector(-0.4f, 0, 4.4f), R0, FVector(7.5f, 3.6f, 3.2f), QuadMatte, 0, 0);
	MakePart(Cube, M, FVector(-0.4f, 0, 4.4f), R0, FVector(1.4f, 3.8f, 3.45f), QuadStrap, 0, 0);
	MakePart(Cube, M, FVector(-4.8f, 0, 3.6f), R0, FVector(1.1f, 1.4f, 0.9f), QuadXt60, 0, 0);
	// VTX antenna, rear LED, blade housing under the nose
	MakePart(Cyl, M, FVector(-6.6f, 0, 4.0f), FRotator(-35, 0, 0), FVector(0.35f, 0.35f, 6.5f), QuadMatte, 0, 0);
	LedPart = MakePart(Cube, M, FVector(-7.7f, 0, -0.4f), R0, FVector(0.6f, 2.6f, 0.6f), FLinearColor(0.1f, 1.0f, 0.3f), 4.0f, 0);
	MakePart(Cube, M, FVector(6.2f, 0, -2.2f), R0, FVector(3.2f, 2.4f, 1.1f), QuadCarbon, 0, 0);
	// Motors + 3-blade props on spinning pivots
	for (int32 k = 0; k < 4; ++k)
	{
		const float X = (k == 0 || k == 3) ? 8.84f : -8.84f;
		const float Y = (k == 0 || k == 1) ? 8.84f : -8.84f;
		MakePart(Cyl, M, FVector(X, Y, -0.6f), R0, FVector(3.0f, 3.0f, 0.5f), QuadMatte, 0, 0);
		MakePart(Cyl, M, FVector(X, Y, 0.4f), R0, FVector(2.8f, 2.8f, 1.6f), QuadBell, 0, 0);
		USceneComponent* Pivot = CreateDefaultSubobject<USceneComponent>(FName(*FString::Printf(TEXT("WarProp%d"), k)));
		Pivot->SetupAttachment(M);
		Pivot->SetRelativeLocation(FVector(X, Y, 1.55f));
		PropPivots.Add(Pivot);
		MakePart(Cyl, Pivot, FVector::ZeroVector, R0, FVector(1.1f, 1.1f, 0.7f), QuadProp, 0, 0);
		for (int32 b = 0; b < 3; ++b)
		{
			const float Yaw = 120.0f * b;
			MakePart(Cube, Pivot, FRotator(0, Yaw, 0).RotateVector(FVector(3.3f, 0, 0)), FRotator(0, Yaw, (k % 2) ? 14.0f : -14.0f),
				FVector(6.0f, 1.3f, 0.14f), QuadProp, 0, 0);
		}
	}
	// Attack blade (third-person): twin-edge steel, carbon spine, red edges, diamond tip. Scaled along X to extend.
	BladeRoot = CreateDefaultSubobject<USceneComponent>(TEXT("WarBladeRoot"));
	BladeRoot->SetupAttachment(M);
	BladeRoot->SetRelativeLocation(BladeMount);
	BladeRoot->SetRelativeScale3D(FVector(0.02f, 1.0f, 1.0f));
	auto MakeBlade = [&](USceneComponent* Root, float Len, int32 Group)
	{
		MakePart(Cube, Root, FVector(Len * 0.5f, 0, 0), R0, FVector(Len, 3.0f, 0.28f), BladeSteel, 0, Group);
		MakePart(Cube, Root, FVector(Len * 0.5f, 0, 0.2f), R0, FVector(Len, 0.9f, 0.4f), QuadCarbon, 0, Group);
		MakePart(Cube, Root, FVector(Len * 0.5f, 1.6f, 0), R0, FVector(Len, 0.35f, 0.3f), BladeEdge, 6.0f, Group);
		MakePart(Cube, Root, FVector(Len * 0.5f, -1.6f, 0), R0, FVector(Len, 0.35f, 0.3f), BladeEdge, 6.0f, Group);
		MakePart(Cube, Root, FVector(Len, 0, 0), FRotator(0, 45, 0), FVector(2.2f, 2.2f, 0.28f), BladeSteel, 0, Group);
		MakePart(Cube, Root, FVector(Len + 0.6f, 0, 0), FRotator(0, 45, 0), FVector(0.9f, 0.9f, 0.32f), BladeEdge, 8.0f, Group);
	};
	MakeBlade(BladeRoot, BladeLength, 1);
	ViewBladeRoot = CreateDefaultSubobject<USceneComponent>(TEXT("WarViewBladeRoot"));
	ViewBladeRoot->SetupAttachment(FpvCamera);
	MakeBlade(ViewBladeRoot, ViewBladeModel, 2);
	for (UStaticMeshComponent* P : BladeParts)
	{
		P->SetVisibility(false);
	}
	for (UStaticMeshComponent* P : ViewBladeParts)
	{
		P->SetVisibility(false);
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
	PipCapture->FOVAngle = 78.0f;
	PipCapture->MaxViewDistanceOverride = 80000.0f;
	PipCapture->LODDistanceFactor = 1.5f;
	{
		TArray<FEngineShowFlagsSetting> Flags;
		for (const TCHAR* Name : { TEXT("MotionBlur"), TEXT("DepthOfField"), TEXT("VolumetricFog"), TEXT("ScreenSpaceReflections"),
			TEXT("LumenReflections"), TEXT("ContactShadows"), TEXT("DistanceFieldAO") })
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
		TEXT("/Game/Maps/Seattle"),
		TEXT("/Game/Maps/Jakarta"),
		TEXT("/Game/Maps/Singapore"),
		TEXT("/Game/Maps/Tokyo")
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

void AFpvDronePawn::GetBladeSegment(FVector& OutBase, FVector& OutTip) const
{
	const FTransform& T = GetActorTransform();
	OutBase = T.TransformPosition(BladeMount);
	OutTip = T.TransformPosition(BladeMount + FVector(BladeLength * BladeExtension + 1.2f, 0.0f, 0.0f));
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
	UpdateViewBlade();
}

void AFpvDronePawn::UpdateViewBlade()
{
	if (!ViewBladeRoot)
	{
		return;
	}
	// Bottom-center of the goggles view: from just below the frame edge up to ~half way to the crosshair.
	const float HalfH = FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(CameraFOV * 0.5f)) / (16.0f / 9.0f)));
	const float BaseDeg = FMath::Min(HalfH * 1.15f, 75.0f);
	const float TipDeg = HalfH * 0.52f;
	const FVector Base(20.0f, 0.0f, -20.0f * FMath::Tan(FMath::DegreesToRadians(BaseDeg)));
	const FVector Tip(62.0f, 0.0f, -62.0f * FMath::Tan(FMath::DegreesToRadians(TipDeg)));
	ViewBladeLength = static_cast<float>(FVector::Dist(Base, Tip));
	ViewBladeRoot->SetRelativeLocationAndRotation(Base, (Tip - Base).Rotation());
	ViewBladeRoot->SetRelativeScale3D(FVector(FMath::Max(BladeExtension, 0.02f) * ViewBladeLength / ViewBladeModel, 1.0f, 1.0f));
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

	// Attack blade.
	const bool bWant = bWar && DroneState != EFpvDroneState::Crashed && InputManager && InputManager->IsAttackHeld();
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
		if (BladeRoot)
		{
			BladeRoot->SetRelativeScale3D(FVector(FMath::Max(BladeExtension, 0.02f), 1.0f, 1.0f));
		}
		for (UStaticMeshComponent* P : BladeParts)
		{
			P->SetVisibility(bShow);
		}
		for (UStaticMeshComponent* P : ViewBladeParts)
		{
			P->SetVisibility(bShow && bWar);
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
	FVector Desired = Loc - FRotator(0.0f, PipYaw, 0.0f).Vector() * 150.0f + FVector(0.0f, 0.0f, 48.0f);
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
	PipCapture->SetWorldLocationAndRotation(PipLocation, (Loc + FVector(0.0f, 0.0f, 8.0f) - PipLocation).Rotation());

	PipTimer -= Dt;
	if (PipTimer <= 0.0f)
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

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(FpvDroneSweep), false, this);
	const FCollisionShape Shape = FCollisionShape::MakeSphere(CollisionRadius);

	FHitResult Hit;
	const bool bHit = GetWorld() && GetWorld()->SweepSingleByChannel(
		Hit, From, To, FQuat::Identity, ECC_WorldStatic, Shape, QueryParams);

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
		fpv_quad_set_config(QuadHandle, &Profile.quad);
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
