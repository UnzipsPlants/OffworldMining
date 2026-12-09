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

	// Voegt alle vaste blokken in het gebied toe aan de takenlijst. Geeft het aantal nieuwe blokken terug.
	int32 AddVolume(const FOSRMSBlockCoord& Min, const FIntVector& Size);
	bool RequestTarget(const FVector& FromMeters, FOSRMSBlockCoord& OutBlock, FVector& OutStandMeters);
	void ReleaseTarget(const FOSRMSBlockCoord& Block);
	void OnBlockDug(const FOSRMSBlockCoord& Block);
	void Deliver(const int32* Amounts);

	void SetTimeScale(float InTimeScale) { TimeScale = InTimeScale; }
	float GetTimeScale() const { return TimeScale; }
	FVector GetDropoffMeters() const { return DropoffMeters; }
	void LogStatus() const;

private:
	TSet<FOSRMSBlockCoord> Pending;
	TSet<FOSRMSBlockCoord> Claimed;
	TArray<FOSRMSBlockCoord> DirtyBlocks;
	int64 StockE[5] = { 0, 0, 0, 0, 0 };
	int32 TotalDug = 0;
	float TimeScale = 1.0f;
	// Tijdelijk afleverpunt (waar later de HIVE komt), in meters vanaf het centrum.
	FVector DropoffMeters = FVector(0.5, 0.5, 5000.5);
};