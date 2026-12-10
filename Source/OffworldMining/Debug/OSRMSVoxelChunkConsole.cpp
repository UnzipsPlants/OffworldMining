#include "OSRMSVoxelWorld.h"
#include "OSRMSVoxelDebugChunk.h"
#include "OSRMSVoxelStreamer.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

namespace
{
	bool ParseInts(const TArray<FString>& Args, int32 Count, TArray<int32>& Out)
	{
		if (Args.Num() < Count)
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Expected %d integers."), Count);
			return false;
		}
		Out.Reset();
		for (int32 i = 0; i < Count; ++i)
		{
			Out.Add(FCString::Atoi(*Args[i]));
		}
		return true;
	}

	bool SizeIsValid(int32 Sx, int32 Sy, int32 Sz, int64 MaxVolume)
	{
		return Sx > 0 && Sy > 0 && Sz > 0 && (int64(Sx) * Sy * Sz) <= MaxVolume;
	}

	bool RaycastSolid(const FOSRMSVoxelWorld& World, const FVector& OriginMeters, const FVector& Direction, double MaxMeters, FOSRMSBlockCoord& OutHit)
	{
		const double Step = 0.05;
		for (double T = 0.0; T <= MaxMeters; T += Step)
		{
			const FOSRMSBlockCoord Coord = FOSRMSVoxelWorld::WorldMetersToBlock(OriginMeters + Direction * T);
			if (World.GetBlockState(Coord) == EOSRMSBlockState::Solid)
			{
				OutHit = Coord;
				return true;
			}
		}
		return false;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelSpawnChunk(
	TEXT("OSRMS.Voxel.SpawnChunk"),
	TEXT("Shows an area. Usage: OSRMS.Voxel.SpawnChunk MinX MinY MinZ SizeX SizeY SizeZ"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			TArray<int32> V;
			if (!World || !ParseInts(Args, 6, V)) { return; }
			if (!SizeIsValid(V[3], V[4], V[5], 300000))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Area too large (maximum 300,000 blocks)."));
				return;
			}

			const FOSRMSBlockCoord Min(V[0], V[1], V[2]);
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			AOSRMSVoxelDebugChunk* Chunk = World->SpawnActor<AOSRMSVoxelDebugChunk>(OSRMSBlockToWorldCm(Min), FRotator::ZeroRotator, Params);
			if (!Chunk)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The chunk could not be created."));
				return;
			}
			Chunk->BuildFromWorld(OSRMSGetDebugVoxelWorld(), Min, FIntVector(V[3], V[4], V[5]));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Chunk built: %d faces"), Chunk->GetFaceCount());
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelClearChunks(
	TEXT("OSRMS.Voxel.ClearChunks"),
	TEXT("Removes all displayed chunks."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			TArray<AOSRMSVoxelDebugChunk*> ToDestroy;
			for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
			{
				ToDestroy.Add(*It);
			}
			for (AOSRMSVoxelDebugChunk* Chunk : ToDestroy)
			{
				Chunk->Destroy();
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("%d chunks removed."), ToDestroy.Num());
		}));

static FAutoConsoleCommand GOSRMSVoxelRemoveBox(
	TEXT("OSRMS.Voxel.RemoveBox"),
	TEXT("Removes a box of blocks. Usage: OSRMS.Voxel.RemoveBox MinX MinY MinZ SizeX SizeY SizeZ"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			TArray<int32> V;
			if (!ParseInts(Args, 6, V)) { return; }
			if (!SizeIsValid(V[3], V[4], V[5], 1000000))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Area too large (maximum 1,000,000 blocks)."));
				return;
			}

			FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
			int32 Removed = 0;
			for (int32 X = V[0]; X < V[0] + V[3]; ++X)
			{
				for (int32 Y = V[1]; Y < V[1] + V[4]; ++Y)
				{
					for (int32 Z = V[2]; Z < V[2] + V[5]; ++Z)
					{
						if (World.RemoveBlock(FOSRMSBlockCoord(X, Y, Z))) { ++Removed; }
					}
				}
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("%d blocks removed."), Removed);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelDigView(
	TEXT("OSRMS.Voxel.DigView"),
	TEXT("Digs where the editor camera is looking. Usage: OSRMS.Voxel.DigView [radius in meters, default 0.5] [maximum distance in meters, default 200]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
#if WITH_EDITOR
			if (!World || !GEditor) { return; }

			const double Radius = Args.Num() > 0 ? FCString::Atod(*Args[0]) : 0.5;
			const double MaxDistance = Args.Num() > 1 ? FCString::Atod(*Args[1]) : 200.0;
			if (Radius < 0.5 || Radius > 10.0)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The radius must be between 0.5 and 10 meters."));
				return;
			}

			FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
			if (!Client)
			{
				const TArray<FLevelEditorViewportClient*>& Clients = GEditor->GetLevelViewportClients();
				if (Clients.Num() > 0) { Client = Clients[0]; }
			}
			if (!Client)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("No editor viewport found. Click in the viewport first."));
				return;
			}

			AOSRMSVoxelDebugChunk* AnyChunk = nullptr;
			for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
			{
				AnyChunk = *It;
				break;
			}
			if (!AnyChunk)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("No chunk present. Use SpawnChunk or StreamStart first."));
				return;
			}

			const FVector OriginMeters = AnyChunk->WorldCmToAsteroidMeters(Client->GetViewLocation());
			const FVector Direction = Client->GetViewRotation().Vector();

			FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
			FOSRMSBlockCoord Hit;
			if (!RaycastSolid(Voxel, OriginMeters, Direction, MaxDistance, Hit))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Nothing hit within %.0f m."), MaxDistance);
				return;
			}

			const int32 R = FMath::CeilToInt32(Radius);
			const FVector HitCentre(double(Hit.X) + 0.5, double(Hit.Y) + 0.5, double(Hit.Z) + 0.5);
			int32 Removed = 0;
			for (int32 Dx = -R; Dx <= R; ++Dx)
			{
				for (int32 Dy = -R; Dy <= R; ++Dy)
				{
					for (int32 Dz = -R; Dz <= R; ++Dz)
					{
						const FOSRMSBlockCoord Coord(Hit.X + Dx, Hit.Y + Dy, Hit.Z + Dz);
						const FVector Centre(double(Coord.X) + 0.5, double(Coord.Y) + 0.5, double(Coord.Z) + 0.5);
						if (FVector::DistSquared(Centre, HitCentre) <= Radius * Radius && Voxel.RemoveBlock(Coord))
						{
							++Removed;
						}
					}
				}
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Dug: %d blocks around block (%d,%d,%d)."), Removed, Hit.X, Hit.Y, Hit.Z);

			// Rebuild every chunk within 3 blocks of the dug area, because the smooth surface reaches beyond the blocks.
			const FOSRMSBlockCoord BoxMin(Hit.X - R - 3, Hit.Y - R - 3, Hit.Z - R - 3);
			const FOSRMSBlockCoord BoxMax(Hit.X + R + 3, Hit.Y + R + 3, Hit.Z + R + 3);
			int32 Rebuilt = 0;
			for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
			{
				if (It->OverlapsBlocks(BoxMin, BoxMax))
				{
					It->Rebuild();
					++Rebuilt;
				}
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("%d chunks rebuilt."), Rebuilt);
#else
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("This command only works in the editor."));
#endif
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelStreamStart(
	TEXT("OSRMS.Voxel.StreamStart"),
	TEXT("Starts loading and unloading chunks around the camera. Usage: OSRMS.Voxel.StreamStart [radius in chunks, default 4] [maximum builds per tick, default 2]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }

			const int32 Radius = Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 4;
			const int32 Builds = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 2;
			if (Radius < 1 || Radius > 8 || Builds < 1 || Builds > 16)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The radius must be 1 to 8 and the builds 1 to 16."));
				return;
			}

			AOSRMSVoxelStreamer* Streamer = nullptr;
			for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
			{
				Streamer = *It;
				break;
			}
			if (!Streamer)
			{
				FActorSpawnParameters Params;
				Params.ObjectFlags |= RF_Transient;
				Streamer = World->SpawnActor<AOSRMSVoxelStreamer>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
			}
			if (!Streamer)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The streamer could not be created."));
				return;
			}
			Streamer->Configure(Radius, Builds);

#if WITH_EDITOR
			if (!World->IsGameWorld() && GEditor)
			{
				FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
				if (!Client)
				{
					const TArray<FLevelEditorViewportClient*>& Clients = GEditor->GetLevelViewportClients();
					if (Clients.Num() > 0) { Client = Clients[0]; }
				}
				if (Client)
				{
					Client->SetViewLocation(FVector(0.0, 0.0, 3000.0));
					Client->SetViewRotation(FRotator(-30.0, 0.0, 0.0));
					Client->Invalidate();
				}
			}
#endif
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Streaming started: radius %d chunks, %d builds per tick."), Radius, Builds);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelStreamStop(
	TEXT("OSRMS.Voxel.StreamStop"),
	TEXT("Stops streaming and removes all loaded chunks."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			TArray<AOSRMSVoxelStreamer*> ToDestroy;
			for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
			{
				ToDestroy.Add(*It);
			}
			for (AOSRMSVoxelStreamer* Streamer : ToDestroy)
			{
				Streamer->UnloadAll();
				Streamer->Destroy();
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Streaming stopped."));
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelStreamStats(
	TEXT("OSRMS.Voxel.StreamStats"),
	TEXT("Shows the streaming status."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
			{
				It->LogStats();
				return;
			}
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("No streamer active. Use OSRMS.Voxel.StreamStart."));
		}));