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
				UE_LOG(LogTemp, Warning, TEXT("FPV display: %s missing - run Tools/build_anime.py (Tools/README_anime.md)"), *Package);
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
			Mid->SetScalarParameterValue(TEXT("Kind"), bProp ? 0.0f : AnimeKindFor(Lower));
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
			for (const TCHAR* N : { TEXT("A_Tile"), TEXT("B_Tile"), TEXT("D_HeightStart") })
			{
				CopyScalar(Original, Mid, N);
			}
			CopyTexture(Original, Mid, TEXT("A_D"));
			CopyTexture(Original, Mid, TEXT("B_D"));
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
				const int32 Num = Comp->GetNumMaterials();
				for (int32 Slot = 0; Slot < Num; ++Slot)
				{
					UMaterialInterface* Original = Comp->GetMaterial(Slot);
					if (!Original)
					{
						continue;
					}
					UMaterialInterface* Anime = AnimeMaterialFor(Original);
					if (Anime && Anime != Original)
					{
						AnimeSwaps.Add({ Comp, Slot, Original });
						Comp->SetMaterial(Slot, Anime);
						bTouched = true;
					}
				}
				Components += bTouched ? 1 : 0;
			}
		}
		SetAnimeLighting(true);
		SetAnimeSky(true);
		UE_LOG(LogTemp, Log, TEXT("FPV display: anime world on (%d slots on %d components restyled, %d tree components swapped)"),
			AnimeSwaps.Num(), Components, Trees);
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
		SetAnimeSky(false);
		SetAnimeLighting(false);
		UE_LOG(LogTemp, Log, TEXT("FPV display: anime world off"));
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
			Fog->SetFogDensity(L.FogDensity * 0.25f);
			Fog->SetFogInscatteringColor(FLinearColor(0.45f, 0.62f, 0.90f));
			Fog->SetVolumetricFog(false);            // cleaner air and cheaper
		}
		if (USkyLightComponent* Sky = L.SkyLight.Get())
		{
			L.SkyLightIntensity = Sky->Intensity;
			Sky->SetIntensity(0.7f);                  // less fill: shadows read as a clear cel band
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
				// x2 compensates the -1 EV exposure change, so the sky looks the same as in v2
				SkyMid->SetScalarParameterValue(TEXT("SkyBrightness"), FpvAnimeSunLux * 0.66f);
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
	bool bFoliage = MeshPath.Contains(TEXT("tree"));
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
			if (UInstancedStaticMeshComponent* Rep = Swap.Replacement.Get())
			{
				Rep->SetVisibility(false);
			}
			if (UInstancedStaticMeshComponent* Orig = Swap.Original.Get())
			{
				Orig->SetVisibility(Swap.bOriginalWasVisible);
			}
		}
		AnimeTreeSwaps.Reset();
		return 0;
	}

	if (!AnimeTreeMesh)
	{
		const TCHAR* Package = TEXT("/Game/Rendering/Anime/SM_FpvAnimeTree");
		if (FPackageName::DoesPackageExist(Package))
		{
			AnimeTreeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Rendering/Anime/SM_FpvAnimeTree.SM_FpvAnimeTree"));
		}
		if (!AnimeTreeMesh)
		{
			UE_LOG(LogTemp, Warning, TEXT("FPV display: %s missing - run Tools/build_anime.py"), Package);
			bAnimeMastersMissing = true;
			return 0;
		}
	}
	const FBox TreeBox = AnimeTreeMesh->GetBoundingBox();
	const float TreeH = FMath::Max(TreeBox.GetSize().Z, 1.0f);
	const float TreeR = FMath::Max(0.5f * FMath::Max(TreeBox.GetSize().X, TreeBox.GetSize().Y), 1.0f);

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
		UInstancedStaticMeshComponent* Rep = nullptr;
		if (const TObjectPtr<UInstancedStaticMeshComponent>* Cached = AnimeTreeCache.Find(Orig))
		{
			Rep = Cached->Get();
		}
		if (!Rep)
		{
			AActor* Owner = Orig->GetOwner();
			const FBox SrcBox = Orig->GetStaticMesh()->GetBoundingBox();
			const float SrcH = FMath::Max(SrcBox.GetSize().Z, 1.0f);
			const float SrcR = FMath::Max(0.5f * FMath::Max(SrcBox.GetSize().X, SrcBox.GetSize().Y), 1.0f);
			// Fit the stylized tree into the original model's bounds (crown a bit fuller than a bare tree).
			const float Sxy = FMath::Clamp(SrcR / TreeR, 0.25f, 4.0f) * 1.1f;
			const FTransform Fit(FQuat::Identity, FVector(0.0, 0.0, SrcBox.Min.Z), FVector(Sxy, Sxy, SrcH / TreeH));

			Rep = NewObject<UInstancedStaticMeshComponent>(Owner ? static_cast<UObject*>(Owner) : static_cast<UObject*>(this), NAME_None, RF_Transient);
			Rep->ComponentTags.Add(FpvAnimeTreeTag);
			Rep->SetMobility(EComponentMobility::Movable); // runtime-added instances; VSM still caches unmoving pages
			Rep->SetStaticMesh(AnimeTreeMesh);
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

			const int32 Count = Orig->GetInstanceCount();
			TArray<FTransform> Xforms;
			Xforms.Reserve(Count);
			for (int32 i = 0; i < Count; ++i)
			{
				FTransform T;
				if (Orig->GetInstanceTransform(i, T, true))
				{
					Xforms.Add(Fit * T);
				}
			}
			Rep->AddInstances(Xforms, false, true, false);
			AnimeTreeCache.Add(Orig, Rep);
		}
		FAnimeTreeSwap Swap;
		Swap.Original = Orig;
		Swap.Replacement = Rep;
		Swap.bOriginalWasVisible = Orig->IsVisible();
		Orig->SetVisibility(false);
		Rep->SetVisibility(true);
		NewSwaps.Add(Swap);
	}
	AnimeTreeSwaps = MoveTemp(NewSwaps);
	return AnimeTreeSwaps.Num();
}
