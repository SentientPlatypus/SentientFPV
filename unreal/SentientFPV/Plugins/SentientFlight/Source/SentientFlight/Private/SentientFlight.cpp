#include "SentientFlight.h"

#define LOCTEXT_NAMESPACE "FSentientFlightModule"

void FSentientFlightModule::StartupModule()
{
	UE_LOG(LogTemp, Log, TEXT("SentientFlight module started"));
}

void FSentientFlightModule::ShutdownModule()
{
	UE_LOG(LogTemp, Log, TEXT("SentientFlight module shutdown"));
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FSentientFlightModule, SentientFlight)
