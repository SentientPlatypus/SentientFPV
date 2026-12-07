#include "FpvInputManager.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
extern "C" {
#include "fpv_ffi.h"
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
	
	InputHandle = fpv_input_create();
	if (InputHandle)
	{
		fpv_input_load_taranis_profile(InputHandle);

		// Optional gamepad mapping: <Project>/Config/gamepad.toml (defaults are used if absent).
		FString GamepadToml;
		const FString GamepadTomlPath = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("gamepad.toml"));
		if (FFileHelper::LoadFileToString(GamepadToml, *GamepadTomlPath))
		{
			const bool bLoaded = fpv_input_load_gamepad_profile_toml(InputHandle, TCHAR_TO_UTF8(*GamepadToml));
			UE_LOG(LogTemp, Log, TEXT("Gamepad profile %s: %s"), bLoaded ? TEXT("loaded") : TEXT("INVALID, using defaults"), *GamepadTomlPath);
		}

		DetectRadio();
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

	const bool bRadio = InputHandle && fpv_input_has_controller(InputHandle);
	if (bRadio)
	{
		UpdateRawInput();
	}
	else
	{
		ActiveDeviceKind = 0;
	}

	const bool bUseKeyboard = bEnableKeyboardFallback && (!bRadio || KeyboardThrottle > 0.0f || AnyFlightKeyDown());
	if (bUseKeyboard)
	{
		UpdateKeyboardFallback();
	}
	bKeyboardActive = bUseKeyboard;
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
	
	bool bDetected = fpv_input_detect_controller(InputHandle);
	if (bDetected)
	{
		uint32 DeviceCount = 0;
		char* DeviceList = fpv_input_list_devices(InputHandle, &DeviceCount);
		
		if (DeviceList && DeviceCount > 0)
		{
			FString Devices(UTF8_TO_TCHAR(DeviceList));
			UE_LOG(LogTemp, Log, TEXT("Detected %d controller(s): %s"), DeviceCount, *Devices);
			fpv_free_string(DeviceList);
		}
	}
	
	return bDetected;
}

void UFpvInputManager::GetStickInputs(float& OutThrottle, float& OutRoll, float& OutPitch, float& OutYaw) const
{
	OutThrottle = ThrottleValue;
	OutRoll = RollValue;
	OutPitch = PitchValue;
	OutYaw = YawValue;
}

void UFpvInputManager::UpdateRawInput()
{
	if (!InputHandle)
	{
		return;
	}
	
	FpvInputState RustState;
	if (fpv_input_update(InputHandle, &RustState))
	{
		ThrottleValue = RustState.throttle;
		RollValue = RustState.roll;
		PitchValue = RustState.pitch;
		YawValue = RustState.yaw;

		ActiveDeviceKind = static_cast<int32>(fpv_input_device_kind(InputHandle));

		if (ActiveDeviceKind == 2)
		{
			// Gamepad: buttons arrive as latched press events (bit0 arm, bit1 reset, bit2 next map, bit3 prev map).
			const uint32 Events = fpv_input_take_events(InputHandle);
			bPadArmRequest |= (Events & 1u) != 0;
			bPadResetRequest |= (Events & 2u) != 0;
			PadMapCycleRequest += ((Events & 4u) != 0 ? 1 : 0) - ((Events & 8u) != 0 ? 1 : 0);
			bArmButtonPressed = false;
		}
		else
		{
			bool bArmNow = RustState.armed;

			bArmButtonPressed = bArmNow && !bArmButtonWasPressed;
			bArmButtonWasPressed = bArmNow;
		}
	}
}

void UFpvInputManager::UpdateKeyboardFallback()
{
	if (!GetWorld())
	{
		return;
	}

	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC)
	{
		return;
	}

	float DeltaTime = GetWorld()->GetDeltaSeconds();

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
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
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
