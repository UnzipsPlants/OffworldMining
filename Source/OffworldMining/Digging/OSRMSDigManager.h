#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSDigManager.generated.h"

UCLASS(NotPlaceable)
class AOSRMSDigManager : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSDigManager();

	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }

	// Adds all solid blocks in the area to the task list. Returns the number of newly added blocks.
	// With a sideways Inward direction the area is dug slice by slice from the front.
	int32 AddVolume(const FOSRMSBlockCoord& Min, const FIntVector& Size, int32* OutProtectedSkipped = nullptr, const FIntVector& Inward = FIntVector(0, 0, 0));
	// Gives the nearest block that can be dug: front slices first, within a slice the highest layer first.
	bool RequestTarget(const FVector& FromMeters, FOSRMSBlockCoord& OutBlock, FVector& OutStandMeters);
	// Only valid after RequestTarget returned false: the remaining blocks wait for the block above them.
	bool IsWaitingForUpperBlocks() const { return Available.Num() > 0; }
	void ReleaseTarget(const FOSRMSBlockCoord& Block);
	void OnBlockDug(const FOSRMSBlockCoord& Block);
	void Deliver(const int32* Amounts);

	// Takes up to Amount E of rock for Stone Composite. Takes Rock first and SilicateRock only when Rock is short.
// Returns the amount actually taken.
	int32 TakeRockForStoneComposite(int32 Amount);

	void SetTimeScale(float InTimeScale) { TimeScale = InTimeScale; }
	float GetTimeScale() const { return TimeScale; }
	FVector GetDropoffMeters() const { return DropoffMeters; }
	void SetDropoffMeters(const FVector& InDropoffMeters) { DropoffMeters = InDropoffMeters; DockNose = FVector::ZeroVector; }
	// Connection at the HIVE: where the Digger stands to unload and where its nose points (away from the HIVE).
	void SetDock(const FVector& InDockMeters, const FVector& InNose) { DockMeters = InDockMeters; DockNose = InNose.GetSafeNormal(); }
	bool HasDock() const { return !DockNose.IsZero(); }
	FVector GetDockMeters() const { return DockMeters; }
	FVector GetDockNose() const { return DockNose; }
	// One Digger at a time uses the connection; the others wait their turn.
	bool ClaimDock(const AActor* Digger)
	{
		if (!DockUser.IsValid())
		{
			DockUser = Digger;
		}
		return DockUser.Get() == Digger;
	}
	bool IsDockUser(const AActor* Digger) const { return DockUser.Get() == Digger; }
	void ReleaseDock(const AActor* Digger)
	{
		if (DockUser.Get() == Digger)
		{
			DockUser.Reset();
		}
	}
	// Maximum number of Diggers (console variable OSRMS.Digger.MaxCount).
	static int32 GetMaxDiggers();
	int32 GetPendingCount() const { return Pending.Num(); }
	int32 GetClaimedCount() const { return Claimed.Num(); }
	int32 GetAvailableCount() const { return Available.Num(); }
	int32 GetTotalDug() const { return TotalDug; }
	void LogStatus() const;

private:
	TSet<FOSRMSBlockCoord> Pending;
	TSet<FOSRMSBlockCoord> Claimed;
	// Distance from the front of a sideways order; blocks that are not listed count as the front slice.
	TMap<FOSRMSBlockCoord, int32> Slices;
	// Pending blocks that nobody has claimed and that have at least one free face.
	TSet<FOSRMSBlockCoord> Available;
	double LastAvailableRebuildSeconds = 0.0;
	int32 TargetSearchMismatches = 0;

	bool IsExposed(const FOSRMSBlockCoord& Block) const;
	void RebuildAvailable();
	void MaybeRebuildAvailable();
	bool FindBestTarget(const TSet<FOSRMSBlockCoord>& Source, const FVector& FromMeters, FOSRMSBlockCoord& OutBlock, FVector& OutStandMeters, double& OutDistance, TArray<FOSRMSBlockCoord>* OutStale) const;
	TArray<FOSRMSBlockCoord> DirtyBlocks;
	int64 StockE[OSRMSVoxelConstants::ResourceCount] = {};
	int32 TotalDug = 0;
	float TimeScale = 1.0f;
	// Temporary drop-off point (where the HIVE will go later), in meters from the centre.
	FVector DropoffMeters = FVector(0.5, 0.5, 5000.5);
	FVector DockMeters = FVector::ZeroVector;
	FVector DockNose = FVector::ZeroVector;
	TWeakObjectPtr<const AActor> DockUser;
};