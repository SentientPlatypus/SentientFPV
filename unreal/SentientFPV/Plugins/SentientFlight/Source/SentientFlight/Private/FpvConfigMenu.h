#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
extern "C" {
#include "fpv_ffi.h"
}

class AFpvDronePawn;
class UFpvInputManager;
class SWidgetSwitcher;
class SMultiLineEditableTextBox;

/**
 * Settings (Slate, built in C++), one page per tab:
 *   RATES (Betaflight PID Tuning > Rates), QUAD (weight / thrust / camera), CONTROLS & MAPPINGS (keyboard,
 *   Xbox, radio bindings), RADIO (live channels, arm / reset switch assignment), DISPLAY (graphics preset),
 *   CLI IMPORT (Betaflight diff/dump import, set-line export).
 * Every change is pushed to the pawn's Rust sim immediately; the pawn saves when the menu closes.
 */
class SFpvConfigMenu : public SCompoundWidget
{
public:
	enum { NumTabs = 6 };
	enum ETab { TabRates = 0, TabQuad, TabControls, TabRadio, TabDisplay, TabCli };

	SLATE_BEGIN_ARGS(SFpvConfigMenu) : _InitialTab(0) {}
		SLATE_ARGUMENT(TWeakObjectPtr<AFpvDronePawn>, Pawn)
		/** Called when the user leaves the settings (Esc / B / Start / SAVE & BACK). */
		SLATE_ARGUMENT(TFunction<void()>, OnClose)
		SLATE_ARGUMENT(int32, InitialTab)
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
	TSharedRef<SWidget> BuildControlsTab();
	TSharedRef<SWidget> BuildRadioTab();
	TSharedRef<SWidget> BuildDisplayTab();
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

	// Radio / gamepad bindings
	UFpvInputManager* GetInput() const;
	FpvAuxSwitch& AuxRef(int32 Target);
	void RadioChanged();
	void PadChanged();
	/** "Flip switch now to detect": Target 0 = arm, 1 = reset, 2 = map next, 3 = map prev, 4 = attack, 5 = detonate. */
	void BeginDetect(int32 Target);
	void TickDetect();

	TWeakObjectPtr<AFpvDronePawn> Pawn;
	TFunction<void()> OnCloseFn;
	FpvProfile Working;
	/** Profile as it was when the menu opened (REVERT). */
	FpvProfile Original;

	FpvRadioConfig RadioCfg = {};
	/** War attack blade switch (UE-side, GameUserSettings.ini). */
	FpvAuxSwitch AttackCfg = {};
	/** War detonator switch (UE-side, GameUserSettings.ini). */
	FpvAuxSwitch DetonateCfg = {};
	FpvGamepadConfig PadCfg = {};
	FpvStickMap StickMap = {};
	bool bHaveStickMap = false;
	int32 DetectTarget = -1;
	double DetectStart = 0.0;
	uint32 DetectButtons = 0;
	float DetectMin[16];
	float DetectMax[16];
	float DetectLast[16];
	double DetectStable[16];
	FString DetectText;

	int32 ActiveTab = 0;
	TSharedPtr<SWidgetSwitcher> Switcher;
	TSharedPtr<SWidget> InitialFocus;
	TSharedPtr<SWidget> TabFirstFocus[NumTabs];
	TSharedPtr<SWidget> PendingFocus;
	int32 PendingFocusFrames = 0;
	TSharedPtr<SMultiLineEditableTextBox> CliInput;
	TSharedPtr<SMultiLineEditableTextBox> CliExport;

	FText ExportText;
	FText StatusText;
	TArray<FString> PresetNames;
};
