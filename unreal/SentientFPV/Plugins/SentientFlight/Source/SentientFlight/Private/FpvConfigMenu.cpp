#include "FpvConfigMenu.h"
#include "FpvDronePawn.h"
#include "FpvInputManager.h"
#include "FpvDisplaySubsystem.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Widgets/Layout/SUniformGridPanel.h"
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

#include "FpvMenuWidgets.h"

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
	OnCloseFn = InArgs._OnClose;
	fpv_profile_default(&Working);
	fpv_radio_config_default(&RadioCfg);
	FMemory::Memzero(&PadCfg, sizeof(PadCfg));
	for (int32 i = 0; i < 16; ++i)
	{
		DetectMin[i] = DetectMax[i] = DetectLast[i] = 1500.0f;
		DetectStable[i] = 0.0;
	}
	if (UFpvInputManager* In = GetInput())
	{
		In->GetRadioConfig(RadioCfg);
		AttackCfg = In->GetAttackSwitch();
		DetonateCfg = In->GetDetonateSwitch();
		In->GetGamepadConfig(PadCfg);
		bHaveStickMap = In->GetStickMap(StickMap);
	}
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
	TSharedRef<SWidget> ControlsTab = BuildControlsTab();
	TSharedRef<SWidget> RadioTab = BuildRadioTab();
	TSharedRef<SWidget> DisplayTab = BuildDisplayTab();
	TSharedRef<SWidget> CliTab = BuildCliTab();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FpvMenuStyle::White())
		.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(1300.0f)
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
							FpvLabel(TEXT("SETTINGS"), 20, FpvMenuStyle::Text, true)
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(0, TEXT("RATES")) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(1, TEXT("QUAD")) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(TabControls, TEXT("CONTROLS")) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(TabRadio, TEXT("RADIO")) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(TabDisplay, TEXT("DISPLAY")) ]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f)) [ MakeTabButton(TabCli, TEXT("CLI IMPORT")) ]
						+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center)
						[
							FpvLabel(TEXT("Tab / LB RB: tab    Enter / A: edit    Esc / B: back"), 11)
						]
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SAssignNew(Switcher, SWidgetSwitcher)
						.WidgetIndex(0)
						+ SWidgetSwitcher::Slot() [ RatesTab ]
						+ SWidgetSwitcher::Slot() [ QuadTab ]
						+ SWidgetSwitcher::Slot() [ ControlsTab ]
						+ SWidgetSwitcher::Slot() [ RadioTab ]
						+ SWidgetSwitcher::Slot() [ DisplayTab ]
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
								if (ActiveTab == TabControls || ActiveTab == TabRadio)
								{
									if (UFpvInputManager* In = GetInput())
									{
										if (ActiveTab == TabRadio)
										{
											In->ResetRadioConfig();
											In->GetRadioConfig(RadioCfg);
											In->ResetAttackSwitch();
											In->SaveAttackSwitch();
											AttackCfg = In->GetAttackSwitch();
											In->ResetDetonateSwitch();
											In->SaveDetonateSwitch();
											DetonateCfg = In->GetDetonateSwitch();
											SetStatus(TEXT("RADIO reset to defaults: ARM = CH5, RESET = CH6, ATTACK = CH7, DETONATE = CH8 (1700-2100 us), arm throttle limit 1050 us."));
										}
										else
										{
											In->ResetGamepadConfig();
											In->GetGamepadConfig(PadCfg);
											SetStatus(TEXT("Gamepad mapping reset to defaults."));
										}
									}
									return;
								}
								if (ActiveTab == TabDisplay || ActiveTab == TabCli)
								{
									SetStatus(TEXT("Nothing to reset on this tab."));
									return;
								}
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
							.Text(FText::FromString(TEXT("SAVE & BACK")))
							.MinWidth(170.0f)
							.OnClicked([this]() { Close(); })
						]
					]
				]
			]
		]
	];

	ApplyWorking();
	ActiveTab = FMath::Clamp(InArgs._InitialTab, 0, static_cast<int32>(NumTabs) - 1);
	if (Switcher.IsValid())
	{
		Switcher->SetActiveWidgetIndex(ActiveTab);
	}
	InitialFocus = TabFirstFocus[ActiveTab];
	PendingFocus = InitialFocus;
	PendingFocusFrames = 2;

	FString ProfilePath;
	if (AFpvDronePawn* P = Pawn.Get())
	{
		ProfilePath = P->GetProfilePath();
	}
	SetStatus(FString::Printf(TEXT("Sim paused. Changes apply live; the profile is saved to %s when you leave."), *ProfilePath));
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
	TabFirstFocus[TabCli] = ImportButton;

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
	ActiveTab = (Index % NumTabs + NumTabs) % NumTabs;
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
	if (OnCloseFn)
	{
		OnCloseFn();
	}
	else if (AFpvDronePawn* P = Pawn.Get())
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
		|| Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Virtual_Gamepad_Back.GetVirtualKey() || (!bText && Key == EKeys::P))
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
	TickDetect();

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

// ---------------------------------------------------------------------------------------------
// CONTROLS / RADIO / DISPLAY tabs, radio switch detection
// ---------------------------------------------------------------------------------------------

namespace
{
	TSharedRef<SFpvValueField> FpvField(float MinWidth, TFunction<FFpvFieldSpec()> Spec, TFunction<float()> Get, TFunction<void(float)> Set)
	{
		return SNew(SFpvValueField).MinWidth(MinWidth).Spec(Spec).Getter(Get).Setter(Set);
	}

	TFunction<FFpvFieldSpec()> FpvNumSpec(float Min, float Max, float Step, int32 Decimals)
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
	}

	TFunction<FFpvFieldSpec()> FpvOptSpec(const TArray<FString>& Options)
	{
		return [Options]()
		{
			FFpvFieldSpec S;
			S.Options = Options;
			return S;
		};
	}

	struct FpvKeyRow
	{
		const TCHAR* Key;
		const TCHAR* Action;
	};

	const TCHAR* FpvAuxNames[6] = { TEXT("ARM"), TEXT("RESET"), TEXT("MAP NEXT"), TEXT("MAP PREV"), TEXT("ATTACK"), TEXT("DETONATE") };

	/** Current value (us) of an AUX mode's channel / button, false if the mode is off. */
	bool FpvAuxValue(const FpvAuxSwitch& Sw, const FFpvRadioView& V, float& OutUs)
	{
		if (Sw.kind == 1 && Sw.index >= 1 && Sw.index <= 16)
		{
			OutUs = V.AxisUs[Sw.index - 1];
			return true;
		}
		if (Sw.kind == 2 && Sw.index >= 1 && Sw.index <= 32)
		{
			OutUs = (V.ButtonsMask & (1u << (Sw.index - 1))) ? 2000.0f : 1000.0f;
			return true;
		}
		return false;
	}

	FString FpvAuxLabel(const FpvAuxSwitch& Sw)
	{
		if (Sw.kind == 1) { return FString::Printf(TEXT("CH%u"), Sw.index); }
		if (Sw.kind == 2) { return FString::Printf(TEXT("BTN%u"), Sw.index); }
		return TEXT("OFF");
	}

	const TCHAR* FpvKindName(int32 Kind)
	{
		return Kind == 1 ? TEXT("RADIO") : (Kind == 2 ? TEXT("GAMEPAD") : TEXT("NONE"));
	}
}

UFpvInputManager* SFpvConfigMenu::GetInput() const
{
	AFpvDronePawn* P = Pawn.Get();
	return P ? P->GetInputManager() : nullptr;
}

FpvAuxSwitch& SFpvConfigMenu::AuxRef(int32 Target)
{
	switch (Target)
	{
	case 0: return RadioCfg.arm;
	case 1: return RadioCfg.reset;
	case 2: return RadioCfg.map_next;
	case 3: return RadioCfg.map_prev;
	case 4: return AttackCfg;
	default: return DetonateCfg;
	}
}

void SFpvConfigMenu::RadioChanged()
{
	if (UFpvInputManager* In = GetInput())
	{
		In->SetRadioConfig(RadioCfg);
		In->SaveRadioConfig();
		In->SetAttackSwitch(AttackCfg);
		In->SaveAttackSwitch();
		In->SetDetonateSwitch(DetonateCfg);
		In->SaveDetonateSwitch();
	}
}

void SFpvConfigMenu::PadChanged()
{
	if (UFpvInputManager* In = GetInput())
	{
		In->SetGamepadConfig(PadCfg);
		In->SaveGamepadConfig();
	}
}

void SFpvConfigMenu::BeginDetect(int32 Target)
{
	UFpvInputManager* In = GetInput();
	if (!In)
	{
		return;
	}
	const FFpvRadioView& V = In->GetRadioView();
	DetectTarget = Target;
	DetectStart = FPlatformTime::Seconds();
	DetectButtons = V.ButtonsMask;
	for (int32 i = 0; i < 16; ++i)
	{
		DetectMin[i] = DetectMax[i] = DetectLast[i] = V.AxisUs[i];
		DetectStable[i] = DetectStart;
	}
	DetectText = FString::Printf(TEXT("%s: flip the switch OFF, then to the position you want and hold it (or press the button). Waiting..."), FpvAuxNames[Target]);
}

void SFpvConfigMenu::TickDetect()
{
	if (DetectTarget < 0)
	{
		return;
	}
	UFpvInputManager* In = GetInput();
	if (!In)
	{
		DetectTarget = -1;
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now - DetectStart > 15.0)
	{
		DetectTarget = -1;
		DetectText = TEXT("Detect timed out. Nothing changed.");
		return;
	}

	const FFpvRadioView& V = In->GetRadioView();
	FpvAuxSwitch& Sw = AuxRef(DetectTarget);

	// A button that was just pressed.
	const uint32 Pressed = V.ButtonsMask & ~DetectButtons;
	DetectButtons = V.ButtonsMask;
	if (Pressed != 0)
	{
		Sw.kind = 2;
		Sw.index = FMath::CountTrailingZeros(Pressed) + 1;
		Sw.min_us = 1700.0f;
		Sw.max_us = 2100.0f;
		DetectText = FString::Printf(TEXT("%s = BTN%u (active while pressed). Edit the range below if you want it inverted."), FpvAuxNames[DetectTarget], Sw.index);
		DetectTarget = -1;
		RadioChanged();
		return;
	}

	// An axis that swung across (at least) 800 us and has settled.
	for (int32 i = 0; i < 16; ++i)
	{
		const float Us = V.AxisUs[i];
		DetectMin[i] = FMath::Min(DetectMin[i], Us);
		DetectMax[i] = FMath::Max(DetectMax[i], Us);
		if (FMath::Abs(Us - DetectLast[i]) > 40.0f)
		{
			DetectLast[i] = Us;
			DetectStable[i] = Now;
		}
		if (DetectMax[i] - DetectMin[i] >= 800.0f && Now - DetectStable[i] >= 0.7)
		{
			Sw.kind = 1;
			Sw.index = static_cast<uint32>(i + 1);
			if (Us >= 1650.0f)
			{
				Sw.min_us = 1700.0f;
				Sw.max_us = 2100.0f;
			}
			else if (Us <= 1350.0f)
			{
				Sw.min_us = 900.0f;
				Sw.max_us = 1300.0f;
			}
			else
			{
				Sw.min_us = FMath::Max(900.0f, Us - 150.0f);
				Sw.max_us = FMath::Min(2100.0f, Us + 150.0f);
			}
			DetectText = FString::Printf(TEXT("%s = CH%d, active at %.0f..%.0f us (switch is at %.0f us now)."),
				FpvAuxNames[DetectTarget], i + 1, Sw.min_us, Sw.max_us, Us);
			DetectTarget = -1;
			RadioChanged();
			return;
		}
	}
}

TSharedRef<SWidget> SFpvConfigMenu::BuildControlsTab()
{
	// ---- Keyboard (fixed) ----
	auto Rows = [](const TArray<FpvKeyRow>& Items) -> TSharedRef<SWidget>
	{
		TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		for (const FpvKeyRow& Item : Items)
		{
			Box->AddSlot().AutoHeight().Padding(FMargin(0.0f, 2.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(130.0f)
					[
						FpvLabel(FString(Item.Key), 12, FpvMenuStyle::Accent, true)
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					FpvLabel(FString(Item.Action), 12, FpvMenuStyle::Text)
				]
			];
		}
		return Box;
	};

	TSharedRef<SWidget> Keyboard = Rows({
		{ TEXT("Space / L-Shift"), TEXT("throttle up / down (ramps)") },
		{ TEXT("W / S"), TEXT("pitch forward / back") },
		{ TEXT("A / D"), TEXT("roll left / right") },
		{ TEXT("Q / E"), TEXT("yaw left / right") },
		{ TEXT("Enter"), TEXT("arm / disarm") },
		{ TEXT("R"), TEXT("reset to spawn") },
		{ TEXT("F / Left mouse"), TEXT("attack blade (War, hold)") },
		{ TEXT("G"), TEXT("detonate (War: area blast, ends the drone)") },
		{ TEXT("1-9, 0"), TEXT("jump to a map") },
		{ TEXT("M / Tab, N"), TEXT("next / previous map") },
		{ TEXT("F6 / F7"), TEXT("graphics preset / FPS overlay") },
		{ TEXT("Esc / P"), TEXT("pause menu (P in the editor)") },
	});

	// ---- Gamepad (editable) ----
	TSharedRef<SGridPanel> Pad = SNew(SGridPanel);
	int32 Row = 0;
	auto AddPad = [&Pad, &Row](const FString& Label, TSharedRef<SWidget> Field)
	{
		Pad->AddSlot(0, Row).Padding(FMargin(0.0f, 3.0f, 12.0f, 3.0f)).VAlign(VAlign_Center)
		[
			FpvLabel(Label, 12, FpvMenuStyle::Text)
		];
		Pad->AddSlot(1, Row).Padding(FMargin(0.0f, 3.0f))
		[
			Field
		];
		++Row;
	};
	const TArray<FString> OffOn = { TEXT("OFF"), TEXT("ON") };
	TSharedRef<SFpvValueField> StickModeField = FpvField(120.0f, FpvOptSpec({ TEXT("MODE 2"), TEXT("MODE 1") }),
		[this]() { return PadCfg.stick_mode == 1 ? 1.0f : 0.0f; },
		[this](float V) { PadCfg.stick_mode = V > 0.5f ? 1 : 2; PadChanged(); });
	TabFirstFocus[TabControls] = StickModeField;
	AddPad(TEXT("Stick mode (Mode 2: left = throttle/yaw)"), StickModeField);
	AddPad(TEXT("Throttle"), FpvField(120.0f, FpvOptSpec({ TEXT("STICK"), TEXT("TRIGGER (RT)") }),
		[this]() { return static_cast<float>(PadCfg.throttle_mode); },
		[this](float V) { PadCfg.throttle_mode = V > 0.5f ? 1 : 0; PadChanged(); }));
	AddPad(TEXT("Stick deadzone"), FpvField(120.0f, FpvNumSpec(0.0f, 0.30f, 0.01f, 2),
		[this]() { return PadCfg.deadzone; }, [this](float V) { PadCfg.deadzone = V; PadChanged(); }));
	AddPad(TEXT("Trigger deadzone"), FpvField(120.0f, FpvNumSpec(0.0f, 0.30f, 0.01f, 2),
		[this]() { return PadCfg.trigger_deadzone; }, [this](float V) { PadCfg.trigger_deadzone = V; PadChanged(); }));
	AddPad(TEXT("Yaw deadzone on throttle stick"), FpvField(120.0f, FpvNumSpec(0.0f, 0.50f, 0.01f, 2),
		[this]() { return PadCfg.throttle_stick_cross_deadzone; }, [this](float V) { PadCfg.throttle_stick_cross_deadzone = V; PadChanged(); }));
	AddPad(TEXT("Invert throttle"), FpvField(120.0f, FpvOptSpec(OffOn),
		[this]() { return PadCfg.invert_throttle ? 1.0f : 0.0f; }, [this](float V) { PadCfg.invert_throttle = V > 0.5f; PadChanged(); }));
	AddPad(TEXT("Invert roll"), FpvField(120.0f, FpvOptSpec(OffOn),
		[this]() { return PadCfg.invert_roll ? 1.0f : 0.0f; }, [this](float V) { PadCfg.invert_roll = V > 0.5f; PadChanged(); }));
	AddPad(TEXT("Invert pitch"), FpvField(120.0f, FpvOptSpec(OffOn),
		[this]() { return PadCfg.invert_pitch ? 1.0f : 0.0f; }, [this](float V) { PadCfg.invert_pitch = V > 0.5f; PadChanged(); }));
	AddPad(TEXT("Invert yaw"), FpvField(120.0f, FpvOptSpec(OffOn),
		[this]() { return PadCfg.invert_yaw ? 1.0f : 0.0f; }, [this](float V) { PadCfg.invert_yaw = V > 0.5f; PadChanged(); }));

	TSharedRef<SWidget> PadButtons = Rows({
		{ TEXT("A / Start"), TEXT("arm / disarm") },
		{ TEXT("B / Back"), TEXT("reset to spawn (B also goes back in menus)") },
		{ TEXT("D-pad Right / Y"), TEXT("next map") },
		{ TEXT("D-pad Left"), TEXT("previous map") },
		{ TEXT("D-pad Up"), TEXT("pause menu") },
		{ TEXT("RB / X (RT)"), TEXT("attack blade (War, hold; RT when throttle is on the stick)") },
		{ TEXT("LB"), TEXT("detonate (War: area blast, ends the drone)") },
	});

	// ---- Radio (sticks read-only, switches editable in RADIO) ----
	auto StickLine = [this](int32 Index, const TCHAR* Name) -> TSharedRef<SWidget>
	{
		return SNew(STextBlock)
			.Text_Lambda([this, Index, Name]()
			{
				if (!bHaveStickMap)
				{
					return FText::FromString(FString::Printf(TEXT("%s: -"), Name));
				}
				return FText::FromString(FString::Printf(TEXT("%s: axis %u%s, deadband %.2f"), Name, StickMap.axis[Index],
					StickMap.inverted[Index] ? TEXT(", INVERTED") : TEXT(""), StickMap.deadband[Index]));
			})
			.Font(FpvMenuStyle::Font(12))
			.ColorAndOpacity(FpvMenuStyle::Text);
	};
	auto AuxLine = [this](int32 Target) -> TSharedRef<SWidget>
	{
		return SNew(STextBlock)
			.Text_Lambda([this, Target]()
			{
				const FpvAuxSwitch& Sw = AuxRef(Target);
				if (Sw.kind == 0)
				{
					return FText::FromString(FString::Printf(TEXT("%s: off"), FpvAuxNames[Target]));
				}
				return FText::FromString(FString::Printf(TEXT("%s: %s, active %.0f-%.0f us%s"), FpvAuxNames[Target],
					*FpvAuxLabel(Sw), Sw.min_us, Sw.max_us,
					Target == 0 ? *FString::Printf(TEXT(", throttle <= %.0f us to arm"), RadioCfg.arm_throttle_max_us) : TEXT("")));
			})
			.Font(FpvMenuStyle::Font(12))
			.ColorAndOpacity(FpvMenuStyle::Text);
	};
	TSharedRef<SFpvButton> ToRadio = SNew(SFpvButton)
		.Text(FText::FromString(TEXT("EDIT SWITCHES (RADIO TAB)")))
		.MinWidth(230.0f)
		.OnClicked([this]() { SetTab(TabRadio); });

	TSharedRef<SWidget> Radio =
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f))
		[
			FpvLabel(TEXT("Sticks (profile axis index, fixed):"), 11)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ StickLine(0, TEXT("Throttle")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ StickLine(1, TEXT("Roll")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ StickLine(2, TEXT("Pitch")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ StickLine(3, TEXT("Yaw")) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 4.0f))
		[
			FpvLabel(TEXT("Switches (Betaflight-style AUX ranges):"), 11)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ AuxLine(0) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ AuxLine(1) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ AuxLine(2) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ AuxLine(3) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ AuxLine(4) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 2.0f)) [ AuxLine(5) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f)) [ ToRadio ];

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight() [ FpvSection(TEXT("KEYBOARD"), Keyboard) ]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight() [ FpvSection(TEXT("XBOX / GAMEPAD (editable, saved)"), Pad) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 12.0f, 0.0f, 0.0f)) [ FpvSection(TEXT("GAMEPAD BUTTONS"), PadButtons) ]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			FpvSection(TEXT("RADIO (Taranis / EdgeTX)"), Radio)
		];
}

TSharedRef<SWidget> SFpvConfigMenu::BuildRadioTab()
{
	// ---- Left: device, live channels, buttons ----
	TSharedRef<SWidget> Device =
		SNew(STextBlock)
		.Text_Lambda([this]()
		{
			const UFpvInputManager* In = GetInput();
			if (!In || !In->GetRadioView().bValid || In->GetRadioView().DeviceKind == 0)
			{
				return FText::FromString(TEXT("NO RADIO / GAMEPAD DETECTED. Plug in the Taranis (USB joystick mode) and move a stick."));
			}
			const FFpvRadioView& V = In->GetRadioView();
			return FText::FromString(FString::Printf(TEXT("%s: %s   (%d axes / %d buttons)\n%s"), FpvKindName(V.DeviceKind), *V.DeviceName,
				static_cast<int32>(FMath::CountBits(V.AxisSeenMask)), static_cast<int32>(FMath::CountBits(V.ButtonsSeenMask)), *V.HidSummary));
		})
		.Font(FpvMenuStyle::Font(12, true))
		.ColorAndOpacity(FpvMenuStyle::Text)
		.AutoWrapText(true);

	TSharedRef<SVerticalBox> Channels = SNew(SVerticalBox);
	for (int32 i = 0; i < 16; ++i)
	{
		// Which AUX mode (if any) listens to this channel.
		auto ModeOn = [this, i]() -> int32
		{
			for (int32 T = 0; T < 6; ++T)
			{
				const FpvAuxSwitch& Sw = AuxRef(T);
				if (Sw.kind == 1 && Sw.index == static_cast<uint32>(i + 1))
				{
					return T;
				}
			}
			return -1;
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
					.ColorAndOpacity_Lambda([this, i]()
					{
						const UFpvInputManager* In = GetInput();
						const bool bSeen = In && (In->GetRadioView().AxisSeenMask & (1u << i));
						return FSlateColor(bSeen ? FpvMenuStyle::Text : FpvMenuStyle::Dim);
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SFpvChannelBar)
				.Size(FVector2D(280.0f, 15.0f))
				.Value01([this, i]()
				{
					const UFpvInputManager* In = GetInput();
					return In ? (In->GetRadioView().AxisUs[i] - 1000.0f) / 1000.0f : 0.5f;
				})
				.Seen([this, i]()
				{
					const UFpvInputManager* In = GetInput();
					return In && (In->GetRadioView().AxisSeenMask & (1u << i));
				})
				.Range01([this, ModeOn]()
				{
					const int32 T = ModeOn();
					if (T < 0)
					{
						return FVector2D::ZeroVector;
					}
					const FpvAuxSwitch& Sw = AuxRef(T);
					return FVector2D(FMath::Clamp((Sw.min_us - 1000.0f) / 1000.0f, 0.0f, 1.0f), FMath::Clamp((Sw.max_us - 1000.0f) / 1000.0f, 0.0f, 1.0f));
				})
				.InRange([this, ModeOn, i]()
				{
					const int32 T = ModeOn();
					const UFpvInputManager* In = GetInput();
					if (T < 0 || !In)
					{
						return false;
					}
					const float Us = In->GetRadioView().AxisUs[i];
					return Us >= AuxRef(T).min_us && Us <= AuxRef(T).max_us;
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(8.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(SBox).WidthOverride(150.0f)
				[
					SNew(STextBlock)
					.Text_Lambda([this, i, ModeOn]()
					{
						const UFpvInputManager* In = GetInput();
						const float Us = In ? In->GetRadioView().AxisUs[i] : 1500.0f;
						const int32 T = ModeOn();
						return FText::FromString(FString::Printf(TEXT("%4.0f us%s%s"), Us, T >= 0 ? TEXT("  ") : TEXT(""), T >= 0 ? FpvAuxNames[T] : TEXT("")));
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
				.BorderBackgroundColor_Lambda([this, i]()
				{
					const UFpvInputManager* In = GetInput();
					const FFpvRadioView* V = In ? &In->GetRadioView() : nullptr;
					if (V && (V->ButtonsMask & (1u << i)))
					{
						return FSlateColor(FLinearColor(0.15f, 0.65f, 0.25f, 1.0f));
					}
					return FSlateColor(V && (V->ButtonsSeenMask & (1u << i)) ? FpvMenuStyle::Field : FLinearColor(0.045f, 0.05f, 0.06f, 1.0f));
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

	TSharedRef<SWidget> Left =
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			FpvSection(TEXT("DEVICE"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight() [ Device ]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 6.0f, 0.0f, 0.0f))
				[
					SNew(SBox).WidthOverride(520.0f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("Channels show 1000-2000 us (stick travel -100%..+100%). A channel or button appears once it has moved "
							"since the game started: wiggle it or flip the switch.")))
						.Font(FpvMenuStyle::Font(10))
						.ColorAndOpacity(FpvMenuStyle::Dim)
						.AutoWrapText(true)
					]
				])
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
		[
			FpvSection(TEXT("CHANNELS (axes)"), Channels)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
		[
			FpvSection(TEXT("BUTTONS"), Buttons)
		];

	// ---- Right: AUX modes ----
	TSharedRef<SGridPanel> Aux = SNew(SGridPanel);
	const TArray<FString> SourceOptions = { TEXT("OFF"), TEXT("CHANNEL"), TEXT("BUTTON") };
	Aux->AddSlot(1, 0).HAlign(HAlign_Center).Padding(FMargin(2.0f, 0.0f, 2.0f, 4.0f)) [ FpvLabel(TEXT("SOURCE"), 10, FpvMenuStyle::Dim, true) ];
	Aux->AddSlot(2, 0).HAlign(HAlign_Center).Padding(FMargin(2.0f, 0.0f, 2.0f, 4.0f)) [ FpvLabel(TEXT("No."), 10, FpvMenuStyle::Dim, true) ];
	Aux->AddSlot(3, 0).HAlign(HAlign_Center).Padding(FMargin(2.0f, 0.0f, 2.0f, 4.0f)) [ FpvLabel(TEXT("FROM us"), 10, FpvMenuStyle::Dim, true) ];
	Aux->AddSlot(4, 0).HAlign(HAlign_Center).Padding(FMargin(2.0f, 0.0f, 2.0f, 4.0f)) [ FpvLabel(TEXT("TO us"), 10, FpvMenuStyle::Dim, true) ];
	for (int32 T = 0; T < 6; ++T)
	{
		const int32 Row = 1 + T * 2;
		Aux->AddSlot(0, Row).VAlign(VAlign_Center).Padding(FMargin(0.0f, 4.0f, 10.0f, 0.0f))
		[
			FpvLabel(FpvAuxNames[T], 13, FpvMenuStyle::Accent, true)
		];
		TSharedRef<SFpvValueField> SourceField = FpvField(104.0f, FpvOptSpec(SourceOptions),
			[this, T]() { return static_cast<float>(AuxRef(T).kind); },
			[this, T](float V)
			{
				FpvAuxSwitch& Sw = AuxRef(T);
				Sw.kind = static_cast<uint32>(FMath::Clamp(FMath::RoundToInt(V), 0, 2));
				if (Sw.kind != 0 && Sw.index == 0)
				{
					Sw.index = 1;
				}
				Sw.index = FMath::Min<uint32>(Sw.index, Sw.kind == 2 ? 32u : 16u);
				RadioChanged();
			});
		if (T == 0)
		{
			TabFirstFocus[TabRadio] = SourceField;
		}
		Aux->AddSlot(1, Row).Padding(FMargin(2.0f, 4.0f, 2.0f, 0.0f)) [ SourceField ];
		Aux->AddSlot(2, Row).Padding(FMargin(2.0f, 4.0f, 2.0f, 0.0f))
		[
			FpvField(64.0f,
				[this, T]() { return FpvNumSpec(1.0f, AuxRef(T).kind == 2 ? 32.0f : 16.0f, 1.0f, 0)(); },
				[this, T]() { return static_cast<float>(AuxRef(T).index); },
				[this, T](float V) { AuxRef(T).index = static_cast<uint32>(FMath::Max(1, FMath::RoundToInt(V))); RadioChanged(); })
		];
		Aux->AddSlot(3, Row).Padding(FMargin(2.0f, 4.0f, 2.0f, 0.0f))
		[
			FpvField(84.0f, FpvNumSpec(900.0f, 2100.0f, 25.0f, 0),
				[this, T]() { return AuxRef(T).min_us; },
				[this, T](float V) { AuxRef(T).min_us = V; RadioChanged(); })
		];
		Aux->AddSlot(4, Row).Padding(FMargin(2.0f, 4.0f, 2.0f, 0.0f))
		[
			FpvField(84.0f, FpvNumSpec(900.0f, 2100.0f, 25.0f, 0),
				[this, T]() { return AuxRef(T).max_us; },
				[this, T](float V) { AuxRef(T).max_us = V; RadioChanged(); })
		];
		Aux->AddSlot(5, Row).Padding(FMargin(6.0f, 4.0f, 0.0f, 0.0f))
		[
			SNew(SFpvButton)
			.Text(FText::FromString(TEXT("DETECT")))
			.MinWidth(86.0f)
			.OnClicked([this, T]() { BeginDetect(T); })
		];
		Aux->AddSlot(1, Row + 1).ColumnSpan(5).Padding(FMargin(2.0f, 2.0f, 0.0f, 4.0f))
		[
			SNew(STextBlock)
			.Text_Lambda([this, T]()
			{
				const UFpvInputManager* In = GetInput();
				const FpvAuxSwitch& Sw = AuxRef(T);
				float Us = 0.0f;
				if (!In || !FpvAuxValue(Sw, In->GetRadioView(), Us))
				{
					return FText::FromString(TEXT("off"));
				}
				const bool bIn = Us >= Sw.min_us && Us <= Sw.max_us;
				return FText::FromString(FString::Printf(TEXT("%s = %.0f us   %s"), *FpvAuxLabel(Sw), Us, bIn ? TEXT("IN RANGE (active)") : TEXT("out of range")));
			})
			.Font(FpvMenuStyle::Font(11))
			.ColorAndOpacity_Lambda([this, T]()
			{
				const UFpvInputManager* In = GetInput();
				const FpvAuxSwitch& Sw = AuxRef(T);
				float Us = 0.0f;
				const bool bIn = In && FpvAuxValue(Sw, In->GetRadioView(), Us) && Us >= Sw.min_us && Us <= Sw.max_us;
				return FSlateColor(bIn ? FLinearColor(0.35f, 0.95f, 0.45f, 1.0f) : FpvMenuStyle::Dim);
			})
		];
	}

	const int32 GuardRow = 11;
	Aux->AddSlot(0, GuardRow).ColumnSpan(2).VAlign(VAlign_Center).Padding(FMargin(0.0f, 8.0f, 10.0f, 0.0f))
	[
		FpvLabel(TEXT("Arm only below throttle"), 12, FpvMenuStyle::Text, true)
	];
	Aux->AddSlot(2, GuardRow).ColumnSpan(2).Padding(FMargin(2.0f, 8.0f, 2.0f, 0.0f))
	[
		FpvField(120.0f, FpvNumSpec(1000.0f, 1500.0f, 10.0f, 0),
			[this]() { return RadioCfg.arm_throttle_max_us; },
			[this](float V) { RadioCfg.arm_throttle_max_us = V; RadioChanged(); })
	];
	Aux->AddSlot(4, GuardRow).Padding(FMargin(8.0f, 8.0f, 0.0f, 0.0f)).VAlign(VAlign_Center)
	[
		FpvLabel(TEXT("us"), 11)
	];

	TSharedRef<SWidget> Right =
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			FpvSection(TEXT("AUX MODES (Betaflight-style ranges)"), Aux)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
		[
			FpvSection(TEXT("DETECT / HELP"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return FText::FromString(DetectText.IsEmpty()
							? FString(TEXT("DETECT: press it, then flip the switch OFF, then to the position you want (hold it for a moment), or press a button."))
							: DetectText);
					})
					.Font(FpvMenuStyle::Font(12, true))
					.ColorAndOpacity_Lambda([this]() { return FSlateColor(DetectTarget >= 0 ? FpvMenuStyle::Accent : FpvMenuStyle::Text); })
					.AutoWrapText(true)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 8.0f, 0.0f, 0.0f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT(
						"A mode is active while its channel is inside FROM..TO (switch travel -100%..+100% = 1000..2000 us). "
						"CHANNEL numbers axes (CH5 = fifth axis), BUTTON numbers USB buttons: EdgeTX can send a switch either way.\n\n"
						"ARM is level based like Betaflight: armed while the range is active, disarmed when it ends. It is refused while the "
						"throttle is above the limit (HUD: ARM BLOCKED: THROTTLE), and a switch that is already up at start, or still up after a "
						"crash / reset, must be flipped off first. RESET fires once each time its range is entered. Enter / R and Xbox A / B keep working.\n\n"
						"Changes apply live and are saved to Saved/Config/SentientFPV/radio.toml.")))
					.Font(FpvMenuStyle::Font(10))
					.ColorAndOpacity(FpvMenuStyle::Dim)
					.AutoWrapText(true)
				])
		];

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f)) [ Left ]
		+ SHorizontalBox::Slot().FillWidth(1.0f) [ Right ];
}

TSharedRef<SWidget> SFpvConfigMenu::BuildDisplayTab()
{
	auto Display = [this]() -> class UFpvDisplaySubsystem*
	{
		AFpvDronePawn* P = Pawn.Get();
		UWorld* World = P ? P->GetWorld() : nullptr;
		return World ? World->GetSubsystem<UFpvDisplaySubsystem>() : nullptr;
	};

	TSharedRef<SFpvValueField> QualityField = FpvField(200.0f, FpvOptSpec({ TEXT("LOW (50%)"), TEXT("MEDIUM (67%)"), TEXT("HIGH (75%)"), TEXT("EPIC (100%)") }),
		[Display]() { const UFpvDisplaySubsystem* D = Display(); return D ? static_cast<float>(D->GetQualityLevel()) : 2.0f; },
		[Display](float V) { if (UFpvDisplaySubsystem* D = Display()) { D->SetQualityLevel(FMath::RoundToInt(V)); } });
	TabFirstFocus[TabDisplay] = QualityField;

	TSharedRef<SFpvValueField> StyleField = FpvField(200.0f, FpvOptSpec({ TEXT("REALISTIC"), TEXT("STYLIZED") }),
		[Display]() { const UFpvDisplaySubsystem* D = Display(); return D ? static_cast<float>(D->GetRenderStyle()) : 0.0f; },
		[Display](float V) { if (UFpvDisplaySubsystem* D = Display()) { D->SetRenderStyle(FMath::RoundToInt(V)); } });
	TSharedRef<SFpvValueField> OutlineField = FpvField(200.0f, FpvNumSpec(0.0f, 1.0f, 0.05f, 2),
		[Display]() { const UFpvDisplaySubsystem* D = Display(); return D ? D->GetToonOutline() : 1.0f; },
		[Display](float V) { if (UFpvDisplaySubsystem* D = Display()) { D->SetToonOutline(V); } });
	TSharedRef<SFpvValueField> LineWidthField = FpvField(200.0f, FpvNumSpec(0.5f, 3.0f, 0.1f, 1),
		[Display]() { const UFpvDisplaySubsystem* D = Display(); return D ? D->GetToonLineWidth() : 0.8f; },
		[Display](float V) { if (UFpvDisplaySubsystem* D = Display()) { D->SetToonLineWidth(V); } });
	TSharedRef<SFpvValueField> BandsField = FpvField(200.0f, FpvNumSpec(2.0f, 4.0f, 1.0f, 0),
		[Display]() { const UFpvDisplaySubsystem* D = Display(); return D ? static_cast<float>(D->GetToonBands()) : 2.0f; },
		[Display](float V) { if (UFpvDisplaySubsystem* D = Display()) { D->SetToonBands(FMath::RoundToInt(V)); } });

	TSharedRef<SFpvValueField> BrightField = FpvField(200.0f, FpvNumSpec(0.5f, 2.0f, 0.05f, 2),
		[Display]() { const UFpvDisplaySubsystem* D = Display(); return D ? D->GetAnimeBrightness() : 1.0f; },
		[Display](float V) { if (UFpvDisplaySubsystem* D = Display()) { D->SetAnimeBrightness(V); } });

	auto ToonRow = [](const TCHAR* Label, const TSharedRef<SFpvValueField>& Field, const TCHAR* Hint) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.0f, 0.0f, 16.0f, 0.0f))
			[
				SNew(SBox).WidthOverride(180.0f) [ FpvLabel(Label, 13, FpvMenuStyle::Text, true) ]
			]
			+ SHorizontalBox::Slot().AutoWidth() [ Field ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(16.0f, 0.0f, 0.0f, 0.0f))
			[
				FpvLabel(Hint, 11)
			];
	};

	TSharedRef<SFpvButton> StatsButton = SNew(SFpvButton)
		.Text(FText::FromString(TEXT("CYCLE FPS / STATS OVERLAY")))
		.MinWidth(260.0f)
		.OnClicked([Display]() { if (UFpvDisplaySubsystem* D = Display()) { D->CycleStats(); } });

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			FpvSection(TEXT("DISPLAY"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 4.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.0f, 0.0f, 16.0f, 0.0f))
					[
						SNew(SBox).WidthOverride(180.0f) [ FpvLabel(TEXT("Graphics quality (F6)"), 13, FpvMenuStyle::Text, true) ]
					]
					+ SHorizontalBox::Slot().AutoWidth() [ QualityField ]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(16.0f, 0.0f, 0.0f, 0.0f))
					[
						FpvLabel(TEXT("Scalability preset and render resolution (temporal upsampling to the window). Saved."), 11)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 4.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.0f, 0.0f, 16.0f, 0.0f))
					[
						SNew(SBox).WidthOverride(180.0f) [ FpvLabel(TEXT("Stats overlay (F7)"), 13, FpvMenuStyle::Text, true) ]
					]
					+ SHorizontalBox::Slot().AutoWidth() [ StatsButton ]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 4.0f))
				[
					ToonRow(TEXT("Render style (F8)"), StyleField, TEXT("Stylized: painted sky, pastel buildings with windows, cel shading and ink outlines. Saved, applies live."))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 4.0f))
				[
					ToonRow(TEXT("Outline strength"), OutlineField, TEXT("0 = no ink lines. Lines fade out over long distances so far-away cities stay clean."))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 4.0f))
				[
					ToonRow(TEXT("Outline width"), LineWidthField, TEXT("Pixels at close range; thins with distance."))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 4.0f))
				[
					ToonRow(TEXT("Shade bands"), BandsField, TEXT("Flat light levels (2-4). Natural terrain always uses one soft lit / shadow transition."))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 4.0f))
				[
					ToonRow(TEXT("Stylized brightness"), BrightField, TEXT("Exposure multiplier for the Stylized look (1 = default)."))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f))
				[
					SNew(STextBlock)
					.Text_Lambda([Display]()
					{
						const UFpvDisplaySubsystem* D = Display();
						return FText::FromString(D ? D->GetToonStatus() : FString(TEXT("-")));
					})
					.ColorAndOpacity_Lambda([Display]()
					{
						const UFpvDisplaySubsystem* D = Display();
						return (D && D->IsToonMaterialMissing()) ? FSlateColor(FLinearColor(1.0f, 0.45f, 0.2f)) : FSlateColor(FpvMenuStyle::Dim);
					})
					.Font(FpvMenuStyle::Font(11))
					.AutoWrapText(true)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 14.0f, 0.0f, 0.0f))
				[
					SNew(STextBlock)
					.Text_Lambda([Display]()
					{
						const UFpvDisplaySubsystem* D = Display();
						return FText::FromString(D ? D->GetStatusLine() : FString(TEXT("-")));
					})
					.Font(FpvMenuStyle::Font(14, true))
					.ColorAndOpacity(FpvMenuStyle::Text)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.0f, 10.0f, 0.0f, 0.0f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("The menu runs at your display's DPI scale: it is sized for 1080p and shrinks to fit smaller windows, so "
						"nothing is clipped at 1080p or 1440p. If a map drops below 60 fps, lower the quality here (or press F6 in flight).")))
					.Font(FpvMenuStyle::Font(11))
					.ColorAndOpacity(FpvMenuStyle::Dim)
					.AutoWrapText(true)
				])
		];
}
