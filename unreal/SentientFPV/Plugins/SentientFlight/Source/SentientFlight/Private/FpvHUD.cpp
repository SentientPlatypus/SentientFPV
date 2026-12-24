#include "FpvHUD.h"
#include "FpvValdradaStreamer.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "CanvasItem.h"
#include "FpvDisplaySubsystem.h"
#include "FpvRunDirector.h"
#include "FpvWarDirector.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "GameFramework/PlayerController.h"
#include "Internationalization/Text.h"
#include "FpvInputManager.h"
#include "FpvDemoCapture.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/PackageName.h"

AFpvHUD::AFpvHUD()
{
	static ConstructorHelpers::FObjectFinder<UFont> FontObj(TEXT("/Engine/EngineFonts/RobotoDistanceField"));
	if (FontObj.Succeeded())
	{
		HUDFont = FontObj.Object;
	}
}

void AFpvHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!CachedDrone && GetOwningPawn())
	{
		CachedDrone = Cast<AFpvDronePawn>(GetOwningPawn());
	}

	// The setup / pause / main menu covers the screen; the OSD stays out of its way.
	// No OSD over a spectator camera (-FpvDemoCapture room cam).
	const APlayerController* ViewPC = GetOwningPlayerController();
	const bool bSpectating = ViewPC && CachedDrone && ViewPC->GetViewTarget() != CachedDrone;
	if (CachedDrone && !CachedDrone->IsConfigMenuOpen() && !bSpectating)
	{
		DrawOSD();
		DrawNycLocation(CachedDrone->GetWarDirector() != nullptr);
	}
	else if (CachedDrone && !CachedDrone->IsConfigMenuOpen() && CachedDrone->GetWarDirector() && CachedDrone->GetWarDirector()->IsBlastCamActive())
	{
		// Detonation camera: banners, flashes and the end card, no flight OSD.
		DrawWar(CachedDrone->GetWarDirector());
	}
}

void AFpvHUD::DrawOSD()
{
	const AFpvWarDirector* War = CachedDrone->GetWarDirector();
	if (!War)
	{
		DrawCrosshair();
	}

	bool bArmed = CachedDrone->IsArmed();
	DrawArmedIndicator(bArmed);

	// -FpvCleanHud (on for -FpvDemoCapture): just the pilot's OSD and the mode HUD, no dev readouts or key help.
	static const bool bCleanFlag = FParse::Param(FCommandLine::Get(), TEXT("FpvCleanHud")) || AFpvDemoCapture::IsRequested();
	// War Mode plays with a minimal goggles OSD: the dev readouts (motors, input device, GFX line, key help,
	// telemetry) only come back with -FpvHudDebug.
	static const bool bWarDebug = FParse::Param(FCommandLine::Get(), TEXT("FpvHudDebug"));
	const bool bClean = bCleanFlag || (War && !bWarDebug);
	if (bClean)
	{
		DrawThrottleBar(CachedDrone->GetThrottlePercent());
		DrawVelocity(CachedDrone->GetVelocityCms().Size());
		if (const AFpvRunDirector* CleanRun = CachedDrone->GetRunDirector())
		{
			DrawRun(CleanRun);
		}
		if (War)
		{
			DrawWar(War);
		}
		return;
	}

	// Arm source ("RADIO CH5") next to ARMED, or why the radio arm switch is being refused.
	if (bArmed && !CachedDrone->GetArmSource().IsEmpty())
	{
		FCanvasTextItem SourceItem(FVector2D(260.0f, 58.0f), FText::FromString(FString::Printf(TEXT("[%s]"), *CachedDrone->GetArmSource())),
			HUDFont, FLinearColor(1.0f, 0.55f, 0.45f));
		SourceItem.EnableShadow(FLinearColor::Black);
		Canvas->DrawItem(SourceItem);
	}
	const FString ArmBlock = CachedDrone->GetArmBlockText();
	if (!ArmBlock.IsEmpty())
	{
		FCanvasTextItem BlockItem(FVector2D(260.0f, 58.0f), FText::FromString(ArmBlock), HUDFont, FLinearColor(1.0f, 0.75f, 0.1f));
		BlockItem.Scale = FVector2D(1.2f, 1.2f);
		BlockItem.EnableShadow(FLinearColor::Black);
		Canvas->DrawItem(BlockItem);
	}

	float Throttle = CachedDrone->GetThrottlePercent();
	DrawThrottleBar(Throttle);

	FVector Velocity = CachedDrone->GetVelocityCms();
	float Speed = Velocity.Size();
	DrawVelocity(Speed);

	float M1, M2, M3, M4;
	CachedDrone->GetMotorOutputs(M1, M2, M3, M4);
	DrawMotorOutputs(M1, M2, M3, M4);

	// Flight telemetry: altitude and attitude so the view can be sanity-checked.
	const FRotator Att = CachedDrone->GetActorRotation();
	const FString Telemetry = FString::Printf(TEXT("ALT %.1f m   PITCH %+.0f   ROLL %+.0f   HDG %.0f%s%s"),
		CachedDrone->GetAltitudeMeters(), -Att.Pitch, Att.Roll, FRotator::ClampAxis(Att.Yaw),
		CachedDrone->IsInContact() ? TEXT("   CONTACT") : TEXT(""),
		CachedDrone->IsCrashed() ? TEXT("   CRASHED (R to reset)") : TEXT(""));
	// Active input device sits under SPEED; motors start lower so they don't overlap.
	FCanvasTextItem DeviceItem(FVector2D(Canvas->ClipX - 300.0f, 85.0f),
		FText::FromString(FString::Printf(TEXT("INPUT: %s"), *CachedDrone->GetInputDeviceName())), HUDFont, FLinearColor::White);
	DeviceItem.Scale = FVector2D(1.2f, 1.2f);
	DeviceItem.EnableShadow(FLinearColor::Black);
	Canvas->DrawItem(DeviceItem);

	const AFpvRunDirector* Run = CachedDrone->GetRunDirector();
	FString MapLine = Run
		? FString::Printf(TEXT("RUN MODE   %s   |   Reset (radio reset switch / B / R): new run   |   P / Esc: pause"), *Run->GetMapName())
		: CachedDrone->GetMapLabel();
	if (War)
	{
		const UFpvInputManager* In = CachedDrone->GetInputManager();
		MapLine = FString::Printf(TEXT("WAR MODE   %s   |   Attack: %s / RB / X / F (hold)   |   Reset (radio reset switch / B / R): new contract   |   P / Esc: pause"),
			*War->GetMapName(), In ? *In->GetAttackSwitchLabel() : TEXT("CH7"));
	}
	FCanvasTextItem MapItem(FVector2D(50.0f, Canvas->ClipY - 95.0f), FText::FromString(MapLine),
		HUDFont, War ? FLinearColor(1.0f, 0.45f, 0.38f) : (Run ? FLinearColor(1.0f, 0.7f, 0.35f) : FLinearColor(0.6f, 0.9f, 1.0f)));
	MapItem.Scale = FVector2D(1.1f, 1.1f);
	MapItem.EnableShadow(FLinearColor::Black);
	Canvas->DrawItem(MapItem);

	if (const UFpvDisplaySubsystem* Display = GetWorld() ? GetWorld()->GetSubsystem<UFpvDisplaySubsystem>() : nullptr)
	{
		FCanvasTextItem DisplayItem(FVector2D(Canvas->ClipX * 0.5f - 230.0f, 20.0f), FText::FromString(Display->GetStatusLine()),
			HUDFont, FLinearColor(0.85f, 0.85f, 0.85f));
		DisplayItem.EnableShadow(FLinearColor::Black);
		Canvas->DrawItem(DisplayItem);
	}

	FCanvasTextItem TelemetryItem(FVector2D(50.0f, Canvas->ClipY - 60.0f), FText::FromString(Telemetry), HUDFont, FLinearColor::White);
	TelemetryItem.Scale = FVector2D(1.2f, 1.2f);
	TelemetryItem.EnableShadow(FLinearColor::Black);
	Canvas->DrawItem(TelemetryItem);

	if (Run)
	{
		DrawRun(Run);
	}
	if (War)
	{
		DrawWar(War);
	}
}

// ---- Run Mode -------------------------------------------------------------------------------------

void AFpvHUD::DrawRunText(const FString& Text, float X, float Y, float Scale, const FLinearColor& Color, bool bCenter)
{
	float W = 0.0f, H = 0.0f;
	GetTextSize(Text, W, H, HUDFont, Scale);
	FCanvasTextItem Item(FVector2D(bCenter ? X - W * 0.5f : X, Y), FText::FromString(Text), HUDFont, Color);
	Item.Scale = FVector2D(Scale, Scale);
	Item.BlendMode = SE_BLEND_Translucent;
	Item.EnableShadow(FLinearColor(0.0f, 0.0f, 0.0f, Color.A * 0.9f));
	Canvas->DrawItem(Item);
}

void AFpvHUD::DrawRunLine(const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Thickness)
{
	FCanvasLineItem Line(A, B);
	Line.SetColor(Color);
	Line.LineThickness = Thickness;
	Canvas->DrawItem(Line);
}

void AFpvHUD::DrawRun(const AFpvRunDirector* Run)
{
	const float S = FMath::Max(0.6f, Canvas->ClipY / 1080.0f);
	const float Cx = Canvas->ClipX * 0.5f;
	const float Now = GetWorld() ? static_cast<float>(GetWorld()->GetRealTimeSeconds()) : 0.0f;
	const EFpvRunState State = Run->GetState();

	if (State == EFpvRunState::Over)
	{
		DrawRunOver(Run, S);
		return;
	}
	if (Run->IsBuilding())
	{
		DrawRunText(TEXT("BUILDING COURSE..."), Cx, Canvas->ClipY * 0.30f, 1.4f * S, FLinearColor(0.8f, 0.8f, 0.8f, 1.0f));
		return;
	}

	DrawRunMarkers(Run, S);

	// Countdown: big, pulses red under 5 s.
	const float T = Run->GetTimeLeft();
	FLinearColor TimeColor = FLinearColor::White;
	float TimeScale = 3.0f * S;
	if (State == EFpvRunState::Running && T < 5.0f)
	{
		const float Pulse = 0.5f + 0.5f * FMath::Sin(Now * 12.0f);
		TimeColor = FMath::Lerp(FLinearColor(1.0f, 0.18f, 0.12f, 1.0f), FLinearColor(1.0f, 0.75f, 0.7f, 1.0f), Pulse * 0.45f);
		TimeScale *= 1.0f + 0.10f * Pulse;
	}
	else if (State == EFpvRunState::Ready)
	{
		TimeColor = FLinearColor(0.75f, 0.78f, 0.82f, 1.0f);
	}
	const float Top = 44.0f * S;
	DrawRunText(FString::Printf(TEXT("%.1f"), T), Cx, Top, TimeScale, TimeColor);

	const float Mult = Run->GetMultiplier();
	DrawRunText(FString::Printf(TEXT("%s   x%.1f"), *FText::AsNumber(Run->GetScore()).ToString(), Mult), Cx, Top + 74.0f * S, 1.6f * S,
		Mult > 1.0f ? FLinearColor(1.0f, 0.82f, 0.25f, 1.0f) : FLinearColor(0.95f, 0.95f, 0.95f, 1.0f));
	DrawRunText(FString::Printf(TEXT("GATE %d      STREAK %d      BEST %s"), Run->GetGates(), Run->GetStreak(),
		*FText::AsNumber(Run->GetPersonalBest()).ToString()), Cx, Top + 110.0f * S, 1.0f * S, FLinearColor(0.75f, 0.8f, 0.85f, 1.0f));

	if (State == EFpvRunState::Ready)
	{
		const bool bArmed = CachedDrone && CachedDrone->IsArmed();
		DrawRunText(bArmed ? TEXT("FLY THROUGH THE GREEN START GATE") : TEXT("ARM TO START   (radio arm switch / pad A / Enter)"),
			Cx, Canvas->ClipY * 0.30f, 1.5f * S, FLinearColor(0.35f, 1.0f, 0.5f, 1.0f));
		DrawRunText(TEXT("The clock starts at the start gate.   Every gate adds time.   Reset = new course."),
			Cx, Canvas->ClipY * 0.30f + 36.0f * S, 1.0f * S, FLinearColor(0.8f, 0.82f, 0.85f, 1.0f));
	}

	// Floating gate feedback.
	for (const AFpvRunDirector::FPopup& P : Run->GetPopups())
	{
		const float A = FMath::Clamp(P.Age / FMath::Max(P.Life, 0.01f), 0.0f, 1.0f);
		FLinearColor C = P.Color;
		C.A = 1.0f - A * A;
		const float Pop = 1.0f + 0.25f * (1.0f - FMath::Min(1.0f, P.Age * 8.0f));
		const float Y = Canvas->ClipY * 0.60f + P.Row * 34.0f * S - A * 46.0f * S;
		DrawRunText(P.Text, Cx, Y, P.Scale * S * Pop, C);
	}
}

void AFpvHUD::DrawRunMarkers(const AFpvRunDirector* Run, float S)
{
	APlayerController* PC = GetOwningPlayerController();
	if (!PC)
	{
		return;
	}
	FVector CamLoc;
	FRotator CamRot;
	PC->GetPlayerViewPoint(CamLoc, CamRot);
	const FVector2D Center(Canvas->ClipX * 0.5f, Canvas->ClipY * 0.5f);
	const float Margin = 70.0f * S;

	// Dark backing pill behind a marker label.
	auto Pill = [this](const FString& Text, float X, float Y, float Scale, const FLinearColor& Color)
	{
		float TW = 0.0f, TH = 0.0f;
		GetTextSize(Text, TW, TH, HUDFont, Scale);
		const float PadX = 7.0f * Scale, PadY = 3.0f * Scale;
		FCanvasTileItem Tile(FVector2D(X - TW * 0.5f - PadX, Y - PadY), FVector2D(TW + 2.0f * PadX, TH + 2.0f * PadY),
			FLinearColor(0.0f, 0.0f, 0.0f, 0.62f * Color.A));
		Tile.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Tile);
		DrawRunText(Text, X, Y, Scale, Color);
	};
	// Line with a dark outline underneath.
	auto Outlined = [this](const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Thickness)
	{
		DrawRunLine(A, B, FLinearColor(0.0f, 0.0f, 0.0f, 0.85f * Color.A), Thickness + 3.0f);
		DrawRunLine(A, B, Color, Thickness);
	};
	auto Diamond = [&](const FVector2D& P, float R, const FLinearColor& Color, float Thickness)
	{
		Outlined(P + FVector2D(0.0f, -R), P + FVector2D(R, 0.0f), Color, Thickness);
		Outlined(P + FVector2D(R, 0.0f), P + FVector2D(0.0f, R), Color, Thickness);
		Outlined(P + FVector2D(0.0f, R), P + FVector2D(-R, 0.0f), Color, Thickness);
		Outlined(P + FVector2D(-R, 0.0f), P + FVector2D(0.0f, -R), Color, Thickness);
	};

	// Gate after the target: cyan diamond (turn preview), dark outlined.
	FVector Preview;
	if (Run->GetPreviewGate(Preview))
	{
		FVector2D Scr = FVector2D::ZeroVector;
		const FVector Local = CamRot.UnrotateVector(Preview - CamLoc);
		if (Local.X > 0.0 && PC->ProjectWorldLocationToScreen(Preview, Scr, false))
		{
			Diamond(Scr, 11.0f * S, FLinearColor(0.15f, 0.8f, 1.0f, 0.95f), 3.0f * S);
		}
	}

	FVector Target;
	float Half = 0.0f;
	if (!Run->GetTargetGate(Target, Half))
	{
		return;
	}
	const FLinearColor Col = Run->IsTargetStartGate() ? FLinearColor(0.2f, 1.0f, 0.35f, 1.0f) : FLinearColor(1.0f, 0.55f, 0.05f, 1.0f);
	const float DistM = static_cast<float>(FVector::Dist(Target, CamLoc)) / 100.0f;
	const FVector Local = CamRot.UnrotateVector(Target - CamLoc);
	FVector2D Scr = FVector2D::ZeroVector;
	const bool bProjected = Local.X > 0.0 && PC->ProjectWorldLocationToScreen(Target, Scr, false);
	const bool bInside = bProjected && Scr.X > Margin && Scr.X < Canvas->ClipX - Margin && Scr.Y > Margin && Scr.Y < Canvas->ClipY - Margin;
	if (bInside)
	{
		Diamond(Scr, 16.0f * S, Col, 3.5f * S);
		Pill(FString::Printf(TEXT("%.0f m"), DistM), static_cast<float>(Scr.X), static_cast<float>(Scr.Y) + 20.0f * S, 1.05f * S, Col);
		return;
	}

	// Off screen / behind: arrow on the screen edge pointing the way.
	FVector2D Dir(Local.Y, -Local.Z);
	if (Dir.SizeSquared() < 1.0e-4)
	{
		Dir = FVector2D(0.0, 1.0);
	}
	Dir.Normalize();
	const float Rx = Canvas->ClipX * 0.5f - Margin;
	const float Ry = Canvas->ClipY * 0.5f - Margin;
	const float Kx = FMath::Abs(Dir.X) > 1.0e-3 ? Rx / static_cast<float>(FMath::Abs(Dir.X)) : 1.0e9f;
	const float Ky = FMath::Abs(Dir.Y) > 1.0e-3 ? Ry / static_cast<float>(FMath::Abs(Dir.Y)) : 1.0e9f;
	const FVector2D Pos = Center + Dir * FMath::Min(Kx, Ky);
	const FVector2D Perp(-Dir.Y, Dir.X);
	const float L = 30.0f * S;
	const FVector2D Tip = Pos + Dir * (L * 0.5f);
	const FVector2D Back = Tip - Dir * L;
	Outlined(Tip, Back + Perp * (L * 0.7f), Col, 5.0f * S);
	Outlined(Tip, Back - Perp * (L * 0.7f), Col, 5.0f * S);
	const FVector2D Tip2 = Tip - Dir * (L * 0.55f);
	const FVector2D Back2 = Tip2 - Dir * L;
	Outlined(Tip2, Back2 + Perp * (L * 0.7f), Col * FLinearColor(1.0f, 1.0f, 1.0f, 0.7f), 4.0f * S);
	Outlined(Tip2, Back2 - Perp * (L * 0.7f), Col * FLinearColor(1.0f, 1.0f, 1.0f, 0.7f), 4.0f * S);
	const FVector2D TextAt = Pos - Dir * (L * 2.0f);
	Pill(FString::Printf(TEXT("%.0f m"), DistM), static_cast<float>(TextAt.X), static_cast<float>(TextAt.Y) - 10.0f * S, 1.05f * S, Col);
}

void AFpvHUD::DrawRunOver(const AFpvRunDirector* Run, float S)
{
	const float Now = GetWorld() ? static_cast<float>(GetWorld()->GetRealTimeSeconds()) : 0.0f;
	const float W = 700.0f * S;
	const float H = 410.0f * S;
	const float Cx = Canvas->ClipX * 0.5f;
	const float X0 = Cx - W * 0.5f;
	const float Y0 = Canvas->ClipY * 0.5f - H * 0.5f;
	const FLinearColor Accent(1.0f, 0.55f, 0.06f, 1.0f);

	FCanvasTileItem Bg(FVector2D(X0, Y0), FVector2D(W, H), FLinearColor(0.035f, 0.040f, 0.050f, 0.88f));
	Bg.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Bg);
	FCanvasTileItem Bar(FVector2D(X0, Y0), FVector2D(W, 5.0f * S), Accent);
	Canvas->DrawItem(Bar);

	DrawRunText(TEXT("RUN OVER"), Cx, Y0 + 22.0f * S, 2.4f * S, Accent);
	DrawRunText(Run->WasCrash() ? TEXT("CRASHED") : TEXT("TIME UP"), Cx, Y0 + 80.0f * S, 1.1f * S,
		Run->WasCrash() ? FLinearColor(1.0f, 0.35f, 0.3f, 1.0f) : FLinearColor(0.8f, 0.82f, 0.85f, 1.0f));
	DrawRunText(FText::AsNumber(Run->GetScore()).ToString(), Cx, Y0 + 110.0f * S, 3.0f * S, FLinearColor(1.0f, 0.85f, 0.3f, 1.0f));

	if (Run->IsNewBest())
	{
		const float Pulse = 0.5f + 0.5f * FMath::Sin(Now * 7.0f);
		const FString Prev = Run->GetPreviousBest() > 0
			? FString::Printf(TEXT("NEW BEST!   (was %s)"), *FText::AsNumber(Run->GetPreviousBest()).ToString())
			: FString(TEXT("NEW BEST!"));
		DrawRunText(Prev, Cx, Y0 + 190.0f * S, (1.5f + 0.1f * Pulse) * S, FLinearColor(1.0f, 0.35f + 0.3f * Pulse, 0.85f, 1.0f));
	}
	else
	{
		DrawRunText(FString::Printf(TEXT("PERSONAL BEST  %s"), *FText::AsNumber(Run->GetPersonalBest()).ToString()),
			Cx, Y0 + 192.0f * S, 1.2f * S, FLinearColor(0.75f, 0.8f, 0.85f, 1.0f));
	}

	DrawRunText(FString::Printf(TEXT("GATES %d      BEST STREAK %d      TOP SPEED %.0f km/h      TIME %.1f s"),
		Run->GetGates(), Run->GetBestStreak(), Run->GetTopSpeedKmh(), Run->GetRunSeconds()),
		Cx, Y0 + 250.0f * S, 1.05f * S, FLinearColor(0.92f, 0.92f, 0.92f, 1.0f));
	DrawRunText(FString::Printf(TEXT("MAP %s      MAP BEST STREAK %d"), *Run->GetMapName(), Run->GetPersonalBestStreak()),
		Cx, Y0 + 285.0f * S, 0.95f * S, FLinearColor(0.6f, 0.62f, 0.65f, 1.0f));
	DrawRunText(TEXT("RESET (radio reset switch / B / R)  or  ENTER / A:  NEW RUN        P / Esc:  menu"),
		Cx, Y0 + H - 52.0f * S, 1.0f * S, FLinearColor(0.35f, 1.0f, 0.5f, 1.0f));
}

void AFpvHUD::DrawCrosshair()
{
	float CenterX = Canvas->ClipX * 0.5f;
	float CenterY = Canvas->ClipY * 0.5f;
	
	float CrosshairSize = 10.0f;
	float CrosshairThickness = 2.0f;

	FCanvasLineItem HLine(
		FVector2D(CenterX - CrosshairSize, CenterY),
		FVector2D(CenterX + CrosshairSize, CenterY)
	);
	HLine.SetColor(FLinearColor::Green);
	HLine.LineThickness = CrosshairThickness;
	Canvas->DrawItem(HLine);

	FCanvasLineItem VLine(
		FVector2D(CenterX, CenterY - CrosshairSize),
		FVector2D(CenterX, CenterY + CrosshairSize)
	);
	VLine.SetColor(FLinearColor::Green);
	VLine.LineThickness = CrosshairThickness;
	Canvas->DrawItem(VLine);
}

void AFpvHUD::DrawArmedIndicator(bool bArmed)
{
	FString ArmedText = bArmed ? TEXT("ARMED") : TEXT("DISARMED");
	FLinearColor TextColor = bArmed ? FLinearColor::Red : FLinearColor::White;

	float TextX = 50.0f;
	float TextY = 50.0f;

	FCanvasTextItem TextItem(FVector2D(TextX, TextY), FText::FromString(ArmedText), HUDFont, TextColor);
	TextItem.Scale = FVector2D(1.5f, 1.5f);
	Canvas->DrawItem(TextItem);
}

void AFpvHUD::DrawThrottleBar(float ThrottlePercent)
{
	float BarX = 50.0f;
	float BarY = 100.0f;
	float BarWidth = 20.0f;
	float BarHeight = 200.0f;

	FCanvasTileItem BackgroundItem(FVector2D(BarX, BarY), FVector2D(BarWidth, BarHeight), FLinearColor(0.2f, 0.2f, 0.2f, 0.5f));
	BackgroundItem.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(BackgroundItem);

	float FillHeight = (ThrottlePercent / 100.0f) * BarHeight;
	float FillY = BarY + BarHeight - FillHeight;

	FLinearColor FillColor = FLinearColor::Green;
	if (ThrottlePercent > 80.0f)
	{
		FillColor = FLinearColor::Yellow;
	}

	FCanvasTileItem FillItem(FVector2D(BarX, FillY), FVector2D(BarWidth, FillHeight), FillColor);
	FillItem.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(FillItem);

	FString ThrottleText = FString::Printf(TEXT("THR: %d%%"), FMath::RoundToInt(ThrottlePercent));
	FCanvasTextItem TextItem(FVector2D(BarX, BarY + BarHeight + 10.0f), FText::FromString(ThrottleText), HUDFont, FLinearColor::White);
	Canvas->DrawItem(TextItem);
}

void AFpvHUD::DrawVelocity(float SpeedCms)
{
	float SpeedMs = SpeedCms / 100.0f;
	float SpeedKmh = SpeedMs * 3.6f;

	FString SpeedText = FString::Printf(TEXT("SPEED: %.1f km/h"), SpeedKmh);
	
	float TextX = Canvas->ClipX - 300.0f;
	float TextY = 50.0f;

	FCanvasTextItem TextItem(FVector2D(TextX, TextY), FText::FromString(SpeedText), HUDFont, FLinearColor::White);
	TextItem.Scale = FVector2D(1.2f, 1.2f);
	Canvas->DrawItem(TextItem);
}

void AFpvHUD::DrawMotorOutputs(float M1, float M2, float M3, float M4)
{
	float StartX = Canvas->ClipX - 300.0f;
	float StartY = 130.0f;
	float Spacing = 25.0f;

	FString M1Text = FString::Printf(TEXT("M1: %.2f"), M1);
	FString M2Text = FString::Printf(TEXT("M2: %.2f"), M2);
	FString M3Text = FString::Printf(TEXT("M3: %.2f"), M3);
	FString M4Text = FString::Printf(TEXT("M4: %.2f"), M4);

	FCanvasTextItem M1Item(FVector2D(StartX, StartY), FText::FromString(M1Text), HUDFont, FLinearColor(0.f, 1.f, 1.f));
	Canvas->DrawItem(M1Item);

	FCanvasTextItem M2Item(FVector2D(StartX, StartY + Spacing), FText::FromString(M2Text), HUDFont, FLinearColor(0.f, 1.f, 1.f));
	Canvas->DrawItem(M2Item);

	FCanvasTextItem M3Item(FVector2D(StartX, StartY + Spacing * 2), FText::FromString(M3Text), HUDFont, FLinearColor(0.f, 1.f, 1.f));
	Canvas->DrawItem(M3Item);

	FCanvasTextItem M4Item(FVector2D(StartX, StartY + Spacing * 3), FText::FromString(M4Text), HUDFont, FLinearColor(0.f, 1.f, 1.f));
	Canvas->DrawItem(M4Item);
}

// ---- NYC location ---------------------------------------------------------------------------------

void AFpvHUD::DrawNycLocation(bool bWar)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!bNycLoadTried)
	{
		bNycLoadTried = true;
		NycLocation.Load(UWorld::RemovePIEPrefix(FPackageName::GetShortName(World->GetMapName())));
	}
	if (!NycLocation.IsLoaded())
	{
		return;
	}
	if (const UFpvValdradaStreamer* Streamer = World->GetSubsystem<UFpvValdradaStreamer>())
	{
		NycLocation.AddStreets(Streamer->GetStreets());
	}
	const FVector Location = CachedDrone->GetActorLocation();
	NycLocation.Update(FVector2D(Location.X, Location.Y), static_cast<float>(CachedDrone->GetActorRotation().Yaw), World->GetDeltaSeconds());

	const float S = FMath::Max(0.6f, Canvas->ClipY / 1080.0f);
	float W1 = 0.0f, H1 = 0.0f, W2 = 0.0f, H2 = 0.0f;
	Canvas->TextSize(HUDFont, NycLocation.GetStreetLine().ToString(), W1, H1, 1.35f * S, 1.35f * S);
	Canvas->TextSize(HUDFont, NycLocation.GetAreaLine().ToString(), W2, H2, 0.95f * S, 0.95f * S);

	const float Bar = 7.0f * S, Pad = 14.0f * S;
	const float Width = FMath::Max(FMath::Max(W1, W2) + Bar + 2.0f * Pad, 330.0f * S);
	const float Height = H1 + H2 + 20.0f * S;
	const float X = Canvas->ClipX - Width - 28.0f * S;
	// War Mode keeps BLADE / DETONATOR status in this corner; the card sits above them.
	// Narrow windows: the left-hand map / telemetry lines reach this corner too, so go above them.
	const float Y = Canvas->ClipY - (bWar ? 108.0f * S : (X < 1120.0f ? 110.0f : 28.0f * S)) - Height;

	auto Tile = [this](float Tx, float Ty, float Tw, float Th, const FLinearColor& Color)
	{
		FCanvasTileItem Item(FVector2D(Tx, Ty), FVector2D(Tw, Th), Color);
		Item.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Item);
	};
	// Rounded card: non-overlapping 1 px rows at the corners so the translucency stays even.
	const FLinearColor Back(0.008f, 0.010f, 0.014f, 0.76f);
	const int32 Radius = FMath::RoundToInt32(9.0f * S);
	for (int32 Row = 0; Row < Radius; ++Row)
	{
		const float Dy = Radius - Row - 0.5f;
		const float Inset = Radius - FMath::Sqrt(FMath::Max(0.0f, static_cast<float>(Radius * Radius) - Dy * Dy));
		Tile(X + Inset, Y + Row, Width - 2.0f * Inset, 1.0f, Back);
		Tile(X + Inset, Y + Height - Row - 1.0f, Width - 2.0f * Inset, 1.0f, Back);
	}
	Tile(X, Y + Radius, Width, Height - 2.0f * Radius, Back);
	// Street-sign green accent.
	Tile(X + 6.0f * S, Y + 9.0f * S, Bar - 2.0f * S, Height - 18.0f * S, FLinearColor(FColor(0, 165, 75)));

	const float TextX = X + Bar + Pad;
	auto Line = [this](const FText& Text, float Tx, float Ty, float Scale, const FLinearColor& Color)
	{
		FCanvasTextItem Item(FVector2D(Tx, Ty), Text, HUDFont, Color);
		Item.Scale = FVector2D(Scale, Scale);
		Item.BlendMode = SE_BLEND_Translucent;
		Item.EnableShadow(FLinearColor(0.0f, 0.0f, 0.0f, 0.8f));
		Canvas->DrawItem(Item);
	};
	Line(NycLocation.GetStreetLine(), TextX, Y + 9.0f * S, 1.35f * S, FLinearColor::White);
	Line(NycLocation.GetAreaLine(), TextX, Y + 11.0f * S + H1, 0.95f * S, FLinearColor(0.55f, 0.62f, 0.68f, 1.0f));
}

// ---- War Mode -------------------------------------------------------------------------------------

namespace
{
	const FLinearColor WarRed(1.0f, 0.16f, 0.10f, 1.0f);
	const FLinearColor WarAmber(1.0f, 0.72f, 0.12f, 1.0f);
	const FLinearColor WarHud(0.82f, 0.95f, 0.86f, 1.0f);
}

void AFpvHUD::DrawEdgeArrow(const FVector& Local, const FLinearColor& Col, float S, const FString& Label)
{
	const FVector2D Center(Canvas->ClipX * 0.5f, Canvas->ClipY * 0.5f);
	const float Margin = 70.0f * S;
	FVector2D Dir(Local.Y, -Local.Z);
	if (Dir.SizeSquared() < 1.0e-4)
	{
		Dir = FVector2D(0.0, 1.0);
	}
	Dir.Normalize();
	const float Rx = Canvas->ClipX * 0.5f - Margin;
	const float Ry = Canvas->ClipY * 0.5f - Margin;
	const float Kx = FMath::Abs(Dir.X) > 1.0e-3 ? Rx / static_cast<float>(FMath::Abs(Dir.X)) : 1.0e9f;
	const float Ky = FMath::Abs(Dir.Y) > 1.0e-3 ? Ry / static_cast<float>(FMath::Abs(Dir.Y)) : 1.0e9f;
	const FVector2D Pos = Center + Dir * FMath::Min(Kx, Ky);
	const FVector2D Perp(-Dir.Y, Dir.X);
	const float L = 30.0f * S;
	auto Outlined = [this](const FVector2D& A, const FVector2D& B, const FLinearColor& C, float T)
	{
		DrawRunLine(A, B, FLinearColor(0.0f, 0.0f, 0.0f, 0.85f * C.A), T + 3.0f);
		DrawRunLine(A, B, C, T);
	};
	const FVector2D Tip = Pos + Dir * (L * 0.5f);
	const FVector2D Back = Tip - Dir * L;
	Outlined(Tip, Back + Perp * (L * 0.7f), Col, 5.0f * S);
	Outlined(Tip, Back - Perp * (L * 0.7f), Col, 5.0f * S);
	const FVector2D Tip2 = Tip - Dir * (L * 0.55f);
	const FVector2D Back2 = Tip2 - Dir * L;
	Outlined(Tip2, Back2 + Perp * (L * 0.7f), Col * FLinearColor(1.0f, 1.0f, 1.0f, 0.7f), 4.0f * S);
	Outlined(Tip2, Back2 - Perp * (L * 0.7f), Col * FLinearColor(1.0f, 1.0f, 1.0f, 0.7f), 4.0f * S);
	if (!Label.IsEmpty())
	{
		const FVector2D TextAt = Pos - Dir * (L * 2.2f);
		float TW = 0.0f, TH = 0.0f;
		GetTextSize(Label, TW, TH, HUDFont, 1.05f * S);
		FCanvasTileItem Tile(FVector2D(TextAt.X - TW * 0.5f - 7.0f * S, TextAt.Y - 13.0f * S), FVector2D(TW + 14.0f * S, TH + 6.0f * S),
			FLinearColor(0.0f, 0.0f, 0.0f, 0.62f));
		Tile.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Tile);
		DrawRunText(Label, static_cast<float>(TextAt.X), static_cast<float>(TextAt.Y) - 10.0f * S, 1.05f * S, Col);
	}
}

namespace
{
	/** Minimal War OSD: one short centre message at most. Maps the director's popup stack to a terse word. */
	FString ShortWarMessage(const FString& T, int32& Priority)
	{
		Priority = 0;
		if (T.Contains(TEXT("ELIMINATED")) || T.Contains(TEXT("DETONATION KILL"))) { Priority = 5; return TEXT("KILL"); }
		if (T.StartsWith(TEXT("LIMB HIT"))) { Priority = 4; return TEXT("LIMB"); }
		if (T.Contains(TEXT("CIVILIAN")) && T.Contains(TEXT("INJURED"))) { Priority = 3; return TEXT("CIVILIAN HIT"); }
		if (T.StartsWith(TEXT("TOO SLOW"))) { Priority = 2; return TEXT("TOO SLOW"); }
		if (T.StartsWith(TEXT("HIT THE CAR"))) { Priority = 2; return TEXT("USE WINDOW"); }
		if (T.StartsWith(TEXT("VEHICLE: DETONATE"))) { Priority = 2; return TEXT("DETONATE ONLY"); }
		// Score / time / chain / next-target / crowd / HUNT / detonator popups: shown at the edges or not at all.
		return FString();
	}
	constexpr float WarMsgLife = 1.5f;
}

void AFpvHUD::DrawWar(const AFpvWarDirector* War)
{
	const float S = FMath::Max(0.6f, Canvas->ClipY / 1080.0f);
	const float Cx = Canvas->ClipX * 0.5f;
	const float Cy = Canvas->ClipY * 0.5f;
	const float W = Canvas->ClipX;
	const float H = Canvas->ClipY;
	const float Now = GetWorld() ? static_cast<float>(GetWorld()->GetRealTimeSeconds()) : 0.0f;
	const EFpvWarState State = War->GetState();

	// Full-screen flashes (under everything else).
	if (War->GetFailFlash() > 0.0f)
	{
		const float F = War->GetFailFlash();
		FCanvasTileItem Flash(FVector2D::ZeroVector, FVector2D(W, H), FLinearColor(0.9f, 0.02f, 0.01f, 0.5f * F * F));
		Flash.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Flash);
	}
	if (War->GetKillFlash() > 0.0f)
	{
		const float F = War->GetKillFlash();
		FCanvasTileItem Flash(FVector2D::ZeroVector, FVector2D(W, H), FLinearColor(1.0f, 0.72f, 0.4f, 0.42f * F * F));
		Flash.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Flash);
	}

	const bool bBlastCam = War->IsBlastCamActive();
	if (!bBlastCam)
	{
		DrawWarPip(S);
	}

	if (State == EFpvWarState::Over)
	{
		DrawWarOver(War, S);
		return;
	}

	// Low-contrast OSD palette.
	const FLinearColor Osd(0.92f, 0.95f, 0.92f, 0.72f);
	const FLinearColor OsdDim(0.85f, 0.88f, 0.86f, 0.55f);
	const float Edge = 44.0f * S;

	if (War->IsBuilding())
	{
		DrawRunText(TEXT("ACQUIRING TARGET"), Cx, H - 64.0f * S, 0.85f * S, OsdDim);
		return;
	}

	// One short centre message (KILL / LIMB / ...), below the reticle, gone after 1.5 s.
	auto DrawMessage = [&]()
	{
		const AFpvWarDirector::FPopup* Best = nullptr;
		FString BestText;
		int32 BestPri = 0;
		for (const AFpvWarDirector::FPopup& P : War->GetPopups())
		{
			int32 Pri = 0;
			const FString Short = ShortWarMessage(P.Text, Pri);
			if (Short.IsEmpty() || P.Age >= WarMsgLife)
			{
				continue;
			}
			if (!Best || Pri > BestPri || (Pri == BestPri && P.Age < Best->Age))
			{
				Best = &P;
				BestText = Short;
				BestPri = Pri;
			}
		}
		if (Best)
		{
			const float Fade = FMath::Clamp((WarMsgLife - Best->Age) / 0.6f, 0.0f, 1.0f);
			FLinearColor C = Best->Color;
			C.A = Fade;
			DrawRunText(BestText, Cx, Cy + 64.0f * S, 1.35f * S, C);
		}
	};

	if (bBlastCam)
	{
		DrawMessage();
		return;
	}
	DrawWarMarkers(War, S);
	DrawWarCrosshair(War, S);

	// Top centre: small timer only.
	const float T = War->GetTimeLeft();
	FLinearColor TimeColor = Osd;
	if (State == EFpvWarState::Hunting && T < 10.0f)
	{
		const float Pulse = 0.5f + 0.5f * FMath::Sin(Now * 12.0f);
		TimeColor = FMath::Lerp(WarRed, FLinearColor(1.0f, 0.75f, 0.7f, 1.0f), Pulse * 0.45f);
		TimeColor.A = 0.9f;
	}
	DrawRunText(FString::Printf(TEXT("%.1f"), T), Cx, 26.0f * S, 1.6f * S, TimeColor);

	// Right edge, under SPEED: score, kills, chain.
	const float RX = W - 50.0f * S;
	auto RightText = [&](const FString& Text, float Y, float Scale, const FLinearColor& C)
	{
		float TW = 0.0f, TH = 0.0f;
		GetTextSize(Text, TW, TH, HUDFont, Scale);
		DrawRunText(Text, RX - TW, Y, Scale, C, false);
	};
	const float Mult = War->GetMultiplier();
	RightText(FString::Printf(TEXT("%s   x%.2f"), *FText::AsNumber(War->GetScore()).ToString(), Mult),
		128.0f * S, 1.05f * S, Mult > 1.0f ? FLinearColor(1.0f, 0.85f, 0.4f, 0.8f) : Osd);
	RightText(FString::Printf(TEXT("KILLS %d   CHAIN %d"), War->GetKills(), War->GetStreak()), 158.0f * S, 0.85f * S, OsdDim);
	RightText(FString::Printf(TEXT("BEST %s"), *FText::AsNumber(War->GetPersonalBest()).ToString()), 182.0f * S, 0.8f * S, OsdDim);

	// Left edge, under ARMED: current target + distance, indoor info.
	{
		FVector Center, Extent;
		FQuat Rot;
		EFpvWarKind Kind = EFpvWarKind::Person;
		APlayerController* PC = GetOwningPlayerController();
		if (PC && War->GetTarget(Center, Extent, Rot, Kind))
		{
			FVector CamLoc;
			FRotator CamRot;
			PC->GetPlayerViewPoint(CamLoc, CamRot);
			const float DistM = static_cast<float>(FVector::Dist(Center, CamLoc)) / 100.0f;
			int32 IndoorFloor = 0;
			const bool bIndoor = War->IsTargetIndoor(IndoorFloor);
			DrawRunText(FString::Printf(TEXT("TGT  %s   %.0f m"), *War->GetTargetLabel(), DistM), 90.0f * S, 128.0f * S, 0.95f * S,
				FLinearColor(1.0f, 0.42f, 0.34f, 0.8f), false);
			if (bIndoor)
			{
				DrawRunText(War->GetTargetBuildingLabel().IsEmpty() ? FString::Printf(TEXT("INDOOR  %dF"), IndoorFloor + 1)
					: FString::Printf(TEXT("INDOOR  %s"), *War->GetTargetBuildingLabel()), 90.0f * S, 154.0f * S, 0.8f * S,
					FLinearColor(0.45f, 0.95f, 1.0f, 0.7f), false);
			}
		}
	}

	// Bottom right: payload state (blade, detonator). Altitude sits bottom left.
	{
		const bool bBlade = CachedDrone && CachedDrone->IsBladeDeployed();
		RightText(bBlade ? TEXT("BLADE ARMED") : TEXT("BLADE SAFE"), H - 92.0f * S, 0.9f * S,
			bBlade ? FLinearColor(1.0f, 0.3f, 0.22f, 0.85f) : OsdDim);
		const bool bDetLive = War->IsDetonatorLive();
		RightText(bDetLive ? FString::Printf(TEXT("DETONATOR LIVE  %.0f m"), War->GetBlastLethalM()) : FString(TEXT("DETONATOR SAFE")),
			H - 66.0f * S, 0.8f * S, bDetLive ? FLinearColor(1.0f, 0.55f, 0.2f, 0.75f) : OsdDim);
		if (CachedDrone)
		{
			DrawRunText(FString::Printf(TEXT("ALT %.0f m"), CachedDrone->GetAltitudeMeters()), Edge, H - 66.0f * S, 0.85f * S, OsdDim, false);
		}
	}

	// Civilian proximity: small, top centre under the timer.
	const float Civ = War->GetNearestCivilianM();
	if (Civ < 8.0f && State != EFpvWarState::Strike)
	{
		FLinearColor C = Civ < 3.0f ? WarRed : WarAmber;
		C.A = 0.75f;
		DrawRunText(FString::Printf(TEXT("CIV %.1f m"), Civ), Cx, 66.0f * S, 0.85f * S, C);
	}

	// Controls hint: brief, small, bottom centre. Stays while waiting to arm, fades ~6 s after the hunt starts.
	{
		float A = 0.0f;
		if (State == EFpvWarState::Ready)
		{
			A = 1.0f;
		}
		else
		{
			A = FMath::Clamp((7.5f - War->GetRunSeconds()) / 1.5f, 0.0f, 1.0f);
		}
		if (A > 0.0f)
		{
			const bool bArmed = CachedDrone && CachedDrone->IsArmed();
			const UFpvInputManager* In = CachedDrone ? CachedDrone->GetInputManager() : nullptr;
			const FString Hint = bArmed
				? FString::Printf(TEXT("BLADE %s / RB / F      DETONATE %s / LB / G      RESET B / R"),
					In ? *In->GetAttackSwitchLabel() : TEXT("CH7"), In ? *In->GetDetonateSwitchLabel() : TEXT("CH8"))
				: FString(TEXT("ARM TO DEPLOY   (radio arm switch / A / Enter)"));
			FLinearColor C = bArmed ? OsdDim : FLinearColor(0.45f, 1.0f, 0.6f, 0.75f);
			C.A *= A;
			DrawRunText(Hint, Cx, H - 40.0f * S, 0.75f * S, C);
		}
	}

	DrawMessage();
}

void AFpvHUD::DrawWarCrosshair(const AFpvWarDirector* War, float S)
{
	const float Cx = Canvas->ClipX * 0.5f;
	const float Cy = Canvas->ClipY * 0.5f;
	const bool bBlade = CachedDrone && CachedDrone->IsBladeDeployed();
	const float Ext = CachedDrone ? CachedDrone->GetBladeExtension() : 0.0f;
	const bool bCaution = War->GetNearestCivilianM() < 4.0f;
	FLinearColor C = bBlade ? WarRed : (bCaution ? WarAmber : WarHud);
	C.A = bBlade ? 0.8f : 0.55f;
	const FLinearColor Shadow(0.0f, 0.0f, 0.0f, 0.35f);
	const float Gap = (5.0f + 4.0f * Ext) * S;
	const float Len = 8.0f * S;
	auto Seg = [&](const FVector2D& A, const FVector2D& B, float T)
	{
		DrawRunLine(A, B, Shadow, T + 1.5f);
		DrawRunLine(A, B, C, T);
	};
	Seg(FVector2D(Cx - Gap - Len, Cy), FVector2D(Cx - Gap, Cy), 1.5f * S);
	Seg(FVector2D(Cx + Gap, Cy), FVector2D(Cx + Gap + Len, Cy), 1.5f * S);
	Seg(FVector2D(Cx, Cy + Gap), FVector2D(Cx, Cy + Gap + Len), 1.5f * S);
	Seg(FVector2D(Cx, Cy - Gap - Len * 0.6f), FVector2D(Cx, Cy - Gap), 1.5f * S);
	FCanvasTileItem Dot(FVector2D(Cx - 1.0f * S, Cy - 1.0f * S), FVector2D(2.0f * S, 2.0f * S), C);
	Canvas->DrawItem(Dot);
	if (Ext > 0.05f)
	{
		// Strike brackets close in as the blade comes out (faint).
		const float R = FMath::Lerp(52.0f, 28.0f, Ext) * S;
		const float B = 8.0f * S;
		FLinearColor BC = C;
		BC.A *= 0.7f;
		for (int32 k = 0; k < 4; ++k)
		{
			const float Sx = (k % 2) ? 1.0f : -1.0f;
			const float Sy = (k / 2) ? 1.0f : -1.0f;
			const FVector2D Corner(Cx + Sx * R, Cy + Sy * R);
			DrawRunLine(Corner, Corner - FVector2D(Sx * B, 0.0f), BC, 1.5f * S);
			DrawRunLine(Corner, Corner - FVector2D(0.0f, Sy * B), BC, 1.5f * S);
		}
	}
}

void AFpvHUD::DrawWarMarkers(const AFpvWarDirector* War, float S)
{
	APlayerController* PC = GetOwningPlayerController();
	if (!PC)
	{
		return;
	}
	FVector CamLoc;
	FRotator CamRot;
	PC->GetPlayerViewPoint(CamLoc, CamRot);
	const float Now = GetWorld() ? static_cast<float>(GetWorld()->GetRealTimeSeconds()) : 0.0f;

	// Civilians close by: small amber ticks so you can see what not to touch.
	TArray<FVector> Civilians;
	War->GetNearbyCivilians(3000.0f, Civilians);
	for (const FVector& P : Civilians)
	{
		const FVector Local = CamRot.UnrotateVector(P - CamLoc);
		FVector2D Scr;
		if (Local.X <= 50.0 || !PC->ProjectWorldLocationToScreen(P, Scr, false))
		{
			continue;
		}
		const float D = static_cast<float>(Local.Size()) / 100.0f;
		FLinearColor C = WarAmber;
		C.A = FMath::Clamp(1.1f - D / 30.0f, 0.25f, 0.9f);
		const float R = 6.0f * S;
		DrawRunLine(Scr + FVector2D(-R, -R * 1.6f), Scr + FVector2D(0.0f, -R * 0.6f), C, 2.0f * S);
		DrawRunLine(Scr + FVector2D(R, -R * 1.6f), Scr + FVector2D(0.0f, -R * 0.6f), C, 2.0f * S);
	}

	// Indoor target, drone outside: chevron on the nearest open doorway / balcony / skylight.
	FVector EntryP;
	FString EntryLabel;
	if (War->GetEntryHint(EntryP, EntryLabel))
	{
		const FLinearColor EntryCol(0.35f, 0.95f, 1.0f, 0.85f + 0.15f * (0.5f + 0.5f * FMath::Sin(Now * 5.0f)));
		const FVector Local = CamRot.UnrotateVector(EntryP - CamLoc);
		FVector2D Scr;
		const float Em = static_cast<float>(Local.Size()) / 100.0f;
		const FString Text = FString::Printf(TEXT("%s   %.0f m"), *EntryLabel, Em);
		if (Local.X > 50.0 && PC->ProjectWorldLocationToScreen(EntryP, Scr, false)
			&& Scr.X > 0.0 && Scr.X < Canvas->ClipX && Scr.Y > 0.0 && Scr.Y < Canvas->ClipY)
		{
			const float R = 11.0f * S;
			const float Bob = 4.0f * S * FMath::Sin(Now * 4.0f);
			for (int32 k = 0; k < 2; ++k)
			{
				const FVector2D Tip = Scr + FVector2D(0.0f, -10.0f * S - k * 9.0f * S + Bob);
				DrawRunLine(Tip + FVector2D(-R, -R), Tip, FLinearColor(0, 0, 0, 0.7f), 5.0f * S);
				DrawRunLine(Tip + FVector2D(R, -R), Tip, FLinearColor(0, 0, 0, 0.7f), 5.0f * S);
				DrawRunLine(Tip + FVector2D(-R, -R), Tip, EntryCol, 2.4f * S);
				DrawRunLine(Tip + FVector2D(R, -R), Tip, EntryCol, 2.4f * S);
			}
			DrawRunText(Text, static_cast<float>(Scr.X), static_cast<float>(Scr.Y) - 52.0f * S + Bob, 0.75f * S, EntryCol * FLinearColor(1, 1, 1, 0.8f));
		}
	}

	FVector Center, Extent;
	FQuat Rot;
	EFpvWarKind Kind = EFpvWarKind::Person;
	if (!War->GetTarget(Center, Extent, Rot, Kind))
	{
		return;
	}
	const float Pulse = 0.5f + 0.5f * FMath::Sin(Now * 6.0f);
	FLinearColor Col = WarRed;
	Col.A = 0.85f + 0.15f * Pulse;

	// Project the body box corners; draw a bracket around them when the whole box is in front of the camera.
	FVector2D Min(1.0e9, 1.0e9), Max(-1.0e9, -1.0e9);
	bool bAll = true;
	for (int32 k = 0; k < 8 && bAll; ++k)
	{
		const FVector Corner = Center + Rot.RotateVector(FVector((k & 1) ? Extent.X : -Extent.X, (k & 2) ? Extent.Y : -Extent.Y, (k & 4) ? Extent.Z : -Extent.Z));
		FVector2D Scr;
		if (CamRot.UnrotateVector(Corner - CamLoc).X <= 20.0 || !PC->ProjectWorldLocationToScreen(Corner, Scr, false))
		{
			bAll = false;
			break;
		}
		Min.X = FMath::Min(Min.X, Scr.X);
		Min.Y = FMath::Min(Min.Y, Scr.Y);
		Max.X = FMath::Max(Max.X, Scr.X);
		Max.Y = FMath::Max(Max.Y, Scr.Y);
	}
	const float Margin = 40.0f * S;
	const bool bOnScreen = bAll && Max.X > Margin && Min.X < Canvas->ClipX - Margin && Max.Y > Margin && Min.Y < Canvas->ClipY - Margin;
	if (!bOnScreen)
	{
		DrawEdgeArrow(CamRot.UnrotateVector(Center - CamLoc), Col, S, FString());
		return;
	}
	// Minimum bracket size so a far target stays readable; small breathing pad.
	const FVector2D Mid = (Min + Max) * 0.5;
	FVector2D Half = (Max - Min) * 0.5 + FVector2D(6.0f * S + 3.0f * S * Pulse, 6.0f * S + 3.0f * S * Pulse);
	Half.X = FMath::Max(Half.X, 16.0 * S);
	Half.Y = FMath::Max(Half.Y, 16.0 * S);
	const float Arm = static_cast<float>(FMath::Min(Half.X, Half.Y)) * 0.45f;
	auto Seg = [&](const FVector2D& A, const FVector2D& B)
	{
		DrawRunLine(A, B, FLinearColor(0.0f, 0.0f, 0.0f, 0.8f), 5.5f * S);
		DrawRunLine(A, B, Col, 2.6f * S);
	};
	for (int32 k = 0; k < 4; ++k)
	{
		const double Sx = (k % 2) ? 1.0 : -1.0;
		const double Sy = (k / 2) ? 1.0 : -1.0;
		const FVector2D Corner(Mid.X + Sx * Half.X, Mid.Y + Sy * Half.Y);
		Seg(Corner, Corner - FVector2D(Sx * Arm, 0.0));
		Seg(Corner, Corner - FVector2D(0.0, Sy * Arm));
	}
	// Center pip.
	DrawRunLine(Mid - FVector2D(4.0f * S, 0.0f), Mid + FVector2D(4.0f * S, 0.0f), Col, 2.0f * S);
	DrawRunLine(Mid - FVector2D(0.0f, 4.0f * S), Mid + FVector2D(0.0f, 4.0f * S), Col, 2.0f * S);
	// Target label / distance is drawn at the left edge (DrawWar), not over the target.
}

void AFpvHUD::DrawWarPip(float S)
{
	if (!CachedDrone || !CachedDrone->IsPipActive())
	{
		return;
	}
	UTextureRenderTarget2D* Rt = CachedDrone->GetPipTexture();
	const FTextureResource* Res = Rt ? Rt->GetResource() : nullptr;
	if (!Res)
	{
		return;
	}
	const float Now = GetWorld() ? static_cast<float>(GetWorld()->GetRealTimeSeconds()) : 0.0f;
	const float Size = FMath::Clamp(330.0f * S, 200.0f, 480.0f);
	const float X = Canvas->ClipX - Size - 40.0f * S;
	const float Y = Canvas->ClipY * 0.5f - Size * 0.5f + 40.0f * S;
	const bool bBlade = CachedDrone->IsBladeDeployed();
	const float Pulse = 0.5f + 0.5f * FMath::Sin(Now * 9.0f);

	// Bezel.
	const float B = 6.0f * S;
	FCanvasTileItem Bezel(FVector2D(X - B, Y - B), FVector2D(Size + 2.0f * B, Size + 2.0f * B),
		bBlade ? FLinearColor(0.35f + 0.4f * Pulse, 0.02f, 0.02f, 0.92f) : FLinearColor(0.02f, 0.025f, 0.03f, 0.9f));
	Bezel.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Bezel);
	FCanvasTileItem Pic(FVector2D(X, Y), Res, FVector2D(Size, Size), FLinearColor::White);
	Pic.BlendMode = SE_BLEND_Opaque;
	Canvas->DrawItem(Pic);

	// Corner ticks.
	const FLinearColor Tick = bBlade ? FLinearColor(1.0f, 0.25f, 0.2f, 0.95f) : FLinearColor(0.85f, 0.9f, 0.9f, 0.85f);
	const float L = 18.0f * S;
	for (int32 k = 0; k < 4; ++k)
	{
		const float Px = (k % 2) ? X + Size - 6.0f * S : X + 6.0f * S;
		const float Py = (k / 2) ? Y + Size - 6.0f * S : Y + 6.0f * S;
		const float Sx = (k % 2) ? -1.0f : 1.0f;
		const float Sy = (k / 2) ? -1.0f : 1.0f;
		DrawRunLine(FVector2D(Px, Py), FVector2D(Px + Sx * L, Py), Tick, 2.0f * S);
		DrawRunLine(FVector2D(Px, Py), FVector2D(Px, Py + Sy * L), Tick, 2.0f * S);
	}
	// Badges.
	auto Badge = [this, S](const FString& Text, float Bx, float By, const FLinearColor& Bg, const FLinearColor& Fg)
	{
		float TW = 0.0f, TH = 0.0f;
		GetTextSize(Text, TW, TH, HUDFont, 0.85f * S);
		FCanvasTileItem Tile(FVector2D(Bx, By), FVector2D(TW + 12.0f * S, TH + 4.0f * S), Bg);
		Tile.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Tile);
		DrawRunText(Text, Bx + 6.0f * S, By + 2.0f * S, 0.85f * S, Fg, false);
	};
	Badge(TEXT("3P CAM"), X + 10.0f * S, Y + 10.0f * S, FLinearColor(0.0f, 0.0f, 0.0f, 0.6f), FLinearColor(0.85f, 0.95f, 0.9f, 1.0f));
	// Recording dot.
	FCanvasTileItem Rec(FVector2D(X + Size - 22.0f * S, Y + 14.0f * S), FVector2D(8.0f * S, 8.0f * S), FLinearColor(1.0f, 0.1f, 0.08f, 0.4f + 0.6f * Pulse));
	Rec.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Rec);
	if (bBlade)
	{
		Badge(TEXT("BLADE ARMED"), X + 10.0f * S, Y + Size - 34.0f * S, FLinearColor(0.75f, 0.03f, 0.02f, 0.85f), FLinearColor::White);
	}
	const float Kmh = static_cast<float>(CachedDrone->GetVelocityCms().Size()) * 0.036f;
	DrawRunText(FString::Printf(TEXT("%.0f km/h"), Kmh), X + Size - 10.0f * S, Y + Size - 30.0f * S, 0.9f * S, FLinearColor(0.9f, 0.95f, 0.95f, 0.9f), false);
}

void AFpvHUD::DrawWarOver(const AFpvWarDirector* War, float S)
{
	const float Now = GetWorld() ? static_cast<float>(GetWorld()->GetRealTimeSeconds()) : 0.0f;
	const float W = 760.0f * S;
	const float H = 430.0f * S;
	const float Cx = Canvas->ClipX * 0.5f;
	const float X0 = Cx - W * 0.5f;
	const float Y0 = Canvas->ClipY * 0.5f - H * 0.5f;
	const EFpvWarEnd Cause = War->GetEndCause();
	const bool bFailed = Cause == EFpvWarEnd::Collateral || Cause == EFpvWarEnd::NoBlade;
	const FString InjuredLine = War->GetInjured() > 0 ? FString::Printf(TEXT("   (%d civilians injured)"), War->GetInjured()) : FString();
	const FLinearColor Accent = bFailed ? WarRed : FLinearColor(1.0f, 0.55f, 0.06f, 1.0f);

	FCanvasTileItem Bg(FVector2D(X0, Y0), FVector2D(W, H), FLinearColor(0.035f, 0.035f, 0.040f, 0.9f));
	Bg.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Bg);
	FCanvasTileItem Bar(FVector2D(X0, Y0), FVector2D(W, 5.0f * S), Accent);
	Canvas->DrawItem(Bar);

	const TCHAR* Title = TEXT("CONTRACT OVER");
	const TCHAR* Reason = TEXT("");
	switch (Cause)
	{
	case EFpvWarEnd::Collateral: Title = TEXT("COLLATERAL HIT - MISSION FAILED"); Reason = TEXT("COLLATERAL: a civilian was killed (blade, impact or blast)."); break;
	case EFpvWarEnd::NoBlade: Title = TEXT("NO KILL - DEPLOY BLADE TO STRIKE"); Reason = TEXT("BLADE NOT DEPLOYED: hold attack before impact."); break;
	case EFpvWarEnd::Crashed: Title = TEXT("CRASHED"); Reason = TEXT("CRASHED: the quad hit the world too hard."); break;
	case EFpvWarEnd::TimeExpired: Title = TEXT("TIME EXPIRED"); Reason = TEXT("TIME EXPIRED: every kill adds time."); break;
	case EFpvWarEnd::Detonated: Title = TEXT("DETONATED - NO KILL"); Reason = TEXT("The target was outside the lethal radius. Get closer before you detonate."); break;
	default: break;
	}
	const float Pulse = 0.5f + 0.5f * FMath::Sin(Now * 6.0f);
	DrawRunText(Title, Cx, Y0 + 22.0f * S, (bFailed ? 1.9f + 0.05f * Pulse : 2.2f) * S, Accent);
	DrawRunText(FString(Reason) + InjuredLine, Cx, Y0 + 80.0f * S, 1.1f * S, FLinearColor(0.85f, 0.85f, 0.88f, 1.0f));
	DrawRunText(FText::AsNumber(War->GetScore()).ToString(), Cx, Y0 + 110.0f * S, 3.0f * S, FLinearColor(1.0f, 0.85f, 0.3f, 1.0f));
	if (War->IsNewBest())
	{
		const FString Prev = War->GetPreviousBest() > 0
			? FString::Printf(TEXT("NEW BEST!   (was %s)"), *FText::AsNumber(War->GetPreviousBest()).ToString())
			: FString(TEXT("NEW BEST!"));
		DrawRunText(Prev, Cx, Y0 + 190.0f * S, (1.5f + 0.1f * Pulse) * S, FLinearColor(1.0f, 0.35f + 0.3f * Pulse, 0.85f, 1.0f));
	}
	else
	{
		DrawRunText(FString::Printf(TEXT("PERSONAL BEST  %s"), *FText::AsNumber(War->GetPersonalBest()).ToString()),
			Cx, Y0 + 192.0f * S, 1.2f * S, FLinearColor(0.75f, 0.8f, 0.85f, 1.0f));
	}
	DrawRunText(FString::Printf(TEXT("KILLS %d      BEST CHAIN %d      TIME %.1f s"), War->GetKills(), War->GetBestStreak(), War->GetRunSeconds()),
		Cx, Y0 + 250.0f * S, 1.05f * S, FLinearColor(0.92f, 0.92f, 0.92f, 1.0f));
	DrawRunText(FString::Printf(TEXT("MAP %s      MAP BEST %d kills  /  chain %d"), *War->GetMapName(), War->GetPersonalBestKills(), War->GetPersonalBestStreak()),
		Cx, Y0 + 285.0f * S, 0.95f * S, FLinearColor(0.6f, 0.62f, 0.65f, 1.0f));
	DrawRunText(TEXT("RESET (radio reset switch / B / R)  or  ENTER / A:  NEW CONTRACT        P / Esc:  menu"),
		Cx, Y0 + H - 52.0f * S, 1.0f * S, FLinearColor(0.35f, 1.0f, 0.5f, 1.0f));
}
