#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSVoxelStreamer.generated.h"

class AOSRMSVoxelDebugChunk;

UCLASS(NotPlaceable)
class AOSRMSVoxelStreamer : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSVoxelStreamer();

	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	void Configure(int32 InRadiusChunks, int32 InMaxBuildsPerTick);
	void LogStats() const;
	void UnloadAll();

private:
	bool GetCameraWorldCm(FVector& OutLocation) const;
	void Scan(const FOSRMSChunkCoord& CameraChunk);
	void BuildPending();
	void BuildChunk(const FOSRMSChunkCoord& Chunk);

	int32 RadiusChunks = 4;
	int32 MaxBuildsPerTick = 2;
	float TimeSinceScan = 0.0f;
	FOSRMSChunkCoord LastCameraChunk = FOSRMSChunkCoord(MAX_int32, MAX_int32, MAX_int32);
	int32 LastScanVersion = -1;
	int32 TotalBuilt = 0;
	int32 TotalUnloaded = 0;
	double MaxTickBuildMs = 0.0;

	TMap<FOSRMSChunkCoord, TWeakObjectPtr<AOSRMSVoxelDebugChunk>> Loaded;
	TMap<FOSRMSChunkCoord, int32> NoFaces;
	TArray<FOSRMSChunkCoord> Pending;
};