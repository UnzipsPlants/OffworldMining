#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSVoxelFarShell.generated.h"

class UProceduralMeshComponent;

UCLASS(NotPlaceable)
class AOSRMSVoxelFarShell : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSVoxelFarShell();

	void Build(const FOSRMSVoxelWorld& World, int32 Segments);

private:
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> Mesh;
};