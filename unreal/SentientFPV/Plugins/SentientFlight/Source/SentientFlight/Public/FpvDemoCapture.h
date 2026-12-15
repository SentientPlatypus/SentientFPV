#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FpvDemoCapture.generated.h"

class AFpvDronePawn;

/**
 * -FpvDemoCapture=run|war|free: hands-off autopilot + frame capture for README GIFs (no radio needed).
 *
 *   run   follows the generated Run Mode course through every gate center (Hermite curves along each gate's axis)
 *   war   real target strikes with the blade out: high cruise and a steep terminal dive on street targets; indoor
 *         targets are taken through a window (line up on its axis, thread it head-on, then the target inside).
 *         -FpvDemoIndoor re-rolls contracts until the target is indoors; -FpvDemoRoomCam cuts to a third-person camera
 *         inside the target's room (looking out at the window) for the last ~2 s: the quad breaking in and the hit.
 *   free  smooth low scenic line over the map: terrain / roof following, turns away from obstacles ahead
 *
 * Holds the quad at the spawn for -FpvDemoWarm= frames (shaders, streaming, course build), then writes
 * -FpvDemoFrames= screenshots (PNG, f_00000.png ...) to -FpvDemoOut= and exits. Run it with a fixed timestep
 * (-BENCHMARK -FPS=30) so every captured frame is exactly 1/30 s of game time. Gate passes and kills are logged
 * per frame to events.txt in the same folder. Personal bests are never written while it runs.
 */
UCLASS(NotPlaceable, Transient)
class SENTIENTFLIGHT_API AFpvDemoCapture : public AActor
{
	GENERATED_BODY()

public:
	AFpvDemoCapture();

	virtual void Tick(float DeltaSeconds) override;

	void Bind(AFpvDronePawn* InPawn, const FString& InMode);

	/** True when the command line asks for a demo capture (used to skip saving personal bests). */
	static bool IsRequested();

private:
	enum class EMode : uint8 { Run, War, Free };

	struct FWaypoint
	{
		FVector Pos = FVector::ZeroVector;
		FVector Dir = FVector::ForwardVector;
	};

	void TickRun(float Dt);
	void TickWar(float Dt);
	void TickFree(float Dt);

	/** Pose the quad like a real one at this velocity: nose down with speed, banked into the turn. */
	void Drive(const FVector& Pos, const FVector& Vel, float Dt);
	void Hold(float Dt);
	void Capture();
	void LogEvent(const FString& What);
	void SetRoomCam(bool bOn, const FVector& Target);
	void TickRoomCam(float Dt);
	void CutRoomCamToTarget(const FVector& Target);
	/** -FpvDemoSideCam: third-person camera a few metres beside an outdoor person target, slow motion, tracking it. */
	void StartSideCam(const FVector& Target, const FVector& DroneLoc);
	/** -FpvDemoHeadOnCam (splash shots): camera inside the room on the window axis, looking straight back out at the
	 *  window, so the quad comes through the glass head-on toward the lens. Tracks the quad; slow motion. */
	void SetHeadOnCam(bool bOn);

	bool LineClear(const FVector& A, const FVector& B) const;
	bool GroundZ(const FVector& P, float& OutZ) const;
	float ClearAhead(const FVector& P, const FVector& Dir, float MaxDist) const;

	TWeakObjectPtr<AFpvDronePawn> Pawn;
	EMode Mode = EMode::Free;
	FString OutDir;
	int32 WarmFrames = 150;
	int32 CaptureFrames = 300;
	int32 Frame = 0;
	int32 Shot = 0;
	float Speed = 0.0f;
	float MaxSpeed = 2500.0f;
	float Roll = 0.0f;
	float PrevYaw = 0.0f;
	bool bHavePose = false;
	TArray<FString> Events;

	// run
	TArray<FWaypoint> Path;
	int32 Seg = 0;
	float SegU = 0.0f;
	int32 LastGates = 0;

	// war
	FVector WarVel = FVector::ZeroVector;
	int32 LastKills = 0;
	/** Indoor strike: 0 approach (25 m out on the window axis), 1 threading the window, 2 inside. */
	int32 IndoorStage = 0;
	FVector EntryPoint = FVector::ZeroVector;
	FVector EntryNormal = FVector::ForwardVector;
	bool bIndoorOnly = false;
	/** -FpvDemoMinFloor=N: with -FpvDemoIndoor, also re-roll indoor targets below floor N (splash shots want a high window with the city behind). */
	int32 DemoMinFloor = 0;
	/** -FpvDemoRoomCam: cut to a camera inside the target's room for the window break and the strike. */
	bool bRoomCam = false;
	bool bHeadOnCam = false;
	bool bHeadOnMode = false;
	/** -FpvDemoHeadOnDist= cm from the window plane into the room (default 230). */
	float HeadOnDist = 230.0f;
	/** -FpvDemoHeadOnFov= horizontal FOV in degrees (default 55). */
	float HeadOnFov = 55.0f;
	/** -FpvDemoHeadOnFill= candela of the capture-only fill light at the lens (default 0 = off). */
	float HeadOnFill = 0.0f;
	/** -FpvDemoHeadOnZ= cm added to the lens height (negative = lower, looking up at the quad). */
	float HeadOnZ = 0.0f;
	/** -FpvDemoHeadOnSide= cm sideways offset of the lens along the window (camera right). */
	float HeadOnSide = 0.0f;
	/** -FpvDemoHeadOnKeySide= / -FpvDemoHeadOnKeyUp= / -FpvDemoHeadOnKeyFwd=: fill light offset from the lens, cm
	 *  (camera right, up, toward the window). Defaults 0 = light at the lens. */
	float HeadOnKeySide = 0.0f;
	float HeadOnKeyUp = 0.0f;
	float HeadOnKeyFwd = 0.0f;
	/** -FpvDemoHeadOnEV=: if set, capture-only exposure bias on the head-on camera (negative = darker, keeps black black). */
	float HeadOnEV = 0.0f;
	bool bHeadOnEV = false;
	FVector HeadOnWindow = FVector::ZeroVector;
	bool bRoomCamOn = false;
	bool bWasStrike = false;
	/** War: detonator already pressed on this vehicle run (until the next re-launch / contract). */
	bool bDetonateSent = false;
	/** -FpvDemoAim=leg|arm|head: the strike goes for that body part (-2 = torso, the default). */
	int32 AimLimb = -2;
	bool bSideCam = false;
	/** Seconds the autopilot lingers on the blast camera after a detonation ends the contract. */
	float BlastHold = 0.0f;
	bool bSideMode = false;
	FVector SideOffset = FVector::ZeroVector;
	FVector RoomTarget = FVector::ZeroVector;
	TWeakObjectPtr<class ACameraActor> RoomCam;
	TWeakObjectPtr<class UPointLightComponent> HeadOnLight;
	int32 LastState = -1;

	// free
	float FreeYaw = 0.0f;
	float FreeZ = 0.0f;
	float FreeClock = 0.0f;
	float TurnBias = 0.0f;
	FVector FreePos = FVector::ZeroVector;
};
