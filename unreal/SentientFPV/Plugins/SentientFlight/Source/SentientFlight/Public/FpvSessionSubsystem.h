#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "FpvSessionSubsystem.generated.h"

/**
 * Lives as long as the game instance (it survives map changes). The game boots into the main menu:
 * the first drone pawn of a session opens it over the default map; once a map has been chosen from the
 * menu this flag is set so the maps that follow load straight into flight.
 */
UCLASS()
class SENTIENTFLIGHT_API UFpvSessionSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** False until a map has been picked from the main menu (or the menu was skipped with -FpvNoMenu). */
	bool bFlightStarted = false;

	/** Run Mode (endless gate course) instead of Free Fly; kept across map changes. -FpvRun turns it on. */
	bool bRunMode = false;

	/** War Mode (kamikaze strike contracts); wins over bRunMode. -FpvWar turns it on. */
	bool bWarMode = false;
};
