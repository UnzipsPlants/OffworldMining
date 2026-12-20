#include "OSRMSVoxelWorld.h"
#include "OSRMSDigger.h"
#include "OSRMSDigManager.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace
{
	AOSRMSDigManager* FindManager(UWorld* World)
	{
		for (TActorIterator<AOSRMSDigManager> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	AOSRMSDigManager* GetOrCreateManager(UWorld* World)
	{
		if (AOSRMSDigManager* Existing = FindManager(World))
		{
			return Existing;
		}
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		return World->SpawnActor<AOSRMSDigManager>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	}
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDiggerSpawn(
	TEXT("OSRMS.Digger.Spawn"),
	TEXT("Places a Digger. Usage: OSRMS.Digger.Spawn [X Y Z in meters from the centre, default near the top]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			FVector Start(3.5, 0.5, 5000.5);
			if (Args.Num() >= 3)
			{
				Start = FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
			}

			int32 Count = 0;
			for (TActorIterator<AOSRMSDigger> It(World); It; ++It) { ++Count; }
			if (Count >= AOSRMSDigManager::GetMaxDiggers())
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Maximum of %d Diggers (see OSRMS.Digger.MaxCount)."), AOSRMSDigManager::GetMaxDiggers());
				return;
			}

			AOSRMSDigManager* Manager = GetOrCreateManager(World);
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			AOSRMSDigger* Digger = World->SpawnActor<AOSRMSDigger>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
			if (!Manager || !Digger)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The Digger could not be created."));
				return;
			}
			Digger->Init(Manager, Start);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Digger placed at (%.1f, %.1f, %.1f)."), Start.X, Start.Y, Start.Z);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDiggerDig(
	TEXT("OSRMS.Digger.Dig"),
	TEXT("Assigns an area to dig. Usage: OSRMS.Digger.Dig MinX MinY MinZ SizeX SizeY SizeZ"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (Args.Num() < 6)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Expected 6 integers."));
				return;
			}
			const int32 Mx = FCString::Atoi(*Args[0]);
			const int32 My = FCString::Atoi(*Args[1]);
			const int32 Mz = FCString::Atoi(*Args[2]);
			const int32 Sx = FCString::Atoi(*Args[3]);
			const int32 Sy = FCString::Atoi(*Args[4]);
			const int32 Sz = FCString::Atoi(*Args[5]);
			if (Sx <= 0 || Sy <= 0 || Sz <= 0 || (int64(Sx) * Sy * Sz) > 20000)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Area too large (maximum 20,000 blocks)."));
				return;
			}
			AOSRMSDigManager* Manager = GetOrCreateManager(World);
			if (!Manager) { return; }
			int32 Skipped = 0;
			const int32 Added = Manager->AddVolume(FOSRMSBlockCoord(Mx, My, Mz), FIntVector(Sx, Sy, Sz), &Skipped);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("%d solid blocks added to the task list (%d protected blocks skipped)."), Added, Skipped);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDiggerTimeScale(
	TEXT("OSRMS.Digger.TimeScale"),
	TEXT("Speeds up the Diggers for testing. Usage: OSRMS.Digger.TimeScale [1 to 100]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (Args.Num() < 1)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Enter a number between 1 and 100."));
				return;
			}
			const float Value = FMath::Clamp(float(FCString::Atod(*Args[0])), 1.0f, 100.0f);
			AOSRMSDigManager* Manager = GetOrCreateManager(World);
			if (!Manager) { return; }
			Manager->SetTimeScale(Value);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Time scale: %.0fx."), Value);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDiggerStatus(
	TEXT("OSRMS.Digger.Status"),
	TEXT("Shows the status of Diggers, tasks and stock."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (AOSRMSDigManager* Manager = FindManager(World))
			{
				Manager->LogStatus();
			}
			else
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("No Diggers active. Use OSRMS.Digger.Spawn."));
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDiggerClear(
	TEXT("OSRMS.Digger.Clear"),
	TEXT("Removes all Diggers and the task list. The dug holes remain."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			TArray<AActor*> ToDestroy;
			for (TActorIterator<AOSRMSDigger> It(World); It; ++It) { ToDestroy.Add(*It); }
			for (TActorIterator<AOSRMSDigManager> It(World); It; ++It) { ToDestroy.Add(*It); }
			for (AActor* Actor : ToDestroy) { Actor->Destroy(); }
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Diggers and task list removed."));
		}));