#include "FpvHUD.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "CanvasItem.h"
#include "FpvDisplaySubsystem.h"
#include "FpvRunDirector.h"
#include "GameFramework/PlayerController.h"
#include "Internationalization/Text.h"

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
	if (CachedDrone && !CachedDrone->IsConfigMenuOpen())
	{
		DrawOSD();
	}
}

void AFpvHUD::DrawOSD()
{
	DrawCrosshair();

	bool bArmed = CachedDrone->IsArmed();
	DrawArmedIndicator(bArmed);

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
	const FString MapLine = Run
		? FString::Printf(TEXT("RUN MODE   %s   |   Reset (radio reset switch / B / R): new run   |   P / Esc: pause"), *Run->GetMapName())
		: CachedDrone->GetMapLabel();
	FCanvasTextItem MapItem(FVector2D(50.0f, Canvas->ClipY - 95.0f), FText::FromString(MapLine),
		HUDFont, Run ? FLinearColor(1.0f, 0.7f, 0.35f) : FLinearColor(0.6f, 0.9f, 1.0f));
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
