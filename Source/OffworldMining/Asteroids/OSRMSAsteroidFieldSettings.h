#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "OSRMSAsteroidTypes.h"
#include "OSRMSAsteroidFieldSettings.generated.h"

class UStaticMesh;
class UMaterialInterface;

// Settings for the generated asteroid field around the Starter Asteroid. All lengths are in meters.
UCLASS(BlueprintType)
class OFFWORLDMINING_API UOSRMSAsteroidFieldSettings : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UOSRMSAsteroidFieldSettings();

	UPROPERTY(EditAnywhere, Category = "Seed")
	int32 Seed = 1;

	// Must be larger than MaxDiameterMeters, so every asteroid fits inside its own cell.
	UPROPERTY(EditAnywhere, Category = "Field")
	double CellSizeMeters = 12000.0;

	UPROPERTY(EditAnywhere, Category = "Field", meta = (ClampMin = "0.0", ClampMax = "16.0"))
	double AsteroidsPerCell = 1.0;

	UPROPERTY(EditAnywhere, Category = "Field")
	double AsteroidSpacingMeters = 50.0;

	UPROPERTY(EditAnywhere, Category = "Size")
	double MinDiameterMeters = 100.0;

	UPROPERTY(EditAnywhere, Category = "Size")
	double MaxDiameterMeters = 10000.0;

	UPROPERTY(EditAnywhere, Category = "Size", meta = (ClampMin = "0.1"))
	double SizeExponent = 1.1;

	UPROPERTY(EditAnywhere, Category = "Starter")
	double StarterRadiusMeters = 5000.0;

	UPROPERTY(EditAnywhere, Category = "Starter")
	double StarterShapeAmplitude = 0.03;

	UPROPERTY(EditAnywhere, Category = "Starter")
	double StarterMarginMeters = 500.0;

	UPROPERTY(EditAnywhere, Category = "Totals")
	int64 TotalAsteroidCount = 25000000;

	UPROPERTY(EditAnywhere, Category = "Totals")
	int64 MaxAsteroidsAbove1km = 2000000;

	UPROPERTY(EditAnywhere, Category = "Range")
	double ScannerRangeMeters = 250.0;

	UPROPERTY(EditAnywhere, Category = "Range")
	double VisualRangeMeters = 20000.0;

	UPROPERTY(EditAnywhere, Category = "Range")
	int32 MaxActiveAsteroids = 200;

	UPROPERTY(EditAnywhere, Category = "Range")
	double MinDistanceMeters = 250.0;

	UPROPERTY(EditAnywhere, Category = "Range")
	double MinDistanceDiameterFactor = 0.5;

	UPROPERTY(EditAnywhere, Category = "Classes")
	TArray<FOSRMSAsteroidClassSetting> ClassSettings;

	// The 8 or more rock meshes. The seed of an asteroid picks one of them.
	UPROPERTY(EditAnywhere, Category = "Visual")
	TArray<TSoftObjectPtr<UStaticMesh>> ProxyMeshes;

	// Used only when ProxyMeshes is empty.
	UPROPERTY(EditAnywhere, Category = "Visual")
	TSoftObjectPtr<UStaticMesh> ProxyMesh;

	UPROPERTY(EditAnywhere, Category = "Visual")
	TSoftObjectPtr<UMaterialInterface> ProxyMaterial;

	// Random scale factor per axis. Keep both at 1.0 or lower, so the mesh stays inside the bounding sphere.
	UPROPERTY(EditAnywhere, Category = "Visual", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	double AxisScaleMin = 0.6;

	UPROPERTY(EditAnywhere, Category = "Visual", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	double AxisScaleMax = 1.0;

	UPROPERTY(EditAnywhere, Category = "Visual")
	FLinearColor BaseColor = FLinearColor(0.18f, 0.18f, 0.18f);

	UPROPERTY(EditAnywhere, Category = "Visual")
	FName BaseColorParameterName = TEXT("BaseColor");

	UPROPERTY(EditAnywhere, Category = "Visual")
	FName AccentColorParameterName = TEXT("AccentColor");

	UPROPERTY(EditAnywhere, Category = "Visual")
	FName AccentAmountParameterName = TEXT("AccentAmount");

	UPROPERTY(EditAnywhere, Category = "Visual")
	FName NoiseSeedParameterName = TEXT("NoiseSeed");
};