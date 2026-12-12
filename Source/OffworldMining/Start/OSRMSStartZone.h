#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSStartZone.generated.h"

/**
 * Places the start zone on the asteroid: a HIVE placeholder standing on the surface, the starting Digger and
 * Builder in front of it, and a protected area under and around the HIVE where blocks cannot be removed.
 * All sizes come from the design document (HIVE 5 x 3 x 3 m, section 2.6) or are temporary test values.
 * Settings can be overridden in Config/DefaultGame.ini, section [/Script/OffworldMining.OSRMSStartZone].
 */
UCLASS(Config = Game, NotPlaceable)
class AOSRMSStartZone : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSStartZone();

	// Places the HIVE placeholder, the robots and the protected zone. Replaces an earlier placement.
	bool Place();

	// Removes everything Place created and clears the protected zone.
	void Clear();

	void LogStatus() const;

	bool IsPlaced() const { return bPlaced; }
	FVector GetHiveCentreMeters() const { return HiveCentreMeters; }
	FVector GetUpDirection() const { return HiveUp; }
	FVector GetForwardDirection() const { return HiveForward; }
	FVector GetRightDirection() const { return HiveRight; }
	FVector GetDropoffMeters() const { return DropoffMeters; }
	double GetHiveHeightMeters() const { return HiveHeightMeters; }

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	// Direction from the asteroid centre to the start point. The top (+Z) is the default.
	UPROPERTY(Config)
	FVector StartDirection = FVector(0.0, 0.0, 1.0);

	// Direction the HIVE front faces, projected onto the surface.
	UPROPERTY(Config)
	FVector HeadingDirection = FVector(1.0, 0.0, 0.0);

	// HIVE main unit size in meters (design document section 2.6).
	UPROPERTY(Config)
	double HiveLengthMeters = 5.0;

	UPROPERTY(Config)
	double HiveWidthMeters = 3.0;

	UPROPERTY(Config)
	double HiveHeightMeters = 3.0;

	// Extra protected distance around the HIVE footprint and the protected depth below the surface. [Assumption] test values.
	UPROPERTY(Config)
	double ProtectMarginMeters = 1.0;

	UPROPERTY(Config)
	double ProtectDepthMeters = 3.0;

	// Distance between the HIVE front face and the robot start positions. [Assumption] test value.
	UPROPERTY(Config)
	double RobotDistanceMeters = 2.0;

	// Sideways distance of the Digger (left) and the Builder (right) from the HIVE centre line. [Assumption] test value.
	UPROPERTY(Config)
	double RobotSideOffsetMeters = 1.5;

	// Distance between the HIVE front face and the centre of a Digger that delivers its load. [Assumption] test value.
	UPROPERTY(Config)
	double DropoffDistanceMeters = 1.5;

	// Temporary size of the Builder placeholder in meters. [Assumption] test value, no design size exists.
	UPROPERTY(Config)
	FVector BuilderScale = FVector(2.5, 1.0, 1.0);

	TArray<TWeakObjectPtr<AActor>> Spawned;
	bool bPlaced = false;
	FVector HiveCentreMeters = FVector::ZeroVector;
	FVector HiveUp = FVector(0.0, 0.0, 1.0);
	FVector HiveForward = FVector(1.0, 0.0, 0.0);
	FVector HiveRight = FVector(0.0, 1.0, 0.0);
	FVector DropoffMeters = FVector::ZeroVector;
	double SurfaceSpreadMeters = 0.0;
};