#include "FpvInputManager.h"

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
}

void UFpvInputManager::BeginPlay()
{
	Super::BeginPlay();
	DetectRadio();
}

void UFpvInputManager::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	UpdateRawInput();

	if (bEnableKeyboardFallback)
	{
		UpdateKeyboardFallback();
	}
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
	LoadTaranisProfile();
	return true;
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
	float RawThrottle = ReadRawAxis(CurrentProfile.Throttle.AxisIndex);
	float RawRoll = ReadRawAxis(CurrentProfile.Roll.AxisIndex);
	float RawPitch = ReadRawAxis(CurrentProfile.Pitch.AxisIndex);
	float RawYaw = ReadRawAxis(CurrentProfile.Yaw.AxisIndex);

	ThrottleValue = CurrentProfile.Throttle.Apply(RawThrottle);
	ThrottleValue = (ThrottleValue + 1.0f) * 0.5f;

	RollValue = CurrentProfile.Roll.Apply(RawRoll);
	PitchValue = CurrentProfile.Pitch.Apply(RawPitch);
	YawValue = CurrentProfile.Yaw.Apply(RawYaw);

	bool bArmNow = ReadRawButton(CurrentProfile.ArmButton);
	bool bResetNow = ReadRawButton(CurrentProfile.ResetButton);

	bArmButtonPressed = bArmNow && !bArmButtonWasPressed;
	bResetButtonPressed = bResetNow && !bResetButtonWasPressed;

	bArmButtonWasPressed = bArmNow;
	bResetButtonWasPressed = bResetNow;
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

	if (PC->IsInputKeyDown(EKeys::A))
	{
		RollValue = -1.0f;
	}
	else if (PC->IsInputKeyDown(EKeys::D))
	{
		RollValue = 1.0f;
	}
	else
	{
		RollValue = 0.0f;
	}

	if (PC->IsInputKeyDown(EKeys::W))
	{
		PitchValue = 1.0f;
	}
	else if (PC->IsInputKeyDown(EKeys::S))
	{
		PitchValue = -1.0f;
	}
	else
	{
		PitchValue = 0.0f;
	}

	if (PC->IsInputKeyDown(EKeys::Q))
	{
		YawValue = -1.0f;
	}
	else if (PC->IsInputKeyDown(EKeys::E))
	{
		YawValue = 1.0f;
	}
	else
	{
		YawValue = 0.0f;
	}
}

float UFpvInputManager::ReadRawAxis(int32 AxisIndex) const
{
	return 0.0f;
}

bool UFpvInputManager::ReadRawButton(int32 ButtonIndex) const
{
	return false;
}
