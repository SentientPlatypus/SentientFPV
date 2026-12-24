#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "FpvDronePawn.h"
#include "FpvNycLocation.h"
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
	/** Bottom-right street / neighbourhood card on maps with street data. */
	void DrawNycLocation(bool bWar);

	// Run Mode
	void DrawRun(const class AFpvRunDirector* Run);
	void DrawRunMarkers(const class AFpvRunDirector* Run, float S);
	void DrawRunOver(const class AFpvRunDirector* Run, float S);
	/** Text with a drop shadow; centered on X when bCenter. */
	void DrawRunText(const FString& Text, float X, float Y, float Scale, const FLinearColor& Color, bool bCenter = true);
	void DrawRunLine(const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Thickness);

	// War Mode
	void DrawWar(const class AFpvWarDirector* War);
	void DrawWarMarkers(const class AFpvWarDirector* War, float S);
	void DrawWarCrosshair(const class AFpvWarDirector* War, float S);
	void DrawWarPip(float S);
	void DrawWarOver(const class AFpvWarDirector* War, float S);
	/** Screen-edge double chevron toward a world point that is off screen / behind. */
	void DrawEdgeArrow(const FVector& Local, const FLinearColor& Color, float S, const FString& Label);

private:
	UPROPERTY()
	AFpvDronePawn* CachedDrone = nullptr;

	UPROPERTY(EditDefaultsOnly, Category = "HUD")
	UFont* HUDFont = nullptr;

	FFpvNycLocation NycLocation;
	bool bNycLoadTried = false;
};
