#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "OSRMSStartZoneSubsystem.generated.h"

/**
 * Places the start zone automatically when a game world (PIE or Game) begins play in the target map.
 * Settings can be overridden in Config/DefaultGame.ini, section [/Script/OffworldMining.OSRMSStartZoneSubsystem].
 */
UCLASS(Config = Game)
class UOSRMSStartZoneSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

private:
	// Name of the map (without path) in which the start zone is placed automatically.
	UPROPERTY(Config)
	FString TargetMap = TEXT("L_Starter_Asteroid");

	UPROPERTY(Config)
	bool bAutoPlace = true;
};