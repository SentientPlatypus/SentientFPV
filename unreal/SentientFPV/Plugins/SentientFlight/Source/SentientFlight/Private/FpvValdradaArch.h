// Architectural relief for streamed buildings: every piece is an instanced unit box (no collision), laid on the
// same bay/floor grid as the facade shader (Tools/valdrada/ue_build.py FACADE) so it locks onto the painted windows.
// Included inside namespace FpvVd by FpvValdradaStreamer.cpp, after FBuilding.
#pragma once

enum ELod { LodFine, LodMid, LodBig, NumLod };
/** Box instances, grouped by (lod, material, quantised vertex colour). */
using FBoxes = TMap<uint32, TArray<FTransform>>;

static uint32 BoxKey(ELod Lod, EMat Mat, FVector4f C)
{
	// greys stay grey through the rounding
	const float Hi = FMath::Max3(C.X, C.Y, C.Z), Lo = FMath::Min3(C.X, C.Y, C.Z);
	if (Hi - Lo < 0.15f * Hi + 0.01f) { C.X = C.Y = C.Z = (C.X + C.Y + C.Z) / 3.0f; }
	auto Q = [](float V) { return static_cast<uint32>(FMath::Clamp(FMath::RoundToInt(FMath::Sqrt(FMath::Max(V, 0.0f)) * 12.0f), 0, 15)); };
	return (static_cast<uint32>(Lod) << 20) | (static_cast<uint32>(Mat) << 12) | (Q(C.X) << 8) | (Q(C.Y) << 4) | Q(C.Z);
}
static ELod KeyLod(uint32 K) { return static_cast<ELod>(K >> 20); }
static int32 KeyMat(uint32 K) { return (K >> 12) & 0xFF; }
static FVector4f KeyColour(uint32 K)
{
	auto V = [](uint32 Q) { return FMath::Square(Q / 12.0f); };
	return FVector4f(V((K >> 8) & 15), V((K >> 4) & 15), V(K & 15), 1.0f);
}

static bool Inside(const TArray<FVector2D>& R, const FVector2D& P)
{
	bool bIn = false;
	for (int32 i = 0, j = R.Num() - 1; i < R.Num(); j = i++)
	{
		if ((R[i].Y > P.Y) != (R[j].Y > P.Y) && P.X < (R[j].X - R[i].X) * (P.Y - R[i].Y) / (R[j].Y - R[i].Y) + R[i].X) { bIn = !bIn; }
	}
	return bIn;
}

/** What one tile knows about its surroundings: which walls are hidden and which face a street. */
struct FArch
{
	static constexpr double Cell = 32.0;
	struct FRoad { FVector2D A, B; double Half; };

	FBoxes Boxes;
	TArray<const FBuilding*> Lots;
	TMap<FIntPoint, TArray<int32>> LotGrid;
	TArray<FRoad> Roads;
	TMap<FIntPoint, TArray<int32>> RoadGrid;

	static FIntPoint At(const FVector2D& P) { return FIntPoint(FMath::FloorToInt(P.X / Cell), FMath::FloorToInt(P.Y / Cell)); }

	template <typename F> static void Cover(const FBox2D& Box, F&& Fn)
	{
		const FIntPoint Lo = At(Box.Min), Hi = At(Box.Max);
		for (int32 X = Lo.X; X <= Hi.X; ++X) { for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y) { Fn(FIntPoint(X, Y)); } }
	}

	void AddLot(const FBuilding& B)
	{
		const int32 I = Lots.Add(&B);
		Cover(FBox2D(B.Rings[0]), [&](FIntPoint C) { LotGrid.FindOrAdd(C).Add(I); });
	}

	void AddRoad(const FVector2D& A, const FVector2D& B, double Width)
	{
		const int32 I = Roads.Add({ A, B, Width * 0.5 });
		FBox2D Box(ForceInit);
		Box += A;
		Box += B;
		Cover(Box.ExpandBy(28.0), [&](FIntPoint C) { RoadGrid.FindOrAdd(C).Add(I); });
	}

	/** Height (map z) up to which the wall point P with outward normal N is buried in a neighbour or a lower tier. */
	double HiddenTo(const FBuilding& Me, const FVector2D& P, const FVector2D& N) const
	{
		double Z = Me.Base;
		const FVector2D Out = P + N * 0.45;
		const TArray<int32>* Near = LotGrid.Find(At(Out));
		if (!Near) { return Z; }
		for (const int32 I : *Near)
		{
			const FBuilding& O = *Lots[I];
			const double Top = O.Base + O.Height;
			if (&O == &Me || Top <= Z) { continue; }
			if (O.Id == Me.Id)
			{
				// a lower tier of the same building, also where the two walls are flush
				if (O.Height < Me.Height - 0.1 && Covers(O.Rings[0], Out, 0.6)) { Z = Top; }
			}
			else if (Inside(O.Rings[0], Out)) { Z = Top; }
		}
		return Z;
	}

	bool FacesStreet(const FVector2D& P, const FVector2D& N) const
	{
		const TArray<int32>* Near = RoadGrid.Find(At(P));
		if (!Near) { return false; }
		for (const int32 I : *Near)
		{
			const FRoad& R = Roads[I];
			const FVector2D D = R.B - R.A;
			const double L2 = D.SizeSquared();
			const double T = L2 > 1e-6 ? FMath::Clamp(FVector2D::DotProduct(P - R.A, D) / L2, 0.0, 1.0) : 0.0;
			const FVector2D To = R.A + D * T - P;
			const double Dist = To.Size();
			if (Dist < R.Half + 15.0 && Dist > 0.1 && FVector2D::DotProduct(To / Dist, N) > 0.6) { return true; }
		}
		return false;
	}

	/** Is the roof point under a taller tier of the same building? */
	bool Buried(const FBuilding& Me, const FVector2D& P) const
	{
		const TArray<int32>* Near = LotGrid.Find(At(P));
		if (!Near) { return false; }
		for (const int32 I : *Near)
		{
			const FBuilding& O = *Lots[I];
			if (O.Id == Me.Id && O.Height > Me.Height + 0.1 && Inside(O.Rings[0], P)) { return true; }
		}
		return false;
	}
};

/** One wall: u runs along it in metres, v out of it, z is map height. */
struct FWall
{
	FArch& Arch;
	FVector2D P, D, N;
	double L;
	FQuat Turn;

	FWall(FArch& InArch, const FVector2D& InP, const FVector2D& InD, const FVector2D& InN, double InL)
		: Arch(InArch), P(InP), D(InD), N(InN), L(InL), Turn(FVector::UpVector, FMath::Atan2(InD.Y, InD.X)) {}

	/** A box spanning U0..U1 and Z0..Z1, standing Proud metres out of the wall. */
	void Box(ELod Lod, EMat Mat, const FVector4f& Col, double U0, double U1, double Z0, double Z1, double Proud, double Sunk = 0.03) const
	{
		if (U1 - U0 < 0.02 || Z1 - Z0 < 0.02) { return; }
		const FVector2D C = P + D * ((U0 + U1) * 0.5) + N * ((Proud - Sunk) * 0.5);
		Arch.Boxes.FindOrAdd(BoxKey(Lod, Mat, Col)).Emplace(Turn, FVector(C.X, C.Y, (Z0 + Z1) * 0.5) * 100.0,
			FVector(U1 - U0, Proud + Sunk, Z1 - Z0));
	}

	/** A canvas awning: a thin slab falling from the wall at Z to Reach metres out, with a hanging valance. */
	void Awning(const FVector4f& Col, double U0, double U1, double Z, double Reach, double Drop) const
	{
		const FVector Along(D.X, D.Y, 0), Out(N.X, N.Y, 0);
		const FVector Slope = (Out * Reach - FVector(0, 0, Drop)).GetSafeNormal();
		const double Len = FMath::Sqrt(Reach * Reach + Drop * Drop);
		const FVector Up = FVector::CrossProduct(Along, Slope).GetSafeNormal();
		const FQuat Q = FRotationMatrix::MakeFromXZ(Along, Up.Z < 0 ? -Up : Up).ToQuat();
		const FVector2D Mid = P + D * ((U0 + U1) * 0.5);
		const FVector C = FVector(Mid.X, Mid.Y, Z) + Slope * (Len * 0.5);
		Arch.Boxes.FindOrAdd(BoxKey(LodMid, Cloth, Col)).Emplace(Q, C * 100.0, FVector(U1 - U0, Len, 0.05));
		Box(LodFine, Cloth, Col, U0, U1, Z - Drop - 0.24, Z - Drop + 0.02, Reach + 0.02, -(Reach - 0.03));
	}
};

/** Window opening as fractions of a bay and a floor, per facade family (the MI_VD_f_* parameters). */
static FVector3f WindowOf(EMat Fam)   // x: width, y: height, z: sill
{
	switch (Fam)
	{
	case FTan: return FVector3f(0.52f, 0.56f, 0.24f);
	case FBrownstone: return FVector3f(0.48f, 0.64f, 0.2f);
	case FLime: return FVector3f(0.5f, 0.66f, 0.18f);
	case FGranite: return FVector3f(0.44f, 0.6f, 0.24f);
	case FConcrete: return FVector3f(0.7f, 0.5f, 0.24f);
	case FPainted: return FVector3f(0.6f, 0.6f, 0.24f);
	default: return FVector3f(0.46f, 0.58f, 0.24f);
	}
}

static FVector4f Mix(const FVector4f& A, const FVector4f& B, float T) { return FVector4f(A.X + (B.X - A.X) * T, A.Y + (B.Y - A.Y) * T, A.Z + (B.Z - A.Z) * T, 1.0f); }

/** The facade relief of one outer wall of one building (or one massing tier of it). */
static void DressWall(FArch& Arch, const FBuilding& B, const FVector2D& P, const FVector2D& Q)
{
	const double L = FVector2D::Distance(P, Q), H = B.Height;
	if (L < 3.0 || H < 5.0) { return; }
	const FVector2D D = (Q - P) / L, N(D.Y, -D.X);
	const double Z0 = B.Base, Z1 = Z0 + H;
	const double Hid = Arch.HiddenTo(B, P + D * (L * 0.5), N);
	if (Hid > Z1 - 1.0) { return; }

	const FWall W(Arch, P, D, N, L);
	const EMat Fam = Family[FMath::Clamp(B.Style, 0, 15)];
	const bool bCurtain = Fam == FGlass || Fam == FGlassBlue;
	const bool bStrip = B.Style == 2 || B.Style == 10 || B.Style == 13 || B.Style == 15;
	const bool bDeco = B.Style == 4, bLoft = B.Style == 6 || B.Style == 7, bBrown = B.Style == 5;
	const bool bCivic = B.Style == 8 || B.Style == 9, bOld = !bCurtain && !bStrip;
	const bool bStreet = Arch.FacesStreet(P + D * (L * 0.5), N);
	const double Store = FMath::Min<double>(B.StoreH, FMath::Max(0.0, H - 1.2));
	const double Fh = FMath::Max(B.FloorH, 2.4f);
	const int32 Bays = FMath::Max(1, FMath::RoundToInt(L / FMath::Max(B.WinW, 0.8f)));
	const double Mod = L / Bays, Grid = Z0 + Store;
	const int32 Floors = FMath::Max(0, FMath::FloorToInt((H - Store + 0.3) / Fh));
	const uint32 Hash = GetTypeHash(FIntPoint(FMath::RoundToInt((P.X + Q.X) * 2), FMath::RoundToInt((P.Y + Q.Y) * 2)));

	const FVector4f Stone(0.46f, 0.41f, 0.32f, 1.0f), Dark(0.02f, 0.022f, 0.025f, 1.0f), Alu(0.36f, 0.38f, 0.4f, 1.0f), Bronze(0.09f, 0.055f, 0.03f, 1.0f);
	// stone dressings: cream on brick, a shade off the wall on stone and painted fronts
	const FVector4f Trimmed = (Fam == FBrick || Fam == FTan) ? Mix(B.Col, Stone, 0.7f)
		: Fam == FBrownstone ? FVector4f(B.Col.X * 0.75f, B.Col.Y * 0.72f, B.Col.Z * 0.7f, 1.0f)
		: Mix(B.Col, FVector4f(0.6f, 0.58f, 0.52f, 1.0f), 0.3f);
	auto Seen = [&](double Z) { return Z > Hid + 0.05; };
	/** A band along the whole wall, returned round the corners by its own projection. */
	auto Band = [&](ELod Lod, EMat Mat, const FVector4f& Col, double Za, double Zb, double Proud)
	{
		if (Seen(Za) && Zb <= Z1 + 1.6) { W.Box(Lod, Mat, Col, -Proud * 0.7, L + Proud * 0.7, Za, Zb, Proud); }
	};

	if (bCurtain)
	{
		const FVector4f Frame = B.Seed > 0.66f ? Bronze : (B.Seed > 0.33f ? Alu : Dark);
		const double From = FMath::Max(Grid, Hid);
		for (int32 k = 0; k <= Bays; ++k)
		{
			const double U = FMath::Clamp(k * Mod, 0.06, L - 0.06);
			W.Box(k % 4 == 0 ? LodBig : LodMid, Metal, Frame, U - 0.05, U + 0.05, From, Z1, k % 4 == 0 ? 0.26 : 0.17);
		}
		for (int32 f = 0; f <= Floors; ++f)
		{
			const double Z = Grid + f * Fh;
			if (Z < Z1 - 0.6) { Band(LodMid, Metal, Frame, Z - 0.05, Z + 0.09, 0.1); }
		}
		// mechanical crown: louvre blades under a cap
		if (H > 24.0)
		{
			for (int32 k = 0; k < 4; ++k) { Band(LodMid, Metal, Alu, Z1 - 0.45 - k * 0.42, Z1 - 0.33 - k * 0.42, 0.22); }
			Band(LodBig, Metal, Frame, Z1 - 0.02, Z1 + 0.3, 0.3);
		}
		// lobby: stone piers, a transom beam and, on the street, a canopy
		if (H > 24.0 && Hid < Z0 + 1.0)
		{
			const double Lobby = Z0 + FMath::Max(Store, 4.6);
			const FVector4f Granite(0.18f, 0.16f, 0.15f, 1.0f);
			const int32 Piers = FMath::Max(1, FMath::RoundToInt(L / 7.5));
			for (int32 k = 0; k <= Piers; ++k)
			{
				const double U = FMath::Clamp(k * L / Piers, 0.4, L - 0.4);
				W.Box(LodMid, Trim, Granite, U - 0.4, U + 0.4, Z0 - 0.3, Lobby, 0.45);
				W.Box(LodFine, Trim, Stone, U - 0.46, U + 0.46, Z0 - 0.3, Z0 + 0.6, 0.52);
			}
			Band(LodBig, Trim, Granite, Lobby, Lobby + 0.6, 0.5);
			if (bStreet && L > 9.0)
			{
				const double Half = FMath::Min(4.5, L * 0.25), Um = L * 0.5;
				W.Box(LodMid, Metal, Dark, Um - Half, Um + Half, Z0 + 3.9, Z0 + 4.2, 2.2);
				W.Box(LodFine, Metal, Alu, Um - Half, Um + Half, Z0 + 3.84, Z0 + 3.9, 2.25);
			}
		}
		return;
	}

	// ---- masonry: window dressings on the shader's grid
	const FVector3f Win = WindowOf(Fam);
	const double Opening = Win.X * Mod, Gap = Mod - Opening;
	const bool bFine = L >= 3.5 && Mod > 0.9;
	const bool bPiers = (bDeco || bLoft || bCivic || (bStrip && B.Seed > 0.6f)) && bStreet && H > 12.0 && Gap > 0.35;
	for (int32 b = 0; bFine && b < Bays; ++b)
	{
		const double Uc = (b + 0.5) * Mod;
		const double Low = Arch.HiddenTo(B, P + D * Uc, N);
		for (int32 f = 0; f < Floors; ++f)
		{
			const double Za = Grid + (f + Win.Z) * Fh, Zb = Grid + (f + Win.Z + Win.Y) * Fh;
			if (Za < Low + 0.1 || Zb > Z1 - 0.3) { continue; }
			// sill slab and its apron
			W.Box(LodFine, Trim, Trimmed, Uc - Opening * 0.5 - 0.1, Uc + Opening * 0.5 + 0.1, Za - 0.13, Za + 0.01, bStrip ? 0.09 : 0.16);
			if (!bStreet) { continue; }
			// lintel; brownstones and old tenements get a projecting hood
			W.Box(LodFine, Trim, Trimmed, Uc - Opening * 0.5 - 0.12, Uc + Opening * 0.5 + 0.12, Zb, Zb + (bBrown ? 0.3 : 0.22), bBrown ? 0.15 : 0.08);
			if (bBrown || (bOld && B.Seed > 0.7f && Gap > 0.3))
			{
				W.Box(LodFine, Trim, Trimmed, Uc - Opening * 0.5 - 0.17, Uc + Opening * 0.5 + 0.17, Zb + (bBrown ? 0.3 : 0.22), Zb + (bBrown ? 0.38 : 0.29), bBrown ? 0.24 : 0.16);
			}
			// jambs stand proud of the glass, so the windows read as recessed
			if (!bPiers && Gap > 0.3)
			{
				W.Box(LodFine, Trim, Trimmed, Uc - Opening * 0.5 - 0.08, Uc - Opening * 0.5, Za, Zb, 0.07);
				W.Box(LodFine, Trim, Trimmed, Uc + Opening * 0.5, Uc + Opening * 0.5 + 0.08, Za, Zb, 0.07);
			}
		}
	}
	if (bPiers)
	{
		const double Wide = FMath::Min(bDeco ? 0.55 : 0.45, Gap * 0.65), Proud = bDeco ? 0.34 : 0.2;
		const FVector4f Pier = bLoft ? FVector4f(B.Col.X * 0.6f, B.Col.Y * 0.6f, B.Col.Z * 0.6f, 1.0f) : Mix(B.Col, Trimmed, 0.4f);
		const double From = FMath::Max(Grid, Hid);
		for (int32 k = 0; k <= Bays; ++k)
		{
			const double U = FMath::Clamp(k * Mod, Wide * 0.5, L - Wide * 0.5);
			W.Box(LodMid, Trim, Pier, U - Wide * 0.5, U + Wide * 0.5, From, Z1 - 0.5, Proud);
			// deco setbacks end in a stepped finial above the parapet
			if (bDeco && H > 30.0) { W.Box(LodBig, Trim, Pier, U - Wide * 0.3, U + Wide * 0.3, Z1 - 0.5, Z1 + 1.5, Proud + 0.05, 0.25); }
		}
	}

	// ---- the base, string courses and the cornice
	if (!bStrip)
	{
		const double Belt = Store > 2.5 ? Grid : Z0 + Fh;
		if (Belt < Z1 - 2.5)
		{
			Band(LodMid, Trim, Trimmed, Belt - 0.06, Belt + 0.2, 0.2);
			Band(LodFine, Trim, Trimmed, Belt + 0.2, Belt + 0.3, 0.28);
		}
		if (Store < 1.0 && Hid < Z0 + 0.5)
		{
			const FVector4f Plinth = bBrown ? Trimmed : FVector4f(0.22f, 0.2f, 0.18f, 1.0f);
			Band(LodMid, Trim, Plinth, Z0 - 0.3, Z0 + 0.55, 0.12);
		}
		if (H > 22.0 && bStreet)
		{
			// the crown storeys sit on their own string course, tall shafts carry one midway
			Band(LodMid, Trim, Trimmed, Grid + (Floors - 2) * Fh - 0.1, Grid + (Floors - 2) * Fh + 0.12, 0.22);
			if (H > 40.0) { Band(LodMid, Trim, Trimmed, Grid + (Floors / 2) * Fh - 0.1, Grid + (Floors / 2) * Fh + 0.1, 0.16); }
		}
	}
	if (bOld && H > 7.0 && H < 90.0 && (bStreet || H < 24.0))
	{
		const bool bBig = bBrown || bLoft || B.Style == 0 || B.Style == 12 || B.Style == 14;
		const FVector4f Cor = bBig && B.Seed > 0.45f ? (B.Seed > 0.72f ? Dark : Mix(Trimmed, Bronze, 0.6f)) : Trimmed;
		const double Deep = bBig ? 0.55 : 0.42;
		Band(LodMid, Trim, Cor, Z1 - 0.75, Z1 - 0.5, 0.14);
		Band(LodBig, Trim, Cor, Z1 - 0.28, Z1 - 0.02, Deep * 0.72);
		Band(LodBig, Trim, Cor, Z1 - 0.02, Z1 + 0.2, Deep);
		if (bStreet && Seen(Z1 - 0.6))
		{
			const int32 Count = FMath::FloorToInt(L / 0.75);
			for (int32 k = 0; k < Count; ++k)
			{
				const double U = (k + 0.5) * L / Count;
				W.Box(LodFine, Trim, Cor, U - 0.11, U + 0.11, Z1 - 0.52, Z1 - 0.28, Deep * 0.6);
			}
		}
	}

	if (!bStreet || Hid > Z0 + 0.5) { return; }

	// ---- shopfronts: piers on the shader's shop bays, fascia mouldings, awnings
	if (Store > 2.5)
	{
		const double Unit = Mod * 3.0;
		const FVector4f PierCol = (B.Seed > 0.5f) ? Dark : Trimmed;
		const EMat PierMat = (B.Seed > 0.5f) ? Metal : Trim;
		for (double U = 0.0; ; U += Unit)
		{
			const double Uc = FMath::Clamp(U, 0.17, L - 0.17);
			W.Box(LodMid, PierMat, PierCol, Uc - 0.17, Uc + 0.17, Z0 - 0.3, Z0 + Store - 0.2, 0.2);
			if (U >= L - 0.2) { break; }
		}
		if (Hash % 7 != 0) { Band(LodMid, Trim, Trimmed, Z0 + Store - 0.2, Z0 + Store - 0.02, 0.26); }
		Band(LodFine, Metal, Dark, Z0 + Store - 1.1, Z0 + Store - 1.01, 0.12);
		static const FVector4f Canvas[6] = { FVector4f(0.33f, 0.02f, 0.015f, 1), FVector4f(0.01f, 0.045f, 0.16f, 1),
			FVector4f(0.01f, 0.09f, 0.045f, 1), FVector4f(0.015f, 0.015f, 0.017f, 1), FVector4f(0.55f, 0.5f, 0.38f, 1),
			FVector4f(0.5f, 0.2f, 0.01f, 1) };
		int32 Shop = 0;
		for (double U = 0.0; U < L - 1.6; U += Unit, ++Shop)
		{
			const uint32 Pick = HashCombine(Hash, GetTypeHash(Shop));
			const double U1 = FMath::Min(U + Unit, L) - 0.3;
			if (Pick % 100 < 55 && U1 - U > 1.2 && Store > 3.0) { W.Awning(Canvas[(Pick >> 8) % 6], U + 0.3, U1, Z0 + Store - 1.08, 1.25, 0.5); }
		}
	}
	// ---- stoops and door surrounds on brownstones and rowhouses
	else if ((bBrown || ((B.Style == 0 || B.Style == 1 || B.Style == 12 || B.Style == 14) && H < 20.0)) && L > 4.0 && L < 30.0)
	{
		const int32 Doors = FMath::Max(1, FMath::RoundToInt(L / 7.0));
		const FVector4f Step = bBrown ? Trimmed : FVector4f(0.3f, 0.28f, 0.25f, 1.0f);
		const int32 Steps = bBrown ? 7 : 3;
		for (int32 k = 0; k < Doors; ++k)
		{
			const int32 Bay = FMath::Clamp(FMath::FloorToInt((k + 0.25) * L / Doors / Mod), 0, Bays - 1);
			const double U = (Bay + 0.5) * Mod, Half = FMath::Min(0.8, Mod * 0.5);
			const double Floor = Z0 + Steps * 0.17;
			for (int32 s = 0; s < Steps; ++s)
			{
				W.Box(LodMid, Trim, Step, U - Half, U + Half, Z0 - 0.3, Z0 + (s + 1) * 0.17, 0.45 + (Steps - 1 - s) * 0.27);
			}
			W.Box(LodFine, Metal, Dark, U - Half - 0.06, U - Half, Floor, Floor + 0.9, 1.0, -0.94);
			W.Box(LodFine, Metal, Dark, U + Half, U + Half + 0.06, Floor, Floor + 0.9, 1.0, -0.94);
			W.Box(LodMid, Trim, Dark, U - 0.55, U + 0.55, Floor, Floor + 2.45, 0.06);
			W.Box(LodMid, Trim, Trimmed, U - 0.75, U - 0.55, Floor, Floor + 2.55, 0.17);
			W.Box(LodMid, Trim, Trimmed, U + 0.55, U + 0.75, Floor, Floor + 2.55, 0.17);
			W.Box(LodMid, Trim, Trimmed, U - 0.9, U + 0.9, Floor + 2.55, Floor + 2.92, 0.38);
		}
	}
}
