// Realistic-mode render upgrade, driven by UFpvDisplaySubsystem (game / PIE worlds).
//
//  - ACES-style filmic tonemapper (r.ToneMapperFilm 1) + calibrated film curve, exposure bounds
//  - emissive bloom tuned per quality preset
//  - ambient occlusion (SSAO/GTAO where the renderer uses it + Lumen short-range AO) per preset
//  - soft sun shadows: sun LightSourceAngle raised to >= 1.2 deg (overcast maps keep their larger angle),
//    VSM SMRT softness per preset, contact shadows
//  - volumetric fog on ExponentialHeightFog, off LOW / subtle MEDIUM / full HIGH+EPIC
//  - planar reflections on water: a SceneCapture2D mirrored across the dominant horizontal water plane renders
//    into a render target that M_FpvWater samples in screen space (r.SupportGlobalClipPlane is not enabled in
//    this project, so APlanarReflection is not an option without touching DefaultEngine.ini). HIGH / EPIC only.
//
// Stylized mode keeps its own grade: the filmic overrides are switched off while it is active.

#include "FpvDisplaySubsystem.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Materials/Material.h"
#include "Math/PerspectiveMatrix.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"

namespace
{
	void FpvSetCVar(const TCHAR* Name, int32 Value)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			CVar->Set(Value, ECVF_SetByCode);
		}
	}
	void FpvSetCVarF(const TCHAR* Name, float Value)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			CVar->Set(Value, ECVF_SetByCode);
		}
	}

	bool FpvIsWaterMaterial(const UMaterialInterface* M)
	{
		if (!M)
		{
			return false;
		}
		const UMaterial* Base = M->GetMaterial();
		return Base && Base->GetName() == TEXT("M_FpvWater");
	}
}

void UFpvDisplaySubsystem::InitRenderUpgrade()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	bRenderUpgradeInit = true;
	RenderVolume = nullptr;
	PlanarCapture = nullptr;
	PlanarTarget = nullptr;
	WaterPrims.Reset();
	WaterMids.Reset();
	SunLight = nullptr;
	HeightFog = nullptr;
	bSavedSunAngle = false;
	bPlanarBound = false;
	PlanarWaterZ = 0.0f;
	RenderScanCountdown = 0.0f;

	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TInlineComponentArray<USceneComponent*> Comps(*It);
		for (USceneComponent* C : Comps)
		{
			if (!SunLight.IsValid())
			{
				if (UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(C))
				{
					SunLight = Sun;
				}
			}
			if (!HeightFog.IsValid())
			{
				if (UExponentialHeightFogComponent* Fog = Cast<UExponentialHeightFogComponent>(C))
				{
					HeightFog = Fog;
				}
			}
		}
	}
	FindWater();
	ApplyRenderUpgrade();
}

void UFpvDisplaySubsystem::FindWater()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	WaterPrims.Reset();
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TInlineComponentArray<UMeshComponent*> Meshes(*It);
		for (UMeshComponent* Comp : Meshes)
		{
			if (!Comp)
			{
				continue;
			}
			bool bWater = false;
			for (int32 Slot = 0; Slot < Comp->GetNumMaterials(); ++Slot)
			{
				if (FpvIsWaterMaterial(Comp->GetMaterial(Slot)))
				{
					bWater = true;
					break;
				}
			}
			if (bWater)
			{
				WaterPrims.Add(Comp);
			}
		}
	}
	bPlanarBound = false;
}

void UFpvDisplaySubsystem::ApplyRenderUpgrade()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const bool bRealistic = RenderStyle == 0;
	const int32 Q = QualityLevel;   // 0 LOW, 1 MEDIUM, 2 HIGH, 3 EPIC

	// ---- tonemapper: filmic (ACES-like) curve in Realistic, engine default kept for Stylized
	FpvSetCVar(TEXT("r.ToneMapperFilm"), bRealistic ? 1 : 0);

	// ---- AO quality
	static const int32 AoLevels[] = { 0, 1, 2, 3 };
	FpvSetCVar(TEXT("r.AmbientOcclusionLevels"), bRealistic ? AoLevels[Q] : 1);
	FpvSetCVarF(TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO"), (bRealistic && Q >= 2) ? 1.0f : 0.0f);

	// ---- volumetric fog
	// Scalability turns r.VolumetricFog off on MEDIUM for this project; code priority re-enables a cheap version.
	FpvSetCVar(TEXT("r.VolumetricFog"), (bRealistic && Q >= 1) ? 1 : (Q >= 2 ? 1 : 0));
	FpvSetCVar(TEXT("r.VolumetricFog.GridPixelSize"), Q >= 3 ? 8 : 16);
	FpvSetCVar(TEXT("r.VolumetricFog.GridSizeZ"), Q >= 3 ? 128 : 64);

	// ---- soft shadows (VSM)
	static const float SMRTRadius[] = { 0.0f, 0.02f, 0.04f, 0.05f };
	FpvSetCVarF(TEXT("r.Shadow.Virtual.SMRT.TexelDitherScaleDirectional"), bRealistic ? 2.0f : 0.0f);
	FpvSetCVarF(TEXT("r.Shadow.Virtual.ResolutionLodBiasDirectional"), Q >= 3 ? -0.5f : (Q == 2 ? 0.0f : 1.0f));

	if (UDirectionalLightComponent* Sun = SunLight.Get())
	{
		if (!bSavedSunAngle)
		{
			SavedSunAngle = Sun->LightSourceAngle;
			SavedSunContact = Sun->ContactShadowLength;
			bSavedSunAngle = true;
		}
		if (bRealistic)
		{
			// Real sun subtends ~0.53 deg; 1.2 deg gives a naturally soft penumbra without mushy shadows.
			Sun->SetLightSourceAngle(FMath::Max(SavedSunAngle, Q >= 1 ? 1.2f : 0.9f));
			Sun->ContactShadowLength = Q >= 2 ? 0.03f : 0.0f;
			Sun->MarkRenderStateDirty();
		}
		else
		{
			Sun->SetLightSourceAngle(SavedSunAngle);
			Sun->ContactShadowLength = SavedSunContact;
			Sun->MarkRenderStateDirty();
		}
		Sun->SetVolumetricScatteringIntensity(Sun->VolumetricScatteringIntensity);
	}

	if (UExponentialHeightFogComponent* Fog = HeightFog.Get())
	{
		if (!bSavedFog)
		{
			bSavedVolumetricFog = Fog->bEnableVolumetricFog != 0;
			SavedFogExtinction = Fog->VolumetricFogExtinctionScale;
			SavedFogDistance = Fog->VolumetricFogDistance;
			bSavedFog = true;
		}
		if (bRealistic)
		{
			Fog->SetVolumetricFog(Q >= 1);
			static const float Ext[] = { 1.0f, 0.6f, 1.0f, 1.15f };
			Fog->VolumetricFogExtinctionScale = SavedFogExtinction * Ext[Q];
			Fog->VolumetricFogDistance = Q >= 3 ? 12000.0f : (Q == 2 ? 9000.0f : 6000.0f);
			Fog->MarkRenderStateDirty();
		}
		else
		{
			Fog->SetVolumetricFog(bSavedVolumetricFog);
			Fog->VolumetricFogExtinctionScale = SavedFogExtinction;
			Fog->VolumetricFogDistance = SavedFogDistance;
			Fog->MarkRenderStateDirty();
		}
	}

	// ---- post-process grade
	if (!RenderVolume.IsValid())
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		RenderVolume = World->SpawnActor<APostProcessVolume>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (RenderVolume.IsValid())
		{
			RenderVolume->bUnbound = true;
			RenderVolume->Priority = 500.0f;   // above the map volume (0), below the Stylized volume (1000)
			RenderVolume->BlendWeight = 1.0f;
		}
	}
	if (APostProcessVolume* V = RenderVolume.Get())
	{
		V->bEnabled = bRealistic;
		FPostProcessSettings& S = V->Settings;
		// Film curve (ACES-like): gentle toe, filmic shoulder, clean blacks.
		S.bOverride_FilmSlope = true;     S.FilmSlope = 0.91f;
		S.bOverride_FilmToe = true;       S.FilmToe = 0.53f;
		S.bOverride_FilmShoulder = true;  S.FilmShoulder = 0.24f;
		S.bOverride_FilmBlackClip = true; S.FilmBlackClip = 0.0f;
		S.bOverride_FilmWhiteClip = true; S.FilmWhiteClip = 0.035f;

		// Bloom: emissives (lamps, gates, signs, LEDs) glow without washing out the sky.
		static const float BloomI[] = { 0.35f, 0.5f, 0.62f, 0.68f };
		S.bOverride_BloomIntensity = true;  S.BloomIntensity = BloomI[Q];
		S.bOverride_BloomThreshold = true;  S.BloomThreshold = 0.6f;
		S.bOverride_BloomSizeScale = true;  S.BloomSizeScale = 1.0f;

		// Ambient occlusion
		static const float AoI[] = { 0.0f, 0.45f, 0.6f, 0.65f };
		S.bOverride_AmbientOcclusionIntensity = true; S.AmbientOcclusionIntensity = AoI[Q];
		S.bOverride_AmbientOcclusionRadius = true;    S.AmbientOcclusionRadius = 180.0f;
		S.bOverride_AmbientOcclusionPower = true;     S.AmbientOcclusionPower = 1.8f;
		S.bOverride_AmbientOcclusionQuality = true;   S.AmbientOcclusionQuality = Q >= 3 ? 100.0f : 60.0f;

		// Exposure bounds: keep auto exposure from pumping, preserve highlight rolloff.
		S.bOverride_AutoExposureMinBrightness = true; S.AutoExposureMinBrightness = 0.03f;
		S.bOverride_AutoExposureMaxBrightness = true; S.AutoExposureMaxBrightness = 8.0f;
		S.bOverride_AutoExposureSpeedUp = true;       S.AutoExposureSpeedUp = 3.0f;
		S.bOverride_AutoExposureSpeedDown = true;     S.AutoExposureSpeedDown = 1.0f;
	}

	// ---- planar reflections
	const bool bWantPlanar = bRealistic && Q >= 2 && WaterPrims.Num() > 0
		&& !FParse::Param(FCommandLine::Get(), TEXT("FpvNoPlanar"));
	if (bWantPlanar && !PlanarCapture.IsValid())
	{
		SetupPlanar();
	}
	if (PlanarCapture.IsValid())
	{
		PlanarCapture->SetActorHiddenInGame(!bWantPlanar);
	}
	if (!bWantPlanar)
	{
		SetPlanarAmount(0.0f);
	}
	else
	{
		bPlanarBound = false;   // rebind (materials may have been restored after a style toggle)
	}
	UE_LOG(LogTemp, Log, TEXT("FPV render: %s q%d film=%d volumetric=%d planar=%d water=%d"),
		bRealistic ? TEXT("realistic") : TEXT("stylized"), Q, bRealistic ? 1 : 0, (bRealistic && Q >= 1) ? 1 : 0,
		bWantPlanar ? 1 : 0, WaterPrims.Num());
}

void UFpvDisplaySubsystem::SetupPlanar()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const int32 W = QualityLevel >= 3 ? 1280 : 960;
	const int32 H = QualityLevel >= 3 ? 720 : 540;
	PlanarTarget = UKismetRenderingLibrary::CreateRenderTarget2D(World, W, H, RTF_RGBA16f, FLinearColor::Black, false);
	if (!PlanarTarget)
	{
		return;
	}
	PlanarTarget->AddressX = TA_Clamp;
	PlanarTarget->AddressY = TA_Clamp;

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASceneCapture2D* Cap = World->SpawnActor<ASceneCapture2D>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (!Cap)
	{
		return;
	}
	PlanarCapture = Cap;
	USceneCaptureComponent2D* CC = Cap->GetCaptureComponent2D();
	CC->TextureTarget = PlanarTarget;
	CC->CaptureSource = SCS_SceneColorHDR;
	CC->bCaptureEveryFrame = false;
	CC->bCaptureOnMovement = false;
	CC->bAlwaysPersistRenderingState = true;
	CC->ShowFlags.SetMotionBlur(false);
	CC->ShowFlags.SetBloom(false);   // bloom happens in the main view
	CC->MaxViewDistanceOverride = QualityLevel >= 3 ? 0.0f : 300000.0f;
	UE_LOG(LogTemp, Log, TEXT("FPV render: planar reflection capture ready %dx%d"), W, H);
}

void UFpvDisplaySubsystem::SetPlanarAmount(float Amount)
{
	for (const TWeakObjectPtr<UMaterialInstanceDynamic>& M : WaterMids)
	{
		if (UMaterialInstanceDynamic* Mid = M.Get())
		{
			Mid->SetScalarParameterValue(TEXT("PlanarAmount"), Amount);
		}
	}
	if (Amount <= 0.0f)
	{
		bPlanarBound = false;
	}
}

void UFpvDisplaySubsystem::BindPlanarToWater()
{
	WaterMids.Reset();
	for (const TWeakObjectPtr<UPrimitiveComponent>& W : WaterPrims)
	{
		UMeshComponent* Comp = Cast<UMeshComponent>(W.Get());
		if (!Comp)
		{
			continue;
		}
		for (int32 Slot = 0; Slot < Comp->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* M = Comp->GetMaterial(Slot);
			if (!FpvIsWaterMaterial(M))
			{
				continue;
			}
			UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(M);
			if (!Mid)
			{
				Mid = UMaterialInstanceDynamic::Create(M, this);
				Comp->SetMaterial(Slot, Mid);
			}
			Mid->SetTextureParameterValue(TEXT("PlanarRefl"), PlanarTarget);
			Mid->SetScalarParameterValue(TEXT("PlanarAmount"), 1.0f);
			WaterMids.Add(Mid);
		}
	}
	bPlanarBound = true;
}

void UFpvDisplaySubsystem::TickRenderUpgrade(float DeltaTime)
{
	if (!bRenderUpgradeInit)
	{
		InitRenderUpgrade();
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	// Maps / war mode may add fog or water after begin play; rescan occasionally until found.
	RenderScanCountdown -= DeltaTime;
	if (RenderScanCountdown <= 0.0f && (!HeightFog.IsValid() || !SunLight.IsValid() || WaterPrims.Num() == 0))
	{
		RenderScanCountdown = 2.0f;
		const bool bHadWater = WaterPrims.Num() > 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TInlineComponentArray<USceneComponent*> Comps(*It);
			for (USceneComponent* C : Comps)
			{
				if (!SunLight.IsValid())
				{
					if (UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(C)) { SunLight = Sun; }
				}
				if (!HeightFog.IsValid())
				{
					if (UExponentialHeightFogComponent* Fog = Cast<UExponentialHeightFogComponent>(C)) { HeightFog = Fog; }
				}
			}
		}
		FindWater();
		if (!bHadWater || !RenderVolume.IsValid())
		{
			ApplyRenderUpgrade();
		}
	}

	ASceneCapture2D* Cap = PlanarCapture.Get();
	if (!Cap || !PlanarTarget || RenderStyle != 0 || QualityLevel < 2 || WaterPrims.Num() == 0
		|| FParse::Param(FCommandLine::Get(), TEXT("FpvNoPlanar")))
	{
		return;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager : nullptr;
	if (!Cam)
	{
		return;
	}
	const FVector CamLoc = Cam->GetCameraLocation();
	const FRotator CamRot = Cam->GetCameraRotation();

	// Dominant horizontal water plane near the camera: flat water components whose XY bounds contain it, otherwise nearest.
	float BestZ = 0.0f;
	float BestScore = 1.0e30f;
	bool bFound = false;
	for (const TWeakObjectPtr<UPrimitiveComponent>& W : WaterPrims)
	{
		UPrimitiveComponent* Comp = W.Get();
		if (!Comp)
		{
			continue;
		}
		const FBox Box = Comp->Bounds.GetBox();
		const FVector Ext = Box.GetExtent();
		const float Top = static_cast<float>(Box.Max.Z);
		if (Top > CamLoc.Z + 50.0f)
		{
			continue;   // water above the camera (waterfalls, higher reaches)
		}
		const bool bFlat = Ext.Z < FMath::Max(60.0, 0.04 * FMath::Max(Ext.X, Ext.Y));
		const bool bInside = CamLoc.X >= Box.Min.X && CamLoc.X <= Box.Max.X && CamLoc.Y >= Box.Min.Y && CamLoc.Y <= Box.Max.Y;
		const float Dx = static_cast<float>(FMath::Max3(Box.Min.X - CamLoc.X, 0.0, CamLoc.X - Box.Max.X));
		const float Dy = static_cast<float>(FMath::Max3(Box.Min.Y - CamLoc.Y, 0.0, CamLoc.Y - Box.Max.Y));
		float Score = FMath::Sqrt(Dx * Dx + Dy * Dy) + static_cast<float>(CamLoc.Z - Top) * 0.25f;
		if (!bFlat) { Score += 20000.0f; }
		if (bInside) { Score -= 5000.0f; }
		if (Score < BestScore)
		{
			BestScore = Score;
			BestZ = Top;
			bFound = true;
		}
	}
	if (!bFound)
	{
		SetPlanarAmount(0.0f);
		return;
	}
	PlanarWaterZ = BestZ;
	if (CamLoc.Z < BestZ - 10.0f)
	{
		SetPlanarAmount(0.0f);   // underwater
		return;
	}
	if (!bPlanarBound)
	{
		BindPlanarToWater();
	}

	// Mirrored camera: reflect position and orientation across the horizontal plane z = BestZ.
	FVector MLoc = CamLoc;
	MLoc.Z = 2.0f * BestZ - CamLoc.Z;
	const FRotator MRot(-CamRot.Pitch, CamRot.Yaw, -CamRot.Roll);
	Cap->SetActorLocationAndRotation(MLoc, MRot);

	USceneCaptureComponent2D* CC = Cap->GetCaptureComponent2D();
	CC->FOVAngle = Cam->GetFOVAngle();

	// Oblique near plane = the water plane. The mirrored camera sits below the water, so without clipping it
	// only sees the dark undersides of the terrain and water slabs. Replacing the near plane by the water plane
	// (Lengyel oblique projection, reversed-Z infinite far) clips everything below the surface, with no
	// dependency on r.AllowGlobalClipPlane.
	const FRotationMatrix MR(MRot);
	const FVector Fwd = MR.GetScaledAxis(EAxis::X);
	const FVector Right = MR.GetScaledAxis(EAxis::Y);
	const FVector Up = MR.GetScaledAxis(EAxis::Z);
	const float Cz = static_cast<float>(Fwd.Z);
	if (Cz > 0.02f)
	{
		const float Cx = static_cast<float>(Right.Z);
		const float Cy = static_cast<float>(Up.Z);
		const float Cw = static_cast<float>(MLoc.Z - BestZ);
		FMatrix Proj = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(CC->FOVAngle) * 0.5f,
			static_cast<float>(PlanarTarget->SizeX), static_cast<float>(PlanarTarget->SizeY), GNearClippingPlane);
		Proj.M[0][2] = -Cx / Cz;
		Proj.M[1][2] = -Cy / Cz;
		Proj.M[2][2] = 0.0f;
		Proj.M[3][2] = -Cw / Cz;
		CC->bUseCustomProjectionMatrix = true;
		CC->CustomProjectionMatrix = Proj;
	}
	else
	{
		CC->bUseCustomProjectionMatrix = false;   // looking away from the surface: reflection not visible anyway
	}

	// Hide water surfaces so the mirrored view (from below) is not blocked by their undersides.
	TArray<UPrimitiveComponent*> Hidden;
	for (const TWeakObjectPtr<UPrimitiveComponent>& W : WaterPrims)
	{
		if (UPrimitiveComponent* Comp = W.Get())
		{
			CC->HiddenComponents.AddUnique(Comp);
		}
	}
	CC->CaptureScene();
}

// ---------------------------------------------------------------------------------------------
// -FpvRenderShots=<file>: posed offscreen verification shots in the running game (runtime render
// upgrade active, planar reflections follow the shot camera). One shot per line:
//   name camX camY camZ lookX lookY lookZ [fov]
// coordinates in metres, map frame. Output: -FpvRenderShotOut=<dir> (default Saved/FpvRenderShots).
// The game exits when done.

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "FpvValdradaStreamer.h"
#include "UnrealClient.h"

void UFpvDisplaySubsystem::TickRenderShots(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (ShotState == 0)
	{
		FString File;
		if (!FParse::Value(FCommandLine::Get(), TEXT("FpvRenderShots="), File))
		{
			ShotState = -1;
			return;
		}
		ShotState = 1;
		ShotOutDir = FPaths::ProjectSavedDir() / TEXT("FpvRenderShots");
		FParse::Value(FCommandLine::Get(), TEXT("FpvRenderShotOut="), ShotOutDir);
		IFileManager::Get().MakeDirectory(*ShotOutDir, true);
		TArray<FString> Lines;
		FFileHelper::LoadFileToStringArray(Lines, *File);
		for (FString L : Lines)
		{
			L.TrimStartAndEndInline();
			if (L.IsEmpty() || L.StartsWith(TEXT("#")))
			{
				continue;
			}
			TArray<FString> P;
			L.ParseIntoArrayWS(P);
			if (P.Num() < 7)
			{
				continue;
			}
			FShot S;
			S.Name = P[0];
			S.Cam = FVector(FCString::Atof(*P[1]), FCString::Atof(*P[2]), FCString::Atof(*P[3])) * 100.0;
			S.Look = FVector(FCString::Atof(*P[4]), FCString::Atof(*P[5]), FCString::Atof(*P[6])) * 100.0;
			S.Fov = P.Num() > 7 ? FCString::Atof(*P[7]) : 85.0f;
			Shots.Add(S);
		}
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ShotCamera = World->SpawnActor<ACameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		UE_LOG(LogTemp, Log, TEXT("FPV render shots: %d shots from %s -> %s"), Shots.Num(), *File, *ShotOutDir);
		ShotIndex = 0;
		ShotFrames = 0;
	}
	if (ShotState != 1)
	{
		return;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	ACameraActor* Cam = Cast<ACameraActor>(ShotCamera.Get());
	if (!PC || !Cam)
	{
		return;
	}
	if (PC->GetViewTarget() != Cam)
	{
		PC->SetViewTarget(Cam);
		PC->SetCinematicMode(true, false, true, true, true);
	}
	if (ShotIndex >= Shots.Num())
	{
		if (++ShotFrames > 10)
		{
			UE_LOG(LogTemp, Log, TEXT("FPV render shots done"));
			FPlatformMisc::RequestExit(false);
			ShotState = 2;
		}
		return;
	}
	const FShot& S = Shots[ShotIndex];
	const FRotator Rot = (S.Look - S.Cam).Rotation();
	Cam->SetActorLocationAndRotation(S.Cam, Rot);
	Cam->GetCameraComponent()->SetFieldOfView(S.Fov);
	++ShotFrames;
	const int32 Settle = ShotIndex == 0 ? 150 : 60;
	// streamed city: the settle count starts once the tiles for this view are in (90 s at most)
	const UFpvValdradaStreamer* Streamer = World->GetSubsystem<UFpvValdradaStreamer>();
	if (Streamer && Streamer->IsBusy() && ShotWait < 90.0f)
	{
		ShotWait += FApp::GetDeltaTime();
		ShotFrames = FMath::Min(ShotFrames, 1);
	}
	if (ShotFrames > Settle - 30 && ShotFrames < Settle)
	{
		ShotMs += FApp::GetDeltaTime() * 1000.0;
	}
	if (ShotFrames == Settle)
	{
		UE_LOG(LogTemp, Log, TEXT("FPV render shot: %s frame %.2f ms (waited %.1f s)"), *S.Name, ShotMs / 29.0, ShotWait);
		ShotMs = 0.0;
		FScreenshotRequest::RequestScreenshot(ShotOutDir / (S.Name + TEXT(".png")), false, false);
		UE_LOG(LogTemp, Log, TEXT("FPV render shot: %s"), *S.Name);
	}
	else if (ShotFrames > Settle + 4)
	{
		++ShotIndex;
		ShotFrames = 0;
		ShotWait = 0.0f;
	}
}