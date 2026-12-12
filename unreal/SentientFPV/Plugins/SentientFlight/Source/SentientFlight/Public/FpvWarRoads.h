#pragma once

#include "CoreMinimal.h"

/**
 * Drivable road graph for War Mode traffic: road centerlines as straight edges between nodes (junctions are shared
 * nodes), with carriageway half widths and one-way flags. Loaded at runtime from Content/WarData/Roads_<Map>.txt
 * (written by Tools/export_war_roads.py from the same OSM / layout data the city maps were built from), so maps need
 * no rebuild. Maps without a file (wilderness) keep open-ground routing.
 */
struct SENTIENTFLIGHT_API FFpvRoadGraph
{
	struct FEdge
	{
		int32 A = 0;
		int32 B = 0;
		float HalfWidth = 400.0f;
		float Length = 0.0f;
		/** Only A -> B. */
		bool bOneWay = false;
	};

	TArray<FVector> Nodes;
	TArray<FEdge> Edges;
	TArray<TArray<int32>> NodeEdges;
	bool bLeftHand = false;
	FString SourceFile;

	bool IsValid() const { return Edges.Num() > 0; }
	void Reset();
	/** Load Content/WarData/Roads_<MapName>.txt; false (and empty) when the map has no road graph. */
	bool Load(const FString& MapName);

	/** Nearest edge to P in 2D within MaxDist (cm): index or -1, lateral distance and parameter along A -> B. */
	int32 Nearest(const FVector& P, float MaxDist, float& OutDist, float& OutT) const;
	/** P (2D) lies on a carriageway: within an edge's half width + Margin. OutExcess = how far outside (cm, <= 0 inside). */
	bool OnRoad(const FVector& P, float Margin, float* OutExcess = nullptr) const;
	/** Edges with their midpoint between MinR and MaxR (2D) of Center, at most Max (random subset order). */
	void EdgesInRing(const FVector& Center, float MinR, float MaxR, TArray<int32>& Out, int32 Max) const;

	int32 Other(int32 Edge, int32 Node) const { const FEdge& E = Edges[Edge]; return E.A == Node ? E.B : E.A; }
	bool CanLeave(int32 Edge, int32 FromNode) const { const FEdge& E = Edges[Edge]; return !E.bOneWay || E.A == FromNode; }
	FVector EdgeDir(int32 Edge, int32 FromNode) const { return (Nodes[Other(Edge, FromNode)] - Nodes[FromNode]).GetSafeNormal2D(); }
	/** Lane-centre offset (cm) from the centreline for a vehicle on this edge. */
	float LaneOffset(int32 Edge) const;

private:
	void BuildGrid();
	template <typename F> void ForCells(float MinX, float MinY, float MaxX, float MaxY, F&& Fn) const;

	float Cell = 4000.0f;
	float OriginX = 0.0f;
	float OriginY = 0.0f;
	int32 GX = 0;
	int32 GY = 0;
	TArray<TArray<int32>> Grid;
};
