#pragma once

#include "CoreMinimal.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSAsteroidTypes.generated.h"

// Main resource class of a Target Asteroid. Extend this list later.
UENUM(BlueprintType)
enum class EOSRMSAsteroidClass : uint8
{
	Iron,
	Copper,
	Carbon
};

USTRUCT(BlueprintType)
struct FOSRMSAsteroidClassSetting
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere)
	EOSRMSAsteroidClass Class = EOSRMSAsteroidClass::Iron;

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.0"))
	float Weight = 1.0f;

	// Percentage of the main resource in the composition (0-100).
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "100"))
	int32 MainMinPercent = 35;

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "100"))
	int32 MainMaxPercent = 60;

	UPROPERTY(EditAnywhere)
	FLinearColor Color = FLinearColor::White;

	// 0 = no accent (fully grey, for example Carbon). 1 = full accent.
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float AccentStrength = 1.0f;
};

// Runtime data of one Target Asteroid. Positions are meters from the Starter Asteroid centre.
struct FOSRMSAsteroidInfo
{
	int64 Id = 0;
	FVector PositionMeters = FVector::ZeroVector;
	double DiameterMeters = 100.0;
	EOSRMSAsteroidClass Class = EOSRMSAsteroidClass::Iron;
	int32 Seed = 0;
	int32 MainPercent = 0;
	FOSRMSBlockComposition Composition;
	bool bScanned = false;

	double RadiusMeters() const { return DiameterMeters * 0.5; }
};