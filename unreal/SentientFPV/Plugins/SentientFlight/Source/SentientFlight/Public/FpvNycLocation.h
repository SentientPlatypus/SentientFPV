// "Where am I in New York" lookup for the HUD card. Data: Content/WarData/ValdradaStreets_<Map>.txt
// (written by Tools/valdrada/build_geo.py). Maps without that file get no card.
#pragma once

#include "CoreMinimal.h"

namespace FpvVd { struct FStreet; }

class SENTIENTFLIGHT_API FFpvNycLocation
{
public:
	/** Loads the street data for MapName; false (and no card) when there is none. */
	bool Load(const FString& MapName);
	bool IsLoaded() const { return Segments.Num() > 0; }

	/** Appends the streets the city streamer has parsed since the last call. */
	void AddStreets(const TArray<FpvVd::FStreet>& Streets);

	/** Position in map cm, view yaw in degrees, real seconds. Text is rebuilt only when the readout changes. */
	void Update(const FVector2D& Pos, float Yaw, float DeltaSeconds);

	const FText& GetStreetLine() const { return StreetText; }
	const FText& GetAreaLine() const { return AreaText; }

private:
	struct FSegment
	{
		FVector2D A, B;
		int32 Name = 0;
		bool bAvenue = false; // runs uptown/downtown
	};
	struct FZone
	{
		float U0, U1, V0, V1; // metres in the Manhattan grid: u uptown, v east
		FString Name, Borough;
	};
	// neighbourhood centres across the five boroughs, used outside the authored Midtown boxes
	struct FPlace
	{
		FVector2D Pos;
		int32 Zone = 0;
	};
	void AddSegment(int32 Name, const FVector2D& A, const FVector2D& B);
	void AddPlaces();

	struct FNearest
	{
		int32 Segment = INDEX_NONE;
		float Dist = TNumericLimits<float>::Max();
	};

	FNearest Nearest(const FVector2D& P, int32 NotName, const FVector2D* CrossDir) const;
	float DistanceToName(const FVector2D& P, int32 Name, const FVector2D* CrossDir, int32& OutSegment) const;
	int32 ZoneAt(const FVector2D& P) const;

	TArray<FString> Names;
	TArray<FSegment> Segments;
	TArray<FZone> Zones;
	TArray<FPlace> Places;
	TMap<FString, int32> NameIds;
	int32 StreamedCursor = 0;
	TMap<FIntPoint, TArray<int32>> Grid;
	float GridAngle = 29.0f;

	// What is on screen, and the change waiting out its hold time.
	int32 Street = INDEX_NONE, Cross = INDEX_NONE, Zone = INDEX_NONE, Heading = INDEX_NONE;
	bool bCorner = false, bStreetIsAvenue = false;
	int32 PendingStreet = INDEX_NONE, PendingCross = INDEX_NONE;
	bool bPendingCorner = false;
	float PendingTime = 0.0f;
	bool bHasFix = false;
	FVector2D LastPos = FVector2D::ZeroVector;

	FText StreetText, AreaText;
};
