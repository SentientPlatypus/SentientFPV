#include "FpvDronePawn.h"
#include "FpvInputManager.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "DrawDebugHelpers.h"
#include "CollisionQueryParams.h"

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
	}
	SetActorLocationAndRotation(SpawnLocation, SpawnRotation);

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
}

void AFpvDronePawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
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

	if (DroneState == EFpvDroneState::Crashed)
	{
		bool bPadReset = false;
		if (InputManager)
		{
			InputManager->ConsumeArmRequest(); // arming is ignored while crashed; don't let it fire later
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
		if (InputManager->IsArmButtonPressed())
		{
			ToggleArm();
		}
		if (InputManager->ConsumeArmRequest())
		{
			ToggleArm();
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
			ToggleArm();
		}
		if (PC->WasInputKeyJustPressed(EKeys::R))
		{
			ResetDrone();
		}
	}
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
	
	UE_LOG(LogTemp, Log, TEXT("Rust simulation initialized at (%f, %f, %f)"),
		SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z);
}

void AFpvDronePawn::StepPhysicsSimulation(float DeltaTime)
{
	if (!QuadHandle)
	{
		return;
	}

	PhysicsAccumulator += DeltaTime;

	while (PhysicsAccumulator >= FixedPhysicsTimestep && DroneState != EFpvDroneState::Crashed)
	{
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
}

void AFpvDronePawn::ApplySimulationToActor(const FpvState& State)
{
	const FVector From = GetActorLocation();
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
	const float MinZ = GroundZ + CollisionRadius;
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

	SetActorLocationAndRotation(To, NewRotation, false, nullptr, ETeleportType::TeleportPhysics);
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

	UE_LOG(LogTemp, Log, TEXT("Drone reset to spawn location"));
}

void AFpvDronePawn::ToggleArm()
{
	if (DroneState == EFpvDroneState::Crashed)
	{
		return;
	}

	if (DroneState == EFpvDroneState::Disarmed)
	{
		DroneState = EFpvDroneState::Armed;
		UE_LOG(LogTemp, Log, TEXT("Drone ARMED"));
	}
	else
	{
		DroneState = EFpvDroneState::Disarmed;
		UE_LOG(LogTemp, Log, TEXT("Drone DISARMED"));
	}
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
