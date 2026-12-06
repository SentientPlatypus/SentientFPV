#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
extern "C" {
#include "fpv_ffi.h"
}
#include "FpvDronePawn.generated.h"

UENUM(BlueprintType)
enum class EFpvDroneState : uint8
{
	Disarmed UMETA(DisplayName = "Disarmed"),
	Armed UMETA(DisplayName = "Armed"),
	Crashed UMETA(DisplayName = "Crashed")
};

UCLASS()
class SENTIENTFLIGHT_API AFpvDronePawn : public APawn
{
	GENERATED_BODY()

public:
	AFpvDronePawn();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

public:
	virtual void Tick(float DeltaTime) override;
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	void ResetDrone();

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	void ToggleArm();

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	bool IsArmed() const { return DroneState == EFpvDroneState::Armed; }

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	bool IsCrashed() const { return DroneState == EFpvDroneState::Crashed; }

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	FVector GetVelocityCms() const { return CurrentVelocity; }

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	float GetThrottlePercent() const { return ThrottleInput * 100.0f; }

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	void GetMotorOutputs(float& Motor1, float& Motor2, float& Motor3, float& Motor4) const;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	UStaticMeshComponent* DroneMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	UCameraComponent* FpvCamera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	class UFpvInputManager* InputManager;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Camera")
	float CameraUptiltDegrees = 30.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Camera")
	float CameraFOV = 120.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float FixedPhysicsTimestep = 0.002f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float CrashImpactThreshold = 500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float CrashRecoveryTime = 3.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float CollisionRestitution = 0.3f;

private:
	void InitializeRustSimulation();
	void PollInput();
	void StepPhysicsSimulation(float DeltaTime);
	void HandleCollision();
	void ApplySimulationToActor(const FpvState& State);
	void UpdateCameraOrientation();
	
	FVector RustToUnrealPosition(const FpvVector3& RustPos) const;
	FQuat RustToUnrealRotation(const FpvQuaternion& RustQuat) const;
	FpvVector3 UnrealToRustVector(const FVector& UnrealVec) const;
	FpvQuaternion UnrealToRustQuaternion(const FQuat& UnrealQuat) const;

	void InputThrottle(float Value);
	void InputRoll(float Value);
	void InputPitch(float Value);
	void InputYaw(float Value);

	FpvQuadHandle* QuadHandle = nullptr;
	
	float PhysicsAccumulator = 0.0f;
	float CrashTimer = 0.0f;
	
	EFpvDroneState DroneState = EFpvDroneState::Disarmed;
	
	float ThrottleInput = 0.0f;
	float RollInput = 0.0f;
	float PitchInput = 0.0f;
	float YawInput = 0.0f;
	
	FVector SpawnLocation;
	FRotator SpawnRotation;
	
	FVector CurrentVelocity;
	float MotorOutputs[4] = {0.0f, 0.0f, 0.0f, 0.0f};
	
	FVector LastPosition;
	bool bHadCollisionLastFrame = false;
};
