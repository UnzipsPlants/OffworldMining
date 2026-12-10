// DEV-03 Starter test environment: starter setup of rocket, HIVE and starter robots.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/SoftObjectPath.h"
#include "OSRMSStarterSetupSubsystem.generated.h"

class AOSRMSRobotPlaceholder;
class USceneComponent;

/**
 * When the test map starts (setting TargetMap), this places the starter setup:
 * - BP_Rocket is placed so that the HIVE_Position marker coincides with the existing HIVE placeholder in the map;
 * - a Digger and a Builder placeholder are placed visibly at the RobotExit_Position marker.
 * The existing HIVE placeholder and the existing HIVE camera pawn are not moved or changed.
 * All paths, marker names, offsets and scale are stored in Config/DefaultGame.ini.
 * No landing, drilling or unfolding (outside DEV-03 scope, per the project owner's decision).
 */
UCLASS(Config = Game)
class OFFWORLDMINING_API UOSRMSStarterSetupSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Long package name of the map in which the setup is placed, e.g. /Game/Maps/L_Test_HIVE. */
	UPROPERTY(Config)
	FString TargetMap;

	UPROPERTY(Config)
	FSoftClassPath RocketClass;

	UPROPERTY(Config)
	FSoftClassPath HIVEClass;

	UPROPERTY(Config)
	FName HIVEMarkerName;

	UPROPERTY(Config)
	FName RobotExitMarkerName;

	UPROPERTY(Config)
	FName ResourceInputMarkerName;

	/** Offset in the local space of RobotExit_Position (cm). [Assumption] temporary test value. */
	UPROPERTY(Config)
	FVector DiggerOffset = FVector::ZeroVector;

	/** Offset in the local space of RobotExit_Position (cm). [Assumption] temporary test value. */
	UPROPERTY(Config)
	FVector BuilderOffset = FVector::ZeroVector;

	/** Scale of the cube placeholders (1 = 1 x 1 x 1 m). [Assumption] temporary test size. */
	UPROPERTY(Config)
	FVector RobotPlaceholderScale = FVector::OneVector;

	static USceneComponent* FindMarker(const AActor* Actor, FName MarkerName);

	AOSRMSRobotPlaceholder* SpawnRobotPlaceholder(UWorld& World, const FTransform& ExitTransform, FName Role, const FVector& LocalOffset) const;
};