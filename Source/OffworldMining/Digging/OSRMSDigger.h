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
class UBlendSpace;
class UInstancedStaticMeshComponent;
class UMaterialInterface;

enum class EOSRMSDiggerState : uint8
{
	Idle,
	MovingToTarget,
	Digging,
	MovingToDropoff
};

// Steps at the drop-off point.
enum class EOSRMSDockPhase : uint8
{
	None,
	Turning,
	Backing,
	Unloading,
	Leaving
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
	// Turns the nose towards the target block. The body stays flat on the surface.
	void AimAtTarget(double Dt);
	// Handles other Diggers on the route. Returns false if this Digger has to wait.
	bool CheckOtherDiggers(const FVector& Goal, double Dt);
	AOSRMSDigger* FindBlocker() const;
	bool IsCarriedOver() const;
	bool HasHeadroomOver(const AOSRMSDigger& Other) const;
	bool MayClimbOver(const AOSRMSDigger& Other) const;
	// Holds the Digger on top of another one only where that body really is underneath.
	void UpdateLift(double Dt);
	void FinishDig(AOSRMSDigManager* Mgr);
	// Walks to the HIVE, turns the rear connector to it, unloads and leaves again.
	void UpdateDropoff(AOSRMSDigManager* Mgr, double Dt);
	// Glowing particles and discharges between the drill heads while digging. Only visual.
	void UpdateIntake(double Seconds);
	// Plays the walk animation while moving and spins the drill heads while digging.
	// Before digging a lower block the front half bends down; before walking it comes up again.
	void UpdateAnimation(float TimeScale, float DeltaSeconds);
	bool HasLowDigAnimations() const { return LowerAnimation && LowDrillAnimation; }
	// Fits the model to the visible terrain and lets the claws sink into it. Only visual: routes do not change.
	void UpdateGroundFit(double Seconds);

	static constexpr double MoveSpeedMetersPerSecond = 2.0; // temporary
	static constexpr double DigSecondsPerBlock = 30.0;      // calculation value, section 4.6
	static constexpr int32 CapacityE = 200;                 // calculation value, section 4.6
	static constexpr double DigReachMeters = 1.75;          // body centre to block centre; the drill tips reach 1.25 m
	static constexpr double MaxDigPitchDegrees = 45.0;      // temporary, steepest line to a block when picking a dig spot
	static constexpr double AimDegreesPerSecond = 180.0;    // temporary, follows the time scale

	static constexpr float LowerSeconds = 0.5f;               // length of A_Digger_Lower
	static constexpr double LowDigOffsetMeters = 0.35;        // a block centre this far below the body counts as lower

	static constexpr double PassFeetHeightMeters = 0.66;      // height of the claws above the feet of the Digger below
	static constexpr double LiftUpMetersPerSecond = 3.0;
	static constexpr double LiftDownMetersPerSecond = 5.0;    // pulled back to the ground faster, like a magnet
	static constexpr double MaxPassPitchDegrees = 18.0;       // body tilt while climbing on or off
	static constexpr float BendPerSecond = 3.0f;              // how fast the front half bends while walking (-1 to 1)
	static constexpr double DigSpotSpacingMeters = 1.5;       // no dig spot closer than this to another Digger

	static constexpr double UnloadSecondsFullLoad = 10.0;     // temporary value
	static constexpr double DockQueueMeters = 4.0;            // this close to the drop-off point a Digger waits its turn
	static constexpr double DockSpeedMetersPerSecond = 0.5;   // backing up to the connector and leaving it

	static constexpr double ClawSinkMeters = 0.10;            // how far the claws grip into the rock
	static constexpr double GroundFitViewDistanceMeters = 60.0; // farther away the terrain is not measured

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USkeletalMeshComponent> Mesh;

	UPROPERTY()
	TObjectPtr<UAnimSequence> WalkAnimation;

	// Walk with the front half bent down (-1), level (0) or up (+1).
	UPROPERTY()
	TObjectPtr<UBlendSpace> WalkBlend;

	UPROPERTY()
	TObjectPtr<UAnimSequence> DrillAnimation;

	UPROPERTY()
	TObjectPtr<UAnimSequence> LowerAnimation;

	UPROPERTY()
	TObjectPtr<UAnimSequence> LowDrillAnimation;

	// Electrostatic intake.
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UInstancedStaticMeshComponent> Intake;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> IntakeMaterial;

	double IntakeTime = 0.0;

	// Unloading.
	EOSRMSDockPhase DockPhase = EOSRMSDockPhase::None;
	FVector DockStart = FVector::ZeroVector;  // where the backing up began
	double DockAlpha = 0.0;                   // 0 = at DockStart, 1 = at the connector
	double UnloadSeconds = 0.0;
	bool bQueued = false;                     // waiting for the connector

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
	// Kept while this Digger may still be on top of it, when the next one is already chosen.
	TWeakObjectPtr<AOSRMSDigger> PreviousPassTarget;
	double PassPitch = 0.0;      // degrees, nose up
	double PassBend = 0.0;       // bend of the front half while on another Digger
	double GroundBend = 0.0;     // bend asked for by the terrain just ahead
	float ShownBend = 0.0f;
	FVector Heading = FVector(1.0, 0.0, 0.0);
	double Lift = 0.0;            // meters above the surface path while walking over another Digger
	double ReplanCooldown = 0.0;  // real seconds
	double StuckSeconds = 0.0;
	bool bWaiting = false;
	FOSRMSBlockCoord Target;
	FVector StandMeters = FVector::ZeroVector;
	double DigProgress = 0.0;
	bool bLowDig = false;    // the target block lies lower than the body
	float LowerTime = 0.0f;  // position in A_Digger_Lower: 0 = level, LowerSeconds = front half down
	int32 Load[OSRMSVoxelConstants::ResourceCount] = {};
	// Ground fit: wanted and shown height (meters), pitch and roll (degrees) of the model.
	FVector WantedFit = FVector(-ClawSinkMeters, 0.0, 0.0);
	FVector ShownFit = FVector(-ClawSinkMeters, 0.0, 0.0);
	FVector FitLocation = FVector::ZeroVector;
	FQuat FitRotation = FQuat::Identity;
	int32 FitEditVersion = INDEX_NONE;
};