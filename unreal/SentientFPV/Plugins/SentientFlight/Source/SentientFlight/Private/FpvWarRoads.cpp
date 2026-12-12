#include "FpvWarRoads.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	float SegDist2D(const FVector& P, const FVector& A, const FVector& B, float& OutT)
	{
		const float Dx = static_cast<float>(B.X - A.X);
		const float Dy = static_cast<float>(B.Y - A.Y);
		const float L2 = Dx * Dx + Dy * Dy;
		float T = 0.0f;
		if (L2 > 1.0f)
		{
			T = FMath::Clamp((static_cast<float>(P.X - A.X) * Dx + static_cast<float>(P.Y - A.Y) * Dy) / L2, 0.0f, 1.0f);
		}
		OutT = T;
		const float Px = static_cast<float>(A.X) + Dx * T - static_cast<float>(P.X);
		const float Py = static_cast<float>(A.Y) + Dy * T - static_cast<float>(P.Y);
		return FMath::Sqrt(Px * Px + Py * Py);
	}

	/** Next integer token in a text buffer (skips anything else, including words). */
	bool NextInt(const TCHAR*& Ptr, int64& Out)
	{
		while (*Ptr && !(FChar::IsDigit(*Ptr) || (*Ptr == '-' && FChar::IsDigit(Ptr[1]))))
		{
			++Ptr;
		}
		if (!*Ptr)
		{
			return false;
		}
		bool bNeg = false;
		if (*Ptr == '-')
		{
			bNeg = true;
			++Ptr;
		}
		int64 V = 0;
		while (FChar::IsDigit(*Ptr))
		{
			V = V * 10 + (*Ptr - '0');
			++Ptr;
		}
		Out = bNeg ? -V : V;
		return true;
	}
}

void FFpvRoadGraph::Reset()
{
	Nodes.Reset();
	Edges.Reset();
	NodeEdges.Reset();
	Grid.Reset();
	GX = GY = 0;
	bLeftHand = false;
	SourceFile.Reset();
}

bool FFpvRoadGraph::Load(const FString& MapName)
{
	Reset();
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("WarData"), FString::Printf(TEXT("Roads_%s.txt"), *MapName));
	FString Text;
	if (!FPaths::FileExists(Path) || !FFileHelper::LoadFileToString(Text, *Path))
	{
		return false;
	}
	SourceFile = Path;
	bLeftHand = Text.Contains(TEXT("drive left"));
	const int32 NPos = Text.Find(TEXT("\nN "));
	if (NPos == INDEX_NONE)
	{
		return false;
	}
	const TCHAR* Ptr = *Text + NPos + 3;
	int64 Count = 0;
	if (!NextInt(Ptr, Count) || Count <= 0 || Count > 2000000)
	{
		return false;
	}
	Nodes.SetNumUninitialized(static_cast<int32>(Count));
	for (int32 i = 0; i < Count; ++i)
	{
		int64 X, Y, Z;
		if (!NextInt(Ptr, X) || !NextInt(Ptr, Y) || !NextInt(Ptr, Z))
		{
			Reset();
			return false;
		}
		Nodes[i] = FVector(static_cast<double>(X), static_cast<double>(Y), static_cast<double>(Z));
	}
	while (*Ptr && *Ptr != 'E')
	{
		++Ptr;
	}
	if (!NextInt(Ptr, Count) || Count <= 0 || Count > 4000000)
	{
		Reset();
		return false;
	}
	Edges.Reserve(static_cast<int32>(Count));
	NodeEdges.SetNum(Nodes.Num());
	for (int32 i = 0; i < Count; ++i)
	{
		int64 A, B, W, O;
		if (!NextInt(Ptr, A) || !NextInt(Ptr, B) || !NextInt(Ptr, W) || !NextInt(Ptr, O))
		{
			Reset();
			return false;
		}
		if (A < 0 || B < 0 || A >= Nodes.Num() || B >= Nodes.Num() || A == B)
		{
			continue;
		}
		FEdge E;
		E.A = static_cast<int32>(A);
		E.B = static_cast<int32>(B);
		E.HalfWidth = FMath::Max(150.0f, static_cast<float>(W));
		E.bOneWay = O != 0;
		E.Length = static_cast<float>(FVector::Dist2D(Nodes[E.A], Nodes[E.B]));
		const int32 Idx = Edges.Add(E);
		NodeEdges[E.A].Add(Idx);
		NodeEdges[E.B].Add(Idx);
	}
	BuildGrid();
	return Edges.Num() > 0;
}

float FFpvRoadGraph::LaneOffset(int32 Edge) const
{
	const FEdge& E = Edges[Edge];
	if (E.bOneWay)
	{
		// One-way: keep to the middle of the travel lanes (a little toward the kerb on wide roads).
		return FMath::Min(E.HalfWidth * 0.25f, 150.0f);
	}
	return FMath::Clamp(E.HalfWidth * 0.5f, 110.0f, 360.0f);
}

template <typename F>
void FFpvRoadGraph::ForCells(float MinX, float MinY, float MaxX, float MaxY, F&& Fn) const
{
	if (GX <= 0)
	{
		return;
	}
	const int32 X0 = FMath::Clamp(FMath::FloorToInt32((MinX - OriginX) / Cell), 0, GX - 1);
	const int32 X1 = FMath::Clamp(FMath::FloorToInt32((MaxX - OriginX) / Cell), 0, GX - 1);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt32((MinY - OriginY) / Cell), 0, GY - 1);
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt32((MaxY - OriginY) / Cell), 0, GY - 1);
	for (int32 y = Y0; y <= Y1; ++y)
	{
		for (int32 x = X0; x <= X1; ++x)
		{
			Fn(Grid[y * GX + x]);
		}
	}
}

void FFpvRoadGraph::BuildGrid()
{
	float MinX = 1e30f, MinY = 1e30f, MaxX = -1e30f, MaxY = -1e30f;
	for (const FVector& N : Nodes)
	{
		MinX = FMath::Min(MinX, static_cast<float>(N.X));
		MinY = FMath::Min(MinY, static_cast<float>(N.Y));
		MaxX = FMath::Max(MaxX, static_cast<float>(N.X));
		MaxY = FMath::Max(MaxY, static_cast<float>(N.Y));
	}
	OriginX = MinX - 2000.0f;
	OriginY = MinY - 2000.0f;
	GX = FMath::Clamp(FMath::CeilToInt32((MaxX - OriginX + 2000.0f) / Cell), 1, 1024);
	GY = FMath::Clamp(FMath::CeilToInt32((MaxY - OriginY + 2000.0f) / Cell), 1, 1024);
	Cell = FMath::Max(Cell, FMath::Max((MaxX - OriginX + 2000.0f) / GX, (MaxY - OriginY + 2000.0f) / GY));
	Grid.SetNum(GX * GY);
	for (int32 i = 0; i < Edges.Num(); ++i)
	{
		const FEdge& E = Edges[i];
		const FVector& A = Nodes[E.A];
		const FVector& B = Nodes[E.B];
		const float Pad = E.HalfWidth + 100.0f;
		const int32 X0 = FMath::Clamp(FMath::FloorToInt32((static_cast<float>(FMath::Min(A.X, B.X)) - Pad - OriginX) / Cell), 0, GX - 1);
		const int32 X1 = FMath::Clamp(FMath::FloorToInt32((static_cast<float>(FMath::Max(A.X, B.X)) + Pad - OriginX) / Cell), 0, GX - 1);
		const int32 Y0 = FMath::Clamp(FMath::FloorToInt32((static_cast<float>(FMath::Min(A.Y, B.Y)) - Pad - OriginY) / Cell), 0, GY - 1);
		const int32 Y1 = FMath::Clamp(FMath::FloorToInt32((static_cast<float>(FMath::Max(A.Y, B.Y)) + Pad - OriginY) / Cell), 0, GY - 1);
		for (int32 y = Y0; y <= Y1; ++y)
		{
			for (int32 x = X0; x <= X1; ++x)
			{
				Grid[y * GX + x].Add(i);
			}
		}
	}
}

int32 FFpvRoadGraph::Nearest(const FVector& P, float MaxDist, float& OutDist, float& OutT) const
{
	int32 Best = -1;
	OutDist = MaxDist;
	OutT = 0.0f;
	const float Px = static_cast<float>(P.X), Py = static_cast<float>(P.Y);
	ForCells(Px - MaxDist, Py - MaxDist, Px + MaxDist, Py + MaxDist, [&](const TArray<int32>& Bucket)
	{
		for (int32 i : Bucket)
		{
			float T;
			const float D = SegDist2D(P, Nodes[Edges[i].A], Nodes[Edges[i].B], T);
			if (D < OutDist)
			{
				OutDist = D;
				OutT = T;
				Best = i;
			}
		}
	});
	return Best;
}

bool FFpvRoadGraph::OnRoad(const FVector& P, float Margin, float* OutExcess) const
{
	float Excess = 1e9f;
	const float Px = static_cast<float>(P.X), Py = static_cast<float>(P.Y);
	ForCells(Px, Py, Px, Py, [&](const TArray<int32>& Bucket)
	{
		for (int32 i : Bucket)
		{
			float T;
			const float D = SegDist2D(P, Nodes[Edges[i].A], Nodes[Edges[i].B], T);
			Excess = FMath::Min(Excess, D - Edges[i].HalfWidth);
		}
	});
	if (OutExcess)
	{
		*OutExcess = Excess;
	}
	return Excess <= Margin;
}

void FFpvRoadGraph::EdgesInRing(const FVector& Center, float MinR, float MaxR, TArray<int32>& Out, int32 Max) const
{
	Out.Reset();
	const float Cx = static_cast<float>(Center.X), Cy = static_cast<float>(Center.Y);
	TSet<int32> Seen;
	ForCells(Cx - MaxR, Cy - MaxR, Cx + MaxR, Cy + MaxR, [&](const TArray<int32>& Bucket)
	{
		for (int32 i : Bucket)
		{
			if (Out.Num() >= Max * 4 || Seen.Contains(i))
			{
				continue;
			}
			Seen.Add(i);
			const FVector Mid = (Nodes[Edges[i].A] + Nodes[Edges[i].B]) * 0.5;
			const float D = static_cast<float>(FVector::Dist2D(Mid, Center));
			if (D >= MinR && D <= MaxR)
			{
				Out.Add(i);
			}
		}
	});
}
