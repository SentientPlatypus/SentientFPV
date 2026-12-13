#include "FpvRunDirector.h"
#include "FpvDemoCapture.h"
#include "FpvDronePawn.h"
#include "FpvDisplaySubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Volume.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ConfigCacheIni.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/ConstructorHelpers.h"
#include "CollisionQueryParams.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	const TCHAR* FpvRunIniSection = TEXT("SentientFPV.Run");

	// Gate frame (cm)
	constexpr float GateBar = 46.0f;        // glowing LED bar thickness
	constexpr float GateDepth = 22.0f;      // LED bar depth along the flight direction
	constexpr float CasingPad = 30.0f;      // dark casing beyond the LED bars on every side
	constexpr float CasingDepth = 40.0f;
	constexpr float CasingBack = 16.0f;     // casing shifted behind the LED strip (away from the approach side)
	constexpr float ChevronArm = 125.0f;
	constexpr float ChevronBar = 26.0f;
	constexpr float ChevronPad = 16.0f;     // dark backing beyond each chevron arm

	// Saturated colours: ACES washes bright HDR emissives to white, so the LED strips run at moderate intensity.
	const FLinearColor ColStart(0.02f, 1.0f, 0.16f, 1.0f);
	const FLinearColor ColActive(1.0f, 0.34f, 0.0f, 1.0f);
	const FLinearColor ColAhead(0.0f, 0.52f, 1.0f, 1.0f);
	const FLinearColor ColPassed(1.0f, 1.0f, 1.0f, 1.0f);
	const FLinearColor ColCasing(0.012f, 0.012f, 0.014f, 1.0f);

	FString IniKey(const FString& Map, const TCHAR* Field)
	{
		return FString::Printf(TEXT("%s_%s"), *Map, Field);
	}
}

// =============================================================================================
// Gate
// =============================================================================================

AFpvRunGate::AFpvRunGate()
{
	PrimaryActorTick.bCanEverTick = false;
	SetActorEnableCollision(false);

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	RootComponent = Root;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Cube = CubeFinder.Succeeded() ? CubeFinder.Object : nullptr;

	auto Make = [this, Cube](const FString& Name, USceneComponent* Parent) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* C = CreateDefaultSubobject<UStaticMeshComponent>(FName(*Name));
		C->SetupAttachment(Parent);
		C->SetMobility(EComponentMobility::Movable);
		if (Cube)
		{
			C->SetStaticMesh(Cube);
		}
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCollisionResponseToAllChannels(ECR_Ignore);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(false);
		C->bReceivesDecals = false;
		C->SetCanEverAffectNavigation(false);
		return C;
	};

	for (int32 i = 0; i < 4; ++i)
	{
		Casing.Add(Make(FString::Printf(TEXT("Casing%d"), i), Root));   // created first: drawn behind the LED bars
		Bars.Add(Make(FString::Printf(TEXT("Bar%d"), i), Root));
	}
	ChevronRoot = CreateDefaultSubobject<USceneComponent>(TEXT("ChevronRoot"));
	ChevronRoot->SetupAttachment(Root);
	ChevronRoot->SetMobility(EComponentMobility::Movable);
	for (int32 i = 0; i < 2; ++i)
	{
		ChevronBack.Add(Make(FString::Printf(TEXT("ChevronBack%d"), i), ChevronRoot));
	}
	for (int32 i = 0; i < 2; ++i)
	{
		Chevron.Add(Make(FString::Printf(TEXT("Chevron%d"), i), ChevronRoot));
	}
}

void AFpvRunGate::Configure(const FTransform& Xf, float InHalfSize)
{
	HalfSize = InHalfSize;
	SetActorTransform(FTransform(Xf.GetRotation(), Xf.GetLocation()));
	SetActorScale3D(FVector::OneVector);

	if (!FrameMid)
	{
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Environment/Materials/M_FpvGate.M_FpvGate"));
		bGateMaterial = Base != nullptr;
		if (!Base)
		{
			Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		}
		// Dark matte casing: lit, non-emissive, so it stays charcoal against the sun and the sky.
		UMaterialInterface* Dark = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		if (Base)
		{
			FrameMid = UMaterialInstanceDynamic::Create(Base, this);
			ChevronMid = UMaterialInstanceDynamic::Create(Base, this);
			for (UStaticMeshComponent* C : Bars) { C->SetMaterial(0, FrameMid); }
			for (UStaticMeshComponent* C : Chevron) { C->SetMaterial(0, ChevronMid); }
		}
		if (Dark)
		{
			CasingMid = UMaterialInstanceDynamic::Create(Dark, this);
			CasingMid->SetVectorParameterValue(TEXT("Color"), ColCasing);
			for (UStaticMeshComponent* C : Casing) { C->SetMaterial(0, CasingMid); }
			for (UStaticMeshComponent* C : ChevronBack) { C->SetMaterial(0, CasingMid); }
		}
	}

	const float H = HalfSize;
	const float T = GateBar;
	const float P = CasingPad;
	// LED bars: top, bottom, left, right
	Bars[0]->SetRelativeLocation(FVector(0.0f, 0.0f, H + T * 0.5f));
	Bars[0]->SetRelativeScale3D(FVector(GateDepth / 100.0f, (2.0f * H + 2.0f * T) / 100.0f, T / 100.0f));
	Bars[1]->SetRelativeLocation(FVector(0.0f, 0.0f, -(H + T * 0.5f)));
	Bars[1]->SetRelativeScale3D(FVector(GateDepth / 100.0f, (2.0f * H + 2.0f * T) / 100.0f, T / 100.0f));
	Bars[2]->SetRelativeLocation(FVector(0.0f, -(H + T * 0.5f), 0.0f));
	Bars[2]->SetRelativeScale3D(FVector(GateDepth / 100.0f, T / 100.0f, 2.0f * H / 100.0f));
	Bars[3]->SetRelativeLocation(FVector(0.0f, H + T * 0.5f, 0.0f));
	Bars[3]->SetRelativeScale3D(FVector(GateDepth / 100.0f, T / 100.0f, 2.0f * H / 100.0f));

	// Dark casing: same bars, CasingPad wider on every side, deeper, set back so the LED strip sits in front of it.
	const float CT = T + 2.0f * P;
	const float CX = CasingBack;
	const float HalfLen = H + T + P;
	Casing[0]->SetRelativeLocation(FVector(CX, 0.0f, H + T * 0.5f));
	Casing[0]->SetRelativeScale3D(FVector(CasingDepth / 100.0f, 2.0f * HalfLen / 100.0f, CT / 100.0f));
	Casing[1]->SetRelativeLocation(FVector(CX, 0.0f, -(H + T * 0.5f)));
	Casing[1]->SetRelativeScale3D(FVector(CasingDepth / 100.0f, 2.0f * HalfLen / 100.0f, CT / 100.0f));
	Casing[2]->SetRelativeLocation(FVector(CX, -(H + T * 0.5f), 0.0f));
	Casing[2]->SetRelativeScale3D(FVector(CasingDepth / 100.0f, CT / 100.0f, 2.0f * (H + T) / 100.0f));
	Casing[3]->SetRelativeLocation(FVector(CX, H + T * 0.5f, 0.0f));
	Casing[3]->SetRelativeScale3D(FVector(CasingDepth / 100.0f, CT / 100.0f, 2.0f * (H + T) / 100.0f));

	// Chevron ">" in the ChevronRoot YZ plane, tip at +Y; ChevronRoot is turned toward the next gate.
	for (int32 i = 0; i < 2; ++i)
	{
		const float Angle = FMath::DegreesToRadians(i == 0 ? 140.0f : -140.0f);
		const FVector ArmDir(0.0f, FMath::Cos(Angle), FMath::Sin(Angle));
		const FVector Tip(0.0f, ChevronArm * 0.35f, 0.0f);
		const FVector Center = Tip + ArmDir * (ChevronArm * 0.5f);
		Chevron[i]->SetRelativeLocation(Center);
		Chevron[i]->SetRelativeRotation(FQuat(FVector::XAxisVector, Angle));
		Chevron[i]->SetRelativeScale3D(FVector(ChevronBar / 100.0f, ChevronArm / 100.0f, ChevronBar / 100.0f));
		ChevronBack[i]->SetRelativeLocation(Center + FVector(CasingBack, 0.0f, 0.0f));
		ChevronBack[i]->SetRelativeRotation(FQuat(FVector::XAxisVector, Angle));
		ChevronBack[i]->SetRelativeScale3D(FVector((CasingDepth - 6.0f) / 100.0f, (ChevronArm + 2.0f * ChevronPad) / 100.0f,
			(ChevronBar + 2.0f * ChevronPad) / 100.0f));
	}
	SetChevronTarget(nullptr);
}

void AFpvRunGate::ApplyColor(const FLinearColor& Color, float Intensity, float Pulse)
{
	LastColor = Color;
	LastIntensity = Intensity;
	LastPulse = Pulse;
	auto Set = [this](UMaterialInstanceDynamic* Mid, const FLinearColor& C, float I, float P)
	{
		if (!Mid)
		{
			return;
		}
		if (bGateMaterial)
		{
			Mid->SetVectorParameterValue(TEXT("Color"), C);
			Mid->SetScalarParameterValue(TEXT("Intensity"), I);
			Mid->SetScalarParameterValue(TEXT("PulseSpeed"), P);
		}
		else
		{
			Mid->SetVectorParameterValue(TEXT("Color"), C * FMath::Clamp(I / 6.0f, 0.15f, 1.0f));
		}
	};
	Set(FrameMid, Color, Intensity, Pulse);
	Set(ChevronMid, Color, Intensity * 1.15f, Pulse * 1.5f);
}

void AFpvRunGate::SetRole(EFpvGateRole GateRole, bool bAnime)
{
	LastRole = GateRole;
	bAnimeStyle = bAnime;
	SetActorHiddenInGame(GateRole == EFpvGateRole::Hidden);
	// Moderate intensities keep the hue under ACES; anime is a touch lower and pulses less (brighter exposure, flatter look).
	const float K = bAnime ? 0.8f : 1.0f;
	const float PulseK = bAnime ? 0.5f : 1.0f;
	switch (GateRole)
	{
	case EFpvGateRole::Start:    ApplyColor(ColStart, 6.5f * K, 3.0f * PulseK); break;
	case EFpvGateRole::Active:   ApplyColor(ColActive, 8.0f * K, 4.0f * PulseK); break;
	case EFpvGateRole::Next:     ApplyColor(ColAhead, 5.0f * K, 0.0f); break;
	case EFpvGateRole::Upcoming: ApplyColor(ColAhead, 3.6f * K, 0.0f); break;
	case EFpvGateRole::Passed:   ApplyColor(ColPassed, 14.0f * K, 0.0f); break;
	default: break;
	}
	if (GateRole != EFpvGateRole::Active && GateRole != EFpvGateRole::Start)
	{
		SetChevronTarget(nullptr);
	}
}

void AFpvRunGate::SetChevronTarget(const FVector* Target)
{
	bool bShow = false;
	if (Target)
	{
		const FVector Local = GetActorTransform().InverseTransformPosition(*Target);
		const FVector2D Lateral(Local.Y, Local.Z);
		if (Lateral.Size() > 0.17f * Local.Size())
		{
			const float Phi = static_cast<float>(FMath::Atan2(Lateral.Y, Lateral.X));
			ChevronRoot->SetRelativeRotation(FQuat(FVector::XAxisVector, Phi));
			ChevronRoot->SetRelativeLocation(FVector(0.0f, FMath::Cos(Phi), FMath::Sin(Phi)) * (HalfSize + GateBar + CasingPad + 170.0f));
			bShow = true;
		}
	}
	for (UStaticMeshComponent* C : Chevron)
	{
		C->SetVisibility(bShow);
	}
	for (UStaticMeshComponent* C : ChevronBack)
	{
		C->SetVisibility(bShow);
	}
}

void AFpvRunGate::SetPartsVisible(bool bVisible)
{
	for (UStaticMeshComponent* C : Bars) { C->SetVisibility(bVisible); }
	for (UStaticMeshComponent* C : Casing) { C->SetVisibility(bVisible); }
}

void AFpvRunGate::SetFade(float Alpha)
{
	const float A = FMath::Clamp(Alpha, 0.0f, 1.0f);
	ApplyColor(ColPassed, 14.0f * (bAnimeStyle ? 0.8f : 1.0f) * A * A, 0.0f);
	for (UStaticMeshComponent* C : Casing)
	{
		C->SetVisibility(A > 0.3f);
	}
	const float Grow = 1.0f + (1.0f - A) * 0.25f;
	SetActorScale3D(FVector(1.0f, Grow, Grow));
}

// =============================================================================================
// Director
// =============================================================================================

AFpvRunDirector::AFpvRunDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	// After the pawn (TG_PrePhysics): it has moved, armed or reset this frame.
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	SetActorEnableCollision(false);
}

void AFpvRunDirector::Bind(AFpvDronePawn* InPawn)
{
	Pawn = InPawn;
	if (InPawn)
	{
		InPawn->OnDroneReset.AddUObject(this, &AFpvRunDirector::HandleDroneReset);
	}
	bPendingBuild = true;
}

void AFpvRunDirector::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (AFpvDronePawn* P = Pawn.Get())
	{
		P->OnDroneReset.RemoveAll(this);
	}
	for (AFpvRunGate* Gate : Pool)
	{
		if (IsValid(Gate))
		{
			Gate->Destroy();
		}
	}
	Pool.Reset();
	FreeGates.Reset();
	Course.Reset();
	Fading.Reset();
	Super::EndPlay(EndPlayReason);
}

void AFpvRunDirector::HandleDroneReset()
{
	if (!bInternalReset)
	{
		RequestNewRun();
	}
}

float AFpvRunDirector::GetMultiplier() const
{
	return FMath::Min(5.0f, 1.0f + 0.5f * static_cast<float>(Streak / 5));
}

bool AFpvRunDirector::GetTargetGate(FVector& OutCenter, float& OutHalfSize) const
{
	if (State == EFpvRunState::Over || Course.Num() == 0)
	{
		return false;
	}
	OutCenter = Course[0].Xf.GetLocation();
	OutHalfSize = Course[0].HalfSize;
	return true;
}

bool AFpvRunDirector::GetPreviewGate(FVector& OutCenter) const
{
	if (State == EFpvRunState::Over || Course.Num() < 2)
	{
		return false;
	}
	OutCenter = Course[1].Xf.GetLocation();
	return true;
}

bool AFpvRunDirector::IsTargetStartGate() const
{
	return Course.Num() > 0 && Course[0].bStart;
}

bool AFpvRunDirector::LoadBest(const FString& Map, int32& OutScore, int32& OutStreak, int32& OutGates)
{
	OutScore = 0;
	OutStreak = 0;
	OutGates = 0;
	if (!GConfig || Map.IsEmpty())
	{
		return false;
	}
	GConfig->GetInt(FpvRunIniSection, *IniKey(Map, TEXT("BestScore")), OutScore, GGameUserSettingsIni);
	GConfig->GetInt(FpvRunIniSection, *IniKey(Map, TEXT("BestStreak")), OutStreak, GGameUserSettingsIni);
	GConfig->GetInt(FpvRunIniSection, *IniKey(Map, TEXT("BestGates")), OutGates, GGameUserSettingsIni);
	return OutScore > 0 || OutGates > 0;
}

void AFpvRunDirector::AddPopup(const FString& Text, const FLinearColor& Color, float Scale, float Life)
{
	int32 Row = 0;
	for (const FPopup& Existing : Popups)
	{
		if (Existing.Age < 0.15f)
		{
			Row = FMath::Max(Row, Existing.Row + 1);
		}
	}
	FPopup P;
	P.Text = Text;
	P.Color = Color;
	P.Scale = Scale;
	P.Life = Life;
	P.Row = Row;
	Popups.Add(P);
}

// ---- pool ---------------------------------------------------------------------------------------

AFpvRunGate* AFpvRunDirector::TakeGate()
{
	while (FreeGates.Num() > 0)
	{
		AFpvRunGate* Gate = FreeGates.Pop().Get();
		if (IsValid(Gate))
		{
			Gate->SetActorScale3D(FVector::OneVector);
			Gate->SetPartsVisible(true);
			return Gate;
		}
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AFpvRunGate* Gate = World->SpawnActor<AFpvRunGate>(AFpvRunGate::StaticClass(), FTransform::Identity, Params);
	if (Gate)
	{
		Pool.Add(Gate);
	}
	return Gate;
}

void AFpvRunDirector::ReleaseGate(AFpvRunGate* Gate)
{
	if (IsValid(Gate))
	{
		Gate->SetRole(EFpvGateRole::Hidden, false);
		Gate->SetActorScale3D(FVector::OneVector);
		FreeGates.Add(Gate);
	}
}

void AFpvRunDirector::ClearCourse()
{
	for (FCourseGate& G : Course)
	{
		ReleaseGate(G.Actor.Get());
	}
	for (FFading& F : Fading)
	{
		ReleaseGate(F.Actor.Get());
	}
	Course.Reset();
	Fading.Reset();
	History.Reset();
}

// ---- run lifecycle --------------------------------------------------------------------------------

void AFpvRunDirector::BuildRun()
{
	bPendingBuild = false;
	AFpvDronePawn* P = Pawn.Get();
	UWorld* World = GetWorld();
	if (!P || !World)
	{
		return;
	}

	ClearCourse();
	Popups.Reset();
	State = EFpvRunState::Ready;
	TimeLeft = StartTime;
	RunSeconds = 0.0f;
	TopSpeedKmh = 0.0f;
	Score = 0;
	Gates = 0;
	Streak = 0;
	BestStreak = 0;
	bNewBest = false;
	bEndedByCrash = false;
	LastBeepSecond = -1;
	GeneratedCount = 0;
	CarveLeft = 0;
	LastMultiplier = 1.0f;
	bHavePrevLocation = false;

	MapName = UGameplayStatics::GetCurrentLevelName(this, true);
	LoadBest(MapName, BestScore, BestStreakSaved, BestGatesSaved);
	PrevBestScore = BestScore;

	Rng.Initialize(static_cast<int32>(FPlatformTime::Cycles() ^ static_cast<uint32>(GFrameCounter * 2654435761u)));
	LastTurnSign = Rng.FRand() < 0.5f ? -1 : 1;

	// Volumes (blocking / kill / post-process) are not scenery: the course ignores them.
	IgnoredActors.Reset();
	for (TActorIterator<AVolume> It(World); It; ++It)
	{
		IgnoredActors.Add(*It);
	}

	SpawnPoint = P->GetSpawnLocation();
	const double T0 = FPlatformTime::Seconds();

	FCourseGate Start;
	float StartYaw = P->GetSpawnRotation().Yaw;
	if (!PlaceStartGate(Start, StartYaw))
	{
		// Nothing clear around the spawn: put the start gate straight ahead, above everything nearby.
		const FVector Dir = FRotator(0.0f, StartYaw, 0.0f).Vector();
		Start.Xf = FTransform(FRotator(0.0f, StartYaw, 0.0f).Quaternion(), SpawnPoint + Dir * 2500.0f + FVector(0.0f, 0.0f, 300.0f));
		Start.HalfSize = 280.0f;
		Start.bStart = true;
		Start.LegLength = 2500.0f;
		UE_LOG(LogTemp, Warning, TEXT("FPV run: no clear start gate spot around the spawn; using straight ahead"));
	}
	if (!FMath::IsNearlyEqual(FRotator::NormalizeAxis(StartYaw - P->GetSpawnRotation().Yaw), 0.0f, 0.5f))
	{
		// Face the start gate.
		P->SetSpawnYaw(StartYaw);
		bInternalReset = true;
		P->ResetDrone();
		bInternalReset = false;
	}
	Start.Actor = TakeGate();
	if (AFpvRunGate* G = Start.Actor.Get())
	{
		G->Configure(Start.Xf, Start.HalfSize);
	}
	Course.Add(Start);
	History.Add(Start.Xf.GetLocation());
	GeneratedCount = 1;

	while (Course.Num() < GatesAhead + 1)
	{
		if (!AppendGate())
		{
			break;
		}
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("FpvRunSelfTest")))
	{
		// Dev check: fly the generator 200 gates down the line and report how the placement held up.
		const double T1 = FPlatformTime::Seconds();
		int32 Placed = 0;
		int32 Sharp = 0;
		FallbackCount = 0;
		float MinAgl = 1.0e9f, SumAgl = 0.0f, MaxTurn = 0.0f, MaxHomeM = 0.0f;
		for (int32 i = 0; i < 200; ++i)
		{
			const FCourseGate Before = Course.Last();
			if (!AppendGate())
			{
				break;
			}
			++Placed;
			const FCourseGate& Now = Course.Last();
			float Ground = 0.0f;
			if (SurfaceZ(Now.Xf.GetLocation(), Ground))
			{
				const float Agl = (static_cast<float>(Now.Xf.GetLocation().Z) - Ground) / 100.0f;
				MinAgl = FMath::Min(MinAgl, Agl);
				SumAgl += Agl;
			}
			const float Dot = static_cast<float>(FVector::DotProduct(Before.Xf.GetUnitAxis(EAxis::X), Now.Xf.GetUnitAxis(EAxis::X)));
			const float TurnDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Dot, -1.0f, 1.0f)));
			MaxTurn = FMath::Max(MaxTurn, TurnDeg);
			Sharp += TurnDeg > 90.0f ? 1 : 0;
			MaxHomeM = FMath::Max(MaxHomeM, static_cast<float>(FVector::Dist2D(Now.Xf.GetLocation(), SpawnPoint)) / 100.0f);
			// recycle the front gate so the pool stays small
			ReleaseGate(Course[0].Actor.Get());
			Course.RemoveAt(0);
		}
		UE_LOG(LogTemp, Log, TEXT("FPV run selftest: %s %d/200 gates placed in %.0f ms, AGL min %.1f m avg %.1f m, max turn %.0f deg (%d over 90), %d last-resort, max %.0f m from spawn"),
			*MapName, Placed, (FPlatformTime::Seconds() - T1) * 1000.0, MinAgl, Placed > 0 ? SumAgl / Placed : 0.0f, MaxTurn, Sharp, FallbackCount, MaxHomeM);
	}
	RefreshGateRoles();
	UE_LOG(LogTemp, Log, TEXT("FPV run: new run on %s, %d gates placed in %.1f ms (best %d)"),
		*MapName, Course.Num(), (FPlatformTime::Seconds() - T0) * 1000.0, BestScore);
}

bool AFpvRunDirector::AppendGate()
{
	if (Course.Num() == 0)
	{
		return false;
	}
	FCourseGate G;
	bool bOk = GenerateGate(Course.Last(), G);
	if (!bOk && History.Num() > 2)
	{
		// Boxed in by the course's own history (a tight loop): forget the old gates and try again.
		History.RemoveAt(0, History.Num() - 2);
		bOk = GenerateGate(Course.Last(), G);
	}
	if (!bOk)
	{
		UE_LOG(LogTemp, Warning, TEXT("FPV run: could not place gate %d"), GeneratedCount);
		return false;
	}
	G.Actor = TakeGate();
	if (AFpvRunGate* Gate = G.Actor.Get())
	{
		Gate->Configure(G.Xf, G.HalfSize);
	}
	Course.Add(G);
	History.Add(G.Xf.GetLocation());
	if (History.Num() > 24)
	{
		History.RemoveAt(0);
	}
	++GeneratedCount;
	return true;
}

void AFpvRunDirector::GetCourseGates(TArray<FTransform>& Out) const
{
	Out.Reset();
	for (const FCourseGate& G : Course)
	{
		Out.Add(G.Xf);
	}
}

void AFpvRunDirector::AdvanceCourse()
{
	if (Course.Num() == 0)
	{
		return;
	}
	AppendGate();   // from the last gate, before the passed one leaves (keeps the window full)
	FCourseGate Passed = Course[0];
	Course.RemoveAt(0);
	if (AFpvRunGate* Gate = Passed.Actor.Get())
	{
		Gate->SetRole(EFpvGateRole::Passed, 1.0f);
		FFading F;
		F.Actor = Gate;
		Fading.Add(F);
	}
	RefreshGateRoles();
}

void AFpvRunDirector::RefreshGateRoles()
{
	bool bAnime = false;
	if (const UFpvDisplaySubsystem* Display = GetWorld() ? GetWorld()->GetSubsystem<UFpvDisplaySubsystem>() : nullptr)
	{
		bAnime = Display->GetRenderStyle() == 1;
	}
	for (int32 i = 0; i < Course.Num(); ++i)
	{
		AFpvRunGate* Gate = Course[i].Actor.Get();
		if (!Gate)
		{
			continue;
		}
		EFpvGateRole GateRole = EFpvGateRole::Upcoming;
		if (i == 0)
		{
			GateRole = Course[i].bStart ? EFpvGateRole::Start : EFpvGateRole::Active;
		}
		else if (i == 1)
		{
			GateRole = EFpvGateRole::Next;
		}
		Gate->SetRole(GateRole, bAnime);
		if (i == 0)
		{
			if (Course.Num() > 1)
			{
				const FVector Next = Course[1].Xf.GetLocation();
				Gate->SetChevronTarget(&Next);
			}
			else
			{
				Gate->SetChevronTarget(nullptr);
			}
		}
	}
}

void AFpvRunDirector::EndRun(bool bCrash)
{
	State = EFpvRunState::Over;
	bEndedByCrash = bCrash;
	bNewBest = Score > BestScore && Score > 0;
	if (bNewBest)
	{
		BestScore = Score;
	}
	const bool bBetterStreak = BestStreak > BestStreakSaved;
	const bool bMoreGates = Gates > BestGatesSaved;
	BestStreakSaved = FMath::Max(BestStreakSaved, BestStreak);
	BestGatesSaved = FMath::Max(BestGatesSaved, Gates);
	if (GConfig && !MapName.IsEmpty() && (bNewBest || bBetterStreak || bMoreGates) && !AFpvDemoCapture::IsRequested())
	{
		GConfig->SetInt(FpvRunIniSection, *IniKey(MapName, TEXT("BestScore")), BestScore, GGameUserSettingsIni);
		GConfig->SetInt(FpvRunIniSection, *IniKey(MapName, TEXT("BestStreak")), BestStreakSaved, GGameUserSettingsIni);
		GConfig->SetInt(FpvRunIniSection, *IniKey(MapName, TEXT("BestGates")), BestGatesSaved, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	ClearCourse();
	Popups.Reset();
	if (bNewBest)
	{
		PlayTones({ FVector2D(523.0, 0.09), FVector2D(659.0, 0.09), FVector2D(784.0, 0.09), FVector2D(1047.0, 0.30) }, 0.5f);
	}
	else
	{
		PlayTones({ FVector2D(440.0, 0.14), FVector2D(330.0, 0.14), FVector2D(220.0, 0.35) }, 0.5f);
	}
	UE_LOG(LogTemp, Log, TEXT("FPV run: over (%s) score %d, %d gates, best streak %d, top %.0f km/h%s"),
		bCrash ? TEXT("crash") : TEXT("time"), Score, Gates, BestStreak, TopSpeedKmh, bNewBest ? TEXT(", NEW BEST") : TEXT(""));
}

void AFpvRunDirector::OnGatePassed(const FVector& LocalHit)
{
	const FCourseGate Gate = Course[0];
	if (Gate.bStart)
	{
		State = EFpvRunState::Running;
		AddPopup(TEXT("GO!"), ColStart, 2.4f, 1.0f);
		PlayTones({ FVector2D(660.0, 0.08), FVector2D(990.0, 0.14) }, 0.5f);
		AdvanceCourse();
		return;
	}
	State = EFpvRunState::Running;

	++Gates;
	++Streak;
	BestStreak = FMath::Max(BestStreak, Streak);

	const AFpvDronePawn* P = Pawn.Get();
	const float SpeedKmh = P ? P->GetVelocityCms().Size() * 0.036f : 0.0f;
	const float Radial = FMath::Sqrt(LocalHit.Y * LocalHit.Y + LocalHit.Z * LocalHit.Z) / FMath::Max(Gate.HalfSize, 1.0f);
	const bool bBullseye = Radial < 0.30f;
	const float Mult = GetMultiplier();
	const float Base = 100.0f + FMath::Max(0.0f, SpeedKmh - 50.0f) * 4.0f + (bBullseye ? 150.0f : 0.0f);
	const int32 Points = FMath::RoundToInt(Base * Mult);
	Score += Points;

	AdvanceCourse();

	const float Leg = Course.Num() > 0 ? Course[0].LegLength : 5000.0f;
	const float Bonus = FMath::Max(2.6f, 5.2f - 0.06f * static_cast<float>(Gates)) * FMath::Clamp(Leg / 5500.0f, 0.75f, 1.5f);
	TimeLeft = FMath::Min(TimeLeft + Bonus, MaxTime);
	LastBeepSecond = -1;

	AddPopup(FString::Printf(TEXT("+%d"), Points), FLinearColor(1.0f, 0.85f, 0.25f, 1.0f), 1.9f);
	AddPopup(FString::Printf(TEXT("+%.1fs"), Bonus), FLinearColor(0.35f, 1.0f, 0.5f, 1.0f), 1.4f);
	if (bBullseye)
	{
		AddPopup(TEXT("BULLSEYE!"), FLinearColor(1.0f, 0.35f, 0.85f, 1.0f), 1.6f);
	}
	const float NewMult = GetMultiplier();
	if (NewMult > LastMultiplier)
	{
		AddPopup(FString::Printf(TEXT("STREAK %d   x%.1f"), Streak, NewMult), FLinearColor(0.4f, 0.85f, 1.0f, 1.0f), 1.5f, 1.6f);
	}
	LastMultiplier = NewMult;

	if (bBullseye)
	{
		PlayTones({ FVector2D(988.0, 0.05), FVector2D(1319.0, 0.05), FVector2D(1760.0, 0.12) }, 0.45f);
	}
	else
	{
		PlayTones({ FVector2D(784.0, 0.05), FVector2D(1175.0, 0.10) }, 0.4f);
	}
}

void AFpvRunDirector::OnGateMissed()
{
	if (Course.Num() > 0 && Course[0].bStart)
	{
		State = EFpvRunState::Running;
		AddPopup(TEXT("GO!"), ColStart, 2.4f, 1.0f);
		AdvanceCourse();
		return;
	}
	Streak = 0;
	LastMultiplier = 1.0f;
	AddPopup(TEXT("MISSED"), FLinearColor(1.0f, 0.25f, 0.2f, 1.0f), 1.8f);
	PlayTones({ FVector2D(220.0, 0.2) }, 0.45f);
	AdvanceCourse();
}

void AFpvRunDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	for (int32 i = Popups.Num() - 1; i >= 0; --i)
	{
		Popups[i].Age += DeltaSeconds;
		if (Popups[i].Age >= Popups[i].Life)
		{
			Popups.RemoveAt(i);
		}
	}
	for (int32 i = Fading.Num() - 1; i >= 0; --i)
	{
		FFading& F = Fading[i];
		F.Age += DeltaSeconds;
		const float Alpha = 1.0f - F.Age / 0.45f;
		AFpvRunGate* Gate = F.Actor.Get();
		if (Alpha <= 0.0f || !Gate)
		{
			ReleaseGate(Gate);
			Fading.RemoveAt(i);
		}
		else
		{
			Gate->SetFade(Alpha);
		}
	}

	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return;
	}
	if (bPendingBuild)
	{
		BuildRun();
		return;
	}

	RoleRefreshTimer -= DeltaSeconds;
	if (RoleRefreshTimer <= 0.0f)
	{
		RoleRefreshTimer = 0.5f;   // picks up a display style switch (F8)
		RefreshGateRoles();
	}

	const FVector Loc = P->GetActorLocation();
	if (!bHavePrevLocation)
	{
		PrevLocation = Loc;
		bHavePrevLocation = true;
	}

	if (State == EFpvRunState::Over)
	{
		// Reset (radio reset switch / pad B / R) is handled by the pawn; Enter and pad A also start a new run here.
		if (APlayerController* PC = Cast<APlayerController>(P->GetController()))
		{
			if (PC->WasInputKeyJustPressed(EKeys::Enter) || PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom))
			{
				P->ResetDrone();
			}
		}
		PrevLocation = Loc;
		return;
	}

	const float SpeedKmh = P->GetVelocityCms().Size() * 0.036f;
	if (State == EFpvRunState::Running)
	{
		RunSeconds += DeltaSeconds;
		TopSpeedKmh = FMath::Max(TopSpeedKmh, SpeedKmh);
		if (P->IsCrashed())
		{
			EndRun(true);
			return;
		}
		TimeLeft -= DeltaSeconds;
		if (TimeLeft > 0.0f && TimeLeft < 5.0f)
		{
			const int32 Sec = FMath::CeilToInt(TimeLeft);
			if (Sec != LastBeepSecond)
			{
				LastBeepSecond = Sec;
				PlayTones({ FVector2D(Sec <= 2 ? 1046.0 : 880.0, 0.07) }, 0.35f);
			}
		}
		if (TimeLeft <= 0.0f)
		{
			TimeLeft = 0.0f;
			EndRun(false);
			return;
		}
	}
	else if (State == EFpvRunState::Ready && P->IsArmed() && FVector::Dist(Loc, SpawnPoint) > 4000.0f)
	{
		// Flew off without taking the start gate: the clock starts anyway.
		OnGateMissed();
	}

	if (Course.Num() > 0 && !P->IsCrashed())
	{
		const FCourseGate& G = Course[0];
		const FVector A = G.Xf.InverseTransformPosition(PrevLocation);
		const FVector B = G.Xf.InverseTransformPosition(Loc);
		// Crossed the gate plane front to back this frame (and not by a reset teleport).
		if (A.X < 0.0f && B.X >= 0.0f && FVector::DistSquared(A, B) < FMath::Square(6000.0f))
		{
			const float T = -A.X / FMath::Max(B.X - A.X, KINDA_SMALL_NUMBER);
			const FVector Hit = FMath::Lerp(A, B, T);
			const float Tol = 20.0f;
			if (FMath::Abs(Hit.Y) <= G.HalfSize + Tol && FMath::Abs(Hit.Z) <= G.HalfSize + Tol)
			{
				OnGatePassed(Hit);
			}
			else if (FMath::Abs(Hit.Y) < G.HalfSize + 3000.0f && FMath::Abs(Hit.Z) < G.HalfSize + 3000.0f)
			{
				OnGateMissed();
			}
		}
	}
	PrevLocation = Loc;
}

// ---- course generation ----------------------------------------------------------------------------

float AFpvRunDirector::Difficulty() const
{
	return FMath::Clamp(static_cast<float>(GeneratedCount - 1) / 45.0f, 0.0f, 1.0f);
}

float AFpvRunDirector::GateHalfSize() const
{
	return FMath::Lerp(260.0f, 180.0f, Difficulty());
}

bool AFpvRunDirector::SurfaceZ(const FVector& P, float& OutZ) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvRunSurface), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Q.AddIgnoredActor(A.Get());
	}
	FHitResult Hit;
	// From high above: the first surface found is the top of whatever stands there (roof, bridge deck, canopy
	// trunk...). A gate must be above it, so it can never end up inside a building or under a bridge.
	const FVector Start(P.X, P.Y, P.Z + 100000.0f);
	const FVector End(P.X, P.Y, P.Z - 300000.0f);
	if (World->LineTraceSingleByChannel(Hit, Start, End, ECC_WorldStatic, Q))
	{
		OutZ = static_cast<float>(Hit.ImpactPoint.Z);
		return true;
	}
	return false;
}

bool AFpvRunDirector::BoxClear(const FVector& P, const FQuat& Q, float HalfSize) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(FpvRunBox), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Params.AddIgnoredActor(A.Get());
	}
	const FCollisionShape Box = FCollisionShape::MakeBox(FVector(220.0f, HalfSize + 160.0f, HalfSize + 160.0f));
	return !World->OverlapBlockingTestByChannel(P, Q, ECC_WorldStatic, Box, Params);
}

bool AFpvRunDirector::SweepClear(const FVector& A, const FVector& B, float Radius) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	if (FVector::DistSquared(A, B) < 1.0f)
	{
		return true;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(FpvRunSweep), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& Act : IgnoredActors)
	{
		Params.AddIgnoredActor(Act.Get());
	}
	return !World->SweepTestByChannel(A, B, FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(Radius), Params);
}

bool AFpvRunDirector::CurveClear(const FVector& A, const FVector& TA, const FVector& B, const FVector& TB, float Radius) const
{
	// The line a pilot flies: leave the previous gate along its axis, arrive along the new gate's axis.
	const float L = static_cast<float>(FVector::Dist(A, B));
	const FVector P0 = A;
	const FVector P1 = A + TA * (L / 3.0f);
	const FVector P2 = B - TB * (L / 3.0f);
	const FVector P3 = B;
	constexpr int32 Segments = 7;
	FVector Prev = P0;
	for (int32 i = 1; i <= Segments; ++i)
	{
		const float t = static_cast<float>(i) / Segments;
		const float u = 1.0f - t;
		const FVector Pt = P0 * (u * u * u) + P1 * (3.0f * u * u * t) + P2 * (3.0f * u * t * t) + P3 * (t * t * t);
		if (!SweepClear(Prev, Pt, Radius))
		{
			return false;
		}
		Prev = Pt;
	}
	return true;
}

float AFpvRunDirector::ProbeDistance(const FVector& P, const FVector& Dir, float MaxDist) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return MaxDist;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(FpvRunProbe), false, Pawn.Get());
	for (const TWeakObjectPtr<AActor>& A : IgnoredActors)
	{
		Params.AddIgnoredActor(A.Get());
	}
	FHitResult Hit;
	if (World->LineTraceSingleByChannel(Hit, P, P + Dir * MaxDist, ECC_WorldStatic, Params))
	{
		return static_cast<float>(Hit.Distance);
	}
	return MaxDist;
}

bool AFpvRunDirector::PlaceStartGate(FCourseGate& Out, float& OutYaw)
{
	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return false;
	}
	const float BaseYaw = P->GetSpawnRotation().Yaw;
	const FVector S = SpawnPoint;
	const float Half = 280.0f;
	static const float Offsets[] = { 0.0f, 20.0f, -20.0f, 40.0f, -40.0f, 65.0f, -65.0f, 90.0f, -90.0f, 120.0f, -120.0f, 150.0f, -150.0f, 180.0f };
	static const float Dists[] = { 2500.0f, 1800.0f, 3500.0f };
	for (const float Dist : Dists)
	{
		for (const float Off : Offsets)
		{
			const float Yaw = BaseYaw + Off;
			const FRotator R(0.0f, Yaw, 0.0f);
			const FVector Dir = R.Vector();
			FVector C = S + Dir * Dist;
			float Ground = 0.0f;
			if (!SurfaceZ(C, Ground))
			{
				continue;
			}
			C.Z = FMath::Max(static_cast<float>(S.Z), Ground + Half + 200.0f);
			if (C.Z - S.Z > 1200.0f)
			{
				continue;
			}
			const FQuat Q = R.Quaternion();
			if (!BoxClear(C, Q, Half) || !SweepClear(S + Dir * 150.0f, C - Dir * 300.0f, 100.0f) || !SweepClear(C, C + Dir * 1500.0f, 120.0f))
			{
				continue;
			}
			Out.Xf = FTransform(Q, C);
			Out.HalfSize = Half;
			Out.bStart = true;
			Out.LegLength = Dist;
			OutYaw = Yaw;
			return true;
		}
	}
	return false;
}

bool AFpvRunDirector::TryCandidate(const FCourseGate& Prev, EIntent Intent, float Relax, FCourseGate& Out, float& OutScore)
{
	const float D = Difficulty();
	const FVector Pp = Prev.Xf.GetLocation();
	const FVector Fp = Prev.Xf.GetUnitAxis(EAxis::X);
	FVector Flat(Fp.X, Fp.Y, 0.0f);
	if (!Flat.Normalize())
	{
		Flat = FVector::ForwardVector;
	}
	const float MaxTurn = FMath::Min(50.0f + 22.0f * D + 25.0f * Relax, 85.0f);
	const float Sign = Rng.FRand() < 0.5f ? -1.0f : 1.0f;

	float Yaw = 0.0f;
	switch (Intent)
	{
	case EIntent::Carve: Yaw = Rng.FRandRange(28.0f, 50.0f + 15.0f * D) * static_cast<float>(LastTurnSign); break;
	case EIntent::Climb:
	case EIntent::Dive:  Yaw = Rng.FRandRange(-15.0f, 15.0f); break;
	case EIntent::Skim:  Yaw = Rng.FRandRange(-25.0f, 25.0f); break;
	case EIntent::Gap:   Yaw = Rng.FRandRange(-45.0f, 45.0f); break;
	case EIntent::Flow:
	default:             Yaw = Rng.FRandRange(8.0f, 38.0f + 10.0f * D) * Sign; break;
	}
	Yaw += Rng.FRandRange(-1.0f, 1.0f) * 60.0f * Relax;
	Yaw = FMath::Clamp(Yaw, -MaxTurn, MaxTurn);

	float Len = Rng.FRandRange(3800.0f, 5600.0f) + D * Rng.FRandRange(0.0f, 2400.0f);
	if (Intent == EIntent::Carve)
	{
		Len *= 0.9f;
	}
	Len *= FMath::Lerp(1.0f, Rng.FRandRange(0.7f, 1.3f), Relax);

	const FVector Dir = Flat.RotateAngleAxis(Yaw, FVector::UpVector);
	FVector C = Pp + Dir * Len;
	float Ground = 0.0f;
	if (!SurfaceZ(C, Ground))
	{
		return false;   // off the map
	}
	float PrevGround = 0.0f;
	if (!SurfaceZ(Pp, PrevGround))
	{
		PrevGround = static_cast<float>(Pp.Z) - 1000.0f;
	}
	const float PrevAgl = static_cast<float>(Pp.Z) - PrevGround;

	const float Half = GateHalfSize();
	const float MinAgl = Half + 150.0f;
	float Agl = 0.0f;
	switch (Intent)
	{
	case EIntent::Carve: Agl = Half + Rng.FRandRange(500.0f, 1200.0f); break;
	case EIntent::Climb: Agl = PrevAgl + Rng.FRandRange(700.0f, 1500.0f); break;
	case EIntent::Dive:  Agl = PrevAgl - Rng.FRandRange(700.0f, 1500.0f); break;
	case EIntent::Skim:  Agl = Half + Rng.FRandRange(180.0f, 400.0f); break;
	case EIntent::Gap:   Agl = Half + Rng.FRandRange(300.0f, 1100.0f); break;
	case EIntent::Flow:
	default:             Agl = Half + Rng.FRandRange(500.0f, 1500.0f); break;
	}
	Agl = FMath::Max(Agl, MinAgl) + Relax * Rng.FRandRange(0.0f, 2000.0f);
	Agl = FMath::Min(Agl, 5000.0f + 3000.0f * Relax);

	float Z = Ground + Agl;
	const float MaxUp = Len * (0.45f + 0.2f * Relax);
	const float MaxDown = Len * (0.60f + 0.2f * Relax);
	Z = FMath::Clamp(Z, static_cast<float>(Pp.Z) - MaxDown, static_cast<float>(Pp.Z) + MaxUp);
	if (Z - Ground < MinAgl)
	{
		return false;   // terrain rises faster than a sane climb
	}
	C.Z = Z;

	FVector F = (C - Pp).GetSafeNormal();
	FRotator R = F.Rotation();
	R.Pitch = FMath::Clamp(R.Pitch, -32.0f, 32.0f);
	R.Roll = FMath::Clamp(Yaw * 0.55f, -30.0f, 30.0f);   // bank into the turn
	F = R.Vector();
	const float TurnDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(FVector::DotProduct(Fp, F)), -1.0f, 1.0f)));
	if (TurnDeg > MaxTurn + 5.0f)
	{
		return false;   // hairpin
	}
	for (const FVector& H : History)
	{
		if (FVector::DistSquared(H, C) < FMath::Square(2200.0f))
		{
			return false;
		}
	}
	const FQuat Q = R.Quaternion();
	if (!BoxClear(C, Q, Half))
	{
		return false;
	}
	if (!SweepClear(C, C + F * 1400.0f, 110.0f))
	{
		return false;   // exit blocked
	}
	if (!CurveClear(Pp + Fp * 250.0f, Fp, C - F * 250.0f, F, 110.0f))
	{
		return false;   // flight line blocked
	}

	// ---- fun score ----
	float S = Rng.FRand() * 0.6f;
	if (SweepClear(Pp + Fp * 100.0f, C - F * 100.0f, 20.0f))
	{
		S += 0.5f;   // next gate visible from the last one
	}
	const FVector Right = Q.GetAxisY();
	const float Side = FMath::Min(ProbeDistance(C, Right, 3000.0f), ProbeDistance(C, -Right, 3000.0f));
	if (Side < 3000.0f)
	{
		S += (Intent == EIntent::Gap ? 1.6f : 0.7f) * FMath::Clamp(1.0f - (Side - Half) / 3000.0f, 0.0f, 1.0f);
	}
	const float FinalAgl = Z - Ground;
	S += (Intent == EIntent::Skim ? 1.2f : 0.4f) * FMath::Clamp(1.0f - (FinalAgl - MinAgl) / 1500.0f, 0.0f, 1.0f);
	if (Intent == EIntent::Climb)
	{
		S += 0.6f * FMath::Clamp((Z - static_cast<float>(Pp.Z)) / 800.0f, 0.0f, 1.0f);
	}
	else if (Intent == EIntent::Dive)
	{
		S += 0.6f * FMath::Clamp((static_cast<float>(Pp.Z) - Z) / 800.0f, 0.0f, 1.0f);
	}
	// Stay over the detailed part of the map.
	const float Home = static_cast<float>(FVector::Dist2D(C, SpawnPoint));
	S -= FMath::Max(0.0f, Home - 150000.0f) / 100000.0f;

	Out.Xf = FTransform(Q, C);
	Out.HalfSize = Half;
	Out.LegLength = static_cast<float>(FVector::Dist(C, Pp));
	Out.bStart = false;
	OutScore = S;
	return true;
}

bool AFpvRunDirector::GenerateGate(const FCourseGate& Prev, FCourseGate& Out)
{
	EIntent Intent = EIntent::Flow;
	if (CarveLeft > 0)
	{
		Intent = EIntent::Carve;
	}
	else
	{
		const float Roll = Rng.FRand() * 100.0f;
		if (Roll < 30.0f)      { Intent = EIntent::Flow; }
		else if (Roll < 50.0f) { Intent = EIntent::Carve; CarveLeft = Rng.RandRange(2, 3); LastTurnSign = Rng.FRand() < 0.5f ? -1 : 1; }
		else if (Roll < 62.0f) { Intent = EIntent::Climb; }
		else if (Roll < 74.0f) { Intent = EIntent::Dive; }
		else if (Roll < 88.0f) { Intent = EIntent::Skim; }
		else                   { Intent = EIntent::Gap; }
	}

	bool bFound = false;
	float BestScore_ = -1.0e9f;
	FCourseGate Best;
	int32 Valid = 0;
	for (int32 Attempt = 0; Attempt < 36 && Valid < 5; ++Attempt)
	{
		const float Relax = Attempt < 20 ? 0.0f : static_cast<float>(Attempt - 20) / 16.0f;
		const EIntent Try = Attempt < 14 ? Intent : EIntent::Flow;
		FCourseGate Cand;
		float CandScore = 0.0f;
		if (TryCandidate(Prev, Try, Relax, Cand, CandScore))
		{
			++Valid;
			if (CandScore > BestScore_)
			{
				BestScore_ = CandScore;
				Best = Cand;
				bFound = true;
			}
		}
	}
	if (!bFound)
	{
		// Dead end (wall of buildings, cliff, map edge): widest turns, bigger height range.
		for (int32 Attempt = 0; Attempt < 40 && !bFound; ++Attempt)
		{
			float CandScore = 0.0f;
			bFound = TryCandidate(Prev, Rng.FRand() < 0.5f ? EIntent::Gap : EIntent::Climb, 1.0f, Best, CandScore);
		}
	}
	if (!bFound)
	{
		// Last resort: climb out over the obstacle; gentle turns first, a wide (long) turn-around only if boxed in.
		++FallbackCount;
		const FVector Pp = Prev.Xf.GetLocation();
		const float Half = GateHalfSize();
		static const float Offs[] = { 0.0f, 30.0f, -30.0f, 60.0f, -60.0f, 90.0f, -90.0f, 120.0f, -120.0f, 150.0f, -150.0f, 180.0f };
		const int32 NumOffs = static_cast<int32>(UE_ARRAY_COUNT(Offs));
		for (int32 i = 0; i < NumOffs * 2 && !bFound; ++i)
		{
			const float Off = Offs[i % NumOffs];
			const bool bLong = i >= NumOffs;
			const float Leg = (FMath::Abs(Off) > 90.0f ? 6500.0f : 3500.0f) * (bLong ? 1.6f : 1.0f);
			const float Yaw = Prev.Xf.Rotator().Yaw + Off;
			const FRotator R(0.0f, Yaw, 0.0f);
			const FVector C = Pp + R.Vector() * Leg + FVector(0.0f, 0.0f, bLong ? 2500.0f : 1200.0f);
			float Ground = 0.0f;
			if (!SurfaceZ(C, Ground) || C.Z - Ground < Half + 150.0f)
			{
				continue;
			}
			if (BoxClear(C, R.Quaternion(), Half) && SweepClear(Pp, C, 80.0f))
			{
				Best.Xf = FTransform(R.Quaternion(), C);
				Best.HalfSize = Half;
				Best.LegLength = static_cast<float>(FVector::Dist(Pp, C));
				Best.bStart = false;
				bFound = true;
			}
		}
	}
	if (!bFound)
	{
		return false;
	}

	if (Intent == EIntent::Carve && CarveLeft > 0)
	{
		--CarveLeft;
	}
	const FVector Fp = Prev.Xf.GetUnitAxis(EAxis::X);
	const FVector F = Best.Xf.GetUnitAxis(EAxis::X);
	const float Turn = static_cast<float>(FVector::CrossProduct(Fp, F).Z);
	if (FMath::Abs(Turn) > 0.05f && Intent != EIntent::Carve)
	{
		LastTurnSign = Turn > 0.0f ? 1 : -1;
	}
	Out = Best;
	return true;
}

// ---- audio --------------------------------------------------------------------------------------

void AFpvRunDirector::PlayTones(const TArray<FVector2D>& Notes, float Volume)
{
	if (!GEngine || !GEngine->UseSound() || IsRunningDedicatedServer())
	{
		return;
	}
	constexpr int32 Rate = 44100;
	TArray<int16> Pcm;
	for (const FVector2D& Note : Notes)
	{
		const float Freq = static_cast<float>(Note.X);
		const float Dur = static_cast<float>(Note.Y);
		const int32 Count = FMath::Max(1, static_cast<int32>(Dur * Rate));
		for (int32 i = 0; i < Count; ++i)
		{
			const float T = static_cast<float>(i) / Rate;
			const float Attack = FMath::Min(1.0f, static_cast<float>(i) / (0.004f * Rate));
			const float Release = FMath::Min(1.0f, static_cast<float>(Count - i) / (0.012f * Rate));
			const float Env = Attack * Release * FMath::Exp(-2.5f * T / Dur);
			const float W = 6.2831853f * Freq * T;
			const float Sample = (FMath::Sin(W) * 0.75f + FMath::Sin(2.0f * W) * 0.15f) * Env * 0.55f;
			Pcm.Add(static_cast<int16>(FMath::Clamp(Sample * 32767.0f, -32767.0f, 32767.0f)));
		}
	}
	USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(this);
	if (!Wave)
	{
		return;
	}
	Wave->SetSampleRate(Rate);
	Wave->NumChannels = 1;
	Wave->Duration = static_cast<float>(Pcm.Num()) / Rate;
	Wave->SoundGroup = SOUNDGROUP_Default;
	Wave->bLooping = false;
	Wave->QueueAudio(reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16));
	UGameplayStatics::PlaySound2D(this, Wave, Volume);
	RecentSounds.Add(Wave);
	if (RecentSounds.Num() > 8)
	{
		RecentSounds.RemoveAt(0);
	}
}
