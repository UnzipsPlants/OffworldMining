#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSSun.generated.h"

class UDirectionalLightComponent;
class USceneComponent;
class UStaticMeshComponent;

UCLASS()
class AOSRMSSun : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSSun();

	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;

	UPROPERTY(EditAnywhere, Category = "Sun|Direction")
	float ElevationDegrees = 60.0f;

	UPROPERTY(EditAnywhere, Category = "Sun|Direction")
	float AzimuthDegrees = 240.0f;

	UPROPERTY(EditAnywhere, Category = "Sun|Light")
	float IlluminanceLux = 16000.0f;

	UPROPERTY(EditAnywhere, Category = "Sun|Light")
	FLinearColor LightColor = FLinearColor(1.0f, 0.839f, 0.687f, 1.0f);

	UPROPERTY(EditAnywhere, Category = "Sun|Light")
	float LightSourceAngleDegrees = 0.2f;

	UPROPERTY(EditAnywhere, Category = "Sun|Visual")
	double DistanceMeters = 15000.0;

	UPROPERTY(EditAnywhere, Category = "Sun|Visual")
	float DiscAngularDiameterDegrees = 1.5f;

	UPROPERTY(EditAnywhere, Category = "Sun|Visual")
	float EmissiveScale = 1.0f;

	// Outer edge of the corona, in sun disc radii. Only used with the material M_SunCorona.
	UPROPERTY(EditAnywhere, Category = "Sun|Visual", meta = (ClampMin = "1.5"))
	float CoronaSize = 8.0f;

	// Brightness of the corona, multiplied by EmissiveScale.
	UPROPERTY(EditAnywhere, Category = "Sun|Visual", meta = (ClampMin = "0.0"))
	float CoronaBrightness = 0.2f;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	bool GetCameraWorldCm(FVector& OutLocation) const;
	void ApplySettings();

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<UDirectionalLightComponent> LightComponent;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> DiscMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> HaloMesh;
};