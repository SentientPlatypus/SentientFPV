#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "FpvDisplaySubsystem.generated.h"

class UGameViewportClient;
class UMaterialInstanceDynamic;
class APostProcessVolume;

/**
 * In-game display controls (game / PIE worlds only):
 *   F6  cycles the graphics preset Low / Medium / High / Epic (engine scalability + screen percentage),
 *       saved to GameUserSettings.ini and re-applied on every map load. Default: High.
 *   F7  cycles the engine stats overlay: off -> stat fps -> + stat unit -> + stat unitgraph -> off.
 *   F8  toggles the render style Realistic / Anime (cel shading + ink outlines, screen-space post-process,
 *       material /Game/Rendering/PP_FpvToon built by Tools/build_toon.py). Style, outline strength, line width
 *       and shade bands are saved with the quality level and apply live.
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

	/** Render style: 0 Realistic, 1 Anime (toon post-process). */
	int32 GetRenderStyle() const { return RenderStyle; }
	void SetRenderStyle(int32 Style);
	/** Ink outline strength 0..1. */
	float GetToonOutline() const { return ToonOutline; }
	void SetToonOutline(float Value);
	/** Outline width in pixels (distance scaled in the shader), 0.5..3. */
	float GetToonLineWidth() const { return ToonLineWidth; }
	void SetToonLineWidth(float Value);
	/** Flat light bands, 2..4. */
	int32 GetToonBands() const { return ToonBands; }
	void SetToonBands(int32 Value);
	/** Anime selected but /Game/Rendering/PP_FpvToon has not been generated (or failed to load). */
	bool IsToonMaterialMissing() const;
	FString GetToonStatus() const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void ApplyQuality(int32 Level);

	void LoadToonSettings();
	void SaveToonSettings() const;
	bool EnsureToonObjects();
	void ApplyToon();

	int32 QualityLevel = 2;
	float SmoothedFrameSeconds = 1.0f / 60.0f;

	int32 RenderStyle = 0;
	float ToonOutline = 1.0f;
	float ToonLineWidth = 1.0f;
	int32 ToonBands = 3;
	FLinearColor ToonLineColor = FLinearColor(0.015f, 0.012f, 0.03f);
	bool bToonLoadFailed = false;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ToonMaterial;

	UPROPERTY(Transient)
	TObjectPtr<APostProcessVolume> ToonVolume;
};
