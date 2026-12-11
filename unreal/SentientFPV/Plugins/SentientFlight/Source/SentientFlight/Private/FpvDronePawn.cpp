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
	SyncRunDirector();
}

bool AFpvDronePawn::IsRunMode() const
{
	const UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr;
	return Session && Session->bRunMode;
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

void AFpvDronePawn::SetRunMode(bool bRun)
{
	if (UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr)
	{
		Session->bRunMode = bRun;
		Session->bFlightStarted = true;
	}
	SyncRunDirector();
	ResetDrone();
	CloseConfigMenu();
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
	SyncRunDirector();
	OpenMenu(EFpvMenuScreen::Main);
}

void AFpvDronePawn::StartFlightOnMap(int32 Index, bool bRun)
{
	if (bMapTravelPending)
	{
		return;
	}
	if (UFpvSessionSubsystem* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFpvSessionSubsystem>() : nullptr)
	{
		Session->bFlightStarted = true;
		Session->bRunMode = bRun;
	}
	if (Index == GetCurrentMapIndex() || !MapCycle.IsValidIndex(Index))
	{
		SyncRunDirector();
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
