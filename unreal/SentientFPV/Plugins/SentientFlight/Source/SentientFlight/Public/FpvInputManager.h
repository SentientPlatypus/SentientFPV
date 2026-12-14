#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
extern "C" {
#include "fpv_ffi.h"
}
#include "FpvInputManager.generated.h"

/** Latest view of the active device for the HUD, the RADIO tab and the input test. Plain data (no UObject). */
struct FFpvRadioView
{
	bool bValid = false;
	/** 0 none, 1 radio / joystick, 2 gamepad. */
	int32 DeviceKind = 0;
	FString DeviceName;
	/** What the radio's USB HID report declares, e.g. "WGI HID 0483:5710: 8 axes / 24 buttons / 0 hats". */
	FString HidSummary;
	int32 AxisCount = 0;
	uint32 AxisSeenMask = 0;
	float AxisUs[16];
	int32 ButtonCount = 0;
	uint32 ButtonsMask = 0;
	uint32 ButtonsSeenMask = 0;
	float ThrottleUs = 1000.0f;
	bool bArmSwitchOn = false;
	/** 0 none, 1 throttle too high, 2 arm switch must be cycled low first. */
	int32 ArmBlock = 0;
	bool bResetActive = false;
	bool bMapNextActive = false;
	bool bMapPrevActive = false;
	/** Mapped throttle 0..1, roll, pitch, yaw (-1..1), before the Betaflight rates curve. */
	float Sticks[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	FFpvRadioView()
	{
		for (float& Us : AxisUs)
		{
			Us = 1500.0f;
		}
	}
};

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

	// ---- Radio AUX modes (Betaflight-style arm / reset switches) -------------------------------

	/** +1 = the radio arm switch asks to arm, -1 = it asks to disarm, 0 = nothing. Clears the request. */
	int32 ConsumeRadioArmCommand();

	/** Tell the arm-switch logic what the game's armed state really is (after applying commands). */
	void NotifyArmed(bool bArmed);

	/** "ARM BLOCKED: THROTTLE" etc. while the radio arm switch is on but arming is refused, else empty. */
	FString GetArmBlockText() const;

	/** "CH5", "BTN3" or "OFF": where the arm mode reads from. */
	FString GetArmSwitchLabel() const;

	/** Menus: observe the radio without arming, resetting or switching maps. */
	void SetUiMode(bool bUi);
	/** Menus call this every frame (the component does not tick while the game is paused). */
	void PollForUi();
	const FFpvRadioView& GetRadioView() const { return RadioView; }

	bool GetRadioConfig(FpvRadioConfig& Out) const;
	void SetRadioConfig(const FpvRadioConfig& Config);
	/** Saved/Config/SentientFPV/radio.toml */
	bool SaveRadioConfig() const;
	/** Back to the shipped Config/radio.toml defaults (arm CH5, reset CH6). */
	void ResetRadioConfig();
	bool GetStickMap(FpvStickMap& Out) const;
	/** Map raw gamepad sticks (up-positive) through gamepad.toml: Out = throttle 0..1, roll, pitch, yaw. */
	bool MapGamepadSticks(float LeftX, float LeftY, float RightX, float RightY, float LeftTrigger, float RightTrigger, float Out[4]) const;
	bool GetGamepadConfig(FpvGamepadConfig& Out) const;
	void SetGamepadConfig(const FpvGamepadConfig& Config);
	/** Saved/Config/SentientFPV/gamepad.toml */
	bool SaveGamepadConfig() const;
	void ResetGamepadConfig();

	// ---- War Mode attack blade -----------------------------------------------------------------
	/** Attack held: radio AUX (default CH7 high), F / left mouse, gamepad RB / X (RT when throttle is not on the triggers). */
	bool IsAttackHeld() const;
	/** "RADIO CH7", "KEYBOARD", "GAMEPAD" or empty: what is holding attack right now. */
	FString GetAttackSource() const;
	/** The radio attack switch alone (Input Test / Radio tab indicator). */
	bool IsAttackSwitchActive() const;
	const FpvAuxSwitch& GetAttackSwitch() const { return AttackSwitch; }
	void SetAttackSwitch(const FpvAuxSwitch& Switch) { AttackSwitch = Switch; }
	/** GameUserSettings.ini [SentientFPV.Controls] */
	void SaveAttackSwitch() const;
	void ResetAttackSwitch();
	/** "CH7", "BTN3" or "OFF". */
	FString GetAttackSwitchLabel() const;

	/** Detonate held: radio AUX (default CH8 high), G, gamepad LB. The pawn fires on the rising edge. */
	bool IsDetonateHeld() const;
	/** "RADIO CH8" / "KEYBOARD" / "GAMEPAD" while held, else empty. */
	FString GetDetonateSource() const;
	bool IsDetonateSwitchActive() const { return IsAuxSwitchActive(DetonateSwitch); }
	const FpvAuxSwitch& GetDetonateSwitch() const { return DetonateSwitch; }
	void SetDetonateSwitch(const FpvAuxSwitch& Switch) { DetonateSwitch = Switch; }
	void SaveDetonateSwitch() const;
	void ResetDetonateSwitch();
	FString GetDetonateSwitchLabel() const;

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
	void RefreshRadioView();
	void AbsorbRadioEvents(uint32 Events);
	void LoadRadioConfig();
	void LoadGamepadConfig();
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

	FFpvRadioView RadioView;
	FpvAuxSwitch AttackSwitch = { 1u, 7u, 1700.0f, 2100.0f };
	void LoadAttackSwitch();
	/** War detonator (default CH8 high; G; gamepad LB). Same storage as ATTACK: GameUserSettings.ini [SentientFPV.Controls] Detonate*. */
	FpvAuxSwitch DetonateSwitch = { 1u, 8u, 1700.0f, 2100.0f };
	void LoadDetonateSwitch();
	bool IsAuxSwitchActive(const FpvAuxSwitch& Sw) const;
	int32 RadioArmCommand = 0;
	bool bUiMode = false;

	float KeyboardThrottle = 0.0f;
	const float KeyboardThrottleRate = 1.0f;
	
	struct FpvInputHandle* InputHandle = nullptr;
	
public:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
