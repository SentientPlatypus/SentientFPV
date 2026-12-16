#pragma once

// Shared look and widgets of the SentientFPV menus (setup, main menu, pause, input test).

#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
extern "C" {
#include "fpv_ffi.h"
}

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

	inline FSlateFontInfo Font(int32 Size, bool bBold = false)
	{
		return FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size);
	}

	inline const FSlateBrush* White()
	{
		return FCoreStyle::Get().GetBrush("WhiteBrush");
	}
}

inline bool FpvIsAcceptKey(const FKey& Key)
{
	return Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom || Key == EKeys::Virtual_Gamepad_Accept.GetVirtualKey();
}

inline bool FpvIsBackKey(const FKey& Key)
{
	return Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Virtual_Gamepad_Back.GetVirtualKey();
}

inline FString FpvFormat(float Value, int32 Decimals)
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
	SLATE_BEGIN_ARGS(SFpvButton) : _MinWidth(110.0f), _bFocusable(true) {}
		SLATE_ATTRIBUTE(FText, Text)
		SLATE_ARGUMENT(TFunction<void()>, OnClicked)
		SLATE_ARGUMENT(TFunction<bool()>, IsActive)
		SLATE_ARGUMENT(float, MinWidth)
		SLATE_ARGUMENT(bool, bFocusable)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		bFocusable = InArgs._bFocusable;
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

	virtual bool SupportsKeyboardFocus() const override { return bFocusable; }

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

	bool bFocusable = true;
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

inline TSharedRef<SWidget> FpvLabel(const FString& Text, int32 Size = 12, const FLinearColor& Color = FpvMenuStyle::Dim, bool bBold = false)
{
	return SNew(STextBlock).Text(FText::FromString(Text)).Font(FpvMenuStyle::Font(Size, bBold)).ColorAndOpacity(Color);
}

inline TSharedRef<SWidget> FpvSection(const FString& Title, TSharedRef<SWidget> Content)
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

// ---------------------------------------------------------------------------------------------
// Tile: large focusable card (main menu, pause menu, map picker). Disabled tiles are shown but
// cannot be focused or clicked (COMING SOON, map not built).
// ---------------------------------------------------------------------------------------------

class SFpvTile : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFpvTile)
		: _Size(FVector2D(300.0f, 90.0f)), _bEnabled(true), _TitleSize(20), _Accent(FpvMenuStyle::Accent) {}
		SLATE_ARGUMENT(FString, Title)
		/** Optional live title; when bound it replaces Title. */
		SLATE_ATTRIBUTE(FText, TitleText)
		SLATE_ARGUMENT(FString, Subtitle)
		SLATE_ARGUMENT(FString, Badge)
		SLATE_ARGUMENT(FVector2D, Size)
		SLATE_ARGUMENT(bool, bEnabled)
		SLATE_ARGUMENT(int32, TitleSize)
		SLATE_ARGUMENT(FLinearColor, Accent)
		SLATE_ARGUMENT(TFunction<void()>, OnClicked)
		SLATE_ARGUMENT(TFunction<bool()>, IsHighlighted)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		bTileEnabled = InArgs._bEnabled;
		OnClickedFn = InArgs._OnClicked;
		IsHighlightedFn = InArgs._IsHighlighted;
		const FLinearColor AccentColor = bTileEnabled ? InArgs._Accent : FLinearColor(0.25f, 0.27f, 0.30f, 1.0f);

		ChildSlot
		[
			SNew(SBox)
			.WidthOverride(static_cast<float>(InArgs._Size.X))
			.HeightOverride(static_cast<float>(InArgs._Size.Y))
			[
				SNew(SBorder)
				.BorderImage(FpvMenuStyle::White())
				.BorderBackgroundColor_Lambda([this]() { return FSlateColor(GetBackground()); })
				.Padding(FMargin(0.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SBox).WidthOverride(5.0f)
						[
							SNew(SBorder).BorderImage(FpvMenuStyle::White()).BorderBackgroundColor(AccentColor)
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(FMargin(16.0f, 10.0f)).VAlign(VAlign_Center)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(InArgs._TitleText.IsBound() || !InArgs._TitleText.Get().IsEmpty() ? InArgs._TitleText : TAttribute<FText>(FText::FromString(InArgs._Title)))
								.Font(FpvMenuStyle::Font(InArgs._TitleSize, true))
								.ColorAndOpacity(bTileEnabled ? FpvMenuStyle::Text : FpvMenuStyle::Dim)
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(FText::FromString(InArgs._Badge))
								.Font(FpvMenuStyle::Font(10, true))
								.ColorAndOpacity(bTileEnabled ? FpvMenuStyle::Accent : FLinearColor(0.85f, 0.45f, 0.20f, 1.0f))
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 3.0f, 0.0f, 0.0f))
						[
							SNew(STextBlock)
							.Text(FText::FromString(InArgs._Subtitle))
							.Font(FpvMenuStyle::Font(11))
							.ColorAndOpacity(FpvMenuStyle::Dim)
							.AutoWrapText(true)
						]
					]
				]
			]
		];
	}

	virtual bool SupportsKeyboardFocus() const override { return bTileEnabled; }

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		if (!bTileEnabled || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}
		Click();
		return FReply::Handled();
	}

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		if (bTileEnabled && FpvIsAcceptKey(InKeyEvent.GetKey()))
		{
			Click();
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

private:
	FLinearColor GetBackground() const
	{
		if (!bTileEnabled)
		{
			return FLinearColor(0.05f, 0.055f, 0.065f, 1.0f);
		}
		if (HasAnyUserFocus().IsSet())
		{
			return FpvMenuStyle::FieldFocus;
		}
		if (IsHovered())
		{
			return FpvMenuStyle::FieldHover;
		}
		if (IsHighlightedFn && IsHighlightedFn())
		{
			return FLinearColor(0.16f, 0.14f, 0.07f, 1.0f);
		}
		return FpvMenuStyle::Field;
	}

	void Click()
	{
		if (OnClickedFn)
		{
			OnClickedFn();
		}
	}

	bool bTileEnabled = true;
	TFunction<void()> OnClickedFn;
	TFunction<bool()> IsHighlightedFn;
};

// ---------------------------------------------------------------------------------------------
// Live widgets for the input test and RADIO tab. Painted from lambdas every frame (no invalidation),
// so they follow the radio at the frame rate.
// ---------------------------------------------------------------------------------------------

/** Horizontal channel bar: fill to Value01, centre tick, optional highlighted range (an AUX mode's us range). */
class SFpvChannelBar : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SFpvChannelBar) : _Size(FVector2D(260.0f, 16.0f)), _Color(FpvMenuStyle::Accent) {}
		/** 0..1 across 1000..2000 us. */
		SLATE_ARGUMENT(TFunction<float()>, Value01)
		SLATE_ARGUMENT(TFunction<bool()>, Seen)
		/** x = min 0..1, y = max 0..1; y <= x draws nothing. */
		SLATE_ARGUMENT(TFunction<FVector2D()>, Range01)
		SLATE_ARGUMENT(TFunction<bool()>, InRange)
		SLATE_ARGUMENT(FVector2D, Size)
		SLATE_ARGUMENT(FLinearColor, Color)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ValueFn = InArgs._Value01;
		SeenFn = InArgs._Seen;
		RangeFn = InArgs._Range01;
		InRangeFn = InArgs._InRange;
		Size = InArgs._Size;
		Color = InArgs._Color;
	}

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return Size; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const float W = static_cast<float>(AllottedGeometry.GetLocalSize().X);
		const float H = static_cast<float>(AllottedGeometry.GetLocalSize().Y);
		const bool bSeen = !SeenFn || SeenFn();
		const float V = FMath::Clamp(ValueFn ? ValueFn() : 0.5f, 0.0f, 1.0f);

		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), FpvMenuStyle::White(),
			ESlateDrawEffect::None, FLinearColor(0.015f, 0.018f, 0.022f, 1.0f));

		auto Bar = [&](float X0, float X1, int32 Layer, const FLinearColor& C, float Thickness)
		{
			TArray<FVector2f> P;
			P.Add(FVector2f(X0, H * 0.5f));
			P.Add(FVector2f(X1, H * 0.5f));
			FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), P,
				ESlateDrawEffect::None, C, false, Thickness);
		};

		const FVector2D Range = RangeFn ? RangeFn() : FVector2D::ZeroVector;
		if (Range.Y > Range.X)
		{
			const bool bIn = InRangeFn && InRangeFn();
			Bar(Range.X * W, Range.Y * W, LayerId + 1, bIn ? FLinearColor(0.10f, 0.45f, 0.15f, 1.0f) : FLinearColor(0.20f, 0.17f, 0.07f, 1.0f), H);
		}
		if (bSeen)
		{
			Bar(0.0f, V * W, LayerId + 2, FLinearColor(Color.R, Color.G, Color.B, 0.35f), H * 0.55f);
		}

		// Centre tick and the value marker.
		TArray<FVector2f> Tick;
		Tick.Add(FVector2f(W * 0.5f, 0.0f));
		Tick.Add(FVector2f(W * 0.5f, H));
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 3, AllottedGeometry.ToPaintGeometry(), Tick,
			ESlateDrawEffect::None, FLinearColor(1.0f, 1.0f, 1.0f, 0.25f), false, 1.0f);

		TArray<FVector2f> Mark;
		Mark.Add(FVector2f(V * W, 0.0f));
		Mark.Add(FVector2f(V * W, H));
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 4, AllottedGeometry.ToPaintGeometry(), Mark,
			ESlateDrawEffect::None, bSeen ? Color : FpvMenuStyle::Dim, false, 3.0f);
		return LayerId + 5;
	}

private:

	TFunction<float()> ValueFn;
	TFunction<bool()> SeenFn;
	TFunction<FVector2D()> RangeFn;
	TFunction<bool()> InRangeFn;
	FVector2D Size = FVector2D(260.0f, 16.0f);
	FLinearColor Color = FpvMenuStyle::Accent;
};

/** Radio-style gimbal box: dot at (X, Y) in -1..1 with Y up. */
class SFpvStickBox : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SFpvStickBox) : _Size(FVector2D(170.0f, 170.0f)), _Color(FpvMenuStyle::Accent) {}
		SLATE_ARGUMENT(TFunction<float()>, X)
		SLATE_ARGUMENT(TFunction<float()>, Y)
		SLATE_ARGUMENT(FVector2D, Size)
		SLATE_ARGUMENT(FLinearColor, Color)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		XFn = InArgs._X;
		YFn = InArgs._Y;
		Size = InArgs._Size;
		Color = InArgs._Color;
	}

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return Size; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const float W = static_cast<float>(AllottedGeometry.GetLocalSize().X);
		const float H = static_cast<float>(AllottedGeometry.GetLocalSize().Y);
		const float X = FMath::Clamp(XFn ? XFn() : 0.0f, -1.0f, 1.0f);
		const float Y = FMath::Clamp(YFn ? YFn() : 0.0f, -1.0f, 1.0f);

		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), FpvMenuStyle::White(),
			ESlateDrawEffect::None, FLinearColor(0.015f, 0.018f, 0.022f, 1.0f));

		auto Line = [&](FVector2f A, FVector2f B, int32 Layer, const FLinearColor& C, float Thickness)
		{
			TArray<FVector2f> P;
			P.Add(A);
			P.Add(B);
			FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), P,
				ESlateDrawEffect::None, C, false, Thickness);
		};
		for (int32 i = 1; i < 4; ++i)
		{
			const float F = i / 4.0f;
			const FLinearColor G(1.0f, 1.0f, 1.0f, i == 2 ? 0.22f : 0.07f);
			Line(FVector2f(W * F, 0.0f), FVector2f(W * F, H), LayerId + 1, G, 1.0f);
			Line(FVector2f(0.0f, H * F), FVector2f(W, H * F), LayerId + 1, G, 1.0f);
		}
		const float Px = W * 0.5f + X * (W * 0.5f - 8.0f);
		const float Py = H * 0.5f - Y * (H * 0.5f - 8.0f);
		Line(FVector2f(W * 0.5f, H * 0.5f), FVector2f(Px, Py), LayerId + 2, FLinearColor(Color.R, Color.G, Color.B, 0.35f), 2.0f);
		Line(FVector2f(Px - 0.5f, Py), FVector2f(Px + 0.5f, Py), LayerId + 3, Color, 14.0f);
		return LayerId + 4;
	}

private:
	TFunction<float()> XFn;
	TFunction<float()> YFn;
	FVector2D Size = FVector2D(170.0f, 170.0f);
	FLinearColor Color = FpvMenuStyle::Accent;
};
