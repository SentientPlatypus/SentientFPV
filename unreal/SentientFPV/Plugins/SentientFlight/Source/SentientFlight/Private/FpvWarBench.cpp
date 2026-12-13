// -FpvBench: deterministic fast-flight benchmark for War Mode (scripted rail along the road graph, frame-time stats).
#include "FpvWarDirector.h"
#include "FpvDronePawn.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderTimer.h"
#include "DynamicRHI.h"

namespace
{
	FVector BenchPathPoint(const TArray<FVector>& Path, const TArray<float>& Cum, float S)
	{
		if (Path.Num() == 0)
		{
			return FVector::ZeroVector;
		}
		S = FMath::Clamp(S, 0.0f, Cum.Last());
		int32 Lo = 0, Hi = Cum.Num() - 1;
		while (Hi - Lo > 1)
		{
			const int32 Mid = (Lo + Hi) / 2;
			(Cum[Mid] <= S ? Lo : Hi) = Mid;
		}
		const float Seg = FMath::Max(Cum[Hi] - Cum[Lo], 1.0f);
		return FMath::Lerp(Path[Lo], Path[Hi], FMath::Clamp((S - Cum[Lo]) / Seg, 0.0f, 1.0f));
	}

	float Pct(const TArray<float>& Sorted, float P)
	{
		if (Sorted.Num() == 0)
		{
			return 0.0f;
		}
		return Sorted[FMath::Clamp(FMath::FloorToInt(P * (Sorted.Num() - 1) + 0.5f), 0, Sorted.Num() - 1)];
	}

	float Mean(const TArray<float>& A)
	{
		double S = 0.0;
		for (float V : A) { S += V; }
		return A.Num() ? static_cast<float>(S / A.Num()) : 0.0f;
	}
}

bool AFpvWarDirector::BuildBenchPath()
{
	BenchPath.Reset();
	BenchCum.Reset();
	AFpvDronePawn* P = Pawn.Get();
	if (!P)
	{
		return false;
	}
	const float Alt = 900.0f;
	const float Need = BenchSpeed * (BenchSeconds + 2.0f) + 30000.0f;
	FVector Start = P->GetSpawnLocation();
	FString At;
	if (FParse::Value(FCommandLine::Get(), TEXT("FpvBenchAt="), At))
	{
		FString Xs, Ys;
		if (At.Split(TEXT(","), &Xs, &Ys))
		{
			Start = FVector(FCString::Atof(*Xs) * 100.0f, FCString::Atof(*Ys) * 100.0f, Start.Z);
		}
	}
	if (Roads.IsValid())
	{
		float Dd = 0.0f, Tt = 0.0f;
		const int32 E0 = Roads.Nearest(Start, 1.0e7f, Dd, Tt);
		if (E0 != INDEX_NONE)
		{
			FRandomStream R(1234);
			int32 Node = Roads.Edges[E0].A;
			int32 Prev = INDEX_NONE;
			FVector Dir = Roads.EdgeDir(E0, Node);
			TSet<int32> UsedEdges;
			float Len = 0.0f;
			BenchPath.Add(Roads.Nodes[Node] + FVector(0, 0, Alt));
			for (int32 Guard = 0; Guard < 4000 && Len < Need; ++Guard)
			{
				// keep going as straight as possible (avenue runs), never reuse an edge, small random tie-break
				int32 Best = INDEX_NONE;
				float BestDot = -1.0e9f;
				for (int32 E : Roads.NodeEdges[Node])
				{
					if (UsedEdges.Contains(E) || Roads.Edges[E].Length < 500.0f)
					{
						continue;
					}
					const FVector Ed = Roads.EdgeDir(E, Node);
					const float Dot = (Prev == INDEX_NONE ? 0.0f : FVector::DotProduct(Ed, Dir)) + R.FRand() * 0.15f;
					if (Dot > BestDot)
					{
						BestDot = Dot;
						Best = E;
					}
				}
				if (Best == INDEX_NONE)
				{
					break;
				}
				UsedEdges.Add(Best);
				Dir = Roads.EdgeDir(Best, Node);
				Prev = Node;
				Node = Roads.Other(Best, Node);
				const FVector Pt = Roads.Nodes[Node] + FVector(0, 0, Alt);
				Len += static_cast<float>(FVector::Dist(Pt, BenchPath.Last()));
				BenchPath.Add(Pt);
			}
		}
	}
	if (BenchPath.Num() < 2 || [&]() { float L = 0; for (int32 i = 1; i < BenchPath.Num(); ++i) L += static_cast<float>(FVector::Dist(BenchPath[i], BenchPath[i - 1])); return L; }() < Need * 0.5f)
	{
		// no road graph: a straight line from the spawn along its heading
		BenchPath.Reset();
		const FVector Fwd = P->GetSpawnRotation().Vector().GetSafeNormal2D();
		for (int32 i = 0; i <= 20; ++i)
		{
			BenchPath.Add(Start + FVector(0, 0, Alt) + Fwd * (Need * i / 20.0f));
		}
	}
	BenchCum.Add(0.0f);
	for (int32 i = 1; i < BenchPath.Num(); ++i)
	{
		BenchCum.Add(BenchCum.Last() + static_cast<float>(FVector::Dist(BenchPath[i], BenchPath[i - 1])));
	}
	UE_LOG(LogTemp, Log, TEXT("FPV bench: path %d points, %.0f m from (%.0f, %.0f) m"), BenchPath.Num(), BenchCum.Last() / 100.0f, BenchPath[0].X / 100.0, BenchPath[0].Y / 100.0);
	return true;
}

void AFpvWarDirector::TickBench(float Dt)
{
	AFpvDronePawn* P = Pawn.Get();
	UWorld* World = GetWorld();
	if (!P || !World)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	// keep the contract alive and the quad untouchable: this measures rendering / streaming, not gameplay
	TimeLeft = FMath::Max(TimeLeft, 60.0f);
	InvulnTimer = 1.0f;
	if (BenchPhase == 0)
	{
		if (BenchPath.Num() == 0)
		{
			BenchSpeed = 4000.0f;
			BenchSeconds = 15.0f;
			float V = 0.0f;
			if (FParse::Value(FCommandLine::Get(), TEXT("FpvBenchSpeed="), V) && V > 1.0f) { BenchSpeed = V * 100.0f; }
			if (FParse::Value(FCommandLine::Get(), TEXT("FpvBenchSeconds="), V) && V > 1.0f) { BenchSeconds = V; }
			FParse::Value(FCommandLine::Get(), TEXT("FpvBenchTag="), BenchTag);
			if (GEngine)
			{
				GEngine->Exec(World, TEXT("t.MaxFPS 0"));
				GEngine->Exec(World, TEXT("r.VSync 0"));
			}
			BuildBenchPath();
			BenchClock = 0.0f;
		}
		const FVector A = BenchPath[0];
		const FVector B = BenchPath.Num() > 1 ? BenchPath[1] : A + FVector(100, 0, 0);
		P->SetBenchPose(A, FRotator(-30.0f, (B - A).Rotation().Yaw, 0.0f), FVector::ZeroVector, Dt);
		BenchClock += Dt;
		if (BenchClock > 4.0f)
		{
			BenchPhase = 1;
			BenchClock = 0.0f;
			BenchDist = 0.0f;
			BenchLastWall = Now;
			BenchSwaps = 0;
			BenchStreamAccum = 0.0;
			BenchAgentAccum = 0.0;
			UE_LOG(LogTemp, Log, TEXT("FPV bench: run %.0f m/s for %.0f s"), BenchSpeed / 100.0f, BenchSeconds);
		}
		return;
	}
	if (BenchPhase != 1)
	{
		return;
	}
	// previous frame's numbers (wall time between ticks = the real frame time)
	const float FrameMs = static_cast<float>((Now - BenchLastWall) * 1000.0);
	BenchLastWall = Now;
	if (BenchClock > 0.0f)
	{
		BenchFrameMs.Add(FrameMs);
		BenchGameMs.Add(FPlatformTime::ToMilliseconds(GGameThreadTime));
		BenchRenderMs.Add(FPlatformTime::ToMilliseconds(GRenderThreadTime));
		BenchGpuMs.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
		BenchStreamMs.Add(static_cast<float>(BenchStreamAccum));
		BenchAgentMs.Add(static_cast<float>(BenchAgentAccum));
	}
	BenchStreamAccum = 0.0;
	BenchAgentAccum = 0.0;
	BenchClock += Dt;
	BenchDist += BenchSpeed * Dt;
	const float D = 900.0f;
	const FVector Pos = (BenchPathPoint(BenchPath, BenchCum, BenchDist - D) + BenchPathPoint(BenchPath, BenchCum, BenchDist) * 2.0f + BenchPathPoint(BenchPath, BenchCum, BenchDist + D)) * 0.25f;
	const FVector Ahead = BenchPathPoint(BenchPath, BenchCum, BenchDist + 2500.0f);
	const FVector Vel = (Ahead - Pos).GetSafeNormal() * BenchSpeed;
	P->SetBenchPose(Pos, FRotator(-30.0f, (Ahead - Pos).Rotation().Yaw, 0.0f), Vel, Dt);
	if (BenchClock >= BenchSeconds || BenchDist >= BenchCum.Last())
	{
		FinishBench();
	}
}

void AFpvWarDirector::FinishBench()
{
	BenchPhase = 2;
	TArray<float> S = BenchFrameMs;
	S.Sort();
	const int32 N = S.Num();
	double Sum = 0.0;
	for (float V : S) { Sum += V; }
	const int32 Worst = FMath::Max(1, N / 100);
	double WorstSum = 0.0;
	for (int32 i = N - Worst; i < N; ++i) { WorstSum += S[i]; }
	int32 H33 = 0, H50 = 0, H100 = 0;
	for (float V : S) { H33 += V > 33.3f; H50 += V > 50.0f; H100 += V > 100.0f; }
	TArray<float> G = BenchGameMs, R = BenchRenderMs, Gp = BenchGpuMs, St = BenchStreamMs, Ag = BenchAgentMs;
	G.Sort(); R.Sort(); Gp.Sort(); St.Sort(); Ag.Sort();
	int32 StreamHeavy = 0;
	for (float V : St) { StreamHeavy += V > 5.0f; }
	const FString Map = UWorld::RemovePIEPrefix(GetWorld()->GetMapName());
	const FString Line = FString::Printf(
		TEXT("FPV bench result: map=%s tag=%s speed=%.0fm/s seconds=%.1f frames=%d avg_fps=%.1f avg_ms=%.2f p50_ms=%.2f p95_ms=%.2f p99_ms=%.2f max_ms=%.1f low1_fps=%.1f hitch33=%d hitch50=%d hitch100=%d ")
		TEXT("game_avg=%.2f game_p95=%.2f render_avg=%.2f render_p95=%.2f gpu_avg=%.2f gpu_p95=%.2f stream_swaps=%d stream_ms_total=%.0f stream_ms_max=%.1f stream_frames_gt5ms=%d agents_avg=%.2f agents_p95=%.2f live_real=%d agents=%d"),
		*Map, BenchTag.IsEmpty() ? TEXT("-") : *BenchTag, BenchSpeed / 100.0f, BenchClock, N, Sum > 0.0 ? N * 1000.0 / Sum : 0.0, N ? Sum / N : 0.0,
		Pct(S, 0.5f), Pct(S, 0.95f), Pct(S, 0.99f), N ? S.Last() : 0.0f, WorstSum > 0.0 ? Worst * 1000.0 / WorstSum : 0.0, H33, H50, H100,
		Mean(G), Pct(G, 0.95f), Mean(R), Pct(R, 0.95f), Mean(Gp), Pct(Gp, 0.95f), BenchSwaps, [&]() { double T = 0; for (float V : St) T += V; return T; }(), St.Num() ? St.Last() : 0.0f, StreamHeavy,
		Mean(Ag), Pct(Ag, 0.95f), LiveRealCount(), Active.Num());
	UE_LOG(LogTemp, Log, TEXT("%s"), *Line);
	FString Csv = TEXT("frame_ms,game_ms,render_ms,gpu_ms,stream_ms,agents_ms\n");
	for (int32 i = 0; i < BenchFrameMs.Num(); ++i)
	{
		Csv += FString::Printf(TEXT("%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n"), BenchFrameMs[i], BenchGameMs[i], BenchRenderMs[i], BenchGpuMs[i], BenchStreamMs[i], BenchAgentMs[i]);
	}
	const FString Base = FPaths::ProjectSavedDir() / FString::Printf(TEXT("FpvBench_%s_%s"), *Map, BenchTag.IsEmpty() ? TEXT("run") : *BenchTag);
	FFileHelper::SaveStringToFile(Line + TEXT("\n"), *(Base + TEXT(".txt")));
	FFileHelper::SaveStringToFile(Csv, *(Base + TEXT(".csv")));
	FPlatformMisc::RequestExit(false);
}
