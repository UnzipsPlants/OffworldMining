#pragma once

#include "CoreMinimal.h"
#include "OSRMSVoxelWorld.h"

// Route finding for robots with clawed legs: they walk on floors, walls and ceilings.
// All positions are in meters from the asteroid centre.

struct FOSRMSPathPoint
{
	// Position of the robot body centre.
	FVector Position = FVector::ZeroVector;
	// Direction away from the surface the robot holds on to.
	FVector Normal = FVector(0.0, 0.0, 1.0);
};

namespace OSRMSSurfacePath
{
	// Puts a position on the nearest surface, at half a body height from it.
	FOSRMSPathPoint SnapToSurface(const FOSRMSVoxelWorld& World, const FVector& Position);

	// Shortest route over the surfaces from From to To. Returns false if no route was found.
	bool FindPath(const FOSRMSVoxelWorld& World, const FVector& From, const FVector& To, TArray<FOSRMSPathPoint>& OutPath);
}
