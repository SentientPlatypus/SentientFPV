#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "FpvDisplaySubsystem.generated.h"

class UGameViewportClient;

/**
 * In-game display controls (game / PIE worlds only):
 *   F6  cycles the graphics preset Low / Medium / High / Epic (engine scalability + screen percentage),
 *       saved to GameUserSettings.ini and re-applied on every map load. Default: High.
 *   F7  cycles the engine stats overlay: off -> stat fps -> + stat unit -> + stat unitgraph -> off.
 * F1-F5 are taken by the engine's debug view modes in PIE (F1 = wireframe), hence F6/F7.
 */
UCLASS()
class SENTIENTFLIGHT_API UFpvDisplaySubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** 0 Low, 1 Medium, 2 High, 3 Epic. */
	int32 GetQualityLevel() const { return QualityLevel; }

	/** HUD line: preset, measured frame rate / frame time, and the keys. */
	FString GetStatusLine() const;

	void SetQualityLevel(int32 Level);
	void CycleStats();

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void ApplyQuality(int32 Level);

	int32 QualityLevel = 2;
	float SmoothedFrameSeconds = 1.0f / 60.0f;
};
