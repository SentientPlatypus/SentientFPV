// Anime render style, world half: material swap to the anime masters, painted sky dome, afternoon sun.
// The post-process half (ink + cel bands) lives in FpvDisplaySubsystem.cpp.

#include "FpvDisplaySubsystem.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/PackageName.h"
#include "HAL/IConsoleManager.h"
#include "Math/RandomStream.h"
#include "Components/PrimitiveComponent.h"

static const FName FpvAnimeTreeTag(TEXT("FpvAnimeTree"));

namespace
{
	enum EFpvAnimeMaster : int32 { AnimeSurface = 0, AnimeGround, AnimeFoliage, AnimeWater, AnimeSkyMat, AnimeMasterCount };

	const TCHAR* FpvAnimeMasterPaths[AnimeMasterCount] = {
		TEXT("/Game/Rendering/Anime/M_FpvAnimeSurface"),
		TEXT("/Game/Rendering/Anime/M_FpvAnimeGround"),
		TEXT("/Game/Rendering/Anime/M_FpvAnimeFoliage"),
		TEXT("/Game/Rendering/Anime/M_FpvAnimeWater"),
		TEXT("/Game/Rendering/Anime/M_FpvAnimeSky"),
	};

	// Anime afternoon (matches the daylight maps: ~9 lux sun, exposure bias 0.4 set on the toon volume).
	const float FpvAnimeSunLux = 9.0f;
	const float FpvAnimeSunPitch = -40.0f;
	const float FpvAnimeSunTemperature = 5300.0f;
	const float FpvAnimeSkyRadius = 2.0e7f; // 200 km dome
	// Exposure bias of the anime volume per map type (+ log2 of the user's Anime brightness).
	const float FpvAnimeCityExposure = 0.15f;
	const float FpvAnimeNaturalExposure = -0.3f;
	// SkyBrightness x 2^bias: the painted sky's on-screen level (same as v2-v4).
	const float FpvAnimeSkyDisplay = FpvAnimeSunLux * 0.435f;
	// CustomStencil value PP_FpvToon reads as "natural terrain / rock: shade softly" (PP_FpvToon SoftStencil).
	const int32 FpvSoftStencil = 77;

	const TCHAR* FpvTreeVariantNames[] = { TEXT("Round"), TEXT("Columnar"), TEXT("Conifer"), TEXT("Broad"), TEXT("Bush"), TEXT("Cherry") };
	constexpr int32 FpvTreeVariantCount = 6;
	constexpr int32 FpvTreeBush = 4;

	bool FpvIsConiferName(const FString& Lower)
	{
		for (const TCHAR* K : { TEXT("pine"), TEXT("fir"), TEXT("spruce"), TEXT("conifer"), TEXT("larch"), TEXT("cedar"), TEXT("hemlock") })
		{
			if (Lower.Contains(K))
			{
				return true;
			}
		}
		return false;
	}

	bool ContainsAny(const FString& S, std::initializer_list<const TCHAR*> Keys)
	{
		for (const TCHAR* K : Keys)
		{
			if (S.Contains(K))
			{
				return true;
			}
		}
		return false;
	}

	/** M_FpvAnimeSurface Kind from the kit material name (realcity "texture@id" keys -> MI_<Map>_<texture>_<id>). */
	float AnimeKindFor(const FString& Lower)
	{
		if (Lower.Contains(TEXT("sidewalk"))) return 8.0f;
		if (ContainsAny(Lower, { TEXT("fac_glass"), TEXT("fac_black"), TEXT("_glass"), TEXT("curtain") })) return 5.0f;
		if (Lower.Contains(TEXT("roof"))) return 3.0f;
		if (ContainsAny(Lower, { TEXT("road"), TEXT("asphalt"), TEXT("fwy"), TEXT("_deck"), TEXT("street") })) return 2.0f;
		if (ContainsAny(Lower, { TEXT("frond"), TEXT("leaf"), TEXT("leaves"), TEXT("hedge") })) return 4.0f;
		if (ContainsAny(Lower, { TEXT("bark"), TEXT("trunk") })) return 6.0f;
		if (ContainsAny(Lower, { TEXT("fac_"), TEXT("stucco"), TEXT("beige_wall"), TEXT("concrete_panels"), TEXT("brick"),
			TEXT("facade"), TEXT("stone_white"), TEXT("granite"), TEXT("building") })) return 1.0f;
		return 0.0f;
	}

	void CopyScalar(const UMaterialInterface* From, UMaterialInstanceDynamic* To, const TCHAR* Name)
	{
		float V = 0.0f;
		if (From->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(Name)), V))
		{
			To->SetScalarParameterValue(FName(Name), V);
		}
	}

	void CopyVector(const UMaterialInterface* From, UMaterialInstanceDynamic* To, const TCHAR* Name)
	{
		FLinearColor V;
		if (From->GetVectorParameterValue(FHashedMaterialParameterInfo(FName(Name)), V))
		{
			To->SetVectorParameterValue(FName(Name), V);
		}
	}

	void CopyTexture(const UMaterialInterface* From, UMaterialInstanceDynamic* To, const TCHAR* Name)
	{
		UTexture* T = nullptr;
		if (From->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(Name)), T) && T)
		{
			To->SetTextureParameterValue(FName(Name), T);
		}
	}
}

UMaterialInterface* UFpvDisplaySubsystem::LoadAnimeMaster(int32 Index)
{
	if (AnimeMasters.Num() != AnimeMasterCount)
	{
		AnimeMasters.SetNum(AnimeMasterCount);
	}
	if (!AnimeMasters[Index])
	{
		const FString Package = FpvAnimeMasterPaths[Index];
		if (FPackageName::DoesPackageExist(Package))
		{
			AnimeMasters[Index] = LoadObject<UMaterialInterface>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package)));
		}
		if (!AnimeMasters[Index])
		{
			if (!bAnimeMastersMissing)
			{
				UE_LOG(LogTemp, Warning, TEXT("FPV display: %s missing - run Tools/build_anime.py (Tools/README_anime.md, the Stylized render style)"), *Package);
			}
			bAnimeMastersMissing = true;
		}
	}
	return AnimeMasters[Index];
}

UMaterialInterface* UFpvDisplaySubsystem::AnimeMaterialFor(UMaterialInterface* Original)
{
	if (const TObjectPtr<UMaterialInterface>* Found = AnimeMaterials.Find(Original))
	{
		return *Found;
	}

	UMaterialInterface* Result = nullptr;
	const UMaterial* Base = Original->GetMaterial();
	const FString BaseName = Base ? Base->GetName() : FString();
	const FString Lower = Original->GetPathName().ToLower();

	auto MakeMid = [this](int32 Master) -> UMaterialInstanceDynamic*
	{
		UMaterialInterface* Parent = LoadAnimeMaster(Master);
		return Parent ? UMaterialInstanceDynamic::Create(Parent, this) : nullptr;
	};

	if (BaseName == TEXT("M_FpvTriplanar") || BaseName == TEXT("M_FpvProp"))
	{
		if (UMaterialInstanceDynamic* Mid = MakeMid(AnimeSurface))
		{
			const bool bProp = BaseName == TEXT("M_FpvProp");
			float Kind = bProp ? 0.0f : AnimeKindFor(Lower);
			if (!bAnimeCity && Kind < 0.5f)
			{
				Kind = 7.0f;   // natural maps: rocks / arches / scanned props -> clean low-frequency rock colour
			}
			Mid->SetScalarParameterValue(TEXT("Kind"), Kind);
			Mid->SetScalarParameterValue(TEXT("Crossings"), bAnimeStreetDetail ? 0.0f : 1.0f);   // real crosswalks exist
			Mid->SetScalarParameterValue(TEXT("UseUV"), bProp ? 1.0f : 0.0f);
			CopyVector(Original, Mid, TEXT("Tint"));
			CopyScalar(Original, Mid, TEXT("Tile"));
			CopyTexture(Original, Mid, TEXT("Base_D"));
			Result = Mid;
		}
	}
	else if (BaseName == TEXT("M_FpvTerrain") || BaseName == TEXT("M_FpvTerrainVC"))
	{
		if (UMaterialInstanceDynamic* Mid = MakeMid(AnimeGround))
		{
			Mid->SetScalarParameterValue(TEXT("UseVC"), BaseName == TEXT("M_FpvTerrainVC") ? 1.0f : 0.0f);
			for (const TCHAR* N : { TEXT("A_Tint"), TEXT("B_Tint"), TEXT("C_Tint"), TEXT("D_Tint") })
			{
				CopyVector(Original, Mid, N);
			}
			for (const TCHAR* N : { TEXT("A_Tile"), TEXT("B_Tile"), TEXT("D_HeightStart"), TEXT("D_HeightBlend"),
				TEXT("D_HeightNoise"), TEXT("D_SlopeMax"), TEXT("B_Low"), TEXT("B_High"), TEXT("B_Amount"),
				TEXT("C_SlopeStart"), TEXT("C_SlopeEnd"), TEXT("C_SlopeNoise") })
			{
				CopyScalar(Original, Mid, N);
			}
			for (const TCHAR* N : { TEXT("A_D"), TEXT("B_D"), TEXT("C_D"), TEXT("D_D") })
			{
				CopyTexture(Original, Mid, N);
			}
			Result = Mid;
		}
	}
	else if (BaseName == TEXT("M_FpvFoliage"))
	{
		if (UMaterialInstanceDynamic* Mid = MakeMid(AnimeFoliage))
		{
			Mid->SetScalarParameterValue(TEXT("Blossom"), Lower.Contains(TEXT("grass")) ? 0.0f : 1.0f);
			CopyVector(Original, Mid, TEXT("Tint"));
			for (const TCHAR* N : { TEXT("WindHeight"), TEXT("WindAmount"), TEXT("WindSpeed") })
			{
				CopyScalar(Original, Mid, N);
			}
			CopyTexture(Original, Mid, TEXT("Base_D"));
			CopyTexture(Original, Mid, TEXT("Alpha"));
			Result = Mid;
		}
	}
	else if (BaseName == TEXT("M_FpvWater"))
	{
		Result = LoadAnimeMaster(AnimeWater);
	}

	AnimeMaterials.Add(Original, Result);
	return Result;
}

void UFpvDisplaySubsystem::ApplyAnimeWorld(bool bOn)
{
	UWorld* World = GetWorld();
	if (!World || bOn == bAnimeWorldOn)
	{
		return;
	}

	if (bOn)
	{
		// Forget failed lookups from an earlier attempt (the assets may have been generated since).
		for (auto It = AnimeMaterials.CreateIterator(); It; ++It)
		{
			if (!It->Value)
			{
				It.RemoveCurrent();
			}
		}
		AnimeSwaps.Reset();

		// City or natural landscape? Decides exposure, haze, rock restyle and the soft terrain shading.
		int32 FacadeSlots = 0;
		for (TActorIterator<AActor> It(World); It && FacadeSlots < 6; ++It)
		{
			TInlineComponentArray<UMeshComponent*> Meshes(*It);
			for (UMeshComponent* Comp : Meshes)
			{
				for (int32 Slot = 0; Slot < Comp->GetNumMaterials(); ++Slot)
				{
					const UMaterialInterface* M = Comp->GetMaterial(Slot);
					const UMaterial* B = M ? M->GetMaterial() : nullptr;
					if (B && B->GetName() == TEXT("M_FpvTerrainVC"))
					{
						FacadeSlots += 32;   // real-city ground
					}
					else if (B && B->GetName() == TEXT("M_FpvTriplanar") && AnimeKindFor(M->GetPathName().ToLower()) > 0.5f)
					{
						++FacadeSlots;
					}
				}
			}
		}
		const bool bCity = FacadeSlots >= 6;
		bool bStreetDetail = false;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(TEXT("FpvStreetDetail")))
			{
				bStreetDetail = true;
				break;
			}
		}
		if (bCity != bAnimeCity || bStreetDetail != bAnimeStreetDetail)
		{
			AnimeMaterials.Reset();   // Kind for rocks depends on the map type; road crossings on the street layer
			bAnimeCity = bCity;
			bAnimeStreetDetail = bStreetDetail;
		}
		AnimeStencils.Reset();

		const int32 Trees = SetAnimeTrees(true);   // before the material swap so hidden originals are skipped
		int32 Components = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Actor = *It;
			if (!Actor || Actor == AnimeSky.Get())
			{
				continue;
			}
			TInlineComponentArray<UMeshComponent*> Meshes(Actor);
			for (UMeshComponent* Comp : Meshes)
			{
				if (!Comp->IsVisible() || Comp->ComponentHasTag(FpvAnimeTreeTag))
				{
					continue;
				}
				bool bTouched = false;
				bool bSoft = false;
				const int32 Num = Comp->GetNumMaterials();
				for (int32 Slot = 0; Slot < Num; ++Slot)
				{
					UMaterialInterface* Original = Comp->GetMaterial(Slot);
					if (!Original)
					{
						continue;
					}
					UMaterialInterface* Anime = AnimeMaterialFor(Original);
					{
						// natural terrain everywhere (also the distant mountains around the OSM cities); rocks / props on
						// natural maps only
						const UMaterial* B = Original->GetMaterial();
						const FString BN = B ? B->GetName() : FString();
						bSoft |= BN == TEXT("M_FpvTerrain") || (!bAnimeCity && (BN == TEXT("M_FpvProp") ||
							(BN == TEXT("M_FpvTriplanar") && AnimeKindFor(Original->GetPathName().ToLower()) < 0.5f)));
					}
					if (Anime && Anime != Original)
					{
						AnimeSwaps.Add({ Comp, Slot, Original });
						Comp->SetMaterial(Slot, Anime);
						bTouched = true;
					}
				}
				Components += bTouched ? 1 : 0;
				if (bSoft)
				{
					AnimeStencils.Add({ Comp, Comp->bRenderCustomDepth != 0, Comp->CustomDepthStencilValue });
					Comp->SetCustomDepthStencilValue(FpvSoftStencil);
					Comp->SetRenderCustomDepth(true);
				}
			}
		}
		SetAnimeSoftStencil(true);
		SetAnimeLighting(true);
		SetAnimeSky(true);
		UpdateAnimeExposure();
		UE_LOG(LogTemp, Log, TEXT("FPV display: stylized world on (%s; %d slots on %d components restyled, %d tree components swapped, %d soft-shaded)"),
			bAnimeCity ? TEXT("city") : TEXT("natural"), AnimeSwaps.Num(), Components, Trees, AnimeStencils.Num());
	}
	else
	{
		for (int32 i = AnimeSwaps.Num() - 1; i >= 0; --i)
		{
			const FAnimeSlotSwap& Swap = AnimeSwaps[i];
			if (UMeshComponent* Comp = Swap.Component.Get())
			{
				Comp->SetMaterial(Swap.Slot, Swap.Original.Get());
			}
		}
		AnimeSwaps.Reset();
		SetAnimeTrees(false);
		SetAnimeSoftStencil(false);
		SetAnimeSky(false);
		SetAnimeLighting(false);
		UE_LOG(LogTemp, Log, TEXT("FPV display: stylized world off"));
	}
	bAnimeWorldOn = bOn;
}

void UFpvDisplaySubsystem::SetAnimeLighting(bool bOn)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	FAnimeLightSave& L = AnimeLight;

	if (bOn)
	{
		L = FAnimeLightSave();
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TInlineComponentArray<USceneComponent*> Comps(*It);
			for (USceneComponent* C : Comps)
			{
				if (UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(C))
				{
					if (!L.Sun.IsValid() && Sun->Mobility == EComponentMobility::Movable)
					{
						L.Sun = Sun;
					}
				}
				else if (UExponentialHeightFogComponent* Fog = Cast<UExponentialHeightFogComponent>(C))
				{
					if (!L.Fog.IsValid())
					{
						L.Fog = Fog;
					}
				}
				else if (USkyLightComponent* Sky = Cast<USkyLightComponent>(C))
				{
					if (!L.SkyLight.IsValid())
					{
						L.SkyLight = Sky;
					}
				}
				else if (UVolumetricCloudComponent* Cloud = Cast<UVolumetricCloudComponent>(C))
				{
					if (Cloud->IsVisible())
					{
						L.HiddenClouds.Add(Cloud);
						Cloud->SetVisibility(false);
					}
				}
			}
		}
		if (UDirectionalLightComponent* Sun = L.Sun.Get())
		{
			L.SunRotation = Sun->GetComponentRotation();
			L.SunIntensity = Sun->Intensity;
			L.SunTemperature = Sun->Temperature;
			L.bSunUseTemperature = Sun->bUseTemperature != 0;
			L.SunAngle = Sun->LightSourceAngle;
			L.SunVolumetric = Sun->VolumetricScatteringIntensity;
			Sun->SetWorldRotation(FRotator(FpvAnimeSunPitch, L.SunRotation.Yaw, 0.0f));
			Sun->SetIntensity(FpvAnimeSunLux);
			Sun->SetUseTemperature(true);
			Sun->SetTemperature(FpvAnimeSunTemperature);
			Sun->SetLightSourceAngle(0.25f);          // hard shadow edges
			Sun->SetVolumetricScatteringIntensity(0.5f);
		}
		if (UExponentialHeightFogComponent* Fog = L.Fog.Get())
		{
			L.FogDensity = Fog->FogDensity;
			L.FogColor = Fog->FogInscatteringLuminance;
			L.bVolumetricFog = Fog->bEnableVolumetricFog;
			L.FogStart = Fog->StartDistance;
			L.FogMaxOpacity = Fog->FogMaxOpacity;
			// v6: the post-process haze (PP_FpvToon) carries the distance fade; the height fog only adds a faint,
			// sky-coloured veil that starts well away from the camera, so ground detail is not washed out up close.
			Fog->SetFogDensity(FMath::Min(L.FogDensity * 0.08f, 0.0025f));
			Fog->SetStartDistance(FMath::Max(L.FogStart, 40000.0f));
			Fog->SetFogMaxOpacity(FMath::Min(L.FogMaxOpacity, 0.6f));
			Fog->SetFogInscatteringColor(FLinearColor(0.70f, 0.82f, 0.96f) * (FpvAnimeSkyDisplay * 0.92f));
			Fog->SetVolumetricFog(false);            // cleaner air and cheaper
		}
		if (USkyLightComponent* Sky = L.SkyLight.Get())
		{
			L.SkyLightIntensity = Sky->Intensity;
			Sky->SetIntensity(bAnimeCity ? 0.95f : 0.85f);   // light, cool shadows (the cel pass keeps them a clear band)
		}
		L.bSaved = true;
	}
	else if (L.bSaved)
	{
		if (UDirectionalLightComponent* Sun = L.Sun.Get())
		{
			Sun->SetWorldRotation(L.SunRotation);
			Sun->SetIntensity(L.SunIntensity);
			Sun->SetUseTemperature(L.bSunUseTemperature);
			Sun->SetTemperature(L.SunTemperature);
			Sun->SetLightSourceAngle(L.SunAngle);
			Sun->SetVolumetricScatteringIntensity(L.SunVolumetric);
		}
		if (UExponentialHeightFogComponent* Fog = L.Fog.Get())
		{
			Fog->SetFogDensity(L.FogDensity);
			Fog->SetStartDistance(L.FogStart);
			Fog->SetFogMaxOpacity(L.FogMaxOpacity);
			Fog->SetFogInscatteringColor(L.FogColor);
			Fog->SetVolumetricFog(L.bVolumetricFog);
		}
		if (USkyLightComponent* Sky = L.SkyLight.Get())
		{
			Sky->SetIntensity(L.SkyLightIntensity);
		}
		for (const TWeakObjectPtr<USceneComponent>& Cloud : L.HiddenClouds)
		{
			if (USceneComponent* C = Cloud.Get())
			{
				C->SetVisibility(true);
			}
		}
		L = FAnimeLightSave();
	}
}

void UFpvDisplaySubsystem::SetAnimeSky(bool bOn)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (bOn && !AnimeSky)
	{
		UMaterialInterface* SkyMat = LoadAnimeMaster(AnimeSkyMat);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/EngineSky/SM_SkySphere.SM_SkySphere"));
		if (!Mesh)
		{
			Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		}
		if (SkyMat && Mesh)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AnimeSky = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
			if (AnimeSky)
			{
				UStaticMeshComponent* C = AnimeSky->GetStaticMeshComponent();
				C->SetMobility(EComponentMobility::Movable);
				C->SetStaticMesh(Mesh);
				C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				C->SetCastShadow(false);
				C->bAffectDistanceFieldLighting = false;
				C->bAffectDynamicIndirectLighting = false;
				C->bVisibleInRayTracing = false;
				C->bNeverDistanceCull = true;
				const float Radius = FMath::Max(Mesh->GetBounds().SphereRadius, 1.0f);
				AnimeSky->SetActorScale3D(FVector(FpvAnimeSkyRadius / Radius));
				UMaterialInstanceDynamic* SkyMid = UMaterialInstanceDynamic::Create(SkyMat, this);
				// refined per map type / brightness in UpdateAnimeExposure()
				SkyMid->SetScalarParameterValue(TEXT("SkyBrightness"), FpvAnimeSkyDisplay / FMath::Pow(2.0f, AnimeBaseExposure));
				for (int32 Slot = 0; Slot < C->GetNumMaterials(); ++Slot)
				{
					C->SetMaterial(Slot, SkyMid);
				}
				C->MarkRenderStateDirty();
			}
		}
	}
	if (AnimeSky)
	{
		AnimeSky->SetActorHiddenInGame(!bOn);
	}
	if (USkyLightComponent* Sky = AnimeLight.SkyLight.Get())
	{
		Sky->RecaptureSky();
	}
	else
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (USkyLightComponent* SL = It->FindComponentByClass<USkyLightComponent>())
			{
				SL->RecaptureSky();
				break;
			}
		}
	}
}

bool UFpvDisplaySubsystem::IsAnimeTreeSource(const UInstancedStaticMeshComponent* Comp) const
{
	const UStaticMesh* Mesh = Comp ? Comp->GetStaticMesh() : nullptr;
	if (!Mesh || Comp->GetInstanceCount() == 0 || Comp->ComponentHasTag(FpvAnimeTreeTag))
	{
		return false;
	}
	const FString MeshPath = Mesh->GetPathName().ToLower();
	if (MeshPath.Contains(TEXT("palm")))
	{
		return false; // palms are generated meshes with kit materials; they get the anime surface material instead
	}
	const FBox Box = Mesh->GetBoundingBox();
	if (Box.GetSize().Z < 300.0f)
	{
		return false; // grass, bushes, ferns: keep (they get the anime foliage material)
	}
	bool bFoliage = MeshPath.Contains(TEXT("tree")) || FpvIsConiferName(MeshPath);
	for (int32 Slot = 0; Slot < Comp->GetNumMaterials() && !bFoliage; ++Slot)
	{
		const UMaterialInterface* M = Comp->GetMaterial(Slot);
		const UMaterial* Base = M ? M->GetMaterial() : nullptr;
		bFoliage = Base && Base->GetName() == TEXT("M_FpvFoliage");
	}
	return bFoliage;
}

int32 UFpvDisplaySubsystem::SetAnimeTrees(bool bOn)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return 0;
	}
	if (!bOn)
	{
		for (const FAnimeTreeSwap& Swap : AnimeTreeSwaps)
		{
			for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& R : Swap.Replacements)
			{
				if (UInstancedStaticMeshComponent* Rep = R.Get())
				{
					Rep->SetVisibility(false);
				}
			}
			if (UInstancedStaticMeshComponent* Orig = Swap.Original.Get())
			{
				Orig->SetVisibility(Swap.bOriginalWasVisible);
			}
		}
		AnimeTreeSwaps.Reset();
		return 0;
	}

	if (AnimeTreeMeshes.Num() != FpvTreeVariantCount)
	{
		AnimeTreeMeshes.SetNum(FpvTreeVariantCount);
		bool bAny = false;
		for (int32 V = 0; V < FpvTreeVariantCount; ++V)
		{
			const FString Package = FString(TEXT("/Game/Rendering/Anime/SM_FpvAnimeTree_")) + FpvTreeVariantNames[V];
			if (FPackageName::DoesPackageExist(Package))
			{
				AnimeTreeMeshes[V] = LoadObject<UStaticMesh>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package)));
			}
			bAny |= AnimeTreeMeshes[V] != nullptr;
		}
		if (!bAny)
		{
			UE_LOG(LogTemp, Warning, TEXT("FPV display: /Game/Rendering/Anime/SM_FpvAnimeTree_* missing - run Tools/build_anime.py"));
			bAnimeMastersMissing = true;
			AnimeTreeMeshes.Reset();
			return 0;
		}
	}

	// Variant weights for this map's biome (Round, Columnar, Conifer, Broad, Bush, Cherry).
	const FString MapName = World->GetMapName().ToLower();
	float Biome[FpvTreeVariantCount] = { 0.30f, 0.20f, 0.08f, 0.20f, 0.10f, 0.12f };   // cities / default
	if (MapName.Contains(TEXT("alpine")) || MapName.Contains(TEXT("snow")))
	{
		const float W[FpvTreeVariantCount] = { 0.08f, 0.15f, 0.77f, 0.0f, 0.0f, 0.0f };
		FMemory::Memcpy(Biome, W, sizeof(Biome));
	}
	else if (MapName.Contains(TEXT("seattle")))
	{
		const float W[FpvTreeVariantCount] = { 0.18f, 0.15f, 0.45f, 0.10f, 0.08f, 0.04f };
		FMemory::Memcpy(Biome, W, sizeof(Biome));
	}
	else if (MapName.Contains(TEXT("autumn")) || MapName.Contains(TEXT("freefly")) || MapName.Contains(TEXT("bando")))
	{
		const float W[FpvTreeVariantCount] = { 0.34f, 0.16f, 0.14f, 0.26f, 0.10f, 0.0f };
		FMemory::Memcpy(Biome, W, sizeof(Biome));
	}
	else if (MapName.Contains(TEXT("canyon")) || MapName.Contains(TEXT("coast")))
	{
		const float W[FpvTreeVariantCount] = { 0.30f, 0.10f, 0.10f, 0.30f, 0.20f, 0.0f };
		FMemory::Memcpy(Biome, W, sizeof(Biome));
	}
	const float ConiferOnly[FpvTreeVariantCount] = { 0.0f, 0.15f, 0.85f, 0.0f, 0.0f, 0.0f };

	TArray<UInstancedStaticMeshComponent*> Sources;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TInlineComponentArray<UInstancedStaticMeshComponent*> Comps(*It);
		for (UInstancedStaticMeshComponent* Comp : Comps)
		{
			if (Comp->IsVisible() && IsAnimeTreeSource(Comp))
			{
				Sources.Add(Comp);
			}
		}
	}

	TArray<FAnimeTreeSwap> NewSwaps;
	for (UInstancedStaticMeshComponent* Orig : Sources)
	{
		TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>>* Reps = AnimeTreeReps.Find(Orig);
		if (!Reps)
		{
			Reps = &AnimeTreeReps.Add(Orig);
			AActor* Owner = Orig->GetOwner();
			const FBox SrcBox = Orig->GetStaticMesh()->GetBoundingBox();
			const float SrcH = FMath::Max(SrcBox.GetSize().Z, 1.0f);
			const float SrcR = FMath::Max(0.5f * FMath::Max(SrcBox.GetSize().X, SrcBox.GetSize().Y), 1.0f);
			const bool bConifer = FpvIsConiferName(Orig->GetStaticMesh()->GetPathName().ToLower());
			const float* Weights = bConifer ? ConiferOnly : Biome;
			float Total = 0.0f;
			for (int32 V = 0; V < FpvTreeVariantCount; ++V)
			{
				Total += AnimeTreeMeshes[V] ? Weights[V] : 0.0f;
			}
			if (Total <= 0.0f)
			{
				for (int32 V = 0; V < FpvTreeVariantCount; ++V)
				{
					Total += AnimeTreeMeshes[V] ? 1.0f : 0.0f;
				}
				Weights = nullptr;   // uniform over the variants that exist
			}

			TArray<FTransform> PerVariant[FpvTreeVariantCount];
			const int32 Count = Orig->GetInstanceCount();
			for (int32 i = 0; i < Count; ++i)
			{
				FTransform T;
				if (!Orig->GetInstanceTransform(i, T, true))
				{
					continue;
				}
				const FVector L = T.GetLocation();
				FRandomStream Rng(static_cast<int32>(HashCombine(GetTypeHash(FIntVector(FMath::FloorToInt(L.X / 7.0), FMath::FloorToInt(L.Y / 7.0), 0)), 0x5f3759dfu)));
				float Pick = Rng.FRand() * Total;
				int32 Var = 0;
				for (int32 V = 0; V < FpvTreeVariantCount; ++V)
				{
					const float W = AnimeTreeMeshes[V] ? (Weights ? Weights[V] : 1.0f) : 0.0f;
					if (W > 0.0f)
					{
						Var = V;
						if (Pick < W)
						{
							break;
						}
						Pick -= W;
					}
				}
				const UStaticMesh* VM = AnimeTreeMeshes[Var];
				const FBox VB = VM->GetBoundingBox();
				const float VH = FMath::Max(VB.GetSize().Z, 1.0f);
				const float VR = FMath::Max(0.5f * FMath::Max(VB.GetSize().X, VB.GetSize().Y), 1.0f);
				const float Jitter = 0.85f + 0.35f * Rng.FRand();
				const float Sz = SrcH / VH * (Var == FpvTreeBush ? 0.35f : 1.0f) * Jitter;
				const float Aspect = FMath::Clamp((SrcR / SrcH) / (VR / VH), 0.75f, 1.35f);
				const FQuat Yaw(FVector::UpVector, Rng.FRand() * 2.0f * PI);
				const FTransform Fit(Yaw, FVector(0.0, 0.0, SrcBox.Min.Z), FVector(Sz * Aspect, Sz * Aspect, Sz));
				PerVariant[Var].Add(Fit * T);
			}

			for (int32 V = 0; V < FpvTreeVariantCount; ++V)
			{
				if (PerVariant[V].Num() == 0)
				{
					continue;
				}
				UInstancedStaticMeshComponent* Rep = NewObject<UInstancedStaticMeshComponent>(Owner ? static_cast<UObject*>(Owner) : static_cast<UObject*>(this), NAME_None, RF_Transient);
				Rep->ComponentTags.Add(FpvAnimeTreeTag);
				Rep->SetMobility(EComponentMobility::Movable); // runtime-added instances; VSM still caches unmoving pages
				Rep->SetStaticMesh(AnimeTreeMeshes[V]);
				Rep->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Rep->SetCastShadow(Orig->CastShadow);
				Rep->bAffectDistanceFieldLighting = false;
				Rep->SetCullDistances(Orig->InstanceStartCullDistance, Orig->InstanceEndCullDistance);
				Rep->SetWorldTransform(FTransform::Identity);
				Rep->RegisterComponentWithWorld(World);
				if (Owner)
				{
					Owner->AddInstanceComponent(Rep);
				}
				Rep->AddInstances(PerVariant[V], false, true, false);
				AnimeTreeComponents.Add(Rep);
				Reps->Add(Rep);
			}
		}
		FAnimeTreeSwap Swap;
		Swap.Original = Orig;
		Swap.Replacements = *Reps;
		Swap.bOriginalWasVisible = Orig->IsVisible();
		Orig->SetVisibility(false);
		for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& R : Swap.Replacements)
		{
			if (UInstancedStaticMeshComponent* Rep = R.Get())
			{
				Rep->SetVisibility(true);
			}
		}
		NewSwaps.Add(MoveTemp(Swap));
	}
	AnimeTreeSwaps = MoveTemp(NewSwaps);
	return AnimeTreeSwaps.Num();
}

void UFpvDisplaySubsystem::SetAnimeSoftStencil(bool bOn)
{
	IConsoleVariable* CustomDepth = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
	if (bOn)
	{
		if (CustomDepth && CustomDepth->GetInt() < 3 && AnimeStencils.Num() > 0)
		{
			SavedCustomDepthMode = CustomDepth->GetInt();
			CustomDepth->Set(3, ECVF_SetByCode);   // custom depth with stencil
		}
		return;
	}
	for (const FAnimeStencilSave& S : AnimeStencils)
	{
		if (UPrimitiveComponent* P = S.Component.Get())
		{
			P->SetCustomDepthStencilValue(S.StencilValue);
			P->SetRenderCustomDepth(S.bRenderCustomDepth);
		}
	}
	AnimeStencils.Reset();
	if (CustomDepth && SavedCustomDepthMode >= 0)
	{
		CustomDepth->Set(SavedCustomDepthMode, ECVF_SetByCode);
	}
	SavedCustomDepthMode = -1;
}

void UFpvDisplaySubsystem::UpdateAnimeExposure()
{
	// Cities: bright, airy, high-key pastels. Natural maps: a little lower (snow / sand must not clip).
	AnimeBaseExposure = bAnimeCity ? FpvAnimeCityExposure : FpvAnimeNaturalExposure;
	const float Bias = AnimeBaseExposure + FMath::Log2(FMath::Clamp(AnimeBrightness, 0.5f, 2.0f));
	if (ToonVolume)
	{
		ToonVolume->Settings.bOverride_AutoExposureBias = true;
		ToonVolume->Settings.AutoExposureBias = Bias;
	}
	// The painted sky keeps the same look at every base exposure (the brightness knob still moves it with the scene).
	const float SkyBright = FpvAnimeSkyDisplay / FMath::Pow(2.0f, AnimeBaseExposure);
	if (AnimeSky)
	{
		if (UStaticMeshComponent* C = AnimeSky->GetStaticMeshComponent())
		{
			for (int32 Slot = 0; Slot < C->GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(C->GetMaterial(Slot)))
				{
					Mid->SetScalarParameterValue(TEXT("SkyBrightness"), SkyBright);
				}
			}
		}
	}
	if (UExponentialHeightFogComponent* Fog = AnimeLight.bSaved ? AnimeLight.Fog.Get() : nullptr)
	{
		Fog->SetFogInscatteringColor(FLinearColor(0.70f, 0.82f, 0.96f) * (SkyBright * 0.92f));
	}
	if (ToonMaterial)
	{
		// soft terrain: cities keep the same light, cool shadow as the buildings (no heavy blue-lavender wash on the ground)
		ToonMaterial->SetScalarParameterValue(TEXT("TerrainShadowLevel"), bAnimeCity ? 0.74f : 0.62f);
		ToonMaterial->SetVectorParameterValue(TEXT("TerrainShadowTint"), bAnimeCity ? FLinearColor(0.88f, 0.93f, 1.07f) : FLinearColor(0.80f, 0.88f, 1.12f));
		ToonMaterial->SetScalarParameterValue(TEXT("HazeBright"), SkyBright * 0.92f);
		ToonMaterial->SetScalarParameterValue(TEXT("HazeStart"), bAnimeCity ? 150000.0f : 50000.0f);
		ToonMaterial->SetScalarParameterValue(TEXT("HazeScale"), bAnimeCity ? 900000.0f : 450000.0f);
	}
}
