#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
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

/** Screens of the front-end / pause menu (see FpvMenuScreens.h). */
enum class EFpvMenuScreen : uint8
{
	Main,
	MapPicker,
	Settings,
	InputTest,
	Pause,
	RunMapPicker,
	WarMapPicker
};

/** What the session is playing on the current map. */
enum class EFpvPlayMode : uint8
{
	FreeFly,
	Run,
	War
};

class USoundBase;
class UMaterialInterface;
class UStaticMesh;

DECLARE_MULTICAST_DELEGATE(FFpvOnDroneReset);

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

	/** Fired at the end of every ResetDrone (radio reset switch, pad B, R, menu). Run Mode starts a new run on it. */
	FFpvOnDroneReset OnDroneReset;

	/** Where ResetDrone puts the quad. */
	const FVector& GetSpawnLocation() const { return SpawnLocation; }
	const FRotator& GetSpawnRotation() const { return SpawnRotation; }
	/** Turn the reset pose (Run Mode faces the start gate). Takes effect on the next ResetDrone. */
	void SetSpawnYaw(float Yaw) { SpawnRotation = FRotator(0.0f, Yaw, 0.0f); }

	/** Run Mode (endless gate course) is active for this session. */
	bool IsRunMode() const;
	/** Switch between Run Mode and Free Fly on the current map (no reload): resets the quad and closes the menu. */
	void SetRunMode(bool bRun);
	class AFpvRunDirector* GetRunDirector() const { return RunDirector.Get(); }

	/** War Mode (kamikaze strike contracts) is active for this session. */
	bool IsWarMode() const;
	EFpvPlayMode GetPlayMode() const;
	/** Switch Free Fly / Run / War on the current map (no reload): resets the quad and closes the menu. */
	void SetPlayMode(EFpvPlayMode Mode);
	class AFpvWarDirector* GetWarDirector() const { return WarDirector.Get(); }

	/** Freeze the sim in place (War kill hitstop / end of contract). Reset still works; ResetDrone unfreezes. */
	void SetSimFrozen(bool bFrozen);
	bool IsSimFrozen() const { return bSimFrozen; }
	/** Teleport to Location facing Yaw (level) moving at Velocity (cm/s); stays armed. */
	void Relaunch(const FVector& Location, float Yaw, const FVector& Velocity);
	/** Camera shake impulse (0..1 trauma, decays). */
	void AddCameraKick(float Amount) { CameraTrauma = FMath::Clamp(CameraTrauma + Amount, 0.0f, 1.0f); }
	/** War limb cut with the blade out: the quad flies straight through. Keeps its attitude, spin and line, and
	 *  SpeedKeep (0..1) of its velocity. */
	void BladePassThrough(float SpeedKeep);

	/** Applies the selected drone in every mode. The airframe is always the pilot's profile airframe; Micro only
	 *  changes size (model, collision, camera offset) and adds the small airframe's drag. Rates are never touched here. */
	void RefreshAirframe();
	void LoadDroneChoice() const;
	/** Selftest: force Micro (true) or the standard 5" (false) without saving. */
	void ApplyDroneScale(bool bMicro);
	/** 0 = Standard 5", 1 = Micro. */
	void SetDroneChoice(int32 Choice, bool bSave);
	int32 GetDroneChoice() const;
	FString GetDroneName() const;
	bool IsMicroDrone() const { return bMicroDrone; }
	/** Micro's extra quadratic drag (1/m); 0 for the standard 5". */
	float GetExtraDrag() const { return ExtraDragK; }
	/** Size of the Micro relative to the 5" (saved / -FpvMicroScale=). */
	float GetMicroScale() const { LoadDroneChoice(); return MicroScale; }
	float GetCollisionRadius() const { return CollisionRadius; }
	/** Third-person model scale (1 = the 5" model). */
	float GetModelScale() const { return ModelScale; }
	/** Mass (kg) and thrust-to-weight the Rust sim is flying now. */
	bool GetAirframeStats(float& OutMassKg, float& OutTwr) const;
	/** True when the sim's rate curves (roll / pitch / yaw / throttle) are exactly the saved profile's. */
	bool RatesMatchProfile() const;

	/** War attack blade: 0 retracted .. 1 fully out. Kills count only when deployed. */
	float GetBladeExtension() const { return BladeExtension; }
	bool IsBladeDeployed() const { return BladeExtension >= 0.75f; }
	/** -FpvDemoCapture autopilot: hold the attack blade out without radio input. */
	void SetDemoBlade(bool bOut) { bDemoBlade = bOut; }
	/** True while the demo autopilot flies (it never arms the quad). */
	bool HasDemoBlade() const { return bDemoBlade; }
	/** War detonator: set on the rising edge of the detonate input (radio AUX, LB, G) while armed; the director consumes it. */
	bool ConsumeDetonateRequest() { const bool b = bDetonateRequest; bDetonateRequest = false; return b; }
	/** Demo autopilot / tests: press the detonator. */
	void RequestDetonate() { bDetonateRequest = true; }
	/** Blown up (War detonation): view-model blades hidden while the blast camera is the view. */
	void SetDetonated(bool bGone);
	bool IsDetonated() const { return bDetonated; }
	/** Selftest: set the blade extension directly (0..1). */
	void SetBladeExtensionForTest(float E) { BladeExtension = FMath::Clamp(E, 0.0f, 1.0f); }
	/** -FpvDemoCapture room camera: the view is a spectator camera, so show the third-person model and hide the FPV view-model blades. */
	void SetDemoSpectator(bool bOn);
	/** Drone collision sweep From -> To. With bShatter (war blade out) a War Mode window pane in the way breaks
	 *  (pane gone, shards, sound, small camera kick, ~7% speed loss on InOutVelocity) and the sweep continues;
	 *  otherwise glass blocks like any wall. Returns true on a remaining blocking hit (OutHit). */
	bool SweepWithGlass(const FVector& From, const FVector& To, FVector& InOutVelocity, FHitResult& OutHit, bool bShatter, int32* OutShattered = nullptr);
	/** Selftest: relaunch at Start with Velocity (armed, hover-ish throttle, blade out or stowed) and step the real
	 *  flight sim + collision for Seconds. Restores arm / blade state afterwards. Returns true when it crashed. */
	/** -FpvFlightBench: logs punch, acceleration, level top speed and roll rate for the drone(s), then exits. */
	void RunFlightBench();
	bool RunFlightTest(const FVector& Start, float Yaw, const FVector& Velocity, bool bBlade, float Seconds, FVector& OutEnd);
	/** -FpvBench rail: put the quad at Location / Rotation moving at Velocity (armed, no flight sim this frame), with the
	 *  same per-frame collision-query load as the 500 Hz sim (one sphere sweep per fixed step along the motion). */
	void SetBenchPose(const FVector& Location, const FRotator& Rotation, const FVector& Velocity, float DeltaTime);
	/** World-space blade base and tip (tip = base when retracted). */
	void GetBladeSegment(FVector& OutBase, FVector& OutTip) const;
	/** Third-person picture-in-picture (War Mode only). */
	UTextureRenderTarget2D* GetPipTexture() const { return PipTarget; }
	bool IsPipActive() const { return bPipActive && PipTarget != nullptr; }

	UFUNCTION(BlueprintCallable, Category = "FPV Drone")
	void ToggleArm();

	/** Arm / disarm from a named source (shown on the HUD: "RADIO CH5", "KEYBOARD", "GAMEPAD"). Ignored while crashed. */
	void SetArmed(bool bArm, const FString& Source);

	/** What armed the quad, e.g. "RADIO CH5". */
	const FString& GetArmSource() const { return ArmSource; }

	/** "ARM BLOCKED: THROTTLE" while the radio arm switch is on but arming is refused, else empty. */
	FString GetArmBlockText() const;

	class UFpvInputManager* GetInputManager() const { return InputManager; }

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

	const TArray<FString>& GetMapCycle() const { return MapCycle; }

	/** Index into MapCycle of the loaded level, or INDEX_NONE. */
	int32 GetCurrentMapIndex() const;

	/** True if MapCycle[Index] has been built (the package exists). */
	bool IsMapBuilt(int32 Index) const;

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

	/**
	 * Pause menu (Esc / P / gamepad D-pad Up): Resume, Settings, Input Test, Change Map, Main Menu.
	 * Pauses the game while open.
	 */
	void OpenConfigMenu();
	/** Close whatever menu is open, save the profile and resume flight. */
	void CloseConfigMenu();
	bool IsConfigMenuOpen() const { return ConfigMenu.IsValid(); }

	/** Open the menu on a given screen (or switch to it if a menu is open). */
	void OpenMenu(EFpvMenuScreen Screen);

	/** Main menu over the current map; the next map picked starts flight. */
	void ReturnToMainMenu();

	/** Fly MapCycle[Index]: loads it (or resets on it if it is the current map) and leaves the menu. */
	void StartFlightOnMap(int32 Index, bool bRun = false);
	void StartFlightOnMap(int32 Index, EFpvPlayMode Mode);

	/** Slow camera orbit behind the main menu (the game is paused, the pawn does not tick). */
	void TickMenuBackdrop(float DeltaSeconds);

	/** True once a map was chosen from the main menu in this session. */
	bool IsFlightSessionStarted() const;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	UStaticMeshComponent* DroneMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	UCameraComponent* FpvCamera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	class UFpvInputManager* InputManager;

	/** Matte black 5" quad, only drawn by the third-person PiP capture (never in the FPV view). */
	UPROPERTY(VisibleAnywhere, Category = "Components")
	USceneComponent* ModelRoot;

	/** Parent of the six hinged blade arms (3 per flank). */
	UPROPERTY(VisibleAnywhere, Category = "Components")
	USceneComponent* BladeRoot;

	/** FPV view-model blades (lower-left / lower-right corners of the goggles view), hidden from the PiP. */
	UPROPERTY(VisibleAnywhere, Category = "Components")
	USceneComponent* ViewBladeRoot;
	UPROPERTY(VisibleAnywhere, Category = "Components")
	USceneComponent* ViewBladeRootL;
	UPROPERTY(VisibleAnywhere, Category = "Components")
	USceneComponent* ViewBladeRootR;

	UPROPERTY(VisibleAnywhere, Category = "Components")
	USceneCaptureComponent2D* PipCapture;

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
	/** Spawn / remove the Run Mode director to match the session (flight started + run mode). */
	void SyncRunDirector();
	/** Spawn / remove the War Mode director to match the session. */
	void SyncWarDirector();
	void SyncModeDirectors() { SyncRunDirector(); SyncWarDirector(); }
	/** Model materials, PiP target (BeginPlay). */
	void InitWarVisuals();
	/** Blade extension, props, LED, PiP boom + capture, camera shake (every frame, frozen or not). */
	void TickWarVisuals(float DeltaTime);
	void UpdateViewBlade();
	/** Swing the six blade-arm hinges between the stowed and strike poses from BladeExtension. */
	void UpdateArms();
	class UMaterialInstanceDynamic* MakeModelMid(UStaticMeshComponent* Part, const FLinearColor& Color, bool bGlow, float Intensity = 1.0f);
	void PollInput();
	void PollMapInput();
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
	bool bOpenMainMenuPending = false;
	FString ArmSource;
	float MotorOutputs[4] = {0.0f, 0.0f, 0.0f, 0.0f};

	FpvProfile Profile = {};
	/** The open SFpvConfigMenu (null when closed). */
	TSharedPtr<class SWidget> ConfigMenu;

	TWeakObjectPtr<class AFpvRunDirector> RunDirector;
	TWeakObjectPtr<class AFpvWarDirector> WarDirector;

	// ---- War visuals ----
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ModelParts;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> BladeParts;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ViewBladeParts;
	UPROPERTY()
	TArray<TObjectPtr<USceneComponent>> PropPivots;
	UPROPERTY()
	TArray<TObjectPtr<USceneComponent>> ArmPivots;
	UPROPERTY()
	TArray<TObjectPtr<class UPointLightComponent>> PipLights;
	/** Per arm: hinge rotation when stowed / in the strike flare (model space, pivot-local down axis -> direction). */
	TArray<FQuat> ArmStowQ;
	TArray<FQuat> ArmStrikeQ;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> LedPart;
	UPROPERTY()
	TObjectPtr<UTextureRenderTarget2D> PipTarget;
	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> LedMid;
	UPROPERTY()
	TObjectPtr<UStaticMesh> CubeMesh;
	UPROPERTY()
	TObjectPtr<UStaticMesh> CylinderMesh;
	UPROPERTY()
	TObjectPtr<UStaticMesh> SphereMesh;
	UPROPERTY()
	TObjectPtr<UMaterialInterface> BasicMaterial;
	UPROPERTY()
	TArray<TObjectPtr<USoundBase>> RecentSounds;
	/** Per part: base color + glow flag, applied in InitWarVisuals. */
	TArray<TPair<FLinearColor, float>> ModelColors;
	TArray<TPair<FLinearColor, float>> BladeColors;
	TArray<TPair<FLinearColor, float>> ViewBladeColors;

	bool bSimFrozen = false;
	bool bMicroDrone = false;
	bool bAirframeSet = false;
	mutable bool bDroneChoiceLoaded = false;
	mutable int32 DroneChoice = 0;
	mutable float MicroScale = 0.35f;
	float ModelScale = 1.0f;
	/** Micro: extra quadratic drag (1/m) applied to the sim's velocity every step (0 for the standard 5"). */
	float ExtraDragK = 0.0f;
	/** Engine near clip plane as configured (restored when the Standard 5" is selected). */
	float StandardNearClip = -1.0f;
	/** CollisionRadius as authored (the standard 5"). */
	float BaseCollisionRadius = -1.0f;
	bool bBenchDrive = false;
	bool bPipActive = false;
	bool bBladeWanted = false;
	bool bDemoBlade = false;
	bool bDemoSpectator = false;
	bool bDetonateRequest = false;
	/** Starts high so a detonate switch left on at spawn / reset never fires: it has to go off, then on. */
	bool bDetonateHeldPrev = true;
	bool bDetonated = false;
	bool bPipSnap = true;
	float BladeExtension = 0.0f;
	float CameraTrauma = 0.0f;
	float ShakeTime = 0.0f;
	float PipYaw = 0.0f;
	float PipTimer = 0.0f;
	float LedState = -1.0f;
	float PropAngle[4] = {0.0f, 0.0f, 0.0f, 0.0f};
	FVector PipLocation = FVector::ZeroVector;
	float ViewBladeLength = 42.0f;
	
};
