#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "FpvDisplaySubsystem.generated.h"

class UGameViewportClient;
class UMaterialInstanceDynamic;
class APostProcessVolume;
class AStaticMeshActor;
class UMaterialInterface;
class UMeshComponent;
class USceneComponent;
class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class USkyLightComponent;
class UInstancedStaticMeshComponent;
class UStaticMesh;
class ASceneCapture2D;
class UTextureRenderTarget2D;
class UPrimitiveComponent;

/**
 * In-game display controls (game / PIE worlds only):
 *   F6  cycles the graphics preset Low / Medium / High / Epic (engine scalability + screen percentage),
 *       saved to GameUserSettings.ini and re-applied on every map load. Default: High.
 *   F7  cycles the engine stats overlay: off -> stat fps -> + stat unit -> + stat unitgraph -> off.
 *   F8  toggles the render style Realistic / Anime. Anime = post-process (/Game/Rendering/PP_FpvToon: coloured ink
 *       outlines, hue-shifted cel bands, glow) + world restyle: every mesh slot using one of the map masters is
 *       swapped to an anime master (/Game/Rendering/Anime: pastel procedural facades, roads with lane lines,
 *       saturated foliage / ground / water), a painted sky dome replaces the sky and clouds, and the sun moves to
 *       a warm afternoon. Everything is restored when switching back. Assets: Tools/build_anime.py.
 *       Style, outline strength, line width and shade bands are saved with the quality level and apply live.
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
	/** Global anime brightness (exposure multiplier, 0.5..2; 1 = default). Saved. */
	float GetAnimeBrightness() const { return AnimeBrightness; }
	void SetAnimeBrightness(float Value);
	/** Anime selected but /Game/Rendering/PP_FpvToon has not been generated (or failed to load). */
	bool IsToonMaterialMissing() const;
	/** Anime selected but the /Game/Rendering/Anime world materials have not been generated. */
	bool IsAnimeWorldMissing() const { return RenderStyle == 1 && bAnimeMastersMissing; }
	FString GetToonStatus() const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void ApplyQuality(int32 Level);

	// Realistic render upgrade (FpvRenderUpgrade.cpp): filmic tonemap, bloom, AO, soft shadows, volumetric fog, planar water reflections.
	void InitRenderUpgrade();
	void ApplyRenderUpgrade();
	void TickRenderUpgrade(float DeltaTime);
	void FindWater();
	void SetupPlanar();
	void BindPlanarToWater();
	void SetPlanarAmount(float Amount);
	void TickRenderShots(float DeltaTime);

	void LoadToonSettings();
	void SaveToonSettings() const;
	bool EnsureToonObjects();
	void ApplyToon();

	// Anime world restyle (FpvDisplayAnime.cpp)
	void ApplyAnimeWorld(bool bOn);
	UMaterialInterface* AnimeMaterialFor(UMaterialInterface* Original);
	UMaterialInterface* LoadAnimeMaster(int32 Index);
	void SetAnimeLighting(bool bOn);
	void SetAnimeSky(bool bOn);
	/** Hides tall foliage ISMs (the realistic, often bare, tree models) and shows stylized round-canopy trees with the
	 *  same instance transforms (built once per component, kept for re-toggling). Returns how many were swapped. */
	int32 SetAnimeTrees(bool bOn);
	bool IsAnimeTreeSource(const UInstancedStaticMeshComponent* Comp) const;
	/** Exposure / sky / haze for the current map type and AnimeBrightness (anime mode only). */
	void UpdateAnimeExposure();
	/** CustomStencil tag on natural terrain / rock so PP_FpvToon shades it softly (r.CustomDepth raised to 3). */
	void SetAnimeSoftStencil(bool bOn);

	int32 QualityLevel = 2;
	float SmoothedFrameSeconds = 1.0f / 60.0f;

	int32 RenderStyle = 0;
	float ToonOutline = 1.0f;
	float ToonLineWidth = 1.0f;
	int32 ToonBands = 2;
	FLinearColor ToonLineColor = FLinearColor(0.035f, 0.03f, 0.028f);   // dark warm grey, not black
	float AnimeBrightness = 1.0f;
	/** Current map restyled as a city (facade kits found) or as a natural landscape. */
	bool bAnimeCity = true;
	bool bAnimeStreetDetail = false;
	float AnimeBaseExposure = 0.0f;
	bool bToonLoadFailed = false;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ToonMaterial;

	UPROPERTY(Transient)
	TObjectPtr<APostProcessVolume> ToonVolume;

	bool bAnimeWorldOn = false;
	bool bAnimeMastersMissing = false;

	/** Original material -> anime replacement (null = leave as is). Keys also keep the originals alive. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInterface>> AnimeMaterials;

	/** Surface, Ground, Foliage, Water, Sky (null until loaded / when missing). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> AnimeMasters;

	UPROPERTY(Transient)
	TObjectPtr<AStaticMeshActor> AnimeSky;

	/** SM_FpvAnimeTree_<Round, Columnar, Conifer, Broad, Bush, Cherry> (null entries when missing). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> AnimeTreeMeshes;

	/** Every replacement tree component (tagged FpvAnimeTree), referenced here so they are never collected. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> AnimeTreeComponents;

	/** Original tree ISM -> its replacements (one per variant used), built once per map and kept for re-toggling. */
	TMap<TWeakObjectPtr<UInstancedStaticMeshComponent>, TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>>> AnimeTreeReps;

	struct FAnimeTreeSwap
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Original;
		TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> Replacements;
		bool bOriginalWasVisible = true;
	};
	TArray<FAnimeTreeSwap> AnimeTreeSwaps;

	struct FAnimeStencilSave
	{
		TWeakObjectPtr<UPrimitiveComponent> Component;
		bool bRenderCustomDepth = false;
		int32 StencilValue = 0;
	};
	TArray<FAnimeStencilSave> AnimeStencils;
	int32 SavedCustomDepthMode = -1;

	struct FAnimeSlotSwap
	{
		TWeakObjectPtr<UMeshComponent> Component;
		int32 Slot = 0;
		TWeakObjectPtr<UMaterialInterface> Original;
	};
	TArray<FAnimeSlotSwap> AnimeSwaps;

	struct FAnimeLightSave
	{
		bool bSaved = false;
		TWeakObjectPtr<UDirectionalLightComponent> Sun;
		FRotator SunRotation = FRotator::ZeroRotator;
		float SunIntensity = 0.0f;
		float SunTemperature = 6500.0f;
		bool bSunUseTemperature = false;
		float SunAngle = 0.5f;
		float SunVolumetric = 1.0f;
		TWeakObjectPtr<UExponentialHeightFogComponent> Fog;
		float FogDensity = 0.0f;
		float FogStart = 0.0f;
		float FogMaxOpacity = 1.0f;
		FLinearColor FogColor = FLinearColor::White;
		bool bVolumetricFog = false;
		TWeakObjectPtr<USkyLightComponent> SkyLight;
		float SkyLightIntensity = 1.0f;
		TArray<TWeakObjectPtr<USceneComponent>> HiddenClouds;
	};
	FAnimeLightSave AnimeLight;

	// Render upgrade state
	bool bRenderUpgradeInit = false;
	float RenderScanCountdown = 0.0f;
	TWeakObjectPtr<APostProcessVolume> RenderVolume;
	TWeakObjectPtr<UDirectionalLightComponent> SunLight;
	TWeakObjectPtr<UExponentialHeightFogComponent> HeightFog;
	bool bSavedSunAngle = false;
	float SavedSunAngle = 0.5f;
	float SavedSunContact = 0.0f;
	bool bSavedFog = false;
	bool bSavedVolumetricFog = false;
	float SavedFogExtinction = 1.0f;
	float SavedFogDistance = 6000.0f;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> WaterPrims;

	UPROPERTY(Transient)
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> WaterMids;

	UPROPERTY(Transient)
	TWeakObjectPtr<ASceneCapture2D> PlanarCapture;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> PlanarTarget;

	bool bPlanarBound = false;
		float PlanarWaterZ = 0.0f;

	// -FpvRenderShots verification capture
	struct FShot
	{
		FString Name;
		FVector Cam = FVector::ZeroVector;
		FVector Look = FVector::ZeroVector;
		float Fov = 85.0f;
	};
	TArray<FShot> Shots;
	int32 ShotState = 0;
	int32 ShotIndex = 0;
	int32 ShotFrames = 0;
	float ShotWait = 0.0f;
	double ShotMs = 0.0;
	FString ShotOutDir;
	TWeakObjectPtr<AActor> ShotCamera;
};
