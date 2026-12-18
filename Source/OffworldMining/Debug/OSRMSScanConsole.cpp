#include "OSRMSScanOverview.h"
#include "OSRMSVoxelStreamer.h"
#include "OSRMSVoxelWorld.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace
{
	AOSRMSScanOverview* FindScanOverview(UWorld* World)
	{
		for (TActorIterator<AOSRMSScanOverview> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSScanStart(
	TEXT("OSRMS.Scan.Start"),
	TEXT("Starts the scan overview camera with the HIVE-map button (play-in-editor or game only)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (!World->IsGameWorld())
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The scan overview only works while playing (PIE or Game)."));
				return;
			}

			bool bStreamerFound = false;
			for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
			{
				bStreamerFound = true;
				break;
			}
			if (!bStreamerFound)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("No terrain is loaded. Use OSRMS.Start.Place or OSRMS.Voxel.StreamStart first."));
			}

			AOSRMSScanOverview* Overview = FindScanOverview(World);
			if (!Overview)
			{
				FActorSpawnParameters Params;
				Params.ObjectFlags |= RF_Transient;
				Overview = World->SpawnActor<AOSRMSScanOverview>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
			}
			if (!Overview || !Overview->Activate())
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The scan overview could not be started."));
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSScanStop(
	TEXT("OSRMS.Scan.Stop"),
	TEXT("Stops the scan overview camera."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (AOSRMSScanOverview* Overview = FindScanOverview(World))
			{
				Overview->Deactivate();
				Overview->Destroy();
			}
			else
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The scan overview is not active."));
			}
		}));