#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FpvWarDirector.h"
#include "FpvWarBuilding.generated.h"

class UInstancedStaticMeshComponent;
class UPointLightComponent;
class UMaterialInstanceDynamic;
class UTextRenderComponent;
class USoundBase;

/** Interior archetype of an enterable War Mode building (real OSM subtype where the map data has one). */
enum class EFpvWarBuildingType : uint8
{
	Shop,
	Cafe,
	Office,
	Apartment,
	Warehouse,
	Mall,
	Florist,
	Hardware,
	Market,
	Boutique
};

/** A walkable room on one floor (building-local cm). Clear = between wall faces, Walk = where people may stand. */
struct FFpvWarRoom
{
	FBox2D Clear = FBox2D(ForceInit);
	FBox2D Walk = FBox2D(ForceInit);
	int32 Floor = 0;
	bool bLobby = false;
};

/** An open interior doorway between two rooms on the same floor: centre P (on the wall line, or inside both walk rects
 *  when they overlap), N = unit normal from A to B. */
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

/** An opening in the shell, building-local. Entrances and the skylight are empty; windows hold a glass pane (blade-breakable). */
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
	bool bGlazed = false;
	bool bBroken = false;
};

/** Everything that defines one enterable building (real map building or a fallback lot on open ground). */
struct FFpvWarBuildingSpec
{
	EFpvWarBuildingType Type = EFpvWarBuildingType::Office;
	/** Footprint half size (outer wall faces), cm. */
	FVector2D Half = FVector2D(1200.0f, 1000.0f);
	/** Ground floor to roof top, cm. */
	float Height = 1200.0f;
	/** Plinth depth below the ground floor. */
	float Foundation = 150.0f;
	/** Sides with no neighbour (windows allowed): 1 = -Y (street / entrance side), 2 = +Y, 4 = -X, 8 = +X. */
	int32 OpenMask = 15;
	/** Per open side (S, N, W, E): windows only from this height up (a tree / low neighbour blocks the lower part of a tower side). */
	float SideMinZ[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	/** Entrance centres along the -Y facade (local X, cm); the first is the main one. Empty = automatic. */
	TArray<float> EntranceX;
	/** The real building's facade material (exterior walls look like the block they replace); null = dark styles. */
	UMaterialInterface* Facade = nullptr;
	/** Store palette: racking / fascia / endcaps (primary), accents / counters (secondary), trim. */
	FLinearColor Primary = FLinearColor(0.5f, 0.5f, 0.5f);
	FLinearColor Secondary = FLinearColor(0.9f, 0.9f, 0.9f);
	FLinearColor Accent = FLinearColor(0.2f, 0.2f, 0.2f);
	FString Theme;
	/** Real OSM name (spaces), empty when there is none. */
	FString Name;
	FString OsmTag;
	int32 Seed = 1;
	bool bReal = false;
	/** Real OSM indoor=room|corridor|area outlines (local cm rects) and their level; used instead of procedural partitions there. */
	TArray<FBox2D> RealRooms;
	TArray<int32> RealRoomLevel;
	/** EntranceX came from real OSM entrance nodes. */
	bool bRealEntrances = false;
	/** Window grid of the painted (anime) facade of the map block this building replaces: real breakable windows go
	 * exactly where the painted ones were (same storey height, bay pitch, world-aligned phase, window size). */
	bool bWinGrid = false;
	bool bWinCurtain = false;          // glass tower curtain wall: full-height panes between mullions
	float WinFloorH = 350.0f;
	float WinBay = 350.0f;
	float WinHalfW = 100.0f;
	float WinHalfH = 95.0f;
	float WinGround = 0.0f;            // painted shop band (one storey) above the map box bottom; 0 = none
	float WinZ0 = 0.0f;                // local z of the map box bottom (painted grid origin) relative to the ground floor
	FLinearColor WallColor = FLinearColor(0, 0, 0, 0);   // painted wall colour (alpha 0 = archetype style)
};

/**
 * War Mode enterable building, generated at runtime from instanced engine cubes / cylinders (one instanced component per
 * material) in the exact footprint of a real map building (or a fallback lot): exterior shell in the original facade
 * material with open street entrances, storefront / lobby / loading-bay frontage with a lit name sign, glazed windows
 * whose panes shatter when the drone hits them with the blades out, a continuous open stair / elevator shaft (or the
 * mall atrium) from the lobby to the roof skylight with an open landing on every floor, and an interior built by
 * archetype (mall, florist, hardware, supermarket, boutique, shop, cafe, office, apartments, warehouse) in the store's
 * palette. Tall towers furnish / light / populate only the lobby, the first floors, the top floors and a few in
 * between; every other storey gets slabs, walls, glass and the shaft landing. People inside are director agents
 * walking room-to-room through door waypoints, always inside furniture-free Walk rects.
 */
/** One staged step of a streamed twin: register a component, or give a registered one its collision back. */
/** One storey of a tall streamed tower whose structure waits to be added to the components. */
struct FFpvDeferredFloor
{
	int32 Floor = 0;
	FBox Box = FBox(ForceInit);
	TMap<UInstancedStaticMeshComponent*, TArray<FTransform>> Parts;
};

struct FFpvStageItem
{
	TWeakObjectPtr<UInstancedStaticMeshComponent> C;
	ECollisionEnabled::Type Col = ECollisionEnabled::NoCollision;
	bool bRegister = false;
	FBox Box = FBox(ForceInit);
};

UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvWarBuilding : public AActor
{
	GENERATED_BODY()

public:
	AFpvWarBuilding();

	virtual void Tick(float DeltaSeconds) override;

	/** Fallback lot on open ground: random archetype, SizeX/SizeY footprint (cm), Floors 2-4. */
	void Build(const FFpvWarKit& Kit, int32 Seed, float SizeX, float SizeY, int32 Floors, float FloorHeight, float Foundation);
	void BuildSpec(const FFpvWarKit& Kit, const FFpvWarBuildingSpec& Spec);

	int32 GetFloors() const { return NumFloors; }
	float GetFloorHeight() const { return FloorH; }
	FVector2D GetHalfSize() const { return Half; }
	float GetTotalHeight() const { return NumFloors * FloorH + 110.0f; }
	float GetRadius() const { return static_cast<float>(Half.Size()); }
	float FloorWorldZ(int32 Floor) const { return static_cast<float>(GetActorLocation().Z) + Floor * FloorH; }
	EFpvWarBuildingType GetType() const { return Spec.Type; }
	const FFpvWarBuildingSpec& GetSpec() const { return Spec; }
	static const TCHAR* TypeName(EFpvWarBuildingType Type);
	/** HUD label: "MALL", "FLORIST", ... */
	static const TCHAR* TypeLabel(EFpvWarBuildingType Type);
	static bool ParseType(const FString& S, EFpvWarBuildingType& Out);
	/** Clear width of the main street entrance by archetype (cm). */
	static float EntranceWidth(EFpvWarBuildingType Type);
	/** Floors that are furnished / lit / populated (all of them on low buildings). */
	bool IsDetailFloor(int32 Floor) const { return DetailFloors.Contains(Floor); }
	int32 GetDetailFloorCount() const { return DetailFloors.Num(); }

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
	/** Open vertical shaft / atrium (building-local XY rect) that cuts through every floor and the roof. */
	const FBox2D& GetShaft() const { return Shaft; }
	/** Clear flight line down the shaft (beside the stairs / escalators). */
	FVector2D GetShaftFlightCenter() const { return ShaftFlight; }
	/** Local flight path from outside the main entrance through the lobby, up the shaft to the top floor landing. */
	const TArray<FVector>& GetLobbyToTopPath() const { return LobbyPath; }
	/** Landing point on a floor (local XY) from which the shaft is entered over the railing. */
	FVector2D GetLandingPoint() const { return Landing; }
	int32 GetInstanceCount() const;
	int32 GetLightCount() const { return Lights.Num(); }
	int32 GetGlassCount() const;
	int32 GetBrokenCount() const { return BrokenPanes; }
	const TCHAR* GetStyleName() const { return TypeName(Spec.Type); }

	/** Blade strike on a pane: if Hit is one of a building's glass panes, shatter it (pane gone, shards, sound) and return true. */
	static bool TryShatter(const FHitResult& Hit, const FVector& Velocity);
	/** Blade out: a hit on the frame / wall edge of a window bay (or a doorway) counts as that opening, shattering
	 *  its pane if it still has one. True when the hit was inside an opening's bay (+Slack). */
	static bool BladeWindowAssist(const FHitResult& Hit, const FVector& Velocity, float Slack, bool& bOutShattered);
	static bool IsGlassHit(const FHitResult& Hit);
	/** Put every broken pane back (new contract). */
	void RepairGlass();

	/** Time the last BuildSpec spent adding its batched instances (component / physics registration), ms. */
	static double LastFlushMs;
	/** Register every component inside BuildSpec (selftests / screenshot tours); otherwise furniture registers over the
	 *  next frames within a shared per-frame budget. */
	static bool bSyncRegister;
	/** Register the furniture still waiting (true = none left). BudgetMs <= 0: all now. */
	bool RegisterDeferred(double BudgetMs);
	void FinishDeferred();
	/** Run every staged step whose bounds are within Radius of P now (the quad is about to reach it). */
	int32 FinishNear(const FVector& P, float Radius);
	bool HasDeferred() const { return Staged.Num() > 0 || DeferredFloors.Num() > 0; }
	void CancelStaging() { Staged.Reset(); DeferredFloors.Reset(); }
	/** Tall streamed towers: storeys whose structure is generated but not yet added (see DeferredFloors). */
	int32 GetDeferredFloorCount() const { return DeferredFloors.Num(); }
	/** Where staged steps are prioritised from (the quad), set by the director each tick. */
	static FVector StageFocus;
	/** No budgeted staging this frame (a twin was just swapped in / out). */
	static void MarkFrameBusy();
	/** Tag of the hidden collision-only chunk components of a staged twin. */
	static const FName ColChunkTag;
	/** Instances before / after the exact box merge of the last build. */
	int32 MergedFrom = 0;
	int32 MergedTo = 0;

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

	struct FShard
	{
		FVector P = FVector::ZeroVector;
		FVector V = FVector::ZeroVector;
		FRotator R = FRotator::ZeroRotator;
		FRotator Spin = FRotator::ZeroRotator;
		FVector Size = FVector(10.0f);
		float Life = 1.0f;
	};

	UInstancedStaticMeshComponent* MakeIsm(UStaticMesh* Mesh, UMaterialInterface* Base, const FLinearColor& Color, bool bCollision, bool bGlow, float Intensity);
	UInstancedStaticMeshComponent* MakeIsmRaw(UStaticMesh* Mesh, UMaterialInterface* Mat, bool bCollision);
	void Box(UInstancedStaticMeshComponent* Ism, const FVector& Center, const FVector& Size, const FRotator& Rot = FRotator::ZeroRotator);
	void Cyl(UInstancedStaticMeshComponent* Ism, const FVector& Center, float Radius, float Height, const FRotator& Rot = FRotator::ZeroRotator);
	/** Wall along X at Y (centre line) from X0 to X1 between Z0 and Z1 with gaps (C along X). */
	void WallX(UInstancedStaticMeshComponent* Ism, float Y, float X0, float X1, float Z0, float Z1, float Thick, TArray<FGap> Gaps);
	void WallY(UInstancedStaticMeshComponent* Ism, float X, float Y0, float Y1, float Z0, float Z1, float Thick, TArray<FGap> Gaps);
	void AddLight(const FVector& Local, float Lumens, float Radius, const FLinearColor& Color);
	void AddSign(const FString& Text, const FVector& Local, float Yaw, float WorldSize, const FLinearColor& Color);
	void Clear();

	// Layout helpers (one floor at a time).
	int32 AddRoom(const FBox2D& Walk, int32 Floor, bool bLobby);
	void AddDoor(int32 A, int32 B, const FVector2D& P, const FVector2D& N, float W);
	void Keep(const FBox2D& B) { FloorKeep.Add(B); }
	bool Free(const FBox2D& B) const;
	/** Furniture: an axis-aligned item (local footprint W x D, rotated 0 / 90), only where nothing else is. */
	bool Place(UInstancedStaticMeshComponent* Ism, const FVector2D& C, float W, float D, float H, float Z0, bool bTurn = false, bool bLow = false);
	void Occupy(const FVector2D& C, float W, float D, bool bTurn) { FloorOcc.Add(FBox2D(C - (bTurn ? FVector2D(D, W) : FVector2D(W, D)) * 0.5f, C + (bTurn ? FVector2D(D, W) : FVector2D(W, D)) * 0.5f)); }
	void ConnectOverlaps(int32 Floor, int32 FirstRoom);
	FBox2D Interior() const;
	FBox2D CoreKeep() const { return Shaft.ExpandBy(RingW); }

	// Floor generators.
	void FloorRetail(int32 F, FRandomStream& R, EFpvWarBuildingType Kind);
	void FloorCafe(int32 F, FRandomStream& R);
	void FloorOffice(int32 F, FRandomStream& R);
	void FloorApartment(int32 F, FRandomStream& R);
	void FloorWarehouse(int32 F, FRandomStream& R);
	void FloorMall(int32 F, FRandomStream& R);
	void FloorLobby(int32 F, FRandomStream& R, bool bOffice);
	void CommonWalks(int32 F);
	void CeilingLights(int32 F, const FLinearColor& Color, float Lumens, bool bPanels);
	void Frontage();

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> Isms;

	UPROPERTY()
	TArray<TObjectPtr<UPointLightComponent>> Lights;

	UPROPERTY()
	TArray<TObjectPtr<UTextRenderComponent>> Signs;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Mids;

	UPROPERTY()
	TArray<TObjectPtr<USoundBase>> RecentSounds;

	FFpvWarKit KitCopy;
	FFpvWarBuildingSpec Spec;

	UInstancedStaticMeshComponent* Exterior = nullptr;
	UInstancedStaticMeshComponent* Walls = nullptr;
	UInstancedStaticMeshComponent* Slabs = nullptr;
	UInstancedStaticMeshComponent* GroundSlab = nullptr;
	UInstancedStaticMeshComponent* Trim = nullptr;
	UInstancedStaticMeshComponent* GlassIsm = nullptr;
	UInstancedStaticMeshComponent* GlassPanes = nullptr;
	UInstancedStaticMeshComponent* GlassWall = nullptr;
	UInstancedStaticMeshComponent* Wood = nullptr;
	UInstancedStaticMeshComponent* Fabric = nullptr;
	UInstancedStaticMeshComponent* Plant = nullptr;
	UInstancedStaticMeshComponent* Metal = nullptr;
	UInstancedStaticMeshComponent* Dark = nullptr;
	UInstancedStaticMeshComponent* White = nullptr;
	UInstancedStaticMeshComponent* Prim = nullptr;
	UInstancedStaticMeshComponent* Sec = nullptr;
	UInstancedStaticMeshComponent* Acc = nullptr;
	UInstancedStaticMeshComponent* Prod[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
	UInstancedStaticMeshComponent* Cans = nullptr;
	UInstancedStaticMeshComponent* GlowWarm = nullptr;
	UInstancedStaticMeshComponent* GlowCool = nullptr;
	UInstancedStaticMeshComponent* GlowBeacon = nullptr;
	UInstancedStaticMeshComponent* GlowSign = nullptr;
	UInstancedStaticMeshComponent* GlowScreen = nullptr;
	UInstancedStaticMeshComponent* Shards = nullptr;
	UInstancedStaticMeshComponent* Bloom[4] = { nullptr, nullptr, nullptr, nullptr };
	UInstancedStaticMeshComponent* Fascia[4] = { nullptr, nullptr, nullptr, nullptr };
	UInstancedStaticMeshComponent* Drum[2] = { nullptr, nullptr };

	TArray<FFpvWarRoom> Rooms;
	TArray<FFpvWarDoor> Doors;
	TArray<FFpvWarOpening> Openings;
	/** Opening index of each pane instance in GlassPanes (kept in step with the instance array). */
	TArray<int32> PaneOpening;
	/** While BuildSpec runs: instances queued per component, added in one batch at the end. */
	TMap<UInstancedStaticMeshComponent*, TArray<FTransform>> Pending;
	TArray<FFpvStageItem> Staged;
	/** Tall towers (streamed): non-detail storeys far from the quad, added later nearest first (budgeted in
	 *  RegisterDeferred, immediately by FinishNear / FinishDeferred). Instances are generated in the same order as a
	 *  full build, so the result is identical once every storey is in. */
	TArray<FFpvDeferredFloor> DeferredFloors;
	/** While generating a deferred storey: its Parts instead of Pending. */
	TMap<UInstancedStaticMeshComponent*, TArray<FTransform>>* FloorSink = nullptr;
	/** Shell components whose collision moved into hidden chunks (streamed twins). */
	TSet<UInstancedStaticMeshComponent*> FloorColSource;
	void QueueInstance(UInstancedStaticMeshComponent* Ism, const FTransform& T);
	void AddDeferredFloor(int32 Index);
	int32 PickDeferredFloor(const FVector& P, double* OutDistSq = nullptr) const;
	int32 SinkFloorIdx = INDEX_NONE;
	TSet<UInstancedStaticMeshComponent*> ShellChunks;
	void RunStage(const FFpvStageItem& It);
	static double FrameRegisterMs;
	static uint64 FrameRegisterFrame;
	bool bBatching = false;
	TArray<FTransform> BrokenPaneXf;
	TArray<int32> BrokenPaneOpening;
	TArray<FShard> ShardBits;
	TSet<int32> DetailFloors;
	TArray<FBox2D> FloorKeep;
	TArray<FBox2D> FloorOcc;
	/** Window clear zones of the current floor (no tall furniture against glazing). */
	TArray<FBox2D> FloorWin;
	int32 FloorRoomStart = 0;
	TArray<FVector> LobbyPath;
	FBox2D Shaft = FBox2D(ForceInit);
	FVector2D ShaftFlight = FVector2D::ZeroVector;
	FVector2D Landing = FVector2D::ZeroVector;
	FVector2D Half = FVector2D(1200.0f, 1000.0f);
	int32 NumFloors = 3;
	float FloorH = 400.0f;
	float WallT = 28.0f;
	float RingW = 230.0f;
	float EntrH = 300.0f;
	int32 BrokenPanes = 0;
	int32 LightBudget = 40;
	float ShardAge = 10.0f;
	bool bGlowMaterial = false;
	bool bAtrium = false;
};
