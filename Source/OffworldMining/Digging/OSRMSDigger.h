#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSSurfacePath.h"
#include "OSRMSDigger.generated.h"

class AOSRMSDigManager;
class USceneComponent;
class USkeletalMeshComponent;
class UAnimSequence;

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
	// Looks for a place beside the target block from which the drill heads reach it.
	bool FindDigSpot(const FVector& Stand, FVector& OutSpot) const;
	// Turns the nose towards the target block, also downwards or upwards.
	void AimAtTarget(double Dt);
	// Handles other Diggers on the route. Returns false if this Digger has to wait.
	bool CheckOtherDiggers(const FVector& Goal, double Dt);
	AOSRMSDigger* FindBlocker() const;
	bool IsCarriedOver() const;
	bool HasHeadroomOver(const AOSRMSDigger& Other) const;
	bool MayClimbOver(const AOSRMSDigger& Other) const;
	void UpdateLift(double Dt);
	void FinishDig(AOSRMSDigManager* Mgr);
	// Plays the walk animation while moving and spins the drill heads while digging.
	void UpdateAnimation(float TimeScale);
	// Fits the model to the visible terrain and lets the claws sink into it. Only visual: routes do not change.
	void UpdateGroundFit(double Seconds);

	static constexpr double MoveSpeedMetersPerSecond = 2.0; // temporary
	static constexpr double DigSecondsPerBlock = 30.0;      // calculation value, section 4.6
	static constexpr int32 CapacityE = 200;                 // calculation value, section 4.6
	static constexpr double DigReachMeters = 1.75;          // body centre to block centre; the drill tips reach 1.25 m
	static constexpr double MaxDigPitchDegrees = 45.0;      // temporary
	static constexpr double AimDegreesPerSecond = 180.0;    // temporary, follows the time scale

	static constexpr double ClawSinkMeters = 0.10;            // how far the claws grip into the rock
	static constexpr double GroundFitViewDistanceMeters = 60.0; // farther away the terrain is not measured

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USkeletalMeshComponent> Mesh;

	UPROPERTY()
	TObjectPtr<UAnimSequence> WalkAnimation;

	UPROPERTY()
	TObjectPtr<UAnimSequence> DrillAnimation;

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
	// Ground fit: wanted and shown height (meters), pitch and roll (degrees) of the model.
	FVector WantedFit = FVector(-ClawSinkMeters, 0.0, 0.0);
	FVector ShownFit = FVector(-ClawSinkMeters, 0.0, 0.0);
	FVector FitLocation = FVector::ZeroVector;
	FQuat FitRotation = FQuat::Identity;
	int32 FitEditVersion = INDEX_NONE;
};