#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
extern "C" {
#include "fpv_ffi.h"
}

class AFpvDronePawn;
class SWidgetSwitcher;
class SMultiLineEditableTextBox;

/**
 * In-game setup menu (Slate, built in C++): RATES (Betaflight PID Tuning > Rates), QUAD
 * (weight / thrust / camera) and CLI (Betaflight diff/dump import, set-line export).
 * Every change is pushed to the pawn's Rust sim immediately; the pawn saves on close.
 */
class SFpvConfigMenu : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFpvConfigMenu) {}
		SLATE_ARGUMENT(TWeakObjectPtr<AFpvDronePawn>, Pawn)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Widget that should receive focus when the menu opens. */
	TSharedPtr<SWidget> GetInitialFocus() const { return InitialFocus; }

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TSharedRef<SWidget> BuildRatesTab();
	TSharedRef<SWidget> BuildQuadTab();
	TSharedRef<SWidget> BuildCliTab();
	TSharedRef<SWidget> MakeTabButton(int32 Index, const FString& Label);

	void SetTab(int32 Index);
	/** Push Working to the pawn (live) and refresh cached texts. */
	void ApplyWorking();
	void SetStatus(const FString& Text);
	void Close();
	void ImportCliText(const FString& Text, const FString& Source);
	bool IsTextEntryFocused() const;

	/** Rate column (0 = rc_rate, 1 = srate, 2 = expo) display value <-> CLI units. */
	float GetRateDisplay(int32 Axis, int32 Column) const;
	void SetRateDisplay(int32 Axis, int32 Column, float Display);

	TWeakObjectPtr<AFpvDronePawn> Pawn;
	FpvProfile Working;
	/** Profile as it was when the menu opened (REVERT). */
	FpvProfile Original;

	int32 ActiveTab = 0;
	TSharedPtr<SWidgetSwitcher> Switcher;
	TSharedPtr<SWidget> InitialFocus;
	TSharedPtr<SWidget> TabFirstFocus[3];
	TSharedPtr<SWidget> PendingFocus;
	int32 PendingFocusFrames = 0;
	TSharedPtr<SMultiLineEditableTextBox> CliInput;
	TSharedPtr<SMultiLineEditableTextBox> CliExport;

	FText ExportText;
	FText StatusText;
	TArray<FString> PresetNames;
};
