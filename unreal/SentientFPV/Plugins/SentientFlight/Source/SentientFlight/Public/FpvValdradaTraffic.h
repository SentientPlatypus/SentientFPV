// Ambient Manhattan traffic and pedestrians (Valdrada). Data: Content/WarData/ValdradaTraffic_<Map>.txt
// (format: README_contract.txt). Meshes: /Game/Environment/Valdrada/{Vehicles,Peds}.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "FpvValdradaTraffic.generated.h"

class UBoxComponent;
class UInstancedStaticMeshComponent;
class UStaticMesh;

/**
 * Self-activating: does nothing unless the map has a ValdradaTraffic file. Vehicles follow lanes with IDM car
 * following and fixed-time signals; pedestrians walk sidewalks with 8-frame baked walk cycles. Both live in a bubble
 * around the camera and are recycled outside it. Only the vehicles nearest the camera get collision (box proxies),
 * so the quad can crash into them without any per-instance physics cost.
 *
 * Off under -nullrhi, -FpvWarSelfTest, -FpvBench, -FpvNoTraffic. War Mode has its own vehicles and civilians, so this
 * hides itself there unless -FpvTrafficInWar (then visible but non-colliding).
 * Tuning: -FpvTrafficCars=N -FpvTrafficPeds=N -FpvTrafficVehYaw=deg -FpvTrafficPedYaw=deg
 */
UCLASS()
class SENTIENTFLIGHT_API UFpvValdradaTrafficSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	static constexpr int32 PedFrames = 8;

	struct FPath
	{
		TArray<FVector> Pts;
		TArray<float> Cum;
		TArray<int32> Next;
		float Len = 0.0f;
		float Speed = 1100.0f;
		int32 Axis = -1;
	};

	struct FSpawnSample
	{
		int32 Path = 0;
		float S = 0.0f;
		FVector P = FVector::ZeroVector;
	};
	using FSpawnGrid = TMap<FIntPoint, TArray<FSpawnSample>>;

	struct FVehicleType
	{
		float HalfLen = 240.0f;
		/** Box proxy half size in the vehicle frame (x forward). */
		FVector HalfSize = FVector(240.0f, 100.0f, 75.0f);
		/** Mesh-space shift that puts the bounds centre over the origin and the wheels on z = 0. */
		FVector PivotFix = FVector::ZeroVector;
		float Scale = 1.0f;
		float Weight = 1.0f;
		float SpeedScale = 1.0f;
		/** 0 taxi, 1 bus, 2 police, 3 everything else. */
		int32 Group = 3;
		int32 Count = 0;
	};

	struct FCar
	{
		int32 Type = 0;
		int32 Slot = 0;
		int32 Lane = INDEX_NONE;
		int32 Prev = INDEX_NONE;
		int32 Next = INDEX_NONE;
		float S = 0.0f;
		float Speed = 0.0f;
		float CruiseScale = 1.0f;
		float Stuck = 0.0f;
		bool bActive = false;
		bool bTeleported = true;
		FTransform Xf;
	};

	struct FPed
	{
		int32 Body = 0;
		int32 Path = INDEX_NONE;
		float S = 0.0f;
		float Dir = 1.0f;
		float Speed = 130.0f;
		float Lateral = 0.0f;
		float Phase = 0.0f;
		float Yaw = 0.0f;
		/** > 0 while walking the straight link (crosswalk / corner) to the next sidewalk. */
		float LinkLeft = 0.0f;
		FVector Pos = FVector::ZeroVector;
		bool bActive = false;
		bool bTeleported = true;
		FTransform Xf;
	};

	bool LoadTraffic(const FString& File);
	void LoadMeshes();
	void BuildComponents();
	void BuildSpawnGrid(const TArray<FPath>& Paths, float Step, float EndMargin, FSpawnGrid& Out) const;
	const FSpawnSample* PickSample(const FSpawnGrid& Grid, float MinR, float MaxR, bool bInitial) const;
	static void Sample(const FPath& Path, float S, FVector& OutPos, FVector& OutDir);
	int32 RandomNext(const TArray<FPath>& Paths, int32 Path) const;

	bool SpawnCar(FCar& Car, bool bInitial);
	bool SpawnPed(FPed& Ped, bool bInitial);
	void TickCars(float Dt);
	void TickPeds(float Dt);
	void PoseCar(FCar& Car) const;
	void UpdateProxies();
	void SetProxiesEnabled(int32 From, bool bEnabled);

	UPROPERTY(Transient)
	TObjectPtr<AActor> Host;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> VehicleMeshes;

	/** PedFrames consecutive entries per body. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> PedMeshes;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> VehicleIsms;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> PedIsms;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UBoxComponent>> Proxies;

	TArray<FPath> Lanes;
	TArray<FPath> Walks;
	FSpawnGrid LaneGrid;
	FSpawnGrid WalkGrid;
	TArray<FVehicleType> Types;
	TArray<float> PedZ;
	TArray<float> PedScale;
	TArray<FCar> Cars;
	TArray<FPed> Peds;

	// Per-tick scratch, sized once so ticking does not allocate after warm-up.
	TArray<int32> Order;
	TArray<int32> LaneTail;
	TArray<TArray<FTransform>> CarXf;
	TArray<TArray<FTransform>> CarPrevXf;
	TArray<TArray<FTransform>> PedXf;
	TArray<TArray<FTransform>> PedPrevXf;
	TArray<TPair<float, int32>> Near;
	TArray<int32> ProxyType;
	TArray<bool> ProxyOn;

	FQuat VehicleYawFix = FQuat::Identity;
	FQuat PedYawFix = FQuat::Identity;
	FVector Focus = FVector::ZeroVector;
	FVector FocusDir = FVector::ForwardVector;
	double SignalTime = 0.0;
	double TickSeconds = 0.0;
	int32 TickCount = 0;
	bool bActive = false;
	bool bHidden = false;
	bool bAllowInWar = false;
};
