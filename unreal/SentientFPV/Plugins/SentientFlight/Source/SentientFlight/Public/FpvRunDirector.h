#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FpvRunDirector.generated.h"

class AFpvDronePawn;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class USoundBase;

/** Run Mode lifecycle: Ready (waiting for the start gate), Running (timer counting), Over (summary card). */
enum class EFpvRunState : uint8
{
	Ready,
	Running,
	Over
};

/** How a run gate is drawn. */
enum class EFpvGateRole : uint8
{
	Hidden,
	Start,
	Active,
	Next,
	Upcoming,
	Passed
};

/**
 * One glowing Run Mode gate: a square frame (4 glowing bars on a thick dark matte casing) and a turn chevron on top that points
 * at the gate after it. No collision: gates never block the quad or the course traces.
 */
UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvRunGate : public AActor
{
	GENERATED_BODY()

public:
	AFpvRunGate();

	/** Place the gate (X = flight direction through it) with an opening of 2 * HalfSize cm. */
	void Configure(const FTransform& Xf, float InHalfSize);
	void SetRole(EFpvGateRole GateRole, bool bAnime);
	/** Point the chevron at Target (world). Hidden when Target is null or straight ahead. */
	void SetChevronTarget(const FVector* Target);
	/** Passed-gate flash, 1 -> 0. */
	void SetFade(float Alpha);

	float GetHalfSize() const { return HalfSize; }
	/** Show the frame, casing and chevron parts again after a fade (pool reuse). */
	void SetPartsVisible(bool bVisible);

private:
	void ApplyColor(const FLinearColor& Color, float Intensity, float Pulse);

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Bars;

	/** Dark matte casing behind / around the glowing frame bars. */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Casing;

	/** Dark matte backing behind the chevron arms. */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ChevronBack;

	UPROPERTY()
	TObjectPtr<USceneComponent> ChevronRoot;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Chevron;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> FrameMid;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> CasingMid;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> ChevronMid;

	float HalfSize = 250.0f;
	bool bGateMaterial = false;
	bool bAnimeStyle = false;
	FLinearColor LastColor = FLinearColor::White;
	float LastIntensity = 1.0f;
	float LastPulse = 0.0f;
	EFpvGateRole LastRole = EFpvGateRole::Upcoming;
};

/**
 * Run Mode: an endless, procedurally generated gate course over whatever map is loaded.
 *
 * Keeps a rolling window of gates ahead of the quad. Every gate is placed with traces against the map's real
 * collision (terrain, buildings, bridges, tree trunks): it must have ground below it (never under a roof or
 * a bridge), a clear box around the opening, a clear swept flight line from the previous gate (a curve that
 * leaves the previous gate along its axis) and a clear exit. Candidates are scored for flow: banked curves,
 * climbs / dives, low skims and gaps between buildings or trees. Difficulty grows with the gate count
 * (longer, faster lines, sharper turns, slightly smaller gates).
 *
 * The timer starts when the quad passes the start gate (or flies 40 m away from the spawn while armed);
 * each gate adds time, a crash or the timer reaching zero ends the run. The pawn's Reset (radio reset switch,
 * pad B, R) starts a new run instantly, no level reload. Personal bests are kept per map in
 * GameUserSettings.ini [SentientFPV.Run].
 */
UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvRunDirector : public AActor
{
	GENERATED_BODY()

public:
	AFpvRunDirector();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	void Bind(AFpvDronePawn* InPawn);

	/** Build a fresh course on the next tick (after a reset). */
	void RequestNewRun() { bPendingBuild = true; }

	struct FPopup
	{
		FString Text;
		FLinearColor Color;
		float Age = 0.0f;
		float Life = 1.2f;
		float Scale = 1.6f;
		int32 Row = 0;
	};

	EFpvRunState GetState() const { return State; }
	bool IsBuilding() const { return bPendingBuild; }
	float GetTimeLeft() const { return TimeLeft; }
	int32 GetScore() const { return Score; }
	int32 GetGates() const { return Gates; }
	int32 GetStreak() const { return Streak; }
	int32 GetBestStreak() const { return BestStreak; }
	float GetMultiplier() const;
	float GetTopSpeedKmh() const { return TopSpeedKmh; }
	float GetRunSeconds() const { return RunSeconds; }
	int32 GetPersonalBest() const { return BestScore; }
	int32 GetPersonalBestStreak() const { return BestStreakSaved; }
	/** The best before this run (what a NEW BEST beat). */
	int32 GetPreviousBest() const { return PrevBestScore; }
	bool IsNewBest() const { return bNewBest; }
	bool WasCrash() const { return bEndedByCrash; }
	const FString& GetMapName() const { return MapName; }
	const TArray<FPopup>& GetPopups() const { return Popups; }

	/** Center of the gate to fly through next (and its opening half size, cm). False when there is none. */
	bool GetTargetGate(FVector& OutCenter, float& OutHalfSize) const;
	/** Every gate still ahead, in flight order (index 0 = the one to fly through next). */
	void GetCourseGates(TArray<FTransform>& Out) const;
	/** The gate after it (turn preview). */
	bool GetPreviewGate(FVector& OutCenter) const;
	/** True while the target is the green start gate. */
	bool IsTargetStartGate() const;

	/** Per-map bests from GameUserSettings.ini. False when the map has none yet. */
	static bool LoadBest(const FString& Map, int32& OutScore, int32& OutStreak, int32& OutGates);

private:
	struct FCourseGate
	{
		FTransform Xf;
		float HalfSize = 250.0f;
		/** Length of the flight line that leads into this gate (cm). */
		float LegLength = 5000.0f;
		bool bStart = false;
		TWeakObjectPtr<AFpvRunGate> Actor;
	};

	struct FFading
	{
		TWeakObjectPtr<AFpvRunGate> Actor;
		float Age = 0.0f;
	};

	enum class EIntent : uint8 { Flow, Carve, Climb, Dive, Skim, Gap };

	void HandleDroneReset();
	void BuildRun();
	void ClearCourse();
	void EndRun(bool bCrash);
	void OnGatePassed(const FVector& LocalHit);
	void OnGateMissed();
	void AdvanceCourse();
	bool AppendGate();
	void RefreshGateRoles();
	void AddPopup(const FString& Text, const FLinearColor& Color, float Scale = 1.6f, float Life = 1.2f);

	AFpvRunGate* TakeGate();
	void ReleaseGate(AFpvRunGate* Gate);

	/** Course generation. */
	bool PlaceStartGate(FCourseGate& Out, float& OutYaw);
	bool GenerateGate(const FCourseGate& Prev, FCourseGate& Out);
	bool TryCandidate(const FCourseGate& Prev, EIntent Intent, float Relax, FCourseGate& Out, float& OutScore);
	float Difficulty() const;
	float GateHalfSize() const;

	bool SurfaceZ(const FVector& P, float& OutZ) const;
	bool BoxClear(const FVector& P, const FQuat& Q, float HalfSize) const;
	bool SweepClear(const FVector& A, const FVector& B, float Radius) const;
	bool CurveClear(const FVector& A, const FVector& TA, const FVector& B, const FVector& TB, float Radius) const;
	/** Nearest blocking hit within MaxDist along Dir from P (cm), or MaxDist. */
	float ProbeDistance(const FVector& P, const FVector& Dir, float MaxDist) const;

	/** Short synthesized tones (no sound assets). */
	void PlayTones(const TArray<FVector2D>& Notes, float Volume);

	TWeakObjectPtr<AFpvDronePawn> Pawn;

	UPROPERTY()
	TArray<TObjectPtr<AFpvRunGate>> Pool;

	TArray<TWeakObjectPtr<AFpvRunGate>> FreeGates;

	UPROPERTY()
	TArray<TObjectPtr<USoundBase>> RecentSounds;

	TArray<FCourseGate> Course;
	TArray<FFading> Fading;
	/** Recently placed gate centers: new gates keep away from them so the course does not fold back. */
	TArray<FVector> History;
	TArray<FPopup> Popups;
	TArray<TWeakObjectPtr<AActor>> IgnoredActors;

	FRandomStream Rng;
	EFpvRunState State = EFpvRunState::Ready;
	bool bPendingBuild = true;
	bool bInternalReset = false;
	bool bHavePrevLocation = false;
	FVector PrevLocation = FVector::ZeroVector;
	FVector SpawnPoint = FVector::ZeroVector;

	FString MapName;
	float TimeLeft = 22.0f;
	float RunSeconds = 0.0f;
	float TopSpeedKmh = 0.0f;
	int32 Score = 0;
	int32 Gates = 0;
	int32 Streak = 0;
	int32 BestStreak = 0;
	int32 BestScore = 0;
	int32 BestStreakSaved = 0;
	int32 BestGatesSaved = 0;
	int32 PrevBestScore = 0;
	bool bNewBest = false;
	bool bEndedByCrash = false;
	int32 LastBeepSecond = -1;
	int32 GeneratedCount = 0;
	int32 LastTurnSign = 1;
	int32 CarveLeft = 0;
	float LastMultiplier = 1.0f;
	float RoleRefreshTimer = 0.0f;
	int32 FallbackCount = 0;

	static constexpr int32 GatesAhead = 7;
	static constexpr float StartTime = 22.0f;
	static constexpr float MaxTime = 35.0f;
};
