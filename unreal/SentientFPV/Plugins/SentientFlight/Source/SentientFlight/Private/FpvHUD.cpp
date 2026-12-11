#include "FpvHUD.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "CanvasItem.h"
#include "FpvDisplaySubsystem.h"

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

	FCanvasTextItem MapItem(FVector2D(50.0f, Canvas->ClipY - 95.0f), FText::FromString(CachedDrone->GetMapLabel()),
		HUDFont, FLinearColor(0.6f, 0.9f, 1.0f));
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
