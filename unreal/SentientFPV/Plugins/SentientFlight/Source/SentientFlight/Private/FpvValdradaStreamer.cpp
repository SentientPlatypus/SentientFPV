#include "FpvValdradaStreamer.h"

#include "Async/Async.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ConstrainedDelaunay2.h"
#include "Curve/GeneralPolygon2.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "IImageWrapperModule.h"
#include "Misc/Compression.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

namespace FpvVd
{
	// Map frame: metres, X east, Y south, Z up, origin at Park Ave / E 53rd St (Tools/valdrada/build_geo.py).
	constexpr double Lat0 = 40.7831, Lon0 = -73.9712, MLat = 111132.0;
	const double MLon = 111320.0 * FMath::Cos(FMath::DegreesToRadians(Lat0));
	const double CX = (-73.9722 - Lon0) * MLon, CZ = -(40.7590 - Lat0) * MLat;
	constexpr double Ground = 3.38;
	constexpr double Tile = 512.0;

	const TCHAR* BaseUrl = TEXT("https://huggingface.co/datasets/mehmetkeremturkcan/valdrada/resolve/v0.7.1/Content/tiles/");
	const TCHAR* M64Url = TEXT("https://raw.githubusercontent.com/mkturkcan/valdrada/30009f5/client/public/data/m64/");

	enum EMat
	{
		Terrain, Asphalt, Sidewalk, Curb, PaintW, PaintY, PaintG, Grass, Path, Paver, Gutter, BusRed, Warn, RWall,
		FBrick, FTan, FBrownstone, FLime, FGranite, FConcrete, FPainted, FGlass, FGlassBlue, Roof, Trim, Metal, Cloth, Num
	};
	const TCHAR* MatNames[Num] = {
		TEXT("MI_VD_terrain"), TEXT("MI_VD_asphalt"), TEXT("MI_VD_sidewalk"), TEXT("MI_VD_curb"), TEXT("MI_VD_paintW"),
		TEXT("MI_VD_paintY"), TEXT("MI_VD_paintG"), TEXT("MI_VD_grass"), TEXT("MI_VD_path"), TEXT("MI_VD_paver"),
		TEXT("MI_VD_gutter"), TEXT("MI_VD_busred"), TEXT("MI_VD_warn"), TEXT("MI_VD_rwall"), TEXT("MI_VD_f_brick"),
		TEXT("MI_VD_f_tan"), TEXT("MI_VD_f_brownstone"), TEXT("MI_VD_f_lime"), TEXT("MI_VD_f_granite"),
		TEXT("MI_VD_f_concrete"), TEXT("MI_VD_f_painted"), TEXT("MI_VD_f_glass"), TEXT("MI_VD_f_glassblue"),
		TEXT("MI_VD_roof"), TEXT("M_VD_Trim"), TEXT("M_VD_Metal"), TEXT("M_VD_Cloth") };
	// Valdrada building style id -> facade family
	const EMat Family[16] = { FBrick, FTan, FTan, FGlass, FLime, FBrownstone, FPainted, FBrick, FLime, FGranite,
		FConcrete, FGlassBlue, FBrick, FPainted, FPainted, FPainted };

	// slots past the shared materials are the landmarks' own
	static FName SlotName(int32 Mat) { return Mat < Num ? FName(MatNames[Mat]) : FName(*FString::Printf(TEXT("LM_%d"), Mat - Num)); }

	struct FSec
	{
		TArray<FVector3f> P, N, T;
		TArray<FVector2f> U0, U1, U2;
		TArray<FVector4f> C;
		TArray<int32> I;

		int32 Add(const FVector3f& Pos, const FVector3f& Nrm, const FVector3f& Tan, const FVector2f& A, const FVector2f& B,
			const FVector2f& D, const FVector4f& Col)
		{
			P.Add(Pos * 100.0f); N.Add(Nrm); T.Add(Tan); U0.Add(A); U1.Add(B); U2.Add(D); C.Add(Col);
			return P.Num() - 1;
		}
		/** Unreal's front face is (C - A) x (B - A); wind the triangle so that it agrees with Nrm. */
		void Tri(int32 A, int32 B, int32 D, const FVector3f& Nrm)
		{
			const FVector3f F = FVector3f::CrossProduct(P[D] - P[A], P[B] - P[A]);
			if (F.SizeSquared() < 1.0f) { return; }
			if (FVector3f::DotProduct(F, Nrm) < 0.0f) { Swap(B, D); }
			I.Add(A); I.Add(B); I.Add(D);
		}
	};
	using FSecs = TMap<int32, FSec>;

	struct FTree
	{
		FVector Pos;
		float Yaw = 0.0f, Height = 8.0f;
		int32 Species = 0;
	};

	struct FChunkMesh
	{
		FIntPoint Key;
		TArray<TSharedPtr<FMeshDescription>> Lods;
		TArray<int32> Mats;
	};

	struct FBuilt
	{
		TArray<FChunkMesh> Meshes;          // near: one; far: one per 512 m chunk
		TArray<FVector> ColP;
		TArray<int32> ColI;
		TArray<FTree> Trees;
		TArray<FStreet> Streets;
		TMap<uint32, TArray<FTransform>> Boxes;   // facade relief, instanced (FpvValdradaArch.h)
		int32 Buildings = 0;
	};

	// ------------------------------------------------------------------------------------------ geometry helpers
	static FVector4f Lin(uint8 R, uint8 G, uint8 B)
	{
		return FVector4f(FMath::Pow(R / 255.0f, 2.2f), FMath::Pow(G / 255.0f, 2.2f), FMath::Pow(B / 255.0f, 2.2f), 1.0f);
	}

	/** Inside the ring, or within Margin metres of its edge. */
	static bool Covers(const TArray<FVector2D>& R, const FVector2D& P, double Margin)
	{
		bool bIn = false;
		for (int32 i = 0, j = R.Num() - 1; i < R.Num(); j = i++)
		{
			if (FMath::PointDistToSegment(FVector(P, 0), FVector(R[i], 0), FVector(R[j], 0)) < Margin) { return true; }
			if ((R[i].Y > P.Y) != (R[j].Y > P.Y) && P.X < (R[j].X - R[i].X) * (P.Y - R[i].Y) / (R[j].Y - R[i].Y) + R[i].X) { bIn = !bIn; }
		}
		return bIn;
	}

	/** A quad with bottom edge A-B and top edge D-C. */
	static void Quad(FSec& S, const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D, const FVector3f& N,
		const FVector4f& Col, float U0 = 0.0f, float U1 = 0.0f, float H0 = 0.0f, float H1 = 0.0f,
		const FVector2f& Bay = FVector2f::ZeroVector, const FVector2f& Store = FVector2f::ZeroVector)
	{
		FVector3f Tan = (B - A).GetSafeNormal();
		if (Tan.IsNearlyZero()) { Tan = FVector3f(1, 0, 0); }
		const int32 a = S.Add(A, N, Tan, FVector2f(U0, H0), Bay, Store, Col);
		const int32 b = S.Add(B, N, Tan, FVector2f(U1, H0), Bay, Store, Col);
		const int32 c = S.Add(C, N, Tan, FVector2f(U1, H1), Bay, Store, Col);
		const int32 d = S.Add(D, N, Tan, FVector2f(U0, H1), Bay, Store, Col);
		S.Tri(a, b, c, N);
		S.Tri(a, c, d, N);
	}

	/** An upright box (or n-gon prism) with a flat top. */
	static void Prism(FSec& S, const FVector2D& C, double Radius, int32 Sides, double Z0, double Z1, const FVector4f& Col,
		double TopRadius = -1.0, double Turn = 0.0)
	{
		const double R1 = TopRadius < 0.0 ? Radius : TopRadius;
		for (int32 i = 0; i < Sides; ++i)
		{
			const double A = Turn + 2.0 * PI * i / Sides, B = Turn + 2.0 * PI * (i + 1) / Sides, M = (A + B) * 0.5;
			const FVector2D Da(FMath::Cos(A), FMath::Sin(A)), Db(FMath::Cos(B), FMath::Sin(B));
			const FVector3f N(FMath::Cos(M), FMath::Sin(M), 0);
			const FVector3f P0(FVector(C.X + Da.X * Radius, C.Y + Da.Y * Radius, Z0)), P1(FVector(C.X + Db.X * Radius, C.Y + Db.Y * Radius, Z0));
			const FVector3f P2(FVector(C.X + Db.X * R1, C.Y + Db.Y * R1, Z1)), P3(FVector(C.X + Da.X * R1, C.Y + Da.Y * R1, Z1));
			Quad(S, P0, P1, P2, P3, N, Col);
			const FVector3f Up(0, 0, 1);
			const int32 a = S.Add(FVector3f(FVector(C.X, C.Y, Z1)), Up, FVector3f(1, 0, 0), FVector2f(C.X, C.Y), FVector2f::ZeroVector, FVector2f::ZeroVector, Col);
			const int32 b = S.Add(P3, Up, FVector3f(1, 0, 0), FVector2f(P3.X, P3.Y), FVector2f::ZeroVector, FVector2f::ZeroVector, Col);
			const int32 c = S.Add(P2, Up, FVector3f(1, 0, 0), FVector2f(P2.X, P2.Y), FVector2f::ZeroVector, FVector2f::ZeroVector, Col);
			S.Tri(a, b, c, Up);
		}
	}

	/** A box between two points (deck pieces, cables). */
	static void Beam(FSec& S, const FVector& A, const FVector& B, double Width, double Height, const FVector4f& Col)
	{
		const FVector D = (B - A).GetSafeNormal();
		FVector Side = FVector::CrossProduct(D, FVector::UpVector).GetSafeNormal();
		if (Side.IsNearlyZero()) { Side = FVector(1, 0, 0); }
		const FVector Up = FVector::CrossProduct(Side, D).GetSafeNormal();
		const FVector W = Side * Width * 0.5, H = Up * Height * 0.5;
		auto V = [](const FVector& P) { return FVector3f(P); };
		Quad(S, V(A - W + H), V(B - W + H), V(B + W + H), V(A + W + H), V(Up), Col);
		Quad(S, V(A - W - H), V(B - W - H), V(B + W - H), V(A + W - H), V(-Up), Col);
		Quad(S, V(A + W - H), V(B + W - H), V(B + W + H), V(A + W + H), V(Side), Col);
		Quad(S, V(A - W - H), V(B - W - H), V(B - W + H), V(A - W + H), V(-Side), Col);
	}

	static double Area(const TArray<FVector2D>& R)
	{
		double A = 0.0;
		for (int32 i = 0, j = R.Num() - 1; i < R.Num(); j = i++) { A += R[j].X * R[i].Y - R[i].X * R[j].Y; }
		return A * 0.5;
	}

	static void RoofFill(FSec& S, const TArray<TArray<FVector2D>>& Rings, double Z, const FVector4f& Col)
	{
		using namespace UE::Geometry;
		auto Poly = [](const TArray<FVector2D>& R, bool bPositive)
		{
			FPolygon2d P;
			const bool bFlip = (Area(R) > 0.0) != bPositive;
			for (int32 i = 0; i < R.Num(); ++i) { P.AppendVertex(R[bFlip ? R.Num() - 1 - i : i]); }
			return P;
		};
		FGeneralPolygon2d General(Poly(Rings[0], true));
		for (int32 i = 1; i < Rings.Num(); ++i) { General.AddHole(Poly(Rings[i], false), false, false); }
		FConstrainedDelaunay2d Cdt;
		Cdt.FillRule = FConstrainedDelaunay2d::EFillRule::Odd;
		Cdt.Add(General);
		Cdt.Triangulate();
		const int32 Base = S.P.Num();
		const FVector3f Up(0, 0, 1);
		for (const FVector2d& V : Cdt.Vertices)
		{
			S.Add(FVector3f(FVector(V.X, V.Y, Z)), Up, FVector3f(1, 0, 0), FVector2f(V.X, V.Y), FVector2f::ZeroVector, FVector2f::ZeroVector, Col);
		}
		for (const FIndex3i& T : Cdt.Triangles) { S.Tri(Base + T.A, Base + T.B, Base + T.C, Up); }
	}

	static TSharedPtr<FMeshDescription> Describe(const FSecs& Secs, TArray<int32>& OutMats)
	{
		TSharedPtr<FMeshDescription> Md = MakeShared<FMeshDescription>();
		FStaticMeshAttributes A(*Md);
		A.Register();
		TVertexAttributesRef<FVector3f> Pos = A.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> Nrm = A.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> Tan = A.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> Sign = A.GetVertexInstanceBinormalSigns();
		TVertexInstanceAttributesRef<FVector4f> Col = A.GetVertexInstanceColors();
		TVertexInstanceAttributesRef<FVector2f> UV = A.GetVertexInstanceUVs();
		UV.SetNumChannels(3);
		int32 NumV = 0, NumT = 0;
		for (const auto& KV : Secs) { NumV += KV.Value.P.Num(); NumT += KV.Value.I.Num() / 3; }
		Md->ReserveNewVertices(NumV);
		Md->ReserveNewVertexInstances(NumV);
		Md->ReserveNewTriangles(NumT);
		// Slots follow OutMats, so every LOD of a mesh agrees on them.
		for (const auto& KV : Secs) { OutMats.AddUnique(KV.Key); }
		for (const int32 Mat : OutMats)
		{
			const FPolygonGroupID Group = Md->CreatePolygonGroup();
			A.GetPolygonGroupMaterialSlotNames()[Group] = SlotName(Mat);
			const FSec* S = Secs.Find(Mat);
			if (!S) { continue; }
			TArray<FVertexInstanceID> Ids;
			Ids.Reserve(S->P.Num());
			for (int32 i = 0; i < S->P.Num(); ++i)
			{
				const FVertexID V = Md->CreateVertex();
				Pos[V] = S->P[i];
				const FVertexInstanceID VI = Md->CreateVertexInstance(V);
				Nrm[VI] = S->N[i];
				Tan[VI] = S->T[i];
				Sign[VI] = 1.0f;
				Col[VI] = S->C[i];
				UV.Set(VI, 0, S->U0[i]);
				UV.Set(VI, 1, S->U1[i]);
				UV.Set(VI, 2, S->U2[i]);
				Ids.Add(VI);
			}
			for (int32 i = 0; i + 2 < S->I.Num(); i += 3)
			{
				Md->CreateTriangle(Group, { Ids[S->I[i]], Ids[S->I[i + 1]], Ids[S->I[i + 2]] });
			}
		}
		return Md;
	}

	// ------------------------------------------------------------------------------------------ the .bin format
	struct FBin
	{
		TArray<uint8> Bytes;
		TSharedPtr<FJsonObject> Header;
		int32 Base = 0;
		struct FSection { const uint8* Data = nullptr; int32 Num = 0; };
		TMap<FString, FSection> Sections;

		bool Load(const FString& File)
		{
			if (!FFileHelper::LoadFileToArray(Bytes, *File) || Bytes.Num() < 8) { return false; }
			int32 Len = 0;
			FMemory::Memcpy(&Len, Bytes.GetData() + 4, 4);
			if (Len <= 0 || 8 + Len > Bytes.Num()) { return false; }
			const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + 8), Len);
			const FString Json(Text.Length(), Text.Get());
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Header) || !Header) { return false; }
			Base = 8 + Len + ((4 - (8 + Len) % 4) % 4);
			for (const TSharedPtr<FJsonValue>& V : Header->GetArrayField(TEXT("sections")))
			{
				const TSharedPtr<FJsonObject> O = V->AsObject();
				const FString Type = O->GetStringField(TEXT("type"));
				const int32 Size = Type == TEXT("Uint8Array") ? 1 : (Type.Contains(TEXT("16")) ? 2 : 4);
				FSection S;
				const int32 Off = Base + static_cast<int32>(O->GetNumberField(TEXT("offset")));
				S.Num = static_cast<int32>(O->GetNumberField(TEXT("length")));
				if (Off + static_cast<int64>(S.Num) * Size > Bytes.Num()) { return false; }
				S.Data = Bytes.GetData() + Off;
				Sections.Add(O->GetStringField(TEXT("name")), S);
			}
			return true;
		}
		FSection Get(const TCHAR* Name) const { const FSection* S = Sections.Find(Name); return S ? *S : FSection(); }
	};

	template <typename T> static T Read(const uint8* P) { T V; FMemory::Memcpy(&V, P, sizeof(T)); return V; }
	static float F32(const FBin::FSection& S, int32 i) { return Read<float>(S.Data + i * 4); }

	struct FBuilding
	{
		TArray<TArray<FVector2D>> Rings;   // outer first
		double Base = 0.0, Height = 0.0;
		float FloorH = 3.2f, WinW = 2.4f, StoreH = 0.0f, Seed = 0.0f;
		int32 Style = 0, Flags = 0;
		FVector4f Col;
		bool bTop = true;                  // carries the roof furniture
		bool bDress = true;                // gets facade relief (not under a landmark's own decoration)
		int32 Id = 0;                      // record index: tiers of one building share it
	};

#include "FpvValdradaArch.h"

	static bool RoofSpot(const FArch& Arch, const FBuilding& B, const FVector2D& P, double R)
	{
		for (const FVector2D& O : { FVector2D(R, R), FVector2D(-R, R), FVector2D(R, -R), FVector2D(-R, -R) })
		{
			if (!Inside(B.Rings[0], P + O) || Arch.Buried(B, P + O)) { return false; }
			for (int32 r = 1; r < B.Rings.Num(); ++r) { if (Inside(B.Rings[r], P + O)) { return false; } }
		}
		return true;
	}

	/** A free patch of this roof at least R metres each way; Skip avoids one already taken. */
	static bool FindRoofSpot(const FArch& Arch, const FBuilding& B, const FVector2D& C, double R, uint32 Seed, FVector2D& Out, const FVector2D* Skip = nullptr, double Apart = 0.0)
	{
		const int32 N = B.Rings[0].Num();
		for (int32 k = 0; k <= 10; ++k)
		{
			const FVector2D P = k == 0 ? C : FMath::Lerp(C, B.Rings[0][(Seed + k * 3) % N], 0.3 + 0.1 * (k % 4));
			if (Skip && FVector2D::Distance(P, *Skip) < Apart) { continue; }
			if (RoofSpot(Arch, B, P, R)) { Out = P; return true; }
		}
		return false;
	}

	static void Emit(FSecs& Secs, const FBuilding& B, FArch& Arch)
	{
		const double Z0 = B.Base, Z1 = B.Base + B.Height;
		const EMat Fam = Family[FMath::Clamp(B.Style, 0, 15)];
		const float Store = static_cast<float>(FMath::Min<double>(B.StoreH, FMath::Max(0.0, B.Height - 1.2)));
		const bool bCurtain = Fam == FGlass || Fam == FGlassBlue;
		const bool bStrip = B.Style == 2 || B.Style == 10 || B.Style == 13 || B.Style == 15;
		// the old styles get their cornice as instanced relief
		const bool bCornice = (B.Flags & 2) != 0 && B.Height < 45.0 && bStrip;
		// a real parapet round every roof worth standing on
		const double Parapet = B.Height > 16.0 ? (bCurtain ? 1.2 : 0.9 + 0.35 * B.Seed) : (B.Height > 6.0 ? 0.45 + 0.35 * B.Seed : 0.0);
		for (int32 r = 0; r < B.Rings.Num(); ++r)
		{
			TArray<FVector2D> R = B.Rings[r];
			// walls face out of the outer ring and into courts
			if ((Area(R) > 0.0) != (r == 0)) { Algo::Reverse(R); }
			for (int32 i = 0; i < R.Num(); ++i)
			{
				const FVector2D P = R[i], Q = R[(i + 1) % R.Num()];
				const double L = FVector2D::Distance(P, Q);
				if (L < 0.05) { continue; }
				const FVector2D D = (Q - P) / L, N2(D.Y, -D.X);
				const FVector3f N(N2.X, N2.Y, 0);
				const float Mod = static_cast<float>(L / FMath::Max(1, FMath::RoundToInt(L / FMath::Max(B.WinW, 0.8f))));
				Quad(Secs.FindOrAdd(Fam), FVector3f(FVector(P.X, P.Y, Z0)), FVector3f(FVector(Q.X, Q.Y, Z0)),
					FVector3f(FVector(Q.X, Q.Y, Z1)), FVector3f(FVector(P.X, P.Y, Z1)), N, B.Col,
					0.0f, static_cast<float>(L), 0.0f, static_cast<float>(B.Height), FVector2f(Mod, B.FloorH), FVector2f(Store, B.Seed));
				if (L < 1.5 || B.Height < 5.0) { continue; }
				// cornice or parapet coping: real relief at the roof line
				const double Out = bCornice ? 0.35 : 0.08, Depth = bCornice ? 0.7 : 0.25, Lip = Parapet > 0.0 ? Parapet : (bCornice ? 0.15 : 0.35);
				const FVector2D Po = P + N2 * Out, Qo = Q + N2 * Out, Pi_ = P - N2 * 0.25, Qi = Q - N2 * 0.25;
				const FVector4f Trimmed(B.Col.X * 0.8f + 0.06f, B.Col.Y * 0.8f + 0.06f, B.Col.Z * 0.8f + 0.055f, 1.0f);
				FSec& T = Secs.FindOrAdd(Trim);
				auto At = [](const FVector2D& V, double Z) { return FVector3f(FVector(V.X, V.Y, Z)); };
				// the parapet wall keeps the building's own colour under a lighter coping
				const FVector4f Walling(B.Col.X * 0.7f + 0.015f, B.Col.Y * 0.7f + 0.015f, B.Col.Z * 0.7f + 0.015f, 1.0f);
				Quad(T, At(Po, Z1 - Depth), At(Qo, Z1 - Depth), At(Qo, Z1 + Lip), At(Po, Z1 + Lip), N, Parapet > 0.0 ? Walling : Trimmed);
				Quad(T, At(Po, Z1 + Lip), At(Qo, Z1 + Lip), At(Qi, Z1 + Lip), At(Pi_, Z1 + Lip), FVector3f(0, 0, 1), Trimmed);
				Quad(T, At(P, Z1 - Depth), At(Q, Z1 - Depth), At(Qo, Z1 - Depth), At(Po, Z1 - Depth), FVector3f(0, 0, -1), Trimmed);
				Quad(T, At(Pi_, Z1), At(Qi, Z1), At(Qi, Z1 + Lip), At(Pi_, Z1 + Lip), -N, Parapet > 0.0 ? Walling : Trimmed);
			}
			if (r == 0 && B.bDress)
			{
				for (int32 i = 0; i < R.Num(); ++i) { DressWall(Arch, B, R[i], R[(i + 1) % R.Num()]); }
			}
		}
		RoofFill(Secs.FindOrAdd(Roof), B.Rings, Z1, FVector4f(0.25f, 0.25f, 0.25f, 1.0f));

		if (!B.bTop || !B.bDress) { return; }
		FVector2D C = FVector2D::ZeroVector;
		for (const FVector2D& V : B.Rings[0]) { C += V; }
		C /= B.Rings[0].Num();
		const double A = FMath::Abs(Area(B.Rings[0]));
		const uint32 H = GetTypeHash(FIntPoint(FMath::RoundToInt(C.X * 3), FMath::RoundToInt(C.Y * 3)));
		const FVector4f Wood(0.12f, 0.07f, 0.04f, 1.0f), Steel(0.03f, 0.03f, 0.035f, 1.0f), Plant(0.22f, 0.23f, 0.23f, 1.0f);
		FVector2D TankAt = C;
		bool bTank = false;
		// the cedar water tank: every record that has one, and about two in five pre-war and mid-rise roofs
		const bool bMid = !bCurtain && B.Height >= 17.0 && B.Height <= 75.0 && A > 90.0 && H % 100 < 40;
		if ((((B.Flags & 1) && A > 60.0) || bMid) && FindRoofSpot(Arch, B, C, 1.9, H, TankAt))
		{
			// legs, braces, barrel with hoops, cone
			bTank = true;
			FSec& M = Secs.FindOrAdd(Metal);
			for (int32 i = 0; i < 4; ++i)
			{
				const FVector2D Leg((i & 1) ? 1.15 : -1.15, (i & 2) ? 1.15 : -1.15);
				Prism(M, TankAt + Leg, 0.11, 4, Z1, Z1 + 2.8, Steel);
			}
			for (const double Sy : { -1.15, 1.15 })
			{
				Beam(M, FVector(TankAt.X - 1.15, TankAt.Y + Sy, Z1 + 0.3), FVector(TankAt.X + 1.15, TankAt.Y + Sy, Z1 + 2.5), 0.07, 0.07, Steel);
				Beam(M, FVector(TankAt.X + Sy, TankAt.Y - 1.15, Z1 + 0.3), FVector(TankAt.X + Sy, TankAt.Y + 1.15, Z1 + 2.5), 0.07, 0.07, Steel);
			}
			Prism(M, TankAt, 1.95, 12, Z1 + 2.72, Z1 + 2.9, Steel);
			Prism(Secs.FindOrAdd(Trim), TankAt, 1.8, 12, Z1 + 2.9, Z1 + 6.4, Wood);
			for (const double Hoop : { 3.3, 4.2, 5.3, 6.2 }) { Prism(M, TankAt, 1.83, 12, Z1 + Hoop, Z1 + Hoop + 0.07, Steel); }
			Prism(M, TankAt, 2.0, 12, Z1 + 6.4, Z1 + 7.6, FVector4f(0.07f, 0.055f, 0.045f, 1.0f), 0.05);
		}
		// stair and lift bulkhead: a masonry box with a cap and a door; rowhouses get a low hatch, not all of them
		if (A > 70.0 && B.Height > 6.0 && (B.Height > 17.0 || H % 5 < 2))
		{
			const bool bLow = B.Height <= 17.0;
			const double Half = bLow ? 0.8 : FMath::Clamp(FMath::Sqrt(A) * 0.11, 1.2, 4.0);
			const double Tall = bLow ? 1.7 : 2.3 + (H % 3) * 0.45 + (B.Height > 40.0 ? 1.5 : 0.0);
			FVector2D At;
			if (FindRoofSpot(Arch, B, C, Half, H / 7 + 1, At, bTank ? &TankAt : nullptr, Half + 2.2))
			{
				FVector2D E = B.Rings[0][1] - B.Rings[0][0];
				const double Turn = FMath::Atan2(E.Y, E.X);
				const FVector4f Brick(B.Col.X * 0.82f, B.Col.Y * 0.8f, B.Col.Z * 0.78f, 1.0f);
				FSec& T = Secs.FindOrAdd(Trim);
				Prism(T, At, Half * UE_SQRT_2, 4, Z1, Z1 + Tall, Brick, -1.0, Turn + PI / 4);
				Prism(T, At, (Half + 0.15) * UE_SQRT_2, 4, Z1 + Tall, Z1 + Tall + 0.22, Plant, -1.0, Turn + PI / 4);
				const FVector2D Ax(FMath::Cos(Turn), FMath::Sin(Turn)), Side(-Ax.Y, Ax.X);
				const FWall Door(Arch, At + Side * Half - Ax * Half, Ax, Side, Half * 2.0);
				Door.Box(LodMid, Metal, Steel, Half - 0.45, Half + 0.45, Z1, Z1 + FMath::Min(2.1, Tall - 0.15), 0.06);
			}
		}
		// plant on the bigger roofs: condensers with fan housings
		if (A > 200.0 && B.Height > 9.0)
		{
			const int32 Count = FMath::Min(5, 1 + static_cast<int32>(A / 260.0));
			FSec& M = Secs.FindOrAdd(Metal);
			for (int32 k = 0; k < Count; ++k)
			{
				FVector2D At;
				if (!FindRoofSpot(Arch, B, C, 1.2, H / 3 + k * 5 + 2, At, bTank ? &TankAt : nullptr, 3.4)) { continue; }
				At += FVector2D((k % 3) - 1.0, (k % 2) - 0.5) * 0.6;
				Prism(M, At, 1.1, 4, Z1, Z1 + 0.9 + (k % 3) * 0.35, Plant, -1.0, PI / 4);
				Prism(M, At, 0.45, 8, Z1 + 0.9 + (k % 3) * 0.35, Z1 + 1.15 + (k % 3) * 0.35, Steel);
			}
		}
	}

	/** "E 53 ST" -> "E 53RD ST"; empty for paths, ramps and the like. */
	static FString StreetName(FString Name)
	{
		static const TCHAR* Not[] = { TEXT("PATH"), TEXT("ENTRANCE"), TEXT("EXIT"), TEXT("UNDERPASS"), TEXT("APPROACH"), TEXT("TUNNEL"),
			TEXT("RAMP"), TEXT("GREENWAY"), TEXT("ESPL"), TEXT("STEPS"), TEXT("UNNAMED"), TEXT("CONNECTOR"), TEXT("TERMINAL"), TEXT(" LINK") };
		for (const TCHAR* N : Not) { if (Name.Contains(N)) { return FString(); } }
		TArray<FString> W;
		Name.ParseIntoArrayWS(W);
		for (int32 i = 0; i + 1 < W.Num(); ++i)
		{
			const FString& Next = W[i + 1];
			if (W[i].IsNumeric() && (Next == TEXT("ST") || Next == TEXT("AVE") || Next == TEXT("RD") || Next == TEXT("DR")))
			{
				const int32 N = FCString::Atoi(*W[i]);
				const TCHAR* Suffix = (N % 100 >= 10 && N % 100 <= 20) ? TEXT("TH") : (N % 10 == 1 ? TEXT("ST") : N % 10 == 2 ? TEXT("ND") : N % 10 == 3 ? TEXT("RD") : TEXT("TH"));
				W[i] += Suffix;
			}
		}
		return FString::Join(W, TEXT(" "));
	}

	// ------------------------------------------------------------------------------------------ landmarks
	// Content/WarData/ValdradaLandmarks (Tools/valdrada/vd_landmarks.mjs): Valdrada's hand-built landmarks, two levels each.
	struct FLandmark
	{
		FString Key;
		TArray<TSharedPtr<FMeshDescription>> Lods;
		TArray<int32> Mats;
		FBox Bounds{ ForceInit };          // map metres
		TArray<FVector> ColP;
		TArray<int32> ColI;
	};

	struct FLandmarks
	{
		TArray<FLandmark> List;
		TMap<FString, TArray<FImage>> Textures;   // file -> mip chain
	};

	static FString LandmarkDir() { return FPaths::ProjectContentDir() / TEXT("WarData/ValdradaLandmarks"); }

	static TArray<FImage> LoadMips(const FString& File)
	{
		TArray<FImage> Mips;
		FImage Top;
		if (!FImageUtils::LoadImage(*File, Top)) { return Mips; }
		Top.ChangeFormat(ERawImageFormat::BGRA8, Top.GammaSpace);
		Mips.Add(MoveTemp(Top));
		while (Mips.Last().SizeX > 1 || Mips.Last().SizeY > 1)
		{
			const FImage& A = Mips.Last();
			FImage B;
			B.Init(FMath::Max(1, A.SizeX / 2), FMath::Max(1, A.SizeY / 2), ERawImageFormat::BGRA8, A.GammaSpace);
			for (int32 y = 0; y < B.SizeY; ++y)
			{
				for (int32 x = 0; x < B.SizeX; ++x)
				{
					const int32 x0 = x * 2, y0 = y * 2, x1 = FMath::Min(x0 + 1, A.SizeX - 1), y1 = FMath::Min(y0 + 1, A.SizeY - 1);
					for (int32 k = 0; k < 4; ++k)
					{
						B.RawData[(y * B.SizeX + x) * 4 + k] = static_cast<uint8>((A.RawData[(y0 * A.SizeX + x0) * 4 + k]
							+ A.RawData[(y0 * A.SizeX + x1) * 4 + k] + A.RawData[(y1 * A.SizeX + x0) * 4 + k] + A.RawData[(y1 * A.SizeX + x1) * 4 + k] + 2) / 4);
					}
				}
			}
			Mips.Add(MoveTemp(B));
		}
		return Mips;
	}

	static TSharedPtr<FLandmarks> LoadLandmarks(TSharedPtr<FJsonObject> Index)
	{
		TSharedPtr<FLandmarks> Out = MakeShared<FLandmarks>();
		TArray<uint8> Packed, Raw;
		Raw.SetNumUninitialized(static_cast<int32>(Index->GetNumberField(TEXT("size"))));
		if (!FFileHelper::LoadFileToArray(Packed, *(LandmarkDir() / TEXT("landmarks.bin.gz")))
			|| !FCompression::UncompressMemory(NAME_Gzip, Raw.GetData(), Raw.Num(), Packed.GetData(), Packed.Num()))
		{
			UE_LOG(LogTemp, Error, TEXT("FPV stream: landmarks.bin.gz did not load"));
			return Out;
		}
		for (const TSharedPtr<FJsonValue>& V : Index->GetArrayField(TEXT("materials")))
		{
			for (const TCHAR* Field : { TEXT("tex"), TEXT("orm") })
			{
				const FString Name = V->AsObject()->GetStringField(Field);
				if (!Name.IsEmpty() && !Out->Textures.Contains(Name)) { Out->Textures.Add(Name, LoadMips(LandmarkDir() / Name)); }
			}
		}
		for (const TSharedPtr<FJsonValue>& V : Index->GetArrayField(TEXT("landmarks")))
		{
			const TSharedPtr<FJsonObject> O = V->AsObject();
			FLandmark L;
			L.Key = O->GetStringField(TEXT("key"));
			const TArray<TSharedPtr<FJsonValue>>& Lo = O->GetArrayField(TEXT("lo"));
			const TArray<TSharedPtr<FJsonValue>>& Hi = O->GetArrayField(TEXT("hi"));
			L.Bounds = FBox(FVector(Lo[0]->AsNumber(), Lo[1]->AsNumber(), Lo[2]->AsNumber()), FVector(Hi[0]->AsNumber(), Hi[1]->AsNumber(), Hi[2]->AsNumber()));
			const TArray<TSharedPtr<FJsonValue>>& Lods = O->GetArrayField(TEXT("lods"));
			const bool bHeavy = O->GetNumberField(TEXT("tris")) > 150000.0;
			for (int32 Level = 0; Level < Lods.Num(); ++Level)
			{
				FSecs Secs;
				// collision: the full level, except on the very dense ones
				const bool bCollide = Level == (bHeavy ? Lods.Num() - 1 : 0);
				for (const TSharedPtr<FJsonValue>& Pv : Lods[Level]->AsArray())
				{
					const TSharedPtr<FJsonObject> P = Pv->AsObject();
					const int32 Nv = static_cast<int32>(P->GetNumberField(TEXT("nv"))), Ni = static_cast<int32>(P->GetNumberField(TEXT("ni")));
					const int64 Off = static_cast<int64>(P->GetNumberField(TEXT("off")));
					// position f32x3, normal i8x4, uv f32x2, colour u8x4 (square root of linear), index u32
					if (Off + Nv * 28ll + Ni * 4ll > Raw.Num()) { continue; }
					const uint8* Pos = Raw.GetData() + Off;
					const int8* Nrm = reinterpret_cast<const int8*>(Pos + Nv * 12);
					const uint8* Uv = Pos + Nv * 16;
					const uint8* Col = Uv + Nv * 8;
					const uint8* Idx = Col + Nv * 4;
					FSec& S = Secs.FindOrAdd(Num + static_cast<int32>(P->GetNumberField(TEXT("mat"))));
					const int32 Base = S.P.Num(), ColBase = L.ColP.Num();
					for (int32 i = 0; i < Nv; ++i)
					{
						const FVector3f At(Read<float>(Pos + i * 12), Read<float>(Pos + i * 12 + 4), Read<float>(Pos + i * 12 + 8));
						const FVector3f N = FVector3f(Nrm[i * 4], Nrm[i * 4 + 1], Nrm[i * 4 + 2]).GetSafeNormal();
						FVector3f Tan = FVector3f::CrossProduct(FVector3f(0, 0, 1), N).GetSafeNormal();
						if (Tan.IsNearlyZero()) { Tan = FVector3f(1, 0, 0); }
						const FVector4f C(FMath::Square(Col[i * 4] / 255.0f), FMath::Square(Col[i * 4 + 1] / 255.0f), FMath::Square(Col[i * 4 + 2] / 255.0f), 1.0f);
						S.Add(At, N, Tan, FVector2f(Read<float>(Uv + i * 8), Read<float>(Uv + i * 8 + 4)), FVector2f::ZeroVector, FVector2f::ZeroVector, C);
						if (bCollide) { L.ColP.Add(FVector(At) * 100.0); }
					}
					for (int32 i = 0; i + 2 < Ni; i += 3)
					{
						const int32 A = Read<uint32>(Idx + i * 4), B = Read<uint32>(Idx + i * 4 + 4), C = Read<uint32>(Idx + i * 4 + 8);
						// mouldings have edges under a centimetre; keep every triangle and only orient it
						const FVector3f Nn = S.N[Base + A] + S.N[Base + B] + S.N[Base + C];
						S.Tri(Base + A, Base + B, Base + C, Nn);
						if (bCollide) { L.ColI.Add(ColBase + A); L.ColI.Add(ColBase + B); L.ColI.Add(ColBase + C); }
					}
				}
				L.Lods.Add(Describe(Secs, L.Mats));
			}
			Out->List.Add(MoveTemp(L));
		}
		return Out;
	}

	static UTexture2D* MakeTexture(const TArray<FImage>& Mips, bool bSrgb)
	{
		if (!Mips.Num()) { return nullptr; }
		UTexture2D* T = UTexture2D::CreateTransient(Mips[0].SizeX, Mips[0].SizeY, PF_B8G8R8A8);
		if (!T) { return nullptr; }
		T->SRGB = bSrgb;
		T->AddressX = TA_Wrap;
		T->AddressY = TA_Wrap;
		FTexturePlatformData* Data = T->GetPlatformData();
		for (int32 i = 0; i < Mips.Num(); ++i)
		{
			if (i > 0) { Data->Mips.Add(new FTexture2DMipMap(Mips[i].SizeX, Mips[i].SizeY, 1)); }
			Data->Mips[i].BulkData.Lock(LOCK_READ_WRITE);
			void* Dst = Data->Mips[i].BulkData.Realloc(Mips[i].RawData.Num());
			FMemory::Memcpy(Dst, Mips[i].RawData.GetData(), Mips[i].RawData.Num());
			Data->Mips[i].BulkData.Unlock();
		}
		T->UpdateResource();
		return T;
	}

	// ------------------------------------------------------------------------------------------ near tile
	static TSharedPtr<FBuilt> BuildTile(const FString& File, const FString& M64File, FIntPoint Key, TSet<int32> Skip, TSet<int32> Keep)
	{
		TSharedPtr<FBuilt> Out = MakeShared<FBuilt>();
		FBin Bin;
		if (!Bin.Load(File)) { return nullptr; }
		const double Ox = Key.X * Tile - CX, Oy = Key.Y * Tile - CZ;
		FSecs Secs;

		// ---- ground: the compiled triangle soups
		static const TPair<const TCHAR*, EMat> Kinds[] = { { TEXT("asphalt"), Asphalt }, { TEXT("sidewalk"), Sidewalk },
			{ TEXT("curb"), Curb }, { TEXT("paintW"), PaintW }, { TEXT("paintY"), PaintY }, { TEXT("paintG"), PaintG },
			{ TEXT("grass"), Grass }, { TEXT("grassU"), Grass }, { TEXT("path"), Path }, { TEXT("brick"), Paver },
			{ TEXT("gutter"), Gutter }, { TEXT("busred"), BusRed }, { TEXT("warn"), Warn }, { TEXT("warnIron"), Warn },
			{ TEXT("rwall"), RWall } };
		for (const auto& Kind : Kinds)
		{
			const FBin::FSection S = Bin.Get(Kind.Key);
			for (int32 i = 0; i + 8 < S.Num; i += 9)
			{
				FVector P[3];
				for (int32 k = 0; k < 3; ++k)
				{
					P[k] = FVector(F32(S, i + k * 3) + Ox, F32(S, i + k * 3 + 2) + Oy, F32(S, i + k * 3 + 1) - Ground);
				}
				FVector N = FVector::CrossProduct(P[2] - P[0], P[1] - P[0]);
				if (N.Size() < 1e-7) { continue; }
				N.Normalize();
				// flat surfaces face up (the source relies on double-sided drawing)
				if (N.Z < -0.5) { N = -N; }
				FSec& Sec = Secs.FindOrAdd(Kind.Value);
				int32 V[3];
				for (int32 k = 0; k < 3; ++k)
				{
					V[k] = Sec.Add(FVector3f(P[k]), FVector3f(N), FVector3f(1, 0, 0), FVector2f(P[k].X, P[k].Y), FVector2f::ZeroVector,
						FVector2f::ZeroVector, FVector4f(1, 1, 1, 1));
				}
				Sec.Tri(V[0], V[1], V[2], FVector3f(N));
			}
		}
		const FBin::FSection Hf = Bin.Get(TEXT("terrain"));
		const int32 Res = FMath::RoundToInt(FMath::Sqrt(static_cast<float>(Hf.Num)));
		if (Res > 1)
		{
			FSec& Sec = Secs.FindOrAdd(Terrain);
			const int32 First = Sec.P.Num();
			const double Step = Tile / (Res - 1);
			for (int32 j = 0; j < Res; ++j)
			{
				for (int32 i = 0; i < Res; ++i)
				{
					const FVector P(Ox + i * Step, Oy + j * Step, F32(Hf, j * Res + i) - Ground - 0.03);
					Sec.Add(FVector3f(P), FVector3f(0, 0, 1), FVector3f(1, 0, 0), FVector2f(P.X, P.Y), FVector2f::ZeroVector,
						FVector2f::ZeroVector, FVector4f(1, 1, 1, 1));
				}
			}
			for (int32 j = 0; j < Res - 1; ++j)
			{
				for (int32 i = 0; i < Res - 1; ++i)
				{
					const int32 a = First + j * Res + i;
					Sec.Tri(a, a + Res, a + 1, FVector3f(0, 0, 1));
					Sec.Tri(a + 1, a + Res, a + Res + 1, FVector3f(0, 0, 1));
				}
			}
		}

		// ---- roads: street names for the HUD, decks and piers for the elevated ones
		FArch Arch;
		const FBin::FSection Roads = Bin.Get(TEXT("roads")), Verts = Bin.Get(TEXT("roadVerts"));
		const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
		Bin.Header->TryGetArrayField(TEXT("names"), Names);
		for (int32 i = 0; i < Roads.Num / 24; ++i)
		{
			const uint8* R = Roads.Data + i * 24;
			const int32 Start = static_cast<int32>(Read<uint32>(R)), Len = Read<uint16>(R + 4);
			const int32 Lanes = R[12], NameIdx = Read<uint16>(R + 16);
			const FString Name = Names && Names->IsValidIndex(NameIdx) ? StreetName((*Names)[NameIdx]->AsString()) : FString();
			const double Width = FMath::Clamp(Lanes * 3.4 + 1.6, 6.0, 26.0);
			for (int32 k = 0; k + 1 < Len && (Start + k + 2) * 3 <= Verts.Num; ++k)
			{
				const int32 A = (Start + k) * 3, B = A + 3;
				const FVector P(F32(Verts, A) + Ox, F32(Verts, A + 2) + Oy, F32(Verts, A + 1) - Ground);
				const FVector Q(F32(Verts, B) + Ox, F32(Verts, B + 2) + Oy, F32(Verts, B + 1) - Ground);
				if (!Name.IsEmpty()) { Out->Streets.Add({ Name, FVector2D(P) * 100.0, FVector2D(Q) * 100.0 }); }
				if (FMath::Max(P.Z, Q.Z) < 4.0 && Lanes > 0) { Arch.AddRoad(FVector2D(P), FVector2D(Q), Width); }
				if (FMath::Max(P.Z, Q.Z) < 2.0) { continue; }
				const FVector Drop(0, 0, 0.55);
				Beam(Secs.FindOrAdd(Asphalt), P - Drop * 0.2, Q - Drop * 0.2, Width, 0.2, FVector4f(1, 1, 1, 1));
				Beam(Secs.FindOrAdd(Trim), P - Drop, Q - Drop, Width + 0.4, 0.7, FVector4f(0.22f, 0.21f, 0.2f, 1));
				const FVector Side = FVector::CrossProduct((Q - P).GetSafeNormal(), FVector::UpVector).GetSafeNormal() * (Width * 0.5);
				for (const double Hand : { -1.0, 1.0 })
				{
					Beam(Secs.FindOrAdd(Trim), P + Side * Hand + FVector(0, 0, 0.45), Q + Side * Hand + FVector(0, 0, 0.45), 0.35, 0.9,
						FVector4f(0.3f, 0.29f, 0.27f, 1));
				}
				const double L = FVector::Dist(P, Q);
				for (double s = 4.0; s < L; s += 24.0)
				{
					const FVector M = FMath::Lerp(P, Q, s / L);
					if (M.Z > 4.0) { Prism(Secs.FindOrAdd(Trim), FVector2D(M), 0.9, 4, -0.2, M.Z - 0.8, FVector4f(0.2f, 0.2f, 0.19f, 1)); }
				}
			}
		}

		// ---- buildings: 44-byte records, court rings in a sidecar, measured roof levels from data/m64
		TSharedPtr<FJsonObject> Levels;
		{
			FString Text;
			TSharedPtr<FJsonObject> Root;
			const TSharedPtr<FJsonObject>* B = nullptr;
			if (FFileHelper::LoadFileToString(Text, *M64File) && Text.Len() > 2
				&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root
				&& static_cast<int64>(Root->GetNumberField(TEXT("bytes"))) == Bin.Bytes.Num()
				&& Root->TryGetObjectField(TEXT("b"), B))
			{
				Levels = *B;
			}
		}
		const FBin::FSection XZ = Bin.Get(TEXT("bldgXZ")), Recs = Bin.Get(TEXT("bldg")), Holes = Bin.Get(TEXT("bholes"));
		TMultiMap<int32, TPair<int32, int32>> Courts;
		for (int32 i = 0; i < Holes.Num / 12; ++i)
		{
			const uint8* H = Holes.Data + i * 12;
			Courts.Add(static_cast<int32>(Read<uint32>(H)), TPair<int32, int32>(static_cast<int32>(Read<uint32>(H + 4)), Read<uint16>(H + 8)));
		}
		auto Ring = [&XZ, Ox, Oy](int32 Start, int32 Len)
		{
			TArray<FVector2D> R;
			for (int32 i = Start; i < Start + Len && i * 2 + 1 < XZ.Num; ++i) { R.Emplace(F32(XZ, i * 2) + Ox, F32(XZ, i * 2 + 1) + Oy); }
			if (R.Num() > 1 && R[0].Equals(R.Last(), 1e-3)) { R.Pop(); }
			return R;
		};
		TArray<FBuilding> Lots;
		for (int32 i = 0; i < Recs.Num / 44; ++i)
		{
			const uint8* P = Recs.Data + i * 44;
			const int32 Start = static_cast<int32>(Read<uint32>(P)), Len = Read<uint16>(P + 4);
			FBuilding B;
			B.Base = Read<float>(P + 8) - Ground;
			B.Height = Read<float>(P + 12);
			if (Len < 3 || B.Height < 0.5 || Skip.Contains(i)) { continue; }   // a landmark stands here
			B.Style = P[17];
			B.Col = Lin(P[18], P[19], P[20]);
			B.Flags = P[22];
			B.FloorH = Read<float>(P + 24); if (B.FloorH <= 2.0f) { B.FloorH = 3.2f; }
			B.WinW = Read<float>(P + 28); if (B.WinW <= 0.5f) { B.WinW = 2.4f; }
			B.StoreH = FMath::Max(0.0f, Read<float>(P + 32));
			B.Seed = static_cast<float>((static_cast<uint64>(Read<uint32>(P + 36)) * 2654435761ull) % 997) / 997.0f;
			++Out->Buildings;
			B.Id = i;
			B.bDress = !Keep.Contains(i);

			const TArray<TSharedPtr<FJsonValue>>* Stack = nullptr;
			if (Levels && Read<int16>(P + 6) == 0 && !Keep.Contains(i) && Levels->TryGetArrayField(FString::FromInt(i), Stack) && Stack->Num() > 1)
			{
				// [height, ring (flat x,z in tile metres), courts] per measured roof level
				for (const TSharedPtr<FJsonValue>& V : *Stack)
				{
					const TArray<TSharedPtr<FJsonValue>>& Level = V->AsArray();
					if (Level.Num() < 2) { continue; }
					auto Flat = [Ox, Oy](const TArray<TSharedPtr<FJsonValue>>& A)
					{
						TArray<FVector2D> R;
						for (int32 k = 0; k + 1 < A.Num(); k += 2) { R.Emplace(A[k]->AsNumber() + Ox, A[k + 1]->AsNumber() + Oy); }
						return R;
					};
					FBuilding L = B;
					L.Height = Level[0]->AsNumber();
					L.Rings = { Flat(Level[1]->AsArray()) };
					if (L.Rings[0].Num() < 3 || L.Height < 0.5) { continue; }
					if (Level.Num() > 2)
					{
						for (const TSharedPtr<FJsonValue>& H : Level[2]->AsArray())
						{
							TArray<FVector2D> Court = Flat(H->AsArray());
							if (Court.Num() >= 3) { L.Rings.Add(MoveTemp(Court)); }
						}
					}
					Lots.Add(MoveTemp(L));
				}
				continue;
			}
			B.Rings.Add(Ring(Start, Len));
			if (B.Rings[0].Num() < 3) { continue; }
			TArray<TPair<int32, int32>> Mine;
			Courts.MultiFind(i, Mine);
			for (const auto& H : Mine)
			{
				TArray<FVector2D> Court = Ring(H.Key, H.Value);
				if (Court.Num() >= 3) { B.Rings.Add(MoveTemp(Court)); }
			}
			Lots.Add(MoveTemp(B));
		}
		for (const FBuilding& B : Lots) { Arch.AddLot(B); }
		for (const FBuilding& B : Lots) { Emit(Secs, B, Arch); }
		Out->Boxes = MoveTemp(Arch.Boxes);
		// neighbours end up in the same upload slice, so each component's bounds stay small
		for (auto& KV : Out->Boxes)
		{
			KV.Value.Sort([](const FTransform& A, const FTransform& B)
			{
				const FVector Pa = A.GetTranslation() / 12800.0, Pb = B.GetTranslation() / 12800.0;
				const int32 Ya = FMath::FloorToInt32(Pa.Y), Yb = FMath::FloorToInt32(Pb.Y);
				return Ya != Yb ? Ya < Yb : Pa.X < Pb.X;
			});
		}

		// ---- street trees and park trees (furniture kind 1), with trunks in the collision mesh
		const FBin::FSection Furn = Bin.Get(TEXT("furn"));
		FSec Trunks;
		for (int32 i = 0; i < Furn.Num / 20; ++i)
		{
			const uint8* F = Furn.Data + i * 20;
			const int32 Kind = F[0];
			const FVector Pos(Read<float>(F + 4) + Ox, Read<float>(F + 12) + Oy, Read<float>(F + 8) - Ground);
			if (Kind == 1)
			{
				FTree T;
				T.Pos = Pos * 100.0;
				T.Yaw = -FMath::RadiansToDegrees(Read<float>(F + 16));
				T.Height = FMath::Clamp(5.0f + F[2] * 0.25f, 5.5f, (F[3] & 4) ? 8.5f : 13.0f) * ((F[3] & 2) ? 0.8f : 1.0f);
				T.Species = F[1] * 7 + i % 3;
				Out->Trees.Add(T);
				Prism(Trunks, FVector2D(Pos), 0.16, 4, Pos.Z, Pos.Z + 3.2, FVector4f(1, 1, 1, 1));
			}
			else if (Kind == 2 || Kind == 3)
			{
				// street lamps: a pole with an arm, part of the tile mesh
				const float Rot = Read<float>(F + 16);
				const FVector Arm(FMath::Cos(Rot) * 1.6, FMath::Sin(Rot) * 1.6, 0);
				const FVector4f Steel(0.03f, 0.035f, 0.035f, 1);
				Prism(Secs.FindOrAdd(Metal), FVector2D(Pos), 0.11, 5, Pos.Z, Pos.Z + 8.0, Steel);
				Beam(Secs.FindOrAdd(Metal), Pos + FVector(0, 0, 7.9), Pos + Arm + FVector(0, 0, 8.3), 0.1, 0.1, Steel);
				Beam(Secs.FindOrAdd(Metal), Pos + Arm * 0.85 + FVector(0, 0, 8.25), Pos + Arm * 1.3 + FVector(0, 0, 8.25), 0.35, 0.16, Steel);
			}
		}

		// ---- collision: everything that was drawn, plus the trunks
		auto Collide = [&Out](const FSec& S)
		{
			const int32 First = Out->ColP.Num();
			for (const FVector3f& V : S.P) { Out->ColP.Add(FVector(V)); }
			for (const int32 I : S.I) { Out->ColI.Add(First + I); }
		};
		for (const auto& KV : Secs)
		{
			if (KV.Key != PaintW && KV.Key != PaintY && KV.Key != PaintG) { Collide(KV.Value); }
		}
		Collide(Trunks);

		// split by material into meshes of similar size: each uploads in its own frame
		Secs.ValueSort([](const FSec& A, const FSec& B) { return A.P.Num() > B.P.Num(); });
		FSecs Parts[4];
		int32 Size[4] = { 0, 0, 0, 0 };
		for (auto& KV : Secs)
		{
			int32 Smallest = 0;
			for (int32 i = 1; i < 4; ++i) { if (Size[i] < Size[Smallest]) { Smallest = i; } }
			Size[Smallest] += KV.Value.P.Num();
			Parts[Smallest].Add(KV.Key, MoveTemp(KV.Value));
		}
		for (const FSecs& Part : Parts)
		{
			if (!Part.Num()) { continue; }
			FChunkMesh Mesh;
			Mesh.Key = Key;
			Mesh.Lods.Add(Describe(Part, Mesh.Mats));
			Out->Meshes.Add(MoveTemp(Mesh));
		}
		return Out;
	}

	// ------------------------------------------------------------------------------------------ far macro tile
	static TSharedPtr<FBuilt> BuildMacro(const FString& File, FIntPoint Key, TSet<FIntPoint> Core, TArray<TArray<FVector2D>> Rings)
	{
		TSharedPtr<FBuilt> Out = MakeShared<FBuilt>();
		FBin Bin;
		if (!Bin.Load(File)) { return nullptr; }
		const double Scale = Bin.Header->GetNumberField(TEXT("scale"));
		const double Ox = Key.X * Tile * 4 - CX, Oy = Key.Y * Tile * 4 - CZ;
		const FBin::FSection Pos = Bin.Get(TEXT("pos")), Col = Bin.Get(TEXT("col")), Terr = Bin.Get(TEXT("terr"));
		TMap<FIntPoint, TPair<FSecs, FSecs>> Chunks;   // full, and without the walls of low buildings
		auto ChunkOf = [Key](double LocalX, double LocalZ)
		{
			return FIntPoint(Key.X * 4 + FMath::Clamp(FMath::FloorToInt32(LocalX / Tile), 0, 3),
				Key.Y * 4 + FMath::Clamp(FMath::FloorToInt32(LocalZ / Tile), 0, 3));
		};
		for (int32 i = 0; i + 8 < Pos.Num; i += 9)
		{
			FVector P[3];
			double Lx = 0.0, Lz = 0.0;
			for (int32 k = 0; k < 3; ++k)
			{
				const double x = Read<int16>(Pos.Data + (i + k * 3) * 2) * Scale;
				const double y = Read<int16>(Pos.Data + (i + k * 3 + 1) * 2) * Scale;
				const double z = Read<int16>(Pos.Data + (i + k * 3 + 2) * 2) * Scale;
				P[k] = FVector(x + Ox, z + Oy, y - Ground);
				Lx += x / 3.0; Lz += z / 3.0;
			}
			const FIntPoint Ck = ChunkOf(Lx, Lz);
			if (Core.Contains(Ck)) { continue; }
			// no box under a landmark
			const FVector2D Mid((P[0].X + P[1].X + P[2].X) / 3.0, (P[0].Y + P[1].Y + P[2].Y) / 3.0);
			if (Rings.ContainsByPredicate([&Mid](const TArray<FVector2D>& R) { return Covers(R, Mid, 3.0); })) { continue; }
			// the source triangles are wound for a y-up renderer: in map axes (P1 - P0) x (P2 - P0) swapped is outward
			FVector N = FVector::CrossProduct(P[2] - P[0], P[1] - P[0]);
			if (N.SizeSquared() < 1e-6) { continue; }
			N.Normalize();
			const int32 v = i / 3;
			const FVector4f C = v * 4 + 2 < Col.Num ? Lin(Col.Data[v * 4], Col.Data[v * 4 + 1], Col.Data[v * 4 + 2]) : FVector4f(0.2f, 0.2f, 0.2f, 1);
			const bool bRoof = FMath::Abs(N.Z) > 0.7;
			if (bRoof && N.Z < 0) { N = -N; }
			const EMat Mat = bRoof ? Roof : FPainted;
			const FVector Tan = bRoof ? FVector(1, 0, 0) : FVector(-N.Y, N.X, 0).GetSafeNormal();
			auto Add = [&](FSecs& Secs)
			{
				FSec& S = Secs.FindOrAdd(Mat);
				int32 V[3];
				for (int32 k = 0; k < 3; ++k)
				{
					const FVector2f Uv = bRoof ? FVector2f(P[k].X, P[k].Y) : FVector2f(FVector::DotProduct(P[k], Tan), P[k].Z);
					V[k] = S.Add(FVector3f(P[k]), FVector3f(N), FVector3f(Tan), Uv, FVector2f(3.0f, 3.3f),
						FVector2f(0.0f, static_cast<float>((Col.Data[v * 4] * 7 + Col.Data[v * 4 + 1]) % 97) / 97.0f), C);
				}
				S.Tri(V[0], V[1], V[2], FVector3f(N));
			};
			TPair<FSecs, FSecs>& Chunk = Chunks.FindOrAdd(Ck);
			Add(Chunk.Key);
			if (bRoof || FMath::Max3(P[0].Z, P[1].Z, P[2].Z) > 14.0) { Add(Chunk.Value); }
		}
		// land: the 33 x 33 height grid says where the water is
		const int32 Res = FMath::RoundToInt(FMath::Sqrt(static_cast<float>(Terr.Num)));
		if (Res > 1)
		{
			const double Step = Tile * 4 / (Res - 1);
			for (int32 j = 0; j < Res - 1; ++j)
			{
				for (int32 i = 0; i < Res - 1; ++i)
				{
					int32 Land = 0;
					for (int32 k = 0; k < 4; ++k) { Land += F32(Terr, (j + k / 2) * Res + i + k % 2) > 0.0f; }
					if (Land < 3) { continue; }
					const FIntPoint Ck = ChunkOf((i + 0.5) * Step, (j + 0.5) * Step);
					if (Core.Contains(Ck)) { continue; }
					const float X0 = i * Step + Ox, X1 = X0 + Step, Y0 = j * Step + Oy, Y1 = Y0 + Step, Z = -0.3f;
					TPair<FSecs, FSecs>& Chunk = Chunks.FindOrAdd(Ck);
					for (FSecs* Secs : { &Chunk.Key, &Chunk.Value })
					{
						FSec& S = Secs->FindOrAdd(Terrain);
						auto Add = [&S, Z](float x, float y)
						{
							return S.Add(FVector3f(x, y, Z), FVector3f(0, 0, 1), FVector3f(1, 0, 0), FVector2f(x, y), FVector2f::ZeroVector,
								FVector2f::ZeroVector, FVector4f(1, 1, 1, 1));
						};
						const int32 a = Add(X0, Y0), b = Add(X1, Y0), c = Add(X1, Y1), d = Add(X0, Y1);
						S.Tri(a, b, c, FVector3f(0, 0, 1));
						S.Tri(a, c, d, FVector3f(0, 0, 1));
					}
				}
			}
		}
		for (const auto& KV : Chunks)
		{
			FChunkMesh Mesh;
			Mesh.Key = KV.Key;
			for (const auto& Full : KV.Value.Key) { Mesh.Mats.AddUnique(Full.Key); }
			Mesh.Lods.Add(Describe(KV.Value.Key, Mesh.Mats));
			if (KV.Value.Value.Num()) { Mesh.Lods.Add(Describe(KV.Value.Value, Mesh.Mats)); }
			Out->Meshes.Add(MoveTemp(Mesh));
		}
		return Out;
	}

	// ------------------------------------------------------------------------------------------ the great bridges
	// Not in the tiles (Valdrada builds them in its web client): approximated here from their real positions and sizes.
	struct FSpan
	{
		double Lat, Lon, Bearing, Main, Side, Deck, Tower, Width;
		bool bStone;
	};
	static const FSpan Spans[] = {
		{ 40.70608, -73.99686, 132, 486, 284, 41, 84, 26, true },    // Brooklyn
		{ 40.70714, -73.99076, 156, 448, 221, 41, 102, 36, false },  // Manhattan
		{ 40.71361, -73.97237, 115, 488, 181, 41, 102, 36, false },  // Williamsburg
		{ 40.75690, -73.95440, 118, 360, 180, 40, 100, 30, false },  // Queensboro
		{ 40.60660, -74.04470, 82, 1298, 370, 70, 211, 31, false },  // Verrazzano-Narrows
		{ 40.85170, -73.95270, 282, 1067, 186, 66, 184, 36, false }, // George Washington
		{ 40.80060, -73.82930, 0, 701, 224, 45, 110, 23, false },    // Whitestone
	};

	static void Bridge(FSecs& Secs, const FSpan& B)
	{
		const FVector2D Mid((B.Lon - Lon0) * MLon - CX, -(B.Lat - Lat0) * MLat - CZ);
		const double A = FMath::DegreesToRadians(B.Bearing);
		const FVector2D D(FMath::Sin(A), -FMath::Cos(A)), S(-D.Y, D.X);
		auto At = [&](double Along, double Across, double Z) { const FVector2D P = Mid + D * Along + S * Across; return FVector(P.X, P.Y, Z); };
		const FVector4f Stone(0.27f, 0.2f, 0.14f, 1), Steel(B.bStone ? FVector4f(0.09f, 0.08f, 0.07f, 1) : FVector4f(0.11f, 0.17f, 0.2f, 1));
		const FVector4f Road(1, 1, 1, 1);
		const double Half = B.Main * 0.5, End = Half + B.Side, Ramp = B.Deck * 11.0, W = B.Width * 0.5;
		auto DeckZ = [&](double x) { return FMath::Abs(x) <= End ? B.Deck : B.Deck * FMath::Max(0.0, 1.0 - (FMath::Abs(x) - End) / Ramp); };
		for (double x = -End - Ramp; x < End + Ramp; x += 24.0)
		{
			const double x1 = FMath::Min(x + 24.0, End + Ramp);
			Beam(Secs.FindOrAdd(Asphalt), At(x, 0, DeckZ(x)), At(x1, 0, DeckZ(x1)), B.Width, 0.4, Road);
			for (const double Hand : { -W, W })
			{
				Beam(Secs.FindOrAdd(Metal), At(x, Hand, DeckZ(x) - 2.2), At(x1, Hand, DeckZ(x1) - 2.2), 0.6, 1.0, Steel);
				Beam(Secs.FindOrAdd(Metal), At(x, Hand, DeckZ(x) + 0.9), At(x1, Hand, DeckZ(x1) + 0.9), 0.25, 0.25, Steel);
				Beam(Secs.FindOrAdd(Metal), At(x, Hand, DeckZ(x) - 2.2), At(x1, Hand, DeckZ(x1) + 0.9), 0.2, 0.2, Steel);
			}
			if (FMath::Abs(x) > End && DeckZ(x) > 5.0 && FMath::Fmod(x + End + Ramp, 48.0) < 24.0)
			{
				Beam(Secs.FindOrAdd(Trim), At(x, 0, -0.5), At(x, 0, DeckZ(x) - 1.0), 3.0, 3.0, Stone);
			}
		}
		for (const double T : { -Half, Half })
		{
			if (B.bStone)
			{
				// granite tower with two pointed arches over the roadway
				for (const double Off : { -W - 2.0, 0.0, W + 2.0 })
				{
					Beam(Secs.FindOrAdd(Trim), At(T, Off, -6.0), At(T, Off, B.Tower - 14.0), 7.0, Off == 0.0 ? 4.0 : 6.0, Stone);
				}
				for (const double Off : { -W * 0.5 - 0.5, W * 0.5 + 0.5 })
				{
					const double Apex = B.Deck + 33.0, Shoulder = B.Deck + 20.0;
					Beam(Secs.FindOrAdd(Trim), At(T, Off - W * 0.5, Shoulder), At(T, Off, Apex), 6.5, 4.0, Stone);
					Beam(Secs.FindOrAdd(Trim), At(T, Off + W * 0.5, Shoulder), At(T, Off, Apex), 6.5, 4.0, Stone);
				}
				Beam(Secs.FindOrAdd(Trim), At(T, -W - 5.0, B.Tower - 8.0), At(T, W + 5.0, B.Tower - 8.0), 8.0, 13.0, Stone);
				Beam(Secs.FindOrAdd(Trim), At(T, -W - 6.0, B.Tower), At(T, W + 6.0, B.Tower), 9.5, 3.0, Stone);
				Beam(Secs.FindOrAdd(Trim), At(T, -W - 5.0, B.Deck - 5.0), At(T, W + 5.0, B.Deck - 5.0), 8.0, 6.0, Stone);
			}
			else
			{
				for (const double Off : { -W - 1.5, W + 1.5 })
				{
					Beam(Secs.FindOrAdd(Metal), At(T, Off, -3.0), At(T, Off, B.Tower), 5.0, 4.0, Steel);
				}
				for (const double Z : { B.Deck - 5.0, B.Deck + (B.Tower - B.Deck) * 0.5, B.Tower - 3.0 })
				{
					Beam(Secs.FindOrAdd(Metal), At(T, -W - 1.5, Z), At(T, W + 1.5, Z), 4.0, 4.0, Steel);
				}
			}
		}
		for (const double Hand : { -W, W })
		{
			auto Cable = [&](double x)
			{
				const double u = FMath::Abs(x);
				return u <= Half ? FMath::Lerp(B.Deck + 4.0, B.Tower - 2.0, FMath::Square(x / Half))
					: FMath::Lerp(B.Tower - 2.0, B.Deck + 1.0, (u - Half) / B.Side);
			};
			for (double x = -End; x < End - 0.1; x += 12.0)
			{
				const double x1 = FMath::Min(x + 12.0, End);
				Beam(Secs.FindOrAdd(Metal), At(x, Hand, Cable(x)), At(x1, Hand, Cable(x1)), 0.55, 0.55, Steel);
				Beam(Secs.FindOrAdd(Metal), At(x, Hand, B.Deck), At(x, Hand, Cable(x)), 0.14, 0.14, Steel);
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------- subsystem
using namespace FpvVd;

/** Logs game-thread work that would show as a hitch (Verbose: -LogCmds="LogTemp Verbose"). */
struct FVdTimer
{
	const TCHAR* What;
	const double Start = FPlatformTime::Seconds();
	~FVdTimer()
	{
		const double Ms = (FPlatformTime::Seconds() - Start) * 1000.0;
		if (Ms > 12.0) { UE_LOG(LogTemp, Verbose, TEXT("FPV stream slow: %s %.1f ms"), What, Ms); }
	}
};

static FString CacheDir() { return FPaths::ProjectSavedDir() / TEXT("Valdrada/cache"); }

bool UFpvValdradaStreamer::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && Super::ShouldCreateSubsystem(Outer);
}

TStatId UFpvValdradaStreamer::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFpvValdradaStreamer, STATGROUP_Tickables);
}

void UFpvValdradaStreamer::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (UWorld::RemovePIEPrefix(FPackageName::GetShortName(InWorld.GetMapName())) != TEXT("Manhattan")) { return; }
	bActive = true;
	FParse::Value(FCommandLine::Get(), TEXT("FpvStreamNear="), NearRadius);
	FParse::Value(FCommandLine::Get(), TEXT("FpvStreamFar="), FarRadius);

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Host = InWorld.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	USceneComponent* Root = NewObject<USceneComponent>(Host, TEXT("Root"));
	Root->SetMobility(EComponentMobility::Static);
	Host->SetRootComponent(Root);
	Root->RegisterComponent();

	TArray<FAssetData> Assets;
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	Registry.ScanPathsSynchronous({ TEXT("/Game/Environment/Valdrada/Trees") });
	Registry.GetAssetsByPath(TEXT("/Game/Environment/Valdrada/Trees"), Assets, true);
	for (const FAssetData& Asset : Assets)
	{
		if (Asset.AssetClassPath.GetAssetName() == TEXT("StaticMesh"))
		{
			if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.GetAsset())) { TreeMeshes.Add(Mesh); }
		}
	}
	// landmarks stand with or without the streamed tiles: the baked core leaves their lots empty
	StartLandmarks();
	bStream = !FParse::Param(FCommandLine::Get(), TEXT("FpvNoStream"));
	if (!bStream) { return; }
	AddWaterAndBridges();
	AddCentralPark();
	DressBakedCore();
	UE_LOG(LogTemp, Display, TEXT("FPV stream: %d tree species, %d bridges"), TreeMeshes.Num(), UE_ARRAY_COUNT(Spans));

	FString Spec;
	if (FParse::Value(FCommandLine::Get(), TEXT("FpvStreamFly="), Spec, false))
	{
		TArray<FString> P;
		Spec.ParseIntoArray(P, TEXT(","));
		for (const FString& V : P) { Fly.Add(FCString::Atof(*V)); }
	}
}

UMaterialInterface* UFpvValdradaStreamer::Material(int32 Id)
{
	if (const TObjectPtr<UMaterialInterface>* Found = Materials.Find(Id)) { return *Found; }
	const FString Path = FString::Printf(TEXT("/Game/Environment/Valdrada/Materials/%s.%s"), MatNames[Id], MatNames[Id]);
	UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, *Path);
	if (Id == Grass && M)
	{
		// the shared lawn material reads straw-yellow over a whole park
		UMaterialInstanceDynamic* Lawn = UMaterialInstanceDynamic::Create(M, this);
		Lawn->SetVectorParameterValue(TEXT("Tint"), FLinearColor(0.34f, 0.62f, 0.26f));
		M = Lawn;
	}
	Materials.Add(Id, M);
	return M;
}

UStaticMeshComponent* UFpvValdradaStreamer::AddMesh(const TArray<TSharedPtr<FMeshDescription>>& Lods, const TArray<int32>& Mats, bool bFar)
{
	UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(Host, NAME_None, RF_Transient);
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Comp, NAME_None, RF_Transient);
	for (const int32 Mat : Mats) { Mesh->GetStaticMaterials().Add(FStaticMaterial(Material(Mat), SlotName(Mat), SlotName(Mat))); }
	TArray<const FMeshDescription*> Descriptions;
	UStaticMesh::FBuildMeshDescriptionsParams Build;
	Build.bFastBuild = true;
	Build.bMarkPackageDirty = false;
	Build.bCommitMeshDescription = false;
	for (const TSharedPtr<FMeshDescription>& Lod : Lods)
	{
		Descriptions.Add(Lod.Get());
		UStaticMesh::FBuildMeshDescriptionsLODParams P;
		P.bUseFullPrecisionUVs = true;   // facade UVs are metres along the wall
		Build.PerLODOverrides.Add(P);
	}
	{
		const FVdTimer Timer{ TEXT("mesh build") };
		Mesh->BuildFromMeshDescriptions(Descriptions, Build);
	}
	if (Lods.Num() > 1 && Mesh->GetRenderData())
	{
		Mesh->GetRenderData()->ScreenSize[0].Default = 1.0f;
		Mesh->GetRenderData()->ScreenSize[1].Default = 0.22f;
	}
	Comp->SetMobility(EComponentMobility::Static);
	Comp->SetStaticMesh(Mesh);
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Comp->bAffectDistanceFieldLighting = false;
	Comp->SetCastShadow(!bFar);
	Comp->SetupAttachment(Host->GetRootComponent());
	Comp->RegisterComponent();
	return Comp;
}

void UFpvValdradaStreamer::AddWaterAndBridges()
{
	// one sheet at river level; all land sits above it
	FSecs Sheet;
	const FVector4f Deep(0.012f, 0.03f, 0.045f, 1);
	for (int32 i = -12; i < 12; ++i)
	{
		for (int32 j = -12; j < 12; ++j)
		{
			const float X0 = i * 2500.0f, Y0 = j * 2500.0f + 8000.0f, Z = -1.9f;
			Quad(Sheet.FindOrAdd(Metal), FVector3f(X0, Y0, Z), FVector3f(X0 + 2500.0f, Y0, Z), FVector3f(X0 + 2500.0f, Y0 + 2500.0f, Z),
				FVector3f(X0, Y0 + 2500.0f, Z), FVector3f(0, 0, 1), Deep);
		}
	}
	TArray<int32> Mats;
	TArray<TSharedPtr<FMeshDescription>> Lods = { Describe(Sheet, Mats) };
	Water = AddMesh(Lods, Mats, true);
	if (UMaterialInstanceDynamic* Mid = Water->CreateDynamicMaterialInstance(0))
	{
		Mid->SetScalarParameterValue(TEXT("Rough"), 0.12f);
		Mid->SetScalarParameterValue(TEXT("Metal"), 0.55f);
	}
	// the sheet is solid: a splash is a crash
	const double E = 3000000.0;
	AddCollision({ FVector(-E, -E, -190), FVector(E, -E, -190), FVector(E, E, -190), FVector(-E, E, -190) }, { 0, 1, 2, 0, 2, 3 });

	for (const FSpan& Span : Spans)
	{
		FSecs Secs;
		Bridge(Secs, Span);
		TArray<int32> BridgeMats;
		TArray<TSharedPtr<FMeshDescription>> BridgeLods = { Describe(Secs, BridgeMats) };
		UStaticMeshComponent* Comp = AddMesh(BridgeLods, BridgeMats, false);
		TArray<FVector> P;
		TArray<int32> I;
		for (const auto& KV : Secs)
		{
			const int32 First = P.Num();
			for (const FVector3f& V : KV.Value.P) { P.Add(FVector(V)); }
			for (const int32 Index : KV.Value.I) { I.Add(First + Index); }
		}
		AddCollision(P, I);
	}
}

// Central Park's 17k trees and its lakes (Content/WarData/ValdradaPark.txt, from Tools/valdrada/export_park.mjs).
void UFpvValdradaStreamer::AddCentralPark()
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *(FPaths::ProjectContentDir() / TEXT("WarData/ValdradaPark.txt")))) { return; }
	TArray<TArray<TArray<FVector2D>>> Bodies;
	FSecs Lawn;
	for (const FString& Line : Lines)
	{
		TArray<FString> P;
		Line.ParseIntoArrayWS(P);
		if (P.Num() < 4) { continue; }
		if (P[0] == TEXT("T"))
		{
			const double X = FCString::Atod(*P[1]), Z = FCString::Atod(*P[2]);
			const FVector4f Tree(X - CX, Z - CZ, FCString::Atof(*P[3]), 0.0f);
			ParkTrees.FindOrAdd(FIntPoint(FMath::FloorToInt32(X / Tile), FMath::FloorToInt32(Z / Tile))).Add(Tree);
			continue;
		}
		TArray<FVector2D> Ring;
		if (P[0] == TEXT("L"))
		{
			for (int32 i = 1; i + 1 < P.Num(); i += 2) { Ring.Emplace(FCString::Atod(*P[i]) - CX, FCString::Atod(*P[i + 1]) - CZ); }
			// under the near tiles' ground, over the far field's bare terrain
			RoofFill(Lawn.FindOrAdd(Grass), { Ring }, -0.22, FVector4f(1, 1, 1, 1));
			continue;
		}
		for (int32 i = 1; i + 1 < P.Num(); i += 2) { Ring.Emplace(FCString::Atod(*P[i]) - CX, FCString::Atod(*P[i + 1]) - CZ); }
		if (P[0] == TEXT("W")) { Bodies.Add({ Ring }); }
		else if (Bodies.Num()) { Bodies.Last().Add(Ring); }
	}
	UE_LOG(LogTemp, Display, TEXT("FPV stream: Central Park %d lines, %d tree tiles, %d water bodies"), Lines.Num(), ParkTrees.Num(), Bodies.Num());
	FSecs Secs;
	for (const TArray<TArray<FVector2D>>& Rings : Bodies)
	{
		RoofFill(Secs.FindOrAdd(Metal), Rings, 0.17, FVector4f(0.012f, 0.032f, 0.03f, 1.0f));
	}
	if (Lawn.Num())
	{
		TArray<int32> LawnMats;
		TArray<TSharedPtr<FMeshDescription>> LawnLods = { Describe(Lawn, LawnMats) };
		AddMesh(LawnLods, LawnMats, true);
	}
	if (!Secs.Num()) { return; }
	TArray<int32> Mats;
	TArray<TSharedPtr<FMeshDescription>> Lods = { Describe(Secs, Mats) };
	UStaticMeshComponent* Lakes = AddMesh(Lods, Mats, true);
	if (UMaterialInstanceDynamic* Mid = Lakes->CreateDynamicMaterialInstance(0))
	{
		Mid->SetScalarParameterValue(TEXT("Rough"), 0.1f);
		Mid->SetScalarParameterValue(TEXT("Metal"), 0.55f);
	}
}

void UFpvValdradaStreamer::Fetch(const FString& Url, const FString& File, TFunction<void()> Done)
{
	Fetching.Add(File);
	++InFlight;
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(Url);
	Req->SetVerb(TEXT("GET"));
	Req->SetTimeout(120.0f);
	TWeakObjectPtr<UFpvValdradaStreamer> Weak(this);
	Req->OnProcessRequestComplete().BindLambda([Weak, File, Done](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		UFpvValdradaStreamer* Self = Weak.Get();
		if (!Self) { return; }
		Self->Fetching.Remove(File);
		--Self->InFlight;
		const int32 Code = bOk && Response ? Response->GetResponseCode() : 0;
		if (Code == 200 && FFileHelper::SaveArrayToFile(Response->GetContent(), *(File + TEXT(".part"))))
		{
			IFileManager::Get().Move(*File, *(File + TEXT(".part")));
			if (Done) { Done(); }
		}
		else if (Code == 404)
		{
			FFileHelper::SaveStringToFile(TEXT(""), *File);   // not published: remember that
		}
		else
		{
			Self->Failed.Add(File, 20.0f);
			UE_LOG(LogTemp, Warning, TEXT("FPV stream: fetch failed (%d) %s"), Code, *File);
		}
	});
	Req->ProcessRequest();
}

/** True once File is in the cache; starts the download otherwise (at most six at a time). */
bool UFpvValdradaStreamer::Ensure(const FString& Url, const FString& File)
{
	if (FPaths::FileExists(File)) { return true; }
	if (!Fetching.Contains(File) && !Failed.Contains(File) && InFlight < 6) { Fetch(Url, File, nullptr); }
	return false;
}

bool UFpvValdradaStreamer::LoadManifest()
{
	if (TileFiles.Num()) { return true; }
	const FString File = CacheDir() / TEXT("tiles/manifest.json");
	if (!Ensure(FString(BaseUrl) + TEXT("manifest.json"), File)) { return false; }
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *File) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root)
	{
		return false;
	}
	for (const TCHAR* Field : { TEXT("tiles"), TEXT("macros") })
	{
		TMap<FIntPoint, FString>& Out = FString(Field) == TEXT("tiles") ? TileFiles : MacroFiles;
		for (const auto& KV : Root->GetObjectField(Field)->Values)
		{
			FString X, Z;
			if (FString(KV.Key).Split(TEXT("_"), &X, &Z))
			{
				Out.Add(FIntPoint(FCString::Atoi(*X), FCString::Atoi(*Z)), KV.Value->AsObject()->GetStringField(TEXT("f")));
			}
		}
	}
	UE_LOG(LogTemp, Display, TEXT("FPV stream: %d tiles, %d far macros"), TileFiles.Num(), MacroFiles.Num());
	return TileFiles.Num() > 0;
}

static bool InCore(FIntPoint K) { return K.X >= -3 && K.X <= 0 && K.Y >= 3 && K.Y <= 7; }

void UFpvValdradaStreamer::Request(FIntPoint Key, bool bMacro)
{
	FItem& Item = (bMacro ? Macros : Tiles).FindOrAdd(Key);
	if (Item.State == FItem::EState::Building || Item.State == FItem::EState::Ready || Item.State == FItem::EState::Missing) { return; }
	const FString& Name = (bMacro ? MacroFiles : TileFiles).FindChecked(Key);
	const FString File = CacheDir() / (bMacro ? TEXT("macros") : TEXT("tiles")) / Name;
	bool bHave = Ensure(FString(BaseUrl) + Name, File);
	FString M64;
	if (!bMacro)
	{
		const FString Json = FString::Printf(TEXT("t_%d_%d.json"), Key.X, Key.Y);
		M64 = CacheDir() / TEXT("vddata/m64") / Json;
		// measured roof levels are a bonus: do not wait for one that failed
		if (!Ensure(FString(M64Url) + Json, M64) && !Failed.Contains(M64)) { bHave = false; }
	}
	Item.State = FItem::EState::Fetching;
	if (!bHave) { return; }
	int32 Building = 0;
	for (const auto& KV : Tiles) { Building += KV.Value.State == FItem::EState::Building; }
	for (const auto& KV : Macros) { Building += KV.Value.State == FItem::EState::Building; }
	if (Building >= 4) { return; }
	Item.State = FItem::EState::Building;
	if (bMacro)
	{
		TSet<FIntPoint> Core;
		for (int32 X = -3; X <= 0; ++X) { for (int32 Z = 3; Z <= 7; ++Z) { Core.Add(FIntPoint(X, Z)); } }
		Item.Future = Async(EAsyncExecution::ThreadPool, [File, Key, Core, Rings = LandmarkRings]() { return BuildMacro(File, Key, Core, Rings); });
	}
	else
	{
		Item.Future = Async(EAsyncExecution::ThreadPool, [File, M64, Key, Skip = LandmarkSkip.FindRef(Key), Keep = LandmarkKeep.FindRef(Key)]()
			{ return BuildTile(File, M64, Key, Skip, Keep); });
	}
}

void UFpvValdradaStreamer::RefreshFarVisibility(FIntPoint Key)
{
	if (const TObjectPtr<UStaticMeshComponent>* Far = FarChunks.Find(Key))
	{
		(*Far)->SetVisibility(!NearChunks.Contains(Key)
			|| NearQueue.ContainsByPredicate([Key](const TSharedPtr<FChunkMesh>& M) { return M->Key == Key; }));
	}
}

void UFpvValdradaStreamer::Commit(FIntPoint Key, bool bMacro)
{
	const FVdTimer Timer{ bMacro ? TEXT("commit macro") : TEXT("commit tile") };
	FItem& Item = (bMacro ? Macros : Tiles).FindChecked(Key);
	TSharedPtr<FBuilt> Built = Item.Future.Get();
	Item.Future = {};
	if (!Built)
	{
		// a truncated or corrupt cache file: fetch it again next session
		Item.State = FItem::EState::Missing;
		const FString Name = (bMacro ? MacroFiles : TileFiles).FindChecked(Key);
		IFileManager::Get().Delete(*(CacheDir() / (bMacro ? TEXT("macros") : TEXT("tiles")) / Name));
		return;
	}
	Item.State = FItem::EState::Ready;
	if (bMacro)
	{
		for (FChunkMesh& Mesh : Built->Meshes) { FarQueue.Add(MakeShared<FChunkMesh>(MoveTemp(Mesh))); }
		if (!bBakedHidden) { HideBakedSkyline(); }
		return;
	}
	Item.Built = Built;
	PlantPark(Key, Built->Trees, Built->ColP, Built->ColI);
	FFpvVdChunk& Chunk = NearChunks.Add(Key);
	for (FChunkMesh& Mesh : Built->Meshes) { NearQueue.Add(MakeShared<FChunkMesh>(MoveTemp(Mesh))); }
	Built->Meshes.Empty();
	int32 NumBoxes = 0, NumFine = 0;
	for (const auto& KV : Built->Boxes) { NumBoxes += KV.Value.Num(); NumFine += KeyLod(KV.Key) == LodFine ? KV.Value.Num() : 0; }
	// big pieces first, so the silhouettes arrive with the walls
	for (const ELod Lod : { LodBig, LodMid })
	{
		for (const auto& KV : Built->Boxes) { if (KeyLod(KV.Key) == Lod) { QueueBoxes(Key, KV.Key, KV.Value.Num()); } }
	}
	AddTrees(Built->Trees, Chunk);
	Streets.Append(Built->Streets);
	Built->Streets.Empty();
	Built->Trees.Empty();
	UE_LOG(LogTemp, Verbose, TEXT("FPV stream: tile %d,%d, %d buildings, %d relief boxes (%d fine)"), Key.X, Key.Y, Built->Buildings, NumBoxes, NumFine);
}

void UFpvValdradaStreamer::PlantPark(FIntPoint Key, TArray<FTree>& Trees, TArray<FVector>& ColP, TArray<int32>& ColI) const
{
	const TArray<FVector4f>* Park = ParkTrees.Find(Key);
	if (!Park) { return; }
	FSec Trunks;
	for (int32 i = 0; i < Park->Num(); ++i)
	{
		const FVector4f& P = (*Park)[i];
		FTree T;
		T.Pos = FVector(P.X, P.Y, 0.1) * 100.0;
		T.Yaw = (i * 137) % 360;
		T.Height = FMath::Clamp(P.Z, 4.0f, 24.0f);
		T.Species = i * 7;
		Trees.Add(T);
		Prism(Trunks, FVector2D(P.X, P.Y), 0.2, 4, 0.0, 3.0, FVector4f(1, 1, 1, 1));
	}
	const int32 First = ColP.Num();
	for (const FVector3f& V : Trunks.P) { ColP.Add(FVector(V)); }
	for (const int32 I : Trunks.I) { ColI.Add(First + I); }
}

void UFpvValdradaStreamer::AddTrees(const TArray<FTree>& Planted, FFpvVdChunk& Chunk)
{
	if (!TreeMeshes.Num()) { return; }
	TMap<int32, TArray<FTransform>> ByMesh;
	for (const FTree& T : Planted)
	{
		const int32 Pick = T.Species % TreeMeshes.Num();
		const double S = T.Height * 100.0 / FMath::Max(100.0, TreeMeshes[Pick]->GetBoundingBox().GetSize().Z);
		ByMesh.FindOrAdd(Pick).Add(FTransform(FRotator(0.0, T.Yaw, 0.0), T.Pos, FVector(S)));
	}
	for (const auto& KV : ByMesh)
	{
		UInstancedStaticMeshComponent* Trees = NewObject<UInstancedStaticMeshComponent>(Host, NAME_None, RF_Transient);
		Trees->SetStaticMesh(TreeMeshes[KV.Key]);
		Trees->SetMobility(EComponentMobility::Static);
		Trees->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Trees->bAffectDistanceFieldLighting = false;
		Trees->SetCullDistances(150000, 180000);
		Trees->SetupAttachment(Host->GetRootComponent());
		Trees->RegisterComponent();
		Trees->AddInstances(KV.Value, false, true);
		Chunk.Parts.Add(Trees);
	}
}

// The baked Midtown tiles keep their meshes; they get the park's trees south of 65th St and the same lawn colour.
void UFpvValdradaStreamer::DressBakedCore()
{
	for (int32 X = -3; X <= 0; ++X)
	{
		for (int32 Z = 3; Z <= 7; ++Z)
		{
			TArray<FTree> Planted;
			TArray<FVector> ColP;
			TArray<int32> ColI;
			PlantPark(FIntPoint(X, Z), Planted, ColP, ColI);
			if (!Planted.Num()) { continue; }
			FFpvVdChunk& Chunk = CoreDressing.AddDefaulted_GetRef();
			AddTrees(Planted, Chunk);
			Chunk.Collision = AddCollision(ColP, ColI);
		}
	}
	UMaterialInterface* Lawn = Material(Grass);
	for (TActorIterator<AStaticMeshActor> It(GetWorld()); It; ++It)
	{
		UStaticMeshComponent* Comp = It->GetStaticMeshComponent();
		for (int32 i = 0; i < Comp->GetNumMaterials(); ++i)
		{
			const UMaterialInterface* M = Comp->GetMaterial(i);
			if (M && M->GetName() == MatNames[Grass]) { Comp->SetMaterial(i, Lawn); }
		}
	}
}

void UFpvValdradaStreamer::StartLandmarks()
{
	FString Text;
	TSharedPtr<FJsonObject> Index;
	if (!FFileHelper::LoadFileToString(Text, *(LandmarkDir() / TEXT("index.json")))
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Index) || !Index)
	{
		UE_LOG(LogTemp, Warning, TEXT("FPV stream: no landmark data"));
		return;
	}
	// which compiled records a landmark replaces (skip) or decorates, and the lots it covers
	auto Records = [&Index](const TCHAR* Field, TMap<FIntPoint, TSet<int32>>& Out)
	{
		for (const auto& KV : Index->GetObjectField(Field)->Values)
		{
			FString X, Z;
			if (!FString(KV.Key).Split(TEXT("_"), &X, &Z)) { continue; }
			TSet<int32>& Set = Out.Add(FIntPoint(FCString::Atoi(*X), FCString::Atoi(*Z)));
			for (const TSharedPtr<FJsonValue>& V : KV.Value->AsArray()) { Set.Add(static_cast<int32>(V->AsNumber())); }
		}
	};
	Records(TEXT("skip"), LandmarkSkip);
	Records(TEXT("nom64"), LandmarkKeep);
	for (const TSharedPtr<FJsonValue>& V : Index->GetArrayField(TEXT("rings")))
	{
		const TArray<TSharedPtr<FJsonValue>>& N = V->AsArray();
		TArray<FVector2D>& R = LandmarkRings.AddDefaulted_GetRef();
		for (int32 i = 0; i + 1 < N.Num(); i += 2) { R.Emplace(N[i]->AsNumber(), N[i + 1]->AsNumber()); }
	}
	LandmarkIndex = Index;
	FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	LandmarkFuture = Async(EAsyncExecution::ThreadPool, [Index]() { return LoadLandmarks(Index); });
}

bool UFpvValdradaStreamer::LandmarksBusy() const
{
	return LandmarkFuture.IsValid() || (Landmarks && LandmarkNext < Landmarks->List.Num());
}

/** Game thread: the textures and materials once the data is in, then one landmark mesh a frame. */
void UFpvValdradaStreamer::TickLandmarks()
{
	if (LandmarkFuture.IsValid())
	{
		if (!LandmarkFuture.IsReady()) { return; }
		Landmarks = LandmarkFuture.Get();
		LandmarkFuture = {};
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Environment/Valdrada/Materials/M_VD_Landmark.M_VD_Landmark"));
		if (!Base)
		{
			UE_LOG(LogTemp, Error, TEXT("FPV stream: M_VD_Landmark is missing (run Tools/valdrada/run_pipeline.ps1)"));
			Landmarks.Reset();
			return;
		}
		FImage White;
		White.Init(1, 1, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		FMemory::Memset(White.RawData.GetData(), 255, White.RawData.Num());
		UTexture2D* Blank = MakeTexture({ White }, true);
		UTexture2D* BlankMask = MakeTexture({ White }, false);
		LandmarkTextures.Add(Blank);
		LandmarkTextures.Add(BlankMask);
		TMap<FString, UTexture2D*> Made;
		auto Texture = [&](const FString& Name, bool bSrgb, UTexture2D* Fallback) -> UTexture2D*
		{
			if (Name.IsEmpty()) { return Fallback; }
			const FString Id = Name + (bSrgb ? TEXT("s") : TEXT("l"));
			if (UTexture2D** Found = Made.Find(Id)) { return *Found; }
			UTexture2D* T = MakeTexture(Landmarks->Textures.FindRef(Name), bSrgb);
			if (!T) { T = Fallback; }
			LandmarkTextures.Add(T);
			Made.Add(Id, T);
			return T;
		};
		const TArray<TSharedPtr<FJsonValue>>& List = LandmarkIndex->GetArrayField(TEXT("materials"));
		for (int32 i = 0; i < List.Num(); ++i)
		{
			const TSharedPtr<FJsonObject> O = List[i]->AsObject();
			UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, this);
			M->SetTextureParameterValue(TEXT("Albedo"), Texture(O->GetStringField(TEXT("tex")), true, Blank));
			M->SetTextureParameterValue(TEXT("ORM"), Texture(O->GetStringField(TEXT("orm")), false, BlankMask));
			M->SetScalarParameterValue(TEXT("Rough"), O->GetNumberField(TEXT("rough")));
			M->SetScalarParameterValue(TEXT("Metal"), O->GetNumberField(TEXT("metal")));
			Materials.Add(Num + i, M);
		}
		Landmarks->Textures.Empty();
		return;
	}
	if (!Landmarks) { return; }
	if (LandmarkNext < Landmarks->List.Num())
	{
		FLandmark& L = Landmarks->List[LandmarkNext++];
		UStaticMeshComponent* Comp = AddMesh(L.Lods, L.Mats, false);
		if (L.Lods.Num() > 1 && Comp->GetStaticMesh()->GetRenderData())
		{
			Comp->GetStaticMesh()->GetRenderData()->ScreenSize[1].Default = 0.3f;
			Comp->MarkRenderStateDirty();
		}
		L.Lods.Empty();
		LandmarkCollision.Add(nullptr);
		if (LandmarkNext == Landmarks->List.Num()) { UE_LOG(LogTemp, Display, TEXT("FPV stream: %d landmarks up"), LandmarkNext); }
	}
	if (const APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (PC->PlayerCameraManager) { TickLandmarkCollision(PC->PlayerCameraManager->GetCameraLocation() / 100.0); }
	}
}

/** Collision follows the quad, one landmark a frame. */
void UFpvValdradaStreamer::TickLandmarkCollision(const FVector& Camera)
{
	for (int32 i = 0; i < LandmarkCollision.Num(); ++i)
	{
		const FLandmark& L = Landmarks->List[i];
		const double D = FMath::Sqrt(L.Bounds.ComputeSquaredDistanceToPoint(Camera));
		if (D < 300.0 && !LandmarkCollision[i] && L.ColI.Num())
		{
			LandmarkCollision[i] = AddCollision(L.ColP, L.ColI);
			return;
		}
		if (D > 600.0 && LandmarkCollision[i])
		{
			LandmarkCollision[i]->DestroyComponent();
			LandmarkCollision[i] = nullptr;
		}
	}
}

UProceduralMeshComponent* UFpvValdradaStreamer::AddCollision(const TArray<FVector>& P, const TArray<int32>& I)
{
	const FVdTimer Timer{ TEXT("collision") };
	UProceduralMeshComponent* C = NewObject<UProceduralMeshComponent>(Host, NAME_None, RF_Transient);
	C->bUseAsyncCooking = true;
	C->SetupAttachment(Host->GetRootComponent());
	C->RegisterComponent();
	C->SetCollisionProfileName(TEXT("BlockAll"));
	C->CreateMeshSection(0, P, I, {}, {}, {}, {}, true);
	C->SetVisibility(false);
	return C;
}

void UFpvValdradaStreamer::SetCollision(FIntPoint Key, bool bOn)
{
	FFpvVdChunk* Chunk = NearChunks.Find(Key);
	const FItem* Item = Tiles.Find(Key);
	if (!Chunk || !Item || !Item->Built || bOn == (Chunk->Collision != nullptr)) { return; }
	if (!bOn)
	{
		Chunk->Collision->DestroyComponent();
		Chunk->Collision = nullptr;
		return;
	}
	Chunk->Collision = AddCollision(Item->Built->ColP, Item->Built->ColI);
}

static constexpr int32 BoxSlice = 4000;

/** -FpvRelief=0 none, 1 no sills, 2 everything; -FpvReliefShadow=0 none, 1 big pieces, 2 big and mid. */
static int32 ReliefArg(const TCHAR* Name, int32 Default)
{
	int32 V = Default;
	FParse::Value(FCommandLine::Get(), Name, V);
	return V;
}

// Facade relief: one unit box per (material, colour), instanced; distance culled per instance.
UStaticMesh* UFpvValdradaStreamer::BoxMesh(uint32 Box)
{
	const uint32 Look = Box & 0xFFFFF;
	if (const TObjectPtr<UStaticMesh>* Found = BoxMeshes.Find(Look)) { return *Found; }
	const FVector4f Col = KeyColour(Look);
	const int32 Mat = KeyMat(Look);
	FSecs Secs;
	FSec& S = Secs.Add(Mat);
	auto V = [](float X, float Y, float Z) { return FVector3f(X * 0.5f, Y * 0.5f, Z * 0.5f); };
	// no +Y face: that side is against the wall
	Quad(S, V(-1, -1, -1), V(1, -1, -1), V(1, -1, 1), V(-1, -1, 1), FVector3f(0, -1, 0), Col);
	Quad(S, V(-1, -1, 1), V(1, -1, 1), V(1, 1, 1), V(-1, 1, 1), FVector3f(0, 0, 1), Col);
	Quad(S, V(-1, 1, -1), V(1, 1, -1), V(1, -1, -1), V(-1, -1, -1), FVector3f(0, 0, -1), Col);
	Quad(S, V(1, -1, -1), V(1, 1, -1), V(1, 1, 1), V(1, -1, 1), FVector3f(1, 0, 0), Col);
	Quad(S, V(-1, 1, -1), V(-1, -1, -1), V(-1, -1, 1), V(-1, 1, 1), FVector3f(-1, 0, 0), Col);

	UStaticMesh* Mesh = NewObject<UStaticMesh>(Host, NAME_None, RF_Transient);
	TArray<int32> Mats;
	const TSharedPtr<FMeshDescription> Md = Describe(Secs, Mats);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Material(Mat), SlotName(Mat), SlotName(Mat)));
	UStaticMesh::FBuildMeshDescriptionsParams Build;
	Build.bFastBuild = true;
	Build.bMarkPackageDirty = false;
	Build.bCommitMeshDescription = false;
	Mesh->BuildFromMeshDescriptions({ Md.Get() }, Build);
	BoxMeshes.Add(Look, Mesh);
	return Mesh;
}

USceneComponent* UFpvValdradaStreamer::AddBoxes(uint32 Box, const TArray<FTransform>& At)
{
	static const int32 CullEnd[NumLod] = { 38000, 85000, 170000 };
	const ELod Lod = KeyLod(Box);
	UInstancedStaticMeshComponent* Comp = NewObject<UInstancedStaticMeshComponent>(Host, NAME_None, RF_Transient);
	Comp->SetStaticMesh(BoxMesh(Box));
	Comp->SetMobility(EComponentMobility::Static);
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Comp->bAffectDistanceFieldLighting = false;
	Comp->bAffectDynamicIndirectLighting = false;
	Comp->SetVisibleInRayTracing(false);
	static const int32 Shadows = ReliefArg(TEXT("FpvReliefShadow="), 1);
	Comp->SetCastShadow((Lod == LodBig && Shadows > 0) || (Lod == LodMid && Shadows > 1));
	Comp->SetCullDistances(CullEnd[Lod] * 9 / 10, CullEnd[Lod]);
	Comp->SetupAttachment(Host->GetRootComponent());
	Comp->AddInstances(At, false, false);
	Comp->RegisterComponent();
	return Comp;
}

/** The finest relief (sills, lintels, dentils) only exists on tiles near the camera. */
void UFpvValdradaStreamer::SetFine(FIntPoint Key, bool bOn)
{
	FFpvVdChunk* Chunk = NearChunks.Find(Key);
	const FItem* Item = Tiles.Find(Key);
	if (!Chunk || !Item || !Item->Built || bOn == Chunk->bFine) { return; }
	Chunk->bFine = bOn;
	if (bOn)
	{
		for (const auto& KV : Item->Built->Boxes)
		{
			if (KeyLod(KV.Key) == LodFine) { QueueBoxes(Key, KV.Key, KV.Value.Num()); }
		}
		return;
	}
	BoxQueue.RemoveAll([Key](const FFpvVdBoxes& E) { return E.Tile == Key && KeyLod(E.Box) == LodFine; });
	for (USceneComponent* Part : Chunk->Fine) { if (Part) { Part->DestroyComponent(); } }
	Chunk->Fine.Empty();
}

void UFpvValdradaStreamer::QueueBoxes(FIntPoint Key, uint32 Box, int32 Num)
{
	for (int32 Start = 0; Start < Num; Start += BoxSlice) { BoxQueue.Add({ Key, Box, Start }); }
}

/** Instances upload after the tile meshes, a bounded number a frame. */
void UFpvValdradaStreamer::UploadBoxes(int32 Budget)
{
	const FVdTimer Timer{ TEXT("boxes") };
	static const int32 Level = ReliefArg(TEXT("FpvRelief="), 2);
	while (BoxQueue.Num() && Budget > 0)
	{
		const FFpvVdBoxes Next = BoxQueue[0];
		BoxQueue.RemoveAt(0);
		FFpvVdChunk* Chunk = NearChunks.Find(Next.Tile);
		const FItem* Item = Tiles.Find(Next.Tile);
		const TArray<FTransform>* At = Item && Item->Built ? Item->Built->Boxes.Find(Next.Box) : nullptr;
		if (!Chunk || !At || Next.Start >= At->Num() || Level == 0 || (Level == 1 && KeyLod(Next.Box) == LodFine)) { continue; }
		const int32 Num = FMath::Min(BoxSlice, At->Num() - Next.Start);
		(KeyLod(Next.Box) == LodFine ? Chunk->Fine : Chunk->Parts).Add(AddBoxes(Next.Box,
			Num == At->Num() ? *At : TArray<FTransform>(At->GetData() + Next.Start, Num)));
		Budget -= Num + 500;
	}
}

void UFpvValdradaStreamer::Drop(FIntPoint Key)
{
	const FVdTimer Timer{ TEXT("drop") };
	if (FFpvVdChunk* Chunk = NearChunks.Find(Key))
	{
		for (USceneComponent* Part : Chunk->Parts) { if (Part) { Part->DestroyComponent(); } }
		for (USceneComponent* Part : Chunk->Fine) { if (Part) { Part->DestroyComponent(); } }
		if (Chunk->Collision) { Chunk->Collision->DestroyComponent(); }
		NearChunks.Remove(Key);
	}
	Tiles.Remove(Key);
	NearQueue.RemoveAll([Key](const TSharedPtr<FChunkMesh>& M) { return M->Key == Key; });
	BoxQueue.RemoveAll([Key](const FFpvVdBoxes& E) { return E.Tile == Key; });
	RefreshFarVisibility(Key);
}

void UFpvValdradaStreamer::HideBakedSkyline()
{
	// the baked far ring is replaced by streamed tiles
	bBakedHidden = true;
	for (TActorIterator<AStaticMeshActor> It(GetWorld()); It; ++It)
	{
		const UStaticMesh* Mesh = It->GetStaticMeshComponent()->GetStaticMesh();
		if (Mesh && Mesh->GetPathName().Contains(TEXT("/Valdrada/City/far_")))
		{
			It->SetActorHiddenInGame(true);
		}
	}
}

void UFpvValdradaStreamer::TickFlyTest(float DeltaTime)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (Fly.Num() < 6 || !PC) { return; }
	if (!FlyCamera)
	{
		FlyCamera = GetWorld()->SpawnActor<ACameraActor>(FVector(Fly[0], Fly[1], Fly[4]) * 100.0, FRotator::ZeroRotator);
	}
	const FVector A(Fly[0], Fly[1], Fly[4]), B(Fly[2], Fly[3], Fly[4]);
	const double Length = FVector::Dist(A, B);
	// wait for the start to load, then fly
	if (FlyTime > 0.0f || !bBusy)
	{
		FlyTime += FMath::Min(DeltaTime, 0.1f);
		FlyFrames.Add(FApp::GetDeltaTime() * 1000.0);
		if (FlyFrames.Last() > 60.0f) { UE_LOG(LogTemp, Verbose, TEXT("FPV stream hitch: %.0f ms at %.1f s"), FlyFrames.Last(), FlyTime); }
	}
	const FVector P = FMath::Lerp(A, B, FMath::Min(1.0, FlyTime * Fly[5] / Length));
	FlyCamera->SetActorLocationAndRotation(P * 100.0, ((B - A).Rotation() + FRotator(-10, 0, 0)));
	PC->SetViewTarget(FlyCamera);
	if (FlyTime * Fly[5] >= Length && FlyFrames.Num() > 10)
	{
		FlyFrames.Sort();
		double Sum = 0.0;
		for (const float F : FlyFrames) { Sum += F; }
		const int32 N = FlyFrames.Num();
		UE_LOG(LogTemp, Display, TEXT("FPV stream fly: %d frames, avg %.2f ms, p50 %.2f, p95 %.2f, p99 %.2f, max %.1f"),
			N, Sum / N, FlyFrames[N / 2], FlyFrames[N * 95 / 100], FlyFrames[N * 99 / 100], FlyFrames.Last());
		Fly.Reset();
		FPlatformMisc::RequestExit(false);
	}
}

void UFpvValdradaStreamer::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!bActive) { return; }
	const FVdTimer Timer{ TEXT("tick") };
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	TickLandmarks();
	if (!bStream)
	{
		bBusy = LandmarksBusy();
		return;
	}
	if (!PC || !PC->PlayerCameraManager || !LoadManifest()) { return; }

	for (auto It = Failed.CreateIterator(); It; ++It)
	{
		It.Value() -= DeltaTime;
		if (It.Value() <= 0.0f) { It.RemoveCurrent(); }
	}
	TickFlyTest(DeltaTime);

	const FVector Cam = PC->PlayerCameraManager->GetCameraLocation() / 100.0;
	const FVector2D Here(Cam.X + CX, Cam.Y + CZ);   // tile frame
	auto Distance = [&Here](FIntPoint K, double Size)
	{
		const double Dx = FMath::Max3(K.X * Size - Here.X, 0.0, Here.X - (K.X + 1) * Size);
		const double Dy = FMath::Max3(K.Y * Size - Here.Y, 0.0, Here.Y - (K.Y + 1) * Size);
		return FMath::Sqrt(Dx * Dx + Dy * Dy);
	};

	// finished builds: one mesh upload a frame keeps the hitches short
	bool bCommitted = false;
	for (const bool bMacro : { false, true })
	{
		TArray<FIntPoint> Done;
		for (const auto& KV : bMacro ? Macros : Tiles)
		{
			if (KV.Value.State == FItem::EState::Building && KV.Value.Future.IsReady()) { Done.Add(KV.Key); }
		}
		Done.Sort([&](const FIntPoint& A, const FIntPoint& B) { return Distance(A, bMacro ? Tile * 4 : Tile) < Distance(B, bMacro ? Tile * 4 : Tile); });
		if (Done.Num() && !bCommitted)
		{
			Commit(Done[0], bMacro);
			bCommitted = true;
		}
	}

	if (!bCommitted && NearQueue.Num())
	{
		const TSharedPtr<FChunkMesh> Mesh = NearQueue[0];
		NearQueue.RemoveAt(0);
		NearChunks.FindChecked(Mesh->Key).Parts.Add(AddMesh(Mesh->Lods, Mesh->Mats, false));
		RefreshFarVisibility(Mesh->Key);
		bCommitted = true;
	}

	if (!bCommitted && BoxQueue.Num())
	{
		UploadBoxes(10000);
		bCommitted = true;
	}

	// far chunks upload one a frame (two while there is nothing else to do)
	for (int32 n = bCommitted ? 1 : 2; n > 0 && FarQueue.Num(); --n)
	{
		const TSharedPtr<FChunkMesh> Mesh = FarQueue[0];
		FarQueue.RemoveAt(0);
		FarChunks.Add(Mesh->Key, AddMesh(Mesh->Lods, Mesh->Mats, true));
		RefreshFarVisibility(Mesh->Key);
	}

	// collision follows the quad
	for (const auto& KV : NearChunks)
	{
		const double D = Distance(KV.Key, Tile);
		if (D < 300.0) { SetCollision(KV.Key, true); }
		else if (D > 600.0) { SetCollision(KV.Key, false); }
	}
	TArray<FIntPoint> Loaded;
	NearChunks.GetKeys(Loaded);
	for (const FIntPoint& K : Loaded)
	{
		const double D = Distance(K, Tile);
		if (D < 390.0) { SetFine(K, true); }
		else if (D > 600.0) { SetFine(K, false); }
	}

	Scan -= DeltaTime;
	if (Scan > 0.0f) { return; }
	Scan = 0.2f;

	TArray<FIntPoint> Stale;
	for (const auto& KV : Tiles)
	{
		if (KV.Value.State != FItem::EState::Building && Distance(KV.Key, Tile) > NearRadius + 400.0) { Stale.Add(KV.Key); }
	}
	for (const FIntPoint& K : Stale) { Drop(K); }

	auto Wanted = [&](const TMap<FIntPoint, FString>& Files, const TMap<FIntPoint, FItem>& Items, double Size, double Radius, bool bSkipCore)
	{
		TArray<TPair<double, FIntPoint>> Out;
		for (const auto& KV : Files)
		{
			const double D = Distance(KV.Key, Size);
			const FItem* Item = Items.Find(KV.Key);
			if (D > Radius || (bSkipCore && InCore(KV.Key)) || (Item && (Item->State == FItem::EState::Ready || Item->State == FItem::EState::Missing))) { continue; }
			Out.Emplace(D, KV.Key);
		}
		Out.Sort([](const TPair<double, FIntPoint>& A, const TPair<double, FIntPoint>& B) { return A.Key < B.Key; });
		return Out;
	};
	const auto Near = Wanted(TileFiles, Tiles, Tile, NearRadius, true);
	const auto Far = Wanted(MacroFiles, Macros, Tile * 4, FarRadius, false);
	for (int32 i = 0; i < FMath::Min(Near.Num(), 6); ++i) { Request(Near[i].Value, false); }
	// the far field fills in once the ground around the quad is there
	if (Near.Num() < 8 || Near[0].Key > 300.0)
	{
		for (int32 i = 0; i < FMath::Min(Far.Num(), 3); ++i) { Request(Far[i].Value, true); }
	}
	bBusy = Near.Num() > 0 || Far.Num() > 0 || FarQueue.Num() > 0 || NearQueue.Num() > 0 || BoxQueue.Num() > 0 || LandmarksBusy();
}
