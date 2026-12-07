#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "FpvInputManager.generated.h"

USTRUCT(BlueprintType)
struct FAxisCalibration
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Calibration")
	int32 AxisIndex = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Calibration")
	bool bInverted = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Calibration")
	float MinValue = -1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Calibration")
	float CenterValue = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Calibration")
	float MaxValue = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Calibration")
	float Deadband = 0.02f;

	float Apply(float RawValue) const;
};

USTRUCT(BlueprintType)
struct FRadioProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Radio")
	FString DeviceName = "FrSky Taranis";

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Radio")
	FAxisCalibration Throttle;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Radio")
	FAxisCalibration Roll;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Radio")
	FAxisCalibration Pitch;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Radio")
	FAxisCalibration Yaw;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Radio")
	int32 ArmButton = 4;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Radio")
	int32 ResetButton = 5;

	static FRadioProfile TaranisUSB();
};

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class SENTIENTFLIGHT_API UFpvInputManager : public UActorComponent
{
	GENERATED_BODY()

public:
	UFpvInputManager();

protected:
	virtual void BeginPlay() override;

public:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	UFUNCTION(BlueprintCallable, Category = "FPV Input")
	void SetRadioProfile(const FRadioProfile& Profile);

	UFUNCTION(BlueprintCallable, Category = "FPV Input")
	void LoadTaranisProfile();

	UFUNCTION(BlueprintCallable, Category = "FPV Input")
	bool DetectRadio();

	UFUNCTION(BlueprintCallable, Category = "FPV Input")
	void GetStickInputs(float& OutThrottle, float& OutRoll, float& OutPitch, float& OutYaw) const;

	/** Zero keyboard throttle and sticks (used on reset). */
	void ResetKeyboard();

	/** Drop button presses queued while the game was paused (setup menu), so they don't fire on resume. */
	void FlushPendingEvents();

	UFUNCTION(BlueprintCallable, Category = "FPV Input")
	bool IsArmButtonPressed() const { return bArmButtonPressed; }

	UFUNCTION(BlueprintCallable, Category = "FPV Input")
	bool IsResetButtonPressed() const { return bResetButtonPressed; }

	/** "RADIO", "GAMEPAD" or "KEYBOARD" (what is currently driving the sticks). */
	UFUNCTION(BlueprintCallable, Category = "FPV Input")
	FString GetActiveDeviceName() const;

	/** Gamepad buttons (A/Start = arm, B/Back = reset). Each returns true once per press. */
	bool ConsumeArmRequest();
	bool ConsumeResetRequest();

	/** Gamepad D-pad Right / Y = +1 (next map), D-pad Left = -1 (previous map), else 0. Clears the request. */
	UFUNCTION(BlueprintCallable, Category = "FPV Input")
	int32 ConsumeMapCycleRequest();

protected:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Input")
	FRadioProfile CurrentProfile;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FPV Input")
	bool bEnableKeyboardFallback = true;

private:
	APlayerController* GetOwnerPlayerController() const;
	void LogGilrsDevices() const;
	bool AnyFlightKeyDown() const;
	/** Read the pad through Unreal (XInput). Returns true if a stick/trigger moved or a pad button is down. */
	bool ReadAndApplyUeGamepad(class APlayerController* PC, bool bApplySticks);
	void UpdateKeyboardFallback();
	float ReadRawAxis(int32 AxisIndex) const;
	bool ReadRawButton(int32 ButtonIndex) const;

	float ThrottleValue = 0.0f;
	float RollValue = 0.0f;
	float PitchValue = 0.0f;
	float YawValue = 0.0f;

	bool bArmButtonPressed = false;
	bool bResetButtonPressed = false;
	bool bArmButtonWasPressed = false;
	bool bResetButtonWasPressed = false;

	/** 0 = none, 1 = radio / joystick, 2 = gamepad. */
	int32 ActiveDeviceKind = 0;
	bool bKeyboardActive = false;
	bool bPadArmRequest = false;
	bool bPadResetRequest = false;
	int32 PadMapCycleRequest = 0;
	/** Latched once Unreal sees gamepad activity, so a centered stick stays on GAMEPAD. */
	bool bUeGamepadLatched = false;
	bool bLoggedUeGamepad = false;

	float KeyboardThrottle = 0.0f;
	const float KeyboardThrottleRate = 1.0f;
	
	struct FpvInputHandle* InputHandle = nullptr;
	
public:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
