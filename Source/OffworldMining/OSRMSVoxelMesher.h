#pragma once

#include "CoreMinimal.h"
#include "OSRMSVoxelWorld.h"

struct FOSRMSMeshData
{
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UV0;
	TArray<FLinearColor> Colors;
	int32 FaceCount = 0;
};

namespace OSRMSVoxelMesher
{
	// Bouwt een glad oppervlak voor het gebied [Min, Min + Size), in lokale centimeters.
	FOSRMSMeshData BuildSurface(const FOSRMSVoxelWorld& World, const FOSRMSBlockCoord& Min, const FIntVector& Size);
}