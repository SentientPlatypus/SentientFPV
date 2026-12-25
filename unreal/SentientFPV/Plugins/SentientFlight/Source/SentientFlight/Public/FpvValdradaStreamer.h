// Runtime streaming of all five boroughs from Valdrada's binary tiles, around the baked Midtown core.
// Near ring: 512 m tiles (real footprints, heights, colours, roofs, roads, walks, parks, trees, collision).
// Far field: the 2048 m macro tiles (every building as a box), cut into 512 m chunks that hide under near tiles.
// Landmarks: Content/WarData/ValdradaLandmarks, always resident, so the spires show from anywhere.
// Files are fetched on demand and cached in Saved/Valdrada/cache. -FpvNoStream turns it off.
#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Subsystems/WorldSubsystem.h"
#include "FpvValdradaStreamer.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UProceduralMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture2D;
class FJsonObject;

/** A slice of one tile's relief boxes still to upload. */
struct FFpvVdBoxes
{
	FIntPoint Tile;
	uint32 Box = 0;
	int32 Start = 0;
};

namespace FpvVd
{
	struct FBuilt;
	struct FTree;
	struct FChunkMesh;
	struct FLandmarks;

	/** A street segment (map cm) of a streamed tile, for the HUD's street readout. */
	struct FStreet
	{
		FString Name;
		FVector2D A, B;
	};
}

USTRUCT()
struct FFpvVdChunk
{
	GENERATED_BODY()

	UPROPERTY() TArray<TObjectPtr<USceneComponent>> Parts;
	UPROPERTY() TArray<TObjectPtr<USceneComponent>> Fine;   // sills, lintels, dentils: near tiles only
	bool bFine = false;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> Collision;
};

UCLASS()
class SENTIENTFLIGHT_API UFpvValdradaStreamer : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** True while tiles the current view wants are still downloading or building (screenshot tool). */
	bool IsBusy() const { return bActive && bBusy; }

	/** Streets of tiles parsed so far; the HUD appends from its own cursor. */
	const TArray<FpvVd::FStreet>& GetStreets() const { return Streets; }

private:
	struct FItem
	{
		enum class EState : uint8 { Idle, Fetching, Building, Ready, Missing };
		EState State = EState::Idle;
		TFuture<TSharedPtr<FpvVd::FBuilt>> Future;
		TSharedPtr<FpvVd::FBuilt> Built;   // kept while ready: collision is made from it on approach
		float Retry = 0.0f;
	};

	bool LoadManifest();
	void Fetch(const FString& Url, const FString& File, TFunction<void()> Done);
	bool Ensure(const FString& RelUrl, const FString& File);
	void Request(FIntPoint Key, bool bMacro);
	void Commit(FIntPoint Key, bool bMacro);
	void Drop(FIntPoint Key);
	void SetCollision(FIntPoint Key, bool bOn);
	UStaticMesh* BoxMesh(uint32 Box);
	USceneComponent* AddBoxes(uint32 Box, const TArray<FTransform>& At);
	void QueueBoxes(FIntPoint Key, uint32 Box, int32 Num);
	void SetFine(FIntPoint Key, bool bOn);
	void UploadBoxes(int32 Budget);
	void RefreshFarVisibility(FIntPoint Tile);
	UMaterialInterface* Material(int32 Id);
	UStaticMeshComponent* AddMesh(const TArray<TSharedPtr<struct FMeshDescription>>& Lods, const TArray<int32>& Mats, bool bFar);
	void AddWaterAndBridges();
	void HideBakedSkyline();
	void AddCentralPark();
	void DressBakedCore();
	void PlantPark(FIntPoint Key, TArray<FpvVd::FTree>& Trees, TArray<FVector>& ColP, TArray<int32>& ColI) const;
	void AddTrees(const TArray<FpvVd::FTree>& Planted, FFpvVdChunk& Chunk);
	UProceduralMeshComponent* AddCollision(const TArray<FVector>& P, const TArray<int32>& I);
	void TickFlyTest(float DeltaTime);
	void StartLandmarks();
	void TickLandmarks();
	void TickLandmarkCollision(const FVector& Camera);
	bool LandmarksBusy() const;

	bool bStream = true;
	TSharedPtr<FJsonObject> LandmarkIndex;
	TFuture<TSharedPtr<FpvVd::FLandmarks>> LandmarkFuture;
	TSharedPtr<FpvVd::FLandmarks> Landmarks;
	int32 LandmarkNext = 0;
	TMap<FIntPoint, TSet<int32>> LandmarkSkip;   // records a landmark replaces
	TMap<FIntPoint, TSet<int32>> LandmarkKeep;   // records it decorates: keep their compiled massing
	TArray<TArray<FVector2D>> LandmarkRings;     // replaced lots, map metres
	UPROPERTY() TArray<TObjectPtr<UTexture2D>> LandmarkTextures;
	UPROPERTY() TArray<TObjectPtr<UProceduralMeshComponent>> LandmarkCollision;

	bool bActive = false;
	bool bBusy = true;
	bool bBakedHidden = false;
	bool bManifestRequested = false;
	float NearRadius = 1100.0f;   // metres
	float FarRadius = 9000.0f;
	float Scan = 0.0f;
	int32 InFlight = 0;

	TMap<FIntPoint, TArray<FVector4f>> ParkTrees;   // map x, map y (m), height
	TMap<FIntPoint, FString> TileFiles;
	TMap<FIntPoint, FString> MacroFiles;
	TMap<FIntPoint, FItem> Tiles;
	TMap<FIntPoint, FItem> Macros;
	TSet<FString> Fetching;
	TMap<FString, float> Failed;
	TArray<TSharedPtr<FpvVd::FChunkMesh>> NearQueue;
	TArray<TSharedPtr<FpvVd::FChunkMesh>> FarQueue;
	TArray<FFpvVdBoxes> BoxQueue;
	TArray<FpvVd::FStreet> Streets;

	UPROPERTY() TObjectPtr<AActor> Host;
	UPROPERTY() TArray<FFpvVdChunk> CoreDressing;
	UPROPERTY() TMap<FIntPoint, FFpvVdChunk> NearChunks;
	UPROPERTY() TMap<FIntPoint, TObjectPtr<UStaticMeshComponent>> FarChunks;
	UPROPERTY() TMap<int32, TObjectPtr<UMaterialInterface>> Materials;
	UPROPERTY() TArray<TObjectPtr<UStaticMesh>> TreeMeshes;
	UPROPERTY() TMap<uint32, TObjectPtr<UStaticMesh>> BoxMeshes;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Water;

	// -FpvStreamFly="x0 y0 x1 y1 alt speed": fly a straight line, log frame times, exit.
	TArray<float> Fly;
	TArray<float> FlyFrames;
	float FlyTime = 0.0f;
	UPROPERTY() TObjectPtr<AActor> FlyCamera;
};
