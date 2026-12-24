#include "FpvValdradaTraffic.h"

#include "FpvSessionSubsystem.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogFpvTraffic, Log, All);

namespace
{
	const TCHAR* VehicleRoot = TEXT("/Game/Environment/Valdrada/Vehicles");
	const TCHAR* PedRoot = TEXT("/Game/Environment/Valdrada/Peds");

	constexpr int32 DefaultCars = 230;
	constexpr int32 DefaultPeds = 400;
	constexpr int32 MaxPedBodies = 12;   // x 8 frames = 96 instanced components
	constexpr int32 ProxyCount = 32;
	constexpr int32 RespawnsPerTick = 8;

	constexpr float CarRadius = 40000.0f;
	constexpr float CarDespawn = 48000.0f;
	constexpr float PedRadius = 17000.0f;
	constexpr float PedDespawn = 21000.0f;
	constexpr float SpawnClear = 2000.0f;   // never pop in closer than this, even at map start
	constexpr float ProxyRange = 6000.0f;
	constexpr float GridCell = 10000.0f;

	constexpr float StopLineBack = 400.0f;
	constexpr float IdmAccel = 250.0f;
	constexpr float IdmBrake = 400.0f;
	constexpr float IdmHeadway = 0.8f;
	constexpr float IdmJam = 300.0f;
	constexpr float MaxBrake = 1200.0f;
	constexpr float StrideCm = 140.0f;   // ground covered by one 8-frame cycle (two steps)

	enum class ESignal : uint8 { Green, Yellow, Red };

	ESignal SignalState(int32 Axis, double Time)
	{
		const double T = FMath::Fmod(Time, 60.0);
		if (Axis == 0)
		{
			return T < 26.0 ? ESignal::Green : (T < 30.0 ? ESignal::Yellow : ESignal::Red);
		}
		return T < 30.0 ? ESignal::Red : (T < 56.0 ? ESignal::Green : ESignal::Yellow);
	}

	FIntPoint CellOf(const FVector& P)
	{
		return FIntPoint(FMath::FloorToInt32(P.X / GridCell), FMath::FloorToInt32(P.Y / GridCell));
	}

	/** IDM interaction term for an obstacle Gap cm ahead closing at Closing cm/s. */
	float IdmInteraction(float Speed, float Closing, float Gap, float Jam, float Headway)
	{
		const float Desired = Jam + FMath::Max(0.0f, Speed * Headway + Speed * Closing / (2.0f * FMath::Sqrt(IdmAccel * IdmBrake)));
		return -IdmAccel * FMath::Square(Desired / FMath::Max(Gap, 10.0f));
	}

	/** Static meshes under Root (any depth), sorted by path, extra LODs skipped. */
	void FindMeshes(const TCHAR* Root, TArray<FAssetData>& Out)
	{
		TArray<FAssetData> All;
		IAssetRegistry::GetChecked().GetAssetsByPath(FName(Root), All, true);
		for (const FAssetData& A : All)
		{
			const FString Name = A.AssetName.ToString();
			const bool bExtraLod = Name.EndsWith(TEXT("LOD1")) || Name.EndsWith(TEXT("LOD2")) || Name.EndsWith(TEXT("LOD3"));
			if (A.AssetClassPath == UStaticMesh::StaticClass()->GetClassPathName() && !bExtraLod)
			{
				Out.Add(A);
			}
		}
		Out.Sort([](const FAssetData& L, const FAssetData& R) { return L.GetObjectPathString() < R.GetObjectPathString(); });
	}
}

bool UFpvValdradaTrafficSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UFpvValdradaTrafficSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFpvValdradaTrafficSubsystem, STATGROUP_Tickables);
}

void UFpvValdradaTrafficSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	const TCHAR* Cmd = FCommandLine::Get();
	if (!FApp::CanEverRender() || FParse::Param(Cmd, TEXT("FpvWarSelfTest")) || FParse::Param(Cmd, TEXT("FpvBench"))
		|| FParse::Param(Cmd, TEXT("FpvNoTraffic")))
	{
		return;
	}

	const FString MapName = UWorld::RemovePIEPrefix(FPackageName::GetShortName(InWorld.GetMapName()));
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("WarData"));
	FString File = FPaths::Combine(Dir, FString::Printf(TEXT("ValdradaTraffic_%s.txt"), *MapName));
	if (!FPaths::FileExists(File))
	{
		File = FPaths::Combine(Dir, TEXT("ValdradaTraffic.txt"));
	}
	if (!FPaths::FileExists(File) || !LoadTraffic(File))
	{
		return;
	}

	LoadMeshes();
	if (Types.IsEmpty() && PedZ.IsEmpty())
	{
		UE_LOG(LogFpvTraffic, Warning, TEXT("%s found but no meshes under %s or %s"), *File, VehicleRoot, PedRoot);
		return;
	}
	bAllowInWar = FParse::Param(Cmd, TEXT("FpvTrafficInWar"));

	BuildSpawnGrid(Lanes, 1000.0f, 800.0f, LaneGrid);
	BuildSpawnGrid(Walks, 500.0f, 0.0f, WalkGrid);
	BuildComponents();
	if (!Host)
	{
		return;
	}
	bActive = true;
	UE_LOG(LogFpvTraffic, Log, TEXT("%s: %d lanes, %d walks, %d vehicle meshes / %d cars, %d ped bodies / %d peds"),
		*File, Lanes.Num(), Walks.Num(), Types.Num(), Cars.Num(), PedZ.Num(), Peds.Num());
}

void UFpvValdradaTrafficSubsystem::Deinitialize()
{
	bActive = false;
	Super::Deinitialize();
}

bool UFpvValdradaTrafficSubsystem::LoadTraffic(const FString& File)
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *File))
	{
		return false;
	}
	Lanes.Reset();
	Walks.Reset();
	// File ids -> array index, per record type.
	TMap<int32, int32> LaneIds;
	TMap<int32, int32> WalkIds;
	TArray<FString> Tok;
	for (const FString& Line : Lines)
	{
		Tok.Reset();
		Line.ParseIntoArrayWS(Tok);
		if (Tok.Num() < 3)
		{
			continue;
		}
		const bool bLane = Tok[0] == TEXT("LANE");
		if (!bLane && Tok[0] != TEXT("WALK"))
		{
			continue;
		}
		FPath Path;
		int32 I = 2;
		if (bLane)
		{
			if (Tok.Num() < 5)
			{
				continue;
			}
			Path.Speed = FCString::Atof(*Tok[2]);
			if (Path.Speed <= 0.0f)
			{
				Path.Speed = 1100.0f;
			}
			Path.Axis = FCString::Atoi(*Tok[3]);
			I = 4;
		}
		const int32 NextCount = FCString::Atoi(*Tok[I++]);
		for (int32 N = 0; N < NextCount && I < Tok.Num() && Tok[I] != TEXT("|"); ++N)
		{
			Path.Next.Add(FCString::Atoi(*Tok[I++]));
		}
		while (I < Tok.Num() && Tok[I] != TEXT("|"))
		{
			++I;
		}
		for (++I; I < Tok.Num(); ++I)
		{
			const TCHAR* Ptr = *Tok[I];
			const TCHAR* C1 = FCString::Strchr(Ptr, TEXT(','));
			const TCHAR* C2 = C1 ? FCString::Strchr(C1 + 1, TEXT(',')) : nullptr;
			if (!C2)
			{
				continue;
			}
			const FVector P(FCString::Atod(Ptr), FCString::Atod(C1 + 1), FCString::Atod(C2 + 1));
			if (Path.Pts.IsEmpty())
			{
				Path.Pts.Add(P);
				Path.Cum.Add(0.0f);
				continue;
			}
			const float Seg = static_cast<float>(FVector::Dist(Path.Pts.Last(), P));
			if (Seg > 1.0f)
			{
				Path.Len += Seg;
				Path.Pts.Add(P);
				Path.Cum.Add(Path.Len);
			}
		}
		if (Path.Pts.Num() >= 2 && Path.Len >= 100.0f)
		{
			TArray<FPath>& Paths = bLane ? Lanes : Walks;
			(bLane ? LaneIds : WalkIds).Add(FCString::Atoi(*Tok[1]), Paths.Num());
			Paths.Add(MoveTemp(Path));
		}
	}

	auto Remap = [](TArray<FPath>& Paths, const TMap<int32, int32>& Ids)
	{
		for (FPath& Path : Paths)
		{
			int32 Kept = 0;
			for (const int32 Id : Path.Next)
			{
				if (const int32* Index = Ids.Find(Id))
				{
					Path.Next[Kept++] = *Index;
				}
			}
			Path.Next.SetNum(Kept);
		}
	};
	Remap(Lanes, LaneIds);
	Remap(Walks, WalkIds);
	return Lanes.Num() > 0 || Walks.Num() > 0;
}

void UFpvValdradaTrafficSubsystem::LoadMeshes()
{
	IAssetRegistry::GetChecked().ScanPathsSynchronous({ VehicleRoot, PedRoot });

	VehicleMeshes.Reset();
	Types.Reset();
	int32 AlongX = 0;
	int32 AlongY = 0;
	TArray<FAssetData> Assets;
	if (Lanes.Num() > 0)
	{
		FindMeshes(VehicleRoot, Assets);
	}
	TArray<FBox> Boxes;
	for (const FAssetData& Asset : Assets)
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.GetAsset());
		if (!Mesh)
		{
			continue;
		}
		const FBox Box = Mesh->GetBoundingBox();
		(Box.GetExtent().X >= Box.GetExtent().Y ? AlongX : AlongY) += 1;
		VehicleMeshes.Add(Mesh);
		Boxes.Add(Box);
	}

	// Forward axis: the long axis of the fleet. Y-long means the usual glTF import (+Z forward -> +Y).
	const bool bFacesY = AlongY > AlongX;
	float VehYaw = bFacesY ? -90.0f : 0.0f;
	float PedYaw = VehYaw;
	const bool bHavePedYaw = FParse::Value(FCommandLine::Get(), TEXT("FpvTrafficPedYaw="), PedYaw);
	FParse::Value(FCommandLine::Get(), TEXT("FpvTrafficVehYaw="), VehYaw);
	if (!bHavePedYaw && VehicleMeshes.IsEmpty())
	{
		PedYaw = -90.0f;
	}
	VehicleYawFix = FQuat(FVector::UpVector, FMath::DegreesToRadians(VehYaw));
	PedYawFix = FQuat(FVector::UpVector, FMath::DegreesToRadians(PedYaw));

	for (int32 I = 0; I < VehicleMeshes.Num(); ++I)
	{
		FVehicleType Type;
		const FBox& Box = Boxes[I];
		FVector Ext = Box.GetExtent();
		// A car under 50 cm long was imported in metres.
		Type.Scale = FMath::Max(Ext.X, Ext.Y) < 25.0 ? 100.0f : 1.0f;
		Ext *= Type.Scale;
		const float Half = static_cast<float>(bFacesY ? Ext.Y : Ext.X);
		const float Side = static_cast<float>(bFacesY ? Ext.X : Ext.Y);
		Type.HalfLen = Half;
		Type.HalfSize = FVector(Half - 5.0f, FMath::Max(Side - 10.0f, 40.0f), Ext.Z);
		Type.PivotFix = FVector(-Box.GetCenter().X, -Box.GetCenter().Y, -Box.Min.Z) * Type.Scale;

		const FString Name = VehicleMeshes[I]->GetPathName().RightChop(FCString::Strlen(VehicleRoot)).ToLower();
		if (Name.Contains(TEXT("taxi")))
		{
			Type.Group = 0;
		}
		else if (Name.Contains(TEXT("mta")) || (Name.Contains(TEXT("bus")) && !Name.Contains(TEXT("shelter"))))
		{
			Type.Group = 1;
			Type.SpeedScale = 0.8f;
		}
		else if (Name.Contains(TEXT("nypd")) || Name.Contains(TEXT("police")))
		{
			Type.Group = 2;
		}
		else if (Name.Contains(TEXT("ambulance")) || Name.Contains(TEXT("dsny")) || Name.Contains(TEXT("foodtruck"))
			|| Name.Contains(TEXT("boxtruck")) || Name.Contains(TEXT("stepvan")))
		{
			Type.Weight = 0.4f;
			Type.SpeedScale = 0.85f;
		}
		Types.Add(Type);
	}

	// Pedestrians: <Body>_f0 .. <Body>_f7.
	Assets.Reset();
	if (Walks.Num() > 0)
	{
		FindMeshes(PedRoot, Assets);
	}
	TMap<FString, TArray<FAssetData>> Bodies;
	for (const FAssetData& Asset : Assets)
	{
		const FString Name = Asset.AssetName.ToString();
		const int32 At = Name.Find(TEXT("_f"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		if (At <= 0 || At + 3 != Name.Len() || Name[At + 2] < TEXT('0') || Name[At + 2] > TEXT('7'))
		{
			continue;
		}
		TArray<FAssetData>& Frames = Bodies.FindOrAdd(Name.Left(At));
		Frames.SetNum(PedFrames);
		Frames[Name[At + 2] - TEXT('0')] = Asset;
	}
	TArray<FString> Names;
	Bodies.GetKeys(Names);
	Names.Sort();

	PedMeshes.Reset();
	PedZ.Reset();
	PedScale.Reset();
	const int32 Use = FMath::Min(Names.Num(), MaxPedBodies);
	for (int32 I = 0; I < Use; ++I)
	{
		// Spread the picks over the sorted list so both sexes / outfits survive the cap.
		const TArray<FAssetData>& Frames = Bodies[Names[I * Names.Num() / Use]];
		UStaticMesh* First = Frames[0].IsValid() ? Cast<UStaticMesh>(Frames[0].GetAsset()) : nullptr;
		if (!First)
		{
			continue;
		}
		UStaticMesh* Last = First;
		for (int32 F = 0; F < PedFrames; ++F)
		{
			UStaticMesh* Mesh = Frames[F].IsValid() ? Cast<UStaticMesh>(Frames[F].GetAsset()) : nullptr;
			Last = Mesh ? Mesh : Last;
			PedMeshes.Add(Last);
		}
		const FBox Box = First->GetBoundingBox();
		const float Scale = Box.GetSize().Z < 10.0 ? 100.0f : 1.0f;
		PedScale.Add(Scale);
		PedZ.Add(static_cast<float>(-Box.Min.Z) * Scale);
	}
}

void UFpvValdradaTrafficSubsystem::BuildComponents()
{
	UWorld* World = GetWorld();
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Host = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!Host)
	{
		return;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Host);
	Root->SetMobility(EComponentMobility::Movable);
	Host->SetRootComponent(Root);
	Root->RegisterComponent();

	auto MakeIsm = [this, Root](UStaticMesh* Mesh, int32 CullEnd)
	{
		UInstancedStaticMeshComponent* Ism = NewObject<UInstancedStaticMeshComponent>(Host);
		Ism->SetMobility(EComponentMobility::Movable);
		Ism->SetStaticMesh(Mesh);
		Ism->bDisableCollision = true;
		Ism->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Ism->SetGenerateOverlapEvents(false);
		Ism->SetCanEverAffectNavigation(false);
		// Real motion vectors for TSR / motion blur.
		Ism->SetHasPerInstancePrevTransforms(true);
		Ism->SetCullDistances(0, CullEnd);
		Ism->SetupAttachment(Root);
		Ism->RegisterComponent();
		return Ism;
	};

	int32 WantCars = DefaultCars;
	int32 WantPeds = DefaultPeds;
	FParse::Value(FCommandLine::Get(), TEXT("FpvTrafficCars="), WantCars);
	FParse::Value(FCommandLine::Get(), TEXT("FpvTrafficPeds="), WantPeds);

	// Don't pack a small test network bumper to bumper.
	float LaneLen = 0.0f;
	for (const FPath& Lane : Lanes)
	{
		LaneLen += Lane.Len;
	}
	WantCars = Types.IsEmpty() ? 0 : FMath::Clamp(WantCars, 0, FMath::Min(1000, FMath::FloorToInt32(LaneLen / 1500.0f)));
	WantPeds = PedZ.IsEmpty() ? 0 : FMath::Clamp(WantPeds, 0, 2000);

	// Fleet mix: ~25% taxis, 6% buses, 4% police, the rest shared by weight.
	const float Share[4] = { 0.25f, 0.06f, 0.04f, 0.65f };
	float GroupWeight[4] = {};
	for (const FVehicleType& Type : Types)
	{
		GroupWeight[Type.Group] += Type.Weight;
	}
	float Total = 0.0f;
	for (int32 G = 0; G < 4; ++G)
	{
		Total += GroupWeight[G] > 0.0f ? Share[G] : 0.0f;
	}
	TArray<int32> Fleet;
	float Acc = 0.0f;
	for (int32 I = 0; I < Types.Num(); ++I)
	{
		const FVehicleType& Type = Types[I];
		Acc += WantCars * Share[Type.Group] * Type.Weight / (GroupWeight[Type.Group] * Total);
		while (Fleet.Num() < FMath::Min(WantCars, FMath::RoundToInt32(Acc)))
		{
			Fleet.Add(I);
		}
	}
	for (int32 I = Fleet.Num() - 1; I > 0; --I)
	{
		Fleet.Swap(I, FMath::RandRange(0, I));
	}

	VehicleIsms.Reset();
	for (UStaticMesh* Mesh : VehicleMeshes)
	{
		VehicleIsms.Add(MakeIsm(Mesh, 70000));
	}
	CarXf.SetNum(Types.Num());
	CarPrevXf.SetNum(Types.Num());
	Cars.SetNum(Fleet.Num());
	for (int32 I = 0; I < Cars.Num(); ++I)
	{
		FCar& Car = Cars[I];
		Car.Type = Fleet[I];
		Car.Slot = Types[Car.Type].Count++;
		Car.CruiseScale = FMath::FRandRange(0.85f, 1.1f);
		Car.Xf = FTransform(FQuat::Identity, Lanes[0].Pts[0], FVector::ZeroVector);
		VehicleIsms[Car.Type]->AddInstance(Car.Xf, true);
	}
	for (int32 I = 0; I < Types.Num(); ++I)
	{
		CarXf[I].SetNum(Types[I].Count);
		CarPrevXf[I].SetNum(Types[I].Count);
	}

	PedIsms.Reset();
	for (UStaticMesh* Mesh : PedMeshes)
	{
		PedIsms.Add(MakeIsm(Mesh, 24000));
	}
	PedXf.SetNum(PedIsms.Num());
	PedPrevXf.SetNum(PedIsms.Num());
	Peds.SetNum(WantPeds);
	for (int32 I = 0; I < Peds.Num(); ++I)
	{
		FPed& Ped = Peds[I];
		Ped.Body = I % PedZ.Num();
		Ped.Speed = FMath::FRandRange(110.0f, 160.0f);
		Ped.Lateral = FMath::FRandRange(-60.0f, 60.0f);
		Ped.Phase = FMath::FRand();
	}
	for (int32 I = 0; I < PedIsms.Num(); ++I)
	{
		const int32 Max = WantPeds / PedZ.Num() + 1;
		PedXf[I].Reserve(Max);
		PedPrevXf[I].Reserve(Max);
		PedIsms[I]->PreAllocateInstancesMemory(Max);
	}

	Order.SetNum(Cars.Num());
	for (int32 I = 0; I < Order.Num(); ++I)
	{
		Order[I] = I;
	}
	LaneTail.Init(INDEX_NONE, Lanes.Num());
	Near.Reserve(Cars.Num());

	Proxies.Reset();
	const int32 NumProxies = FMath::Min(ProxyCount, Cars.Num());
	for (int32 I = 0; I < NumProxies; ++I)
	{
		UBoxComponent* Box = NewObject<UBoxComponent>(Host);
		Box->SetMobility(EComponentMobility::Movable);
		Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Box->SetCollisionObjectType(ECC_WorldDynamic);
		Box->SetCollisionResponseToAllChannels(ECR_Ignore);
		// The drone sweeps on the WorldStatic channel.
		Box->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
		Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
		Box->SetGenerateOverlapEvents(false);
		Box->SetCanEverAffectNavigation(false);
		Box->SetupAttachment(Root);
		Box->RegisterComponent();
		Proxies.Add(Box);
	}
	ProxyType.Init(INDEX_NONE, Proxies.Num());
	ProxyOn.Init(false, Proxies.Num());

	// Populate around wherever the camera is on the first tick.
	SignalTime = 0.0;
}

void UFpvValdradaTrafficSubsystem::BuildSpawnGrid(const TArray<FPath>& Paths, float Step, float EndMargin, FSpawnGrid& Out) const
{
	Out.Reset();
	for (int32 I = 0; I < Paths.Num(); ++I)
	{
		const FPath& Path = Paths[I];
		for (float S = FMath::Min(Step, Path.Len) * 0.5f; S < Path.Len - EndMargin; S += Step)
		{
			FSpawnSample Spot;
			Spot.Path = I;
			Spot.S = S;
			FVector Dir;
			Sample(Path, S, Spot.P, Dir);
			Out.FindOrAdd(CellOf(Spot.P)).Add(Spot);
		}
	}
}

const UFpvValdradaTrafficSubsystem::FSpawnSample* UFpvValdradaTrafficSubsystem::PickSample(const FSpawnGrid& Grid, float MinR, float MaxR, bool bInitial) const
{
	const float Angle = FMath::FRandRange(0.0f, 2.0f * PI);
	// sqrt: uniform over the ring's area.
	const float R = FMath::Sqrt(FMath::FRandRange(FMath::Square(MinR), FMath::Square(MaxR)));
	const TArray<FSpawnSample>* Cell = Grid.Find(CellOf(Focus + FVector(FMath::Cos(Angle) * R, FMath::Sin(Angle) * R, 0.0f)));
	if (!Cell)
	{
		return nullptr;
	}
	const FSpawnSample& Spot = (*Cell)[FMath::RandHelper(Cell->Num())];
	const FVector To = Spot.P - Focus;
	const float Dist = static_cast<float>(To.Size2D());
	if (Dist < MinR || Dist > MaxR)
	{
		return nullptr;
	}
	// After the first fill, only appear far off or behind the camera.
	if (!bInitial && Dist < MaxR * 0.6f && FVector::DotProduct(To.GetSafeNormal2D(), FocusDir) > 0.0)
	{
		return nullptr;
	}
	return &Spot;
}

void UFpvValdradaTrafficSubsystem::Sample(const FPath& Path, float S, FVector& OutPos, FVector& OutDir)
{
	S = FMath::Clamp(S, 0.0f, Path.Len);
	int32 Lo = 0;
	int32 Hi = Path.Cum.Num() - 1;
	while (Hi - Lo > 1)
	{
		const int32 Mid = (Lo + Hi) / 2;
		(Path.Cum[Mid] <= S ? Lo : Hi) = Mid;
	}
	const float Seg = Path.Cum[Hi] - Path.Cum[Lo];
	OutPos = FMath::Lerp(Path.Pts[Lo], Path.Pts[Hi], static_cast<double>((S - Path.Cum[Lo]) / Seg));
	OutDir = (Path.Pts[Hi] - Path.Pts[Lo]) / Seg;
}

int32 UFpvValdradaTrafficSubsystem::RandomNext(const TArray<FPath>& Paths, int32 Path) const
{
	const TArray<int32>& Next = Paths[Path].Next;
	return Next.IsEmpty() ? INDEX_NONE : Next[FMath::RandHelper(Next.Num())];
}

bool UFpvValdradaTrafficSubsystem::SpawnCar(FCar& Car, bool bInitial)
{
	const FSpawnSample* Spot = PickSample(LaneGrid, bInitial ? SpawnClear : 8000.0f, CarRadius, bInitial);
	if (!Spot)
	{
		return false;
	}
	for (const FCar& Other : Cars)
	{
		if (!Other.bActive)
		{
			continue;
		}
		const bool bSameLane = Other.Lane == Spot->Path
			&& FMath::Abs(Other.S - Spot->S) < Types[Car.Type].HalfLen + Types[Other.Type].HalfLen + 600.0f;
		// Anything physically on top of the spot (merges, crossings).
		if (bSameLane || FVector::DistSquared2D(Other.Xf.GetLocation(), Spot->P) < FMath::Square(500.0))
		{
			return false;
		}
	}
	Car.Lane = Spot->Path;
	Car.Prev = INDEX_NONE;
	Car.Next = RandomNext(Lanes, Car.Lane);
	Car.S = Spot->S;
	Car.Speed = Lanes[Car.Lane].Speed * 0.5f;
	Car.Stuck = 0.0f;
	Car.bActive = true;
	Car.bTeleported = true;
	PoseCar(Car);
	return true;
}

void UFpvValdradaTrafficSubsystem::PoseCar(FCar& Car) const
{
	const FVehicleType& Type = Types[Car.Type];
	// Front and rear "axles", allowed to hang over into the previous / next lane so corners stay smooth.
	auto Point = [this, &Car](float S)
	{
		int32 Lane = Car.Lane;
		if (S < 0.0f && Car.Prev != INDEX_NONE)
		{
			Lane = Car.Prev;
			S += Lanes[Lane].Len;
		}
		else if (S > Lanes[Lane].Len && Car.Next != INDEX_NONE)
		{
			S -= Lanes[Lane].Len;
			Lane = Car.Next;
		}
		const FPath& Path = Lanes[Lane];
		FVector Pos;
		FVector Dir;
		Sample(Path, S, Pos, Dir);
		// Past an end with no neighbour: extrapolate straight.
		return Pos + Dir * static_cast<double>(S - FMath::Clamp(S, 0.0f, Path.Len));
	};
	const float Axle = Type.HalfLen * 0.65f;
	const FVector Front = Point(Car.S + Axle);
	const FVector Rear = Point(Car.S - Axle);
	const FQuat Heading = FRotationMatrix::MakeFromXZ((Front - Rear).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector), FVector::UpVector).ToQuat();
	const FQuat MeshRot = Heading * VehicleYawFix;
	Car.Xf = FTransform(MeshRot, (Front + Rear) * 0.5 + MeshRot.RotateVector(Type.PivotFix), FVector(Type.Scale));
}

void UFpvValdradaTrafficSubsystem::TickCars(float Dt)
{
	// Sort by lane, front to back, so each car's leader is the entry before it.
	Order.Sort([this](int32 A, int32 B)
	{
		const FCar& L = Cars[A];
		const FCar& R = Cars[B];
		return L.Lane != R.Lane ? L.Lane < R.Lane : L.S > R.S;
	});
	int32 ActiveCount = 0;
	for (const int32 I : Order)
	{
		if (Cars[I].bActive)
		{
			LaneTail[Cars[I].Lane] = I;
			++ActiveCount;
		}
	}

	int32 Ahead = INDEX_NONE;
	for (const int32 I : Order)
	{
		FCar& Car = Cars[I];
		if (!Car.bActive)
		{
			continue;
		}
		const FVehicleType& Type = Types[Car.Type];
		const FPath& Lane = Lanes[Car.Lane];

		// Leader on this lane, else the last car on the lanes ahead.
		const FCar* Leader = nullptr;
		float Gap = 0.0f;
		if (Ahead != INDEX_NONE && Cars[Ahead].Lane == Car.Lane)
		{
			Leader = &Cars[Ahead];
			Gap = Leader->S - Car.S;
		}
		else
		{
			float Dist = Lane.Len - Car.S;
			int32 L = Car.Next;
			for (int32 Hop = 0; Hop < 6 && L != INDEX_NONE && Dist < 6000.0f; ++Hop)
			{
				const int32 Tail = LaneTail[L];
				if (Tail != INDEX_NONE && Tail != I && Cars[Tail].bActive && Cars[Tail].Lane == L)
				{
					Leader = &Cars[Tail];
					Gap = Dist + Leader->S;
					break;
				}
				Dist += Lanes[L].Len;
				L = Lanes[L].Next.Num() == 1 ? Lanes[L].Next[0] : INDEX_NONE;
			}
		}
		Ahead = I;

		const float V0 = FMath::Max(Lane.Speed * Car.CruiseScale * Type.SpeedScale, 100.0f);
		float Interaction = 0.0f;
		float MaxStep = TNumericLimits<float>::Max();
		if (Leader)
		{
			Gap -= Type.HalfLen + Types[Leader->Type].HalfLen;
			Interaction = IdmInteraction(Car.Speed, Car.Speed - Leader->Speed, Gap, IdmJam, IdmHeadway);
			MaxStep = FMath::Max(0.0f, Gap - 30.0f);
		}

		// Next stop line: this lane's, else one further along (streets are chains of short lanes).
		int32 Axis = Lane.Axis;
		float ToEnd = Lane.Len - Car.S;
		for (int32 Hop = 0, L = Car.Next; Hop < 6 && Axis < 0 && L != INDEX_NONE && ToEnd < 6000.0f; ++Hop)
		{
			Axis = Lanes[L].Axis;
			ToEnd += Lanes[L].Len;
			L = Lanes[L].Next.Num() == 1 ? Lanes[L].Next[0] : INDEX_NONE;
		}
		const float ToLine = ToEnd - StopLineBack - Type.HalfLen;
		bool bAtSignal = false;
		if (Axis >= 0 && ToLine > -50.0f)
		{
			const ESignal Light = SignalState(Axis, SignalTime);
			// Run it only if stopping would be implausibly hard.
			const float Braking = Light == ESignal::Yellow ? 600.0f : 900.0f;
			if (Light != ESignal::Green && ToLine + 50.0f >= FMath::Square(Car.Speed) / (2.0f * Braking))
			{
				bAtSignal = true;
				Interaction = FMath::Min(Interaction, IdmInteraction(Car.Speed, Car.Speed, ToLine + 30.0f, 30.0f, 0.3f));
			}
		}

		const float Accel = FMath::Max(IdmAccel * (1.0f - FMath::Pow(Car.Speed / V0, 4.0f)) + Interaction, -MaxBrake);
		Car.Speed = FMath::Max(0.0f, Car.Speed + Accel * Dt);
		const float Step = FMath::Min(Car.Speed * Dt, MaxStep);
		Car.S += Step;

		// Break gridlock loops.
		Car.Stuck = (Car.Speed < 20.0f && !bAtSignal) ? Car.Stuck + Dt : 0.0f;
	}

	// Clear the scratch before lane changes below.
	for (const FCar& Car : Cars)
	{
		if (Car.Lane != INDEX_NONE)
		{
			LaneTail[Car.Lane] = INDEX_NONE;
		}
	}

	// Loose rules (near, in view, unlimited) for the first moments and after the camera jumps.
	const bool bInitial = SignalTime < 1.5 || ActiveCount < Cars.Num() / 4;
	int32 Budget = bInitial ? Cars.Num() : RespawnsPerTick;
	for (FCar& Car : Cars)
	{
		if (Car.bActive)
		{
			while (Car.S >= Lanes[Car.Lane].Len)
			{
				if (Car.Next == INDEX_NONE)
				{
					Car.bActive = false;
					break;
				}
				Car.S -= Lanes[Car.Lane].Len;
				Car.Prev = Car.Lane;
				Car.Lane = Car.Next;
				Car.Next = RandomNext(Lanes, Car.Lane);
			}
		}
		if (Car.bActive)
		{
			PoseCar(Car);
			const float Dist = static_cast<float>(FVector::Dist2D(Car.Xf.GetLocation(), Focus));
			if (Dist > CarDespawn || (Car.Stuck > 45.0f && Dist > 8000.0f) || Car.Stuck > 90.0f)
			{
				Car.bActive = false;
			}
		}
		if (!Car.bActive)
		{
			Car.Xf.SetScale3D(FVector::ZeroVector);
			Car.bTeleported = true;
			if (Budget > 0)
			{
				--Budget;
				for (int32 Try = 0; Try < (bInitial ? 8 : 2) && !SpawnCar(Car, bInitial); ++Try)
				{
				}
			}
		}

		TArray<FTransform>& Xf = CarXf[Car.Type];
		CarPrevXf[Car.Type][Car.Slot] = Car.bTeleported ? Car.Xf : Xf[Car.Slot];
		Xf[Car.Slot] = Car.Xf;
		Car.bTeleported = false;
	}

	for (int32 I = 0; I < VehicleIsms.Num(); ++I)
	{
		if (CarXf[I].Num() > 0)
		{
			VehicleIsms[I]->BatchUpdateInstancesTransforms(0, CarXf[I], CarPrevXf[I], true, false, true);
		}
	}
}

bool UFpvValdradaTrafficSubsystem::SpawnPed(FPed& Ped, bool bInitial)
{
	const FSpawnSample* Spot = PickSample(WalkGrid, bInitial ? 800.0f : 4000.0f, PedRadius, bInitial);
	if (!Spot)
	{
		return false;
	}
	const FPath& Path = Walks[Spot->Path];
	Ped.Path = Spot->Path;
	Ped.S = FMath::Clamp(Spot->S + FMath::FRandRange(-250.0f, 250.0f), 0.0f, Path.Len);
	Ped.Dir = FMath::RandBool() ? 1.0f : -1.0f;
	Ped.LinkLeft = 0.0f;
	FVector Pos;
	FVector Dir;
	Sample(Path, Ped.S, Pos, Dir);
	Dir *= Ped.Dir;
	Ped.Pos = Pos + FVector(-Dir.Y, Dir.X, 0.0).GetSafeNormal() * Ped.Lateral;
	Ped.Yaw = static_cast<float>(Dir.Rotation().Yaw);
	Ped.bActive = true;
	Ped.bTeleported = true;
	return true;
}

void UFpvValdradaTrafficSubsystem::TickPeds(float Dt)
{
	int32 ActiveCount = 0;
	for (const FPed& Ped : Peds)
	{
		ActiveCount += Ped.bActive ? 1 : 0;
	}
	const bool bInitial = SignalTime < 1.5 || ActiveCount < Peds.Num() / 4;
	int32 Budget = bInitial ? Peds.Num() : RespawnsPerTick * 2;

	for (int32 I = 0; I < PedXf.Num(); ++I)
	{
		PedXf[I].Reset();
		PedPrevXf[I].Reset();
	}

	for (FPed& Ped : Peds)
	{
		if (Ped.bActive && FVector::DistSquared2D(Ped.Pos, Focus) > FMath::Square(PedDespawn))
		{
			Ped.bActive = false;
		}
		if (!Ped.bActive)
		{
			if (Budget <= 0)
			{
				continue;
			}
			--Budget;
			bool bSpawned = false;
			for (int32 Try = 0; Try < (bInitial ? 8 : 2) && !bSpawned; ++Try)
			{
				bSpawned = SpawnPed(Ped, bInitial);
			}
			if (!bSpawned)
			{
				continue;
			}
		}

		const float Step = Ped.Speed * Dt;
		if (Ped.LinkLeft <= 0.0f)
		{
			Ped.S += Ped.Dir * Step;
			const FPath& Path = Walks[Ped.Path];
			if (Ped.S > Path.Len || Ped.S < 0.0f)
			{
				const FVector End = Ped.Dir > 0.0f ? Path.Pts.Last() : Path.Pts[0];
				// Random neighbour with an end within reach; none = turn around.
				int32 Pick = INDEX_NONE;
				bool bFromStart = true;
				int32 Seen = 0;
				for (const int32 N : Path.Next)
				{
					const double D0 = FVector::DistSquared2D(Walks[N].Pts[0], End);
					const double D1 = FVector::DistSquared2D(Walks[N].Pts.Last(), End);
					if (FMath::Min(D0, D1) <= FMath::Square(1500.0) && FMath::RandHelper(++Seen) == 0)
					{
						Pick = N;
						bFromStart = D0 <= D1;
					}
				}
				if (Pick == INDEX_NONE)
				{
					Ped.S = FMath::Clamp(Ped.S, 0.0f, Path.Len);
					Ped.Dir = -Ped.Dir;
					// Keep the same side of the pavement after turning.
					Ped.Lateral = -Ped.Lateral;
				}
				else
				{
					Ped.Path = Pick;
					Ped.S = bFromStart ? 0.0f : Walks[Pick].Len;
					Ped.Dir = bFromStart ? 1.0f : -1.0f;
					Ped.LinkLeft = 1.0f;
				}
			}
		}

		FVector Pos;
		FVector Dir;
		Sample(Walks[Ped.Path], Ped.S, Pos, Dir);
		Dir *= Ped.Dir;
		Pos += FVector(-Dir.Y, Dir.X, 0.0).GetSafeNormal() * Ped.Lateral;
		FVector Heading = Dir;
		if (Ped.LinkLeft > 0.0f)
		{
			// Walk (not snap) across to the start of the next sidewalk.
			const FVector To = Pos - Ped.Pos;
			const double Dist = To.Size();
			if (Dist <= Step)
			{
				Ped.LinkLeft = 0.0f;
				Ped.Pos = Pos;
			}
			else
			{
				Ped.Pos += To * (Step / Dist);
				Heading = To;
			}
		}
		else
		{
			Ped.Pos = Pos;
		}

		Ped.Yaw = FMath::FixedTurn(Ped.Yaw, static_cast<float>(Heading.Rotation().Yaw), 270.0f * Dt);
		Ped.Phase = FMath::Frac(Ped.Phase + Step / StrideCm);
		const int32 Frame = FMath::Min(static_cast<int32>(Ped.Phase * PedFrames), PedFrames - 1);

		const FTransform Xf(FQuat(FVector::UpVector, FMath::DegreesToRadians(Ped.Yaw)) * PedYawFix,
			Ped.Pos + FVector(0.0f, 0.0f, PedZ[Ped.Body]), FVector(PedScale[Ped.Body]));
		const int32 Bucket = Ped.Body * PedFrames + Frame;
		PedXf[Bucket].Add(Xf);
		PedPrevXf[Bucket].Add(Ped.bTeleported ? Xf : Ped.Xf);
		Ped.Xf = Xf;
		Ped.bTeleported = false;
	}

	// Exact instance count per (body, frame): grow / shrink at the tail, then one batch write.
	for (int32 I = 0; I < PedIsms.Num(); ++I)
	{
		UInstancedStaticMeshComponent* Ism = PedIsms[I];
		const int32 Want = PedXf[I].Num();
		while (Ism->GetInstanceCount() < Want)
		{
			Ism->AddInstance(PedXf[I][Ism->GetInstanceCount()], true);
		}
		while (Ism->GetInstanceCount() > Want)
		{
			Ism->RemoveInstance(Ism->GetInstanceCount() - 1);
		}
		if (Want > 0)
		{
			Ism->BatchUpdateInstancesTransforms(0, PedXf[I], PedPrevXf[I], true, false, true);
		}
	}
}

void UFpvValdradaTrafficSubsystem::SetProxiesEnabled(int32 From, bool bEnabled)
{
	for (int32 I = From; I < Proxies.Num(); ++I)
	{
		if (ProxyOn[I] != bEnabled)
		{
			ProxyOn[I] = bEnabled;
			Proxies[I]->SetCollisionEnabled(bEnabled ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
		}
	}
}

void UFpvValdradaTrafficSubsystem::UpdateProxies()
{
	Near.Reset();
	for (int32 I = 0; I < Cars.Num(); ++I)
	{
		const float D = static_cast<float>(FVector::DistSquared(Cars[I].Xf.GetLocation(), Focus));
		if (Cars[I].bActive && D < FMath::Square(ProxyRange))
		{
			Near.Emplace(D, I);
		}
	}
	Near.Sort([](const TPair<float, int32>& L, const TPair<float, int32>& R) { return L.Key < R.Key; });
	const int32 Count = FMath::Min(Near.Num(), Proxies.Num());
	for (int32 P = 0; P < Count; ++P)
	{
		const FCar& Car = Cars[Near[P].Value];
		const FVehicleType& Type = Types[Car.Type];
		UBoxComponent* Box = Proxies[P];
		if (ProxyType[P] != Car.Type)
		{
			ProxyType[P] = Car.Type;
			Box->SetBoxExtent(Type.HalfSize);
		}
		// Box axes are vehicle axes (x forward), centred half a height above the road.
		const FQuat MeshRot = Car.Xf.GetRotation();
		const FQuat Heading = MeshRot * VehicleYawFix.Inverse();
		const FVector Road = Car.Xf.GetLocation() - MeshRot.RotateVector(Type.PivotFix);
		Box->SetWorldLocationAndRotation(Road + Heading.GetUpVector() * Type.HalfSize.Z, Heading, false, nullptr, ETeleportType::TeleportPhysics);
		if (!ProxyOn[P])
		{
			ProxyOn[P] = true;
			Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		}
	}
	SetProxiesEnabled(Count, false);
}

void UFpvValdradaTrafficSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!bActive || !Host || !World || DeltaTime <= 0.0f)
	{
		return;
	}

	const UGameInstance* Game = World->GetGameInstance();
	const UFpvSessionSubsystem* Session = Game ? Game->GetSubsystem<UFpvSessionSubsystem>() : nullptr;
	const bool bWar = Session && Session->bWarMode;
	const bool bHide = bWar && !bAllowInWar;
	if (bHide != bHidden)
	{
		bHidden = bHide;
		Host->SetActorHiddenInGame(bHide);
	}
	if (bHide)
	{
		SetProxiesEnabled(0, false);
		return;
	}

	if (const APlayerController* PC = World->GetFirstPlayerController())
	{
		FRotator View;
		PC->GetPlayerViewPoint(Focus, View);
		FocusDir = View.Vector().GetSafeNormal2D();
	}

	const double Start = FPlatformTime::Seconds();
	const float Dt = FMath::Min(DeltaTime, 0.1f);
	SignalTime += Dt;
	if (Cars.Num() > 0)
	{
		TickCars(Dt);
	}
	if (Peds.Num() > 0)
	{
		TickPeds(Dt);
	}
	// War Mode traces WorldStatic for ground and spawn checks: never put boxes in its way.
	if (bWar)
	{
		SetProxiesEnabled(0, false);
	}
	else
	{
		UpdateProxies();
	}

	TickSeconds += FPlatformTime::Seconds() - Start;
	if (++TickCount == 600)
	{
		int32 NumCars = 0;
		int32 NumPeds = 0;
		for (const FCar& Car : Cars)
		{
			NumCars += Car.bActive ? 1 : 0;
		}
		for (const FPed& Ped : Peds)
		{
			NumPeds += Ped.bActive ? 1 : 0;
		}
		UE_LOG(LogFpvTraffic, Log, TEXT("%d cars, %d peds live, %.2f ms game thread avg"), NumCars, NumPeds, TickSeconds * 1000.0 / TickCount);
		TickCount = 0;
		TickSeconds = 0.0;
	}
}
