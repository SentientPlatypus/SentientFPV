#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "FpvDronePawn.h"

class SBox;
class SFpvConfigMenu;
struct FFpvInputTestState;

/**
 * Root of the front-end: main menu, map picker, settings, input test and pause menu.
 *
 * One viewport widget with a screen stack. Base screen is Main (Esc does nothing) or Pause (Esc / P / Start resume);
 * every other screen goes back one level with Esc / B / Backspace. Content is laid out for 1080p and scaled
 * down (never up) to fit smaller windows, so nothing clips; the viewport's DPI scale handles 1440p / 4K.
 * It also records held keys and analog values for the Input Test screen.
 */
class SFpvMenuRoot : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFpvMenuRoot) : _Screen(EFpvMenuScreen::Main) {}
		SLATE_ARGUMENT(TWeakObjectPtr<AFpvDronePawn>, Pawn)
		SLATE_ARGUMENT(EFpvMenuScreen, Screen)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Show a screen. bPush keeps the current one underneath (Back returns to it); otherwise it replaces the top. */
	void GoTo(EFpvMenuScreen Screen, bool bPush);
	void Back();

	TSharedPtr<SWidget> GetInitialFocus() { return PendingFocus.IsValid() ? PendingFocus : TSharedPtr<SWidget>(SharedThis(this)); }

	bool IsKeyHeld(const FKey& Key) const { return HeldKeys.Contains(Key); }
	float GetAnalog(const FKey& Key) const;
	/** Seconds since any analog gamepad stick / trigger moved (large when never). */
	double SecondsSincePadActivity() const;

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnAnalogValueChanged(const FGeometry& MyGeometry, const FAnalogInputEvent& InAnalogInputEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnFocusLost(const FFocusEvent& InFocusEvent) override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TSharedRef<SWidget> BuildScreen(EFpvMenuScreen Screen);
	TSharedRef<SWidget> BuildMain();
	TSharedRef<SWidget> BuildMapPicker(EFpvPlayMode Mode);
	TSharedRef<SWidget> BuildPause();
	TSharedRef<SWidget> BuildSettings();
	TSharedRef<SWidget> BuildInputTest();
	void ShowTop();
	void SetFocusSoon(TSharedPtr<SWidget> Widget, int32 Frames = 2);
	void Resume();
	void QuitGame();
	FString InputChipText() const;
	void UpdateInputTest(float Dt);

	TWeakObjectPtr<AFpvDronePawn> Pawn;
	TArray<EFpvMenuScreen> Stack;
	TSharedPtr<SBox> Host;
	TSharedPtr<SWidget> PendingFocus;
	int32 PendingFocusFrames = 0;
	/** Screens that build live widgets need to know whether they are the one on top. */
	TSharedPtr<FFpvInputTestState> TestState;
	TSet<FKey> HeldKeys;
	TMap<FKey, float> Analog;
	double LastPadActivity = -1000.0;
	double NowSeconds = 0.0;
};
