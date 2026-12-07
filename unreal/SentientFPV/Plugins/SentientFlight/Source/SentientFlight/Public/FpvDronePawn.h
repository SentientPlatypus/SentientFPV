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

	/** Height of the quad above its spawn ground, in meters. */
	float GetAltitudeMeters() const { return (GetActorLocation().Z - CollisionRadius - GroundZ) / 100.0f; }

	/** True while the collision sweep is resting/sliding on a surface. */
	bool IsInContact() const { return bInContact; }

	/** "RADIO", "GAMEPAD" or "KEYBOARD". */
	FString GetInputDeviceName() const;

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	void GetMotorOutputs(float& Motor1, float& Motor2, float& Motor3, float& Motor4) const;

	/** HUD line: current map and the switch keys. */
	FString GetMapLabel() const;

	/** Open MapCycle[Index] (0-based). Ignored if it is the current map or does not exist. */
	UFUNCTION(BlueprintCallable, Category = "FPV Maps")
	void OpenMapByIndex(int32 Index);

	/** +1 next / -1 previous map in MapCycle, skipping maps that have not been built. */
	UFUNCTION(BlueprintCallable, Category = "FPV Maps")
	void CycleMap(int32 Direction);

	/** Rates + airframe + camera as edited by the setup menu (saved in GetProfilePath()). */
	const FpvProfile& GetProfile() const { return Profile; }

	/** Apply a profile live: rates and airframe to the Rust sim, camera tilt / FOV to the camera. */
	void ApplyProfile(const FpvProfile& NewProfile);

	/** <Project>/Saved/Config/SentientFPV/quad_profile.toml */
	FString GetProfilePath() const;
	bool SaveProfile() const;

	/** Setup menu (Esc / P / gamepad D-pad Up). Pauses the game while open. */
	void OpenConfigMenu();
	void CloseConfigMenu();
	bool IsConfigMenuOpen() const { return ConfigMenu.IsValid(); }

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
	float CrashImpactThreshold = 700.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float CrashRecoveryTime = 3.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float CollisionRestitution = 0.3f;

	/** Fraction of tangential velocity kept on contact (1 = frictionless). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float CollisionFriction = 0.85f;

	/** Start height above the ground (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float SpawnHeight = 500.0f;

	/** Sphere radius (cm) used to sweep the quad against the world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float CollisionRadius = 12.0f;

	/** Draw the quad between the last two fixed physics steps (removes 500 Hz vs frame-rate stutter). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	bool bInterpolateRender = true;

	/** Longest frame fed to the physics accumulator (s); hitches beyond this slow the sim instead of
	 *  running hundreds of catch-up steps in one frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Physics")
	float MaxPhysicsFrameSeconds = 0.1f;

	/** Maps reachable in game with 1-9 / M / N / gamepad D-pad, in order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Maps")
	TArray<FString> MapCycle;

private:
	void InitializeRustSimulation();
	void LoadProfile();
	void PollMenuInput();
	void PollInput();
	void PollMapInput();
	int32 GetCurrentMapIndex() const;
	void StepPhysicsSimulation(float DeltaTime);
	void ApplySimulationToActor(const FpvState& State);
	void UpdateCameraOrientation();
	/** Set both interpolation poses (spawn, reset, teleports). */
	void SnapSimPose(const FVector& Location, const FQuat& Rotation);
	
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
	/** Physics pose after the previous and the latest fixed step; the actor is drawn between them. */
	FVector SimPrevLocation = FVector::ZeroVector;
	FVector SimLocation = FVector::ZeroVector;
	FQuat SimPrevRotation = FQuat::Identity;
	FQuat SimRotation = FQuat::Identity;
	float CrashTimer = 0.0f;
	
	EFpvDroneState DroneState = EFpvDroneState::Disarmed;
	
	float ThrottleInput = 0.0f;
	float RollInput = 0.0f;
	float PitchInput = 0.0f;
	float YawInput = 0.0f;
	
	FVector SpawnLocation;
	FRotator SpawnRotation;
	
	FVector CurrentVelocity;
	bool bInContact = false;
	float GroundZ = 0.0f;
	/** Absolute floor clamp: GroundZ, or lower if the level has an actor tagged FpvHardFloor. */
	float HardFloorZ = 0.0f;
	bool bMapTravelPending = false;
	float MotorOutputs[4] = {0.0f, 0.0f, 0.0f, 0.0f};

	FpvProfile Profile = {};
	/** The open SFpvConfigMenu (null when closed). */
	TSharedPtr<class SWidget> ConfigMenu;
	
};
