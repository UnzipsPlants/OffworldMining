#include "OSRMSAreaSelector.h"
#include "OSRMSVoxelStreamer.h"
#include "OSRMSVoxelWorld.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace
{
	AOSRMSAreaSelector* FindSelector(UWorld* World)
	{
		for (TActorIterator<AOSRMSAreaSelector> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSSelectStart(
	TEXT("OSRMS.Select.Start"),
	TEXT("Starts the area selection with the cursor (play-in-editor or game only). Usage: OSRMS.Select.Start [camera]. 'camera' adds a simple top-down test camera: W A S D pan, Q E height."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (!World->IsGameWorld())
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The area selection only works while playing (PIE or Game)."));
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

			AOSRMSAreaSelector* Selector = FindSelector(World);
			if (!Selector)
			{
				FActorSpawnParameters Params;
				Params.ObjectFlags |= RF_Transient;
				Selector = World->SpawnActor<AOSRMSAreaSelector>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
			}
			const bool bCamera = Args.Num() > 0 && Args[0].Equals(TEXT("camera"), ESearchCase::IgnoreCase);
			if (!Selector || !Selector->Activate(bCamera))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The area selection could not be started."));
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSSelectStop(
	TEXT("OSRMS.Select.Stop"),
	TEXT("Stops the area selection."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (AOSRMSAreaSelector* Selector = FindSelector(World))
			{
				Selector->Deactivate();
				Selector->Destroy();
			}
			else
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The area selection is not active."));
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSSelectDepth(
	TEXT("OSRMS.Select.Depth"),
	TEXT("Sets the depth of the selection in blocks (1 to 20). Usage: OSRMS.Select.Depth N"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			AOSRMSAreaSelector* Selector = FindSelector(World);
			if (!Selector || Args.Num() < 1)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Start the selection first and give a number between 1 and 20."));
				return;
			}
			Selector->SetDepth(FCString::Atoi(*Args[0]));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Selection depth: %d blocks."), Selector->GetDepth());
		}));

static FAutoConsoleCommand GOSRMSSelectTest(
	TEXT("OSRMS.Select.Test"),
	TEXT("Runs the checks of the selection box and the cursor ray (no player needed)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			int32 Passed = 0;
			int32 Failed = 0;
			auto Check = [&](bool bOk, const TCHAR* Name)
				{
					if (bOk) { ++Passed; UE_LOG(LogOSRMSVoxel, Log, TEXT("PASS: %s"), Name); }
					else { ++Failed; UE_LOG(LogOSRMSVoxel, Error, TEXT("FAIL: %s"), Name); }
				};

			FOSRMSBlockCoord Min;
			FIntVector Size;

			AOSRMSAreaSelector::ComputeSelectionBox(FOSRMSBlockCoord(0, 0, 4999), FOSRMSBlockCoord(3, 2, 4999), 4, Min, Size);
			Check(Min == FOSRMSBlockCoord(0, 0, 4996) && Size == FIntVector(4, 3, 4), TEXT("Box on the top: footprint 4 x 3 and 4 deep"));

			AOSRMSAreaSelector::ComputeSelectionBox(FOSRMSBlockCoord(3, 2, 4999), FOSRMSBlockCoord(0, 0, 4999), 4, Min, Size);
			Check(Min == FOSRMSBlockCoord(0, 0, 4996) && Size == FIntVector(4, 3, 4), TEXT("Swapping the corners gives the same box"));

			AOSRMSAreaSelector::ComputeSelectionBox(FOSRMSBlockCoord(0, 0, 4999), FOSRMSBlockCoord(3, 2, 4999), 1, Min, Size);
			Check(Size == FIntVector(4, 3, 1), TEXT("Depth 1 selects only the surface layer"));

			AOSRMSAreaSelector::ComputeSelectionBox(FOSRMSBlockCoord(-5000, 0, 0), FOSRMSBlockCoord(-5000, 2, 1), 4, Min, Size);
			Check(Min == FOSRMSBlockCoord(-5000, 0, 0) && Size == FIntVector(4, 3, 2), TEXT("Box on the negative X side goes towards the centre"));

			FOSRMSVoxelWorld Test(5000.0, 1, 0.12);
			FOSRMSBlockCoord Hit;
			Check(AOSRMSAreaSelector::RayHitSolid(Test, FVector(0.5, 0.5, 5200.0), FVector(0.0, 0.0, -1.0), Hit) && Hit == FOSRMSBlockCoord(0, 0, 4999),
				TEXT("A ray from above hits the top block"));
			Check(!AOSRMSAreaSelector::RayHitSolid(Test, FVector(0.5, 8000.0, 5200.0), FVector(0.0, 0.0, -1.0), Hit),
				TEXT("A ray beside the asteroid hits nothing"));

			Test.RemoveBlock(FOSRMSBlockCoord(0, 0, 4999));
			Check(AOSRMSAreaSelector::RayHitSolid(Test, FVector(0.5, 0.5, 5200.0), FVector(0.0, 0.0, -1.0), Hit) && Hit == FOSRMSBlockCoord(0, 0, 4998),
				TEXT("A ray passes through a removed block"));

			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test finished: %d passed, %d failed"), Passed, Failed);
		}));