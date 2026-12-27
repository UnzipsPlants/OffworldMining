#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSAsteroidTypes.h"
#include "OSRMSTargetAsteroidProxy.generated.h"

class UStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;
class UOSRMSAsteroidFieldSettings;

// Simple visual object for a Target Asteroid. No voxels, no collision.
UCLASS(NotPlaceable)
class AOSRMSTargetAsteroidProxy : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSTargetAsteroidProxy();

	void Setup(const FOSRMSAsteroidInfo& Info, UStaticMesh* Mesh, UMaterialInterface* Material,
		const UOSRMSAsteroidFieldSettings& Settings, const FLinearColor& AccentColor, float AccentStrength);

	int64 GetAsteroidId() const { return AsteroidId; }

private:
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> MeshComponent;

	int64 AsteroidId = 0;
};