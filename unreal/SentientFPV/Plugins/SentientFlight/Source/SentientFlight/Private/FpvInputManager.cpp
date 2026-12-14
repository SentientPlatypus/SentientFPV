#include "FpvInputManager.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
extern "C" {
#include "fpv_ffi.h"
#include "Misc/ConfigCacheIni.h"
}

float FAxisCalibration::Apply(float RawValue) const
{
	if (bInverted)
	{
		RawValue = -RawValue;
	}

	float Normalized;
	if (FMath::Abs(CenterValue - MinValue) < 0.001f)
	{
		Normalized = (RawValue - MinValue) / (MaxValue - MinValue) * 2.0f - 1.0f;
	}
	else if (RawValue < CenterValue)
	{
		Normalized = (RawValue - CenterValue) / (CenterValue - MinValue);
	}
	else
	{
		Normalized = (RawValue - CenterValue) / (MaxValue - CenterValue);
	}

	if (FMath::Abs(Normalized) < Deadband)
	{
		return 0.0f;
	}

	float Sign = FMath::Sign(Normalized);
	float AbsVal = (FMath::Abs(Normalized) - Deadband) / (1.0f - Deadband);
	return Sign * FMath::Clamp(AbsVal, 0.0f, 1.0f);
}

FRadioProfile FRadioProfile::TaranisUSB()
{
	FRadioProfile Profile;
	Profile.DeviceName = "FrSky Taranis";

	Profile.Throttle.AxisIndex = 2;
	Profile.Throttle.bInverted = true;
	Profile.Throttle.MinValue = -1.0f;
	Profile.Throttle.CenterValue = -1.0f;
	Profile.Throttle.MaxValue = 1.0f;
	Profile.Throttle.Deadband = 0.0f;

	Profile.Roll.AxisIndex = 0;
	Profile.Roll.bInverted = false;
	Profile.Roll.MinValue = -1.0f;
	Profile.Roll.CenterValue = 0.0f;
	Profile.Roll.MaxValue = 1.0f;
	Profile.Roll.Deadband = 0.02f;

	Profile.Pitch.AxisIndex = 1;
	Profile.Pitch.bInverted = true;
	Profile.Pitch.MinValue = -1.0f;
	Profile.Pitch.CenterValue = 0.0f;
	Profile.Pitch.MaxValue = 1.0f;
	Profile.Pitch.Deadband = 0.02f;

	Profile.Yaw.AxisIndex = 3;
	Profile.Yaw.bInverted = false;
	Profile.Yaw.MinValue = -1.0f;
	Profile.Yaw.CenterValue = 0.0f;
	Profile.Yaw.MaxValue = 1.0f;
	Profile.Yaw.Deadband = 0.02f;

	Profile.ArmButton = 4;
	Profile.ResetButton = 5;

	return Profile;
}

UFpvInputManager::UFpvInputManager()
{
	PrimaryComponentTick.bCanEverTick = true;
	CurrentProfile = FRadioProfile::TaranisUSB();
	InputHandle = nullptr;
}

void UFpvInputManager::BeginPlay()
{
	Super::BeginPlay();
	LoadAttackSwitch();
	LoadDetonateSwitch();
	
	InputHandle = fpv_input_create();
	if (InputHandle)
	{
		fpv_input_load_taranis_profile(InputHandle);

		// Optional gamepad mapping (Saved/Config/SentientFPV/gamepad.toml, else Config/gamepad.toml) and
		// radio AUX modes (Saved/.../radio.toml, else Config/radio.toml); defaults are used if absent.
		LoadGamepadConfig();
		LoadRadioConfig();

		DetectRadio();
		LogGilrsDevices();
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("FPV input: gilrs init failed (fpv_input_create returned null). UE-native gamepad and keyboard will still work."));
	}
}

APlayerController* UFpvInputManager::GetOwnerPlayerController() const
{
	if (const APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		if (APlayerController* PC = Cast<APlayerController>(Pawn->GetController()))
		{
			return PC;
		}
	}
	return GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
}

void UFpvInputManager::LogGilrsDevices() const
{
	if (!InputHandle)
	{
		UE_LOG(LogTemp, Log, TEXT("FPV input: gilrs has no handle; UE-native gamepad fallback is enabled."));
		return;
	}

	uint32 DeviceCount = 0;
	char* DeviceList = fpv_input_describe_devices(InputHandle, &DeviceCount);
	if (DeviceList && DeviceCount > 0)
	{
		const FString Devices(UTF8_TO_TCHAR(DeviceList));
		UE_LOG(LogTemp, Log, TEXT("FPV input: gilrs devices (%u): %s"), DeviceCount, *Devices);
		fpv_free_string(DeviceList);
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("FPV input: gilrs sees 0 devices. UE-native gamepad fallback is enabled (Xbox/XInput via PlayerController)."));
	}
}

void UFpvInputManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (InputHandle)
	{
		fpv_input_destroy(InputHandle);
		InputHandle = nullptr;
	}
	
	Super::EndPlay(EndPlayReason);
}

void UFpvInputManager::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	APlayerController* PC = GetOwnerPlayerController();
	const bool bFlightKeys = bEnableKeyboardFallback && AnyFlightKeyDown();

	// Always pump gilrs so hot-plug is noticed even when no device was present at startup.
	FpvInputState GilrsState = {};
	int32 GilrsKind = 0;
	bool bHaveGilrsState = false;
	uint32 GilrsEvents = 0;
	if (InputHandle && fpv_input_update(InputHandle, &GilrsState))
	{
		bHaveGilrsState = true;
		GilrsKind = static_cast<int32>(fpv_input_device_kind(InputHandle));
		GilrsEvents = fpv_input_take_events(InputHandle);
		RefreshRadioView();
		if (GilrsKind == 1)
		{
			// Radio AUX modes (arm / reset / map switching) work whatever else is driving the sticks.
			AbsorbRadioEvents(GilrsEvents);
		}
	}

	// Sample Unreal's XInput path (works in the editor; gilrs's WGI backend often does not).
	const bool bUeActivity = ReadAndApplyUeGamepad(PC, false);
	if (bUeActivity)
	{
		bUeGamepadLatched = true;
	}

	auto GilrsLooksIdle = [&]() -> bool
	{
		return FMath::Abs(GilrsState.throttle - 0.5f) < 0.08f
			&& FMath::Abs(GilrsState.roll) < 0.05f
			&& FMath::Abs(GilrsState.pitch) < 0.05f
			&& FMath::Abs(GilrsState.yaw) < 0.05f;
	};

	// Priority: radio via gilrs > gamepad via gilrs (if it's actually moving) > UE-native gamepad > keyboard.
	bool bUseGilrsRadio = bHaveGilrsState && GilrsKind == 1;
	bool bUseGilrsPad = bHaveGilrsState && GilrsKind == 2;
	if (bUseGilrsPad && bUeActivity && GilrsLooksIdle())
	{
		// gilrs listed a pad but isn't delivering stick data; Unreal is.
		bUseGilrsPad = false;
	}

	// Flight keys (held this frame only — leftover KeyboardThrottle must not lock out the pad).
	if (bFlightKeys)
	{
		UpdateKeyboardFallback();
		ActiveDeviceKind = 0;
		bKeyboardActive = true;
	}
	else if (bUseGilrsRadio)
	{
		ThrottleValue = GilrsState.throttle;
		RollValue = GilrsState.roll;
		PitchValue = GilrsState.pitch;
		YawValue = GilrsState.yaw;
		ActiveDeviceKind = 1;
		bKeyboardActive = false;
		// Arming comes from the radio's arm switch (Betaflight-style AUX mode), not from a toggle button.
		bArmButtonPressed = false;
	}
	else if (bUseGilrsPad)
	{
		ThrottleValue = GilrsState.throttle;
		RollValue = GilrsState.roll;
		PitchValue = GilrsState.pitch;
		YawValue = GilrsState.yaw;
		ActiveDeviceKind = 2;
		bKeyboardActive = false;
		bArmButtonPressed = false;
		bPadArmRequest |= (GilrsEvents & 1u) != 0;
		bPadResetRequest |= (GilrsEvents & 2u) != 0;
		PadMapCycleRequest += ((GilrsEvents & 4u) != 0 ? 1 : 0) - ((GilrsEvents & 8u) != 0 ? 1 : 0);
		KeyboardThrottle = 0.0f;
	}
	else if (bUeActivity || bUeGamepadLatched)
	{
		ReadAndApplyUeGamepad(PC, true);
		ActiveDeviceKind = 2;
		bKeyboardActive = false;
		bArmButtonPressed = false;
		KeyboardThrottle = 0.0f;
	}
	else if (bEnableKeyboardFallback && KeyboardThrottle > 0.0f)
	{
		UpdateKeyboardFallback();
		ActiveDeviceKind = 0;
		bKeyboardActive = true;
	}
	else
	{
		ActiveDeviceKind = 0;
		bKeyboardActive = false;
	}
}


FString UFpvInputManager::GetActiveDeviceName() const
{
	if (bKeyboardActive)
	{
		return TEXT("KEYBOARD");
	}
	switch (ActiveDeviceKind)
	{
	case 1: return TEXT("RADIO");
	case 2: return TEXT("GAMEPAD");
	default: return TEXT("NO INPUT");
	}
}

bool UFpvInputManager::ConsumeArmRequest()
{
	const bool bRequested = bPadArmRequest;
	bPadArmRequest = false;
	return bRequested;
}

bool UFpvInputManager::ConsumeResetRequest()
{
	const bool bRequested = bPadResetRequest;
	bPadResetRequest = false;
	return bRequested;
}

int32 UFpvInputManager::ConsumeMapCycleRequest()
{
	const int32 Request = FMath::Clamp(PadMapCycleRequest, -1, 1);
	PadMapCycleRequest = 0;
	return Request;
}

void UFpvInputManager::SetRadioProfile(const FRadioProfile& Profile)
{
	CurrentProfile = Profile;
	UE_LOG(LogTemp, Log, TEXT("Radio profile set: %s"), *Profile.DeviceName);
}

void UFpvInputManager::LoadTaranisProfile()
{
	CurrentProfile = FRadioProfile::TaranisUSB();
	UE_LOG(LogTemp, Log, TEXT("Loaded Taranis USB profile"));
}

bool UFpvInputManager::DetectRadio()
{
	if (!InputHandle)
	{
		return false;
	}

	const bool bDetected = fpv_input_detect_controller(InputHandle);
	UE_LOG(LogTemp, Log, TEXT("FPV input: gilrs auto-detect %s"), bDetected ? TEXT("picked a device") : TEXT("found nothing"));
	return bDetected;
}

void UFpvInputManager::GetStickInputs(float& OutThrottle, float& OutRoll, float& OutPitch, float& OutYaw) const
{
	OutThrottle = ThrottleValue;
	OutRoll = RollValue;
	OutPitch = PitchValue;
	OutYaw = YawValue;
}

bool UFpvInputManager::ReadAndApplyUeGamepad(APlayerController* PC, bool bApplySticks)
{
	if (!PC)
	{
		return false;
	}

	// Sticks: Unreal reports LeftY up-positive, but RightY up-negative (legacy FSceneViewport quirk).
	const float LeftX = PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftX);
	const float LeftY = PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftY);
	const float RightX = PC->GetInputAnalogKeyState(EKeys::Gamepad_RightX);
	const float RightY = -PC->GetInputAnalogKeyState(EKeys::Gamepad_RightY);
	const float LeftTrigger = PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftTriggerAxis);
	const float RightTrigger = PC->GetInputAnalogKeyState(EKeys::Gamepad_RightTriggerAxis);

	const bool bButtonDown =
		PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Bottom) ||
		PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Right) ||
		PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Top) ||
		PC->IsInputKeyDown(EKeys::Gamepad_Special_Right) ||
		PC->IsInputKeyDown(EKeys::Gamepad_Special_Left) ||
		PC->IsInputKeyDown(EKeys::Gamepad_DPad_Right) ||
		PC->IsInputKeyDown(EKeys::Gamepad_DPad_Left);

	const bool bActivity =
		bButtonDown ||
		FMath::Abs(LeftX) > 0.12f || FMath::Abs(LeftY) > 0.12f ||
		FMath::Abs(RightX) > 0.12f || FMath::Abs(RightY) > 0.12f ||
		LeftTrigger > 0.10f || RightTrigger > 0.10f;

	if (!bApplySticks)
	{
		return bActivity;
	}

	if (!bLoggedUeGamepad)
	{
		bLoggedUeGamepad = true;
		UE_LOG(LogTemp, Log, TEXT("FPV input: using UE-native gamepad. raw LX=%.2f LY=%.2f RX=%.2f RY=%.2f (RightY flipped) LT=%.2f RT=%.2f"),
			LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger);
	}

	FpvInputState Mapped = {};
	if (fpv_input_map_gamepad(InputHandle, LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger, &Mapped))
	{
		ThrottleValue = Mapped.throttle;
		RollValue = Mapped.roll;
		PitchValue = Mapped.pitch;
		YawValue = Mapped.yaw;
	}

	// Edges: A or Start = arm, B or Back = reset, D-pad Right / Y = next map, D-pad Left = previous.
	if (PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom) ||
		PC->WasInputKeyJustPressed(EKeys::Gamepad_Special_Right))
	{
		bPadArmRequest = true;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Right) ||
		PC->WasInputKeyJustPressed(EKeys::Gamepad_Special_Left))
	{
		bPadResetRequest = true;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right) ||
		PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Top))
	{
		PadMapCycleRequest += 1;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Gamepad_DPad_Left))
	{
		PadMapCycleRequest -= 1;
	}

	return bActivity;
}

void UFpvInputManager::UpdateKeyboardFallback()
{
	if (!GetWorld())
	{
		return;
	}

	APlayerController* PC = GetOwnerPlayerController();
	if (!PC)
	{
		return;
	}

	float DeltaTime = GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.0f;

	if (PC->IsInputKeyDown(EKeys::SpaceBar))
	{
		KeyboardThrottle = FMath::Clamp(KeyboardThrottle + KeyboardThrottleRate * DeltaTime, 0.0f, 1.0f);
	}
	else if (PC->IsInputKeyDown(EKeys::LeftShift))
	{
		KeyboardThrottle = FMath::Clamp(KeyboardThrottle - KeyboardThrottleRate * DeltaTime, 0.0f, 1.0f);
	}

	ThrottleValue = KeyboardThrottle;

	// Keys are digital; ramp them like a thumb on a gimbal so full rate isn't instant.
	auto KeyAxis = [PC](const FKey& Neg, const FKey& Pos) -> float
	{
		return (PC->IsInputKeyDown(Pos) ? 1.0f : 0.0f) - (PC->IsInputKeyDown(Neg) ? 1.0f : 0.0f);
	};
	auto Ramp = [DeltaTime](float Current, float Target) -> float
	{
		const float Rate = FMath::IsNearlyZero(Target) ? 8.0f : 4.0f; // stick units per second
		return FMath::FInterpConstantTo(Current, Target, DeltaTime, Rate);
	};
	const float MaxDeflection = 0.7f;
	RollValue  = Ramp(RollValue,  MaxDeflection * KeyAxis(EKeys::A, EKeys::D)); // D = roll right
	PitchValue = Ramp(PitchValue, MaxDeflection * KeyAxis(EKeys::S, EKeys::W)); // W = pitch forward (nose down)
	YawValue   = Ramp(YawValue,   MaxDeflection * KeyAxis(EKeys::Q, EKeys::E)); // E = yaw right
}

void UFpvInputManager::FlushPendingEvents()
{
	bPadArmRequest = false;
	bPadResetRequest = false;
	PadMapCycleRequest = 0;
	RadioArmCommand = 0;
	bArmButtonPressed = false;
	bResetButtonPressed = false;
	if (InputHandle)
	{
		// Drain gilrs' queued events; leaving UI mode primes the radio edges to the current switch positions.
		FpvInputState State = {};
		fpv_input_update(InputHandle, &State);
		fpv_input_take_events(InputHandle);
	}
}

void UFpvInputManager::ResetKeyboard()
{
	KeyboardThrottle = 0.0f;
	ThrottleValue = 0.0f;
	RollValue = 0.0f;
	PitchValue = 0.0f;
	YawValue = 0.0f;
}

float UFpvInputManager::ReadRawAxis(int32 AxisIndex) const
{
	return 0.0f;
}

bool UFpvInputManager::ReadRawButton(int32 ButtonIndex) const
{
	return false;
}

bool UFpvInputManager::AnyFlightKeyDown() const
{
	APlayerController* PC = GetOwnerPlayerController();
	if (!PC)
	{
		return false;
	}
	static const FKey Keys[] = { EKeys::SpaceBar, EKeys::LeftShift, EKeys::W, EKeys::A, EKeys::S, EKeys::D, EKeys::Q, EKeys::E };
	for (const FKey& K : Keys)
	{
		if (PC->IsInputKeyDown(K))
		{
			return true;
		}
	}
	return false;
}


// ---- Radio AUX modes, config files, menu support ---------------------------------------------------

namespace
{
	FString FpvSavedConfigPath(const TCHAR* FileName)
	{
		return FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config"), TEXT("SentientFPV"), FileName));
	}

	bool FpvSaveText(const FString& Text, const FString& Path)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	FString FpvTakeCString(char* Owned)
	{
		if (!Owned)
		{
			return FString();
		}
		const FString Text(UTF8_TO_TCHAR(Owned));
		fpv_free_string(Owned);
		return Text;
	}
}

void UFpvInputManager::LoadRadioConfig()
{
	if (!InputHandle)
	{
		return;
	}
	const FString Saved = FpvSavedConfigPath(TEXT("radio.toml"));
	const FString Shipped = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("radio.toml"));
	const FString Candidates[2] = { Saved, Shipped };
	for (const FString& Path : Candidates)
	{
		FString Toml;
		if (!FFileHelper::LoadFileToString(Toml, *Path))
		{
			continue;
		}
		const bool bLoaded = fpv_input_load_radio_config_toml(InputHandle, TCHAR_TO_UTF8(*Toml));
		UE_LOG(LogTemp, Log, TEXT("FPV radio AUX config %s: %s"), bLoaded ? TEXT("loaded") : TEXT("INVALID, trying the next file"), *Path);
		if (bLoaded)
		{
			return;
		}
	}
	UE_LOG(LogTemp, Log, TEXT("FPV radio AUX config: no radio.toml, using defaults (arm CH5, reset CH6)"));
}

void UFpvInputManager::LoadGamepadConfig()
{
	if (!InputHandle)
	{
		return;
	}
	const FString Saved = FpvSavedConfigPath(TEXT("gamepad.toml"));
	const FString Shipped = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("gamepad.toml"));
	const FString Candidates[2] = { Saved, Shipped };
	for (const FString& Path : Candidates)
	{
		FString Toml;
		if (!FFileHelper::LoadFileToString(Toml, *Path))
		{
			continue;
		}
		const bool bLoaded = fpv_input_load_gamepad_profile_toml(InputHandle, TCHAR_TO_UTF8(*Toml));
		UE_LOG(LogTemp, Log, TEXT("Gamepad profile %s: %s"), bLoaded ? TEXT("loaded") : TEXT("INVALID, trying the next file"), *Path);
		if (bLoaded)
		{
			return;
		}
	}
}

bool UFpvInputManager::GetRadioConfig(FpvRadioConfig& Out) const
{
	return InputHandle && fpv_input_get_radio_config(InputHandle, &Out);
}

void UFpvInputManager::SetRadioConfig(const FpvRadioConfig& Config)
{
	if (InputHandle)
	{
		fpv_input_set_radio_config(InputHandle, &Config);
	}
}

bool UFpvInputManager::SaveRadioConfig() const
{
	if (!InputHandle)
	{
		return false;
	}
	const FString Toml = FpvTakeCString(fpv_input_radio_config_to_toml(InputHandle));
	if (Toml.IsEmpty())
	{
		return false;
	}
	const FString Header = TEXT("# Saved by the in-game SETTINGS > RADIO tab. Same format as Config/radio.toml (channels and buttons count from 1).\n");
	const bool bSaved = FpvSaveText(Header + Toml, FpvSavedConfigPath(TEXT("radio.toml")));
	UE_LOG(LogTemp, Log, TEXT("FPV radio AUX config: %s %s"), bSaved ? TEXT("saved") : TEXT("FAILED to save"), *FpvSavedConfigPath(TEXT("radio.toml")));
	return bSaved;
}

void UFpvInputManager::ResetRadioConfig()
{
	FpvRadioConfig Defaults;
	if (fpv_radio_config_default(&Defaults))
	{
		SetRadioConfig(Defaults);
	}
}

bool UFpvInputManager::GetStickMap(FpvStickMap& Out) const
{
	return InputHandle && fpv_input_get_stick_map(InputHandle, &Out);
}

bool UFpvInputManager::MapGamepadSticks(float LeftX, float LeftY, float RightX, float RightY, float LeftTrigger, float RightTrigger, float Out[4]) const
{
	FpvInputState Mapped = {};
	if (!InputHandle || !fpv_input_map_gamepad(InputHandle, LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger, &Mapped))
	{
		return false;
	}
	Out[0] = Mapped.throttle;
	Out[1] = Mapped.roll;
	Out[2] = Mapped.pitch;
	Out[3] = Mapped.yaw;
	return true;
}

bool UFpvInputManager::GetGamepadConfig(FpvGamepadConfig& Out) const
{
	return InputHandle && fpv_input_get_gamepad_config(InputHandle, &Out);
}

void UFpvInputManager::SetGamepadConfig(const FpvGamepadConfig& Config)
{
	if (InputHandle)
	{
		fpv_input_set_gamepad_config(InputHandle, &Config);
	}
}

bool UFpvInputManager::SaveGamepadConfig() const
{
	if (!InputHandle)
	{
		return false;
	}
	const FString Toml = FpvTakeCString(fpv_input_gamepad_config_to_toml(InputHandle));
	if (Toml.IsEmpty())
	{
		return false;
	}
	const FString Header = TEXT("# Saved by the in-game SETTINGS > CONTROLS tab. Same format as Config/gamepad.toml.\n");
	return FpvSaveText(Header + Toml, FpvSavedConfigPath(TEXT("gamepad.toml")));
}

void UFpvInputManager::ResetGamepadConfig()
{
	if (!InputHandle)
	{
		return;
	}
	const FString Shipped = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("gamepad.toml"));
	FString Toml;
	if (FFileHelper::LoadFileToString(Toml, *Shipped))
	{
		fpv_input_load_gamepad_profile_toml(InputHandle, TCHAR_TO_UTF8(*Toml));
	}
	else
	{
		fpv_input_load_gamepad_profile_toml(InputHandle, "");
	}
}

void UFpvInputManager::RefreshRadioView()
{
	if (!InputHandle)
	{
		RadioView = FFpvRadioView();
		return;
	}
	FpvRadioSnapshot Snap = {};
	if (!fpv_input_radio_snapshot(InputHandle, &Snap))
	{
		return;
	}
	RadioView.bValid = true;
	RadioView.DeviceKind = static_cast<int32>(Snap.device_kind);
	RadioView.DeviceName = FpvTakeCString(fpv_input_active_device_name(InputHandle));
	RadioView.HidSummary = FpvTakeCString(fpv_input_hid_summary(InputHandle));
	RadioView.AxisCount = static_cast<int32>(Snap.axis_count);
	RadioView.AxisSeenMask = Snap.axis_seen_mask;
	for (int32 i = 0; i < 16; ++i)
	{
		RadioView.AxisUs[i] = Snap.axis_us[i];
	}
	RadioView.ButtonCount = static_cast<int32>(Snap.button_count);
	RadioView.ButtonsMask = Snap.buttons_mask;
	RadioView.ButtonsSeenMask = Snap.buttons_seen_mask;
	RadioView.ThrottleUs = Snap.throttle_us;
	RadioView.bArmSwitchOn = Snap.arm_switch_on;
	RadioView.ArmBlock = static_cast<int32>(Snap.arm_block);
	RadioView.bResetActive = Snap.reset_active;
	RadioView.bMapNextActive = Snap.map_next_active;
	RadioView.bMapPrevActive = Snap.map_prev_active;
	for (int32 i = 0; i < 4; ++i)
	{
		RadioView.Sticks[i] = Snap.sticks[i];
	}
}

void UFpvInputManager::AbsorbRadioEvents(uint32 Events)
{
	if (Events & 16u)
	{
		RadioArmCommand = 1;
	}
	if (Events & 32u)
	{
		RadioArmCommand = -1;
	}
	bPadResetRequest |= (Events & 2u) != 0;
	PadMapCycleRequest += ((Events & 4u) != 0 ? 1 : 0) - ((Events & 8u) != 0 ? 1 : 0);
}

int32 UFpvInputManager::ConsumeRadioArmCommand()
{
	const int32 Command = RadioArmCommand;
	RadioArmCommand = 0;
	return Command;
}

void UFpvInputManager::NotifyArmed(bool bArmed)
{
	if (InputHandle)
	{
		fpv_input_notify_armed(InputHandle, bArmed);
	}
}

FString UFpvInputManager::GetArmBlockText() const
{
	if (!RadioView.bValid || RadioView.DeviceKind != 1 || !RadioView.bArmSwitchOn)
	{
		return FString();
	}
	switch (RadioView.ArmBlock)
	{
	case 1: return TEXT("ARM BLOCKED: THROTTLE");
	case 2: return TEXT("ARM BLOCKED: FLIP ARM SWITCH OFF");
	default: return FString();
	}
}

FString UFpvInputManager::GetArmSwitchLabel() const
{
	FpvRadioConfig Config;
	if (!GetRadioConfig(Config))
	{
		return TEXT("OFF");
	}
	if (Config.arm.kind == 1)
	{
		return FString::Printf(TEXT("CH%u"), Config.arm.index);
	}
	if (Config.arm.kind == 2)
	{
		return FString::Printf(TEXT("BTN%u"), Config.arm.index);
	}
	return TEXT("OFF");
}

void UFpvInputManager::SetUiMode(bool bUi)
{
	bUiMode = bUi;
	if (InputHandle)
	{
		fpv_input_set_ui_mode(InputHandle, bUi);
	}
}

void UFpvInputManager::PollForUi()
{
	if (!InputHandle)
	{
		return;
	}
	FpvInputState State = {};
	if (fpv_input_update(InputHandle, &State))
	{
		fpv_input_take_events(InputHandle);
		RefreshRadioView();
	}
}

// ---- War Mode attack ------------------------------------------------------------------------

namespace
{
	const TCHAR* FpvControlsSection = TEXT("SentientFPV.Controls");
}

void UFpvInputManager::LoadAttackSwitch()
{
	ResetAttackSwitch();
	if (!GConfig)
	{
		return;
	}
	int32 Kind = static_cast<int32>(AttackSwitch.kind);
	int32 Index = static_cast<int32>(AttackSwitch.index);
	float MinUs = AttackSwitch.min_us;
	float MaxUs = AttackSwitch.max_us;
	GConfig->GetInt(FpvControlsSection, TEXT("AttackKind"), Kind, GGameUserSettingsIni);
	GConfig->GetInt(FpvControlsSection, TEXT("AttackIndex"), Index, GGameUserSettingsIni);
	GConfig->GetFloat(FpvControlsSection, TEXT("AttackMinUs"), MinUs, GGameUserSettingsIni);
	GConfig->GetFloat(FpvControlsSection, TEXT("AttackMaxUs"), MaxUs, GGameUserSettingsIni);
	AttackSwitch.kind = static_cast<uint32>(FMath::Clamp(Kind, 0, 2));
	AttackSwitch.index = static_cast<uint32>(FMath::Clamp(Index, 1, 32));
	AttackSwitch.min_us = FMath::Clamp(MinUs, 800.0f, 2200.0f);
	AttackSwitch.max_us = FMath::Clamp(MaxUs, AttackSwitch.min_us, 2200.0f);
}

void UFpvInputManager::SaveAttackSwitch() const
{
	if (!GConfig)
	{
		return;
	}
	GConfig->SetInt(FpvControlsSection, TEXT("AttackKind"), static_cast<int32>(AttackSwitch.kind), GGameUserSettingsIni);
	GConfig->SetInt(FpvControlsSection, TEXT("AttackIndex"), static_cast<int32>(AttackSwitch.index), GGameUserSettingsIni);
	GConfig->SetFloat(FpvControlsSection, TEXT("AttackMinUs"), AttackSwitch.min_us, GGameUserSettingsIni);
	GConfig->SetFloat(FpvControlsSection, TEXT("AttackMaxUs"), AttackSwitch.max_us, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}

void UFpvInputManager::ResetAttackSwitch()
{
	AttackSwitch.kind = 1u;
	AttackSwitch.index = 7u;
	AttackSwitch.min_us = 1700.0f;
	AttackSwitch.max_us = 2100.0f;
}

FString UFpvInputManager::GetAttackSwitchLabel() const
{
	if (AttackSwitch.kind == 1)
	{
		return FString::Printf(TEXT("CH%u"), AttackSwitch.index);
	}
	if (AttackSwitch.kind == 2)
	{
		return FString::Printf(TEXT("BTN%u"), AttackSwitch.index);
	}
	return TEXT("OFF");
}

bool UFpvInputManager::IsAuxSwitchActive(const FpvAuxSwitch& Sw) const
{
	if (!RadioView.bValid || RadioView.DeviceKind != 1 || Sw.index < 1)
	{
		return false;
	}
	const int32 Bit = static_cast<int32>(Sw.index) - 1;
	float Us = 0.0f;
	if (Sw.kind == 1)
	{
		if (Bit >= 16 || ((RadioView.AxisSeenMask >> Bit) & 1u) == 0)
		{
			return false; // never moved: don't treat a resting 1500 us as a switch position
		}
		Us = RadioView.AxisUs[Bit];
	}
	else if (Sw.kind == 2)
	{
		if (Bit >= 32)
		{
			return false;
		}
		Us = ((RadioView.ButtonsMask >> Bit) & 1u) ? 2000.0f : 1000.0f;
	}
	else
	{
		return false;
	}
	return Us >= Sw.min_us && Us <= Sw.max_us;
}

bool UFpvInputManager::IsAttackSwitchActive() const
{
	return IsAuxSwitchActive(AttackSwitch);
}

FString UFpvInputManager::GetAttackSource() const
{
	if (IsAttackSwitchActive())
	{
		return FString::Printf(TEXT("RADIO %s"), *GetAttackSwitchLabel());
	}
	const APlayerController* PC = GetOwnerPlayerController();
	if (!PC)
	{
		return FString();
	}
	if (PC->IsInputKeyDown(EKeys::F) || PC->IsInputKeyDown(EKeys::LeftMouseButton))
	{
		return TEXT("KEYBOARD");
	}
	if (PC->IsInputKeyDown(EKeys::Gamepad_RightShoulder) || PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Left))
	{
		return TEXT("GAMEPAD");
	}
	FpvGamepadConfig Pad;
	if (GetGamepadConfig(Pad) && Pad.throttle_mode != 1 && PC->GetInputAnalogKeyState(EKeys::Gamepad_RightTriggerAxis) > 0.5f)
	{
		return TEXT("GAMEPAD");
	}
	return FString();
}

bool UFpvInputManager::IsAttackHeld() const
{
	return !bUiMode && !GetAttackSource().IsEmpty();
}

// ---- War Mode detonator ---------------------------------------------------------------------

void UFpvInputManager::LoadDetonateSwitch()
{
	ResetDetonateSwitch();
	if (!GConfig)
	{
		return;
	}
	int32 Kind = static_cast<int32>(DetonateSwitch.kind);
	int32 Index = static_cast<int32>(DetonateSwitch.index);
	float MinUs = DetonateSwitch.min_us;
	float MaxUs = DetonateSwitch.max_us;
	GConfig->GetInt(FpvControlsSection, TEXT("DetonateKind"), Kind, GGameUserSettingsIni);
	GConfig->GetInt(FpvControlsSection, TEXT("DetonateIndex"), Index, GGameUserSettingsIni);
	GConfig->GetFloat(FpvControlsSection, TEXT("DetonateMinUs"), MinUs, GGameUserSettingsIni);
	GConfig->GetFloat(FpvControlsSection, TEXT("DetonateMaxUs"), MaxUs, GGameUserSettingsIni);
	DetonateSwitch.kind = static_cast<uint32>(FMath::Clamp(Kind, 0, 2));
	DetonateSwitch.index = static_cast<uint32>(FMath::Clamp(Index, 1, 32));
	DetonateSwitch.min_us = FMath::Clamp(MinUs, 800.0f, 2200.0f);
	DetonateSwitch.max_us = FMath::Clamp(MaxUs, DetonateSwitch.min_us, 2200.0f);
}

void UFpvInputManager::SaveDetonateSwitch() const
{
	if (!GConfig)
	{
		return;
	}
	GConfig->SetInt(FpvControlsSection, TEXT("DetonateKind"), static_cast<int32>(DetonateSwitch.kind), GGameUserSettingsIni);
	GConfig->SetInt(FpvControlsSection, TEXT("DetonateIndex"), static_cast<int32>(DetonateSwitch.index), GGameUserSettingsIni);
	GConfig->SetFloat(FpvControlsSection, TEXT("DetonateMinUs"), DetonateSwitch.min_us, GGameUserSettingsIni);
	GConfig->SetFloat(FpvControlsSection, TEXT("DetonateMaxUs"), DetonateSwitch.max_us, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}

void UFpvInputManager::ResetDetonateSwitch()
{
	// CH8: the first AUX channel after ARM (CH5), RESET (CH6) and ATTACK (CH7).
	DetonateSwitch.kind = 1u;
	DetonateSwitch.index = 8u;
	DetonateSwitch.min_us = 1700.0f;
	DetonateSwitch.max_us = 2100.0f;
}

FString UFpvInputManager::GetDetonateSwitchLabel() const
{
	if (DetonateSwitch.kind == 1)
	{
		return FString::Printf(TEXT("CH%u"), DetonateSwitch.index);
	}
	if (DetonateSwitch.kind == 2)
	{
		return FString::Printf(TEXT("BTN%u"), DetonateSwitch.index);
	}
	return TEXT("OFF");
}

FString UFpvInputManager::GetDetonateSource() const
{
	if (IsDetonateSwitchActive())
	{
		return FString::Printf(TEXT("RADIO %s"), *GetDetonateSwitchLabel());
	}
	const APlayerController* PC = GetOwnerPlayerController();
	if (!PC)
	{
		return FString();
	}
	if (PC->IsInputKeyDown(EKeys::G))
	{
		return TEXT("KEYBOARD");
	}
	if (PC->IsInputKeyDown(EKeys::Gamepad_LeftShoulder))
	{
		return TEXT("GAMEPAD");
	}
	return FString();
}

bool UFpvInputManager::IsDetonateHeld() const
{
	return !bUiMode && !GetDetonateSource().IsEmpty();
}
