#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FpvWarDirector.h"
#include "FpvWarBuilding.generated.h"

class UInstancedStaticMeshComponent;
class UPointLightComponent;
class UMaterialInstanceDynamic;

/** A walkable room on one floor (building-local cm). Clear = between wall faces, Walk = where people may stand. */
struct FFpvWarRoom
{
	FBox2D Clear = FBox2D(ForceInit);
	FBox2D Walk = FBox2D(ForceInit);
	int32 Floor = 0;
	bool bLobby = false;
};

/** An open interior doorway between two rooms on the same floor: centre P on the wall line, N = unit normal from A to B. */
struct FFpvWarDoor
{
	int32 A = 0;
	int32 B = 0;
	FVector2D P = FVector2D::ZeroVector;
	FVector2D N = FVector2D::ZeroVector;
	float Width = 240.0f;
};

enum class EFpvWarOpeningKind : uint8
{
	Entrance,
	Window,
	Skylight
};

/** An opening the drone can fly through from outside (empty, no collision), building-local. */
struct FFpvWarOpening
{
	EFpvWarOpeningKind Kind = EFpvWarOpeningKind::Entrance;
	int32 Floor = 0;
	/** Centre of the opening (on the wall line / roof plane). */
	FVector Center = FVector::ZeroVector;
	/** Outward normal (Z up for the skylight). */
	FVector Normal = FVector::ForwardVector;
	float Width = 300.0f;
	float Height = 300.0f;
};

/**
 * War Mode enterable building: 2-4 floors (3.8-4.2 m), dark concrete / brick / glass-framed exterior with real
 * collision, completely empty doorways (several 2.6-3.0 m x 3.0-3.2 m ground entrances with lit lintels and amber
 * beacons, upper-floor balcony / corridor-end window openings, a roof skylight), a lobby + corridor + rooms plan with
 * open interior doorways, an open atrium shaft with real floor cut-outs (and switch-back stairs) through every floor
 * so the quad can fly between levels, furniture against the walls, ceiling light strips and warm point lights.
 * Built at runtime from instanced engine cubes (one instanced component per material). People inside are director
 * agents walking room-to-room through door waypoints, always inside Walk rects (never through walls).
 */
UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvWarBuilding : public AActor
{
	GENERATED_BODY()

public:
	AFpvWarBuilding();

	/** SizeX/SizeY: footprint (cm), Floors 2-4, FloorHeight 380-420, Foundation: plinth depth below the ground floor. */
	void Build(const FFpvWarKit& Kit, int32 Seed, float SizeX, float SizeY, int32 Floors, float FloorHeight, float Foundation);

	int32 GetFloors() const { return NumFloors; }
	float GetFloorHeight() const { return FloorH; }
	FVector2D GetHalfSize() const { return Half; }
	float GetTotalHeight() const { return NumFloors * FloorH + 110.0f; }
	float GetRadius() const { return static_cast<float>(Half.Size()); }
	float FloorWorldZ(int32 Floor) const { return static_cast<float>(GetActorLocation().Z) + Floor * FloorH; }

	FVector LocalToWorld(const FVector2D& L, int32 Floor, float Up = 0.0f) const;
	FVector LocalToWorld3(const FVector& L) const;
	FVector2D WorldToLocal(const FVector& W) const;
	FVector DirToWorld(const FVector& L) const;
	/** World point inside the footprint (shrunk by Margin) between the ground floor and the roof. */
	bool IsInside(const FVector& W, float Margin = 0.0f) const;
	/** Floor index whose storey contains world Z (clamped). */
	int32 FloorOf(const FVector& W) const;
	/** Room whose Walk rect (expanded by Slack) contains L on Floor, or -1. */
	int32 RoomAt(const FVector2D& L, int32 Floor, float Slack = 0.0f) const;
	FVector2D RandomWalkPoint(int32 Room, FRandomStream& R) const;

	const TArray<FFpvWarRoom>& GetRooms() const { return Rooms; }
	const TArray<FFpvWarDoor>& GetDoors() const { return Doors; }
	const TArray<FFpvWarOpening>& GetOpenings() const { return Openings; }
	/** Open vertical shaft (building-local XY rect) that cuts through every floor and the roof. */
	const FBox2D& GetShaft() const { return Shaft; }
	/** Clear flight line down the shaft (beside the switch-back stairs). */
	FVector2D GetShaftFlightCenter() const { return FVector2D((Shaft.Min.X + 130.0f + Shaft.Max.X) * 0.5f, Shaft.GetCenter().Y); }
	int32 GetInstanceCount() const;
	int32 GetLightCount() const { return Lights.Num(); }
	const TCHAR* GetStyleName() const;

	/** Director bookkeeping: indoor civilians this building should hold. */
	int32 WantIndoor = 0;
	bool bHotspot = false;
	bool bAgentsHidden = false;

private:
	struct FGap
	{
		float C;
		float W;
		float Z0;
		float Z1;
	};

	UInstancedStaticMeshComponent* MakeIsm(UStaticMesh* Mesh, UMaterialInterface* Base, const FLinearColor& Color, bool bCollision, bool bGlow, float Intensity);
	void Box(UInstancedStaticMeshComponent* Ism, const FVector& Center, const FVector& Size, const FRotator& Rot = FRotator::ZeroRotator);
	/** Wall along X at Y (centre line) from X0 to X1 between Z0 and Z1 with gaps (C along X). */
	void WallX(UInstancedStaticMeshComponent* Ism, float Y, float X0, float X1, float Z0, float Z1, float Thick, TArray<FGap> Gaps);
	void WallY(UInstancedStaticMeshComponent* Ism, float X, float Y0, float Y1, float Z0, float Z1, float Thick, TArray<FGap> Gaps);
	void AddLight(const FVector& Local, float Lumens, float Radius, const FLinearColor& Color);
	void Furnish(int32 Room, FRandomStream& R, const TArray<FVector2D>& KeepClear, const TArray<float>& KeepRadius);
	void Clear();

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> Isms;

	UPROPERTY()
	TArray<TObjectPtr<UPointLightComponent>> Lights;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Mids;

	UInstancedStaticMeshComponent* Exterior = nullptr;
	UInstancedStaticMeshComponent* Interior = nullptr;
	UInstancedStaticMeshComponent* Slabs = nullptr;
	UInstancedStaticMeshComponent* Trim = nullptr;
	UInstancedStaticMeshComponent* GlassIsm = nullptr;
	UInstancedStaticMeshComponent* Wood = nullptr;
	UInstancedStaticMeshComponent* Fabric = nullptr;
	UInstancedStaticMeshComponent* Plant = nullptr;
	UInstancedStaticMeshComponent* GlowWarm = nullptr;
	UInstancedStaticMeshComponent* GlowBeacon = nullptr;

	TArray<FFpvWarRoom> Rooms;
	TArray<FFpvWarDoor> Doors;
	TArray<FFpvWarOpening> Openings;
	FBox2D Shaft = FBox2D(ForceInit);
	FVector2D Half = FVector2D(1200.0f, 1000.0f);
	int32 NumFloors = 3;
	float FloorH = 400.0f;
	int32 Style = 0;
	bool bGlowMaterial = false;
};
