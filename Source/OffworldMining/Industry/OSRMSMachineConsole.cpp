#include "OSRMSMachineData.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	void ValidateMachine(const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogOSRMSIndustry, Warning, TEXT("Usage: OSRMS.Machine.Validate /Game/Industry/DA_ProcessingPlant.DA_ProcessingPlant"));
			return;
		}

		const UOSRMSMachineDefinition* Definition = LoadObject<UOSRMSMachineDefinition>(nullptr, *Args[0]);
		if (!Definition)
		{
			UE_LOG(LogOSRMSIndustry, Error, TEXT("Could not load '%s'."), *Args[0]);
			return;
		}

		UE_LOG(LogOSRMSIndustry, Log, TEXT("Machine '%s' (%s): size %d x %d x %d blocks, buffer %d E, %.1f kW, %.1f E/min"),
			*Definition->MachineId.ToString(), *Definition->DisplayName.ToString(),
			Definition->SizeBlocks.X, Definition->SizeBlocks.Y, Definition->SizeBlocks.Z,
			Definition->BufferCapacityE, Definition->PowerKw, Definition->ThroughputEPerMin);

		for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
		{
			const EOSRMSMaterial Material = EOSRMSMaterial(i);
			UE_LOG(LogOSRMSIndustry, Log, TEXT("  %s: %s"), *OSRMSMaterialToString(Material),
				Definition->IsMaterialProcessed(Material) ? TEXT("Process") : TEXT("StoreRaw"));
		}

		TArray<FString> Problems;
		if (Definition->Validate(Problems))
		{
			UE_LOG(LogOSRMSIndustry, Log, TEXT("Validation OK (%d recipes)."), Definition->RecipeRows.Num());
		}
		else
		{
			for (const FString& Problem : Problems)
			{
				UE_LOG(LogOSRMSIndustry, Warning, TEXT("  Problem: %s"), *Problem);
			}
			UE_LOG(LogOSRMSIndustry, Error, TEXT("Validation FAILED: %d problem(s)."), Problems.Num());
		}
	}

	FAutoConsoleCommand GValidateMachineCommand(
		TEXT("OSRMS.Machine.Validate"),
		TEXT("Validates a machine definition asset. Usage: OSRMS.Machine.Validate /Game/Folder/Asset.Asset"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ValidateMachine));
}