#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSVoxelMesher.h"
#include "OSRMSVoxelDebugChunk.generated.h"

class UProceduralMeshComponent;

UCLASS(NotPlaceable)
class AOSRMSVoxelDebugChunk : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSVoxelDebugChunk();

	void BuildFromWorld(const FOSRMSVoxelWorld& World, const FOSRMSBlockCoord& InMin, const FIntVector& InSize);
	void ApplyMesh(const FOSRMSMeshData& Data, const FOSRMSBlockCoord& InMin, const FIntVector& InSize);
	void Rebuild();

	FVector WorldCmToAsteroidMeters(const FVector& WorldCm) const;
	bool OverlapsBlocks(const FOSRMSBlockCoord& BoxMin, const FOSRMSBlockCoord& BoxMax) const;
	int32 GetFaceCount() const { return FaceCount; }

private:
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> Mesh;

	FOSRMSBlockCoord MinCoord;
	FIntVector SizeBlocks = FIntVector(0, 0, 0);
	int32 FaceCount = 0;
};