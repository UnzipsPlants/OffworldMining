#pragma once

#include "CoreMinimal.h"
#include "OSRMSVoxelWorld.h"

// Knowledge layer: remembers which solid blocks the player has data about.
// The truth stays in FOSRMSVoxelWorld; this layer only gates access to it.
class FOSRMSKnowledge
{
public:
	bool IsKnown(const FOSRMSBlockCoord& Coord) const;
	bool TryGetComposition(const FOSRMSVoxelWorld& World, const FOSRMSBlockCoord& Coord, FOSRMSBlockComposition& OutComposition) const;

	// Marks all solid blocks within RadiusMeters of Centre as known. Returns the number of newly known blocks.
	int64 ScanSphere(const FOSRMSVoxelWorld& World, const FOSRMSBlockCoord& Centre, double RadiusMeters);

	void Clear();
	int64 GetKnownCount() const { return KnownCount; }
	int32 GetChunkCount() const { return Chunks.Num(); }
	SIZE_T GetMemoryBytes() const;
	int64 RecountKnown() const;

private:
	TMap<FOSRMSChunkCoord, TArray<uint32>> Chunks;
	int64 KnownCount = 0;
};

FOSRMSKnowledge& OSRMSGetKnowledge();