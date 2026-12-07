#include "FpvConfigMenu.h"
#include "FpvDronePawn.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// ---------------------------------------------------------------------------------------------
// Look
// ---------------------------------------------------------------------------------------------

namespace FpvMenuStyle
{
	static const FLinearColor Panel(0.035f, 0.040f, 0.050f, 0.97f);
	static const FLinearColor Section(0.070f, 0.080f, 0.095f, 1.0f);
	static const FLinearColor Field(0.120f, 0.130f, 0.150f, 1.0f);
	static const FLinearColor FieldHover(0.180f, 0.190f, 0.215f, 1.0f);
	static const FLinearColor FieldFocus(0.090f, 0.300f, 0.520f, 1.0f);
	static const FLinearColor FieldEdit(0.850f, 0.520f, 0.080f, 1.0f);
	static const FLinearColor Accent(1.000f, 0.730f, 0.150f, 1.0f); // Betaflight yellow
	static const FLinearColor Text(0.920f, 0.920f, 0.920f, 1.0f);
	static const FLinearColor Dim(0.600f, 0.620f, 0.650f, 1.0f);
	static const FLinearColor AxisColors[3] = {
		FLinearColor(1.00f, 0.30f, 0.25f, 1.0f), // roll
		FLinearColor(0.35f, 0.90f, 0.35f, 1.0f), // pitch
		FLinearColor(0.35f, 0.60f, 1.00f, 1.0f), // yaw
	};

	static FSlateFontInfo Font(int32 Size, bool bBold = false)
	{
		return FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size);
	}

	static const FSlateBrush* White()
	{
		return FCoreStyle::Get().GetBrush("WhiteBrush");
	}
}

static bool FpvIsAcceptKey(const FKey& Key)
{
	return Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom || Key == EKeys::Virtual_Accept;
}

static bool FpvIsBackKey(const FKey& Key)
{
	return Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Virtual_Back;
}

static FString FpvFormat(float Value, int32 Decimals)
{
	switch (Decimals)
	{
	case 0: return FString::Printf(TEXT("%.0f"), Value);
	case 1: return FString::Printf(TEXT("%.1f"), Value);
	default: return FString::Printf(TEXT("%.2f"), Value);
	}
}

// ---------------------------------------------------------------------------------------------
// Value field: focusable number / option stepper.
//   Mouse: wheel or click the < > halves.  Keyboard: digits to type, Enter to commit, + / - step,
//   PageUp/PageDown x10.  Gamepad/keyboard: A/Enter enters edit mode, then D-pad / stick / arrows
//   change the value (Shift or LB/RB = x10); A/Enter or B/Esc leaves edit mode.
// ---------------------------------------------------------------------------------------------

struct FFpvFieldSpec
{
	float Min = 0.0f;
	float Max = 1.0f;
	float Step = 0.01f;
	int32 Decimals = 2;
	/** Non-empty: the value is an index into these labels. */
	TArray<FString> Options;
};

class SFpvValueField : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFpvValueField) : _MinWidth(120.0f) {}
		SLATE_ARGUMENT(TFunction<FFpvFieldSpec()>, Spec)
		SLATE_ARGUMENT(TFunction<float()>, Getter)
		SLATE_ARGUMENT(TFunction<void(float)>, Setter)
		SLATE_ARGUMENT(float, MinWidth)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		SpecFn = InArgs._Spec;
		GetFn = InArgs._Getter;
		SetFn = InArgs._Setter;

		ChildSlot
		[
			SNew(SBox)
			.MinDesiredWidth(InArgs._MinWidth)
			.HeightOverride(30.0f)
			[
				SNew(SBorder)
				.BorderImage(FpvMenuStyle::White())
				.BorderBackgroundColor_Lambda([this]() { return FSlateColor(GetBackground()); })
				.Padding(FMargin(8.0f, 2.0f))
				.VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("<")))
						.Font(FpvMenuStyle::Font(12, true))
						.ColorAndOpacity(FpvMenuStyle::Dim)
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin(8.0f, 0.0f))
					[
						SNew(STextBlock)
						.Text_Lambda([this]() { return FText::FromString(GetDisplayText()); })
						.Font(FpvMenuStyle::Font(13, true))
						.ColorAndOpacity(FpvMenuStyle::Text)
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT(">")))
						.Font(FpvMenuStyle::Font(12, true))
						.ColorAndOpacity(FpvMenuStyle::Dim)
					]
				]
			]
		];
	}

	virtual bool SupportsKeyboardFocus() const override { return true; }

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}
		const FVector2D Local = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
		const float Width = static_cast<float>(MyGeometry.GetLocalSize().X);
		if (Local.X < Width * 0.3f)
		{
			StepBy(-1.0f, MouseEvent.IsShiftDown());
		}
		else if (Local.X > Width * 0.7f)
		{
			StepBy(1.0f, MouseEvent.IsShiftDown());
		}
		return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	}

	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		StepBy(MouseEvent.GetWheelDelta() > 0.0f ? 1.0f : -1.0f, MouseEvent.IsShiftDown());
		return FReply::Handled();
	}

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		const FKey Key = InKeyEvent.GetKey();
		if (bTyping)
		{
			if (Key == EKeys::Enter || Key == EKeys::Gamepad_FaceButton_Bottom)
			{
				CommitTyping();
				return FReply::Handled();
			}
			if (FpvIsBackKey(Key))
			{
				bTyping = false;
				TypeBuffer.Reset();
				return FReply::Handled();
			}
			if (Key == EKeys::BackSpace)
			{
				TypeBuffer = TypeBuffer.LeftChop(1);
				return FReply::Handled();
			}
		}
		if (FpvIsAcceptKey(Key))
		{
			bEditing = !bEditing;
			return FReply::Handled();
		}
		if (bEditing && FpvIsBackKey(Key))
		{
			bEditing = false;
			return FReply::Handled();
		}
		if (Key == EKeys::PageUp)
		{
			StepBy(10.0f, false);
			return FReply::Handled();
		}
		if (Key == EKeys::PageDown)
		{
			StepBy(-10.0f, false);
			return FReply::Handled();
		}
		if (bEditing && (Key == EKeys::Gamepad_RightShoulder || Key == EKeys::Gamepad_LeftShoulder))
		{
			StepBy(Key == EKeys::Gamepad_RightShoulder ? 10.0f : -10.0f, false);
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	virtual FReply OnKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& InCharacterEvent) override
	{
		const TCHAR C = InCharacterEvent.GetCharacter();
		const bool bOptions = SpecFn && SpecFn().Options.Num() > 0;
		if (!bOptions && (FChar::IsDigit(C) || C == TEXT('.')))
		{
			if (!bTyping)
			{
				bTyping = true;
				TypeBuffer.Reset();
			}
			if (TypeBuffer.Len() < 8)
			{
				TypeBuffer.AppendChar(C);
			}
			return FReply::Handled();
		}
		if (!bTyping && (C == TEXT('+') || C == TEXT('=')))
		{
			StepBy(1.0f, false);
			return FReply::Handled();
		}
		if (!bTyping && (C == TEXT('-') || C == TEXT('_')))
		{
			StepBy(-1.0f, false);
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	virtual FNavigationReply OnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent) override
	{
		if (bTyping)
		{
			CommitTyping();
		}
		if (bEditing)
		{
			const EUINavigation Nav = InNavigationEvent.GetNavigationType();
			const bool bBig = InNavigationEvent.IsShiftDown();
			if (Nav == EUINavigation::Up || Nav == EUINavigation::Right)
			{
				StepBy(1.0f, bBig);
				return FNavigationReply::Stop();
			}
			if (Nav == EUINavigation::Down || Nav == EUINavigation::Left)
			{
				StepBy(-1.0f, bBig);
				return FNavigationReply::Stop();
			}
		}
		return SCompoundWidget::OnNavigation(MyGeometry, InNavigationEvent);
	}

	virtual void OnFocusLost(const FFocusEvent& InFocusEvent) override
	{
		if (bTyping)
		{
			CommitTyping();
		}
		bEditing = false;
		SCompoundWidget::OnFocusLost(InFocusEvent);
	}

private:
	FLinearColor GetBackground() const
	{
		if (bEditing || bTyping)
		{
			return FpvMenuStyle::FieldEdit;
		}
		if (HasAnyUserFocus().IsSet())
		{
			return FpvMenuStyle::FieldFocus;
		}
		return IsHovered() ? FpvMenuStyle::FieldHover : FpvMenuStyle::Field;
	}

	FString GetDisplayText() const
	{
		if (bTyping)
		{
			return TypeBuffer + TEXT("_");
		}
		if (!SpecFn || !GetFn)
		{
			return FString();
		}
		const FFpvFieldSpec Spec = SpecFn();
		const float Value = GetFn();
		if (Spec.Options.Num() > 0)
		{
			const int32 Index = FMath::Clamp(FMath::RoundToInt(Value), 0, Spec.Options.Num() - 1);
			return Spec.Options[Index];
		}
		return FpvFormat(Value, Spec.Decimals);
	}

	void StepBy(float Direction, bool bBig)
	{
		if (!SpecFn || !GetFn || !SetFn)
		{
			return;
		}
		const FFpvFieldSpec Spec = SpecFn();
		const float Value = GetFn();
		if (Spec.Options.Num() > 0)
		{
			const int32 Num = Spec.Options.Num();
			const int32 Dir = Direction > 0.0f ? 1 : -1;
			const int32 Index = FMath::Clamp(FMath::RoundToInt(Value), 0, Num - 1);
			SetFn(static_cast<float>((Index + Dir + Num) % Num));
			return;
		}
		const float Mult = bBig ? 10.0f : 1.0f;
		SetFn(Quantize(Spec, Value + Direction * Spec.Step * Mult));
	}

	static float Quantize(const FFpvFieldSpec& Spec, float Value)
	{
		float V = Value;
		if (Spec.Step > 0.0f)
		{
			V = FMath::RoundToFloat(V / Spec.Step) * Spec.Step;
		}
		return FMath::Clamp(V, Spec.Min, Spec.Max);
	}

	void CommitTyping()
	{
		bTyping = false;
		if (TypeBuffer.IsEmpty() || !SpecFn || !SetFn)
		{
			TypeBuffer.Reset();
			return;
		}
		const float Typed = FCString::Atof(*TypeBuffer);
		TypeBuffer.Reset();
		SetFn(Quantize(SpecFn(), Typed));
	}

	TFunction<FFpvFieldSpec()> SpecFn;
	TFunction<float()> GetFn;
	TFunction<void(float)> SetFn;
	bool bEditing = false;
	bool bTyping = false;
	FString TypeBuffer;
};

// ---------------------------------------------------------------------------------------------
// Button
// ---------------------------------------------------------------------------------------------

class SFpvButton : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFpvButton) : _MinWidth(110.0f) {}
		SLATE_ATTRIBUTE(FText, Text)
		SLATE_ARGUMENT(TFunction<void()>, OnClicked)
		SLATE_ARGUMENT(TFunction<bool()>, IsActive)
		SLATE_ARGUMENT(float, MinWidth)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		OnClickedFn = InArgs._OnClicked;
		IsActiveFn = InArgs._IsActive;
		ChildSlot
		[
			SNew(SBox)
			.MinDesiredWidth(InArgs._MinWidth)
			.HeightOverride(34.0f)
			[
				SNew(SBorder)
				.BorderImage(FpvMenuStyle::White())
				.BorderBackgroundColor_Lambda([this]() { return FSlateColor(GetBackground()); })
				.Padding(FMargin(14.0f, 2.0f))
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(InArgs._Text)
					.Font(FpvMenuStyle::Font(13, true))
					.ColorAndOpacity_Lambda([this]() { return FSlateColor(IsActiveNow() ? FLinearColor::Black : FpvMenuStyle::Text); })
				]
			]
		];
	}

	virtual bool SupportsKeyboardFocus() const override { return true; }

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}
		Click();
		return FReply::Handled();
	}

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		if (FpvIsAcceptKey(InKeyEvent.GetKey()))
		{
			Click();
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

private:
	bool IsActiveNow() const { return IsActiveFn && IsActiveFn(); }

	FLinearColor GetBackground() const
	{
		if (IsActiveNow())
		{
			return FpvMenuStyle::Accent;
		}
		if (HasAnyUserFocus().IsSet())
		{
			return FpvMenuStyle::FieldFocus;
		}
		return IsHovered() ? FpvMenuStyle::FieldHover : FpvMenuStyle::Field;
	}

	void Click()
	{
		if (OnClickedFn)
		{
			OnClickedFn();
		}
	}

	TFunction<void()> OnClickedFn;
	TFunction<bool()> IsActiveFn;
};

// ---------------------------------------------------------------------------------------------
// Curve graph: rate preview (stick 0..1 -> deg/s per axis) or throttle curve (0..1 -> 0..1).
// ---------------------------------------------------------------------------------------------

class SFpvCurveGraph : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SFpvCurveGraph) : _bThrottle(false), _Size(FVector2D(460.0f, 300.0f)) {}
		SLATE_ARGUMENT(TFunction<const FpvRates*()>, Rates)
		SLATE_ARGUMENT(bool, bThrottle)
		SLATE_ARGUMENT(FVector2D, Size)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		RatesFn = InArgs._Rates;
		bThrottle = InArgs._bThrottle;
		Size = InArgs._Size;
	}

	/** Top of the rate graph in deg/s (max of the three axes, rounded up to 100). */
	static float ScaleFor(const FpvRates* R)
	{
		float MaxV = 200.0f;
		if (R)
		{
			for (uint32 Axis = 0; Axis < 3; ++Axis)
			{
				MaxV = FMath::Max(MaxV, fpv_rates_max(R, Axis));
			}
		}
		return FMath::CeilToFloat(MaxV * 1.05f / 100.0f) * 100.0f;
	}

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		return Size;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FVector2D LocalSize = AllottedGeometry.GetLocalSize();
		const float W = static_cast<float>(LocalSize.X);
		const float H = static_cast<float>(LocalSize.Y);
		const FpvRates* R = RatesFn ? RatesFn() : nullptr;

		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), FpvMenuStyle::White(),
			ESlateDrawEffect::None, FLinearColor(0.015f, 0.018f, 0.022f, 1.0f));

		const float YMax = bThrottle ? 1.0f : ScaleFor(R);
		auto ToPoint = [W, H, YMax](float X01, float Y) -> FVector2f
		{
			return FVector2f(X01 * W, H - FMath::Clamp(Y / YMax, 0.0f, 1.0f) * H);
		};

		// Grid: every 10% of stick, every 100 (rates) / 10% (throttle) of output; brighter every 500 / 50%.
		const FLinearColor GridMinor(1.0f, 1.0f, 1.0f, 0.06f);
		const FLinearColor GridMajor(1.0f, 1.0f, 1.0f, 0.16f);
		for (int32 i = 0; i <= 10; ++i)
		{
			const float X = W * i / 10.0f;
			TArray<FVector2f> Line;
			Line.Add(FVector2f(X, 0.0f));
			Line.Add(FVector2f(X, H));
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), Line,
				ESlateDrawEffect::None, (i % 5 == 0) ? GridMajor : GridMinor, true, 1.0f);
		}
		const float YStep = bThrottle ? 0.1f : 100.0f;
		const int32 YLines = FMath::RoundToInt(YMax / YStep);
		for (int32 i = 0; i <= YLines; ++i)
		{
			const float Y = H - H * (i * YStep) / YMax;
			TArray<FVector2f> Line;
			Line.Add(FVector2f(0.0f, Y));
			Line.Add(FVector2f(W, Y));
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), Line,
				ESlateDrawEffect::None, (i % 5 == 0) ? GridMajor : GridMinor, true, 1.0f);
		}

		if (R)
		{
			const int32 Samples = 120;
			if (bThrottle)
			{
				// Hover reference: THR MID.
				TArray<FVector2f> Mid;
				Mid.Add(ToPoint(R->thr_mid, 0.0f));
				Mid.Add(ToPoint(R->thr_mid, 1.0f));
				FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), Mid,
					ESlateDrawEffect::None, FLinearColor(1.0f, 1.0f, 1.0f, 0.3f), true, 1.0f);

				TArray<FVector2f> Pts;
				for (int32 i = 0; i <= Samples; ++i)
				{
					const float X = static_cast<float>(i) / Samples;
					Pts.Add(ToPoint(X, fpv_rates_eval_throttle(R, X)));
				}
				FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 3, AllottedGeometry.ToPaintGeometry(), Pts,
					ESlateDrawEffect::None, FpvMenuStyle::Accent, true, 2.0f);
			}
			else
			{
				// Yaw first so roll (most important) draws on top when curves coincide.
				for (int32 Axis = 2; Axis >= 0; --Axis)
				{
					TArray<FVector2f> Pts;
					for (int32 i = 0; i <= Samples; ++i)
					{
						const float X = static_cast<float>(i) / Samples;
						Pts.Add(ToPoint(X, fpv_rates_eval(R, static_cast<uint32>(Axis), X)));
					}
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 3, AllottedGeometry.ToPaintGeometry(), Pts,
						ESlateDrawEffect::None, FpvMenuStyle::AxisColors[Axis], true, 2.0f);
				}
			}
		}
		return LayerId + 4;
	}

private:
	TFunction<const FpvRates*()> RatesFn;
	bool bThrottle = false;
	FVector2D Size = FVector2D(460.0f, 300.0f);
};

// ---------------------------------------------------------------------------------------------
// Betaflight rate columns per rates type (labels, display scale from CLI units, UI range/step),
// as in Betaflight Configurator's PID Tuning > Rates.
// ---------------------------------------------------------------------------------------------

namespace
{
	struct FFpvRateColumn
	{
		const TCHAR* Label;
		float Scale; // display = cli * Scale
		float Min;
		float Max;
		float Step;
		int32 Decimals;
	};

	// [rates_type][column]: column 0 = *_rc_rate, 1 = *_srate, 2 = *_expo
	const FFpvRateColumn FpvRateColumns[5][3] = {
		// BETAFLIGHT
		{ { TEXT("RC Rate"), 0.01f, 0.01f, 2.55f, 0.01f, 2 }, { TEXT("Super Rate"), 0.01f, 0.0f, 1.0f, 0.01f, 2 }, { TEXT("RC Expo"), 0.01f, 0.0f, 1.0f, 0.01f, 2 } },
		// RACEFLIGHT
		{ { TEXT("Rate"), 10.0f, 10.0f, 2000.0f, 10.0f, 0 }, { TEXT("Acro+"), 1.0f, 0.0f, 255.0f, 1.0f, 0 }, { TEXT("Expo"), 1.0f, 0.0f, 100.0f, 1.0f, 0 } },
		// KISS
		{ { TEXT("RC Rate"), 0.01f, 0.01f, 2.55f, 0.01f, 2 }, { TEXT("Rate"), 0.01f, 0.0f, 0.99f, 0.01f, 2 }, { TEXT("RC Curve"), 0.01f, 0.0f, 1.0f, 0.01f, 2 } },
		// ACTUAL
		{ { TEXT("Center Sensitivity"), 10.0f, 10.0f, 2000.0f, 10.0f, 0 }, { TEXT("Max Rate"), 10.0f, 0.0f, 2000.0f, 10.0f, 0 }, { TEXT("Expo"), 0.01f, 0.0f, 1.0f, 0.01f, 2 } },
		// QUICK
		{ { TEXT("RC Rate"), 0.01f, 0.01f, 2.55f, 0.01f, 2 }, { TEXT("Max Rate"), 10.0f, 0.0f, 2000.0f, 10.0f, 0 }, { TEXT("Expo"), 0.01f, 0.0f, 1.0f, 0.01f, 2 } },
	};

	const TCHAR* FpvRatesTypeNames[5] = { TEXT("BETAFLIGHT"), TEXT("RACEFLIGHT"), TEXT("KISS"), TEXT("ACTUAL"), TEXT("QUICK") };
	const TCHAR* FpvAxisNames[3] = { TEXT("ROLL"), TEXT("PITCH"), TEXT("YAW") };

	const FFpvRateColumn& FpvColumn(uint32 RatesType, int32 Column)
	{
		return FpvRateColumns[FMath::Min<uint32>(RatesType, 4u)][FMath::Clamp(Column, 0, 2)];
	}

	FpvAxisRates& FpvAxis(FpvRates& R, int32 Axis)
	{
		return Axis == 0 ? R.roll : (Axis == 1 ? R.pitch : R.yaw);
	}

	const FpvAxisRates& FpvAxis(const FpvRates& R, int32 Axis)
	{
		return Axis == 0 ? R.roll : (Axis == 1 ? R.pitch : R.yaw);
	}

	FString FpvCliFilePath()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config"), TEXT("SentientFPV"), TEXT("betaflight_cli.txt"));
	}

	TSharedRef<SWidget> FpvLabel(const FString& Text, int32 Size = 12, const FLinearColor& Color = FpvMenuStyle::Dim, bool bBold = false)
	{
		return SNew(STextBlock).Text(FText::FromString(Text)).Font(FpvMenuStyle::Font(Size, bBold)).ColorAndOpacity(Color);
	}

	TSharedRef<SWidget> FpvSection(const FString& Title, TSharedRef<SWidget> Content)
	{
		return SNew(SBorder)
			.BorderImage(FpvMenuStyle::White())
			.BorderBackgroundColor(FpvMenuStyle::Section)
			.Padding(FMargin(14.0f, 10.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
				[
					FpvLabel(Title, 13, FpvMenuStyle::Accent, true)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Content
				]
			];
	}
}

float SFpvConfigMenu::GetRateDisplay(int32 Axis, int32 Column) const
{
	const FpvAxisRates& A = FpvAxis(Working.rates, Axis);
	const float Cli = Column == 0 ? A.rc_rate : (Column == 1 ? A.srate : A.expo);
	return Cli * FpvColumn(Working.rates.rates_type, Column).Scale;
}

void SFpvConfigMenu::SetRateDisplay(int32 Axis, int32 Column, float Display)
{
	const FFpvRateColumn& Col = FpvColumn(Working.rates.rates_type, Column);
	// Betaflight stores these as integers (uint8).
	const float Cli = FMath::Clamp(FMath::RoundToFloat(Display / Col.Scale), Column == 0 ? 1.0f : 0.0f, 255.0f);
	FpvAxisRates& A = FpvAxis(Working.rates, Axis);
	if (Column == 0) { A.rc_rate = Cli; }
	else if (Column == 1) { A.srate = Cli; }
	else { A.expo = Cli; }
	ApplyWorking();
}

// ---------------------------------------------------------------------------------------------
// Menu
// ---------------------------------------------------------------------------------------------

void SFpvConfigMenu::Construct(const FArguments& InArgs)
{
	Pawn = InArgs._Pawn;
	fpv_profile_default(&Working);
	if (AFpvDronePawn* P = Pawn.Get())
	{
		Working = P->GetProfile();
	}
	Original = Working;

	const uint32 PresetCount = fpv_quad_preset_count();
	for (uint32 i = 0; i < PresetCount; ++i)
	{
		const char* Name = fpv_quad_preset_name(i);
		PresetNames.Add(Name ? FString(UTF8_TO_TCHAR(Name)) : FString::Printf(TEXT("Preset %u"), i));
	}

	TSharedRef<SWidget> RatesTab = BuildRatesTab();
	TSharedRef<SWidget> QuadTab = BuildQuadTab();
	TSharedRef<SWidget> CliTab = BuildCliTab();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FpvMenuStyle::White())
		.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(1240.0f)
			[
				SNew(SBorder)
				.BorderImage(FpvMenuStyle::White())
				.BorderBackgroundColor(FpvMenuStyle::Panel)
				.Padding(FMargin(22.0f, 16.0f))
				[
					SNew(SVerticalBox)
					// Header: title + tabs
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 12.0f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.0f, 0.0f, 28.0f, 0.0f))
						[
							FpvLabel(TEXT("SENTIENTFPV SETUP"), 20, FpvMenuStyle::Text, true)
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(0, TEXT("RATES")) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(1, TEXT("QUAD")) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(2, TEXT("CLI IMPORT")) ]
						+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center)
						[
							FpvLabel(TEXT("Tab / LB RB: switch tab    Enter / A: edit value    Esc / P / B / Start: resume"), 11)
						]
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SAssignNew(Switcher, SWidgetSwitcher)
						.WidgetIndex(0)
						+ SWidgetSwitcher::Slot() [ RatesTab ]
						+ SWidgetSwitcher::Slot() [ QuadTab ]
						+ SWidgetSwitcher::Slot() [ CliTab ]
					]
					// Footer
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 14.0f, 0.0f, 0.0f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text_Lambda([this]() { return StatusText; })
							.Font(FpvMenuStyle::Font(11))
							.ColorAndOpacity(FpvMenuStyle::Dim)
							.AutoWrapText(true)
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
						[
							SNew(SFpvButton)
							.Text(FText::FromString(TEXT("REVERT")))
							.OnClicked([this]()
							{
								Working = Original;
								ApplyWorking();
								SetStatus(TEXT("Reverted to the values from when the menu opened."));
							})
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
						[
							SNew(SFpvButton)
							.Text(FText::FromString(TEXT("DEFAULTS")))
							.OnClicked([this]()
							{
								FpvProfile Defaults;
								fpv_profile_default(&Defaults);
								if (ActiveTab == 1)
								{
									Working.quad = Defaults.quad;
									SetStatus(TEXT("QUAD tab reset to the 5\" freestyle 6S defaults."));
								}
								else
								{
									Working.rates = Defaults.rates;
									SetStatus(TEXT("Rates reset to Betaflight defaults (RC Rate 1.00, Super Rate 0.70, Expo 0)."));
								}
								ApplyWorking();
							})
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
						[
							SNew(SFpvButton)
							.Text(FText::FromString(TEXT("SAVE & RESUME")))
							.MinWidth(170.0f)
							.OnClicked([this]() { Close(); })
						]
					]
				]
			]
		]
	];

	ApplyWorking();
	InitialFocus = TabFirstFocus[0];
	PendingFocus = InitialFocus;
	PendingFocusFrames = 2;

	FString ProfilePath;
	if (AFpvDronePawn* P = Pawn.Get())
	{
		ProfilePath = P->GetProfilePath();
	}
	SetStatus(FString::Printf(TEXT("Sim paused. Changes apply live and are saved to %s on resume."), *ProfilePath));
}

TSharedRef<SWidget> SFpvConfigMenu::MakeTabButton(int32 Index, const FString& Label)
{
	return SNew(SFpvButton)
		.Text(FText::FromString(Label))
		.IsActive([this, Index]() { return ActiveTab == Index; })
		.OnClicked([this, Index]() { SetTab(Index); });
}

TSharedRef<SWidget> SFpvConfigMenu::BuildRatesTab()
{
	// Rates type + per-axis table
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel);
	Grid->AddSlot(0, 0).Padding(FMargin(0.0f, 0.0f, 12.0f, 6.0f)).VAlign(VAlign_Center)
	[
		FpvLabel(TEXT(""))
	];
	for (int32 Col = 0; Col < 3; ++Col)
	{
		Grid->AddSlot(Col + 1, 0).Padding(FMargin(4.0f, 0.0f, 4.0f, 6.0f)).HAlign(HAlign_Center)
		[
			SNew(STextBlock)
			.Text_Lambda([this, Col]() { return FText::FromString(FpvColumn(Working.rates.rates_type, Col).Label); })
			.Font(FpvMenuStyle::Font(12, true))
			.ColorAndOpacity(FpvMenuStyle::Text)
		];
	}
	Grid->AddSlot(4, 0).Padding(FMargin(12.0f, 0.0f, 0.0f, 6.0f)).HAlign(HAlign_Center)
	[
		FpvLabel(TEXT("Max Vel [deg/s]"), 12, FpvMenuStyle::Text, true)
	];

	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Grid->AddSlot(0, Axis + 1).Padding(FMargin(0.0f, 3.0f, 12.0f, 3.0f)).VAlign(VAlign_Center)
		[
			FpvLabel(FpvAxisNames[Axis], 13, FpvMenuStyle::AxisColors[Axis], true)
		];
		for (int32 Col = 0; Col < 3; ++Col)
		{
			TSharedRef<SFpvValueField> Field = SNew(SFpvValueField)
				.MinWidth(130.0f)
				.Spec([this, Col]()
				{
					const FFpvRateColumn& C = FpvColumn(Working.rates.rates_type, Col);
					FFpvFieldSpec S;
					S.Min = C.Min;
					S.Max = C.Max;
					S.Step = C.Step;
					S.Decimals = C.Decimals;
					return S;
				})
				.Getter([this, Axis, Col]() { return GetRateDisplay(Axis, Col); })
				.Setter([this, Axis, Col](float V) { SetRateDisplay(Axis, Col, V); });
			Grid->AddSlot(Col + 1, Axis + 1).Padding(FMargin(4.0f, 3.0f))
			[
				Field
			];
		}
		Grid->AddSlot(4, Axis + 1).Padding(FMargin(12.0f, 3.0f, 0.0f, 3.0f)).HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text_Lambda([this, Axis]() { return FText::AsNumber(FMath::RoundToInt(fpv_rates_max(&Working.rates, static_cast<uint32>(Axis)))); })
			.Font(FpvMenuStyle::Font(14, true))
			.ColorAndOpacity(FpvMenuStyle::AxisColors[Axis])
		];
	}

	auto MakeField = [](TFunction<FFpvFieldSpec()> Spec, TFunction<float()> Get, TFunction<void(float)> Set) -> TSharedRef<SFpvValueField>
	{
		return SNew(SFpvValueField).MinWidth(130.0f).Spec(Spec).Getter(Get).Setter(Set);
	};

	TSharedRef<SFpvValueField> RatesTypeField = MakeField(
		[]()
		{
			FFpvFieldSpec S;
			for (const TCHAR* Name : FpvRatesTypeNames)
			{
				S.Options.Emplace(Name);
			}
			return S;
		},
		[this]() { return static_cast<float>(Working.rates.rates_type); },
		[this](float V)
		{
			const uint32 NewType = static_cast<uint32>(FMath::Clamp(FMath::RoundToInt(V), 0, 4));
			if (NewType == Working.rates.rates_type)
			{
				return;
			}
			// Like the Configurator: switching type loads that type's default curve (~670 deg/s).
			Working.rates.rates_type = NewType;
			FpvAxisRates Def;
			if (fpv_rates_type_default_axis(NewType, &Def))
			{
				Def.rate_limit = Working.rates.roll.rate_limit; Working.rates.roll = Def;
				Def.rate_limit = Working.rates.pitch.rate_limit; Working.rates.pitch = Def;
				Def.rate_limit = Working.rates.yaw.rate_limit; Working.rates.yaw = Def;
			}
			ApplyWorking();
			SetStatus(FString::Printf(TEXT("Rates type %s: loaded its default curve (like Betaflight Configurator)."), FpvRatesTypeNames[NewType]));
		});
	TabFirstFocus[0] = RatesTypeField;

	auto Unit = [](float Min, float Max, float Step, int32 Decimals)
	{
		return [Min, Max, Step, Decimals]()
		{
			FFpvFieldSpec S;
			S.Min = Min;
			S.Max = Max;
			S.Step = Step;
			S.Decimals = Decimals;
			return S;
		};
	};

	TSharedRef<SWidget> Throttle =
		SNew(SGridPanel)
		+ SGridPanel::Slot(0, 0).Padding(FMargin(0.0f, 3.0f, 12.0f, 3.0f)).VAlign(VAlign_Center) [ FpvLabel(TEXT("Throttle MID"), 12, FpvMenuStyle::Text) ]
		+ SGridPanel::Slot(1, 0).Padding(FMargin(4.0f, 3.0f))
		[
			MakeField(Unit(0.0f, 1.0f, 0.01f, 2),
				[this]() { return Working.rates.thr_mid; },
				[this](float V) { Working.rates.thr_mid = V; ApplyWorking(); })
		]
		+ SGridPanel::Slot(2, 0).Padding(FMargin(18.0f, 3.0f, 12.0f, 3.0f)).VAlign(VAlign_Center) [ FpvLabel(TEXT("Throttle EXPO"), 12, FpvMenuStyle::Text) ]
		+ SGridPanel::Slot(3, 0).Padding(FMargin(4.0f, 3.0f))
		[
			MakeField(Unit(0.0f, 1.0f, 0.01f, 2),
				[this]() { return Working.rates.thr_expo; },
				[this](float V) { Working.rates.thr_expo = V; ApplyWorking(); })
		]
		+ SGridPanel::Slot(0, 1).Padding(FMargin(0.0f, 3.0f, 12.0f, 3.0f)).VAlign(VAlign_Center) [ FpvLabel(TEXT("Throttle Limit"), 12, FpvMenuStyle::Text) ]
		+ SGridPanel::Slot(1, 1).Padding(FMargin(4.0f, 3.0f))
		[
			MakeField([]()
				{
					FFpvFieldSpec S;
					S.Options = { TEXT("OFF"), TEXT("SCALE"), TEXT("CLIP") };
					return S;
				},
				[this]() { return static_cast<float>(Working.rates.throttle_limit_type); },
				[this](float V) { Working.rates.throttle_limit_type = static_cast<uint32>(FMath::Clamp(FMath::RoundToInt(V), 0, 2)); ApplyWorking(); })
		]
		+ SGridPanel::Slot(2, 1).Padding(FMargin(18.0f, 3.0f, 12.0f, 3.0f)).VAlign(VAlign_Center) [ FpvLabel(TEXT("Throttle Limit %"), 12, FpvMenuStyle::Text) ]
		+ SGridPanel::Slot(3, 1).Padding(FMargin(4.0f, 3.0f))
		[
			MakeField(Unit(25.0f, 100.0f, 1.0f, 0),
				[this]() { return Working.rates.throttle_limit_percent; },
				[this](float V) { Working.rates.throttle_limit_percent = V; ApplyWorking(); })
		];

	TSharedRef<SWidget> QuickExpoRow =
		SNew(SHorizontalBox)
		.Visibility_Lambda([this]() { return Working.rates.rates_type == 4 ? EVisibility::Visible : EVisibility::Collapsed; })
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
		[
			FpvLabel(TEXT("Quick Rates RC Expo (quickrates_rc_expo)"), 12, FpvMenuStyle::Text)
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			MakeField([]()
				{
					FFpvFieldSpec S;
					S.Options = { TEXT("OFF"), TEXT("ON") };
					return S;
				},
				[this]() { return Working.rates.quick_rates_rc_expo ? 1.0f : 0.0f; },
				[this](float V) { Working.rates.quick_rates_rc_expo = V > 0.5f; ApplyWorking(); })
		];

	return SNew(SHorizontalBox)
		// Left: type, per-axis table, throttle
		+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 14.0f, 0.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				FpvSection(TEXT("RATES"),
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
						[
							FpvLabel(TEXT("Rates Type"), 12, FpvMenuStyle::Text, true)
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							RatesTypeField
						]
					]
					+ SVerticalBox::Slot().AutoHeight() [ Grid ]
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 8.0f, 0.0f, 0.0f)) [ QuickExpoRow ])
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 12.0f, 0.0f, 0.0f))
			[
				FpvSection(TEXT("THROTTLE"), Throttle)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
			[
				SNew(SBox)
				.WidthOverride(640.0f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("Same units, ranges and step sizes as Betaflight Configurator. Values are stored as the "
						"Betaflight CLI integers (roll_rc_rate, roll_srate, roll_expo, thr_mid, thr_expo), so a BF profile carries over exactly.")))
					.Font(FpvMenuStyle::Font(10))
					.ColorAndOpacity(FpvMenuStyle::Dim)
					.AutoWrapText(true)
				]
			]
		]
		// Right: previews
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				FpvSection(TEXT("RATES PREVIEW"),
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 6.0f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 14.0f, 0.0f)) [ FpvLabel(TEXT("ROLL"), 11, FpvMenuStyle::AxisColors[0], true) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 14.0f, 0.0f)) [ FpvLabel(TEXT("PITCH"), 11, FpvMenuStyle::AxisColors[1], true) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 14.0f, 0.0f)) [ FpvLabel(TEXT("YAW"), 11, FpvMenuStyle::AxisColors[2], true) ]
						+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right)
						[
							SNew(STextBlock)
							.Text_Lambda([this]()
							{
								return FText::FromString(FString::Printf(TEXT("top %.0f deg/s, grid 100"), SFpvCurveGraph::ScaleFor(&Working.rates)));
							})
							.Font(FpvMenuStyle::Font(10))
							.ColorAndOpacity(FpvMenuStyle::Dim)
						]
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SFpvCurveGraph)
						.Rates([this]() -> const FpvRates* { return &Working.rates; })
						.Size(FVector2D(470.0f, 290.0f))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f))
					[
						FpvLabel(TEXT("stick 0% -> 100% (grid 10%)"), 10)
					])
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 12.0f, 0.0f, 0.0f))
			[
				FpvSection(TEXT("THROTTLE CURVE"),
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SFpvCurveGraph)
						.Rates([this]() -> const FpvRates* { return &Working.rates; })
						.bThrottle(true)
						.Size(FVector2D(470.0f, 120.0f))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f))
					[
						FpvLabel(TEXT("stick -> throttle; vertical line = Throttle MID"), 10)
					])
			]
		];
}

TSharedRef<SWidget> SFpvConfigMenu::BuildQuadTab()
{
	auto Unit = [](float Min, float Max, float Step, int32 Decimals)
	{
		return [Min, Max, Step, Decimals]()
		{
			FFpvFieldSpec S;
			S.Min = Min;
			S.Max = Max;
			S.Step = Step;
			S.Decimals = Decimals;
			return S;
		};
	};
	auto MakeField = [](TFunction<FFpvFieldSpec()> Spec, TFunction<float()> Get, TFunction<void(float)> Set) -> TSharedRef<SFpvValueField>
	{
		return SNew(SFpvValueField).MinWidth(220.0f).Spec(Spec).Getter(Get).Setter(Set);
	};

	TSharedRef<SFpvValueField> PresetField = MakeField(
		[this]()
		{
			FFpvFieldSpec S;
			S.Options = PresetNames;
			return S;
		},
		[this]() { return static_cast<float>(Working.quad.preset); },
		[this](float V)
		{
			const uint32 Preset = static_cast<uint32>(FMath::Max(0, FMath::RoundToInt(V)));
			FpvQuadSetup Setup;
			if (fpv_quad_setup_default(Preset, &Setup))
			{
				Working.quad = Setup;
				ApplyWorking();
				SetStatus(FString::Printf(TEXT("Preset %s: weight, motor thrust and camera set to its defaults."),
					PresetNames.IsValidIndex(static_cast<int32>(Preset)) ? *PresetNames[static_cast<int32>(Preset)] : TEXT("")));
			}
		});
	TabFirstFocus[1] = PresetField;

	TSharedRef<SGridPanel> Grid = SNew(SGridPanel);
	int32 Row = 0;
	auto AddRow = [&Grid, &Row](const FString& Label, TSharedRef<SWidget> Field, const FString& Hint)
	{
		Grid->AddSlot(0, Row).Padding(FMargin(0.0f, 5.0f, 16.0f, 5.0f)).VAlign(VAlign_Center)
		[
			FpvLabel(Label, 13, FpvMenuStyle::Text, true)
		];
		Grid->AddSlot(1, Row).Padding(FMargin(0.0f, 5.0f))
		[
			Field
		];
		Grid->AddSlot(2, Row).Padding(FMargin(16.0f, 5.0f, 0.0f, 5.0f)).VAlign(VAlign_Center)
		[
			FpvLabel(Hint, 11)
		];
		++Row;
	};

	AddRow(TEXT("Preset"), PresetField, TEXT("Airframe: frame size, drag and inertia. Loads typical weight and thrust."));
	AddRow(TEXT("All-up weight [g]"),
		MakeField(Unit(50.0f, 3000.0f, 5.0f, 0),
			[this]() { return Working.quad.auw_g; },
			[this](float V) { Working.quad.auw_g = V; ApplyWorking(); }),
		TEXT("Ready to fly, battery included. 5\" 6S freestyle: 550-700 g (default 560 g, was 650 g)."));
	AddRow(TEXT("Max thrust per motor [g]"),
		MakeField(Unit(50.0f, 5000.0f, 10.0f, 0),
			[this]() { return Working.quad.motor_thrust_g; },
			[this](float V) { Working.quad.motor_thrust_g = V; ApplyWorking(); }),
		TEXT("Static thrust of one motor + prop at full throttle (motor thrust table). 2306/2207 on 6S, 5.1\": 1500-1900 g."));
	AddRow(TEXT("Camera uptilt [deg]"),
		MakeField(Unit(0.0f, 80.0f, 1.0f, 0),
			[this]() { return Working.quad.camera_tilt_deg; },
			[this](float V) { Working.quad.camera_tilt_deg = V; ApplyWorking(); }),
		TEXT("FPV camera angle. Freestyle 25-35, race 35-50, cinewhoop 0-20. More tilt = faster forward flight looks level."));
	AddRow(TEXT("Camera FOV [deg]"),
		MakeField(Unit(60.0f, 160.0f, 1.0f, 0),
			[this]() { return Working.quad.fov_deg; },
			[this](float V) { Working.quad.fov_deg = V; ApplyWorking(); }),
		TEXT("Horizontal field of view. Digital FPV systems are roughly 120-150."));

	TSharedRef<SWidget> Derived =
		SNew(STextBlock)
		.Text_Lambda([this]()
		{
			FpvQuadStats Stats;
			if (!fpv_quad_setup_stats(&Working.quad, &Stats))
			{
				return FText::GetEmpty();
			}
			return FText::FromString(FString::Printf(
				TEXT("Thrust-to-weight  %.1f : 1        Total thrust  %.2f kg        Hover  ~%.0f%% motor        Mass  %.0f g\n")
				TEXT("Inertia scales with weight; PID gains are rescaled so the quad stays as locked-in as the reference tune."),
				Stats.thrust_to_weight, Stats.max_thrust_n / 9.81f, Stats.hover_motor * 100.0f, Stats.mass_kg * 1000.0f));
		})
		.Font(FpvMenuStyle::Font(12))
		.ColorAndOpacity(FpvMenuStyle::Text);

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			FpvSection(TEXT("QUAD"), Grid)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 12.0f, 0.0f, 0.0f))
		[
			FpvSection(TEXT("DERIVED"), Derived)
		];
}

TSharedRef<SWidget> SFpvConfigMenu::BuildCliTab()
{
	TSharedRef<SFpvButton> ImportButton = SNew(SFpvButton)
		.Text(FText::FromString(TEXT("IMPORT PASTED TEXT")))
		.MinWidth(200.0f)
		.OnClicked([this]()
		{
			ImportCliText(CliInput.IsValid() ? CliInput->GetText().ToString() : FString(), TEXT("pasted text"));
		});
	TabFirstFocus[2] = ImportButton;

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(FMargin(0.0f, 0.0f, 14.0f, 0.0f))
		[
			FpvSection(TEXT("IMPORT FROM BETAFLIGHT"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(TEXT("In Betaflight Configurator's CLI type `diff all` (or `dump`), copy the output and paste it here "
						"(Ctrl+V), or save it to %s. The selected rateprofile's rates_type, *_rc_rate, *_srate, *_expo, *_rate_limit, thr_mid, "
						"thr_expo and throttle_limit_* are imported; everything else is ignored."), *FpvCliFilePath())))
					.Font(FpvMenuStyle::Font(11))
					.ColorAndOpacity(FpvMenuStyle::Dim)
					.AutoWrapText(true)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(330.0f)
					[
						SAssignNew(CliInput, SMultiLineEditableTextBox)
						.Font(FpvMenuStyle::Font(11))
						.HintText(FText::FromString(TEXT("rateprofile 0\nset rates_type = ACTUAL\nset roll_rc_rate = 7\nset roll_srate = 67\n...")))
						.AutoWrapText(false)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 8.0f, 0.0f))
					[
						ImportButton
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SFpvButton)
						.Text(FText::FromString(TEXT("IMPORT betaflight_cli.txt")))
						.MinWidth(220.0f)
						.OnClicked([this]()
						{
							FString Text;
							const FString Path = FpvCliFilePath();
							if (FFileHelper::LoadFileToString(Text, *Path))
							{
								ImportCliText(Text, Path);
							}
							else
							{
								SetStatus(FString::Printf(TEXT("Could not read %s"), *Path));
							}
						})
					]
				])
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			FpvSection(TEXT("EXPORT TO BETAFLIGHT"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("Current rates as CLI commands. Select all (Ctrl+A), copy (Ctrl+C) and paste into the Betaflight CLI "
						"to put these rates on the real quad.")))
					.Font(FpvMenuStyle::Font(11))
					.ColorAndOpacity(FpvMenuStyle::Dim)
					.AutoWrapText(true)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(380.0f)
					[
						SAssignNew(CliExport, SMultiLineEditableTextBox)
						.Font(FpvMenuStyle::Font(11))
						.IsReadOnly(true)
						.Text_Lambda([this]() { return ExportText; })
					]
				])
		];
}

void SFpvConfigMenu::ImportCliText(const FString& Text, const FString& Source)
{
	if (Text.TrimStartAndEnd().IsEmpty())
	{
		SetStatus(TEXT("Nothing to import: paste a Betaflight `diff all` / `dump` first."));
		return;
	}
	const uint32 Count = fpv_rates_import_betaflight_cli(TCHAR_TO_UTF8(*Text), &Working.rates);
	if (Count == 0)
	{
		SetStatus(FString::Printf(TEXT("No rate settings found in %s."), *Source));
		return;
	}
	ApplyWorking();
	SetStatus(FString::Printf(TEXT("Imported %u rate settings from %s (rates type %s). See the RATES tab."),
		Count, *Source, FpvRatesTypeNames[FMath::Min<uint32>(Working.rates.rates_type, 4u)]));
}

void SFpvConfigMenu::ApplyWorking()
{
	if (AFpvDronePawn* P = Pawn.Get())
	{
		P->ApplyProfile(Working);
	}
	char* Cli = fpv_rates_to_betaflight_cli(&Working.rates);
	if (Cli)
	{
		ExportText = FText::FromString(FString(UTF8_TO_TCHAR(Cli)));
		fpv_free_string(Cli);
	}
}

void SFpvConfigMenu::SetStatus(const FString& Text)
{
	StatusText = FText::FromString(Text);
}

void SFpvConfigMenu::SetTab(int32 Index)
{
	ActiveTab = (Index % 3 + 3) % 3;
	if (Switcher.IsValid())
	{
		Switcher->SetActiveWidgetIndex(ActiveTab);
	}
	// Focus the new tab's first control once it has been arranged (next frame).
	PendingFocus = TabFirstFocus[ActiveTab];
	PendingFocusFrames = 1;
}

void SFpvConfigMenu::Close()
{
	if (AFpvDronePawn* P = Pawn.Get())
	{
		P->CloseConfigMenu();
	}
}

bool SFpvConfigMenu::IsTextEntryFocused() const
{
	return (CliInput.IsValid() && CliInput->HasAnyUserFocusOrFocusedDescendants())
		|| (CliExport.IsValid() && CliExport->HasAnyUserFocusOrFocusedDescendants());
}

FReply SFpvConfigMenu::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	const bool bText = IsTextEntryFocused();

	if (Key == EKeys::Escape || Key == EKeys::Gamepad_Special_Right || Key == EKeys::Gamepad_Special_Left
		|| Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Virtual_Back || (!bText && Key == EKeys::P))
	{
		Close();
		return FReply::Handled();
	}
	if (Key == EKeys::Gamepad_RightShoulder || (!bText && Key == EKeys::Tab && !InKeyEvent.IsShiftDown()))
	{
		SetTab(ActiveTab + 1);
		return FReply::Handled();
	}
	if (Key == EKeys::Gamepad_LeftShoulder || (!bText && Key == EKeys::Tab && InKeyEvent.IsShiftDown()))
	{
		SetTab(ActiveTab - 1);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SFpvConfigMenu::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Clicking the background swallows the click (so it never reaches the game viewport).
	return FReply::Handled();
}

void SFpvConfigMenu::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (PendingFocus.IsValid())
	{
		if (PendingFocusFrames > 0)
		{
			--PendingFocusFrames;
		}
		else
		{
			FSlateApplication::Get().SetAllUserFocus(PendingFocus, EFocusCause::Navigation);
			PendingFocus.Reset();
		}
	}
}
