#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSSurfacePath.h"
#include "OSRMSDigger.generated.h"

class AOSRMSDigManager;
class UStaticMeshComponent;

enum class EOSRMSDiggerState : uint8
{
	Idle,
	MovingToTarget,
	Digging,
	MovingToDropoff
};

UCLASS(NotPlaceable)
class AOSRMSDigger : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSDigger();

	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }

	void Init(AOSRMSDigManager* InManager, const FVector& StartMeters);
	const TCHAR* GetStateText() const;
	int32 GetLoadTotal() const;
	FVector GetPositionMeters() const { return PositionMeters; }
	EOSRMSDiggerState GetState() const { return State; }
	// True while the Digger is walking and not waiting for another robot.
	bool IsWalking() const;

private:
	void SetPose(const FVector& Meters, const FVector& LookDirection);
	bool MoveTowards(const FVector& Goal, double Dt);
	// Handles other Diggers on the route. Returns false if this Digger has to wait.
	bool CheckOtherDiggers(const FVector& Goal, double Dt);
	AOSRMSDigger* FindBlocker() const;
	bool IsCarriedOver() const;
	bool HasHeadroomOver(const AOSRMSDigger& Other) const;
	bool MayClimbOver(const AOSRMSDigger& Other) const;
	void UpdateLift(double Dt);
	void FinishDig(AOSRMSDigManager* Mgr);

	static constexpr double MoveSpeedMetersPerSecond = 2.0; // temporary
	static constexpr double DigSecondsPerBlock = 30.0;      // calculation value, section 4.6
	static constexpr int32 CapacityE = 200;                 // calculation value, section 4.6

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Body;

	TWeakObjectPtr<AOSRMSDigManager> Manager;
	EOSRMSDiggerState State = EOSRMSDiggerState::Idle;
	FVector PositionMeters = FVector::ZeroVector;
	// Direction away from the floor, wall or ceiling the Digger holds on to.
	FVector SurfaceNormal = FVector(0.0, 0.0, 1.0);
	// Route to the current goal over the surfaces.
	TArray<FOSRMSPathPoint> Path;
	int32 PathIndex = 0;
	FVector PathGoal = FVector::ZeroVector;
	bool bHasPath = false;
	// Walking over other Diggers.
	TWeakObjectPtr<AOSRMSDigger> PassTarget;
	FVector Heading = FVector(1.0, 0.0, 0.0);
	double Lift = 0.0;            // meters above the surface path while walking over another Digger
	double ReplanCooldown = 0.0;  // real seconds
	double StuckSeconds = 0.0;
	bool bWaiting = false;
	FOSRMSBlockCoord Target;
	FVector StandMeters = FVector::ZeroVector;
	double DigProgress = 0.0;
	int32 Load[OSRMSVoxelConstants::ResourceCount] = {};
};