#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "FpvDronePawn.h"
#include "FpvHUD.generated.h"

UCLASS()
class SENTIENTFLIGHT_API AFpvHUD : public AHUD
{
	GENERATED_BODY()

public:
	AFpvHUD();

	virtual void DrawHUD() override;

protected:
	void DrawOSD();
	void DrawCrosshair();
	void DrawArmedIndicator(bool bArmed);
	void DrawThrottleBar(float ThrottlePercent);
	void DrawVelocity(float SpeedCms);
	void DrawMotorOutputs(float M1, float M2, float M3, float M4);

private:
	UPROPERTY()
	AFpvDronePawn* CachedDrone = nullptr;

	UPROPERTY(EditDefaultsOnly, Category = "HUD")
	UFont* HUDFont = nullptr;
};
