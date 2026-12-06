#include "FpvGameMode.h"
#include "FpvDronePawn.h"
#include "FpvHUD.h"

AFpvGameMode::AFpvGameMode()
{
	DefaultPawnClass = AFpvDronePawn::StaticClass();
	HUDClass = AFpvHUD::StaticClass();
}
