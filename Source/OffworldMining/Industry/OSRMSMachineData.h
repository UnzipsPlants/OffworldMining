#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "OSRMSMaterial.h"
#include "OSRMSMachineData.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogOSRMSIndustry, Log, All);

USTRUCT(BlueprintType)
struct FOSRMSIngredient
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EOSRMSMaterial Material = EOSRMSMaterial::Rock;

	// Amount in E.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "1"))
	int32 Amount = 1;
};

// One row of the recipe table.
USTRUCT(BlueprintType)
struct FOSRMSRecipeRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FOSRMSIngredient> Inputs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FOSRMSIngredient Output;

	// Materials that may replace the first input when it is short.
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<EOSRMSMaterial> FallbackInputs;

	// False means the recipe is unlocked later (for example by research).
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bUnlockedAtStart = true;
};

UCLASS(BlueprintType)
class UOSRMSMachineDefinition : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Identity")
	FName MachineId = TEXT("ProcessingPlant");

	UPROPERTY(EditAnywhere, Category = "Identity")
	FText DisplayName = INVTEXT("Processing Plant");

	// Size in blocks of 1 m: X = length, Y = width, Z = height.
	UPROPERTY(EditAnywhere, Category = "Size")
	FIntVector SizeBlocks = FIntVector(20, 15, 20);

	// Internal buffer in E, shared by all materials.
	UPROPERTY(EditAnywhere, Category = "Capacity")
	int32 BufferCapacityE = 20000;

	UPROPERTY(EditAnywhere, Category = "Capacity")
	float ThroughputEPerMin = 240.0f;

	UPROPERTY(EditAnywhere, Category = "Capacity")
	float PowerKw = 30.0f;

	// Fractions of the buffer. A warning is given at WarningFraction; intake stops at BlockedFraction.
	UPROPERTY(EditAnywhere, Category = "Thresholds")
	float WarningFraction = 0.9f;

	UPROPERTY(EditAnywhere, Category = "Thresholds")
	float BlockedFraction = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Recipes")
	TObjectPtr<UDataTable> RecipeTable;

	// Row names in RecipeTable that this machine can run.
	UPROPERTY(EditAnywhere, Category = "Recipes")
	TArray<FName> RecipeRows;

	// A material is processed when an unlocked recipe uses it as input. Otherwise it is stored raw.
	bool IsMaterialProcessed(EOSRMSMaterial Material) const;

	// Returns true when there are no problems. Problems are added to OutProblems.
	bool Validate(TArray<FString>& OutProblems) const;
};