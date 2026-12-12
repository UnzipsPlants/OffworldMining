#include "OSRMSStartZoneSubsystem.h"

#include "OSRMSStartZone.h"
#include "Engine/World.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSStartAuto, Log, All);

bool UOSRMSStartZoneSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

void UOSRMSStartZoneSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	if (!bAutoPlace || !InWorld.IsGameWorld())
	{
		return;
	}

	const FString MapName = UWorld::RemovePIEPrefix(InWorld.GetMapName());
	if (!MapName.Equals(TargetMap, ESearchCase::IgnoreCase))
	{
		return;
	}

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AOSRMSStartZone* Zone = InWorld.SpawnActor<AOSRMSStartZone>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (Zone && Zone->Place())
	{
		UE_LOG(LogOSRMSStartAuto, Log, TEXT("Start zone placed automatically in map %s."), *MapName);
	}
	else
	{
		UE_LOG(LogOSRMSStartAuto, Warning, TEXT("The start zone could not be placed in map %s."), *MapName);
	}
}