#include "FpvNycLocation.h"
#include "FpvValdradaStreamer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	constexpr float CellCm = 10000.0f;    // 100 m
	constexpr int32 SearchCells = 3;      // streets further than ~300 m are not "where you are"
	constexpr float MaxRangeCm = 30000.0f;
	constexpr float SwitchMarginCm = 800.0f;
	constexpr float CrossMarginCm = 1500.0f;
	constexpr float CornerEnterCm = 2200.0f;
	constexpr float CornerExitCm = 3200.0f;
	constexpr float HoldSeconds = 0.3f;
	constexpr float TeleportCm = 6000.0f; // respawn / reset: take the new readout at once

	float SegmentDistance(const FVector2D& P, const FVector2D& A, const FVector2D& B)
	{
		const FVector2D D = B - A;
		const double Len2 = D.SizeSquared();
		const double T = Len2 > 1.0 ? FMath::Clamp(FVector2D::DotProduct(P - A, D) / Len2, 0.0, 1.0) : 0.0;
		return static_cast<float>((P - (A + D * T)).Size());
	}
}

bool FFpvNycLocation::Load(const FString& MapName)
{
	*this = FFpvNycLocation();
	const FString File = FPaths::ProjectContentDir() / TEXT("WarData") / FString::Printf(TEXT("ValdradaStreets_%s.txt"), *MapName);
	TArray<FString> Lines;
	if (!FPaths::FileExists(File) || !FFileHelper::LoadFileToStringArray(Lines, *File))
	{
		return false;
	}
	// ANGLE deg | NAME text | SEG name x0 y0 x1 y1 (cm) | ZONE u0 u1 v0 v1 (m) Borough|Neighbourhood
	for (const FString& Line : Lines)
	{
		FString Kind, Rest;
		if (!Line.Split(TEXT(" "), &Kind, &Rest))
		{
			continue;
		}
		if (Kind == TEXT("ANGLE"))
		{
			GridAngle = FCString::Atof(*Rest);
		}
		else if (Kind == TEXT("NAME"))
		{
			Names.Add(Rest);
		}
		else if (Kind == TEXT("SEG"))
		{
			TArray<FString> P;
			Rest.ParseIntoArrayWS(P);
			if (P.Num() < 5 || !Names.IsValidIndex(FCString::Atoi(*P[0])))
			{
				continue;
			}
			AddSegment(FCString::Atoi(*P[0]), FVector2D(FCString::Atod(*P[1]), FCString::Atod(*P[2])), FVector2D(FCString::Atod(*P[3]), FCString::Atod(*P[4])));
		}
		else if (Kind == TEXT("ZONE"))
		{
			FString Nums, Label;
			TArray<FString> P;
			if (Rest.Split(TEXT("|"), &Nums, &Label))
			{
				Nums.ParseIntoArrayWS(P);
			}
			if (P.Num() < 5)
			{
				continue;
			}
			FZone Z;
			Z.U0 = FCString::Atof(*P[0]);
			Z.U1 = FCString::Atof(*P[1]);
			Z.V0 = FCString::Atof(*P[2]);
			Z.V1 = FCString::Atof(*P[3]);
			Z.Borough = P[4];
			Z.Name = Label;
			Zones.Add(MoveTemp(Z));
		}
	}
	for (int32 i = 0; i < Names.Num(); ++i)
	{
		NameIds.Add(Names[i], i);
	}
	if (IsLoaded())
	{
		AddPlaces();
	}
	return IsLoaded();
}

void FFpvNycLocation::AddSegment(int32 Name, const FVector2D& A, const FVector2D& B)
{
	FSegment S;
	S.Name = Name;
	S.A = A;
	S.B = B;
	const FVector2D Up(FMath::Sin(FMath::DegreesToRadians(GridAngle)), -FMath::Cos(FMath::DegreesToRadians(GridAngle)));
	S.bAvenue = FMath::Abs(FVector2D::DotProduct((S.B - S.A).GetSafeNormal(), Up)) > 0.7;
	const int32 Id = Segments.Add(S);
	const int32 X0 = FMath::FloorToInt32(FMath::Min(A.X, B.X) / CellCm), X1 = FMath::FloorToInt32(FMath::Max(A.X, B.X) / CellCm);
	const int32 Y0 = FMath::FloorToInt32(FMath::Min(A.Y, B.Y) / CellCm), Y1 = FMath::FloorToInt32(FMath::Max(A.Y, B.Y) / CellCm);
	for (int32 X = X0; X <= X1; ++X)
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			Grid.FindOrAdd(FIntPoint(X, Y)).Add(Id);
		}
	}
}

void FFpvNycLocation::AddStreets(const TArray<FpvVd::FStreet>& Streets)
{
	for (; StreamedCursor < Streets.Num(); ++StreamedCursor)
	{
		const FpvVd::FStreet& S = Streets[StreamedCursor];
		int32* Id = NameIds.Find(S.Name);
		AddSegment(Id ? *Id : NameIds.Add(S.Name, Names.Add(S.Name)), S.A, S.B);
	}
}

void FFpvNycLocation::AddPlaces()
{
	// latitude, longitude, borough|neighbourhood
	struct FRow { double Lat, Lon; const TCHAR* Borough; const TCHAR* Name; };
	static const FRow Rows[] = {
		{ 40.7075, -74.0090, TEXT("Manhattan"), TEXT("Financial District") },
		{ 40.7115, -74.0160, TEXT("Manhattan"), TEXT("Battery Park City") },
		{ 40.7185, -74.0085, TEXT("Manhattan"), TEXT("Tribeca") },
		{ 40.7158, -73.9970, TEXT("Manhattan"), TEXT("Chinatown") },
		{ 40.7233, -74.0020, TEXT("Manhattan"), TEXT("SoHo") },
		{ 40.7150, -73.9840, TEXT("Manhattan"), TEXT("Lower East Side") },
		{ 40.7335, -74.0000, TEXT("Manhattan"), TEXT("Greenwich Village") },
		{ 40.7265, -73.9815, TEXT("Manhattan"), TEXT("East Village") },
		{ 40.7465, -74.0010, TEXT("Manhattan"), TEXT("Chelsea") },
		{ 40.7401, -73.9900, TEXT("Manhattan"), TEXT("Flatiron") },
		{ 40.7640, -73.9920, TEXT("Manhattan"), TEXT("Hell's Kitchen") },
		{ 40.7478, -73.9757, TEXT("Manhattan"), TEXT("Murray Hill") },
		{ 40.7549, -73.9840, TEXT("Manhattan"), TEXT("Midtown") },
		{ 40.7870, -73.9754, TEXT("Manhattan"), TEXT("Upper West Side") },
		{ 40.7740, -73.9710, TEXT("Manhattan"), TEXT("Central Park") },
		{ 40.7940, -73.9560, TEXT("Manhattan"), TEXT("Central Park") },
		{ 40.7736, -73.9566, TEXT("Manhattan"), TEXT("Upper East Side") },
		{ 40.8090, -73.9620, TEXT("Manhattan"), TEXT("Morningside Heights") },
		{ 40.8116, -73.9465, TEXT("Manhattan"), TEXT("Harlem") },
		{ 40.7957, -73.9389, TEXT("Manhattan"), TEXT("East Harlem") },
		{ 40.8417, -73.9394, TEXT("Manhattan"), TEXT("Washington Heights") },
		{ 40.8677, -73.9212, TEXT("Manhattan"), TEXT("Inwood") },
		{ 40.7615, -73.9505, TEXT("Manhattan"), TEXT("Roosevelt Island") },
		{ 40.6895, -74.0168, TEXT("Manhattan"), TEXT("Governors Island") },
		{ 40.7033, -73.9890, TEXT("Brooklyn"), TEXT("DUMBO") },
		{ 40.6960, -73.9950, TEXT("Brooklyn"), TEXT("Brooklyn Heights") },
		{ 40.6930, -73.9870, TEXT("Brooklyn"), TEXT("Downtown Brooklyn") },
		{ 40.7140, -73.9570, TEXT("Brooklyn"), TEXT("Williamsburg") },
		{ 40.7300, -73.9540, TEXT("Brooklyn"), TEXT("Greenpoint") },
		{ 40.6950, -73.9210, TEXT("Brooklyn"), TEXT("Bushwick") },
		{ 40.6870, -73.9420, TEXT("Brooklyn"), TEXT("Bedford-Stuyvesant") },
		{ 40.6900, -73.9740, TEXT("Brooklyn"), TEXT("Fort Greene") },
		{ 40.6720, -73.9780, TEXT("Brooklyn"), TEXT("Park Slope") },
		{ 40.6750, -74.0100, TEXT("Brooklyn"), TEXT("Red Hook") },
		{ 40.6690, -73.9420, TEXT("Brooklyn"), TEXT("Crown Heights") },
		{ 40.6602, -73.9690, TEXT("Brooklyn"), TEXT("Prospect Park") },
		{ 40.6460, -74.0080, TEXT("Brooklyn"), TEXT("Sunset Park") },
		{ 40.6410, -73.9590, TEXT("Brooklyn"), TEXT("Flatbush") },
		{ 40.6260, -74.0300, TEXT("Brooklyn"), TEXT("Bay Ridge") },
		{ 40.6040, -73.9940, TEXT("Brooklyn"), TEXT("Bensonhurst") },
		{ 40.5750, -73.9850, TEXT("Brooklyn"), TEXT("Coney Island") },
		{ 40.5910, -73.9440, TEXT("Brooklyn"), TEXT("Sheepshead Bay") },
		{ 40.6400, -73.9000, TEXT("Brooklyn"), TEXT("Canarsie") },
		{ 40.6660, -73.8820, TEXT("Brooklyn"), TEXT("East New York") },
		{ 40.7447, -73.9485, TEXT("Queens"), TEXT("Long Island City") },
		{ 40.7720, -73.9300, TEXT("Queens"), TEXT("Astoria") },
		{ 40.7430, -73.9200, TEXT("Queens"), TEXT("Sunnyside") },
		{ 40.7550, -73.8850, TEXT("Queens"), TEXT("Jackson Heights") },
		{ 40.7040, -73.9050, TEXT("Queens"), TEXT("Ridgewood") },
		{ 40.7180, -73.8450, TEXT("Queens"), TEXT("Forest Hills") },
		{ 40.7650, -73.8300, TEXT("Queens"), TEXT("Flushing") },
		{ 40.7470, -73.8620, TEXT("Queens"), TEXT("Corona") },
		{ 40.7750, -73.8720, TEXT("Queens"), TEXT("LaGuardia Airport") },
		{ 40.7630, -73.7710, TEXT("Queens"), TEXT("Bayside") },
		{ 40.7020, -73.7900, TEXT("Queens"), TEXT("Jamaica") },
		{ 40.6450, -73.7850, TEXT("Queens"), TEXT("JFK Airport") },
		{ 40.5860, -73.8150, TEXT("Queens"), TEXT("The Rockaways") },
		{ 40.6570, -73.8430, TEXT("Queens"), TEXT("Howard Beach") },
		{ 40.7170, -73.7420, TEXT("Queens"), TEXT("Queens Village") },
		{ 40.8090, -73.9230, TEXT("The Bronx"), TEXT("Mott Haven") },
		{ 40.8100, -73.8840, TEXT("The Bronx"), TEXT("Hunts Point") },
		{ 40.8270, -73.9240, TEXT("The Bronx"), TEXT("Concourse") },
		{ 40.8610, -73.8980, TEXT("The Bronx"), TEXT("Fordham") },
		{ 40.8900, -73.9120, TEXT("The Bronx"), TEXT("Riverdale") },
		{ 40.8560, -73.8770, TEXT("The Bronx"), TEXT("Bronx Park") },
		{ 40.8500, -73.8330, TEXT("The Bronx"), TEXT("Pelham Bay") },
		{ 40.8740, -73.8290, TEXT("The Bronx"), TEXT("Co-op City") },
		{ 40.8220, -73.8200, TEXT("The Bronx"), TEXT("Throgs Neck") },
		{ 40.8940, -73.8550, TEXT("The Bronx"), TEXT("Wakefield") },
		{ 40.8250, -73.8650, TEXT("The Bronx"), TEXT("Soundview") },
		{ 40.6437, -74.0760, TEXT("Staten Island"), TEXT("St. George") },
		{ 40.6340, -74.1360, TEXT("Staten Island"), TEXT("Port Richmond") },
		{ 40.6010, -74.1070, TEXT("Staten Island"), TEXT("Todt Hill") },
		{ 40.5840, -74.0760, TEXT("Staten Island"), TEXT("South Beach") },
		{ 40.5860, -74.1570, TEXT("Staten Island"), TEXT("New Springville") },
		{ 40.5540, -74.1510, TEXT("Staten Island"), TEXT("Great Kills") },
		{ 40.5120, -74.2470, TEXT("Staten Island"), TEXT("Tottenville") },
	};
	const double MLon = 111320.0 * FMath::Cos(FMath::DegreesToRadians(40.7831));
	for (const FRow& R : Rows)
	{
		FZone Z;
		Z.U0 = Z.U1 = Z.V0 = Z.V1 = 0.0f;   // never matched as a box
		Z.Borough = R.Borough;
		Z.Name = R.Name;
		FPlace P;
		P.Zone = Zones.Add(Z);
		// same map frame as the city: metres east / south of Park Ave and E 53rd St, in cm
		P.Pos = FVector2D((R.Lon + 73.9712) * MLon - (-73.9722 + 73.9712) * MLon, -(R.Lat - 40.7831) * 111132.0 - (-(40.7590 - 40.7831) * 111132.0)) * 100.0;
		Places.Add(P);
	}
}

// Nearest segment, optionally skipping one street name and keeping only roads that cross CrossDir.
FFpvNycLocation::FNearest FFpvNycLocation::Nearest(const FVector2D& P, int32 NotName, const FVector2D* CrossDir) const
{
	FNearest Best;
	const int32 Cx = FMath::FloorToInt32(P.X / CellCm), Cy = FMath::FloorToInt32(P.Y / CellCm);
	for (int32 X = Cx - SearchCells; X <= Cx + SearchCells; ++X)
	{
		for (int32 Y = Cy - SearchCells; Y <= Cy + SearchCells; ++Y)
		{
			const TArray<int32>* Cell = Grid.Find(FIntPoint(X, Y));
			if (!Cell)
			{
				continue;
			}
			for (const int32 Id : *Cell)
			{
				const FSegment& S = Segments[Id];
				if (S.Name == NotName || (CrossDir && FMath::Abs(FVector2D::DotProduct((S.B - S.A).GetSafeNormal(), *CrossDir)) > 0.7))
				{
					continue;
				}
				const float D = SegmentDistance(P, S.A, S.B);
				if (D < Best.Dist && D < MaxRangeCm)
				{
					Best.Dist = D;
					Best.Segment = Id;
				}
			}
		}
	}
	return Best;
}

float FFpvNycLocation::DistanceToName(const FVector2D& P, int32 Name, const FVector2D* CrossDir, int32& OutSegment) const
{
	float Best = TNumericLimits<float>::Max();
	OutSegment = INDEX_NONE;
	const int32 Cx = FMath::FloorToInt32(P.X / CellCm), Cy = FMath::FloorToInt32(P.Y / CellCm);
	for (int32 X = Cx - SearchCells; X <= Cx + SearchCells; ++X)
	{
		for (int32 Y = Cy - SearchCells; Y <= Cy + SearchCells; ++Y)
		{
			const TArray<int32>* Cell = Grid.Find(FIntPoint(X, Y));
			if (!Cell)
			{
				continue;
			}
			for (const int32 Id : *Cell)
			{
				const FSegment& S = Segments[Id];
				if (S.Name != Name || (CrossDir && FMath::Abs(FVector2D::DotProduct((S.B - S.A).GetSafeNormal(), *CrossDir)) > 0.7))
				{
					continue;
				}
				const float D = SegmentDistance(P, S.A, S.B);
				if (D < Best && D < MaxRangeCm)
				{
					Best = D;
					OutSegment = Id;
				}
			}
		}
	}
	return Best;
}

int32 FFpvNycLocation::ZoneAt(const FVector2D& P) const
{
	const float A = FMath::DegreesToRadians(GridAngle);
	const float U = static_cast<float>(P.X * FMath::Sin(A) - P.Y * FMath::Cos(A)) / 100.0f;
	const float V = static_cast<float>(P.X * FMath::Cos(A) + P.Y * FMath::Sin(A)) / 100.0f;
	for (int32 i = 0; i < Zones.Num(); ++i)
	{
		const FZone& Z = Zones[i];
		if (U >= Z.U0 && U < Z.U1 && V >= Z.V0 && V < Z.V1)
		{
			return i; // first match wins
		}
	}
	int32 Best = INDEX_NONE;
	double BestDist = FMath::Square(350000.0);
	for (const FPlace& Place : Places)
	{
		const double D = FVector2D::DistSquared(P, Place.Pos);
		if (D < BestDist)
		{
			BestDist = D;
			Best = Place.Zone;
		}
	}
	return Best;
}

void FFpvNycLocation::Update(const FVector2D& Pos, float Yaw, float DeltaSeconds)
{
	if (!IsLoaded())
	{
		return;
	}
	const bool bSnap = !bHasFix || FVector2D::Distance(Pos, LastPos) > TeleportCm;
	LastPos = Pos;
	bHasFix = true;

	// The street we are on: the current one keeps a margin so parallel candidates do not trade places.
	FNearest On = Nearest(Pos, INDEX_NONE, nullptr);
	if (!bSnap && Street != INDEX_NONE && On.Segment != INDEX_NONE && Segments[On.Segment].Name != Street)
	{
		int32 Held = INDEX_NONE;
		const float D = DistanceToName(Pos, Street, nullptr, Held);
		if (Held != INDEX_NONE && D <= On.Dist + SwitchMarginCm)
		{
			On.Segment = Held;
			On.Dist = D;
		}
	}
	int32 NewStreet = INDEX_NONE, NewCross = INDEX_NONE;
	bool bNewCorner = false, bNewAvenue = false;
	if (On.Segment != INDEX_NONE)
	{
		const FSegment& S = Segments[On.Segment];
		NewStreet = S.Name;
		bNewAvenue = S.bAvenue;
		const FVector2D Dir = (S.B - S.A).GetSafeNormal();
		FNearest X = Nearest(Pos, NewStreet, &Dir);
		if (!bSnap && Cross != INDEX_NONE && Cross != NewStreet && X.Segment != INDEX_NONE && Segments[X.Segment].Name != Cross)
		{
			int32 Held = INDEX_NONE;
			const float D = DistanceToName(Pos, Cross, &Dir, Held);
			if (Held != INDEX_NONE && D <= X.Dist + CrossMarginCm)
			{
				X.Segment = Held;
				X.Dist = D;
			}
		}
		if (X.Segment != INDEX_NONE)
		{
			NewCross = Segments[X.Segment].Name;
			const bool bWasCorner = !bSnap && bCorner && ((NewStreet == Street && NewCross == Cross) || (NewStreet == Cross && NewCross == Street));
			bNewCorner = FMath::Max(On.Dist, X.Dist) <= (bWasCorner ? CornerExitCm : CornerEnterCm);
			// At a corner the avenue leads, whichever of the two is a metre closer.
			if (bNewCorner && !bNewAvenue && Segments[X.Segment].bAvenue)
			{
				Swap(NewStreet, NewCross);
				bNewAvenue = true;
			}
		}
	}

	bool bDirty = false;
	if (NewStreet == Street && NewCross == Cross && bNewCorner == bCorner)
	{
		PendingTime = 0.0f;
	}
	else
	{
		if (NewStreet != PendingStreet || NewCross != PendingCross || bNewCorner != bPendingCorner)
		{
			PendingStreet = NewStreet;
			PendingCross = NewCross;
			bPendingCorner = bNewCorner;
			PendingTime = 0.0f;
		}
		PendingTime += DeltaSeconds;
		if (bSnap || PendingTime >= HoldSeconds)
		{
			Street = NewStreet;
			Cross = NewCross;
			bCorner = bNewCorner;
			bStreetIsAvenue = bNewAvenue;
			PendingTime = 0.0f;
			bDirty = true;
		}
	}

	const int32 NewZone = ZoneAt(Pos);
	// Compass bearing: map +X is east and -Y north, so bearing = yaw + 90. 16 points.
	const int32 NewHeading = FMath::RoundToInt32(FRotator::ClampAxis(Yaw + 90.0f) / 22.5f) % 16;
	if (NewZone != Zone || NewHeading != Heading || bDirty || bSnap)
	{
		Zone = NewZone;
		Heading = NewHeading;
		static const TCHAR* Points[16] = { TEXT("N"), TEXT("NNE"), TEXT("NE"), TEXT("ENE"), TEXT("E"), TEXT("ESE"), TEXT("SE"), TEXT("SSE"),
			TEXT("S"), TEXT("SSW"), TEXT("SW"), TEXT("WSW"), TEXT("W"), TEXT("WNW"), TEXT("NW"), TEXT("NNW") };
		const FString Area = Zones.IsValidIndex(Zone)
			? FString::Printf(TEXT("%s  \u00B7  %s"), *Zones[Zone].Name, *Zones[Zone].Borough)
			: FString(TEXT("New York"));
		AreaText = FText::FromString(FString::Printf(TEXT("%s  \u00B7  %s"), *Area, Points[Heading]));
	}
	if (bDirty || bSnap)
	{
		FString Line;
		if (!Names.IsValidIndex(Street))
		{
			Line = Zones.IsValidIndex(Zone) ? Zones[Zone].Name.ToUpper() : FString(TEXT("NEW YORK"));
		}
		else if (!Names.IsValidIndex(Cross))
		{
			Line = Names[Street];
		}
		else if (bCorner)
		{
			Line = FString::Printf(TEXT("%s & %s"), *Names[Street], *Names[Cross]);
		}
		else
		{
			Line = FString::Printf(TEXT("%s  \u00B7  NEAR %s"), *Names[Street], *Names[Cross]);
		}
		StreetText = FText::FromString(Line);
	}
}
