#include "FpvWarBuilding.h"
#include "FpvSynth.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "FpvDisplaySubsystem.h"
#include "Engine/World.h"

namespace
{
	const FName GlassTag(TEXT("FpvWarGlass"));
	const FLinearColor ConcreteDark(0.018f, 0.019f, 0.020f, 1.0f);
	const FLinearColor BrickDark(0.045f, 0.022f, 0.016f, 1.0f);
	const FLinearColor GlassFrame(0.012f, 0.014f, 0.018f, 1.0f);
	const FLinearColor TrimCol(0.08f, 0.08f, 0.085f, 1.0f);
	const FLinearColor WoodCol(0.16f, 0.085f, 0.04f, 1.0f);
	const FLinearColor PlantCol(0.035f, 0.13f, 0.03f, 1.0f);
	const FLinearColor MetalCol(0.30f, 0.31f, 0.33f, 1.0f);
	const FLinearColor DarkCol(0.012f, 0.012f, 0.014f, 1.0f);
	const FLinearColor WhiteCol(0.72f, 0.72f, 0.70f, 1.0f);
	const FLinearColor Warm(1.0f, 0.80f, 0.52f, 1.0f);
	const FLinearColor Cool(0.82f, 0.90f, 1.0f, 1.0f);
	const FLinearColor Beacon(1.0f, 0.45f, 0.08f, 1.0f);
	const FLinearColor PaneCol(0.10f, 0.15f, 0.19f, 1.0f);
	const FLinearColor PartitionCol(0.16f, 0.22f, 0.26f, 1.0f);
	const FLinearColor ProdCols[5] = { { 0.62f, 0.03f, 0.02f, 1.0f }, { 0.85f, 0.55f, 0.02f, 1.0f }, { 0.02f, 0.13f, 0.58f, 1.0f },
		{ 0.05f, 0.42f, 0.06f, 1.0f }, { 0.72f, 0.10f, 0.36f, 1.0f } };
	const FLinearColor BloomCols[4] = { { 0.75f, 0.02f, 0.04f, 1.0f }, { 0.95f, 0.30f, 0.55f, 1.0f }, { 0.95f, 0.72f, 0.04f, 1.0f },
		{ 0.35f, 0.06f, 0.62f, 1.0f } };
	const FLinearColor FasciaCols[4] = { { 1.0f, 0.18f, 0.55f, 1.0f }, { 0.10f, 0.85f, 1.0f, 1.0f }, { 1.0f, 0.62f, 0.10f, 1.0f },
		{ 0.45f, 1.0f, 0.20f, 1.0f } };

	bool BoxHits(const FBox2D& A, const FBox2D& B)
	{
		return A.bIsValid && B.bIsValid && A.Min.X < B.Max.X && A.Max.X > B.Min.X && A.Min.Y < B.Max.Y && A.Max.Y > B.Min.Y;
	}

	FBox2D BRect(float X0, float Y0, float X1, float Y1)
	{
		return FBox2D(FVector2D(FMath::Min(X0, X1), FMath::Min(Y0, Y1)), FVector2D(FMath::Max(X0, X1), FMath::Max(Y0, Y1)));
	}

	FLinearColor LerpCol(const FLinearColor& A, const FLinearColor& B, float T) { return A + (B - A) * T; }
}

namespace
{
	/** Exact merge of axis-aligned unit-cube instances: boxes with the same cross-section that touch / overlap along an
	 *  axis become one box (stacked piers, sill + lintel, split slabs). Same surfaces, far fewer instances / bodies. */
	void MergeBoxes(TArray<FTransform>& Xfs)
	{
		struct FB { FVector Lo; FVector Hi; };
		TArray<FB> Boxes;
		TArray<FTransform> Keep;
		for (const FTransform& T : Xfs)
		{
			if (T.GetRotation().Equals(FQuat::Identity, 1.0e-5f))
			{
				const FVector C = T.GetLocation();
				const FVector H = T.GetScale3D().GetAbs() * 50.0f;
				Boxes.Add({ C - H, C + H });
			}
			else
			{
				Keep.Add(T);
			}
		}
		if (Boxes.Num() < 2)
		{
			return;
		}
		auto Q = [](double V) { return static_cast<int64>(FMath::RoundToDouble(V * 10.0)); };
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			const int32 Ax = Pass == 0 || Pass == 3 ? 2 : Pass - 1;   // Z, X, Y, Z
			const int32 A1 = (Ax + 1) % 3, A2 = (Ax + 2) % 3;
			TMap<TTuple<int64, int64, int64, int64>, TArray<int32>> Groups;
			for (int32 i = 0; i < Boxes.Num(); ++i)
			{
				const FB& Bx = Boxes[i];
				Groups.FindOrAdd(MakeTuple(Q(Bx.Lo[A1]), Q(Bx.Hi[A1]), Q(Bx.Lo[A2]), Q(Bx.Hi[A2]))).Add(i);
			}
			TArray<FB> Out;
			Out.Reserve(Boxes.Num());
			for (TPair<TTuple<int64, int64, int64, int64>, TArray<int32>>& G : Groups)
			{
				TArray<int32>& L = G.Value;
				L.Sort([&](int32 A, int32 B) { return Boxes[A].Lo[Ax] < Boxes[B].Lo[Ax]; });
				FB Cur = Boxes[L[0]];
				for (int32 k = 1; k < L.Num(); ++k)
				{
					const FB& N = Boxes[L[k]];
					if (N.Lo[Ax] <= Cur.Hi[Ax] + 0.5)
					{
						Cur.Hi[Ax] = FMath::Max(Cur.Hi[Ax], N.Hi[Ax]);
					}
					else
					{
						Out.Add(Cur);
						Cur = N;
					}
				}
				Out.Add(Cur);
			}
			Boxes = MoveTemp(Out);
		}
		Xfs = MoveTemp(Keep);
		for (const FB& Bx : Boxes)
		{
			Xfs.Add(FTransform(FQuat::Identity, (Bx.Lo + Bx.Hi) * 0.5, (Bx.Hi - Bx.Lo) / 100.0));
		}
	}
}

bool AFpvWarBuilding::bSyncRegister = false;
double AFpvWarBuilding::FrameRegisterMs = 0.0;
uint64 AFpvWarBuilding::FrameRegisterFrame = 0;
FVector AFpvWarBuilding::StageFocus = FVector::ZeroVector;
const FName AFpvWarBuilding::ColChunkTag(TEXT("FpvColChunk"));

AFpvWarBuilding::AFpvWarBuilding()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	// Static: the twin never moves once spawned. Static ISMs get batched static physics bodies (InitStaticBodies) and
	// cached virtual shadow map pages; movable ones re-rendered their shadows every frame.
	Root->SetMobility(EComponentMobility::Static);
	RootComponent = Root;
	SetActorEnableCollision(true);
}

const TCHAR* AFpvWarBuilding::TypeName(EFpvWarBuildingType Type)
{
	switch (Type)
	{
	case EFpvWarBuildingType::Shop: return TEXT("Shop");
	case EFpvWarBuildingType::Cafe: return TEXT("Cafe");
	case EFpvWarBuildingType::Office: return TEXT("Office");
	case EFpvWarBuildingType::Apartment: return TEXT("Apartment");
	case EFpvWarBuildingType::Warehouse: return TEXT("Warehouse");
	case EFpvWarBuildingType::Mall: return TEXT("Mall");
	case EFpvWarBuildingType::Florist: return TEXT("Florist");
	case EFpvWarBuildingType::Hardware: return TEXT("Hardware");
	case EFpvWarBuildingType::Market: return TEXT("Market");
	case EFpvWarBuildingType::Boutique: return TEXT("Boutique");
	}
	return TEXT("Shop");
}

const TCHAR* AFpvWarBuilding::TypeLabel(EFpvWarBuildingType Type)
{
	switch (Type)
	{
	case EFpvWarBuildingType::Shop: return TEXT("SHOP");
	case EFpvWarBuildingType::Cafe: return TEXT("CAFE");
	case EFpvWarBuildingType::Office: return TEXT("OFFICE");
	case EFpvWarBuildingType::Apartment: return TEXT("APT");
	case EFpvWarBuildingType::Warehouse: return TEXT("WAREHOUSE");
	case EFpvWarBuildingType::Mall: return TEXT("MALL");
	case EFpvWarBuildingType::Florist: return TEXT("FLORIST");
	case EFpvWarBuildingType::Hardware: return TEXT("HARDWARE");
	case EFpvWarBuildingType::Market: return TEXT("MARKET");
	case EFpvWarBuildingType::Boutique: return TEXT("BOUTIQUE");
	}
	return TEXT("SHOP");
}

bool AFpvWarBuilding::ParseType(const FString& S, EFpvWarBuildingType& Out)
{
	for (int32 i = 0; i <= static_cast<int32>(EFpvWarBuildingType::Boutique); ++i)
	{
		if (S.Equals(TypeName(static_cast<EFpvWarBuildingType>(i)), ESearchCase::IgnoreCase))
		{
			Out = static_cast<EFpvWarBuildingType>(i);
			return true;
		}
	}
	return false;
}

float AFpvWarBuilding::EntranceWidth(EFpvWarBuildingType Type)
{
	switch (Type)
	{
	case EFpvWarBuildingType::Mall: return 620.0f;
	case EFpvWarBuildingType::Warehouse: return 600.0f;
	case EFpvWarBuildingType::Office:
	case EFpvWarBuildingType::Apartment: return 320.0f;
	default: return 300.0f;
	}
}

int32 AFpvWarBuilding::GetInstanceCount() const
{
	int32 N = 0;
	for (const UInstancedStaticMeshComponent* C : Isms)
	{
		if (C && !C->ComponentHasTag(ColChunkTag))
		{
			N += C->GetInstanceCount();
		}
	}
	return N;
}

int32 AFpvWarBuilding::GetGlassCount() const
{
	return GlassPanes ? GlassPanes->GetInstanceCount() : 0;
}

FVector AFpvWarBuilding::LocalToWorld(const FVector2D& L, int32 Floor, float Up) const
{
	return GetActorTransform().TransformPosition(FVector(L.X, L.Y, Floor * FloorH + Up));
}

FVector AFpvWarBuilding::LocalToWorld3(const FVector& L) const
{
	return GetActorTransform().TransformPosition(L);
}

FVector2D AFpvWarBuilding::WorldToLocal(const FVector& W) const
{
	const FVector L = GetActorTransform().InverseTransformPosition(W);
	return FVector2D(L.X, L.Y);
}

FVector AFpvWarBuilding::DirToWorld(const FVector& L) const
{
	return GetActorTransform().TransformVectorNoScale(L).GetSafeNormal();
}

bool AFpvWarBuilding::IsInside(const FVector& W, float Margin) const
{
	const FVector L = GetActorTransform().InverseTransformPosition(W);
	return FMath::Abs(L.X) < Half.X - Margin && FMath::Abs(L.Y) < Half.Y - Margin
		&& L.Z > -20.0f && L.Z < NumFloors * FloorH + 80.0f;
}

int32 AFpvWarBuilding::FloorOf(const FVector& W) const
{
	const float Z = static_cast<float>(GetActorTransform().InverseTransformPosition(W).Z);
	return FMath::Clamp(FMath::FloorToInt(Z / FloorH), 0, NumFloors - 1);
}

int32 AFpvWarBuilding::RoomAt(const FVector2D& L, int32 Floor, float Slack) const
{
	for (int32 i = 0; i < Rooms.Num(); ++i)
	{
		if (Rooms[i].Floor != Floor)
		{
			continue;
		}
		const FBox2D B = Rooms[i].Walk.ExpandBy(Slack);
		if (B.IsInside(L))
		{
			return i;
		}
	}
	return -1;
}

FVector2D AFpvWarBuilding::RandomWalkPoint(int32 Room, FRandomStream& R) const
{
	if (!Rooms.IsValidIndex(Room))
	{
		return FVector2D::ZeroVector;
	}
	const FBox2D& B = Rooms[Room].Walk;
	return FVector2D(R.FRandRange(B.Min.X, B.Max.X), R.FRandRange(B.Min.Y, B.Max.Y));
}

void AFpvWarBuilding::Clear()
{
	for (UInstancedStaticMeshComponent* C : Isms)
	{
		if (IsValid(C))
		{
			C->ClearInstances();
			C->DestroyComponent();
		}
	}
	for (UPointLightComponent* L : Lights)
	{
		if (IsValid(L))
		{
			L->DestroyComponent();
		}
	}
	for (UTextRenderComponent* T : Signs)
	{
		if (IsValid(T))
		{
			T->DestroyComponent();
		}
	}
	Isms.Reset();
	Staged.Reset();
	DeferredFloors.Reset();
	FloorSink = nullptr;
	FloorColSource.Reset();
	Lights.Reset();
	Signs.Reset();
	Mids.Reset();
	Rooms.Reset();
	Doors.Reset();
	Openings.Reset();
	PaneOpening.Reset();
	BrokenPaneXf.Reset();
	BrokenPaneOpening.Reset();
	ShardBits.Reset();
	DetailFloors.Reset();
	LobbyPath.Reset();
	BrokenPanes = 0;
	Exterior = Walls = Slabs = GroundSlab = Trim = GlassIsm = GlassPanes = GlassWall = nullptr;
	Wood = Fabric = Plant = Metal = Dark = White = Prim = Sec = Acc = Cans = nullptr;
	GlowWarm = GlowCool = GlowBeacon = GlowSign = GlowScreen = Shards = nullptr;
	for (int32 i = 0; i < 5; ++i) { Prod[i] = nullptr; }
	for (int32 i = 0; i < 4; ++i) { Bloom[i] = nullptr; Fascia[i] = nullptr; }
	Drum[0] = Drum[1] = nullptr;
}

UInstancedStaticMeshComponent* AFpvWarBuilding::MakeIsmRaw(UStaticMesh* Mesh, UMaterialInterface* Mat, bool bCollision)
{
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(this);
	C->SetMobility(EComponentMobility::Static);
	C->SetupAttachment(Root);
	if (Mesh)
	{
		C->SetStaticMesh(Mesh);
	}
	C->SetCollisionEnabled(bCollision ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	C->SetCollisionObjectType(ECC_WorldStatic);
	C->SetCollisionResponseToAllChannels(bCollision ? ECR_Block : ECR_Ignore);
	C->SetGenerateOverlapEvents(false);
	C->SetCastShadow(true);
	C->bReceivesDecals = false;
	C->SetCanEverAffectNavigation(false);
	C->SetCullDistances(0, 0);
	if (Mat)
	{
		C->SetMaterial(0, Mat);
	}
	// While BuildSpec batches, registration waits until the instances are in (see the flush): one bulk static body
	// init per component instead of one InitBody per added instance.
	if (!bBatching)
	{
		C->RegisterComponent();
	}
	Isms.Add(C);
	return C;
}

UInstancedStaticMeshComponent* AFpvWarBuilding::MakeIsm(UStaticMesh* Mesh, UMaterialInterface* Base, const FLinearColor& Color, bool bCollision, bool bGlow, float Intensity)
{
	UMaterialInstanceDynamic* Mid = nullptr;
	if (Base)
	{
		Mid = UMaterialInstanceDynamic::Create(Base, this);
		if (bGlow && bGlowMaterial)
		{
			Mid->SetVectorParameterValue(TEXT("Color"), Color);
			Mid->SetScalarParameterValue(TEXT("Intensity"), Intensity);
			Mid->SetScalarParameterValue(TEXT("PulseSpeed"), Intensity > 4.5f ? 1.6f : 0.0f);
		}
		else
		{
			Mid->SetVectorParameterValue(TEXT("Color"), bGlow ? Color * FMath::Clamp(Intensity / 4.0f, 0.25f, 1.0f) : Color);
		}
		Mids.Add(Mid);
	}
	UInstancedStaticMeshComponent* C = MakeIsmRaw(Mesh, Mid, bCollision);
	if (bGlow)
	{
		C->SetCastShadow(false);
	}
	return C;
}

void AFpvWarBuilding::Box(UInstancedStaticMeshComponent* Ism, const FVector& Center, const FVector& Size, const FRotator& Rot)
{
	if (!Ism || Size.X < 0.5f || Size.Y < 0.5f || Size.Z < 0.5f)
	{
		return;
	}
	FTransform T;
	T.SetLocation(Center);
	T.SetRotation(Rot.Quaternion());
	T.SetScale3D(Size / 100.0f);
	if (bBatching)
	{
		QueueInstance(Ism, T);
		return;
	}
	Ism->AddInstance(T);
}

void AFpvWarBuilding::Cyl(UInstancedStaticMeshComponent* Ism, const FVector& Center, float Radius, float Height, const FRotator& Rot)
{
	if (!Ism)
	{
		return;
	}
	FTransform T;
	T.SetLocation(Center);
	T.SetRotation(Rot.Quaternion());
	T.SetScale3D(FVector(Radius * 2.0f / 100.0f, Radius * 2.0f / 100.0f, Height / 100.0f));
	if (bBatching)
	{
		QueueInstance(Ism, T);
		return;
	}
	Ism->AddInstance(T);
}

void AFpvWarBuilding::QueueInstance(UInstancedStaticMeshComponent* Ism, const FTransform& T)
{
	if (FloorSink)
	{
		FloorSink->FindOrAdd(Ism).Add(T);
		return;
	}
	Pending.FindOrAdd(Ism).Add(T);
}

void AFpvWarBuilding::WallX(UInstancedStaticMeshComponent* Ism, float Y, float X0, float X1, float Z0, float Z1, float Thick, TArray<FGap> Gaps)
{
	Gaps.Sort([](const FGap& A, const FGap& B) { return A.C < B.C; });
	const float MidZ = (Z0 + Z1) * 0.5f;
	const float H = Z1 - Z0;
	float Cursor = X0;
	auto Solid = [&](float A, float B)
	{
		if (B - A < 8.0f)
		{
			return;
		}
		Box(Ism, FVector((A + B) * 0.5f, Y, MidZ), FVector(B - A, Thick, H));
	};
	for (const FGap& G : Gaps)
	{
		const float G0 = G.C - G.W * 0.5f;
		const float G1 = G.C + G.W * 0.5f;
		Solid(Cursor, FMath::Min(G0, X1));
		if (G.Z0 > Z0 + 5.0f)
		{
			Box(Ism, FVector(G.C, Y, (Z0 + G.Z0) * 0.5f), FVector(G.W, Thick, G.Z0 - Z0));
		}
		if (G.Z1 < Z1 - 5.0f)
		{
			Box(Ism, FVector(G.C, Y, (G.Z1 + Z1) * 0.5f), FVector(G.W, Thick, Z1 - G.Z1));
		}
		Cursor = FMath::Max(Cursor, G1);
	}
	Solid(Cursor, X1);
}

void AFpvWarBuilding::WallY(UInstancedStaticMeshComponent* Ism, float X, float Y0, float Y1, float Z0, float Z1, float Thick, TArray<FGap> Gaps)
{
	Gaps.Sort([](const FGap& A, const FGap& B) { return A.C < B.C; });
	const float MidZ = (Z0 + Z1) * 0.5f;
	const float H = Z1 - Z0;
	float Cursor = Y0;
	auto Solid = [&](float A, float B)
	{
		if (B - A < 8.0f)
		{
			return;
		}
		Box(Ism, FVector(X, (A + B) * 0.5f, MidZ), FVector(Thick, B - A, H));
	};
	for (const FGap& G : Gaps)
	{
		const float G0 = G.C - G.W * 0.5f;
		const float G1 = G.C + G.W * 0.5f;
		Solid(Cursor, FMath::Min(G0, Y1));
		if (G.Z0 > Z0 + 5.0f)
		{
			Box(Ism, FVector(X, G.C, (Z0 + G.Z0) * 0.5f), FVector(Thick, G.W, G.Z0 - Z0));
		}
		if (G.Z1 < Z1 - 5.0f)
		{
			Box(Ism, FVector(X, G.C, (G.Z1 + Z1) * 0.5f), FVector(Thick, G.W, Z1 - G.Z1));
		}
		Cursor = FMath::Max(Cursor, G1);
	}
	Solid(Cursor, Y1);
}

void AFpvWarBuilding::AddLight(const FVector& Local, float Lumens, float Radius, const FLinearColor& Color)
{
	// LOW / MEDIUM: fewer movable interior lights per twin, and they fade out closer.
	int32 Gfx = 2;
	if (const UWorld* W = GetWorld())
	{
		if (const UFpvDisplaySubsystem* Display = W->GetSubsystem<UFpvDisplaySubsystem>())
		{
			Gfx = Display->GetQualityLevel();
		}
	}
	const int32 Budget = Gfx <= 0 ? LightBudget / 2 : (Gfx == 1 ? (LightBudget * 2) / 3 : LightBudget);
	if (Lights.Num() >= Budget)
	{
		return;
	}
	UPointLightComponent* L = NewObject<UPointLightComponent>(this);
	L->SetMobility(EComponentMobility::Movable);
	L->SetupAttachment(Root);
	L->SetRelativeLocation(Local);
	L->SetAttenuationRadius(Radius);
	L->SetLightColor(Color);
	L->SetCastShadows(false);
	L->bUseInverseSquaredFalloff = true;
	L->SetIntensityUnits(ELightUnits::Lumens);
	L->SetIntensity(Lumens);
	L->SetSourceRadius(25.0f);
	L->MaxDrawDistance = Gfx <= 0 ? 5000.0f : (Gfx == 1 ? 6500.0f : 9000.0f);
	L->MaxDistanceFadeRange = 2000.0f;
	L->RegisterComponent();
	Lights.Add(L);
}

void AFpvWarBuilding::AddSign(const FString& Text, const FVector& Local, float Yaw, float WorldSize, const FLinearColor& Color)
{
	if (Text.IsEmpty())
	{
		return;
	}
	UTextRenderComponent* T = NewObject<UTextRenderComponent>(this);
	T->SetMobility(EComponentMobility::Movable);
	T->SetupAttachment(Root);
	T->SetRelativeLocationAndRotation(Local, FRotator(0.0f, Yaw, 0.0f));
	T->SetHorizontalAlignment(EHTA_Center);
	T->SetVerticalAlignment(EVRTA_TextCenter);
	T->SetWorldSize(WorldSize);
	T->SetTextRenderColor(Color.ToFColor(true));
	T->SetText(FText::FromString(Text));
	T->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	T->SetCastShadow(false);
	T->RegisterComponent();
	Signs.Add(T);
}

// ---- layout helpers -------------------------------------------------------------------------

FBox2D AFpvWarBuilding::Interior() const
{
	const FVector2D In = Half - FVector2D(WallT * 0.5f + 10.0f, WallT * 0.5f + 10.0f);
	return FBox2D(-In, In);
}

int32 AFpvWarBuilding::AddRoom(const FBox2D& WalkIn, int32 Floor, bool bLobby)
{
	FBox2D Walk = WalkIn;
	const FBox2D I = Interior().ExpandBy(-30.0f);
	Walk.Min.X = FMath::Max(Walk.Min.X, I.Min.X);
	Walk.Min.Y = FMath::Max(Walk.Min.Y, I.Min.Y);
	Walk.Max.X = FMath::Min(Walk.Max.X, I.Max.X);
	Walk.Max.Y = FMath::Min(Walk.Max.Y, I.Max.Y);
	// Never into the shaft (stairs / escalators / open floor cut-out): keep the biggest piece outside it.
	const FBox2D Block = Shaft.ExpandBy(40.0f);
	if (Walk.Min.X < Walk.Max.X && Walk.Min.Y < Walk.Max.Y && BoxHits(Walk, Block))
	{
		const FBox2D Parts[4] = {
			BRect(Walk.Min.X, Walk.Min.Y, Walk.Max.X, FMath::Min(Walk.Max.Y, Block.Min.Y)),
			BRect(Walk.Min.X, FMath::Max(Walk.Min.Y, Block.Max.Y), Walk.Max.X, Walk.Max.Y),
			BRect(Walk.Min.X, Walk.Min.Y, FMath::Min(Walk.Max.X, Block.Min.X), Walk.Max.Y),
			BRect(FMath::Max(Walk.Min.X, Block.Max.X), Walk.Min.Y, Walk.Max.X, Walk.Max.Y) };
		float Best = -1.0f;
		FBox2D Pick(ForceInit);
		for (const FBox2D& P : Parts)
		{
			const bool bInside = (P.Min.X >= Walk.Min.X - 1.0f) && (P.Max.X <= Walk.Max.X + 1.0f) && (P.Min.Y >= Walk.Min.Y - 1.0f) && (P.Max.Y <= Walk.Max.Y + 1.0f);
			const float A = bInside ? static_cast<float>(P.GetSize().X * P.GetSize().Y) : 0.0f;
			if (bInside && !BoxHits(P, Block) && A > Best)
			{
				Best = A;
				Pick = P;
			}
		}
		Walk = Pick;
	}
	if (!Walk.bIsValid || Walk.Max.X - Walk.Min.X < 120.0f || Walk.Max.Y - Walk.Min.Y < 120.0f)
	{
		return -1;
	}
	FFpvWarRoom Rm;
	Rm.Clear = Walk;
	Rm.Walk = Walk;
	Rm.Floor = Floor;
	Rm.bLobby = bLobby;
	Rooms.Add(Rm);
	FloorKeep.Add(Walk);
	return Rooms.Num() - 1;
}

void AFpvWarBuilding::AddDoor(int32 A, int32 B, const FVector2D& P, const FVector2D& N, float W)
{
	if (!Rooms.IsValidIndex(A) || !Rooms.IsValidIndex(B) || A == B)
	{
		return;
	}
	FFpvWarDoor D;
	D.A = A; D.B = B; D.P = P; D.N = N.GetSafeNormal(); D.Width = W;
	Doors.Add(D);
}

void AFpvWarBuilding::ConnectOverlaps(int32 Floor, int32 FirstRoom)
{
	for (int32 i = FirstRoom; i < Rooms.Num(); ++i)
	{
		for (int32 j = i + 1; j < Rooms.Num(); ++j)
		{
			if (Rooms[i].Floor != Floor || Rooms[j].Floor != Floor)
			{
				continue;
			}
			const FBox2D& A = Rooms[i].Walk;
			const FBox2D& B = Rooms[j].Walk;
			const FBox2D X = BRect(FMath::Max(A.Min.X, B.Min.X), FMath::Max(A.Min.Y, B.Min.Y), FMath::Min(A.Max.X, B.Max.X), FMath::Min(A.Max.Y, B.Max.Y));
			if (FMath::Max(A.Min.X, B.Min.X) + 70.0f > FMath::Min(A.Max.X, B.Max.X) || FMath::Max(A.Min.Y, B.Min.Y) + 70.0f > FMath::Min(A.Max.Y, B.Max.Y))
			{
				continue;
			}
			AddDoor(i, j, X.GetCenter(), B.GetCenter() - A.GetCenter(), static_cast<float>(FMath::Min(X.GetSize().X, X.GetSize().Y)));
		}
	}
}

bool AFpvWarBuilding::Free(const FBox2D& B) const
{
	const FBox2D I = Interior();
	if (B.Min.X < I.Min.X - 1.0f || B.Max.X > I.Max.X + 1.0f || B.Min.Y < I.Min.Y - 1.0f || B.Max.Y > I.Max.Y + 1.0f)
	{
		return false;
	}
	const FBox2D E = B.ExpandBy(30.0f);
	if (BoxHits(E, CoreKeep()))
	{
		return false;
	}
	for (const FBox2D& K : FloorKeep)
	{
		if (BoxHits(E, K))
		{
			return false;
		}
	}
	for (const FBox2D& K : FloorWin)
	{
		if (BoxHits(E, K))
		{
			return false;
		}
	}
	for (const FBox2D& O : FloorOcc)
	{
		if (BoxHits(B.ExpandBy(4.0f), O))
		{
			return false;
		}
	}
	return true;
}

bool AFpvWarBuilding::Place(UInstancedStaticMeshComponent* Ism, const FVector2D& C, float W, float D, float H, float Z0, bool bTurn, bool bLow)
{
	const FVector2D Ext = (bTurn ? FVector2D(D, W) : FVector2D(W, D)) * 0.5f;
	const FBox2D B(C - Ext, C + Ext);
	if (bLow)
	{
		// Low items (under the window sill) may stand in front of windows, never on walk paths.
		TArray<FBox2D> Saved = MoveTemp(FloorWin);
		FloorWin.Reset();
		const bool bOk = Free(B);
		FloorWin = MoveTemp(Saved);
		if (!bOk)
		{
			return false;
		}
	}
	else if (!Free(B))
	{
		return false;
	}
	Box(Ism, FVector(C.X, C.Y, Z0 + H * 0.5f), FVector(W, D, H), FRotator(0.0f, bTurn ? 90.0f : 0.0f, 0.0f));
	FloorOcc.Add(B);
	return true;
}

// ---- glass -----------------------------------------------------------------------------------

bool AFpvWarBuilding::IsGlassHit(const FHitResult& Hit)
{
	const UPrimitiveComponent* C = Hit.GetComponent();
	return C && C->ComponentHasTag(GlassTag) && Cast<AFpvWarBuilding>(C->GetOwner()) != nullptr;
}

bool AFpvWarBuilding::TryShatter(const FHitResult& Hit, const FVector& Velocity)
{
	if (!IsGlassHit(Hit))
	{
		return false;
	}
	UInstancedStaticMeshComponent* Ism = Cast<UInstancedStaticMeshComponent>(Hit.GetComponent());
	AFpvWarBuilding* B = Cast<AFpvWarBuilding>(Hit.GetComponent()->GetOwner());
	if (!Ism || !B || Ism != B->GlassPanes || !B->PaneOpening.IsValidIndex(Hit.Item) || Hit.Item >= Ism->GetInstanceCount())
	{
		return false;
	}
	const int32 Item = Hit.Item;
	FTransform Xf;
	Ism->GetInstanceTransform(Item, Xf, false);
	const int32 Op = B->PaneOpening[Item];
	Ism->RemoveInstance(Item);
	B->PaneOpening.RemoveAt(Item);
	B->BrokenPaneXf.Add(Xf);
	B->BrokenPaneOpening.Add(Op);
	if (B->Openings.IsValidIndex(Op))
	{
		B->Openings[Op].bBroken = true;
	}
	++B->BrokenPanes;

	// Shards: thin glass chips bursting along the flight direction, tumbling down.
	FRandomStream R(static_cast<int32>(FPlatformTime::Cycles()));
	const FVector Center = B->GetActorTransform().TransformPosition(Xf.GetLocation());
	const FVector Size = Xf.GetScale3D() * 100.0f;
	const FVector AlongW = B->GetActorTransform().TransformVectorNoScale(Xf.GetRotation().RotateVector(FVector(1, 0, 0)));
	const FVector Dir = Velocity.GetSafeNormal();
	B->ShardBits.Reset();
	if (B->Shards)
	{
		B->Shards->ClearInstances();
		for (int32 i = 0; i < 30; ++i)
		{
			FShard S;
			S.P = Center + AlongW * R.FRandRange(-0.5f, 0.5f) * Size.X + FVector(0, 0, R.FRandRange(-0.5f, 0.5f) * Size.Z);
			S.V = Velocity * R.FRandRange(0.25f, 0.6f) + R.GetUnitVector() * R.FRandRange(120.0f, 420.0f) + Dir * 150.0f;
			S.R = FRotator(R.FRandRange(-90, 90), R.FRandRange(0, 360), R.FRandRange(-90, 90));
			S.Spin = FRotator(R.FRandRange(-900, 900), R.FRandRange(-900, 900), R.FRandRange(-900, 900));
			S.Size = FVector(R.FRandRange(4.0f, 16.0f), R.FRandRange(4.0f, 14.0f), 0.8f);
			S.Life = R.FRandRange(0.8f, 1.4f);
			B->ShardBits.Add(S);
			FTransform T(S.R, S.P, S.Size / 100.0f);
			B->Shards->AddInstance(T, true);
		}
	}
	B->ShardAge = 0.0f;
	B->SetActorTickEnabled(true);
	if (USoundWaveProcedural* W = FpvSynth::Play(B, FpvSynth::GlassShatter(), 0.8f))
	{
		B->RecentSounds.Add(W);
		while (B->RecentSounds.Num() > 4)
		{
			B->RecentSounds.RemoveAt(0);
		}
	}
	UE_LOG(LogTemp, Log, TEXT("FPV war: glass pane shattered (%s, opening %d), %d broken"), B->GetStyleName(), Op, B->BrokenPanes);
	return true;
}

bool AFpvWarBuilding::BladeWindowAssist(const FHitResult& Hit, const FVector& Velocity, float Slack, bool& bOutShattered)
{
	bOutShattered = false;
	const UPrimitiveComponent* Comp = Hit.GetComponent();
	AFpvWarBuilding* B = Comp ? Cast<AFpvWarBuilding>(Comp->GetOwner()) : nullptr;
	if (!B)
	{
		return false;
	}
	const FVector L = B->GetActorTransform().InverseTransformPosition(Hit.ImpactPoint);
	for (int32 Op = 0; Op < B->Openings.Num(); ++Op)
	{
		const FFpvWarOpening& O = B->Openings[Op];
		if (O.Kind == EFpvWarOpeningKind::Skylight || FMath::Abs(O.Normal.Z) > 0.5f)
		{
			continue;
		}
		const FVector D = L - O.Center;
		const FVector Along = FMath::Abs(O.Normal.Y) > 0.5f ? FVector(1, 0, 0) : FVector(0, 1, 0);
		if (FMath::Abs(FVector::DotProduct(D, Along)) > O.Width * 0.5f + Slack || FMath::Abs(D.Z) > O.Height * 0.5f + Slack
			|| FMath::Abs(FVector::DotProduct(D, O.Normal)) > B->WallT + Slack + 20.0f)
		{
			continue;
		}
		const int32 Item = B->PaneOpening.IndexOfByKey(Op);
		if (Item != INDEX_NONE && B->GlassPanes && Item < B->GlassPanes->GetInstanceCount())
		{
			FHitResult H = Hit;
			H.Component = B->GlassPanes;
			H.Item = Item;
			bOutShattered = TryShatter(H, Velocity);
		}
		return true;
	}
	return false;
}

void AFpvWarBuilding::RepairGlass()
{
	if (!GlassPanes)
	{
		return;
	}
	for (int32 i = 0; i < BrokenPaneXf.Num(); ++i)
	{
		GlassPanes->AddInstance(BrokenPaneXf[i]);
		PaneOpening.Add(BrokenPaneOpening[i]);
		if (Openings.IsValidIndex(BrokenPaneOpening[i]))
		{
			Openings[BrokenPaneOpening[i]].bBroken = false;
		}
	}
	BrokenPaneXf.Reset();
	BrokenPaneOpening.Reset();
	BrokenPanes = 0;
}

void AFpvWarBuilding::AddDeferredFloor(int32 Index)
{
	if (!DeferredFloors.IsValidIndex(Index))
	{
		return;
	}
	FFpvDeferredFloor Df = MoveTemp(DeferredFloors[Index]);
	DeferredFloors.RemoveAt(Index);
	for (TPair<UInstancedStaticMeshComponent*, TArray<FTransform>>& KV : Df.Parts)
	{
		UInstancedStaticMeshComponent* C = KV.Key;
		if (!IsValid(C) || KV.Value.Num() == 0)
		{
			continue;
		}
		if (C->GetStaticMesh() == KitCopy.Cube)
		{
			MergeBoxes(KV.Value);
		}
		if (!C->IsRegistered())
		{
			// furniture-style component still waiting for its staged registration: fold the storey into it
			C->AddInstances(KV.Value, false, false, false);
			continue;
		}
		C->AddInstances(KV.Value, false, false, false);
		const bool bChunked = FloorColSource.Contains(C);
		if (bChunked || C->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
		{
			// collision in a hidden chunk like the streamed shell (or straight on the component if it kept its bodies)
			UInstancedStaticMeshComponent* Cc = C;
			if (bChunked)
			{
				Cc = MakeIsmRaw(C->GetStaticMesh(), C->GetMaterial(0), true);
				Cc->BodyInstance.CopyBodyInstancePropertiesFrom(&C->BodyInstance);
				Cc->SetCastShadow(false);
				Cc->SetVisibility(false);
				Cc->SetHiddenInGame(true);
				Cc->ComponentTags = C->ComponentTags;
				Cc->ComponentTags.Add(ColChunkTag);
				Cc->AddInstances(KV.Value, false, false, false);
			}
			if (bChunked)
			{
				// one storey's worth: register straight away with its bodies
				Cc->RegisterComponent();
			}
			else if (C->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
			{
				// bodies still staged off: include them when the staged step turns collision back on
				for (FFpvStageItem& Si : Staged)
				{
					if (Si.C.Get() == C && !Si.bRegister)
					{
						Si.Box += Df.Box;
					}
				}
			}
		}
	}
}

int32 AFpvWarBuilding::PickDeferredFloor(const FVector& P, double* OutDistSq) const
{
	int32 Best = INDEX_NONE;
	double BestD = TNumericLimits<double>::Max();
	for (int32 i = 0; i < DeferredFloors.Num(); ++i)
	{
		const double Dd = DeferredFloors[i].Box.ComputeSquaredDistanceToPoint(P);
		if (Dd < BestD)
		{
			BestD = Dd;
			Best = i;
		}
	}
	if (OutDistSq)
	{
		*OutDistSq = BestD;
	}
	return Best;
}

void AFpvWarBuilding::RunStage(const FFpvStageItem& It)
{
	UInstancedStaticMeshComponent* C = It.C.Get();
	if (!IsValid(C))
	{
		return;
	}
	if (It.bRegister)
	{
		if (!C->IsRegistered())
		{
			C->RegisterComponent();
		}
	}
	else
	{
		C->SetCollisionEnabled(It.Col);
	}
}

bool AFpvWarBuilding::RegisterDeferred(double BudgetMs)
{
	if (FrameRegisterFrame != GFrameCounter)
	{
		FrameRegisterFrame = GFrameCounter;
		FrameRegisterMs = 0.0;
	}
	// deferred storeys first only once the staged collision / furniture is in, or when one is closer than all of it
	while (DeferredFloors.Num() > 0 && (FrameRegisterMs < BudgetMs || BudgetMs <= 0.0))
	{
		double Fd = 0.0;
		const int32 Fi = PickDeferredFloor(StageFocus, &Fd);
		if (Staged.Num() > 0)
		{
			double Sd = TNumericLimits<double>::Max();
			for (const FFpvStageItem& Si : Staged) { Sd = FMath::Min(Sd, Si.Box.ComputeSquaredDistanceToPoint(StageFocus)); }
			if (Fd >= Sd)
			{
				break;
			}
		}
		const double T0 = FPlatformTime::Seconds();
		AddDeferredFloor(Fi);
		FrameRegisterMs += (FPlatformTime::Seconds() - T0) * 1000.0;
	}
	while (Staged.Num() > 0 && (FrameRegisterMs < BudgetMs || BudgetMs <= 0.0))
	{
		// nearest the quad first (that is where collision matters soonest)
		int32 Best = 0;
		double BestD = TNumericLimits<double>::Max();
		for (int32 i = 0; i < Staged.Num(); ++i)
		{
			const double Dd = Staged[i].Box.ComputeSquaredDistanceToPoint(StageFocus);
			if (Dd < BestD)
			{
				BestD = Dd;
				Best = i;
			}
		}
		const FFpvStageItem It = Staged[Best];
		Staged.RemoveAtSwap(Best);
		const double T0 = FPlatformTime::Seconds();
		RunStage(It);
		FrameRegisterMs += (FPlatformTime::Seconds() - T0) * 1000.0;
	}
	return Staged.Num() == 0;
}

int32 AFpvWarBuilding::FinishNear(const FVector& P, float Radius)
{
	int32 N = 0;
	const double R2 = static_cast<double>(Radius) * Radius;
	for (int32 i = DeferredFloors.Num() - 1; i >= 0; --i)
	{
		if (DeferredFloors[i].Box.ComputeSquaredDistanceToPoint(P) < R2)
		{
			AddDeferredFloor(i);
			++N;
		}
	}
	for (int32 i = Staged.Num() - 1; i >= 0; --i)
	{
		if (Staged[i].Box.ComputeSquaredDistanceToPoint(P) < R2)
		{
			const FFpvStageItem It = Staged[i];
			Staged.RemoveAtSwap(i);
			RunStage(It);
			++N;
		}
	}
	return N;
}

void AFpvWarBuilding::MarkFrameBusy()
{
	FrameRegisterFrame = GFrameCounter;
	FrameRegisterMs = 1.0e9;
}

void AFpvWarBuilding::FinishDeferred()
{
	for (int32 Guard = 0; DeferredFloors.Num() > 0 && Guard < 1000; ++Guard)
	{
		AddDeferredFloor(DeferredFloors.Num() - 1);
	}
	RegisterDeferred(0.0);
}

void AFpvWarBuilding::Tick(float Dt)
{
	Super::Tick(Dt);
	if (HasDeferred())
	{
		RegisterDeferred(4.0);
		if (ShardBits.Num() == 0)
		{
			if (!HasDeferred())
			{
				SetActorTickEnabled(false);
			}
			return;
		}
	}
	ShardAge += Dt;
	if (!Shards || ShardBits.Num() == 0 || ShardAge > 1.6f)
	{
		if (Shards)
		{
			Shards->ClearInstances();
		}
		ShardBits.Reset();
		SetActorTickEnabled(HasDeferred());
		return;
	}
	TArray<FTransform> Xfs;
	Xfs.Reserve(ShardBits.Num());
	for (FShard& S : ShardBits)
	{
		S.V.Z -= 980.0f * Dt;
		S.V *= FMath::Max(0.0f, 1.0f - 0.8f * Dt);
		S.P += S.V * Dt;
		S.R += S.Spin * Dt;
		const float Fade = FMath::Clamp(1.0f - ShardAge / S.Life, 0.0f, 1.0f);
		Xfs.Add(FTransform(S.R, S.P, S.Size * (Fade / 100.0f) + FVector(0.0001f)));
	}
	Shards->BatchUpdateInstancesTransforms(0, Xfs, true, true, true);
}

// ---- shell ------------------------------------------------------------------------------------

void AFpvWarBuilding::Build(const FFpvWarKit& Kit, int32 Seed, float SizeX, float SizeY, int32 Floors, float FloorHeight, float Foundation)
{
	FRandomStream R(Seed);
	static const EFpvWarBuildingType Pick[] = { EFpvWarBuildingType::Shop, EFpvWarBuildingType::Cafe, EFpvWarBuildingType::Office,
		EFpvWarBuildingType::Apartment, EFpvWarBuildingType::Florist, EFpvWarBuildingType::Market, EFpvWarBuildingType::Boutique,
		EFpvWarBuildingType::Hardware };
	static const FLinearColor Pal[][3] = {
		{ { 0.85f, 0.12f, 0.01f }, { 0.75f, 0.70f, 0.62f }, { 0.04f, 0.04f, 0.04f } },
		{ { 0.00f, 0.07f, 0.28f }, { 0.88f, 0.88f, 0.88f }, { 0.32f, 0.36f, 0.40f } },
		{ { 0.02f, 0.30f, 0.14f }, { 0.43f, 0.21f, 0.07f }, { 0.02f, 0.02f, 0.02f } },
		{ { 0.60f, 0.00f, 0.00f }, { 1.00f, 1.00f, 1.00f }, { 0.80f, 0.80f, 0.80f } } };
	FFpvWarBuildingSpec S;
	S.Type = Pick[R.RandRange(0, UE_ARRAY_COUNT(Pick) - 1)];
	S.Half = FVector2D(SizeX * 0.5f, SizeY * 0.5f);
	S.Height = FMath::Clamp(Floors, 2, 4) * FMath::Clamp(FloorHeight, 380.0f, 420.0f) + 130.0f;
	S.Foundation = Foundation;
	S.OpenMask = 15;
	const int32 P = R.RandRange(0, UE_ARRAY_COUNT(Pal) - 1);
	S.Primary = Pal[P][0];
	S.Secondary = Pal[P][1];
	S.Accent = Pal[P][2];
	S.Seed = Seed;
	S.bReal = false;
	S.EntranceX = { 0.0f };
	if (SizeX > 2600.0f)
	{
		S.EntranceX.Add(-SizeX * 0.3f);
	}
	BuildSpec(Kit, S);
}

double AFpvWarBuilding::LastFlushMs = 0.0;

void AFpvWarBuilding::BuildSpec(const FFpvWarKit& Kit, const FFpvWarBuildingSpec& InSpec)
{
	bBatching = true;
	Pending.Reset();
	Clear();
	Spec = InSpec;
	KitCopy = Kit;
	FRandomStream R(Spec.Seed);
	bGlowMaterial = Kit.Glow != nullptr;
	UMaterialInterface* GlowBase = Kit.Glow ? Kit.Glow : Kit.Lit;
	const EFpvWarBuildingType T = Spec.Type;
	const bool bMall = T == EFpvWarBuildingType::Mall;
	const bool bWare = T == EFpvWarBuildingType::Warehouse;
	const bool bTowerType = T == EFpvWarBuildingType::Office || T == EFpvWarBuildingType::Apartment;
	const bool bRetail = !bMall && !bWare && !bTowerType;

	// ---- storeys
	const float Usable = FMath::Max(Spec.Height - 130.0f, 300.0f);
	if (bWare)
	{
		NumFloors = 1;
		FloorH = FMath::Clamp(Usable, 500.0f, 1400.0f);
	}
	else if (bMall)
	{
		NumFloors = Usable < 900.0f ? 1 : FMath::Clamp(FMath::RoundToInt(Usable / 560.0f), 2, 5);
		FloorH = FMath::Clamp(Usable / NumFloors, 420.0f, 800.0f);
	}
	else if (Spec.bWinGrid)
	{
		// Same storeys as the painted facade (rows start at the map box bottom, WinZ0 below / above our ground floor).
		FloorH = Spec.WinFloorH;
		NumFloors = FMath::Clamp(FMath::FloorToInt((Spec.Height - 60.0f) / FloorH), 1, 160);
	}
	else
	{
		NumFloors = FMath::Clamp(FMath::FloorToInt(Usable / 370.0f), 1, 160);
		FloorH = Usable / NumFloors;
		while (FloorH > 560.0f && NumFloors < 160)
		{
			++NumFloors;
			FloorH = Usable / NumFloors;
		}
		FloorH = FMath::Clamp(FloorH, 330.0f, 600.0f);
	}
	WallT = 28.0f;
	Half = Spec.Half - FVector2D(WallT * 0.5f, WallT * 0.5f);
	Half.X = FMath::Max(Half.X, 240.0f);
	Half.Y = FMath::Max(Half.Y, 240.0f);
	const float X0 = -Half.X, X1 = Half.X, Y0 = -Half.Y, Y1 = Half.Y;
	const float RoofZ = NumFloors * FloorH;
	EntrH = bMall ? FMath::Min(FloorH - 70.0f, 450.0f) : (bWare ? FMath::Min(FloorH - 120.0f, 480.0f) : FMath::Clamp(FloorH - 70.0f, 250.0f, 310.0f));
	LightBudget = bMall ? 24 : (NumFloors > 6 ? 14 : 12);
	const FBox2D I = Interior();

	// ---- shaft / atrium
	bAtrium = false;
	RingW = 230.0f;
	if (bMall)
	{
		RingW = 480.0f;
		const float AW = FMath::Clamp(FMath::Max(FloorH * 1.75f + 520.0f, I.GetSize().X * 0.4f), 900.0f, FMath::Max(900.0f, static_cast<float>(I.GetSize().X) - 2.0f * RingW - 500.0f));
		const float AD = FMath::Clamp(static_cast<float>(I.GetSize().Y) * 0.4f, 800.0f, FMath::Max(800.0f, static_cast<float>(I.GetSize().Y) - 2.0f * RingW - 500.0f));
		Shaft = BRect(-AW * 0.5f, -AD * 0.5f, AW * 0.5f, AD * 0.5f);
		ShaftFlight = FVector2D(0.0f, Shaft.Min.Y + 400.0f + (AD - 400.0f) * 0.5f);
		Landing = FVector2D(0.0f, Shaft.Max.Y + RingW * 0.5f);
		bAtrium = true;
	}
	else
	{
		const float SW = FMath::Clamp(static_cast<float>(I.GetSize().X) * 0.4f, 300.0f, 470.0f);
		const float SD = FMath::Clamp(static_cast<float>(I.GetSize().Y) * 0.4f, 300.0f, 380.0f);
		if (bRetail && NumFloors >= 1)
		{
			// Back-left corner core: the shop floor stays one open space.
			Shaft = BRect(I.Min.X + 30.0f, I.Max.Y - 30.0f - SD, I.Min.X + 30.0f + SW, I.Max.Y - 30.0f);
		}
		else
		{
			Shaft = BRect(-SW * 0.5f, -SD * 0.5f, SW * 0.5f, SD * 0.5f);
		}
		const bool bStairs = NumFloors > 1;
		ShaftFlight = FVector2D(bStairs ? (Shaft.Min.X + 130.0f + Shaft.Max.X) * 0.5f : Shaft.GetCenter().X, Shaft.GetCenter().Y);
		Landing = FVector2D(FMath::Min(Shaft.Max.X + RingW * 0.55f, I.Max.X - 60.0f), ShaftFlight.Y);
	}

	// ---- detail floors (furnished / lit / populated)
	// Lean: low-rise buildings are fully furnished, towers get the lobby, the floor above, mid and top.
	if (NumFloors <= 4)
	{
		for (int32 F = 0; F < NumFloors; ++F) { DetailFloors.Add(F); }
	}
	else
	{
		for (int32 F : { 0, 1, NumFloors / 2, NumFloors - 1 }) { DetailFloors.Add(F); }
	}

	// ---- palette
	FLinearColor GroundCol(0.45f, 0.45f, 0.44f), UpperCol(0.24f, 0.21f, 0.19f), WallCol(0.30f, 0.28f, 0.26f);
	switch (T)
	{
	case EFpvWarBuildingType::Mall: GroundCol = FLinearColor(0.55f, 0.52f, 0.48f); UpperCol = FLinearColor(0.50f, 0.48f, 0.45f); WallCol = FLinearColor(0.62f, 0.60f, 0.57f); break;
	case EFpvWarBuildingType::Office: GroundCol = FLinearColor(0.58f, 0.57f, 0.55f); UpperCol = FLinearColor(0.06f, 0.08f, 0.11f); WallCol = FLinearColor(0.55f, 0.56f, 0.57f); break;
	case EFpvWarBuildingType::Apartment: GroundCol = FLinearColor(0.30f, 0.22f, 0.15f); UpperCol = FLinearColor(0.20f, 0.11f, 0.05f); WallCol = FLinearColor(0.50f, 0.44f, 0.36f); break;
	case EFpvWarBuildingType::Warehouse:
	case EFpvWarBuildingType::Hardware: GroundCol = FLinearColor(0.22f, 0.22f, 0.21f); WallCol = FLinearColor(0.32f, 0.33f, 0.34f); break;
	case EFpvWarBuildingType::Market: GroundCol = FLinearColor(0.68f, 0.68f, 0.66f); WallCol = FLinearColor(0.70f, 0.70f, 0.68f); break;
	case EFpvWarBuildingType::Boutique: GroundCol = FLinearColor(0.60f, 0.56f, 0.50f); WallCol = FLinearColor(0.66f, 0.63f, 0.58f); break;
	case EFpvWarBuildingType::Florist: GroundCol = FLinearColor(0.33f, 0.14f, 0.08f); WallCol = FLinearColor(0.55f, 0.52f, 0.44f); break;
	case EFpvWarBuildingType::Cafe: GroundCol = FLinearColor(0.20f, 0.10f, 0.05f); WallCol = FLinearColor(0.42f, 0.30f, 0.22f); break;
	default: break;
	}
	const int32 Style = R.RandRange(0, 2);
	{
		// Plain shell: the map's facade textures paint windows everywhere, which read as (solid) openings.
		Exterior = MakeIsm(Kit.Cube, Kit.Lit, Spec.WallColor.A > 0.0f ? Spec.WallColor : (Style == 1 ? BrickDark : (Style == 2 ? GlassFrame : ConcreteDark)), true, false, 0.0f);
	}
	Walls = MakeIsm(Kit.Cube, Kit.Lit, WallCol, true, false, 0.0f);
	Slabs = MakeIsm(Kit.Cube, Kit.Lit, UpperCol, true, false, 0.0f);
	GroundSlab = MakeIsm(Kit.Cube, Kit.Lit, GroundCol, true, false, 0.0f);
	Trim = MakeIsm(Kit.Cube, Kit.Lit, Spec.bWinCurtain ? FLinearColor(0.42f, 0.46f, 0.50f, 1.0f) : TrimCol, false, false, 0.0f);   // frames / bands: cosmetic, no physics bodies
	GlassPanes = MakeIsm(Kit.Cube, Kit.Glass ? Kit.Glass : Kit.Lit, Spec.bWinCurtain ? FLinearColor(0.05f, 0.14f, 0.24f, 1.0f) : PaneCol, true, false, 0.0f);
	if (Kit.Glass && Mids.Num() > 0)
	{
		// glass towers: dense blue-tinted glazing so the whole curtain wall reads as glass
		Mids.Last()->SetScalarParameterValue(TEXT("Opacity"), Spec.bWinCurtain ? 0.62f : 0.16f);
	}
	GlassPanes->ComponentTags.Add(GlassTag);
	GlassPanes->SetCastShadow(false);
	GlassWall = MakeIsm(Kit.Cube, Kit.Glass ? Kit.Glass : Kit.Lit, PartitionCol, true, false, 0.0f);
	if (Kit.Glass && Mids.Num() > 0)
	{
		Mids.Last()->SetScalarParameterValue(TEXT("Opacity"), 0.22f);
	}
	GlassWall->SetCastShadow(false);
	Wood = MakeIsm(Kit.Cube, Kit.Lit, WoodCol, true, false, 0.0f);
	Fabric = MakeIsm(Kit.Cube, Kit.Lit, LerpCol(Spec.Accent, FLinearColor(0.08f, 0.10f, 0.16f), 0.5f), true, false, 0.0f);
	Plant = MakeIsm(Kit.Sphere ? Kit.Sphere : Kit.Cube, Kit.Lit, PlantCol, false, false, 0.0f);
	Metal = MakeIsm(Kit.Cube, Kit.Lit, MetalCol, true, false, 0.0f);
	Dark = MakeIsm(Kit.Cube, Kit.Lit, DarkCol, true, false, 0.0f);
	White = MakeIsm(Kit.Cube, Kit.Lit, WhiteCol, true, false, 0.0f);
	Prim = MakeIsm(Kit.Cube, Kit.Lit, Spec.Primary, true, false, 0.0f);
	Sec = MakeIsm(Kit.Cube, Kit.Lit, Spec.Secondary, true, false, 0.0f);
	Acc = MakeIsm(Kit.Cube, Kit.Lit, Spec.Accent, true, false, 0.0f);
	for (int32 i = 0; i < 5; ++i)
	{
		Prod[i] = MakeIsm(Kit.Cube, Kit.Lit, ProdCols[i], false, false, 0.0f);
		Prod[i]->SetCastShadow(false);
	}
	Cans = MakeIsm(Kit.Cylinder ? Kit.Cylinder : Kit.Cube, Kit.Lit, LerpCol(WhiteCol, Spec.Primary, 0.35f), false, false, 0.0f);
	Cans->SetCastShadow(false);
	Drum[0] = MakeIsm(Kit.Cylinder ? Kit.Cylinder : Kit.Cube, Kit.Lit, FLinearColor(0.02f, 0.10f, 0.50f), true, false, 0.0f);
	Drum[1] = MakeIsm(Kit.Cylinder ? Kit.Cylinder : Kit.Cube, Kit.Lit, FLinearColor(0.50f, 0.03f, 0.02f), true, false, 0.0f);
	for (int32 i = 0; i < 4; ++i)
	{
		Bloom[i] = MakeIsm(Kit.Sphere ? Kit.Sphere : Kit.Cube, Kit.Lit, BloomCols[i], false, false, 0.0f);
		Bloom[i]->SetCastShadow(false);
		Fascia[i] = MakeIsm(Kit.Cube, GlowBase, FasciaCols[i], false, true, 3.0f);
	}
	GlowWarm = MakeIsm(Kit.Cube, GlowBase, Warm, false, true, 2.8f);
	GlowCool = MakeIsm(Kit.Cube, GlowBase, Cool, false, true, 3.2f);
	GlowBeacon = MakeIsm(Kit.Cube, GlowBase, Beacon, false, true, 5.5f);
	GlowSign = MakeIsm(Kit.Cube, GlowBase, Spec.Primary, false, true, 3.5f);
	GlowScreen = MakeIsm(Kit.Cube, GlowBase, FLinearColor(0.35f, 0.60f, 1.0f), false, true, 2.2f);
	Shards = MakeIsm(Kit.Cube, Kit.Lit, FLinearColor(0.55f, 0.75f, 0.85f), false, false, 0.0f);
	Shards->SetCastShadow(false);
	Shards->SetMobility(EComponentMobility::Movable);
	// Interior detail fades out from far away (the shell, glass and slabs never do).
	for (UInstancedStaticMeshComponent* C : { Wood, Fabric, Plant, Metal, Dark, White, Prim, Sec, Acc, Prod[0], Prod[1], Prod[2], Prod[3], Prod[4],
		Cans, Drum[0], Drum[1], Bloom[0], Bloom[1], Bloom[2], Bloom[3], GlowScreen, Walls, GlassWall })
	{
		C->SetCullDistances(14000, 18000);
	}

	// ---- openings per storey
	const float EntW = EntranceWidth(T);
	TArray<float> Entr = Spec.EntranceX;
	if (Entr.Num() == 0)
	{
		Entr.Add(0.0f);
	}
	for (float& E : Entr)
	{
		E = FMath::Clamp(E, X0 + EntW * 0.5f + 120.0f, X1 - EntW * 0.5f - 120.0f);
	}
	TArray<TArray<FGap>> SouthBand, NorthBand, WestBand, EastBand;
	SouthBand.SetNum(NumFloors);
	NorthBand.SetNum(NumFloors);
	WestBand.SetNum(NumFloors);
	EastBand.SetNum(NumFloors);
	auto AddOpening = [&](EFpvWarOpeningKind Kind, int32 F, const FVector& C, const FVector& N, float W, float H, bool bGlazed)
	{
		FFpvWarOpening O;
		O.Kind = Kind; O.Floor = F; O.Center = C; O.Normal = N; O.Width = W; O.Height = H; O.bGlazed = bGlazed;
		Openings.Add(O);
		return Openings.Num() - 1;
	};
	bool bPaneFrames = true;
	// curtain-wall mullion lines (local coordinates along each side), drawn full height after the storeys
	TArray<float> MullMain[4], MullThin[4];
	float MullZ0[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	auto Pane = [&](int32 Op)
	{
		const FFpvWarOpening& O = Openings[Op];
		const bool bAlongX = FMath::Abs(O.Normal.Y) > 0.5f;
		const FVector Sz = bAlongX ? FVector(O.Width - 6.0f, 4.0f, O.Height - 6.0f) : FVector(4.0f, O.Width - 6.0f, O.Height - 6.0f);
		Box(GlassPanes, O.Center, Sz);
		PaneOpening.Add(Op);
		if (!bPaneFrames)
		{
			return;
		}
		// Thin mullion frame around the pane (outside the opening).
		const FVector Out = O.Normal * (WallT * 0.5f + 3.0f);
		const FVector Along = bAlongX ? FVector(1, 0, 0) : FVector(0, 1, 0);
		const FVector FrameW = bAlongX ? FVector(O.Width + 16.0f, 6.0f, 8.0f) : FVector(6.0f, O.Width + 16.0f, 8.0f);
		const FVector FrameH = bAlongX ? FVector(8.0f, 6.0f, O.Height + 8.0f) : FVector(6.0f, 8.0f, O.Height + 8.0f);
		Box(Trim, O.Center + Out + FVector(0, 0, O.Height * 0.5f + 4.0f), FrameW);
		Box(Trim, O.Center + Out - FVector(0, 0, O.Height * 0.5f + 4.0f), FrameW);
		Box(Trim, O.Center + Out + Along * (O.Width * 0.5f + 4.0f), FrameH);
		Box(Trim, O.Center + Out - Along * (O.Width * 0.5f + 4.0f), FrameH);
	};
	auto WindowCenters = [&](float Len, float Spacing, float Margin)
	{
		TArray<float> Out;
		const float Usable2 = Len - 2.0f * Margin;
		if (Usable2 < 260.0f)
		{
			return Out;
		}
		const int32 N = FMath::Max(1, FMath::FloorToInt(Usable2 / Spacing));
		const float Step = Usable2 / N;
		for (int32 i = 0; i < N; ++i)
		{
			Out.Add(-Len * 0.5f + Margin + Step * (i + 0.5f));
		}
		return Out;
	};
	// Painted-grid window centres along a side: world-aligned u = dot(P.xy, t), t = (-n.y, n.x) for the outward
	// normal n (exactly what M_FpvAnimeSurface does), panes centred at u = (k + 0.5) * Pitch.
	const FTransform ActorXf = GetActorTransform();
	auto GridCenters = [&](bool bAlongX, float Fixed, const FVector& Nl, float Len, float Pitch, float HalfW)
	{
		TArray<float> Out;
		const FVector Nw = ActorXf.TransformVectorNoScale(Nl);
		const FVector2D Tw = FVector2D(-Nw.Y, Nw.X).GetSafeNormal();
		const FVector P0 = ActorXf.TransformPosition(bAlongX ? FVector(0, Fixed, 0) : FVector(Fixed, 0, 0));
		const FVector Aw = ActorXf.TransformVectorNoScale(bAlongX ? FVector(1, 0, 0) : FVector(0, 1, 0));
		const float U0 = static_cast<float>(P0.X * Tw.X + P0.Y * Tw.Y);
		const float Sg = static_cast<float>(Aw.X * Tw.X + Aw.Y * Tw.Y) >= 0.0f ? 1.0f : -1.0f;
		const float Lim = Len * 0.5f - HalfW - 40.0f;
		if (Lim < 0.0f || Pitch < 50.0f)
		{
			return Out;
		}
		const int32 K0 = FMath::FloorToInt((FMath::Min(U0 - Lim, U0 + Lim)) / Pitch) - 1;
		const int32 K1 = FMath::CeilToInt((FMath::Max(U0 - Lim, U0 + Lim)) / Pitch) + 1;
		for (int32 K = K0; K <= K1; ++K)
		{
			const float S = ((K + 0.5f) * Pitch - U0) * Sg;
			if (FMath::Abs(S) <= Lim)
			{
				Out.Add(S);
			}
		}
		Out.Sort();
		return Out;
	};
	const bool bGrid = Spec.bWinGrid && !bMall && !bWare;
	if (bGrid)
	{
		// Doors go in a painted storefront / window slot of the -Y facade.
		const float SlotP = Spec.bWinCurtain ? Spec.WinBay * 3.0f : (Spec.WinGround > 0.0f ? Spec.WinBay * 1.5f : Spec.WinBay);
		TArray<float> Slots = GridCenters(true, -Half.Y, FVector(0, -1, 0), Half.X * 2.0f, SlotP, EntW * 0.5f + 80.0f);
		for (float& E : Entr)
		{
			float Best = E, BestD = 1.0e9f;
			for (float Sx : Slots)
			{
				if (FMath::Abs(Sx - E) < BestD) { BestD = FMath::Abs(Sx - E); Best = Sx; }
			}
			E = Best;
		}
	}
	constexpr float MinWinClear = 190.0f;
	const bool bOpenS = (Spec.OpenMask & 1) != 0;
	const bool bOpenN = (Spec.OpenMask & 2) != 0;
	const bool bOpenW = (Spec.OpenMask & 4) != 0;
	const bool bOpenE = (Spec.OpenMask & 8) != 0;
	for (int32 F = 0; F < NumFloors; ++F)
	{
		const float Z0 = F * FloorH;
		const bool bGround = F == 0;
		// window band of this storey
		// (at least 1.9 m clear on any storey of 2.8 m+: every window is a drone-sized way in)
		float WinZ0 = Z0 + FMath::Clamp(FloorH - 250.0f, 30.0f, 90.0f), WinZ1 = Z0 + FMath::Min(280.0f, FloorH - 60.0f);
		if (bWare)
		{
			WinZ1 = Z0 + FloorH - 80.0f;
			WinZ0 = WinZ1 - 200.0f;
		}
		const float WinW = bMall ? 320.0f : (bWare ? 300.0f : 240.0f);
		const float Spacing = bMall ? 520.0f : (bWare ? 700.0f : 430.0f);
		auto Side = [&](TArray<FGap>& Band, bool bAlongX, float Fixed, const FVector& N, float Len, const TArray<float>& Avoid, float AvoidW)
		{
			for (float C : WindowCenters(Len, Spacing, 170.0f))
			{
				bool bSkip = false;
				for (float A : Avoid)
				{
					bSkip |= FMath::Abs(C - A) < AvoidW * 0.5f + WinW * 0.5f + 70.0f;
				}
				if (bSkip)
				{
					continue;
				}
				{
					// no pane whose fly-through line would end in the shaft / stairs
					const float Hw2 = WinW * 0.5f + 30.0f;
					const FBox2D Zone = bAlongX ? BRect(C - Hw2, Fixed - FMath::Sign(N.Y) * 290.0f, C + Hw2, Fixed) : BRect(Fixed - FMath::Sign(N.X) * 290.0f, C - Hw2, Fixed, C + Hw2);
					if (BoxHits(Zone, Shaft.ExpandBy(60.0f)))
					{
						continue;
					}
				}
				FGap G; G.C = C; G.W = WinW; G.Z0 = WinZ0; G.Z1 = WinZ1;
				Band.Add(G);
				const FVector Ctr = bAlongX ? FVector(C, Fixed, (WinZ0 + WinZ1) * 0.5f) : FVector(Fixed, C, (WinZ0 + WinZ1) * 0.5f);
				Pane(AddOpening(EFpvWarOpeningKind::Window, F, Ctr, N, WinW, WinZ1 - WinZ0, true));
			}
		};
		if (bGrid)
		{
			// Painted grid: this storey's row (or the shop band / curtain wall), every slot along every open side.
			bPaneFrames = IsDetailFloor(F) || NumFloors <= 6;
			float Pitch = Spec.WinBay, HW = Spec.WinHalfW, Zb = 0.0f, Zt = 0.0f;
			if (Spec.bWinCurtain)
			{
				// glass tower: floor-to-ceiling panes (slab edge to slab edge, set by the clamps below) mullion to mullion,
				// one real pane per three painted panels (a third of the instances), running out to the corner posts
				Zb = -1.0e6f; Zt = 1.0e6f;
				bPaneFrames = false;
				Pitch = Spec.WinBay * 3.0f;
				HW = Pitch * 0.5f - 6.0f;
			}
			else if (bGround && Spec.WinGround > 0.0f)
			{
				Pitch = Spec.WinBay * 1.5f;
				HW = Pitch * 0.4f - 4.0f;
				Zb = Spec.WinZ0 + 40.0f; Zt = Spec.WinZ0 + 290.0f;
			}
			else
			{
				const float Base = Spec.WinZ0 + Spec.WinGround;
				const int32 J = FMath::RoundToInt((Z0 + FloorH * 0.5f - Base) / Spec.WinFloorH - 0.52f);
				const float Zc = Base + Spec.WinFloorH * (J + 0.52f);
				Zb = Zc - Spec.WinHalfH; Zt = Zc + Spec.WinHalfH;
			}
			const float ZLo = Z0 + (bGround ? 35.0f : 25.0f);
			float ZHi = Z0 + FloorH - (bGround ? 40.0f : 30.0f);
			if (bGround && EntrH - 10.0f - ZLo >= MinWinClear)
			{
				ZHi = FMath::Min(ZHi, EntrH - 10.0f);
			}
			Zb = FMath::Max(Zb, ZLo);
			Zt = FMath::Min(Zt, ZHi);
			// Every window is enterable: at least MinWinClear tall (grown about the painted row's centre, kept in the
			// storey) and wide (a wider pane, or every other slot when the painted bays are too narrow).
			if (Zt - Zb < MinWinClear && ZHi - ZLo >= MinWinClear)
			{
				const float Zm = FMath::Clamp((Zb + Zt) * 0.5f, ZLo + MinWinClear * 0.5f, ZHi - MinWinClear * 0.5f);
				Zb = Zm - MinWinClear * 0.5f;
				Zt = Zm + MinWinClear * 0.5f;
			}
			int32 Stride = 1;
			if (HW < MinWinClear * 0.5f)
			{
				while (Pitch * Stride * 0.5f - 10.0f < MinWinClear * 0.5f)
				{
					++Stride;
				}
				HW = MinWinClear * 0.5f;
			}
			auto GridSide = [&](TArray<FGap>& Band, bool bAlongX, float Fixed, const FVector& N, float Len, bool bDoors, int32 SideIdx)
			{
				if (Zt - Zb < 60.0f || (SideIdx >= 0 && !(SideIdx == 0 && F == 0) && Z0 + 1.0f < Spec.SideMinZ[SideIdx]))
				{
					return;
				}
				struct FSpan { float C; float Hw; };
				TArray<FSpan> Spans;
				const TArray<float> Slots = GridCenters(bAlongX, Fixed, N, Len, Pitch, HW);
				for (int32 Si = 0; Si < Slots.Num(); ++Si)
				{
					if (!(Stride > 1 && (Si % Stride) != 0))
					{
						Spans.Add({ Slots[Si], HW });
					}
				}
				if (Spec.bWinCurtain)
				{
					// panes run out to the corner posts: a filler pane when the end gap is a window wide, else the end pane stretches
					const float L0 = -Len * 0.5f + WallT * 0.5f + 8.0f, L1 = Len * 0.5f - WallT * 0.5f - 8.0f;
					if (Spans.Num() == 0)
					{
						if (L1 - L0 >= MinWinClear)
						{
							Spans.Add({ (L0 + L1) * 0.5f, (L1 - L0) * 0.5f });
						}
					}
					else
					{
						const float Lft = Spans[0].C - Spans[0].Hw, Rgt = Spans.Last().C + Spans.Last().Hw;
						if (Lft - L0 >= MinWinClear + 12.0f)
						{
							Spans.Insert({ (L0 + Lft - 12.0f) * 0.5f, (Lft - 12.0f - L0) * 0.5f }, 0);
						}
						else if (Lft > L0)
						{
							Spans[0] = { (L0 + Spans[0].C + Spans[0].Hw) * 0.5f, (Spans[0].C + Spans[0].Hw - L0) * 0.5f };
						}
						if (L1 - Rgt >= MinWinClear + 12.0f)
						{
							Spans.Add({ (Rgt + 12.0f + L1) * 0.5f, (L1 - Rgt - 12.0f) * 0.5f });
						}
						else if (Rgt < L1)
						{
							const float Ls = Spans.Last().C - Spans.Last().Hw;
							Spans.Last() = { (Ls + L1) * 0.5f, (L1 - Ls) * 0.5f };
						}
					}
				}
				for (const FSpan& Sp : Spans)
				{
					const float C = Sp.C;
					bool bSkip = false;
					if (bDoors)
					{
						for (int32 k = 0; k < Entr.Num(); ++k)
						{
							bSkip |= FMath::Abs(C - Entr[k]) < (k == 0 ? EntW : FMath::Min(EntW, 280.0f)) * 0.5f + Sp.Hw + 30.0f;
						}
					}
					if (Spec.bWinCurtain && SideIdx >= 0 && F == FMath::Min(FMath::Max(1, FMath::CeilToInt(Spec.SideMinZ[SideIdx] / FloorH)), NumFloors - 1))
					{
						MullZ0[SideIdx] = F * FloorH;
						// mullions on both pane edges, thin dividers on the painted bay lines in between
						MullMain[SideIdx].Add(C - Sp.Hw - 6.0f);
						MullMain[SideIdx].Add(C + Sp.Hw + 6.0f);
						for (int32 k = 1; k < 3; ++k)
						{
							MullThin[SideIdx].Add(C - Sp.Hw + (2.0f * Sp.Hw) * k / 3.0f);
						}
					}
					if (bSkip)
					{
						continue;
					}
					FGap G; G.C = C; G.W = Sp.Hw * 2.0f; G.Z0 = Zb; G.Z1 = Zt;
					Band.Add(G);
					const FVector Ctr = bAlongX ? FVector(C, Fixed, (Zb + Zt) * 0.5f) : FVector(Fixed, C, (Zb + Zt) * 0.5f);
					Pane(AddOpening(EFpvWarOpeningKind::Window, F, Ctr, N, Sp.Hw * 2.0f, Zt - Zb, true));
				}
			};
			if (bGround)
			{
				for (int32 k = 0; k < Entr.Num(); ++k)
				{
					const float W = k == 0 ? EntW : FMath::Min(EntW, 280.0f);
					FGap G; G.C = Entr[k]; G.W = W; G.Z0 = 0.0f; G.Z1 = EntrH;
					SouthBand[F].Add(G);
					AddOpening(EFpvWarOpeningKind::Entrance, 0, FVector(Entr[k], Y0, EntrH * 0.5f), FVector(0, -1, 0), W, EntrH, false);
				}
			}
			if (bOpenS || bGround) { GridSide(SouthBand[F], true, Y0, FVector(0, -1, 0), X1 - X0, bGround, 0); }
			if (bOpenN) { GridSide(NorthBand[F], true, Y1, FVector(0, 1, 0), X1 - X0, false, 1); }
			if (bOpenW) { GridSide(WestBand[F], false, X0, FVector(-1, 0, 0), Y1 - Y0, false, 2); }
			if (bOpenE) { GridSide(EastBand[F], false, X1, FVector(1, 0, 0), Y1 - Y0, false, 3); }
			continue;
		}
		if (bGround)
		{
			for (int32 k = 0; k < Entr.Num(); ++k)
			{
				const float W = k == 0 ? EntW : FMath::Min(EntW, 280.0f);
				FGap G; G.C = Entr[k]; G.W = W; G.Z0 = 0.0f; G.Z1 = EntrH;
				SouthBand[F].Add(G);
				AddOpening(EFpvWarOpeningKind::Entrance, 0, FVector(Entr[k], Y0, EntrH * 0.5f), FVector(0, -1, 0), W, EntrH, false);
			}
			// Storefront / lobby glazing: display bays between the entrances (sill 55 cm, up to the lintel).
			if (!bWare)
			{
				const float BayW = bMall ? 340.0f : 280.0f;
				for (float C : WindowCenters(X1 - X0, BayW + 90.0f, 150.0f))
				{
					bool bSkip = false;
					for (int32 k = 0; k < Entr.Num(); ++k)
					{
						bSkip |= FMath::Abs(C - Entr[k]) < (k == 0 ? EntW : 280.0f) * 0.5f + BayW * 0.5f + 90.0f;
					}
					if (bSkip)
					{
						continue;
					}
					const float Zb = 55.0f, Zt = EntrH - 10.0f;
					FGap G; G.C = C; G.W = BayW; G.Z0 = Zb; G.Z1 = Zt;
					SouthBand[F].Add(G);
					Pane(AddOpening(EFpvWarOpeningKind::Window, 0, FVector(C, Y0, (Zb + Zt) * 0.5f), FVector(0, -1, 0), BayW, Zt - Zb, true));
				}
			}
			else
			{
				Side(SouthBand[F], true, Y0, FVector(0, -1, 0), X1 - X0, Entr, EntW + 200.0f);
			}
		}
		else if (bOpenS)
		{
			Side(SouthBand[F], true, Y0, FVector(0, -1, 0), X1 - X0, {}, 0.0f);
		}
		if (bOpenN) { Side(NorthBand[F], true, Y1, FVector(0, 1, 0), X1 - X0, {}, 0.0f); }
		if (bOpenW) { Side(WestBand[F], false, X0, FVector(-1, 0, 0), Y1 - Y0, {}, 0.0f); }
		if (bOpenE) { Side(EastBand[F], false, X1, FVector(1, 0, 0), Y1 - Y0, {}, 0.0f); }
	}

	// ---- slabs, shaft, stairs / escalators, railings, columns
	// Tall towers on stream-in: the storey structure (slabs, stairs, shaft railings, core columns) of storeys far above /
	// below the quad is generated now but added to the components later, nearest the quad first, over the next frames
	// (AddDeferredFloor) - see DeferredFloors. Detail (furnished) storeys and the ones around the quad go in right away.
	const bool bFloorStaging = !bSyncRegister && NumFloors > 8;
	const FVector FocusLocal = GetActorTransform().InverseTransformPosition(StageFocus);
	for (int32 F = 0; F < NumFloors; ++F)
	{
		const float Z0 = F * FloorH;
		const bool bDeferFloor = bFloorStaging && !IsDetailFloor(F) && F > 1
			&& (FocusLocal.Z < Z0 - 3.0f * FloorH || FocusLocal.Z > Z0 + 4.0f * FloorH);
		if (bDeferFloor)
		{
			// index, not pointer: the array may reallocate on later storeys
			SinkFloorIdx = DeferredFloors.AddDefaulted();
			DeferredFloors[SinkFloorIdx].Floor = F;
			FloorSink = &DeferredFloors[SinkFloorIdx].Parts;
		}
		auto SlabRect = [&](UInstancedStaticMeshComponent* Ism, float Ax, float Ay, float Bx, float By)
		{
			if (Bx - Ax < 20.0f || By - Ay < 20.0f)
			{
				return;
			}
			Box(Ism, FVector((Ax + Bx) * 0.5f, (Ay + By) * 0.5f, Z0 - 10.0f), FVector(Bx - Ax, By - Ay, 20.0f));
		};
		const float Ix0 = X0 + WallT * 0.5f, Ix1 = X1 - WallT * 0.5f, Iy0 = Y0 + WallT * 0.5f, Iy1 = Y1 - WallT * 0.5f;
		if (F == 0)
		{
			SlabRect(GroundSlab, Ix0, Iy0, Ix1, Iy1);
		}
		else
		{
			SlabRect(Slabs, Ix0, Iy0, Shaft.Min.X, Iy1);
			SlabRect(Slabs, Shaft.Max.X, Iy0, Ix1, Iy1);
			SlabRect(Slabs, Shaft.Min.X, Iy0, Shaft.Max.X, Shaft.Min.Y);
			SlabRect(Slabs, Shaft.Min.X, Shaft.Max.Y, Shaft.Max.X, Iy1);
			// Ceiling underside (the storey below reads as a finished ceiling)
			Box(Trim, FVector(Shaft.Min.X - 4.0f, Shaft.GetCenter().Y, Z0 - 10.0f), FVector(8.0f, Shaft.GetSize().Y, 20.0f));
		}
		if (bAtrium)
		{
			// Escalator pads at both ends of the escalator band on every upper floor.
			if (F > 0)
			{
				SlabRect(Slabs, Shaft.Min.X, Shaft.Min.Y, Shaft.Min.X + 250.0f, Shaft.Min.Y + 340.0f);
				SlabRect(Slabs, Shaft.Max.X - 250.0f, Shaft.Min.Y, Shaft.Max.X, Shaft.Min.Y + 340.0f);
				// Glass balustrade + steel handrail around the atrium (open at the pads).
				const float BZ = Z0 + 55.0f;
				Box(GlassWall, FVector(Shaft.GetCenter().X, Shaft.Max.Y, BZ), FVector(Shaft.GetSize().X, 4.0f, 110.0f));
				Box(Metal, FVector(Shaft.GetCenter().X, Shaft.Max.Y, Z0 + 112.0f), FVector(Shaft.GetSize().X, 8.0f, 6.0f));
				const float SideY0 = Shaft.Min.Y + 340.0f;
				const float SideLen = static_cast<float>(Shaft.Max.Y) - SideY0;
				for (float Sx : { static_cast<float>(Shaft.Min.X), static_cast<float>(Shaft.Max.X) })
				{
					Box(GlassWall, FVector(Sx, SideY0 + SideLen * 0.5f, BZ), FVector(4.0f, SideLen, 110.0f));
					Box(Metal, FVector(Sx, SideY0 + SideLen * 0.5f, Z0 + 112.0f), FVector(8.0f, SideLen, 6.0f));
				}
				Box(GlassWall, FVector(Shaft.GetCenter().X, Shaft.Min.Y, BZ), FVector(Shaft.GetSize().X - 500.0f, 4.0f, 110.0f));
				// Pad edges facing the atrium.
				for (float Px : { static_cast<float>(Shaft.Min.X) + 250.0f, static_cast<float>(Shaft.Max.X) - 250.0f })
				{
					Box(Metal, FVector(Px, Shaft.Min.Y + 340.0f * 0.5f, Z0 + 112.0f), FVector(6.0f, 6.0f, 6.0f));
				}
			}
			// Escalators up to the next floor: west->east and east->west, side by side.
			const float Dx = static_cast<float>(Shaft.GetSize().X) - 500.0f;
			if (F < NumFloors - 1 && Dx > FloorH * 1.4f)
			{
				const float Pitch = FMath::RadiansToDegrees(FMath::Atan2(FloorH, Dx));
				const float Len = FMath::Sqrt(Dx * Dx + FloorH * FloorH);
				for (int32 k = 0; k < 2; ++k)
				{
					const float Y = Shaft.Min.Y + 110.0f + k * 150.0f;
					const bool bEast = (k == 0) == (F % 2 == 0);
					const FVector Mid(Shaft.GetCenter().X, Y, Z0 + FloorH * 0.5f - 12.0f);
					const FRotator Rot(Pitch, bEast ? 0.0f : 180.0f, 0.0f);
					Box(Metal, Mid, FVector(Len, 110.0f, 30.0f), Rot);
					Box(Dark, Mid + FVector(0, 0, 16.0f), FVector(Len, 96.0f, 2.0f), Rot);
					for (float Sy : { -58.0f, 58.0f })
					{
						Box(GlassWall, Mid + FVector(0, Sy, 62.0f), FVector(Len, 4.0f, 90.0f), Rot);
						Box(Dark, Mid + FVector(0, Sy, 110.0f), FVector(Len, 8.0f, 8.0f), Rot);
					}
					Box(GlowCool, Mid + FVector(0, 0, -16.0f), FVector(Len * 0.9f, 20.0f, 2.0f), Rot);
				}
			}
		}
		else
		{
			if (F > 0)
			{
				// Railings around the shaft (open landing: the drone flies over them).
				const float SW = static_cast<float>(Shaft.GetSize().X), SD = static_cast<float>(Shaft.GetSize().Y);
				Box(Trim, FVector(Shaft.Min.X, Shaft.GetCenter().Y, Z0 + 52.0f), FVector(8.0f, SD, 105.0f));
				Box(Trim, FVector(Shaft.Max.X, Shaft.GetCenter().Y, Z0 + 52.0f), FVector(8.0f, SD, 105.0f));
				Box(Trim, FVector(Shaft.GetCenter().X, Shaft.Min.Y, Z0 + 52.0f), FVector(SW, 8.0f, 105.0f));
				Box(Trim, FVector(Shaft.GetCenter().X, Shaft.Max.Y, Z0 + 52.0f), FVector(SW, 8.0f, 105.0f));
			}
			if (NumFloors > 1 && F < NumFloors)
			{
				// Switch-back stairs along the shaft's -X side (the flight line stays clear beside them).
				const float StairW = 110.0f;
				const int32 Steps = 10;
				for (int32 S = 0; S < Steps && F < NumFloors - 0; ++S)
				{
					if (F == NumFloors - 1)
					{
						break;
					}
					const float Tt = (S + 0.5f) / Steps;
					const float Z = Z0 + FloorH * Tt;
					const float Y = Shaft.Min.Y + 40.0f + (static_cast<float>(Shaft.GetSize().Y) - 80.0f) * (F % 2 == 0 ? Tt : 1.0f - Tt);
					Box(Slabs, FVector(Shaft.Min.X + StairW * 0.5f + 10.0f, Y, Z), FVector(StairW, 55.0f, 14.0f));
				}
			}
			// Elevator-core columns at the shaft corners.
			for (int32 sx = 0; sx < 2; ++sx)
			{
				for (int32 sy = 0; sy < 2; ++sy)
				{
					const float Cx = sx ? Shaft.Max.X - 18.0f : Shaft.Min.X + 18.0f;
					const float Cy = sy ? Shaft.Max.Y - 18.0f : Shaft.Min.Y + 18.0f;
					Box(Trim, FVector(Cx, Cy, Z0 + FloorH * 0.5f), FVector(30.0f, 30.0f, FloorH - 20.0f));
				}
			}
			// Floor number glow beside the landing.
			if (NumFloors > 2)
			{
				Box(GlowCool, FVector(Shaft.Max.X + 48.0f, Shaft.Max.Y + 25.0f, Z0 + 230.0f), FVector(4.0f, 30.0f, 30.0f));
			}
		}
		if (!IsDetailFloor(F))
		{
			// Lightweight storey: a couple of ceiling strips so the windows read lit at night.
			const float Zc = Z0 + FloorH - 24.0f;
			Box(GlowWarm, FVector(0.0f, Y0 + 300.0f, Zc), FVector(FMath::Min(Half.X * 1.4f, 1600.0f), 16.0f, 6.0f));
			Box(GlowWarm, FVector(0.0f, Y1 - 300.0f, Zc), FVector(FMath::Min(Half.X * 1.4f, 1600.0f), 16.0f, 6.0f));
		}
		FloorSink = nullptr;
	}

	// ---- roof with the skylight over the shaft / atrium
	{
		auto RoofRect = [&](float Ax, float Ay, float Bx, float By)
		{
			if (Bx - Ax < 20.0f || By - Ay < 20.0f) return;
			Box(Slabs, FVector((Ax + Bx) * 0.5f, (Ay + By) * 0.5f, RoofZ + 15.0f), FVector(Bx - Ax, By - Ay, 30.0f));
		};
		RoofRect(X0, Y0, Shaft.Min.X, Y1);
		RoofRect(Shaft.Max.X, Y0, X1, Y1);
		RoofRect(Shaft.Min.X, Y0, Shaft.Max.X, Shaft.Min.Y);
		RoofRect(Shaft.Min.X, Shaft.Max.Y, Shaft.Max.X, Y1);
		AddOpening(EFpvWarOpeningKind::Skylight, NumFloors - 1, FVector(Shaft.GetCenter().X, Shaft.GetCenter().Y, RoofZ), FVector(0, 0, 1),
			static_cast<float>(Shaft.GetSize().X), static_cast<float>(Shaft.GetSize().Y), false);
		Box(GlowWarm, FVector(Shaft.GetCenter().X, Shaft.Min.Y - 30.0f, RoofZ + 40.0f), FVector(Shaft.GetSize().X * 0.6f, 20.0f, 20.0f));
		if (bAtrium)
		{
			// Steel lattice over the atrium skylight (wide bays, the flight line between two ribs).
			for (float Bx = ShaftFlight.X - 200.0f; Bx > Shaft.Min.X + 60.0f; Bx -= 420.0f)
			{
				Box(Metal, FVector(Bx, Shaft.GetCenter().Y, RoofZ + 20.0f), FVector(18.0f, Shaft.GetSize().Y, 30.0f));
			}
			for (float Bx = ShaftFlight.X + 200.0f; Bx < Shaft.Max.X - 60.0f; Bx += 420.0f)
			{
				Box(Metal, FVector(Bx, Shaft.GetCenter().Y, RoofZ + 20.0f), FVector(18.0f, Shaft.GetSize().Y, 30.0f));
			}
			Box(GlowCool, FVector(Shaft.GetCenter().X, Shaft.Max.Y + 10.0f, RoofZ + 40.0f), FVector(Shaft.GetSize().X, 14.0f, 10.0f));
		}
	}

	// ---- foundation, exterior walls, parapet
	Box(Exterior, FVector(0, 0, -Spec.Foundation * 0.5f - 0.5f), FVector(Half.X * 2 + WallT, Half.Y * 2 + WallT, Spec.Foundation - 1.0f));
	for (int32 F = 0; F < NumFloors; ++F)
	{
		const float Za = F * FloorH;
		const float Zb = Za + FloorH;
		WallX(Exterior, Y0, X0 - WallT * 0.5f, X1 + WallT * 0.5f, Za, Zb, WallT, SouthBand[F]);
		WallX(Exterior, Y1, X0 - WallT * 0.5f, X1 + WallT * 0.5f, Za, Zb, WallT, NorthBand[F]);
		WallY(Exterior, X0, Y0 + WallT * 0.5f, Y1 - WallT * 0.5f, Za, Zb, WallT, WestBand[F]);
		WallY(Exterior, X1, Y0 + WallT * 0.5f, Y1 - WallT * 0.5f, Za, Zb, WallT, EastBand[F]);
		if (F > 0)
		{
			// Slab edge bands on the facade.
			Box(Trim, FVector(0, Y0 - WallT * 0.5f - 3.0f, Za), FVector(Half.X * 2.0f + WallT + 6.0f, 6.0f, 18.0f));
			Box(Trim, FVector(0, Y1 + WallT * 0.5f + 3.0f, Za), FVector(Half.X * 2.0f + WallT + 6.0f, 6.0f, 18.0f));
			Box(Trim, FVector(X0 - WallT * 0.5f - 3.0f, 0, Za), FVector(6.0f, Half.Y * 2.0f + WallT, 18.0f));
			Box(Trim, FVector(X1 + WallT * 0.5f + 3.0f, 0, Za), FVector(6.0f, Half.Y * 2.0f + WallT, 18.0f));
		}
	}
	// glass tower curtain wall: full-height mullions on the pane edges, thin dividers on the painted bay lines
	if (Spec.bWinCurtain && NumFloors > 1)
	{
		const float Off = WallT * 0.5f + 4.0f;
		for (int32 Sd = 0; Sd < 4; ++Sd)
		{
			const float Zm0 = FMath::Max(FloorH, MullZ0[Sd]), Zm1 = RoofZ, Zmid = (Zm0 + Zm1) * 0.5f, Zlen = Zm1 - Zm0;
			const bool bAlongX = Sd < 2;
			const float Fixed = Sd == 0 ? Y0 - Off : (Sd == 1 ? Y1 + Off : (Sd == 2 ? X0 - Off : X1 + Off));
			for (int32 Tn = 0; Tn < 2; ++Tn)
			{
				const float Wd = Tn == 0 ? 10.0f : 4.0f;
				for (float U : (Tn == 0 ? MullMain[Sd] : MullThin[Sd]))
				{
					Box(Trim, bAlongX ? FVector(U, Fixed, Zmid) : FVector(Fixed, U, Zmid), bAlongX ? FVector(Wd, 8.0f, Zlen) : FVector(8.0f, Wd, Zlen));
				}
			}
		}
	}
	if (Spec.bWinCurtain)
	{
		UE_LOG(LogTemp, Log, TEXT("FPV war curtain: %d floors, mullions main %d/%d/%d/%d thin %d/%d/%d/%d, panes %d"), NumFloors, MullMain[0].Num(), MullMain[1].Num(), MullMain[2].Num(), MullMain[3].Num(),
			MullThin[0].Num(), MullThin[1].Num(), MullThin[2].Num(), MullThin[3].Num(), PaneOpening.Num());
	}
	// parapet up to the map block's roof line (no visible step when the twin streams in)
	const float ParH = FMath::Clamp(Spec.Height - RoofZ - 15.0f, 100.0f, 700.0f);
	Box(Exterior, FVector(0, Y0, RoofZ + 15.0f + ParH * 0.5f), FVector(Half.X * 2 + WallT, WallT, ParH));
	Box(Exterior, FVector(0, Y1, RoofZ + 15.0f + ParH * 0.5f), FVector(Half.X * 2 + WallT, WallT, ParH));
	Box(Exterior, FVector(X0, 0, RoofZ + 15.0f + ParH * 0.5f), FVector(WallT, Half.Y * 2 - WallT, ParH));
	Box(Exterior, FVector(X1, 0, RoofZ + 15.0f + ParH * 0.5f), FVector(WallT, Half.Y * 2 - WallT, ParH));

	// ---- interiors
	for (int32 F = 0; F < NumFloors; ++F)
	{
		if (!IsDetailFloor(F))
		{
			continue;
		}
		switch (T)
		{
		case EFpvWarBuildingType::Mall: FloorMall(F, R); break;
		case EFpvWarBuildingType::Warehouse: FloorWarehouse(F, R); break;
		case EFpvWarBuildingType::Office: if (F == 0) { FloorLobby(F, R, true); } else { FloorOffice(F, R); } break;
		case EFpvWarBuildingType::Apartment: if (F == 0) { FloorLobby(F, R, false); } else { FloorApartment(F, R); } break;
		case EFpvWarBuildingType::Cafe: if (F == 0) { FloorCafe(F, R); } else { FloorApartment(F, R); } break;
		default:
			if (F == 0 || (F == 1 && NumFloors <= 3 && (T == EFpvWarBuildingType::Market || T == EFpvWarBuildingType::Hardware || T == EFpvWarBuildingType::Shop)))
			{
				FloorRetail(F, R, T);
			}
			else
			{
				FloorApartment(F, R);
			}
			break;
		}
	}
	Frontage();

	// ---- verified flight path: street -> lobby -> shaft -> up -> top-floor landing
	{
		const float E = Entr[0];
		const float Cx = static_cast<float>(ShaftFlight.X);
		const float TopZ = (NumFloors - 1) * FloorH + 220.0f;
		LobbyPath.Add(FVector(E, Y0 - 350.0f, 160.0f));
		LobbyPath.Add(FVector(E, I.Min.Y + 180.0f, 160.0f));
		LobbyPath.Add(FVector(Cx, I.Min.Y + 180.0f, 160.0f));
		LobbyPath.Add(FVector(Cx, Shaft.Min.Y - RingW * 0.5f, 160.0f));
		LobbyPath.Add(FVector(ShaftFlight.X, ShaftFlight.Y, 160.0f));
		LobbyPath.Add(FVector(ShaftFlight.X, ShaftFlight.Y, TopZ));
		if (NumFloors > 1)
		{
			LobbyPath.Add(FVector(Landing.X, Landing.Y, TopZ));
		}
	}

	// One batched add per component (per-instance adds with collision were the bulk of the spawn cost).
	const double TFlush0 = FPlatformTime::Seconds();
	int32 Before = 0, After = 0;
	// Staged (streaming): physics bodies are ~85% of a twin's spawn cost, so components register visible without
	// collision now and get their bodies over the next frames (Tick, shared per-frame budget); big ones are split into
	// chunks so no single step is long. The director finishes a twin synchronously the moment the quad gets close.
	const bool bStage = !bSyncRegister;
	constexpr int32 ChunkN = 700;
	TArray<TPair<UInstancedStaticMeshComponent*, TArray<FTransform>>> Fill;
	for (TPair<UInstancedStaticMeshComponent*, TArray<FTransform>>& KV : Pending)
	{
		if (!KV.Key || KV.Value.Num() == 0)
		{
			continue;
		}
		Before += KV.Value.Num();
		if (KV.Key != GlassPanes && KV.Key != Shards && KV.Key->GetStaticMesh() == KitCopy.Cube)
		{
			MergeBoxes(KV.Value);
		}
		After += KV.Value.Num();
		if (bStage && KV.Key != GlassPanes && KV.Key != Shards && KV.Value.Num() > ChunkN
			&& KV.Key->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
		{
			UInstancedStaticMeshComponent* Src = KV.Key;
			// compact chunks (a couple of storeys each): near-the-quad finishing only touches what is close
			KV.Value.Sort([](const FTransform& A, const FTransform& B)
			{
				const int32 Za = FMath::FloorToInt32(A.GetLocation().Z / 700.0), Zb = FMath::FloorToInt32(B.GetLocation().Z / 700.0);
				return Za != Zb ? Za < Zb : A.GetLocation().X < B.GetLocation().X;
			});
			// The visual component keeps every instance (one proxy, no bodies); collision lives in hidden chunk
			// components that register near-the-quad first within the per-frame budget.
			for (int32 s = 0; s < KV.Value.Num(); s += ChunkN)
			{
				UInstancedStaticMeshComponent* Cc = MakeIsmRaw(Src->GetStaticMesh(), Src->GetMaterial(0), true);
				Cc->BodyInstance.CopyBodyInstancePropertiesFrom(&Src->BodyInstance);
				Cc->SetCastShadow(false);
				Cc->SetVisibility(false);
				Cc->SetHiddenInGame(true);
				Cc->ComponentTags = Src->ComponentTags;
				Cc->ComponentTags.Add(ColChunkTag);
				TArray<FTransform> Part(KV.Value.GetData() + s, FMath::Min(ChunkN, KV.Value.Num() - s));
				Fill.Emplace(Cc, MoveTemp(Part));
			}
			Src->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			FloorColSource.Add(Src);
		}
		Fill.Emplace(KV.Key, MoveTemp(KV.Value));
	}
	TMap<UInstancedStaticMeshComponent*, FBox> FillBox;
	const FTransform StageXf = GetActorTransform();
	for (TPair<UInstancedStaticMeshComponent*, TArray<FTransform>>& KV : Fill)
	{
		if (bStage)
		{
			const FBox Mb = KV.Key->GetStaticMesh() ? KV.Key->GetStaticMesh()->GetBounds().GetBox() : FBox(FVector(-50.0), FVector(50.0));
			FBox Lb(ForceInit);
			for (const FTransform& Ix : KV.Value)
			{
				Lb += Mb.TransformBy(Ix);
			}
			FillBox.Add(KV.Key, Lb.TransformBy(StageXf));
		}
		KV.Key->AddInstances(KV.Value, false, false, false);
	}
	Pending.Reset();
	bBatching = false;
	MergedFrom = Before;
	MergedTo = After;
	// Components nothing was put in stay unregistered (fewer primitives) except the ones that get instances later
	// (glass repair, shards). The shell (walls, slabs, glass, stairs, trim, lights) shows now; furniture / stock /
	// signage register over the next frames.
	const TSet<UInstancedStaticMeshComponent*> ShellSet = { Exterior, Walls, Slabs, GroundSlab, Trim, GlassPanes, GlassWall, Metal, Dark, Shards,
		GlowWarm, GlowCool, GlowSign, Fascia[0], Fascia[1], Fascia[2], Fascia[3] };
	const TSet<UInstancedStaticMeshComponent*>& Shell = ShellSet;
	Staged.Reset();
	for (UInstancedStaticMeshComponent* C : Isms)
	{
		if (!IsValid(C) || C->IsRegistered() || (C->GetInstanceCount() == 0 && C != GlassPanes && C != Shards))
		{
			continue;
		}
		if (!bStage)
		{
			C->RegisterComponent();
		}
		else if (Shell.Contains(C) || ShellChunks.Contains(C))
		{
			if (C->GetCollisionEnabled() != ECollisionEnabled::NoCollision && C->GetInstanceCount() > 0 && C != Shards)
			{
				FFpvStageItem It;
				It.C = C;
				It.Col = C->GetCollisionEnabled();
				It.Box = FillBox.Contains(C) ? FillBox[C] : FBox(GetActorLocation() - FVector(1.0e5), GetActorLocation() + FVector(1.0e5));
				Staged.Add(It);
				C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
			C->RegisterComponent();
		}
		else
		{
			FFpvStageItem It;
			It.C = C;
			It.bRegister = true;
			It.Box = FillBox.Contains(C) ? FillBox[C] : FBox(GetActorLocation() - FVector(1.0e5), GetActorLocation() + FVector(1.0e5));
			Staged.Add(It);
		}
	}
	ShellChunks.Reset();
	if (DeferredFloors.Num() > 0)
	{
		const FTransform Xf = GetActorTransform();
		const float Rr = static_cast<float>(Half.Size()) + WallT + 100.0f;
		for (FFpvDeferredFloor& Df : DeferredFloors)
		{
			FBox Wb(ForceInit);
			for (float Sx : { -Rr, Rr })
			{
				for (float Sy : { -Rr, Rr })
				{
					Wb += Xf.TransformPosition(FVector(Sx, Sy, Df.Floor * FloorH - 30.0f));
					Wb += Xf.TransformPosition(FVector(Sx, Sy, (Df.Floor + 1) * FloorH));
				}
			}
			Df.Box = Wb;
		}
	}
	if (Staged.Num() > 0 || DeferredFloors.Num() > 0)
	{
		SetActorTickEnabled(true);
	}
	LastFlushMs = (FPlatformTime::Seconds() - TFlush0) * 1000.0;

	// Drop components nothing was added to.
	auto Prune = [this](UInstancedStaticMeshComponent*& P)
	{
		if (P && P->GetInstanceCount() == 0)
		{
			Isms.Remove(P);
			P->DestroyComponent();
			P = nullptr;
		}
	};
	for (UInstancedStaticMeshComponent** P : { &Walls, &Wood, &Fabric, &Plant, &Metal, &Dark, &White, &Prim, &Sec, &Acc, &Prod[0], &Prod[1], &Prod[2],
		&Prod[3], &Prod[4], &Cans, &Drum[0], &Drum[1], &Bloom[0], &Bloom[1], &Bloom[2], &Bloom[3], &Fascia[0], &Fascia[1], &Fascia[2], &Fascia[3],
		&GlowBeacon, &GlowScreen, &GlassWall })
	{
		Prune(*P);
	}
}

// ---- per-floor scaffolding --------------------------------------------------------------------

namespace
{
	void GridFill(const FBox2D& I, float StepX, float StepY, TFunctionRef<void(const FVector2D&)> Fn)
	{
		for (float Y = static_cast<float>(I.Min.Y) + StepY * 0.5f; Y < I.Max.Y; Y += StepY)
		{
			for (float X = static_cast<float>(I.Min.X) + StepX * 0.5f; X < I.Max.X; X += StepX)
			{
				Fn(FVector2D(X, Y));
			}
		}
	}

	const TCHAR* const MallStoreNames[] = { TEXT("NOVA"), TEXT("LUMEN"), TEXT("ATELIER"), TEXT("PIXEL"), TEXT("VERDE"), TEXT("SOLE"),
		TEXT("AURA"), TEXT("MODA"), TEXT("TECHNO"), TEXT("CASA"), TEXT("KIDZ"), TEXT("SPORT+"), TEXT("OPTIKA"), TEXT("BEAUTE"), TEXT("BOOKS"),
		TEXT("DENIM CO"), TEXT("GADGET"), TEXT("TOY BOX"), TEXT("SNEAKR"), TEXT("HOME&CO") };
	const TCHAR* const FoodNames[] = { TEXT("NOODLE BAR"), TEXT("BURGER"), TEXT("SUSHI"), TEXT("TACOS"), TEXT("PIZZA"), TEXT("BOBA"),
		TEXT("SATAY"), TEXT("GELATO"), TEXT("CURRY"), TEXT("DIM SUM") };
}

void AFpvWarBuilding::CommonWalks(int32 F)
{
	FloorKeep.Reset();
	FloorOcc.Reset();
	FloorWin.Reset();
	FloorRoomStart = Rooms.Num();
	const FBox2D I = Interior();
	const float Ix0 = I.Min.X, Ix1 = I.Max.X, Iy0 = I.Min.Y, Iy1 = I.Max.Y;
	const float Z0 = F * FloorH;
	// Nothing tall in front of glazing (low displays may stand there: Place(..., bLow)).
	for (const FFpvWarOpening& O : Openings)
	{
		if (O.Floor != F || O.Kind != EFpvWarOpeningKind::Window)
		{
			continue;
		}
		const float Hw = O.Width * 0.5f + 30.0f;
		if (O.Normal.Y < -0.5f) { FloorWin.Add(BRect(O.Center.X - Hw, Iy0, O.Center.X + Hw, Iy0 + 250.0f)); }
		else if (O.Normal.Y > 0.5f) { FloorWin.Add(BRect(O.Center.X - Hw, Iy1 - 250.0f, O.Center.X + Hw, Iy1)); }
		else if (O.Normal.X < -0.5f) { FloorWin.Add(BRect(Ix0, O.Center.Y - Hw, Ix0 + 250.0f, O.Center.Y + Hw)); }
		else { FloorWin.Add(BRect(Ix1 - 250.0f, O.Center.Y - Hw, Ix1, O.Center.Y + Hw)); }
	}
	// Ring around the shaft / atrium: stair access, landing, concourse.
	const float Sx0 = Shaft.Min.X, Sx1 = Shaft.Max.X, Sy0 = Shaft.Min.Y, Sy1 = Shaft.Max.Y;
	AddRoom(BRect(Sx0 - RingW, Sy0 - RingW, Sx1 + RingW, Sy0), F, F == 0);
	AddRoom(BRect(Sx0 - RingW, Sy1, Sx1 + RingW, Sy1 + RingW), F, F == 0);
	AddRoom(BRect(Sx0 - RingW, Sy0 - RingW, Sx0, Sy1 + RingW), F, F == 0);
	AddRoom(BRect(Sx1, Sy0 - RingW, Sx1 + RingW, Sy1 + RingW), F, F == 0);
	if (F == 0)
	{
		// Street entrances -> front lane -> connector -> ring: the verified lobby flight line.
		for (const FFpvWarOpening& O : Openings)
		{
			if (O.Kind != EFpvWarOpeningKind::Entrance)
			{
				continue;
			}
			Keep(BRect(O.Center.X - O.Width * 0.5f - 40.0f, Iy0 - 20.0f, O.Center.X + O.Width * 0.5f + 40.0f, Iy0 + 430.0f));
			AddRoom(BRect(O.Center.X - O.Width * 0.5f + 30.0f, Iy0 + 30.0f, O.Center.X + O.Width * 0.5f - 30.0f, Iy0 + 400.0f), 0, true);
		}
		AddRoom(BRect(Ix0 + 40.0f, Iy0 + 60.0f, Ix1 - 40.0f, Iy0 + 300.0f), 0, true);
		const float Cx = ShaftFlight.X;
		AddRoom(BRect(Cx - 130.0f, Iy0 + 60.0f, Cx + 130.0f, Sy0 - RingW + 90.0f), 0, true);
		Keep(BRect(Cx - 150.0f, Iy0 + 40.0f, Cx + 150.0f, Sy0));
	}
	// The landing approach on every floor stays clear (shaft -> landing sweep).
	Keep(BRect(Sx1, ShaftFlight.Y - 110.0f, FMath::Max(static_cast<float>(Landing.X) + 120.0f, Sx1 + 60.0f), ShaftFlight.Y + 110.0f));

	// Real OSM indoor mapping on this level: its rooms / corridors become the partitions (glass-and-wall outline with a
	// doorway toward the core); the procedural fit-out only fills what is left.
	for (int32 k = 0; k < Spec.RealRooms.Num(); ++k)
	{
		if (!Spec.RealRoomLevel.IsValidIndex(k) || Spec.RealRoomLevel[k] != F)
		{
			continue;
		}
		const FBox2D B = BRect(FMath::Max(Spec.RealRooms[k].Min.X, I.Min.X), FMath::Max(Spec.RealRooms[k].Min.Y, I.Min.Y),
			FMath::Min(Spec.RealRooms[k].Max.X, I.Max.X), FMath::Min(Spec.RealRooms[k].Max.Y, I.Max.Y));
		if (B.GetSize().X < 250.0 || B.GetSize().Y < 250.0 || BoxHits(B, Shaft.ExpandBy(60.0f)))
		{
			continue;
		}
		const bool bCorridor = B.GetSize().X > 3.0 * B.GetSize().Y || B.GetSize().Y > 3.0 * B.GetSize().X;
		if (!bCorridor)
		{
			const float H = FloorH - 20.0f;
			const FVector2D Cn = B.GetCenter();
			const FVector2D ToCore = FVector2D(Shaft.GetCenter()) - Cn;
			const bool bDoorY = FMath::Abs(ToCore.Y) * B.GetSize().X > FMath::Abs(ToCore.X) * B.GetSize().Y;
			const float Door = 140.0f;
			auto Side = [&](bool bAlongX, float Fixed, float A0, float A1, bool bDoor)
			{
				TArray<FGap> G;
				if (bDoor)
				{
					FGap D; D.C = (A0 + A1) * 0.5f; D.W = Door; D.Z0 = Z0; D.Z1 = Z0 + 230.0f;
					G.Add(D);
				}
				if (bAlongX) { WallX(Walls, Fixed, A0, A1, Z0, Z0 + H, 10.0f, G); }
				else { WallY(Walls, Fixed, A0, A1, Z0, Z0 + H, 10.0f, G); }
			};
			const float X0 = B.Min.X, X1 = B.Max.X, Y0 = B.Min.Y, Y1 = B.Max.Y;
			const bool bNear = (X0 > Ix0 + 30.0f), bFar = (X1 < Ix1 - 30.0f), bLow = (Y0 > Iy0 + 30.0f), bHigh = (Y1 < Iy1 - 30.0f);
			if (bLow) { Side(true, Y0, X0, X1, bDoorY && ToCore.Y < 0); }
			if (bHigh) { Side(true, Y1, X0, X1, bDoorY && ToCore.Y > 0); }
			if (bNear) { Side(false, X0, Y0, Y1, !bDoorY && ToCore.X < 0); }
			if (bFar) { Side(false, X1, Y0, Y1, !bDoorY && ToCore.X > 0); }
			FloorOcc.Add(BRect(X0 - 6.0f, Y0 - 6.0f, X1 + 6.0f, Y0 + 6.0f));
			FloorOcc.Add(BRect(X0 - 6.0f, Y1 - 6.0f, X1 + 6.0f, Y1 + 6.0f));
			FloorOcc.Add(BRect(X0 - 6.0f, Y0, X0 + 6.0f, Y1));
			FloorOcc.Add(BRect(X1 - 6.0f, Y0, X1 + 6.0f, Y1));
			// doorway strip from inside the room out through the gap
			const FVector2D Dp = bDoorY ? FVector2D(Cn.X, ToCore.Y < 0 ? Y0 : Y1) : FVector2D(ToCore.X < 0 ? X0 : X1, Cn.Y);
			AddRoom(bDoorY ? BRect(Dp.X - 40.0f, Dp.Y - 130.0f, Dp.X + 40.0f, Dp.Y + 130.0f) : BRect(Dp.X - 130.0f, Dp.Y - 40.0f, Dp.X + 130.0f, Dp.Y + 40.0f), F, F == 0);
			AddRoom(B.ExpandBy(-60.0f).bIsValid ? BRect(X0 + 60.0f, Cn.Y - 70.0f, X1 - 60.0f, Cn.Y + 70.0f) : B, F, F == 0);
			AddRoom(BRect(Cn.X - 70.0f, Y0 + 60.0f, Cn.X + 70.0f, Y1 - 60.0f), F, F == 0);
		}
		else
		{
			AddRoom(B.ExpandBy(-30.0f), F, F == 0);
		}
	}
}

void AFpvWarBuilding::CeilingLights(int32 F, const FLinearColor& Color, float Lumens, bool bPanels)
{
	const FBox2D I = Interior();
	const float Z = F * FloorH + FloorH - 12.0f;
	UInstancedStaticMeshComponent* G = Color.B > Color.R ? GlowCool : GlowWarm;
	const float Step = bPanels ? 480.0f : 560.0f;
	GridFill(I.ExpandBy(-60.0f), Step, Step, [&](const FVector2D& P)
	{
		if (Shaft.ExpandBy(60.0f).IsInside(P))
		{
			return;
		}
		Box(G, FVector(P.X, P.Y, Z), bPanels ? FVector(120.0f, 60.0f, 4.0f) : FVector(24.0f, 240.0f, 4.0f));
	});
	const int32 NL = FMath::Clamp(static_cast<int32>(I.GetSize().X / 1400.0f), 1, 3);
	for (int32 i = 0; i < NL; ++i)
	{
		const float X = I.Min.X + I.GetSize().X * (i + 0.5f) / NL;
		for (float Y : { static_cast<float>(I.Min.Y) + 320.0f, static_cast<float>(I.Max.Y) - 320.0f })
		{
			if (!Shaft.ExpandBy(100.0f).IsInside(FVector2D(X, Y)))
			{
				AddLight(FVector(X, Y, Z - 40.0f), Lumens, 1500.0f, Color);
			}
		}
	}
}

// ---- retail: florist / hardware / supermarket / boutique / generic shop ---------------------

void AFpvWarBuilding::FloorRetail(int32 F, FRandomStream& R, EFpvWarBuildingType Kind)
{
	CommonWalks(F);
	const FBox2D I = Interior();
	const float Ix0 = I.Min.X, Ix1 = I.Max.X, Iy0 = I.Min.Y, Iy1 = I.Max.Y;
	const float Z0 = F * FloorH;
	const float Ceil = FloorH - 20.0f;
	const float FrontY = F == 0 ? Iy0 + 300.0f : Iy0 + 40.0f;
	if (F > 0)
	{
		AddRoom(BRect(Ix0 + 40.0f, Iy0 + 260.0f, Ix1 - 40.0f, Iy0 + 480.0f), F, false);
	}
	const float BackY0 = Iy1 - 420.0f, BackY1 = Iy1 - 200.0f;
	AddRoom(BRect(Ix0 + 40.0f, BackY0, Ix1 - 40.0f, BackY1), F, false);

	auto Shelves = [&](const FVector2D& C, float W, float D, float H, int32 Levels, bool bCans)
	{
		const float Len = D - 20.0f;
		for (int32 L = 0; L < Levels; ++L)
		{
			const float Zl = Z0 + 30.0f + (H - 50.0f) * (L + 0.5f) / Levels;
			for (int32 s = -1; s <= 1; s += 2)
			{
				const FVector2D Pp = C + FVector2D(s * (W * 0.5f - 14.0f), 0.0f);
				if (bCans)
				{
					for (int32 k = 0; k < 4; ++k)
					{
						Cyl(Cans, FVector(Pp.X, Pp.Y - Len * 0.5f + Len * (k + 0.5f) / 4.0f, Zl), 11.0f, 24.0f);
					}
				}
				else
				{
					Box(Prod[R.RandRange(0, 4)], FVector(Pp.X, Pp.Y, Zl), FVector(24.0f, Len, 28.0f));
				}
			}
		}
	};

	if (Kind == EFpvWarBuildingType::Florist || Kind == EFpvWarBuildingType::Boutique)
	{
		const bool bFlor = Kind == EFpvWarBuildingType::Florist;
		const float MidX = (Ix0 + Ix1) * 0.5f;
		AddRoom(BRect(MidX - 110.0f, FrontY - 60.0f, MidX + 110.0f, BackY0 + 80.0f), F, false);
		const FVector2D CounterC(Ix1 - 260.0f, Iy1 - 110.0f);
		if (Place(Wood, CounterC, 360.0f, 70.0f, 100.0f, Z0))
		{
			Box(Dark, FVector(CounterC.X - 100.0f, CounterC.Y, Z0 + 115.0f), FVector(40.0f, 30.0f, 30.0f));
			Box(Sec, FVector(CounterC.X, CounterC.Y - 36.0f, Z0 + 50.0f), FVector(360.0f, 4.0f, 60.0f));
		}
		if (!bFlor)
		{
			// fitting rooms along the back wall
			for (int32 k = 0; k < 3; ++k)
			{
				const FVector2D FC(Ix0 + 150.0f + k * 170.0f, Iy1 - 90.0f);
				if (Free(BRect(FC.X - 83.0f, FC.Y - 75.0f, FC.X + 83.0f, FC.Y + 75.0f)))
				{
					Box(Walls, FVector(FC.X - 80.0f, FC.Y, Z0 + 115.0f), FVector(6.0f, 150.0f, 230.0f));
					Box(Walls, FVector(FC.X + 80.0f, FC.Y, Z0 + 115.0f), FVector(6.0f, 150.0f, 230.0f));
					Box(Fabric, FVector(FC.X, FC.Y - 74.0f, Z0 + 120.0f), FVector(150.0f, 4.0f, 200.0f));
					Box(GlowWarm, FVector(FC.X, FC.Y + 50.0f, Z0 + 170.0f), FVector(30.0f, 4.0f, 50.0f));
					Occupy(FC, 166.0f, 150.0f, false);
				}
			}
		}
		GridFill(BRect(Ix0, FrontY, Ix1, BackY0), bFlor ? 230.0f : 260.0f, bFlor ? 200.0f : 220.0f, [&](const FVector2D& Pt)
		{
			if (bFlor)
			{
				if (R.FRand() < 0.55f)
				{
					// tiered flower stand
					if (Place(Wood, Pt, 150.0f, 90.0f, 40.0f, Z0))
					{
						Box(Wood, FVector(Pt.X, Pt.Y + 15.0f, Z0 + 60.0f), FVector(150.0f, 60.0f, 40.0f));
						Box(Wood, FVector(Pt.X, Pt.Y + 30.0f, Z0 + 100.0f), FVector(150.0f, 30.0f, 40.0f));
						for (int32 t = 0; t < 3; ++t)
						{
							for (int32 k = 0; k < 4; ++k)
							{
								Box(Bloom[R.RandRange(0, 3)], FVector(Pt.X - 54.0f + k * 36.0f, Pt.Y - 25.0f + t * 22.0f, Z0 + 52.0f + t * 40.0f), FVector(26.0f, 22.0f, 24.0f));
							}
						}
					}
				}
				else if (Place(Dark, Pt, 46.0f, 46.0f, 45.0f, Z0, false, true))
				{
					// bucket of stems (low: may stand at the glass)
					Box(Plant, FVector(Pt.X, Pt.Y, Z0 + 65.0f), FVector(18.0f, 18.0f, 40.0f));
					Box(Bloom[R.RandRange(0, 3)], FVector(Pt.X, Pt.Y, Z0 + 95.0f), FVector(48.0f, 48.0f, 32.0f));
				}
			}
			else if (R.FRand() < 0.5f)
			{
				// garment rail
				if (Place(Metal, Pt, 170.0f, 50.0f, 4.0f, Z0 + 150.0f))
				{
					Box(Metal, FVector(Pt.X - 80.0f, Pt.Y, Z0 + 76.0f), FVector(4.0f, 4.0f, 150.0f));
					Box(Metal, FVector(Pt.X + 80.0f, Pt.Y, Z0 + 76.0f), FVector(4.0f, 4.0f, 150.0f));
					for (int32 k = 0; k < 7; ++k)
					{
						Box(k % 2 ? Fabric : Prod[R.RandRange(0, 4)], FVector(Pt.X - 66.0f + k * 22.0f, Pt.Y, Z0 + 108.0f), FVector(6.0f, 46.0f, 78.0f));
					}
				}
			}
			else if (Place(Wood, Pt, 150.0f, 80.0f, 75.0f, Z0, false, true))
			{
				// folded-apparel table
				for (int32 k = 0; k < 4; ++k)
				{
					Box(Prod[R.RandRange(0, 4)], FVector(Pt.X - 54.0f + k * 36.0f, Pt.Y, Z0 + 83.0f), FVector(30.0f, 34.0f, 16.0f));
				}
			}
		});
		if (bFlor)
		{
			// hanging planters (no collision) + a green wall
			GridFill(BRect(Ix0, FrontY, Ix1, BackY0), 300.0f, 300.0f, [&](const FVector2D& Pt)
			{
				Box(Plant, FVector(Pt.X, Pt.Y, Z0 + Ceil - 70.0f), FVector(50.0f, 50.0f, 40.0f));
				Box(Bloom[R.RandRange(0, 3)], FVector(Pt.X, Pt.Y, Z0 + Ceil - 100.0f), FVector(30.0f, 30.0f, 22.0f));
				Box(GlowWarm, FVector(Pt.X, Pt.Y, Z0 + Ceil - 25.0f), FVector(2.0f, 2.0f, 50.0f));
			});
			Box(Plant, FVector(Ix0 + 6.0f, (Iy0 + Iy1) * 0.5f, Z0 + Ceil * 0.5f), FVector(10.0f, (Iy1 - Iy0) * 0.6f, Ceil * 0.6f));
		}
		else
		{
			GridFill(BRect(Ix0, FrontY, Ix1, BackY0), 360.0f, 360.0f, [&](const FVector2D& Pt)
			{
				Cyl(GlowWarm, FVector(Pt.X, Pt.Y, Z0 + Ceil - 4.0f), 12.0f, 6.0f);
			});
		}
		CeilingLights(F, Warm, bFlor ? 900.0f : 1300.0f, false);
		ConnectOverlaps(F, FloorRoomStart);
		return;
	}

	// gondola / rack aisles run front->back
	const bool bHard = Kind == EFpvWarBuildingType::Hardware;
	const bool bMarket = Kind == EFpvWarBuildingType::Market;
	const float AisleW = bHard ? 240.0f : (bMarket ? 210.0f : 180.0f);
	const float RackW = bHard ? 120.0f : 100.0f;
	const float RackH = FMath::Min(bHard ? 330.0f : (bMarket ? 175.0f : 155.0f), Ceil - 60.0f);
	const float CheckDepth = (F == 0 && !bHard) ? 320.0f : 0.0f;
	const float RackY0 = FrontY + 40.0f + CheckDepth;
	const float RackY1 = BackY0 - 40.0f;
	const float Pitch = AisleW + RackW + 60.0f;
	for (float X = Ix0 + 60.0f; X + AisleW < Ix1 - 40.0f; X += Pitch)
	{
		AddRoom(BRect(X, FrontY - 100.0f, X + AisleW, BackY0 + 100.0f), F, false);
	}
	for (float X = Ix0 + 60.0f + AisleW + 30.0f + RackW * 0.5f; X < Ix1 - 60.0f; X += Pitch)
	{
		for (float Y = RackY0 + 120.0f; Y + 120.0f <= RackY1; Y += 250.0f)
		{
			const FVector2D Pt(X, Y);
			UInstancedStaticMeshComponent* Body = bHard ? Metal : (bMarket ? White : Prim);
			if (!Place(Body, Pt, RackW * 0.35f, 240.0f, RackH, Z0))
			{
				continue;
			}
			Occupy(Pt, RackW, 240.0f, false);
			if (bHard)
			{
				// orange pallet-rack uprights + beams with paint / tools / pipes / lumber
				for (int32 s = -1; s <= 1; s += 2)
				{
					for (int32 e = -1; e <= 1; e += 2)
					{
						Box(Prim, FVector(X + s * RackW * 0.5f, Y + e * 118.0f, Z0 + RackH * 0.5f), FVector(8.0f, 8.0f, RackH));
					}
				}
				for (float Zb : { 90.0f, 180.0f, 270.0f })
				{
					if (Zb < RackH)
					{
						Box(Prim, FVector(X, Y, Z0 + Zb), FVector(RackW, 240.0f, 6.0f));
					}
				}
				const int32 Mode = R.RandRange(0, 3);
				if (Mode == 0) { Shelves(Pt, RackW, 240.0f, FMath::Min(RackH, 270.0f), 3, true); }
				else if (Mode == 1) { Shelves(Pt, RackW, 240.0f, FMath::Min(RackH, 270.0f), 3, false); }
				else if (Mode == 2)
				{
					for (int32 k = 0; k < 6; ++k)
					{
						Cyl(White, FVector(X - 40.0f + k * 16.0f, Y, Z0 + 196.0f), 6.0f, 230.0f, FRotator(90.0f, 90.0f, 0.0f));
					}
				}
				else
				{
					for (int32 k = 0; k < 5; ++k)
					{
						Box(Wood, FVector(X, Y, Z0 + 96.0f + k * 9.0f), FVector(RackW - 10.0f, 238.0f, 8.0f));
					}
				}
				Box(Drum[R.RandRange(0, 1)], FVector(X, Y + 60.0f, Z0 + RackH - 30.0f), FVector(70.0f, 60.0f, 50.0f));
			}
			else
			{
				Shelves(Pt, RackW, 240.0f, RackH, bMarket ? 4 : 3, !bMarket && R.FRand() < 0.3f);
				Box(Prim, FVector(X, Y, Z0 + RackH + 8.0f), FVector(RackW * 0.4f, 240.0f, 16.0f));
			}
		}
		// endcap facing the front
		const FVector2D EC(X, RackY0 + 30.0f);
		if (Place(Sec, EC, RackW, 70.0f, FMath::Min(RackH, 150.0f), Z0))
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Box(Prod[R.RandRange(0, 4)], FVector(EC.X, EC.Y - 30.0f, Z0 + 40.0f + k * 40.0f), FVector(RackW - 14.0f, 10.0f, 30.0f));
			}
		}
	}
	if (CheckDepth > 0.0f)
	{
		// checkout lanes with conveyors / registers / lane lights
		const float Cy = FrontY + 40.0f + CheckDepth * 0.5f;
		for (float X = Ix0 + 300.0f; X < Ix1 - 300.0f; X += 300.0f)
		{
			const FVector2D Pt(X, Cy);
			if (Place(bMarket ? White : Sec, Pt, 80.0f, 200.0f, 85.0f, Z0))
			{
				Box(Dark, FVector(X, Cy - 20.0f, Z0 + 87.0f), FVector(60.0f, 150.0f, 4.0f));
				Box(Dark, FVector(X, Cy + 80.0f, Z0 + 110.0f), FVector(34.0f, 26.0f, 40.0f));
				Box(GlowScreen ? GlowScreen : GlowCool, FVector(X, Cy + 80.0f, Z0 + 140.0f), FVector(30.0f, 3.0f, 20.0f));
				Box(GlowSign, FVector(X, Cy + 80.0f, Z0 + 230.0f), FVector(30.0f, 30.0f, 30.0f));
			}
		}
	}
	if (bMarket)
	{
		// refrigerated cases on the back wall, produce islands up front
		for (float X = Ix0 + 160.0f; X < Ix1 - 160.0f; X += 260.0f)
		{
			const FVector2D Pt(X, Iy1 - 90.0f);
			if (Place(White, Pt, 250.0f, 110.0f, 210.0f, Z0))
			{
				Box(GlassWall, FVector(X, Pt.Y - 57.0f, Z0 + 110.0f), FVector(240.0f, 4.0f, 180.0f));
				Box(GlowCool, FVector(X, Pt.Y - 50.0f, Z0 + 205.0f), FVector(240.0f, 6.0f, 6.0f));
				for (int32 k = 0; k < 4; ++k)
				{
					Box(Prod[R.RandRange(0, 4)], FVector(X, Pt.Y - 20.0f, Z0 + 40.0f + k * 42.0f), FVector(230.0f, 50.0f, 26.0f));
				}
			}
		}
		GridFill(BRect(Ix0, FrontY, Ix1, FrontY + 300.0f), 260.0f, 260.0f, [&](const FVector2D& Pt)
		{
			if (Place(Wood, Pt, 170.0f, 110.0f, 70.0f, Z0, false, true))
			{
				for (int32 k = 0; k < 6; ++k)
				{
					Box(Bloom[k % 4], FVector(Pt.X - 60.0f + (k % 3) * 60.0f, Pt.Y - 25.0f + (k / 3) * 50.0f, Z0 + 82.0f), FVector(44.0f, 40.0f, 24.0f));
				}
			}
		});
	}
	if (bHard)
	{
		// pegboards on the side walls, heavy counter by the entrance, lumber bay at the back
		for (float Y = RackY0; Y < RackY1; Y += 220.0f)
		{
			for (int32 s = 0; s < 2; ++s)
			{
				const float X = s ? Ix1 - 40.0f : Ix0 + 40.0f;
				if (Place(Prim, FVector2D(X, Y), 20.0f, 200.0f, 240.0f, Z0))
				{
					for (int32 k = 0; k < 6; ++k)
					{
						Box(k % 2 ? Metal : Prod[R.RandRange(0, 4)], FVector(X + (s ? -14.0f : 14.0f), Y - 75.0f + k * 30.0f, Z0 + 90.0f + (k % 3) * 50.0f), FVector(8.0f, 18.0f, 30.0f));
					}
				}
			}
		}
		const FVector2D CC(Ix1 - 300.0f, FrontY + 140.0f);
		if (Place(Metal, CC, 300.0f, 90.0f, 100.0f, Z0))
		{
			Box(Prim, FVector(CC.X, CC.Y - 46.0f, Z0 + 50.0f), FVector(300.0f, 4.0f, 90.0f));
			Box(Dark, FVector(CC.X + 80.0f, CC.Y, Z0 + 120.0f), FVector(34.0f, 26.0f, 40.0f));
		}
		GridFill(BRect(Ix0, BackY1, Ix1, Iy1), 280.0f, 180.0f, [&](const FVector2D& Pt)
		{
			if (Place(Wood, Pt, 260.0f, 110.0f, 90.0f, Z0))
			{
				for (int32 k = 0; k < 3; ++k)
				{
					Box(Wood, FVector(Pt.X, Pt.Y, Z0 + 100.0f + k * 12.0f), FVector(250.0f, 100.0f, 10.0f));
				}
			}
		});
		CeilingLights(F, Cool, 2200.0f, false);
	}
	else
	{
		CeilingLights(F, bMarket ? Cool : Warm, 1600.0f, true);
	}
	ConnectOverlaps(F, FloorRoomStart);
}

// ---- cafe --------------------------------------------------------------------------------------

void AFpvWarBuilding::FloorCafe(int32 F, FRandomStream& R)
{
	CommonWalks(F);
	const FBox2D I = Interior();
	const float Ix0 = I.Min.X, Ix1 = I.Max.X, Iy0 = I.Min.Y, Iy1 = I.Max.Y;
	const float Z0 = F * FloorH;
	const float Ceil = FloorH - 20.0f;
	// espresso bar along the back wall, kitchen pass-through behind it
	const float BarY = Iy1 - 200.0f;
	const float BarX0 = FMath::Max(Ix0 + 80.0f, static_cast<float>(Shaft.Max.X) + RingW + 40.0f);
	const float BarX1 = Ix1 - 80.0f;
	AddRoom(BRect(Ix0 + 40.0f, BarY - 330.0f, Ix1 - 40.0f, BarY - 110.0f), F, false);
	AddRoom(BRect((Ix0 + Ix1) * 0.5f - 120.0f, Iy0 + 200.0f, (Ix0 + Ix1) * 0.5f + 120.0f, BarY - 200.0f), F, false);
	if (BarX1 - BarX0 > 300.0f)
	{
		const float L = BarX1 - BarX0;
		const FVector2D BC((BarX0 + BarX1) * 0.5f, BarY);
		if (Place(Wood, BC, L, 70.0f, 105.0f, Z0))
		{
			Box(Dark, FVector(BC.X, BC.Y, Z0 + 107.0f), FVector(L + 10.0f, 80.0f, 4.0f));
			Box(Metal, FVector(BC.X - L * 0.3f, BC.Y + 10.0f, Z0 + 140.0f), FVector(70.0f, 50.0f, 60.0f));
			Box(GlowWarm, FVector(BC.X - L * 0.3f, BC.Y - 16.0f, Z0 + 150.0f), FVector(50.0f, 2.0f, 6.0f));
			Box(GlassWall, FVector(BC.X + L * 0.2f, BC.Y - 10.0f, Z0 + 135.0f), FVector(FMath::Min(220.0f, L * 0.3f), 56.0f, 50.0f));
			for (int32 k = 0; k < 6; ++k)
			{
				Box(Prod[1 + (k % 3)], FVector(BC.X + L * 0.2f - 80.0f + k * 32.0f, BC.Y - 10.0f, Z0 + 120.0f), FVector(22.0f, 22.0f, 12.0f));
			}
			if (Free(BRect(BC.X - L * 0.5f, Iy1 - 66.0f, BC.X + L * 0.5f, Iy1)))
			{
				Box(Dark, FVector(BC.X, Iy1 - 8.0f, Z0 + 230.0f), FVector(FMath::Min(L, 420.0f), 6.0f, 90.0f));
				Box(GlowWarm, FVector(BC.X, Iy1 - 12.0f, Z0 + 280.0f), FVector(FMath::Min(L, 420.0f), 2.0f, 6.0f));
				Box(Walls, FVector(BC.X, Iy1 - 60.0f, Z0 + 40.0f), FVector(L, 10.0f, 80.0f));
				Box(Walls, FVector(BC.X, Iy1 - 60.0f, Z0 + (Ceil + 180.0f) * 0.5f), FVector(L, 10.0f, Ceil - 180.0f));
				Occupy(FVector2D(BC.X, Iy1 - 60.0f), L, 12.0f, false);
			}
			for (float X = BarX0 + 50.0f; X < BarX1 - 30.0f; X += 75.0f)
			{
				const FVector2D S(X, BarY - 75.0f);
				if (Free(BRect(S.X - 18.0f, S.Y - 18.0f, S.X + 18.0f, S.Y + 18.0f)))
				{
					Cyl(Dark, FVector(S.X, S.Y, Z0 + 37.0f), 16.0f, 74.0f);
					Cyl(Fabric, FVector(S.X, S.Y, Z0 + 76.0f), 19.0f, 6.0f);
					Occupy(S, 38.0f, 38.0f, false);
				}
			}
		}
	}
	// booths on the side walls, two-tops elsewhere, an amber pendant over every table
	for (float Y = Iy0 + 420.0f; Y < BarY - 360.0f; Y += 230.0f)
	{
		for (int32 s = 0; s < 2; ++s)
		{
			const float X = s ? Ix1 - 85.0f : Ix0 + 85.0f;
			if (Place(Fabric, FVector2D(X, Y), 150.0f, 60.0f, 45.0f, Z0, true, true))
			{
				Box(Fabric, FVector(X + (s ? 30.0f : -30.0f), Y, Z0 + 80.0f), FVector(10.0f, 150.0f, 70.0f));
				const float Tx = X + (s ? -75.0f : 75.0f);
				if (Place(Wood, FVector2D(Tx, Y), 70.0f, 120.0f, 74.0f, Z0, false, true))
				{
					Box(GlowWarm, FVector(Tx, Y, Z0 + Ceil - 90.0f), FVector(20.0f, 20.0f, 16.0f));
				}
			}
		}
	}
	GridFill(BRect(Ix0 + 120.0f, Iy0 + 300.0f, Ix1 - 120.0f, BarY - 330.0f), 200.0f, 200.0f, [&](const FVector2D& Pt)
	{
		if (Free(BRect(Pt.X - 75.0f, Pt.Y - 36.0f, Pt.X + 75.0f, Pt.Y + 36.0f)) && Place(Wood, Pt, 70.0f, 70.0f, 74.0f, Z0, false, true))
		{
			Cyl(Dark, FVector(Pt.X - 55.0f, Pt.Y, Z0 + 23.0f), 18.0f, 46.0f);
			Cyl(Dark, FVector(Pt.X + 55.0f, Pt.Y, Z0 + 23.0f), 18.0f, 46.0f);
			Occupy(Pt, 150.0f, 50.0f, false);
			Box(GlowWarm, FVector(Pt.X, Pt.Y, Z0 + Ceil - 90.0f), FVector(20.0f, 20.0f, 16.0f));
			Box(Dark, FVector(Pt.X, Pt.Y, Z0 + Ceil - 40.0f), FVector(1.5f, 1.5f, 80.0f));
		}
	});
	CeilingLights(F, Warm, 900.0f, false);
	ConnectOverlaps(F, FloorRoomStart);
}

// ---- tower lobby -------------------------------------------------------------------------------

void AFpvWarBuilding::FloorLobby(int32 F, FRandomStream& R, bool bOffice)
{
	CommonWalks(F);
	const FBox2D I = Interior();
	const float Ix0 = I.Min.X, Ix1 = I.Max.X, Iy0 = I.Min.Y, Iy1 = I.Max.Y;
	const float Z0 = F * FloorH;
	const float Cx = ShaftFlight.X;
	// stone inlay + reception desk with a lit logo wall
	Box(White, FVector((Ix0 + Ix1) * 0.5f, Iy0 + 180.0f, Z0 + 0.25f), FVector(Ix1 - Ix0 - 80.0f, 240.0f, 0.5f));
	const FVector2D DC(FMath::Clamp(Cx + 520.0f, Ix0 + 300.0f, Ix1 - 300.0f), Iy0 + 560.0f);
	if (Place(bOffice ? White : Wood, DC, 420.0f, 80.0f, 110.0f, Z0))
	{
		Box(Dark, FVector(DC.X, DC.Y, Z0 + 112.0f), FVector(430.0f, 90.0f, 4.0f));
		Box(GlowCool, FVector(DC.X, DC.Y - 42.0f, Z0 + 20.0f), FVector(420.0f, 2.0f, 6.0f));
		Box(Dark, FVector(DC.X - 100.0f, DC.Y + 15.0f, Z0 + 135.0f), FVector(50.0f, 6.0f, 34.0f));
		Box(GlowScreen ? GlowScreen : GlowCool, FVector(DC.X - 100.0f, DC.Y + 11.0f, Z0 + 135.0f), FVector(46.0f, 2.0f, 30.0f));
		const FVector2D WC(DC.X, DC.Y + 200.0f);
		if (Free(BRect(WC.X - 250.0f, WC.Y - 10.0f, WC.X + 250.0f, WC.Y + 10.0f)))
		{
			Box(bOffice ? Dark : Wood, FVector(WC.X, WC.Y, Z0 + FloorH * 0.5f), FVector(500.0f, 16.0f, FloorH - 30.0f));
			Box(GlowSign, FVector(WC.X, WC.Y - 10.0f, Z0 + 200.0f), FVector(220.0f, 4.0f, 40.0f));
			Occupy(WC, 500.0f, 20.0f, false);
		}
	}
	// lounge, plants, mailboxes for residences
	const FVector2D LC(FMath::Clamp(Cx - 560.0f, Ix0 + 300.0f, Ix1 - 300.0f), Iy0 + 600.0f);
	if (Place(Fabric, LC + FVector2D(0, -80.0f), 240.0f, 80.0f, 45.0f, Z0, false, true))
	{
		Box(Fabric, FVector(LC.X, LC.Y - 115.0f, Z0 + 75.0f), FVector(240.0f, 12.0f, 60.0f));
		Place(Fabric, LC + FVector2D(0, 120.0f), 240.0f, 80.0f, 45.0f, Z0, false, true);
		Place(Dark, LC + FVector2D(0, 20.0f), 120.0f, 60.0f, 40.0f, Z0, false, true);
	}
	GridFill(I, 600.0f, 600.0f, [&](const FVector2D& Pt)
	{
		const FVector2D Q = Pt + FVector2D(R.FRandRange(-120.0f, 120.0f), R.FRandRange(-120.0f, 120.0f));
		if (Place(Dark, Q, 60.0f, 60.0f, 60.0f, Z0))
		{
			Box(Plant, FVector(Q.X, Q.Y, Z0 + 120.0f), FVector(80.0f, 80.0f, 110.0f));
		}
	});
	if (!bOffice)
	{
		const FVector2D MB(Ix0 + 30.0f, (Iy0 + Iy1) * 0.5f);
		if (Place(Metal, MB, 20.0f, 300.0f, 180.0f, Z0))
		{
			for (int32 k = 0; k < 8; ++k)
			{
				Box(Dark, FVector(MB.X + 11.0f, MB.Y - 130.0f + (k % 4) * 86.0f, Z0 + 60.0f + (k / 4) * 70.0f), FVector(2.0f, 70.0f, 50.0f));
			}
		}
	}
	CeilingLights(F, bOffice ? Cool : Warm, 2000.0f, bOffice);
	ConnectOverlaps(F, FloorRoomStart);
}

// ---- office floor: open plan, glass meeting rooms ------------------------------------------

void AFpvWarBuilding::FloorOffice(int32 F, FRandomStream& R)
{
	CommonWalks(F);
	const FBox2D I = Interior();
	const float Ix0 = I.Min.X, Ix1 = I.Max.X, Iy0 = I.Min.Y, Iy1 = I.Max.Y;
	const float Z0 = F * FloorH;
	const float Sy0 = Shaft.Min.Y, Sy1 = Shaft.Max.Y;
	const float ScX = Shaft.GetCenter().X;
	const float SpineS = FMath::Max(Iy0 + 420.0f, Sy0 - RingW - 520.0f);
	const float SpineN = FMath::Min(Iy1 - 420.0f, Sy1 + RingW + 520.0f);
	AddRoom(BRect(Ix0 + 300.0f, SpineS - 100.0f, Ix1 - 300.0f, SpineS + 100.0f), F, false);
	AddRoom(BRect(Ix0 + 300.0f, SpineN - 100.0f, Ix1 - 300.0f, SpineN + 100.0f), F, false);
	AddRoom(BRect(ScX - 100.0f, SpineS - 100.0f, ScX + 100.0f, Sy0 - RingW + 80.0f), F, false);
	AddRoom(BRect(ScX - 100.0f, Sy1 + RingW - 80.0f, ScX + 100.0f, SpineN + 100.0f), F, false);
	auto Meeting = [&](float X0m, float Y0m, float Wm, float Dm, bool bDoorNorth, float SpineY)
	{
		if (Wm < 400.0f || Dm < 410.0f)
		{
			return;
		}
		const FBox2D B = BRect(X0m, Y0m, X0m + Wm, Y0m + Dm);
		if (!Free(B))
		{
			return;
		}
		const float Cx = X0m + Wm * 0.5f;
		const float DoorW = 160.0f;
		const float H = FloorH - 20.0f;
		const float Zc = Z0 + H * 0.5f;
		const float DoorY = bDoorNorth ? Y0m + Dm : Y0m;
		const float OtherY = bDoorNorth ? Y0m : Y0m + Dm;
		Box(GlassWall, FVector(X0m + (Wm - DoorW) * 0.25f, DoorY, Zc), FVector((Wm - DoorW) * 0.5f, 4.0f, H));
		Box(GlassWall, FVector(X0m + Wm - (Wm - DoorW) * 0.25f, DoorY, Zc), FVector((Wm - DoorW) * 0.5f, 4.0f, H));
		Box(Walls, FVector(Cx, DoorY, Z0 + H - 30.0f), FVector(DoorW, 6.0f, 60.0f));
		Box(GlassWall, FVector(Cx, OtherY, Zc), FVector(Wm, 4.0f, H));
		Box(GlassWall, FVector(X0m, Y0m + Dm * 0.5f, Zc), FVector(4.0f, Dm, H));
		Box(GlassWall, FVector(X0m + Wm, Y0m + Dm * 0.5f, Zc), FVector(4.0f, Dm, H));
		FloorOcc.Add(B);
		// table toward the far wall, chairs on its far side: the door side stays a clear walk strip
		const float Ty = Y0m + Dm * (bDoorNorth ? 0.4f : 0.6f);
		Box(Wood, FVector(Cx, Ty, Z0 + 37.0f), FVector(Wm * 0.5f, 110.0f, 74.0f));
		for (int32 k = -1; k <= 1; ++k)
		{
			Box(Dark, FVector(Cx + k * Wm * 0.16f, Ty + (bDoorNorth ? -85.0f : 85.0f), Z0 + 45.0f), FVector(45.0f, 45.0f, 90.0f));
		}
		Box(GlowScreen ? GlowScreen : GlowCool, FVector(X0m + 8.0f, Y0m + Dm * 0.5f, Z0 + 160.0f), FVector(3.0f, 160.0f, 90.0f));
		AddRoom(BRect(X0m + 40.0f, bDoorNorth ? Y0m + Dm - 160.0f : Y0m + 40.0f, X0m + Wm - 40.0f, bDoorNorth ? Y0m + Dm - 40.0f : Y0m + 160.0f), F, false);
		const float S0 = bDoorNorth ? Y0m + Dm - 120.0f : SpineY;
		const float S1 = bDoorNorth ? SpineY : Y0m + 120.0f;
		AddRoom(BRect(Cx - 50.0f, FMath::Min(S0, S1), Cx + 50.0f, FMath::Max(S0, S1)), F, false);
	};
	const float MW = FMath::Clamp((Ix1 - Ix0) * 0.22f, 500.0f, 800.0f);
	const float DN = FMath::Min(480.0f, Iy1 - SpineN - 400.0f);
	const float DS = FMath::Min(480.0f, SpineS - Iy0 - 400.0f);
	Meeting(Ix0 + 300.0f, SpineN + 150.0f, MW, DN, false, SpineN);
	Meeting(Ix1 - 300.0f - MW, SpineS - 150.0f - DS, MW, DS, true, SpineS);
	// desk pods: 2x2 desks, dual monitors, task chairs, glass divider
	GridFill(I, 400.0f, 380.0f, [&](const FVector2D& Pt)
	{
		if (!Free(BRect(Pt.X - 170.0f, Pt.Y - 170.0f, Pt.X + 170.0f, Pt.Y + 170.0f)))
		{
			return;
		}
		Box(White, FVector(Pt.X, Pt.Y, Z0 + 37.0f), FVector(320.0f, 160.0f, 74.0f));
		Box(GlassWall, FVector(Pt.X, Pt.Y, Z0 + 100.0f), FVector(320.0f, 4.0f, 50.0f));
		for (int32 s = -1; s <= 1; s += 2)
		{
			for (int32 k = -1; k <= 1; k += 2)
			{
				const float Dx = Pt.X + k * 80.0f;
				const float Dy = Pt.Y + s * 40.0f;
				Box(Dark, FVector(Dx - 26.0f, Dy - s * 22.0f, Z0 + 100.0f), FVector(48.0f, 3.0f, 30.0f), FRotator(0.0f, s * k * 8.0f, 0.0f));
				Box(Dark, FVector(Dx + 26.0f, Dy - s * 22.0f, Z0 + 100.0f), FVector(48.0f, 3.0f, 30.0f), FRotator(0.0f, -s * k * 8.0f, 0.0f));
				if (GlowScreen && R.FRand() < 0.7f)
				{
					Box(GlowScreen, FVector(Dx - 26.0f, Dy - s * 20.0f, Z0 + 100.0f), FVector(44.0f, 1.0f, 26.0f), FRotator(0.0f, s * k * 8.0f, 0.0f));
				}
				Box(Dark, FVector(Dx, Pt.Y + s * 125.0f, Z0 + 48.0f), FVector(52.0f, 52.0f, 96.0f));
			}
		}
		FloorOcc.Add(BRect(Pt.X - 165.0f, Pt.Y - 160.0f, Pt.X + 165.0f, Pt.Y + 160.0f));
		if (R.FRand() < 0.35f && Place(Dark, FVector2D(Pt.X + 200.0f, Pt.Y), 40.0f, 40.0f, 40.0f, Z0))
		{
			Box(Plant, FVector(Pt.X + 200.0f, Pt.Y, Z0 + 85.0f), FVector(60.0f, 60.0f, 90.0f));
		}
	});
	CeilingLights(F, Cool, 1800.0f, true);
	ConnectOverlaps(F, FloorRoomStart);
}

// ---- residential floor: double-loaded corridors, furnished units ---------------------------

void AFpvWarBuilding::FloorApartment(int32 F, FRandomStream& R)
{
	CommonWalks(F);
	const FBox2D I = Interior();
	const float Ix0 = I.Min.X, Ix1 = I.Max.X, Iy0 = I.Min.Y, Iy1 = I.Max.Y;
	const float Z0 = F * FloorH;
	const float H = FloorH - 20.0f;
	const float Sy0 = Shaft.Min.Y, Sy1 = Shaft.Max.Y;
	const bool bHasReal = Spec.RealRoomLevel.Contains(F);
	auto Band = [&](bool bSouth)
	{
		// corridor overlaps the core ring by 100 (walk), walls >= 30 from every walk rect
		const float C0 = bSouth ? Sy0 - RingW - 120.0f : Sy1 + RingW - 130.0f;
		const float C1 = C0 + 250.0f;
		const float U0 = bSouth ? Iy0 : C1 + 20.0f;
		const float U1 = bSouth ? C0 - 20.0f : Iy1;
		if (bHasReal || U1 - U0 < 380.0f)
		{
			// shallow band (or real indoor mapping): open lounge strip, no unit partitions
			AddRoom(BRect(Ix0 + 60.0f, bSouth ? Iy0 + 260.0f : Iy1 - 480.0f, Ix1 - 60.0f, bSouth ? Iy0 + 480.0f : Iy1 - 260.0f), F, false);
			return;
		}
		AddRoom(BRect(Ix0 + 60.0f, C0 + 30.0f, Ix1 - 60.0f, C1 - 30.0f), F, false);
		const float WallY = bSouth ? C0 - 10.0f : C1 + 10.0f;
		// unit boundaries fall between the windows of this facade
		TArray<float> Win;
		for (const FFpvWarOpening& O : Openings)
		{
			if (O.Floor == F && O.Kind == EFpvWarOpeningKind::Window && (bSouth ? O.Normal.Y < -0.5f : O.Normal.Y > 0.5f))
			{
				Win.Add(O.Center.X);
			}
		}
		Win.Sort();
		TArray<float> Cuts;
		Cuts.Add(Ix0);
		if (Win.Num() >= 3)
		{
			for (int32 k = 2; k < Win.Num(); k += 2)
			{
				Cuts.Add((Win[k - 1] + Win[k]) * 0.5f);
			}
		}
		else
		{
			for (float X = Ix0 + 800.0f; X < Ix1 - 400.0f; X += 800.0f) { Cuts.Add(X); }
		}
		Cuts.Add(Ix1);
		TArray<FGap> Gaps;
		for (int32 u = 0; u + 1 < Cuts.Num(); ++u)
		{
			const float A = Cuts[u], B = Cuts[u + 1];
			if (B - A < 360.0f)
			{
				continue;
			}
			const float DoorX = A + 130.0f;
			FGap G; G.C = DoorX; G.W = 140.0f; G.Z0 = Z0; G.Z1 = Z0 + 220.0f;
			Gaps.Add(G);
			if (u > 0)
			{
				Box(Walls, FVector(A, (U0 + U1) * 0.5f, Z0 + H * 0.5f), FVector(12.0f, U1 - U0, H));
				FloorOcc.Add(BRect(A - 8.0f, U0, A + 8.0f, U1));
			}
			const float Wy0 = bSouth ? U1 - 300.0f : U0 + 40.0f;
			const float Wy1 = bSouth ? U1 - 40.0f : U0 + 300.0f;
			AddRoom(BRect(A + 50.0f, Wy0, B - 50.0f, Wy1), F, false);
			AddRoom(BRect(DoorX - 40.0f, bSouth ? U1 - 120.0f : C1 - 110.0f, DoorX + 40.0f, bSouth ? C0 + 110.0f : U0 + 120.0f), F, false);
			Box(Wood, FVector(DoorX + 80.0f, WallY + (bSouth ? -8.0f : 8.0f), Z0 + 110.0f), FVector(8.0f, 4.0f, 220.0f));
			const float FacY = bSouth ? U0 + 60.0f : U1 - 60.0f;
			const float BedY = bSouth ? U0 + 290.0f : U1 - 290.0f;
			if (!Place(Fabric, FVector2D(B - 170.0f, BedY), 200.0f, 160.0f, 50.0f, Z0, false, true))
			{
				Place(Fabric, FVector2D(B - 170.0f, (U0 + U1) * 0.5f), 200.0f, 160.0f, 50.0f, Z0, false, true);
			}
			Place(Fabric, FVector2D(A + 170.0f, FacY + (bSouth ? 60.0f : -60.0f)), 200.0f, 80.0f, 45.0f, Z0, false, true);
			Place(Wood, FVector2D((A + B) * 0.5f, FacY + (bSouth ? 170.0f : -170.0f)), 110.0f, 70.0f, 40.0f, Z0, false, true);
			if (Place(White, FVector2D(A + 50.0f, (U0 + U1) * 0.5f), 60.0f, 240.0f, 90.0f, Z0))
			{
				Box(Dark, FVector(A + 50.0f, (U0 + U1) * 0.5f, Z0 + 92.0f), FVector(62.0f, 242.0f, 4.0f));
				Box(White, FVector(A + 30.0f, (U0 + U1) * 0.5f, Z0 + 190.0f), FVector(30.0f, 240.0f, 70.0f));
			}
			Place(Dark, FVector2D(B - 30.0f, FacY + (bSouth ? 70.0f : -70.0f)), 30.0f, 120.0f, 60.0f, Z0, false, true);
			if (R.FRand() < 0.6f)
			{
				Box(GlowWarm, FVector((A + B) * 0.5f, (U0 + U1) * 0.5f, Z0 + H - 8.0f), FVector(60.0f, 60.0f, 4.0f));
			}
		}
		WallX(Walls, WallY, Ix0, Ix1, Z0, Z0 + H, 12.0f, Gaps);
		FloorOcc.Add(BRect(Ix0, WallY - 8.0f, Ix1, WallY + 8.0f));
	};
	Band(true);
	Band(false);
	for (float Y : { Sy0 - RingW - 90.0f, Sy1 + RingW + 90.0f })
	{
		for (float X = Ix0 + 300.0f; X < Ix1 - 200.0f; X += 500.0f)
		{
			Box(GlowWarm, FVector(X, Y, Z0 + H - 6.0f), FVector(40.0f, 40.0f, 4.0f));
		}
		AddLight(FVector((Ix0 + Ix1) * 0.5f, Y, Z0 + H - 40.0f), 900.0f, 1200.0f, Warm);
	}
	ConnectOverlaps(F, FloorRoomStart);
}

// ---- warehouse ----------------------------------------------------------------------------------

void AFpvWarBuilding::FloorWarehouse(int32 F, FRandomStream& R)
{
	CommonWalks(F);
	const FBox2D I = Interior();
	const float Ix0 = I.Min.X, Ix1 = I.Max.X, Iy0 = I.Min.Y, Iy1 = I.Max.Y;
	const float Z0 = F * FloorH;
	const float H = FloorH - 20.0f;
	const float Pitch = 600.0f;
	for (float X = Ix0 + 80.0f; X + 300.0f < Ix1 - 40.0f; X += Pitch)
	{
		AddRoom(BRect(X, Iy0 + 200.0f, X + 300.0f, Iy1 - 260.0f), F, false);
	}
	AddRoom(BRect(Ix0 + 40.0f, Iy1 - 460.0f, Ix1 - 40.0f, Iy1 - 220.0f), F, false);
	// high-bay columns
	GridFill(I, 1200.0f, 1000.0f, [&](const FVector2D& Pt)
	{
		if (Place(Metal, Pt, 40.0f, 40.0f, H, Z0))
		{
			Box(Acc, FVector(Pt.X, Pt.Y, Z0 + 60.0f), FVector(44.0f, 44.0f, 120.0f));
		}
	});
	// pallet racking between the forklift aisles
	const float RackH = FMath::Min(H - 120.0f, 650.0f);
	for (float X = Ix0 + 80.0f + 300.0f + 30.0f + 120.0f; X < Ix1 - 80.0f; X += Pitch)
	{
		for (float Y = Iy0 + 560.0f; Y + 150.0f < Iy1 - 520.0f; Y += 300.0f)
		{
			if (!Free(BRect(X - 122.0f, Y - 147.0f, X + 122.0f, Y + 147.0f)) || !Place(Prim, FVector2D(X, Y), 30.0f, 280.0f, RackH, Z0))
			{
				continue;
			}
			Occupy(FVector2D(X, Y), 240.0f, 290.0f, false);
			for (int32 s = -1; s <= 1; s += 2)
			{
				for (int32 e = -1; e <= 1; e += 2)
				{
					Box(Prim, FVector(X + s * 115.0f, Y + e * 140.0f, Z0 + RackH * 0.5f), FVector(10.0f, 10.0f, RackH));
				}
			}
			for (float Zb = 160.0f; Zb < RackH; Zb += 170.0f)
			{
				Box(Sec, FVector(X, Y, Z0 + Zb), FVector(240.0f, 290.0f, 8.0f));
			}
			for (float Zb = 0.0f; Zb + 150.0f < RackH; Zb += 170.0f)
			{
				for (int32 s = -1; s <= 1; s += 2)
				{
					if (R.FRand() < 0.8f)
					{
						Box(Wood, FVector(X + s * 55.0f, Y, Z0 + Zb + 10.0f), FVector(100.0f, 120.0f, 14.0f));
						Box(R.FRand() < 0.5f ? Wood : Prod[R.RandRange(0, 4)], FVector(X + s * 55.0f, Y, Z0 + Zb + 70.0f), FVector(96.0f, 116.0f, 100.0f));
					}
				}
			}
		}
	}
	// crates and drums along the back wall
	GridFill(BRect(Ix0, Iy1 - 220.0f, Ix1, Iy1), 160.0f, 160.0f, [&](const FVector2D& Pt)
	{
		if (R.FRand() < 0.5f)
		{
			if (Place(Wood, Pt, 110.0f, 110.0f, 100.0f, Z0) && R.FRand() < 0.5f)
			{
				Box(Wood, FVector(Pt.X, Pt.Y, Z0 + 150.0f), FVector(100.0f, 100.0f, 100.0f), FRotator(0.0f, 10.0f, 0.0f));
			}
		}
		else if (Free(BRect(Pt.X - 62.0f, Pt.Y - 62.0f, Pt.X + 62.0f, Pt.Y + 62.0f)))
		{
			for (int32 k = 0; k < 4; ++k)
			{
				Cyl(Drum[R.RandRange(0, 1)], FVector(Pt.X - 30.0f + (k % 2) * 60.0f, Pt.Y - 30.0f + (k / 2) * 60.0f, Z0 + 45.0f), 28.0f, 90.0f);
			}
			Occupy(Pt, 125.0f, 125.0f, false);
		}
	});
	// rolled-up door drum above every entrance
	for (const FFpvWarOpening& O : Openings)
	{
		if (O.Kind == EFpvWarOpeningKind::Entrance)
		{
			Cyl(Metal, FVector(O.Center.X, Iy0 + 40.0f, EntrH + 45.0f), 35.0f, O.Width + 40.0f, FRotator(0.0f, 0.0f, 90.0f));
		}
	}
	// pendant high-bay lights
	GridFill(I.ExpandBy(-200.0f), 800.0f, 800.0f, [&](const FVector2D& Pt)
	{
		Box(Dark, FVector(Pt.X, Pt.Y, Z0 + H - 60.0f), FVector(2.0f, 2.0f, 120.0f));
		Cyl(GlowWarm, FVector(Pt.X, Pt.Y, Z0 + H - 125.0f), 30.0f, 12.0f);
	});
	const int32 N = FMath::Clamp(static_cast<int32>(I.GetSize().X / 1000.0f), 1, 4);
	for (int32 i = 0; i < N; ++i)
	{
		AddLight(FVector(I.Min.X + I.GetSize().X * (i + 0.5f) / N, (Iy0 + Iy1) * 0.5f, Z0 + H - 160.0f), 5000.0f, 2400.0f, Warm);
	}
	ConnectOverlaps(F, FloorRoomStart);
}

// ---- mall: atrium concourses, shop units, food court, fountain plaza -------------------------

void AFpvWarBuilding::FloorMall(int32 F, FRandomStream& R)
{
	CommonWalks(F);
	const FBox2D I = Interior();
	const float Ix0 = I.Min.X, Ix1 = I.Max.X, Iy0 = I.Min.Y, Iy1 = I.Max.Y;
	const float Z0 = F * FloorH;
	const float H = FloorH - 20.0f;
	const FBox2D O = Shaft.ExpandBy(RingW);
	const float Ox0 = O.Min.X, Ox1 = O.Max.X, Oy0 = O.Min.Y, Oy1 = O.Max.Y;
	const float FrontEdge = F == 0 ? Iy0 + 330.0f : Iy0;
	const bool bFood = F == NumFloors - 1;
	static int32 SignCount = 0;
	if (F == 0)
	{
		SignCount = 0;
	}

	// One shop unit. Dir: which side faces the concourse (0 = +Y, 1 = -Y, 2 = +X, 3 = -X).
	auto Unit = [&](const FBox2D& U, int32 Dir, int32 Idx, bool bLastSide)
	{
		const bool bAlongX = Dir < 2;
		const float Len = bAlongX ? U.GetSize().X : U.GetSize().Y;
		const float Dep = bAlongX ? U.GetSize().Y : U.GetSize().X;
		if (Len < 380.0f || Dep < 360.0f)
		{
			return;
		}
		auto M = [&](float u, float v) -> FVector2D
		{
			switch (Dir)
			{
			case 0: return FVector2D(U.Min.X + u, U.Max.Y - v);
			case 1: return FVector2D(U.Min.X + u, U.Min.Y + v);
			case 2: return FVector2D(U.Max.X - v, U.Min.Y + u);
			default: return FVector2D(U.Min.X + v, U.Min.Y + u);
			}
		};
		auto S = [&](float su, float sv, float sz) { return bAlongX ? FVector(su, sv, sz) : FVector(sv, su, sz); };
		auto RR = [&](float u0, float v0, float u1, float v1) { const FVector2D A = M(u0, v0), B = M(u1, v1); return BRect(A.X, A.Y, B.X, B.Y); };
		auto At = [&](float u, float v, float z) { const FVector2D P = M(u, v); return FVector(P.X, P.Y, z); };
		const float Open = FMath::Min(320.0f, Len - 160.0f);
		const float Gw = (Len - Open) * 0.5f;
		const int32 Col = R.RandRange(0, 3);
		// side wall (shared with the previous unit) + the last unit's far wall; stops short of window fly-through zones
		auto SideWall = [&](float u)
		{
			float L = Dep;
			for (const FBox2D& Wz : FloorWin)
			{
				if (BoxHits(RR(u - 8.0f, 0.0f, u + 8.0f, Dep), Wz))
				{
					L = FMath::Min(L, Dep - 280.0f);
				}
			}
			if (L > 60.0f)
			{
				Box(Walls, At(u, L * 0.5f, Z0 + H * 0.5f), S(12.0f, L, H));
				FloorOcc.Add(RR(u - 8.0f, 0.0f, u + 8.0f, L));
			}
		};
		SideWall(0.0f);
		if (bLastSide)
		{
			SideWall(Len);
		}
		// shopfront: glass on both sides of the open front, bulkhead + glowing fascia band above
		Box(GlassWall, At(Gw * 0.5f, 0.0f, Z0 + 150.0f), S(Gw - 10.0f, 4.0f, 300.0f));
		Box(GlassWall, At(Len - Gw * 0.5f, 0.0f, Z0 + 150.0f), S(Gw - 10.0f, 4.0f, 300.0f));
		Box(Trim, At(Gw, 0.0f, Z0 + 150.0f), S(10.0f, 10.0f, 300.0f));
		Box(Trim, At(Len - Gw, 0.0f, Z0 + 150.0f), S(10.0f, 10.0f, 300.0f));
		if (H > 330.0f)
		{
			Box(Walls, At(Len * 0.5f, 0.0f, Z0 + (300.0f + H) * 0.5f), S(Len, 12.0f, H - 300.0f));
		}
		Box(Fascia[Col], At(Len * 0.5f, -8.0f, Z0 + 325.0f), S(FMath::Min(Len - 60.0f, 420.0f), 4.0f, 44.0f));
		FloorOcc.Add(RR(0.0f, -6.0f, Len, 6.0f));
		if (SignCount < 18 && (F == 0 || R.FRand() < 0.5f))
		{
			++SignCount;
			const float Yaw = Dir == 0 ? 90.0f : (Dir == 1 ? -90.0f : (Dir == 2 ? 0.0f : 180.0f));
			AddSign(MallStoreNames[(Idx * 7 + F * 3) % UE_ARRAY_COUNT(MallStoreNames)], At(Len * 0.5f, -12.0f, Z0 + 325.0f), Yaw, 36.0f, FLinearColor::White);
		}
		// walk: strip just inside the front + doorway strip out onto the concourse
		AddRoom(RR(60.0f, 40.0f, Len - 60.0f, 250.0f), F, false);
		AddRoom(RR(Len * 0.5f - Open * 0.5f + 40.0f, -140.0f, Len * 0.5f + Open * 0.5f - 40.0f, 120.0f), F, false);
		// fit-out by mini archetype
		const int32 Kind = R.RandRange(0, 3);
		for (float v = 320.0f; v < Dep - 60.0f; v += 170.0f)
		{
			for (float u = 90.0f; u < Len - 90.0f; u += 180.0f)
			{
				const FVector2D P = M(u, v);
				if (Kind == 0)
				{
					// apparel rails
					if (Place(Metal, P, 140.0f, 40.0f, 4.0f, Z0 + 145.0f, !bAlongX))
					{
						for (int32 k = 0; k < 6; ++k)
						{
							Box(k % 2 ? Fabric : Prod[R.RandRange(0, 4)], FVector(P.X, P.Y, Z0 + 105.0f) + (bAlongX ? FVector(-55.0f + k * 22.0f, 0, 0) : FVector(0, -55.0f + k * 22.0f, 0)), S(6.0f, 40.0f, 76.0f));
						}
						Box(Metal, FVector(P.X, P.Y, Z0 + 72.0f), FVector(4.0f, 4.0f, 144.0f));
					}
				}
				else if (Kind == 1)
				{
					// gadget tables with lit demo screens
					if (Place(White, P, 140.0f, 80.0f, 90.0f, Z0, !bAlongX))
					{
						Box(GlowScreen ? GlowScreen : GlowCool, FVector(P.X, P.Y, Z0 + 92.0f), S(30.0f, 20.0f, 2.0f));
						Box(Dark, FVector(P.X, P.Y, Z0 + 93.0f) + (bAlongX ? FVector(40.0f, 0, 0) : FVector(0, 40.0f, 0)), S(34.0f, 24.0f, 2.0f));
					}
				}
				else if (Kind == 2)
				{
					// shelving with boxed goods
					if (Place(Prim, P, 150.0f, 50.0f, 180.0f, Z0, !bAlongX))
					{
						for (int32 L = 0; L < 4; ++L)
						{
							Box(Prod[R.RandRange(0, 4)], FVector(P.X, P.Y, Z0 + 30.0f + L * 42.0f), S(140.0f, 56.0f, 28.0f));
						}
					}
				}
				else if (Place(Wood, P, 130.0f, 80.0f, 80.0f, Z0, !bAlongX, true))
				{
					// display tables
					for (int32 k = 0; k < 3; ++k)
					{
						Box(Prod[R.RandRange(0, 4)], FVector(P.X, P.Y, Z0 + 92.0f) + (bAlongX ? FVector(-40.0f + k * 40.0f, 0, 0) : FVector(0, -40.0f + k * 40.0f, 0)), S(30.0f, 40.0f, 24.0f));
					}
				}
			}
		}
		Box(Col % 2 ? GlowCool : GlowWarm, At(Len * 0.5f, Dep * 0.5f, Z0 + H - 6.0f), S(Len * 0.6f, 40.0f, 4.0f));
		Box(Col % 2 ? GlowCool : GlowWarm, At(Len * 0.5f, Dep * 0.75f, Z0 + H - 6.0f), S(Len * 0.6f, 40.0f, 4.0f));
	};
	auto Band = [&](float A0, float A1, const FBox2D& Strip, int32 Dir, int32 Base)
	{
		const float L = A1 - A0;
		const int32 N = FMath::Max(1, FMath::RoundToInt(L / 720.0f));
		const float W = L / N;
		for (int32 k = 0; k < N; ++k)
		{
			const float a = A0 + k * W, b = a + W;
			// skip the units the front lane connector runs through
			if (Dir < 2)
			{
				const float Cx = ShaftFlight.X;
				if (F == 0 && Dir == 0 && b > Cx - 200.0f && a < Cx + 200.0f)
				{
					continue;
				}
				Unit(BRect(a, Strip.Min.Y, b, Strip.Max.Y), Dir, Base + k, k == N - 1);
			}
			else
			{
				Unit(BRect(Strip.Min.X, a, Strip.Max.X, b), Dir, Base + k, k == N - 1);
			}
		}
	};
	const float Cm = 180.0f;
	// south band (faces +Y onto the concourse)
	if (Oy0 - 40.0f - FrontEdge >= 360.0f)
	{
		Band(Ox0 + Cm, Ox1 - Cm, BRect(0, FrontEdge, 0, Oy0 - 40.0f), 0, 0);
	}
	// north band: shops, or the food court on the top floor
	if (Iy1 - (Oy1 + 40.0f) >= 360.0f)
	{
		if (!bFood || Iy1 - Oy1 < 900.0f)
		{
			Band(Ox0 + Cm, Ox1 - Cm, BRect(0, Oy1 + 40.0f, 0, Iy1), 1, 20);
		}
		else
		{
			// vendor stalls on the back wall, walkway, tables between the walkway and the concourse
			const float StallD = 300.0f;
			const float Wy0 = Iy1 - StallD - 260.0f, Wy1 = Iy1 - StallD - 40.0f;
			AddRoom(BRect(Ox0 + 60.0f, Wy0, Ox1 - 60.0f, Wy1), F, false);
			for (float X = Ox0 + 300.0f; X < Ox1 - 300.0f; X += 700.0f)
			{
				AddRoom(BRect(X - 80.0f, Oy1 - 120.0f, X + 80.0f, Wy0 + 100.0f), F, false);
			}
			int32 n = 0;
			for (float X = Ox0 + 200.0f; X + 300.0f < Ox1 - 100.0f; X += 520.0f, ++n)
			{
				const FVector2D P(X + 210.0f, Iy1 - 150.0f);
				const int32 Col = n % 4;
				if (!Free(BRect(X - 8.0f, Iy1 - StallD, X + 420.0f, Iy1)))
				{
					continue;
				}
				Box(Walls, FVector(X, Iy1 - StallD * 0.5f, Z0 + H * 0.5f), FVector(12.0f, StallD, H));
				Box(Sec, FVector(P.X, Iy1 - StallD + 50.0f, Z0 + 52.0f), FVector(400.0f, 70.0f, 104.0f));
				Box(Metal, FVector(P.X, Iy1 - 40.0f, Z0 + 100.0f), FVector(380.0f, 60.0f, 90.0f));
				Box(Fascia[Col], FVector(P.X, Iy1 - StallD + 10.0f, Z0 + 300.0f), FVector(400.0f, 6.0f, 60.0f));
				Box(Dark, FVector(P.X, Iy1 - 8.0f, Z0 + 220.0f), FVector(300.0f, 4.0f, 80.0f));
				Box(GlowWarm, FVector(P.X, Iy1 - 12.0f, Z0 + 225.0f), FVector(280.0f, 2.0f, 6.0f));
				FloorOcc.Add(BRect(X - 8.0f, Iy1 - StallD, X + 420.0f, Iy1));
				if (SignCount < 26)
				{
					++SignCount;
					AddSign(FoodNames[(n + Spec.Seed) % UE_ARRAY_COUNT(FoodNames)], FVector(P.X, Iy1 - StallD + 4.0f, Z0 + 300.0f), -90.0f, 34.0f, FLinearColor::White);
				}
			}
			GridFill(BRect(Ox0 + 100.0f, Oy1 + 40.0f, Ox1 - 100.0f, Wy0 - 20.0f), 220.0f, 200.0f, [&](const FVector2D& P)
			{
				if (Place(White, P, 80.0f, 80.0f, 74.0f, Z0, false, true))
				{
					for (int32 s = -1; s <= 1; s += 2)
					{
						Box(Prim, FVector(P.X + s * 62.0f, P.Y, Z0 + 23.0f), FVector(36.0f, 36.0f, 46.0f));
					}
					Occupy(P, 170.0f, 80.0f, false);
				}
			});
		}
	}
	// west / east bands within the ring's Y span
	if (Ox0 - 40.0f - Ix0 >= 360.0f)
	{
		Band(Oy0 + Cm, Oy1 - Cm, BRect(Ix0, 0, Ox0 - 40.0f, 0), 2, 40);
	}
	if (Ix1 - (Ox1 + 40.0f) >= 360.0f)
	{
		Band(Oy0 + Cm, Oy1 - Cm, BRect(Ox1 + 40.0f, 0, Ix1, 0), 3, 60);
	}
	// corner courts open onto the concourse corners, planters + benches round their outer edges
	const FBox2D Corners[4] = { BRect(Ix0, FrontEdge, Ox0 + Cm, Oy0 + Cm), BRect(Ox1 - Cm, FrontEdge, Ix1, Oy0 + Cm),
		BRect(Ix0, Oy1 - Cm, Ox0 + Cm, Iy1), BRect(Ox1 - Cm, Oy1 - Cm, Ix1, Iy1) };
	for (int32 q = 0; q < 4; ++q)
	{
		const FBox2D& Cn = Corners[q];
		if (Cn.GetSize().X < 400.0 || Cn.GetSize().Y < 400.0)
		{
			continue;
		}
		// court walk reaches 100 into the concourse corner, 130 clear of the outer walls / glazing
		const bool bWest = q % 2 == 0, bSouthC = q < 2;
		AddRoom(BRect(bWest ? Cn.Min.X + 130.0f : Ox1 - 100.0f, bSouthC ? Cn.Min.Y + 130.0f : Oy1 - 100.0f,
			bWest ? Ox0 + 100.0f : Cn.Max.X - 130.0f, bSouthC ? Oy0 + 100.0f : Cn.Max.Y - 130.0f), F, false);
		GridFill(Cn, 200.0f, 200.0f, [&](const FVector2D& P)
		{
			if (!Cn.ExpandBy(-100.0f).IsInside(P) && Free(BRect(P.X - 35.0f, P.Y - 35.0f, P.X + 35.0f, P.Y + 35.0f)))
			{
				Box(Dark, FVector(P.X, P.Y, Z0 + 30.0f), FVector(70.0f, 70.0f, 60.0f));
				Box(Plant, FVector(P.X, P.Y, Z0 + 95.0f), FVector(80.0f, 80.0f, 80.0f));
				Occupy(P, 70.0f, 70.0f, false);
			}
		});
	}
	// ground floor plaza in the atrium: fountain west of the flight line, planter island east of it
	if (F == 0)
	{
		const float Aw = Shaft.GetSize().X;
		const float Rr = FMath::Clamp(Aw * 0.25f - 130.0f, 60.0f, 180.0f);
		const FVector2D Fc(ShaftFlight.X - Aw * 0.25f, ShaftFlight.Y);
		Cyl(White, FVector(Fc.X, Fc.Y, 25.0f), Rr, 50.0f);
		Cyl(GlowCool, FVector(Fc.X, Fc.Y, 51.0f), Rr - 12.0f, 2.0f);
		Cyl(White, FVector(Fc.X, Fc.Y, 90.0f), 18.0f, 130.0f);
		Cyl(GlowCool, FVector(Fc.X, Fc.Y, 158.0f), 50.0f, 6.0f);
		const FVector2D Pc(ShaftFlight.X + Aw * 0.25f, ShaftFlight.Y);
		Box(Dark, FVector(Pc.X, Pc.Y, 30.0f), FVector(Rr * 1.6f, Rr * 1.2f, 60.0f));
		Box(Plant, FVector(Pc.X, Pc.Y, 110.0f), FVector(Rr * 1.4f, Rr * 1.0f, 100.0f));
		Box(Plant, FVector(Pc.X, Pc.Y, 230.0f), FVector(70.0f, 70.0f, 180.0f));
		AddLight(FVector(ShaftFlight.X, ShaftFlight.Y, NumFloors * FloorH - 80.0f), 9000.0f, FMath::Max(2500.0f, NumFloors * FloorH + 400.0f), Cool);
	}
	// concourse lighting: panels over the ring + a few point lights
	GridFill(O, 420.0f, 420.0f, [&](const FVector2D& P)
	{
		if (!Shaft.ExpandBy(40.0f).IsInside(P))
		{
			Box(GlowCool, FVector(P.X, P.Y, Z0 + H - 6.0f), FVector(140.0f, 50.0f, 4.0f));
		}
	});
	for (const FVector2D& L : { FVector2D(Ox0 + RingW * 0.5f, ShaftFlight.Y), FVector2D(Ox1 - RingW * 0.5f, ShaftFlight.Y),
		FVector2D(static_cast<float>(Shaft.GetCenter().X), Oy0 + RingW * 0.5f), FVector2D(static_cast<float>(Shaft.GetCenter().X), Oy1 - RingW * 0.5f) })
	{
		AddLight(FVector(L.X, L.Y, Z0 + H - 50.0f), 2600.0f, 1800.0f, Warm);
	}
	ConnectOverlaps(F, FloorRoomStart);
}

// ---- street frontage: fascia + lit name, awnings, blade sign, canopies, display bays --------

void AFpvWarBuilding::Frontage()
{
	const EFpvWarBuildingType T = Spec.Type;
	const float Fy = -Half.Y - WallT * 0.5f;
	const FBox2D I = Interior();
	FString Txt = Spec.Name;
	Txt.ReplaceInline(TEXT("_"), TEXT(" "));
	Txt.TrimStartAndEndInline();
	if (Txt.IsEmpty() || Txt == TEXT("-"))
	{
		switch (T)
		{
		case EFpvWarBuildingType::Mall: Txt = TEXT("GRAND MALL"); break;
		case EFpvWarBuildingType::Florist: Txt = TEXT("FLOWER SHOP"); break;
		case EFpvWarBuildingType::Hardware: Txt = TEXT("HARDWARE"); break;
		case EFpvWarBuildingType::Market: Txt = TEXT("FRESH MARKET"); break;
		case EFpvWarBuildingType::Boutique: Txt = TEXT("BOUTIQUE"); break;
		case EFpvWarBuildingType::Cafe: Txt = TEXT("CAFE"); break;
		case EFpvWarBuildingType::Office: Txt = TEXT("OFFICE TOWER"); break;
		case EFpvWarBuildingType::Apartment: Txt = TEXT("RESIDENCES"); break;
		case EFpvWarBuildingType::Warehouse: Txt = TEXT("WAREHOUSE"); break;
		default: Txt = TEXT("MARKET STORE"); break;
		}
	}
	Txt = Txt.ToUpper().Left(24);
	TArray<const FFpvWarOpening*> Ents, Bays;
	for (const FFpvWarOpening& O : Openings)
	{
		if (O.Floor == 0 && O.Normal.Y < -0.5f)
		{
			(O.Kind == EFpvWarOpeningKind::Entrance ? Ents : Bays).Add(&O);
		}
	}
	if (Ents.Num() == 0)
	{
		return;
	}
	const float E = Ents[0]->Center.X;
	const float EW = Ents[0]->Width;
	// Doorway read from the street: glowing jambs + lintel around each open entrance, warm light spilling out of
	// the lobby and a lamp over the door (outside the normal light budget so it never gets starved).
	for (int32 k = 0; k < Ents.Num() && k < 2; ++k)
	{
		const FFpvWarOpening* O = Ents[k];
		const float Cx = static_cast<float>(O->Center.X), W = O->Width, H = O->Height;
		UInstancedStaticMeshComponent* G = GlowWarm ? GlowWarm : GlowSign;
		Box(G, FVector(Cx - W * 0.5f - 7.0f, Fy - 5.0f, H * 0.5f), FVector(10.0f, 8.0f, H + 14.0f));
		Box(G, FVector(Cx + W * 0.5f + 7.0f, Fy - 5.0f, H * 0.5f), FVector(10.0f, 8.0f, H + 14.0f));
		Box(G, FVector(Cx, Fy - 5.0f, H + 9.0f), FVector(W + 34.0f, 8.0f, 10.0f));
		LightBudget += 2;
		AddLight(FVector(Cx, Fy + WallT + 260.0f, H * 0.65f), 2600.0f, 1100.0f, FLinearColor(1.0f, 0.74f, 0.48f));
		AddLight(FVector(Cx, Fy - 140.0f, H + 50.0f), 900.0f, 650.0f, FLinearColor(1.0f, 0.86f, 0.66f));
	}
	const FLinearColor SignCol = LerpCol(Spec.Secondary, FLinearColor::White, 0.6f);
	auto ClearOfEntrances = [&](float X, float HalfW)
	{
		for (const FFpvWarOpening* O : Ents)
		{
			if (FMath::Abs(X - O->Center.X) < O->Width * 0.5f + HalfW + 60.0f)
			{
				return false;
			}
		}
		return true;
	};
	auto Awning = [&](float Cx, float W, bool bStriped)
	{
		const float Z = EntrH + 30.0f;
		const int32 N = FMath::Max(1, FMath::RoundToInt(W / 40.0f));
		const float Sw = W / N;
		for (int32 k = 0; k < N; ++k)
		{
			UInstancedStaticMeshComponent* C = (!bStriped || k % 2 == 0) ? Prim : White;
			Box(C, FVector(Cx - W * 0.5f + Sw * (k + 0.5f), Fy - 58.0f, Z), FVector(Sw + 0.5f, 120.0f, 5.0f), FRotator(0.0f, 0.0f, 22.0f));
		}
		Box(Prim, FVector(Cx, Fy - 113.0f, Z - 30.0f), FVector(W, 3.0f, 22.0f));
		Box(Metal, FVector(Cx - W * 0.5f, Fy - 58.0f, Z - 4.0f), FVector(3.0f, 116.0f, 3.0f), FRotator(0.0f, 0.0f, 22.0f));
		Box(Metal, FVector(Cx + W * 0.5f, Fy - 58.0f, Z - 4.0f), FVector(3.0f, 116.0f, 3.0f), FRotator(0.0f, 0.0f, 22.0f));
	};
	const bool bShop = T == EFpvWarBuildingType::Shop || T == EFpvWarBuildingType::Florist || T == EFpvWarBuildingType::Hardware ||
		T == EFpvWarBuildingType::Market || T == EFpvWarBuildingType::Boutique || T == EFpvWarBuildingType::Cafe;
	if (bShop)
	{
		// fascia board with the lit name above the doors / display bays
		const float Fw = FMath::Min(Half.X * 2.0f - 60.0f, 1800.0f);
		const float Fx = FMath::Clamp(E, -Half.X + Fw * 0.5f + 30.0f, Half.X - Fw * 0.5f - 30.0f);
		const float Fz = EntrH + 110.0f;
		Box(Prim, FVector(Fx, Fy - 10.0f, Fz), FVector(Fw, 20.0f, 80.0f));
		Box(Acc, FVector(Fx, Fy - 21.0f, Fz + 42.0f), FVector(Fw, 4.0f, 6.0f));
		Box(Acc, FVector(Fx, Fy - 21.0f, Fz - 42.0f), FVector(Fw, 4.0f, 6.0f));
		Box(GlowSign, FVector(Fx, Fy - 22.0f, Fz - 34.0f), FVector(Fw - 40.0f, 2.0f, 3.0f));
		AddSign(Txt, FVector(Fx, Fy - 24.0f, Fz), -90.0f, FMath::Clamp(Fw / FMath::Max(Txt.Len(), 6) * 1.1f, 30.0f, 62.0f), SignCol);
		AddLight(FVector(Fx, Fy - 180.0f, Fz + 40.0f), 700.0f, 650.0f, LerpCol(Spec.Primary, FLinearColor::White, 0.6f));
		const bool bStriped = T == EFpvWarBuildingType::Cafe || T == EFpvWarBuildingType::Florist || T == EFpvWarBuildingType::Boutique ||
			T == EFpvWarBuildingType::Market;
		for (const FFpvWarOpening* B : Bays)
		{
			Awning(B->Center.X, B->Width + 30.0f, bStriped);
		}
		for (const FFpvWarOpening* O : Ents)
		{
			Awning(O->Center.X, O->Width + 30.0f, bStriped);
			// vestibule frame (posts outside the clear width, header above the lintel)
			Box(Trim, FVector(O->Center.X - O->Width * 0.5f - 12.0f, Fy - 18.0f, EntrH * 0.5f), FVector(20.0f, 36.0f, EntrH));
			Box(Trim, FVector(O->Center.X + O->Width * 0.5f + 12.0f, Fy - 18.0f, EntrH * 0.5f), FVector(20.0f, 36.0f, EntrH));
			Box(Trim, FVector(O->Center.X, Fy - 18.0f, EntrH + 9.0f), FVector(O->Width + 44.0f, 36.0f, 18.0f));
		}
		// blade sign at whichever end is clear of the doors
		for (float Bx : { Half.X - 110.0f, -Half.X + 110.0f })
		{
			if (!ClearOfEntrances(Bx, 20.0f))
			{
				continue;
			}
			const float Bz = EntrH + 120.0f;
			Box(Metal, FVector(Bx, Fy - 30.0f, Bz + 48.0f), FVector(6.0f, 60.0f, 4.0f));
			Box(Prim, FVector(Bx, Fy - 70.0f, Bz), FVector(10.0f, 90.0f, 80.0f));
			Box(GlowSign, FVector(Bx, Fy - 70.0f, Bz - 43.0f), FVector(12.0f, 90.0f, 4.0f));
			const FString Short = Txt.Left(10);
			AddSign(Short, FVector(Bx + 7.0f, Fy - 70.0f, Bz), 0.0f, 16.0f, SignCol);
			AddSign(Short, FVector(Bx - 7.0f, Fy - 70.0f, Bz), 180.0f, 16.0f, SignCol);
			break;
		}
		// displays behind the glass (between the glazing and the front walk lane)
		for (const FFpvWarOpening* B : Bays)
		{
			const float Dy = I.Min.Y + 16.0f;
			const float W = B->Width - 40.0f;
			Box(Wood, FVector(B->Center.X, Dy, 20.0f), FVector(W, 22.0f, 40.0f));
			for (int32 k = 0; k < 4; ++k)
			{
				const float X = B->Center.X - W * 0.5f + W * (k + 0.5f) / 4.0f;
				if (T == EFpvWarBuildingType::Florist || T == EFpvWarBuildingType::Market)
				{
					Box(Bloom[(k + FMath::RoundToInt(B->Center.X)) & 3], FVector(X, Dy, 58.0f), FVector(34.0f, 26.0f, 36.0f));
				}
				else if (T == EFpvWarBuildingType::Boutique && k % 2 == 0)
				{
					Box(Dark, FVector(X, Dy, 95.0f), FVector(4.0f, 4.0f, 110.0f));
					Box(Fabric, FVector(X, Dy, 135.0f), FVector(34.0f, 16.0f, 55.0f));
					Cyl(White, FVector(X, Dy, 172.0f), 10.0f, 20.0f);
				}
				else if (T == EFpvWarBuildingType::Cafe)
				{
					Cyl(Prod[1], FVector(X, Dy, 48.0f), 10.0f, 16.0f);
				}
				else
				{
					Box(Prod[(k + 2) % 5], FVector(X, Dy, 56.0f), FVector(30.0f, 20.0f, 32.0f));
				}
			}
			Box(GlowWarm, FVector(B->Center.X, I.Min.Y + 10.0f, EntrH - 14.0f), FVector(W, 4.0f, 3.0f));
		}
	}
	else if (T == EFpvWarBuildingType::Mall)
	{
		// grand double-height canopy on two columns, lit name band on its front edge
		const float Cw = EW + 520.0f;
		const float Cz = FMath::Min(EntrH + 80.0f, FloorH * 1.6f);
		Box(Metal, FVector(E, Fy - 210.0f, Cz), FVector(Cw, 420.0f, 30.0f));
		Box(GlassWall, FVector(E, Fy - 210.0f, Cz + 18.0f), FVector(Cw - 40.0f, 380.0f, 4.0f));
		Box(Prim, FVector(E, Fy - 424.0f, Cz + 40.0f), FVector(Cw, 12.0f, 100.0f));
		Box(GlowSign, FVector(E, Fy - 431.0f, Cz - 6.0f), FVector(Cw - 40.0f, 2.0f, 5.0f));
		Box(GlowWarm, FVector(E, Fy - 210.0f, Cz - 17.0f), FVector(Cw - 80.0f, 300.0f, 2.0f));
		AddSign(Txt, FVector(E, Fy - 432.0f, Cz + 40.0f), -90.0f, FMath::Clamp(Cw / FMath::Max(Txt.Len(), 6) * 1.1f, 40.0f, 85.0f), SignCol);
		for (int32 s = -1; s <= 1; s += 2)
		{
			Cyl(Metal, FVector(E + s * (Cw * 0.5f - 40.0f), Fy - 380.0f, Cz * 0.5f), 24.0f, Cz);
		}
		AddLight(FVector(E, Fy - 220.0f, Cz - 60.0f), 2500.0f, 1100.0f, Warm);
		// rooftop name board over the parapet
		const float RoofZ = NumFloors * FloorH;
		const float Bw = FMath::Min(Half.X * 1.4f, 2600.0f);
		Box(Prim, FVector(0.0f, Fy + 30.0f, RoofZ + 190.0f), FVector(Bw, 16.0f, 150.0f));
		Box(GlowSign, FVector(0.0f, Fy + 21.0f, RoofZ + 112.0f), FVector(Bw - 40.0f, 2.0f, 5.0f));
		AddSign(Txt, FVector(0.0f, Fy + 20.0f, RoofZ + 190.0f), -90.0f, FMath::Clamp(Bw / FMath::Max(Txt.Len(), 6) * 1.1f, 60.0f, 130.0f), SignCol);
		for (const FFpvWarOpening* B : Bays)
		{
			Box(GlowCool, FVector(B->Center.X, I.Min.Y + 10.0f, EntrH - 14.0f), FVector(B->Width - 40.0f, 4.0f, 3.0f));
		}
	}
	else if (T == EFpvWarBuildingType::Office || T == EFpvWarBuildingType::Apartment)
	{
		// metallic marquee canopy with the name on its edge, lit soffit
		const float Cw = EW + 260.0f;
		const float Cz = EntrH + 40.0f;
		Box(Metal, FVector(E, Fy - 150.0f, Cz), FVector(Cw, 300.0f, 20.0f));
		Box(Trim, FVector(E, Fy - 302.0f, Cz + 14.0f), FVector(Cw, 8.0f, 48.0f));
		Box(T == EFpvWarBuildingType::Office ? GlowCool : GlowWarm, FVector(E, Fy - 150.0f, Cz - 11.0f), FVector(Cw - 60.0f, 240.0f, 2.0f));
		AddSign(Txt, FVector(E, Fy - 308.0f, Cz + 14.0f), -90.0f, FMath::Clamp(Cw / FMath::Max(Txt.Len(), 6) * 1.1f, 22.0f, 40.0f), SignCol);
		for (int32 s = -1; s <= 1; s += 2)
		{
			Box(Metal, FVector(E + s * (Cw * 0.5f - 10.0f), Fy - 150.0f, Cz + 120.0f), FVector(3.0f, 3.0f, 280.0f), FRotator(-45.0f, 90.0f, 0.0f));
		}
		AddLight(FVector(E, Fy - 160.0f, Cz - 50.0f), 1200.0f, 800.0f, T == EFpvWarBuildingType::Office ? Cool : Warm);
		// house-number plaque beside the door
		if (ClearOfEntrances(E + EW * 0.5f + 90.0f, 30.0f))
		{
			Box(Dark, FVector(E + EW * 0.5f + 90.0f, Fy - 3.0f, 170.0f), FVector(60.0f, 4.0f, 40.0f));
			AddSign(FString::FromInt(10 + (Spec.Seed % 290)), FVector(E + EW * 0.5f + 90.0f, Fy - 6.0f, 170.0f), -90.0f, 24.0f, FLinearColor::White);
		}
	}
	else if (T == EFpvWarBuildingType::Warehouse)
	{
		// loading-bay overhang, hazard-striped jambs, dock bumpers, stencilled name on the wall
		UInstancedStaticMeshComponent* Haz = MakeIsm(KitCopy.Cube, KitCopy.Lit, FLinearColor(0.85f, 0.55f, 0.0f), false, false, 0.0f);
		for (const FFpvWarOpening* O : Ents)
		{
			const float X = O->Center.X, W = O->Width;
			Box(Metal, FVector(X, Fy - 170.0f, EntrH + 60.0f), FVector(W + 300.0f, 340.0f, 20.0f));
			Box(Haz, FVector(X, Fy - 341.0f, EntrH + 60.0f), FVector(W + 300.0f, 2.0f, 18.0f));
			for (int32 s = -1; s <= 1; s += 2)
			{
				const float Jx = X + s * (W * 0.5f + 14.0f);
				for (float Z = 20.0f; Z < EntrH; Z += 50.0f)
				{
					Box(Haz, FVector(Jx, Fy - 3.0f, Z), FVector(24.0f, 4.0f, 22.0f), FRotator(35.0f, 0.0f, 0.0f));
					Box(Dark, FVector(Jx, Fy - 2.5f, Z + 25.0f), FVector(24.0f, 3.0f, 22.0f), FRotator(35.0f, 0.0f, 0.0f));
				}
				Box(Dark, FVector(X + s * (W * 0.5f + 50.0f), Fy - 12.0f, 40.0f), FVector(30.0f, 24.0f, 50.0f));
			}
			Box(Haz, FVector(X, Fy - 3.0f, EntrH + 12.0f), FVector(W + 56.0f, 4.0f, 14.0f));
			AddLight(FVector(X, Fy - 200.0f, EntrH + 20.0f), 1500.0f, 900.0f, Warm);
		}
		AddSign(Txt, FVector(E, Fy - 4.0f, FMath::Min(EntrH + 170.0f, FloorH - 40.0f)), -90.0f, 70.0f, FLinearColor(0.05f, 0.05f, 0.05f));
	}
}
