#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSStarSky.generated.h"

class UMaterialInstanceDynamic;
class UStaticMeshComponent;

/**
 * Star sky: a large inverted sphere with the NASA star map that follows the camera, so the stars stay infinitely far away.
 * Place one in the level. The material /Game/Starter-asteroid/Materials/M_StarSky is loaded automatically.
 * Only the sky is bright (the robot ultraviolet look); the ground is not affected.
 */
UCLASS()
class AOSRMSStarSky : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSStarSky();

	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;

	// Brightness of the stars. The project uses a fixed exposure, so tune this value.
	UPROPERTY(EditAnywhere, Category = "Star sky")
	float SkyBrightness = 5.0f;

	// Tint of the sky (the ultraviolet look of the robot).
	UPROPERTY(EditAnywhere, Category = "Star sky")
	FLinearColor UVTint = FLinearColor(0.85f, 0.9f, 1.0f, 1.0f);

	// Radius of the sky sphere in meters; larger than the asteroid (5000 m).
	UPROPERTY(EditAnywhere, Category = "Star sky")
	double SkyRadiusMeters = 20000.0;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	bool GetCameraWorldCm(FVector& OutLocation) const;
	void ApplyMaterial();

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> SphereMesh;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> SkyMaterial;
};