// DEV-03 Starter test environment: temporary placeholder for a starter robot.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSRobotPlaceholder.generated.h"

class UStaticMeshComponent;

/**
 * Temporary, visible placeholder for a starter robot (Digger or Builder) in the starter setup.
 * Deliberately contains no controls, AI, tasks or other game mechanics (those belong to later DEV packages).
 */
UCLASS()
class OFFWORLDMINING_API AOSRMSRobotPlaceholder : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSRobotPlaceholder();

	/** Role of this placeholder ("Digger" or "Builder"), for checking in the Outliner/Details and the Output Log. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OSRMS|DEV-03")
	FName RobotRole;

	/** Cube mesh (/Engine/BasicShapes/Cube, 1 x 1 x 1 m at scale 1). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "OSRMS|DEV-03")
	TObjectPtr<UStaticMeshComponent> Body;
};