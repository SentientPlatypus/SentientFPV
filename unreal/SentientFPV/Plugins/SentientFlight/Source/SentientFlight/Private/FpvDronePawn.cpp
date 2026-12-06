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
}

void AFpvDronePawn::BeginPlay()
{
	Super::BeginPlay();

	SpawnLocation = GetActorLocation();
	SpawnRotation = GetActorRotation();
	LastPosition = SpawnLocation;

	InitializeRustSimulation();
	UpdateCameraOrientation();

	if (FpvCamera)
	{
		FpvCamera->SetFieldOfView(CameraFOV);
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
	HandleCollision();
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

	while (PhysicsAccumulator >= FixedPhysicsTimestep)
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

void AFpvDronePawn::HandleCollision()
{
	if (!QuadHandle)
	{
		return;
	}

	FVector CurrentPosition = GetActorLocation();
	FVector Movement = CurrentPosition - LastPosition;
	
	if (Movement.Size() < 0.1f)
	{
		LastPosition = CurrentPosition;
		return;
	}

	FHitResult HitResult;
	FCollisionQueryParams QueryParams;
	QueryParams.AddIgnoredActor(this);

	bool bHit = GetWorld()->SweepSingleByChannel(
		HitResult,
		LastPosition,
		CurrentPosition,
		FQuat::Identity,
		ECC_WorldStatic,
		FCollisionShape::MakeSphere(10.0f),
		QueryParams
	);

	if (bHit && !bHadCollisionLastFrame)
	{
		FVector ImpactVelocity = CurrentVelocity;
		float ImpactSpeed = ImpactVelocity.Size();

		if (ImpactSpeed > CrashImpactThreshold)
		{
			DroneState = EFpvDroneState::Crashed;
			CrashTimer = CrashRecoveryTime;
			
			UE_LOG(LogTemp, Warning, TEXT("CRASH! Impact speed: %.1f cm/s"), ImpactSpeed);
			
			FpvState CurrentState;
			fpv_quad_get_state(QuadHandle, &CurrentState);
			CurrentState.velocity.x = 0.0f;
			CurrentState.velocity.y = 0.0f;
			CurrentState.velocity.z = 0.0f;
			CurrentState.angular_velocity.x = 0.0f;
			CurrentState.angular_velocity.y = 0.0f;
			CurrentState.angular_velocity.z = 0.0f;
			fpv_quad_reset(QuadHandle, CurrentState);
		}
		else
		{
			FVector ImpulseWorld = -HitResult.Normal * ImpactSpeed * 0.65f * CollisionRestitution;
			FpvVector3 Impulse = UnrealToRustVector(ImpulseWorld);
			FpvVector3 ContactPt = UnrealToRustVector(HitResult.Location);
			
			fpv_quad_apply_collision_impulse(QuadHandle, Impulse, ContactPt);
		}

		bHadCollisionLastFrame = true;
	}
	else
	{
		bHadCollisionLastFrame = false;
	}

	LastPosition = CurrentPosition;
}

void AFpvDronePawn::ApplySimulationToActor(const FpvState& State)
{
	FVector NewLocation = RustToUnrealPosition(State.position);
	FQuat NewRotation = RustToUnrealRotation(State.orientation);
	
	SetActorLocationAndRotation(NewLocation, NewRotation, true);
	
	CurrentVelocity = FVector(
		State.velocity.x * 100.0f,
		-State.velocity.y * 100.0f,
		State.velocity.z * 100.0f
	);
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
