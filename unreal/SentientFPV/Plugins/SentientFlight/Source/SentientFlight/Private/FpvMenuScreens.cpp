#include "FpvMenuScreens.h"
#include "FpvConfigMenu.h"
#include "FpvMenuWidgets.h"
#include "FpvInputManager.h"
#include "FpvSessionSubsystem.h"
#include "FpvRunDirector.h"
#include "FpvWarDirector.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Text/STextBlock.h"

// ---------------------------------------------------------------------------------------------
// Input Test state (one per visit of the screen); the root fills it every frame, widgets read it.
// ---------------------------------------------------------------------------------------------

struct FFpvInputTestState
{
	/** Shown sticks: throttle 0..1, roll, pitch, yaw (-1..1). */
	float Sticks[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	/** Keyboard simulation, integrated every frame. */
	float Sim[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	/** Rate command at the shown stick, deg/s for roll, pitch, yaw. */
	float Rate[3] = { 0.0f, 0.0f, 0.0f };
	float ThrottleOut = 0.0f;
	FString Source = TEXT("KEYBOARD");
	FpvRadioConfig Radio = {};
	bool bRadio = false;
};

namespace
{
	const FLinearColor FpvGood(0.35f, 0.95f, 0.45f, 1.0f);
	const FLinearColor FpvWarn(1.0f, 0.70f, 0.15f, 1.0f);

	TSharedRef<SWidget> FpvFrame(TSharedRef<SWidget> Content, float Alpha, float Width = 1300.0f)
	{
		return SNew(SBox)
			.WidthOverride(Width)
			[
				SNew(SBorder)
				.BorderImage(FpvMenuStyle::White())
				.BorderBackgroundColor(FLinearColor(0.035f, 0.040f, 0.050f, Alpha))
				.Padding(FMargin(28.0f, 22.0f))
				[
					Content
				]
			];
	}

	/** "LosAngeles" -> "LOS ANGELES". */
	FString FpvMapTitle(const FString& Short)
	{
		FString Out;
		for (int32 i = 0; i < Short.Len(); ++i)
		{
			if (i > 0 && FChar::IsUpper(Short[i]) && !FChar::IsUpper(Short[i - 1]))
			{
				Out.AppendChar(TEXT(' '));
			}
			Out.AppendChar(FChar::ToUpper(Short[i]));
		}
		return Out;
	}

	FString FpvMapBlurb(const FString& Short)
	{
		static const TMap<FString, FString> Blurbs = {
			{ TEXT("Alpine"), TEXT("Lake valley at golden hour. Pine gaps, the lake loop, rock arches.") },
			{ TEXT("Canyon"), TEXT("Red desert slot canyons at dusk. Sandstone arches and mesas.") },
			{ TEXT("Bando"), TEXT("Foggy abandoned industrial yard. Halls, silos, a chimney to dive.") },
			{ TEXT("FreeFly"), TEXT("The original procedural map, generated at play time.") },
			{ TEXT("Coast"), TEXT("Tropical volcanic island. Sea stacks, arches over the water.") },
			{ TEXT("Autumn"), TEXT("Misty river gorge. Waterfall dive, stone viaduct, red forest.") },
			{ TEXT("Snow"), TEXT("Sunset alpine ridge. Couloirs, a ruined chairlift, frozen lake.") },
			{ TEXT("City"), TEXT("Downtown at night. Neon, rooftops, skybridges, parking deck.") },
			{ TEXT("LosAngeles"), TEXT("Real LA. Beach pier, downtown towers, freeways, river channel.") },
			{ TEXT("NewYork"), TEXT("Real Manhattan at blue hour. Bridges, avenues, rooftops.") },
			{ TEXT("Manhattan"), TEXT("Street-level Midtown. Park Avenue, yellow cabs, buses, sidewalk crowds.") },
			{ TEXT("Jakarta"), TEXT("Real central Jakarta. Obelisk, tower corridor, flyovers.") },
			{ TEXT("Singapore"), TEXT("Real Marina Bay at blue hour. Supertrees, wheel, domes.") },
			{ TEXT("Tokyo"), TEXT("Real Tokyo at night. Lattice tower, expressways, neon.") },
			{ TEXT("Cornell"), TEXT("Real Cornell University, Ithaca. McGraw Tower, Arts Quad, Libe Slope, gorges.") },
			{ TEXT("Seattle"), TEXT("Real Seattle, overcast. Needle tower, waterfront, I-5.") },
		};
		const FString* Found = Blurbs.Find(Short);
		return Found ? *Found : FString(TEXT("Custom map."));
	}

	UFpvInputManager* FpvGetInput(const TWeakObjectPtr<AFpvDronePawn>& WP)
	{
		AFpvDronePawn* P = WP.Get();
		return P ? P->GetInputManager() : nullptr;
	}
}

// ---------------------------------------------------------------------------------------------
// Root
// ---------------------------------------------------------------------------------------------

void SFpvMenuRoot::Construct(const FArguments& InArgs)
{
	Pawn = InArgs._Pawn;
	Stack.Add(InArgs._Screen);

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.BorderImage(FpvMenuStyle::White())
			.BorderBackgroundColor_Lambda([this]()
			{
				const bool bMain = Stack.Num() == 1 && Stack[0] == EFpvMenuScreen::Main;
				return FSlateColor(FLinearColor(0.0f, 0.0f, 0.0f, bMain ? 0.30f : 0.62f));
			})
		]
		+ SOverlay::Slot()
		[
			SNew(SScaleBox)
			.Stretch(EStretch::ScaleToFit)
			.StretchDirection(EStretchDirection::DownOnly)
			[
				SAssignNew(Host, SBox)
			]
		]
	];

	ShowTop();
}

void SFpvMenuRoot::GoTo(EFpvMenuScreen Screen, bool bPush)
{
	if (bPush || Stack.Num() == 0)
	{
		Stack.Add(Screen);
	}
	else
	{
		Stack.Last() = Screen;
	}
	ShowTop();
}

void SFpvMenuRoot::Back()
{
	if (Stack.Num() > 1)
	{
		const EFpvMenuScreen Left = Stack.Pop();
		if (Left == EFpvMenuScreen::Settings)
		{
			if (AFpvDronePawn* P = Pawn.Get())
			{
				P->SaveProfile();
			}
		}
		ShowTop();
		return;
	}
	if (Stack.Num() == 1 && Stack[0] != EFpvMenuScreen::Main)
	{
		Resume();
	}
}

void SFpvMenuRoot::Resume()
{
	if (AFpvDronePawn* P = Pawn.Get())
	{
		P->CloseConfigMenu();
	}
}

void SFpvMenuRoot::QuitGame()
{
	if (AFpvDronePawn* P = Pawn.Get())
	{
		UKismetSystemLibrary::QuitGame(P, Cast<APlayerController>(P->GetController()), EQuitPreference::Quit, false);
	}
}

void SFpvMenuRoot::ShowTop()
{
	const EFpvMenuScreen Top = Stack.Last();
	if (Top != EFpvMenuScreen::InputTest)
	{
		TestState.Reset();
	}
	PendingFocus.Reset();
	Host->SetContent(BuildScreen(Top));
	if (Top == EFpvMenuScreen::InputTest)
	{
		// The test listens to raw keys / analog values, so the root itself keeps focus (no button can eat Space).
		SetFocusSoon(SharedThis(this));
	}
}

void SFpvMenuRoot::SetFocusSoon(TSharedPtr<SWidget> Widget, int32 Frames)
{
	PendingFocus = Widget;
	PendingFocusFrames = Frames;
}

TSharedRef<SWidget> SFpvMenuRoot::BuildScreen(EFpvMenuScreen Screen)
{
	switch (Screen)
	{
	case EFpvMenuScreen::Main: return BuildMain();
	case EFpvMenuScreen::MapPicker: return BuildMapPicker(EFpvPlayMode::FreeFly);
	case EFpvMenuScreen::RunMapPicker: return BuildMapPicker(EFpvPlayMode::Run);
	case EFpvMenuScreen::WarMapPicker: return BuildMapPicker(EFpvPlayMode::War);
	case EFpvMenuScreen::Settings: return BuildSettings();
	case EFpvMenuScreen::InputTest: return BuildInputTest();
	case EFpvMenuScreen::Pause:
	default: return BuildPause();
	}
}

float SFpvMenuRoot::GetAnalog(const FKey& Key) const
{
	const float* Found = Analog.Find(Key);
	return Found ? *Found : 0.0f;
}

double SFpvMenuRoot::SecondsSincePadActivity() const
{
	return NowSeconds - LastPadActivity;
}

FReply SFpvMenuRoot::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	HeldKeys.Add(Key);

	const bool bPauseBase = Stack.Num() == 1 && Stack[0] == EFpvMenuScreen::Pause;
	const bool bBack = Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Virtual_Gamepad_Back.GetVirtualKey()
		|| (bPauseBase && (Key == EKeys::P || Key == EKeys::Gamepad_Special_Right));
	if (bBack)
	{
		if (!InKeyEvent.IsRepeat())
		{
			Back();
		}
		return FReply::Handled();
	}
	// The Input Test reads raw keys; don't let Slate navigation or the buttons see them.
	return Stack.Last() == EFpvMenuScreen::InputTest ? FReply::Handled() : FReply::Unhandled();
}

FReply SFpvMenuRoot::OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	HeldKeys.Remove(InKeyEvent.GetKey());
	return Stack.Last() == EFpvMenuScreen::InputTest ? FReply::Handled() : FReply::Unhandled();
}

FReply SFpvMenuRoot::OnAnalogValueChanged(const FGeometry& MyGeometry, const FAnalogInputEvent& InAnalogInputEvent)
{
	const FKey Key = InAnalogInputEvent.GetKey();
	const float Value = InAnalogInputEvent.GetAnalogValue();
	Analog.Add(Key, Value);
	if (FMath::Abs(Value) > 0.15f)
	{
		LastPadActivity = NowSeconds;
	}
	return Stack.Last() == EFpvMenuScreen::InputTest ? FReply::Handled() : FReply::Unhandled();
}

FReply SFpvMenuRoot::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		Back();
	}
	// Swallow clicks on the dimmed background so they never reach the game.
	return FReply::Handled();
}

void SFpvMenuRoot::OnFocusLost(const FFocusEvent& InFocusEvent)
{
	HeldKeys.Reset();
}

void SFpvMenuRoot::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	NowSeconds = InCurrentTime;

	AFpvDronePawn* P = Pawn.Get();
	if (P)
	{
		if (UFpvInputManager* In = P->GetInputManager())
		{
			In->PollForUi();
		}
		if (Stack.Num() > 0 && Stack[0] == EFpvMenuScreen::Main && Stack.Last() == EFpvMenuScreen::Main)
		{
			P->TickMenuBackdrop(InDeltaTime);
		}
	}
	if (Stack.Num() > 0 && Stack.Last() == EFpvMenuScreen::InputTest)
	{
		UpdateInputTest(InDeltaTime);
	}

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

FString SFpvMenuRoot::InputChipText() const
{
	const AFpvDronePawn* P = Pawn.Get();
	const UFpvInputManager* In = P ? P->GetInputManager() : nullptr;
	if (!In)
	{
		return TEXT("INPUT: -");
	}
	const FFpvRadioView& V = In->GetRadioView();
	if (V.DeviceKind == 1)
	{
		return FString::Printf(TEXT("INPUT: RADIO  %s   (arm: %s)"), *V.DeviceName, *In->GetArmSwitchLabel());
	}
	if (V.DeviceKind == 2)
	{
		return FString::Printf(TEXT("INPUT: GAMEPAD  %s"), *V.DeviceName);
	}
	return TEXT("INPUT: no radio or gamepad found. Keyboard works; plug the Taranis in (USB joystick mode) and move a stick.");
}

// ---------------------------------------------------------------------------------------------
// Main menu
// ---------------------------------------------------------------------------------------------

TSharedRef<SWidget> SFpvMenuRoot::BuildMain()
{
	int32 Built = 0;
	if (const AFpvDronePawn* P = Pawn.Get())
	{
		for (int32 i = 0; i < P->GetMapCycle().Num(); ++i)
		{
			Built += P->IsMapBuilt(i) ? 1 : 0;
		}
	}

	TSharedRef<SFpvTile> FreeFly = SNew(SFpvTile)
		.Title(TEXT("FREE FLY"))
		.Subtitle(FString::Printf(TEXT("Open, beautiful maps. Freestyle with no timer and no rules. %d maps ready."), Built))
		.Badge(TEXT("PLAY"))
		.Size(FVector2D(406.0f, 168.0f))
		.TitleSize(32)
		.OnClicked([this]() { GoTo(EFpvMenuScreen::MapPicker, true); });
	TSharedRef<SFpvTile> Run = SNew(SFpvTile)
		.Title(TEXT("RUN"))
		.Subtitle(TEXT("Endless procedural gate racing on any map. Beat the clock, chain the streak. One more run."))
		.Badge(TEXT("PLAY"))
		.Size(FVector2D(406.0f, 168.0f))
		.TitleSize(32)
		.Accent(FLinearColor(1.0f, 0.55f, 0.06f, 1.0f))
		.OnClicked([this]() { GoTo(EFpvMenuScreen::RunMapPicker, true); });
	TSharedRef<SFpvTile> War = SNew(SFpvTile)
		.Title(TEXT("WAR"))
		.Subtitle(TEXT("Kamikaze FPV strikes. Hunt the marked person, car or van through a live crowd. Blade out to kill. Touch a civilian and it's over."))
		.Badge(TEXT("PLAY"))
		.Size(FVector2D(406.0f, 168.0f))
		.TitleSize(32)
		.Accent(FLinearColor(1.0f, 0.22f, 0.14f, 1.0f))
		.OnClicked([this]() { GoTo(EFpvMenuScreen::WarMapPicker, true); });

	SetFocusSoon(FreeFly);

	return FpvFrame(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			FpvLabel(TEXT("SENTIENT FPV"), 48, FpvMenuStyle::Accent, true)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(2.0f, 0.0f, 0.0f, 0.0f))
		[
			FpvLabel(TEXT("REAL QUAD PHYSICS   |   BETAFLIGHT RATES   |   RADIO INPUT"), 13)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 26.0f, 0.0f, 6.0f))
		[
			FpvLabel(TEXT("SELECT MODE"), 11, FpvMenuStyle::Dim, true)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f)) [ FreeFly ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f)) [ Run ]
			+ SHorizontalBox::Slot().AutoWidth() [ War ]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 22.0f, 0.0f, 0.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
			[
				SNew(SFpvTile)
				.TitleText_Lambda([WP = Pawn]()
				{
					const AFpvDronePawn* P = WP.Get();
					return FText::FromString(FString::Printf(TEXT("DRONE: %s"), P ? *P->GetDroneName() : TEXT("-")));
				})
				.Subtitle(TEXT("Standard 5\" or Micro. Micro is about a third of the size with the same thrust, tune and rates, and a small quad's lower top speed, so gaps feel wider. Used in every mode."))
				.Size(FVector2D(1242.0f, 78.0f)).TitleSize(20)
				.OnClicked([this]()
				{
					if (AFpvDronePawn* P = Pawn.Get())
					{
						P->SetDroneChoice(P->GetDroneChoice() == 1 ? 0 : 1, true);
					}
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 12.0f, 0.0f, 0.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
			[
				SNew(SFpvTile).Title(TEXT("SETTINGS")).Subtitle(TEXT("Rates, quad, controls, radio, display, CLI import"))
					.Size(FVector2D(406.0f, 78.0f)).TitleSize(20)
					.OnClicked([this]() { GoTo(EFpvMenuScreen::Settings, true); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
			[
				SNew(SFpvTile).Title(TEXT("INPUT TEST")).Subtitle(TEXT("Live sticks, channels, buttons, arm / reset state"))
					.Size(FVector2D(406.0f, 78.0f)).TitleSize(20)
					.OnClicked([this]() { GoTo(EFpvMenuScreen::InputTest, true); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SFpvTile).Title(TEXT("QUIT")).Subtitle(TEXT("Exit to desktop"))
					.Size(FVector2D(406.0f, 78.0f)).TitleSize(20).Accent(FLinearColor(0.85f, 0.35f, 0.25f, 1.0f))
					.OnClicked([this]() { QuitGame(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 22.0f, 0.0f, 0.0f))
		[
			SNew(SBorder)
			.BorderImage(FpvMenuStyle::White())
			.BorderBackgroundColor(FpvMenuStyle::Section)
			.Padding(FMargin(14.0f, 9.0f))
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return FText::FromString(InputChipText()); })
				.Font(FpvMenuStyle::Font(12, true))
				.ColorAndOpacity(FpvMenuStyle::Text)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
		[
			FpvLabel(TEXT("Arrow keys / D-pad / left stick: move    Enter / A / click: select    Esc / B / right click: back"), 11)
		],
		0.80f);
}

// ---------------------------------------------------------------------------------------------
// Map picker
// ---------------------------------------------------------------------------------------------

TSharedRef<SWidget> SFpvMenuRoot::BuildMapPicker(EFpvPlayMode Mode)
{
	const bool bRun = Mode == EFpvPlayMode::Run;
	const bool bWar = Mode == EFpvPlayMode::War;
	const FLinearColor ModeAccent = bWar ? FLinearColor(1.0f, 0.22f, 0.14f, 1.0f) : (bRun ? FLinearColor(1.0f, 0.55f, 0.06f, 1.0f) : FpvMenuStyle::Accent);
	AFpvDronePawn* P = Pawn.Get();
	TSharedRef<SUniformGridPanel> Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(0.0f, 0.0f, 10.0f, 10.0f));
	TSharedPtr<SWidget> FirstFocus;
	TSharedPtr<SWidget> CurrentFocus;
	const int32 Count = P ? P->GetMapCycle().Num() : 0;
	const int32 Current = P ? P->GetCurrentMapIndex() : INDEX_NONE;

	for (int32 i = 0; i < Count; ++i)
	{
		const FString Short = FPackageName::GetShortName(P->GetMapCycle()[i]);
		const bool bBuilt = P->IsMapBuilt(i);
		FString Subtitle = bBuilt ? FpvMapBlurb(Short) : FString(TEXT("Not built yet. Run Tools/build_maps.py in the editor."));
		if (bRun && bBuilt)
		{
			int32 BestScore = 0, BestStreak = 0, BestGates = 0;
			Subtitle = AFpvRunDirector::LoadBest(Short, BestScore, BestStreak, BestGates)
				? FString::Printf(TEXT("BEST %s   |   %d gates   |   streak %d"), *FText::AsNumber(BestScore).ToString(), BestGates, BestStreak)
				: FString(TEXT("No run yet. Set the first score."));
		}
		if (bWar && bBuilt)
		{
			int32 BestScore = 0, BestKills = 0, BestStreak = 0;
			Subtitle = AFpvWarDirector::LoadBest(Short, BestScore, BestKills, BestStreak)
				? FString::Printf(TEXT("BEST %s   |   %d kills   |   chain %d"), *FText::AsNumber(BestScore).ToString(), BestKills, BestStreak)
				: FString(TEXT("No contract yet. Make the first strike."));
		}
		FString Badge;
		if (!bBuilt)
		{
			Badge = TEXT("NOT BUILT");
		}
		else if (i == Current)
		{
			Badge = TEXT("CURRENT");
		}
		else if (i < 9)
		{
			Badge = FString::Printf(TEXT("KEY %d"), i + 1);
		}
		else if (i == 9)
		{
			Badge = TEXT("KEY 0");
		}
		else
		{
			Badge = TEXT("M / N");
		}
		TSharedRef<SFpvTile> Tile = SNew(SFpvTile)
			.Title(FpvMapTitle(Short))
			.Subtitle(Subtitle)
			.Badge(Badge)
			.Size(FVector2D(292.0f, 112.0f))
			.TitleSize(17)
			.bEnabled(bBuilt)
			.IsHighlighted([i, Current]() { return i == Current; })
			.Accent(ModeAccent)
			.OnClicked([this, i, Mode]()
			{
				if (AFpvDronePawn* Pw = Pawn.Get())
				{
					Pw->StartFlightOnMap(i, Mode);
				}
			});
		Grid->AddSlot(i % 4, i / 4) [ Tile ];
		if (bBuilt && !FirstFocus.IsValid())
		{
			FirstFocus = Tile;
		}
		if (bBuilt && i == Current)
		{
			CurrentFocus = Tile;
		}
	}
	SetFocusSoon(CurrentFocus.IsValid() ? CurrentFocus : FirstFocus);

	return FpvFrame(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 14.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				FpvLabel(bWar ? TEXT("WAR  /  CHOOSE A MAP") : (bRun ? TEXT("RUN  /  CHOOSE A MAP") : TEXT("FREE FLY  /  CHOOSE A MAP")), 22, FpvMenuStyle::Text, true)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center)
			[
				FpvLabel(bWar ? TEXT("Enter / A / click: deploy    Esc / B: back    blade: CH7 / RB / F    detonate: CH8 / LB / G    reset (CH6 / B / R) = new contract")
					: bRun ? TEXT("Enter / A / click: run    Esc / B: back    in a run: reset (CH6 / B / R) = instant new run")
					: TEXT("Enter / A / click: fly    Esc / B: back    in flight: 1-9, 0, M / N or D-pad left / right"), 11)
			]
		]
		+ SVerticalBox::Slot().AutoHeight() [ Grid ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 6.0f, 0.0f, 0.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SFpvButton).Text(FText::FromString(TEXT("BACK"))).MinWidth(140.0f).OnClicked([this]() { Back(); })
			]
		],
		0.97f);
}

// ---------------------------------------------------------------------------------------------
// Pause
// ---------------------------------------------------------------------------------------------

TSharedRef<SWidget> SFpvMenuRoot::BuildPause()
{
	auto Item = [](const FString& Title, const FString& Sub, TFunction<void()> Click, const FLinearColor& Accent = FpvMenuStyle::Accent)
	{
		return SNew(SFpvTile).Title(Title).Subtitle(Sub).Size(FVector2D(520.0f, 64.0f)).TitleSize(20).Accent(Accent).OnClicked(Click);
	};

	TSharedRef<SFpvTile> ResumeTile = Item(TEXT("RESUME"), TEXT("Back to flight"), [this]() { Resume(); }, FLinearColor(0.35f, 0.90f, 0.45f, 1.0f));
	const AFpvDronePawn* PausePawn = Pawn.Get();
	const EFpvPlayMode Mode = PausePawn ? PausePawn->GetPlayMode() : EFpvPlayMode::FreeFly;
	const bool bRunMode = Mode == EFpvPlayMode::Run;
	const bool bWarMode = Mode == EFpvPlayMode::War;
	const FLinearColor RunAccent(1.0f, 0.55f, 0.06f, 1.0f);
	const FLinearColor WarAccent(1.0f, 0.22f, 0.14f, 1.0f);
	SetFocusSoon(ResumeTile);

	// Mode actions: restart, switch mode in place (no reload), change map for this mode.
	TSharedRef<SVerticalBox> ModeItems = SNew(SVerticalBox);
	auto AddMode = [&ModeItems](TSharedRef<SWidget> W)
	{
		ModeItems->AddSlot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f)) [ W ];
	};
	auto SwitchTo = [this](EFpvPlayMode To)
	{
		return [this, To]()
		{
			if (AFpvDronePawn* Pw = Pawn.Get())
			{
				Pw->SetPlayMode(To);
			}
		};
	};
	auto Restart = [this]()
	{
		if (AFpvDronePawn* Pw = Pawn.Get())
		{
			Pw->ResetDrone();
			Pw->CloseConfigMenu();
		}
	};
	if (bWarMode)
	{
		AddMode(Item(TEXT("NEW CONTRACT"), TEXT("Fresh target, crowd and timer (same as Reset)"), Restart, WarAccent));
		const AFpvWarDirector* WarDir = PausePawn ? PausePawn->GetWarDirector() : nullptr;
		const EFpvWarCrowd Crowd = WarDir ? WarDir->GetCrowdSetting() : AFpvWarDirector::LoadCrowdSetting();
		const FString CrowdSub = Crowd == EFpvWarCrowd::Varying
			? FString::Printf(TEXT("Rolls / escalates per target (now %s). Click: LIGHT / MODERATE / HEAVY / PACKED"), WarDir ? AFpvWarDirector::CrowdName(WarDir->GetCrowdLevel()) : TEXT("-"))
			: FString(TEXT("Civilians, traffic and indoor crowds. Click to cycle (saved)"));
		AddMode(Item(FString::Printf(TEXT("CROWD: %s"), AFpvWarDirector::CrowdName(Crowd)), CrowdSub, [this]()
		{
			AFpvDronePawn* Pw = Pawn.Get();
			AFpvWarDirector* Dir = Pw ? Pw->GetWarDirector() : nullptr;
			const EFpvWarCrowd Next = AFpvWarDirector::NextCrowd(Dir ? Dir->GetCrowdSetting() : AFpvWarDirector::LoadCrowdSetting());
			if (Dir)
			{
				Dir->SetCrowdSetting(Next);
			}
			else
			{
				AFpvWarDirector::SaveCrowdSetting(Next);
			}
			GoTo(EFpvMenuScreen::Pause, false);
		}, WarAccent));
	}
	else if (bRunMode)
	{
		AddMode(Item(TEXT("NEW RUN"), TEXT("Fresh course, timer and score (same as Reset)"), Restart, RunAccent));
	}
	if (!bRunMode)
	{
		AddMode(Item(TEXT("RUN MODE"), TEXT("Endless gate course on this map, no reload"), SwitchTo(EFpvPlayMode::Run), RunAccent));
	}
	if (!bWarMode)
	{
		AddMode(Item(TEXT("WAR MODE"), TEXT("Kamikaze strike contracts on this map, no reload"), SwitchTo(EFpvPlayMode::War), WarAccent));
	}
	if (bRunMode || bWarMode)
	{
		AddMode(Item(TEXT("FREE FLY"), bWarMode ? TEXT("Leave War Mode, keep this map") : TEXT("Leave Run Mode, keep this map"), SwitchTo(EFpvPlayMode::FreeFly)));
	}
	AddMode(Item(TEXT("CHANGE MAP"), bWarMode ? TEXT("Strike on another map") : (bRunMode ? TEXT("Run another map") : TEXT("Pick another map")),
		[this, bRunMode, bWarMode]()
		{
			GoTo(bWarMode ? EFpvMenuScreen::WarMapPicker : (bRunMode ? EFpvMenuScreen::RunMapPicker : EFpvMenuScreen::MapPicker), true);
		}));

	return FpvFrame(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 40.0f, 0.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 14.0f))
			[
				FpvLabel(bWarMode ? TEXT("PAUSED  /  WAR") : (bRunMode ? TEXT("PAUSED  /  RUN") : TEXT("PAUSED")), 34, FpvMenuStyle::Accent, true)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f)) [ ResumeTile ]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
			[
				Item(TEXT("SETTINGS"), TEXT("Rates, quad, controls, radio, display"), [this]() { GoTo(EFpvMenuScreen::Settings, true); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 8.0f))
			[
				Item(TEXT("INPUT TEST"), TEXT("Live sticks, channels, arm / reset state"), [this]() { GoTo(EFpvMenuScreen::InputTest, true); })
			]
			+ SVerticalBox::Slot().AutoHeight() [ ModeItems ]
			+ SVerticalBox::Slot().AutoHeight()
			[
				Item(TEXT("MAIN MENU"), TEXT("Back to the title screen"),
					[this]()
					{
						if (AFpvDronePawn* Pw = Pawn.Get())
						{
							Pw->ReturnToMainMenu();
						}
					},
					FLinearColor(0.85f, 0.45f, 0.25f, 1.0f))
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Bottom)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 6.0f))
			[
				SNew(STextBlock)
				.Text_Lambda([this]()
				{
					const AFpvDronePawn* Pw = Pawn.Get();
					const int32 Index = Pw ? Pw->GetCurrentMapIndex() : INDEX_NONE;
					return FText::FromString(Pw && Pw->GetMapCycle().IsValidIndex(Index)
						? FString::Printf(TEXT("MAP: %s"), *FpvMapTitle(FPackageName::GetShortName(Pw->GetMapCycle()[Index])))
						: FString(TEXT("MAP: -")));
				})
				.Font(FpvMenuStyle::Font(14, true))
				.ColorAndOpacity(FpvMenuStyle::Text)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 6.0f))
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return FText::FromString(InputChipText()); })
				.Font(FpvMenuStyle::Font(12))
				.ColorAndOpacity(FpvMenuStyle::Dim)
				.AutoWrapText(true)
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				FpvLabel(TEXT("Esc / P / Start: resume    Arrow keys / D-pad: move    Enter / A: select"), 11)
			]
		],
		0.97f, 1000.0f);
}

// ---------------------------------------------------------------------------------------------
// Settings (the tabbed setup menu)
// ---------------------------------------------------------------------------------------------

TSharedRef<SWidget> SFpvMenuRoot::BuildSettings()
{
	return SNew(SFpvConfigMenu)
		.Pawn(Pawn)
		.OnClose([this]() { Back(); })
		.InitialTab(0);
}

// ---------------------------------------------------------------------------------------------
// Input test
// ---------------------------------------------------------------------------------------------

void SFpvMenuRoot::UpdateInputTest(float Dt)
{
	AFpvDronePawn* P = Pawn.Get();
	UFpvInputManager* In = P ? P->GetInputManager() : nullptr;
	if (!TestState.IsValid() || !In)
	{
		return;
	}
	FFpvInputTestState& S = *TestState;
	const FFpvRadioView& V = In->GetRadioView();
	S.bRadio = In->GetRadioConfig(S.Radio);

	// Keyboard simulation: 70% deflection, quick ramps; Space / Shift move the throttle stick at 1.0 per second.
	auto Dir = [this](const FKey& Pos, const FKey& Neg) { return (IsKeyHeld(Pos) ? 0.7f : 0.0f) - (IsKeyHeld(Neg) ? 0.7f : 0.0f); };
	const float Targets[3] = { Dir(EKeys::D, EKeys::A), Dir(EKeys::W, EKeys::S), Dir(EKeys::E, EKeys::Q) };
	for (int32 i = 0; i < 3; ++i)
	{
		S.Sim[1 + i] = FMath::FInterpConstantTo(S.Sim[1 + i], Targets[i], Dt, Targets[i] != 0.0f ? 4.0f : 8.0f);
	}
	if (IsKeyHeld(EKeys::SpaceBar)) { S.Sim[0] += Dt; }
	if (IsKeyHeld(EKeys::LeftShift)) { S.Sim[0] -= Dt; }
	S.Sim[0] = FMath::Clamp(S.Sim[0], 0.0f, 1.0f);

	if (V.DeviceKind != 0)
	{
		for (int32 i = 0; i < 4; ++i)
		{
			S.Sticks[i] = V.Sticks[i];
		}
		S.Source = FString::Printf(TEXT("%s  %s"), V.DeviceKind == 1 ? TEXT("RADIO") : TEXT("GAMEPAD"), *V.DeviceName);
	}
	else
	{
		float Mapped[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		if (SecondsSincePadActivity() < 3.0
			&& In->MapGamepadSticks(GetAnalog(EKeys::Gamepad_LeftX), GetAnalog(EKeys::Gamepad_LeftY), GetAnalog(EKeys::Gamepad_RightX),
				GetAnalog(EKeys::Gamepad_RightY), GetAnalog(EKeys::Gamepad_LeftTriggerAxis), GetAnalog(EKeys::Gamepad_RightTriggerAxis), Mapped))
		{
			for (int32 i = 0; i < 4; ++i)
			{
				S.Sticks[i] = Mapped[i];
			}
			S.Source = TEXT("XBOX / GAMEPAD (UE input)");
		}
		else
		{
			for (int32 i = 0; i < 4; ++i)
			{
				S.Sticks[i] = S.Sim[i];
			}
			S.Source = TEXT("KEYBOARD  (W A S D, Q E, Space / Shift)");
		}
	}

	const FpvRates* Rates = &P->GetProfile().rates;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		S.Rate[Axis] = fpv_rates_eval(Rates, static_cast<uint32>(Axis), S.Sticks[1 + Axis]);
	}
	S.ThrottleOut = fpv_rates_eval_throttle(Rates, S.Sticks[0]);
}

TSharedRef<SWidget> SFpvMenuRoot::BuildInputTest()
{
	TestState = MakeShared<FFpvInputTestState>();
	const TSharedRef<FFpvInputTestState> S = TestState.ToSharedRef();
	const TWeakObjectPtr<AFpvDronePawn> WP = Pawn;

	auto Text = [](TFunction<FString()> Fn, int32 Size, const FLinearColor& Color, bool bBold = false) -> TSharedRef<SWidget>
	{
		return SNew(STextBlock)
			.Text_Lambda([Fn]() { return FText::FromString(Fn()); })
			.Font(FpvMenuStyle::Font(Size, bBold))
			.ColorAndOpacity(Color);
	};

	// ---- Device chip ----
	TSharedRef<SWidget> Chip =
		SNew(SBorder)
		.BorderImage(FpvMenuStyle::White())
		.BorderBackgroundColor(FpvMenuStyle::Section)
		.Padding(FMargin(14.0f, 8.0f))
		[
			Text([S]() { return FString::Printf(TEXT("ACTIVE INPUT:  %s"), *S->Source); }, 14, FpvMenuStyle::Text, true)
		];

	// ---- Sticks ----
	auto StickPanel = [&](const TCHAR* Title, TFunction<float()> X, TFunction<float()> Y, const FLinearColor& Color) -> TSharedRef<SWidget>
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f)) [ FpvLabel(Title, 11, FpvMenuStyle::Dim, true) ]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SFpvStickBox).Size(FVector2D(176.0f, 176.0f)).Color(Color).X(X).Y(Y)
			];
	};
	TSharedRef<SWidget> Sticks =
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
		[
			StickPanel(TEXT("LEFT: YAW / THROTTLE"), [S]() { return S->Sticks[3]; }, [S]() { return S->Sticks[0] * 2.0f - 1.0f; }, FpvMenuStyle::AxisColors[2])
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			StickPanel(TEXT("RIGHT: ROLL / PITCH"), [S]() { return S->Sticks[1]; }, [S]() { return S->Sticks[2]; }, FpvMenuStyle::AxisColors[0])
		];

	// ---- Command table ----
	TSharedRef<SGridPanel> Table = SNew(SGridPanel);
	const TCHAR* Heads[3] = { TEXT("STICK"), TEXT("COMMAND"), TEXT("") };
	Table->AddSlot(1, 0).HAlign(HAlign_Right).Padding(FMargin(8.0f, 0.0f, 0.0f, 4.0f)) [ FpvLabel(Heads[0], 10, FpvMenuStyle::Dim, true) ];
	Table->AddSlot(2, 0).HAlign(HAlign_Right).Padding(FMargin(8.0f, 0.0f, 0.0f, 4.0f)) [ FpvLabel(Heads[1], 10, FpvMenuStyle::Dim, true) ];
	Table->AddSlot(0, 1).Padding(FMargin(0.0f, 3.0f, 12.0f, 3.0f))
	[
		FpvLabel(TEXT("THROTTLE"), 13, FpvMenuStyle::Accent, true)
	];
	Table->AddSlot(1, 1).HAlign(HAlign_Right).Padding(FMargin(8.0f, 3.0f))
	[
		Text([S]() { return FString::Printf(TEXT("%.0f%%"), S->Sticks[0] * 100.0f); }, 13, FpvMenuStyle::Text, true)
	];
	Table->AddSlot(2, 1).HAlign(HAlign_Right).Padding(FMargin(8.0f, 3.0f))
	[
		Text([S]() { return FString::Printf(TEXT("%.0f%% out"), S->ThrottleOut * 100.0f); }, 13, FpvMenuStyle::Text, true)
	];
	const TCHAR* AxisNames[3] = { TEXT("ROLL"), TEXT("PITCH"), TEXT("YAW") };
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Table->AddSlot(0, 2 + Axis).Padding(FMargin(0.0f, 3.0f, 12.0f, 3.0f))
		[
			FpvLabel(AxisNames[Axis], 13, FpvMenuStyle::AxisColors[Axis], true)
		];
		Table->AddSlot(1, 2 + Axis).HAlign(HAlign_Right).Padding(FMargin(8.0f, 3.0f))
		[
			Text([S, Axis]() { return FString::Printf(TEXT("%+.0f%%"), S->Sticks[1 + Axis] * 100.0f); }, 13, FpvMenuStyle::Text, true)
		];
		Table->AddSlot(2, 2 + Axis).HAlign(HAlign_Right).Padding(FMargin(8.0f, 3.0f))
		[
			Text([S, Axis]() { return FString::Printf(TEXT("%+.0f deg/s"), S->Rate[Axis]); }, 13, FpvMenuStyle::AxisColors[Axis], true)
		];
	}

	// ---- Arm / reset ----
	auto StateLine = [WP, S, Text](TFunction<FString(const UFpvInputManager*, const AFpvDronePawn*)> Fn, TFunction<FLinearColor(const UFpvInputManager*, const AFpvDronePawn*)> Col) -> TSharedRef<SWidget>
	{
		return SNew(STextBlock)
			.Text_Lambda([WP, Fn]()
			{
				AFpvDronePawn* P = WP.Get();
				const UFpvInputManager* In = P ? P->GetInputManager() : nullptr;
				return FText::FromString(In ? Fn(In, P) : FString(TEXT("-")));
			})
			.Font(FpvMenuStyle::Font(13, true))
			.ColorAndOpacity_Lambda([WP, Col]()
			{
				AFpvDronePawn* P = WP.Get();
				const UFpvInputManager* In = P ? P->GetInputManager() : nullptr;
				return FSlateColor(In ? Col(In, P) : FpvMenuStyle::Dim);
			});
	};
	TSharedRef<SWidget> ArmState = StateLine(
		[](const UFpvInputManager* In, const AFpvDronePawn* P)
		{
			return P->IsArmed() ? FString::Printf(TEXT("STATE:  ARMED  [%s]"), *P->GetArmSource()) : FString(TEXT("STATE:  DISARMED"));
		},
		[](const UFpvInputManager*, const AFpvDronePawn* P) { return P->IsArmed() ? FLinearColor(1.0f, 0.45f, 0.35f, 1.0f) : FpvMenuStyle::Text; });
	TSharedRef<SWidget> ArmSwitch = StateLine(
		[S](const UFpvInputManager* In, const AFpvDronePawn*)
		{
			const FFpvRadioView& V = In->GetRadioView();
			if (V.DeviceKind != 1)
			{
				return FString(TEXT("ARM SWITCH:  - (no radio)"));
			}
			return FString::Printf(TEXT("ARM SWITCH (%s):  %s"), *In->GetArmSwitchLabel(), V.bArmSwitchOn ? TEXT("ON") : TEXT("OFF"));
		},
		[](const UFpvInputManager* In, const AFpvDronePawn*) { return In->GetRadioView().bArmSwitchOn ? FpvGood : FpvMenuStyle::Text; });
	TSharedRef<SWidget> ArmBlock = StateLine(
		[S](const UFpvInputManager* In, const AFpvDronePawn*)
		{
			const FFpvRadioView& V = In->GetRadioView();
			if (V.DeviceKind != 1)
			{
				return FString(TEXT("ARM:  keyboard Enter / pad A"));
			}
			if (V.ArmBlock == 1)
			{
				return FString::Printf(TEXT("ARM BLOCKED: THROTTLE  (%.0f us > %.0f us)"), V.ThrottleUs, S->Radio.arm_throttle_max_us);
			}
			if (V.ArmBlock == 2)
			{
				return FString(TEXT("ARM BLOCKED: FLIP ARM SWITCH OFF FIRST"));
			}
			return V.bArmSwitchOn ? FString(TEXT("ARM:  READY")) : FString(TEXT("ARM:  ready when the switch goes on"));
		},
		[](const UFpvInputManager* In, const AFpvDronePawn*) { return In->GetRadioView().ArmBlock != 0 ? FpvWarn : FpvMenuStyle::Text; });
	TSharedRef<SWidget> ResetState = StateLine(
		[S](const UFpvInputManager* In, const AFpvDronePawn*)
		{
			const FFpvRadioView& V = In->GetRadioView();
			if (V.DeviceKind != 1)
			{
				return FString(TEXT("RESET:  keyboard R / pad B"));
			}
			return FString::Printf(TEXT("RESET SWITCH (%s):  %s"), *FString(S->Radio.reset.kind == 1 ? FString::Printf(TEXT("CH%u"), S->Radio.reset.index) : (S->Radio.reset.kind == 2 ? FString::Printf(TEXT("BTN%u"), S->Radio.reset.index) : FString(TEXT("OFF")))),
				V.bResetActive ? TEXT("ACTIVE") : TEXT("idle"));
		},
		[](const UFpvInputManager* In, const AFpvDronePawn*) { return In->GetRadioView().bResetActive ? FpvGood : FpvMenuStyle::Text; });

	TSharedRef<SWidget> AttackState = StateLine(
		[](const UFpvInputManager* In, const AFpvDronePawn*)
		{
			const FString Source = In->GetAttackSource();
			const FString Switch = In->GetRadioView().DeviceKind == 1
				? FString::Printf(TEXT("ATTACK (%s / RB / X / F):  "), *In->GetAttackSwitchLabel())
				: FString(TEXT("ATTACK (RB / X / F / LMB):  "));
			return Switch + (Source.IsEmpty() ? FString(TEXT("idle")) : FString::Printf(TEXT("BLADE OUT  [%s]"), *Source));
		},
		[](const UFpvInputManager* In, const AFpvDronePawn*) { return In->GetAttackSource().IsEmpty() ? FpvMenuStyle::Text : FLinearColor(1.0f, 0.3f, 0.2f, 1.0f); });

	TSharedRef<SWidget> DetonateState = StateLine(
		[](const UFpvInputManager* In, const AFpvDronePawn*)
		{
			const FString Source = In->GetDetonateSource();
			const FString Switch = In->GetRadioView().DeviceKind == 1
				? FString::Printf(TEXT("DETONATE (%s / LB / G):  "), *In->GetDetonateSwitchLabel())
				: FString(TEXT("DETONATE (LB / G):  "));
			return Switch + (Source.IsEmpty() ? FString(TEXT("idle")) : FString::Printf(TEXT("PRESSED  [%s]"), *Source));
		},
		[](const UFpvInputManager* In, const AFpvDronePawn*) { return In->GetDetonateSource().IsEmpty() ? FpvMenuStyle::Text : FLinearColor(1.0f, 0.55f, 0.1f, 1.0f); });

	TSharedRef<SWidget> Left =
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight() [ FpvSection(TEXT("STICKS"), Sticks) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
		[
			FpvSection(TEXT("RATE COMMAND (Betaflight rates)"), Table)
		];

	TSharedRef<SWidget> Middle =
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			FpvSection(TEXT("ARM / RESET / ATTACK / DETONATE"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ ArmState ]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ ArmSwitch ]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ ArmBlock ]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ ResetState ]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ AttackState ]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ DetonateState ])
		];

	// ---- Raw channels ----
	TSharedRef<SVerticalBox> Channels = SNew(SVerticalBox);
	for (int32 i = 0; i < 16; ++i)
	{
		auto ModeOn = [S, WP, i]() -> const FpvAuxSwitch*
		{
			if (!S->bRadio)
			{
				return nullptr;
			}
			if (const UFpvInputManager* AttackIn = FpvGetInput(WP))
			{
				const FpvAuxSwitch& Atk = AttackIn->GetAttackSwitch();
				if (Atk.kind == 1 && Atk.index == static_cast<uint32>(i + 1))
				{
					return &Atk;
				}
				const FpvAuxSwitch& Det = AttackIn->GetDetonateSwitch();
				if (Det.kind == 1 && Det.index == static_cast<uint32>(i + 1))
				{
					return &Det;
				}
			}
			const FpvAuxSwitch* Modes[2] = { &S->Radio.arm, &S->Radio.reset };
			for (const FpvAuxSwitch* Sw : Modes)
			{
				if (Sw->kind == 1 && Sw->index == static_cast<uint32>(i + 1))
				{
					return Sw;
				}
			}
			return nullptr;
		};
		Channels->AddSlot().AutoHeight().Padding(FMargin(0.0f, 1.5f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(40.0f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(TEXT("CH%d"), i + 1)))
					.Font(FpvMenuStyle::Font(11, true))
					.ColorAndOpacity_Lambda([WP, i]()
					{
						const UFpvInputManager* In = FpvGetInput(WP);
						return FSlateColor(In && (In->GetRadioView().AxisSeenMask & (1u << i)) ? FpvMenuStyle::Text : FpvMenuStyle::Dim);
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SFpvChannelBar)
				.Size(FVector2D(250.0f, 15.0f))
				.Value01([WP, i]()
				{
					const UFpvInputManager* In = FpvGetInput(WP);
					return In ? (In->GetRadioView().AxisUs[i] - 1000.0f) / 1000.0f : 0.5f;
				})
				.Seen([WP, i]()
				{
					const UFpvInputManager* In = FpvGetInput(WP);
					return In && (In->GetRadioView().AxisSeenMask & (1u << i));
				})
				.Range01([ModeOn]()
				{
					const FpvAuxSwitch* Sw = ModeOn();
					return Sw ? FVector2D(FMath::Clamp((Sw->min_us - 1000.0f) / 1000.0f, 0.0f, 1.0f), FMath::Clamp((Sw->max_us - 1000.0f) / 1000.0f, 0.0f, 1.0f))
						: FVector2D::ZeroVector;
				})
				.InRange([ModeOn, WP, i]()
				{
					const FpvAuxSwitch* Sw = ModeOn();
					const UFpvInputManager* In = FpvGetInput(WP);
					if (!Sw || !In)
					{
						return false;
					}
					const float Us = In->GetRadioView().AxisUs[i];
					return Us >= Sw->min_us && Us <= Sw->max_us;
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(8.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(SBox).WidthOverride(130.0f)
				[
					SNew(STextBlock)
					.Text_Lambda([WP, i, S, ModeOn]()
					{
						const UFpvInputManager* In = FpvGetInput(WP);
						const float Us = In ? In->GetRadioView().AxisUs[i] : 1500.0f;
						const FpvAuxSwitch* Sw = ModeOn();
						const TCHAR* Tag = TEXT("");
						if (Sw)
						{
							Tag = Sw == &S->Radio.arm ? TEXT("  ARM") : (Sw == &S->Radio.reset ? TEXT("  RESET")
								: ((In && Sw == &In->GetDetonateSwitch()) ? TEXT("  DETONATE") : TEXT("  ATTACK")));
						}
						return FText::FromString(FString::Printf(TEXT("%4.0f us%s"), Us, Tag));
					})
					.Font(FpvMenuStyle::Font(11))
					.ColorAndOpacity(FpvMenuStyle::Text)
				]
			]
		];
	}

	TSharedRef<SUniformGridPanel> Buttons = SNew(SUniformGridPanel).SlotPadding(FMargin(2.0f));
	for (int32 i = 0; i < 32; ++i)
	{
		Buttons->AddSlot(i % 8, i / 8)
		[
			SNew(SBox).HeightOverride(22.0f)
			[
				SNew(SBorder)
				.BorderImage(FpvMenuStyle::White())
				.BorderBackgroundColor_Lambda([WP, i]()
				{
					const UFpvInputManager* In = FpvGetInput(WP);
					if (In && (In->GetRadioView().ButtonsMask & (1u << i)))
					{
						return FSlateColor(FLinearColor(0.15f, 0.65f, 0.25f, 1.0f));
					}
					return FSlateColor(In && (In->GetRadioView().ButtonsSeenMask & (1u << i)) ? FpvMenuStyle::Field : FLinearColor(0.045f, 0.05f, 0.06f, 1.0f));
				})
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(TEXT("B%d"), i + 1)))
					.Font(FpvMenuStyle::Font(10, true))
					.ColorAndOpacity(FpvMenuStyle::Text)
				]
			]
		];
	}

	TSharedRef<SWidget> Right =
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight() [ FpvSection(TEXT("RAW CHANNELS (1000 - 2000 us)"), Channels) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f)) [ FpvSection(TEXT("BUTTONS"), Buttons) ];

	return FpvFrame(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 12.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.0f, 0.0f, 24.0f, 0.0f))
			[
				FpvLabel(TEXT("INPUT TEST"), 22, FpvMenuStyle::Text, true)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center) [ Chip ]
			+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center)
			[
				SNew(SFpvButton).Text(FText::FromString(TEXT("BACK  (Esc / B)"))).MinWidth(170.0f).bFocusable(false).OnClicked([this]() { Back(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f)) [ Left ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
			[
				SNew(SBox).WidthOverride(330.0f) [ Middle ]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f) [ Right ]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
		[
			SNew(STextBlock)
			.Text_Lambda([WP]()
			{
				const UFpvInputManager* In = FpvGetInput(WP);
				if (!In || !In->GetRadioView().bValid || In->GetRadioView().DeviceKind == 0)
				{
					return FText::FromString(TEXT("HID: no radio / gamepad detected."));
				}
				const FFpvRadioView& V = In->GetRadioView();
				const int32 Axes = static_cast<int32>(FMath::CountBits(V.AxisSeenMask));
				const int32 Btns = static_cast<int32>(FMath::CountBits(V.ButtonsSeenMask));
				FString Msg = FString::Printf(TEXT("HID: %s   |   %d axes, %d buttons reported"), V.HidSummary.IsEmpty() ? TEXT("?") : *V.HidSummary, Axes, Btns);
				if (V.DeviceKind == 1 && Axes <= 5 && Btns == 0)
				{
					Msg += TEXT("\nThe radio only sends sticks + a few channels. Switches only reach the PC if they are mixed onto a channel: in the radio's MIXER add SA..SH to CH5..CH8 (and CH9+ show up as buttons).");
				}
				return FText::FromString(Msg);
			})
			.Font(FpvMenuStyle::Font(11))
			.ColorAndOpacity(FpvMenuStyle::Dim)
			.AutoWrapText(true)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 6.0f, 0.0f, 0.0f))
		[
			FpvLabel(TEXT("Radio: move sticks, flip switches (every channel the radio sends is listed; only ones mixed on the radio move). No radio: W A S D, Q E, Space / Shift, or an Xbox pad. "
				"Menus are observe-only for arm / reset: nothing arms or resets here."), 11)
		],
		0.97f);
}
