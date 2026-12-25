#include "OSRMSMachineData.h"

DEFINE_LOG_CATEGORY(LogOSRMSIndustry);

namespace
{
	// True when Target can be reached from From by following recipe edges (input -> output).
	bool CanReach(const TMap<int32, TArray<int32>>& Edges, int32 From, int32 Target)
	{
		TArray<int32> Stack;
		TSet<int32> Visited;
		Stack.Add(From);
		while (Stack.Num() > 0)
		{
			const int32 Current = Stack.Pop();
			const TArray<int32>* Next = Edges.Find(Current);
			if (!Next)
			{
				continue;
			}
			for (int32 N : *Next)
			{
				if (N == Target)
				{
					return true;
				}
				if (!Visited.Contains(N))
				{
					Visited.Add(N);
					Stack.Add(N);
				}
			}
		}
		return false;
	}
}

bool UOSRMSMachineDefinition::IsMaterialProcessed(EOSRMSMaterial Material) const
{
	if (!RecipeTable)
	{
		return false;
	}
	for (const FName RowName : RecipeRows)
	{
		const FOSRMSRecipeRow* Row = RecipeTable->FindRow<FOSRMSRecipeRow>(RowName, TEXT("OSRMS IsMaterialProcessed"), false);
		if (!Row || !Row->bUnlockedAtStart)
		{
			continue;
		}
		for (const FOSRMSIngredient& Input : Row->Inputs)
		{
			if (Input.Material == Material)
			{
				return true;
			}
		}
	}
	return false;
}

bool UOSRMSMachineDefinition::Validate(TArray<FString>& OutProblems) const
{
	if (MachineId.IsNone())
	{
		OutProblems.Add(TEXT("MachineId is empty."));
	}
	if (SizeBlocks.X <= 0 || SizeBlocks.Y <= 0 || SizeBlocks.Z <= 0)
	{
		OutProblems.Add(TEXT("SizeBlocks must be larger than 0 in all directions."));
	}
	if (BufferCapacityE <= 0)
	{
		OutProblems.Add(TEXT("BufferCapacityE must be larger than 0."));
	}
	if (ThroughputEPerMin <= 0.0f)
	{
		OutProblems.Add(TEXT("ThroughputEPerMin must be larger than 0."));
	}
	if (PowerKw < 0.0f)
	{
		OutProblems.Add(TEXT("PowerKw cannot be negative."));
	}
	if (!(WarningFraction > 0.0f && WarningFraction <= BlockedFraction && BlockedFraction <= 1.0f))
	{
		OutProblems.Add(TEXT("Thresholds must satisfy 0 < WarningFraction <= BlockedFraction <= 1."));
	}

	if (!RecipeTable)
	{
		OutProblems.Add(TEXT("RecipeTable is not set."));
		return false;
	}
	if (RecipeTable->GetRowStruct() != FOSRMSRecipeRow::StaticStruct())
	{
		OutProblems.Add(TEXT("RecipeTable does not use the OSRMSRecipeRow row structure."));
		return false;
	}

	TSet<FName> Seen;
	TMap<int32, TArray<int32>> Edges;
	for (const FName RowName : RecipeRows)
	{
		if (Seen.Contains(RowName))
		{
			OutProblems.Add(FString::Printf(TEXT("Recipe row '%s' is listed twice."), *RowName.ToString()));
			continue;
		}
		Seen.Add(RowName);

		const FOSRMSRecipeRow* Row = RecipeTable->FindRow<FOSRMSRecipeRow>(RowName, TEXT("OSRMS Validate"), false);
		if (!Row)
		{
			OutProblems.Add(FString::Printf(TEXT("Recipe row '%s' was not found in %s."), *RowName.ToString(), *RecipeTable->GetName()));
			continue;
		}

		if (Row->Inputs.Num() == 0)
		{
			OutProblems.Add(FString::Printf(TEXT("Recipe '%s' has no inputs."), *RowName.ToString()));
		}
		if (Row->Output.Amount <= 0)
		{
			OutProblems.Add(FString::Printf(TEXT("Recipe '%s': output amount must be larger than 0."), *RowName.ToString()));
		}
		if (OSRMSIsRawMaterial(Row->Output.Material))
		{
			OutProblems.Add(FString::Printf(TEXT("Recipe '%s': output must be a product, not a raw material."), *RowName.ToString()));
		}

		for (const FOSRMSIngredient& Input : Row->Inputs)
		{
			if (Input.Amount <= 0)
			{
				OutProblems.Add(FString::Printf(TEXT("Recipe '%s': input %s has amount 0 or less."), *RowName.ToString(), *OSRMSMaterialToString(Input.Material)));
			}
			if (Input.Material == Row->Output.Material)
			{
				OutProblems.Add(FString::Printf(TEXT("Recipe '%s': %s is both input and output."), *RowName.ToString(), *OSRMSMaterialToString(Input.Material)));
			}
			Edges.FindOrAdd(int32(Input.Material)).AddUnique(int32(Row->Output.Material));
		}
		for (const EOSRMSMaterial Fallback : Row->FallbackInputs)
		{
			if (Fallback == Row->Output.Material)
			{
				OutProblems.Add(FString::Printf(TEXT("Recipe '%s': fallback %s is also the output."), *RowName.ToString(), *OSRMSMaterialToString(Fallback)));
			}
		}
	}

	for (const TPair<int32, TArray<int32>>& Pair : Edges)
	{
		if (CanReach(Edges, Pair.Key, Pair.Key))
		{
			OutProblems.AddUnique(FString::Printf(TEXT("Recipe cycle through %s."), *OSRMSMaterialToString(EOSRMSMaterial(Pair.Key))));
		}
	}

	return OutProblems.Num() == 0;
}