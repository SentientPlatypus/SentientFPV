// -FpvDemoCapture=run|war|free: autopilot + per-frame screenshots for README GIFs. See FpvDemoCapture.h.
#include "FpvDemoCapture.h"
#include "FpvDronePawn.h"
#include "FpvRunDirector.h"
#include "FpvWarDirector.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "UnrealClient.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "CollisionQueryParams.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace
{
	FVector Hermite(const FVector& P0, const FVector& T0, const FVector& P1, const FVector& T1, float U)
	{
		const float U2 = U * U, U3 = U2 * U;
		return P0 * (2 * U3 - 3 * U2 + 1) + T0 * (U3 - 2 * U2 + U) + P1 * (-2 * U3 + 3 * U2) + T1 * (U3 - U2);
	}

	FVector HermiteD(const FVector& P0, const FVector& T0, const FVector& P1, const FVector& T1, float U)
	{
		const float U2 = U * U;
		return P0 * (6 * U2 - 6 * U) + T0 * (3 * U2 - 4 * U + 1) + P1 * (-6 * U2 + 6 * U) + T1 * (3 * U2 - 2 * U);
	}
}

AFpvDemoCapture::AFpvDemoCapture()
{
	PrimaryActorTick.bCanEverTick = true;
	// After the pawn and the mode directors: the pose written here is what this frame renders.
	PrimaryActorTick.TickGroup = TG_PostPhysics;
}

bool AFpvDemoCapture::IsRequested()
{
	FString M;
	return FParse::Value(FCommandLine::Get(), TEXT("FpvDemoCapture="), M);
}

void AFpvDemoCapture::Bind(AFpvDronePawn* InPawn, const FString& InMode)
{
	Pawn = InPawn;
	Mode = InMode.Equals(TEXT("run"), ESearchCase::IgnoreCase) ? EMode::Run
		: InMode.Equals(TEXT("war"), ESearchCase::IgnoreCase) ? EMode::War : EMode::Free;
	OutDir = FPaths::ProjectSavedDir() / TEXT("DemoCapture") / InMode;
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoOut="), OutDir);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoWarm="), WarmFrames);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoFrames="), CaptureFrames);
	bIndoorOnly = FParse::Param(FCommandLine::Get(), TEXT("FpvDemoIndoor"));
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoMinFloor="), DemoMinFloor);
	bRoomCam = FParse::Param(FCommandLine::Get(), TEXT("FpvDemoRoomCam"));
	bSideCam = FParse::Param(FCommandLine::Get(), TEXT("FpvDemoSideCam"));
	bHeadOnCam = FParse::Param(FCommandLine::Get(), TEXT("FpvDemoHeadOnCam"));
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnDist="), HeadOnDist);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnFov="), HeadOnFov);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnFill="), HeadOnFill);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnZ="), HeadOnZ);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnSide="), HeadOnSide);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnKeySide="), HeadOnKeySide);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnKeyUp="), HeadOnKeyUp);
	FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnKeyFwd="), HeadOnKeyFwd);
	bHeadOnEV = FParse::Value(FCommandLine::Get(), TEXT("FpvDemoHeadOnEV="), HeadOnEV);
	{
		FString AimStr;
		if (FParse::Value(FCommandLine::Get(), TEXT("FpvDemoAim="), AimStr))
		{
			AimLimb = AimStr == TEXT("leg") ? 2 : (AimStr == TEXT("arm") ? 0 : (AimStr == TEXT("head") ? -1 : -2));
		}
	}
	float SpeedMs = 0.0f;
	MaxSpeed = Mode == EMode::Run ? 2600.0f : (Mode == EMode::War ? 3000.0f : 1800.0f);
	if (FParse::Value(FCommandLine::Get(), TEXT("FpvDemoSpeed="), SpeedMs) && SpeedMs > 1.0f)
	{
		MaxSpeed = SpeedMs * 100.0f;
	}
	else if (InPawn && InPawn->GetDroneChoice() == 1)
	{
		MaxSpeed *= FMath::Sqrt(InPawn->GetMicroScale());   // the Micro's top speed goes as sqrt(size)
	}
	IFileManager::Get().MakeDirectory(*OutDir, true);
	UE_LOG(LogTemp, Log, TEXT("FPV demo: %s, warm %d + %d frames at %.0f m/s -> %s"), *InMode, WarmFrames, CaptureFrames, MaxSpeed / 100.0f, *OutDir);
}

void AFpvDemoCapture::LogEvent(const FString& What)
{
	Events.Add(FString::Printf(TEXT("%d %s"), Shot, *What));
	UE_LOG(LogTemp, Log, TEXT("FPV demo: frame %d %s"), Shot, *What);
}

void AFpvDemoCapture::Capture()
{
	FScreenshotRequest::RequestScreenshot(OutDir / FString::Printf(TEXT("f_%05d.png"), Shot), false, false);
	++Shot;
}

bool AFpvDemoCapture::LineClear(const FVector& A, const FVector& B) const
{
	FHitResult Hit;
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvDemo), false, Pawn.Get());
	return !GetWorld()->SweepSingleByChannel(Hit, A, B, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(40.0f), Q);
}

bool AFpvDemoCapture::GroundZ(const FVector& P, float& OutZ) const
{
	FHitResult Hit;
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvDemo), false, Pawn.Get());
	if (GetWorld()->LineTraceSingleByChannel(Hit, FVector(P.X, P.Y, P.Z + 60000.0f), FVector(P.X, P.Y, P.Z - 60000.0f), ECC_Visibility, Q))
	{
		OutZ = static_cast<float>(Hit.ImpactPoint.Z);
		return true;
	}
	return false;
}

float AFpvDemoCapture::ClearAhead(const FVector& P, const FVector& Dir, float MaxDist) const
{
	FHitResult Hit;
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvDemo), false, Pawn.Get());
	if (GetWorld()->SweepSingleByChannel(Hit, P, P + Dir * MaxDist, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(150.0f), Q))
	{
		return Hit.Distance;
	}
	return MaxDist;
}

void AFpvDemoCapture::Drive(const FVector& Pos, const FVector& Vel, float Dt)
{
	AFpvDronePawn* P = Pawn.Get();
	const float V = static_cast<float>(Vel.Size());
	const FVector Dir = V > 1.0f ? Vel / V : P->GetActorForwardVector();
	const float Yaw = static_cast<float>(Dir.Rotation().Yaw);
	if (!bHavePose)
	{
		PrevYaw = Yaw;
		bHavePose = true;
	}
	// Coordinated turn: bank = atan(v * yaw rate / g), smoothed like a pilot's hands.
	const float YawRate = FMath::DegreesToRadians(FMath::FindDeltaAngleDegrees(PrevYaw, Yaw)) / FMath::Max(Dt, 1.0e-3f);
	PrevYaw = Yaw;
	const float Bank = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan(V * YawRate / 981.0f)), -65.0f, 65.0f);
	Roll = FMath::FInterpTo(Roll, Bank, Dt, 6.0f);
	// Nose down with speed so the 30 deg uptilted camera looks along the flight line (plus the climb / dive angle).
	const float FlightPitch = static_cast<float>(Dir.Rotation().Pitch);
	const float Pitch = FlightPitch - 32.0f * FMath::Clamp(V / 2500.0f, 0.0f, 1.0f);
	P->SetBenchPose(Pos, FRotator(Pitch, Yaw, Roll), Vel, Dt);
}

void AFpvDemoCapture::Hold(float Dt)
{
	AFpvDronePawn* P = Pawn.Get();
	if (Mode == EMode::Free || Mode == EMode::Run)
	{
		P->SetBenchPose(P->GetSpawnLocation(), FRotator(0.0f, P->GetSpawnRotation().Yaw, 0.0f), FVector::ZeroVector, Dt);
	}
}

void AFpvDemoCapture::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return;
	}
	const float Dt = FMath::Clamp(DeltaSeconds, 1.0e-3f, 0.1f);
	++Frame;
	if (Frame <= WarmFrames)
	{
		if (Mode != EMode::War)
		{
			Hold(Dt);
		}
		else if (AFpvWarDirector* W = P->GetWarDirector())
		{
			// Hover at the spawn until the contract and the streets are up.
			if (W->GetState() == EFpvWarState::Ready)
			{
				P->SetSimFrozen(true);
			}
		}
		return;
	}
	if (Frame == WarmFrames + 1)
	{
		P->SetSimFrozen(false);
	}
	switch (Mode)
	{
	case EMode::Run: TickRun(Dt); break;
	case EMode::War: TickWar(Dt); break;
	default: TickFree(Dt); break;
	}
	TickRoomCam(Dt);
	if (Shot < CaptureFrames)
	{
		Capture();
	}
	else if (Shot == CaptureFrames)
	{
		++Shot;
		FFileHelper::SaveStringToFile(FString::Join(Events, TEXT("\n")) + TEXT("\n"), *(OutDir / TEXT("events.txt")));
		UE_LOG(LogTemp, Log, TEXT("FPV demo: done, %d frames, %d events"), CaptureFrames, Events.Num());
	}
	else if (++Shot > CaptureFrames + 5)
	{
		// a few frames of slack so the last screenshot is written before exit
		FPlatformMisc::RequestExit(false);
	}
}

// ---- run: through every gate center -------------------------------------------------------------

void AFpvDemoCapture::TickRun(float Dt)
{
	AFpvDronePawn* P = Pawn.Get();
	AFpvRunDirector* R = P->GetRunDirector();
	if (!R || R->IsBuilding())
	{
		Hold(Dt);
		return;
	}
	TArray<FTransform> Gates;
	R->GetCourseGates(Gates);
	if (Path.Num() == 0)
	{
		if (Gates.Num() == 0)
		{
			Hold(Dt);
			return;
		}
		FWaypoint Start;
		Start.Pos = P->GetActorLocation();
		Start.Dir = (Gates[0].GetLocation() - Start.Pos).GetSafeNormal();
		Path.Add(Start);
	}
	// Append the gates the course has grown since last frame (the window only ever extends at the far end).
	int32 From = 0;
	if (Path.Num() > 1)
	{
		From = Gates.Num();
		for (int32 i = Gates.Num() - 1; i >= 0; --i)
		{
			if (FVector::DistSquared(Gates[i].GetLocation(), Path.Last().Pos) < 1.0f)
			{
				From = i + 1;
				break;
			}
		}
	}
	for (int32 i = From; i < Gates.Num(); ++i)
	{
		FWaypoint W;
		W.Pos = Gates[i].GetLocation();
		W.Dir = Gates[i].GetUnitAxis(EAxis::X);
		Path.Add(W);
	}
	if (R->GetGates() > LastGates)
	{
		LastGates = R->GetGates();
		LogEvent(FString::Printf(TEXT("gate %d"), LastGates));
	}
	Speed = FMath::FInterpConstantTo(Speed, MaxSpeed, Dt, 1500.0f);
	float Remaining = Speed * Dt;
	FVector Pos = P->GetActorLocation();
	FVector Tan = P->GetActorForwardVector();
	for (int32 Guard = 0; Guard < 64 && Remaining > 0.0f && Seg + 1 < Path.Num(); ++Guard)
	{
		const FWaypoint& A = Path[Seg];
		const FWaypoint& B = Path[Seg + 1];
		const float Chord = static_cast<float>(FVector::Dist(A.Pos, B.Pos));
		const FVector T0 = A.Dir * Chord, T1 = B.Dir * Chord;
		const float Step = FMath::Min(Remaining, 50.0f);
		const float DLen = FMath::Max(static_cast<float>(HermiteD(A.Pos, T0, B.Pos, T1, SegU).Size()), 1.0f);
		SegU += Step / DLen;
		Remaining -= Step;
		if (SegU >= 1.0f)
		{
			SegU -= 1.0f;
			++Seg;
			if (Seg + 1 >= Path.Num())
			{
				SegU = 0.0f;
				Pos = B.Pos;
				break;
			}
			continue;
		}
		Pos = Hermite(A.Pos, T0, B.Pos, T1, SegU);
		Tan = HermiteD(A.Pos, T0, B.Pos, T1, SegU).GetSafeNormal();
	}
	Drive(Pos, Tan * Speed, Dt);
}

// ---- war: real dives with the blade out ---------------------------------------------------------

void AFpvDemoCapture::TickWar(float Dt)
{
	AFpvDronePawn* P = Pawn.Get();
	AFpvWarDirector* W = P->GetWarDirector();
	if (!W)
	{
		return;
	}
	const EFpvWarState State = W->GetState();
	if (static_cast<int32>(State) != LastState)
	{
		if (State == EFpvWarState::Over)
		{
			LogEvent(TEXT("over"));
		}
		LastState = static_cast<int32>(State);
	}
	if (W->GetKills() > LastKills)
	{
		LogEvent(FString::Printf(TEXT("kill %d%s"), W->GetKills(), IndoorStage == 2 ? TEXT(" indoor") : TEXT("")));
	}
	LastKills = W->GetKills();
	P->SetDemoBlade(true);
	auto Restart = [&]()
	{
		P->ResetDrone();   // new contract straight away
		WarVel = FVector::ZeroVector;
		Speed = 0.0f;
		IndoorStage = 0;
		EntryPoint = FVector::ZeroVector;
		bDetonateSent = false;
		SetRoomCam(false, FVector::ZeroVector);
	};
	if (State == EFpvWarState::Over)
	{
		if (W->IsBlastCamActive() && BlastHold < 3.2f)
		{
			BlastHold += Dt;   // watch the explosion before the next contract
			return;
		}
		BlastHold = 0.0f;
		Restart();
		return;
	}
	BlastHold = 0.0f;
	if (State == EFpvWarState::Strike || P->IsSimFrozen())
	{
		// hitstop: the director holds the quad and re-launches it over the next target
		WarVel = FVector::ZeroVector;
		Speed = 700.0f;
		IndoorStage = 0;   // (the room camera stays on through the hitstop)
		bWasStrike = true;
		bDetonateSent = false;
		EntryPoint = FVector::ZeroVector;
		return;
	}
	if (bWasStrike && bRoomCamOn)
	{
		SetRoomCam(false, FVector::ZeroVector);   // re-launched: back to the FPV view
	}
	bWasStrike = false;
	FVector Center, Extent;
	FQuat Rot;
	EFpvWarKind Kind;
	if (!W->GetTarget(Center, Extent, Rot, Kind))
	{
		return;
	}
	int32 Floor = 0;
	const bool bIndoor = W->IsTargetIndoor(Floor);
	if (bIndoorOnly && IndoorStage == 0 && (!bIndoor || Floor < DemoMinFloor || (Speed < 1.0f && FVector::Dist2D(P->GetActorLocation(), Center) > 40000.0f)))
	{
		// -FpvDemoIndoor: re-roll until the target is inside a building and within ~400 m of the quad
		Restart();
		return;
	}
	const FVector Loc = P->GetActorLocation();
	FVector Aim = Center;
	float Cruise = MaxSpeed;
	float Turn = 140.0f;
	if (bIndoor)
	{
		// Window entry: line up 25 m out on the window's axis, thread the opening head-on at entry speed, then
		// take the target inside.
		FVector Point, Normal;
		if (EntryPoint.IsZero() && W->GetTargetWindow(Point, Normal))
		{
			EntryPoint = Point;
			EntryNormal = Normal.GetSafeNormal();
		}
		const FVector Approach = EntryPoint + EntryNormal * 2500.0f;
		if (IndoorStage == 0)
		{
			Aim = Approach;
			if (FVector::Dist2D(Loc, Approach) > 3000.0f)
			{
				float Ground = static_cast<float>(Approach.Z);
				GroundZ(Loc + (Approach - Loc).GetSafeNormal2D() * 3000.0f, Ground);
				Aim.Z = FMath::Max(static_cast<float>(Approach.Z), Ground + 3000.0f);
			}
			else
			{
				Cruise = 2000.0f;
				Turn = 220.0f;
			}
			if (FVector::Dist(Loc, Approach) < 500.0f)
			{
				IndoorStage = 1;
				LogEvent(TEXT("window approach"));
				if (bHeadOnCam)
				{
					SetHeadOnCam(true);
				}
				else if (bRoomCam)
				{
					SetRoomCam(true, Center);
				}
			}
		}
		if (IndoorStage == 1)
		{
			Aim = EntryPoint - EntryNormal * 400.0f;
			Cruise = 1400.0f;
			Turn = 300.0f;
			if (FVector::DotProduct(Loc - (EntryPoint - EntryNormal * 80.0f), EntryNormal) < 0.0f)
			{
				IndoorStage = 2;
				LogEvent(TEXT("window pass"));
				if (bRoomCamOn && !bHeadOnMode)
				{
					CutRoomCamToTarget(Center);
				}
			}
		}
		if (IndoorStage == 2)
		{
			Aim = Center;
			Cruise = 1200.0f;
			Turn = 400.0f;
		}
	}
	else if (FVector::Dist2D(Loc, Center) > 3500.0f)
	{
		// Cruise high over the streets toward the target like a real strike drone, then a steep terminal dive
		// (clears the crowd around it).
		float Ground = static_cast<float>(Center.Z);
		GroundZ(Loc + (Center - Loc).GetSafeNormal2D() * 3000.0f, Ground);
		Aim = FVector(Center.X, Center.Y, FMath::Max(static_cast<float>(Center.Z) + 3500.0f, Ground + 3000.0f));
	}
	else if (FVector::Dist(Loc, Center) > 1500.0f && !LineClear(Loc, Center))
	{
		Aim = Center + FVector(0.0f, 0.0f, 3500.0f);   // climb over whatever is in the way, then dive
	}
	else
	{
		Turn = 400.0f;   // terminal phase: the strike lands
	}
	if (bSideCam && Kind == EFpvWarKind::Person && !bIndoor)
	{
		if (!bRoomCamOn && FVector::Dist(Loc, Center) < 1600.0f)
		{
			StartSideCam(Center, Loc);
		}
		else if (bSideMode)
		{
			RoomTarget = Center;
		}
	}
	if (AimLimb != -2 && Kind == EFpvWarKind::Person && !bIndoor && FVector::Dist(Loc, Center) < 3000.0f)
	{
		FVector LimbPt;
		if (W->GetTargetLimbPoint(AimLimb, LimbPt))
		{
			Aim = LimbPt;
			Turn = 450.0f;
		}
	}
	FVector VLoc;
	FQuat VRot;
	if (W->GetTargetVehicle(VLoc, VRot) && FVector::Dist2D(Loc, Center) < 4000.0f)
	{
		// Person in a car: come down beside the car and go in through the side window at chest height.
		FVector Side = VRot.GetRightVector();
		if (FVector::DotProduct(Loc - VLoc, Side) < 0.0)
		{
			Side = -Side;
		}
		const FVector Chest(Center.X, Center.Y, VLoc.Z + 104.0f);
		const float Lat = static_cast<float>(FVector::DotProduct(Loc - Chest, Side));
		const float Along = static_cast<float>(FVector::DotProduct(Loc - Chest, VRot.GetForwardVector()));
		if (Lat > 200.0f && FMath::Abs(Along) < 120.0f + Lat * 0.25f && FMath::Abs(Loc.Z - Chest.Z) < 60.0f + Lat * 0.2f)
		{
			Aim = Chest;
			Cruise = 1400.0f;
			Turn = 420.0f;
		}
		else
		{
			Aim = Chest + Side * 900.0f;
			Cruise = 1500.0f;
			Turn = 280.0f;
		}
	}
	else if (Kind != EFpvWarKind::Person && !bIndoor && !bDetonateSent && FVector::Dist(Loc, Center) < 450.0f)
	{
		// Vehicles only die to the detonator: dive in and blow it a few metres out.
		P->RequestDetonate();
		bDetonateSent = true;
		LogEvent(TEXT("detonate"));
	}
	const FVector Want = (Aim - Loc).GetSafeNormal();
	FVector Dir = WarVel.IsNearlyZero() ? P->GetActorForwardVector() : WarVel.GetSafeNormal();
	const float TurnDeg = Turn * Dt;
	const float Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(FVector::DotProduct(Dir, Want)), -1.0f, 1.0f)));
	Dir = Angle <= TurnDeg ? Want : FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Dir, Want), TurnDeg / Angle).RotateVector(Dir);
	Speed = FMath::FInterpConstantTo(Speed, Cruise, Dt, 1800.0f);
	WarVel = Dir.GetSafeNormal() * Speed;
	Drive(Loc + WarVel * Dt, WarVel, Dt);
}

void AFpvDemoCapture::SetRoomCam(bool bOn, const FVector& Target)
{
	AFpvDronePawn* P = Pawn.Get();
	APlayerController* PC = P ? Cast<APlayerController>(P->GetController()) : nullptr;
	if (!PC || bOn == bRoomCamOn)
	{
		return;
	}
	bRoomCamOn = bOn;
	bSideMode = false;
	if (!bOn)
	{
		bHeadOnMode = false;
		if (UPointLightComponent* L = HeadOnLight.Get())
		{
			L->SetVisibility(false);
		}
	}
	P->SetDemoSpectator(bOn);
	// Slow motion while the room camera is on, for the window break and the hit.
	GetWorld()->GetWorldSettings()->SetTimeDilation(bOn ? 0.4f : 1.0f);
	if (!bOn)
	{
		PC->SetViewTarget(P);
		LogEvent(TEXT("roomcam off"));
		return;
	}
	// Inside the room just behind and beside the target, looking back out at the window: the target in the
	// foreground, the quad breaking in and coming straight at the lens.
	const FVector Plane = EntryPoint - EntryNormal * 80.0f;
	const FVector Side = FVector::CrossProduct(EntryNormal, FVector::UpVector).GetSafeNormal();
	FVector Back = (Target - Plane).GetSafeNormal2D();
	if (Back.IsNearlyZero())
	{
		Back = -EntryNormal.GetSafeNormal2D();
	}
	RoomTarget = Target;
	const FVector Start = Target + FVector(0.0f, 0.0f, 40.0f);
	FVector Want = Start + Back * 220.0f + Side * 110.0f;
	// Stay close to the window (so the quad is big in frame as it breaks through), and not far off its axis.
	{
		const float Depth = static_cast<float>(FVector::DotProduct(Want - Plane, -EntryNormal.GetSafeNormal2D()));
		if (Depth > 300.0f)
		{
			Want -= -EntryNormal.GetSafeNormal2D() * (Depth - 300.0f);
		}
		const float Lat = static_cast<float>(FVector::DotProduct(Want - Plane, Side));
		Want -= Side * (Lat - FMath::Clamp(Lat, -180.0f, 180.0f));
	}
	FHitResult Hit;
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvDemo), false, P);
	if (GetWorld()->SweepSingleByChannel(Hit, Start, Want, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(25.0f), Q))
	{
		Want = Start + (Want - Start).GetSafeNormal() * FMath::Max(0.0f, Hit.Distance - 40.0f);
	}
	const FVector In = -EntryNormal.GetSafeNormal2D();
	const FRotator CamRot = (Plane - Want).Rotation();
	if (!RoomCam.IsValid())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		RoomCam = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), Want, CamRot, Params);
		if (RoomCam.IsValid())
		{
			RoomCam->GetCameraComponent()->SetFieldOfView(70.0f);
			RoomCam->GetCameraComponent()->bConstrainAspectRatio = false;
		}
	}
	if (ACameraActor* Cam = RoomCam.Get())
	{
		Cam->SetActorLocationAndRotation(Want, CamRot);
		PC->SetViewTarget(Cam);
	}
	LogEvent(FString::Printf(TEXT("roomcam on (%.0f cm into the room)"), static_cast<float>(FVector::DotProduct(Want - Plane, In))));
}

// Second cut of the room camera: now the quad is inside, put the lens a couple of metres from the target on the window
// side, so the last second is the quad flying at the target.
// -FpvDemoHeadOnCam: splash framing. Put the lens inside the room on the entry window's axis, HeadOnDist cm in from
// the glass, looking straight back out through the window, so the quad breaks in and flies head-on at the lens.
void AFpvDemoCapture::SetHeadOnCam(bool bOn)
{
	AFpvDronePawn* P = Pawn.Get();
	APlayerController* PC = P ? Cast<APlayerController>(P->GetController()) : nullptr;
	if (!PC || bOn == bRoomCamOn)
	{
		return;
	}
	bRoomCamOn = bOn;
	bHeadOnMode = bOn;
	bSideMode = false;
	P->SetDemoSpectator(bOn);
	GetWorld()->GetWorldSettings()->SetTimeDilation(bOn ? 0.25f : 1.0f);
	if (!bOn)
	{
		PC->SetViewTarget(P);
		if (UPointLightComponent* L = HeadOnLight.Get())
		{
			L->SetVisibility(false);
		}
		LogEvent(TEXT("headon off"));
		return;
	}
	const FVector Out = EntryNormal.GetSafeNormal();      // window normal, pointing out of the building
	const FVector Plane = EntryPoint - Out * 80.0f;       // the glass plane
	// No obstruction pull-back here: the window glass itself blocks visibility sweeps, which pushed the lens outside.
	const FVector SideDir = FVector::CrossProduct(FVector::UpVector, Out).GetSafeNormal2D();   // camera right when looking out
	const FVector Want = Plane - Out * HeadOnDist + FVector(0.0f, 0.0f, HeadOnZ) + SideDir * HeadOnSide;
	HeadOnWindow = Plane;
	RoomTarget = Plane;
	const FRotator CamRot = (Plane - Want).Rotation();
	if (!RoomCam.IsValid())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		RoomCam = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), Want, CamRot, Params);
	}
	if (ACameraActor* Cam = RoomCam.Get())
	{
		Cam->GetCameraComponent()->bConstrainAspectRatio = false;
		Cam->GetCameraComponent()->SetFieldOfView(HeadOnFov);
		Cam->SetActorLocationAndRotation(Want, CamRot);
		PC->SetViewTarget(Cam);
		if (bHeadOnEV)
		{
			UCameraComponent* CC = Cam->GetCameraComponent();
			CC->PostProcessBlendWeight = 1.0f;
			CC->PostProcessSettings.bOverride_AutoExposureBias = true;
			CC->PostProcessSettings.AutoExposureBias = HeadOnEV;
		}
		if (HeadOnFill > 0.0f)
		{
			UPointLightComponent* L = HeadOnLight.Get();
			if (!L)
			{
				L = NewObject<UPointLightComponent>(Cam);
				L->SetMobility(EComponentMobility::Movable);
				L->SetIntensityUnits(ELightUnits::Candelas);
				L->SetAttenuationRadius(900.0f);
				L->SetSourceRadius(20.0f);
				L->SetCastShadows(false);
				L->SetLightColor(FLinearColor(1.0f, 0.95f, 0.88f));
				L->RegisterComponent();
				L->AttachToComponent(Cam->GetRootComponent(), FAttachmentTransformRules::SnapToTargetNotIncludingScale);
				HeadOnLight = L;
			}
			L->SetIntensity(HeadOnFill);
			L->SetRelativeLocation(FVector(HeadOnKeyFwd, HeadOnKeySide, HeadOnKeyUp));
			L->SetVisibility(true);
		}
	}
	LogEvent(FString::Printf(TEXT("headon on (%.0f cm into the room, fov %.0f, fill %.0f)"), static_cast<float>(FVector::DotProduct(Plane - Want, Out)), HeadOnFov, HeadOnFill));
}

void AFpvDemoCapture::CutRoomCamToTarget(const FVector& Target)
{
	ACameraActor* Cam = RoomCam.Get();
	if (!Cam)
	{
		return;
	}
	const FVector Plane = EntryPoint - EntryNormal * 80.0f;
	FVector Toward = (Plane - Target).GetSafeNormal2D();
	if (Toward.IsNearlyZero())
	{
		Toward = EntryNormal.GetSafeNormal2D();
	}
	const FVector Side = FVector::CrossProduct(Toward, FVector::UpVector).GetSafeNormal();
	const FVector Start = Target + FVector(0.0f, 0.0f, 50.0f);
	FVector Want = Start + Toward * FMath::Min(300.0f, static_cast<float>(FVector::Dist2D(Plane, Target)) * 0.6f) + Side * 130.0f;
	FHitResult Hit;
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvDemo), false, Pawn.Get());
	if (GetWorld()->SweepSingleByChannel(Hit, Start, Want, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(25.0f), Q))
	{
		Want = Start + (Want - Start).GetSafeNormal() * FMath::Max(0.0f, Hit.Distance - 40.0f);
	}
	RoomTarget = Target;
	const FVector Focus = FMath::Lerp(Target, Pawn->GetActorLocation(), 0.5f);
	Cam->SetActorLocationAndRotation(Want, (Focus - Want).Rotation());
	LogEvent(TEXT("roomcam cut to target"));
}

void AFpvDemoCapture::StartSideCam(const FVector& Target, const FVector& DroneLoc)
{
	AFpvDronePawn* P = Pawn.Get();
	APlayerController* PC = P ? Cast<APlayerController>(P->GetController()) : nullptr;
	if (!PC || bRoomCamOn)
	{
		return;
	}
	const FVector Along = (Target - DroneLoc).GetSafeNormal2D();
	const FVector Side = FVector::CrossProduct(Along.IsNearlyZero() ? FVector::ForwardVector : Along, FVector::UpVector).GetSafeNormal();
	SideOffset = Side * 420.0f - Along * 120.0f + FVector(0.0f, 0.0f, 90.0f);
	FVector Want = Target + SideOffset;
	FHitResult Hit;
	FCollisionQueryParams Q(SCENE_QUERY_STAT(FpvDemo), false, P);
	if (GetWorld()->SweepSingleByChannel(Hit, Target, Want, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(25.0f), Q))
	{
		SideOffset = (Want - Target).GetSafeNormal() * FMath::Max(120.0f, Hit.Distance - 40.0f);
		Want = Target + SideOffset;
	}
	bRoomCamOn = true;
	bSideMode = true;
	RoomTarget = Target;
	P->SetDemoSpectator(true);
	GetWorld()->GetWorldSettings()->SetTimeDilation(0.4f);
	if (!RoomCam.IsValid())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		RoomCam = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), Want, FRotator::ZeroRotator, Params);
		if (RoomCam.IsValid())
		{
			RoomCam->GetCameraComponent()->SetFieldOfView(70.0f);
			RoomCam->GetCameraComponent()->bConstrainAspectRatio = false;
		}
	}
	if (ACameraActor* Cam = RoomCam.Get())
	{
		Cam->SetActorLocationAndRotation(Want, (Target - Want).Rotation());
		PC->SetViewTarget(Cam);
	}
	LogEvent(TEXT("sidecam on"));
}

void AFpvDemoCapture::TickRoomCam(float Dt)
{
	ACameraActor* Cam = RoomCam.Get();
	const AFpvDronePawn* P = Pawn.Get();
	if (!bRoomCamOn || !Cam || !P)
	{
		return;
	}
	if (bHeadOnMode)
	{
		// Keep the quad centred while it is still in front of the lens; once it passes, hold the last framing.
		const FVector Out = EntryNormal.GetSafeNormal();
		const FVector D = P->GetActorLocation() - Cam->GetActorLocation();
		if (FVector::DotProduct(D, Out) > 40.0f)
		{
			Cam->SetActorRotation(D.Rotation());
		}
		if (Shot % 3 == 0)
		{
			const FVector SideDir = FVector::CrossProduct(FVector::UpVector, Out).GetSafeNormal2D();
			const FRotator R = P->GetActorRotation();
			LogEvent(FString::Printf(TEXT("headon shot %d drone rel out=%.0f side=%.0f dz=%.0f dist=%.0f pitch=%.0f yaw=%.0f roll=%.0f fwd.out=%.2f"),
				Shot, FVector::DotProduct(D, Out), FVector::DotProduct(D, SideDir), D.Z, D.Size(), R.Pitch, R.Yaw, R.Roll,
				FVector::DotProduct(P->GetActorForwardVector(), Out)));
		}
		return;
	}
	if (bSideMode)
	{
		Cam->SetActorLocation(FMath::VInterpTo(Cam->GetActorLocation(), RoomTarget + SideOffset, Dt, 2.5f));
		Cam->SetActorRotation(FMath::RInterpTo(Cam->GetActorRotation(), (RoomTarget - Cam->GetActorLocation()).Rotation(), Dt, 9.0f));
		return;
	}
	// Pan with the quad like a camera operator (it is the subject), never snapping.
	const FVector Focus = FMath::Lerp(RoomTarget, P->GetActorLocation(), 0.7f);   // keep the target in the frame too
	const FRotator Want = (Focus - Cam->GetActorLocation()).Rotation();
	Cam->SetActorRotation(FMath::RInterpTo(Cam->GetActorRotation(), Want, Dt, 7.0f));
}

// ---- free: smooth scenic line -------------------------------------------------------------------

void AFpvDemoCapture::TickFree(float Dt)
{
	AFpvDronePawn* P = Pawn.Get();
	if (FreeClock == 0.0f)
	{
		FreePos = P->GetActorLocation();
		FreeYaw = P->GetSpawnRotation().Yaw;
		// start already flying, at the cruise height (no take-off in the clip)
		float Z0 = static_cast<float>(FreePos.Z);
		GroundZ(FreePos, Z0);
		FreeZ = FMath::Max(static_cast<float>(FreePos.Z), Z0 + 1600.0f);
		FreePos.Z = FreeZ;
		Speed = MaxSpeed * 0.8f;
		// start on the most open heading around the spawn
		float Best = -1.0f;
		for (int32 i = 0; i < 12; ++i)
		{
			const float Y = FreeYaw + i * 30.0f;
			const float C = ClearAhead(FreePos + FVector(0, 0, 800.0f), FRotator(0.0f, Y, 0.0f).Vector(), 20000.0f) - (i == 0 ? 0.0f : 500.0f);
			if (C > Best)
			{
				Best = C;
				FreeYaw = Y;
			}
		}
	}
	FreeClock += Dt;
	Speed = FMath::FInterpConstantTo(Speed, MaxSpeed, Dt, 900.0f);
	FVector Fwd = FRotator(0.0f, FreeYaw, 0.0f).Vector();
	// Steer: lazy S-curve, plus a turn away from anything within ~4 s ahead.
	const float Ahead = ClearAhead(FreePos, Fwd, 7000.0f);
	if (Ahead < 7000.0f && FMath::IsNearlyZero(TurnBias))
	{
		const float L = ClearAhead(FreePos, FRotator(0.0f, FreeYaw - 35.0f, 0.0f).Vector(), 7000.0f);
		const float Rr = ClearAhead(FreePos, FRotator(0.0f, FreeYaw + 35.0f, 0.0f).Vector(), 7000.0f);
		TurnBias = L > Rr ? -1.0f : 1.0f;
	}
	else if (Ahead >= 7000.0f)
	{
		TurnBias = 0.0f;
	}
	const float YawRate = 14.0f * FMath::Sin(FreeClock * 0.55f) + TurnBias * 40.0f;
	FreeYaw += YawRate * Dt;
	Fwd = FRotator(0.0f, FreeYaw, 0.0f).Vector();
	// Height: ~16 m over the highest ground / roof in the next ~4 s, eased; climb harder when something is close ahead.
	float Top = -1.0e9f;
	for (int32 i = 0; i <= 8; ++i)
	{
		float Z;
		if (GroundZ(FreePos + Fwd * (i * Speed * 0.5f + 300.0f), Z))
		{
			Top = FMath::Max(Top, Z);
		}
	}
	if (Top > -1.0e8f)
	{
		const float Want = Top + 1600.0f;
		const float Rate = Want > FreeZ ? 900.0f : 250.0f;
		FreeZ = FMath::FInterpConstantTo(FreeZ, Want, Dt, Rate);
	}
	if (Ahead < 3000.0f)
	{
		FreeZ += 1200.0f * Dt;
	}
	const FVector Next(FreePos.X + Fwd.X * Speed * Dt, FreePos.Y + Fwd.Y * Speed * Dt, FreeZ);
	const FVector Vel = (Next - FreePos) / Dt;
	FreePos = Next;
	Drive(FreePos, Vel, Dt);
}
