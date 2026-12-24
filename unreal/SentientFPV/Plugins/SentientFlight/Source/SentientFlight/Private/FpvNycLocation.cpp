#include "FpvNycLocation.h"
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
			FSegment S;
			S.Name = FCString::Atoi(*P[0]);
			S.A = FVector2D(FCString::Atod(*P[1]), FCString::Atod(*P[2]));
			S.B = FVector2D(FCString::Atod(*P[3]), FCString::Atod(*P[4]));
			const FVector2D Up(FMath::Sin(FMath::DegreesToRadians(GridAngle)), -FMath::Cos(FMath::DegreesToRadians(GridAngle)));
			S.bAvenue = FMath::Abs(FVector2D::DotProduct((S.B - S.A).GetSafeNormal(), Up)) > 0.7;
			const int32 Id = Segments.Add(S);
			const int32 X0 = FMath::FloorToInt32(FMath::Min(S.A.X, S.B.X) / CellCm), X1 = FMath::FloorToInt32(FMath::Max(S.A.X, S.B.X) / CellCm);
			const int32 Y0 = FMath::FloorToInt32(FMath::Min(S.A.Y, S.B.Y) / CellCm), Y1 = FMath::FloorToInt32(FMath::Max(S.A.Y, S.B.Y) / CellCm);
			for (int32 X = X0; X <= X1; ++X)
			{
				for (int32 Y = Y0; Y <= Y1; ++Y)
				{
					Grid.FindOrAdd(FIntPoint(X, Y)).Add(Id);
				}
			}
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
	return IsLoaded();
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
	return INDEX_NONE;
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
