#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FpvWarRoads.h"
#include "FpvWarDirector.generated.h"

class AFpvDronePawn;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class USoundBase;
class UInstancedStaticMeshComponent;
class AFpvWarBuilding;
class USkeletalMesh;
class USkeletalMeshComponent;
class UAnimSequence;

/** What a War Mode agent is: a person, a car or a van (targets and civilians alike). */
enum class EFpvWarKind : uint8
{
	Person,
	Car,
	Van
};

/** War Mode lifecycle: Ready (before take-off), Hunting (timer running), Strike (kill freeze, then re-launch), Over. */
enum class EFpvWarState : uint8
{
	Ready,
	Hunting,
	Strike,
	Over
};

/** Why a contract ended. */
enum class EFpvWarEnd : uint8
{
	None,
	Collateral,
	NoBlade,
	Crashed,
	TimeExpired,
	/** Detonated with no target in the blast (and no civilian killed). */
	Detonated
};

/** Result of the drone (body sphere or deployed blade) touching an agent. */
enum class EFpvWarContact : uint8
{
	None,
	Kill,
	NoBlade,
	Collateral,
	/** Hit a vehicle target (or the target's own car): blades do nothing to cars, the quad crashes. */
	Bounce,
	/** Blade touched the target below the minimum cutting speed. */
	TooSlow
};

/** Crowd density: Varying rolls / escalates per contract, the rest are fixed tiers. */
enum class EFpvWarCrowd : uint8
{
	Varying,
	Light,
	Moderate,
	Heavy,
	Packed
};

/** Look of an impact effect. */
enum class EFpvWarFxStyle : uint8
{
	Explosion,
	Collateral,
	Thud,
	/** Blade cut: small dark-red burst + a few sparks. */
	Cut,
	/** Car window breaking: pale shards. */
	Glass
};

/** One anime-style pedestrian model (/Game/WarData/NPCs/<Name>, imported by Tools/import_anime_npcs.py). */
struct FFpvWarNpcModel
{
	FName Name;
	USkeletalMesh* Mesh = nullptr;
	UAnimSequence* Idle = nullptr;
	UAnimSequence* Walk = nullptr;
	UAnimSequence* Run = nullptr;
	UMaterialInterface* Material = nullptr;
	bool bMale = false;
};

/** Shared meshes / materials for everything War Mode builds at runtime. */
struct FFpvWarKit
{
	/** Anime-style skinned people; empty = legacy primitive people. */
	TArray<FFpvWarNpcModel> Npcs;
	UStaticMesh* Cube = nullptr;
	UStaticMesh* Cylinder = nullptr;
	UStaticMesh* Sphere = nullptr;
	/** Lit basic-shape material ("Color" parameter). */
	UMaterialInterface* Lit = nullptr;
	/** Emissive gate material ("Color", "Intensity", "PulseSpeed"), null on maps built before M_FpvGate existed. */
	UMaterialInterface* Glow = nullptr;
	/** Translucent glass ("Color", "Opacity"), /Game/WarData/M_FpvWarGlass; null falls back to Lit. */
	UMaterialInterface* Glass = nullptr;
};

/**
 * One War Mode agent: a procedural person (articulated head / torso / arms / legs with a walking stride), car
 * (sedan: chassis, cabin glass, raked windshield, 4 spinning wheels, head and tail lights) or van (tall cargo box,
 * short cab, upright windshield). Built from engine basic shapes, no collision: the director tests contact
 * analytically against the agent's body volume. Movement state is owned by the director.
 */
UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvWarAgent : public AActor
{
	GENERATED_BODY()

public:
	AFpvWarAgent();

	void Build(EFpvWarKind InKind, const FFpvWarKit& Kit, int32 Seed);
	EFpvWarKind GetKind() const { return Kind; }
	/** Anime-style skinned person (vs the legacy primitive one). */
	bool IsAnimeNpc() const { return Skel != nullptr; }
	/** Named target character (person targets on anime NPCs), empty otherwise. */
	const FString& GetTargetName() const { return TargetName; }
	static int32 NumTargetPresets();
	/** Loads Content/WarData/TargetRoster_Anime.json (fan characters) unless bSafeOnly or the file is missing: then the
	 *  built-in original characters are used. Returns the anime roster size (0 = safe roster). */
	static int32 LoadTargetRoster(bool bSafeOnly, FString& OutStatus);
	static bool UsingAnimeRoster();
	static FString GetPresetName(int32 Preset);
	/** Selftest: dress this agent as target preset i (returns parts built). */
	int32 DebugApplyPreset(int32 Preset);

	/** Civilian palette or the high-value-target look (black tactical vest + helmet / matte black, armour, red trim). */
	void SetTargetLook(bool bTarget, bool bAnime);
	/** Knocked down / burnt out: people fall, vehicles go charcoal and stop. */
	void SetWrecked(bool bBurnt);
	void ResetPose();

	/** Limbs, wheels, lights. Speed in cm/s. */
	void Animate(float Dt, float SpeedCms);
	/** Wreck fall animation (people tip over, vehicles settle). */
	void AnimateWreck(float Dt);

	/** Distance (cm) from P to the agent's body volume; <= 0 inside. */
	float DistanceTo(const FVector& P) const;
	/** Oriented body box (world): center, half extents, rotation. */
	void GetBodyBox(FVector& OutCenter, FVector& OutExtent, FQuat& OutRot) const;
	FVector GetBodyCenter() const;
	/** Footprint radius (cm) for spawn clearance and spacing. */
	float GetRadius() const;
	float GetHeight() const;
	/** Contact distance for the drone: the body volume, except a car carrying the target is open through its windows
	 *  (chassis below the window line + roof only). */
	float ContactDistance(const FVector& P) const;
	/** Distance to the cabin (window band) of a car. */
	float DistanceToCabin(const FVector& P) const;

	// ---- physical contact, blade cuts and ragdolls (skinned people) ---------------------------------
	/** Mesh has a physics asset (per-bone bodies). */
	bool HasPhysicsAsset() const;
	/** Query-only kinematic physics-asset bodies are live (enabled for people near the drone). */
	bool HasPhysicsBodies() const;
	void SetContactBodies(bool bOn);
	/** Sphere (Radius cm) swept From -> To against the physics-asset bodies; nearest hit + its bone. */
	bool SweepBodies(const FVector& From, const FVector& To, float Radius, FHitResult& OutHit, FName& OutBone, int32 IgnoreLimb = -1) const;
	/** Sphere overlap against the physics-asset bodies. */
	bool OverlapBodies(const FVector& P, float Radius) const;
	/** Blade hit: full ragdoll (upper body only when seated in a car), sever at Bone (or its nearest constrained parent),
	 *  impulse at Point along DroneVel scaled by speed and limb mass. No physics asset: tip-over fallback. Returns true when
	 *  a constraint was broken. */
	bool SliceAndRagdoll(FName Bone, const FVector& Point, const FVector& DroneVel);
	/** Blast: ragdoll + radial impulse (Strength = velocity change in cm/s at the centre, linear falloff to Radius). */
	void BlastRagdoll(const FVector& Origin, float Radius, float Strength);
	/** Back to the animated, collision-free pose (pool reuse). */
	void ClearRagdoll();
	bool IsRagdoll() const { return bRagdoll; }
	/** Ragdoll with its root body (or, seated, the upper body) actually simulating. */
	bool IsRagdollSimulating() const;
	/** Blade limb hits: 0 left arm, 1 right arm, 2 left leg, 3 right leg; -1 = head / neck / torso (lethal). */
	int32 LimbOf(FName Bone) const;
	/** Cut the limb off at Bone: that bone chain is hidden, a simulated chunk drops, the person staggers and keeps going
	 *  (limping if a leg is gone). Returns true when the person can no longer live (3 severs, or both legs). */
	bool SeverLimb(FName Bone, const FVector& Point, const FVector& DroneVel);
	int32 GetLimbsLost() const { return LimbsLost; }
	/** World position of a body bone (demo autopilot / selftests). */
	FVector GetBonePoint(FName Bone) const;
	bool IsBoneSevered(FName Bone) const;
	/** Movement multiplier: one leg gone = slow limp, stagger = nearly stopped. */
	float GetMoveScale() const;
	bool IsStaggering() const { return StaggerTimer > 0.0f; }
	/** A bone of a physics body that is still attached and visible (selftests pick limb / head bones). */
	FName FindBodyBone(int32 WantLimb) const;
	bool UsedFallFallback() const { return bFallFallback; }
	FName GetSeveredJoint() const { return SeveredJoint; }
	bool IsSeveredJointBroken() const;
	/** Car carrying the target: see-through glass that breaks when the quad goes in. */
	void SetHostGlass(bool bHostCar);
	void BreakGlass();
	bool IsGlassBroken() const { return bGlassBroken; }

	// ---- movement state, driven by AFpvWarDirector ------------------------------------------------
	bool bActive = false;
	bool bTarget = false;
	bool bWreck = false;
	bool bFleeing = false;
	float Heading = 0.0f;
	float DesiredHeading = 0.0f;
	float Speed = 0.0f;
	float Cruise = 150.0f;
	float ProbeTimer = 0.0f;
	float WanderTimer = 0.0f;
	float StuckTime = 0.0f;
	float WreckAge = 0.0f;
	float WeavePhase = 0.0f;
	float LastGroundZ = 0.0f;
	/** Far agents update at a lower rate; time banked since the last update. */
	float LodAccum = 0.0f;
	FVector GroundNormal = FVector::UpVector;

	// ---- road following (vehicles on maps with a road graph) ----------------------------------------
	bool bOnRoad = false;
	/** Lane polyline ahead of the vehicle (world, cm); the vehicle is on segment RoadSeg, RoadFrac cm along it. */
	TArray<FVector> RoadPath;
	int32 RoadSeg = 0;
	float RoadFrac = 0.0f;
	/** Last edge appended to the path and the node the path currently ends at. */
	int32 RoadEdge = -1;
	int32 RoadNode = -1;

	// ---- indoors (people inside an AFpvWarBuilding) --------------------------------------------------
	bool bIndoor = false;
	bool bIndoorHidden = false;
	TWeakObjectPtr<AFpvWarBuilding> Building;
	int32 Floor = 0;
	int32 Room = -1;
	TArray<FVector2D> Waypoints;
	TArray<int32> WaypointRooms;
	float IdleTimer = 0.0f;
	float PanicTimer = 0.0f;
	/** People re-trace the ground at 10 Hz (the steering probes check the ground ahead anyway). */
	float GroundTimer = 0.0f;

	// ---- person in a car (target seated in a civilian car) -----------------------------------------
	/** Person: the car this person sits in. */
	TWeakObjectPtr<AFpvWarAgent> Vehicle;
	/** Car: the target sitting in it. */
	TWeakObjectPtr<AFpvWarAgent> Driver;
	/** Car carrying the target (not recycled, touching it crashes the quad, destroying it is not collateral). */
	bool bHost = false;
	/** Civilian knocked down (not killed) by the outer blast ring. */
	bool bInjured = false;

private:
	/** Ragdoll setup shared by blade and blast (bUpperOnly: seated, legs stay kinematic in the car). */
	bool StartRagdoll(bool bUpperOnly);
	void SpawnLimbChunk(const FVector& From, const FVector& To, const FLinearColor& Color, const FVector& DroneVel, float Thick);
	void ApplyLimp(float Dt, float SpeedCms);
	/** Runtime rig correction (live pose) and anatomical ragdoll joint limits; never modifies content. */
	void InstallRigFix();
	void ApplyAnatomicalLimits();
	void ClearLimbs();
	/** Agents are built with actor collision off; contact bodies, ragdolls and cut-off limbs need it on, with every
	 *  other part of the actor explicitly NoCollision so nothing else starts blocking. */
	void SetPhysicsCollision(bool bOn);
	TArray<FName> SeveredLimbBones;
	uint8 LimbMask = 0;
	int32 LimbsLost = 0;
	float StaggerTimer = 0.0f;
	float LimpPhase = 0.0f;
	bool bLimbBase = false;
	FTransform LimbBaseRel;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> LimbChunks;
	UStaticMesh* KitCylinder = nullptr;
	UMaterialInterface* KitLit = nullptr;
	FLinearColor TopTint = FLinearColor(0.25f, 0.27f, 0.32f, 1.0f);
	FLinearColor BottomTint = FLinearColor(0.12f, 0.13f, 0.16f, 1.0f);
	FName NearestBody(const FVector& P) const;
	/** First body above the root (spine), for a seated ragdoll. */
	FName UpperBody() const;
	/** Ragdoll-less death: tip over away from Dir (meshes without a physics asset, primitive people). */
	void TipOver(const FVector& Dir);
	bool bRagdoll = false;
	bool bBodiesOn = false;
	bool bFallFallback = false;
	bool bGlassBroken = false;
	FName SeveredJoint;
	FTransform SkelRel = FTransform::Identity;
	UMaterialInterface* KitGlassMat = nullptr;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> GlassParts;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidHostGlass;

	UStaticMeshComponent* AddPart(USceneComponent* Parent, UStaticMesh* Mesh, const FVector& Loc, const FVector& SizeCm,
		const FRotator& Rot, UMaterialInstanceDynamic* Mid, bool bShadow);
	USceneComponent* AddPivot(USceneComponent* Parent, const FVector& Loc);
	UMaterialInstanceDynamic* MakeMid(UMaterialInterface* Base, const FLinearColor& Color, bool bGlow, float Intensity);
	void SetMidColor(UMaterialInstanceDynamic* Mid, const FLinearColor& Color, bool bGlow, float Intensity);
	void BuildPerson(const FFpvWarKit& Kit);
	void BuildCar(const FFpvWarKit& Kit);
	void BuildVan(const FFpvWarKit& Kit);
	void BuildAnimePerson(FRandomStream& Rng);
	void ApplyNpcModel(int32 Index, float Scale);
	/** Named target built from a creator-rigged model of the roster (own skeleton / materials / animations). */
	bool ApplyTargetPreset(int32 Preset);
	void ApplyNpcTints(const FLinearColor& Hair, const FLinearColor& Top, const FLinearColor& Bottom, const FLinearColor& Skin);
	void AnimateNpc(float SpeedCms);
	void ClearPresetParts();
	int32 BuildPreset(int32 Preset);

	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> Skel;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidNpc;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> PresetParts;

	TArray<FFpvWarNpcModel> NpcModels;

	UPROPERTY()
	TObjectPtr<UAnimSequence> SeqIdle;

	UPROPERTY()
	TObjectPtr<UAnimSequence> SeqWalk;

	UPROPERTY()
	TObjectPtr<UAnimSequence> SeqRun;
	UStaticMesh* KitCube = nullptr;
	UStaticMesh* KitCyl = nullptr;
	UStaticMesh* KitSphere = nullptr;
	UMaterialInterface* KitGlow = nullptr;
	int32 CivModel = -1;
	int32 NpcModel = -1;
	int32 NpcAnim = -1;
	float NpcRate = 1.0f;
	float NpcScale = 1.0f;
	float NpcWalkCms = 130.0f;
	float NpcRunCms = 340.0f;
	FQuat NpcFrame = FQuat::Identity;
	FLinearColor CivHair = FLinearColor(1, 1, 1, 0);
	FLinearColor CivTop = FLinearColor(1, 1, 1, 0);
	FLinearColor CivBottom = FLinearColor(1, 1, 1, 0);
	FLinearColor CivSkin = FLinearColor::White;
	int32 TargetPreset = -1;
	FString TargetName;

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<USceneComponent> Body;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;

	/** Only shown on the high-value target (vest, helmet, armour plates, red trim). */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> TargetParts;

	/** Hidden on the target (civilian hair, which the helmet replaces). */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> CivilianParts;

	UPROPERTY()
	TArray<TObjectPtr<USceneComponent>> Limbs;

	UPROPERTY()
	TArray<TObjectPtr<USceneComponent>> Wheels;

	UPROPERTY()
	TObjectPtr<USceneComponent> Upper;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidMain;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidSecond;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidSkin;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidHair;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidDark;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidGlass;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidTrim;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidHead;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidTail;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MidRed;

	EFpvWarKind Kind = EFpvWarKind::Person;
	bool bGlowMaterial = false;
	FLinearColor CivMain = FLinearColor::White;
	FLinearColor CivSecond = FLinearColor::Gray;
	float BodyScale = 1.0f;
	float StridePhase = 0.0f;
	float WheelAngle = 0.0f;
	float WreckFall = 0.0f;
	bool bBurntLook = false;
};

/** Pulsing red-amber ground ring + sky beam + floating chevron that marks the high-value target. */
UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvWarBeacon : public AActor
{
	GENERATED_BODY()

public:
	AFpvWarBeacon();

	void Build(const FFpvWarKit& Kit);
	/** Follow the target. DistanceM = drone distance (fades the beam / ring up close). */
	void UpdateBeacon(const FVector& Ground, float Radius, float Height, float DistanceM, float Time, bool bAnime);
	void SetShown(bool bShown);

private:
	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Ring;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Beam;

	UPROPERTY()
	TObjectPtr<USceneComponent> ChevronRoot;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Chevron;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> RingMid;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> BeamMid;

	bool bGlowMaterial = false;
	bool bShownState = true;
};

/** Impact effect: flash, fireball, sparks, burning debris and smoke (kill), or red sparks (collateral) / dull grit (no blade). */
UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvWarFx : public AActor
{
	GENERATED_BODY()

public:
	AFpvWarFx();

	void Build(const FFpvWarKit& Kit);
	void Fire(const FVector& Location, EFpvWarFxStyle InStyle, int32 Seed);
	virtual void Tick(float DeltaSeconds) override;
	bool IsBusy() const { return Age < Life; }

private:
	struct FBit
	{
		FVector Pos = FVector::ZeroVector;
		FVector Vel = FVector::ZeroVector;
		FVector Size = FVector(10.0f);
		FRotator Rot = FRotator::ZeroRotator;
		FRotator Spin = FRotator::ZeroRotator;
		float Drag = 0.0f;
		float Gravity = 980.0f;
		float Life = 1.0f;
		float Grow = 0.0f;
	};

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Flash;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Debris;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Sparks;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Smoke;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> FlashMid;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SparkMid;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> DebrisMid;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SmokeMid;

	TArray<FBit> DebrisBits;
	TArray<FBit> SparkBits;
	TArray<FBit> SmokeBits;
	FVector Origin = FVector::ZeroVector;
	EFpvWarFxStyle Style = EFpvWarFxStyle::Explosion;
	bool bGlowMaterial = false;
	float Age = 10.0f;
	float Life = 2.8f;
};

/**
 * War Mode: blade-strike FPV kamikaze contracts on whatever map is loaded.
 *
 * Each contract spawns one moving high-value target (person, car or van, rotating) somewhere 110-230 m away on real
 * ground (traces against the map's collision; buildings, roofs and water are rejected), plus a living population of
 * innocent pedestrians and civilian traffic around the target's area, recycled as the hunt moves. Everyone walks /
 * drives along open ground and steers around walls with forward probes; the target speeds up and weaves when the
 * drone closes in.
 *
 * Contact (the quad's body sphere, or the deployed blade) with the target while the Attack blade is out = kill: impact
 * freeze, explosion, score (speed, hunt time, precision, chain multiplier), time bonus, then a re-launch from an
 * elevated vantage point facing the next, harder target. Contact with the blade stowed = NO KILL (contract failed).
 * Touching any civilian, even a graze, blade or not = COLLATERAL HIT (contract failed). A real crash or the timer
 * running out also ends the contract. The pawn's Reset starts a new contract instantly (no level reload). Bests per map
 * are kept in GameUserSettings.ini [SentientFPV.War].
 */
UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvWarDirector : public AActor
{
	GENERATED_BODY()

public:
	AFpvWarDirector();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	void Bind(AFpvDronePawn* InPawn);
	void RequestNewContract() { bPendingBuild = true; }

	struct FPopup
	{
		FString Text;
		FLinearColor Color;
		float Age = 0.0f;
		float Life = 1.4f;
		float Scale = 1.6f;
		int32 Row = 0;
	};

	EFpvWarState GetState() const { return State; }
	EFpvWarEnd GetEndCause() const { return EndCause; }
	bool IsBuilding() const { return bPendingBuild; }
	float GetTimeLeft() const { return TimeLeft; }
	int32 GetScore() const { return Score; }
	int32 GetKills() const { return Kills; }
	int32 GetStreak() const { return Streak; }
	int32 GetBestStreak() const { return BestStreak; }
	float GetMultiplier() const;
	float GetRunSeconds() const { return RunSeconds; }
	int32 GetPersonalBest() const { return BestScore; }
	int32 GetPersonalBestKills() const { return BestKillsSaved; }
	int32 GetPersonalBestStreak() const { return BestStreakSaved; }
	int32 GetPreviousBest() const { return PrevBestScore; }
	bool IsNewBest() const { return bNewBest; }
	const FString& GetMapName() const { return MapName; }
	const TArray<FPopup>& GetPopups() const { return Popups; }
	/** Red full-screen flash after a failure / white-orange after a kill, 1 -> 0. */
	float GetFailFlash() const { return FailFlash; }
	float GetKillFlash() const { return KillFlash; }
	/** Distance (m) from the drone to the nearest civilian, or a large value when none is close. */
	float GetNearestCivilianM() const { return NearestCivilianM; }
	bool IsInvulnerable() const { return InvulnTimer > 0.0f; }

	/** Current high-value target: body box and kind. False when there is none (building / over). */
	bool GetTarget(FVector& OutCenter, FVector& OutExtent, FQuat& OutRot, EFpvWarKind& OutKind) const;
	EFpvWarKind GetTargetKind() const { return TargetKind; }
	/** Name of the current person target character ("" when none / legacy people). */
	FString GetTargetName() const;
	/** HUD label for the target: its character name, or PERSON / CAR / VAN. */
	FString GetTargetLabel() const;
	/** Civilians closer than MaxDistCm to the drone (body centers), for the HUD's caution ticks. */
	void GetNearbyCivilians(float MaxDistCm, TArray<FVector>& Out) const;

	static const TCHAR* KindName(EFpvWarKind Kind);
	static bool LoadBest(const FString& Map, int32& OutScore, int32& OutKills, int32& OutStreak);

	// ---- crowd density ----------------------------------------------------------------------------
	static const TCHAR* CrowdName(EFpvWarCrowd Crowd);
	/** Saved choice (GameUserSettings.ini [SentientFPV.War] Crowd), Varying by default. */
	static EFpvWarCrowd LoadCrowdSetting();
	static void SaveCrowdSetting(EFpvWarCrowd Crowd);
	static EFpvWarCrowd NextCrowd(EFpvWarCrowd Crowd) { return static_cast<EFpvWarCrowd>((static_cast<int32>(Crowd) + 1) % 5); }
	/** Apply (and save) a new crowd choice; the population adapts live. */
	void SetCrowdSetting(EFpvWarCrowd Crowd);
	EFpvWarCrowd GetCrowdSetting() const { return CrowdSetting; }
	/** Density in effect right now (never Varying). */
	EFpvWarCrowd GetCrowdLevel() const { return CrowdLevel; }

	// ---- indoor targets / road graph ----------------------------------------------------------------
	/** True when the current target is inside a building; OutFloor is 0-based (0 = 1F). */
	bool IsTargetIndoor(int32& OutFloor) const;
	/** Nearest open doorway / balcony / skylight of the target's building while the drone is outside it. */
	bool GetEntryHint(FVector& OutPoint, FString& OutLabel) const;
	/** Indoor target: the window on its floor closest to it (point 80 cm outside the opening, outward normal). */
	bool GetTargetWindow(FVector& OutPoint, FVector& OutNormal) const;
	bool HasRoadGraph() const { return Roads.IsValid(); }
	/** Target is a person seated in a car (blade through the windows, or detonate). */
	bool IsTargetInVehicle() const;
	/** The target's car (person-in-car targets). */
	bool GetTargetVehicle(FVector& OutLoc, FQuat& OutRot) const;
	/** "VEHICLE: DETONATE ONLY" etc. */
	FString GetTargetHint() const;
	/** Detonation allowed now (hunting, past the arm/safety delay). */
	bool IsDetonatorLive() const;
	/** Demo autopilot: world point of the target's limb (0..3) or -1 head, false when it has no such body. */
	bool GetTargetLimbPoint(int32 Limb, FVector& Out) const;
	/** The post-detonation spectator camera is the view. */
	bool IsBlastCamActive() const { return bBlastCam; }
	float GetBlastLethalM() const { return BlastLethalCm / 100.0f; }
	float GetBlastInjureM() const { return BlastInjureCm / 100.0f; }
	int32 GetInjured() const { return Injured; }
	int32 GetBuildingCount() const { return Buildings.Num(); }
	/** HUD tag for an indoor target's building: "MALL · 3F", "KEY FOOD · MARKET · 1F", "WAREHOUSE". Empty when outdoor. */
	FString GetTargetBuildingLabel() const;
	/** True when this map's enterable buildings are its own real buildings (converted in place). */
	bool UsesRealBuildings() const { return bRealBuildings; }

private:
	void HandleDroneReset();
	void BuildContract();
	void ClearAgents();
	AFpvWarAgent* TakeAgent(EFpvWarKind Kind);
	void ReleaseAgent(AFpvWarAgent* Agent);

	/** Population around ZoneCenter, recycled as the hunt moves. */
	void SpawnPopulation(bool bInitial);
	bool PlaceAgent(AFpvWarAgent* Agent, const FVector& Center, float MinR, float MaxR, float MinDroneDist);
	bool SpawnTarget(const FVector& From, float MinR, float MaxR);
	void UpdateAgents(float Dt, bool bLod);
	void UpdateAgent(AFpvWarAgent* A, float Dt, const FVector& DroneLoc, bool bAnimate);
	void SteerAgent(AFpvWarAgent* A, const FVector& DroneLoc);
	void UpdateBeacon(float Time);

	/** First agent the drone touched between PrevLocation and the current location (and with the blade). */
	EFpvWarContact CheckContact(AFpvWarAgent*& OutAgent, FVector& OutPoint, bool& bOutBladeTip, FName* OutBone = nullptr) const;
	/** Pure classification of a probe point (self-test): what touching P would mean. */
	EFpvWarContact ClassifyPoint(const FVector& P, bool bBlade, AFpvWarAgent** OutAgent = nullptr) const;
	/** bDetonation: killed by the blast (no cut, no precision bonus). Bone: blade hit bone for the sever. */
	void OnKill(AFpvWarAgent* Agent, const FVector& Point, bool bBladeTip, bool bDetonation = false, FName Bone = NAME_None);
	/** Blow the quad up at At: radial damage (lethal / injure radii), ragdolls, vehicles destroyed, then kill / collateral / over. */
	/** Blade contact on a person (target or civilian): limb = sever that limb, it lives (returns true);
	 *  head / torso, or a limb hit that leaves it unable to live = false (the caller kills it). */
	bool LimbHit(AFpvWarAgent* A, const FVector& Point, FName Bone, bool bCivilian);
	/** Blade kill-contact on the target: a limb hit (alive, "LIMB HIT n/3") or the kill. */
	void ResolveBladeHit(AFpvWarAgent* A, const FVector& Point, FName Bone, bool bTip);
	static constexpr int32 LimbScore = 150;
	/** Bone of the last civilian contact (EndContract collateral: limb cut vs ragdoll). */
	FName LastContactBone = NAME_None;
	void Detonate(const FVector& At);
	bool SpawnDriverTarget(const FVector& From, float MinR, float MaxR);
	void PlaceDriver(AFpvWarAgent* A);
	void StartBlastCam(const FVector& At, const FVector& Dir);
	void EndBlastCam();
	void PlayBlastCue();
	void EndContract(EFpvWarEnd Cause, AFpvWarAgent* Agent, const FVector& Point);
	void Relaunch();
	bool FindRelaunchPoint(const FVector& TargetLoc, const FVector& FromDir, FVector& OutLoc, float& OutYaw) const;
	void AddPopup(const FString& Text, const FLinearColor& Color, float Scale = 1.6f, float Life = 1.4f);
	void FireFx(const FVector& Location, EFpvWarFxStyle Style);
	void SelfTest();
	/** Blade contact / sever / ragdoll and detonation (vehicle kill, AOE collateral) checks. */
	void SelfTestCombat(FString& Out, int32& Pass, int32& Total);
	void SelfTestWorld(FString& OutLog, int32& Pass, int32& Total);

	// Crowd tiers.
	void ResolveCrowd(bool bFirst);
	void ChooseHotspots();
	void TrimPopulation();

	// Targets (outdoor or indoor).
	bool SpawnAnyTarget(const FVector& From, float MinR, float MaxR);

	// Roads.
	FVector LaneSide(const FVector& Dir) const;
	bool PlaceOnRoad(AFpvWarAgent* Agent, const FVector& Center, float MinR, float MaxR, float MinDroneDist);
	void ExtendRoadPath(AFpvWarAgent* A, const FVector& DroneLoc);
	float RoadRemaining(const AFpvWarAgent* A) const;
	FVector RoadPointAhead(const AFpvWarAgent* A, float Ahead) const;
	void UpdateRoadAgent(AFpvWarAgent* A, float Dt, const FVector& DroneLoc, bool bAnimate);
	/** Ground under a road vehicle is carriageway: on the graph and not a sidewalk / plaza / park / water surface. */
	bool IsRoadHit(const FHitResult& Hit, const FVector& At) const;
	bool EdgeDrivable(int32 E);
	bool SurfaceDrivable(const FVector& At) const;
	/** Lane of edge E in the travel direction starting at node From is carriageway along its whole length. */
	bool LaneDrivable(int32 E, int32 From);
	/** If Pos is not on carriageway, slide it toward the road centreline (then across) to the nearest carriageway point. */
	bool CarriagewayPoint(const FVector& Pos, FVector& Out) const;

	// Buildings and indoor people.
	/** bForce: destroy even real (converted) buildings and put the map's original instances back. */
	void ClearBuildings(bool bForce = false);
	/** Turn the real map buildings listed in WarData/Buildings_<Map>.txt into enterable interiors in place. */
	bool ConvertRealBuildings();
	void RestoreRealInstances();
	struct FHiddenMesh
	{
		TWeakObjectPtr<class UStaticMeshComponent> Comp;
		TEnumAsByte<ECollisionEnabled::Type> Collision = ECollisionEnabled::QueryAndPhysics;
		bool bVisible = true;
	};
	TArray<FHiddenMesh> HiddenMeshes;
	struct FRemovedInst
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Comp;
		FTransform Xf;
		/** Instance index when hidden in place (zero scale, same index); INDEX_NONE = really removed (re-added on restore). */
		int32 Item = INDEX_NONE;
	};
	/** Hide a map instance in place: zero scale at the same location (HISM in-place update: no cluster-tree rebuild, no
	 *  proxy re-creation, its physics body is released), remembered in Into for RestoreInst. */
	static void HideInst(UInstancedStaticMeshComponent* Ism, int32 Item, const FTransform& Xf, TArray<FRemovedInst>& Into);
	static void RestoreInst(const FRemovedInst& R);
	/** Twins swapped out: hidden at once, destroyed one per quiet frame (spreads the physics / render teardown). */
	UPROPERTY()
	TArray<TObjectPtr<AFpvWarBuilding>> Graveyard;
	void FlushGraveyard(bool bAll);
	/** The map's own instanced meshes (not war actors), cached for a few seconds (the object iterator is slow). */
	TArray<UInstancedStaticMeshComponent*> CachedMapIsms();
	/** Staged twin parts within this distance of the quad get their collision immediately. */
	static float StageNearRadius(const FVector& Vel);
	TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> MapIsmCache;
	double MapIsmCacheTime = 0.0;
	TArray<FRemovedInst> RemovedInstances;
	/** One streamable real building: its spec + map parts; Live while its enterable twin is spawned. */
	struct FRealRec
	{
		TSharedPtr<struct FFpvWarBuildingSpec> S;
		FVector C = FVector::ZeroVector;
		float Yaw = 0.0f, Hx = 0.0f, Hy = 0.0f, Ground = 0.0f, Top = 0.0f;
		TArray<FVector> Centers;
		TArray<float> RealEnt;
		TWeakObjectPtr<AFpvWarBuilding> Live;
		TArray<FRemovedInst> Removed;
		TArray<FHiddenMesh> Hidden;
		bool bBad = false;
		/** v2: lowest ground under the footprint, and the map block (painted facade) this record replaces: centre
		 * x / y, bottom z and height (cm). Dynamic = created at runtime for a map block the exporter did not list. */
		float Glo = 0.0f, Ox = 0.0f, Oy = 0.0f, OBot = 0.0f, OSz = 0.0f;
		bool bDynamic = false;
	};
	TArray<FRealRec> RealRecs;
	FString RealRecsMap;
	/** Live enterable buildings around the drone: nearest K within StreamIn, kept until StreamOut (cm). */
	int32 StreamK = 6;
	float StreamIn = 20000.0f;
	float StreamOut = 27000.0f;
	float StreamTimer = 0.0f;
	FVector LastStreamCenter = FVector::ZeroVector;
	bool LoadRealRecords();
	AFpvWarBuilding* ActivateReal(int32 Idx);
	void DeactivateReal(int32 Idx);
	int32 ReKillReal(int32 Idx);
	int32 StreamRealBuildings(const FVector& Around, int32 MaxSwaps, const FVector& Vel = FVector::ZeroVector);
	/** 100 m spatial hash over RealRecs (record centres). */
	TMap<FIntPoint, TArray<int32>> RecGrid;
	void GridAdd(int32 Idx);
	bool IsStackedMain(int32 Idx, const FVector& L) const;
	void GatherRecs(const FVector& P, float R, TArray<int32>& Out) const;
	TSet<int32> LiveRecs;
	float FpsAvg = 60.0f;
	int32 StreamCap() const { return FpsAvg >= 50.0f ? 10 : (FpsAvg >= 40.0f ? 8 : 6); }
	/** Floating building:part boxes of the base map fixed (extended to their support / removed), from Fixups_<Map>.txt. */
	FString FixupsMap;
	int32 FixupsListed = 0, FixupsApplied = 0;
	void ApplyMapFixups();
	bool IsMapIsm(const UInstancedStaticMeshComponent* Ic) const;
	/** Listed record whose map blocks include this instance, or a dynamic record made for it (INDEX_NONE if the
	 * instance is not a ground-standing building block). */
	int32 RecordForInstance(UInstancedStaticMeshComponent* Ism, int32 Item, bool bMakeDynamic);
	int32 DynamicMade = 0, HitConverts = 0;
	uint64 LastConvertFrame = 0;
	int32 RealRecordOf(const AFpvWarBuilding* B) const;
public:
	/** Blade hit on a map building that is not an enterable twin yet: convert it on the spot (true = retry the sweep). */
	bool ConvertAtHit(const FHitResult& Hit);
	int32 GetFixupsApplied() const { return FixupsApplied; }
private:
	int32 LiveRealCount() const;
	/** Map parts still inside a live real building's volume (overlap) or hanging off it (floating leftovers). */
	void AuditRealBuildings(int32& OutOverlap, int32& OutFloating, int32 MaxLog);
	// -FpvWarShot: screenshot tour of the live real buildings (street view + window close-up), then exit.
	bool bShotMode = false;
	bool bShotAt = false;
	bool bGlassShot = false;
	FVector ShotCenter = FVector::ZeroVector;
	int32 ShotStep = 0;
	float ShotTimer = 0.0f;
	TWeakObjectPtr<class ACameraActor> ShotCam;
	void TickShots(float Dt);
	// -FpvWarNpcShot: close-ups of the anime pedestrians (street, crowd, indoor, the named target), then exit.
	bool bNpcShotMode = false;
	bool bRosterShots = false;
	TWeakObjectPtr<AFpvWarAgent> ShotAgent;
	FVector ShotOffset = FVector::ZeroVector;
	FVector ShotLookOffset = FVector::ZeroVector;
	void TickNpcShots(float Dt);
	/** -FpvWarScaleShot: drone next to a person (side camera + FPV), street and indoor, for the Standard / Micro size comparison. */
	void TickScaleShots(float Dt);
	bool bScaleShotMode = false;
	FVector ScalePinLoc = FVector::ZeroVector;
	FRotator ScalePinRot = FRotator::ZeroRotator;
	// -FpvBench (FpvWarBench.cpp): scripted fast flight along the road graph, frame-time stats to Saved/FpvBench_<Map>_<Tag>.txt/.csv, then exit.
	bool bBench = false;
	int32 BenchPhase = 0;
	float BenchClock = 0.0f;
	float BenchDist = 0.0f;
	float BenchSpeed = 4000.0f;
	float BenchSeconds = 15.0f;
	double BenchLastWall = 0.0;
	FString BenchTag;
	TArray<FVector> BenchPath;
	TArray<float> BenchCum;
	TArray<float> BenchFrameMs, BenchGameMs, BenchRenderMs, BenchGpuMs, BenchStreamMs, BenchAgentMs;
	int32 BenchSwaps = 0;
	double BenchStreamAccum = 0.0;
	double BenchAgentAccum = 0.0;
	void TickBench(float Dt);
	bool BuildBenchPath();
	void FinishBench();
	void LoadNpcModels();

	UPROPERTY()
	TArray<TObjectPtr<UObject>> NpcAssetRefs;
	bool bRealBuildings = false;
	FString RealBuildingsMap;
	bool bIndoorLodAll = false;
	float IndoorLodTimer = 0.0f;
	AFpvWarBuilding* PlaceBuilding(const FVector& Center, float MinR, float MaxR, bool bCompact = false, float MaxSlope = 300.0f);
	void SpawnIndoorPopulation(AFpvWarBuilding* B, int32 Count);
	void RebalanceIndoor();
	/** Wanted indoor counts for every building (the first half of RebalanceIndoor). */
	void BeginIndoorFill();
	/** Bring one building's indoor crowd to its wanted count (the second half of RebalanceIndoor). */
	void FillIndoorBuilding(AFpvWarBuilding* B);
	/** Contract crowd fill spread over frames (normal play). True once done. */
	bool StepCrowdFill();
	bool bSliceCrowdFill = false;
	int32 CrowdFillPhase = 0;      // 0 done, 1 street population, 2 indoor population
	int32 CrowdFillIndoorIdx = 0;
	int32 CrowdFillFrames = 0;
	double CrowdFillT0 = 0.0;
	double CrowdFillMs = 0.0;
	double CrowdSliceEnd = 0.0;    // > 0 while a sliced SpawnPopulation runs: stop at this time
	bool bCrowdSliceCut = false;
	bool SpawnIndoorTarget(AFpvWarBuilding* B, int32 ForceFloor);
	void InitIndoorAgent(AFpvWarAgent* A, AFpvWarBuilding* B, int32 Room, const FVector2D& Local);
	void PlanIndoor(AFpvWarAgent* A, AFpvWarBuilding* B, const FVector& DroneLoc);
	void UpdateIndoorAgent(AFpvWarAgent* A, float Dt, const FVector& DroneLoc, bool bAnimate);
	bool IsBuildingHit(const FHitResult& Hit) const;
	void InitAgentCommon(AFpvWarAgent* A, const FVector& Loc, float Yaw, const FVector& Normal);

	// Ground / clearance queries against the map's collision.
	bool TopSurface(const FVector& P, FHitResult& OutHit) const;
	bool GroundBelow(const FVector& P, float Up, float Down, FHitResult& OutHit) const;
	bool IsGroundHit(const FHitResult& Hit, bool bStrict) const;
	bool IsWaterHit(const FHitResult& Hit) const;
	bool BodyClear(const FVector& Ground, float Yaw, EFpvWarKind Kind) const;
	float OpenDistance(const FVector& Ground, float Yaw, float Height, float MaxDist) const;
	bool ProbeClear(const AFpvWarAgent* A, float Yaw, float Dist) const;
	float Difficulty() const;

	void PlayKillCue();
	void PlayFailCue(EFpvWarEnd Cause);
	void PlayPing(bool bHigh);
	void PlayBeep(bool bUrgent);

	TWeakObjectPtr<AFpvDronePawn> Pawn;
	FFpvWarKit Kit;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CubeMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CylinderMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> SphereMesh;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> LitMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> GlowMaterial;

	UPROPERTY()
	TArray<TObjectPtr<AFpvWarAgent>> Pool;

	UPROPERTY()
	TObjectPtr<AFpvWarBeacon> Beacon;

	UPROPERTY()
	TArray<TObjectPtr<AFpvWarFx>> FxPool;

	UPROPERTY()
	TArray<TObjectPtr<USoundBase>> RecentSounds;

	UPROPERTY()
	TArray<TObjectPtr<AFpvWarBuilding>> Buildings;

	FFpvRoadGraph Roads;
	FString RoadsMap;
	EFpvWarCrowd CrowdSetting = EFpvWarCrowd::Varying;
	EFpvWarCrowd CrowdLevel = EFpvWarCrowd::Moderate;
	int32 WantPeople = 24;
	int32 WantVehicles = 11;
	int32 WantIndoorBase = 20;
	TArray<FVector> Hotspots;
	/** Self-test: road samples / off-road samples / sidewalk-or-park surface samples. */
	int32 DbgRoadSamples = 0;
	int32 DbgRoadOff = 0;
	int32 DbgRoadSurface = 0;
	float DbgRoadWorst = -1.0e9f;
	FString DbgRoadSurfaceName;
	TMap<int32, bool> EdgeDrive;
	/** Per directed lane: key = edge * 2 + (side matches +LaneSide of A->B ? 1 : 0). */
	TMap<int32, bool> EdgeLaneOk;
	int32 DbgPlace[5] = { 0, 0, 0, 0, 0 };
	int32 DbgBld[6] = { 0, 0, 0, 0, 0, 0 };
	int32 IndoorTargets = 0;
	int32 TargetsSpawned = 0;

	TArray<TWeakObjectPtr<AFpvWarAgent>> Active;
	TArray<TWeakObjectPtr<AActor>> IgnoredActors;
	TWeakObjectPtr<AFpvWarAgent> Target;
	TArray<FPopup> Popups;

	FRandomStream Rng;
	EFpvWarState State = EFpvWarState::Ready;
	EFpvWarEnd EndCause = EFpvWarEnd::None;
	EFpvWarKind TargetKind = EFpvWarKind::Car;
	EFpvWarKind LastKind = EFpvWarKind::Car;
	bool bPendingBuild = true;
	bool bInternalReset = false;
	bool bHavePrev = false;
	bool bAnime = false;
	FVector PrevLocation = FVector::ZeroVector;
	FVector SpawnPoint = FVector::ZeroVector;
	FVector ZoneCenter = FVector::ZeroVector;
	FVector KillPoint = FVector::ZeroVector;
	FVector RelaunchLoc = FVector::ZeroVector;
	float RelaunchYaw = 0.0f;
	float RefGroundZ = 0.0f;

	FString MapName;
	float TimeLeft = 75.0f;
	float RunSeconds = 0.0f;
	float HuntSeconds = 0.0f;
	float StrikeTimer = 0.0f;
	float InvulnTimer = 0.0f;
	float FailFlash = 0.0f;
	float KillFlash = 0.0f;
	float NearestCivilianM = 1000.0f;
	float LodTimer = 0.0f;
	float RecycleTimer = 0.0f;
	float CautionTimer = 0.0f;
	int32 Score = 0;
	int32 Kills = 0;
	int32 Streak = 0;
	int32 BestStreak = 0;
	int32 BestScore = 0;
	int32 BestKillsSaved = 0;
	int32 BestStreakSaved = 0;
	int32 PrevBestScore = 0;
	bool bNewBest = false;
	int32 LastBeepSecond = -1;
	int32 SpawnFailures = 0;
	int32 Recycled = 0;
	/** Self-test diagnostics. */
	int32 DbgReversals = 0;
	int32 DbgGroundRejects = 0;
	int32 DbgDetours = 0;
	int32 DbgWhy[5] = { 0, 0, 0, 0, 0 };
	FString DbgWhyName;
	FString DbgWaterName;

	static constexpr float StartTime = 75.0f;
	static constexpr float MaxTime = 120.0f;
	/** The quad body's contact sphere (cm): 15 for the standard 5", scaled down for the Micro drone. */
	float DroneRadius = 15.0f;
	/** Blade pass-through: after a limb cut the quad flies on through, and that agent's cut limb is ignored for PassTimer s. */
	TWeakObjectPtr<AFpvWarAgent> PassAgent;
	int32 PassLimb = -1;
	float PassTimer = 0.0f;
	/** Fraction of the quad's speed kept when its blade cuts through a limb. */
	static constexpr float LimbCutSpeedKeep = 0.94f;
	/** Blade cuts need at least this speed (cm/s); slower contact does nothing. */
	static constexpr float MinBladeCms = 500.0f;
	/** Detonator safety after take-off / each re-launch (s of hunting). */
	static constexpr float DetonateSafety = 1.0f;

public:
	/** Detonation radii (cm): everything inside Lethal dies / is destroyed, people out to Injure are knocked down (civilian
	 *  = INJURED, score penalty). -FpvBlastLethal=<m> / -FpvBlastInjure=<m> override. */
	UPROPERTY(EditAnywhere, Category = "War")
	float BlastLethalCm = 800.0f;
	UPROPERTY(EditAnywhere, Category = "War")
	float BlastInjureCm = 1500.0f;
	UPROPERTY(EditAnywhere, Category = "War")
	int32 InjuryPenalty = 250;

private:
	/** -FpvWarKind=person|car|van|incar (dev / demo): force the target kind. */
	int32 ForcedKind = -1;
	bool bForcedKindParsed = false;
	void ParseForcedKind();
	EFpvWarKind PickKind(EFpvWarKind Rolled) const;
	int32 Injured = 0;
	float TooSlowTimer = 0.0f;
	bool bBlastCam = false;
	float BlastCamAge = 0.0f;
	FRotator BlastCamRot = FRotator::ZeroRotator;
	TWeakObjectPtr<class ACameraActor> BlastCam;
	int32 DbgNoPhysicsLogged = 0;
};
