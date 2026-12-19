#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Math/RandomStream.h"
#include "AsteroidDefinition.generated.h"

class UStaticMesh;
class UMaterialInterface;

// One size class of surface rocks. Used in a later step, only stored here.
USTRUCT(BlueprintType)
struct FRockSizeClass
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	float MinScale = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	float MaxScale = 2.0f;

	// Number of rocks per hectare (10,000 square meters) of surface.
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	float DensityPerHectare = 10.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	TArray<TSoftObjectPtr<UStaticMesh>> Meshes;
};

// Data for one asteroid. All lengths are in meters.
UCLASS(BlueprintType)
class OFFWORLDMINING_API UAsteroidDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity")
	FName AsteroidName;

	// Same default as FOSRMSVoxelWorld, so the existing world stays identical.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity")
	int32 Seed = 1;

	// Same default as FOSRMSVoxelWorld (design document: diameter 10 km).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shape")
	double RadiusMeters = 5000.0;

	// Fraction of the radius. 0 is a perfect sphere. The voxel world allows 0 to 0.4.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shape", meta = (ClampMin = "0.0", ClampMax = "0.4"))
	double ShapeAmplitude = 0.03;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Craters")
	int32 BroadCraterCount = 20;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Craters")
	FVector2D BroadCraterRadiusRangeMeters = FVector2D(100.0, 600.0);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Craters")
	FVector2D BroadCraterDepthRangeMeters = FVector2D(10.0, 80.0);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rocks")
	TArray<FRockSizeClass> RockClasses;

	// Matches the default of AOSRMSVoxelStreamer. One chunk is 32 m (OSRMSVoxelConstants::ChunkSize).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Streaming", meta = (ClampMin = "1"))
	int32 LoadRadiusChunks = 4;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Material")
	TSoftObjectPtr<UMaterialInterface> SurfaceMaterial;

	// Deterministic stream for one chunk. Same seed, chunk and salt always give the same numbers.
	UFUNCTION(BlueprintCallable, Category = "Seed")
	FRandomStream MakeChunkStream(int32 ChunkX, int32 ChunkY, int32 ChunkZ, int32 Salt = 0) const;

	// Deterministic stream for asteroid-wide data (not tied to a chunk).
	UFUNCTION(BlueprintCallable, Category = "Seed")
	FRandomStream MakeGlobalStream(int32 Salt = 0) const;
};