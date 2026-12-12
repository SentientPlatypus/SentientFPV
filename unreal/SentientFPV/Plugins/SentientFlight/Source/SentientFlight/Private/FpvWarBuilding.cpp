#include "FpvWarBuilding.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	FLinearColor Srgb(int32 R, int32 G, int32 B)
	{
		return FLinearColor(FColor(static_cast<uint8>(R), static_cast<uint8>(G), static_cast<uint8>(B)));
	}

	const FLinearColor ConcreteDark(0.018f, 0.019f, 0.020f, 1.0f);
	const FLinearColor BrickDark(0.045f, 0.022f, 0.016f, 1.0f);
	const FLinearColor GlassFrame(0.012f, 0.014f, 0.018f, 1.0f);
	const FLinearColor FloorCol(0.055f, 0.045f, 0.035f, 1.0f);
	const FLinearColor WallInt(0.22f, 0.20f, 0.18f, 1.0f);
	const FLinearColor WallAnime(0.55f, 0.62f, 0.78f, 1.0f);
	const FLinearColor TrimCol(0.08f, 0.08f, 0.085f, 1.0f);
	const FLinearColor WoodCol(0.12f, 0.07f, 0.035f, 1.0f);
	const FLinearColor FabricCol(0.08f, 0.10f, 0.16f, 1.0f);
	const FLinearColor PlantCol(0.04f, 0.10f, 0.04f, 1.0f);
	const FLinearColor Warm(1.0f, 0.82f, 0.55f, 1.0f);
	const FLinearColor Beacon(1.0f, 0.45f, 0.08f, 1.0f);
	const FLinearColor GlassTint(0.05f, 0.07f, 0.10f, 0.35f);

	bool Overlaps(const FBox2D& A, const FVector2D& C, float R)
	{
		return C.X + R > A.Min.X && C.X - R < A.Max.X && C.Y + R > A.Min.Y && C.Y - R < A.Max.Y;
	}
}

AFpvWarBuilding::AFpvWarBuilding()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	RootComponent = Root;
	SetActorEnableCollision(true);
}

const TCHAR* AFpvWarBuilding::GetStyleName() const
{
	switch (Style)
	{
	case 1: return TEXT("brick");
	case 2: return TEXT("glass");
	default: return TEXT("concrete");
	}
}

int32 AFpvWarBuilding::GetInstanceCount() const
{
	int32 N = 0;
	for (const UInstancedStaticMeshComponent* C : Isms)
	{
		if (C)
		{
			N += C->GetInstanceCount();
		}
	}
	return N;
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
	Isms.Reset();
	Lights.Reset();
	Mids.Reset();
	Rooms.Reset();
	Doors.Reset();
	Openings.Reset();
	Exterior = Interior = Slabs = Trim = GlassIsm = Wood = Fabric = Plant = GlowWarm = GlowBeacon = nullptr;
}

UInstancedStaticMeshComponent* AFpvWarBuilding::MakeIsm(UStaticMesh* Mesh, UMaterialInterface* Base, const FLinearColor& Color, bool bCollision, bool bGlow, float Intensity)
{
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(this);
	C->SetMobility(EComponentMobility::Movable);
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
	C->SetCullDistances(0, 120000);
	if (Base)
	{
		UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, this);
		if (bGlow && bGlowMaterial)
		{
			Mid->SetVectorParameterValue(TEXT("Color"), Color);
			Mid->SetScalarParameterValue(TEXT("Intensity"), Intensity);
			Mid->SetScalarParameterValue(TEXT("PulseSpeed"), Intensity > 4.0f ? 1.6f : 0.0f);
		}
		else
		{
			Mid->SetVectorParameterValue(TEXT("Color"), bGlow ? Color * FMath::Clamp(Intensity / 4.0f, 0.25f, 1.0f) : Color);
		}
		C->SetMaterial(0, Mid);
		Mids.Add(Mid);
	}
	C->RegisterComponent();
	Isms.Add(C);
	return C;
}

void AFpvWarBuilding::Box(UInstancedStaticMeshComponent* Ism, const FVector& Center, const FVector& Size, const FRotator& Rot)
{
	if (!Ism)
	{
		return;
	}
	FTransform T;
	T.SetLocation(Center);
	T.SetRotation(Rot.Quaternion());
	T.SetScale3D(Size / 100.0f);
	Ism->AddInstance(T);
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
		// Solid above / below the gap when it doesn't span the whole height.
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
	L->RegisterComponent();
	Lights.Add(L);
}

void AFpvWarBuilding::Furnish(int32 RoomIdx, FRandomStream& R, const TArray<FVector2D>& KeepClear, const TArray<float>& KeepRadius)
{
	if (!Rooms.IsValidIndex(RoomIdx))
	{
		return;
	}
	const FFpvWarRoom& Room = Rooms[RoomIdx];
	const FBox2D& B = Room.Clear;
	const float Z = Room.Floor * FloorH;
	auto ClearOf = [&](const FVector2D& P, float Rad) -> bool
	{
		for (int32 i = 0; i < KeepClear.Num(); ++i)
		{
			if (FVector2D::Distance(P, KeepClear[i]) < Rad + KeepRadius[i])
			{
				return false;
			}
		}
		return true;
	};
	auto Place = [&](UInstancedStaticMeshComponent* Ism, float W, float D, float H, float AlongWall)
	{
		for (int32 Try = 0; Try < 10; ++Try)
		{
			const int32 Side = R.RandRange(0, 3);
			FVector2D C;
			FRotator Rot;
			const float Inset = AlongWall + 40.0f;
			if (B.GetSize().X < 2.0f * Inset + 20.0f || B.GetSize().Y < 2.0f * Inset + 20.0f)
			{
				return;
			}
			switch (Side)
			{
			case 0: C = FVector2D(R.FRandRange(B.Min.X + Inset, B.Max.X - Inset), B.Min.Y + D * 0.5f + 10.0f); Rot = FRotator(0, 0, 0); break;
			case 1: C = FVector2D(R.FRandRange(B.Min.X + Inset, B.Max.X - Inset), B.Max.Y - D * 0.5f - 10.0f); Rot = FRotator(0, 180, 0); break;
			case 2: C = FVector2D(B.Min.X + D * 0.5f + 10.0f, R.FRandRange(B.Min.Y + Inset, B.Max.Y - Inset)); Rot = FRotator(0, 90, 0); break;
			default: C = FVector2D(B.Max.X - D * 0.5f - 10.0f, R.FRandRange(B.Min.Y + Inset, B.Max.Y - Inset)); Rot = FRotator(0, -90, 0); break;
			}
			if (!ClearOf(C, FMath::Max(W, D) * 0.55f))
			{
				continue;
			}
			Box(Ism, FVector(C.X, C.Y, Z + H * 0.5f), FVector(W, D, H), Rot);
			return;
		}
	};
	if (Room.bLobby)
	{
		Place(Wood, 280.0f, 90.0f, 110.0f, 160.0f); // desk
		Place(Fabric, 180.0f, 70.0f, 90.0f, 120.0f); // sofa
		Place(Plant, 55.0f, 55.0f, 140.0f, 80.0f);
		Place(Plant, 45.0f, 45.0f, 110.0f, 80.0f);
	}
	else
	{
		Place(Wood, 160.0f, 70.0f, 75.0f, 90.0f); // table
		Place(Fabric, 90.0f, 90.0f, 95.0f, 70.0f); // chair
		if (R.FRand() < 0.55f)
		{
			Place(Wood, 220.0f, 45.0f, 180.0f, 80.0f); // shelf
		}
		if (R.FRand() < 0.4f)
		{
			Place(Plant, 40.0f, 40.0f, 100.0f, 50.0f);
		}
	}
}

void AFpvWarBuilding::Build(const FFpvWarKit& Kit, int32 Seed, float SizeX, float SizeY, int32 Floors, float FloorHeight, float Foundation)
{
	Clear();
	FRandomStream R(Seed);
	Style = R.RandRange(0, 2);
	NumFloors = FMath::Clamp(Floors, 2, 4);
	FloorH = FMath::Clamp(FloorHeight, 380.0f, 420.0f);
	Half = FVector2D(SizeX * 0.5f, SizeY * 0.5f);
	bGlowMaterial = Kit.Glow != nullptr;
	UMaterialInterface* GlowBase = Kit.Glow ? Kit.Glow : Kit.Lit;

	const FLinearColor ExtCol = Style == 1 ? BrickDark : (Style == 2 ? GlassFrame : ConcreteDark);
	Exterior = MakeIsm(Kit.Cube, Kit.Lit, ExtCol, true, false, 0.0f);
	Interior = MakeIsm(Kit.Cube, Kit.Lit, WallInt, true, false, 0.0f);
	Slabs = MakeIsm(Kit.Cube, Kit.Lit, FloorCol, true, false, 0.0f);
	Trim = MakeIsm(Kit.Cube, Kit.Lit, Style == 2 ? FLinearColor(0.10f, 0.12f, 0.14f, 1.0f) : TrimCol, true, false, 0.0f);
	GlassIsm = MakeIsm(Kit.Cube, Kit.Lit, GlassTint, false, false, 0.0f);
	Wood = MakeIsm(Kit.Cube, Kit.Lit, WoodCol, true, false, 0.0f);
	Fabric = MakeIsm(Kit.Cube, Kit.Lit, FabricCol, true, false, 0.0f);
	Plant = MakeIsm(Kit.Cube, Kit.Lit, PlantCol, true, false, 0.0f);
	GlowWarm = MakeIsm(Kit.Cube, GlowBase, Warm, false, true, 2.8f);
	GlowBeacon = MakeIsm(Kit.Cube, GlowBase, Beacon, false, true, 5.5f);

	const float WallT = 28.0f;
	const float InnerT = 18.0f;
	const float X0 = -Half.X, X1 = Half.X, Y0 = -Half.Y, Y1 = Half.Y;
	const float RoofZ = NumFloors * FloorH;

	// Atrium shaft near the centre (always open through every floor + the roof).
	const float ShaftW = FMath::Clamp(FMath::Min(Half.X, Half.Y) * 0.46f, 430.0f, 560.0f);
	const float ShaftD = FMath::Clamp(FMath::Min(Half.X, Half.Y) * 0.38f, 340.0f, 460.0f);
	Shaft = FBox2D(FVector2D(-ShaftW * 0.5f, -ShaftD * 0.5f), FVector2D(ShaftW * 0.5f, ShaftD * 0.5f));

	// Floor plan: lobby on -Y side of the atrium (ground), corridors wrapping the shaft, rooms on the sides.
	const float CorrW = 280.0f;

	auto AddRoom = [&](const FBox2D& ClearBox, int32 Floor, bool bLobby)
	{
		FFpvWarRoom Rm;
		Rm.Clear = ClearBox;
		// Furnished rooms keep a 1 m band along the walls for furniture; people walk inside it.
		const bool bLarge = ClearBox.GetSize().X > 520.0f && ClearBox.GetSize().Y > 520.0f;
		Rm.Walk = ClearBox.ExpandBy(bLarge ? -150.0f : -70.0f);
		Rm.Floor = Floor;
		Rm.bLobby = bLobby;
		if (Rm.Walk.GetSize().X > 120.0f && Rm.Walk.GetSize().Y > 120.0f)
		{
			Rooms.Add(Rm);
			return Rooms.Num() - 1;
		}
		return -1;
	};
	auto AddDoor = [&](int32 A, int32 B, const FVector2D& P, const FVector2D& N, float W)
	{
		FFpvWarDoor D;
		D.A = A; D.B = B; D.P = P; D.N = N.GetSafeNormal(); D.Width = W;
		Doors.Add(D);
	};

	// Per-floor rooms and openings
	// Exterior wall gaps per storey (each storey's wall band is built with its own openings).
	TArray<TArray<FGap>> NorthBand, SouthBand, EastBand, WestBand;
	NorthBand.SetNum(NumFloors);
	SouthBand.SetNum(NumFloors);
	EastBand.SetNum(NumFloors);
	WestBand.SetNum(NumFloors);
	for (int32 F = 0; F < NumFloors; ++F)
	{
		TArray<FGap>& NorthGaps = NorthBand[F];
		TArray<FGap>& SouthGaps = SouthBand[F];
		TArray<FGap>& EastGaps = EastBand[F];
		TArray<FGap>& WestGaps = WestBand[F];
		const float Z0 = F * FloorH;
		const float Z1 = Z0 + FloorH;
		const bool bGround = F == 0;

		// Floor slab with atrium cutout (four rectangles around the shaft).
		auto SlabRect = [&](float Ax, float Ay, float Bx, float By)
		{
			if (Bx - Ax < 20.0f || By - Ay < 20.0f)
			{
				return;
			}
			Box(Slabs, FVector((Ax + Bx) * 0.5f, (Ay + By) * 0.5f, Z0 - 10.0f), FVector(Bx - Ax, By - Ay, 20.0f));
		};
		SlabRect(X0 + WallT, Y0 + WallT, Shaft.Min.X, Y1 - WallT);
		SlabRect(Shaft.Max.X, Y0 + WallT, X1 - WallT, Y1 - WallT);
		SlabRect(Shaft.Min.X, Y0 + WallT, Shaft.Max.X, Shaft.Min.Y);
		SlabRect(Shaft.Min.X, Shaft.Max.Y, Shaft.Max.X, Y1 - WallT);

		// Rooms around the atrium.
		const FBox2D LobbyClear(FVector2D(X0 + WallT + 20.0f, Y0 + WallT + 20.0f), FVector2D(X1 - WallT - 20.0f, Shaft.Min.Y - 20.0f));
		const FBox2D NorthClear(FVector2D(X0 + WallT + 20.0f, Shaft.Max.Y + 20.0f), FVector2D(X1 - WallT - 20.0f, Y1 - WallT - 20.0f));
		const FBox2D WestClear(FVector2D(X0 + WallT + 20.0f, Shaft.Min.Y + 20.0f), FVector2D(Shaft.Min.X - CorrW - 20.0f, Shaft.Max.Y - 20.0f));
		const FBox2D EastClear(FVector2D(Shaft.Max.X + CorrW + 20.0f, Shaft.Min.Y + 20.0f), FVector2D(X1 - WallT - 20.0f, Shaft.Max.Y - 20.0f));
		const FBox2D WestCorr(FVector2D(Shaft.Min.X - CorrW, Shaft.Min.Y), FVector2D(Shaft.Min.X, Shaft.Max.Y));
		const FBox2D EastCorr(FVector2D(Shaft.Max.X, Shaft.Min.Y), FVector2D(Shaft.Max.X + CorrW, Shaft.Max.Y));

		const int32 Lobby = AddRoom(bGround ? LobbyClear : FBox2D(LobbyClear.Min, LobbyClear.Max), F, bGround);
		const int32 North = AddRoom(NorthClear, F, false);
		const int32 West = AddRoom(WestClear, F, false);
		const int32 East = AddRoom(EastClear, F, false);
		const int32 WCorr = AddRoom(WestCorr, F, false);
		const int32 ECorr = AddRoom(EastCorr, F, false);

		// Interior partitions with open doorways (no door slabs).
		auto IntDoor = [&](float C, float ZLo = 0.0f)
		{
			FGap G; G.C = C; G.W = 240.0f; G.Z0 = Z0 + ZLo; G.Z1 = Z0 + ZLo + 250.0f; return G;
		};
		if (Lobby >= 0 && WCorr >= 0)
		{
			WallX(Interior, Shaft.Min.Y, X0 + WallT, Shaft.Min.X, Z0, Z1, InnerT, { IntDoor(Shaft.Min.X - CorrW * 0.5f) });
			AddDoor(Lobby, WCorr, FVector2D(Shaft.Min.X - CorrW * 0.5f, Shaft.Min.Y), FVector2D(0, 1), 240.0f);
		}
		if (Lobby >= 0 && ECorr >= 0)
		{
			WallX(Interior, Shaft.Min.Y, Shaft.Max.X, X1 - WallT, Z0, Z1, InnerT, { IntDoor(Shaft.Max.X + CorrW * 0.5f) });
			AddDoor(Lobby, ECorr, FVector2D(Shaft.Max.X + CorrW * 0.5f, Shaft.Min.Y), FVector2D(0, 1), 240.0f);
		}
		if (North >= 0 && WCorr >= 0)
		{
			WallX(Interior, Shaft.Max.Y, X0 + WallT, Shaft.Min.X, Z0, Z1, InnerT, { IntDoor(Shaft.Min.X - CorrW * 0.5f) });
			AddDoor(WCorr, North, FVector2D(Shaft.Min.X - CorrW * 0.5f, Shaft.Max.Y), FVector2D(0, 1), 240.0f);
		}
		if (North >= 0 && ECorr >= 0)
		{
			WallX(Interior, Shaft.Max.Y, Shaft.Max.X, X1 - WallT, Z0, Z1, InnerT, { IntDoor(Shaft.Max.X + CorrW * 0.5f) });
			AddDoor(ECorr, North, FVector2D(Shaft.Max.X + CorrW * 0.5f, Shaft.Max.Y), FVector2D(0, 1), 240.0f);
		}
		if (West >= 0 && WCorr >= 0)
		{
			WallY(Interior, Shaft.Min.X - CorrW, Shaft.Min.Y, Shaft.Max.Y, Z0, Z1, InnerT, { IntDoor((Shaft.Min.Y + Shaft.Max.Y) * 0.5f) });
			AddDoor(West, WCorr, FVector2D(Shaft.Min.X - CorrW, (Shaft.Min.Y + Shaft.Max.Y) * 0.5f), FVector2D(1, 0), 240.0f);
		}
		if (East >= 0 && ECorr >= 0)
		{
			WallY(Interior, Shaft.Max.X + CorrW, Shaft.Min.Y, Shaft.Max.Y, Z0, Z1, InnerT, { IntDoor((Shaft.Min.Y + Shaft.Max.Y) * 0.5f) });
			AddDoor(ECorr, East, FVector2D(Shaft.Max.X + CorrW, (Shaft.Min.Y + Shaft.Max.Y) * 0.5f), FVector2D(1, 0), 240.0f);
		}

		// Exterior openings.
		if (bGround)
		{
			// Three main entrances on the south (+ lobby) facade.
			const float EntrW = R.FRandRange(260.0f, 300.0f);
			const float EntrH = R.FRandRange(300.0f, 320.0f);
			const float Spans[] = { -Half.X * 0.55f, 0.0f, Half.X * 0.55f };
			for (float Cx : Spans)
			{
				FGap G; G.C = Cx; G.W = EntrW; G.Z0 = 0.0f; G.Z1 = EntrH;
				SouthGaps.Add(G);
				FFpvWarOpening Op;
				Op.Kind = EFpvWarOpeningKind::Entrance;
				Op.Floor = 0;
				Op.Center = FVector(Cx, Y0, EntrH * 0.5f);
				Op.Normal = FVector(0, -1, 0);
				Op.Width = EntrW;
				Op.Height = EntrH;
				Openings.Add(Op);
				// Lit lintel + amber beacon above the doorway.
				Box(GlowWarm, FVector(Cx, Y0 - WallT * 0.55f, EntrH + 18.0f), FVector(EntrW + 40.0f, 18.0f, 22.0f));
				Box(GlowBeacon, FVector(Cx, Y0 - WallT * 0.7f, EntrH + 55.0f), FVector(28.0f, 28.0f, 28.0f));
				AddLight(FVector(Cx, Y0 + 180.0f, EntrH * 0.55f), 4500.0f, 900.0f, Warm);
			}
			// Side entrance on the west.
			{
				FGap G; G.C = (Y0 + WallT + Shaft.Min.Y) * 0.5f; G.W = 260.0f; G.Z0 = 0.0f; G.Z1 = 300.0f;
				WestGaps.Add(G);
				FFpvWarOpening Op;
				Op.Kind = EFpvWarOpeningKind::Entrance;
				Op.Floor = 0;
				Op.Center = FVector(X0, G.C, 150.0f);
				Op.Normal = FVector(-1, 0, 0);
				Op.Width = 260.0f;
				Op.Height = 300.0f;
				Openings.Add(Op);
				Box(GlowWarm, FVector(X0 - WallT * 0.55f, G.C, 318.0f), FVector(18.0f, 300.0f, 22.0f));
				Box(GlowBeacon, FVector(X0 - WallT * 0.7f, G.C, 355.0f), FVector(28.0f, 28.0f, 28.0f));
			}
		}
		else
		{
			// Balcony / corridor-end window openings on upper floors.
			auto Win = [&](TArray<FGap>& Into, float C, const FVector& Center, const FVector& N, float W = 280.0f)
			{
				FGap G; G.C = C; G.W = W; G.Z0 = Z0 + 90.0f; G.Z1 = Z0 + 280.0f;
				Into.Add(G);
				FFpvWarOpening Op;
				Op.Kind = EFpvWarOpeningKind::Window;
				Op.Floor = F;
				Op.Center = Center;
				Op.Normal = N;
				Op.Width = W;
				Op.Height = 190.0f;
				Openings.Add(Op);
			};
			Win(SouthGaps, 0.0f, FVector(0, Y0, Z0 + 185.0f), FVector(0, -1, 0));
			Win(NorthGaps, 0.0f, FVector(0, Y1, Z0 + 185.0f), FVector(0, 1, 0));
			Win(EastGaps, 0.0f, FVector(X1, 0, Z0 + 185.0f), FVector(1, 0, 0), 240.0f);
		}

		// Glass railings around the atrium on upper floors (the drone flies over them into the shaft).
		if (!bGround)
		{
			Box(Trim, FVector(Shaft.Min.X, 0.5f * (Shaft.Min.Y + Shaft.Max.Y), Z0 + 52.0f), FVector(8.0f, ShaftD, 105.0f));
			Box(Trim, FVector(Shaft.Max.X, 0.5f * (Shaft.Min.Y + Shaft.Max.Y), Z0 + 52.0f), FVector(8.0f, ShaftD, 105.0f));
			Box(Trim, FVector(0.5f * (Shaft.Min.X + Shaft.Max.X), Shaft.Min.Y, Z0 + 52.0f), FVector(ShaftW, 8.0f, 105.0f));
			Box(Trim, FVector(0.5f * (Shaft.Min.X + Shaft.Max.X), Shaft.Max.Y, Z0 + 52.0f), FVector(ShaftW, 8.0f, 105.0f));
			// Slab edge bands on the facade.
			Box(Trim, FVector(0, Y0 - WallT * 0.5f - 4.0f, Z0), FVector(Half.X * 2.0f + 20.0f, 10.0f, 24.0f));
			Box(Trim, FVector(0, Y1 + WallT * 0.5f + 4.0f, Z0), FVector(Half.X * 2.0f + 20.0f, 10.0f, 24.0f));
			Box(Trim, FVector(X0 - WallT * 0.5f - 4.0f, 0, Z0), FVector(10.0f, Half.Y * 2.0f + 20.0f, 24.0f));
			Box(Trim, FVector(X1 + WallT * 0.5f + 4.0f, 0, Z0), FVector(10.0f, Half.Y * 2.0f + 20.0f, 24.0f));
		}

		// Ceiling light strips + point lights per room, furniture against the walls (doorways and openings kept clear).
		TArray<FVector2D> Keep;
		TArray<float> KeepR;
		Keep.Add(FVector2D(0, 0));
		KeepR.Add(FMath::Sqrt(ShaftW * ShaftW + ShaftD * ShaftD) * 0.5f + 120.0f);
		for (const FFpvWarDoor& D : Doors)
		{
			if (Rooms[D.A].Floor == F)
			{
				Keep.Add(D.P);
				KeepR.Add(D.Width * 0.5f + 110.0f);
			}
		}
		for (const FFpvWarOpening& O : Openings)
		{
			if (O.Floor == F && O.Kind != EFpvWarOpeningKind::Skylight)
			{
				Keep.Add(FVector2D(O.Center.X, O.Center.Y));
				KeepR.Add(O.Width * 0.5f + 160.0f);
			}
		}
		for (int32 Ri = 0; Ri < Rooms.Num(); ++Ri)
		{
			if (Rooms[Ri].Floor != F)
			{
				continue;
			}
			const FBox2D& C = Rooms[Ri].Clear;
			const FVector2D Mid = C.GetCenter();
			const bool bBig = C.GetSize().X > 520.0f && C.GetSize().Y > 520.0f;
			Box(GlowWarm, FVector(Mid.X, Mid.Y, Z1 - 30.0f), FVector(FMath::Min(C.GetSize().X * 0.7f, 600.0f), 18.0f, 8.0f));
			if (C.GetSize().Y > 500.0f)
			{
				Box(GlowWarm, FVector(Mid.X, Mid.Y + C.GetSize().Y * 0.25f, Z1 - 30.0f), FVector(FMath::Min(C.GetSize().X * 0.7f, 600.0f), 18.0f, 8.0f));
				Box(GlowWarm, FVector(Mid.X, Mid.Y - C.GetSize().Y * 0.25f, Z1 - 30.0f), FVector(FMath::Min(C.GetSize().X * 0.7f, 600.0f), 18.0f, 8.0f));
			}
			AddLight(FVector(Mid.X, Mid.Y, Z1 - 70.0f), Rooms[Ri].bLobby ? 26000.0f : (bBig ? 18000.0f : 9000.0f), FMath::Max(900.0f, C.GetSize().GetMax() * 0.8f), Warm);
			if (bBig)
			{
				Furnish(Ri, R, Keep, KeepR);
			}
		}

		// Switch-back stairs in the atrium (open so the drone can still fly the shaft).
		const float StairW = 110.0f;
		const float Rise = FloorH;
		const int32 Steps = 10;
		for (int32 S = 0; S < Steps; ++S)
		{
			const float T = (S + 0.5f) / Steps;
			const float Z = Z0 + Rise * T;
			const float Y = Shaft.Min.Y + 40.0f + (ShaftD - 80.0f) * (F % 2 == 0 ? T : 1.0f - T);
			Box(Slabs, FVector(Shaft.Min.X + StairW * 0.5f + 10.0f, Y, Z), FVector(StairW, 55.0f, 14.0f));
		}
		// Columns at atrium corners.
		for (int32 sx = 0; sx < 2; ++sx)
		{
			for (int32 sy = 0; sy < 2; ++sy)
			{
				const float Cx = sx ? Shaft.Max.X + 25.0f : Shaft.Min.X - 25.0f;
				const float Cy = sy ? Shaft.Max.Y + 25.0f : Shaft.Min.Y - 25.0f;
				Box(Trim, FVector(Cx, Cy, Z0 + FloorH * 0.5f), FVector(40.0f, 40.0f, FloorH - 20.0f));
			}
		}
	}

	// Roof slab with skylight cutout over the atrium, plus a skylight opening.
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
		FFpvWarOpening Sky;
		Sky.Kind = EFpvWarOpeningKind::Skylight;
		Sky.Floor = NumFloors - 1;
		Sky.Center = FVector(0, 0, RoofZ);
		Sky.Normal = FVector(0, 0, 1);
		Sky.Width = ShaftW;
		Sky.Height = ShaftD;
		Openings.Add(Sky);
		Box(GlowWarm, FVector(0, Shaft.Min.Y - 30.0f, RoofZ + 40.0f), FVector(ShaftW * 0.6f, 20.0f, 20.0f));
	}

	// Foundation / plinth.
	Box(Exterior, FVector(0, 0, -Foundation * 0.5f), FVector(Half.X * 2 + 40.0f, Half.Y * 2 + 40.0f, Foundation));

	// Exterior walls (with the collected gaps).
	for (int32 F = 0; F < NumFloors; ++F)
	{
		const float Za = F * FloorH;
		const float Zb = Za + FloorH;
		WallX(Exterior, Y0, X0, X1, Za, Zb, WallT, SouthBand[F]);
		WallX(Exterior, Y1, X0, X1, Za, Zb, WallT, NorthBand[F]);
		WallY(Exterior, X0, Y0 + WallT * 0.5f, Y1 - WallT * 0.5f, Za, Zb, WallT, WestBand[F]);
		WallY(Exterior, X1, Y0 + WallT * 0.5f, Y1 - WallT * 0.5f, Za, Zb, WallT, EastBand[F]);
	}

	// Facade window panes on solid wall runs (decor, flush with the wall, never over an opening).
	for (int32 F = 0; F < NumFloors; ++F)
	{
		const float Z = F * FloorH + 200.0f;
		auto Panes = [&](bool bAlongX, float Fixed, float Out, float From, float To)
		{
			for (float S = From + 160.0f; S < To - 160.0f; S += 330.0f)
			{
				bool bBlocked = false;
				for (const FFpvWarOpening& O : Openings)
				{
					if (O.Kind == EFpvWarOpeningKind::Skylight || O.Floor != F)
					{
						continue;
					}
					const bool bSameWall = bAlongX ? FMath::Abs(O.Center.Y - Fixed) < 5.0f : FMath::Abs(O.Center.X - Fixed) < 5.0f;
					const float Along = static_cast<float>(bAlongX ? O.Center.X : O.Center.Y);
					if (bSameWall && FMath::Abs(Along - S) < O.Width * 0.5f + 130.0f)
					{
						bBlocked = true;
					}
				}
				if (bBlocked)
				{
					continue;
				}
				const FVector C = bAlongX ? FVector(S, Fixed + Out, Z) : FVector(Fixed + Out, S, Z);
				const FVector Sz = bAlongX ? FVector(180.0f, 4.0f, 200.0f) : FVector(4.0f, 180.0f, 200.0f);
				Box(GlassIsm, C, Sz);
				// Inner face too (dark glass seen from the rooms).
				const FVector Ci = bAlongX ? FVector(S, Fixed - Out, Z) : FVector(Fixed - Out, S, Z);
				Box(GlassIsm, Ci, Sz);
			}
		};
		const float Off = WallT * 0.5f + 2.0f;
		Panes(true, Y0, -Off, X0, X1);
		Panes(true, Y1, Off, X0, X1);
		Panes(false, X0, -Off, Y0, Y1);
		Panes(false, X1, Off, Y0, Y1);
	}

	// Parapet.
	Box(Exterior, FVector(0, Y0, RoofZ + 55.0f), FVector(Half.X * 2 + WallT, WallT, 90.0f));
	Box(Exterior, FVector(0, Y1, RoofZ + 55.0f), FVector(Half.X * 2 + WallT, WallT, 90.0f));
	Box(Exterior, FVector(X0, 0, RoofZ + 55.0f), FVector(WallT, Half.Y * 2, 90.0f));
	Box(Exterior, FVector(X1, 0, RoofZ + 55.0f), FVector(WallT, Half.Y * 2, 90.0f));
}
